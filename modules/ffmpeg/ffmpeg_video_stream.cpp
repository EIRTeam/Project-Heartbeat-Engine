/**************************************************************************/
/*  ffmpeg_video_stream.cpp                                               */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             EIRTeam.FFmpeg                             */
/*                         https://ph.eirteam.moe                         */
/**************************************************************************/
/* Copyright (c) 2023-present Álex Román (EIRTeam) & contributors.        */
/*                                                                        */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#include "ffmpeg_video_stream.h"
#if defined(FFMPEG_GPU_DECODE_ENABLED) && !defined(GDEXTENSION)
#include "vulkan_video_converter.h"
#endif
#include <iterator>

#ifdef GDEXTENSION
#include "gdextension_build/gdex_print.h"
#include <godot_cpp/classes/rd_shader_file.hpp>
#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
typedef RenderingDevice RD;
typedef RenderingServer RS;
typedef RDTextureView RDTextureViewC;
struct RDTextureFormatC {
	RenderingDevice::DataFormat format;
	int width;
	int height;
	int usage_bits;
	int depth;
	int array_layers;
	int mipmaps;

	Ref<RDTextureFormat> get_texture_format() {
		Ref<RDTextureFormat> tf;
		tf.instantiate();
		tf->set_height(height);
		tf->set_width(width);
		tf->set_usage_bits(usage_bits);
		tf->set_format(format);
		tf->set_depth(depth);
		tf->set_array_layers(array_layers);
		tf->set_mipmaps(mipmaps);
		return tf;
	}
};
RDTextureFormatC tfc_from_rdtf(Ref<RDTextureFormat> p_texture_format) {
	RDTextureFormatC tfc;
	tfc.width = p_texture_format->get_width();
	tfc.height = p_texture_format->get_height();
	tfc.usage_bits = p_texture_format->get_usage_bits();
	tfc.format = p_texture_format->get_format();
	tfc.depth = p_texture_format->get_depth();
	tfc.array_layers = p_texture_format->get_array_layers();
	tfc.mipmaps = p_texture_format->get_mipmaps();
	return tfc;
}

typedef int64_t ComputeListID;
#define TEXTURE_FORMAT_COMPAT(tf) tfc_from_rdtf(tf);
#else
#include "core/config/project_settings.h"
#include "core/object/callable_mp.h"
#include "core/os/os.h"
#include "servers/rendering/rendering_device_binds.h"
#include "servers/rendering/rendering_server.h"
typedef RD::TextureFormat RDTextureFormatC;
typedef RD::TextureView RDTextureViewC;
#define TEXTURE_FORMAT_COMPAT(tf) tf;
typedef RD::ComputeListID ComputeListID;
#endif

#include "tracy_import.h"
#include "yuv_to_rgb.glsl.gen.h"

#define FREE_RD_RID(rid) RS::get_singleton()->get_rendering_device()->free_rid(rid);

void FFmpegVideoStreamPlayback::_bind_methods() {
#ifndef GDEXTENSION
	ClassDB::bind_method(D_METHOD("update", "delta"), &FFmpegVideoStreamPlayback::update);
	ClassDB::bind_method(D_METHOD("set_playback_clock", "clock"), &FFmpegVideoStreamPlayback::set_playback_clock);
	ClassDB::bind_method(D_METHOD("get_playback_clock"), &FFmpegVideoStreamPlayback::get_playback_clock);
	ClassDB::bind_method(D_METHOD("set_clock_recovery_tolerance", "seconds"), &FFmpegVideoStreamPlayback::set_clock_recovery_tolerance);
	ClassDB::bind_method(D_METHOD("get_clock_recovery_tolerance"), &FFmpegVideoStreamPlayback::get_clock_recovery_tolerance);
	ClassDB::bind_method(D_METHOD("get_playback_timing"), &FFmpegVideoStreamPlayback::get_playback_timing);
	ClassDB::bind_method(D_METHOD("get_decode_backend"), &FFmpegVideoStreamPlayback::get_decode_backend);
	ClassDB::bind_method(D_METHOD("is_using_gpu_decoding"), &FFmpegVideoStreamPlayback::is_using_gpu_decoding);
	ClassDB::bind_method(D_METHOD("get_decode_fallback_reason"), &FFmpegVideoStreamPlayback::get_decode_fallback_reason);
	ClassDB::bind_method(D_METHOD("has_gpu_playback_failed"), &FFmpegVideoStreamPlayback::has_gpu_playback_failed);
	ClassDB::bind_method(D_METHOD("get_gpu_failure_reason"), &FFmpegVideoStreamPlayback::get_gpu_failure_reason);
	ADD_SIGNAL(MethodInfo("gpu_playback_failed", PropertyInfo(Variant::STRING, "reason")));
#ifdef FFMPEG_GPU_TESTS_ENABLED
	ClassDB::bind_method(D_METHOD("test_force_gpu_failure"), &FFmpegVideoStreamPlayback::test_force_gpu_failure);
#endif
#endif
}

#ifndef GDEXTENSION
void FFmpegVideoStreamPlayback::set_playback_clock(const Callable &p_clock) {
	ERR_FAIL_COND_MSG(playing, "Configure the video playback clock before play(), or after stop().");
	ERR_FAIL_COND_MSG(!p_clock.is_null() && !p_clock.is_valid(), "Video playback clock must be a valid Callable.");
	playback_clock = p_clock;
	clock_initialized = false;
	clock_lag_since_usec = 0;
}

Callable FFmpegVideoStreamPlayback::get_playback_clock() const {
	return playback_clock;
}

String FFmpegVideoStreamPlayback::get_decode_backend() const {
	if (decoder.is_null()) {
		return "pending";
	}
	switch (decoder->get_decode_backend()) {
		case VideoDecoder::BACKEND_VULKAN:
			return "vulkan";
		case VideoDecoder::BACKEND_SOFTWARE:
			return "software";
		default:
			return "pending";
	}
}

bool FFmpegVideoStreamPlayback::is_using_gpu_decoding() const {
	return get_decode_backend() == "vulkan" && decoder->get_decoder_state() != VideoDecoder::FAULTED;
}

String FFmpegVideoStreamPlayback::get_decode_fallback_reason() const {
	return decode_fallback_reason;
}

bool FFmpegVideoStreamPlayback::has_gpu_playback_failed() const {
	return !gpu_failure_reason.is_empty();
}

String FFmpegVideoStreamPlayback::get_gpu_failure_reason() const {
	return gpu_failure_reason;
}

void FFmpegVideoStreamPlayback::_report_gpu_failure(const String &p_reason) {
	if (has_gpu_playback_failed()) {
		return;
	}
	gpu_failure_reason = p_reason;
	// Initialization runs before the caller can connect to this playback.
	// Runtime failure handlers must not reenter update() or run on the render thread.
	call_deferred("emit_signal", "gpu_playback_failed", gpu_failure_reason);
}

void FFmpegVideoStreamPlayback::_stop_failed_playback(const String &p_reason) {
	playback_failed = true;
	stop_reason = p_reason;
	clear();
	yuv_converter.unref();
	yuv_texture.unref();
	vulkan_converter.unref();
	texture.unref();
	// Join the decoder and release its inputs; failed playback stays queryable.
	decoder.unref();
	source_file.unref();
}

bool FFmpegVideoStreamPlayback::_fallback_to_software(const String &p_reason) {
	const bool resume = playing;
	available_frames.clear();
	available_audio_frames.clear();
	last_frame.unref();
	last_frame_image.unref();
	// Join the old decoder before reusing its input. GPU jobs retain their
	// own AVFrames/converter until the renderer's fences complete.
	decoder.unref();
	source_file->seek(0);
	decoder = Ref<VideoDecoder>(memnew(VideoDecoder(source_file, VideoDecoder::DECODE_SOFTWARE_ONLY)));
	decoder->start_decoding();
	decode_fallback_reason = p_reason;
	if (decoder->get_decoder_state() == VideoDecoder::FAULTED) {
		_stop_failed_playback("software fallback initialization failed");
		ERR_PRINT(stop_reason);
		return false;
	}
	_initialize_output();
	decoder->seek(MAX(0.0, playback_position), false, paused || !playback_clock.is_null());
	just_seeked = playback_clock.is_null();
	clock_lag_since_usec = 0;
	playing = resume;
	print_verbose("FFmpeg switched to software decoding: " + p_reason);
	return true;
}

#ifdef FFMPEG_GPU_TESTS_ENABLED
void FFmpegVideoStreamPlayback::test_force_gpu_failure() {
#ifdef FFMPEG_GPU_DECODE_ENABLED
	ERR_FAIL_COND(vulkan_converter.is_null());
	static_cast<VulkanVideoConverter *>(vulkan_converter.ptr())->test_force_failure();
#endif
}
#endif

void FFmpegVideoStreamPlayback::set_clock_recovery_tolerance(double p_seconds) {
	ERR_FAIL_COND_MSG(!Math::is_finite(p_seconds) || p_seconds < 0.1 || p_seconds > 30.0,
			"Video clock recovery tolerance must be between 0.1 and 30 seconds.");
	clock_recovery_tolerance = p_seconds;
	clock_lag_since_usec = 0;
}

double FFmpegVideoStreamPlayback::get_clock_recovery_tolerance() const {
	return clock_recovery_tolerance;
}

Dictionary FFmpegVideoStreamPlayback::get_playback_timing() const {
	Dictionary result;
	result["external_clock"] = !playback_clock.is_null();
	result["decode_backend"] = get_decode_backend();
	result["decode_fallback_reason"] = decode_fallback_reason;
	result["gpu_failure_reason"] = gpu_failure_reason;
	result["playback_failed"] = playback_failed;
	result["clock_time"] = playback_position / 1000.0;
	result["has_frame"] = last_frame.is_valid();
	result["selected_frame_time"] = last_frame.is_valid() ? last_frame->get_time() / 1000.0 : 0.0;
	result["selected_frame_lateness"] = last_frame.is_valid() ? (playback_position - last_frame->get_time()) / 1000.0 : 0.0;
	result["dropped_frames"] = dropped_frame_count;
	result["clock_seeks"] = clock_seek_count;
	result["last_clock_seek_reason"] = last_clock_seek_reason;
	result["clock_recovery_tolerance"] = clock_recovery_tolerance;
	result["recovering"] = clock_lag_since_usec != 0;
	result["playing"] = playing;
	result["stop_reason"] = stop_reason;
	result["decoder_state"] = decoder.is_valid() ? int(decoder->get_decoder_state()) : int(VideoDecoder::STOPPED);
	result["seeking"] = decoder.is_valid() && decoder->is_seeking();
	result["queued_frames"] = available_frames.size();
	return result;
}

void FFmpegVideoStreamPlayback::_seek_to_clock(const String &p_reason) {
	seek_into_sync();
	// Retain the last frame before the seek target, too. A paused clock may
	// never reach the next frame's PTS, so choosing only >= target is wrong.
	last_clock_seek_usec = OS::get_singleton()->get_ticks_usec();
	clock_seek_count++;
	clock_lag_since_usec = 0;
	last_clock_seek_reason = p_reason;
	print_verbose(vformat("FFmpeg music-clock recovery: %s; seeking to %.3f seconds.", p_reason, playback_position / 1000.0));
	just_seeked = false;
}

void FFmpegVideoStreamPlayback::_recover_clock_if_needed() {
	// Present/drop already-decoded frames first. An old queue head does not
	// mean the decoder needs to be reset, especially after a game-thread hitch.
	bool future_frame_ready = !available_frames.is_empty() && available_frames.front()->get()->get_time() > playback_position;
	double lateness = playback_position - get_current_frame_time();
	if (future_frame_ready || decoder->is_seeking() || playback_position < 0.0 || playback_position >= decoder->get_duration() ||
			decoder->get_decoder_state() == VideoDecoder::END_OF_STREAM ||
			lateness <= clock_recovery_tolerance * 1000.0) {
		clock_lag_since_usec = 0;
		return;
	}
	uint64_t now = OS::get_singleton()->get_ticks_usec();
	if (clock_lag_since_usec == 0) {
		clock_lag_since_usec = now;
	}
	// Give late decoding a full second to catch up, and never cancel a slow
	// recovery seek every half-second while it is still decoding its preroll.
	if (now - clock_lag_since_usec >= 1000000 && now - last_clock_seek_usec >= 2000000) {
		_seek_to_clock("persistent decode lag");
	}
}

bool FFmpegVideoStreamPlayback::_update_playback_clock() {
	Variant time;
	Callable::CallError error;
	playback_clock.callp(nullptr, 0, time, error);
	if (error.error != Callable::CallError::CALL_OK ||
			(time.get_type() != Variant::FLOAT && time.get_type() != Variant::INT) ||
			!Math::is_finite(double(time))) {
		ERR_PRINT("Video playback clock failed or returned a non-finite/non-numeric time. Playback stopped.");
		stop_reason = "invalid music clock";
		playing = false;
		return false;
	}
	double target = double(time) * 1000.0;
	if (!Math::is_finite(target)) {
		playing = false;
		ERR_PRINT("Video playback clock time overflowed. Playback stopped.");
		stop_reason = "music clock overflow";
		return false;
	}
	uint64_t now = OS::get_singleton()->get_ticks_usec();
	double elapsed_ms = clock_initialized ? (now - last_clock_sample_usec) / 1000.0 : 0.0;
	// Audio cursor/latency estimates can move back slightly. Hold rather than
	// repeatedly seeking on small corrections; real rewinds still seek.
	if (clock_initialized && target < last_clock_position && target >= last_clock_position - 50.0) {
		target = last_clock_position;
	}
	bool discontinuity = clock_initialized ?
			(target < last_clock_position - 50.0 || target - last_clock_position > MAX(500.0, elapsed_ms * 4.0 + 50.0)) :
			Math::abs(target - playback_position) > 500.0;
	playback_position = target;
	if (discontinuity) {
		_seek_to_clock("music clock discontinuity");
	}
	last_clock_position = target;
	last_clock_sample_usec = now;
	clock_initialized = true;
	return true;
}
#endif

void FFmpegVideoStreamPlayback::seek_into_sync() {
	bool preserve_preroll = paused;
#ifndef GDEXTENSION
	preserve_preroll |= !playback_clock.is_null();
#endif
	decoder->seek(MAX(0.0, playback_position), false, preserve_preroll);
	Vector<Ref<DecodedFrame>> decoded_frames;
	for (Ref<DecodedFrame> df : available_frames) {
		decoded_frames.push_back(df);
	}
	decoder->return_frames(decoded_frames);
	available_frames.clear();
	available_audio_frames.clear();
}

double FFmpegVideoStreamPlayback::get_current_frame_time() {
	if (last_frame.is_valid()) {
		return last_frame->get_time();
	}
	return 0.0f;
}

bool FFmpegVideoStreamPlayback::check_next_frame_valid(Ref<DecodedFrame> p_decoded_frame) {
	// in the case of looping, we may start a seek back to the beginning but still receive some lingering frames from the end of the last loop. these should be allowed to continue playing.
	if (looping && Math::abs((p_decoded_frame->get_time() - decoder->get_duration()) - playback_position) < LENIENCE_BEFORE_SEEK)
		return true;

	return p_decoded_frame->get_time() <= playback_position && Math::abs(p_decoded_frame->get_time() - playback_position) < LENIENCE_BEFORE_SEEK;
}

bool FFmpegVideoStreamPlayback::check_next_audio_frame_valid(Ref<DecodedAudioFrame> p_decoded_frame) {
	// in the case of looping, we may start a seek back to the beginning but still receive some lingering frames from the end of the last loop. these should be allowed to continue playing.
	if (looping && Math::abs((p_decoded_frame->get_time() - decoder->get_duration()) - playback_position) < LENIENCE_BEFORE_SEEK)
		return true;

	return p_decoded_frame->get_time() <= playback_position && Math::abs(p_decoded_frame->get_time() - playback_position) < LENIENCE_BEFORE_SEEK;
}

const char *const upd_str = "update_internal";

void FFmpegVideoStreamPlayback::update_internal(double p_delta) {
	ZoneScopedN("update_internal");

	if (!playing) {
		return;
	}
#ifdef FFMPEG_GPU_DECODE_ENABLED
	const bool decoder_faulted = decoder->get_decoder_state() == VideoDecoder::FAULTED;
	if (vulkan_converter.is_valid() &&
			(static_cast<VulkanVideoConverter *>(vulkan_converter.ptr())->has_failed() || decoder_faulted)) {
		const String failure = decoder_faulted ? "Vulkan decoder fault" : "Vulkan conversion failure";
		_report_gpu_failure(failure);
		if (decode_policy == VideoDecoder::DECODE_PREFER_GPU) {
			if (!paused && playback_clock.is_null()) {
				playback_position += p_delta * 1000.0;
			} else if (!paused && !_update_playback_clock()) {
				return;
			}
			_fallback_to_software(failure);
			// Let VideoStreamPlayer switch texture/audio formats before any
			// software audio is mixed into the old backend's resampler.
			return;
		} else {
			_stop_failed_playback(failure);
			return;
		}
	}
#endif

	bool external_clock = false;
#ifndef GDEXTENSION
	external_clock = !playback_clock.is_null();
	if (!paused && external_clock && !_update_playback_clock()) {
		return;
	}
#endif
	// Paused updates service decoding and presentation, never the timeline.
	if (!paused && !external_clock) {
		playback_position += p_delta * 1000.0f;
	}

	// Collect before selecting a frame, not one update after it was due.
	// Keep both producer and consumer queues bounded when the clock pauses.
	// Observe EOF before collecting so frames published by the final drain
	// cannot arrive between an empty collection and the EOF check.
	const bool decoder_at_eof = decoder->get_decoder_state() == VideoDecoder::END_OF_STREAM;
	if (available_frames.size() < 3) {
		for (Ref<DecodedFrame> frame : decoder->get_decoded_frames()) {
			available_frames.push_back(frame);
		}
	}

	if (!paused && !external_clock && decoder_at_eof && available_frames.is_empty()) {
		// if at the end of the stream but our playback enters a valid time region again, a seek operation is required to get the decoder back on track.
		if (playback_position < decoder->get_last_decoded_frame_time()) {
			seek_into_sync();
		} else {
			playing = false;
		}
	}

	Ref<DecodedFrame> peek_frame = available_frames.size() > 0 ? available_frames.front()->get() : nullptr;
	bool out_of_sync = false;

	if (peek_frame.is_valid()) {
		out_of_sync = Math::abs(playback_position - peek_frame->get_time()) > LENIENCE_BEFORE_SEEK;

		if (looping) {
			out_of_sync &= Math::abs(playback_position - decoder->get_duration() - peek_frame->get_time()) > LENIENCE_BEFORE_SEEK &&
					Math::abs(playback_position + decoder->get_duration() - peek_frame->get_time()) > LENIENCE_BEFORE_SEEK;
		}
	}

	if (out_of_sync && !paused && !external_clock) {
		print_line(vformat("Video too far out of sync (%.2f), seeking to %.2f", peek_frame->get_time(), playback_position));
		seek_into_sync();
	}
	double frame_time = get_current_frame_time();

	bool got_new_frame = false;

	List<Ref<DecodedFrame>>::Element *next_frame = available_frames.front();
	while (next_frame && ((external_clock || paused) ? next_frame->get()->get_time() <= playback_position : (check_next_frame_valid(next_frame->get()) || just_seeked))) {
		ZoneNamedN(__frame_receive, "frame_receive", true);

		just_seeked = false;

		if (last_frame.is_valid()) {
			decoder->return_frame(last_frame);
		}
#ifndef GDEXTENSION
		if (got_new_frame) {
			dropped_frame_count++;
		}
#endif
		last_frame = next_frame->get();
		last_frame_image = last_frame->get_image();
#ifdef FFMPEG_MT_GPU_UPLOAD
		last_frame_texture = last_frame->get_texture();
#endif
		got_new_frame = true;
		next_frame = next_frame->next();
		available_frames.pop_front();
	}
#ifndef FFMPEG_MT_GPU_UPLOAD
	if (got_new_frame) {
#ifdef FFMPEG_GPU_DECODE_ENABLED
		if (last_frame->get_format() == FFmpegFrameFormat::VULKAN) {
			static_cast<VulkanVideoConverter *>(vulkan_converter.ptr())->convert(last_frame->get_vulkan_frame());
		} else
#endif
		// YUV conversion
		if (last_frame->get_format() == FFmpegFrameFormat::YUV420P || last_frame->get_format() == FFmpegFrameFormat::YUVA420P) {
			Ref<Image> y_plane = last_frame->get_yuv_image_plane(0);
			Ref<Image> u_plane = last_frame->get_yuv_image_plane(1);
			Ref<Image> v_plane = last_frame->get_yuv_image_plane(2);
			Ref<Image> a_plane = last_frame->get_yuv_image_plane(3);

			ERR_FAIL_COND(!y_plane.is_valid());
			ERR_FAIL_COND(!u_plane.is_valid());
			ERR_FAIL_COND(!v_plane.is_valid());

			yuv_converter->set_plane_image(0, y_plane);
			yuv_converter->set_plane_image(1, u_plane);
			yuv_converter->set_plane_image(2, v_plane);
			yuv_converter->set_plane_image(3, a_plane);
			yuv_converter->convert();
			// RGBA texture handling
		} else if (texture.is_valid()) {
			if (texture->get_size() != last_frame_image->get_size() || texture->get_format() != last_frame_image->get_format()) {
				ZoneNamedN(__img_upate_slow, "Image update slow", true);
				texture->set_image(last_frame_image); // should never happen, but life has many doors ed-boy...
			} else {
				ZoneNamedN(__img_upate_fast, "Image update fast", true);
				texture->update(last_frame_image);
			}
		}
	}
#endif

	if (paused) {
		// Keep embedded audio queued for resume. Do not mix it, recover clock
		// lag, or finish playback while priming the frame at the frozen time.
		buffering = decoder->is_running() && available_frames.is_empty();
		if (got_new_frame) {
			frames_processed++;
		}
		return;
	}

	// The external music player owns audio. Drain but never enqueue embedded
	// audio into VideoStreamPlayer's resampler while following its clock.
	if (external_clock) {
#ifndef GDEXTENSION
		_recover_clock_if_needed();
#endif
		available_audio_frames.clear();
		decoder->get_decoded_audio_frames();
		if (frame_time != get_current_frame_time()) {
			frames_processed++;
		}
		return;
	}

	Ref<DecodedAudioFrame> peek_audio_frame;
	if (available_audio_frames.size() > 0) {
		peek_audio_frame = available_audio_frames.front()->get();
	}

	bool audio_out_of_sync = false;

	if (peek_audio_frame.is_valid()) {
		audio_out_of_sync = Math::abs(playback_position - peek_audio_frame->get_time()) > LENIENCE_BEFORE_SEEK;

		if (looping) {
			out_of_sync &= Math::abs(playback_position - decoder->get_duration() - peek_audio_frame->get_time()) > LENIENCE_BEFORE_SEEK &&
					Math::abs(playback_position + decoder->get_duration() - peek_audio_frame->get_time()) > LENIENCE_BEFORE_SEEK;
		}
	}

	if (audio_out_of_sync) {
		// TODO: seek audio stream individually if it desyncs
	}

	List<Ref<DecodedAudioFrame>>::Element *next_audio_frame = available_audio_frames.front();
	while (next_audio_frame && check_next_audio_frame_valid(next_audio_frame->get())) {
		ZoneNamedN(__audio_mix, "Audio mix", true);
		Ref<DecodedAudioFrame> audio_frame = next_audio_frame->get();
		int sample_count = audio_frame->get_sample_data().size() / decoder->get_audio_channel_count();
#ifdef GDEXTENSION
		mix_audio(sample_count, audio_frame->get_sample_data(), 0);
#else
		if (mix_callback != nullptr) {
			mix_callback(mix_udata, audio_frame->get_sample_data().ptr(), sample_count);
		}
#endif
		next_audio_frame = next_audio_frame->next();
		available_audio_frames.pop_front();
	}
	if (available_audio_frames.size() == 0) {
		for (Ref<DecodedAudioFrame> frame : decoder->get_decoded_audio_frames()) {
			available_audio_frames.push_back(frame);
		}
	}

	buffering = decoder->is_running() && available_frames.size() == 0;

	if (frame_time != get_current_frame_time()) {
		frames_processed++;
	}
}

Error FFmpegVideoStreamPlayback::load(Ref<FileAccess> p_file_access, VideoDecoder::DecodePolicy p_policy) {
#ifndef GDEXTENSION
	if (p_policy == VideoDecoder::DECODE_DEFAULT) {
		const int project_policy = GLOBAL_GET("multimedia/ffmpeg/default_decode_policy");
		if (project_policy >= VideoDecoder::DECODE_DEFAULT && project_policy <= VideoDecoder::DECODE_REQUIRE_GPU) {
			p_policy = VideoDecoder::DecodePolicy(project_policy);
		} else {
			WARN_PRINT("Invalid FFmpeg default decode policy; preserving existing behavior.");
		}
	}
	source_file = p_file_access;
	decode_policy = p_policy;
#endif
	decoder = Ref<VideoDecoder>(memnew(VideoDecoder(p_file_access, p_policy)));

	decoder->start_decoding();
	if (decoder->get_decoder_state() == VideoDecoder::FAULTED) {
#ifndef GDEXTENSION
		const String reason = decoder->get_gpu_failure_reason();
		if (!reason.is_empty()) {
			_report_gpu_failure(reason);
			if (decode_policy == VideoDecoder::DECODE_PREFER_GPU) {
				_fallback_to_software(reason);
			} else {
				_stop_failed_playback(reason);
			}
			return OK;
		}
		if (decode_policy == VideoDecoder::DECODE_PREFER_GPU) {
			return _fallback_to_software("GPU decoder initialization failed.") ? OK : FAILED;
		}
#endif
		return FAILED;
	}
	_initialize_output();
	return OK;
}

void FFmpegVideoStreamPlayback::_initialize_output() {
	yuv_converter.unref();
	yuv_texture.unref();
	vulkan_converter.unref();
	texture.unref();
	const Vector2i size = decoder->get_size();

#ifdef FFMPEG_GPU_DECODE_ENABLED
	if (decoder->get_frame_format() == FFmpegFrameFormat::VULKAN) {
		Ref<VulkanVideoConverter> converter;
		converter.instantiate();
		vulkan_converter = converter;
	} else
#endif
	if (decoder->get_frame_format() == FFmpegFrameFormat::YUV420P || decoder->get_frame_format() == FFmpegFrameFormat::YUVA420P) {
		yuv_converter.instantiate();
		yuv_converter->set_frame_size(size);
		yuv_texture = yuv_converter->get_output_texture();
	} else {
#ifdef GDEXTENSION
		texture = ImageTexture::create_from_image(Image::create(size.x, size.y, false, Image::FORMAT_RGBA8));
#else
		texture = ImageTexture::create_from_image(Image::create_empty(size.x, size.y, false, Image::FORMAT_RGBA8));
#endif
	}
}

bool FFmpegVideoStreamPlayback::is_paused_internal() const {
	return paused;
}

bool FFmpegVideoStreamPlayback::is_playing_internal() const {
	return playing;
}

void FFmpegVideoStreamPlayback::set_paused_internal(bool p_paused) {
	paused = p_paused;
}

void FFmpegVideoStreamPlayback::play_internal() {
#ifndef GDEXTENSION
	if (playback_failed) {
		return;
	}
#endif
	if (decoder->get_decoder_state() == VideoDecoder::FAULTED) {
		playing = false;
		return;
	}
	clear();
	playback_position = 0;
#ifndef GDEXTENSION
	clock_initialized = false;
	last_clock_sample_usec = 0;
	last_clock_seek_usec = 0;
	clock_lag_since_usec = 0;
	clock_seek_count = 0;
	dropped_frame_count = 0;
	last_clock_seek_reason = String();
	stop_reason = String();
#endif
	decoder->seek(0, true);
	just_seeked = true;
	playing = true;
}

void FFmpegVideoStreamPlayback::stop_internal() {
	if (playing) {
		clear();
		playback_position = 0.0f;
		decoder->seek(playback_position, true);
		just_seeked = true;
	}
	if (yuv_converter.is_valid()) {
		yuv_converter->clear_output_texture();
	}
#ifdef FFMPEG_GPU_DECODE_ENABLED
	if (vulkan_converter.is_valid()) {
		static_cast<VulkanVideoConverter *>(vulkan_converter.ptr())->clear();
	}
#endif
	playing = false;
}

void FFmpegVideoStreamPlayback::seek_internal(double p_time) {
	if (decoder.is_null()) {
		return;
	}
	bool preserve_preroll = paused;
#ifndef GDEXTENSION
	preserve_preroll |= !playback_clock.is_null();
	clock_initialized = false;
#endif
	decoder->seek(MAX(0.0, p_time * 1000.0), false, preserve_preroll);
	just_seeked = true;
	available_frames.clear();
	available_audio_frames.clear();
	playback_position = p_time * 1000.0f;
}

double FFmpegVideoStreamPlayback::get_length_internal() const {
	return decoder.is_valid() ? decoder->get_duration() / 1000.0f : 0.0;
}

Ref<Texture2D> FFmpegVideoStreamPlayback::get_texture_internal() const {
#ifdef FFMPEG_MT_GPU_UPLOAD
	return last_frame_texture;
#else
#ifdef FFMPEG_GPU_DECODE_ENABLED
	if (vulkan_converter.is_valid()) {
		return static_cast<VulkanVideoConverter *>(vulkan_converter.ptr())->get_texture();
	}
#endif
	if (yuv_converter.is_valid()) {
		return yuv_converter->get_output_texture();
	}
	return texture;
#endif
}

double FFmpegVideoStreamPlayback::get_playback_position_internal() const {
	return playback_position / 1000.0;
}

int FFmpegVideoStreamPlayback::get_mix_rate_internal() const {
	return decoder.is_valid() ? decoder->get_audio_mix_rate() : 0;
}

int FFmpegVideoStreamPlayback::get_channels_internal() const {
	return decoder.is_valid() ? decoder->get_audio_channel_count() : 0;
}

FFmpegVideoStreamPlayback::FFmpegVideoStreamPlayback() {
}

void FFmpegVideoStreamPlayback::clear() {
	last_frame.unref();
	last_frame_texture.unref();
	available_frames.clear();
	available_audio_frames.clear();
	frames_processed = 0;
	playing = false;
}

YUVGPUConverter::~YUVGPUConverter() {
	// Queued commands retain us, so no conversion can still be using these RIDs.
	// Destruction itself may run on any thread: cleanup must not refer to this.
	Array rids;
	for (size_t i = 0; i < std::size(yuv_planes_uniform_sets); i++) {
		if (yuv_planes_uniform_sets[i].is_valid()) {
			rids.push_back(yuv_planes_uniform_sets[i]);
		}
	}
	if (out_uniform_set.is_valid()) {
		rids.push_back(out_uniform_set);
	}
	for (size_t i = 0; i < std::size(yuv_plane_textures); i++) {
		if (yuv_plane_textures[i].is_valid()) {
			rids.push_back(yuv_plane_textures[i]);
		}
	}
	if (pipeline.is_valid()) {
		rids.push_back(pipeline);
	}
	if (shader.is_valid()) {
		rids.push_back(shader);
	}
	RS *rs = RS::get_singleton();
	ERR_FAIL_NULL(rs);
	rs->call_on_render_thread(callable_mp_static(&YUVGPUConverter::_free_on_render_thread).bind(rids, out_texture));
}

void YUVGPUConverter::_free_on_render_thread(Array p_rids, Ref<Texture2DRD> p_texture) {
	// Free uniform sets before their textures, and the pipeline before its shader.
	// RenderingDevice defers physical GPU destruction until in-flight work is safe.
	for (int i = 0; i < p_rids.size(); i++) {
		RID rid = p_rids[i];
		FREE_RD_RID(rid);
	}
	if (p_texture.is_valid() && p_texture->get_texture_rd_rid().is_valid()) {
		RID out_rid = p_texture->get_texture_rd_rid();
		p_texture->set_texture_rd_rid(RID());
		FREE_RD_RID(out_rid);
	}
}

void YUVGPUConverter::_initialize_on_render_thread(Ref<RefCounted> p_converter, Vector2i p_size) {
	YUVGPUConverter *converter = static_cast<YUVGPUConverter *>(p_converter.ptr());
	converter->frame_size = p_size;
	converter->_ensure_output_texture();
}

void YUVGPUConverter::_convert_on_render_thread(Ref<RefCounted> p_converter, Vector2i p_size, Array p_planes) {
	static_cast<YUVGPUConverter *>(p_converter.ptr())->_convert_internal(p_size, p_planes);
}

void YUVGPUConverter::_clear_on_render_thread(Ref<RefCounted> p_converter) {
	static_cast<YUVGPUConverter *>(p_converter.ptr())->_clear_texture_internal();
}

void YUVGPUConverter::_clear_texture_internal() {
	if (out_texture.is_valid() && out_texture->get_texture_rd_rid().is_valid()) {
		RD *rd = RS::get_singleton()->get_rendering_device();
		rd->texture_clear(out_texture->get_texture_rd_rid(), Color(0, 0, 0, 0), 0, 1, 0, 1);
	}
}

void YUVGPUConverter::_ensure_pipeline() {
	if (pipeline.is_valid()) {
		return;
	}

	RD *rd = RS::get_singleton()->get_rendering_device();

#ifdef GDEXTENSION

	Ref<RDShaderSource> shader_source;
	shader_source.instantiate();
	// Ugly hack to skip the #[compute] in the header, because parse_versions_from_text is not available through GDNative
	shader_source->set_stage_source(RenderingDevice::ShaderStage::SHADER_STAGE_COMPUTE, yuv_to_rgb_shader_glsl + 10);
	Ref<RDShaderSPIRV> shader_spirv = rd->shader_compile_spirv_from_source(shader_source);

#else

	Ref<RDShaderFile> shader_file;
	shader_file.instantiate();
	Error err = shader_file->parse_versions_from_text(yuv_to_rgb_shader_glsl);
	if (err != OK) {
		print_line("Something catastrophic happened, call eirexe");
	}
	Vector<RD::ShaderStageSPIRVData> shader_spirv = shader_file->get_spirv_stages();

#endif
	shader = rd->shader_create_from_spirv(shader_spirv);
	pipeline = rd->compute_pipeline_create(shader);
}

Error YUVGPUConverter::_ensure_plane_textures() {
	RD *rd = RS::get_singleton()->get_rendering_device();
	for (size_t i = 0; i < std::size(yuv_plane_textures); i++) {
		if (yuv_plane_textures[i].is_valid()) {
			RDTextureFormatC format = TEXTURE_FORMAT_COMPAT(rd->texture_get_format(yuv_plane_textures[i]));

			int desired_frame_width = i == 0 || i == 3 ? frame_size.width : Math::ceil(frame_size.width / 2.0f);
			int desired_frame_height = i == 0 || i == 3 ? frame_size.height : Math::ceil(frame_size.height / 2.0f);

			if (static_cast<int>(format.width) == desired_frame_width && static_cast<int>(format.height) == desired_frame_height) {
				continue;
			}
		}

		// Texture didn't exist or was invalid, re-create it

		// free existing texture if needed
		if (yuv_plane_textures[i].is_valid()) {
			// Freeing a texture also invalidates its dependent uniform sets.
			FREE_RD_RID(yuv_planes_uniform_sets[i]);
			yuv_planes_uniform_sets[i] = RID();
			FREE_RD_RID(yuv_plane_textures[i]);
		}

		RDTextureFormatC new_format;
		new_format.format = RenderingDevice::DATA_FORMAT_R8_UNORM;
		// chroma planes are half the size of the luma plane
		new_format.width = i == 0 || i == 3 ? frame_size.width : Math::ceil(frame_size.width / 2.0f);
		new_format.height = i == 0 || i == 3 ? frame_size.height : Math::ceil(frame_size.height / 2.0f);
		new_format.depth = 1;
		new_format.array_layers = 1;
		new_format.mipmaps = 1;
		new_format.usage_bits = RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT | RD::TEXTURE_USAGE_STORAGE_BIT | RD::TEXTURE_USAGE_CAN_UPDATE_BIT;

#ifdef GDEXTENSION
		Ref<RDTextureFormat> new_format_c = new_format.get_texture_format();
		Ref<RDTextureViewC> texture_view;
		texture_view.instantiate();
#else
		RD::TextureFormat new_format_c = new_format;
		RDTextureViewC texture_view;
#endif
		yuv_plane_textures[i] = rd->texture_create(new_format_c, texture_view);

		if (yuv_planes_uniform_sets[i].is_valid()) {
			FREE_RD_RID(yuv_planes_uniform_sets[i]);
		}

		yuv_planes_uniform_sets[i] = _create_uniform_set(yuv_plane_textures[i], i);
	}

	return OK;
}

Error YUVGPUConverter::_ensure_output_texture() {
	_ensure_pipeline();
	RD *rd = RS::get_singleton()->get_rendering_device();

	if (out_texture->get_texture_rd_rid().is_valid()) {
		RDTextureFormatC format = TEXTURE_FORMAT_COMPAT(rd->texture_get_format(out_texture->get_texture_rd_rid()));
		if (static_cast<int>(format.width) == frame_size.width && static_cast<int>(format.height) == frame_size.height) {
			return OK;
		}
	}

	if (out_texture->get_texture_rd_rid().is_valid()) {
		FREE_RD_RID(out_uniform_set);
		out_uniform_set = RID();
		RID old_rid = out_texture->get_texture_rd_rid();
		out_texture->set_texture_rd_rid(RID());
		FREE_RD_RID(old_rid);
	}

	RDTextureFormatC out_texture_format;
	out_texture_format.format = RenderingDevice::DATA_FORMAT_R8G8B8A8_UNORM;
	out_texture_format.width = frame_size.width;
	out_texture_format.height = frame_size.height;
	out_texture_format.depth = 1;
	out_texture_format.array_layers = 1;
	out_texture_format.mipmaps = 1;
	// RD::TEXTURE_USAGE_CAN_UPDATE_BIT not needed since we won't update it from the CPU
	out_texture_format.usage_bits = RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT | RD::TEXTURE_USAGE_STORAGE_BIT | RD::TEXTURE_USAGE_CAN_COPY_TO_BIT;

#ifdef GDEXTENSION
	Ref<RDTextureView> texture_view;
	texture_view.instantiate();
	Ref<RDTextureFormat> out_texture_format_c = out_texture_format.get_texture_format();
#else
	RD::TextureFormat out_texture_format_c = out_texture_format;
	// Texture2DRD's canvas representation also creates an sRGB sampling view.
	// CPU-decoded YUV output needs the same mutable-format declaration as the
	// Vulkan decoder's converted RGBA output.
	out_texture_format_c.shareable_formats.push_back(RD::DATA_FORMAT_R8G8B8A8_UNORM);
	out_texture_format_c.shareable_formats.push_back(RD::DATA_FORMAT_R8G8B8A8_SRGB);
	RD::TextureView texture_view;
#endif
	out_texture->set_texture_rd_rid(rd->texture_create(out_texture_format_c, texture_view));
	rd->texture_clear(out_texture->get_texture_rd_rid(), Color(0, 0, 0, 0), 0, 1, 0, 1);

	if (out_uniform_set.is_valid()) {
		FREE_RD_RID(out_uniform_set);
	}
	out_uniform_set = _create_uniform_set(out_texture->get_texture_rd_rid(), 4);
	return OK;
}

RID YUVGPUConverter::_create_uniform_set(const RID &p_texture_rd_rid, int p_set_idx) {
#ifdef GDEXTENSION
	Ref<RDUniform> uniform;
	uniform.instantiate();
	uniform->set_binding(0);
	uniform->set_uniform_type(RD::UNIFORM_TYPE_IMAGE);
	uniform->add_id(p_texture_rd_rid);
	TypedArray<RDUniform> uniforms;
	uniforms.push_back(uniform);
#else
	RD::Uniform uniform;
	uniform.uniform_type = RD::UNIFORM_TYPE_IMAGE;
	uniform.binding = 0;
	uniform.append_id(p_texture_rd_rid);
	Vector<RD::Uniform> uniforms;
	uniforms.push_back(uniform);
#endif
	return RS::get_singleton()->get_rendering_device()->uniform_set_create(uniforms, shader, p_set_idx);
}

void YUVGPUConverter::_upload_plane_images(const Array &p_planes) {
	for (int i = 0; i < p_planes.size(); i++) {
		PackedByteArray data = p_planes[i];
		ERR_CONTINUE_MSG(data.is_empty() && i != 3, vformat("YUV plane %d was missing, cannot upload texture data.", i));
		if (data.is_empty()) {
			continue;
		}
		RS::get_singleton()->get_rendering_device()->texture_update(yuv_plane_textures[i], 0, data);
	}
}

void YUVGPUConverter::set_plane_image(int p_plane_idx, Ref<Image> p_image) {
	ERR_FAIL_INDEX((size_t)p_plane_idx, std::size(yuv_plane_images));
	if (!p_image.is_valid()) {
		yuv_plane_images[p_plane_idx] = p_image;
		return;
	}
	// Sanity checks
	int desired_frame_width = p_plane_idx == 0 || p_plane_idx == 3 ? input_frame_size.width : Math::ceil(input_frame_size.width / 2.0f);
	int desired_frame_height = p_plane_idx == 0 || p_plane_idx == 3 ? input_frame_size.height : Math::ceil(input_frame_size.height / 2.0f);
	ERR_FAIL_COND_MSG(p_image->get_width() != desired_frame_width, vformat("Wrong YUV plane width for plane %d, expected %d got %d", p_plane_idx, desired_frame_width, p_image->get_width()));
	ERR_FAIL_COND_MSG(p_image->get_height() != desired_frame_height, vformat("Wrong YUV plane height for plane %, expected %d got %d", p_plane_idx, desired_frame_height, p_image->get_height()));
	ERR_FAIL_COND_MSG(p_image->get_format() != Image::FORMAT_R8, "Wrong image format, expected R8");
	yuv_plane_images[p_plane_idx] = p_image;
}

Vector2i YUVGPUConverter::get_frame_size() const { return input_frame_size; }

void YUVGPUConverter::set_frame_size(const Vector2i &p_frame_size) {
	ERR_FAIL_COND_MSG(p_frame_size.x == 0, "Frame size cannot be zero!");
	ERR_FAIL_COND_MSG(p_frame_size.y == 0, "Frame size cannot be zero!");
	input_frame_size = p_frame_size;

	yuv_plane_images[0].unref();
	yuv_plane_images[1].unref();
	yuv_plane_images[2].unref();
	yuv_plane_images[3].unref();
	RS::get_singleton()->call_on_render_thread(callable_mp_static(&YUVGPUConverter::_initialize_on_render_thread).bind(Ref<RefCounted>(this), p_frame_size));
}

void YUVGPUConverter::convert() {
	// Image data uses copy-on-write storage. Retain a stable snapshot even if
	// playback replaces its images or the decoder recycles the source frame.
	Array planes;
	for (const Ref<Image> &image : yuv_plane_images) {
		planes.push_back(image.is_valid() ? image->get_data() : PackedByteArray());
	}
	RS::get_singleton()->call_on_render_thread(callable_mp_static(&YUVGPUConverter::_convert_on_render_thread).bind(Ref<RefCounted>(this), input_frame_size, planes));
}

void YUVGPUConverter::_convert_internal(const Vector2i &p_size, const Array &p_planes) {
	frame_size = p_size;
	// First we must ensure everything we need exists
	_ensure_pipeline();
	_ensure_plane_textures();
	_ensure_output_texture();
	_upload_plane_images(p_planes);

	RD *rd = RS::get_singleton()->get_rendering_device();

	PackedByteArray alpha = p_planes[3];
	push_constant.use_alpha = alpha.is_empty() ? 0 : 1;

	PackedByteArray push_constant_data;
	// Godot 4.7's RenderingDevice strictly validates the push constant size
	// against what the compute shader declares (4 bytes here: bool use_alpha).
	// Uploading the padded 16-byte struct gets the call rejected on every
	// frame, so the YUV->RGB pipeline never executes and video never renders
	// in Forward+/Mobile on Godot 4.7+. Pass only the declared 4 bytes.
	push_constant_data.resize(4);
	memcpy(push_constant_data.ptrw(), &push_constant, 4);

	ComputeListID compute_list = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(compute_list, pipeline);

#ifdef GDEXTENSION
	rd->compute_list_set_push_constant(compute_list, push_constant_data, push_constant_data.size());
#else
	rd->compute_list_set_push_constant(compute_list, push_constant_data.ptr(), push_constant_data.size());
#endif
	rd->compute_list_bind_uniform_set(compute_list, yuv_planes_uniform_sets[0], 0);
	rd->compute_list_bind_uniform_set(compute_list, yuv_planes_uniform_sets[1], 1);
	rd->compute_list_bind_uniform_set(compute_list, yuv_planes_uniform_sets[2], 2);
	rd->compute_list_bind_uniform_set(compute_list, yuv_planes_uniform_sets[3], 3);
	rd->compute_list_bind_uniform_set(compute_list, out_uniform_set, 4);

	rd->compute_list_dispatch(compute_list, Math::ceil(frame_size.x / 8.0f), Math::ceil(frame_size.y / 8.0f), 1);
	rd->compute_list_end();
}

Ref<Texture2D> YUVGPUConverter::get_output_texture() const {
	return out_texture;
}

void YUVGPUConverter::clear_output_texture() {
	RS::get_singleton()->call_on_render_thread(callable_mp_static(&YUVGPUConverter::_clear_on_render_thread).bind(Ref<RefCounted>(this)));
}

YUVGPUConverter::YUVGPUConverter() {
	out_texture.instantiate();
}
