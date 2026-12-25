/*
DragonStems - records single sources of OBS Studio into separate files
Copyright (C) 2026 RedDragonNode

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.
*/

#pragma once

#include <QList>
#include <QString>

/* Audio file formats of the stems */
enum class AudioFormat {
	Wav16,
	Wav24,
	Wav32f,
	Flac16,
	Flac24,
	Mp3,
	Aac,
	Opus,
};

QString AudioFormatExtension(AudioFormat format);
bool AudioFormatLossy(AudioFormat format);

/* One audio source recorded into its own audio file */
struct AudioStemConfig {
	QString source; /* source name */
	bool preFader = true;
	bool mono = false;
};

/* What a video stem shows */
enum class VideoKind {
	Source,      /* a source or scene of the main canvas */
	Canvas,      /* a whole additional canvas (for example a DragonCast canvas) */
	CanvasScene, /* a scene of an additional canvas */
};

enum class VideoAudio {
	None,
	Source, /* the sound of the source itself */
	Mix,    /* OBS audio track 1 */
};

/* One video source recorded into its own video file */
struct VideoStemConfig {
	VideoKind kind = VideoKind::Source;
	QString source;                         /* source or scene name; canvas name for Canvas */
	QString canvasUuid;                     /* Canvas, CanvasScene */
	QString encoder;                        /* OBS encoder id, empty = default */
	QString encoderSettings;                /* JSON */
	QString format = QStringLiteral("mkv"); /* mkv, mp4, mov */
	VideoAudio audio = VideoAudio::Source;
	bool audioPreFader = true;

	/* Identifies the entry in lists */
	QString Key() const;
};

/* A kind of marker: set with its own hotkey, from the dock or Streamer.bot */
struct MarkerPreset {
	QString id;    /* stable, part of the hotkey name dragonstems.marker.<id> */
	QString name;  /* "Highlight"; markers are numbered "Highlight 1", "Highlight 2" */
	QString color; /* #RRGGBB */
};

QList<MarkerPreset> DefaultMarkerPresets();
QString NewMarkerPresetId();

struct Settings {
	/* Empty: the recording path of the current OBS profile */
	QString outputDir;
	QString runFolderPattern = QStringLiteral("%CCYY-%MM-%DD %hh-%mm-%ss");
	/* {source} is replaced by the source name; OBS date codes work too */
	QString filePattern = QStringLiteral("{source}");

	bool withRecording = true;
	bool withStreaming = false;
	bool withDragonCast = false;

	AudioFormat audioFormat = AudioFormat::Wav24;
	int lossyBitrate = 192; /* kbit/s, MP3/AAC/Opus */

	QList<AudioStemConfig> audio;
	QList<VideoStemConfig> video;

	/* Warn from this many video stems on */
	int videoWarnCount = 4;

	QList<MarkerPreset> markerPresets = DefaultMarkerPresets();
	/* Write markers as cue points into WAV stems */
	bool wavCueMarkers = true;

	/* Preset by id or by name (case ignored); nullptr if none */
	const MarkerPreset *FindPreset(const QString &idOrName) const;

	static Settings &Get();
	void Load();
	void Save() const;

	/* Where a run is written: outputDir, or the OBS recording path */
	QString EffectiveOutputDir() const;

	/* A source was renamed in OBS */
	void RenameSource(const QString &from, const QString &to);
};

/* Default encoder id: hardware first */
QString DefaultVideoEncoder();
/* Settings a new video stem starts with for this encoder (JSON) */
QString DefaultEncoderSettings(const QString &encoderId);
