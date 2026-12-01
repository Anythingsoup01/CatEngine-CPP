#version 450 core

// The vertex stage of every mesh shader: the built-in one and custom Lit / Unlit Mesh shaders
// (ShaderAsset wraps their Surface() into the fragment stage). Blocks: 0 Camera, 3 Object.

layout(location = 0) in vec3 a_Position;
layout(location = 1) in vec3 a_Normal;
layout(location = 2) in vec2 a_TexCoord;

layout(std140, binding = 0) uniform Camera
{
	mat4 u_ViewProjection;
};

layout(std140, binding = 3) uniform Object
{
	mat4 u_Model;
	mat4 u_NormalMatrix; // inverse-transpose of the model's 3x3 (in a mat4: std140 pads mat3 columns anyway)
	vec4 u_Color;
	vec4 u_Emission;
	vec4 u_TilingOffset; // xy tiling, zw offset
	int u_EntityID;
	float u_Roughness;
	float u_Metallic;
	float u_NormalStrength;
	vec4 u_MapParams; // x occlusion strength, y 1 if there's a normal map
};

layout(location = 0) out vec3 v_WorldPosition;
layout(location = 1) out vec3 v_Normal;
layout(location = 2) out vec2 v_TexCoord;

void main()
{
	vec4 world = u_Model * vec4(a_Position, 1.0);
	v_WorldPosition = world.xyz;
	v_Normal = mat3(u_NormalMatrix) * a_Normal;
	v_TexCoord = a_TexCoord * u_TilingOffset.xy + u_TilingOffset.zw;
	gl_Position = u_ViewProjection * world;
}
