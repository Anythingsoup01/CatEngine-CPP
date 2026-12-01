#pragma once

#include "CatEngine/AssetManager/Asset.h"
#include "CatEngine/Renderer/Shader.h"
#include "CatEngine/Renderer/ShaderGraph.h"

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// A custom sprite shader (.catshader), written as code or built from nodes in the Shader
// Editor. Either way it comes down to one function the engine wraps into a full shader:
//
//   vec4 Surface(SurfaceInput IN)   // returns the pixel's colour; alpha 0 is discarded
//
//   struct SurfaceInput {
//     vec2  UV;              // texture coordinates (tiling applied)
//     vec4  Color;           // the Sprite Renderer's Color
//     float Time;            // seconds since start-up
//     vec2  ScreenPosition;  // gl_FragCoord.xy, in pixels
//   };
//   vec4 SampleMainTexture(vec2 uv); // the sprite's texture (white when it has none)
//
// The wrapper uses the built-in sprite shader's vertex stage, so custom-shaded sprites still
// batch, pick (entity IDs) and take their textures the same way.
//
// NOTE(3D): this is the 2D (sprite) surface only. When 3D rendering starts, a shader asset will
// need a target (Sprite / Lit / Unlit mesh), more inputs (normals, world position, lights) and
// the Shader Editor's preview a choice of mesh (quad, cube, sphere, a project mesh). The preview
// already has a disabled "Preview Mesh" field waiting for it.
// ---------------------------------------------------------------------------------------------
enum class ShaderAuthoring : uint8_t { Code = 0, Nodes };

class ShaderAsset : public Asset {
public:
  static AssetType GetStaticType() { return AssetType::Shader; }
  AssetType GetType() const override { return GetStaticType(); }

  ShaderAuthoring Mode = ShaderAuthoring::Code;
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

  static const char *DefaultCode();
  // The full fragment stage around a Surface() function. Its line numbers start at 1 at the
  // first line of `surface`, so compiler errors point into the user's code.
  static std::string BuildFragmentSource(const std::string &surface);
  // What BuildFragmentSource puts around Surface(): the prefix ends with `#line 1`, so the
  // surface code's line numbers are its own (in compile errors, and for the Shader Editor's
  // language server, which sees prefix + code + suffix).
  static void GetSurfaceWrapper(std::string &prefix, std::string &suffix);
  static const std::string &GetVertexSource(); // the built-in sprite vertex stage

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

// Writes a new <name>.catshader (the default sprite shader) into `dir` and imports it.
AssetHandle CreateNewShader(const std::filesystem::path &dir, const std::string &name);

} // namespace CatEngine
