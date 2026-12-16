# RmlUi issue 14 visual checks

This project is a manual rendering/input regression check for the RmlUi fixes.
It uses the `RmlUi` module built into this checkout. Godot needs to import the
PNG fixture before a direct runtime launch, so import once first:

```sh
engine/bin/godot.linuxbsd.editor.dev.x86_64 --headless --editor \
  --path modules/rmlui/tests/visual --import
```

Then launch it with the engine binary built from the repository:

```sh
engine/bin/godot.linuxbsd.editor.dev.x86_64 \
  --path modules/rmlui/tests/visual
```

The RmlUi debugger is currently visible by default; use its event log to check
key down/up and mouse events. Debugger visibility is tracked separately in
issue #15.

## What to check

1. **CSS transforms:** the colored tiles should have visibly different rotations
   and scales.
2. **Premultiplied alpha:** translucent cards should reveal the Godot checker
   pattern behind the RmlUi document. The soft-edged PNG loaded through
   `LoadTexture`, text and rounded edges should not have dark fringes.
3. **Filters:** the orange box should blur evenly in both axes. The unsupported
   `brightness()` filter should leave the green box sharp rather than blurring
   it.
4. **Clipping:** the rotated yellow and purple content must stay inside their
   rounded clipping regions. There should be no stale clipping after a frame.
5. **Input:** type in the field and scroll the panel horizontally and vertically.
   The Godot button at the bottom should still respond when clicked outside the
   RmlUi panels; keyboard input that RmlUi doesn't consume should update the
   Godot status label.
6. **Transform-buffer capacity:** the last panel has 320 independently
   transformed cells. It should render completely without a transform-buffer
   error or missing tiles.

The renderer is currently driven explicitly by `RmlUi.begin_frame()` in this
test project. That is intentional: automatic frame lifecycle is tracked
separately in issue #15.

## Automated input tests

The companion C++ tests use a dummy render interface and run headlessly:

```sh
cd engine
scons profile=../misc/build_profiles/editor_dev_linux.py dev_build=yes tests=yes -j14
bin/godot.linuxbsd.editor.dev.x86_64 --headless --test --test-case='[RmlUi]*'
```

These check input consumption, wheel directions/release behavior, keyboard
release and modifiers, key mapping, text entry, mouse leave, and that unsupported
filters aren't reported as compiled.
