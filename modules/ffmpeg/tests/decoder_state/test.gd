extends SceneTree

# Values exposed by FFmpegVideoStreamPlayback.get_playback_timing().
const END_OF_STREAM := 3
const ITERATIONS := 64

func _initialize() -> void:
	call_deferred("_run")

func _fail(message: String) -> void:
	printerr("DECODER_STATE_TEST result=FAIL ", message)
	quit(1)

func _wait_state(playback: VideoStreamPlayback, condition: Callable) -> bool:
	var deadline := Time.get_ticks_msec() + 3000
	while Time.get_ticks_msec() < deadline:
		playback.update(0.0)
		var timing: Dictionary = playback.call("get_playback_timing")
		if condition.call(timing):
			return true
		await process_frame
	return false

func _run() -> void:
	var args := OS.get_cmdline_user_args()
	if args.size() != 1:
		_fail("expected the path to the RGB video fixture")
		return

	var stream := FFmpegVideoStream.new()
	stream.file = args[0]
	stream.decode_policy = FFmpegVideoStream.DECODE_SOFTWARE_ONLY
	var player := VideoStreamPlayer.new()
	player.stream = stream
	root.add_child(player)
	var playback := player.get_stream_playback()
	if playback == null:
		_fail("could not instantiate playback")
		return

	# Keep all playback/control calls on the main thread; it is the decoder
	# worker that runs concurrently with them.
	for index in range(ITERATIONS):
		var check_eof := index % 8 == 0
		player.paused = check_eof
		player.play()
		player.stream_position = 0.75
		if check_eof:
			playback.update(0.0)
		await process_frame
		player.stream_position = 0.25
		if check_eof:
			if not await _wait_state(playback, func(timing: Dictionary) -> bool:
				return timing.playing and timing.has_frame and not timing.seeking \
						and absf(float(timing.selected_frame_time) - 0.25) < 0.025
			):
				_fail("no frame at the backward seek target in iteration %d" % index)
				return
			player.stream_position = player.get_stream_length() + 0.25
			if not await _wait_state(playback, func(timing: Dictionary) -> bool:
				return timing.playing and not timing.seeking and timing.decoder_state == END_OF_STREAM
			):
				_fail("decoder did not reach EOF in iteration %d" % index)
				return

		# The synchronous rewind must finish both from EOF and with an
		# asynchronous seek still pending. The next play reuses this decoder.
		player.stop()
		playback.update(1.0)
		var timing: Dictionary = playback.call("get_playback_timing")
		if timing.playing or timing.has_frame:
			_fail("stop did not leave playback idle in iteration %d" % index)
			return

	# Release both owners while the worker is still live.
	player.play()
	player.stream_position = 0.75
	player.free()
	playback = null
	print("DECODER_STATE_TEST result=PASS")
	quit()
