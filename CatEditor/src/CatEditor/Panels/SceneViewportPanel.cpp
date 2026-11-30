#include "SceneViewportPanel.h"

#include <imgui.h>
#include <imgui_internal.h>

namespace CatEngine {
SceneViewportPanel::SceneViewportPanel(const FramebufferSpecification &spec) {
  m_Framebuffer = Framebuffer::Create(spec);
}

bool SceneViewportPanel::FramebufferResized() {
  m_Scene->OnViewportResize(m_PanelWidth, m_PanelHeight);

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
  if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)) {
    // Middle-click focuses. Not the wheel: FocusWindow closes open popups, so scrolling
    // a panel would close any combo open in it (the viewport now releases the mouse itself).
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle))
      ImGui::FocusWindow(ImGui::GetCurrentWindow());
  }

  auto viewportMinRegion = ImGui::GetWindowContentRegionMin();
  auto viewportMaxRegion = ImGui::GetWindowContentRegionMax();
  auto viewportOffset = ImGui::GetWindowPos();
  m_PanelBounds[0] = {viewportMinRegion.x + viewportOffset.x,
                      viewportMinRegion.y + viewportOffset.y};
  m_PanelBounds[1] = {viewportMaxRegion.x + viewportOffset.x,
                      viewportMaxRegion.y + viewportOffset.y};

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
  if (m_PanelFocused && !m_PanelHovered && !m_MouseCaptured && !ImGui::IsAnyMouseDown() &&
      !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
    ImGui::SetWindowFocus(nullptr);
    m_PanelFocused = false;
  }

  ImVec2 viewportPanelSize = ImGui::GetContentRegionAvail();
  m_PanelWidth = (uint32_t)viewportPanelSize.x;
  m_PanelHeight = (uint32_t)viewportPanelSize.y;

  uint32_t textureID = m_Framebuffer->GetColorAttachmentRendererID(0);
  ImGui::Image((void *)(uint64_t)textureID,
               {(float)m_PanelWidth, (float)m_PanelHeight}, ImVec2(0, 1),
               ImVec2(1, 0));
}
} // namespace CatEngine
