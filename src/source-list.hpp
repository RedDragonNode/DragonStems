/*
DragonStems - records single sources of OBS Studio into separate files
Copyright (C) 2026 RedDragonNode

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.
*/

#pragma once

#include "settings.hpp"

#include <QList>
#include <QString>

/* A source that can become an audio stem */
struct AudioCandidate {
	QString name;
	QString type; /* display name of the source type */
};

/* Something that can become a video stem */
struct VideoCandidate {
	VideoKind kind = VideoKind::Source;
	QString source;
	QString canvasUuid;
	QString label;
	QString group; /* "Scenes", "Sources", or the canvas name */
	bool isScene = false;
	bool hasAudio = false;
	uint32_t width = 0;
	uint32_t height = 0;

	VideoStemConfig ToConfig() const;
};

QList<AudioCandidate> AudioCandidates();
/* Scenes and video sources of the main canvas, then every other canvas
 * (for example DragonCast canvases) with its scenes */
QList<VideoCandidate> VideoCandidates();

/* Video encoder ids with display names, deprecated ones left out */
QList<QPair<QString, QString>> VideoEncoders();
/* Counts toward the NVENC session limit of consumer GPUs */
bool IsNvencEncoder(const QString &id);
