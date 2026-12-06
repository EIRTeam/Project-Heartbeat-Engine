#pragma once

#include "tests/test_macros.h"

namespace TestVideoDecoderState {

void check_fault_during_eof_drain();

TEST_CASE("[FFmpeg][SceneTree] Decoder fault during EOF drain is not overwritten") {
	check_fault_during_eof_drain();
}

} // namespace TestVideoDecoderState
