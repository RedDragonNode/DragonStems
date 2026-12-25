/*
DragonStems - records single sources of OBS Studio into separate files
Copyright (C) 2026 RedDragonNode

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.
*/

#include "settings-dialog.hpp"
#include "controller.hpp"
#include "properties-view.hpp"
#include "stems-dock.hpp"
#include "ui-style.hpp"

#include <obs-module.h>
#include <plugin-support.h>

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

static QString T(const char *key)
{
	return QString::fromUtf8(obs_module_text(key));
}

SettingsDialog::SettingsDialog(QWidget *parent) : QDialog(parent)
{
	setWindowTitle(T("Settings.Title"));
	setStyleSheet(CardStyleSheet());
	resize(960, 740);

	auto *layout = new QVBoxLayout(this);
	auto *tabs = new QTabWidget(this);
	tabs->addTab(BuildGeneral(), T("Settings.Tab.General"));
	tabs->addTab(BuildAudio(), T("Settings.Tab.Audio"));
	tabs->addTab(BuildVideo(), T("Settings.Tab.Video"));
	tabs->addTab(BuildMarkers(), T("Settings.Tab.Markers"));
	layout->addWidget(tabs, 1);

	runningNote = new QLabel(T("Settings.RunningNote"), this);
	runningNote->setWordWrap(true);
	runningNote->setStyleSheet(QStringLiteral("color: #e0a030;"));
	layout->addWidget(runningNote);

	auto *buttons =
		new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Apply, this);
	connect(buttons, &QDialogButtonBox::accepted, this, [this] {
		Apply();
		accept();
	});
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	connect(buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked, this, &SettingsDialog::Apply);
	layout->addWidget(buttons);

	auto *footer = new QLabel(T("Footer.Copyright").arg(QString::fromUtf8(PLUGIN_VERSION)), this);
	footer->setEnabled(false);
	footer->setAlignment(Qt::AlignCenter);
	layout->addWidget(footer);

	Reload();
}

QWidget *SettingsDialog::BuildGeneral()
{
	auto *page = new QWidget(this);
	auto *layout = new QVBoxLayout(page);

	auto *files = new QGroupBox(T("Settings.Files"), page);
	auto *form = new QFormLayout(files);
	auto *dirRow = new QHBoxLayout();
	outputDir = new QLineEdit(files);
	auto *browse = new QPushButton(T("Settings.Browse"), files);
	dirRow->addWidget(outputDir, 1);
	dirRow->addWidget(browse);
	form->addRow(T("Settings.OutputDir"), dirRow);
	runFolder = new QLineEdit(files);
	form->addRow(T("Settings.RunFolder"), runFolder);
	filePattern = new QLineEdit(files);
	form->addRow(T("Settings.FilePattern"), filePattern);
	auto *help = new QLabel(T("Settings.PatternHelp"), files);
	help->setWordWrap(true);
	help->setEnabled(false);
	form->addRow(QString(), help);
	layout->addWidget(files);
	connect(browse, &QPushButton::clicked, this, [this] {
		const QString start = outputDir->text().isEmpty() ? Settings::Get().EffectiveOutputDir()
								  : outputDir->text();
		const QString dir = QFileDialog::getExistingDirectory(this, T("Settings.OutputDir"), start);
		if (!dir.isEmpty())
			outputDir->setText(QDir::toNativeSeparators(dir));
	});

	auto *start = new QGroupBox(T("Settings.Start"), page);
	auto *sl = new QVBoxLayout(start);
	withRecording = new QCheckBox(T("Settings.WithRecording"), start);
	withStreaming = new QCheckBox(T("Settings.WithStreaming"), start);
	withDragonCast = new QCheckBox(T("Settings.WithDragonCast"), start);
	sl->addWidget(withRecording);
	sl->addWidget(withStreaming);
	sl->addWidget(withDragonCast);
	if (!Controller::DragonCastLoaded()) {
		withDragonCast->setEnabled(false);
		withDragonCast->setToolTip(T("Settings.DragonCastMissing"));
	}
	auto *manual = new QLabel(T("Settings.ManualHelp"), start);
	manual->setWordWrap(true);
	manual->setEnabled(false);
	sl->addWidget(manual);
	layout->addWidget(start);

	auto *audio = new QGroupBox(T("Settings.AudioFormat"), page);
	auto *af = new QFormLayout(audio);
	audioFormat = new QComboBox(audio);
	audioFormat->addItem(QStringLiteral("WAV 16 bit"), (int)AudioFormat::Wav16);
	audioFormat->addItem(QStringLiteral("WAV 24 bit"), (int)AudioFormat::Wav24);
	audioFormat->addItem(QStringLiteral("WAV 32 bit float"), (int)AudioFormat::Wav32f);
	audioFormat->addItem(QStringLiteral("FLAC 16 bit"), (int)AudioFormat::Flac16);
	audioFormat->addItem(QStringLiteral("FLAC 24 bit"), (int)AudioFormat::Flac24);
	audioFormat->addItem(QStringLiteral("MP3"), (int)AudioFormat::Mp3);
	audioFormat->addItem(QStringLiteral("AAC (.m4a)"), (int)AudioFormat::Aac);
	audioFormat->addItem(QStringLiteral("Opus (.opus)"), (int)AudioFormat::Opus);
	af->addRow(T("Settings.Format"), audioFormat);
	bitrate = new QSpinBox(audio);
	bitrate->setRange(32, 512);
	bitrate->setSingleStep(32);
	bitrate->setSuffix(QStringLiteral(" kbit/s"));
	af->addRow(T("Settings.Bitrate"), bitrate);
	auto *wavHelp = new QLabel(T("Settings.WavHelp"), audio);
	wavHelp->setWordWrap(true);
	wavHelp->setEnabled(false);
	af->addRow(QString(), wavHelp);
	layout->addWidget(audio);
	connect(audioFormat, &QComboBox::currentIndexChanged, this, &SettingsDialog::UpdateLossy);

	layout->addStretch(1);
	return page;
}

QWidget *SettingsDialog::BuildLists(CardLists &lists, QWidget *parent)
{
	lists.tabs = new QTabWidget(parent);
	auto makeList = [&](QVBoxLayout *&layout, QLabel *&empty, const QString &emptyText) {
		auto *scroll = new QScrollArea(lists.tabs);
		scroll->setWidgetResizable(true);
		scroll->setFrameShape(QFrame::NoFrame);
		auto *inner = new QWidget(scroll);
		inner->setObjectName(QStringLiteral("dsListBody"));
		layout = new QVBoxLayout(inner);
		layout->setContentsMargins(4, 6, 8, 6);
		layout->setSpacing(6);
		empty = new QLabel(emptyText, inner);
		empty->setObjectName(QStringLiteral("dsDim"));
		empty->setAlignment(Qt::AlignCenter);
		empty->setWordWrap(true);
		layout->addWidget(empty);
		layout->addStretch(1);
		scroll->setWidget(inner);
		return scroll;
	};
	lists.tabs->addTab(makeList(lists.active, lists.activeEmpty, T("Settings.ActiveEmpty")), QString());
	lists.tabs->addTab(makeList(lists.inactive, lists.inactiveEmpty, T("Settings.InactiveEmpty")), QString());
	UpdateCounts(lists);
	return lists.tabs;
}

void SettingsDialog::PlaceCard(CardLists &lists, QFrame *card, bool active)
{
	SetCardActive(card, active);
	QVBoxLayout *target = active ? lists.active : lists.inactive;
	QVBoxLayout *other = active ? lists.inactive : lists.active;
	other->removeWidget(card);
	target->removeWidget(card);
	/* Keep the order of OBS: before the first card with a larger index,
	 * the empty note and the stretch stay last */
	const int order = card->property("order").toInt();
	int at = 0;
	for (; at < target->count(); at++) {
		QWidget *w = target->itemAt(at)->widget();
		if (!w || !w->property("order").isValid() || w->property("order").toInt() > order)
			break;
	}
	target->insertWidget(at, card);
	card->setParent(target->parentWidget());
	card->show();
}

void SettingsDialog::UpdateCounts(CardLists &lists)
{
	auto count = [](QVBoxLayout *layout) {
		int n = 0;
		for (int i = 0; i < layout->count(); i++) {
			QWidget *w = layout->itemAt(i)->widget();
			n += w && w->property("order").isValid() ? 1 : 0;
		}
		return n;
	};
	const int active = count(lists.active), inactive = count(lists.inactive);
	lists.tabs->setTabText(0, T("Settings.Active").arg(active));
	lists.tabs->setTabText(1, T("Settings.Inactive").arg(inactive));
	lists.activeEmpty->setVisible(active == 0);
	lists.inactiveEmpty->setVisible(inactive == 0);
}

QWidget *SettingsDialog::BuildAudio()
{
	auto *page = new QWidget(this);
	auto *layout = new QVBoxLayout(page);
	auto *help = new QLabel(T("Settings.AudioHelp"), page);
	help->setWordWrap(true);
	layout->addWidget(help);
	layout->addWidget(BuildLists(audioLists, page), 1);
	return page;
}

QWidget *SettingsDialog::BuildVideo()
{
	auto *page = new QWidget(this);
	auto *layout = new QVBoxLayout(page);
	auto *help = new QLabel(T("Settings.VideoHelp"), page);
	help->setWordWrap(true);
	layout->addWidget(help);
	layout->addWidget(BuildLists(videoLists, page), 1);

	auto *warnRow = new QHBoxLayout();
	videoWarning = new QLabel(page);
	videoWarning->setWordWrap(true);
	videoWarning->setStyleSheet(QStringLiteral("color: #e0a030;"));
	warnRow->addWidget(videoWarning, 1);
	warnRow->addWidget(new QLabel(T("Settings.WarnCount"), page));
	warnCount = new QSpinBox(page);
	warnCount->setRange(1, 64);
	warnRow->addWidget(warnCount);
	layout->addLayout(warnRow);
	auto *loadHelp = new QLabel(T("Settings.LoadHelp"), page);
	loadHelp->setWordWrap(true);
	loadHelp->setEnabled(false);
	layout->addWidget(loadHelp);
	connect(warnCount, &QSpinBox::valueChanged, this, &SettingsDialog::UpdateWarning);
	return page;
}

QWidget *SettingsDialog::BuildMarkers()
{
	auto *page = new QWidget(this);
	auto *layout = new QVBoxLayout(page);
	auto *help = new QLabel(T("Settings.MarkerHelp"), page);
	help->setWordWrap(true);
	layout->addWidget(help);

	auto *presets = new QGroupBox(T("Settings.MarkerPresets"), page);
	auto *pl = new QVBoxLayout(presets);
	auto *scroll = new QScrollArea(presets);
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	auto *inner = new QWidget(scroll);
	inner->setObjectName(QStringLiteral("dsListBody"));
	presetList = new QVBoxLayout(inner);
	presetList->setContentsMargins(4, 6, 8, 6);
	presetList->setSpacing(6);
	presetList->addStretch(1);
	scroll->setWidget(inner);
	pl->addWidget(scroll, 1);
	auto *addRow = new QHBoxLayout();
	auto *add = new QPushButton(T("Settings.MarkerAdd"), presets);
	addRow->addWidget(add);
	addRow->addStretch(1);
	pl->addLayout(addRow);
	layout->addWidget(presets, 1);
	connect(add, &QPushButton::clicked, this, [this] {
		static const char *colors[] = {"#D92E45", "#E0A030", "#3BA55D", "#3D8BFD", "#9B59D0", "#E67E22"};
		MarkerPreset p;
		p.id = NewMarkerPresetId();
		p.name = T("Settings.MarkerNew");
		p.color = QString::fromLatin1(colors[presetRows.size() % 6]);
		AddPresetRow(p);
		presetRows.last().name->setFocus();
		presetRows.last().name->selectAll();
	});

	auto *files = new QGroupBox(T("Settings.MarkerFiles"), page);
	auto *fl = new QVBoxLayout(files);
	wavCue = new QCheckBox(T("Settings.MarkerWavCue"), files);
	fl->addWidget(wavCue);
	auto *filesHelp = new QLabel(T("Settings.MarkerFilesHelp"), files);
	filesHelp->setWordWrap(true);
	filesHelp->setEnabled(false);
	fl->addWidget(filesHelp);
	layout->addWidget(files);

	auto *remote = new QGroupBox(T("Settings.MarkerRemote"), page);
	auto *rl = new QVBoxLayout(remote);
	auto *remoteHelp = new QLabel(T("Settings.MarkerRemoteHelp"), remote);
	remoteHelp->setWordWrap(true);
	remoteHelp->setTextInteractionFlags(Qt::TextSelectableByMouse);
	rl->addWidget(remoteHelp);
	layout->addWidget(remote);
	return page;
}

void SettingsDialog::SetPresetColor(PresetRow &row, const QString &color)
{
	row.color = QColor(color).isValid() ? QColor(color).name().toUpper() : QStringLiteral("#D92E45");
	row.colorButton->setIcon(SwatchIcon(row.color));
}

void SettingsDialog::AddPresetRow(const MarkerPreset &preset)
{
	PresetRow row;
	row.id = preset.id;
	row.card = MakeCard(presetList->parentWidget());
	auto *hl = new QHBoxLayout(row.card);
	hl->setContentsMargins(10, 6, 10, 6);
	row.colorButton = new QPushButton(row.card);
	row.colorButton->setIconSize(QSize(16, 16));
	row.colorButton->setCursor(Qt::PointingHandCursor);
	row.colorButton->setToolTip(T("Settings.MarkerColor"));
	hl->addWidget(row.colorButton);
	row.name = new QLineEdit(preset.name, row.card);
	row.name->setMaxLength(60);
	hl->addWidget(row.name, 1);
	auto *hotkey = new QLabel(QStringLiteral("dragonstems.marker.") + preset.id, row.card);
	hotkey->setObjectName(QStringLiteral("dsDim"));
	hotkey->setTextInteractionFlags(Qt::TextSelectableByMouse);
	hotkey->setToolTip(T("Settings.MarkerHotkeyName"));
	hl->addWidget(hotkey);
	auto *remove = new QPushButton(T("Settings.MarkerRemove"), row.card);
	hl->addWidget(remove);
	presetList->insertWidget(presetList->count() - 1, row.card);
	presetRows << row;
	SetPresetColor(presetRows.last(), preset.color);

	QFrame *card = row.card;
	connect(row.colorButton, &QPushButton::clicked, this, [this, card] {
		for (PresetRow &r : presetRows) {
			if (r.card != card)
				continue;
			const QColor c = QColorDialog::getColor(QColor(r.color), this, T("Settings.MarkerColor"));
			if (c.isValid())
				SetPresetColor(r, c.name());
		}
	});
	connect(remove, &QPushButton::clicked, this, [this, card] {
		for (int i = 0; i < presetRows.size(); i++) {
			if (presetRows[i].card == card) {
				presetRows.removeAt(i);
				break;
			}
		}
		card->deleteLater();
	});
}

void SettingsDialog::FillPresets()
{
	for (PresetRow &r : presetRows)
		delete r.card;
	presetRows.clear();
	for (const MarkerPreset &p : working.markerPresets)
		AddPresetRow(p);
}

void SettingsDialog::Reload()
{
	working = Settings::Get();
	outputDir->setText(QDir::toNativeSeparators(working.outputDir));
	outputDir->setPlaceholderText(
		T("Settings.OutputDirDefault").arg(QDir::toNativeSeparators(Settings().EffectiveOutputDir())));
	runFolder->setText(working.runFolderPattern);
	filePattern->setText(working.filePattern);
	withRecording->setChecked(working.withRecording);
	withStreaming->setChecked(working.withStreaming);
	withDragonCast->setChecked(working.withDragonCast);
	audioFormat->setCurrentIndex(std::max(0, audioFormat->findData((int)working.audioFormat)));
	bitrate->setValue(working.lossyBitrate);
	warnCount->setValue(working.videoWarnCount);
	wavCue->setChecked(working.wavCueMarkers);
	UpdateLossy();
	FillAudio();
	FillVideo();
	FillPresets();
	runningNote->setVisible(Controller::Instance()->Running());
}

void SettingsDialog::UpdateLossy()
{
	bitrate->setEnabled(AudioFormatLossy((AudioFormat)audioFormat->currentData().toInt()));
}

/* A dim caption in front of a control inside a card */
static QLabel *Caption(const QString &text, QWidget *parent)
{
	auto *label = new QLabel(text, parent);
	label->setObjectName(QStringLiteral("dsDim"));
	return label;
}

void SettingsDialog::FillAudio()
{
	for (AudioRow &r : audioRows)
		delete r.card;
	audioRows.clear();
	audioCandidates = AudioCandidates();
	for (int i = 0; i < audioCandidates.size(); i++) {
		const AudioCandidate &c = audioCandidates[i];
		const AudioStemConfig *cfg = nullptr;
		for (const AudioStemConfig &a : working.audio) {
			if (a.source == c.name)
				cfg = &a;
		}

		AudioRow row;
		row.candidate = i;
		row.card = MakeCard(this);
		row.card->setProperty("order", i);
		auto *hl = new QHBoxLayout(row.card);
		hl->setContentsMargins(10, 6, 10, 6);
		hl->setSpacing(8);
		row.check = new QCheckBox(c.name, row.card);
		row.check->setChecked(cfg != nullptr);
		hl->addWidget(row.check);
		hl->addWidget(Caption(c.type, row.card));
		hl->addStretch(1);

		hl->addWidget(Caption(T("Settings.Col.Tap"), row.card));
		row.tap = new QComboBox(row.card);
		row.tap->addItem(T("Tap.PreFader"), true);
		row.tap->addItem(T("Tap.Mixer"), false);
		row.tap->setToolTip(T("Tap.Help"));
		row.tap->setCurrentIndex(cfg && !cfg->preFader ? 1 : 0);
		row.tap->setFixedWidth(170);
		hl->addWidget(row.tap);

		hl->addSpacing(6);
		hl->addWidget(Caption(T("Settings.Col.Channels"), row.card));
		row.channels = new QComboBox(row.card);
		row.channels->addItem(T("Channels.AsObs"), false);
		row.channels->addItem(T("Channels.Mono"), true);
		row.channels->setCurrentIndex(cfg && cfg->mono ? 1 : 0);
		row.channels->setFixedWidth(120);
		hl->addWidget(row.channels);

		audioRows << row;
		PlaceCard(audioLists, row.card, cfg != nullptr);
		QFrame *card = row.card;
		connect(row.check, &QCheckBox::toggled, this, [this, card](bool on) {
			/* After the click: the card moves to the other list */
			QTimer::singleShot(0, this, [this, card, on] {
				PlaceCard(audioLists, card, on);
				UpdateCounts(audioLists);
			});
		});
	}
	UpdateCounts(audioLists);
}

void SettingsDialog::FillVideo()
{
	for (VideoRow &r : videoRows)
		delete r.card;
	videoRows.clear();
	videoCandidates = VideoCandidates();
	const auto encoders = VideoEncoders();

	for (int i = 0; i < videoCandidates.size(); i++) {
		const VideoCandidate &c = videoCandidates[i];
		VideoStemConfig cfg = c.ToConfig();
		bool selected = false;
		for (const VideoStemConfig &v : working.video) {
			if (v.Key() == cfg.Key()) {
				cfg = v;
				selected = true;
			}
		}

		VideoRow row;
		row.candidate = i;
		row.encoderSettings = cfg.encoderSettings;
		row.card = MakeCard(this);
		row.card->setProperty("order", i);
		auto *vl = new QVBoxLayout(row.card);
		vl->setContentsMargins(10, 6, 10, 8);
		vl->setSpacing(6);

		auto *top = new QHBoxLayout();
		row.check = new QCheckBox(c.label, row.card);
		row.check->setChecked(selected);
		top->addWidget(row.check);
		top->addWidget(Caption(c.group, row.card));
		top->addStretch(1);
		top->addWidget(Caption(c.width && c.height ? QStringLiteral("%1 × %2").arg(c.width).arg(c.height)
							   : QStringLiteral("–"),
				       row.card));
		auto *edit = new QPushButton(T("Settings.EncoderSettings"), row.card);
		top->addWidget(edit);
		vl->addLayout(top);

		auto *bottom = new QHBoxLayout();
		bottom->setSpacing(8);
		bottom->addWidget(Caption(T("Settings.Col.Encoder"), row.card));
		row.encoder = new QComboBox(row.card);
		for (const auto &e : encoders)
			row.encoder->addItem(e.second, e.first);
		row.encoder->setCurrentIndex(std::max(0, row.encoder->findData(cfg.encoder)));
		bottom->addWidget(row.encoder, 2);

		bottom->addSpacing(6);
		bottom->addWidget(Caption(T("Settings.Col.Format"), row.card));
		row.format = new QComboBox(row.card);
		row.format->addItem(QStringLiteral("MKV"), QStringLiteral("mkv"));
		row.format->addItem(QStringLiteral("MP4"), QStringLiteral("mp4"));
		row.format->addItem(QStringLiteral("MOV"), QStringLiteral("mov"));
		row.format->setCurrentIndex(std::max(0, row.format->findData(cfg.format)));
		row.format->setFixedWidth(90);
		bottom->addWidget(row.format);

		bottom->addSpacing(6);
		bottom->addWidget(Caption(T("Settings.Col.Audio"), row.card));
		row.audio = new QComboBox(row.card);
		row.audio->addItem(T("VideoAudio.None"), (int)VideoAudio::None);
		if (!c.isScene && c.hasAudio) {
			row.audio->addItem(T("VideoAudio.SourcePre"), (int)VideoAudio::Source * 10 + 1);
			row.audio->addItem(T("VideoAudio.SourceMixer"), (int)VideoAudio::Source * 10);
		}
		row.audio->addItem(T("VideoAudio.Mix"), (int)VideoAudio::Mix * 10);
		const int want = cfg.audio == VideoAudio::None ? 0
				 : cfg.audio == VideoAudio::Mix
					 ? (int)VideoAudio::Mix * 10
					 : (int)VideoAudio::Source * 10 + (cfg.audioPreFader ? 1 : 0);
		row.audio->setCurrentIndex(std::max(0, row.audio->findData(want)));
		bottom->addWidget(row.audio, 3);
		auto *bottomWidget = new QWidget(row.card);
		bottom->setContentsMargins(0, 0, 0, 0);
		bottomWidget->setLayout(bottom);
		vl->addWidget(bottomWidget);
		/* Inactive cards stay compact: the settings show once ticked */
		bottomWidget->setVisible(selected);
		edit->setVisible(selected);

		videoRows << row;
		PlaceCard(videoLists, row.card, selected);
		QFrame *card = row.card;
		QComboBox *enc = row.encoder;
		connect(enc, &QComboBox::currentIndexChanged, this, [this, card, enc] {
			for (VideoRow &r : videoRows) {
				if (r.card == card)
					r.encoderSettings = DefaultEncoderSettings(enc->currentData().toString());
			}
			UpdateWarning();
		});
		connect(edit, &QPushButton::clicked, this, [this, card] {
			for (int r = 0; r < videoRows.size(); r++) {
				if (videoRows[r].card == card)
					EditEncoder(r);
			}
		});
		connect(row.check, &QCheckBox::toggled, this, [this, card, bottomWidget, edit](bool on) {
			bottomWidget->setVisible(on);
			edit->setVisible(on);
			QTimer::singleShot(0, this, [this, card, on] {
				PlaceCard(videoLists, card, on);
				UpdateCounts(videoLists);
				UpdateWarning();
			});
		});
	}
	UpdateCounts(videoLists);
	UpdateWarning();
}

void SettingsDialog::EditEncoder(int row)
{
	QComboBox *enc = videoRows[row].encoder;
	const QByteArray id = enc->currentData().toString().toUtf8();
	obs_properties_t *props = obs_get_encoder_properties(id.constData());
	if (!props)
		return;

	obs_data_t *defaults = obs_encoder_defaults(id.constData());
	obs_data_t *settings = obs_data_create();
	obs_data_apply(settings, defaults);
	obs_data_t *stored = obs_data_create_from_json(videoRows[row].encoderSettings.toUtf8().constData());
	if (stored)
		obs_data_apply(settings, stored);
	obs_data_release(stored);
	obs_data_release(defaults);

	QDialog dialog(this);
	dialog.setWindowTitle(T("Settings.EncoderTitle").arg(enc->currentText()));
	dialog.resize(520, 560);
	auto *layout = new QVBoxLayout(&dialog);
	auto *scroll = new QScrollArea(&dialog);
	scroll->setWidgetResizable(true);
	auto *view = new PropertiesView(props, settings, scroll);
	scroll->setWidget(view);
	layout->addWidget(scroll, 1);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
	connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	layout->addWidget(buttons);

	if (dialog.exec() == QDialog::Accepted)
		videoRows[row].encoderSettings = QString::fromUtf8(obs_data_get_json(view->Settings()));
	obs_data_release(settings);
}

Settings SettingsDialog::Collect() const
{
	Settings s = working;
	s.outputDir = QDir::fromNativeSeparators(outputDir->text().trimmed());
	s.runFolderPattern = runFolder->text().trimmed().isEmpty() ? Settings().runFolderPattern
								   : runFolder->text().trimmed();
	s.filePattern = filePattern->text().trimmed().isEmpty() ? Settings().filePattern
								: filePattern->text().trimmed();
	s.withRecording = withRecording->isChecked();
	s.withStreaming = withStreaming->isChecked();
	s.withDragonCast = withDragonCast->isChecked();
	s.audioFormat = (AudioFormat)audioFormat->currentData().toInt();
	s.lossyBitrate = bitrate->value();
	s.videoWarnCount = warnCount->value();
	s.wavCueMarkers = wavCue->isChecked();

	/* Entries of sources that are not in this scene collection stay */
	QList<AudioStemConfig> audio;
	QStringList shownAudio;
	for (const AudioRow &row : audioRows) {
		const AudioCandidate &c = audioCandidates[row.candidate];
		shownAudio << c.name;
		if (!row.check->isChecked())
			continue;
		AudioStemConfig a;
		a.source = c.name;
		a.preFader = row.tap->currentData().toBool();
		a.mono = row.channels->currentData().toBool();
		audio << a;
	}
	for (const AudioStemConfig &a : working.audio) {
		if (!shownAudio.contains(a.source))
			audio << a;
	}
	s.audio = audio;

	QList<VideoStemConfig> video;
	QStringList shownVideo;
	for (const VideoRow &row : videoRows) {
		VideoStemConfig v = videoCandidates[row.candidate].ToConfig();
		shownVideo << v.Key();
		if (!row.check->isChecked())
			continue;
		v.encoder = row.encoder->currentData().toString();
		v.encoderSettings = row.encoderSettings;
		v.format = row.format->currentData().toString();
		const int a = row.audio->currentData().toInt();
		v.audio = a == 0 ? VideoAudio::None : (VideoAudio)(a / 10);
		v.audioPreFader = (a % 10) == 1;
		video << v;
	}
	for (const VideoStemConfig &v : working.video) {
		if (!shownVideo.contains(v.Key()))
			video << v;
	}
	s.video = video;

	QList<MarkerPreset> presets;
	for (const PresetRow &row : presetRows) {
		const QString name = row.name->text().trimmed();
		if (!name.isEmpty())
			presets << MarkerPreset{row.id, name, row.color};
	}
	s.markerPresets = presets;
	return s;
}

void SettingsDialog::UpdateWarning()
{
	if (!videoWarning)
		return;
	int count = 0, nvenc = 0;
	for (const VideoRow &row : videoRows) {
		if (!row.check->isChecked())
			continue;
		count++;
		if (IsNvencEncoder(row.encoder->currentData().toString()))
			nvenc++;
	}
	QStringList lines;
	lines << T("Settings.VideoCount").arg(count);
	if (count >= warnCount->value())
		lines << T("Warning.VideoCount").arg(count);
	if (nvenc > 0 && nvenc + 2 > 8)
		lines << T("Warning.Nvenc").arg(nvenc);
	videoWarning->setText(lines.join(QStringLiteral("\n")));
}

void SettingsDialog::Apply()
{
	working = Collect();
	Settings::Get() = working;
	Settings::Get().Save();
	Controller::Instance()->SettingsChanged();
}
