/*
DragonStems - records single sources of OBS Studio into separate files
Copyright (C) 2026 RedDragonNode

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.
*/

#include "source-list.hpp"

#include <obs.h>
#include <obs-module.h>

#include <QCollator>
#include <algorithm>

VideoStemConfig VideoCandidate::ToConfig() const
{
	VideoStemConfig c;
	c.kind = kind;
	c.source = source;
	c.canvasUuid = canvasUuid;
	c.encoder = DefaultVideoEncoder();
	c.encoderSettings = DefaultEncoderSettings(c.encoder);
	c.audio = (isScene || kind == VideoKind::Canvas) ? VideoAudio::None
							 : (hasAudio ? VideoAudio::Source : VideoAudio::None);
	return c;
}

static QString TypeName(obs_source_t *source)
{
	const char *name = obs_source_get_display_name(obs_source_get_id(source));
	return QString::fromUtf8(name ? name : obs_source_get_id(source));
}

static void SortByName(QList<AudioCandidate> &list)
{
	QCollator collator;
	collator.setNumericMode(true);
	std::sort(list.begin(), list.end(), [&](const AudioCandidate &a, const AudioCandidate &b) {
		return collator.compare(a.name, b.name) < 0;
	});
}

QList<AudioCandidate> AudioCandidates()
{
	QList<AudioCandidate> list;
	auto add = [](void *param, obs_source_t *source) {
		auto *l = static_cast<QList<AudioCandidate> *>(param);
		const uint32_t flags = obs_source_get_output_flags(source);
		if (!(flags & OBS_SOURCE_AUDIO) || obs_source_get_type(source) != OBS_SOURCE_TYPE_INPUT)
			return true;
		const char *name = obs_source_get_name(source);
		if (!name || !*name)
			return true;
		AudioCandidate c;
		c.name = QString::fromUtf8(name);
		c.type = TypeName(source);
		for (const AudioCandidate &e : *l) {
			if (e.name == c.name)
				return true;
		}
		*l << c;
		return true;
	};
	obs_enum_sources(add, &list);
	/* Desktop audio and mic/aux of the audio settings */
	for (uint32_t ch = 0; ch < MAX_CHANNELS; ch++) {
		obs_source_t *source = obs_get_output_source(ch);
		if (source) {
			add(&list, source);
			obs_source_release(source);
		}
	}
	SortByName(list);
	return list;
}

QList<VideoCandidate> VideoCandidates()
{
	QList<VideoCandidate> scenes, sources, canvases;
	const QString sceneGroup = QString::fromUtf8(obs_module_text("Group.Scenes"));
	const QString sourceGroup = QString::fromUtf8(obs_module_text("Group.Sources"));

	struct obs_video_info ovi = {};
	obs_get_video_info(&ovi);

	struct Ctx {
		QList<VideoCandidate> *list;
		QString group;
		uint32_t w, h;
	};

	Ctx sceneCtx{&scenes, sceneGroup, ovi.base_width, ovi.base_height};
	obs_enum_scenes(
		[](void *param, obs_source_t *source) {
			auto *ctx = static_cast<Ctx *>(param);
			if (obs_source_is_group(source))
				return true;
			VideoCandidate c;
			c.source = QString::fromUtf8(obs_source_get_name(source));
			c.label = c.source;
			c.group = ctx->group;
			c.isScene = true;
			c.width = ctx->w;
			c.height = ctx->h;
			*ctx->list << c;
			return true;
		},
		&sceneCtx);

	Ctx sourceCtx{&sources, sourceGroup, 0, 0};
	obs_enum_sources(
		[](void *param, obs_source_t *source) {
			auto *ctx = static_cast<Ctx *>(param);
			const uint32_t flags = obs_source_get_output_flags(source);
			if (!(flags & OBS_SOURCE_VIDEO) || obs_source_get_type(source) != OBS_SOURCE_TYPE_INPUT)
				return true;
			VideoCandidate c;
			c.source = QString::fromUtf8(obs_source_get_name(source));
			c.label = QStringLiteral("%1 — %2").arg(c.source, TypeName(source));
			c.group = ctx->group;
			c.hasAudio = flags & OBS_SOURCE_AUDIO;
			c.width = obs_source_get_width(source);
			c.height = obs_source_get_height(source);
			*ctx->list << c;
			return true;
		},
		&sourceCtx);

	QCollator collator;
	collator.setNumericMode(true);
	std::sort(sources.begin(), sources.end(), [&](const VideoCandidate &a, const VideoCandidate &b) {
		return collator.compare(a.source, b.source) < 0;
	});

	/* Other canvases, for example those of DragonCast */
	obs_canvas_t *mainCanvas = obs_get_main_canvas();
	struct CanvasCtx {
		QList<VideoCandidate> *list;
		obs_canvas_t *main;
	} canvasCtx{&canvases, mainCanvas};
	obs_enum_canvases(
		[](void *param, obs_canvas_t *canvas) {
			auto *ctx = static_cast<CanvasCtx *>(param);
			if (canvas == ctx->main || obs_canvas_removed(canvas) || !obs_canvas_has_video(canvas))
				return true;
			if (obs_canvas_get_flags(canvas) & EPHEMERAL)
				return true;
			struct obs_video_info cvi = {};
			obs_canvas_get_video_info(canvas, &cvi);
			const QString name = QString::fromUtf8(obs_canvas_get_name(canvas));
			const QString uuid = QString::fromUtf8(obs_canvas_get_uuid(canvas));

			VideoCandidate whole;
			whole.kind = VideoKind::Canvas;
			whole.source = name;
			whole.canvasUuid = uuid;
			whole.label = QString::fromUtf8(obs_module_text("Video.WholeCanvas")).arg(name);
			whole.group = QString::fromUtf8(obs_module_text("Group.Canvas")).arg(name);
			whole.isScene = true;
			whole.width = cvi.output_width;
			whole.height = cvi.output_height;
			*ctx->list << whole;

			struct SceneCtx {
				QList<VideoCandidate> *list;
				VideoCandidate base;
			} sc{ctx->list, whole};
			obs_canvas_enum_scenes(
				canvas,
				[](void *p, obs_source_t *scene) {
					auto *s = static_cast<SceneCtx *>(p);
					if (obs_source_is_group(scene))
						return true;
					VideoCandidate c = s->base;
					c.kind = VideoKind::CanvasScene;
					c.source = QString::fromUtf8(obs_source_get_name(scene));
					c.label = c.source;
					*s->list << c;
					return true;
				},
				&sc);
			return true;
		},
		&canvasCtx);
	obs_canvas_release(mainCanvas);

	return scenes + sources + canvases;
}

QList<QPair<QString, QString>> VideoEncoders()
{
	QList<QPair<QString, QString>> list;
	const char *id;
	for (size_t i = 0; obs_enum_encoder_types(i, &id); i++) {
		if (obs_get_encoder_type(id) != OBS_ENCODER_VIDEO)
			continue;
		const uint32_t caps = obs_get_encoder_caps(id);
		if (caps & (OBS_ENCODER_CAP_DEPRECATED | OBS_ENCODER_CAP_INTERNAL))
			continue;
		const char *name = obs_encoder_get_display_name(id);
		list << qMakePair(QString::fromUtf8(id), QString::fromUtf8(name ? name : id));
	}
	return list;
}

bool IsNvencEncoder(const QString &id)
{
	return id.contains(QStringLiteral("nvenc"), Qt::CaseInsensitive);
}
