#include "cepch.h" // IWYU pragma: keep

#include "Renderer2D.h"

#include "Buffer.h"
#include "Shader.h"
#include "UniformBuffer.h"
#include "VertexArray.h"
#include "Texture.h"

#include "RenderCommand.h"

#include "CatEngine/AssetManager/AssetManager.h"
#include "CatEngine/AssetManager/Assets/Shader/ShaderAsset.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace CatEngine {

struct QuadVertex {
  glm::vec3 Position;
  glm::vec4 Color;
  glm::vec2 TexCoord;
  float TexIndex;
  float TilingFactor;
  int EntityID;
};

struct CircleVertex {
  glm::vec3 WorldPosition;
  glm::vec3 LocalPosition;
  glm::vec4 Color;
  float Thickness;
  float Fade;
  int EntityID;
};

struct LineVertex {
  glm::vec3 Position;
  glm::vec4 Color;

  int EntityID;
};

struct Renderer2DData {
  // TODO: Expose these to the editor & add Circle limits seperately
  static const uint32_t MaxQuads = 1000;
  static const uint32_t MaxVertices = MaxQuads * 4;
  static const uint32_t MaxIndices = MaxQuads * 6;
  static const uint32_t MaxTextureSlots = 32;

  Ref<VertexArray> QuadVertexArray;
  Ref<VertexBuffer> QuadVertexBuffer;

  uint32_t QuadIndexCount = 0;
  QuadVertex *QuadVertexBufferBase = nullptr;
  QuadVertex *QuadVertexBufferPtr = nullptr;

  Ref<VertexArray> CircleVertexArray;
  Ref<VertexBuffer> CircleVertexBuffer;

  uint32_t CircleIndexCount = 0;
  CircleVertex *CircleVertexBufferBase = nullptr;
  CircleVertex *CircleVertexBufferPtr = nullptr;

  Ref<VertexArray> LineVertexArray;
  Ref<VertexBuffer> LineVertexBuffer;

  uint32_t LineVertexCount = 0;
  LineVertex *LineVertexBufferBase = nullptr;
  LineVertex *LineVertexBufferPtr = nullptr;

  float LineWidth = 2.0f;

  glm::vec4 QuadVertexPositions[4];

  std::array<Ref<Texture2D>, MaxTextureSlots> TextureSlots;
  Ref<Texture2D> DefaultTexture; // Bound to slot 0
  uint32_t TextureSlotIndex = 1;

  struct CameraData {
    glm::mat4 ViewProjection;
  };
  CameraData CameraBuffer;
  Ref<UniformBuffer> CameraUniformBuffer;
  // Binding 1: what custom shaders read besides the camera (u_Time).
  struct GlobalsData {
    float Time;
    float Padding[3];
  };
  Ref<UniformBuffer> GlobalsUniformBuffer;

  ShaderLibrary Shaders;
  // The custom sprite shader the quads in this batch use (null = QuadShader). A quad with
  // another shader flushes the batch first.
  Ref<Shader> BatchShader;
  std::chrono::steady_clock::time_point StartTime = std::chrono::steady_clock::now();

  Renderer2D::Statistics Stats;
};

static Renderer2DData s_Data;

const std::vector<Renderer2D::ShaderFiles> &Renderer2D::GetShaderFiles() {
  static const std::vector<ShaderFiles> s_Files = {
      {"QuadShader", "Resources/Shader/2D/QuadShader.vert", "Resources/Shader/2D/QuadShader.frag"},
      {"CircleShader", "Resources/Shader/2D/CircleShader.vert", "Resources/Shader/2D/CircleShader.frag"},
      {"LineShader", "Resources/Shader/2D/LineShader.vert", "Resources/Shader/2D/LineShader.frag"},
  };
  return s_Files;
}

void Renderer2D::Init() {
  CE_PROFILE_FUNCTION();
  s_Data.QuadVertexArray = VertexArray::Create();
  s_Data.QuadVertexBuffer =
      VertexBuffer::Create(s_Data.MaxVertices * sizeof(QuadVertex));
  s_Data.QuadVertexBuffer->SetLayout({
      {ShaderDataType::Vec3, "a_Position"},
      {ShaderDataType::Vec4, "a_Color"},
      {ShaderDataType::Vec2, "a_TexCoord"},
      {ShaderDataType::Vec, "a_TexIndex"},
      {ShaderDataType::Vec, "a_TilingFactor"},
      {ShaderDataType::Int, "a_EntityID"},
  });
  s_Data.QuadVertexArray->AddVertexBuffer(s_Data.QuadVertexBuffer);

  uint32_t *quadIndices = new uint32_t[s_Data.MaxIndices];

  uint32_t offset = 0;
  for (uint32_t i = 0; i < s_Data.MaxIndices; i += 6) {
    quadIndices[i + 0] = offset + 0;
    quadIndices[i + 1] = offset + 1;
    quadIndices[i + 2] = offset + 2;

    quadIndices[i + 3] = offset + 2;
    quadIndices[i + 4] = offset + 3;
    quadIndices[i + 5] = offset + 0;

    offset += 4;
  }

  Ref<IndexBuffer> quadIndexBuffer =
      IndexBuffer::Create(quadIndices, s_Data.MaxIndices);
  s_Data.QuadVertexArray->SetIndexBuffer(quadIndexBuffer);

  s_Data.QuadVertexBufferBase = new QuadVertex[s_Data.MaxVertices];

  // CIRCLES
  s_Data.CircleVertexArray = VertexArray::Create();
  s_Data.CircleVertexBuffer =
      VertexBuffer::Create(s_Data.MaxVertices * sizeof(CircleVertex));
  s_Data.CircleVertexBuffer->SetLayout({
      {ShaderDataType::Vec3, "a_WorldPosition"},
      {ShaderDataType::Vec3, "a_Postion"},
      {ShaderDataType::Vec4, "a_Color"},
      {ShaderDataType::Vec, "a_Thickness"},
      {ShaderDataType::Vec, "a_Fade"},
      {ShaderDataType::Int, "a_EntityID"},
  });
  s_Data.CircleVertexArray->AddVertexBuffer(s_Data.CircleVertexBuffer);

  s_Data.CircleVertexArray->SetIndexBuffer(quadIndexBuffer);

  s_Data.CircleVertexBufferBase = new CircleVertex[s_Data.MaxVertices];

  // LINES
  s_Data.LineVertexArray = VertexArray::Create();
  s_Data.LineVertexBuffer =
      VertexBuffer::Create(s_Data.MaxVertices * sizeof(LineVertex));
  s_Data.LineVertexBuffer->SetLayout({
      {ShaderDataType::Vec3, "a_Postion"},
      {ShaderDataType::Vec4, "a_Color"},
      {ShaderDataType::Int, "a_EntityID"},
  });
  s_Data.LineVertexArray->AddVertexBuffer(s_Data.LineVertexBuffer);

  delete[] quadIndices; // Can cause issues later with referece depending on
                        // thread

  s_Data.LineVertexBufferBase = new LineVertex[s_Data.MaxVertices];

  s_Data.QuadVertexPositions[0] = {-0.5f, -0.5f, 0.0f, 1.0f};
  s_Data.QuadVertexPositions[1] = {0.5f, -0.5f, 0.0f, 1.0f};
  s_Data.QuadVertexPositions[2] = {0.5f, 0.5f, 0.0f, 1.0f};
  s_Data.QuadVertexPositions[3] = {-0.5f, 0.5f, 0.0f, 1.0f};

  for (const ShaderFiles &files : GetShaderFiles())
    s_Data.Shaders.Load(files.Name, files.Vertex, files.Fragment);

  int32_t samplers[s_Data.MaxTextureSlots];
  for (uint32_t i = 0; i < s_Data.MaxTextureSlots; i++)
    samplers[i] = i;
  s_Data.Shaders.Get("QuadShader")
      ->SetIntArray("u_Textures", samplers, s_Data.MaxTextureSlots);

  TextureSpecification spec;
  spec.Format = ImageFormat::RGBA8;
  spec.MinFilter = TextureParameter::Linear;
  spec.MagFilter = TextureParameter::Linear;
  spec.WrapOption = TextureWrapParameter::Repeat;
  s_Data.DefaultTexture = Texture2D::Create(spec);
  uint32_t data = 0xffffffff;
  s_Data.DefaultTexture->SetData(Buffer(&data, sizeof(uint32_t)));

  s_Data.TextureSlots[0] = s_Data.DefaultTexture;
  for (uint32_t i = 0; i < s_Data.MaxTextureSlots; i++)
    s_Data.TextureSlots[i] = s_Data.DefaultTexture;

  s_Data.CameraUniformBuffer =
      UniformBuffer::Create(sizeof(Renderer2DData::CameraBuffer), 0);
  s_Data.GlobalsUniformBuffer = UniformBuffer::Create(sizeof(Renderer2DData::GlobalsData), 1);

  SetLineThickness(2.0f);
}

void Renderer2D::Shutdown() { CE_PROFILE_FUNCTION(); }

void Renderer2D::BeginScene(const Camera &camera, const glm::mat4 &transform) {
  CE_PROFILE_FUNCTION();

  if (m_SceneActive)
    CE_API_CHECK(false, "No end scene!");

  m_SceneActive = true;

  s_Data.CameraBuffer.ViewProjection =
      camera.GetProjection() * glm::inverse(transform);
  s_Data.CameraUniformBuffer->SetData(&s_Data.CameraBuffer,
                                      sizeof(Renderer2DData::CameraBuffer));

  StartBatch();
}

void Renderer2D::BeginScene(const EditorCamera &camera) {
  CE_PROFILE_FUNCTION();

  if (m_SceneActive)
    CE_API_CHECK(false, "No end scene!");

  m_SceneActive = true;

  s_Data.CameraBuffer.ViewProjection = camera.GetViewProjection();
  s_Data.CameraUniformBuffer->SetData(&s_Data.CameraBuffer,
                                      sizeof(Renderer2DData::CameraBuffer));

  StartBatch();
}

void Renderer2D::EndScene() {
  CE_PROFILE_FUNCTION();

  if (!m_SceneActive)
    CE_API_CHECK(false, "No begin scene!");

  m_SceneActive = false;
  Flush();
  s_Data.BatchShader = nullptr;
}

float Renderer2D::GetTime() {
  CE_PROFILE_FUNCTION();
  return std::chrono::duration<float>(std::chrono::steady_clock::now() - s_Data.StartTime).count();
}

void Renderer2D::StartBatch() {
  CE_PROFILE_FUNCTION();
  s_Data.QuadIndexCount = 0;
  s_Data.QuadVertexBufferPtr = s_Data.QuadVertexBufferBase;

  s_Data.CircleIndexCount = 0;
  s_Data.CircleVertexBufferPtr = s_Data.CircleVertexBufferBase;

  s_Data.LineVertexCount = 0;
  s_Data.LineVertexBufferPtr = s_Data.LineVertexBufferBase;

  s_Data.TextureSlotIndex = 1;
}

void Renderer2D::Flush() {
  CE_PROFILE_FUNCTION();
  // Sprites, circles and UI show from both sides (seen from behind, or flipped by a negative scale).
  RenderCommand::SetFaceCulling(false);
  struct CullingBack {
    ~CullingBack() { RenderCommand::SetFaceCulling(true); }
  } cullingBack;
  if (s_Data.QuadIndexCount) {
    uint32_t dataSize = (uint32_t)((uint8_t *)s_Data.QuadVertexBufferPtr -
                                   (uint8_t *)s_Data.QuadVertexBufferBase);
    s_Data.QuadVertexBuffer->SetData(s_Data.QuadVertexBufferBase, dataSize);

    for (uint32_t i = 0; i < s_Data.TextureSlotIndex; i++)
      s_Data.TextureSlots[i]->Bind(i);

    if (s_Data.BatchShader) {
      s_Data.BatchShader->Bind();
      const Renderer2DData::GlobalsData globals{GetTime(), {}};
      s_Data.GlobalsUniformBuffer->SetData(&globals, sizeof(globals));
    } else {
      s_Data.Shaders.Get("QuadShader")->Bind();
    }
    RenderCommand::DrawIndexed(s_Data.QuadVertexArray, s_Data.QuadIndexCount);
    s_Data.Stats.DrawCalls++;
  }

  if (s_Data.CircleIndexCount) {
    uint32_t dataSize = (uint32_t)((uint8_t *)s_Data.CircleVertexBufferPtr -
                                   (uint8_t *)s_Data.CircleVertexBufferBase);
    s_Data.CircleVertexBuffer->SetData(s_Data.CircleVertexBufferBase, dataSize);

    s_Data.Shaders.Get("CircleShader")->Bind();
    RenderCommand::DrawIndexed(s_Data.CircleVertexArray,
                               s_Data.CircleIndexCount);
    s_Data.Stats.DrawCalls++;
  }

  if (s_Data.LineVertexCount) {
    uint32_t dataSize = (uint32_t)((uint8_t *)s_Data.LineVertexBufferPtr -
                                   (uint8_t *)s_Data.LineVertexBufferBase);
    s_Data.LineVertexBuffer->SetData(s_Data.LineVertexBufferBase, dataSize);

    s_Data.Shaders.Get("LineShader")->Bind();
    SetLineThickness(s_Data.LineWidth);
    RenderCommand::DrawLines(s_Data.LineVertexArray, s_Data.LineVertexCount);
    s_Data.Stats.DrawCalls++;
  }
}

void Renderer2D::NextBatch() {
  CE_PROFILE_FUNCTION();
  Flush();
  StartBatch();
}


void Renderer2D::DrawCircle(const glm::mat4 &transform,
                            CircleRendererComponent &crc, int entityID) {
  CE_PROFILE_FUNCTION();
  if (s_Data.CircleIndexCount >= Renderer2DData::MaxIndices)
    NextBatch();

  for (size_t i = 0; i < 4; i++) {
    s_Data.CircleVertexBufferPtr->WorldPosition =
        transform * s_Data.QuadVertexPositions[i];
    s_Data.CircleVertexBufferPtr->LocalPosition =
        s_Data.QuadVertexPositions[i] * 2.0f;
    s_Data.CircleVertexBufferPtr->Color = crc.Color;
    s_Data.CircleVertexBufferPtr->Thickness = crc.Thickness;
    s_Data.CircleVertexBufferPtr->Fade = crc.Fade;
    s_Data.CircleVertexBufferPtr->EntityID = entityID;
    s_Data.CircleVertexBufferPtr++;
  }

  s_Data.CircleIndexCount += 6;

  s_Data.Stats.QuadCount++;
}

void Renderer2D::DrawLine(const glm::vec3 &p0, const glm::vec3 &p1,
                          const glm::vec4 &color, int entityID) {
  CE_PROFILE_FUNCTION();
  // Flush a full line buffer instead of writing past its end (quads already do this).
  if (s_Data.LineVertexCount + 2 > Renderer2DData::MaxVertices)
    NextBatch();
  s_Data.LineVertexBufferPtr->Position = p0;
  s_Data.LineVertexBufferPtr->Color = color;
  s_Data.LineVertexBufferPtr->EntityID = entityID;
  s_Data.LineVertexBufferPtr++;

  s_Data.LineVertexBufferPtr->Position = p1;
  s_Data.LineVertexBufferPtr->Color = color;
  s_Data.LineVertexBufferPtr->EntityID = entityID;
  s_Data.LineVertexBufferPtr++;

  s_Data.LineVertexCount += 2;

  s_Data.Stats.QuadCount++;
}

void Renderer2D::DrawRect(const glm::mat4 &transform, const glm::vec4 &color, int entityID) {
  CE_PROFILE_FUNCTION();
  glm::vec3 lineVertices[4];
  for (size_t i = 0; i < 4; i++)
    lineVertices[i] = transform * s_Data.QuadVertexPositions[i];

  DrawLine(lineVertices[0], lineVertices[1], color, entityID);
  DrawLine(lineVertices[1], lineVertices[2], color, entityID);
  DrawLine(lineVertices[2], lineVertices[3], color, entityID);
  DrawLine(lineVertices[3], lineVertices[0], color, entityID);
  DrawLine(lineVertices[0], lineVertices[2], color, entityID);
}

void Renderer2D::DrawQuad(const glm::mat4 &transform, const glm::vec4 &color, int entityID) {
  CE_PROFILE_FUNCTION();
  SubmitQuad(transform, nullptr, {0.0f, 0.0f}, {1.0f, 1.0f}, color, 1.0f, entityID);
}

void Renderer2D::DrawQuad(const glm::mat4 &transform, const Ref<Texture2D> &texture,
                          const glm::vec4 &color, float tiling, int entityID) {
  CE_PROFILE_FUNCTION();
  SubmitQuad(transform, texture, {0.0f, 0.0f}, {1.0f, 1.0f}, color, tiling, entityID);
}

void Renderer2D::DrawQuad(const glm::mat4 &transform, const Ref<Texture2D> &texture,
                          const glm::vec2 &uvMin, const glm::vec2 &uvMax,
                          const glm::vec4 &color, float tiling, int entityID) {
  CE_PROFILE_FUNCTION();
  SubmitQuad(transform, texture, uvMin, uvMax, color, tiling, entityID);
}

void Renderer2D::DrawQuad(const glm::mat4 &transform, const SpriteFrame &frame,
                          const glm::vec4 &color, float tiling, int entityID) {
  CE_PROFILE_FUNCTION();
  // Tiling a sub-rectangle would sample its neighbours, so atlas regions ignore it.
  SubmitQuad(transform, frame.Texture, frame.UVMin, frame.UVMax, color,
             frame.FromAtlas ? 1.0f : tiling, entityID);
}

static glm::mat4 CenterSizeTransform(const glm::vec3 &center, const glm::vec2 &size) {
  CE_PROFILE_FUNCTION();
  return glm::translate(glm::mat4(1.0f), center) * glm::scale(glm::mat4(1.0f), glm::vec3(size, 1.0f));
}

void Renderer2D::DrawQuad(const glm::vec3 &center, const glm::vec2 &size, const glm::vec4 &color, int entityID) {
  CE_PROFILE_FUNCTION();
  DrawQuad(CenterSizeTransform(center, size), color, entityID);
}

void Renderer2D::DrawQuad(const glm::vec3 &center, const glm::vec2 &size, const SpriteFrame &frame,
                          const glm::vec4 &color, int entityID) {
  CE_PROFILE_FUNCTION();
  DrawQuad(CenterSizeTransform(center, size), frame, color, 1.0f, entityID);
}

void Renderer2D::DrawSprite(const glm::mat4 &transform, SpriteRendererComponent &sprite, int entityID) {
  CE_PROFILE_FUNCTION();
  const SpriteFrame frame = ResolveSpriteFrame(sprite.Texture, sprite.Atlas, sprite.AtlasRegion);
  // A custom shader, once it has compiled (until then, or if it never does, the built-in one).
  Ref<Shader> shader;
  if (sprite.Shader && AssetManager::IsAssetHandleValid(sprite.Shader) &&
      AssetManager::GetAssetType(sprite.Shader) == AssetType::Shader)
    if (Ref<ShaderAsset> asset = AssetManager::GetAsset<ShaderAsset>(sprite.Shader);
        asset && asset->Target == ShaderTarget::Sprite) // (a mesh shader can't draw a sprite)
      shader = asset->GetProgram();
  // Tiling a sub-rectangle would sample its neighbours, so atlas regions ignore it.
  SubmitQuad(transform, frame.Texture, frame.UVMin, frame.UVMax, sprite.Color,
             frame.FromAtlas ? 1.0f : sprite.TilingFactor, entityID, shader);
}

void Renderer2D::DrawQuadWithShader(const glm::mat4 &transform, const Ref<Texture2D> &texture,
                                    const glm::vec2 &uvMin, const glm::vec2 &uvMax, const glm::vec4 &color,
                                    float tiling, const Ref<Shader> &shader, int entityID) {
  CE_PROFILE_FUNCTION();
  SubmitQuad(transform, texture, uvMin, uvMax, color, tiling, entityID, shader);
}

void Renderer2D::SetLineThickness(float thickness) {
  CE_PROFILE_FUNCTION();
  s_Data.LineWidth = thickness;
  RenderCommand::SetLineThickness(thickness);
}

void Renderer2D::ResetStats() { CE_PROFILE_FUNCTION(); memset(&s_Data.Stats, 0, sizeof(Statistics)); }

Renderer2D::Statistics Renderer2D::GetStats() { CE_PROFILE_FUNCTION(); return s_Data.Stats; }

float Renderer2D::AcquireTextureSlot(const Ref<Texture2D> &texture) {
  CE_PROFILE_FUNCTION();
  if (!texture)
    return 0.0f;

  for (uint32_t i = 1; i < s_Data.TextureSlotIndex; i++)
    if (*s_Data.TextureSlots[i] == *texture.get())
      return (float)i;

  if (s_Data.TextureSlotIndex >= Renderer2DData::MaxTextureSlots)
    NextBatch(); // resets the slots

  const uint32_t slot = s_Data.TextureSlotIndex++;
  s_Data.TextureSlots[slot] = texture;
  return (float)slot;
}

void Renderer2D::SubmitQuad(const glm::mat4 &transform, const Ref<Texture2D> &texture,
                            const glm::vec2 &uvMin, const glm::vec2 &uvMax,
                            const glm::vec4 &color, float tiling, int entityID,
                            const Ref<Shader> &shader) {
  CE_PROFILE_FUNCTION();
  if (!m_SceneActive)
    CE_API_CHECK(false, "No begin scene!");

  // 0. Another shader than the batch's: draw what's batched with its own shader first.
  if (shader != s_Data.BatchShader) {
    if (s_Data.QuadIndexCount)
      NextBatch();
    s_Data.BatchShader = shader;
  }

  // 1. Capacity first: a flush resets the texture slots.
  if (s_Data.QuadIndexCount >= Renderer2DData::MaxIndices)
    NextBatch();

  // 2. Then the slot (may flush too, which is fine because nothing is written yet).
  const float textureIndex = AcquireTextureSlot(texture);

  const glm::vec2 uv[4] = {{uvMin.x, uvMin.y}, {uvMax.x, uvMin.y},
                           {uvMax.x, uvMax.y}, {uvMin.x, uvMax.y}};

  for (size_t i = 0; i < 4; i++) {
    s_Data.QuadVertexBufferPtr->Position = transform * s_Data.QuadVertexPositions[i];
    s_Data.QuadVertexBufferPtr->Color = color;
    s_Data.QuadVertexBufferPtr->TexCoord = uv[i];
    s_Data.QuadVertexBufferPtr->TexIndex = textureIndex;
    s_Data.QuadVertexBufferPtr->TilingFactor = tiling;
    s_Data.QuadVertexBufferPtr->EntityID = entityID;
    s_Data.QuadVertexBufferPtr++;
  }

  s_Data.QuadIndexCount += 6;
  s_Data.Stats.QuadCount++;
}

} // namespace CatEngine
