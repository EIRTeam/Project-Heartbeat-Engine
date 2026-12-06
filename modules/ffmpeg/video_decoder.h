/**************************************************************************/
/*  video_decoder.h                                                       */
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

#ifndef VIDEO_DECODER_H
#define VIDEO_DECODER_H
// Osu inspired ffmpeg decoding code

#include "gdextension_build/sync_compat.h"

#ifdef GDEXTENSION

// Headers for building as GDExtension plug-in.
#include "gdextension_build/command_queue_mt.h"
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/mutex.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/core/mutex_lock.hpp>
#include <godot_cpp/godot.hpp>
#include <godot_cpp/templates/list.hpp>

using namespace godot;

#else

#include "core/io/file_access.h"
#include "core/templates/command_queue_mt.h"
#include "scene/resources/image_texture.h"

#endif

#include "ffmpeg_codec.h"
#include "ffmpeg_frame.h"

#include <atomic>
#include <thread>

String ffmpeg_get_error_message(int p_error_code);

enum FFmpegFrameFormat {
	RGBA8,
	YUV420P,
	YUVA420P,
	VULKAN,
};

class DecodedFrame : public RefCounted {
	double time;
	Ref<ImageTexture> texture;
	Ref<Image> image;
	Ref<Image> yuv_images[4];
	FFmpegFrameFormat format = FFmpegFrameFormat::RGBA8;
	Ref<FFmpegFrame> vulkan_frame;

public:
#ifdef FFMPEG_GPU_DECODE_ENABLED
	DecodedFrame(double p_time, Ref<FFmpegFrame> p_frame);
	Ref<FFmpegFrame> get_vulkan_frame() const { return vulkan_frame; }
#endif
	Ref<ImageTexture> get_texture() const;
	void set_texture(const Ref<ImageTexture> &p_texture);
	Ref<Image> get_image() const { return image; };

	double get_time() const;
	void set_time(double p_time);

	void set_yuv_image_plane(int p_plane_idx, Ref<Image> p_image);
	Ref<Image> get_yuv_image_plane(int p_plane_idx) const;

	DecodedFrame(double p_time, Ref<ImageTexture> p_texture);
	DecodedFrame(double p_time, Ref<Image> p_image);

	FFmpegFrameFormat get_format() const { return format; }
	void set_format(const FFmpegFrameFormat &p_format) { format = p_format; }
};

class DecodedAudioFrame : public RefCounted {
	double time;

public:
	PackedFloat32Array sample_data;
	double get_time() const;
	PackedFloat32Array get_sample_data() const;
	DecodedAudioFrame(double p_time) { time = p_time; };
};

struct SwsContext;
struct SwrContext;
struct AVStream;
struct AVIOContext;
struct AVFormatContext;
struct AVCodecContext;
struct AVBufferRef;
struct AVCodec;
struct AVFrame;
struct AVPacket;

class VideoDecoder : public RefCounted {
public:
	enum DecodePolicy {
		DECODE_DEFAULT,
		DECODE_SOFTWARE_ONLY,
		DECODE_PREFER_GPU,
		DECODE_REQUIRE_GPU,
	};
	enum DecodeBackend {
		BACKEND_PENDING,
		BACKEND_SOFTWARE,
		BACKEND_VULKAN,
	};
	enum HardwareVideoDecoder {
		NONE = 0,
		NVDEC = 1,
		INTEL_QUICK_SYNC = 2,
		DXVA2 = 4,
		VDPAU = 8,
		VAAPI = 16,
		ANDROID_MEDIACODEC = 32,
		APPLE_VIDEOTOOLBOX = 64,
		ANY = INT_MAX,
	};
	enum DecoderState {
		READY,
		RUNNING,
		FAULTED,
		END_OF_STREAM,
		STOPPED
	};

private:
	friend struct VideoDecoderTestAccess;

	FFmpegFrameFormat frame_format = FFmpegFrameFormat::RGBA8;
	DecodePolicy decode_policy = DECODE_DEFAULT;
	bool gpu_output_requested = false;
	String gpu_failure_reason;
	SafeNumeric<int> decoded_backend;
	Vector<Ref<DecodedAudioFrame>> decoded_audio_frames;

	Ref<CoreBind::Mutex> audio_buffer_mutex;

	SwsContext *sws_context = nullptr;
	SwrContext *swr_context = nullptr;
	// Startup can publish a fault before the worker exists. Once started, only
	// the worker changes the state; playback/control paths only observe it.
	std::atomic<DecoderState> decoder_state{ DecoderState::READY };
	mutable CommandQueueMT decoder_commands;
	AVStream *video_stream = nullptr;
	AVStream *audio_stream = nullptr;
	AVIOContext *io_context = nullptr;
	AVFormatContext *format_context = nullptr;
	AVCodecContext *video_codec_context = nullptr;
	AVCodecContext *audio_codec_context = nullptr;
	AVBufferRef *vulkan_device_context = nullptr;
	bool input_opened = false;
	bool has_audio = false;
	bool hw_decoding_allowed = false;
	bool vulkan_output_enabled = false;
	double video_time_base_in_seconds;
	double audio_time_base_in_seconds;
	double duration;
	double skip_output_until_time = -1.0;
	bool preserve_seek_preroll = false;
	Ref<FFmpegFrame> seek_preroll_frame;
	double seek_preroll_time = 0.0;
	SafeFlag skip_current_outputs;
	SafeFlag seek_in_progress;
	SafeNumeric<float> last_decoded_frame_time;
	Ref<FileAccess> video_file;
	BitField<HardwareVideoDecoder> target_hw_video_decoders = HardwareVideoDecoder::ANY;
	Ref<CoreBind::Mutex> available_textures_mutex;
	List<Ref<ImageTexture>> available_textures;
	Ref<CoreBind::Mutex> hw_transfer_frames_mutex;
	List<Ref<FFmpegFrame>> hw_transfer_frames;
	Ref<CoreBind::Mutex> scaler_frames_mutex;
	List<Ref<FFmpegFrame>> scaler_frames;
	Ref<CoreBind::Mutex> decoded_frames_mutex;
	Vector<Ref<DecodedFrame>> decoded_frames;
	std::thread *thread = nullptr;
	SafeFlag thread_abort;
	AVCodec const *forced_video_codec = nullptr;

	bool looping = false;

	static int _read_packet_callback(void *p_opaque, uint8_t *p_buf, int p_buf_size);
	static int64_t _stream_seek_callback(void *p_opaque, int64_t p_offset, int p_whence);
	void prepare_decoding(bool p_probe_stream_info = true);
	Error recreate_codec_context();
#ifdef FFMPEG_GPU_DECODE_ENABLED
	bool _initialize_vulkan_device_context(int p_codec_id);
#endif

	void _seek_command(double p_target_timestamp, bool p_preserve_preroll);
	static void _thread_func(VideoDecoder *p_decoder, AVPacket *p_packet, AVFrame *p_receive_frame);
	void _set_faulted();
	void _decode_next_frame(AVPacket *p_packet, AVFrame *p_receive_frame);
	void _drain_at_end_of_stream(AVFrame *p_receive_frame);
	int _send_packet(AVCodecContext *p_codec_context, AVFrame *p_receive_frame, AVPacket *p_packet);
	void _try_disable_hw_decoding(int p_error_code);
	void _read_decoded_frames(AVFrame *p_received_frame);
	void _read_decoded_audio_frames(AVFrame *p_received_frame);

	void _hw_transfer_frame_return(Ref<FFmpegFrame> p_hw_frame);
	void _scaler_frame_return(Ref<FFmpegFrame> p_hw_frame);

	Ref<FFmpegFrame> _ensure_frame_pixel_format(Ref<FFmpegFrame> p_frame, int p_target_pixel_format);
	Ref<DecodedFrame> _unwrap_yuv_frame(double p_frame_time, Ref<FFmpegFrame> p_frame, FFmpegFrameFormat p_out_format);
	AVFrame *_ensure_frame_audio_format(AVFrame *p_frame, int p_target_audio_format);
	String _codec_id_to_preferred_decoder_name(int p_codec_id) const;

public:
#ifdef FFMPEG_GPU_TESTS_ENABLED
	// Synchronous diagnostic: caller must keep RenderingDevice alive until return.
	static Error test_vulkan_decode(const String &p_path);
	static Dictionary test_vulkan_output_stats(RID p_texture = RID());
	static void test_vulkan_color_validation();
#endif
	struct AvailableDecoderInfo {
		Ref<FFmpegCodec> codec;
	};
	void seek(double p_time, bool p_wait = false, bool p_preserve_preroll = false);
	void start_decoding();
	void return_frames(Vector<Ref<DecodedFrame>> p_frames);
	void return_frame(Ref<DecodedFrame> p_frame);
	Vector<Ref<DecodedFrame>> get_decoded_frames();
	Vector<Ref<DecodedAudioFrame>> get_decoded_audio_frames();
	DecoderState get_decoder_state() const;
	double get_last_decoded_frame_time() const;
	bool is_running() const;
	bool is_seeking() const { return seek_in_progress.is_set(); }
	DecodeBackend get_decode_backend() const { return DecodeBackend(decoded_backend.get()); }
	String get_gpu_failure_reason() const { return gpu_failure_reason; }
	double get_duration() const;
	Vector2i get_size() const;
	int get_audio_mix_rate() const;
	int get_audio_channel_count() const;
	FFmpegFrameFormat get_frame_format() const { return frame_format; }

	VideoDecoder(Ref<FileAccess> p_file, DecodePolicy p_policy = DECODE_DEFAULT);
	~VideoDecoder();
};

#endif // VIDEO_DECODER_H
