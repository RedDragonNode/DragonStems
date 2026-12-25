/*
DragonStems - records single sources of OBS Studio into separate files
Copyright (C) 2026 RedDragonNode

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.
*/

#include "controller.hpp"

#include <obs-module.h>
#include <plugin-support.h>

#include <cstring>

Controller *Controller::Instance()
{
	static Controller *instance = new Controller();
	return instance;
}

Controller::Controller()
{
	/* DragonCast creates its recording outputs when they start, so they
	 * cannot be watched with signals beforehand: look for them */
	dragonCastTimer.setInterval(500);
	connect(&dragonCastTimer, &QTimer::timeout, this, &Controller::PollDragonCast);
}

bool Controller::DragonCastLoaded()
{
	return obs_get_module("dragoncast") != nullptr;
}

bool Controller::Running() const
{
	return session && !session->Finished();
}

bool Controller::Stopping() const
{
	return session && session->Stopping() && !session->Finished();
}

const Session *Controller::CurrentOrLast() const
{
	if (session)
		return session;
	return last;
}

bool Controller::AddMarker(uint64_t ts, const QString &preset)
{
	if (!session || session->Finished() || session->Stopping()) {
		obs_log(LOG_INFO, "Marker ignored: nothing is recording");
		return false;
	}
	const Settings &s = Settings::Get();
	const MarkerPreset *p = s.FindPreset(preset);
	QString name, color;
	if (p) {
		name = QStringLiteral("%1 %2").arg(p->name).arg(session->MarkerCount(p->name + QStringLiteral(" ")) +
								1);
		color = p->color;
	} else if (!preset.trimmed().isEmpty()) {
		name = preset.trimmed();
		color = s.markerPresets.isEmpty() ? QStringLiteral("#D92E45") : s.markerPresets.first().color;
	} else {
		const MarkerPreset def = s.markerPresets.isEmpty() ? DefaultMarkerPresets().first()
								   : s.markerPresets.first();
		name = QStringLiteral("%1 %2").arg(def.name).arg(session->MarkerCount(def.name + QStringLiteral(" ")) +
								 1);
		color = def.color;
	}
	const int id = session->AddMarker(ts, name, color);
	if (!id)
		return false;
	for (const RunMarker &m : session->Markers()) {
		if (m.id == id)
			emit MarkerAdded(m.name, m.seconds);
	}
	return true;
}

void Controller::StartManual()
{
	manual = true;
	suppressed = false;
	Evaluate();
}

void Controller::StopManual()
{
	manual = false;
	const Settings &s = Settings::Get();
	if ((s.withRecording && recording) || (s.withStreaming && streaming) || (s.withDragonCast && dragonCast))
		suppressed = true;
	Evaluate();
}

void Controller::Toggle()
{
	if (Running() && !Stopping())
		StopManual();
	else if (!Running())
		StartManual();
}

void Controller::SetRecording(bool active)
{
	recording = active;
	Evaluate();
}

void Controller::SetStreaming(bool active)
{
	streaming = active;
	Evaluate();
}

void Controller::SettingsChanged()
{
	if (Settings::Get().withDragonCast && DragonCastLoaded())
		dragonCastTimer.start();
	else {
		dragonCastTimer.stop();
		dragonCast = false;
	}
	/* Changed settings apply to the next run; a running one goes on */
	emit SettingsApplied();
	emit Changed();
}

static bool FindDragonCastRecording(void *param, obs_output_t *output)
{
	const char *name = obs_output_get_name(output);
	const char *id = obs_output_get_id(output);
	if (!name || strncmp(name, "dragoncast-", 11) != 0 || !id)
		return true;
	if ((strcmp(id, "ffmpeg_muxer") == 0 || strcmp(id, "mp4_output") == 0) && obs_output_active(output)) {
		*static_cast<bool *>(param) = true;
		return false;
	}
	return true;
}

void Controller::PollDragonCast()
{
	bool active = false;
	obs_enum_outputs(FindDragonCastRecording, &active);
	if (active != dragonCast) {
		dragonCast = active;
		Evaluate();
	}
}

QString Controller::Reason() const
{
	QStringList parts;
	const Settings &s = Settings::Get();
	if (manual)
		parts << QString::fromUtf8(obs_module_text("Reason.Manual"));
	if (s.withRecording && recording)
		parts << QString::fromUtf8(obs_module_text("Reason.Recording"));
	if (s.withStreaming && streaming)
		parts << QString::fromUtf8(obs_module_text("Reason.Streaming"));
	if (s.withDragonCast && dragonCast)
		parts << QString::fromUtf8(obs_module_text("Reason.DragonCast"));
	return parts.join(QStringLiteral(", "));
}

void Controller::Evaluate()
{
	const Settings &s = Settings::Get();
	const bool triggered = (s.withRecording && recording) || (s.withStreaming && streaming) ||
			       (s.withDragonCast && dragonCast);
	if (!triggered)
		suppressed = false;
	const bool want = !blocked && (manual || (triggered && !suppressed));

	if (want && !session)
		BeginRun();
	else if (!want && session && !session->Stopping())
		EndRun();
	emit Changed();
}

void Controller::BeginRun()
{
	Session *run = new Session(Settings::Get(), this);
	connect(run, &Session::FinishedRunning, this, &Controller::RunFinished);
	if (!run->Start()) {
		lastErrors = run->Errors();
		obs_log(LOG_WARNING, "Run did not start: %s",
			lastErrors.join(QStringLiteral("; ")).toUtf8().constData());
		manual = false;
		if (last)
			last->deleteLater();
		last = run;
		emit Changed();
		return;
	}
	lastErrors = run->Errors();
	session = run;
}

void Controller::EndRun()
{
	if (session)
		session->Stop();
}

void Controller::RunFinished()
{
	Session *run = qobject_cast<Session *>(sender());
	if (!run || run != session)
		return;
	if (last)
		last->deleteLater();
	last = run;
	session = nullptr;
	emit Changed();
	/* A trigger may have come back while the files were closing */
	Evaluate();
}

void Controller::Shutdown(bool exiting)
{
	blocked = true;
	manual = false;
	if (exiting)
		dragonCastTimer.stop();
	if (session) {
		Session *run = session;
		run->StopNow();
		if (session == run) { /* FinishedRunning did not move it */
			if (last)
				last->deleteLater();
			last = run;
			session = nullptr;
		}
	}
	if (exiting) {
		/* Before libobs shuts down: nothing of ours may outlive it */
		delete last;
		lastErrors.clear();
	}
	emit Changed();
}

void Controller::Resume()
{
	blocked = false;
	Evaluate();
}
