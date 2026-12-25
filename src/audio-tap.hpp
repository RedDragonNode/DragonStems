/*
DragonStems - records single sources of OBS Studio into separate files
Copyright (C) 2026 RedDragonNode

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.
*/

#pragma once

#include <obs.h>
#include <media-io/audio-io.h>

#include <deque>
#include <mutex>

/* Where the sound of a source is taken */
enum class TapPoint {
	/* After the source's filters, before fader and mute */
	PreFader,
	/* As heard in the OBS mixer: filters, fader and mute applied, silent
	 * while the source is not active or is set to monitor only */
	Mixer,
};

/* The sound of one audio source as an own audio output. Anything connected
 * to it (an OBS audio encoder or audio_output_connect) receives just this
 * source, with real timestamps, without touching the source's track routing.
 *
 * Based on the audio tap of DragonCast: samples are placed by their
 * timestamps and handed out with a fixed delay, so the output timeline is
 * continuous and in sync with the video. */
class SourceAudioTap {
public:
	/* nullptr if the audio output could not be opened. Without a source
	 * it is a silent audio output. */
	static SourceAudioTap *Create(obs_source_t *source, const char *name, TapPoint point);
	~SourceAudioTap();

	audio_t *Audio() const { return audio; }
	size_t Channels() const { return channels; }
	uint32_t SampleRate() const { return rate; }

	SourceAudioTap(const SourceAudioTap &) = delete;
	SourceAudioTap &operator=(const SourceAudioTap &) = delete;

private:
	SourceAudioTap() = default;

	static void OnCapture(void *param, obs_source_t *source, const struct audio_data *data, bool muted);
	static bool OnInput(void *param, uint64_t startTs, uint64_t endTs, uint64_t *newTs, uint32_t mixers,
			    struct audio_output_data *mixes);

	obs_weak_source_t *weakSource = nullptr;
	audio_t *audio = nullptr;
	TapPoint point = TapPoint::PreFader;

	std::mutex mutex;
	std::deque<float> buffer[MAX_AUDIO_CHANNELS];
	uint64_t bufferTs = 0; /* timestamp of the first buffered sample */
	size_t channels = 2;
	uint32_t rate = 48000;
	/* system time minus source time, for sources with own timestamps */
	int64_t timingAdjust = 0;
	bool haveAdjust = false;
};
