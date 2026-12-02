#include "cepch.h" // IWYU pragma: keep

#include "ImGuiLayer.h"

#include "CatEngine/Editor/ImGui/EditorFonts.h"

#include "CatEngine/Editor/ImGui/CEImGui.h"

#include "CatEngine/Core/Application.h"
#include "CatEngine/Core/Input.h"

#include <imgui.h>
#include <imgui_internal.h>
#include "ImGuiBackend.h"

#include "CatEngine/Core/LoadingScreen.h"

#include <backends/imgui_impl_glfw.h>

#include <ImGuizmo.h>

namespace CatEngine {

ImGuiLayer::ImGuiLayer() : Layer("ImGuiLayer") { CE_PROFILE_FUNCTION(); }

void ImGuiLayer::OnAttach() {
  CE_PROFILE_FUNCTION();
  // Setting up ImGui
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO &io = ImGui::GetIO();
  (void)io;
  io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;

#ifndef CE_DISPLAY_WAYLAND
  io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;
#endif

  ImGui::GetCurrentContext()->NavWindowingToggleLayer = false;

  // ImGui Style
  io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
  io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;

  ImGui::StyleColorsDark(); // a complete base; the theme overrides every colour it cares about
  SetDarkThemeColors();
  SetDefaultEditorStyle();
  LoadEditorFont();

  // Panels dragged out into their own OS windows: square corners and an opaque background.
  // (After the style, which would otherwise overwrite it.)
  ImGuiStyle &style = ImGui::GetStyle();
  if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable) {
    style.WindowRounding = 0.0f;
    style.Colors[ImGuiCol_WindowBg].w = 1.0f;
  }

  Application &app = Application::Get();
  GLFWwindow *window = app.GetWindow().Get();
  ImGuiBackend::InitPlatform(window, true);
  ImGuiBackend::InitRenderer();
}

void ImGuiLayer::OnUpdate(Time ts) {
  CE_PROFILE_FUNCTION();
  ImGui::GetCurrentContext()->NavWindowingToggleLayer = false;
}

void ImGuiLayer::OnDetach() {
  CE_PROFILE_FUNCTION();
  LoadingScreen::Shutdown(); // (its ImGui context renders with the same device)
  ImGuiBackend::ShutdownRenderer();
  ImGuiBackend::ShutdownPlatform();
  ImGui::DestroyContext();
}

void ImGuiLayer::OnEvent(Event &e) {
  CE_PROFILE_FUNCTION();
  if (m_BlockKeyboardEvents) {
    ImGuiIO &io = ImGui::GetIO();
    e.Handled |= e.IsInCategory(KeyboardEventCategory) & io.WantCaptureKeyboard;
  }
  if (m_BlockMouseEvents) {
    ImGuiIO &io = ImGui::GetIO();
    e.Handled |= e.IsInCategory(MouseEventCategory) & io.WantCaptureMouse;
  }
}

void ImGuiLayer::Begin() {
  CE_PROFILE_FUNCTION();
  // A locked cursor belongs to the game: the UI doesn't see it (its position runs off without
  // bounds) until it's let go.
  ImGuiIO &io = ImGui::GetIO();
  if (Input::IsCursorLockActive())
    io.ConfigFlags |= ImGuiConfigFlags_NoMouse;
  else
    io.ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
  // While a script hides or locks the cursor, ImGui leaves it alone (its backend otherwise sets
  // it back to a normal, visible cursor every frame).
  if (Input::IsCursorOverridden())
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
  else
    io.ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
  // A saved layout asked for: loaded between frames, the only time ImGui takes it (its docking
  // is rebuilt from it as the frame starts).
  if (s_PendingIni) {
    ImGui::LoadIniSettingsFromMemory(s_PendingIni->c_str(), s_PendingIni->size());
    s_PendingIni.reset();
  }
  ImGui_ImplGlfw_NewFrame();
  ImGuiBackend::NewFrame();
  ImGui::NewFrame();
  ImGuizmo::BeginFrame();
}

void ImGuiLayer::End() {
  CE_PROFILE_FUNCTION();
  ImGuiIO &io = ImGui::GetIO();
  Application &app = Application::Get();
  io.DisplaySize = ImVec2((float)app.GetWindow().GetWidth(),
                          (float)app.GetWindow().GetHeight());

  // A locked cursor asked to stay visible: drawn where it's held (the system one is hidden).
  if (Input::IsCursorLockActive() && Input::IsCursorVisible()) {
    const auto [x, y] = Input::GetCursorLockCenter();
    const ImVec2 at(ImGui::GetMainViewport()->Pos.x + x, ImGui::GetMainViewport()->Pos.y + y);
    ImGui::RenderMouseCursor(at, ImGui::GetStyle().MouseCursorScale, ImGuiMouseCursor_Arrow, IM_COL32_WHITE,
                             IM_COL32_BLACK, IM_COL32(0, 0, 0, 48));
  }

  ImGui::Render();
  ImGuiBackend::RenderDrawData(ImGui::GetDrawData());

  if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable)
    ImGuiBackend::RenderPlatformWindows();
}
// The editor's fonts: the engine's own (Open Sans for the UI, JetBrains Mono for code) and the
// user's choices from Settings > Fonts (see EditorFonts).
void ImGuiLayer::LoadEditorFont() { CE_PROFILE_FUNCTION(); EditorFonts::Init(); }

// The editor's colours, all from the EditorTheme palette (Editor/ImGui/CEImGui.h).
void ImGuiLayer::SetDarkThemeColors() {
  CE_PROFILE_FUNCTION();
  using namespace EditorTheme;
  auto &c = ImGui::GetStyle().Colors;
  auto alpha = [](ImVec4 v, float a) { v.w = a; return v; };

  // Text
  c[ImGuiCol_Text] = Text;
  c[ImGuiCol_TextDisabled] = TextDisabled;
  c[ImGuiCol_TextSelectedBg] = alpha(Accent, 0.40f);
  c[ImGuiCol_TextLink] = AccentHovered;
  c[ImGuiCol_InputTextCursor] = Text;

  // Surfaces
  c[ImGuiCol_WindowBg] = Bg;
  c[ImGuiCol_ChildBg] = alpha(Bg, 0.0f); // children show their window through
  c[ImGuiCol_PopupBg] = BgRaised;
  c[ImGuiCol_MenuBarBg] = BgDeep;
  c[ImGuiCol_Border] = Border;
  c[ImGuiCol_BorderShadow] = ImVec4(0, 0, 0, 0);
  c[ImGuiCol_ModalWindowDimBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.55f);

  // Fields: recessed, a little lighter when hovered, darker while editing
  c[ImGuiCol_FrameBg] = Field;
  c[ImGuiCol_FrameBgHovered] = FieldHovered;
  c[ImGuiCol_FrameBgActive] = FieldActive;

  // Title bars (floating windows)
  c[ImGuiCol_TitleBg] = BgDeep;
  c[ImGuiCol_TitleBgActive] = BgDeep;
  c[ImGuiCol_TitleBgCollapsed] = BgDeep;

  // Buttons
  c[ImGuiCol_Button] = Button;
  c[ImGuiCol_ButtonHovered] = ButtonHovered;
  c[ImGuiCol_ButtonActive] = ButtonActive;

  // Headers: component foldouts, selectables, menu items, tree nodes
  c[ImGuiCol_Header] = Header;
  c[ImGuiCol_HeaderHovered] = HeaderHovered;
  c[ImGuiCol_HeaderActive] = Selection;

  // Toggles and sliders use the accent
  c[ImGuiCol_CheckMark] = AccentHovered;
  c[ImGuiCol_SliderGrab] = Accent;
  c[ImGuiCol_SliderGrabActive] = AccentHovered;

  // Separators and splitters light up with the accent when grabbed
  c[ImGuiCol_Separator] = BorderLight;
  c[ImGuiCol_SeparatorHovered] = alpha(Accent, 0.75f);
  c[ImGuiCol_SeparatorActive] = Accent;
  c[ImGuiCol_ResizeGrip] = alpha(BorderLight, 0.0f);
  c[ImGuiCol_ResizeGripHovered] = alpha(Accent, 0.6f);
  c[ImGuiCol_ResizeGripActive] = Accent;

  // Scrollbars: thin, no track
  c[ImGuiCol_ScrollbarBg] = alpha(Bg, 0.0f);
  c[ImGuiCol_ScrollbarGrab] = Rgb(78, 78, 84);
  c[ImGuiCol_ScrollbarGrabHovered] = Rgb(96, 96, 104);
  c[ImGuiCol_ScrollbarGrabActive] = Rgb(112, 112, 120);

  // Tabs: the selected tab joins its panel, with an accent line along its top (Unity 2022)
  c[ImGuiCol_Tab] = BgDeep;
  c[ImGuiCol_TabHovered] = HeaderHovered;
  c[ImGuiCol_TabSelected] = Bg;
  c[ImGuiCol_TabSelectedOverline] = Accent;
  c[ImGuiCol_TabDimmed] = BgDeep;
  c[ImGuiCol_TabDimmedSelected] = Bg;
  c[ImGuiCol_TabDimmedSelectedOverline] = alpha(BorderLight, 1.0f);

  // Docking
  c[ImGuiCol_DockingPreview] = alpha(Accent, 0.45f);
  c[ImGuiCol_DockingEmptyBg] = BgDeep;

  // Tables
  c[ImGuiCol_TableHeaderBg] = Header;
  c[ImGuiCol_TableBorderStrong] = Border;
  c[ImGuiCol_TableBorderLight] = Rgb(34, 34, 36);
  c[ImGuiCol_TableRowBg] = ImVec4(0, 0, 0, 0);
  c[ImGuiCol_TableRowBgAlt] = ImVec4(1, 1, 1, 0.025f);

  // Trees, drag and drop, keyboard navigation
  c[ImGuiCol_TreeLines] = BorderLight;
  c[ImGuiCol_DragDropTarget] = AccentHovered;
  c[ImGuiCol_NavCursor] = Accent;
  c[ImGuiCol_NavWindowingHighlight] = alpha(Text, 0.7f);
  c[ImGuiCol_NavWindowingDimBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.35f);

  // Plots
  c[ImGuiCol_PlotLines] = TextLabel;
  c[ImGuiCol_PlotLinesHovered] = AccentHovered;
  c[ImGuiCol_PlotHistogram] = Accent;
  c[ImGuiCol_PlotHistogramHovered] = AccentHovered;
}

// Sizes and shapes: compact rows like Unity's inspector, soft 3px corners, 1px edges on
// fields so they read as inputs against the panel.
void ImGuiLayer::SetDefaultEditorStyle() {
  CE_PROFILE_FUNCTION();
  auto &style = ImGui::GetStyle();

  // Spacing
  style.WindowPadding = {8, 8};
  style.FramePadding = {6, 3};
  style.CellPadding = {4, 2};
  style.ItemSpacing = {6, 4};
  style.ItemInnerSpacing = {4, 4};
  style.TouchExtraPadding = {0, 0};
  style.IndentSpacing = 14;
  style.ColumnsMinSpacing = 6;
  style.ScrollbarSize = 11;
  style.GrabMinSize = 10;

  // Borders
  style.WindowBorderSize = 1;
  style.ChildBorderSize = 1;
  style.PopupBorderSize = 1;
  style.FrameBorderSize = 1;
  style.TabBorderSize = 0;
  style.TabBarBorderSize = 1;
  style.TabBarOverlineSize = 2;
  style.SeparatorTextBorderSize = 1;
  style.ImageBorderSize = 0;
  style.DockingSeparatorSize = 2;

  // Rounding
  style.WindowRounding = 4;
  style.ChildRounding = 3;
  style.FrameRounding = 3;
  style.PopupRounding = 4;
  style.ScrollbarRounding = 6;
  style.GrabRounding = 3;
  style.TabRounding = 3;

  // Alignment
  style.WindowTitleAlign = {0.0f, 0.5f};
  style.WindowMenuButtonPosition = ImGuiDir_None; // the docking tab bar already has one
  style.ButtonTextAlign = {0.5f, 0.5f};
  style.SelectableTextAlign = {0.0f, 0.5f};
  style.SeparatorTextAlign = {0.0f, 0.5f};
  style.SeparatorTextPadding = {8, 4};

  // Tree guides in the hierarchy and foldouts
  style.TreeLinesFlags = ImGuiTreeNodeFlags_DrawLinesToNodes;
  style.TreeLinesSize = 1.0f;

  // Disabled widgets fade rather than vanish
  style.DisabledAlpha = 0.45f;
}
} // namespace CatEngine
