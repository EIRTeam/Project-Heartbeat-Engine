#pragma once

#include "RmlUi/Core/Input.h"
#include "RmlUi/Core/SystemInterface.h"
#include "RmlUi/Core/FileInterface.h"
#include "RmlUi/Core/Types.h"
#include "core/input/input_enums.h"
#include "core/input/input_event.h"
#include "core/os/keyboard.h"

class SystemInterface_Godot : public Rml::SystemInterface {
    double GetElapsedTime() override;

    void SetMouseCursor(const Rml::String &p_cursor_name) override;
	
    void SetClipboardText(const Rml::String& p_text) override;
	void GetClipboardText(Rml::String& p_text) override;

	void ActivateKeyboard(Rml::Vector2f caret_position, float line_height) override;
	void DeactivateKeyboard() override;
	int TranslateString(Rml::String& r_translated, const Rml::String& p_input) override;
};

namespace RmlGodot {
	// Returns -1 for buttons RmlUi doesn't handle as buttons (e.g. the mouse wheel).
	int convert_mouse_button(MouseButton p_button);
	Rml::Input::KeyIdentifier convert_key(Key p_key, KeyLocation p_location = KeyLocation::UNSPECIFIED);
	int get_key_modifiers(const Ref<InputEventWithModifiers> &p_event);
	// Wheel delta in RmlUi's convention (positive is down/right), zero if the event isn't a wheel press.
	Rml::Vector2f get_wheel_delta(const Ref<InputEventMouseButton> &p_event);
	// Returns true if RmlUi consumed the event.
	bool process_event(Rml::Context *p_context, const Ref<InputEvent> &p_event);
	void process_mouse_leave(Rml::Context *p_context);
};