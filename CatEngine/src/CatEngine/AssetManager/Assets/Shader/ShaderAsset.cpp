#include "cepch.h" // IWYU pragma: keep

#include "ShaderAsset.h"

#include "CatEngine/Core/Formatter.h"
#include "CatEngine/Project/Project.h"

#include <yaml-cpp/yaml.h>

namespace CatEngine {

const char *ShaderTargetName(ShaderTarget target) {
  switch (target) {
  case ShaderTarget::LitMesh: return "Lit Mesh";
  case ShaderTarget::UnlitMesh: return "Unlit Mesh";
  default: return "Sprite";
  }
}

const char *ShaderAsset::DefaultCode(ShaderTarget target) {
  CE_PROFILE_FUNCTION();
  switch (target) {
  case ShaderTarget::LitMesh:
    return R"(// A lit mesh shader. Return the surface's colour (its albedo): the engine lights it with
// the scene's lights and the material's roughness, metallic and emission. Alpha 0 is discarded.
//   IN.UV, IN.Color (the material's Base Color), IN.Time, IN.ScreenPosition,
//   IN.WorldPosition, IN.Normal
//   SampleMainTexture(uv) reads the material's Base Color texture.
vec4 Surface(SurfaceInput IN) {
    return SampleMainTexture(IN.UV) * IN.Color;
}
)";
  case ShaderTarget::UnlitMesh:
    return R"(// An unlit mesh shader. Return the pixel's final colour (the material's emission is added);
// alpha 0 is discarded.
//   IN.UV, IN.Color (the material's Base Color), IN.Time, IN.ScreenPosition,
//   IN.WorldPosition, IN.Normal
//   SampleMainTexture(uv) reads the material's Base Color texture.
vec4 Surface(SurfaceInput IN) {
    return SampleMainTexture(IN.UV) * IN.Color;
}
)";
  default:
    return R"(// A sprite shader. Return the pixel's colour; alpha 0 is discarded.
//   IN.UV, IN.Color, IN.Time, IN.ScreenPosition
//   SampleMainTexture(uv) reads the sprite's texture.
vec4 Surface(SurfaceInput IN) {
    vec4 color = SampleMainTexture(IN.UV) * IN.Color;
    return color;
}
)";
  }
}

const std::string &ShaderAsset::GetVertexSource(ShaderTarget target) {
  CE_PROFILE_FUNCTION();
  static std::string s_Sprite, s_Mesh;
  std::string &source = IsMeshTarget(target) ? s_Mesh : s_Sprite;
  if (source.empty()) {
    const char *path = IsMeshTarget(target) ? "Resources/Shader/3D/MeshShader.vert" : "Resources/Shader/2D/QuadShader.vert";
    source = Shader::ReadSourceFile(path); // (a built game's from its executable)
    CE_API_CHECK(!source.empty(), "Couldn't read the vertex stage for custom shaders");
  }
  return source;
}

std::string ShaderAsset::BuildFragmentSource(ShaderTarget target, const std::string &surface) {
  CE_PROFILE_FUNCTION();
  std::string prefix, suffix;
  GetSurfaceWrapper(target, prefix, suffix);
  return prefix + surface + suffix;
}

namespace {

// Everything Surface() can use. (Sprites leave the mesh-only fields at zero.)
constexpr const char *kSurfaceInput = R"(
struct SurfaceInput {
  vec2 UV;
  vec4 Color;
  float Time;
  vec2 ScreenPosition;
  vec3 WorldPosition;
  vec3 Normal;
};
)";

void SpriteWrapper(std::string &prefix, std::string &suffix) {
  // Matches the built-in QuadShader.frag's inputs and outputs (see QuadShader.vert).
  std::string src = R"(#version 450 core
layout(location = 0) out vec4 o_Color;
layout(location = 1) out int o_EntityID;

struct VertexOutput {
  vec4 Color;
  vec2 TexCoord;
  float TilingFactor;
};
layout (location = 0) in VertexOutput Input;
layout (location = 3) in flat float v_TexIndex;
layout (location = 4) in flat int v_EntityID;

layout (binding = 2) uniform sampler2D u_Textures[32];
layout(std140, binding = 1) uniform Globals {
  float u_Time;
};
)";
  src += kSurfaceInput;
  src += R"(
vec4 SampleMainTexture(vec2 uv) {
  switch (int(v_TexIndex)) {
)";
  for (int i = 0; i < 32; ++i)
    src += "    case " + std::to_string(i) + ": return texture(u_Textures[" + std::to_string(i) + "], uv);\n";
  src += R"(  }
  return vec4(1.0);
}

vec4 Surface(SurfaceInput IN);
#line 1
)";
  prefix = std::move(src);
  suffix = R"(
void main() {
  SurfaceInput IN;
  IN.UV = Input.TexCoord * Input.TilingFactor;
  IN.Color = Input.Color;
  IN.Time = u_Time;
  IN.ScreenPosition = gl_FragCoord.xy;
  IN.WorldPosition = vec3(0.0);
  IN.Normal = vec3(0.0);
  vec4 color = Surface(IN);
  if (color.a <= 0.0)
    discard;
  o_Color = color;
  o_EntityID = v_EntityID;
}
)";
}

// Matches MeshShader.vert's outputs and Renderer3D's blocks (3 Object, 4 Lighting).
void MeshWrapper(bool lit, std::string &prefix, std::string &suffix) {
  std::string src = R"(#version 450 core
layout(location = 0) out vec4 o_Color;
layout(location = 1) out int o_EntityID;

layout(location = 0) in vec3 v_WorldPosition;
layout(location = 1) in vec3 v_Normal;
layout(location = 2) in vec2 v_TexCoord;

layout(binding = 2) uniform sampler2D u_Textures[32];
layout(std140, binding = 1) uniform Globals {
  float u_Time;
};
layout(std140, binding = 3) uniform Object {
  mat4 u_Model;
  mat4 u_NormalMatrix;
  vec4 u_Color;        // the material's Base Color
  vec4 u_Emission;     // rgb: colour * strength
  vec4 u_TilingOffset; // (applied in the vertex stage)
  int u_EntityID;
  float u_Roughness;
  float u_Metallic;
  float u_NormalStrength;
  vec4 u_MapParams;    // x occlusion strength, y 1 if there's a normal map
};
struct PointLight {
  vec4 PositionRange;  // xyz position, w range
  vec4 ColorIntensity; // rgb colour * intensity, w a spot's inner cone (cosine)
  vec4 SpotDirection;  // xyz where a spot shines, w its outer cone (cosine; < -1: a point light)
};
layout(std140, binding = 4) uniform Lighting {
  vec4 u_CameraPosition;
  vec4 u_Ambient;
  vec4 u_LightDirection; // xyz: where the directional light shines; w: 1 if there is one
  vec4 u_LightColor;     // rgb: the directional light's colour * intensity; w: shadow softness (texels)
  ivec4 u_LightCounts;   // x: point lights
  PointLight u_PointLights[16];
  mat4 u_ShadowMatrix;   // world -> the shadow map
  vec4 u_ShadowParams;   // x 1 if there are shadows, y texel size, z strength, w depth bias
};
)";
  src += kSurfaceInput;
  src += R"(
// The material's maps: 0 base colour, 1 normal, 2 metallic / roughness, 3 occlusion, 4 emission.
vec4 SampleMainTexture(vec2 uv) { return texture(u_Textures[0], uv); }

// The surface's frame from screen-space derivatives (no tangents needed in the mesh). Faces
// whose UVs don't vary (zero size) keep their normal.
vec3 CE_ApplyNormalMap(vec3 N, vec3 p, vec2 uv) {
  vec3 dp1 = dFdx(p), dp2 = dFdy(p);
  vec2 duv1 = dFdx(uv), duv2 = dFdy(uv);
  vec3 dp2perp = cross(dp2, N), dp1perp = cross(N, dp1);
  vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;
  vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;
  float scale = max(dot(T, T), dot(B, B));
  if (scale < 1e-24)
    return N;
  float invmax = inversesqrt(scale);
  vec3 mapped = texture(u_Textures[1], uv).xyz * 2.0 - 1.0;
  mapped.xy *= u_NormalStrength;
  vec3 result = mat3(T * invmax, B * invmax, N) * mapped;
  return dot(result, result) > 1e-12 ? normalize(result) : N;
}

// Lit (1) or not (0) at a point of the shadow map, blended between its four nearest texels by
// where it falls among them: edges as sharp as the map allows, without its texels' steps.
float CE_ShadowTap(vec2 uv, float depth) {
  ivec2 size = textureSize(u_Textures[5], 0);
  vec2 st = uv * vec2(size) - 0.5;
  ivec2 base = ivec2(floor(st));
  vec2 f = st - vec2(base);
  float lit[4];
  for (int i = 0; i < 4; ++i) {
    ivec2 t = clamp(base + ivec2(i & 1, i >> 1), ivec2(0), size - 1);
    vec4 encoded = texelFetch(u_Textures[5], t, 0);
    lit[i] = depth <= dot(encoded.rgb, vec3(1.0, 1.0 / 255.0, 1.0 / 65025.0)) ? 1.0 : 0.0;
  }
  return mix(mix(lit[0], lit[1], f.x), mix(lit[2], lit[3], f.x), f.y);
}

// How much of the directional light reaches p (1 lit .. 0 shadowed): the shadow map (unit 5,
// depth packed in RGB8). Shadow softness (u_LightColor.w, texels) blurs the edges: 3 x 3 taps that
// far apart; at 0, one tap.
float CE_DirectionalShadow(vec3 p, vec3 N, vec3 L) {
  if (u_ShadowParams.x < 0.5)
    return 1.0;
  float NdotL = clamp(dot(N, L), 0.0, 1.0);
  vec4 clip = u_ShadowMatrix * vec4(p, 1.0);
  vec3 coord = clip.xyz / clip.w * 0.5 + 0.5;
  if (coord.x <= 0.0 || coord.x >= 1.0 || coord.y <= 0.0 || coord.y >= 1.0 || coord.z >= 1.0)
    return 1.0;
  // A little nearer the light (more where it grazes the surface): no self-shadowing acne.
  float bias = u_ShadowParams.w * (1.0 + 3.0 * (1.0 - NdotL));
  float depth = coord.z - bias;
  float softness = u_LightColor.w;
  if (softness < 0.01)
    return mix(1.0, CE_ShadowTap(coord.xy, depth), u_ShadowParams.z);
  float lit = 0.0;
  for (int y = -1; y <= 1; ++y)
    for (int x = -1; x <= 1; ++x)
      lit += CE_ShadowTap(coord.xy + vec2(x, y) * u_ShadowParams.y * softness, depth);
  return mix(1.0, lit / 9.0, u_ShadowParams.z);
}

vec4 Surface(SurfaceInput IN);
#line 1
)";
  prefix = std::move(src);

  std::string end = R"(
void main() {
  SurfaceInput IN;
  IN.UV = v_TexCoord;
  IN.Color = u_Color;
  IN.Time = u_Time;
  IN.ScreenPosition = gl_FragCoord.xy;
  IN.WorldPosition = v_WorldPosition;
  IN.Normal = normalize(v_Normal);
  if (u_MapParams.y > 0.5)
    IN.Normal = CE_ApplyNormalMap(IN.Normal, v_WorldPosition, v_TexCoord);
  vec4 base = Surface(IN);
  if (base.a <= 0.0)
    discard;
)";
  if (lit) {
    suffix = R"(
// Diffuse plus a normalised Blinn-Phong highlight whose size follows roughness.
vec3 CE_Shade(vec3 N, vec3 V, vec3 L, vec3 radiance, vec3 diffuseColor, vec3 specularColor, float shininess) {
  float NdotL = max(dot(N, L), 0.0);
  if (NdotL <= 0.0)
    return vec3(0.0);
  vec3 H = normalize(L + V);
  float specular = pow(max(dot(N, H), 0.0), shininess) * (shininess + 8.0) / 25.13;
  return (diffuseColor + specularColor * specular) * radiance * NdotL;
}
)" + end + R"(
  vec3 N = IN.Normal;
  vec3 V = normalize(u_CameraPosition.xyz - v_WorldPosition);
  vec4 metallicRoughness = texture(u_Textures[2], v_TexCoord);
  float roughness = clamp(u_Roughness * metallicRoughness.g, 0.03, 1.0);
  float metallic = clamp(u_Metallic * metallicRoughness.b, 0.0, 1.0);
  float occlusion = mix(1.0, texture(u_Textures[3], v_TexCoord).r, u_MapParams.x);
  vec3 emission = u_Emission.rgb * texture(u_Textures[4], v_TexCoord).rgb;
  float shininess = exp2(11.0 * (1.0 - roughness) + 1.0); // 2 (rough) .. 4096 (mirror)
  vec3 diffuseColor = base.rgb * (1.0 - metallic);
  vec3 specularColor = mix(vec3(0.04), base.rgb, metallic) * (1.0 - 0.6 * roughness);

  vec3 color = u_Ambient.rgb * base.rgb * occlusion + emission;
  // Reflections of a simple sky and ground (from the ambient colour): what lets metals show
  // their colour where no light catches them. Non-metals reflect only a little (4%).
  vec3 R = reflect(-V, N);
  vec3 sky = u_Ambient.rgb * 2.6 + vec3(0.10), ground = u_Ambient.rgb * 0.55;
  vec3 environment = mix(ground, sky, smoothstep(-0.25, 0.35, R.y));
  color += environment * specularColor * occlusion;
  if (u_LightDirection.w > 0.5)
    color += CE_Shade(N, V, normalize(-u_LightDirection.xyz), u_LightColor.rgb, diffuseColor, specularColor, shininess) *
             CE_DirectionalShadow(v_WorldPosition, normalize(v_Normal), normalize(-u_LightDirection.xyz));
  for (int i = 0; i < u_LightCounts.x && i < 16; ++i) {
    vec3 toLight = u_PointLights[i].PositionRange.xyz - v_WorldPosition;
    float distance = length(toLight);
    float range = max(u_PointLights[i].PositionRange.w, 0.001);
    // Inverse square, faded smoothly to nothing at the range.
    float window = clamp(1.0 - pow(distance / range, 4.0), 0.0, 1.0);
    float attenuation = window * window / (distance * distance + 1.0);
    // A spot light: only inside its cone, fading from the inner edge to the outer.
    if (u_PointLights[i].SpotDirection.w > -1.5) {
      float along = dot(-toLight / max(distance, 0.0001), normalize(u_PointLights[i].SpotDirection.xyz));
      attenuation *= smoothstep(u_PointLights[i].SpotDirection.w, u_PointLights[i].ColorIntensity.w, along);
    }
    color += CE_Shade(N, V, toLight / max(distance, 0.0001), u_PointLights[i].ColorIntensity.rgb * attenuation,
                      diffuseColor, specularColor, shininess);
  }
  o_Color = vec4(color, base.a);
  o_EntityID = u_EntityID;
}
)";
  } else {
    suffix = end + R"(
  o_Color = vec4(base.rgb + u_Emission.rgb * texture(u_Textures[4], v_TexCoord).rgb, base.a);
  o_EntityID = u_EntityID;
}
)";
  }
}

} // namespace

void ShaderAsset::GetSurfaceWrapper(ShaderTarget target, std::string &prefix, std::string &suffix) {
  CE_PROFILE_FUNCTION();
  if (IsMeshTarget(target))
    MeshWrapper(target == ShaderTarget::LitMesh, prefix, suffix);
  else
    SpriteWrapper(prefix, suffix);
}

std::string ShaderAsset::GetSurfaceCode(std::string &error) const {
  CE_PROFILE_FUNCTION();
  error.clear();
  if (Mode == ShaderAuthoring::Nodes)
    return Graph.GenerateSurfaceCode(error);
  return Code;
}

bool ShaderAsset::GetSources(std::string &vertex, std::string &fragment, std::string &error) const {
  const std::string surface = GetSurfaceCode(error);
  if (!error.empty())
    return false;
  vertex = GetVertexSource(Target);
  fragment = BuildFragmentSource(Target, surface);
  return true;
}

bool ShaderAsset::Compile() {
  CE_PROFILE_FUNCTION();
  std::string error, vertex, fragment;
  if (!GetSources(vertex, fragment, error)) {
    m_Errors = error;
    return false;
  }
  Ref<Shader> program = Shader::CreateFromSource("CustomShader", vertex, fragment);
  if (!program || !program->IsValid()) {
    m_Errors = program ? program->GetCompileLog() : "The shader couldn't be created";
    if (m_Errors.empty())
      m_Errors = "The shader failed to compile";
    return false;
  }
  m_Program = program;
  m_Errors.clear();
  ++m_ProgramVersion;
  return true;
}

// ---- Serialization ----

bool ShaderSerializer::Serialize(const std::filesystem::path &path, const ShaderAsset &shader) {
  CE_PROFILE_FUNCTION();
  YAML::Emitter out;
  out << YAML::BeginMap << YAML::Key << "Shader" << YAML::Value << YAML::BeginMap;
  out << YAML::Key << "Mode" << YAML::Value << (shader.Mode == ShaderAuthoring::Nodes ? "Nodes" : "Code");
  out << YAML::Key << "Target" << YAML::Value
      << (shader.Target == ShaderTarget::LitMesh ? "LitMesh" : shader.Target == ShaderTarget::UnlitMesh ? "UnlitMesh" : "Sprite");
  out << YAML::Key << "Code" << YAML::Value << YAML::Literal << shader.Code;

  const ShaderGraph &g = shader.Graph;
  out << YAML::Key << "Graph" << YAML::Value << YAML::BeginMap;
  out << YAML::Key << "NextID" << YAML::Value << g.GetNextID();
  out << YAML::Key << "Nodes" << YAML::Value << YAML::BeginSeq;
  for (const ShaderNode &n : g.GetNodes()) {
    out << YAML::BeginMap;
    out << YAML::Key << "ID" << YAML::Value << n.ID;
    out << YAML::Key << "Type" << YAML::Value << ShaderGraph::GetInfo(n.Type).Name;
    out << YAML::Key << "TypeID" << YAML::Value << (int)n.Type;
    out << YAML::Key << "Position" << YAML::Value << n.Position;
    out << YAML::Key << "Value" << YAML::Value << n.Value;
    out << YAML::Key << "Inputs" << YAML::Value << YAML::BeginSeq;
    for (const glm::vec4 &v : n.InputValues)
      out << v;
    out << YAML::EndSeq;
    out << YAML::EndMap;
  }
  out << YAML::EndSeq;
  out << YAML::Key << "Links" << YAML::Value << YAML::BeginSeq;
  for (const ShaderLink &l : g.GetLinks())
    out << YAML::Flow << YAML::BeginSeq << l.FromNode << l.FromPin << l.ToNode << l.ToPin << YAML::EndSeq;
  out << YAML::EndSeq;
  out << YAML::EndMap; // Graph

  out << YAML::EndMap << YAML::EndMap;

  std::ofstream file(path, std::ios::binary);
  if (!file)
    return false;
  file << out.c_str();
  return (bool)file;
}

bool ShaderSerializer::Deserialize(const std::filesystem::path &path, ShaderAsset &shader) {
  CE_PROFILE_FUNCTION();
  YAML::Node root;
  try {
    root = YAML::LoadFile(path.string());
  } catch (const YAML::Exception &e) {
    CE_API_ERROR("Couldn't read shader '{}': {}", path.generic_string(), e.what());
    return false;
  }
  const YAML::Node node = root["Shader"];
  if (!node)
    return false;

  try {
    shader.Mode = node["Mode"].as<std::string>("Code") == "Nodes" ? ShaderAuthoring::Nodes : ShaderAuthoring::Code;
    const std::string target = node["Target"].as<std::string>("Sprite"); // (older shaders: sprites)
    shader.Target = target == "LitMesh" ? ShaderTarget::LitMesh : target == "UnlitMesh" ? ShaderTarget::UnlitMesh : ShaderTarget::Sprite;
    shader.Code = node["Code"].as<std::string>(ShaderAsset::DefaultCode(shader.Target));

    if (const YAML::Node graph = node["Graph"]) {
      ShaderGraph g;
      for (const YAML::Node &n : graph["Nodes"]) {
        const int typeID = n["TypeID"].as<int>(-1);
        if (typeID < 0 || typeID >= (int)ShaderNodeType::Count)
          continue; // from a newer engine: dropped (and its links with it)
        ShaderNode &added = g.AddNode((ShaderNodeType)typeID, n["Position"].as<glm::vec2>(glm::vec2(0.0f)));
        added.ID = n["ID"].as<uint32_t>(added.ID);
        added.Value = n["Value"].as<glm::vec4>(added.Value);
        size_t i = 0;
        for (const YAML::Node &v : n["Inputs"]) {
          if (i < added.InputValues.size())
            added.InputValues[i] = v.as<glm::vec4>(added.InputValues[i]);
          ++i;
        }
      }
      uint32_t maxID = 0;
      for (const ShaderNode &n : g.GetNodes())
        maxID = std::max(maxID, n.ID);
      g.SetNextID(std::max(graph["NextID"].as<uint32_t>(1), maxID + 1));
      for (const YAML::Node &l : graph["Links"])
        if (l.IsSequence() && l.size() == 4)
          g.Connect(l[0].as<uint32_t>(), l[1].as<uint32_t>(), l[2].as<uint32_t>(), l[3].as<uint32_t>());
      if (!g.GetOutputNode())
        g.AddNode(ShaderNodeType::Output, {420.0f, 60.0f});
      shader.Graph = std::move(g);
    }
  } catch (const YAML::Exception &e) {
    CE_API_ERROR("Shader '{}' is malformed: {}", path.generic_string(), e.what());
    return false;
  }
  return true;
}

AssetHandle CreateNewShader(const std::filesystem::path &dir, const std::string &name, ShaderTarget target) {
  CE_PROFILE_FUNCTION();
  std::filesystem::path path = dir / (name + ".catshader");
  for (int i = 1; std::filesystem::exists(path); ++i)
    path = dir / (name + "_" + std::to_string(i) + ".catshader");
  ShaderAsset shader;
  shader.Target = target;
  shader.Code = ShaderAsset::DefaultCode(target);
  if (!ShaderSerializer::Serialize(path, shader))
    return 0;
  return Project::GetActive()->GetEditorAssetManager()->ImportNewAsset(path);
}

} // namespace CatEngine
