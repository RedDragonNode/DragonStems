/*
DragonStems - records single sources of OBS Studio into separate files
Copyright (C) 2026 RedDragonNode

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.
*/

#pragma once

#include "markers.hpp"
#include "settings.hpp"

#include <obs.h>

#include <QList>
#include <QObject>
#include <QString>
#include <QHash>
#include <QTimer>

#include <memory>
#include <vector>

class SourceAudioTap;
class AudioStemWriter;
class VideoStemRecorder;

/* What the dock shows of one file */
struct StemStatus {
	enum State { Waiting, Recording, Finishing, Done, Failed };
	QString name;
	bool isVideo = false;
	QString path;
	QString detail; /* format, resolution, encoder */
	State state = Waiting;
	QString error;
	qint64 bytes = 0;
	int dropped = 0;
	int frames = 0;
};

/* One run: all stems start on the same timestamp and are written into one
 * folder. Lives on the Qt main thread. */
class Session : public QObject {
	Q_OBJECT

public:
	explicit Session(const Settings &settings, QObject *parent = nullptr);
	~Session() override;

	/* False if nothing could be started (see Errors()) */
	bool Start();
	void Stop();
	/* Stop at once and wait for the files (OBS is closing) */
	void StopNow();

	bool Stopping() const { return stopping; }
	bool Finished() const { return finished; }
	QString Folder() const { return folder; }
	QList<StemStatus> Status() const;
	QStringList Errors() const { return errors; }
	/* Seconds since the common start, -1 while it is not known */
	double Elapsed() const;

	/* Markers. AddMarker takes the time of the event (os_gettime_ns) while
	 * the run records; the others work by time, also after the run.
	 * Changes after the run rewrite the marker files and WAV cue points. */
	int AddMarker(uint64_t ts, const QString &name, const QString &color);
	int AddMarkerAt(double seconds, const QString &name, const QString &color);
	bool UpdateMarker(int id, double seconds, const QString &name, const QString &color);
	bool RemoveMarker(int id);
	/* Sorted by time */
	QList<RunMarker> Markers() const;
	int MarkerCount(const QString &namePrefix) const;

signals:
	void FinishedRunning();
	void MarkersChanged();

private:
	struct AudioStem {
		AudioStemConfig config;
		QString path;
		std::unique_ptr<SourceAudioTap> tap;
		std::unique_ptr<AudioStemWriter> writer;
	};
	struct VideoStem {
		VideoStemConfig config;
		QString name;
		QString path;
		std::unique_ptr<VideoStemRecorder> recorder;
		QString startError;
	};

	QString UniquePath(const QString &name, const QString &ext);
	void Poll();
	void SetStart(uint64_t ts);
	void WriteRunInfo();
	void SaveMarkers();
	void MarkersEdited();
	double Clamp(double seconds) const;
	void Release();

	Settings settings;
	QString folder;
	QStringList usedNames;
	std::vector<AudioStem> audio;
	std::vector<VideoStem> video;
	obs_encoder_group_t *group = nullptr;
	QStringList errors;

	uint64_t startRequested = 0;
	uint64_t startTs = 0;
	uint64_t stopTs = 0;
	bool stopping = false;
	bool finished = false;
	bool released = false;
	QList<StemStatus> finalStatus;
	QTimer timer;

	QList<RunMarker> markers;
	/* Markers set before the start timestamp was known: their event time */
	QHash<int, uint64_t> pendingMarkers;
	int nextMarkerId = 1;
	struct WavTarget {
		QString path;
		uint32_t rate;
	};
	std::vector<WavTarget> wavTargets;
};
