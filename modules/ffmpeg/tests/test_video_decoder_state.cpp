#include "../video_decoder.h"

#include "tests/test_macros.h"

extern "C" {
#include "libavcodec/avcodec.h"
}

struct VideoDecoderTestAccess {
	static void check_fault_during_eof_drain() {
		Ref<VideoDecoder> decoder = memnew(VideoDecoder(Ref<FileAccess>(), VideoDecoder::DECODE_SOFTWARE_ONLY));
		// An unopened codec rejects a drain packet with EINVAL. This exercises
		// the Vulkan fault handling without a GPU or a broken media fixture.
		decoder->video_codec_context = avcodec_alloc_context3(nullptr);
		REQUIRE(decoder->video_codec_context != nullptr);
		decoder->vulkan_output_enabled = true;
		decoder->seek_in_progress.set();

		// Queue a rewind before the fault and let the usual worker command
		// handler run it after the fault.
		decoder->skip_current_outputs.set();
		decoder->decoder_commands.push(decoder.ptr(), &VideoDecoder::_seek_command, 0.0, false);
		decoder->_drain_at_end_of_stream(nullptr);
		REQUIRE(decoder->get_decoder_state() == VideoDecoder::FAULTED);
		CHECK_FALSE(decoder->is_seeking());

		decoder->decoder_commands.flush_if_pending();
		CHECK(decoder->get_decoder_state() == VideoDecoder::FAULTED);
		CHECK_FALSE(decoder->skip_current_outputs.is_set());
		CHECK_FALSE(decoder->is_seeking());

		// A new synchronous rewind must not enqueue work on a faulted decoder.
		decoder->seek(0.0, true);
		CHECK(decoder->get_decoder_state() == VideoDecoder::FAULTED);
		CHECK_FALSE(decoder->is_seeking());
	}
};

namespace TestVideoDecoderState {

void check_fault_during_eof_drain() {
	VideoDecoderTestAccess::check_fault_during_eof_drain();
}

} // namespace TestVideoDecoderState
