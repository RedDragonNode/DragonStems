/*
DragonStems - records single sources of OBS Studio into separate files
Copyright (C) 2026 RedDragonNode

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.
*/

#pragma once

#include <QFrame>
#include <QIcon>
#include <QPainter>
#include <QPixmap>
#include <QString>
#include <QStyle>
#include <QVariant>

/* The look of the lists in the settings and the dock: every entry in its
 * own rounded frame. Colours are see-through so light and dark themes work. */
inline QString CardStyleSheet()
{
	return QStringLiteral("QFrame#dsCard { background: rgba(128,128,128,0.10);"
			      " border: 1px solid rgba(128,128,128,0.25); border-radius: 8px; }"
			      "QFrame#dsCard[active=\"true\"] { background: rgba(217,46,69,0.06);"
			      " border: 1px solid rgba(217,46,69,0.38); }"
			      "QFrame#dsCard QLabel, QFrame#dsCard QCheckBox { background: transparent; }"
			      "QLabel#dsDim { color: rgba(150,150,150,1); }"
			      "QLabel#dsSection { font-weight: bold; }"
			      "QWidget#dsListBody { background: transparent; }");
}

/* A round colour swatch as an icon, for colour buttons */
inline QIcon SwatchIcon(const QString &color, int size = 16)
{
	QPixmap pixmap(size * 2, size * 2);
	pixmap.setDevicePixelRatio(2.0);
	pixmap.fill(Qt::transparent);
	QPainter painter(&pixmap);
	painter.setRenderHint(QPainter::Antialiasing);
	painter.setPen(QPen(QColor(255, 255, 255, 150), 1.5));
	painter.setBrush(QColor(color));
	painter.drawEllipse(QRectF(1, 1, size - 2, size - 2));
	return QIcon(pixmap);
}

/* A small pencil, drawn in the text colour of the theme */
inline QIcon PencilIcon(const QColor &color)
{
	QPixmap pixmap(32, 32);
	pixmap.setDevicePixelRatio(2.0);
	pixmap.fill(Qt::transparent);
	QPainter painter(&pixmap);
	painter.setRenderHint(QPainter::Antialiasing);
	painter.setPen(QPen(color, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	painter.setBrush(Qt::NoBrush);
	const QPointF body[] = {{3.0, 13.0}, {3.5, 10.5}, {11.0, 3.0}, {13.0, 5.0}, {5.5, 12.5}, {3.0, 13.0}};
	painter.drawPolyline(body, 6);
	painter.drawLine(QPointF(9.5, 4.5), QPointF(11.5, 6.5));
	return QIcon(pixmap);
}

inline QFrame *MakeCard(QWidget *parent)
{
	auto *card = new QFrame(parent);
	card->setObjectName(QStringLiteral("dsCard"));
	card->setAttribute(Qt::WA_StyledBackground, true);
	return card;
}

inline void SetCardActive(QFrame *card, bool active)
{
	if (card->property("active").toBool() == active && card->property("active").isValid())
		return;
	card->setProperty("active", active);
	card->style()->unpolish(card);
	card->style()->polish(card);
	card->update();
}
