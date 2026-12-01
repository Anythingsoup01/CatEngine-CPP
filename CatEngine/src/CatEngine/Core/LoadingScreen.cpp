#include "cepch.h" // IWYU pragma: keep

#include "LoadingScreen.h"

#include "CatEngine/Core/Application.h"

#include "CatEngine/ImGui/ImGuiBackend.h"

#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace CatEngine {

namespace {

struct LoadingState {
  std::vector<std::string> Titles; // open scopes, outermost first
  std::string StatusText;
  size_t Done = 0, Total = 0; // Total 0 = no known progress (the bar animates)
  bool Planned = false;       // Total is the whole job's (SetPlan), not one phase's
  double LastFrame = -1.0;
  ImGuiContext *Context = nullptr; // its own ImGui context: loads can start mid-frame
};

LoadingState s_Loading;

constexpr double kFrameInterval = 1.0 / 30.0; // enough to look alive without slowing the load

} // namespace

void LoadingScreen::Begin(const std::string &title) {
  CE_PROFILE_FUNCTION();
  if (s_Loading.Titles.empty()) {
    s_Loading.StatusText.clear();
    s_Loading.LastFrame = -1.0;
    s_Loading.Done = s_Loading.Total = 0;
    s_Loading.Planned = false;
  }
  s_Loading.Titles.push_back(title);
  RenderIfDue(/*force*/ true);
}

void LoadingScreen::End() {
  CE_PROFILE_FUNCTION();
  if (s_Loading.Titles.empty())
    return;
  s_Loading.Titles.pop_back();
  if (s_Loading.Titles.empty()) {
    s_Loading.Done = s_Loading.Total = 0;
    s_Loading.Planned = false;
  }
}

void LoadingScreen::Status(const std::string &text) {
  CE_PROFILE_FUNCTION();
  if (s_Loading.Titles.empty())
    return;
  s_Loading.StatusText = text;
  RenderIfDue(false);
}

void LoadingScreen::SetPlan(size_t total, size_t done) {
  CE_PROFILE_FUNCTION();
  if (s_Loading.Titles.empty())
    return;
  s_Loading.Total = total;
  s_Loading.Done = std::min(done, total);
  s_Loading.Planned = total > 0;
  RenderIfDue(/*force*/ true);
}

bool LoadingScreen::HasPlan() { CE_PROFILE_FUNCTION(); return !s_Loading.Titles.empty() && s_Loading.Planned; }

void LoadingScreen::Step(const std::string &text) {
  CE_PROFILE_FUNCTION();
  if (s_Loading.Titles.empty())
    return;
  s_Loading.StatusText = text;
  if (s_Loading.Planned)
    s_Loading.Done = std::min(s_Loading.Done + 1, s_Loading.Total); // a miscount never overshoots
  RenderIfDue(false);
}

void LoadingScreen::Progress(size_t done, size_t total, const std::string &text) {
  CE_PROFILE_FUNCTION();
  if (s_Loading.Titles.empty())
    return;
  if (s_Loading.Planned) { // the plan's bar wins; just the text
    s_Loading.StatusText = text;
    RenderIfDue(false);
    return;
  }
  s_Loading.Done = done;
  s_Loading.Total = total;
  s_Loading.StatusText = text;
  RenderIfDue(false);
}

bool LoadingScreen::IsActive() { CE_PROFILE_FUNCTION(); return !s_Loading.Titles.empty(); }

void LoadingScreen::RenderIfDue(bool force) {
  CE_PROFILE_FUNCTION();
  if (s_Loading.Titles.empty())
    return;
  const double now = glfwGetTime();
  if (!force && s_Loading.LastFrame >= 0.0 && now - s_Loading.LastFrame < kFrameInterval)
    return;
  const double delta = s_Loading.LastFrame < 0.0 ? kFrameInterval : now - s_Loading.LastFrame;
  s_Loading.LastFrame = now;

  ImGuiContext *editor = ImGui::GetCurrentContext();
  if (!editor)
    return; // before the editor's ImGui exists: nothing to draw with

  // Its own context with the editor's style (the editor's may be in the middle of a frame: a
  // scene opened from a menu loads during the editor's UI pass) and its own copy of the editor
  // font. Sharing the editor's atlas fails on the start-up load: that atlas is only initialised
  // once the editor has drawn its first frame (Builder->FrameCount stays -1 until then).
  if (!s_Loading.Context) {
    s_Loading.Context = ImGui::CreateContext();
    ImGui::SetCurrentContext(s_Loading.Context);
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    const std::filesystem::path font = Application::Get().GetMainPath() / "Resources/Fonts/OpenSans-Regular.ttf";
    std::error_code ec;
    ImFont *loaded = std::filesystem::exists(font, ec) ? io.Fonts->AddFontFromFileTTF(font.string().c_str(), 16.0f) : nullptr;
    if (loaded) {
      io.FontDefault = loaded;
      ImGui::GetStyle().FontSizeBase = 16.0f;
    } else {
      io.Fonts->AddFontDefault();
    }
    ImGuiBackend::InitRenderer();
  }
  ImGui::SetCurrentContext(s_Loading.Context);
  {
    // The editor's look, but this context's own font size.
    const float fontSize = ImGui::GetStyle().FontSizeBase;
    ImGui::GetStyle() = editor->Style;
    ImGui::GetStyle().FontSizeBase = fontSize;
  }
  ImGui::GetIO().DeltaTime = (float)std::clamp(delta, 1.0 / 240.0, 0.25);
  Render();
  ImGui::SetCurrentContext(editor);

  // Keep the window responsive (the OS flags windows that stop handling events). Application
  // drops input while loading, so nothing reaches the editor mid-load.
  glfwPollEvents();
}

void LoadingScreen::Render() {
  CE_PROFILE_FUNCTION();
  GLFWwindow *window = Application::Get().GetWindow().Get();
  int windowW = 0, windowH = 0, fbW = 0, fbH = 0;
  glfwGetWindowSize(window, &windowW, &windowH);
  glfwGetFramebufferSize(window, &fbW, &fbH);
  if (windowW <= 0 || windowH <= 0 || fbW <= 0 || fbH <= 0)
    return; // minimized

  ImGuiIO &io = ImGui::GetIO();
  io.DisplaySize = ImVec2((float)windowW, (float)windowH);
  io.DisplayFramebufferScale = ImVec2((float)fbW / windowW, (float)fbH / windowH);

  ImGuiBackend::NewFrame();
  ImGui::NewFrame();

  ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
  ImGui::SetNextWindowSize(io.DisplaySize);
  ImGui::Begin("##Loading", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoInputs);
  {
    const float width = std::min(520.0f, io.DisplaySize.x - 40.0f);
    const float lineH = ImGui::GetTextLineHeightWithSpacing();
    ImGui::SetCursorPos(ImVec2((io.DisplaySize.x - width) * 0.5f, io.DisplaySize.y * 0.5f - lineH * 3.0f));
    ImGui::BeginGroup();

    // The outermost task large ("Opening CatVenture"), the current one under it ("Loading CatScene").
    ImGui::SetWindowFontScale(1.5f);
    ImGui::TextUnformatted(s_Loading.Titles.front().c_str());
    ImGui::SetWindowFontScale(1.0f);
    if (s_Loading.Titles.size() > 1)
      ImGui::TextDisabled("%s", s_Loading.Titles.back().c_str());
    else
      ImGui::Dummy(ImVec2(0.0f, ImGui::GetTextLineHeight()));

    std::string overlay;
    float fraction;
    if (s_Loading.Total > 0) {
      fraction = std::clamp((float)s_Loading.Done / (float)s_Loading.Total, 0.0f, 1.0f);
      overlay = std::to_string(s_Loading.Done) + " / " + std::to_string(s_Loading.Total);
    } else {
      fraction = -1.0f * (float)ImGui::GetTime(); // negative: ImGui's indeterminate animation
    }
    ImGui::ProgressBar(fraction, ImVec2(width, ImGui::GetFrameHeight() * 0.8f),
                       overlay.empty() ? "" : overlay.c_str());

    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
    ImGui::TextDisabled("%s", s_Loading.StatusText.empty() ? "Working..." : s_Loading.StatusText.c_str());
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
  }
  ImGui::End();
  ImGui::Render();

  // Straight to the window, leaving what the editor had bound (and recorded) as it was.
  const ImVec4 bg = ImGui::GetStyle().Colors[ImGuiCol_WindowBg];
  ImGuiBackend::PresentNow(ImGui::GetDrawData(), ImVec4(bg.x, bg.y, bg.z, 1.0f), fbW, fbH);
}

void LoadingScreen::Shutdown() {
  CE_PROFILE_FUNCTION();
  if (!s_Loading.Context)
    return;
  ImGuiContext *previous = ImGui::GetCurrentContext();
  ImGui::SetCurrentContext(s_Loading.Context);
  ImGuiBackend::ShutdownRenderer();
  ImGui::DestroyContext(s_Loading.Context);
  s_Loading.Context = nullptr;
  ImGui::SetCurrentContext(previous == s_Loading.Context ? nullptr : previous);
}

} // namespace CatEngine
