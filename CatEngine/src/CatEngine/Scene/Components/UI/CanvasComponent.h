#pragma once

#include "CatEngine/Core/UUID.h"

#include <glm/glm.hpp>

namespace CatEngine {

enum class CanvasRenderMode : uint8_t {
  // Drawn over one camera's output, filling it (Unity's Screen Space - Camera / Overlay). Only
  // visible in the game when that camera is the one rendering (the primary camera); canvases on
  // other cameras are hidden in the game and shown dimmed in the editor.
  Camera = 0,
  // Placed in the world by the entity's Transform and drawn with the scene, seen by any camera.
  WorldSpace = 1,
};

enum class CanvasScaleMode : uint8_t {
  ConstantPixelSize = 0, // ScaleFactor is used as-is
  ScaleWithScreenSize,   // Scales relative to ReferenceResolution
};

enum class CanvasScreenMatchMode : uint8_t {
  MatchWidthOrHeight = 0, // Blend between width and height using MatchWidthOrHeight
  Expand,                 // Whole reference area always fits inside the screen
  Shrink,                 // Reference area always covers the whole screen
};

struct CanvasComponent {
  CanvasRenderMode RenderMode = CanvasRenderMode::Camera;
  int32_t SortOrder = 0; // Higher draws on top of lower

  // Camera mode: the camera entity the canvas belongs to. 0 = whichever camera is primary.
  UUID RenderCamera = 0;

  // World Space mode: the canvas is WorldSize canvas units across, PixelsPerUnit of them to a
  // world unit, centred on the entity (moved/rotated/scaled by its Transform).
  glm::vec2 WorldSize{800.0f, 600.0f};
  float PixelsPerUnit = 100.0f;

  CanvasScaleMode ScaleMode = CanvasScaleMode::ScaleWithScreenSize;
  float ScaleFactor = 1.0f; // Used by ConstantPixelSize
  glm::vec2 ReferenceResolution{1920.0f, 1080.0f};
  CanvasScreenMatchMode ScreenMatchMode = CanvasScreenMatchMode::MatchWidthOrHeight;
  float MatchWidthOrHeight = 0.5f; // 0 = match width, 1 = match height

  bool EditDirty = false;
  bool PrefabDirty = false;

  // Returns the multiplier applied to RectTransform Position/Size for the given viewport.
  float ComputeScaleFactor(const glm::vec2 &viewport) const {
    if (viewport.x <= 0.0f || viewport.y <= 0.0f)
      return 1.0f;

    switch (ScaleMode) {
    case CanvasScaleMode::ConstantPixelSize:
      return std::max(ScaleFactor, 0.0001f);

    case CanvasScaleMode::ScaleWithScreenSize: {
      const glm::vec2 ref = glm::max(ReferenceResolution, glm::vec2{1.0f});
      const float scaleX = viewport.x / ref.x;
      const float scaleY = viewport.y / ref.y;

      switch (ScreenMatchMode) {
      case CanvasScreenMatchMode::Expand:
        return std::min(scaleX, scaleY);
      case CanvasScreenMatchMode::Shrink:
        return std::max(scaleX, scaleY);
      case CanvasScreenMatchMode::MatchWidthOrHeight:
      default: {
        // Blend in log space so 2x wider and 2x narrower cancel out evenly (same as Unity).
        const float t = std::clamp(MatchWidthOrHeight, 0.0f, 1.0f);
        const float logW = std::log2(scaleX);
        const float logH = std::log2(scaleY);
        return std::exp2(logW + (logH - logW) * t);
      }
      }
    }
    }
    return 1.0f;
  }
};

} // namespace CatEngine
