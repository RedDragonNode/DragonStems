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

#include <obs.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <string>

class SourceAudioTap;

/* One video stem: a source, scene or canvas rendered in its own resolution
 * (independent of the program), encoded with its own encoder and written
 * into its own file.
 *
 * All video encoders of a run share one encoder group, so libobs starts
 * them on the same frame. */
class VideoStemRecorder {
public:
	/* nullptr and error on failure */
	static std::unique_ptr<VideoStemRecorder> Create(const VideoStemConfig &config, const std::string &path,
							 int index, obs_encoder_group_t *group, std::string &error);
	~VideoStemRecorder();

	bool Start(std::string &error);
	/* force: end at once, for an output that never got data */
	void Stop(bool force = false);
	bool Active() const;

	/* Timestamp (os_gettime_ns) of the file's first frame, 0 until known */
	uint64_t FirstFrameTs() const { return firstFrameTs.load(); }
	/* Earliest frame seen so far, for very short files */
	uint64_t EarliestFrameTs() const { return minCts.load(); }

	/* Set when the output stopped with an error */
	std::string Error() const;
	int DroppedFrames() const;
	int TotalFrames() const;
	uint64_t TotalBytes() const;
	/* A chapter at this moment (MP4 only, OBS' hybrid MP4 output) */
	void AddChapter(const QString &name);
	uint32_t Width() const { return width; }
	uint32_t Height() const { return height; }
	const std::string &Path() const { return path; }
	bool Stopped() const { return stopped.load(); }

	VideoStemRecorder(const VideoStemRecorder &) = delete;
	VideoStemRecorder &operator=(const VideoStemRecorder &) = delete;

private:
	VideoStemRecorder() = default;

	static void OnPacket(obs_output_t *output, struct encoder_packet *pkt, struct encoder_packet_time *time,
			     void *param);
	static void OnStop(void *param, calldata_t *cd);

	std::string path;
	uint32_t width = 0;
	uint32_t height = 0;

	obs_source_t *source = nullptr; /* what the view renders */
	obs_scene_t *wrapper = nullptr; /* private scene that fits a plain source */
	obs_canvas_t *canvas = nullptr; /* Canvas, CanvasScene */
	obs_view_t *view = nullptr;
	video_t *video = nullptr;
	std::unique_ptr<SourceAudioTap> tap;
	obs_encoder_t *videoEncoder = nullptr;
	obs_encoder_t *audioEncoder = nullptr;
	obs_output_t *output = nullptr;

	std::atomic<uint64_t> firstFrameTs{0};
	std::atomic<int> packetsSeen{0};
	std::atomic<uint64_t> minCts{0};
	std::atomic<bool> stopped{false};
	mutable std::mutex errorMutex;
	std::string error;
};
