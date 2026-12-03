#include "cepch.h" // IWYU pragma: keep

#include "Renderer3D.h"

#include <glm/gtc/matrix_transform.hpp>

#include "CatEngine/AssetManager/AssetManager.h"
#include "CatEngine/AssetManager/Assets/Shader/ShaderAsset.h"
#include "CatEngine/Renderer/RenderCommand.h"
#include "CatEngine/Renderer/Framebuffer.h"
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
  glm::vec4 ColorIntensity; // w: a spot's inner cone (cosine of half its angle)
  glm::vec4 SpotDirection;  // xyz: where a spot shines; w: its outer cone (cosine), -2 for a point light
};

struct LightingData {
  glm::vec4 CameraPosition;
  glm::vec4 Ambient;
  glm::vec4 LightDirection;
  glm::vec4 LightColor;    // w: shadow softness (texels)
  glm::ivec4 LightCounts;
  PointLightData PointLights[LightEnvironment::kMaxPointLights];
  glm::mat4 ShadowMatrix;  // world -> the shadow map's clip space
  glm::vec4 ShadowParams;  // x 1 if there are shadows, y texel size (uv), z strength, w depth bias
};
static_assert(sizeof(LightingData) == 80 + 48 * LightEnvironment::kMaxPointLights + 80);

// The shadow pass: depth as the light sees it, packed into RGBA8 (so any backend can render and
// sample it like a colour target).
const char *kShadowVertex = R"(#version 450 core
layout(location = 0) in vec3 a_Position;
layout(location = 1) in vec3 a_Normal;
layout(location = 2) in vec2 a_TexCoord;
layout(std140, binding = 0) uniform Camera { mat4 u_ViewProjection; };
layout(std140, binding = 3) uniform Object {
  mat4 u_Model;
  mat4 u_NormalMatrix;
  vec4 u_Color;
  vec4 u_Emission;
  vec4 u_TilingOffset;
  int u_EntityID;
  float u_Roughness;
  float u_Metallic;
  float u_NormalStrength;
  vec4 u_MapParams;
};
layout(location = 0) out float v_Depth;
void main() {
  gl_Position = u_ViewProjection * (u_Model * vec4(a_Position, 1.0));
  v_Depth = gl_Position.z * 0.5 + 0.5; // (orthographic: w is 1)
}
)";
const char *kShadowFragment = R"(#version 450 core
layout(location = 0) in float v_Depth;
layout(location = 0) out vec4 o_Color;
void main() {
  // 24 bits over RGB; alpha stays 1 (blending is on, and would mix it with what's there).
  float d = clamp(v_Depth, 0.0, 1.0);
  vec3 enc = fract(vec3(1.0, 255.0, 65025.0) * d);
  enc -= enc.yzz * vec3(1.0 / 255.0, 1.0 / 255.0, 0.0);
  o_Color = vec4(enc, 1.0);
}
)";

// A draw kept until EndScene (for the shadow pass first).
struct QueuedDraw {
  glm::mat4 Transform, Normal;
  Ref<Mesh> Geometry;
  uint32_t SubMesh;
  SurfaceMaterial Surface;
  int EntityID;
  uint32_t Lod;
};

struct Renderer3DData {
  Ref<Shader> MeshShader;
  Ref<Texture2D> WhiteTexture;
  Ref<Texture2D> FlatNormalTexture; // (0.5, 0.5, 1): a normal map that changes nothing
  Ref<UniformBuffer> CameraBuffer;  // binding 0 (shared with 2D: whichever set it last)
  Ref<UniformBuffer> GlobalsBuffer; // binding 1 (u_Time, for custom shaders)
  Ref<UniformBuffer> ObjectBuffer;  // binding 3
  Ref<UniformBuffer> LightingBuffer; // binding 4
  bool InScene = false;

  // This scene's draws and lights (drawn at EndScene).
  std::vector<QueuedDraw> Queue;
  CameraData Camera{};
  LightingData Lighting{};
  bool Shadows = false;
  float ShadowStrength = 1.0f;
  // The shadow map (texture unit 5).
  Ref<Shader> ShadowShader;
  Ref<Framebuffer> ShadowMap;
  uint32_t ShadowResolution = 4096;
  float ShadowDistance = 40.0f;
  float ShadowSoftness = 0.5f;
  Renderer3D::Statistics Stats;
};

Renderer3DData *s_Data = nullptr;

} // namespace

LightEnvironment LightEnvironment::Default() {
  LightEnvironment env;
  env.Directional = DirectionalLight{glm::normalize(glm::vec3(-0.45f, -1.0f, -0.6f)), glm::vec3(1.0f), 0.95f};
  return env;
}

std::vector<Renderer3D::ShaderSource> Renderer3D::GetShaderSources() {
  // The built-in lit shader is the Lit Mesh target with the default Surface(): its lighting is
  // the same code a custom lit shader gets.
  return {
      {"MeshShader", ShaderAsset::GetVertexSource(ShaderTarget::LitMesh),
       ShaderAsset::BuildFragmentSource(ShaderTarget::LitMesh, ShaderAsset::DefaultCode(ShaderTarget::LitMesh))},
      {"ShadowShader", kShadowVertex, kShadowFragment},
  };
}

void Renderer3D::Init() {
  CE_PROFILE_FUNCTION();
  s_Data = new Renderer3DData();
  const std::vector<ShaderSource> shaders = GetShaderSources();
  s_Data->MeshShader = Shader::CreateFromSource(shaders[0].Name, shaders[0].Vertex, shaders[0].Fragment);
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

  s_Data->ShadowShader = Shader::CreateFromSource(shaders[1].Name, shaders[1].Vertex, shaders[1].Fragment);
  if (!s_Data->ShadowShader || !s_Data->ShadowShader->IsValid()) {
    CE_API_ERROR("The shadow shader didn't compile (shadows are off):\n{}",
                 s_Data->ShadowShader ? s_Data->ShadowShader->GetCompileLog() : std::string("(no shader)"));
    s_Data->ShadowShader = nullptr;
  }
}

void Renderer3D::SetShadowDistance(float distance) {
  if (s_Data)
    s_Data->ShadowDistance = std::max(distance, 0.1f);
}

void Renderer3D::SetShadowSoftness(float texels) {
  if (s_Data)
    s_Data->ShadowSoftness = std::clamp(texels, 0.0f, 4.0f);
}

void Renderer3D::SetShadowResolution(uint32_t size) {
  if (!s_Data || s_Data->ShadowResolution == size)
    return;
  s_Data->ShadowResolution = size;
  s_Data->ShadowMap = nullptr; // remade at the next scene with shadows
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

  s_Data->Queue.clear();
  s_Data->Camera = CameraData{viewProjection};
  s_Data->CameraBuffer->SetData(&s_Data->Camera, sizeof(CameraData));
  GlobalsData globals{Renderer2D::GetTime(), {}};
  s_Data->GlobalsBuffer->SetData(&globals, sizeof(globals));

  LightingData &lighting = s_Data->Lighting;
  lighting = {};
  lighting.CameraPosition = glm::vec4(cameraPosition, 1.0f);
  lighting.Ambient = glm::vec4(lights.Ambient, 1.0f);
  if (lights.Directional) {
    const float len = glm::length(lights.Directional->Direction);
    lighting.LightDirection = glm::vec4(len > 1e-6f ? lights.Directional->Direction / len : glm::vec3(0, -1, 0), 1.0f);
    lighting.LightColor = glm::vec4(lights.Directional->Color * lights.Directional->Intensity, s_Data->ShadowSoftness);
  }
  s_Data->Shadows = lights.Directional && lights.Directional->CastShadows && lights.Directional->ShadowStrength > 0.0f &&
                    lights.Directional->Intensity > 0.0f && s_Data->ShadowShader && s_Data->ShadowResolution > 0;
  s_Data->ShadowStrength = lights.Directional ? glm::clamp(lights.Directional->ShadowStrength, 0.0f, 1.0f) : 0.0f;
  const uint32_t points = std::min<uint32_t>((uint32_t)lights.PointLights.size(), LightEnvironment::kMaxPointLights);
  lighting.LightCounts.x = (int)points;
  for (uint32_t i = 0; i < points; ++i) {
    const PointLight &p = lights.PointLights[i];
    float inner = 1.0f, outer = -2.0f; // (a point light)
    if (p.Spot) {
      const float outerAngle = glm::clamp(p.OuterAngle, 1.0f, 179.0f);
      outer = std::cos(glm::radians(outerAngle * 0.5f));
      inner = std::max(std::cos(glm::radians(glm::clamp(p.InnerAngle, 0.0f, outerAngle) * 0.5f)), outer + 1e-4f);
    }
    const glm::vec3 direction = glm::length(p.Direction) > 0.0f ? glm::normalize(p.Direction) : glm::vec3(0.0f, 0.0f, -1.0f);
    lighting.PointLights[i] = {glm::vec4(p.Position, p.Range), glm::vec4(p.Color * p.Intensity, inner),
                               glm::vec4(direction, outer)};
  }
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

void Queue(const glm::mat4 &transform, const glm::mat4 &normal, const Ref<Mesh> &mesh, uint32_t index,
           const SurfaceMaterial &surface, int entityID, uint32_t lod = 0) {
  s_Data->Queue.push_back({transform, normal, mesh, index, surface, entityID, lod});
}

void DrawSubMesh(const glm::mat4 &transform, const glm::mat4 &normal, Mesh &mesh, uint32_t index,
                 const SurfaceMaterial &surface, int entityID, uint32_t lod) {
  const Ref<VertexArray> &array = mesh.GetVertexArray(index, lod);
  if (!array || !array->GetIndexBuffer())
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
  // (5: the shadow map, bound for the whole pass)
  const Ref<Shader> &program = surface.Program && surface.Program->IsValid() ? surface.Program : s_Data->MeshShader;
  program->Bind();
  array->Bind();
  const uint32_t count = array->GetIndexBuffer()->GetCount(); // (the level's)
  RenderCommand::DrawIndexed(array, count);
  s_Data->Stats.DrawCalls++;
  s_Data->Stats.Triangles += count / 3;
}

bool CanDraw(const Ref<Mesh> &mesh) {
  return s_Data && s_Data->InScene && mesh && s_Data->MeshShader && s_Data->MeshShader->IsValid();
}

} // namespace

void Renderer3D::DrawMesh(const glm::mat4 &transform, const Ref<Mesh> &mesh, const std::vector<Ref<Material>> &materials,
                          int entityID, uint32_t lod, bool castShadows) {
  CE_PROFILE_FUNCTION();
  if (!CanDraw(mesh))
    return;
  const glm::mat4 normal = glm::mat4(glm::transpose(glm::inverse(glm::mat3(transform))));
  const auto &submeshes = mesh->GetSubMeshes();
  for (uint32_t i = 0; i < (uint32_t)submeshes.size(); ++i) {
    SurfaceMaterial surface = i < materials.size() && materials[i]
                                  ? SurfaceMaterial::From(*materials[i])
                                  : SurfaceMaterial::From(mesh->GetMaterials()[submeshes[i].MaterialIndex]);
    surface.CastsShadow &= castShadows;
    Queue(transform, normal, mesh, i, surface, entityID, lod);
  }
}

void Renderer3D::DrawMesh(const glm::mat4 &transform, const Ref<Mesh> &mesh, const SurfaceMaterial &surface, int entityID) {
  CE_PROFILE_FUNCTION();
  if (!CanDraw(mesh))
    return;
  const glm::mat4 normal = glm::mat4(glm::transpose(glm::inverse(glm::mat3(transform))));
  for (uint32_t i = 0; i < (uint32_t)mesh->GetSubMeshes().size(); ++i)
    Queue(transform, normal, mesh, i, surface, entityID);
}

void Renderer3D::DrawMesh(const glm::mat4 &transform, const Ref<Mesh> &mesh, const std::vector<SurfaceMaterial> &surfaces,
                          int entityID) {
  CE_PROFILE_FUNCTION();
  if (!CanDraw(mesh))
    return;
  const glm::mat4 normal = glm::mat4(glm::transpose(glm::inverse(glm::mat3(transform))));
  const auto &submeshes = mesh->GetSubMeshes();
  for (uint32_t i = 0; i < (uint32_t)submeshes.size(); ++i)
    Queue(transform, normal, mesh, i,
                i < surfaces.size() ? surfaces[i] : SurfaceMaterial::From(mesh->GetMaterials()[submeshes[i].MaterialIndex]),
                entityID);
}

namespace {

// The light's view of everything drawn: an orthographic box around their bounds, facing along
// the light. Fills ShadowMatrix (world -> shadow clip). False if there's nothing to shadow.
// The shadow map's box, in light space: what the camera can see (its frustum up to the shadow
// distance), as a sphere, so its size depends only on the camera: the same however the camera
// turns, and whatever moves in the scene (an object falling away below it, say, can't stretch the
// map and blur every shadow). Toward the light it reaches back to the casters there, so things
// above the view still cast into it.
bool FitShadow(const glm::vec3 &direction, glm::mat4 &matrix, float &depthRange) {
  constexpr float kHuge = std::numeric_limits<float>::max();
  if (s_Data->Queue.empty())
    return false;
  // The camera's view, up to the shadow distance.
  const glm::mat4 inverse = glm::inverse(s_Data->Camera.ViewProjection);
  auto unproject = [&](float x, float y, float z) {
    const glm::vec4 p = inverse * glm::vec4(x, y, z, 1.0f);
    return glm::vec3(p) / p.w;
  };
  glm::vec3 corners[8];
  for (int c = 0; c < 4; ++c) {
    const float x = c & 1 ? 1.0f : -1.0f, y = c & 2 ? 1.0f : -1.0f;
    const glm::vec3 nearPoint = unproject(x, y, -1.0f), farPoint = unproject(x, y, 1.0f);
    const glm::vec3 along = farPoint - nearPoint;
    const float length = glm::length(along);
    corners[c] = nearPoint;
    corners[c + 4] = length > 0.0f && std::isfinite(length) ? nearPoint + along * (std::min(length, s_Data->ShadowDistance) / length)
                                                            : nearPoint;
  }
  glm::vec3 viewCenter(0.0f);
  for (const glm::vec3 &p : corners)
    viewCenter += p * 0.125f;
  float viewRadius = 0.01f;
  for (const glm::vec3 &p : corners)
    viewRadius = std::max(viewRadius, glm::length(p - viewCenter));
  // (rounded up, so its size steps rather than drifts as the camera zooms)
  viewRadius = std::ceil(viewRadius * 4.0f) * 0.25f;

  const glm::vec3 up = std::abs(direction.y) > 0.99f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
  const glm::mat4 view = glm::lookAt(glm::vec3(0.0f), direction, up); // (a fixed origin: texel snapping holds)
  // In light space: x, y across the light; depth = -z, along it.
  const glm::vec3 lightCenter = glm::vec3(view * glm::vec4(viewCenter, 1.0f));
  const glm::vec2 seenLo = glm::vec2(lightCenter) - viewRadius, seenHi = glm::vec2(lightCenter) + viewRadius;
  const float seenNear = -lightCenter.z - viewRadius, seenFar = -lightCenter.z + viewRadius;

  // Casters toward the light that can shade what's seen (not too far up: a huge range would cost
  // depth precision).
  float nearDepth = seenNear;
  const float reach = seenNear - std::max(viewRadius * 2.0f, 20.0f);
  for (const QueuedDraw &d : s_Data->Queue) {
    if (!d.Surface.CastsShadow)
      continue;
    const glm::vec3 a = d.Geometry->GetBoundsMin(), b = d.Geometry->GetBoundsMax();
    glm::vec3 blo(kHuge), bhi(-kHuge);
    for (int c = 0; c < 8; ++c) {
      const glm::vec3 p = glm::vec3(view * d.Transform * glm::vec4(c & 1 ? b.x : a.x, c & 2 ? b.y : a.y, c & 4 ? b.z : a.z, 1.0f));
      blo = glm::min(blo, p);
      bhi = glm::max(bhi, p);
    }
    if (bhi.x < seenLo.x || blo.x > seenHi.x || bhi.y < seenLo.y || blo.y > seenHi.y || -bhi.z > seenFar)
      continue;
    nearDepth = std::min(nearDepth, std::max(-bhi.z, reach));
  }
  // (stepped too, so a caster moving up there doesn't shift every shadow's depth bias)
  nearDepth = std::floor(nearDepth / 4.0f) * 4.0f;

  // Snapped to whole texels (so moving the camera doesn't shimmer them).
  const float size = viewRadius * 2.0f;
  const float texel = size / (float)s_Data->ShadowResolution;
  const glm::vec2 mid = glm::floor(glm::vec2(lightCenter) / texel) * texel;
  const glm::mat4 projection = glm::ortho(mid.x - size * 0.5f, mid.x + size * 0.5f, mid.y - size * 0.5f, mid.y + size * 0.5f,
                                          nearDepth - 0.01f, seenFar + 0.01f);
  matrix = projection * view;
  depthRange = (seenFar - nearDepth) + 0.02f;
  s_Data->Lighting.ShadowParams.y = 1.0f / (float)s_Data->ShadowResolution;
  s_Data->Lighting.ShadowParams.w = texel * 1.5f / depthRange; // about a texel and a half, in depth
  return true;
}

void ShadowPass() {
  CE_PROFILE_FUNCTION();
  glm::mat4 matrix;
  float depthRange = 1.0f;
  if (!FitShadow(glm::vec3(s_Data->Lighting.LightDirection), matrix, depthRange))
    return;
  const uint32_t size = s_Data->ShadowResolution;
  if (!s_Data->ShadowMap || s_Data->ShadowMap->GetSpecification().Width != size) {
    FramebufferSpecification spec;
    spec.Width = spec.Height = size;
    spec.Attachments = {FramebufferTextureFormat::RGBA8, FramebufferTextureFormat::Depth};
    s_Data->ShadowMap = Framebuffer::Create(spec);
  }
  // Wherever the scene was drawing, it carries on there after.
  Framebuffer *target = Framebuffer::GetBound();
  const RenderCommand::Viewport viewport = RenderCommand::GetViewport();
  s_Data->WhiteTexture->Bind(5); // (the map isn't sampled while it's drawn into)

  s_Data->ShadowMap->Bind();
  RenderCommand::Clear(glm::vec4(1.0f)); // farthest
  RenderCommand::ClearDepth();
  RenderCommand::SetDepthTest(true);
  RenderCommand::SetDepthWrite(true);
  CameraData light{matrix};
  s_Data->CameraBuffer->SetData(&light, sizeof(light));
  s_Data->ShadowShader->Bind();
  for (const QueuedDraw &d : s_Data->Queue) {
    // Unlit surfaces (custom Unlit Mesh shaders) neither cast nor receive.
    const Ref<VertexArray> &array = d.Geometry->GetVertexArray(d.SubMesh, d.Lod);
    if (!array || !array->GetIndexBuffer() || !d.Surface.CastsShadow)
      continue;
    ObjectData object{};
    object.Model = d.Transform;
    s_Data->ObjectBuffer->SetData(&object, sizeof(object));
    array->Bind();
    RenderCommand::DrawIndexed(array, array->GetIndexBuffer()->GetCount());
  }

  if (target)
    target->Bind();
  else
    s_Data->ShadowMap->Unbind();
  RenderCommand::SetViewport(viewport.X, viewport.Y, viewport.Width, viewport.Height);
  s_Data->CameraBuffer->SetData(&s_Data->Camera, sizeof(CameraData));
  s_Data->ShadowMap->BindColorAttachmentTexture(0, 5);
  s_Data->Lighting.ShadowMatrix = matrix;
  s_Data->Lighting.ShadowParams.x = 1.0f;
  s_Data->Lighting.ShadowParams.z = s_Data->ShadowStrength;
}

} // namespace

void Renderer3D::EndScene() {
  CE_PROFILE_FUNCTION();
  if (!s_Data || !s_Data->InScene)
    return;
  s_Data->InScene = false;

  s_Data->Lighting.ShadowParams = glm::vec4(0.0f);
  if (s_Data->Shadows && !s_Data->Queue.empty())
    ShadowPass();
  else
    s_Data->WhiteTexture->Bind(5);
  s_Data->LightingBuffer->SetData(&s_Data->Lighting, sizeof(LightingData));

  RenderCommand::ClearDepth();
  RenderCommand::SetDepthTest(true);
  RenderCommand::SetDepthWrite(true);
  for (const QueuedDraw &d : s_Data->Queue)
    DrawSubMesh(d.Transform, d.Normal, *d.Geometry, d.SubMesh, d.Surface, d.EntityID, d.Lod);
  s_Data->Queue.clear();
  s_Data->WhiteTexture->Bind(5); // (so the map is free to be drawn into next time)
  // Back to what the 2D pass expects: no depth test (sprites draw in order, over the meshes).
  RenderCommand::SetDepthTest(false);
}

void Renderer3D::ResetStats() {
  if (s_Data)
    s_Data->Stats = {};
}

Renderer3D::Statistics Renderer3D::GetStats() { return s_Data ? s_Data->Stats : Statistics{}; }

} // namespace CatEngine
