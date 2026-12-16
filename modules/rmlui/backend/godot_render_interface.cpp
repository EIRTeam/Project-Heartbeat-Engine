#include "RmlUi/Core/Dictionary.h"
#include "core/error/error_macros.h"
#include "core/io/image.h"
#include "core/math/math_funcs.h"
#include "core/os/memory.h"
#include "core/string/print_string.h"
#include "engine/core/io/resource_loader.h"
#include "godot_conversion.h"
#include "godot_render_interface.h"
#include "rmlui/backend/godot_rmlui_layers.h"
#include "rmlui/backend/godot_rmlui_shaders.h"
#include "RmlUi/Core/Math.h"
#include "RmlUi/Core/Mesh.h"
#include "RmlUi/Core/MeshUtilities.h"
#include "RmlUi/Core/RenderInterface.h"
#include "RmlUi/Core/Types.h"
#include "RmlUi/Core/Vertex.h"
#include "scene/main/scene_tree.h"
#include "scene/main/window.h"
#include "scene/resources/image_texture.h"
#include "scene/resources/texture_rd.h"
#include "servers/display/display_server.h"
#include "servers/rendering/renderer_rd/storage_rd/material_storage.h"
#include "servers/rendering/renderer_rd/storage_rd/texture_storage.h"
#include "servers/rendering/renderer_rd/uniform_set_cache_rd.h"
#include "servers/rendering/rendering_device_commons.h"
#include "servers/rendering/rendering_device.h"
#include "servers/rendering/rendering_server.h"
#include "servers/rendering/rendering_server_enums.h"

Rml::CompiledGeometryHandle RenderInterface_Godot_RD::CompileGeometry(Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices) {
    const uint32_t vertex_size = (vertices.size() * sizeof(Rml::Vertex));
    const uint32_t index_size = (indices.size() * sizeof(int));

    // Convert indices to uint32_t
    Vector<uint8_t> indices_converted;
    indices_converted.resize(index_size);
    uint32_t *indices_converted_ptrw = (uint32_t*)indices_converted.ptrw();
    for (size_t i = 0; i < indices.size(); i++) {
        indices_converted_ptrw[i] = indices[i];
    }

    RD *rd = RD::get_singleton();

    GeometryView *view = memnew(GeometryView);
    view->index_buffer = rd->index_buffer_create(indices.size(), RenderingDeviceCommons::INDEX_BUFFER_FORMAT_UINT32, indices_converted);
    
    Span<uint8_t> vtx_buffer_span = Span<uint8_t>((uint8_t*)vertices.data(), vertex_size);
    view->vertex_buffer = rd->vertex_buffer_create(vertex_size, vtx_buffer_span);

    view->vertex_array = rd->vertex_array_create(vertices.size(), vertex_format, Vector<RID>({view->vertex_buffer}));
    view->index_array = rd->index_array_create(view->index_buffer, 0, indices.size());

    return reinterpret_cast<Rml::CompiledGeometryHandle>(view);
}

void RenderInterface_Godot_RD::RenderGeometry(Rml::CompiledGeometryHandle p_geometry, Rml::Vector2f p_translation, Rml::TextureHandle p_texture) {
    render_commands.push_back({
        RenderGeometryCommand {
            .geometry = p_geometry,
            .texture = p_texture,
            .translation = p_translation
        }
    });
}

void RenderInterface_Godot_RD::ReleaseGeometry(Rml::CompiledGeometryHandle p_geometry) {
    GeometryView* view = reinterpret_cast<GeometryView*>(p_geometry);
    if (view != nullptr) {
        geometry_deletion_queue.push_back(view);
    }
}

void RenderInterface_Godot_RD::SetTransform(const Rml::Matrix4f* p_transform) {
    if (p_transform == nullptr) {
        // Set back to identity
        render_commands.push_back(SetTransformIndexCommand {
            .transform_idx = -1
        });
        return;
    }

    ElementTransform transform;
    for (int column = 0; column < 4; column++) {
        const Rml::Vector4f column_data = p_transform->GetColumn(column);
        transform.matrix[column * 4 + 0] = column_data.x;
        transform.matrix[column * 4 + 1] = column_data.y;
        transform.matrix[column * 4 + 2] = column_data.z;
        transform.matrix[column * 4 + 3] = column_data.w;
    }

    element_transforms.push_back(transform);

    render_commands.push_back(SetTransformIndexCommand {
        .transform_idx = (int)element_transforms.size() - 1
    });
}

RD::FramebufferFormatID RenderInterface_Godot_RD::get_framebuffer_format() const {
	return layers.get_framebuffer_format();
}

void RenderInterface_Godot_RD::render_fullscreen_texture_quad(RID p_texture, Vector2 p_uv_scale, bool p_blend) {
	if (p_uv_scale.is_zero_approx()) {
        return;
    }
    DEV_ASSERT(is_in_draw_pass());
    RD *rd = RD::get_singleton();

    GodotRmlUiShaders::RenderShaderVariant variant = p_blend ? GodotRmlUiShaders::SHADER_VARIANT_NORMAL : GodotRmlUiShaders::SHADER_VARIANT_NORMAL_NO_BLEND;
    // This is also used to present to Godot's framebuffer, which has a different format than our layers.
    const RD::FramebufferFormatID fb_format = rd->framebuffer_get_format(render_state.current_framebuffer);

    rd->draw_list_bind_render_pipeline(render_state.draw_list, shaders.get_render_pipeline(GodotRmlUiShaders::RENDER_SHADER_PASSTHROUGH, variant, fb_format, vertex_format));
    rd->draw_list_bind_uniform_set(render_state.draw_list, make_texture_uniform_set(p_texture, shaders.get_render_shader(GodotRmlUiShaders::RENDER_SHADER_PASSTHROUGH), 0), 0);

    GodotRmlUiShaders::PassthroughPushConstant push_constant = {
        .uv_scale = { (float)p_uv_scale.x, (float)p_uv_scale.y },
        .pad = { 0.0f, 0.0f }
    };
    rd->draw_list_set_push_constant(render_state.draw_list, &push_constant, sizeof(push_constant));

    GeometryView *view = reinterpret_cast<GeometryView*>(fullscreen_quad_geometry);
    rd->draw_list_bind_index_array(render_state.draw_list, view->index_array);
    rd->draw_list_bind_vertex_array(render_state.draw_list, view->vertex_array);
    rd->draw_list_draw(render_state.draw_list, true);

    // The passthrough pipeline doesn't use the geometry shaders' bindings, so they need rebinding afterwards.
    currently_bound_shader.reset();
    currently_bound_pipeline = 0;
    push_constant_dirty = true;
}

RID RenderInterface_Godot_RD::get_final_framebuffer() const {
    RID viewport = SceneTree::get_singleton()->get_root()->get_viewport_rid();
    RID render_target = RS::get_singleton()->viewport_get_render_target(viewport);
    RID framebuffer = RendererRD::TextureStorage::get_singleton()->render_target_get_rd_framebuffer(render_target);
    return framebuffer;
}

RID RenderInterface_Godot_RD::get_framebuffer() const {
    return layers.get_layer_framebuffer(layers.get_current_layer());
}

RD::FramebufferFormatID RenderInterface_Godot_RD::get_final_framebuffer_format() const {
	return RD::get_singleton()->framebuffer_get_format(get_final_framebuffer());
}

void RenderInterface_Godot_RD::render() {
    RD *rd = RD::get_singleton();

    flush_element_transforms_buffer();
    layers.render_start();
    layers.push_layer();

    Vector2i fb_size = rd->framebuffer_get_size(get_final_framebuffer());
    if (current_fb_size != fb_size) {
        current_fb_size = fb_size;

        if (fullscreen_quad_geometry != 0) {
            ReleaseGeometry(fullscreen_quad_geometry);
            fullscreen_quad_geometry = 0;
        }

        Rml::Mesh mesh;
        Rml::MeshUtilities::GenerateQuad(mesh, Rml::Vector2f(-1), Rml::Vector2f(2), Rml::ColourbPremultiplied(255, 255, 255));
        fullscreen_quad_geometry = CompileGeometry(mesh.vertices, mesh.indices);
    }

    // The stencil buffer is shared by all layers and keeps its contents between frames.
    begin_draw_pass(get_framebuffer(), 0u);
    end_draw_pass();

    for (RenderCommand &command : render_commands) {
        std::visit([this](const auto &p_command) {
            execute_command(p_command);
        }, command);
    }
    end_draw_pass();
    present();
    layers.pop_layer();
}

void RenderInterface_Godot_RD::initialize() {
    context_data_buffer = RD::get_singleton()->storage_buffer_create(sizeof(ContextUniform));
    element_transform_buffer = RD::get_singleton()->storage_buffer_create(sizeof(ElementTransform) * INITIAL_ELEMENT_TRANSFORM_CAPACITY);
    element_transform_buffer_capacity = INITIAL_ELEMENT_TRANSFORM_CAPACITY;
    vertex_format = get_vertex_format();

    layers.init();
}

void RenderInterface_Godot_RD::begin_frame() {
    flush_resource_deletion_queue();
    element_transforms.clear();
    push_constant_data.transform_index = -1;
    currently_bound_shader.reset();
    render_commands.clear();

    layers.frame_start(get_final_framebuffer());

    if (!shaders_initialized) {
        shaders.initialize(get_framebuffer_format(), vertex_format);
        shaders_initialized = true;
    }

    render_state.clip_mask_state.stencil_test_value = 0;
}

void RenderInterface_Godot_RD::end_frame() {}

Rml::LayerHandle RenderInterface_Godot_RD::PushLayer() {
	render_commands.push_back(PushLayerCommand());
    return reinterpret_cast<Rml::LayerHandle>(layers.prepush_layer());
}

void RenderInterface_Godot_RD::PopLayer() {
	render_commands.push_back(PopLayerCommand());
    layers.prepop_layer();
}

RD::VertexFormatID RenderInterface_Godot_RD::get_vertex_format() const {
    RD::VertexAttribute attrib_pos = {
        .binding = 0,
        .location = 0,
        .offset = offsetof(Rml::Vertex, position),
        .format = RD::DATA_FORMAT_R32G32_SFLOAT,
        .stride = sizeof(Rml::Vertex)
    };

    RD::VertexAttribute attrib_color = {
        .binding = 0,
        .location = 1,
        .offset = offsetof(Rml::Vertex, colour),
        .format = RD::DATA_FORMAT_R8G8B8A8_UNORM,
        .stride = sizeof(Rml::Vertex)
    };

    RD::VertexAttribute attrib_tex_coord = {
        .binding = 0,
        .location = 2,
        .offset = offsetof(Rml::Vertex, tex_coord),
        .format = RD::DATA_FORMAT_R32G32_SFLOAT,
        .stride = sizeof(Rml::Vertex)
    };

    Vector<RD::VertexAttribute> attribs;
    attribs.push_back(attrib_pos);
    attribs.push_back(attrib_color);
    attribs.push_back(attrib_tex_coord);

    RD::VertexFormatID vtx_format = RD::get_singleton()->vertex_format_create(attribs);
    return vtx_format;
}

Rml::TextureHandle RenderInterface_Godot_RD::LoadTexture(Rml::Vector2i& r_texture_dimensions, const Rml::String& p_source) {
	Ref<Texture2D> texture = ResourceLoader::load(to_godot(p_source));

    if (!texture.is_valid()) {
        r_texture_dimensions = Rml::Vector2i();
        return reinterpret_cast<Rml::TextureHandle>(nullptr);
    }

    Texture *tex = memnew(Texture);
    tex->texture_ref = texture;
    tex->premultiply = true;

    RD::get_singleton()->set_resource_name(RS::get_singleton()->texture_get_rd_texture(texture->get_rid()), p_source.c_str());

    const Vector2i size = texture->get_size();

    r_texture_dimensions = Rml::Vector2i(
        size.x,
        size.y
    );

    return reinterpret_cast<Rml::TextureHandle>(tex);
}

Rml::TextureHandle RenderInterface_Godot_RD::GenerateTexture(Rml::Span<const Rml::byte> p_source, Rml::Vector2i p_source_dimensions) {
	
    Vector<uint8_t> stupid_godot;
    stupid_godot.resize(p_source.size());

    uint8_t *stupid_write = stupid_godot.ptrw();

    std::memcpy(stupid_write, p_source.data(), p_source.size());

    Ref<Image> img = Image::create_from_data(p_source_dimensions.x, p_source_dimensions.y, false, Image::FORMAT_RGBA8, stupid_godot);

    Ref<ImageTexture> tex = ImageTexture::create_from_image(img);

    Texture *view = memnew(Texture);
    view->texture_ref = tex;

    return reinterpret_cast<Rml::TextureHandle>(view);
}

void RenderInterface_Godot_RD::ReleaseTexture(Rml::TextureHandle p_texture) {
	Texture *tex = reinterpret_cast<Texture*>(p_texture);

    if (tex == nullptr) {
        return;
    }

    texture_deletion_queue.push_back(tex);
}

void RenderInterface_Godot_RD::EnableScissorRegion(bool p_enable) {
    render_commands.push_back(ScissorEnableCommand {
        .enabled = p_enable
    });
}

void RenderInterface_Godot_RD::SetScissorRegion(Rml::Rectanglei region) {
    Rml::Vector2 top_left = region.TopLeft();
    Rml::Vector2 size = region.Size();
    render_commands.push_back(ScissorSetRegionCommand {
        .region = Rect2(top_left.x, top_left.y, size.x, size.y)
    });
}

Rml::TextureHandle RenderInterface_Godot_RD::SaveLayerAsTexture() {
	Rml::TextureHandle out_texture = reinterpret_cast<Rml::TextureHandle>(memnew(Texture));
    render_commands.push_back(SaveLayerAsTextureCommand {
        .out_texture = out_texture
    });
    return out_texture;
}

void RenderInterface_Godot_RD::RenderToClipMask(Rml::ClipMaskOperation operation, Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation) {
	render_commands.push_back(RenderToClipMaskCommand {
        .operation = operation,
        .geometry_handle = geometry,
        .translation = Vector2(translation.x, translation.y)
    });
}

void RenderInterface_Godot_RD::flush_element_transforms_buffer() {
    if (element_transforms.is_empty()) {
        return;
    }

    RD *rd = RD::get_singleton();
    if (element_transforms.size() > element_transform_buffer_capacity) {
        uint32_t new_capacity = MAX(element_transform_buffer_capacity, INITIAL_ELEMENT_TRANSFORM_CAPACITY);
        while (new_capacity < element_transforms.size()) {
            new_capacity *= 2;
        }

        // Uniform sets are cached by RID, so the next bind picks up the new buffer.
        rd->free_rid(element_transform_buffer);
        element_transform_buffer = rd->storage_buffer_create(sizeof(ElementTransform) * new_capacity);
        element_transform_buffer_capacity = new_capacity;
    }

    rd->buffer_update(element_transform_buffer, 0, element_transforms.size() * sizeof(ElementTransform), element_transforms.ptr());
}

void RenderInterface_Godot_RD::execute_command(const RenderGeometryCommand &p_command) {
    _ensure_in_draw_pass(get_framebuffer());
    RD *rd = RD::get_singleton();
    Texture *texture = reinterpret_cast<Texture*>(p_command.texture);

    UniformSetCacheRD *uniform_cache = UniformSetCacheRD::get_singleton();

    BoundShader new_shader;
    GodotRmlUiShaders::RmluiPipelineID new_pipeline_id;
    GodotRmlUiShaders::RenderShaderVariant new_variant = render_state.clip_mask_state.enabled ? GodotRmlUiShaders::SHADER_VARIANT_STENCIL_COMPARE : GodotRmlUiShaders::SHADER_VARIANT_NORMAL;

    if (texture != nullptr) {
        new_shader = BoundShader::TEXTURE;
        new_pipeline_id = shaders.get_pipeline_id(GodotRmlUiShaders::RENDER_SHADER_TEXTURE, new_variant, get_framebuffer_format(), get_vertex_format());
    } else {
        new_shader = BoundShader::COLOR;
        new_pipeline_id = shaders.get_pipeline_id(GodotRmlUiShaders::RENDER_SHADER_COLOR, new_variant, get_framebuffer_format(), get_vertex_format());
    }

    if (!currently_bound_shader.has_value() || *currently_bound_shader != new_shader || new_pipeline_id != currently_bound_pipeline) {
        RID shader;
        currently_bound_shader = new_shader;
        currently_bound_pipeline = new_pipeline_id;
        switch(*currently_bound_shader) {
			case BoundShader::COLOR: {
                rd->draw_list_bind_render_pipeline(render_state.draw_list, shaders.get_render_pipeline(
                    GodotRmlUiShaders::RENDER_SHADER_COLOR, new_variant, get_framebuffer_format(), get_vertex_format()));
                shader = shaders.get_render_shader(GodotRmlUiShaders::RENDER_SHADER_COLOR);
            } break;
			case BoundShader::TEXTURE: {
                rd->draw_list_bind_render_pipeline(render_state.draw_list, shaders.get_render_pipeline(
                    GodotRmlUiShaders::RENDER_SHADER_TEXTURE, new_variant, get_framebuffer_format(), get_vertex_format()));
                shader = shaders.get_render_shader(GodotRmlUiShaders::RENDER_SHADER_TEXTURE);
            } break;
		}

        rebind_shared_uniforms(shader);
        push_constant_dirty = true;
        if (render_state.clip_mask_state.enabled) {
            rd->draw_list_set_stencil_reference(render_state.draw_list, render_state.clip_mask_state.stencil_test_value);
        }
	}

    if (*currently_bound_shader == BoundShader::TEXTURE) {
        RID sampler = RendererRD::MaterialStorage::get_singleton()->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
        RID texture_rid = RS::get_singleton()->texture_get_rd_texture(texture->texture_ref->get_rid());
        RD::Uniform texture_uniform = RD::Uniform(RenderingDeviceCommons::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ sampler, texture_rid}));
        RID uniform_set = uniform_cache->get_cache(shaders.get_render_shader(GodotRmlUiShaders::RENDER_SHADER_TEXTURE), TEXTURE_SHADER_UNIFORM_SET_IDX, texture_uniform); 
        rd->draw_list_bind_uniform_set(render_state.draw_list, uniform_set, TEXTURE_SHADER_UNIFORM_SET_IDX);
    }

    const uint32_t flags = (texture != nullptr && texture->premultiply) ? PUSH_CONSTANT_FLAG_PREMULTIPLY_TEXTURE : 0;
    if (push_constant_data.flags != flags) {
        push_constant_data.flags = flags;
        push_constant_dirty = true;
    }

    render_geometry(p_command.geometry, Vector2(p_command.translation.x, p_command.translation.y));
}

void RenderInterface_Godot_RD::execute_command(const SetTransformIndexCommand &p_command) {
	push_constant_data.transform_index = p_command.transform_idx;
    push_constant_dirty = true;
}

void RenderInterface_Godot_RD::execute_command(const ScissorEnableCommand &p_command) {
	render_state.scissor_state.enabled = p_command.enabled;

    if (!is_in_draw_pass()) {
        return;
    }

    if (!p_command.enabled) {
        RD::get_singleton()->draw_list_disable_scissor(render_state.draw_list);
    } else if (render_state.scissor_state.region.has_value()) {
        RD::get_singleton()->draw_list_enable_scissor(render_state.draw_list, *render_state.scissor_state.region);
    }
}

void RenderInterface_Godot_RD::execute_command(const ScissorSetRegionCommand &p_command) {
	render_state.scissor_state.region = p_command.region;
    if (is_in_draw_pass() && render_state.scissor_state.enabled) {
        RD::get_singleton()->draw_list_enable_scissor(render_state.draw_list, p_command.region);
    }
}

void RenderInterface_Godot_RD::execute_command(const PushLayerCommand &p_command) {
    end_draw_pass();
    layers.push_layer();
}

void RenderInterface_Godot_RD::execute_command(const PopLayerCommand &p_command) {
	layers.pop_layer();
    end_draw_pass();
}

void RenderInterface_Godot_RD::execute_command(const SaveLayerAsTextureCommand &p_command) {
	end_draw_pass();
    int layer = layers.get_current_layer();
    DEV_ASSERT(layer != -1);
    RID to_save = layers.get_layer_color_texture(layer);
    RID blit_source = to_save;

    RD *rd = RD::get_singleton();
    if (rd->texture_get_format(to_save).samples != RenderingDeviceCommons::TEXTURE_SAMPLES_1) {
        RID resolve_buffer = layers.get_resolve_buffer();
        Error result = rd->texture_resolve_multisample(to_save, resolve_buffer);
        DEV_ASSERT(result == OK);
        blit_source = resolve_buffer;
    }

    const Rect2i base_fb_size = Rect2i(Vector2i(), rd->framebuffer_get_size(get_framebuffer()));
    Rect2i scissor_region = render_state.scissor_state.enabled ? render_state.scissor_state.region.value_or(base_fb_size) : base_fb_size;
    RD::TextureView texture_view = {};
    const RD::DataFormat color_data_format = RenderingDeviceCommons::DATA_FORMAT_R8G8B8A8_UNORM;
    
    RD::TextureFormat resolve_format = {
        .format = color_data_format,
        .width = static_cast<uint32_t>(scissor_region.size.x),
        .height = static_cast<uint32_t>(scissor_region.size.y),
        .usage_bits = RD::TEXTURE_USAGE_CAN_COPY_TO_BIT | RD::TEXTURE_USAGE_CAN_COPY_FROM_BIT | RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT
    };
    
    RID out_texture = rd->texture_create(resolve_format, texture_view);
    execute_blit(blit_source, out_texture, scissor_region.position, scissor_region.size, Vector2i(), true);
    rd->draw_command_end_label();
    Ref<Texture2DRD> tex;
    tex.instantiate();
    tex->set_texture_rd_rid(out_texture);
    reinterpret_cast<Texture*>(p_command.out_texture)->texture_ref = tex;
    rd->set_resource_name(out_texture, "SaveLayer");
}

void RenderInterface_Godot_RD::execute_command(const RenderToClipMaskCommand &p_command) {
    RD *rd = RD::get_singleton();

    // Same scheme as RmlUi's GL3 reference backend.
    GodotRmlUiShaders::RenderShaderVariant render_shader_variant = GodotRmlUiShaders::SHADER_VARIANT_STENCIL_REPLACE;
    uint32_t stencil_write_value = 1;

    switch (p_command.operation) {
		case Rml::ClipMaskOperation::Set: {
            clear_stencil(0);
            render_state.clip_mask_state.stencil_test_value = 1;
        } break;
		case Rml::ClipMaskOperation::SetInverse: {
            clear_stencil(1);
            stencil_write_value = 0;
            render_state.clip_mask_state.stencil_test_value = 1;
        } break;
		case Rml::ClipMaskOperation::Intersect: {
            render_shader_variant = GodotRmlUiShaders::SHADER_VARIANT_STENCIL_INCREASE;
            render_state.clip_mask_state.stencil_test_value++;
        } break;
	}

    _ensure_in_draw_pass(get_framebuffer());

    currently_bound_pipeline = shaders.get_pipeline_id(GodotRmlUiShaders::RENDER_SHADER_COLOR, render_shader_variant, get_framebuffer_format(), vertex_format);
    currently_bound_shader = BoundShader::COLOR;

	rd->draw_list_bind_render_pipeline(render_state.draw_list, shaders.get_render_pipeline(GodotRmlUiShaders::RENDER_SHADER_COLOR, render_shader_variant, get_framebuffer_format(), vertex_format));
    push_constant_dirty = true;
    rebind_shared_uniforms(shaders.get_render_shader(GodotRmlUiShaders::RENDER_SHADER_COLOR));

    if (render_shader_variant == GodotRmlUiShaders::SHADER_VARIANT_STENCIL_REPLACE) {
        rd->draw_list_set_stencil_reference(render_state.draw_list, stencil_write_value);
    }
    render_geometry(p_command.geometry_handle, p_command.translation);
}

void RenderInterface_Godot_RD::clear_stencil(uint32_t p_value) {
    // Render passes can only clear when they begin, so restart the current one.
    const RID framebuffer = is_in_draw_pass() ? render_state.current_framebuffer : get_framebuffer();
    end_draw_pass();
    begin_draw_pass(framebuffer, p_value);
}

void RenderInterface_Godot_RD::execute_command(const SetClipMaskEnabledCommand &p_command) {
	render_state.clip_mask_state.enabled = p_command.enabled;
}

void RenderInterface_Godot_RD::execute_command(const CompositeLayersCommand &p_command) {
    RD *rd = RD::get_singleton();

    int layer_to_read_from = layers.layer_get_idx(p_command.source);
    RID fb_to_write_to = layers.get_layer_framebuffer(layers.layer_get_idx(p_command.destination));

    bool use_backbuffer_as_source = p_command.source == p_command.destination || !p_command.filters.is_empty();

    if (use_backbuffer_as_source) {
        end_draw_pass();
        rd->texture_copy(layers.get_layer_color_texture(layer_to_read_from), layers.backbuffer_get_color_texture(0), Vector3(), Vector3(), Vector3(current_fb_size.x, current_fb_size.y, 1.0), 0, 0, 0, 0);
    }

    // Apply effects
    for (const Rml::CompiledFilterHandle &_filter : p_command.filters) {
        CompiledFilter *filter = reinterpret_cast<CompiledFilter*>(_filter);
        if (filter == nullptr) {
            continue;
        }
        std::visit([this](const auto &p_command) {
            execute_filter(p_command);
        }, *filter);
    }
    
    rd->draw_command_begin_label(vformat("Composite layer %d -> %d", layer_to_read_from, layers.layer_get_idx(p_command.destination)).utf8());
    _ensure_in_draw_pass(fb_to_write_to);

    render_fullscreen_texture_quad(use_backbuffer_as_source ? layers.backbuffer_get_color_texture(0) : layers.get_layer_color_texture(layer_to_read_from), Vector2(1.0f, 1.0f), p_command.blend_mode == Rml::BlendMode::Blend);

    rd->draw_command_end_label();

}

void RenderInterface_Godot_RD::execute_filter(const BlurFilter &p_filter) {
	render_blur(
        p_filter.sigma,
        0,
        1,
        render_state.scissor_state.enabled ? *render_state.scissor_state.region : Rect2i(Vector2(), current_fb_size));
}

void RenderInterface_Godot_RD::render_geometry(const Rml::CompiledGeometryHandle p_geometry, const Vector2 &p_translation) {
    RD *rd = RD::get_singleton();
    push_constant_dirty = push_constant_dirty || (p_translation != push_constant_data.translation);

    if (push_constant_dirty) {
        push_constant_data.translation = p_translation;
        rd->draw_list_set_push_constant(render_state.draw_list, &push_constant_data, sizeof(push_constant_data));
        push_constant_dirty = false;
    }
    GeometryView *geometry = reinterpret_cast<GeometryView*>(p_geometry);
    rd->draw_list_bind_vertex_array(render_state.draw_list, geometry->vertex_array);
    rd->draw_list_bind_index_array(render_state.draw_list, geometry->index_array);
    rd->draw_list_draw(render_state.draw_list, true);
}

bool RenderInterface_Godot_RD::is_in_draw_pass() {
	return render_state.draw_list != 0;
}

void RenderInterface_Godot_RD::execute_blit(RID p_from, RID p_to, const Vector2i &p_source, const Vector2i &p_size, const Vector2i &p_dest, bool p_flip_y) {
    RD *rd = RD::get_singleton();
    RD::ComputeListID compute_list = rd->compute_list_begin();
    rd->compute_list_bind_compute_pipeline(compute_list, shaders.get_compute_pipeline(GodotRmlUiShaders::COMPUTE_SHADER_BLIT));
    
    RD::Uniform u_src(
        RenderingDeviceCommons::UNIFORM_TYPE_IMAGE,
        0,
        p_from
    );
    RD::Uniform u_dest(
        RenderingDeviceCommons::UNIFORM_TYPE_IMAGE,
        1,
        p_to
    );

    RID uniform_set = UniformSetCacheRD::get_singleton()->get_cache(shaders.get_compute_shader(GodotRmlUiShaders::COMPUTE_SHADER_BLIT), 0, u_src, u_dest);

    struct BlitPushConstant {
        int32_t src[2];
        int32_t dst[2];
        int32_t copy_size[2];
        uint32_t flip_vertical;
    } push_c;

    push_c = {
        .src = { p_source.x, p_source.y },
        .dst = { p_dest.x, p_dest.y },
        .copy_size = { p_size.x, p_size.y },
        .flip_vertical = p_flip_y ? 1u : 0u
    };


    rd->compute_list_bind_uniform_set(compute_list, uniform_set, 0);
    rd->compute_list_set_push_constant(compute_list, &push_c, sizeof(BlitPushConstant));

    rd->compute_list_dispatch(compute_list, Math::division_round_up(p_size.x, 8), Math::division_round_up(p_size.y, 8), 1);
    rd->compute_list_end();
}

void RenderInterface_Godot_RD::execute_blit_texture(RID p_from, RID p_to, const Rect2i &p_source, const Rect2i &p_dest, bool p_flip_y)
{
    RD *rd = RD::get_singleton();
    rd->draw_command_begin_label("Texture blit", Color(1.0, 1.0, 0.0));
    RD::ComputeListID compute_list = rd->compute_list_begin();
    rd->compute_list_bind_compute_pipeline(compute_list, shaders.get_compute_pipeline(GodotRmlUiShaders::COMPUTE_SHADER_BLIT_TEXTURE));
    
    RID sampler =  RendererRD::MaterialStorage::get_singleton()->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_ENABLED);
    RD::Uniform u_src(
        RenderingDeviceCommons::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE,
        0,
        { sampler, p_from }
    );
    RD::Uniform u_dest(
        RenderingDeviceCommons::UNIFORM_TYPE_IMAGE,
        1,
        p_to
    );

    RID uniform_set = UniformSetCacheRD::get_singleton()->get_cache(shaders.get_compute_shader(GodotRmlUiShaders::COMPUTE_SHADER_BLIT_TEXTURE), 0, u_src, u_dest);
    #pragma pack(push,1)
    struct BlitPushConstant {
        int32_t src[2];
        int32_t src_size[2];
        int32_t dst[2];
        int32_t dst_size[2];
        uint32_t flip_vertical;
    } push_c;
    #pragma pack(pop)

    push_c = {
        .src = {p_source.position.coord[0], p_source.position.coord[1]},
        .src_size = { p_source.size[0], p_source.size[1] },
        .dst = { p_dest.position[0], p_dest.position[1] },
        .dst_size = { p_dest.size[0], p_dest.size[1] },
        .flip_vertical = p_flip_y ? 1u : 0u
    };


    rd->compute_list_bind_uniform_set(compute_list, uniform_set, 0);
    rd->compute_list_set_push_constant(compute_list, &push_c, sizeof(BlitPushConstant));

    rd->compute_list_dispatch(compute_list, Math::division_round_up(p_dest.size.x, 8), Math::division_round_up(p_dest.size.y, 8), 1);
    rd->compute_list_end();
    rd->draw_command_end_label();
}

void RenderInterface_Godot_RD::end_draw_pass() {
	RD *rd = RD::get_singleton();
	if (render_state.draw_list != 0) {
        render_state.draw_list = 0;
        rd->draw_list_end();
    }
    currently_bound_shader.reset();
    currently_bound_pipeline = 0;
}

RID RenderInterface_Godot_RD::make_texture_uniform_set(RID p_texture, RID p_shader, int p_set_idx) const {
	UniformSetCacheRD *cache = UniformSetCacheRD::get_singleton();

    RD::Uniform texture_uniform;
    texture_uniform.uniform_type = RenderingDeviceCommons::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE;
    texture_uniform.append_id(RendererRD::MaterialStorage::get_singleton()->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_ENABLED));
    texture_uniform.append_id(p_texture);
    texture_uniform.binding = 0;

    return cache->get_cache(p_shader, p_set_idx, texture_uniform);
}

void RenderInterface_Godot_RD::begin_draw_pass(RID p_frame_buffer, std::optional<uint32_t> p_clear_stencil) {
    render_state.current_framebuffer = p_frame_buffer;
    DEV_ASSERT(render_state.draw_list == 0);
    RD *rd = RD::get_singleton();
    if (p_clear_stencil.has_value()) {
        render_state.draw_list = rd->draw_list_begin(p_frame_buffer, RenderingDevice::DRAW_CLEAR_STENCIL, VectorView<Color>(), 1.0f, *p_clear_stencil);
    } else {
        render_state.draw_list = rd->draw_list_begin(p_frame_buffer, RenderingDevice::DRAW_DEFAULT_ALL);
    }
    if (render_state.scissor_state.enabled && render_state.scissor_state.region.has_value()) {
        rd->draw_list_enable_scissor(render_state.draw_list, Rect2(*render_state.scissor_state.region));
    }
}

void RenderInterface_Godot_RD::_ensure_in_draw_pass(RID p_frame_buffer) {
	if (render_state.draw_list == 0 || p_frame_buffer != render_state.current_framebuffer) {
        if (is_in_draw_pass()) {
            end_draw_pass();
        }
        begin_draw_pass(p_frame_buffer);
    }
}

void RenderInterface_Godot_RD::set_projection(const Projection &p_projection) {
    float projection[16];
	RendererRD::MaterialStorage::store_camera(p_projection, projection);
    RD::get_singleton()->buffer_update(context_data_buffer, 0, sizeof(projection), projection);
}

void RenderInterface_Godot_RD::rebind_shared_uniforms(RID p_shader) {
    RD *rd = RD::get_singleton();
    UniformSetCacheRD *uniform_cache = UniformSetCacheRD::get_singleton();
    RD::Uniform context_data_uniform = RD::Uniform(RenderingDeviceCommons::UNIFORM_TYPE_STORAGE_BUFFER, 0, context_data_buffer);
    RD::Uniform element_transform_uniform = RD::Uniform(RenderingDeviceCommons::UNIFORM_TYPE_STORAGE_BUFFER, 1, element_transform_buffer);
    rd->draw_list_bind_uniform_set(render_state.draw_list, uniform_cache->get_cache(p_shader, SHARED_UNIFORM_SET_IDX, context_data_uniform, element_transform_uniform), SHARED_UNIFORM_SET_IDX);
}

void RenderInterface_Godot_RD::EnableClipMask(bool enable) {
    render_commands.push_back(SetClipMaskEnabledCommand {
        .enabled = enable
    });
}

void RenderInterface_Godot_RD::CompositeLayers(Rml::LayerHandle p_source, Rml::LayerHandle p_destination, Rml::BlendMode blend_mode, Rml::Span<const Rml::CompiledFilterHandle> filters) {
	
    CompositeLayersCommand command = {
        .source = p_source,
        .destination = p_destination,
        .blend_mode = blend_mode
    };

    command.filters.reserve(filters.size());

    for (size_t i = 0; i < filters.size(); i++) {
        command.filters.push_back(filters[i]);
    }

    render_commands.push_back(command);    
}

Rml::CompiledFilterHandle RenderInterface_Godot_RD::CompileFilter(const Rml::String& p_name, const Rml::Dictionary& parameters) {
    if (p_name == "blur") {
        CompiledFilter *compiled_filter = memnew(CompiledFilter(BlurFilter {
            .sigma = Rml::Get(parameters, "sigma", 1.0f)
        }));
        return reinterpret_cast<Rml::CompiledFilterHandle>(compiled_filter);
    }

    // RmlUi skips filters that fail to compile, so unsupported ones render unfiltered.
    return 0;
}

void RenderInterface_Godot_RD::ReleaseFilter(Rml::CompiledFilterHandle p_filter) {
    CompiledFilter *filter = reinterpret_cast<CompiledFilter*>(p_filter);
    if (filter != nullptr) {
        memdelete(filter);
    }
}

void RenderInterface_Godot_RD::present() {
	RD *rd = RD::get_singleton();
    rd->draw_command_begin_label("Present", Color(0.0, 1.0, 0.0));
    _ensure_in_draw_pass(get_final_framebuffer());
    // Blend so the game stays visible behind transparent parts of the UI.
    render_fullscreen_texture_quad(layers.get_layer_color_texture(0), Vector2(1.0, 1.0), true);
    rd->draw_command_end_label();
    end_draw_pass();
    render_state.draw_list = 0;
}

RenderInterface_Godot_RD::RenderInterface_Godot_RD() {
	
}

RenderInterface_Godot_RD::~RenderInterface_Godot_RD() {
    RD *rd = RD::get_singleton();

    if (element_transform_buffer.is_valid()) {
        rd->free_rid(element_transform_buffer);
    }

    if (context_data_buffer.is_valid()) {
        rd->free_rid(context_data_buffer);
    }

    if (fullscreen_quad_geometry != 0) {
        ReleaseGeometry(fullscreen_quad_geometry);
    }

    flush_resource_deletion_queue();
}

void RenderInterface_Godot_RD::flush_resource_deletion_queue() {
    RD *rd = RD::get_singleton();
    for(Texture *texture : texture_deletion_queue) {
        if (Ref<Texture2DRD> rdtx = texture->texture_ref; rdtx.is_valid()) {
            rd->free_rid(rdtx->get_texture_rd_rid());
        }
        memdelete(texture);
    }

    for (GeometryView *view : geometry_deletion_queue) {
        rd->free_rid(view->index_array);
        rd->free_rid(view->vertex_array);
        rd->free_rid(view->index_buffer);
        rd->free_rid(view->vertex_buffer);
        memdelete(view);
    }

    geometry_deletion_queue.clear();
    texture_deletion_queue.clear();
}

void RenderInterface_Godot_RD::render_blur(float p_sigma, const int p_backbuffer_source_destination, const int p_backbuffer_temp, const Rect2i &p_window_dimensions) {
    RD *rd = RD::get_singleton();

	int pass_level = 0;
    _sigma_to_parameters(p_sigma, pass_level, p_sigma);

    const State::ScissorState old_scissor_state = render_state.scissor_state;

    Rect2i scissor = p_window_dimensions;

    render_state.scissor_state.enabled = true;

    const RID source_destination_color = layers.backbuffer_get_color_texture(p_backbuffer_source_destination);
    const RID source_destination_framebuffer = layers.backbuffer_get_framebuffer(p_backbuffer_source_destination);
    const RID temp_color = layers.backbuffer_get_color_texture(p_backbuffer_temp);
    const RID temp_framebuffer = layers.backbuffer_get_framebuffer(p_backbuffer_temp);

	// Scale UVs if we have even dimensions, such that texture fetches align perfectly between texels, thereby producing a 50% blend of
	// neighboring texels.
    const Vector2i source_destination_size = current_fb_size;
	const Vector2 uv_scaling = {(source_destination_size.width % 2 == 1) ? (1.f - 1.f / float(source_destination_size.width)) : 1.f,
		(source_destination_size.height % 2 == 1) ? (1.f - 1.f / float(source_destination_size.height)) : 1.f};


	for (int i = 0; i < pass_level; i++)
	{
        rd->draw_command_begin_label(vformat("Blur copy pass %d", i).utf8(), Color(0.0f, 0.0f, 1.0f));
        Rml::Rectanglei scissor_tmp = Rml::Rectanglei::FromPositionSize({ scissor.position.x, scissor.position.y }, { scissor.size.x, scissor.size.y });
		scissor_tmp.p0 = (scissor_tmp.p0 + Rml::Vector2i(1)) / 2;
		scissor_tmp.p1 = Rml::Math::Max(scissor_tmp.p1 / 2, scissor_tmp.p0);

        scissor = Rect2i({scissor_tmp.p0.x, scissor_tmp.p0.y}, {scissor_tmp.Size().x, scissor_tmp.Size().y});

		const bool from_source = (i % 2 == 0);

        _ensure_in_draw_pass((from_source ? temp_framebuffer : source_destination_framebuffer));

        rd->draw_list_enable_scissor(render_state.draw_list, scissor);
        rd->draw_list_set_viewport(render_state.draw_list, Rect2i(Vector2(), source_destination_size / 2));

        render_fullscreen_texture_quad(from_source ? source_destination_color : temp_color, uv_scaling);
        rd->draw_command_end_label();
	}

	const bool transfer_to_temp_buffer = (pass_level % 2 == 0);
    if (transfer_to_temp_buffer) {
        end_draw_pass();
        _ensure_in_draw_pass(temp_framebuffer);
        rd->draw_list_enable_scissor(render_state.draw_list, scissor);
        render_fullscreen_texture_quad(source_destination_color);
    }

    GodotRmlUiShaders::BlurPushConstant blur_push_constant;
    GodotRmlUiShaders::set_blur_weights(blur_push_constant, p_sigma);
    GodotRmlUiShaders::set_blur_tex_coord_limits(blur_push_constant, scissor, source_destination_size);

    auto blur_pass = [&](bool p_vertical) {
        const char *label = (p_vertical ? "Blur vertical" : "Blur horizontal");
        rd->draw_command_begin_label(String(label).utf8());
        _ensure_in_draw_pass(p_vertical ? source_destination_framebuffer : temp_framebuffer);
        
        rd->draw_list_bind_render_pipeline(render_state.draw_list, shaders.get_render_pipeline(GodotRmlUiShaders::RENDER_SHADER_BLUR, GodotRmlUiShaders::SHADER_VARIANT_NORMAL_NO_BLEND, get_framebuffer_format(), vertex_format));
        rd->draw_list_bind_uniform_set(render_state.draw_list, make_texture_uniform_set(p_vertical ? temp_color : source_destination_color, shaders.get_render_shader(GodotRmlUiShaders::RENDER_SHADER_BLUR), 0), 0);
        blur_push_constant.texel_offset = p_vertical ? Vector2(0.0f, 1.0f / float(current_fb_size.y)) : Vector2(1.0f / float(current_fb_size.x), 0.0f);
        
        rd->draw_list_enable_scissor(render_state.draw_list, scissor);
        rd->draw_list_set_push_constant(render_state.draw_list, &blur_push_constant, sizeof(GodotRmlUiShaders::BlurPushConstant));

        GeometryView *geo = reinterpret_cast<GeometryView*>(fullscreen_quad_geometry);

        rd->draw_list_bind_index_array(render_state.draw_list, geo->index_array);
        rd->draw_list_bind_vertex_array(render_state.draw_list, geo->vertex_array);

        rd->draw_list_draw(render_state.draw_list, true);

        rd->draw_command_end_label();
        end_draw_pass();
    };

    blur_pass(true);
    blur_pass(false);

    execute_blit_texture(temp_color, source_destination_color, scissor, p_window_dimensions, false);

    render_state.scissor_state = old_scissor_state;
    end_draw_pass();
}

void RenderInterface_Godot_RD::_sigma_to_parameters(const float p_desired_sigma, int &r_pass_level, float &r_sigma) const {
    constexpr int max_num_passes = 10;
	static_assert(max_num_passes < 31, "");
	constexpr float max_single_pass_sigma = 3.0f;
	r_pass_level = Rml::Math::Clamp(Rml::Math::Log2(int(p_desired_sigma * (2.f / max_single_pass_sigma))), 0, max_num_passes);
	r_sigma = Rml::Math::Clamp(p_desired_sigma / float(1 << r_pass_level), 0.0f, max_single_pass_sigma);
}
