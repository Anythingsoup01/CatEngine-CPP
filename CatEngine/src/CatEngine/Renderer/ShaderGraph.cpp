#include "cepch.h" // IWYU pragma: keep

#include "ShaderGraph.h"

namespace CatEngine {

namespace {

using T = ShaderNodeType;
const glm::vec4 kZero{0.0f}, kOne{1.0f}, kHalf{0.5f}, kWhite{1.0f};

// In the order of ShaderNodeType.
std::vector<ShaderNodeInfo> BuildInfo() {
  CE_PROFILE_FUNCTION();
  std::vector<ShaderNodeInfo> v = {
      {T::Output, "Output", "", {"Color", "Alpha"}, {}, {4, 1}, {kWhite, kOne},
       "The pixel: Color, with its alpha multiplied by Alpha"},
      {T::UV, "UV", "Input", {}, {"UV"}, {}, {}, "Texture coordinates (vec2, tiling applied)"},
      {T::VertexColor, "Vertex Color", "Input", {}, {"Color"}, {}, {}, "The Sprite Renderer's Color, or the material's Base Color (vec4)"},
      {T::Time, "Time", "Input", {}, {"Time"}, {}, {}, "Seconds since the engine started (float)"},
      {T::ScreenPosition, "Screen Position", "Input", {}, {"Position"}, {}, {}, "The pixel's position on screen, in pixels (vec2)"},
      {T::MainTexture, "Main Texture", "Texture", {"UV"}, {"RGBA"}, {0}, {kZero},
       "Samples the sprite's texture (the Sprite Renderer's Texture, white if none)"},
      {T::Float, "Float", "Constant", {}, {"Value"}, {}, {}, "A number"},
      {T::Color, "Color", "Constant", {}, {"Color"}, {}, {}, "A colour (vec4)"},
      {T::Vector, "Vector 4", "Constant", {}, {"Value"}, {}, {}, "Four numbers (vec4)"},
      {T::Add, "Add", "Math", {"A", "B"}, {"Out"}, {1, 1}, {kZero, kZero}, "A + B"},
      {T::Subtract, "Subtract", "Math", {"A", "B"}, {"Out"}, {1, 1}, {kZero, kZero}, "A - B"},
      {T::Multiply, "Multiply", "Math", {"A", "B"}, {"Out"}, {1, 1}, {kOne, kOne}, "A * B"},
      {T::Divide, "Divide", "Math", {"A", "B"}, {"Out"}, {1, 1}, {kOne, kOne}, "A / B"},
      {T::Power, "Power", "Math", {"A", "B"}, {"Out"}, {1, 1}, {kOne, kOne}, "A to the power of B"},
      {T::Minimum, "Minimum", "Math", {"A", "B"}, {"Out"}, {1, 1}, {kZero, kOne}, "The smaller of A and B"},
      {T::Maximum, "Maximum", "Math", {"A", "B"}, {"Out"}, {1, 1}, {kZero, kOne}, "The larger of A and B"},
      {T::Step, "Step", "Math", {"Edge", "In"}, {"Out"}, {1, 1}, {kHalf, kZero}, "0 where In < Edge, else 1"},
      {T::Sine, "Sine", "Math", {"In"}, {"Out"}, {1}, {kZero}, "sin(In)"},
      {T::Cosine, "Cosine", "Math", {"In"}, {"Out"}, {1}, {kZero}, "cos(In)"},
      {T::Fract, "Fraction", "Math", {"In"}, {"Out"}, {1}, {kZero}, "The part after the decimal point"},
      {T::Absolute, "Absolute", "Math", {"In"}, {"Out"}, {1}, {kZero}, "abs(In)"},
      {T::OneMinus, "One Minus", "Math", {"In"}, {"Out"}, {1}, {kZero}, "1 - In"},
      {T::Saturate, "Saturate", "Math", {"In"}, {"Out"}, {1}, {kZero}, "In clamped to 0..1"},
      {T::Length, "Length", "Math", {"In"}, {"Out"}, {1}, {kZero}, "The length of a vector (float)"},
      {T::Floor, "Floor", "Math", {"In"}, {"Out"}, {1}, {kZero}, "Rounded down"},
      {T::Lerp, "Lerp", "Math", {"A", "B", "T"}, {"Out"}, {1, 1, 1}, {kZero, kOne, kHalf}, "A blended into B by T"},
      {T::Smoothstep, "Smoothstep", "Math", {"Edge 0", "Edge 1", "In"}, {"Out"}, {1, 1, 1}, {kZero, kOne, kHalf},
       "A smooth 0..1 ramp from Edge 0 to Edge 1"},
      {T::Clamp, "Clamp", "Math", {"In", "Min", "Max"}, {"Out"}, {1, 1, 1}, {kZero, kZero, kOne}, "In kept within Min..Max"},
      {T::Split, "Split", "Channel", {"In"}, {"R", "G", "B", "A"}, {4}, {kZero}, "A vector's channels as floats"},
      {T::Combine, "Combine", "Channel", {"R", "G", "B", "A"}, {"RGBA"}, {1, 1, 1, 1}, {kZero, kZero, kZero, kOne},
       "Four floats as a vec4"},
      {T::WorldPosition, "World Position", "Input", {}, {"Position"}, {}, {}, "Meshes: the pixel's position in the world (vec3)"},
      {T::Normal, "Normal", "Input", {}, {"Normal"}, {}, {}, "Meshes: the surface's world-space normal (vec3)"},
  };
  CE_API_CHECK(v.size() == (size_t)T::Count, "ShaderGraph: node info is out of step with ShaderNodeType");
  return v;
}

const char *TypeName(int dim) {
  CE_PROFILE_FUNCTION();
  switch (dim) {
  case 1: return "float";
  case 2: return "vec2";
  case 3: return "vec3";
  default: return "vec4";
  }
}

// A float literal GLSL reads as a float ("1" would be an int).
std::string Lit(float f) {
  CE_PROFILE_FUNCTION();
  if (!std::isfinite(f))
    f = 0.0f;
  char buf[48];
  std::snprintf(buf, sizeof(buf), "%.6g", f);
  std::string s = buf;
  if (s.find_first_of(".e") == std::string::npos)
    s += ".0";
  return s;
}

// `expr` of `from` components as `to` components: splat a float, drop extra channels, or pad
// with 0 (and 1 for alpha).
std::string Convert(const std::string &expr, int from, int to) {
  CE_PROFILE_FUNCTION();
  if (from == to)
    return expr;
  if (from == 1)
    return std::string(TypeName(to)) + "(" + expr + ")";
  if (to == 1)
    return "(" + expr + ").x";
  if (to < from)
    return "(" + expr + ")." + std::string("xyzw").substr(0, to);
  // Wider: pad.
  std::string out = std::string(TypeName(to)) + "(" + expr;
  for (int i = from; i < to; ++i)
    out += (i == 3) ? ", 1.0" : ", 0.0";
  return out + ")";
}

struct Value {
  std::string Expr;
  int Dim = 1;
};

} // namespace

const std::vector<ShaderNodeInfo> &ShaderGraph::GetAllInfo() {
  CE_PROFILE_FUNCTION();
  static const std::vector<ShaderNodeInfo> s_Info = BuildInfo();
  return s_Info;
}

const ShaderNodeInfo &ShaderGraph::GetInfo(ShaderNodeType type) {
  CE_PROFILE_FUNCTION();
  const auto &all = GetAllInfo();
  const size_t i = (size_t)type;
  return i < all.size() ? all[i] : all[(size_t)T::Float];
}

ShaderGraph ShaderGraph::CreateDefault() {
  CE_PROFILE_FUNCTION();
  ShaderGraph g;
  ShaderNode &out = g.AddNode(T::Output, {420.0f, 60.0f});
  ShaderNode &tex = g.AddNode(T::MainTexture, {40.0f, 20.0f});
  ShaderNode &col = g.AddNode(T::VertexColor, {40.0f, 140.0f});
  ShaderNode &mul = g.AddNode(T::Multiply, {240.0f, 60.0f});
  const uint32_t outID = out.ID, texID = tex.ID, colID = col.ID, mulID = mul.ID; // (AddNode may reallocate)
  g.Connect(texID, 0, mulID, 0);
  g.Connect(colID, 0, mulID, 1);
  g.Connect(mulID, 0, outID, 0);
  return g;
}

ShaderNode &ShaderGraph::AddNode(ShaderNodeType type, const glm::vec2 &position) {
  CE_PROFILE_FUNCTION();
  const ShaderNodeInfo &info = GetInfo(type);
  ShaderNode node;
  node.ID = m_NextID++;
  node.Type = type;
  node.Position = position;
  node.InputValues = info.Defaults;
  if (type == T::Color)
    node.Value = kWhite;
  else if (type == T::Float)
    node.Value = kOne;
  m_Nodes.push_back(node);
  return m_Nodes.back();
}

void ShaderGraph::RemoveNode(uint32_t id) {
  CE_PROFILE_FUNCTION();
  const ShaderNode *node = FindNode(id);
  if (!node || node->Type == T::Output)
    return;
  std::erase_if(m_Links, [&](const ShaderLink &l) { return l.FromNode == id || l.ToNode == id; });
  std::erase_if(m_Nodes, [&](const ShaderNode &n) { return n.ID == id; });
}

ShaderNode *ShaderGraph::FindNode(uint32_t id) {
  CE_PROFILE_FUNCTION();
  for (auto &n : m_Nodes)
    if (n.ID == id)
      return &n;
  return nullptr;
}

const ShaderNode *ShaderGraph::FindNode(uint32_t id) const {
  CE_PROFILE_FUNCTION();
  for (const auto &n : m_Nodes)
    if (n.ID == id)
      return &n;
  return nullptr;
}

const ShaderNode *ShaderGraph::GetOutputNode() const {
  CE_PROFILE_FUNCTION();
  for (const auto &n : m_Nodes)
    if (n.Type == T::Output)
      return &n;
  return nullptr;
}

const ShaderLink *ShaderGraph::FindLinkInto(uint32_t to, uint32_t toPin) const {
  CE_PROFILE_FUNCTION();
  for (const auto &l : m_Links)
    if (l.ToNode == to && l.ToPin == toPin)
      return &l;
  return nullptr;
}

bool ShaderGraph::Reaches(uint32_t from, uint32_t target) const {
  CE_PROFILE_FUNCTION();
  if (from == target)
    return true;
  for (const auto &l : m_Links)
    if (l.ToNode == from && Reaches(l.FromNode, target))
      return true;
  return false;
}

bool ShaderGraph::Connect(uint32_t from, uint32_t fromPin, uint32_t to, uint32_t toPin) {
  CE_PROFILE_FUNCTION();
  const ShaderNode *a = FindNode(from), *b = FindNode(to);
  if (!a || !b || from == to)
    return false;
  if (fromPin >= GetInfo(a->Type).Outputs.size() || toPin >= GetInfo(b->Type).Inputs.size())
    return false;
  if (Reaches(from, to)) // `to` already feeds `from`: the link would close a loop
    return false;
  Disconnect(to, toPin);
  m_Links.push_back({from, fromPin, to, toPin});
  return true;
}

void ShaderGraph::Disconnect(uint32_t to, uint32_t toPin) {
  CE_PROFILE_FUNCTION();
  std::erase_if(m_Links, [&](const ShaderLink &l) { return l.ToNode == to && l.ToPin == toPin; });
}

std::string ShaderGraph::GenerateSurfaceCode(std::string &error) const {
  CE_PROFILE_FUNCTION();
  error.clear();
  const ShaderNode *output = GetOutputNode();
  if (!output) {
    error = "The graph has no Output node";
    return {};
  }

  std::ostringstream body;
  std::unordered_map<uint32_t, std::vector<Value>> emitted; // node -> its outputs
  std::unordered_set<uint32_t> visiting;

  // Emits `node` (after what feeds it) and returns its outputs.
  std::function<const std::vector<Value> *(const ShaderNode &)> emit;
  emit = [&](const ShaderNode &node) -> const std::vector<Value> * {
    if (auto it = emitted.find(node.ID); it != emitted.end())
      return &it->second;
    if (!visiting.insert(node.ID).second) {
      error = "The graph loops back on itself";
      return nullptr;
    }

    const ShaderNodeInfo &info = GetInfo(node.Type);
    std::vector<Value> in(info.Inputs.size());
    for (size_t i = 0; i < info.Inputs.size(); ++i) {
      if (const ShaderLink *link = FindLinkInto(node.ID, (uint32_t)i)) {
        const ShaderNode *src = FindNode(link->FromNode);
        const std::vector<Value> *outs = src ? emit(*src) : nullptr;
        if (!outs || link->FromPin >= outs->size()) {
          if (error.empty())
            error = "A link points at a missing node";
          return nullptr;
        }
        in[i] = (*outs)[link->FromPin];
      } else {
        const glm::vec4 v = i < node.InputValues.size() ? node.InputValues[i] : glm::vec4(0.0f);
        const int kind = i < info.InputKinds.size() ? info.InputKinds[i] : 1;
        if (kind == 0)
          in[i] = {"IN.UV", 2};
        else if (kind == 4)
          in[i] = {"vec4(" + Lit(v.x) + ", " + Lit(v.y) + ", " + Lit(v.z) + ", " + Lit(v.w) + ")", 4};
        else
          in[i] = {Lit(v.x), 1};
      }
    }

    // The widest input, for the component-wise math.
    int width = 1;
    for (const Value &v : in)
      width = std::max(width, v.Dim);
    auto arg = [&](size_t i) { return Convert(in[i].Expr, in[i].Dim, width); };

    std::string expr;
    int dim = width;
    const std::string var = "n" + std::to_string(node.ID);
    std::vector<Value> outs;
    switch (node.Type) {
    case T::Output: {
      const std::string color = Convert(in[0].Expr, in[0].Dim, 4);
      const std::string alpha = Convert(in[1].Expr, in[1].Dim, 1);
      body << "  vec4 " << var << " = " << color << ";\n";
      body << "  return vec4(" << var << ".rgb, " << var << ".a * " << alpha << ");\n";
      break;
    }
    case T::UV: expr = "IN.UV"; dim = 2; break;
    case T::VertexColor: expr = "IN.Color"; dim = 4; break;
    case T::Time: expr = "IN.Time"; dim = 1; break;
    case T::ScreenPosition: expr = "IN.ScreenPosition"; dim = 2; break;
    case T::WorldPosition: expr = "IN.WorldPosition"; dim = 3; break;
    case T::Normal: expr = "IN.Normal"; dim = 3; break;
    case T::MainTexture: expr = "SampleMainTexture(" + Convert(in[0].Expr, in[0].Dim, 2) + ")"; dim = 4; break;
    case T::Float: expr = Lit(node.Value.x); dim = 1; break;
    case T::Color:
    case T::Vector:
      expr = "vec4(" + Lit(node.Value.x) + ", " + Lit(node.Value.y) + ", " + Lit(node.Value.z) + ", " + Lit(node.Value.w) + ")";
      dim = 4;
      break;
    case T::Add: expr = arg(0) + " + " + arg(1); break;
    case T::Subtract: expr = arg(0) + " - " + arg(1); break;
    case T::Multiply: expr = arg(0) + " * " + arg(1); break;
    case T::Divide: expr = arg(0) + " / " + arg(1); break;
    case T::Power: expr = "pow(" + arg(0) + ", " + arg(1) + ")"; break;
    case T::Minimum: expr = "min(" + arg(0) + ", " + arg(1) + ")"; break;
    case T::Maximum: expr = "max(" + arg(0) + ", " + arg(1) + ")"; break;
    case T::Step: expr = "step(" + arg(0) + ", " + arg(1) + ")"; break;
    case T::Sine: expr = "sin(" + arg(0) + ")"; break;
    case T::Cosine: expr = "cos(" + arg(0) + ")"; break;
    case T::Fract: expr = "fract(" + arg(0) + ")"; break;
    case T::Absolute: expr = "abs(" + arg(0) + ")"; break;
    case T::OneMinus: expr = "(1.0 - " + arg(0) + ")"; break;
    case T::Saturate: expr = "clamp(" + arg(0) + ", 0.0, 1.0)"; break;
    case T::Floor: expr = "floor(" + arg(0) + ")"; break;
    case T::Length: expr = "length(" + in[0].Expr + ")"; dim = 1; break;
    case T::Lerp: expr = "mix(" + arg(0) + ", " + arg(1) + ", " + arg(2) + ")"; break;
    case T::Smoothstep: expr = "smoothstep(" + arg(0) + ", " + arg(1) + ", " + arg(2) + ")"; break;
    case T::Clamp: expr = "clamp(" + arg(0) + ", " + arg(1) + ", " + arg(2) + ")"; break;
    case T::Split: {
      body << "  vec4 " << var << " = " << Convert(in[0].Expr, in[0].Dim, 4) << ";\n";
      for (const char *c : {".x", ".y", ".z", ".w"})
        outs.push_back({var + c, 1});
      break;
    }
    case T::Combine:
      expr = "vec4(" + Convert(in[0].Expr, in[0].Dim, 1) + ", " + Convert(in[1].Expr, in[1].Dim, 1) + ", " +
             Convert(in[2].Expr, in[2].Dim, 1) + ", " + Convert(in[3].Expr, in[3].Dim, 1) + ")";
      dim = 4;
      break;
    default:
      error = std::string("Unknown node type ") + std::to_string((int)node.Type);
      return nullptr;
    }

    if (!expr.empty()) {
      body << "  " << TypeName(dim) << " " << var << " = " << expr << ";\n";
      outs.push_back({var, dim});
    }
    visiting.erase(node.ID);
    return &(emitted[node.ID] = std::move(outs));
  };

  if (!emit(*output))
    return {};

  return "// Generated by the Shader Editor's node graph.\n"
         "vec4 Surface(SurfaceInput IN) {\n" +
         body.str() + "}\n";
}

} // namespace CatEngine
