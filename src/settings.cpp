/*
DragonStems - records single sources of OBS Studio into separate files
Copyright (C) 2026 RedDragonNode

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.
*/

#include "settings.hpp"

#include <obs-module.h>
#include <obs-frontend-api.h>
#include <util/config-file.h>
#include <util/platform.h>

#include <QDir>
#include <QStandardPaths>
#include <QUuid>

QList<MarkerPreset> DefaultMarkerPresets()
{
	return {{QStringLiteral("marker"), QStringLiteral("Marker"), QStringLiteral("#D92E45")},
		{QStringLiteral("highlight"), QStringLiteral("Highlight"), QStringLiteral("#E0A030")}};
}

QString NewMarkerPresetId()
{
	return QUuid::createUuid().toString(QUuid::Id128).left(8);
}

const MarkerPreset *Settings::FindPreset(const QString &idOrName) const
{
	for (const MarkerPreset &p : markerPresets) {
		if (p.id == idOrName)
			return &p;
	}
	for (const MarkerPreset &p : markerPresets) {
		if (p.name.compare(idOrName.trimmed(), Qt::CaseInsensitive) == 0)
			return &p;
	}
	return nullptr;
}

QString AudioFormatExtension(AudioFormat format)
{
	switch (format) {
	case AudioFormat::Flac16:
	case AudioFormat::Flac24:
		return QStringLiteral("flac");
	case AudioFormat::Mp3:
		return QStringLiteral("mp3");
	case AudioFormat::Aac:
		return QStringLiteral("m4a");
	case AudioFormat::Opus:
		return QStringLiteral("opus");
	default:
		return QStringLiteral("wav");
	}
}

bool AudioFormatLossy(AudioFormat format)
{
	return format == AudioFormat::Mp3 || format == AudioFormat::Aac || format == AudioFormat::Opus;
}

QString VideoStemConfig::Key() const
{
	switch (kind) {
	case VideoKind::Canvas:
		return QStringLiteral("canvas:") + canvasUuid;
	case VideoKind::CanvasScene:
		return QStringLiteral("canvas:") + canvasUuid + QStringLiteral(":") + source;
	default:
		return QStringLiteral("source:") + source;
	}
}

Settings &Settings::Get()
{
	static Settings settings;
	return settings;
}

static QString ConfigFile()
{
	char *path = obs_module_config_path("settings.json");
	QString result = QString::fromUtf8(path);
	bfree(path);
	return result;
}

static QString Str(obs_data_t *data, const char *name)
{
	return QString::fromUtf8(obs_data_get_string(data, name));
}

void Settings::Load()
{
	obs_data_t *data = obs_data_create_from_json_file(ConfigFile().toUtf8().constData());
	if (!data)
		return;

	outputDir = Str(data, "output_dir");
	if (obs_data_has_user_value(data, "run_folder"))
		runFolderPattern = Str(data, "run_folder");
	if (obs_data_has_user_value(data, "file_pattern"))
		filePattern = Str(data, "file_pattern");
	if (filePattern.trimmed().isEmpty())
		filePattern = QStringLiteral("{source}");
	if (obs_data_has_user_value(data, "with_recording"))
		withRecording = obs_data_get_bool(data, "with_recording");
	withStreaming = obs_data_get_bool(data, "with_streaming");
	withDragonCast = obs_data_get_bool(data, "with_dragoncast");
	if (obs_data_has_user_value(data, "audio_format"))
		audioFormat =
			(AudioFormat)std::clamp((int)obs_data_get_int(data, "audio_format"), 0, (int)AudioFormat::Opus);
	if (obs_data_has_user_value(data, "lossy_bitrate"))
		lossyBitrate = std::clamp((int)obs_data_get_int(data, "lossy_bitrate"), 32, 512);
	if (obs_data_has_user_value(data, "video_warn_count"))
		videoWarnCount = std::clamp((int)obs_data_get_int(data, "video_warn_count"), 1, 64);

	audio.clear();
	obs_data_array_t *arr = obs_data_get_array(data, "audio");
	for (size_t i = 0, n = obs_data_array_count(arr); i < n; i++) {
		obs_data_t *item = obs_data_array_item(arr, i);
		AudioStemConfig c;
		c.source = Str(item, "source");
		c.preFader = obs_data_get_bool(item, "pre_fader");
		c.mono = obs_data_get_bool(item, "mono");
		if (!c.source.isEmpty())
			audio << c;
		obs_data_release(item);
	}
	obs_data_array_release(arr);

	video.clear();
	arr = obs_data_get_array(data, "video");
	for (size_t i = 0, n = obs_data_array_count(arr); i < n; i++) {
		obs_data_t *item = obs_data_array_item(arr, i);
		VideoStemConfig c;
		c.kind = (VideoKind)std::clamp((int)obs_data_get_int(item, "kind"), 0, (int)VideoKind::CanvasScene);
		c.source = Str(item, "source");
		c.canvasUuid = Str(item, "canvas");
		c.encoder = Str(item, "encoder");
		obs_data_t *enc = obs_data_get_obj(item, "encoder_settings");
		c.encoderSettings = enc ? QString::fromUtf8(obs_data_get_json(enc)) : QString();
		obs_data_release(enc);
		const QString fmt = Str(item, "format");
		if (fmt == QLatin1String("mp4") || fmt == QLatin1String("mov") || fmt == QLatin1String("mkv"))
			c.format = fmt;
		c.audio = (VideoAudio)std::clamp((int)obs_data_get_int(item, "audio"), 0, (int)VideoAudio::Mix);
		c.audioPreFader = obs_data_get_bool(item, "audio_pre_fader");
		video << c;
		obs_data_release(item);
	}
	obs_data_array_release(arr);

	if (obs_data_has_user_value(data, "wav_cue_markers"))
		wavCueMarkers = obs_data_get_bool(data, "wav_cue_markers");
	if (obs_data_has_user_value(data, "marker_presets")) {
		markerPresets.clear();
		arr = obs_data_get_array(data, "marker_presets");
		for (size_t i = 0, n = obs_data_array_count(arr); i < n; i++) {
			obs_data_t *item = obs_data_array_item(arr, i);
			MarkerPreset p;
			p.id = Str(item, "id");
			p.name = Str(item, "name");
			p.color = Str(item, "color");
			if (!p.id.isEmpty() && !p.name.trimmed().isEmpty())
				markerPresets << p;
			obs_data_release(item);
		}
		obs_data_array_release(arr);
	}

	obs_data_release(data);
}

void Settings::Save() const
{
	obs_data_t *data = obs_data_create();
	obs_data_set_string(data, "output_dir", outputDir.toUtf8().constData());
	obs_data_set_string(data, "run_folder", runFolderPattern.toUtf8().constData());
	obs_data_set_string(data, "file_pattern", filePattern.toUtf8().constData());
	obs_data_set_bool(data, "with_recording", withRecording);
	obs_data_set_bool(data, "with_streaming", withStreaming);
	obs_data_set_bool(data, "with_dragoncast", withDragonCast);
	obs_data_set_int(data, "audio_format", (int)audioFormat);
	obs_data_set_int(data, "lossy_bitrate", lossyBitrate);
	obs_data_set_int(data, "video_warn_count", videoWarnCount);

	obs_data_array_t *arr = obs_data_array_create();
	for (const AudioStemConfig &c : audio) {
		obs_data_t *item = obs_data_create();
		obs_data_set_string(item, "source", c.source.toUtf8().constData());
		obs_data_set_bool(item, "pre_fader", c.preFader);
		obs_data_set_bool(item, "mono", c.mono);
		obs_data_array_push_back(arr, item);
		obs_data_release(item);
	}
	obs_data_set_array(data, "audio", arr);
	obs_data_array_release(arr);

	arr = obs_data_array_create();
	for (const VideoStemConfig &c : video) {
		obs_data_t *item = obs_data_create();
		obs_data_set_int(item, "kind", (int)c.kind);
		obs_data_set_string(item, "source", c.source.toUtf8().constData());
		obs_data_set_string(item, "canvas", c.canvasUuid.toUtf8().constData());
		obs_data_set_string(item, "encoder", c.encoder.toUtf8().constData());
		obs_data_t *enc = c.encoderSettings.isEmpty()
					  ? nullptr
					  : obs_data_create_from_json(c.encoderSettings.toUtf8().constData());
		if (enc)
			obs_data_set_obj(item, "encoder_settings", enc);
		obs_data_release(enc);
		obs_data_set_string(item, "format", c.format.toUtf8().constData());
		obs_data_set_int(item, "audio", (int)c.audio);
		obs_data_set_bool(item, "audio_pre_fader", c.audioPreFader);
		obs_data_array_push_back(arr, item);
		obs_data_release(item);
	}
	obs_data_set_array(data, "video", arr);
	obs_data_array_release(arr);

	obs_data_set_bool(data, "wav_cue_markers", wavCueMarkers);
	arr = obs_data_array_create();
	for (const MarkerPreset &p : markerPresets) {
		obs_data_t *item = obs_data_create();
		obs_data_set_string(item, "id", p.id.toUtf8().constData());
		obs_data_set_string(item, "name", p.name.toUtf8().constData());
		obs_data_set_string(item, "color", p.color.toUtf8().constData());
		obs_data_array_push_back(arr, item);
		obs_data_release(item);
	}
	obs_data_set_array(data, "marker_presets", arr);
	obs_data_array_release(arr);

	const QString file = ConfigFile();
	QDir().mkpath(QFileInfo(file).absolutePath());
	obs_data_save_json_safe(data, file.toUtf8().constData(), "tmp", "bak");
	obs_data_release(data);
}

QString Settings::EffectiveOutputDir() const
{
	QString dir = outputDir.trimmed();
	if (dir.isEmpty()) {
		config_t *profile = obs_frontend_get_profile_config();
		if (profile) {
			const char *mode = config_get_string(profile, "Output", "Mode");
			const bool adv = mode && strcmp(mode, "Advanced") == 0;
			const char *path = adv ? config_get_string(profile, "AdvOut", "RecFilePath")
					       : config_get_string(profile, "SimpleOutput", "FilePath");
			dir = QString::fromUtf8(path ? path : "");
		}
	}
	if (dir.isEmpty())
		dir = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
	return QDir::cleanPath(dir);
}

void Settings::RenameSource(const QString &from, const QString &to)
{
	bool changed = false;
	for (AudioStemConfig &c : audio) {
		if (c.source == from) {
			c.source = to;
			changed = true;
		}
	}
	for (VideoStemConfig &c : video) {
		if (c.kind != VideoKind::Canvas && c.source == from) {
			c.source = to;
			changed = true;
		}
	}
	if (changed)
		Save();
}

QString DefaultVideoEncoder()
{
	static const char *preferred[] = {"obs_nvenc_h264_tex", "jim_nvenc", "h264_texture_amf",
					  "obs_qsv11_v2",       "obs_qsv11", "obs_x264"};
	QStringList available;
	const char *id;
	for (size_t i = 0; obs_enum_encoder_types(i, &id); i++)
		available << QString::fromUtf8(id);
	for (const char *p : preferred) {
		if (available.contains(QString::fromUtf8(p)))
			return QString::fromUtf8(p);
	}
	return QStringLiteral("obs_x264");
}

QString DefaultEncoderSettings(const QString &encoderId)
{
	/* Local recordings: constant quality instead of a stream bitrate.
	 * Encoders ignore the keys they do not know. */
	obs_data_t *data = obs_data_create();
	if (encoderId == QLatin1String("obs_x264")) {
		obs_data_set_string(data, "rate_control", "CRF");
		obs_data_set_int(data, "crf", 20);
		obs_data_set_string(data, "preset", "veryfast");
	} else {
		obs_data_set_string(data, "rate_control", "CQP");
		obs_data_set_int(data, "cqp", 20);
		obs_data_set_int(data, "qpi", 20);
		obs_data_set_int(data, "qpp", 20);
		obs_data_set_int(data, "qpb", 20);
	}
	obs_data_set_int(data, "keyint_sec", 2);
	const QString json = QString::fromUtf8(obs_data_get_json(data));
	obs_data_release(data);
	return json;
}
