#pragma once

#include "CatEngine/Renderer/Framebuffer.h"
#include "CatEngine/Scene/Scene.h"

namespace CatEngine {

// Unity Game-view sizes: free (fill the panel), a fixed aspect ratio (letterboxed), or a fixed
// resolution (rendered at that size and shown scaled down to fit, never up).
struct ViewportSizePreset {
  enum class Kind { Free, Aspect, Resolution };

public:
  const char *Name;
  Kind Type;
  float Width = 0.0f, Height = 0.0f; // the ratio for Aspect, pixels for Resolution
};

class SceneViewportPanel {
public:
  SceneViewportPanel() = default;
  SceneViewportPanel(const FramebufferSpecification &spec);

  void BindFramebuffer() { m_Framebuffer->Bind(); }
  void UnbindFramebuffer() { m_Framebuffer->Unbind(); }

  void ClearFramebufferAttachment(uint32_t attachmentIndex, int value) {
    m_Framebuffer->ClearAttachment(attachmentIndex, value);
  }

  void SetContext(const Ref<Scene> &scene) { m_Scene = scene; }

  void OnImGuiRender();

  bool FramebufferResized();

  void SetActive(bool active) { m_IsActive = active; }
  // "Focus on Play" (the camera view's toolbar): pressing Play brings this panel to the front.
  bool FocusOnPlay() const;
  const bool IsActive() const { return m_IsActive; }

  const bool IsFocused() const { return m_PanelFocused; }
  const bool IsHovered() const { return m_PanelHovered; }
  // A mouse button went down inside the viewport and is still held: the interaction (camera
  // orbit, UI drag, gizmo) keeps the mouse even after the cursor leaves the panel.
  const bool IsMouseCaptured() const { return m_MouseCaptured; }
  // Who gets the mouse this frame: hovered, or holding an interaction that started here.
  const bool OwnsMouse() const { return m_PanelHovered || m_MouseCaptured; }

  uint32_t GetWidth() { return m_PanelWidth; }
  uint32_t GetHeight() { return m_PanelHeight; }

  int ReadPixelData(uint32_t attachmentIndex, int x, int y) {
    return m_Framebuffer->ReadPixel(attachmentIndex, x, y);
  }
  // Without waiting for the GPU: the answer from a frame or two ago (for what's under the mouse).
  int ReadPixelLatest(uint32_t attachmentIndex, int x, int y) {
    return m_Framebuffer->ReadPixelLatest(attachmentIndex, x, y);
  }

  // Screen rect the image is shown in. With a preset this is the letterboxed area, and it can
  // be smaller than GetWidth/GetHeight (the render resolution) when the image is scaled down.
  const glm::vec2 *GetPanelBounds() { return m_PanelBounds; }

  // Shows the size-preset toolbar (only the camera preview uses it). `settingsKey` names the
  // panel in imgui.ini, where the chosen preset is remembered.
  void EnableSizePresets(const std::string &settingsKey);
  static const std::vector<ViewportSizePreset> &GetSizePresets();

private:
  void DrawSizePresetToolbar();

  void SaveSizeSettings();

private:
  Ref<Framebuffer> m_Framebuffer;
  uint32_t m_Samples = 1; // the anti-aliasing last asked of it
  Ref<Scene> m_Scene;

  bool m_IsActive = true;
  bool m_MouseCaptured = false;

  bool m_SizePresetsEnabled = false;
  std::string m_SettingsKey;
  // Like the Camera component's output shape: a mode plus its own editable values. Presets
  // only fill the values in.
  // A preview is a square at a modest size by default (like an eye's view in VR), and it is
  // never rendered past kMaxSide on a side: a 4K render behind a small panel is all cost.
  static constexpr int kMaxSide = 2048;
  ViewportSizePreset::Kind m_SizeMode = ViewportSizePreset::Kind::Resolution;
  glm::vec2 m_Ratio{1.0f, 1.0f};        // W:H for Aspect mode
  glm::ivec2 m_Resolution{1024, 1024};  // pixels for Resolution mode
  bool m_PresetRestored = false;
  float m_DisplayScale = 1.0f; // shown size / rendered size

  bool m_PanelFocused, m_PanelHovered;

  uint32_t m_PanelWidth = 0, m_PanelHeight = 0;

  glm::vec2 m_PanelBounds[2];
};
} // namespace CatEngine
