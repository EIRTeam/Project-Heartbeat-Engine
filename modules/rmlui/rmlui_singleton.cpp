#include "rmlui_singleton.h"
#include "core/object/class_db.h"
#include "core/object/callable_mp.h"
#include "RmlUi/Core/Core.h"
#include "RmlUi/Debugger/Debugger.h"
#include "core/variant/variant.h"
#include "rmlui/backend/godot_platform.h"
#include "rmlui/backend/godot_render_interface.h"
#include "rmlui/thirdparty/RmlUi/Include/RmlUi/Core/Context.h"
#include "rmlui/thirdparty/RmlUi/Include/RmlUi/Core/Core.h"
#include "rmlui/thirdparty/RmlUi/Include/RmlUi/Core/StyleTypes.h"
#include "rmlui/thirdparty/RmlUi/Source/Core/FontEngineDefault/FontEngineInterfaceDefault.h"
#include "scene/main/scene_tree.h"
#include "scene/main/viewport.h"
#include "scene/main/window.h"
#include "scene/resources/world_2d.h"
#include "servers/display/display_server.h"
#include "servers/rendering/rendering_server.h"
#include "RmlUi/Debugger.h"
#include "backend/godot_conversion.h"

void RmlUiSingleton::_bind_methods() {
    ClassDB::bind_method(D_METHOD("init"), &RmlUiSingleton::init);
    ClassDB::bind_method(D_METHOD("begin_frame"), &RmlUiSingleton::begin_frame);
    ClassDB::bind_method(D_METHOD("end_frame"), &RmlUiSingleton::end_frame);
}
void RmlUiSingleton::init() {
    ERR_FAIL_COND_MSG(initialized, "RmlUi has already been initialized.");
    Rml::SetFileInterface(&file_interface);
    Rml::SetSystemInterface(&system_interface);
    render_interface = memnew(RenderInterface_Godot_RD);
    render_interface->initialize();
    Rml::SetRenderInterface(render_interface);
    Rml::SetFontEngineInterface(&font_interface);

    if (!Rml::Initialise()) {
        memdelete(render_interface);
        render_interface = nullptr;
        return;
    }

    Ref<FontFile> font = SceneTree::get_singleton()->get_root()->get_theme_default_font();
    font_interface.LoadFontFaceFromGodot(font, 0, true, Rml::Style::FontWeight::Auto);
    Vector2i window_size = DisplayServer::get_singleton()->window_get_size();
    context = Rml::CreateContext(Rml::String("penis"), Rml::Vector2i(window_size.x, window_size.y));
    if (context == nullptr) {
        Rml::Shutdown();
        memdelete(render_interface);
        render_interface = nullptr;
        return;
    }

    Rml::Debugger::Initialise(context);
    Rml::Debugger::SetVisible(true);
    RS *rs = RS::get_singleton();
    canvas_item = rs->canvas_item_create();
    RID canvas = SceneTree::get_singleton()->get_root()->get_world_2d()->get_canvas();
    rs->canvas_item_set_parent(canvas_item, canvas);

    RmlUiInputHandler *handler = memnew(RmlUiInputHandler);
    handler->set_name("RmlUiInputHandler");
    input_handler = handler->get_instance_id();
    // Deferred because init() is usually called while the root is busy setting up children (e.g. from _ready).
    SceneTree::get_singleton()->get_root()->call_deferred(SNAME("add_child"), handler, false, Node::INTERNAL_MODE_BACK);
    RenderingServer::get_singleton()->canvas_item_add_rendering_callback(canvas_item, callable_mp(this, &RmlUiSingleton::_draw_context_commands));
    initialized = true;
}
void RmlUiSingleton::begin_frame() {
    ERR_FAIL_COND(!initialized || context == nullptr || render_interface == nullptr);
    const Vector2i window_size = DisplayServer::get_singleton()->window_get_size();
    context->SetDimensions(Rml::Vector2i(
        window_size.x,
        window_size.y
    ));
    context->Update();
    Projection proj = Projection::create_orthogonal(0.0, window_size.x, 0, window_size.y, -100.0f, 100.0f);
    render_interface->set_projection(proj);

    render_interface->begin_frame();
    context->Render();
}

void RmlUiSingleton::_draw_context_commands(RenderCanvasDataRD *p_data) {
    ERR_FAIL_COND(!initialized || render_interface == nullptr);
    render_interface->render();
}

bool RmlUiSingleton::_on_input(const Ref<InputEvent> &p_event) {
    ERR_FAIL_COND_V(!initialized || context == nullptr, false);
    return RmlGodot::process_event(context, p_event);
}

void RmlUiSingleton::_on_mouse_exit() {
    ERR_FAIL_COND(!initialized || context == nullptr);
    RmlGodot::process_mouse_leave(context);
}

void RmlUiInputHandler::_notification(int p_what) {
    switch (p_what) {
        case NOTIFICATION_READY: {
            set_process_input(true);
        } break;
        case NOTIFICATION_WM_MOUSE_EXIT: {
            RmlUiSingleton *rml = RmlUiSingleton::get_singleton();
            if (rml != nullptr) {
                rml->_on_mouse_exit();
            }
        } break;
    }
}

void RmlUiInputHandler::input(const Ref<InputEvent> &p_event) {
    RmlUiSingleton *rml = RmlUiSingleton::get_singleton();
    if (rml == nullptr) {
        return;
    }

    Viewport *viewport = get_viewport();
    Ref<InputEvent> event = p_event;

    // The viewport converts mouse events to canvas coordinates, but the RmlUi context is sized
    // to the window, so convert them back.
    if (Ref<InputEventMouse> mouse_event = p_event; mouse_event.is_valid()) {
        Ref<InputEventMouse> window_event = mouse_event->xformed_by(viewport->get_final_transform());
        window_event->set_global_position(window_event->get_position());
        event = window_event;
    }

    if (rml->_on_input(event)) {
        viewport->set_input_as_handled();
    }
}

void RmlUiSingleton::end_frame() {
}

void RmlUiSingleton::_end_frame() {
    ERR_FAIL_COND(!initialized || render_interface == nullptr);
    render_interface->end_frame();
}

RmlUiSingleton *RmlUiSingleton::get_singleton()
{
    return singleton;
}

RID RmlUiSingleton::create_document_from_path(const String &p_path) {
    ERR_FAIL_COND_V(!initialized || context == nullptr, RID());
    RmlDocument doc;
    doc.document = context->LoadDocument(from_godot(p_path));
    ERR_FAIL_NULL_V_MSG(doc.document, RID(), vformat("Failed to load RmlUi document: %s", p_path));
    RID rid = document_owner.allocate_rid();
    document_owner.initialize_rid(rid, doc);
    doc.document->Show();
    return rid;
}

void RmlUiSingleton::attach_document_to_control(const RID &p_document, Control *p_control) {
	ERR_FAIL_NULL(p_control);
    RmlDocument *document = document_owner.get_or_null(p_document);
	ERR_FAIL_NULL(document);

    document->control = (p_control->get_instance_id());
}

void RmlUiSingleton::free_document(const RID &p_document)
{
	ERR_FAIL_COND(!initialized || context == nullptr);
    RmlDocument *document = document_owner.get_or_null(p_document);
	ERR_FAIL_NULL(document);
    context->UnloadDocument(document->document);
    document_owner.free(p_document);
}

RmlUiSingleton::RmlUiSingleton() {
    singleton = this;
}

RmlUiSingleton::~RmlUiSingleton() {
    if (!initialized) {
        if (singleton == this) {
            singleton = nullptr;
        }
        return;
    }
    if (canvas_item.is_valid()) {
        RS::get_singleton()->free_rid(canvas_item);
    }

    if (Node *handler = ObjectDB::get_instance<Node>(input_handler)) {
        if (handler->get_parent() != nullptr) {
            handler->get_parent()->remove_child(handler);
        }
        memdelete(handler);
    }

    initialized = false;
    if (context != nullptr) {
        context = nullptr;
    }
    Rml::Shutdown();

    if (render_interface != nullptr) {
        memdelete(render_interface);
        render_interface = nullptr;
    }
    if (singleton == this) {
        singleton = nullptr;
    }
}
