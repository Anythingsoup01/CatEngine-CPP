#pragma once

#include "Camera.h"
#include "EditorCamera.h"

#include "CatEngine/AssetManager/Assets/TextureAtlas/TextureAtlas.h"
#include "CatEngine/Scene/Components/2D/CircleRenderer.h"
#include "CatEngine/Scene/Components/2D/SpriteRenderer.h"
#include "Shader.h"
#include "Texture.h"

#include <glm/glm.hpp>

namespace CatEngine {

class Renderer2D {
public:
  // Its shaders' files (relative to the engine's root: a built game has them in its executable).
  struct ShaderFiles {
    const char *Name, *Vertex, *Fragment;
  };
  static const std::vector<ShaderFiles> &GetShaderFiles();

  static void Init();
  static void Shutdown();

  static void BeginScene(const Camera &camera, const glm::mat4 &transform);
  static void BeginScene(const EditorCamera &camera);
  static void EndScene();

  static void StartBatch();
  static void Flush();

  static void NextBatch();

  static void SetLineThickness(float thickness);

  static void DrawSprite(const glm::mat4 &transform, SpriteRendererComponent &sprite, int entityID);
  static void DrawCircle(const glm::mat4 &transform, CircleRendererComponent &crc, int entityID);
  static void DrawLine(const glm::vec3 &p0, const glm::vec3 &p1, const glm::vec4 &color, int entityID);
  static void DrawRect(const glm::mat4 &transform, const glm::vec4 &color, int entityID = -1);

  // ---- Quads ----
  // Flat colour
  static void DrawQuad(const glm::mat4 &transform, const glm::vec4 &color, int entityID = -1);

  // Whole texture (null = white), optional tint and tiling
  static void DrawQuad(const glm::mat4 &transform, const Ref<Texture2D> &texture,
                     const glm::vec4 &color = glm::vec4(1.0f), float tiling = 1.0f, int entityID = -1);

  // Sub-rectangle of a texture (atlas regions, glyphs). UVs are bottom-left / top-right, V up.
  static void DrawQuad(const glm::mat4 &transform, const Ref<Texture2D> &texture,
                     const glm::vec2 &uvMin, const glm::vec2 &uvMax,
                     const glm::vec4 &color = glm::vec4(1.0f), float tiling = 1.0f, int entityID = -1);

  // A resolved sprite frame (ResolveSpriteFrame). Tiling is ignored for atlas regions.
  static void DrawQuad(const glm::mat4 &transform, const SpriteFrame &frame,
                     const glm::vec4 &color = glm::vec4(1.0f), float tiling = 1.0f, int entityID = -1);

  // Axis-aligned convenience: centre position and size, no matrix needed.
  static void DrawQuad(const glm::vec3 &center, const glm::vec2 &size, const glm::vec4 &color, int entityID = -1);
  static void DrawQuad(const glm::vec3 &center, const glm::vec2 &size, const SpriteFrame &frame,
                     const glm::vec4 &color = glm::vec4(1.0f), int entityID = -1);

  // A quad drawn with a custom sprite shader (a ShaderAsset's program; null = the built-in one).
  // Quads batch while the shader stays the same.
  static void DrawQuadWithShader(const glm::mat4 &transform, const Ref<Texture2D> &texture,
                                 const glm::vec2 &uvMin, const glm::vec2 &uvMax, const glm::vec4 &color,
                                 float tiling, const Ref<Shader> &shader, int entityID = -1);

  // Seconds since start-up: what custom shaders see as IN.Time.
  static float GetTime();

  struct Statistics {
    uint32_t DrawCalls = 0;
    uint32_t QuadCount = 0;

    uint32_t GetTotalVertexCount() const { return QuadCount * 4; }
    uint32_t GetTotalIndexCount() const { return QuadCount * 6; }
  };

  static void ResetStats();
  static Statistics GetStats();
private:
  static float AcquireTextureSlot(const Ref<Texture2D> &texture);
  static void SubmitQuad(const glm::mat4 &transform, const Ref<Texture2D> &texture,
                         const glm::vec2 &uvMin, const glm::vec2 &uvMax,
                         const glm::vec4 &color, float tiling, int entityID,
                         const Ref<Shader> &shader = nullptr);

private:
  static inline bool m_SceneActive = false;
};

}; // namespace CatEngine
