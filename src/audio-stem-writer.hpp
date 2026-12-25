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
#include <media-io/audio-io.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

/* Writes encoded or PCM audio into a file. Implemented in the .cpp. */
class AudioSink {
public:
	virtual ~AudioSink() = default;
	/* planar float samples, channels as given to Open */
	virtual bool Write(const float *const *planes, size_t frames) = 0;
	virtual bool Finish() = 0;
	virtual std::string Error() const = 0;
};

/* One audio stem: receives the audio of a SourceAudioTap and writes it, on
 * its own thread, into one file.
 *
 * Every stem of a run writes from the same start timestamp on (SetStart),
 * sample by sample on one timeline: a sample's place in the file follows
 * from its timestamp, gaps are filled with silence. So all stems of a run
 * line up sample-exactly with each other and with the video files, whose
 * encoders start on the same frame. */
class AudioStemWriter {
public:
	AudioStemWriter(std::string path, AudioFormat format, int bitrateKbps, size_t channels, uint32_t rate,
			bool mono);
	~AudioStemWriter();

	/* Opens the file. False and Error() on failure. */
	bool Open();
	void Connect(audio_t *audio);
	void Disconnect();

	/* Timestamp (os_gettime_ns) of the first sample of the file */
	void SetStart(uint64_t ts);
	/* The file ends at this timestamp; the thread finishes as soon as the
	 * audio up to there has arrived (or after a timeout) */
	void RequestStop(uint64_t ts);
	/* Waits for the thread and closes the file */
	void Join();

	bool Failed() const { return failed.load(); }
	/* The thread has closed the file */
	bool Finished() const { return finished.load(); }
	std::string Error() const;
	const std::string &Path() const { return path; }

	AudioStemWriter(const AudioStemWriter &) = delete;
	AudioStemWriter &operator=(const AudioStemWriter &) = delete;

private:
	struct Chunk {
		uint64_t ts = 0;
		uint32_t frames = 0;
		std::vector<float> data[MAX_AUDIO_CHANNELS];
	};

	static void OnAudio(void *param, size_t mixIdx, struct audio_data *data);
	void Run();
	bool WriteChunk(Chunk &chunk);
	bool WriteSilence(uint64_t frames);
	void Fail(const std::string &message);

	std::string path;
	AudioFormat format;
	int bitrate;
	size_t inChannels;
	size_t outChannels;
	uint32_t rate;
	bool mono;

	std::unique_ptr<AudioSink> sink;
	audio_t *connected = nullptr;

	std::mutex mutex;
	std::condition_variable cv;
	std::deque<Chunk> queue;
	uint64_t startTs = 0;
	uint64_t stopTs = 0;
	uint64_t stopRequestedAt = 0;
	bool quit = false;

	/* thread only */
	uint64_t written = 0; /* samples in the file */
	std::vector<float> scratch[MAX_AUDIO_CHANNELS];

	std::thread thread;
	std::atomic<bool> failed{false};
	std::atomic<bool> finished{false};
	mutable std::mutex errorMutex;
	std::string error;
};
