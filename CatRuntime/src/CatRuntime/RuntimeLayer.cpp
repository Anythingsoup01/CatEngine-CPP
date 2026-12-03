#include "RuntimeLayer.h"

#include "CatEngine/AssetManager/AssetManager.h"
#include "CatEngine/Core/Input.h"
#include "CatEngine/Core/LoadingScreen.h"
#include "CatEngine/Network/Network.h"
#include "CatEngine/Scene/SceneManager.h"
#include "CatEngine/Scripting/ScriptEngine.h"

#include <imgui.h>

namespace CatEngine {

RuntimeLayer::RuntimeLayer(std::filesystem::path project, const ApplicationCommandLineArgs &args)
    : Layer("RuntimeLayer"), m_ProjectPath(std::move(project)) {
  for (int i = 1; i + 1 < args.Count; ++i)
    if (std::string(args[i]) == "--scene")
      m_SceneArgument = args[i + 1];
  // A server or a connection the command line asks for (a server config can name the scene).
  m_Launch = Network::ParseCommandLine(args.Count, args.Args);
  if (m_Launch.Server && m_SceneArgument.empty() && !m_Launch.Config.Scene.empty())
    m_SceneArgument = m_Launch.Config.Scene;
}

void RuntimeLayer::OnAttach() {
  CE_PROFILE_FUNCTION();
  // A game keeps no UI layout (and mustn't write over the editor's imgui.ini beside it).
  if (ImGui::GetCurrentContext()) // (none when headless)
    ImGui::GetIO().IniFilename = nullptr;

  if (m_ProjectPath.empty()) {
    m_Error = "No project to play: CatRuntime <Project.catproj>, or put the game's .catproj beside it.";
    CE_API_ERROR("{}", m_Error);
    return;
  }
  LoadingScreen::Scope loading("Starting " + m_ProjectPath.stem().string());
  LoadingScreen::Status("Reading " + m_ProjectPath.filename().string());
  if (!Project::Load(m_ProjectPath)) {
    m_Error = "Couldn't open " + m_ProjectPath.string();
    CE_API_ERROR("{}", m_Error);
    return;
  }
  LoadingScreen::Status("Starting the script engine");
  ScriptEngine::GetMutable().Init(); // (compiles scripts changed since they were last built)

  // The game is drawn here, then shown over the whole window.
  FramebufferSpecification spec;
  spec.Attachments = {FramebufferTextureFormat::RGBA8, FramebufferTextureFormat::RED_INTEGER,
                      FramebufferTextureFormat::Depth};
  m_Width = std::max(1u, Application::Get().GetWindow().GetWidth());
  m_Height = std::max(1u, Application::Get().GetWindow().GetHeight());
  spec.Width = m_Width;
  spec.Height = m_Height;
  spec.Samples = Project::GetConfig().Graphics.AntiAliasing;
  m_Framebuffer = Framebuffer::Create(spec);

  // Scripts change scene through the SceneManager: made at the end of a frame (OnUpdate).
  SceneManager::SetLoader([this](AssetHandle scene) { ChangeScene(scene); });
  const AssetHandle first = ChooseFirstScene();
  if (!first) {
    m_Error = "No scene to play: pick a start scene in the editor (Settings > Scenes).";
    CE_API_ERROR("{}", m_Error);
    return;
  }
  ChangeScene(first);
  // --server / --server-config / --connect (once the scene is playing: its objects are what the
  // network keeps).
  Network::Start(m_Launch);
}

AssetHandle RuntimeLayer::ChooseFirstScene() const {
  if (!m_SceneArgument.empty()) {
    if (const AssetHandle named = SceneManager::FindScene(m_SceneArgument))
      return named;
    CE_API_WARN("--scene {}: no scene is called that; playing the start scene", m_SceneArgument);
  }
  if (const AssetHandle start = SceneManager::GetStartScene())
    return start;
  // A project without a start scene yet: the scene last open in the editor.
  const auto &open = Project::GetConfig().OpenScenes;
  for (auto it = open.rbegin(); it != open.rend(); ++it)
    if (SceneManager::GetSceneName(*it).size())
      return *it;
  return 0;
}

void RuntimeLayer::ChangeScene(AssetHandle scene) {
  CE_PROFILE_FUNCTION();
  Ref<Scene> saved = AssetManager::GetAsset<Scene>(scene);
  if (!saved) {
    CE_API_ERROR("Couldn't load scene {}", (uint64_t)scene);
    return;
  }
  // A fresh copy: the asset stays as saved, so the scene can be loaded again from the start.
  Ref<Scene> next = CreateRef<Scene>();
  saved->CopyTo(next);

  // The one being left stops first (its scripts' OnDestroy, its physics), then the new one
  // starts (physics, then its scripts' OnStart).
  StopScene();
  m_Scene = next;
  m_SceneHandle = scene;
  ScriptEngine::GetMutable().SetSceneContext(m_Scene);
  m_Scene->OnViewportResize(m_Width, m_Height);
  m_Scene->OnRuntimeStart();
  SceneManager::SetActiveScene(scene);
  CE_API_INFO("Scene: {}", SceneManager::GetSceneName(scene));
}

void RuntimeLayer::StopScene() {
  CE_PROFILE_FUNCTION();
  if (!m_Scene)
    return;
  m_Scene->OnRuntimeStop();
  m_Scene = nullptr;
}

void RuntimeLayer::OnDetach() {
  CE_PROFILE_FUNCTION();
  SceneManager::SetLoader(nullptr);
  SceneManager::CancelPending();
  StopScene();
  Input::ResetCursor();
}

void RuntimeLayer::ResizeFramebuffer() {
  const Window &window = Application::Get().GetWindow();
  const uint32_t w = window.GetWidth(), h = window.GetHeight();
  if (w == 0 || h == 0 || (w == m_Width && h == m_Height))
    return; // (minimized, or unchanged)
  m_Width = w;
  m_Height = h;
  m_Framebuffer->Resize(w, h);
  if (m_Scene)
    m_Scene->OnViewportResize(w, h);
}

// The game's UI from the window: the pointer (Y-up, in the game's pixels), buttons, keys.
void RuntimeLayer::PushUIInput() {
  UIInputFrame f;
  const auto [x, y] = Input::GetMousePosition();
  f.PointerValid = Application::Get().GetWindow().IsFocused() && x >= 0.0f && y >= 0.0f && x < (float)m_Width &&
                   y < (float)m_Height && !Input::IsCursorLockActive();
  f.PointerPos = {x, (float)m_Height - y};
  f.Buttons = {Input::IsMouseButtonPressed(MouseCode::ButtonLeft), Input::IsMouseButtonPressed(MouseCode::ButtonRight),
               Input::IsMouseButtonPressed(MouseCode::ButtonMiddle)};
  // The wheel (not the mouse's movement: that scrolled whatever the pointer passed over).
  const auto [wheelX, wheelY] = Input::GetMouseWheel();
  f.Scroll = f.PointerValid ? glm::vec2(wheelX, wheelY) : glm::vec2(0.0f);
  if (Input::WasKeyTyped(KeyCode::Up)) f.Move = UINavDirection::Up;
  if (Input::WasKeyTyped(KeyCode::Down)) f.Move = UINavDirection::Down;
  if (Input::WasKeyTyped(KeyCode::Left)) f.Move = UINavDirection::Left;
  if (Input::WasKeyTyped(KeyCode::Right)) f.Move = UINavDirection::Right;
  f.Submit = Input::WasKeyTyped(KeyCode::Enter) || Input::WasKeyTyped(KeyCode::KPEnter);
  f.Cancel = Input::WasKeyTyped(KeyCode::Escape);
  f.TabNext = Input::WasKeyTyped(KeyCode::Tab) && !Input::IsModifierDown(KeyMod::Shift);
  f.TabPrev = Input::WasKeyTyped(KeyCode::Tab) && Input::IsModifierDown(KeyMod::Shift);
  m_Scene->SetUIInput(f);
}

void RuntimeLayer::OnUpdate(Time deltaTime) {
  CE_PROFILE_FUNCTION();
  if (!m_Scene || !m_Framebuffer)
    return;
  ResizeFramebuffer();
  m_Framebuffer->Bind();
  RenderCommand::Clear({0.0f, 0.0f, 0.0f, 1.0f});
  PushUIInput();
  m_Scene->OnUpdateRuntime(deltaTime, {(float)m_Width, (float)m_Height});
  m_Framebuffer->Unbind();
  // A scene change a script asked for this frame, now that its update is over.
  SceneManager::ProcessPending();
}

void RuntimeLayer::OnImGuiDraw() {
  CE_PROFILE_FUNCTION();
  ImGuiViewport *viewport = ImGui::GetMainViewport();
  ImDrawList *draw = ImGui::GetBackgroundDrawList(viewport);
  // The cursor shape a script asked for (a link under a web page's pointer).
  if (!Input::IsCursorOverridden() && Input::GetCursorShape() != Input::CursorShape::Arrow)
    ImGui::SetMouseCursor(Input::GetCursorShape() == Input::CursorShape::Hand ? ImGuiMouseCursor_Hand
                                                                              : ImGuiMouseCursor_TextInput);
  if (m_Scene && m_Framebuffer) {
    // The game's image over the whole window (stored bottom row first: flipped).
    draw->AddImage((ImTextureID)m_Framebuffer->GetColorAttachmentImGuiID(0), viewport->Pos,
                   ImVec2(viewport->Pos.x + viewport->Size.x, viewport->Pos.y + viewport->Size.y), ImVec2(0, 1), ImVec2(1, 0));
    Network::DrawStatsOverlay();
    return;
  }
  // Nothing to play: say why.
  draw->AddRectFilled(viewport->Pos, ImVec2(viewport->Pos.x + viewport->Size.x, viewport->Pos.y + viewport->Size.y),
                      IM_COL32(18, 18, 22, 255));
  const char *text = m_Error.empty() ? "Loading..." : m_Error.c_str();
  const ImVec2 size = ImGui::CalcTextSize(text);
  draw->AddText(ImVec2(viewport->Pos.x + (viewport->Size.x - size.x) * 0.5f, viewport->Pos.y + (viewport->Size.y - size.y) * 0.5f),
                IM_COL32(220, 220, 225, 255), text);
}

void RuntimeLayer::OnEvent(Event &e) { CE_PROFILE_FUNCTION(); }

} // namespace CatEngine
