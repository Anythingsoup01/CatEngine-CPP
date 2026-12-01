#include "cepch.h" // IWYU pragma: keep

#include "Renderer3D.h"

#include "CatEngine/Renderer/RenderCommand.h"
#include "CatEngine/Renderer/Shader.h"
#include "CatEngine/Renderer/UniformBuffer.h"

namespace CatEngine {

namespace {

// std140 layouts of MeshShader's blocks.
struct CameraData {
  glm::mat4 ViewProjection;
};

struct ObjectData {
  glm::mat4 Model;
  glm::mat4 NormalMatrix;
  glm::vec4 Color;
  int32_t EntityID;
  float Roughness;
  float Metallic;
  float Tiling;
};
static_assert(sizeof(ObjectData) == 160);

struct PointLightData {
  glm::vec4 PositionRange;
  glm::vec4 ColorIntensity;
};

struct LightingData {
  glm::vec4 CameraPosition;
  glm::vec4 Ambient;
  glm::vec4 LightDirection;
  glm::vec4 LightColor;
  glm::ivec4 LightCounts;
  PointLightData PointLights[LightEnvironment::kMaxPointLights];
};
static_assert(sizeof(LightingData) == 80 + 32 * LightEnvironment::kMaxPointLights);

struct Renderer3DData {
  Ref<Shader> MeshShader;
  Ref<Texture2D> WhiteTexture;
  Ref<UniformBuffer> CameraBuffer;  // binding 0 (shared with 2D: whichever set it last)
  Ref<UniformBuffer> ObjectBuffer;  // binding 3
  Ref<UniformBuffer> LightingBuffer; // binding 4
  bool InScene = false;
  Renderer3D::Statistics Stats;
};

Renderer3DData *s_Data = nullptr;

} // namespace

LightEnvironment LightEnvironment::Default() {
  LightEnvironment env;
  env.Directional = DirectionalLight{glm::normalize(glm::vec3(-0.45f, -1.0f, -0.6f)), glm::vec3(1.0f), 0.95f};
  return env;
}

void Renderer3D::Init() {
  CE_PROFILE_FUNCTION();
  s_Data = new Renderer3DData();
  s_Data->MeshShader = Shader::Create("MeshShader", "Resources/Shader/3D/MeshShader.vert", "Resources/Shader/3D/MeshShader.frag");

  TextureSpecification spec;
  spec.Format = ImageFormat::RGBA8;
  spec.GenerateMips = false;
  s_Data->WhiteTexture = Texture2D::Create(spec);
  uint32_t white = 0xFFFFFFFF;
  s_Data->WhiteTexture->SetData(Buffer(&white, sizeof(uint32_t)));

  s_Data->CameraBuffer = UniformBuffer::Create(sizeof(CameraData), 0);
  s_Data->ObjectBuffer = UniformBuffer::Create(sizeof(ObjectData), 3);
  s_Data->LightingBuffer = UniformBuffer::Create(sizeof(LightingData), 4);
}

void Renderer3D::Shutdown() {
  CE_PROFILE_FUNCTION();
  MeshLibrary::Shutdown();
  delete s_Data;
  s_Data = nullptr;
}

void Renderer3D::BeginScene(const glm::mat4 &viewProjection, const glm::vec3 &cameraPosition,
                            const LightEnvironment &lights) {
  CE_PROFILE_FUNCTION();
  if (!s_Data)
    return;
  s_Data->InScene = true;

  CameraData camera{viewProjection};
  s_Data->CameraBuffer->SetData(&camera, sizeof(camera));

  LightingData lighting{};
  lighting.CameraPosition = glm::vec4(cameraPosition, 1.0f);
  lighting.Ambient = glm::vec4(lights.Ambient, 1.0f);
  if (lights.Directional) {
    const float len = glm::length(lights.Directional->Direction);
    lighting.LightDirection = glm::vec4(len > 1e-6f ? lights.Directional->Direction / len : glm::vec3(0, -1, 0), 1.0f);
    lighting.LightColor = glm::vec4(lights.Directional->Color * lights.Directional->Intensity, 1.0f);
  }
  const uint32_t points = std::min<uint32_t>((uint32_t)lights.PointLights.size(), LightEnvironment::kMaxPointLights);
  lighting.LightCounts.x = (int)points;
  for (uint32_t i = 0; i < points; ++i) {
    const PointLight &p = lights.PointLights[i];
    lighting.PointLights[i] = {glm::vec4(p.Position, p.Range), glm::vec4(p.Color * p.Intensity, 1.0f)};
  }
  s_Data->LightingBuffer->SetData(&lighting, sizeof(lighting));

  RenderCommand::ClearDepth();
  RenderCommand::SetDepthTest(true);
  RenderCommand::SetDepthWrite(true);
}

void Renderer3D::DrawMesh(const glm::mat4 &transform, const Ref<Mesh> &mesh, const MeshMaterialOverride &material,
                          int entityID) {
  CE_PROFILE_FUNCTION();
  if (!s_Data || !s_Data->InScene || !mesh || !s_Data->MeshShader || !s_Data->MeshShader->IsValid())
    return;
  const glm::mat4 normal = glm::mat4(glm::transpose(glm::inverse(glm::mat3(transform))));
  const auto &submeshes = mesh->GetSubMeshes();
  const auto &materials = mesh->GetMaterials();
  for (uint32_t i = 0; i < (uint32_t)submeshes.size(); ++i) {
    const Ref<VertexArray> &array = mesh->GetVertexArray(i);
    if (!array)
      continue;
    const MeshMaterial &own = materials[submeshes[i].MaterialIndex];
    ObjectData object{};
    object.Model = transform;
    object.NormalMatrix = normal;
    object.Color = material.Color * own.BaseColor;
    object.EntityID = entityID;
    object.Roughness = material.Roughness.value_or(own.Roughness);
    object.Metallic = material.Metallic.value_or(own.Metallic);
    object.Tiling = material.Tiling;
    s_Data->ObjectBuffer->SetData(&object, sizeof(object));

    const Ref<Texture2D> &texture = material.Texture ? material.Texture
                                    : own.BaseColorTexture ? own.BaseColorTexture
                                                           : s_Data->WhiteTexture;
    texture->Bind(0);
    s_Data->MeshShader->Bind();
    array->Bind();
    RenderCommand::DrawIndexed(array, submeshes[i].IndexCount);
    s_Data->Stats.DrawCalls++;
    s_Data->Stats.Triangles += submeshes[i].IndexCount / 3;
  }
}

void Renderer3D::EndScene() {
  CE_PROFILE_FUNCTION();
  if (!s_Data || !s_Data->InScene)
    return;
  s_Data->InScene = false;
  // Back to what the 2D pass expects: no depth test (sprites draw in order, over the meshes).
  RenderCommand::SetDepthTest(false);
}

void Renderer3D::ResetStats() {
  if (s_Data)
    s_Data->Stats = {};
}

Renderer3D::Statistics Renderer3D::GetStats() { return s_Data ? s_Data->Stats : Statistics{}; }

} // namespace CatEngine
