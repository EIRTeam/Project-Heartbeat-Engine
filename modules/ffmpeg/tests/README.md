# FFmpeg regressions

## Decoder state

The native test injects a video drain error without a GPU and checks that
neither EOF nor a queued rewind can overwrite the fault. Run an engine build
with `tests=yes`:

```sh
engine/bin/godot.linuxbsd.editor.dev.x86_64 --headless --test \
  --test-case='[FFmpeg]*Decoder fault during EOF drain*'
```

The headless stress test uses software decoding and repeats playback, pending
seeks, synchronous stops, EOF/replay, and teardown. Use an RGB fixture to
avoid GPU color conversion and a process timeout to catch blocked seeks:

```sh
ffmpeg -f lavfi -i testsrc=size=96x64:rate=24 -t 2 -c:v libx264rgb -g 12 -pix_fmt bgr24 /tmp/decoder-state.mp4
timeout 30s engine/bin/godot.linuxbsd.editor.dev.x86_64 --headless \
  --path modules/ffmpeg/tests/decoder_state --script res://test.gd \
  -- /tmp/decoder-state.mp4
```

Success prints `DECODER_STATE_TEST result=PASS`. Repeat with a
ThreadSanitizer build (`use_tsan=yes`) where supported.

## GPU converter lifetime

The C++ tests run with the dummy renderer and deterministically leave clear
commands pending while the playback-side owner is released:

```sh
engine/bin/godot.linuxbsd.editor.dev.x86_64 --headless --test --test-case='[FFmpeg]*converter*'
```

For GPU coverage, run the stress script from a Godot project with a display and
YUV420P and YUVA420P videos (use absolute paths):

```sh
engine/bin/godot.linuxbsd.editor.dev.x86_64 \
  --path /path/to/project --rendering-method mobile --render-thread separate \
  --script /absolute/path/to/modules/ffmpeg/tests/stress_gpu_converter.gd \
  -- /path/to/yuv420p.webm /path/to/yuva420p.webm
```

Repeat with `--render-thread safe` for execution on the main/render thread.
Use an ASan build and Vulkan validation where available. The script alternates
release during playback, stop/clear/release, and stop/restart/release after seeks,
retaining the public output wrapper across teardown and sampling the cleared
output on selected iterations. It must finish without
invalid-object, wrong-thread, invalid-RID, sanitizer, or GPU-validation errors.
Also check normal playback colors/alpha.
