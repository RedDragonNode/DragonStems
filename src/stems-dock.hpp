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

#include <QList>
#include <QPointer>
#include <QTimer>
#include <QWidget>

class QFrame;
class QLabel;
class QPushButton;
class QToolButton;
class QVBoxLayout;
class Session;

/* Status of the stems: what runs, file sizes, errors; start/stop by hand;
 * the markers of the current or last run */
class StemsDock : public QWidget {
	Q_OBJECT

public:
	explicit StemsDock(QWidget *parent = nullptr);

signals:
	void SettingsRequested();

private:
	struct StemCard {
		QFrame *card;
		QLabel *icon;
		QLabel *name;
		QLabel *detail;
		QLabel *state;
		QLabel *size;
	};

	void Refresh();
	void RefreshMarkers(bool force = false);
	void UpdateAddMenu();
	void AddMarkerClicked();
	void AddMarkerFromPreset(const QString &presetId);
	void NewMarkerDialog(const QString &presetId);
	void EditMarker(int id);
	StemCard &Card(int index);

	QLabel *state;
	QPushButton *toggle;
	QPushButton *openFolder;
	QLabel *stemsTitle;
	QVBoxLayout *stemsLayout;
	QList<StemCard> cards;
	QPushButton *addMarker;
	QToolButton *markerKinds;
	QVBoxLayout *markersLayout;
	QLabel *markersEmpty;
	QList<QFrame *> markerCards;
	QString markerSignature;
	QPointer<Session> markerSession;
	QLabel *summary;
	QLabel *warning;
	QLabel *errors;
	QTimer timer;
};

/* Load hint for the given video stems (empty if none is needed) */
QString VideoLoadWarning();
