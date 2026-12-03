#pragma once

#include "CatEngine/Renderer/Material.h"
#include "CatEngine/Renderer/Mesh.h"
#include "CatEngine/Renderer/Shader.h"

#include <glm/glm.hpp>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// Renderer3D: lit meshes, depth-tested, drawn before the 2D pass in the same target (sprites and
// UI then draw over them, as before). Each submesh draws with its Material: the built-in lit
// shader, or a custom Lit / Unlit Mesh shader.
//
//   Renderer3D::BeginScene(viewProjection, cameraPosition, lights);
//   Renderer3D::DrawMesh(transform, mesh, materials, entityID);
//   Renderer3D::EndScene();
//
// Every mesh writes its entity ID too, so viewport picking works on meshes.
//
// Shadows: the draws are kept until EndScene, which first renders their depth as the
// directional light sees them (a shadow map fitted around everything drawn), then draws them
// lit, darkening what the light can't reach (filtered, so the edges are soft).
// ---------------------------------------------------------------------------------------------

struct DirectionalLight {
  glm::vec3 Direction{0.0f, -1.0f, 0.0f}; // where it shines
  glm::vec3 Color{1.0f};
  float Intensity = 1.0f;
  bool CastShadows = true;     // (lit meshes onto lit meshes: see Renderer3D)
  float ShadowStrength = 1.0f; // 0 none .. 1 only ambient in shadow
};

// A point light, or a spot light: one with a cone (Spot), shining along Direction.
struct PointLight {
  glm::vec3 Position{0.0f};
  glm::vec3 Color{1.0f};
  float Intensity = 1.0f;
  float Range = 10.0f;
  bool Spot = false;
  glm::vec3 Direction{0.0f, 0.0f, -1.0f};
  float InnerAngle = 30.0f, OuterAngle = 45.0f; // the cone's full angles, degrees: full light inside the inner
};

struct LightEnvironment {
  static constexpr uint32_t kMaxPointLights = 16;

  glm::vec3 Ambient{0.18f, 0.19f, 0.22f};
  std::optional<DirectionalLight> Directional;
  std::vector<PointLight> PointLights; // the first kMaxPointLights are used

  // What a scene without lights is shown with: a light over the viewer's shoulder.
  static LightEnvironment Default();
};

// A surface ready to draw: a Material (or a mesh's imported material) with its assets resolved.
struct SurfaceMaterial {
  Ref<Shader> Program;    // a custom Lit / Unlit Mesh shader's program; null: the built-in lit
  glm::vec4 Color{1.0f};
  Ref<Texture2D> Texture; // the base colour map (null: white)
  float Roughness = 0.5f;
  float Metallic = 0.0f;
  glm::vec3 Emission{0.0f};
  glm::vec4 TilingOffset{1.0f, 1.0f, 0.0f, 0.0f};
  // The other maps (null: none; see Material). Bound to texture units 1..4.
  Ref<Texture2D> NormalMap;
  float NormalStrength = 1.0f;
  Ref<Texture2D> MetallicRoughnessMap;
  Ref<Texture2D> OcclusionMap;
  float OcclusionStrength = 1.0f;
  Ref<Texture2D> EmissionMap;
  bool CastsShadow = true; // (overlays and highlights don't)

  static SurfaceMaterial From(const Material &material);
  static SurfaceMaterial From(const MeshMaterial &imported);
};

class Renderer3D {
public:
  // Its built-in shaders' GLSL, exactly as it compiles it: {name, vertex, fragment}.
  struct ShaderSource {
    std::string Name, Vertex, Fragment;
  };
  static std::vector<ShaderSource> GetShaderSources();

  static void Init();
  static void Shutdown();

  // Clears the target's depth and turns depth testing on until EndScene.
  static void BeginScene(const glm::mat4 &viewProjection, const glm::vec3 &cameraPosition,
                         const LightEnvironment &lights);
  // One material per submesh; a missing or empty one uses the mesh's own (imported) material.
  // `lod`: the mesh's level of detail to draw (see Mesh: the nearest built so far);
  // `castShadows`: false leaves it out of the shadow map.
  static void DrawMesh(const glm::mat4 &transform, const Ref<Mesh> &mesh,
                       const std::vector<Ref<Material>> &materials = {}, int entityID = -1, uint32_t lod = 0,
                       bool castShadows = true);
  // Every submesh with the same surface (previews).
  static void DrawMesh(const glm::mat4 &transform, const Ref<Mesh> &mesh, const SurfaceMaterial &surface,
                       int entityID = -1);
  // A surface per submesh (tools that recolour parts of a mesh). Missing ones: the mesh's own.
  static void DrawMesh(const glm::mat4 &transform, const Ref<Mesh> &mesh, const std::vector<SurfaceMaterial> &surfaces,
                       int entityID = -1);
  static void EndScene();

  struct Statistics {
    uint32_t DrawCalls = 0;
    uint32_t Triangles = 0;
  };
  static void ResetStats();
  // The shadow map's size (texels a side; 0: shadows off everywhere).
  static void SetShadowResolution(uint32_t size);
  // How far from the camera directional shadows reach (the shadow map covers what the camera
  // sees up to there, so its detail doesn't depend on how big the scene is).
  static void SetShadowDistance(float distance);
  // How blurred shadows' edges are, in shadow-map texels: 0 crisp (still smooth, not stepped).
  static void SetShadowSoftness(float texels);
  static Statistics GetStats();
};

} // namespace CatEngine
