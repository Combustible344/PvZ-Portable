#version 450

// Shared push-constant block: must match VulkanBackend.cpp's PushConstants.
layout(push_constant) uniform PushConstants
{
	mat4 u_viewProj;
	vec4 u_uvBounds;
	int u_useTexture;
	int u_clampUvEnabled;
	int u_mixedBlend;
} pc;

layout(location = 0) in vec3 a_position;
layout(location = 1) in vec4 a_color;
layout(location = 2) in vec2 a_uv;

layout(location = 0) out vec4 v_color;
layout(location = 1) out vec2 v_uv;
layout(location = 2) out float v_additive;

void main()
{
	v_color = a_color;
	v_uv = a_uv;
	v_additive = a_position.z;

	vec4 position = pc.u_viewProj * vec4(a_position.xy, 0.0, 1.0);
	// Vulkan's framebuffer origin is top-left, while the engine's projection
	// follows OpenGL's bottom-left convention. Flip NDC Y so Y=0 is the top.
	position.y = -position.y;
	gl_Position = position;
}
