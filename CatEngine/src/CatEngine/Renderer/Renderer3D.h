#pragma once

#include "CatEngine/Renderer/Mesh.h"

#include <glm/glm.hpp>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// Renderer3D: lit meshes, depth-tested, drawn before the 2D pass in the same target (sprites and
// UI then draw over them, as before).
//
//   Renderer3D::BeginScene(viewProjection, cameraPosition, lights);
//   Renderer3D::DrawMesh(transform, mesh, material, entityID);
//   Renderer3D::EndScene();
//
// Every mesh writes its entity ID too, so viewport picking works on meshes.
// ---------------------------------------------------------------------------------------------

struct DirectionalLight {
  glm::vec3 Direction{0.0f, -1.0f, 0.0f}; // where it shines
  glm::vec3 Color{1.0f};
  float Intensity = 1.0f;
};

struct PointLight {
  glm::vec3 Position{0.0f};
  glm::vec3 Color{1.0f};
  float Intensity = 1.0f;
  float Range = 10.0f;
};

struct LightEnvironment {
  static constexpr uint32_t kMaxPointLights = 16;

  glm::vec3 Ambient{0.18f, 0.19f, 0.22f};
  std::optional<DirectionalLight> Directional;
  std::vector<PointLight> PointLights; // the first kMaxPointLights are used

  // What a scene without lights is shown with: a light over the viewer's shoulder.
  static LightEnvironment Default();
};

// How one mesh is drawn. Color multiplies the mesh's own material colour; a Texture replaces the
// mesh's own (null: the mesh's, or white).
struct MeshMaterialOverride {
  glm::vec4 Color{1.0f};
  Ref<Texture2D> Texture;
  float Tiling = 1.0f;
  std::optional<float> Roughness; // unset: the mesh material's
  std::optional<float> Metallic;
};

class Renderer3D {
public:
  static void Init();
  static void Shutdown();

  // Clears the target's depth and turns depth testing on until EndScene.
  static void BeginScene(const glm::mat4 &viewProjection, const glm::vec3 &cameraPosition,
                         const LightEnvironment &lights);
  static void DrawMesh(const glm::mat4 &transform, const Ref<Mesh> &mesh,
                       const MeshMaterialOverride &material = {}, int entityID = -1);
  static void EndScene();

  struct Statistics {
    uint32_t DrawCalls = 0;
    uint32_t Triangles = 0;
  };
  static void ResetStats();
  static Statistics GetStats();
};

} // namespace CatEngine
