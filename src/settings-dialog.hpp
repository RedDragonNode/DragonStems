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
#include "source-list.hpp"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QFrame;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTabWidget;
class QVBoxLayout;

/* Active / inactive lists of cards on the audio and video tabs */
struct CardLists {
	QTabWidget *tabs = nullptr;
	QVBoxLayout *active = nullptr;
	QVBoxLayout *inactive = nullptr;
	QLabel *activeEmpty = nullptr;
	QLabel *inactiveEmpty = nullptr;
};

class SettingsDialog : public QDialog {
	Q_OBJECT

public:
	explicit SettingsDialog(QWidget *parent = nullptr);

	void Reload();

private:
	struct AudioRow {
		int candidate;
		QFrame *card;
		QCheckBox *check;
		QComboBox *tap;
		QComboBox *channels;
	};
	struct VideoRow {
		int candidate;
		QFrame *card;
		QCheckBox *check;
		QComboBox *encoder;
		QComboBox *format;
		QComboBox *audio;
		QString encoderSettings; /* JSON */
	};
	struct PresetRow {
		QString id;
		QFrame *card;
		QPushButton *colorButton;
		QString color;
		QLineEdit *name;
	};

	QWidget *BuildGeneral();
	QWidget *BuildAudio();
	QWidget *BuildVideo();
	QWidget *BuildMarkers();
	QWidget *BuildLists(CardLists &lists, QWidget *parent);
	void PlaceCard(CardLists &lists, QFrame *card, bool active);
	void UpdateCounts(CardLists &lists);
	void FillAudio();
	void FillVideo();
	void FillPresets();
	void AddPresetRow(const MarkerPreset &preset);
	void SetPresetColor(PresetRow &row, const QString &color);
	void UpdateLossy();
	void UpdateWarning();
	void EditEncoder(int row);
	void Apply();
	Settings Collect() const;

	Settings working;
	QList<AudioCandidate> audioCandidates;
	QList<VideoCandidate> videoCandidates;
	QList<AudioRow> audioRows;
	QList<VideoRow> videoRows;
	QList<PresetRow> presetRows;

	QLineEdit *outputDir;
	QLineEdit *runFolder;
	QLineEdit *filePattern;
	QCheckBox *withRecording;
	QCheckBox *withStreaming;
	QCheckBox *withDragonCast;
	QComboBox *audioFormat;
	QSpinBox *bitrate;
	QSpinBox *warnCount;
	CardLists audioLists;
	CardLists videoLists;
	QVBoxLayout *presetList = nullptr;
	QCheckBox *wavCue;
	QLabel *videoWarning = nullptr;
	QLabel *runningNote;
};
