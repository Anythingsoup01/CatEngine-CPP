#include "cepch.h" // IWYU pragma: keep

#include "ShaderAsset.h"

#include "CatEngine/Core/Formatter.h"
#include "CatEngine/Project/Project.h"

#include <yaml-cpp/yaml.h>

namespace CatEngine {

const char *ShaderAsset::DefaultCode() {
  CE_PROFILE_FUNCTION();
  return R"(// A sprite shader. Return the pixel's colour; alpha 0 is discarded.
//   IN.UV, IN.Color, IN.Time, IN.ScreenPosition
//   SampleMainTexture(uv) reads the sprite's texture.
vec4 Surface(SurfaceInput IN) {
    vec4 color = SampleMainTexture(IN.UV) * IN.Color;
    return color;
}
)";
}

const std::string &ShaderAsset::GetVertexSource() {
  CE_PROFILE_FUNCTION();
  static std::string s_Source;
  if (s_Source.empty()) {
    std::ifstream in("Resources/Shader/2D/QuadShader.vert", std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    s_Source = ss.str();
    CE_API_CHECK(!s_Source.empty(), "Couldn't read Resources/Shader/2D/QuadShader.vert for custom shaders");
  }
  return s_Source;
}

std::string ShaderAsset::BuildFragmentSource(const std::string &surface) {
  CE_PROFILE_FUNCTION();
  std::string prefix, suffix;
  GetSurfaceWrapper(prefix, suffix);
  return prefix + surface + suffix;
}

void ShaderAsset::GetSurfaceWrapper(std::string &prefix, std::string &suffix) {
  CE_PROFILE_FUNCTION();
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

struct SurfaceInput {
  vec2 UV;
  vec4 Color;
  float Time;
  vec2 ScreenPosition;
};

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
  vec4 color = Surface(IN);
  if (color.a <= 0.0)
    discard;
  o_Color = color;
  o_EntityID = v_EntityID;
}
)";
}

std::string ShaderAsset::GetSurfaceCode(std::string &error) const {
  CE_PROFILE_FUNCTION();
  error.clear();
  if (Mode == ShaderAuthoring::Nodes)
    return Graph.GenerateSurfaceCode(error);
  return Code;
}

bool ShaderAsset::Compile() {
  CE_PROFILE_FUNCTION();
  std::string error;
  const std::string surface = GetSurfaceCode(error);
  if (!error.empty()) {
    m_Errors = error;
    return false;
  }
  Ref<Shader> program = Shader::CreateFromSource("CustomShader", GetVertexSource(), BuildFragmentSource(surface));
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
    shader.Code = node["Code"].as<std::string>(ShaderAsset::DefaultCode());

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

AssetHandle CreateNewShader(const std::filesystem::path &dir, const std::string &name) {
  CE_PROFILE_FUNCTION();
  std::filesystem::path path = dir / (name + ".catshader");
  for (int i = 1; std::filesystem::exists(path); ++i)
    path = dir / (name + "_" + std::to_string(i) + ".catshader");
  if (!ShaderSerializer::Serialize(path, ShaderAsset()))
    return 0;
  return Project::GetActive()->GetEditorAssetManager()->ImportNewAsset(path);
}

} // namespace CatEngine
