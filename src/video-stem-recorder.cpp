/*
DragonStems - records single sources of OBS Studio into separate files
Copyright (C) 2026 RedDragonNode

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.
*/

#include "video-stem-recorder.hpp"
#include "audio-tap.hpp"

#include <plugin-support.h>

#include <algorithm>

static uint32_t EvenSize(uint32_t v)
{
	return std::max<uint32_t>(16, v & ~1u);
}

std::unique_ptr<VideoStemRecorder> VideoStemRecorder::Create(const VideoStemConfig &config, const std::string &path,
							     int index, obs_encoder_group_t *group, std::string &error)
{
	std::unique_ptr<VideoStemRecorder> r(new VideoStemRecorder());
	r->path = path;

	struct obs_video_info ovi = {};
	if (!obs_get_video_info(&ovi)) {
		error = "no video";
		return nullptr;
	}

	const QByteArray sourceName = config.source.toUtf8();
	const bool isCanvas = config.kind == VideoKind::Canvas || config.kind == VideoKind::CanvasScene;
	if (isCanvas) {
		r->canvas = obs_get_canvas_by_uuid(config.canvasUuid.toUtf8().constData());
		if (!r->canvas || obs_canvas_removed(r->canvas) || !obs_canvas_has_video(r->canvas)) {
			error = "canvas not found";
			return nullptr;
		}
		obs_canvas_get_video_info(r->canvas, &ovi);
	}

	bool sceneLike = false;
	if (config.kind == VideoKind::Canvas) {
		r->video = obs_canvas_get_video(r->canvas);
		r->width = ovi.output_width;
		r->height = ovi.output_height;
		sceneLike = true;
	} else {
		obs_source_t *src = config.kind == VideoKind::CanvasScene
					    ? obs_canvas_get_source_by_name(r->canvas, sourceName.constData())
					    : obs_get_source_by_name(sourceName.constData());
		if (!src) {
			error = "source not found";
			return nullptr;
		}
		sceneLike = obs_scene_from_source(src) || obs_group_from_source(src);

		uint32_t w = ovi.base_width, h = ovi.base_height;
		if (!sceneLike) {
			const uint32_t sw = obs_source_get_width(src), sh = obs_source_get_height(src);
			if (sw && sh) {
				w = sw;
				h = sh;
			}
		}
		r->width = EvenSize(w);
		r->height = EvenSize(h);

		if (sceneLike) {
			r->source = src;
		} else {
			/* A private scene that scales the source into the frame, so a
			 * later change of its size does not crop it */
			const std::string wrapName = "dragonstems-wrap-" + std::to_string(index);
			r->wrapper = obs_scene_create_private(wrapName.c_str());
			obs_sceneitem_t *item = obs_scene_add(r->wrapper, src);
			if (item) {
				struct vec2 bounds;
				vec2_set(&bounds, (float)r->width, (float)r->height);
				obs_sceneitem_set_bounds_type(item, OBS_BOUNDS_SCALE_INNER);
				obs_sceneitem_set_bounds_alignment(item, OBS_ALIGN_CENTER);
				obs_sceneitem_set_bounds(item, &bounds);
				obs_sceneitem_set_alignment(item, OBS_ALIGN_LEFT | OBS_ALIGN_TOP);
				struct vec2 pos = {};
				obs_sceneitem_set_pos(item, &pos);
			}
			r->source = obs_source_get_ref(obs_scene_get_source(r->wrapper));
			/* the tap below needs the real source */
			if (config.audio == VideoAudio::Source &&
			    (obs_source_get_output_flags(src) & OBS_SOURCE_AUDIO)) {
				const std::string tapName = "dragonstems-video-audio-" + std::to_string(index);
				r->tap.reset(SourceAudioTap::Create(src, tapName.c_str(),
								    config.audioPreFader ? TapPoint::PreFader
											 : TapPoint::Mixer));
			}
			obs_source_release(src);
		}

		ovi.base_width = ovi.output_width = r->width;
		ovi.base_height = ovi.output_height = r->height;
		r->view = obs_view_create();
		obs_view_set_source(r->view, 0, r->source);
		r->video = obs_view_add2(r->view, &ovi);
	}

	if (!r->video) {
		error = "could not create a video mix";
		return nullptr;
	}

	/* Video encoder */
	const QByteArray encoderId = (config.encoder.isEmpty() ? DefaultVideoEncoder() : config.encoder).toUtf8();
	const QString json = config.encoderSettings.isEmpty() ? DefaultEncoderSettings(QString::fromUtf8(encoderId))
							      : config.encoderSettings;
	obs_data_t *settings = obs_data_create_from_json(json.toUtf8().constData());
	const std::string encName = "dragonstems-video-" + std::to_string(index);
	r->videoEncoder = obs_video_encoder_create(encoderId.constData(), encName.c_str(), settings, nullptr);
	obs_data_release(settings);
	if (!r->videoEncoder) {
		error = std::string("video encoder '") + encoderId.constData() + "' not available";
		return nullptr;
	}
	obs_encoder_set_video(r->videoEncoder, r->video);
	if (group && !obs_encoder_set_group(r->videoEncoder, group)) {
		error = "could not join the encoder group";
		return nullptr;
	}

	/* Audio of the file */
	audio_t *audio = nullptr;
	if (config.audio == VideoAudio::Mix || (config.audio == VideoAudio::Source && sceneLike))
		audio = obs_get_audio();
	else if (r->tap)
		audio = r->tap->Audio();
	if (!audio) {
		/* OBS file outputs need an audio track: "no sound" is a silent one */
		const std::string silentName = "dragonstems-silence-" + std::to_string(index);
		r->tap.reset(SourceAudioTap::Create(nullptr, silentName.c_str(), TapPoint::PreFader));
		if (r->tap)
			audio = r->tap->Audio();
	}
	if (audio) {
		obs_data_t *aset = obs_data_create();
		obs_data_set_int(aset, "bitrate", 192);
		const std::string aName = "dragonstems-video-aac-" + std::to_string(index);
		r->audioEncoder = obs_audio_encoder_create("ffmpeg_aac", aName.c_str(), aset, 0, nullptr);
		obs_data_release(aset);
		if (r->audioEncoder)
			obs_encoder_set_audio(r->audioEncoder, audio);
	}

	/* Output */
	const bool mp4 = config.format == QLatin1String("mp4");
	obs_data_t *oset = obs_data_create();
	obs_data_set_string(oset, "path", path.c_str());
	const std::string outName = "dragonstems-output-" + std::to_string(index);
	r->output = obs_output_create(mp4 ? "mp4_output" : "ffmpeg_muxer", outName.c_str(), oset, nullptr);
	obs_data_release(oset);
	if (!r->output) {
		error = "could not create the file output";
		return nullptr;
	}
	obs_output_set_video_encoder(r->output, r->videoEncoder);
	if (r->audioEncoder)
		obs_output_set_audio_encoder(r->output, r->audioEncoder, 0);
	obs_output_add_packet_callback(r->output, OnPacket, r.get());
	signal_handler_connect(obs_output_get_signal_handler(r->output), "stop", OnStop, r.get());

	return r;
}

VideoStemRecorder::~VideoStemRecorder()
{
	if (output) {
		if (obs_output_active(output))
			obs_output_force_stop(output);
		signal_handler_disconnect(obs_output_get_signal_handler(output), "stop", OnStop, this);
		obs_output_remove_packet_callback(output, OnPacket, this);
		obs_output_release(output);
	}
	obs_encoder_release(audioEncoder);
	obs_encoder_release(videoEncoder);
	tap.reset();
	if (view) {
		obs_view_set_source(view, 0, nullptr);
		obs_view_remove(view);
		obs_view_destroy(view);
	}
	obs_source_release(source);
	if (wrapper)
		obs_scene_release(wrapper);
	obs_canvas_release(canvas);
}

bool VideoStemRecorder::Start(std::string &err)
{
	if (obs_output_start(output))
		return true;
	const char *last = obs_output_get_last_error(output);
	err = last && *last ? last : "the file output did not start";
	return false;
}

void VideoStemRecorder::Stop(bool force)
{
	if (!output || !obs_output_active(output))
		return;
	if (force)
		obs_output_force_stop(output);
	else
		obs_output_stop(output);
}

bool VideoStemRecorder::Active() const
{
	return output && obs_output_active(output);
}

std::string VideoStemRecorder::Error() const
{
	std::lock_guard<std::mutex> lock(errorMutex);
	return error;
}

int VideoStemRecorder::DroppedFrames() const
{
	return output ? obs_output_get_frames_dropped(output) : 0;
}

int VideoStemRecorder::TotalFrames() const
{
	return output ? obs_output_get_total_frames(output) : 0;
}

void VideoStemRecorder::AddChapter(const QString &name)
{
	if (!output || !obs_output_active(output))
		return;
	proc_handler_t *ph = obs_output_get_proc_handler(output);
	calldata_t cd;
	calldata_init(&cd);
	const QByteArray text = name.toUtf8();
	calldata_set_string(&cd, "chapter_name", text.constData());
	proc_handler_call(ph, "add_chapter", &cd);
	calldata_free(&cd);
}

uint64_t VideoStemRecorder::TotalBytes() const
{
	return output ? obs_output_get_total_bytes(output) : 0;
}

void VideoStemRecorder::OnPacket(obs_output_t *, struct encoder_packet *pkt, struct encoder_packet_time *time,
				 void *param)
{
	auto *self = static_cast<VideoStemRecorder *>(param);
	if (!pkt || pkt->type != OBS_ENCODER_VIDEO || !time || !time->cts)
		return;
	if (self->firstFrameTs.load())
		return;

	/* The earliest frame among the first packets is the first frame of
	 * the file (with B-frames the packets come out of order) */
	const uint64_t current = self->minCts.load();
	if (!current || time->cts < current)
		self->minCts = time->cts;
	if (++self->packetsSeen >= 4)
		self->firstFrameTs = self->minCts.load();
}

void VideoStemRecorder::OnStop(void *param, calldata_t *cd)
{
	auto *self = static_cast<VideoStemRecorder *>(param);
	const long long code = calldata_int(cd, "code");
	if (code != OBS_OUTPUT_SUCCESS) {
		const char *last = obs_output_get_last_error(self->output);
		std::lock_guard<std::mutex> lock(self->errorMutex);
		self->error = last && *last ? last : ("stopped with code " + std::to_string(code));
	}
	self->stopped = true;
}
