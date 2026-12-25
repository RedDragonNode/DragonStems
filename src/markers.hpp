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

#include <cstdint>

/* A marker of one run, relative to the common start of its files */
struct RunMarker {
	int id = 0;
	double seconds = 0.0;
	QString name;
	QString color; /* #RRGGBB */
};

/* 1:23:45.678 (hours only when needed) */
QString FormatMarkerTime(double seconds);
/* Parses 1:23:45.678, 23:45.6, 45 or 45,5; false if it is no time */
bool ParseMarkerTime(const QString &text, double *seconds);

/* Writes the markers as cue points with labels at the end of a WAV or RF64
 * file written by DragonStems, replacing the ones written before. An empty
 * list removes them. */
bool WriteWavMarkers(const QString &path, const QList<RunMarker> &markers, uint32_t sampleRate, QString *error);

/* markers.csv (REAPER's marker list format) and markers-audacity.txt
 * (Audacity label track) in the run folder; removed when there are none */
void WriteMarkerFiles(const QString &folder, const QList<RunMarker> &markers);
