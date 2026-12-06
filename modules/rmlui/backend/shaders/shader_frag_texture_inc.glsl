#version 330

#extension GL_ARB_separate_shader_objects : enable
#extension GL_ARB_shading_language_420pack : enable

layout(set=1, binding=0) uniform sampler2D _tex;
layout (location = 0) in vec2 fragTexCoord;
layout (location = 1) in vec4 fragColor;
layout (location = 2) flat in uint premultiply_texture;

layout (location = 0) out vec4 finalColor;

void main() {
	vec4 texColor = texture(_tex, fragTexCoord);
	// RmlUi works with premultiplied alpha, but textures loaded through Godot have straight alpha.
	if (premultiply_texture != 0u) {
		texColor.rgb *= texColor.a;
	}
	finalColor = fragColor * texColor;
}
