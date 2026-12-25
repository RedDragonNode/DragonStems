/*
DragonStems - records single sources of OBS Studio into separate files
Copyright (C) 2026 RedDragonNode

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.
*/

#include "session.hpp"
#include "audio-stem-writer.hpp"
#include "audio-tap.hpp"
#include "video-stem-recorder.hpp"

#include <obs-module.h>
#include <plugin-support.h>
#include <util/platform.h>

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QThread>
#include <algorithm>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

/* Give up waiting for the encoders' first frame after this long */
static constexpr uint64_t kStartTimeoutNs = 10000000000ULL;

static QString T(const char *key)
{
	return QString::fromUtf8(obs_module_text(key));
}

/* Current size of a file that may still be open for writing. Windows
 * updates the size in the folder listing only now and then, so ask the
 * file itself. */
static qint64 FileSize(const QString &path)
{
#ifdef _WIN32
	HANDLE h = CreateFileW(reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(path).utf16()),
			       FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
			       OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (h == INVALID_HANDLE_VALUE)
		return 0;
	LARGE_INTEGER size = {};
	const bool ok = GetFileSizeEx(h, &size);
	CloseHandle(h);
	return ok ? (qint64)size.QuadPart : 0;
#else
	return QFileInfo(path).size();
#endif
}

static QString SafeName(QString name)
{
	name.remove(QRegularExpression(QStringLiteral("[%/\\\\:*?\"<>|\\x00-\\x1f]")));
	name = name.trimmed();
	while (name.endsWith(QLatin1Char('.')))
		name.chop(1);
	return name.isEmpty() ? QStringLiteral("Stem") : name;
}

static QString Formatted(const QString &pattern)
{
	char *s = os_generate_formatted_filename("x", true, pattern.toUtf8().constData());
	QString result = QString::fromUtf8(s ? s : "");
	bfree(s);
	if (result.endsWith(QLatin1String(".x")))
		result.chop(2);
	return result;
}

static QString AudioDetail(AudioFormat format, int bitrate)
{
	switch (format) {
	case AudioFormat::Wav16:
		return QStringLiteral("WAV 16 bit");
	case AudioFormat::Wav24:
		return QStringLiteral("WAV 24 bit");
	case AudioFormat::Wav32f:
		return QStringLiteral("WAV 32 bit float");
	case AudioFormat::Flac16:
		return QStringLiteral("FLAC 16 bit");
	case AudioFormat::Flac24:
		return QStringLiteral("FLAC 24 bit");
	case AudioFormat::Mp3:
		return QStringLiteral("MP3 %1 kbit/s").arg(bitrate);
	case AudioFormat::Aac:
		return QStringLiteral("AAC %1 kbit/s").arg(bitrate);
	case AudioFormat::Opus:
		return QStringLiteral("Opus %1 kbit/s").arg(bitrate);
	}
	return QString();
}

static QString VideoName(const VideoStemConfig &c)
{
	if (c.kind == VideoKind::Canvas || c.kind == VideoKind::CanvasScene) {
		obs_canvas_t *canvas = obs_get_canvas_by_uuid(c.canvasUuid.toUtf8().constData());
		const QString canvasName = canvas ? QString::fromUtf8(obs_canvas_get_name(canvas)) : c.source;
		obs_canvas_release(canvas);
		if (c.kind == VideoKind::Canvas)
			return canvasName;
		return c.source + QStringLiteral(" (") + canvasName + QStringLiteral(")");
	}
	return c.source;
}

Session::Session(const Settings &s, QObject *parent) : QObject(parent), settings(s)
{
	timer.setInterval(100);
	connect(&timer, &QTimer::timeout, this, &Session::Poll);
}

Session::~Session()
{
	if (!finished)
		StopNow();
	if (!released)
		Release();
}

QString Session::UniquePath(const QString &name, const QString &ext)
{
	QString pattern = settings.filePattern;
	pattern.replace(QStringLiteral("{source}"), SafeName(name));
	QString base = SafeName(Formatted(pattern));
	QString candidate = base + QStringLiteral(".") + ext;
	for (int n = 2; usedNames.contains(candidate, Qt::CaseInsensitive); n++)
		candidate = QStringLiteral("%1 (%2).%3").arg(base).arg(n).arg(ext);
	usedNames << candidate;
	return folder + QStringLiteral("/") + candidate;
}

bool Session::Start()
{
	startRequested = os_gettime_ns();

	/* Folder of this run */
	const QString root = settings.EffectiveOutputDir();
	QString runName = SafeName(Formatted(settings.runFolderPattern));
	folder = root + QStringLiteral("/") + runName;
	for (int n = 2; QFileInfo::exists(folder); n++)
		folder = QStringLiteral("%1/%2 (%3)").arg(root, runName).arg(n);
	if (!QDir().mkpath(folder)) {
		errors << T("Error.Folder").arg(QDir::toNativeSeparators(folder));
		return false;
	}

	/* Audio stems: taps and writers first, they buffer until the start */
	struct obs_audio_info oai = {};
	obs_get_audio_info(&oai);
	int index = 0;
	for (const AudioStemConfig &c : settings.audio) {
		obs_source_t *source = obs_get_source_by_name(c.source.toUtf8().constData());
		if (!source)
			continue; /* not in this scene collection */
		AudioStem stem;
		stem.config = c;
		stem.path = UniquePath(c.source, AudioFormatExtension(settings.audioFormat));
		const std::string tapName = "dragonstems-stem-" + std::to_string(index++);
		stem.tap.reset(SourceAudioTap::Create(source, tapName.c_str(),
						      c.preFader ? TapPoint::PreFader : TapPoint::Mixer));
		obs_source_release(source);
		if (!stem.tap) {
			errors << T("Error.AudioTap").arg(c.source);
			continue;
		}
		stem.writer = std::make_unique<AudioStemWriter>(stem.path.toUtf8().constData(), settings.audioFormat,
								settings.lossyBitrate, stem.tap->Channels(),
								stem.tap->SampleRate(), c.mono);
		if (!stem.writer->Open()) {
			errors << QStringLiteral("%1: %2").arg(c.source, QString::fromStdString(stem.writer->Error()));
			audio.push_back(std::move(stem));
			continue;
		}
		stem.writer->Connect(stem.tap->Audio());
		if (AudioFormatExtension(settings.audioFormat) == QLatin1String("wav"))
			wavTargets.push_back({stem.path, stem.tap->SampleRate()});
		audio.push_back(std::move(stem));
	}

	/* Video stems: one encoder group, so they start on the same frame */
	if (!settings.video.isEmpty())
		group = obs_encoder_group_create();
	index = 0;
	for (const VideoStemConfig &c : settings.video) {
		VideoStem stem;
		stem.config = c;
		stem.name = VideoName(c);
		stem.path = UniquePath(stem.name, c.format);
		std::string error;
		stem.recorder = VideoStemRecorder::Create(c, stem.path.toUtf8().constData(), index++, group, error);
		if (!stem.recorder) {
			if (error == "source not found" || error == "canvas not found")
				continue; /* not in this scene collection */
			obs_log(LOG_WARNING, "Video stem '%s' could not be set up: %s", stem.name.toUtf8().constData(),
				error.c_str());
			stem.startError = QString::fromStdString(error);
			errors << QStringLiteral("%1: %2").arg(stem.name, stem.startError);
		}
		video.push_back(std::move(stem));
	}

	bool videoOk = true;
	for (VideoStem &v : video) {
		if (!v.recorder)
			continue;
		std::string error;
		if (!v.recorder->Start(error)) {
			obs_log(LOG_WARNING, "Video stem '%s' did not start: %s", v.name.toUtf8().constData(),
				error.c_str());
			v.startError = QString::fromStdString(error);
			errors << QStringLiteral("%1: %2").arg(v.name, v.startError);
			videoOk = false;
		}
	}
	bool anyVideo = false;
	if (!videoOk) {
		/* The group only starts when all its encoders run: stop the
		 * others, the audio stems go on alone */
		for (VideoStem &v : video) {
			if (v.recorder && v.recorder->Active()) {
				/* their group never starts: nothing to finish */
				v.recorder->Stop(true);
				if (v.startError.isEmpty())
					v.startError = T("Error.VideoAborted");
			}
		}
	} else {
		for (VideoStem &v : video)
			anyVideo = anyVideo || (v.recorder && v.recorder->Active());
	}

	bool anyAudio = false;
	for (AudioStem &a : audio)
		anyAudio = anyAudio || (a.writer && !a.writer->Failed());

	if (!anyAudio && !anyVideo) {
		if (errors.isEmpty())
			errors << T("Error.NothingSelected");
		finished = true;
		for (AudioStem &a : audio) {
			if (a.writer) {
				a.writer->Disconnect();
				a.writer->RequestStop(startRequested);
			}
		}
		Release();
		/* An empty folder is no use */
		QDir().rmdir(folder);
		return false;
	}

	if (!anyVideo)
		SetStart(startRequested);

	obs_log(LOG_INFO, "Run started in '%s': %d audio stem(s), %d video stem(s)", folder.toUtf8().constData(),
		(int)audio.size(), (int)video.size());
	timer.start();
	return true;
}

void Session::SetStart(uint64_t ts)
{
	if (startTs)
		return;
	startTs = ts;
	for (AudioStem &a : audio) {
		if (a.writer)
			a.writer->SetStart(ts);
	}
	if (!pendingMarkers.isEmpty()) {
		for (RunMarker &m : markers) {
			if (pendingMarkers.contains(m.id)) {
				const uint64_t t = pendingMarkers.value(m.id);
				m.seconds = t > ts ? (double)(t - ts) / 1e9 : 0.0;
			}
		}
		pendingMarkers.clear();
		emit MarkersChanged();
	}
	obs_log(LOG_INFO, "Run start timestamp %llu", (unsigned long long)ts);
}

void Session::Poll()
{
	if (!startTs) {
		uint64_t first = 0, earliest = 0;
		for (VideoStem &v : video) {
			if (!v.recorder)
				continue;
			if (!first)
				first = v.recorder->FirstFrameTs();
			const uint64_t e = v.recorder->EarliestFrameTs();
			if (e && (!earliest || e < earliest))
				earliest = e;
		}
		if (first)
			SetStart(first);
		else if (os_gettime_ns() - startRequested > kStartTimeoutNs) {
			obs_log(LOG_WARNING, "No first video frame after 10 s, audio stems start now");
			SetStart(earliest ? earliest : os_gettime_ns());
		}
	}

	if (!stopping)
		return;

	/* An output that does not finish within 10 s is ended at once */
	const bool overdue = os_gettime_ns() - stopTs > 10000000000ULL;
	for (VideoStem &v : video) {
		if (v.recorder && v.recorder->Active()) {
			if (!overdue)
				return;
			obs_log(LOG_WARNING, "Video stem '%s' did not stop in time, forcing it",
				v.name.toUtf8().constData());
			v.recorder->Stop(true);
			if (v.recorder->Active())
				return;
		}
	}
	for (AudioStem &a : audio) {
		if (a.writer && !a.writer->Finished())
			return;
	}

	timer.stop();
	for (AudioStem &a : audio) {
		if (a.writer)
			a.writer->Join();
	}
	finished = true;
	Release();
	SaveMarkers();
	obs_log(LOG_INFO, "Run finished: '%s'", folder.toUtf8().constData());
	emit FinishedRunning();
}

void Session::Release()
{
	/* Keep what the dock shows, let go of every OBS object */
	finalStatus = Status();
	released = true;
	for (VideoStem &v : video)
		v.recorder.reset();
	for (AudioStem &a : audio) {
		if (a.writer)
			a.writer->Disconnect();
		a.writer.reset();
		a.tap.reset();
	}
	if (group) {
		obs_encoder_group_destroy(group);
		group = nullptr;
	}
}

void Session::Stop()
{
	if (stopping || finished)
		return;
	stopping = true;
	stopTs = os_gettime_ns();
	if (!startTs) {
		uint64_t earliest = 0;
		for (VideoStem &v : video) {
			const uint64_t e = v.recorder ? v.recorder->EarliestFrameTs() : 0;
			if (e && (!earliest || e < earliest))
				earliest = e;
		}
		SetStart(earliest ? earliest : stopTs);
	}
	for (AudioStem &a : audio) {
		if (a.writer)
			a.writer->RequestStop(stopTs);
	}
	for (VideoStem &v : video) {
		if (v.recorder)
			v.recorder->Stop();
	}
	if (!timer.isActive())
		timer.start();
}

void Session::StopNow()
{
	Stop();
	const uint64_t until = os_gettime_ns() + 6000000000ULL;
	while (!finished && os_gettime_ns() < until) {
		QThread::msleep(20);
		Poll();
	}
	if (!finished) {
		/* Force: the recorders stop, the writers close their files */
		finished = true;
		Release();
	}
}

double Session::Elapsed() const
{
	if (!startTs)
		return -1.0;
	const uint64_t end = stopTs ? stopTs : os_gettime_ns();
	return end > startTs ? (double)(end - startTs) / 1e9 : 0.0;
}

QList<StemStatus> Session::Status() const
{
	if (released) {
		QList<StemStatus> list = finalStatus;
		for (StemStatus &st : list)
			st.bytes = FileSize(st.path);
		return list;
	}
	QList<StemStatus> list;
	for (const AudioStem &a : audio) {
		StemStatus s;
		s.name = a.config.source;
		s.path = a.path;
		s.detail = AudioDetail(settings.audioFormat, settings.lossyBitrate) +
			   (a.config.mono ? QStringLiteral(" · Mono") : QString()) +
			   (a.config.preFader ? QStringLiteral(" · Pre-Fader") : QStringLiteral(" · Mixer"));
		s.bytes = FileSize(a.path);
		if (!a.writer) {
			s.state = StemStatus::Failed;
			s.error = T("Error.AudioTap").arg(a.config.source);
		} else if (a.writer->Failed()) {
			s.state = StemStatus::Failed;
			s.error = QString::fromStdString(a.writer->Error());
		} else if (finished || a.writer->Finished()) {
			s.state = StemStatus::Done;
		} else if (stopping) {
			s.state = StemStatus::Finishing;
		} else {
			s.state = startTs ? StemStatus::Recording : StemStatus::Waiting;
		}
		list << s;
	}
	for (const VideoStem &v : video) {
		StemStatus s;
		s.name = v.name;
		s.isVideo = true;
		s.path = v.path;
		s.bytes = FileSize(v.path);
		if (v.recorder) {
			/* The muxer buffers, so the file lags behind what was written */
			s.bytes = std::max<qint64>(s.bytes, (qint64)v.recorder->TotalBytes());
			const QByteArray id =
				(v.config.encoder.isEmpty() ? DefaultVideoEncoder() : v.config.encoder).toUtf8();
			const char *display = obs_encoder_get_display_name(id.constData());
			s.detail = QStringLiteral("%1×%2 · %3 · %4")
					   .arg(v.recorder->Width())
					   .arg(v.recorder->Height())
					   .arg(QString::fromUtf8(display ? display : id.constData()))
					   .arg(v.config.format.toUpper());
			s.dropped = v.recorder->DroppedFrames();
			s.frames = v.recorder->TotalFrames();
		}
		const QString runtimeError = v.recorder ? QString::fromStdString(v.recorder->Error()) : QString();
		if (!v.startError.isEmpty() || !runtimeError.isEmpty()) {
			s.state = StemStatus::Failed;
			s.error = v.startError.isEmpty() ? runtimeError : v.startError;
		} else if (finished || (stopping && !v.recorder->Active())) {
			s.state = StemStatus::Done;
		} else if (stopping) {
			s.state = StemStatus::Finishing;
		} else {
			s.state = v.recorder->FirstFrameTs() ? StemStatus::Recording : StemStatus::Waiting;
		}
		list << s;
	}
	return list;
}

int Session::AddMarker(uint64_t ts, const QString &name, const QString &color)
{
	if (finished || (stopping && ts > stopTs))
		return 0;
	RunMarker m;
	m.id = nextMarkerId++;
	m.name = name;
	m.color = color;
	if (startTs) {
		m.seconds = ts > startTs ? (double)(ts - startTs) / 1e9 : 0.0;
	} else {
		m.seconds = 0.0;
		pendingMarkers.insert(m.id, ts);
	}
	markers << m;
	/* MP4 files get it as a chapter, at the moment it is set */
	for (VideoStem &v : video) {
		if (v.recorder)
			v.recorder->AddChapter(name);
	}
	obs_log(LOG_INFO, "Marker '%s' at %s", name.toUtf8().constData(),
		FormatMarkerTime(m.seconds).toUtf8().constData());
	emit MarkersChanged();
	return m.id;
}

double Session::Clamp(double seconds) const
{
	seconds = std::max(0.0, seconds);
	if (finished || stopping) {
		const double end = Elapsed();
		if (end >= 0)
			seconds = std::min(seconds, end);
	}
	return seconds;
}

int Session::AddMarkerAt(double seconds, const QString &name, const QString &color)
{
	RunMarker m;
	m.id = nextMarkerId++;
	m.seconds = Clamp(seconds);
	m.name = name;
	m.color = color;
	markers << m;
	MarkersEdited();
	return m.id;
}

bool Session::UpdateMarker(int id, double seconds, const QString &name, const QString &color)
{
	for (RunMarker &m : markers) {
		if (m.id != id)
			continue;
		if (std::abs(m.seconds - seconds) > 0.0005) {
			m.seconds = Clamp(seconds);
			pendingMarkers.remove(id);
		}
		m.name = name;
		m.color = color;
		MarkersEdited();
		return true;
	}
	return false;
}

bool Session::RemoveMarker(int id)
{
	for (int i = 0; i < markers.size(); i++) {
		if (markers[i].id == id) {
			markers.removeAt(i);
			pendingMarkers.remove(id);
			MarkersEdited();
			return true;
		}
	}
	return false;
}

QList<RunMarker> Session::Markers() const
{
	QList<RunMarker> list = markers;
	std::stable_sort(list.begin(), list.end(),
			 [](const RunMarker &a, const RunMarker &b) { return a.seconds < b.seconds; });
	return list;
}

int Session::MarkerCount(const QString &namePrefix) const
{
	int n = 0;
	for (const RunMarker &m : markers) {
		if (m.name.startsWith(namePrefix))
			n++;
	}
	return n;
}

void Session::MarkersEdited()
{
	/* While recording the files are written at the end */
	if (finished)
		SaveMarkers();
	emit MarkersChanged();
}

void Session::SaveMarkers()
{
	const QList<RunMarker> list = Markers();
	if (settings.wavCueMarkers) {
		for (const WavTarget &w : wavTargets) {
			if (!QFileInfo::exists(w.path))
				continue;
			QString error;
			if (!WriteWavMarkers(w.path, list, w.rate, &error))
				obs_log(LOG_WARNING, "Markers not written into '%s': %s", w.path.toUtf8().constData(),
					error.toUtf8().constData());
		}
	}
	WriteMarkerFiles(folder, list);
	WriteRunInfo();
}

void Session::WriteRunInfo()
{
	/* A small description of the run, for scripts and for checking sync */
	struct obs_audio_info oai = {};
	obs_get_audio_info(&oai);
	struct obs_video_info ovi = {};
	obs_get_video_info(&ovi);

	QJsonObject root;
	root[QStringLiteral("plugin")] = QStringLiteral("DragonStems");
	root[QStringLiteral("start_timestamp_ns")] = QString::number(startTs);
	root[QStringLiteral("duration_s")] = Elapsed();
	root[QStringLiteral("sample_rate")] = (int)oai.samples_per_sec;
	root[QStringLiteral("fps")] = ovi.fps_den ? (double)ovi.fps_num / ovi.fps_den : 0.0;
	QJsonArray files;
	for (const StemStatus &s : Status()) {
		QJsonObject f;
		f[QStringLiteral("name")] = s.name;
		f[QStringLiteral("file")] = QFileInfo(s.path).fileName();
		f[QStringLiteral("type")] = s.isVideo ? QStringLiteral("video") : QStringLiteral("audio");
		f[QStringLiteral("detail")] = s.detail;
		if (!s.error.isEmpty())
			f[QStringLiteral("error")] = s.error;
		files.append(f);
	}
	root[QStringLiteral("files")] = files;
	QJsonArray marks;
	for (const RunMarker &m : Markers()) {
		QJsonObject o;
		o[QStringLiteral("name")] = m.name;
		o[QStringLiteral("time_s")] = m.seconds;
		o[QStringLiteral("time")] = FormatMarkerTime(m.seconds);
		o[QStringLiteral("color")] = m.color;
		marks.append(o);
	}
	root[QStringLiteral("markers")] = marks;

	QFile file(folder + QStringLiteral("/dragonstems-run.json"));
	if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
		file.write(QJsonDocument(root).toJson());
}
