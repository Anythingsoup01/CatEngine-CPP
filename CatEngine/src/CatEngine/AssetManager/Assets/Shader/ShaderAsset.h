#pragma once

#include "CatEngine/AssetManager/Asset.h"
#include "CatEngine/Renderer/Shader.h"
#include "CatEngine/Renderer/ShaderGraph.h"

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// A custom shader (.catshader), written as code or built from nodes in the Shader Editor.
// Either way it comes down to one function the engine wraps into a full shader:
//
//   vec4 Surface(SurfaceInput IN)   // the pixel's colour; alpha 0 is discarded
//
//   struct SurfaceInput {
//     vec2  UV;              // texture coordinates (tiling / offset applied)
//     vec4  Color;           // the Sprite Renderer's Color, or the material's Base Color
//     float Time;            // seconds since start-up
//     vec2  ScreenPosition;  // gl_FragCoord.xy, in pixels
//     vec3  WorldPosition;   // meshes only (0 for sprites)
//     vec3  Normal;          // meshes only: the world-space normal, with the material's normal
//                            // map applied (0 for sprites)
//   };
//   vec4 SampleMainTexture(vec2 uv); // the sprite's texture / the material's Base Color texture
//
// Its Target says what it shades:
//   Sprite      sprites (Sprite Renderer > Shader); the built-in sprite vertex stage, so they
//               still batch and pick
//   Lit Mesh    meshes, through a Material: Surface() gives the albedo, the engine lights it
//               (the scene's lights, the material's roughness / metallic / emission and its
//               normal, metallic-roughness, occlusion and emission maps)
//   Unlit Mesh  meshes, through a Material: Surface() is the final colour
// ---------------------------------------------------------------------------------------------
enum class ShaderTarget : uint8_t { Sprite = 0, LitMesh, UnlitMesh };
const char *ShaderTargetName(ShaderTarget target);
inline bool IsMeshTarget(ShaderTarget target) { return target != ShaderTarget::Sprite; }

enum class ShaderAuthoring : uint8_t { Code = 0, Nodes };

class ShaderAsset : public Asset {
public:
  static AssetType GetStaticType() { return AssetType::Shader; }
  AssetType GetType() const override { return GetStaticType(); }

  ShaderAuthoring Mode = ShaderAuthoring::Code;
  ShaderTarget Target = ShaderTarget::Sprite;
  std::string Code = DefaultCode(); // code mode: Surface() and any helpers it uses
  ShaderGraph Graph = ShaderGraph::CreateDefault();

  // Builds the program from the current mode's source. On failure the previous program is
  // kept (so sprites don't flicker to nothing while it's being edited) and GetErrors() says why.
  bool Compile();
  // The last program that compiled (null until one does).
  const Ref<Shader> &GetProgram() const { return m_Program; }
  const std::string &GetErrors() const { return m_Errors; }
  bool HasErrors() const { return !m_Errors.empty(); }
  // Bumped by every successful Compile, so users can tell a rebuilt program from the old one.
  uint32_t GetProgramVersion() const { return m_ProgramVersion; }

  // The Surface() source for the current mode (generated for nodes), or empty and `error`.
  std::string GetSurfaceCode(std::string &error) const;
  // The whole program's GLSL, exactly as Compile() compiles it (a game's build compiles the same
  // text ahead of time). False, and `error`, when the node graph doesn't make code.
  bool GetSources(std::string &vertex, std::string &fragment, std::string &error) const;

  static const char *DefaultCode(ShaderTarget target = ShaderTarget::Sprite);
  // The full fragment stage around a Surface() function. Its line numbers start at 1 at the
  // first line of `surface`, so compiler errors point into the user's code.
  static std::string BuildFragmentSource(ShaderTarget target, const std::string &surface);
  // What BuildFragmentSource puts around Surface(): the prefix ends with `#line 1`, so the
  // surface code's line numbers are its own (in compile errors, and for the Shader Editor's
  // language server, which sees prefix + code + suffix).
  static void GetSurfaceWrapper(ShaderTarget target, std::string &prefix, std::string &suffix);
  // The vertex stage for a target (the built-in sprite or mesh one).
  static const std::string &GetVertexSource(ShaderTarget target);

private:
  Ref<Shader> m_Program;
  std::string m_Errors;
  uint32_t m_ProgramVersion = 0;
};

class ShaderSerializer {
public:
  static bool Serialize(const std::filesystem::path &path, const ShaderAsset &shader);
  static bool Deserialize(const std::filesystem::path &path, ShaderAsset &shader);
};

// Writes a new <name>.catshader (the default shader for `target`) into `dir` and imports it.
AssetHandle CreateNewShader(const std::filesystem::path &dir, const std::string &name,
                            ShaderTarget target = ShaderTarget::Sprite);

} // namespace CatEngine
