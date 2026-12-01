#include "cepch.h" // IWYU pragma: keep

#include "Renderer3D.h"

#include "CatEngine/AssetManager/AssetManager.h"
#include "CatEngine/AssetManager/Assets/Shader/ShaderAsset.h"
#include "CatEngine/Renderer/RenderCommand.h"
#include "CatEngine/Renderer/Renderer2D.h"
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
  glm::vec4 Emission;
  glm::vec4 TilingOffset;
  int32_t EntityID;
  float Roughness;
  float Metallic;
  float NormalStrength;
  glm::vec4 MapParams; // x occlusion strength, y 1 if there's a normal map
};
static_assert(sizeof(ObjectData) == 208);

struct GlobalsData {
  float Time;
  float Padding[3];
};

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
  Ref<Texture2D> FlatNormalTexture; // (0.5, 0.5, 1): a normal map that changes nothing
  Ref<UniformBuffer> CameraBuffer;  // binding 0 (shared with 2D: whichever set it last)
  Ref<UniformBuffer> GlobalsBuffer; // binding 1 (u_Time, for custom shaders)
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
  // The built-in lit shader is the Lit Mesh target with the default Surface(): its lighting is
  // the same code a custom lit shader gets.
  s_Data->MeshShader = Shader::CreateFromSource(
      "MeshShader", ShaderAsset::GetVertexSource(ShaderTarget::LitMesh),
      ShaderAsset::BuildFragmentSource(ShaderTarget::LitMesh, ShaderAsset::DefaultCode(ShaderTarget::LitMesh)));
  if (!s_Data->MeshShader || !s_Data->MeshShader->IsValid())
    CE_API_CRITICAL("The built-in mesh shader didn't compile:\n{}",
                    s_Data->MeshShader ? s_Data->MeshShader->GetCompileLog() : std::string("(no shader)"));

  TextureSpecification spec;
  spec.Format = ImageFormat::RGBA8;
  spec.GenerateMips = false;
  s_Data->WhiteTexture = Texture2D::Create(spec);
  uint32_t white = 0xFFFFFFFF;
  s_Data->WhiteTexture->SetData(Buffer(&white, sizeof(uint32_t)));
  s_Data->FlatNormalTexture = Texture2D::Create(spec);
  const uint8_t flat[4] = {128, 128, 255, 255};
  s_Data->FlatNormalTexture->SetData(Buffer(flat, sizeof(flat)));

  s_Data->CameraBuffer = UniformBuffer::Create(sizeof(CameraData), 0);
  s_Data->GlobalsBuffer = UniformBuffer::Create(sizeof(GlobalsData), 1);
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
  GlobalsData globals{Renderer2D::GetTime(), {}};
  s_Data->GlobalsBuffer->SetData(&globals, sizeof(globals));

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

SurfaceMaterial SurfaceMaterial::From(const Material &material) {
  CE_PROFILE_FUNCTION();
  SurfaceMaterial surface;
  surface.Color = material.BaseColor;
  surface.Roughness = material.Roughness;
  surface.Metallic = material.Metallic;
  surface.Emission = material.EmissionColor * material.EmissionStrength;
  surface.TilingOffset = glm::vec4(material.Tiling, material.Offset);
  auto texture = [](AssetHandle handle) -> Ref<Texture2D> {
    if (handle && AssetManager::IsAssetHandleValid(handle) && AssetManager::GetAssetType(handle) == AssetType::Texture2D)
      return AssetManager::GetAsset<Texture2D>(handle);
    return nullptr;
  };
  surface.Texture = texture(material.BaseColorTexture);
  surface.NormalMap = texture(material.NormalMap);
  surface.NormalStrength = material.NormalStrength;
  surface.MetallicRoughnessMap = texture(material.MetallicRoughnessMap);
  surface.OcclusionMap = texture(material.OcclusionMap);
  surface.OcclusionStrength = material.OcclusionStrength;
  surface.EmissionMap = texture(material.EmissionMap);
  // A mesh shader that has compiled (until then, or if it never does, the built-in lit one).
  if (material.Shader && AssetManager::IsAssetHandleValid(material.Shader) &&
      AssetManager::GetAssetType(material.Shader) == AssetType::Shader)
    if (Ref<ShaderAsset> shader = AssetManager::GetAsset<ShaderAsset>(material.Shader); shader && IsMeshTarget(shader->Target))
      surface.Program = shader->GetProgram();
  return surface;
}

SurfaceMaterial SurfaceMaterial::From(const MeshMaterial &imported) {
  SurfaceMaterial surface;
  surface.Color = imported.BaseColor;
  surface.Texture = imported.BaseColorTexture;
  surface.Roughness = imported.Roughness;
  surface.Metallic = imported.Metallic;
  surface.NormalMap = imported.NormalTexture;
  surface.NormalStrength = imported.NormalScale;
  surface.MetallicRoughnessMap = imported.MetallicRoughnessTexture;
  surface.OcclusionMap = imported.OcclusionTexture;
  surface.OcclusionStrength = imported.OcclusionStrength;
  surface.EmissionMap = imported.EmissiveTexture;
  surface.Emission = imported.Emissive;
  return surface;
}

namespace {

void DrawSubMesh(const glm::mat4 &transform, const glm::mat4 &normal, Mesh &mesh, uint32_t index,
                 const SurfaceMaterial &surface, int entityID) {
  const Ref<VertexArray> &array = mesh.GetVertexArray(index);
  if (!array)
    return;
  ObjectData object{};
  object.Model = transform;
  object.NormalMatrix = normal;
  object.Color = surface.Color;
  object.Emission = glm::vec4(surface.Emission, 0.0f);
  object.TilingOffset = surface.TilingOffset;
  object.EntityID = entityID;
  object.Roughness = surface.Roughness;
  object.Metallic = surface.Metallic;
  object.NormalStrength = surface.NormalStrength;
  object.MapParams = glm::vec4(surface.OcclusionStrength, surface.NormalMap ? 1.0f : 0.0f, 0.0f, 0.0f);
  s_Data->ObjectBuffer->SetData(&object, sizeof(object));

  // Texture units: 0 base colour, 1 normal, 2 metallic / roughness, 3 occlusion, 4 emission.
  (surface.Texture ? surface.Texture : s_Data->WhiteTexture)->Bind(0);
  (surface.NormalMap ? surface.NormalMap : s_Data->FlatNormalTexture)->Bind(1);
  (surface.MetallicRoughnessMap ? surface.MetallicRoughnessMap : s_Data->WhiteTexture)->Bind(2);
  (surface.OcclusionMap ? surface.OcclusionMap : s_Data->WhiteTexture)->Bind(3);
  (surface.EmissionMap ? surface.EmissionMap : s_Data->WhiteTexture)->Bind(4);
  const Ref<Shader> &program = surface.Program && surface.Program->IsValid() ? surface.Program : s_Data->MeshShader;
  program->Bind();
  array->Bind();
  const SubMesh &sub = mesh.GetSubMeshes()[index];
  RenderCommand::DrawIndexed(array, sub.IndexCount);
  s_Data->Stats.DrawCalls++;
  s_Data->Stats.Triangles += sub.IndexCount / 3;
}

bool CanDraw(const Ref<Mesh> &mesh) {
  return s_Data && s_Data->InScene && mesh && s_Data->MeshShader && s_Data->MeshShader->IsValid();
}

} // namespace

void Renderer3D::DrawMesh(const glm::mat4 &transform, const Ref<Mesh> &mesh, const std::vector<Ref<Material>> &materials,
                          int entityID) {
  CE_PROFILE_FUNCTION();
  if (!CanDraw(mesh))
    return;
  const glm::mat4 normal = glm::mat4(glm::transpose(glm::inverse(glm::mat3(transform))));
  const auto &submeshes = mesh->GetSubMeshes();
  for (uint32_t i = 0; i < (uint32_t)submeshes.size(); ++i) {
    const SurfaceMaterial surface = i < materials.size() && materials[i]
                                        ? SurfaceMaterial::From(*materials[i])
                                        : SurfaceMaterial::From(mesh->GetMaterials()[submeshes[i].MaterialIndex]);
    DrawSubMesh(transform, normal, *mesh, i, surface, entityID);
  }
}

void Renderer3D::DrawMesh(const glm::mat4 &transform, const Ref<Mesh> &mesh, const SurfaceMaterial &surface, int entityID) {
  CE_PROFILE_FUNCTION();
  if (!CanDraw(mesh))
    return;
  const glm::mat4 normal = glm::mat4(glm::transpose(glm::inverse(glm::mat3(transform))));
  for (uint32_t i = 0; i < (uint32_t)mesh->GetSubMeshes().size(); ++i)
    DrawSubMesh(transform, normal, *mesh, i, surface, entityID);
}

void Renderer3D::DrawMesh(const glm::mat4 &transform, const Ref<Mesh> &mesh, const std::vector<SurfaceMaterial> &surfaces,
                          int entityID) {
  CE_PROFILE_FUNCTION();
  if (!CanDraw(mesh))
    return;
  const glm::mat4 normal = glm::mat4(glm::transpose(glm::inverse(glm::mat3(transform))));
  const auto &submeshes = mesh->GetSubMeshes();
  for (uint32_t i = 0; i < (uint32_t)submeshes.size(); ++i)
    DrawSubMesh(transform, normal, *mesh, i,
                i < surfaces.size() ? surfaces[i] : SurfaceMaterial::From(mesh->GetMaterials()[submeshes[i].MaterialIndex]),
                entityID);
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
