/*
DragonStems - records single sources of OBS Studio into separate files
Copyright (C) 2026 RedDragonNode

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.
*/

#include "markers.hpp"

#include <QDir>
#include <QFile>
#include <QStringList>
#include <QTextStream>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#ifdef _WIN32
#include <io.h>
#endif

QString FormatMarkerTime(double seconds)
{
	if (seconds < 0)
		seconds = 0;
	const qint64 ms = llround(seconds * 1000.0);
	const qint64 h = ms / 3600000, m = (ms / 60000) % 60, s = (ms / 1000) % 60, f = ms % 1000;
	const QString rest = QStringLiteral("%1:%2.%3")
				     .arg(m, h ? 2 : 1, 10, QLatin1Char('0'))
				     .arg(s, 2, 10, QLatin1Char('0'))
				     .arg(f, 3, 10, QLatin1Char('0'));
	return h ? QStringLiteral("%1:%2").arg(h).arg(rest) : rest;
}

bool ParseMarkerTime(const QString &text, double *seconds)
{
	const QStringList parts = text.trimmed().replace(QLatin1Char(','), QLatin1Char('.')).split(QLatin1Char(':'));
	if (parts.isEmpty() || parts.size() > 3)
		return false;
	double total = 0;
	for (int i = 0; i < parts.size(); i++) {
		bool ok = false;
		const double v = parts[i].toDouble(&ok);
		if (!ok || v < 0 || (i > 0 && v >= 60))
			return false;
		if (i < parts.size() - 1 && parts[i].contains(QLatin1Char('.')))
			return false;
		total = total * 60 + v;
	}
	*seconds = total;
	return true;
}

namespace {

uint32_t Get32(const uint8_t *p)
{
	uint32_t v;
	memcpy(&v, p, 4);
	return v;
}

void Add32(std::vector<uint8_t> &out, uint32_t v)
{
	const uint8_t *p = reinterpret_cast<const uint8_t *>(&v);
	out.insert(out.end(), p, p + 4);
}

void AddTag(std::vector<uint8_t> &out, const char *tag)
{
	out.insert(out.end(), tag, tag + 4);
}

struct FileCloser {
	FILE *f;
	~FileCloser()
	{
		if (f)
			fclose(f);
	}
};

} // namespace

bool WriteWavMarkers(const QString &path, const QList<RunMarker> &markers, uint32_t sampleRate, QString *error)
{
#ifdef _WIN32
	FILE *f = _wfopen(reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(path).utf16()), L"r+b");
#else
	FILE *f = fopen(path.toUtf8().constData(), "r+b");
#endif
	FileCloser closer{f};
	auto fail = [error](const QString &why) {
		if (error)
			*error = why;
		return false;
	};
	if (!f)
		return fail(QStringLiteral("cannot open the file"));

	uint8_t head[12];
	if (fread(head, 1, 12, f) != 12 || memcmp(head + 8, "WAVE", 4) != 0)
		return fail(QStringLiteral("not a WAV file"));
	const bool rf64 = memcmp(head, "RF64", 4) == 0;
	if (!rf64 && memcmp(head, "RIFF", 4) != 0)
		return fail(QStringLiteral("not a WAV file"));

	/* Find the data chunk; everything after it was written by us */
	uint64_t ds64Data = 0;
	int64_t pos = 12, dataEnd = -1;
	_fseeki64(f, 0, SEEK_END);
	const int64_t fileSize = _ftelli64(f);
	while (pos + 8 <= fileSize) {
		uint8_t ch[8];
		_fseeki64(f, pos, SEEK_SET);
		if (fread(ch, 1, 8, f) != 8)
			break;
		uint64_t size = Get32(ch + 4);
		if (memcmp(ch, "ds64", 4) == 0 && size >= 16) {
			uint8_t d[16];
			if (fread(d, 1, 16, f) == 16)
				memcpy(&ds64Data, d + 8, 8);
		}
		if (memcmp(ch, "data", 4) == 0) {
			if (rf64 && size == 0xFFFFFFFFULL)
				size = ds64Data;
			dataEnd = pos + 8 + (int64_t)size;
			break;
		}
		pos += 8 + (int64_t)size + (size & 1);
	}
	if (dataEnd < 0 || dataEnd > fileSize)
		return fail(QStringLiteral("no complete data chunk"));

	std::vector<uint8_t> tail;
	if (dataEnd & 1)
		tail.push_back(0);
	if (!markers.isEmpty()) {
		AddTag(tail, "cue ");
		Add32(tail, 4 + 24 * (uint32_t)markers.size());
		Add32(tail, (uint32_t)markers.size());
		for (int i = 0; i < markers.size(); i++) {
			const double s = std::max(0.0, markers[i].seconds);
			const uint32_t sample = (uint32_t)std::min(4294967295.0, std::floor(s * sampleRate + 0.5));
			Add32(tail, (uint32_t)i + 1);
			Add32(tail, sample);
			AddTag(tail, "data");
			Add32(tail, 0);
			Add32(tail, 0);
			Add32(tail, sample);
		}
		std::vector<uint8_t> adtl;
		AddTag(adtl, "adtl");
		for (int i = 0; i < markers.size(); i++) {
			const QByteArray text = markers[i].name.toUtf8();
			AddTag(adtl, "labl");
			Add32(adtl, 4 + (uint32_t)text.size() + 1);
			Add32(adtl, (uint32_t)i + 1);
			adtl.insert(adtl.end(), text.begin(), text.end());
			adtl.push_back(0);
			if ((text.size() + 1) & 1)
				adtl.push_back(0);
		}
		AddTag(tail, "LIST");
		Add32(tail, (uint32_t)adtl.size());
		tail.insert(tail.end(), adtl.begin(), adtl.end());
	}

	const uint64_t newEnd = (uint64_t)dataEnd + tail.size();
	if (!rf64 && newEnd - 8 > 0xFFFFFFFFULL)
		return fail(QStringLiteral("the file is too large for markers"));

#ifdef _WIN32
	fflush(f);
	if (_chsize_s(_fileno(f), dataEnd) != 0)
		return fail(QStringLiteral("cannot change the file"));
#endif
	_fseeki64(f, dataEnd, SEEK_SET);
	if (!tail.empty() && fwrite(tail.data(), 1, tail.size(), f) != tail.size())
		return fail(QStringLiteral("cannot write the markers"));

	if (rf64) {
		/* ds64 sits right after the RIFF header (we write it there) */
		uint8_t ch[8];
		_fseeki64(f, 12, SEEK_SET);
		if (fread(ch, 1, 8, f) == 8 && memcmp(ch, "ds64", 4) == 0) {
			const uint64_t riff = newEnd - 8;
			_fseeki64(f, 20, SEEK_SET);
			fwrite(&riff, 8, 1, f);
		}
	} else {
		const uint32_t riff = (uint32_t)(newEnd - 8);
		_fseeki64(f, 4, SEEK_SET);
		fwrite(&riff, 4, 1, f);
	}
	if (fflush(f) != 0)
		return fail(QStringLiteral("cannot write the markers"));
	return true;
}

static QString CsvField(QString text)
{
	if (text.contains(QLatin1Char(',')) || text.contains(QLatin1Char('"')) || text.contains(QLatin1Char('\n')))
		return QLatin1Char('"') + text.replace(QLatin1String("\""), QLatin1String("\"\"")) + QLatin1Char('"');
	return text;
}

void WriteMarkerFiles(const QString &folder, const QList<RunMarker> &markers)
{
	const QString csvPath = QDir(folder).filePath(QStringLiteral("markers.csv"));
	const QString txtPath = QDir(folder).filePath(QStringLiteral("markers-audacity.txt"));
	if (markers.isEmpty()) {
		QFile::remove(csvPath);
		QFile::remove(txtPath);
		return;
	}

	QFile csv(csvPath);
	if (csv.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		QTextStream out(&csv);
		out << "#,Name,Start,End,Length,Color\n";
		for (int i = 0; i < markers.size(); i++) {
			QString color = markers[i].color;
			color.remove(QLatin1Char('#'));
			out << "M" << (i + 1) << "," << CsvField(markers[i].name) << ","
			    << QString::number(markers[i].seconds, 'f', 3) << ",,," << color << "\n";
		}
	}

	QFile txt(txtPath);
	if (txt.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		QTextStream out(&txt);
		for (const RunMarker &m : markers) {
			const QString t = QString::number(m.seconds, 'f', 6);
			QString name = m.name;
			name.replace(QLatin1Char('\t'), QLatin1Char(' ')).replace(QLatin1Char('\n'), QLatin1Char(' '));
			out << t << "\t" << t << "\t" << name << "\n";
		}
	}
}
