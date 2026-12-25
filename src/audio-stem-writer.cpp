/*
DragonStems - records single sources of OBS Studio into separate files
Copyright (C) 2026 RedDragonNode

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.
*/

#include "audio-stem-writer.hpp"

#include <plugin-support.h>
#include <util/bmem.h>
#include <util/platform.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/audio_fifo.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
}

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

/* Keep at most this much audio while waiting for the start timestamp */
static constexpr uint64_t kMaxWaitNs = 15000000000ULL;
/* After a stop request, wait at most this long for the remaining audio */
static constexpr uint64_t kStopTimeoutNs = 3000000000ULL;
/* Timestamps closer than this (in samples) to the expected place count as
 * continuous: rounding of nanoseconds, not a real gap */
static constexpr int64_t kSlackFrames = 2;

/* ------------------------------------------------------------------------ */
/* WAV / RF64                                                                */

class WavSink : public AudioSink {
public:
	WavSink(size_t channels, uint32_t rate, int bits, bool isFloat)
		: channels(channels),
		  rate(rate),
		  bits(bits),
		  isFloat(isFloat)
	{
	}

	~WavSink() override
	{
		if (file)
			fclose(file);
	}

	bool Open(const std::string &path)
	{
		wchar_t *wpath = nullptr;
		os_utf8_to_wcs_ptr(path.c_str(), 0, &wpath);
		file = wpath ? _wfopen(wpath, L"wb") : nullptr;
		bfree(wpath);
		if (!file) {
			error = "cannot create file";
			return false;
		}
		setvbuf(file, nullptr, _IOFBF, 1 << 20);
		WriteHeader();
		lastHeaderUpdate = os_gettime_ns();
		return !ferror(file);
	}

	bool Write(const float *const *planes, size_t frames) override
	{
		const size_t bytesPerSample = (size_t)bits / 8;
		buffer.resize(frames * channels * bytesPerSample);
		uint8_t *out = buffer.data();
		for (size_t i = 0; i < frames; i++) {
			for (size_t ch = 0; ch < channels; ch++) {
				const float v = planes[ch] ? planes[ch][i] : 0.0f;
				if (isFloat) {
					memcpy(out, &v, 4);
					out += 4;
					continue;
				}
				const float c = std::clamp(v, -1.0f, 1.0f);
				if (bits == 16) {
					const int16_t s = (int16_t)lrintf(c * 32767.0f);
					memcpy(out, &s, 2);
					out += 2;
				} else {
					const int32_t s = (int32_t)lrint((double)c * 8388607.0);
					out[0] = (uint8_t)(s & 0xff);
					out[1] = (uint8_t)((s >> 8) & 0xff);
					out[2] = (uint8_t)((s >> 16) & 0xff);
					out += 3;
				}
			}
		}
		if (fwrite(buffer.data(), 1, buffer.size(), file) != buffer.size()) {
			error = "write failed (disk full?)";
			return false;
		}
		dataBytes += buffer.size();
		sampleFrames += frames;

		/* Keep the header current, so a crash leaves a readable file */
		const uint64_t now = os_gettime_ns();
		if (now - lastHeaderUpdate > 1000000000ULL) {
			lastHeaderUpdate = now;
			UpdateHeader();
		}
		return true;
	}

	bool Finish() override
	{
		if (!file)
			return true;
		/* RIFF chunks need an even size */
		if (dataBytes & 1)
			fputc(0, file);
		UpdateHeader();
		const bool ok = fclose(file) == 0;
		file = nullptr;
		if (!ok)
			error = "closing the file failed";
		return ok;
	}

	std::string Error() const override { return error; }

private:
	/* RIFF header, JUNK placeholder for ds64, fmt, (fact), data */
	uint32_t FmtSize() const { return UseExtensible() ? 40 : (isFloat ? 18 : 16); }
	bool UseExtensible() const { return channels > 2; }

	void Put16(uint16_t v) { fwrite(&v, 2, 1, file); }
	void Put32(uint32_t v) { fwrite(&v, 4, 1, file); }
	void Put64(uint64_t v) { fwrite(&v, 8, 1, file); }
	void PutTag(const char *tag) { fwrite(tag, 1, 4, file); }

	void WriteHeader()
	{
		PutTag("RIFF");
		Put32(0);
		PutTag("WAVE");

		/* Room for the ds64 chunk should the file pass 4 GB (RF64) */
		PutTag("JUNK");
		Put32(28);
		for (int i = 0; i < 28; i++)
			fputc(0, file);

		const uint16_t blockAlign = (uint16_t)(channels * (size_t)bits / 8);
		PutTag("fmt ");
		Put32(FmtSize());
		Put16(UseExtensible() ? 0xFFFE : (isFloat ? 3 : 1));
		Put16((uint16_t)channels);
		Put32(rate);
		Put32(rate * blockAlign);
		Put16(blockAlign);
		Put16((uint16_t)bits);
		if (UseExtensible()) {
			Put16(22);
			Put16((uint16_t)bits);
			Put32(ChannelMask());
			/* KSDATAFORMAT_SUBTYPE_PCM / _IEEE_FLOAT */
			static const uint8_t tail[14] = {0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80,
							 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71};
			Put16(isFloat ? 3 : 1);
			fwrite(tail, 1, sizeof(tail), file);
		} else if (isFloat) {
			Put16(0);
		}

		if (isFloat) {
			PutTag("fact");
			Put32(4);
			factPos = _ftelli64(file);
			Put32(0);
		}

		PutTag("data");
		dataSizePos = _ftelli64(file);
		Put32(0);
		dataStart = _ftelli64(file);
	}

	uint32_t ChannelMask() const
	{
		switch (channels) {
		case 3:
			return 0x7; /* 2.1 as FL FR FC is the closest OBS layout */
		case 4:
			return 0x33;
		case 5:
			return 0x37;
		case 6:
			return 0x3F;
		case 8:
			return 0x63F;
		default:
			return 0;
		}
	}

	void UpdateHeader()
	{
		fflush(file);
		const int64_t end = _ftelli64(file);
		const uint64_t riffSize = (uint64_t)end - 8;
		const bool rf64 = riffSize > 0xFFFFFFFFULL || dataBytes > 0xFFFFFFFFULL;

		_fseeki64(file, 0, SEEK_SET);
		PutTag(rf64 ? "RF64" : "RIFF");
		Put32(rf64 ? 0xFFFFFFFFU : (uint32_t)riffSize);
		_fseeki64(file, 12, SEEK_SET);
		if (rf64) {
			PutTag("ds64");
			Put32(28);
			Put64(riffSize);
			Put64(dataBytes);
			Put64(sampleFrames);
			Put32(0);
		}
		if (factPos > 0) {
			_fseeki64(file, factPos, SEEK_SET);
			Put32(rf64 ? 0xFFFFFFFFU : (uint32_t)sampleFrames);
		}
		_fseeki64(file, dataSizePos, SEEK_SET);
		Put32(rf64 ? 0xFFFFFFFFU : (uint32_t)dataBytes);
		_fseeki64(file, end, SEEK_SET);
	}

	size_t channels;
	uint32_t rate;
	int bits;
	bool isFloat;
	FILE *file = nullptr;
	int64_t dataSizePos = 0;
	int64_t dataStart = 0;
	int64_t factPos = 0;
	uint64_t dataBytes = 0;
	uint64_t sampleFrames = 0;
	uint64_t lastHeaderUpdate = 0;
	std::vector<uint8_t> buffer;
	std::string error;
};

/* ------------------------------------------------------------------------ */
/* FLAC, MP3, AAC, Opus through FFmpeg (the libraries that ship with OBS)    */

static std::string AvError(int err)
{
	char buf[AV_ERROR_MAX_STRING_SIZE] = {};
	av_strerror(err, buf, sizeof(buf));
	return buf;
}

class LibavSink : public AudioSink {
public:
	LibavSink(AudioFormat format, size_t channels, uint32_t rate, int bitrateKbps)
		: format(format),
		  channels(channels),
		  inRate(rate),
		  bitrate(bitrateKbps)
	{
	}

	~LibavSink() override { Cleanup(); }

	bool Open(const std::string &path)
	{
		const AVCodec *codec = nullptr;
		AVSampleFormat preferred = AV_SAMPLE_FMT_FLTP;
		outRate = inRate;
		switch (format) {
		case AudioFormat::Flac16:
			codec = avcodec_find_encoder(AV_CODEC_ID_FLAC);
			preferred = AV_SAMPLE_FMT_S16;
			break;
		case AudioFormat::Flac24:
			codec = avcodec_find_encoder(AV_CODEC_ID_FLAC);
			preferred = AV_SAMPLE_FMT_S32;
			break;
		case AudioFormat::Mp3:
			codec = avcodec_find_encoder_by_name("libmp3lame");
			preferred = AV_SAMPLE_FMT_FLTP;
			break;
		case AudioFormat::Aac:
			codec = avcodec_find_encoder_by_name("aac");
			preferred = AV_SAMPLE_FMT_FLTP;
			break;
		case AudioFormat::Opus:
			codec = avcodec_find_encoder_by_name("libopus");
			if (!codec)
				codec = avcodec_find_encoder(AV_CODEC_ID_OPUS);
			preferred = AV_SAMPLE_FMT_FLT;
			outRate = 48000; /* Opus only knows 48 kHz (and lower) */
			break;
		default:
			break;
		}
		if (!codec) {
			error = "audio encoder not available in this OBS";
			return false;
		}

		int err = avformat_alloc_output_context2(&fmt, nullptr, nullptr, path.c_str());
		if (err < 0 || !fmt) {
			error = "no muxer for this file type: " + AvError(err);
			return false;
		}

		ctx = avcodec_alloc_context3(codec);
		ctx->sample_rate = (int)outRate;
		av_channel_layout_default(&ctx->ch_layout, (int)channels);
		ctx->sample_fmt = PickSampleFormat(codec, preferred);
		if (format == AudioFormat::Flac24)
			ctx->bits_per_raw_sample = 24;
		if (AudioFormatLossy(format))
			ctx->bit_rate = (int64_t)bitrate * 1000;
		ctx->time_base = AVRational{1, (int)outRate};
		if (fmt->oformat->flags & AVFMT_GLOBALHEADER)
			ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
		if (codec->capabilities & AV_CODEC_CAP_EXPERIMENTAL)
			ctx->strict_std_compliance = FF_COMPLIANCE_EXPERIMENTAL;

		err = avcodec_open2(ctx, codec, nullptr);
		if (err < 0) {
			error = "audio encoder failed to start: " + AvError(err);
			return false;
		}

		stream = avformat_new_stream(fmt, nullptr);
		avcodec_parameters_from_context(stream->codecpar, ctx);
		stream->time_base = ctx->time_base;

		err = avio_open(&fmt->pb, path.c_str(), AVIO_FLAG_WRITE);
		if (err < 0) {
			error = "cannot create file: " + AvError(err);
			return false;
		}
		err = avformat_write_header(fmt, nullptr);
		if (err < 0) {
			error = "cannot write file header: " + AvError(err);
			return false;
		}
		headerWritten = true;

		AVChannelLayout layout;
		av_channel_layout_default(&layout, (int)channels);
		err = swr_alloc_set_opts2(&swr, &ctx->ch_layout, ctx->sample_fmt, (int)outRate, &layout,
					  AV_SAMPLE_FMT_FLTP, (int)inRate, 0, nullptr);
		av_channel_layout_uninit(&layout);
		if (err < 0 || swr_init(swr) < 0) {
			error = "sample conversion failed to start";
			return false;
		}

		frameSize = ctx->frame_size > 0 ? ctx->frame_size : 1024;
		fifo = av_audio_fifo_alloc(ctx->sample_fmt, (int)channels, frameSize * 4);
		frame = av_frame_alloc();
		packet = av_packet_alloc();
		return true;
	}

	bool Write(const float *const *planes, size_t frames) override
	{
		if (!ConvertIntoFifo((const uint8_t **)planes, (int)frames))
			return false;
		while (av_audio_fifo_size(fifo) >= frameSize) {
			if (!EncodeFromFifo(frameSize))
				return false;
		}
		return true;
	}

	bool Finish() override
	{
		if (!headerWritten) {
			Cleanup();
			return true;
		}
		bool ok = ConvertIntoFifo(nullptr, 0); /* resampler tail */
		if (ok && av_audio_fifo_size(fifo) > 0) {
			const int rest = av_audio_fifo_size(fifo);
			const bool small = (ctx->codec->capabilities & AV_CODEC_CAP_SMALL_LAST_FRAME) ||
					   (ctx->codec->capabilities & AV_CODEC_CAP_VARIABLE_FRAME_SIZE);
			ok = EncodeFromFifo(small ? rest : frameSize);
		}
		if (ok)
			ok = Drain(nullptr);
		const int err = av_write_trailer(fmt);
		if (ok && err < 0) {
			error = "cannot finish the file: " + AvError(err);
			ok = false;
		}
		Cleanup();
		return ok;
	}

	std::string Error() const override { return error; }

private:
	static AVSampleFormat PickSampleFormat(const AVCodec *codec, AVSampleFormat preferred)
	{
		const void *configs = nullptr;
		int num = 0;
		if (avcodec_get_supported_config(nullptr, codec, AV_CODEC_CONFIG_SAMPLE_FORMAT, 0, &configs, &num) <
			    0 ||
		    !configs || num <= 0)
			return preferred;
		const auto *fmts = static_cast<const AVSampleFormat *>(configs);
		for (int i = 0; i < num; i++) {
			if (fmts[i] == preferred)
				return preferred;
		}
		/* Same sample type, other layout (planar/packed) */
		for (int i = 0; i < num; i++) {
			if (av_get_packed_sample_fmt(fmts[i]) == av_get_packed_sample_fmt(preferred))
				return fmts[i];
		}
		return fmts[0];
	}

	bool ConvertIntoFifo(const uint8_t **in, int frames)
	{
		const int maxOut = swr_get_out_samples(swr, frames);
		if (maxOut <= 0)
			return true;
		uint8_t **out = nullptr;
		if (av_samples_alloc_array_and_samples(&out, nullptr, (int)channels, maxOut, ctx->sample_fmt, 0) < 0) {
			error = "out of memory";
			return false;
		}
		const int got = swr_convert(swr, out, maxOut, in, frames);
		bool ok = got >= 0;
		if (ok && got > 0)
			ok = av_audio_fifo_write(fifo, (void **)out, got) == got;
		av_freep(&out[0]);
		av_freep(&out);
		if (!ok)
			error = "sample conversion failed";
		return ok;
	}

	bool EncodeFromFifo(int samples)
	{
		av_frame_unref(frame);
		frame->nb_samples = samples;
		frame->format = ctx->sample_fmt;
		frame->sample_rate = ctx->sample_rate;
		av_channel_layout_copy(&frame->ch_layout, &ctx->ch_layout);
		if (av_frame_get_buffer(frame, 0) < 0) {
			error = "out of memory";
			return false;
		}
		const int avail = av_audio_fifo_size(fifo);
		const int read = av_audio_fifo_read(fifo, (void **)frame->data, std::min(samples, avail));
		if (read < samples) {
			/* last frame of a fixed-size encoder: pad with silence */
			av_samples_set_silence(frame->data, read, samples - read, (int)channels, ctx->sample_fmt);
		}
		frame->pts = nextPts;
		nextPts += samples;
		return Drain(frame);
	}

	bool Drain(AVFrame *in)
	{
		int err = avcodec_send_frame(ctx, in);
		if (err < 0 && err != AVERROR_EOF) {
			error = "audio encoding failed: " + AvError(err);
			return false;
		}
		while (true) {
			err = avcodec_receive_packet(ctx, packet);
			if (err == AVERROR(EAGAIN) || err == AVERROR_EOF)
				return true;
			if (err < 0) {
				error = "audio encoding failed: " + AvError(err);
				return false;
			}
			av_packet_rescale_ts(packet, ctx->time_base, stream->time_base);
			packet->stream_index = stream->index;
			err = av_interleaved_write_frame(fmt, packet);
			if (err < 0) {
				error = "write failed (disk full?): " + AvError(err);
				return false;
			}
		}
	}

	void Cleanup()
	{
		if (packet)
			av_packet_free(&packet);
		if (frame)
			av_frame_free(&frame);
		if (fifo) {
			av_audio_fifo_free(fifo);
			fifo = nullptr;
		}
		if (swr)
			swr_free(&swr);
		if (ctx)
			avcodec_free_context(&ctx);
		if (fmt) {
			if (fmt->pb)
				avio_closep(&fmt->pb);
			avformat_free_context(fmt);
			fmt = nullptr;
		}
	}

	AudioFormat format;
	size_t channels;
	uint32_t inRate;
	uint32_t outRate = 48000;
	int bitrate;
	int frameSize = 1024;
	int64_t nextPts = 0;
	bool headerWritten = false;

	AVFormatContext *fmt = nullptr;
	AVCodecContext *ctx = nullptr;
	AVStream *stream = nullptr;
	SwrContext *swr = nullptr;
	AVAudioFifo *fifo = nullptr;
	AVFrame *frame = nullptr;
	AVPacket *packet = nullptr;
	std::string error;
};

/* ------------------------------------------------------------------------ */

AudioStemWriter::AudioStemWriter(std::string path_, AudioFormat format_, int bitrateKbps, size_t channels,
				 uint32_t rate_, bool mono_)
	: path(std::move(path_)),
	  format(format_),
	  bitrate(bitrateKbps),
	  inChannels(std::min<size_t>(channels, MAX_AUDIO_CHANNELS)),
	  outChannels(mono_ ? 1 : std::min<size_t>(channels, MAX_AUDIO_CHANNELS)),
	  rate(rate_),
	  mono(mono_)
{
}

AudioStemWriter::~AudioStemWriter()
{
	Disconnect();
	{
		std::lock_guard<std::mutex> lock(mutex);
		quit = true;
	}
	cv.notify_all();
	Join();
}

bool AudioStemWriter::Open()
{
	switch (format) {
	case AudioFormat::Wav16:
	case AudioFormat::Wav24:
	case AudioFormat::Wav32f: {
		const int bits = format == AudioFormat::Wav16 ? 16 : (format == AudioFormat::Wav24 ? 24 : 32);
		auto *wav = new WavSink(outChannels, rate, bits, format == AudioFormat::Wav32f);
		sink.reset(wav);
		if (!wav->Open(path)) {
			Fail(wav->Error());
			return false;
		}
		break;
	}
	default: {
		auto *av = new LibavSink(format, outChannels, rate, bitrate);
		sink.reset(av);
		if (!av->Open(path)) {
			Fail(av->Error());
			return false;
		}
		break;
	}
	}
	thread = std::thread([this] { Run(); });
	return true;
}

void AudioStemWriter::Connect(audio_t *audio)
{
	if (!audio || connected)
		return;
	connected = audio;
	audio_output_connect(audio, 0, nullptr, OnAudio, this);
}

void AudioStemWriter::Disconnect()
{
	if (!connected)
		return;
	audio_output_disconnect(connected, 0, OnAudio, this);
	connected = nullptr;
}

void AudioStemWriter::SetStart(uint64_t ts)
{
	{
		std::lock_guard<std::mutex> lock(mutex);
		if (!startTs)
			startTs = ts;
	}
	cv.notify_all();
}

void AudioStemWriter::RequestStop(uint64_t ts)
{
	{
		std::lock_guard<std::mutex> lock(mutex);
		stopTs = ts;
		stopRequestedAt = os_gettime_ns();
	}
	cv.notify_all();
}

void AudioStemWriter::Join()
{
	if (thread.joinable())
		thread.join();
}

std::string AudioStemWriter::Error() const
{
	std::lock_guard<std::mutex> lock(errorMutex);
	return error;
}

void AudioStemWriter::Fail(const std::string &message)
{
	{
		std::lock_guard<std::mutex> lock(errorMutex);
		if (error.empty())
			error = message;
	}
	failed = true;
	obs_log(LOG_WARNING, "Audio stem '%s': %s", path.c_str(), message.c_str());
}

void AudioStemWriter::OnAudio(void *param, size_t, struct audio_data *data)
{
	auto *self = static_cast<AudioStemWriter *>(param);
	if (!data || !data->frames)
		return;

	Chunk chunk;
	chunk.ts = data->timestamp;
	chunk.frames = data->frames;
	for (size_t ch = 0; ch < self->inChannels; ch++) {
		const float *in = reinterpret_cast<const float *>(data->data[ch]);
		if (in)
			chunk.data[ch].assign(in, in + data->frames);
		else
			chunk.data[ch].assign(data->frames, 0.0f);
	}

	{
		std::lock_guard<std::mutex> lock(self->mutex);
		self->queue.push_back(std::move(chunk));
		/* Before the start is known, keep only the newest audio */
		if (!self->startTs) {
			while (self->queue.size() > 1 && self->queue.back().ts - self->queue.front().ts > kMaxWaitNs)
				self->queue.pop_front();
		}
	}
	self->cv.notify_all();
}

void AudioStemWriter::Run()
{
	bool ok = true;
	while (true) {
		Chunk chunk;
		bool have = false;
		uint64_t stop = 0;
		bool finish = false;
		{
			std::unique_lock<std::mutex> lock(mutex);
			cv.wait_for(lock, std::chrono::milliseconds(100),
				    [this] { return quit || (startTs && !queue.empty()); });
			if (quit)
				break;
			stop = stopTs;
			if (startTs && !queue.empty()) {
				chunk = std::move(queue.front());
				queue.pop_front();
				have = true;
			}
			if (stop) {
				const uint64_t newest = queue.empty() ? (have ? chunk.ts : 0) : queue.back().ts;
				const bool caughtUp = newest >= stop;
				const bool timeout = os_gettime_ns() - stopRequestedAt > kStopTimeoutNs;
				finish = !startTs || (queue.empty() && (caughtUp || timeout)) ||
					 (have && chunk.ts >= stop) || timeout;
			}
		}

		if (have && ok)
			ok = WriteChunk(chunk);
		if (finish)
			break;
	}

	/* Pad up to the stop time, so all stems have the same length */
	{
		uint64_t start, stop;
		{
			std::lock_guard<std::mutex> lock(mutex);
			start = startTs;
			stop = stopTs;
		}
		if (ok && start && stop > start) {
			const uint64_t total = (uint64_t)llround((double)(stop - start) * rate / 1e9);
			if (total > written)
				ok = WriteSilence(total - written);
		}
	}

	if (sink && !sink->Finish())
		Fail(sink->Error());
	sink.reset();
	finished = true;
}

bool AudioStemWriter::WriteSilence(uint64_t frames)
{
	static const size_t block = 4096;
	for (size_t ch = 0; ch < outChannels; ch++)
		scratch[ch].assign(block, 0.0f);
	const float *planes[MAX_AUDIO_CHANNELS] = {};
	for (size_t ch = 0; ch < outChannels; ch++)
		planes[ch] = scratch[ch].data();
	while (frames > 0) {
		const size_t n = (size_t)std::min<uint64_t>(frames, block);
		if (!sink->Write(planes, n)) {
			Fail(sink->Error());
			return false;
		}
		written += n;
		frames -= n;
	}
	return true;
}

bool AudioStemWriter::WriteChunk(Chunk &chunk)
{
	uint64_t start, stop;
	{
		std::lock_guard<std::mutex> lock(mutex);
		start = startTs;
		stop = stopTs;
	}

	/* Where the chunk belongs on the run's timeline, in samples */
	const double offsetNs = (double)(int64_t)(chunk.ts - start);
	int64_t pos = (int64_t)llround(offsetNs * rate / 1e9);
	size_t skip = 0;
	const int64_t diff = pos - (int64_t)written;
	if (diff > kSlackFrames) {
		if (!WriteSilence((uint64_t)diff))
			return false;
	} else if (diff < -kSlackFrames) {
		const uint64_t overlap = (uint64_t)(-diff);
		if (overlap >= chunk.frames)
			return true; /* all before the start or already written */
		skip = (size_t)overlap;
	}

	size_t frames = chunk.frames - skip;
	if (stop > start) {
		const uint64_t total = (uint64_t)llround((double)(stop - start) * rate / 1e9);
		if (written >= total)
			return true;
		frames = (size_t)std::min<uint64_t>(frames, total - written);
	}
	if (!frames)
		return true;

	const float *planes[MAX_AUDIO_CHANNELS] = {};
	if (mono && inChannels > 1) {
		scratch[0].resize(frames);
		const float scale = 1.0f / (float)inChannels;
		for (size_t i = 0; i < frames; i++) {
			float sum = 0.0f;
			for (size_t ch = 0; ch < inChannels; ch++)
				sum += chunk.data[ch][skip + i];
			scratch[0][i] = sum * scale;
		}
		planes[0] = scratch[0].data();
	} else {
		for (size_t ch = 0; ch < outChannels; ch++)
			planes[ch] = chunk.data[ch].data() + skip;
	}

	if (!sink->Write(planes, frames)) {
		Fail(sink->Error());
		return false;
	}
	written += frames;
	return true;
}
