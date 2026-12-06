#pragma once

#include "../backend/godot_platform.h"
#include "../thirdparty/RmlUi/Source/Core/FontEngineDefault/FontEngineInterfaceDefault.h"

#include "RmlUi/Core/Context.h"
#include "RmlUi/Core/Core.h"
#include "RmlUi/Core/Element.h"
#include "RmlUi/Core/ElementDocument.h"
#include "RmlUi/Core/Elements/ElementFormControlInput.h"
#include "RmlUi/Core/Event.h"
#include "RmlUi/Core/EventListener.h"
#include "RmlUi/Core/RenderInterface.h"
#include "core/input/input_event.h"
#include "scene/theme/default_font.gen.h"
#include "tests/test_macros.h"

namespace TestRmlUiInput {

// RmlUi needs a render interface to create contexts, but these tests only check input.
class NullRenderInterface : public Rml::RenderInterface {
	uintptr_t next_handle = 1;

public:
	Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex> p_vertices, Rml::Span<const int> p_indices) override { return next_handle++; }
	void RenderGeometry(Rml::CompiledGeometryHandle p_geometry, Rml::Vector2f p_translation, Rml::TextureHandle p_texture) override {}
	void ReleaseGeometry(Rml::CompiledGeometryHandle p_geometry) override {}
	Rml::TextureHandle LoadTexture(Rml::Vector2i &r_dimensions, const Rml::String &p_source) override {
		r_dimensions = Rml::Vector2i();
		return 0;
	}
	Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte> p_source, Rml::Vector2i p_dimensions) override { return next_handle++; }
	void ReleaseTexture(Rml::TextureHandle p_texture) override {}
	void EnableScissorRegion(bool p_enable) override {}
	void SetScissorRegion(Rml::Rectanglei p_region) override {}
};

class RecordingListener : public Rml::EventListener {
public:
	LocalVector<int> keys;
	LocalVector<int> modifiers;
	bool stop_propagation = false;

	void ProcessEvent(Rml::Event &p_event) override {
		keys.push_back(p_event.GetParameter<int>("key_identifier", 0));
		int mods = 0;
		mods |= p_event.GetParameter<int>("ctrl_key", 0) ? Rml::Input::KM_CTRL : 0;
		mods |= p_event.GetParameter<int>("shift_key", 0) ? Rml::Input::KM_SHIFT : 0;
		mods |= p_event.GetParameter<int>("alt_key", 0) ? Rml::Input::KM_ALT : 0;
		mods |= p_event.GetParameter<int>("meta_key", 0) ? Rml::Input::KM_META : 0;
		modifiers.push_back(mods);
		if (stop_propagation) {
			p_event.StopPropagation();
		}
	}
};

// Layout (in a 400x300 context):
//   #box     (0, 0)   100x50
//   #scroll  (0, 60)  100x60, scrollable both ways
//   #field   (0, 140) 150x20 text input
// Anything outside the 200x200 body is empty space.
static const char *TEST_DOCUMENT = R"(
<rml>
<head>
<style>
	body { position: absolute; left: 0; top: 0; width: 200px; height: 200px; margin: 0; padding: 0; font-family: OpenSans; font-size: 14px; }
	div { display: block; }
	#box { position: absolute; left: 0; top: 0; width: 100px; height: 50px; }
	#scroll { position: absolute; left: 0; top: 60px; width: 100px; height: 60px; overflow: auto; }
	#content { width: 500px; height: 500px; }
	#field { position: absolute; left: 0; top: 140px; width: 150px; height: 20px; }
</style>
</head>
<body>
	<div id="box"/>
	<div id="scroll"><div id="content"/></div>
	<input id="field" type="text"/>
</body>
</rml>
)";

static const Vector2 BOX_POS = Vector2(50, 25);
static const Vector2 SCROLL_POS = Vector2(50, 90);
static const Vector2 FIELD_POS = Vector2(75, 150);
static const Vector2 EMPTY_POS = Vector2(350, 250);

struct RmlTestContext {
	NullRenderInterface render_interface;
	Rml::FontEngineInterfaceDefault font_interface;
	Rml::Context *context = nullptr;
	Rml::ElementDocument *document = nullptr;

	RmlTestContext() {
		Rml::SetRenderInterface(&render_interface);
		Rml::SetFontEngineInterface(&font_interface);
		if (!Rml::Initialise()) {
			return;
		}
		Rml::LoadFontFace(Rml::Span<const Rml::byte>(_font_OpenSans_SemiBold, _font_OpenSans_SemiBold_size), "OpenSans", Rml::Style::FontStyle::Normal, Rml::Style::FontWeight::Auto, true);
		context = Rml::CreateContext("test", Rml::Vector2i(400, 300));
		context->SetDefaultScrollBehavior(Rml::ScrollBehavior::Instant, 1.0f);
		document = context->LoadDocumentFromMemory(TEST_DOCUMENT);
		document->Show();
		context->Update();
	}

	~RmlTestContext() {
		Rml::Shutdown();
	}

	Rml::Element *get(const char *p_id) {
		return document->GetElementById(p_id);
	}

	bool send(const Ref<InputEvent> &p_event) {
		const bool consumed = RmlGodot::process_event(context, p_event);
		context->Update();
		return consumed;
	}

	bool move_to(const Vector2 &p_pos) {
		Ref<InputEventMouseMotion> motion;
		motion.instantiate();
		motion->set_position(p_pos);
		motion->set_global_position(p_pos);
		return send(motion);
	}

	bool button(MouseButton p_button, bool p_pressed, const Vector2 &p_pos, float p_factor = 1.0f) {
		Ref<InputEventMouseButton> event;
		event.instantiate();
		event->set_button_index(p_button);
		event->set_pressed(p_pressed);
		event->set_position(p_pos);
		event->set_global_position(p_pos);
		event->set_factor(p_factor);
		return send(event);
	}

	void click(const Vector2 &p_pos) {
		move_to(p_pos);
		button(MouseButton::LEFT, true, p_pos);
		button(MouseButton::LEFT, false, p_pos);
	}
};

static Ref<InputEventKey> make_key(Key p_keycode, bool p_pressed, char32_t p_unicode = 0) {
	Ref<InputEventKey> key;
	key.instantiate();
	key->set_keycode(p_keycode);
	key->set_physical_keycode(p_keycode);
	key->set_pressed(p_pressed);
	key->set_unicode(p_unicode);
	return key;
}

TEST_CASE("[RmlUi] Mouse events are consumed only over RmlUi elements") {
	RmlTestContext rml;
	REQUIRE(rml.document != nullptr);

	CHECK_MESSAGE(rml.move_to(BOX_POS), "Moving over an element should consume the event.");
	CHECK_MESSAGE(rml.button(MouseButton::LEFT, true, BOX_POS), "Clicking an element should consume the event.");
	CHECK(rml.button(MouseButton::LEFT, false, BOX_POS));

	CHECK_FALSE_MESSAGE(rml.move_to(EMPTY_POS), "Moving over empty space must reach the game.");
	CHECK_FALSE_MESSAGE(rml.button(MouseButton::LEFT, true, EMPTY_POS), "Clicking empty space must reach the game.");
	CHECK_FALSE(rml.button(MouseButton::LEFT, false, EMPTY_POS));
	CHECK_FALSE_MESSAGE(rml.button(MouseButton::MB_XBUTTON1, true, EMPTY_POS), "Extra buttons over empty space must reach the game.");
}

TEST_CASE("[RmlUi] Keyboard events are consumed only when RmlUi stops them") {
	// Listeners must outlive the context that references them.
	RecordingListener listener;
	RmlTestContext rml;
	REQUIRE(rml.document != nullptr);
	rml.document->AddEventListener(Rml::EventId::Keydown, &listener);

	CHECK_FALSE_MESSAGE(rml.send(make_key(Key::A, true)), "Keys nothing handles must reach the game.");
	CHECK(listener.keys.size() == 1);

	listener.stop_propagation = true;
	CHECK_MESSAGE(rml.send(make_key(Key::A, true)), "Keys an element stops must be consumed.");
}

TEST_CASE("[RmlUi] Mouse wheel scrolls in the right direction on both axes") {
	RmlTestContext rml;
	REQUIRE(rml.document != nullptr);
	Rml::Element *scroll = rml.get("scroll");
	REQUIRE(scroll != nullptr);

	rml.move_to(SCROLL_POS);

	rml.button(MouseButton::WHEEL_DOWN, true, SCROLL_POS);
	const float scrolled_down = scroll->GetScrollTop();
	CHECK_MESSAGE(scrolled_down > 0.0f, "Wheel down should scroll down.");

	CHECK_FALSE_MESSAGE(rml.button(MouseButton::WHEEL_DOWN, false, SCROLL_POS), "Wheel releases must be ignored, not consumed.");
	CHECK_MESSAGE(scroll->GetScrollTop() == doctest::Approx(scrolled_down), "Wheel release must not scroll again.");

	rml.button(MouseButton::WHEEL_UP, true, SCROLL_POS);
	CHECK_MESSAGE(scroll->GetScrollTop() < scrolled_down, "Wheel up should scroll up.");

	rml.button(MouseButton::WHEEL_RIGHT, true, SCROLL_POS);
	CHECK_MESSAGE(scroll->GetScrollLeft() > 0.0f, "Wheel right should scroll horizontally.");
	CHECK_MESSAGE(scroll->GetScrollTop() < scrolled_down, "Wheel right must not scroll vertically.");
}

TEST_CASE("[RmlUi] Wheel delta conversion") {
	Ref<InputEventMouseButton> event;
	event.instantiate();
	event->set_pressed(true);
	event->set_factor(2.0f);

	event->set_button_index(MouseButton::WHEEL_UP);
	CHECK(RmlGodot::get_wheel_delta(event) == Rml::Vector2f(0.0f, -2.0f));
	event->set_button_index(MouseButton::WHEEL_DOWN);
	CHECK(RmlGodot::get_wheel_delta(event) == Rml::Vector2f(0.0f, 2.0f));
	event->set_button_index(MouseButton::WHEEL_LEFT);
	CHECK(RmlGodot::get_wheel_delta(event) == Rml::Vector2f(-2.0f, 0.0f));
	event->set_button_index(MouseButton::WHEEL_RIGHT);
	CHECK(RmlGodot::get_wheel_delta(event) == Rml::Vector2f(2.0f, 0.0f));

	event->set_factor(0.0f);
	CHECK_MESSAGE(RmlGodot::get_wheel_delta(event) == Rml::Vector2f(1.0f, 0.0f), "A factor of 0 means the device doesn't report one.");

	event->set_pressed(false);
	CHECK(RmlGodot::get_wheel_delta(event) == Rml::Vector2f());

	event->set_pressed(true);
	event->set_button_index(MouseButton::LEFT);
	CHECK(RmlGodot::get_wheel_delta(event) == Rml::Vector2f());
}

TEST_CASE("[RmlUi] Key releases and modifiers reach RmlUi") {
	RecordingListener down_listener;
	RecordingListener up_listener;
	RmlTestContext rml;
	REQUIRE(rml.document != nullptr);
	rml.document->AddEventListener(Rml::EventId::Keydown, &down_listener);
	rml.document->AddEventListener(Rml::EventId::Keyup, &up_listener);

	Ref<InputEventKey> key = make_key(Key::S, true);
	key->set_ctrl_pressed(true);
	key->set_shift_pressed(true);
	rml.send(key);
	key->set_pressed(false);
	rml.send(key);

	REQUIRE(down_listener.keys.size() == 1);
	REQUIRE(up_listener.keys.size() == 1);
	CHECK(down_listener.keys[0] == Rml::Input::KI_S);
	CHECK_MESSAGE(up_listener.keys[0] == Rml::Input::KI_S, "Key releases must be sent as keyup.");
	CHECK(down_listener.modifiers[0] == (Rml::Input::KM_CTRL | Rml::Input::KM_SHIFT));
	CHECK(up_listener.modifiers[0] == (Rml::Input::KM_CTRL | Rml::Input::KM_SHIFT));

	// On a German layout the key labelled Z is physically where Y is on US keyboards.
	Ref<InputEventKey> layout_key = make_key(Key::Z, true);
	layout_key->set_physical_keycode(Key::Y);
	rml.send(layout_key);
	REQUIRE(down_listener.keys.size() == 2);
	CHECK_MESSAGE(down_listener.keys[1] == Rml::Input::KI_Z, "The layout's keycode should be used, not the physical one.");
}

TEST_CASE("[RmlUi] Modifier flags come from the event") {
	Ref<InputEventKey> key = make_key(Key::A, true);
	CHECK(RmlGodot::get_key_modifiers(key) == 0);

	key->set_alt_pressed(true);
	key->set_meta_pressed(true);
	CHECK(RmlGodot::get_key_modifiers(key) == (Rml::Input::KM_ALT | Rml::Input::KM_META));

	CHECK(RmlGodot::get_key_modifiers(Ref<InputEventWithModifiers>()) == 0);
}

TEST_CASE("[RmlUi] Key mapping covers punctuation, sides and numpad") {
	using namespace Rml::Input;

	CHECK(RmlGodot::convert_key(Key::SEMICOLON) == KI_OEM_1);
	CHECK(RmlGodot::convert_key(Key::EQUAL) == KI_OEM_PLUS);
	CHECK(RmlGodot::convert_key(Key::COMMA) == KI_OEM_COMMA);
	CHECK(RmlGodot::convert_key(Key::MINUS) == KI_OEM_MINUS);
	CHECK(RmlGodot::convert_key(Key::PERIOD) == KI_OEM_PERIOD);
	CHECK(RmlGodot::convert_key(Key::SLASH) == KI_OEM_2);
	CHECK(RmlGodot::convert_key(Key::QUOTELEFT) == KI_OEM_3);
	CHECK(RmlGodot::convert_key(Key::BRACKETLEFT) == KI_OEM_4);
	CHECK(RmlGodot::convert_key(Key::BACKSLASH) == KI_OEM_5);
	CHECK(RmlGodot::convert_key(Key::BRACKETRIGHT) == KI_OEM_6);
	CHECK(RmlGodot::convert_key(Key::APOSTROPHE) == KI_OEM_7);
	CHECK(RmlGodot::convert_key(Key::LESS) == KI_OEM_102);

	CHECK(RmlGodot::convert_key(Key::CTRL, KeyLocation::LEFT) == KI_LCONTROL);
	CHECK(RmlGodot::convert_key(Key::CTRL, KeyLocation::RIGHT) == KI_RCONTROL);
	CHECK(RmlGodot::convert_key(Key::SHIFT, KeyLocation::RIGHT) == KI_RSHIFT);
	CHECK(RmlGodot::convert_key(Key::ALT, KeyLocation::LEFT) == KI_LMENU);
	CHECK(RmlGodot::convert_key(Key::ALT, KeyLocation::RIGHT) == KI_RMENU);
	CHECK(RmlGodot::convert_key(Key::META, KeyLocation::LEFT) == KI_LMETA);
	CHECK(RmlGodot::convert_key(Key::META, KeyLocation::RIGHT) == KI_RMETA);

	CHECK(RmlGodot::convert_key(Key::KP_ADD) == KI_ADD);
	CHECK(RmlGodot::convert_key(Key::KP_SUBTRACT) == KI_SUBTRACT);
	CHECK(RmlGodot::convert_key(Key::KP_MULTIPLY) == KI_MULTIPLY);
	CHECK(RmlGodot::convert_key(Key::KP_DIVIDE) == KI_DIVIDE);
	CHECK(RmlGodot::convert_key(Key::KP_PERIOD) == KI_DECIMAL);
	CHECK(RmlGodot::convert_key(Key::KP_ENTER) == KI_NUMPADENTER);
	CHECK(RmlGodot::convert_key(Key::KP_7) == KI_NUMPAD7);

	CHECK(RmlGodot::convert_key(Key::F13) == KI_F13);
	CHECK(RmlGodot::convert_key(Key::CAPSLOCK) == KI_CAPITAL);
	CHECK(RmlGodot::convert_key(Key::NONE) == KI_UNKNOWN);
}

TEST_CASE("[RmlUi] Typing into a text field") {
	RmlTestContext rml;
	REQUIRE(rml.document != nullptr);
	Rml::ElementFormControlInput *field = rmlui_dynamic_cast<Rml::ElementFormControlInput *>(rml.get("field"));
	REQUIRE(field != nullptr);

	rml.click(FIELD_POS);
	REQUIRE_MESSAGE(rml.context->GetFocusElement() == field, "Clicking the field should focus it.");

	rml.send(make_key(Key::H, true, 'h'));
	rml.send(make_key(Key::H, false));
	Ref<InputEventKey> shifted = make_key(Key::I, true, 'I');
	shifted->set_shift_pressed(true);
	rml.send(shifted);
	CHECK(field->GetValue() == "hI");

	Ref<InputEventKey> shortcut = make_key(Key::A, true, 'a');
	shortcut->set_ctrl_pressed(true);
	rml.send(shortcut);
	CHECK_MESSAGE(field->GetValue() == "hI", "Ctrl shortcuts must not insert text.");

}

TEST_CASE("[RmlUi] Leaving the window clears hover") {
	RmlTestContext rml;
	REQUIRE(rml.document != nullptr);
	Rml::Element *box = rml.get("box");
	REQUIRE(box != nullptr);

	rml.move_to(BOX_POS);
	CHECK(box->IsPseudoClassSet("hover"));

	RmlGodot::process_mouse_leave(rml.context);
	rml.context->Update();
	CHECK_FALSE(box->IsPseudoClassSet("hover"));
}

} // namespace TestRmlUiInput
