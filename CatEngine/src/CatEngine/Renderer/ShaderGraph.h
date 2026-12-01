#pragma once

#include <glm/glm.hpp>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// A node graph that generates a sprite shader's Surface() function (the Shader Editor's node
// mode). Values are float, vec2, vec3 or vec4. Math nodes take the widest of their inputs and
// widen the others to it (a float is splatted: 0.5 -> vec4(0.5)), as Unity's Shader Graph does.
// The graph ends in the single Output node: its Color, with its alpha times Alpha, is the pixel.
// ---------------------------------------------------------------------------------------------
enum class ShaderNodeType : uint16_t {
  Output = 0,
  // Inputs
  UV, VertexColor, Time, ScreenPosition,
  // Textures
  MainTexture,
  // Constants
  Float, Color, Vector,
  // Math (two inputs)
  Add, Subtract, Multiply, Divide, Power, Minimum, Maximum, Step,
  // Math (one input)
  Sine, Cosine, Fract, Absolute, OneMinus, Saturate, Length, Floor,
  // Math (three inputs)
  Lerp, Smoothstep, Clamp,
  // Channels
  Split, Combine,
  // Inputs (meshes; zero on sprites)
  WorldPosition, Normal,
  // The numbers are saved in .catshader files: add new types just above Count.
  Count
};

struct ShaderNodeInfo {
  ShaderNodeType Type;
  const char *Name;
  const char *Category;
  std::vector<const char *> Inputs;
  std::vector<const char *> Outputs;
  // Per input, while it's unconnected: 1 = a float field, 4 = a colour field, 0 = the sprite's UV.
  std::vector<int> InputKinds;
  std::vector<glm::vec4> Defaults; // per input, the starting value of that field
  const char *Tooltip = "";
};

struct ShaderNode {
  uint32_t ID = 0;
  ShaderNodeType Type = ShaderNodeType::Float;
  glm::vec2 Position{0.0f};
  glm::vec4 Value{0.0f};             // Float / Color / Vector constants
  std::vector<glm::vec4> InputValues; // the value of each input while it's unconnected
};

struct ShaderLink {
  uint32_t FromNode = 0, FromPin = 0; // an output
  uint32_t ToNode = 0, ToPin = 0;     // an input (each input takes one link)
};

class ShaderGraph {
public:
  static const ShaderNodeInfo &GetInfo(ShaderNodeType type);
  static const std::vector<ShaderNodeInfo> &GetAllInfo();

  // A graph with an Output fed by the sprite's texture times its colour (the default shader).
  static ShaderGraph CreateDefault();

  ShaderNode &AddNode(ShaderNodeType type, const glm::vec2 &position);
  void RemoveNode(uint32_t id); // and its links; the Output node stays
  ShaderNode *FindNode(uint32_t id);
  const ShaderNode *FindNode(uint32_t id) const;
  const ShaderNode *GetOutputNode() const;

  // Connects output `fromPin` of `from` to input `toPin` of `to`, replacing what fed that input.
  // False if it would make a cycle or the pins don't exist.
  bool Connect(uint32_t from, uint32_t fromPin, uint32_t to, uint32_t toPin);
  void Disconnect(uint32_t to, uint32_t toPin);
  const ShaderLink *FindLinkInto(uint32_t to, uint32_t toPin) const;

  // The Surface() function this graph describes, or an empty string and `error`.
  std::string GenerateSurfaceCode(std::string &error) const;

  std::vector<ShaderNode> &GetNodes() { return m_Nodes; }
  const std::vector<ShaderNode> &GetNodes() const { return m_Nodes; }
  std::vector<ShaderLink> &GetLinks() { return m_Links; }
  const std::vector<ShaderLink> &GetLinks() const { return m_Links; }

  uint32_t GetNextID() const { return m_NextID; }
  void SetNextID(uint32_t id) { m_NextID = id; }

private:
  bool Reaches(uint32_t from, uint32_t target) const; // is `target` upstream of `from`?

private:
  std::vector<ShaderNode> m_Nodes;
  std::vector<ShaderLink> m_Links;
  uint32_t m_NextID = 1;
};

} // namespace CatEngine
