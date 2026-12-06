#include "godot_rmlui_shaders.h"
#include "RmlUi/Core/Math.h"
#include "core/error/error_macros.h"
#include "core/templates/hashfuncs.h"
#include "servers/rendering/rendering_device.h"
#include "rmlui/backend/shaders/color.glsl.gen.h"
#include "rmlui/backend/shaders/passthrough.glsl.gen.h"
#include "rmlui/backend/shaders/rmlui_blur.glsl.gen.h"
#include "rmlui/backend/shaders/rmlui_blit_texture.glsl.gen.h"

const char *GodotRmlUiShaders::render_shader_variant_2_str[] = {
    "normal",
    "normal no blend",
    "stencil compare",
    "stencil replace",
    "stencil increase"
};

const char *GodotRmlUiShaders::render_shader_2_str[] = {
    "color",
    "texture",
    "passthrough",
    "blur"
};

RD::PipelineColorBlendState GodotRmlUiShaders::create_premultiplied_blend() {
    // RmlUi emits premultiplied colors, so the source must not be multiplied by alpha again.
    RD::PipelineColorBlendState::Attachment attachment;
    attachment.enable_blend = true;
    attachment.src_color_blend_factor = RD::BLEND_FACTOR_ONE;
    attachment.dst_color_blend_factor = RD::BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    attachment.color_blend_op = RD::BLEND_OP_ADD;
    attachment.src_alpha_blend_factor = RD::BLEND_FACTOR_ONE;
    attachment.dst_alpha_blend_factor = RD::BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    attachment.alpha_blend_op = RD::BLEND_OP_ADD;

    RD::PipelineColorBlendState blend_state;
    blend_state.attachments.push_back(attachment);
    return blend_state;
}

void GodotRmlUiShaders::initialize(RD::FramebufferFormatID p_fb_format, RD::VertexFormatID p_vertex_format) {
    precompiled_fb_format = p_fb_format;
    precompiled_vertex_format = p_vertex_format;

    Vector<String> variants;
    variants.push_back("");

    auto init_compute_shader = [variants](auto *p_effect, ComputeShaderData &r_out) {
        p_effect->initialize(variants);
        RID shader_version = p_effect->version_create();
        RID shader_rid = p_effect->version_get_shader(shader_version, 0);

        r_out.shader = shader_rid;
        r_out.version = shader_version;
        r_out.pipeline = RD::get_singleton()->compute_pipeline_create(shader_rid);
        r_out.shader_rd = p_effect;
    };
    for (int i = 0; i < AvailableComputeShaderTypes::COMPUTE_SHADER_MAX; i++) {
        switch ((AvailableComputeShaderTypes)i) {
			case COMPUTE_SHADER_BLIT: {
                init_compute_shader(memnew(RmluiBlitShaderRD), compute_shaders[i]);
            } break;
			case COMPUTE_SHADER_BLIT_TEXTURE: {
                init_compute_shader(memnew(RmluiBlitTextureShaderRD), compute_shaders[i]);
            } break;
			case COMPUTE_SHADER_MAX:
                DEV_ASSERT(false);
				break;
		}
    }

    auto init_render_shader = [variants, p_fb_format, p_vertex_format](auto *p_shader, const AvailableRenderShaderTypes p_shader_type, RenderShaderData &r_out) {
        p_shader->initialize(variants);
        RID shader_version = p_shader->version_create();
        RID shader_rid = p_shader->version_get_shader(shader_version, 0);

        r_out.shader = shader_rid;
        r_out.version = shader_version;
        r_out.shader_rd = p_shader;
        for (int i = 0; i < SHADER_VARIANT_MAX; i++) {
            RD::PipelineMultisampleState multisample_state = RD::PipelineMultisampleState();
            
            RD::PipelineDepthStencilState depth_stencil;
            RD::StencilOperation pass_stencil_op = RD::StencilOperation::STENCIL_OP_KEEP;
            RD::CompareOperator stencil_compare_op = RD::COMPARE_OP_ALWAYS;
            bool enable_stencil_writes = i > RenderShaderVariant::SHADER_VARIANT_STENCIL_COMPARE;
            bool enable_stencil_test = i == RenderShaderVariant::SHADER_VARIANT_STENCIL_COMPARE;
            int dynamic_state_flags = 0;
            RD::PipelineColorBlendState blend_state = enable_stencil_writes || i == SHADER_VARIANT_NORMAL_NO_BLEND ? RD::PipelineColorBlendState::create_disabled() : create_premultiplied_blend();

            bool color_write_enabled = true;

            if (i == RenderShaderVariant::SHADER_VARIANT_STENCIL_COMPARE) {
                stencil_compare_op = RD::COMPARE_OP_EQUAL;
                dynamic_state_flags = RD::DYNAMIC_STATE_STENCIL_REFERENCE;
            } else if (i == RenderShaderVariant::SHADER_VARIANT_STENCIL_INCREASE) {
                pass_stencil_op = RD::STENCIL_OP_INCREMENT_AND_CLAMP;
                depth_stencil.back_op.reference = 1;
                depth_stencil.front_op.reference = 1;
                color_write_enabled = false;
            } else if (i == RenderShaderVariant::SHADER_VARIANT_STENCIL_REPLACE) {
                pass_stencil_op = RD::STENCIL_OP_REPLACE;
                dynamic_state_flags = RD::DYNAMIC_STATE_STENCIL_REFERENCE;
                color_write_enabled = false;
            }

            if (!color_write_enabled) {
                for (RD::PipelineColorBlendState::Attachment &attachment : blend_state.attachments) {
                    attachment.write_a = false;
                    attachment.write_r = false;
                    attachment.write_g = false;
                    attachment.write_b = false;
                }
            }

            depth_stencil.enable_stencil = enable_stencil_writes || enable_stencil_test;
            depth_stencil.front_op.fail = RD::STENCIL_OP_KEEP;
            depth_stencil.front_op.pass = pass_stencil_op;
            depth_stencil.front_op.depth_fail = RD::STENCIL_OP_KEEP;
            depth_stencil.front_op.compare = stencil_compare_op;
            depth_stencil.front_op.compare_mask = enable_stencil_test ? 0xFF : 0;
            depth_stencil.front_op.write_mask = enable_stencil_writes ? 0xFF : 0;

            depth_stencil.back_op = depth_stencil.front_op;

            r_out.pipelines[i].setup(r_out.shader, RD::RENDER_PRIMITIVE_TRIANGLES, RD::PipelineRasterizationState(), RD::PipelineMultisampleState(), depth_stencil, blend_state, dynamic_state_flags);
            r_out.precompiled_pipelines[i] = r_out.pipelines[i].get_render_pipeline(p_vertex_format, p_fb_format);
            RD::get_singleton()->set_resource_name(r_out.precompiled_pipelines[i], vformat("%s, %s", render_shader_2_str[p_shader_type], render_shader_variant_2_str[i]));
        }
    };

    for (int i = 0; i < AvailableRenderShaderTypes::RENDER_SHADER_MAX; i++) {
        AvailableRenderShaderTypes shader_type = (AvailableRenderShaderTypes)i;
        switch (shader_type) {
			case RENDER_SHADER_COLOR: {
                init_render_shader(memnew(ColorShaderRD), shader_type, render_shaders[i]);
            } break;
			case RENDER_SHADER_TEXTURE: {
                init_render_shader(memnew(TextureShaderRD), shader_type, render_shaders[i]);
            } break;
			case RENDER_SHADER_PASSTHROUGH: {
                init_render_shader(memnew(PassthroughShaderRD), shader_type, render_shaders[i]);
            } break;
			case RENDER_SHADER_BLUR: {
                init_render_shader(memnew(RmluiBlurShaderRD), shader_type, render_shaders[i]);
            } break;
			case RENDER_SHADER_MAX:
                DEV_ASSERT(false);
				break;
		}
	}
}

RID GodotRmlUiShaders::get_compute_pipeline(const AvailableComputeShaderTypes p_shader) {
	ERR_FAIL_INDEX_V(p_shader, compute_shaders.size(), RID());
    return compute_shaders[p_shader].pipeline;
}

RID GodotRmlUiShaders::get_compute_shader(const AvailableComputeShaderTypes p_shader) {
	ERR_FAIL_INDEX_V(p_shader, compute_shaders.size(), RID());
	return compute_shaders[p_shader].shader;
}

RID GodotRmlUiShaders::get_render_pipeline(const AvailableRenderShaderTypes p_shader, const RenderShaderVariant p_variant, const RD::FramebufferFormatID p_fb_format, const RD::VertexFormatID p_vertex_format) {
	ERR_FAIL_INDEX_V(p_shader, render_shaders.size(), RID());
	ERR_FAIL_INDEX_V(p_variant, SHADER_VARIANT_MAX, RID());
    if (p_fb_format == precompiled_fb_format && p_vertex_format == precompiled_vertex_format) {
        return render_shaders[p_shader].precompiled_pipelines[p_variant];
    }

    return render_shaders[p_shader].pipelines[p_variant].get_render_pipeline(p_vertex_format, p_fb_format);
}

RID GodotRmlUiShaders::get_render_shader(const AvailableRenderShaderTypes p_shader) {
	ERR_FAIL_INDEX_V(p_shader, render_shaders.size(), RID());
	return render_shaders[p_shader].shader;
}

GodotRmlUiShaders::RmluiPipelineID GodotRmlUiShaders::get_pipeline_id(const AvailableRenderShaderTypes p_shader, const RenderShaderVariant p_variant, const RD::FramebufferFormatID p_fb_format, const RD::VertexFormatID p_vertex_format) const {
    uint32_t h = hash_murmur3_one_32(p_shader);
    h = hash_murmur3_one_32(p_variant, h);
    h = hash_murmur3_one_64(p_fb_format, h);
    h = hash_murmur3_one_64(p_vertex_format, h);
    return hash_fmix32(h);
}

void GodotRmlUiShaders::set_blur_weights(BlurPushConstant &r_blur, float p_sigma)
{
    constexpr int num_weights = BLUR_NUM_WEIGHTS;
	float normalization = 0.0f;
	for (int i = 0; i < num_weights; i++)
	{
		if (Rml::Math::Absolute(p_sigma) < 0.1f)
			r_blur.weights[i] = float(i == 0);
		else
			r_blur.weights[i] = Rml::Math::Exp(-float(i * i) / (2.0f * p_sigma * p_sigma)) / (Rml::Math::SquareRoot(2.f * Rml::Math::RMLUI_PI) * p_sigma);

		normalization += (i == 0 ? 1.f : 2.0f) * r_blur.weights[i];
	}
	for (int i = 0; i < num_weights; i++)
		r_blur.weights[i] /= normalization;
}

void GodotRmlUiShaders::set_blur_tex_coord_limits(BlurPushConstant &r_blur, const Rect2i &p_rect, const Vector2 &p_framebuffer_size) {
    const Vector2 min = (Vector2(p_rect.position) + Vector2(0.5f, 0.5f)) / p_framebuffer_size;
	const Vector2 max = (Vector2(p_rect.get_end()) - Vector2(0.5f, 0.5f)) / p_framebuffer_size;

    r_blur.tex_coord_min = min;
    r_blur.tex_coord_max = max;
}

GodotRmlUiShaders::~GodotRmlUiShaders() {
    RD *rd = RD::get_singleton();
    for (int i = 0; i < AvailableComputeShaderTypes::COMPUTE_SHADER_MAX; i++) {
        rd->free_rid(compute_shaders[i].pipeline);
        compute_shaders[i].shader_rd->version_free(compute_shaders[i].version);
        memdelete(compute_shaders[i].shader_rd);
    }

    for (int i = 0; i < AvailableRenderShaderTypes::RENDER_SHADER_MAX; i++) {
        for (int j = 0; j < SHADER_VARIANT_MAX; j++) {
            render_shaders[i].pipelines[j].clear();
        }
        render_shaders[i].shader_rd->version_free(render_shaders[i].version);
        memdelete(render_shaders[i].shader_rd);
    }
}
