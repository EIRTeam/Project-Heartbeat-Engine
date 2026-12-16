#include "godot_platform.h"
#include "RmlUi/Core/Input.h"
#include "RmlUi/Core/StringUtilities.h"
#include "RmlUi/Core/Context.h"
#include "core/error/error_macros.h"
#include "core/input/input_enums.h"
#include "core/os/time.h"
#include "core/os/os.h"
#include "core/input/input.h"
#include "core/string/translation_server.h"
#include "godot_conversion.h"
#include "servers/display/display_server.h"
#include "servers/display/display_server_enums.h"


double SystemInterface_Godot::GetElapsedTime() {
    return Time::get_singleton()->get_ticks_usec() / 1000000.0;
}

void SystemInterface_Godot::SetMouseCursor(const Rml::String &p_cursor_name) {

    DisplayServerEnums::CursorShape shape = DisplayServerEnums::CURSOR_ARROW;

    if (p_cursor_name == "move") {
        shape = DisplayServerEnums::CURSOR_MOVE;
    } else if (p_cursor_name == "pointer") {
        shape = DisplayServerEnums::CURSOR_POINTING_HAND;
    } else if (p_cursor_name == "resize") {
        shape = DisplayServerEnums::CURSOR_BDIAGSIZE;
    } else if (p_cursor_name == "cross") {
        shape = DisplayServerEnums::CURSOR_CROSS;
    } else if (p_cursor_name == "text") {
        shape = DisplayServerEnums::CURSOR_IBEAM;
    } else if (p_cursor_name == "unavailable") {
        shape = DisplayServerEnums::CURSOR_FORBIDDEN;
    } else if (Rml::StringUtilities::StartsWith(p_cursor_name, "rmlui-scroll")) {
        shape = DisplayServerEnums::CURSOR_MOVE;
    } else if (p_cursor_name != "arrow" && !p_cursor_name.empty()) {
        ERR_FAIL_MSG(vformat("Unknown mouse cursor type %s", to_godot(p_cursor_name)));
    }

    DisplayServer::get_singleton()->cursor_set_shape(shape);
}

void SystemInterface_Godot::SetClipboardText(const Rml::String& p_text) {
    DisplayServer::get_singleton()->clipboard_set(to_godot(p_text));
}

void SystemInterface_Godot::GetClipboardText(Rml::String& p_text) {
    p_text = from_godot(DisplayServer::get_singleton()->clipboard_get());
}

void SystemInterface_Godot::ActivateKeyboard(Rml::Vector2f caret_position, float line_height) {
    
}

void SystemInterface_Godot::DeactivateKeyboard() {
    
}

int SystemInterface_Godot::TranslateString(Rml::String& r_translated, const Rml::String& p_input) {
    StringName in = to_godot(p_input);
    StringName out = TranslationServer::get_singleton()->translate(in);
    r_translated = from_godot(out);

    if (in == out) {
        return 0;
    }

    return 1;
}

int RmlGodot::convert_mouse_button(MouseButton p_button) {
	switch(p_button) {
		case MouseButton::LEFT: return 0;
		case MouseButton::RIGHT: return 1;
		case MouseButton::MIDDLE: return 2;
		case MouseButton::MB_XBUTTON1: return 3;
		case MouseButton::MB_XBUTTON2: return 4;
		default: return -1;
	}
}

Rml::Input::KeyIdentifier RmlGodot::convert_key(Key p_key, KeyLocation p_location) {
	if (p_key >= Key::A && p_key <= Key::Z) {
        return (Rml::Input::KeyIdentifier)((int)Rml::Input::KI_A + (int)(p_key - Key::A));
    }
	if (p_key >= Key::KP_0 && p_key <= Key::KP_9) {
        return (Rml::Input::KeyIdentifier)((int)Rml::Input::KI_NUMPAD0 + (int)(p_key - Key::KP_0));
    }
	if (p_key >= Key::F1 && p_key <= Key::F24) {
        return (Rml::Input::KeyIdentifier)((int)Rml::Input::KI_F1 + (int)(p_key - Key::F1));
    }
	if (p_key >= Key::KEY_0 && p_key <= Key::KEY_9) {
        return (Rml::Input::KeyIdentifier)((int)Rml::Input::KI_0 + (int)(p_key - Key::KEY_0));
    }

    const bool right = p_location == KeyLocation::RIGHT;

    switch (p_key) {
        case Key::CTRL: return right ? Rml::Input::KI_RCONTROL : Rml::Input::KI_LCONTROL;
        case Key::SHIFT: return right ? Rml::Input::KI_RSHIFT : Rml::Input::KI_LSHIFT;
        case Key::ALT: return right ? Rml::Input::KI_RMENU : Rml::Input::KI_LMENU;
        case Key::META: return right ? Rml::Input::KI_RMETA : Rml::Input::KI_LMETA;
        case Key::INSERT: return Rml::Input::KI_INSERT;
        case Key::KEY_DELETE: return Rml::Input::KI_DELETE;
        case Key::PAGEUP: return Rml::Input::KI_PRIOR;
        case Key::PAGEDOWN: return Rml::Input::KI_NEXT;
        case Key::LEFT: return Rml::Input::KI_LEFT;
        case Key::UP: return Rml::Input::KI_UP;
        case Key::DOWN: return Rml::Input::KI_DOWN;
        case Key::RIGHT: return Rml::Input::KI_RIGHT;
        case Key::HOME: return Rml::Input::KI_HOME;
        case Key::END: return Rml::Input::KI_END;
        case Key::ESCAPE: return Rml::Input::KI_ESCAPE;
        case Key::ENTER: return Rml::Input::KI_RETURN;
        case Key::BACKSPACE: return Rml::Input::KI_BACK;
        case Key::TAB: return Rml::Input::KI_TAB;
        case Key::SPACE: return Rml::Input::KI_SPACE;
        case Key::CAPSLOCK: return Rml::Input::KI_CAPITAL;
        case Key::NUMLOCK: return Rml::Input::KI_NUMLOCK;
        case Key::SCROLLLOCK: return Rml::Input::KI_SCROLL;
        case Key::PAUSE: return Rml::Input::KI_PAUSE;
        case Key::PRINT: return Rml::Input::KI_SNAPSHOT;
        case Key::MENU: return Rml::Input::KI_APPS;
        case Key::CLEAR: return Rml::Input::KI_CLEAR;
        case Key::HELP: return Rml::Input::KI_HELP;

        // Numpad.
        case Key::KP_ENTER: return Rml::Input::KI_NUMPADENTER;
        case Key::KP_MULTIPLY: return Rml::Input::KI_MULTIPLY;
        case Key::KP_ADD: return Rml::Input::KI_ADD;
        case Key::KP_SUBTRACT: return Rml::Input::KI_SUBTRACT;
        case Key::KP_PERIOD: return Rml::Input::KI_DECIMAL;
        case Key::KP_DIVIDE: return Rml::Input::KI_DIVIDE;

        // Punctuation, named after the US layout like RmlUi's OEM keys.
        case Key::SEMICOLON: return Rml::Input::KI_OEM_1;
        case Key::EQUAL: return Rml::Input::KI_OEM_PLUS;
        case Key::COMMA: return Rml::Input::KI_OEM_COMMA;
        case Key::MINUS: return Rml::Input::KI_OEM_MINUS;
        case Key::PERIOD: return Rml::Input::KI_OEM_PERIOD;
        case Key::SLASH: return Rml::Input::KI_OEM_2;
        case Key::QUOTELEFT: return Rml::Input::KI_OEM_3;
        case Key::BRACKETLEFT: return Rml::Input::KI_OEM_4;
        case Key::BACKSLASH: return Rml::Input::KI_OEM_5;
        case Key::BRACKETRIGHT: return Rml::Input::KI_OEM_6;
        case Key::APOSTROPHE: return Rml::Input::KI_OEM_7;
        case Key::LESS: return Rml::Input::KI_OEM_102;

        default: break;
    }

    return Rml::Input::KI_UNKNOWN;
}

int RmlGodot::get_key_modifiers(const Ref<InputEventWithModifiers> &p_event) {
    if (p_event.is_null()) {
        return 0;
    }

    int modifiers = 0;
    if (p_event->is_ctrl_pressed()) {
        modifiers |= Rml::Input::KM_CTRL;
    }
    if (p_event->is_shift_pressed()) {
        modifiers |= Rml::Input::KM_SHIFT;
    }
    if (p_event->is_alt_pressed()) {
        modifiers |= Rml::Input::KM_ALT;
    }
    if (p_event->is_meta_pressed()) {
        modifiers |= Rml::Input::KM_META;
    }
    return modifiers;
}

Rml::Vector2f RmlGodot::get_wheel_delta(const Ref<InputEventMouseButton> &p_event) {
    if (p_event.is_null() || !p_event->is_pressed()) {
        return Rml::Vector2f();
    }

    // Godot reports a factor of 0 when the device doesn't support it.
    const float factor = p_event->get_factor() != 0.0f ? p_event->get_factor() : 1.0f;

    switch (p_event->get_button_index()) {
        case MouseButton::WHEEL_UP: return Rml::Vector2f(0.0f, -factor);
        case MouseButton::WHEEL_DOWN: return Rml::Vector2f(0.0f, factor);
        case MouseButton::WHEEL_LEFT: return Rml::Vector2f(-factor, 0.0f);
        case MouseButton::WHEEL_RIGHT: return Rml::Vector2f(factor, 0.0f);
        default: return Rml::Vector2f();
    }
}

static bool is_wheel_button(MouseButton p_button) {
    return p_button == MouseButton::WHEEL_UP || p_button == MouseButton::WHEEL_DOWN || p_button == MouseButton::WHEEL_LEFT || p_button == MouseButton::WHEEL_RIGHT;
}

bool RmlGodot::process_event(Rml::Context *p_context, const Ref<InputEvent> &p_event) {
    ERR_FAIL_NULL_V(p_context, false);

    // RmlUi's Process* functions return true when the event was *not* consumed.
    if (Ref<InputEventMouseMotion> motion = p_event; motion.is_valid()) {
        const Vector2 pos = motion->get_global_position();
        return !p_context->ProcessMouseMove(pos.x, pos.y, get_key_modifiers(motion));
    }

    if (Ref<InputEventMouseButton> mouse_button = p_event; mouse_button.is_valid()) {
        const int modifiers = get_key_modifiers(mouse_button);
        const MouseButton button_idx = mouse_button->get_button_index();

        if (is_wheel_button(button_idx)) {
            if (!mouse_button->is_pressed()) {
                // Godot sends a release for each wheel step; only the press scrolls.
                return false;
            }
            return !p_context->ProcessMouseWheel(get_wheel_delta(mouse_button), modifiers);
        }

        const int rml_button = convert_mouse_button(button_idx);
        if (rml_button < 0) {
            return false;
        }

        if (mouse_button->is_pressed()) {
            return !p_context->ProcessMouseButtonDown(rml_button, modifiers);
        }
        return !p_context->ProcessMouseButtonUp(rml_button, modifiers);
    }

    if (Ref<InputEventKey> key = p_event; key.is_valid()) {
        const int modifiers = get_key_modifiers(key);
        const Key keycode = key->get_keycode() != Key::NONE ? key->get_keycode() : key->get_physical_keycode();
        const Rml::Input::KeyIdentifier key_identifier = convert_key(keycode, key->get_location());

        if (!key->is_pressed()) {
            return !p_context->ProcessKeyUp(key_identifier, modifiers);
        }

        bool consumed = !p_context->ProcessKeyDown(key_identifier, modifiers);

        // Text is sent separately so that text fields receive the actual characters typed.
        const char32_t unicode = key->get_unicode();
        // Ctrl+Alt together is AltGr on Windows, which still produces text.
        const bool command_modifier = key->is_meta_pressed() || (key->is_ctrl_pressed() != key->is_alt_pressed());
        if (unicode >= 32 && unicode != 127 && !command_modifier) {
            consumed = !p_context->ProcessTextInput(static_cast<Rml::Character>(unicode)) || consumed;
        }

        return consumed;
    }

    return false;
}

void RmlGodot::process_mouse_leave(Rml::Context *p_context) {
    ERR_FAIL_NULL(p_context);
    p_context->ProcessMouseLeave();
}
