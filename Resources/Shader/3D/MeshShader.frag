#version 450 core

// Lit with an ambient term, one directional light and up to 16 point lights: diffuse plus a
// Blinn-Phong highlight whose size follows roughness. Blocks: 3 Object, 4 Lighting; the base
// colour texture is u_Textures[0].

layout(location = 0) out vec4 o_Color;
layout(location = 1) out int o_EntityID;

layout(location = 0) in vec3 v_WorldPosition;
layout(location = 1) in vec3 v_Normal;
layout(location = 2) in vec2 v_TexCoord;

layout(binding = 2) uniform sampler2D u_Textures[32];

layout(std140, binding = 3) uniform Object
{
	mat4 u_Model;
	mat4 u_NormalMatrix;
	vec4 u_Color;
	int u_EntityID;
	float u_Roughness;
	float u_Metallic;
	float u_Tiling;
};

struct PointLight
{
	vec4 PositionRange;  // xyz position, w range
	vec4 ColorIntensity; // rgb colour * intensity
};

layout(std140, binding = 4) uniform Lighting
{
	vec4 u_CameraPosition;
	vec4 u_Ambient;              // rgb
	vec4 u_LightDirection;       // xyz: where the directional light shines; w: 1 if there is one
	vec4 u_LightColor;           // rgb colour * intensity
	ivec4 u_LightCounts;         // x: point lights
	PointLight u_PointLights[16];
};

vec3 Shade(vec3 N, vec3 V, vec3 L, vec3 radiance, vec3 diffuseColor, vec3 specularColor, float shininess)
{
	float NdotL = max(dot(N, L), 0.0);
	if (NdotL <= 0.0)
		return vec3(0.0);
	vec3 H = normalize(L + V);
	// Normalised Blinn-Phong: a tight highlight is brighter, a wide one dimmer.
	float specular = pow(max(dot(N, H), 0.0), shininess) * (shininess + 8.0) / 25.13;
	return (diffuseColor + specularColor * specular) * radiance * NdotL;
}

void main()
{
	vec4 base = u_Color * texture(u_Textures[0], v_TexCoord);
	if (base.a < 0.004)
		discard;

	vec3 N = normalize(v_Normal);
	vec3 V = normalize(u_CameraPosition.xyz - v_WorldPosition);
	float roughness = clamp(u_Roughness, 0.03, 1.0);
	float shininess = exp2(11.0 * (1.0 - roughness) + 1.0); // 2 (rough) .. 4096 (mirror)
	vec3 diffuseColor = base.rgb * (1.0 - u_Metallic);
	vec3 specularColor = mix(vec3(0.04), base.rgb, u_Metallic) * (1.0 - 0.6 * roughness);

	vec3 color = u_Ambient.rgb * base.rgb;
	if (u_LightDirection.w > 0.5)
		color += Shade(N, V, normalize(-u_LightDirection.xyz), u_LightColor.rgb, diffuseColor, specularColor, shininess);
	for (int i = 0; i < u_LightCounts.x && i < 16; ++i)
	{
		vec3 toLight = u_PointLights[i].PositionRange.xyz - v_WorldPosition;
		float distance = length(toLight);
		float range = max(u_PointLights[i].PositionRange.w, 0.001);
		// Inverse square, faded smoothly to nothing at the range.
		float window = clamp(1.0 - pow(distance / range, 4.0), 0.0, 1.0);
		float attenuation = window * window / (distance * distance + 1.0);
		color += Shade(N, V, toLight / max(distance, 0.0001), u_PointLights[i].ColorIntensity.rgb * attenuation,
		               diffuseColor, specularColor, shininess);
	}

	o_Color = vec4(color, base.a);
	o_EntityID = u_EntityID;
}
