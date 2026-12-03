#include "SceneViewportPanel.h"

#include "CatEngine/Core/Input.h"
#include "CatEngine/Project/Project.h"

#include <imgui.h>
#include <imgui_internal.h>


namespace CatEngine {

namespace {

using Kind = ViewportSizePreset::Kind;

// Remembered sizes, by panel, persisted in imgui.ini as
//   [CatViewport][Main Camera (preview)]
//   Mode=1
//   Width=16
//   Height=9
// (An older "Preset=<name>" line is still understood.)
struct SavedSize {
  int Mode = 0;
  float Width = 16.0f, Height = 9.0f;
  std::string LegacyPreset;
  int FocusOnPlay = 1; // the game view: shown when Play is pressed
};
std::unordered_map<std::string, SavedSize> s_SavedSizes;

void RegisterSettingsHandler() {
  CE_PROFILE_FUNCTION();
  static bool registered = false;
  if (registered || !ImGui::GetCurrentContext())
    return;
  registered = true;

  ImGuiSettingsHandler handler;
  handler.TypeName = "CatViewport";
  handler.TypeHash = ImHashStr("CatViewport");
  handler.ReadOpenFn = [](ImGuiContext *, ImGuiSettingsHandler *, const char *name) -> void * {
    return &s_SavedSizes[name];
  };
  handler.ReadLineFn = [](ImGuiContext *, ImGuiSettingsHandler *, void *entry, const char *line) {
    auto &saved = *static_cast<SavedSize *>(entry);
    int i;
    float f;
    if (std::sscanf(line, "Mode=%d", &i) == 1) saved.Mode = i;
    else if (std::sscanf(line, "Width=%f", &f) == 1) saved.Width = f;
    else if (std::sscanf(line, "Height=%f", &f) == 1) saved.Height = f;
    else if (std::sscanf(line, "FocusOnPlay=%d", &i) == 1) saved.FocusOnPlay = i;
    else if (std::strncmp(line, "Preset=", 7) == 0) saved.LegacyPreset = line + 7;
  };
  handler.WriteAllFn = [](ImGuiContext *, ImGuiSettingsHandler *h, ImGuiTextBuffer *buf) {
    for (const auto &[key, saved] : s_SavedSizes)
      buf->appendf("[%s][%s]\nMode=%d\nWidth=%g\nHeight=%g\nFocusOnPlay=%d\n\n", h->TypeName, key.c_str(),
                   saved.Mode, saved.Width, saved.Height, saved.FocusOnPlay);
  };
  ImGui::AddSettingsHandler(&handler);
}

// The largest rect of `aspect` (w/h) that fits in `avail`.
ImVec2 FitAspect(ImVec2 avail, float aspect) {
  CE_PROFILE_FUNCTION();
  if (avail.x <= 0.0f || avail.y <= 0.0f || aspect <= 0.0f)
    return {0.0f, 0.0f};
  return (avail.x / avail.y > aspect) ? ImVec2(avail.y * aspect, avail.y) : ImVec2(avail.x, avail.x / aspect);
}

} // namespace

const std::vector<ViewportSizePreset> &SceneViewportPanel::GetSizePresets() {
  CE_PROFILE_FUNCTION();
  static const std::vector<ViewportSizePreset> s_Presets = {
      {"Free Aspect", Kind::Free},
      {"1:1 Square", Kind::Aspect, 1, 1},
      {"16:9 Landscape", Kind::Aspect, 16, 9},
      {"16:10 Landscape", Kind::Aspect, 16, 10},
      {"21:9 Ultrawide", Kind::Aspect, 21, 9},
      {"4:3 Landscape", Kind::Aspect, 4, 3},
      {"5:4 Landscape", Kind::Aspect, 5, 4},
      {"9:16 Portrait", Kind::Aspect, 9, 16},
      {"3:4 Portrait", Kind::Aspect, 3, 4},
      {"1024x1024 (Square)", Kind::Resolution, 1024, 1024},
      {"1920x1080 (Full HD)", Kind::Resolution, 1920, 1080},
      {"1280x720 (HD)", Kind::Resolution, 1280, 720},
      {"1080x1920 (Full HD Portrait)", Kind::Resolution, 1080, 1920},
      {"800x600 (SVGA)", Kind::Resolution, 800, 600},
  };
  return s_Presets;
}

void SceneViewportPanel::EnableSizePresets(const std::string &settingsKey) {
  CE_PROFILE_FUNCTION();
  m_SizePresetsEnabled = true;
  m_SettingsKey = settingsKey;
  RegisterSettingsHandler(); // before imgui.ini is read on the first frame
}

bool SceneViewportPanel::FocusOnPlay() const {
  CE_PROFILE_FUNCTION();
  // Read from the saved settings, so it's right before the panel has ever been drawn.
  auto it = s_SavedSizes.find(m_SettingsKey);
  return it == s_SavedSizes.end() || it->second.FocusOnPlay != 0;
}

void SceneViewportPanel::SaveSizeSettings() {
  CE_PROFILE_FUNCTION();
  SavedSize &saved = s_SavedSizes[m_SettingsKey];
  saved.Mode = (int)m_SizeMode;
  saved.Width = m_SizeMode == Kind::Resolution ? (float)m_Resolution.x : m_Ratio.x;
  saved.Height = m_SizeMode == Kind::Resolution ? (float)m_Resolution.y : m_Ratio.y;
  saved.LegacyPreset.clear();
  ImGui::MarkIniSettingsDirty();
}

void SceneViewportPanel::DrawSizePresetToolbar() {
  CE_PROFILE_FUNCTION();
  const auto &presets = GetSizePresets();

  // imgui.ini is read on the first NewFrame, after EnableSizePresets, so restore here.
  if (!m_PresetRestored) {
    m_PresetRestored = true;
    if (auto it = s_SavedSizes.find(m_SettingsKey); it != s_SavedSizes.end()) {
      const SavedSize &saved = it->second;
      if (!saved.LegacyPreset.empty()) {
        for (const auto &p : presets)
          if (saved.LegacyPreset == p.Name) {
            m_SizeMode = p.Type;
            if (p.Type == Kind::Aspect) m_Ratio = {p.Width, p.Height};
            if (p.Type == Kind::Resolution) m_Resolution = {(int)p.Width, (int)p.Height};
          }
      } else {
        m_SizeMode = (Kind)std::clamp(saved.Mode, 0, 2);
        if (m_SizeMode == Kind::Aspect) m_Ratio = {saved.Width, saved.Height};
        if (m_SizeMode == Kind::Resolution) m_Resolution = {(int)saved.Width, (int)saved.Height};
      }
      // A size saved before the cap (4K, QHD) comes back as the square default.
      if (m_SizeMode == Kind::Resolution && std::max(m_Resolution.x, m_Resolution.y) > kMaxSide) {
        m_Resolution = {1024, 1024};
        SaveSizeSettings();
      }
    }
  }

  // What the menu shows: the matching preset's name, or the custom values.
  auto matches = [&](const ViewportSizePreset &p) {
    if (p.Type != m_SizeMode) return false;
    if (p.Type == Kind::Free) return true;
    if (p.Type == Kind::Aspect) return p.Width == m_Ratio.x && p.Height == m_Ratio.y;
    return (int)p.Width == m_Resolution.x && (int)p.Height == m_Resolution.y;
  };
  char preview[64];
  std::snprintf(preview, sizeof(preview), "%s", "Custom");
  for (const auto &p : presets)
    if (matches(p))
      std::snprintf(preview, sizeof(preview), "%s", p.Name);
  if (std::strcmp(preview, "Custom") == 0) {
    if (m_SizeMode == Kind::Aspect) std::snprintf(preview, sizeof(preview), "Custom Ratio (%g:%g)", m_Ratio.x, m_Ratio.y);
    else std::snprintf(preview, sizeof(preview), "Custom (%dx%d)", m_Resolution.x, m_Resolution.y);
  }

  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6.0f, 3.0f));
  ImGui::SetNextItemWidth(std::min(200.0f, ImGui::GetContentRegionAvail().x * 0.45f));
  if (ImGui::BeginCombo("##SizePreset", preview, ImGuiComboFlags_HeightLarge)) {
    auto section = [](const char *title) {
      ImGui::Spacing();
      ImGui::TextDisabled("%s", title);
      ImGui::Separator();
    };
    bool changed = false;
    for (size_t i = 0; i < presets.size(); ++i) {
      const ViewportSizePreset &p = presets[i];
      if (i == 1) section("Aspect Ratios");
      if (p.Type == Kind::Resolution && presets[i - 1].Type != Kind::Resolution) {
        // Custom entries close each group: they keep the current values and make them editable.
        if (ImGui::Selectable("Custom Ratio...", m_SizeMode == Kind::Aspect && std::strncmp(preview, "Custom", 6) == 0)) {
          m_SizeMode = Kind::Aspect;
          changed = true;
        }
        section("Fixed Resolutions");
      }
      if (ImGui::Selectable(p.Name, matches(p))) {
        m_SizeMode = p.Type;
        if (p.Type == Kind::Aspect) m_Ratio = {p.Width, p.Height};
        if (p.Type == Kind::Resolution) m_Resolution = {(int)p.Width, (int)p.Height};
        changed = true;
      }
    }
    if (ImGui::Selectable("Custom Resolution...", m_SizeMode == Kind::Resolution && std::strncmp(preview, "Custom", 6) == 0)) {
      m_SizeMode = Kind::Resolution;
      changed = true;
    }
    if (changed)
      SaveSizeSettings();
    ImGui::EndCombo();
  }

  // The values themselves, editable like the Camera component's Ratio / Resolution.
  bool edited = false;
  if (m_SizeMode == Kind::Aspect) {
    ImGui::SameLine();
    ImGui::SetNextItemWidth(48.0f);
    edited |= ImGui::DragFloat("##RatioW", &m_Ratio.x, 0.05f, 0.1f, 100.0f, "%g");
    ImGui::SameLine(0.0f, 4.0f);
    ImGui::TextDisabled(":");
    ImGui::SameLine(0.0f, 4.0f);
    ImGui::SetNextItemWidth(48.0f);
    edited |= ImGui::DragFloat("##RatioH", &m_Ratio.y, 0.05f, 0.1f, 100.0f, "%g");
    m_Ratio = glm::clamp(m_Ratio, glm::vec2(0.1f), glm::vec2(100.0f));
  } else if (m_SizeMode == Kind::Resolution) {
    ImGui::SameLine();
    ImGui::SetNextItemWidth(56.0f);
    edited |= ImGui::DragInt("##ResW", &m_Resolution.x, 1.0f, 16, kMaxSide);
    ImGui::SameLine(0.0f, 4.0f);
    ImGui::TextDisabled("x");
    ImGui::SameLine(0.0f, 4.0f);
    ImGui::SetNextItemWidth(56.0f);
    edited |= ImGui::DragInt("##ResH", &m_Resolution.y, 1.0f, 16, kMaxSide);
    m_Resolution = glm::clamp(m_Resolution, glm::ivec2(16), glm::ivec2(kMaxSide));
  }
  if (edited)
    SaveSizeSettings();

  // What the game is actually rendered at, and how it's shown (Unity's "Scale").
  ImGui::SameLine();
  ImGui::AlignTextToFramePadding();
  if (m_PanelWidth > 0 && m_PanelHeight > 0)
    ImGui::TextDisabled("%ux%u   Scale %.2fx", m_PanelWidth, m_PanelHeight, m_DisplayScale);

  // Right-aligned: bring this view to the front when Play is pressed.
  {
    SavedSize &saved = s_SavedSizes[m_SettingsKey];
    bool focus = saved.FocusOnPlay != 0;
    const char *label = "Focus on Play";
    const float width = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize(label).x;
    ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowContentRegionMax().x - width));
    if (ImGui::Checkbox(label, &focus)) {
      saved.FocusOnPlay = focus ? 1 : 0;
      ImGui::MarkIniSettingsDirty();
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Pressing Play brings this view to the front (and opens it if it's closed)");
  }
  ImGui::PopStyleVar();
}

SceneViewportPanel::SceneViewportPanel(const FramebufferSpecification &spec) {
  CE_PROFILE_FUNCTION();
  m_Framebuffer = Framebuffer::Create(spec);
}

bool SceneViewportPanel::FramebufferResized() {
  CE_PROFILE_FUNCTION();
  m_Scene->OnViewportResize(m_PanelWidth, m_PanelHeight);

  // The project's anti-aliasing (Settings > Graphics). (Asked once per change: the framebuffer
  // may settle on fewer samples than asked, where the GPU allows fewer.)
  if (Project::GetActive()) {
    const uint32_t samples = Project::GetConfig().Graphics.AntiAliasing;
    if (samples != m_Samples) {
      m_Samples = samples;
      m_Framebuffer->SetSamples(samples);
    }
  }

  if (FramebufferSpecification spec = m_Framebuffer->GetSpecification();
      m_PanelWidth > 0 &&
      m_PanelHeight > 0 && // zero sized framebuffer is invalid
      (spec.Width != m_PanelWidth || spec.Height != m_PanelHeight)) {
    m_Framebuffer->Resize(m_PanelWidth, m_PanelHeight);
    return true;
  }

  return false;
}

void SceneViewportPanel::OnImGuiRender() {
  CE_PROFILE_FUNCTION();
  if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)) {
    // Middle-click focuses. Not the wheel: FocusWindow closes open popups, so scrolling
    // a panel would close any combo open in it (the viewport now releases the mouse itself).
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle))
      ImGui::FocusWindow(ImGui::GetCurrentWindow());
  }

  m_PanelFocused = ImGui::IsWindowFocused();
  m_PanelHovered = ImGui::IsWindowHovered();

  // Capture starts with a press inside the panel and ends when every button is up.
  if (m_PanelHovered && (ImGui::IsMouseClicked(ImGuiMouseButton_Left) ||
                         ImGui::IsMouseClicked(ImGuiMouseButton_Right) ||
                         ImGui::IsMouseClicked(ImGuiMouseButton_Middle)))
    m_MouseCaptured = true;
  if (!ImGui::IsAnyMouseDown())
    m_MouseCaptured = false;

  // Leaving the viewport gives up focus straight away. Before, it kept focus (and with it the
  // mouse and shortcuts) until the next click elsewhere, and that click went to the viewport
  // first. Not while an interaction that started here is still held, or a popup is open.
  // Never while any button is down either: the panel's tab belongs to the dock node, so
  // dragging the tab reads as "focused but not hovered", and clearing focus mid-drag cancelled
  // the tab drag (and with it moving/redocking the panel). Same for window moves and splitters.
  // And never on account of an active widget: IsWindowHovered() reports false while one of the
  // window's own items is held, so on the frame a button (the size-preset combo) was released
  // the panel looked "not hovered" and dropping focus here cleared the active item, which
  // cancelled the click before the combo could open.
  // And never while a script holds the cursor locked: the UI gets no mouse then, so the panel
  // never looks hovered, and giving up focus would let go of the lock (it holds only while the
  // game view is focused) the moment it took hold.
  const bool cursorInside = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
  if (m_PanelFocused && !cursorInside && !m_MouseCaptured && !ImGui::IsAnyMouseDown() && !Input::IsCursorLockActive() &&
      !ImGui::IsAnyItemActive() &&
      !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
    ImGui::SetWindowFocus(nullptr);
    m_PanelFocused = false;
  }

  if (m_SizePresetsEnabled)
    DrawSizePresetToolbar();

  // The area the image may use, and from the preset: the render size and the shown rect.
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const ImVec2 avail = ImGui::GetContentRegionAvail();
  ImVec2 render = avail; // framebuffer size
  ImVec2 shown = avail;  // on-screen size
  switch (m_SizePresetsEnabled ? m_SizeMode : Kind::Free) {
    case Kind::Free:
      break;
    case Kind::Aspect:
      render = shown = FitAspect(avail, m_Ratio.x / m_Ratio.y);
      break;
    case Kind::Resolution: {
      const glm::vec2 res(m_Resolution);
      render = {res.x, res.y};
      // Scaled to fit the panel, up or down. (It was capped at 1x, which left a small
      // resolution, 800x600 or 720p in a big panel, sitting in a wide border.)
      const float scale = std::min(avail.x / res.x, avail.y / res.y);
      shown = {res.x * scale, res.y * scale};
      break;
    }
  }
  // A camera with its own fixed ratio/resolution then letterboxes itself inside this, centred
  // (CameraComponent::Resolve), and its UI input is offset to match (Scene::m_UIViewOrigin).
  render = {std::max(std::floor(render.x), 1.0f), std::max(std::floor(render.y), 1.0f)};
  shown = {std::floor(shown.x), std::floor(shown.y)};
  m_DisplayScale = render.x > 0.0f ? shown.x / render.x : 1.0f;

  m_PanelWidth = (uint32_t)render.x;
  m_PanelHeight = (uint32_t)render.y;

  // Centred, with letterbox bars around it when it doesn't fill the panel.
  const ImVec2 imageMin(origin.x + std::floor((avail.x - shown.x) * 0.5f),
                        origin.y + std::floor((avail.y - shown.y) * 0.5f));
  m_PanelBounds[0] = {imageMin.x, imageMin.y};
  m_PanelBounds[1] = {imageMin.x + shown.x, imageMin.y + shown.y};
  if (shown.x < avail.x || shown.y < avail.y)
    ImGui::GetWindowDrawList()->AddRectFilled(origin, ImVec2(origin.x + avail.x, origin.y + avail.y),
                                              IM_COL32(16, 16, 18, 255));

  ImGui::SetCursorScreenPos(imageMin);
  const uint64_t textureID = m_Framebuffer->GetColorAttachmentImGuiID(0);
  ImGui::Image((ImTextureID)(uint64_t)textureID, shown, ImVec2(0, 1), ImVec2(1, 0));
}
} // namespace CatEngine
