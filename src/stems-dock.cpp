/*
DragonStems - records single sources of OBS Studio into separate files
Copyright (C) 2026 RedDragonNode

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.
*/

#include "stems-dock.hpp"
#include "controller.hpp"
#include "source-list.hpp"
#include "ui-style.hpp"

#include <obs-module.h>
#include <util/platform.h>

#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>

#include <QPushButton>
#include <QScrollArea>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

static QString T(const char *key)
{
	return QString::fromUtf8(obs_module_text(key));
}

static QString Duration(double seconds)
{
	const qint64 s = (qint64)seconds;
	return QStringLiteral("%1:%2:%3")
		.arg(s / 3600, 2, 10, QLatin1Char('0'))
		.arg((s / 60) % 60, 2, 10, QLatin1Char('0'))
		.arg(s % 60, 2, 10, QLatin1Char('0'));
}

static QLabel *Dim(const QString &text, QWidget *parent)
{
	auto *label = new QLabel(text, parent);
	label->setObjectName(QStringLiteral("dsDim"));
	return label;
}

static QString DotStyle(const QString &color)
{
	return QStringLiteral("background: %1; border-radius: 6px;").arg(color);
}

QString VideoLoadWarning()
{
	const Settings &s = Settings::Get();
	const int count = (int)s.video.size();
	int nvenc = 0;
	for (const VideoStemConfig &c : s.video) {
		if (IsNvencEncoder(c.encoder.isEmpty() ? DefaultVideoEncoder() : c.encoder))
			nvenc++;
	}
	QStringList lines;
	if (count >= s.videoWarnCount)
		lines << T("Warning.VideoCount").arg(count);
	/* Consumer NVIDIA cards allow a limited number of encoder sessions
	 * (8 with current drivers), OBS' own stream/recording count too */
	if (nvenc > 0 && nvenc + 2 > 8)
		lines << T("Warning.Nvenc").arg(nvenc);
	return lines.join(QStringLiteral("\n"));
}

StemsDock::StemsDock(QWidget *parent) : QWidget(parent)
{
	setStyleSheet(CardStyleSheet());
	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(6, 6, 6, 6);
	layout->setSpacing(6);

	/* Status bar */
	auto *bar = MakeCard(this);
	auto *top = new QHBoxLayout(bar);
	top->setContentsMargins(10, 6, 6, 6);
	state = new QLabel(bar);
	state->setWordWrap(true);
	toggle = new QPushButton(bar);
	auto *settings = new QPushButton(T("Dock.Settings"), bar);
	top->addWidget(state, 1);
	top->addWidget(toggle);
	top->addWidget(settings);
	layout->addWidget(bar);

	/* Stems and markers scroll together */
	auto *scroll = new QScrollArea(this);
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	auto *body = new QWidget(scroll);
	body->setObjectName(QStringLiteral("dsListBody"));
	auto *bl = new QVBoxLayout(body);
	bl->setContentsMargins(0, 2, 4, 2);
	bl->setSpacing(6);

	stemsTitle = new QLabel(body);
	stemsTitle->setObjectName(QStringLiteral("dsSection"));
	bl->addWidget(stemsTitle);
	stemsLayout = new QVBoxLayout();
	stemsLayout->setSpacing(5);
	bl->addLayout(stemsLayout);

	bl->addSpacing(6);
	auto *markerHead = new QHBoxLayout();
	auto *markerTitle = new QLabel(T("Dock.Markers"), body);
	markerTitle->setObjectName(QStringLiteral("dsSection"));
	markerHead->addWidget(markerTitle);
	markerHead->addStretch(1);
	addMarker = new QPushButton(T("Dock.MarkerAdd"), body);
	markerHead->addWidget(addMarker);
	markerKinds = new QToolButton(body);
	markerKinds->setText(QStringLiteral("▾"));
	markerKinds->setToolTip(T("Dock.MarkerKinds"));
	markerKinds->setPopupMode(QToolButton::InstantPopup);
	markerKinds->setStyleSheet(QStringLiteral("QToolButton::menu-indicator { image: none; width: 0; }"));
	markerKinds->setMenu(new QMenu(markerKinds));
	markerHead->addWidget(markerKinds);
	bl->addLayout(markerHead);
	markersLayout = new QVBoxLayout();
	markersLayout->setSpacing(5);
	markersEmpty = Dim(QString(), body);
	markersEmpty->setWordWrap(true);
	markersLayout->addWidget(markersEmpty);
	bl->addLayout(markersLayout);
	bl->addStretch(1);
	scroll->setWidget(body);
	layout->addWidget(scroll, 1);

	summary = Dim(QString(), this);
	summary->setWordWrap(true);
	summary->setTextInteractionFlags(Qt::TextSelectableByMouse);
	layout->addWidget(summary);

	warning = new QLabel(this);
	warning->setWordWrap(true);
	warning->setStyleSheet(QStringLiteral("color: #e0a030;"));
	layout->addWidget(warning);

	errors = new QLabel(this);
	errors->setWordWrap(true);
	errors->setStyleSheet(QStringLiteral("color: #e05050;"));
	layout->addWidget(errors);

	openFolder = new QPushButton(T("Dock.OpenFolder"), this);
	layout->addWidget(openFolder);

	connect(toggle, &QPushButton::clicked, this, [] { Controller::Instance()->Toggle(); });
	connect(settings, &QPushButton::clicked, this, &StemsDock::SettingsRequested);
	connect(addMarker, &QPushButton::clicked, this, &StemsDock::AddMarkerClicked);
	connect(markerKinds->menu(), &QMenu::aboutToShow, this, &StemsDock::UpdateAddMenu);
	connect(openFolder, &QPushButton::clicked, this, [] {
		const Session *s = Controller::Instance()->CurrentOrLast();
		const QString dir = s && QFileInfo::exists(s->Folder()) ? s->Folder()
									: Settings::Get().EffectiveOutputDir();
		QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
	});
	connect(Controller::Instance(), &Controller::Changed, this, &StemsDock::Refresh);
	connect(Controller::Instance(), &Controller::MarkerAdded, this, [this] { RefreshMarkers(true); });
	connect(&timer, &QTimer::timeout, this, &StemsDock::Refresh);
	timer.start(1000);
	Refresh();
}

StemsDock::StemCard &StemsDock::Card(int index)
{
	while (cards.size() <= index) {
		StemCard c;
		c.card = MakeCard(this);
		auto *hl = new QHBoxLayout(c.card);
		hl->setContentsMargins(10, 5, 10, 5);
		hl->setSpacing(8);
		c.icon = new QLabel(c.card);
		hl->addWidget(c.icon);
		auto *left = new QVBoxLayout();
		left->setSpacing(0);
		c.name = new QLabel(c.card);
		c.detail = Dim(QString(), c.card);
		left->addWidget(c.name);
		left->addWidget(c.detail);
		hl->addLayout(left, 1);
		auto *right = new QVBoxLayout();
		right->setSpacing(0);
		c.state = new QLabel(c.card);
		c.state->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
		c.size = Dim(QString(), c.card);
		c.size->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
		right->addWidget(c.state);
		right->addWidget(c.size);
		hl->addLayout(right);
		stemsLayout->addWidget(c.card);
		cards << c;
	}
	return cards[index];
}

void StemsDock::Refresh()
{
	Controller *c = Controller::Instance();
	const Session *s = c->CurrentOrLast();
	const bool running = c->Running();
	const bool stopping = c->Stopping();

	if (stopping) {
		state->setText(QStringLiteral("<b style='color:#e0a030'>●</b> %1").arg(T("Dock.State.Stopping")));
	} else if (running) {
		const double elapsed = s ? s->Elapsed() : -1.0;
		state->setText(QStringLiteral("<b style='color:#e05050'>●</b> <b>%1 %2</b><br><small>%3</small>")
				       .arg(T("Dock.State.Recording"),
					    elapsed >= 0 ? Duration(elapsed) : QStringLiteral("…"), c->Reason()));
	} else {
		state->setText(QStringLiteral("<b style='color:#808080'>●</b> %1").arg(T("Dock.State.Idle")));
	}
	toggle->setText(running ? T("Dock.Stop") : T("Dock.Start"));
	toggle->setEnabled(!stopping);

	const QLocale locale;
	const QList<StemStatus> status = s ? s->Status() : QList<StemStatus>();
	int shown = 0;
	qint64 total = 0;
	if (!status.isEmpty()) {
		stemsTitle->setText(T("Dock.Stems").arg(status.size()));
		for (const StemStatus &st : status) {
			StemCard &card = Card(shown++);
			card.icon->setText(st.isVideo ? QStringLiteral("🎬") : QStringLiteral("🎙"));
			card.name->setText(st.name);
			card.detail->setText(st.detail);
			QString stateText;
			switch (st.state) {
			case StemStatus::Waiting:
				stateText = T("Stem.Waiting");
				break;
			case StemStatus::Recording:
				stateText = T("Stem.Recording");
				if (st.isVideo && st.dropped > 0)
					stateText += QStringLiteral(" · ") + T("Stem.Dropped").arg(st.dropped);
				break;
			case StemStatus::Finishing:
				stateText = T("Stem.Finishing");
				break;
			case StemStatus::Done:
				stateText = T("Stem.Done");
				break;
			case StemStatus::Failed:
				stateText = T("Stem.Failed");
				break;
			}
			card.state->setText(stateText);
			card.state->setStyleSheet(st.state == StemStatus::Failed ? QStringLiteral("color: #e05050;")
						  : st.state == StemStatus::Recording
							  ? QStringLiteral("color: #e05050; font-weight: bold;")
							  : QString());
			card.size->setText(locale.formattedDataSize(st.bytes, 1, QLocale::DataSizeTraditionalFormat));
			SetCardActive(card.card, st.state == StemStatus::Recording);
			QString tip = QDir::toNativeSeparators(st.path);
			if (!st.error.isEmpty())
				tip += QStringLiteral("\n") + st.error;
			card.card->setToolTip(tip);
			total += st.bytes;
		}
	} else {
		/* Nothing recorded yet: what is set up */
		const Settings &set = Settings::Get();
		stemsTitle->setText(T("Dock.Configured").arg(set.audio.size()).arg(set.video.size()));
		for (const AudioStemConfig &a : set.audio) {
			StemCard &card = Card(shown++);
			card.icon->setText(QStringLiteral("🎙"));
			card.name->setText(a.source);
			card.detail->setText((a.preFader ? T("Tap.PreFader") : T("Tap.Mixer")) +
					     (a.mono ? QStringLiteral(" · ") + T("Channels.Mono") : QString()));
			card.state->setText(T("Dock.State.Idle"));
			card.state->setStyleSheet(QString());
			card.size->clear();
			SetCardActive(card.card, false);
			card.card->setToolTip(QString());
		}
		for (const VideoStemConfig &v : set.video) {
			StemCard &card = Card(shown++);
			card.icon->setText(QStringLiteral("🎬"));
			card.name->setText(v.source);
			card.detail->setText(v.format.toUpper());
			card.state->setText(T("Dock.State.Idle"));
			card.state->setStyleSheet(QString());
			card.size->clear();
			SetCardActive(card.card, false);
			card.card->setToolTip(QString());
		}
		if (shown == 0) {
			StemCard &card = Card(shown++);
			card.icon->setText(QStringLiteral("ℹ"));
			card.name->setText(T("Dock.NothingSelected"));
			card.detail->setText(T("Dock.NothingSelectedHelp"));
			card.state->clear();
			card.size->clear();
			SetCardActive(card.card, false);
		}
	}
	for (int i = 0; i < cards.size(); i++)
		cards[i].card->setVisible(i < shown);

	if (s && !status.isEmpty()) {
		summary->setText(T("Dock.Summary")
					 .arg(status.size())
					 .arg(locale.formattedDataSize(total, 1, QLocale::DataSizeTraditionalFormat)));
		summary->setToolTip(QDir::toNativeSeparators(s->Folder()));
		openFolder->setToolTip(QDir::toNativeSeparators(s->Folder()));
	} else {
		summary->clear();
	}
	summary->setVisible(!summary->text().isEmpty());

	const QString warn = VideoLoadWarning();
	warning->setText(warn);
	warning->setVisible(!warn.isEmpty());

	QStringList errs = c->LastErrors();
	for (const StemStatus &st : status) {
		if (st.state == StemStatus::Failed && !st.error.isEmpty())
			errs << st.name + QStringLiteral(": ") + st.error;
	}
	errs.removeDuplicates();
	errors->setText(errs.join(QStringLiteral("\n")));
	errors->setVisible(!errs.isEmpty());

	RefreshMarkers();
}

void StemsDock::RefreshMarkers(bool force)
{
	Controller *c = Controller::Instance();
	Session *s = c->EditableSession();
	if (s != markerSession) {
		if (markerSession)
			disconnect(markerSession, nullptr, this, nullptr);
		markerSession = s;
		if (s)
			connect(s, &Session::MarkersChanged, this, [this] { RefreshMarkers(true); });
		force = true;
	}

	const bool recording = c->Running() && !c->Stopping();
	/* Markers note a moment: they are only set while recording */
	addMarker->setEnabled(recording);
	markerKinds->setEnabled(recording);
	addMarker->setToolTip(recording ? T("Dock.MarkerAddTip") : T("Dock.MarkerNotRecording"));

	const QList<RunMarker> markers = s ? s->Markers() : QList<RunMarker>();
	QString signature;
	for (const RunMarker &m : markers)
		signature += QStringLiteral("%1|%2|%3|%4;").arg(m.id).arg(m.seconds, 0, 'f', 3).arg(m.name, m.color);
	if (!force && signature == markerSignature)
		return;
	markerSignature = signature;

	for (QFrame *f : markerCards)
		delete f;
	markerCards.clear();
	markersEmpty->setText(s ? T("Dock.MarkersEmpty") : T("Dock.MarkerNoRun"));
	markersEmpty->setVisible(markers.isEmpty());

	for (const RunMarker &m : markers) {
		QFrame *card = MakeCard(this);
		auto *hl = new QHBoxLayout(card);
		hl->setContentsMargins(10, 4, 6, 4);
		hl->setSpacing(8);
		auto *dot = new QLabel(card);
		dot->setFixedSize(12, 12);
		dot->setStyleSheet(DotStyle(m.color.isEmpty() ? QStringLiteral("#D92E45") : m.color));
		hl->addWidget(dot);
		auto *time = new QLabel(FormatMarkerTime(m.seconds), card);
		time->setStyleSheet(QStringLiteral("font-family: Consolas, monospace;"));
		hl->addWidget(time);
		auto *name = new QLabel(m.name, card);
		hl->addWidget(name, 1);
		auto *edit = new QToolButton(card);
		edit->setIcon(PencilIcon(palette().color(QPalette::WindowText)));
		edit->setToolTip(T("Dock.MarkerEdit"));
		edit->setAutoRaise(true);
		hl->addWidget(edit);
		markersLayout->addWidget(card);
		markerCards << card;

		const int id = m.id;
		connect(edit, &QToolButton::clicked, this, [this, id] { EditMarker(id); });
	}
}

void StemsDock::UpdateAddMenu()
{
	QMenu *menu = markerKinds->menu();
	menu->clear();
	const Settings &s = Settings::Get();
	for (const MarkerPreset &p : s.markerPresets) {
		QPixmap swatch(12, 12);
		swatch.fill(QColor(p.color));
		QAction *a = menu->addAction(QIcon(swatch), p.name);
		const QString id = p.id;
		connect(a, &QAction::triggered, this, [this, id] { AddMarkerFromPreset(id); });
	}
	if (!s.markerPresets.isEmpty())
		menu->addSeparator();
	QAction *custom = menu->addAction(T("Dock.MarkerCustom"));
	connect(custom, &QAction::triggered, this, [this] { NewMarkerDialog(QString()); });
}

void StemsDock::AddMarkerClicked()
{
	const Settings &s = Settings::Get();
	AddMarkerFromPreset(s.markerPresets.isEmpty() ? QString() : s.markerPresets.first().id);
}

void StemsDock::AddMarkerFromPreset(const QString &presetId)
{
	Controller *c = Controller::Instance();
	if (c->Running() && !c->Stopping())
		c->AddMarker(os_gettime_ns(), presetId);
}

void StemsDock::NewMarkerDialog(const QString &)
{
	/* The moment is the click; the name is asked afterwards */
	Controller *c = Controller::Instance();
	if (!c->Running() || c->Stopping())
		return;
	const uint64_t ts = os_gettime_ns();
	bool ok = false;
	const QString name = QInputDialog::getText(this, T("Dock.MarkerNewTitle"), T("Dock.MarkerName"),
						   QLineEdit::Normal, T("Dock.MarkerDefaultName"), &ok)
				     .trimmed();
	if (ok && !name.isEmpty())
		c->AddMarker(ts, name);
}

void StemsDock::EditMarker(int id)
{
	/* Only the name: time and colour stay as they were set */
	Session *s = Controller::Instance()->EditableSession();
	if (!s)
		return;
	for (const RunMarker &m : s->Markers()) {
		if (m.id != id)
			continue;
		bool ok = false;
		const QString name = QInputDialog::getText(this, T("Dock.MarkerEditTitle"), T("Dock.MarkerName"),
							   QLineEdit::Normal, m.name, &ok)
					     .trimmed();
		if (!ok || name.isEmpty() || name == m.name)
			return;
		if (Session *run = Controller::Instance()->EditableSession())
			run->UpdateMarker(id, m.seconds, name, m.color);
		return;
	}
}
