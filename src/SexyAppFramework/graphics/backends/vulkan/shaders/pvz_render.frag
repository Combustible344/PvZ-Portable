#version 450

layout(set = 0, binding = 0) uniform sampler2D u_texture;

// Shared push-constant block: must match VulkanBackend.cpp's PushConstants.
layout(push_constant) uniform PushConstants
{
	mat4 u_viewProj;
	vec4 u_uvBounds;
	int u_useTexture;
	int u_clampUvEnabled;
	int u_mixedBlend;
} pc;

layout(location = 0) in vec4 v_color;
layout(location = 1) in vec2 v_uv;
layout(location = 2) in float v_additive;

layout(location = 0) out vec4 o_color;

void main()
{
	vec4 fragColor = v_color;
	if (pc.u_useTexture != 0)
	{
		vec2 uv = (pc.u_clampUvEnabled != 0)
			? clamp(v_uv, pc.u_uvBounds.xy, pc.u_uvBounds.zw)
			: v_uv;
		fragColor = texture(u_texture, uv) * v_color;
	}
	if (pc.u_mixedBlend != 0)
	{
		// Premultiplied normal uses the source alpha; additive clears it to
		// keep the destination. Mirrors the OpenGL backend's shader.
		fragColor.rgb *= fragColor.a;
		if (v_additive != 0.0)
			fragColor.a = 0.0;
	}
	o_color = fragColor;
}
