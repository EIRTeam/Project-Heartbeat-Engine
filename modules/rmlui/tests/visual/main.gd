extends Control

var native_label: Label
var native_button: Button
var input_count := 0

func _ready() -> void:
	_build_background()
	RmlUi.init()
	var rml := RmlUiControl.new()
	rml.name = "RmlUiVisualDocument"
	rml.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	add_child(rml)
	rml.load_document("res://issue14.rml")

func _process(_delta: float) -> void:
	# Frame driving is deliberately explicit here; automatic lifecycle belongs to issue #15.
	RmlUi.begin_frame()

func _build_background() -> void:
	var background := ColorRect.new()
	background.color = Color("#192230")
	background.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	add_child(background)

	var title := Label.new()
	title.text = "GODOT UI BEHIND RMLUI — transparent UI should preserve this checkerboard"
	title.position = Vector2(32, 24)
	title.add_theme_font_size_override("font_size", 18)
	add_child(title)

	var checker := ColorRect.new()
	checker.color = Color("#33485b")
	checker.position = Vector2(600, 130)
	checker.size = Vector2(480, 180)
	add_child(checker)
	for row in 3:
		for col in 8:
			if (row + col) % 2 == 0:
				var tile := ColorRect.new()
				tile.color = Color("#71849a")
				tile.position = checker.position + Vector2(col * 60, row * 60)
				tile.size = Vector2(60, 60)
				add_child(tile)

	native_button = Button.new()
	native_button.text = "Godot button behind RmlUi"
	native_button.position = Vector2(48, 895)
	native_button.size = Vector2(280, 48)
	native_button.pressed.connect(func(): _set_native_message("Godot button received the click"))
	add_child(native_button)

	native_label = Label.new()
	native_label.text = "Click the exposed Godot button; type here with focus outside RmlUi."
	native_label.position = Vector2(350, 908)
	native_label.add_theme_font_size_override("font_size", 18)
	add_child(native_label)

func _input(event: InputEvent) -> void:
	if event is InputEventKey and event.pressed and not event.echo:
		input_count += 1
		if native_label:
			native_label.text = "Godot received key #%d: %s" % [input_count, OS.get_keycode_string(event.keycode)]

func _set_native_message(message: String) -> void:
	if native_label:
		native_label.text = message
