/*
DragonStems - records single sources of OBS Studio into separate files
Copyright (C) 2026 RedDragonNode

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.
*/

#pragma once

#include "session.hpp"

#include <QObject>
#include <QPointer>
#include <QTimer>

/* Decides when a run starts and stops: with the OBS recording, the OBS
 * stream, DragonCast recordings (all as set in the settings) or by hand. */
class Controller : public QObject {
	Q_OBJECT

public:
	static Controller *Instance();

	void StartManual();
	void StopManual();
	void Toggle();
	bool Running() const;
	bool Stopping() const;

	/* The current run, else the last one (for the dock); may be nullptr */
	const Session *CurrentOrLast() const;
	/* The same, to edit its markers */
	Session *EditableSession() { return session ? session.data() : last.data(); }

	/* Sets a marker in the running run at the event time ts. preset is a
	 * preset id or name, or a free name (then the first preset's colour).
	 * Returns false when no run is recording. Main thread. */
	bool AddMarker(uint64_t ts, const QString &preset);
	QStringList LastErrors() const { return lastErrors; }

	/* Called from the frontend event callback */
	void SetRecording(bool active);
	void SetStreaming(bool active);
	/* Settings changed: re-check the triggers */
	void SettingsChanged();
	/* Stop at once and start nothing until Resume (OBS is closing, or the
	 * scene collection changes) */
	void Shutdown(bool exiting);
	void Resume();

	/* What started the current run, for the dock */
	QString Reason() const;

	/* Loaded modules other plugins */
	static bool DragonCastLoaded();

signals:
	void Changed();
	void MarkerAdded(const QString &name, double seconds);
	void SettingsApplied();

private:
	Controller();
	void Evaluate();
	void PollDragonCast();
	void BeginRun();
	void EndRun();
	void RunFinished();

	bool recording = false;
	bool streaming = false;
	bool dragonCast = false;
	bool manual = false;
	/* Stopped by hand while a trigger was on: wait until all are off */
	bool suppressed = false;
	bool blocked = false;

	QPointer<Session> session;
	QPointer<Session> last;
	QStringList lastErrors;
	QTimer dragonCastTimer;
};
