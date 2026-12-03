#include "EditorLayer.h"

#include "CatEngine/XR/XR.h"
#include "CatEngine/Database/Database.h"
#include "CatEngine/Editor/Panels/XRBindsPanel.h"
#include "CatEngine/Scripting/ScriptRequirements.h"
#include "CatEngine/Scene/SceneManager.h"
#include "CatEngine/Editor/EditorLayouts.h"
#include "CatEngine/AssetManager/AssetTypeInfo.h"
#include <misc/cpp/imgui_stdlib.h>
#include "CatEngine/ImGui/ImGuiLayer.h"
#include "CatEngine/Build/GameBuilder.h"
#include "CatEngine/FileDialog/FileDialog.h"
#include <Capybara/Core/Capybara.h>
#include <sys/wait.h>

#include <algorithm>
#include <cctype>
#include <unistd.h>

#include "CatEngine/Renderer/Mesh.h"
#include <glm/gtc/quaternion.hpp>

#include <yaml-cpp/yaml.h>

#include "CatEngine/Core/Diagnostics.h"
#include "CatEngine/Core/LoadingScreen.h"
#include "CatEngine/Scene/SceneSerializer.h"
#include "CatEngine/Scripting/EditorScripting.h"
#include "CatEngine/Scene/SceneSnapshot.h"
#include "CatEngine/Editor/ImGui/CEImGui.h"

#include "CatEngine/AssetManager/AssetManager.h"

#include "CatEngine/Editor/IconManager.h"
#include "CatEngine/Editor/PanelManager.h"
#include "CatEngine/Editor/Panels/AssetBrowserPanel.h"
#include "CatEngine/Editor/Panels/ConsolePanel.h"
#include "CatEngine/Editor/Panels/InpectorPanel.h"
#include "CatEngine/Editor/Panels/SceneHierarchyPanel.h"
#include "CatEngine/Editor/Panels/AtlasEditorPanel.h"
#include "CatEngine/Editor/Panels/AudioMixerPanel.h"
#include "CatEngine/Editor/Panels/AnimationPanel.h"
#include "CatEngine/Editor/Panels/AnimatorPanel.h"
#include "CatEngine/Editor/Panels/PackageManagerPanel.h"
#include "CatEngine/Editor/Panels/BuildPanel.h"
#include "CatEngine/Packages/PackageManager.h"
#include "CatEngine/Editor/Panels/SettingsPanel.h"
#include "CatEngine/Editor/EditorPreferences.h"
#include "CatEngine/Editor/EditorExtensions.h"
#include "CatEngine/Module/ModuleManager.h"
#include "CatEngine/Prefab/PrefabManager.h"

#include <glm/gtc/type_ptr.hpp>

#include <imgui.h>
#include <imgui_internal.h>

#include <ImGuizmo.h>

namespace CatEngine {
void EditorLayer::OnAttach() {
  CE_PROFILE_FUNCTION();
  s_Instance = this;

  IconManager::Init();

  FramebufferSpecification fbSpec;
  fbSpec.Attachments = {FramebufferTextureFormat::RGBA8,
                        FramebufferTextureFormat::RED_INTEGER,
                        FramebufferTextureFormat::Depth};
  fbSpec.Width = 1280;
  fbSpec.Height = 720;
  m_SceneViewportPanel = SceneViewportPanel(fbSpec);
  m_SceneCameraPanel = SceneViewportPanel(fbSpec);
  m_SceneCameraPanel.EnableSizePresets("Main Camera (preview)");
  SetViewportTool(m_Tool); // the gizmo matches the default tool from the start
  // New objects appear where the scene view is looking, on the grid's plane.
  SceneHierarchyPanel::s_SpawnPoint = [this] { return GridPoint(m_EditorCamera.GetFocalPoint()); };
  SetViewMode(m_ViewMode, /*snapCamera*/ false); // and the camera matches the default 2D mode
  SetupEditorScripting();

  m_EditorScene = CreateRef<Scene>();

  m_MouseInUse = false;

  m_SceneViewportPanel.SetContext(m_EditorScene);
  m_SceneCameraPanel.SetContext(m_EditorScene);
  ScriptEngine::GetMutable().SetSceneContext(m_EditorScene);
  m_CurrentScene = m_EditorScene;
  m_PanelManager = CreateScope<PanelManager>();

  m_PanelManager->AddPanel<SceneHierarchyPanel>("SceneHierarchyPanel", true);
  m_PanelManager->AddPanel<InspectorPanel>("InspectorPanel", true);
  m_PanelManager->AddPanel<AssetBrowserPanel>("AssetBrowserPanel", true);
  m_PanelManager->AddPanel<ConsolePanel>("ConsolePanel", true);
  m_PanelManager->AddPanel<AtlasEditorPanel>("AtlasEditorPanel", false);
  m_PanelManager->AddPanel<SettingsPanel>("SettingsPanel", false);
  m_PanelManager->AddPanel<AudioMixerPanel>("AudioMixerPanel", false);
  m_PanelManager->AddPanel<AnimationPanel>("AnimationPanel", false);
  m_PanelManager->AddPanel<AnimatorPanel>("AnimatorPanel", false);
  m_PanelManager->AddPanel<PackageManagerPanel>("PackageManagerPanel", false);
  m_PanelManager->AddPanel<XRBindsPanel>("XRBindsPanel", false);
  {
    auto build = m_PanelManager->AddPanel<BuildPanel>("BuildPanel", false);
    build->OnBuild = [this](bool run) { BuildGame(/*pickFolder*/ false, run); };
    build->OnSwitchPlatform = [this](const BuildPanel::Switch &to) { SwitchBuildPlatform(to); };
  }
  // The enabled modules (Modules.ini) add their panels and hooks, before the saved layout below
  // restores them.
  ModuleManager::LoadEnabled();

  // Last session's panels: which were open and their state (open atlas/shader, locks, zoom...).
  // Extra inspectors ("InspectorPanel#3") are made again here.
  m_PanelManager->SetPanelFactory([this](const std::string &id) -> Ref<EditorPanel> {
    if (id.rfind("InspectorPanel#", 0) != 0)
      return nullptr;
    int number = 0;
    if (std::from_chars(id.data() + 15, id.data() + id.size(), number).ec != std::errc() || number < 2)
      return nullptr;
    m_InspectorCount = std::max(m_InspectorCount, number); // the next new one gets a fresh number
    auto inspector = CreateRef<InspectorPanel>();
    inspector->SetWindowName("Inspector##" + id, /*closable*/ true);
    return inspector;
  });
  m_PanelManager->Deserialize();

  // The camera before the project: opening it restores where the camera was in its scene
  // (made after, it threw that away and every launch started from the default view).
  m_EditorCamera = EditorCamera(30.f, 1.778f, 0.1f, 1000.f);

  auto commandLineArgs = Application::Get().GetSpecification().CommandlineArgs;
  // CatEditor <Project.catproj>, or CatEditor --new-project <folder> <name> (CatHub opens and
  // makes projects this way).
  if (commandLineArgs.Count > 3 && std::string(commandLineArgs[1]) == "--new-project") {
    // (then, optionally: --template 2d|3d|vr)
    ProjectTemplate type = ProjectTemplate::TwoD;
    for (int i = 4; i + 1 < (int)commandLineArgs.Count; ++i)
      if (std::string(commandLineArgs[i]) == "--template" && !ParseProjectTemplate(commandLineArgs[i + 1], type))
        CE_CLI_WARN("No template called '{}' (2d, 3d or vr): making a 2D project", commandLineArgs[i + 1]);
    CreateProject(commandLineArgs[2], commandLineArgs[3], type);
    m_ProjectPromptShown = true;
  } else if (commandLineArgs.Count > 1) {
    auto projectFilePath = commandLineArgs[1];
    OpenProject(projectFilePath); // sets m_ProjectActive only if it loaded
    m_ProjectPromptShown = true;
    // CatEditor <Project.catproj> --build <Platform> [--arch A] [--device D] [--out DIR]: builds
    // the game, says how it went (stdout), and quits. (For scripts and CI: no clicking.)
    for (int i = 2; i < (int)commandLineArgs.Count; ++i) {
      const std::string arg = commandLineArgs[i];
      const bool hasValue = i + 1 < (int)commandLineArgs.Count;
      if (arg == "--build" && hasValue)
        m_CommandLineBuild.Platform = commandLineArgs[++i];
      else if (arg == "--arch" && hasValue)
        m_CommandLineBuild.Architecture = commandLineArgs[++i];
      else if (arg == "--device" && hasValue)
        m_CommandLineBuild.Device = commandLineArgs[++i];
      else if (arg == "--out" && hasValue)
        m_CommandLineBuild.Output = commandLineArgs[++i];
    }
    m_CommandLineBuild.Pending = !m_CommandLineBuild.Platform.empty();
  }
}

// Build Settings' Switch Platform (or Recompile Now, the platform having been updated): the
// project made to fit the platform, then everything compiled and loaded again for it. What's
// compiled is thrown away (the scripts' build, imported caches) and the editor restarts on the
// project, so nothing made for the last platform, or the last version of this one, stays.
void EditorLayer::SwitchBuildPlatform(const BuildPanel::Switch &to) {
  if (m_SceneState != SceneState::Edit || !Project::GetActive())
    return;
  ProjectConfig &config = Project::GetConfig();
  config.Player.BuildPlatform = to.Platform;
  config.Player.BuildArchitecture = to.Architecture;
  config.Player.BuildDevice = to.Device;
  config.Player.BuildPlatformVersion = to.Version;
  // A renderer the platform doesn't run: its first.
  const std::string renderer = RenderAPI::GetName(config.Renderer);
  if (!to.Renderers.empty() && std::find(to.Renderers.begin(), to.Renderers.end(), renderer) == to.Renderers.end()) {
    const RenderAPI::API api = RenderAPI::FromName(to.Renderers.front());
    if (api != RenderAPI::API::None) {
      CE_CLI_INFO("Build platform: the renderer is now {} ({} doesn't run {})", to.Renderers.front(), to.Platform, renderer);
      config.Renderer = api;
    }
  }
  CE_CLI_INFO("Build platform: {} ({} {}{}): compiling and loading everything again", to.Reason, to.Platform,
              to.Architecture, to.Device.empty() ? "" : ", " + to.Device);
  if (!m_LoadedPrefab)
    SaveScene();
  SaveProject();
  ClearCompiledCaches();
  Application::Get().Restart({Project::GetProjectFilePath().string()});
}

// What's been compiled or imported for the project (made again when it's next opened): the
// scripts' build (.capy) and every imported cache (.cache), packages' included.
void EditorLayer::ClearCompiledCaches() {
  std::error_code ec;
  const std::filesystem::path assets = Project::GetAssetDirectory();
  std::vector<std::filesystem::path> caches;
  for (auto it = std::filesystem::recursive_directory_iterator(assets, ec);
       !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
    if (!it->is_directory())
      continue;
    const std::string name = it->path().filename().string();
    if (name == ".capy" || name == ".cache") {
      caches.push_back(it->path());
      it.disable_recursion_pending();
    } else if (name == ".git") {
      it.disable_recursion_pending();
    }
  }
  // (and the scripts built for other platforms' targets: GameBuilder's)
  if (const auto targets = Project::GetProjectDirectory() / ".capy-targets"; std::filesystem::exists(targets, ec))
    caches.push_back(targets);
  for (const auto &cache : caches) {
    std::filesystem::remove_all(cache, ec);
    CE_CLI_INFO("Build platform: cleared {}", cache.string());
  }
}

// On opening a project: its active build platform, if it moved on to another version since the
// project switched to it (CatHub updated it), is switched to again: everything compiled anew.
bool EditorLayer::CheckBuildPlatformVersion() {
  if (!Project::GetActive())
    return false;
  PlayerSettings &player = Project::GetConfig().Player;
  const GameBuilder::PlatformInfo *platform = player.BuildPlatform.empty() ? nullptr : GameBuilder::FindPlatform(player.BuildPlatform);
  if (!platform || platform->Version == player.BuildPlatformVersion)
    return false;
  if (player.BuildPlatformVersion.empty()) { // (a project from before versions were kept: this one)
    player.BuildPlatformVersion = platform->Version;
    Project::SaveActive();
    return false;
  }
  GameBuilder::RefreshTargets();
  platform = GameBuilder::FindPlatform(player.BuildPlatform);
  BuildPanel::Switch to{player.BuildPlatform, player.BuildArchitecture, player.BuildDevice, platform->Version, {},
                        platform->DisplayName + " was updated"};
  for (const CatBuild::Target &target : platform->Targets)
    if (target.Architecture == player.BuildArchitecture && target.Device == player.BuildDevice)
      to.Renderers = target.Renderers;
  SwitchBuildPlatform(to);
  return true;
}

// The command line's --build, once the project is open and its scripts are built.
void EditorLayer::RunCommandLineBuild() {
  CommandLineBuild &b = m_CommandLineBuild;
  if (!b.Pending || ++b.Frames < 3 || ScriptEngine::IsCompiling())
    return;
  b.Pending = false;
  if (!m_ProjectActive || !Project::GetActive()) {
    std::printf("BUILD FAILED: the project didn't open\n");
  } else {
    const std::filesystem::path out = b.Output.empty()
                                          ? (Project::GetConfig().Player.BuildDirectory.empty()
                                                 ? Project::GetProjectDirectory() / "Build"
                                                 : std::filesystem::path(Project::GetConfig().Player.BuildDirectory))
                                          : std::filesystem::path(b.Output);
    const GameBuilder::Result result = GameBuilder::Build(b.Platform, b.Architecture, b.Device, out);
    for (const std::string &step : result.Steps)
      std::printf("Build: %s\n", step.c_str());
    if (result.Succeeded)
      std::printf("BUILD SUCCEEDED: %s\n", result.Folder.string().c_str());
    else
      std::printf("BUILD FAILED: %s\n", result.Error.c_str());
  }
  std::fflush(stdout);
  Application::Get().Close();
}

void EditorLayer::OnDetach() {
  CE_PROFILE_FUNCTION();
  // Quitting while the game runs: it stops first, so the editing scene (and its camera) is
  // what's saved, and the running scene shuts down while scripting and physics are still up.
  if (m_SceneState == SceneState::Play || m_SceneState == SceneState::Pause)
    OnSceneStop();
  else if (m_SceneState == SceneState::Simulate)
    OnSceneSimulateStop();
  if (m_PanelManager)
    m_PanelManager->Serialize(); // the panels' layout and state, for next time
  // Quitting keeps the open scenes and where the camera was.
  if (m_ProjectActive && Project::GetActive()) {
    StoreSceneCamera();
    Project::SaveActive();
  }
  ModuleManager::UnloadAll(); // (after the panels saved their state)
  s_Instance = nullptr;
}

void EditorLayer::OnUpdate(Time deltaTime) {
  CE_PROFILE_FUNCTION();
  m_DeltaTime = deltaTime;
  RunCommandLineBuild();
  // The code editors follow the open project's settings (Settings > Code Editor).
  ModuleManager::Update(deltaTime);

  // The mouse belongs to the viewport only while it's under the cursor (or held by a drag that
  // started there). Focus alone no longer counts, so moving onto another panel hands the mouse
  // over immediately. The keyboard follows focus or hover.
  m_BlockMouseEvents = !m_SceneViewportPanel.OwnsMouse();
  m_BlockKeyboardEvents = !(m_SceneViewportPanel.IsFocused() || m_SceneViewportPanel.IsHovered());

  if (m_ProjectActive) {
    PackageManager::Update(); // (finishes package installs fetched in the background)
    if (m_PendingXRRig)
      PlaceXRRigWhenReady();
    Project::GetActive()->UpdateAssetManager();
    // The camera preview lays the UI out for its own size and camera: it goes first, so the
    // layout left for the rest of the frame (framing with F, the UI overlays and handles,
    // picking) is the scene view's, the one on screen.
    if (m_SceneState == SceneState::Edit)
      OnUpdateMainCameraPreview(deltaTime);
    OnUpdateEditor(deltaTime);
    switch (m_SceneState) {
      case SceneState::Edit: {
        ScriptEngine::GetMutable().PollJIT();
        // Scripts rebuilt (their Required lists may have changed) or another scene open: what
        // the scripts require is added wherever it's missing.
        if (const uint64_t generation = Capybara::Capybara::GetGeneration();
            m_EditorScene && (generation != m_RequirementsGeneration || m_EditorScene.get() != m_RequirementsScene)) {
          m_RequirementsGeneration = generation;
          m_RequirementsScene = m_EditorScene.get();
          ScriptRequirements::ApplyAll(*m_EditorScene);
        }
        break;
      }
      case SceneState::Play: {
        OnUpdateRuntime(deltaTime);
        break;
      }
      case SceneState::Simulate: {
        OnUpdateSimulation(deltaTime);
        break;
      }
      case SceneState::Pause: {
        OnUpdateRuntime(deltaTime);
        break;
      }
    }
    // The window's title: the project and scene, '*' where there are unsaved changes.
    {
      auto am = Project::GetActive()->GetEditorAssetManager();
      std::string title = "CatEditor - " + Project::GetConfig().Name + (am->HasUnsavedChanges() ? "*" : "");
      if (m_CurrentSceneHandle)
        title += " - " + am->GetMetaData(m_CurrentSceneHandle).AssetName + (am->IsDirty(m_CurrentSceneHandle) ? "*" : "");
      Application::Get().GetWindow().SetTitle(title);
    }
    // A scene change a script asked for this frame, now that its update is over.
    if (m_SceneState == SceneState::Play || m_SceneState == SceneState::Pause)
      SceneManager::ProcessPending();
  } else if (!m_ProjectPromptShown) {
    // Once at start-up. Cancelling leaves the welcome screen (UI_WelcomeScreen), instead of
    // re-opening the dialog every frame and drawing panels for a project that doesn't exist.
    m_ProjectPromptShown = true;
    OpenProject();
  }
}

void EditorLayer::OnImGuiDraw() {

  CE_PROFILE_FUNCTION();

  // No project: none of the panels have anything to show (and they'd reach for one).
  if (!m_ProjectActive) {
    UI_WelcomeScreen();
    return;
  }

  // Submitted before the dockspace host: a viewport side bar shrinks the work area the host
  // fills, so every docked panel (the console included) sits above it.
  UI_StatusBar();

  static bool dockspaceOpen = true;
  static ImGuiDockNodeFlags dockspace_flags = ImGuiDockNodeFlags_None;

  ImGuiWindowFlags window_flags =
      ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoDocking;

  {
    const ImGuiViewport *viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::SetNextWindowViewport(viewport->ID);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    window_flags |= ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                    ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove;
    window_flags |=
        ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus;
  }

  if (dockspace_flags & ImGuiDockNodeFlags_PassthruCentralNode)
    window_flags |= ImGuiWindowFlags_NoBackground;

  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
  // The menu bar's height comes from the host window's frame padding when it begins.
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8.0f, 7.0f));
  ImGui::Begin("MyDockSpace", &dockspaceOpen, window_flags);
  ImGui::PopStyleVar(4);
  {
    // Submit the DockSpace
    ImGuiIO &io = ImGui::GetIO();
    if (io.ConfigFlags & ImGuiConfigFlags_DockingEnable) {
      ImGuiID dockspace_id = ImGui::GetID("MyDockSpace");
      // The selections as the layout was loaded, before the first frame draws into the nodes.
      if (!m_SavedTabsSettled && ImGui::GetFrameCount() <= 1) {
        ImGuiContext &g = *ImGui::GetCurrentContext();
        for (int n = 0; n < g.DockContext.Nodes.Data.Size; n++)
          if (auto *node = (ImGuiDockNode *)g.DockContext.Nodes.Data[n].val_p; node && node->SelectedTabId)
            m_SavedSelectedTabs[node->ID] = node->SelectedTabId;
      }
      // The first load: with no layout saved (a fresh install has no imgui.ini; it's the user's,
      // not in the repository) the panels would float wherever ImGui put them. The Default
      // preset instead. (Checked once, after imgui.ini was read on the first frame; a dockspace
      // that was never split counts as none.)
      if (!m_InitialLayoutChecked) {
        m_InitialLayoutChecked = true;
        const ImGuiDockNode *node = ImGui::DockBuilderGetNode(dockspace_id);
        if (!node || node->IsLeafNode())
          ApplyPresetLayout("Default");
      }
      // A preset layout picked (Window > Layout): the dockspace built again, before it's drawn.
      if (!m_PendingPreset.empty()) {
        BuildPresetLayout(dockspace_id, m_PendingPreset);
        m_PendingPreset.clear();
      }
      ImGui::DockSpace(dockspace_id, ImVec2(0.0f, 0.0f), dockspace_flags);
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});

    UI_MenuBar();
    UI_Viewport();

    m_PanelManager->OnImGuiRender();
    // Extra inspectors are gone once closed (removed here, not while the panels are drawn).
    {
      std::vector<std::string> closed;
      for (const PanelData &panel : m_PanelManager->GetPanelData())
        if (!panel.IsOpen && panel.ID.rfind("InspectorPanel#", 0) == 0)
          closed.push_back(panel.ID);
      for (const std::string &id : closed)
        m_PanelManager->RemovePanel(id);
    }
    UI_ScriptWindows();

    UI_Toolbar();
    KeepSavedTabSelection();
    UpdateCursorLock();

    ImGui::PopStyleVar();

    // After the PopStyleVar so the modal gets normal window padding.
    DrawUnsavedChangesPopup();
    UI_SaveLayoutPopup();
    UI_HelpPopups();
  }
  ImGui::End();
}

void EditorLayer::OnOverlayRender() {
  CE_PROFILE_FUNCTION();
  // Overlays (grid, outlines, handles) go over the scene and UI regardless of depth.
  // In 3D the grid is hidden behind meshes (tested against their depth, without writing its own);
  // everything after it draws on top.
  if (m_ViewMode == ViewMode::Mode3D) {
    RenderCommand::SetDepthTest(true);
    RenderCommand::SetDepthWrite(false);
    Renderer2D::BeginScene(m_EditorCamera);
    DrawEditorGrid();
    Renderer2D::EndScene();
    RenderCommand::SetDepthWrite(true);
  }
  RenderCommand::SetDepthTest(false);
  Renderer2D::BeginScene(m_EditorCamera);
  if (m_ViewMode != ViewMode::Mode3D)
    DrawEditorGrid(); // first, so the outlines below sit on top of it
  DrawScriptGizmos();
  DrawComponentGizmos();
  {
    Entity selectedEntity = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel")->GetSelectedEntity();

    // Several selected: each one's bounds, and a box around all of them (where the gizmo sits).
    std::vector<std::pair<Entity, std::pair<glm::vec3, glm::vec3>>> members;
    glm::vec3 groupMin, groupMax;
    const bool group = SelectionGroupBounds(members, groupMin, groupMax) && members.size() > 1;
    if (group) {
      for (const auto &[member, bounds] : members)
        DrawOrientedBounds(member, glm::vec4(1.0f, 0.62f, 0.18f, 1.0f)); // each, turned with it: orange
      // The group box, a little outside the members' so the edges don't overlap.
      const float pad = std::max(glm::length(groupMax - groupMin) * 0.01f, 0.02f);
      DrawWireBounds(groupMin - glm::vec3(pad), groupMax + glm::vec3(pad), glm::vec4(0.35f, 0.8f, 1.0f, 1.0f)); // cyan
    }

    if (selectedEntity && (!group || selectedEntity.HasComponent<RectTransformComponent>())) {
      if (selectedEntity.HasComponent<RectTransformComponent>()) {
        OnUIOverlay(selectedEntity);
      } else {
        // Its box (a mesh's, a sprite's, its children's), turned and scaled with it.
        DrawOrientedBounds(selectedEntity, glm::vec4(0.85f, 0.1f, 0.85f, 1.0f));
      }
    }
  }

  DrawColliderOverlays();
  DrawGrabAnchorOverlays();
  Renderer2D::EndScene();
}
void EditorLayer::OnUIOverlay(Entity selectedEntity) {
  CE_PROFILE_FUNCTION();
  glm::mat4 toWorld(1.0f); // each canvas has its own; the lambdas below read whichever is set

  // Canvas pixels to world. A small z offset keeps lines in front of the UI quads.
  constexpr float z = 0.01f;
  auto W = [&](glm::vec2 p) { return glm::vec3(toWorld * glm::vec4(p, z, 1.0f)); };

  auto line = [&](glm::vec2 a, glm::vec2 b, const glm::vec4 &c) {
    Renderer2D::DrawLine(W(a), W(b), c, -1); // -1: don't pollute the picking buffer
  };
  auto box = [&](const UIScreenRect &r, const glm::vec4 &c) {
    line({r.Min.x, r.Min.y}, {r.Max.x, r.Min.y}, c);
    line({r.Max.x, r.Min.y}, {r.Max.x, r.Max.y}, c);
    line({r.Max.x, r.Max.y}, {r.Min.x, r.Max.y}, c);
    line({r.Min.x, r.Max.y}, {r.Min.x, r.Min.y}, c);
  };
  auto diamond = [&](glm::vec2 p, float s, const glm::vec4 &c) {
    line(p + glm::vec2(0, s), p + glm::vec2(s, 0), c);
    line(p + glm::vec2(s, 0), p + glm::vec2(0, -s), c);
    line(p + glm::vec2(0, -s), p + glm::vec2(-s, 0), c);
    line(p + glm::vec2(-s, 0), p + glm::vec2(0, s), c);
  };

  // 1. Canvas frame(s)
  // World-space canvases in the accent colour, ones on a camera that isn't rendering dimmed.
  for (auto id : m_CurrentScene->GetAllComponentsWith<CanvasComponent>()) {
    Entity canvas{id, m_CurrentScene.get()};
    const UICanvasSpace *space = m_CurrentScene->GetCanvasSpace(canvas.GetUUID());
    const UIScreenRect *r = m_CurrentScene->GetUIRect(canvas.GetUUID());
    if (!space || !r)
      continue;
    toWorld = space->CanvasToWorld;
    const glm::vec4 color = space->World ? glm::vec4(0.35f, 0.6f, 0.95f, 1.0f)
                          : space->VisibleInGame ? glm::vec4(0.55f, 0.55f, 0.6f, 1.0f)
                                                 : glm::vec4(0.35f, 0.35f, 0.38f, 1.0f);
    box(*r, color);
  }

  if (!selectedEntity || !selectedEntity.HasComponent<RectTransformComponent>())
    return;

  const UIScreenRect *rect = m_CurrentScene->GetUIRect(selectedEntity.GetUUID());
  if (!rect || !m_CurrentScene->ComputeCanvasToWorld(selectedEntity.GetUUID(), toWorld))
    return;

  // 2. Selection outline
  box(*rect, {0.85f, 0.1f, 0.85f, 1.0f});

  const auto &rt = selectedEntity.GetComponent<RectTransformComponent>();
  const glm::vec2 size = rect->Max - rect->Min;

  // 3. Pivot (cross)
  const glm::vec2 pivot = rect->Min + size * rt.Pivot;
  const float arm = 8.0f;
  const glm::vec4 pivotColor{0.2f, 0.8f, 1.0f, 1.0f};
  line(pivot - glm::vec2(arm, 0), pivot + glm::vec2(arm, 0), pivotColor);
  line(pivot - glm::vec2(0, arm), pivot + glm::vec2(0, arm), pivotColor);

  // 4. Anchors, positioned inside the nearest ancestor that has a rect
  //    (pass-through nodes without a RectTransform have no rect of their own).
  const UIScreenRect *parentRect = FindParentUIRect(selectedEntity);

  // While dragging, show the parent's bounds and any edge we're snapped to.
  if (m_UIDrag.Active && m_UIDrag.Entity == selectedEntity.GetUUID() && m_UIDrag.HasParent) {
    const UIScreenRect &pr = m_UIDrag.ParentRect;
    box(pr, {0.35f, 0.75f, 1.0f, 0.5f});
    const glm::vec4 guide{0.2f, 1.0f, 0.6f, 1.0f};
    if (!std::isnan(m_UIDrag.SnapX))
      line({m_UIDrag.SnapX, pr.Min.y}, {m_UIDrag.SnapX, pr.Max.y}, guide);
    if (!std::isnan(m_UIDrag.SnapY))
      line({pr.Min.x, m_UIDrag.SnapY}, {pr.Max.x, m_UIDrag.SnapY}, guide);
  }

  if (parentRect) {
    const glm::vec2 ps = parentRect->Max - parentRect->Min;
    const glm::vec2 aMin = parentRect->Min + rt.AnchorMin * ps;
    const glm::vec2 aMax = parentRect->Min + rt.AnchorMax * ps;
    const glm::vec4 anchorColor{1.0f, 0.85f, 0.2f, 1.0f};

    if (rt.AnchorMin == rt.AnchorMax) {
      diamond(aMin, 7.0f, anchorColor);
    } else {
      diamond({aMin.x, aMin.y}, 7.0f, anchorColor);
      diamond({aMax.x, aMin.y}, 7.0f, anchorColor);
      diamond({aMax.x, aMax.y}, 7.0f, anchorColor);
      diamond({aMin.x, aMax.y}, 7.0f, anchorColor);
    }
  }

  // 5. Resize handles: corners and edge midpoints, a constant size on screen.
  if (CanEditUIRect(selectedEntity)) {
    const float half = 4.0f * CanvasUnitsPerScreenPixel(selectedEntity.GetUUID());
    const glm::vec2 c = (rect->Min + rect->Max) * 0.5f;
    const glm::vec2 points[8] = {
        rect->Min, {rect->Max.x, rect->Min.y}, rect->Max, {rect->Min.x, rect->Max.y},
        {c.x, rect->Min.y}, {rect->Max.x, c.y}, {c.x, rect->Max.y}, {rect->Min.x, c.y}};
    const glm::vec4 fill{1.0f, 1.0f, 1.0f, 1.0f};
    const glm::vec4 edge{0.85f, 0.1f, 0.85f, 1.0f};
    for (const glm::vec2 &p : points) {
      const glm::mat4 t = toWorld * glm::translate(glm::mat4(1.0f), glm::vec3(p, z * 2.0f)) *
                          glm::scale(glm::mat4(1.0f), glm::vec3(half * 2.0f, half * 2.0f, 1.0f));
      Renderer2D::DrawQuad(t, fill, -1);
      box({p - glm::vec2(half), p + glm::vec2(half)}, edge);
    }
  }
}

bool EditorLayer::MouseRay(const glm::vec2 &m, glm::vec3 &origin, glm::vec3 &dir) {
  CE_PROFILE_FUNCTION();
  const glm::vec2 *b = m_SceneViewportPanel.GetPanelBounds();
  const glm::vec2 size = b[1] - b[0];
  if (size.x <= 0.0f || size.y <= 0.0f)
    return false;
  const glm::vec2 ndc{(m.x - b[0].x) / size.x * 2.0f - 1.0f, 1.0f - (m.y - b[0].y) / size.y * 2.0f};
  const glm::mat4 inv = glm::inverse(m_EditorCamera.GetViewProjection());
  glm::vec4 n = inv * glm::vec4(ndc, -1.0f, 1.0f); // OpenGL clip depth: -1..1
  glm::vec4 f = inv * glm::vec4(ndc, 1.0f, 1.0f);
  n /= n.w;
  f /= f.w;
  origin = glm::vec3(n);
  dir = glm::vec3(f) - origin;
  return true;
}

bool EditorLayer::MouseToCanvas(UUID uiEntity, glm::vec2 &out) {
  CE_PROFILE_FUNCTION();
  const ImVec2 m = ImGui::GetMousePos();
  return ScreenToCanvas(uiEntity, {m.x, m.y}, out);
}

bool EditorLayer::ScreenToCanvas(UUID uiEntity, const glm::vec2 &m, glm::vec2 &out) {
  CE_PROFILE_FUNCTION();
  glm::vec3 origin, dir;
  return MouseRay(m, origin, dir) && m_CurrentScene->RayToCanvas(uiEntity, origin, dir, out);
}

float EditorLayer::CanvasUnitsPerScreenPixel(UUID uiEntity) {
  CE_PROFILE_FUNCTION();
  const glm::vec2 *b = m_SceneViewportPanel.GetPanelBounds();
  const glm::vec2 c = (b[0] + b[1]) * 0.5f;
  glm::vec2 p0, p1;
  if (!ScreenToCanvas(uiEntity, c, p0) || !ScreenToCanvas(uiEntity, c + glm::vec2(1.0f, 0.0f), p1))
    return 1.0f;
  const float d = glm::length(p1 - p0);
  return d > 1e-6f ? d : 1.0f;
}

const UIScreenRect *EditorLayer::FindParentUIRect(Entity e) {
  CE_PROFILE_FUNCTION();
  UUID parentID = e.GetComponent<RelationshipComponent>().Parent;
  for (int guard = 0; parentID != 0 && guard < 64; ++guard) {
    if (const UIScreenRect *r = m_CurrentScene->GetUIRect(parentID))
      return r;
    Entity p = m_CurrentScene->GetEntityByUUID(parentID);
    if (!p)
      break;
    parentID = p.GetComponent<RelationshipComponent>().Parent;
  }
  return nullptr;
}

bool EditorLayer::CanEditUIRect(Entity e) {
  CE_PROFILE_FUNCTION();
  return m_SceneState == SceneState::Edit && e && e.HasComponent<RectTransformComponent>() &&
         !e.HasComponent<CanvasComponent>() &&          // canvases fill the screen, don't move them
         !e.GetComponent<ObjectStateComponent>().Locked &&
         m_CurrentScene->GetUIRect(e.GetUUID()) != nullptr; // only laid-out elements (under a canvas)
}

int EditorLayer::HitTestUIHandle(Entity selected, const glm::vec2 &p) {
  CE_PROFILE_FUNCTION();
  if (!CanEditUIRect(selected))
    return 0;
  const UIScreenRect &r = *m_CurrentScene->GetUIRect(selected.GetUUID());
  const float tol = 6.0f * CanvasUnitsPerScreenPixel(selected.GetUUID());

  // Grabbing anywhere along an edge works, like Unity. Corners win where two edges meet.
  const bool inX = p.x >= r.Min.x - tol && p.x <= r.Max.x + tol;
  const bool inY = p.y >= r.Min.y - tol && p.y <= r.Max.y + tol;
  int edges = 0;
  if (inY && std::abs(p.x - r.Min.x) <= tol) edges |= UIEdge_Left;
  else if (inY && std::abs(p.x - r.Max.x) <= tol) edges |= UIEdge_Right;
  if (inX && std::abs(p.y - r.Min.y) <= tol) edges |= UIEdge_Bottom;
  else if (inX && std::abs(p.y - r.Max.y) <= tol) edges |= UIEdge_Top;
  return edges;
}

void EditorLayer::BeginUIDrag(Entity selected) {
  CE_PROFILE_FUNCTION();
  m_UIDrag = {};
  if (!CanEditUIRect(selected))
    return;

  glm::vec2 p;
  if (!MouseToCanvas(selected.GetUUID(), p))
    return;

  m_UIDrag.Active = true;
  m_UIDrag.Entity = selected.GetUUID();
  m_UIDrag.StartCanvas = p;
  m_UIDrag.StartPosition = selected.GetComponent<RectTransformComponent>().Position;
  m_UIDrag.StartRect = *m_CurrentScene->GetUIRect(selected.GetUUID());
  if (const UIScreenRect *pr = FindParentUIRect(selected)) {
    m_UIDrag.ParentRect = *pr;
    m_UIDrag.HasParent = true;
  }
  m_UIDrag.Scale = m_CurrentScene->GetUIScale(selected.GetUUID());
}

bool EditorLayer::BeginUIResize(Entity selected, int edges) {
  CE_PROFILE_FUNCTION();
  BeginUIDrag(selected);
  if (!m_UIDrag.Active || !m_UIDrag.HasParent) { // resizing needs the parent to map back into
    m_UIDrag = {};
    return false;
  }
  m_UIDrag.Edges = edges;
  return true;
}

namespace {

// Moves `value` onto the nearest target within `threshold`. Returns the shift applied (0 if none)
// and writes the target hit into `snappedTo`.
float SnapToNearest(float value, std::initializer_list<float> targets, float threshold, float &snappedTo) {
  CE_PROFILE_FUNCTION();
  float best = threshold, shift = 0.0f;
  for (float t : targets) {
    const float d = std::abs(t - value);
    if (d <= best) {
      best = d;
      shift = t - value;
      snappedTo = t;
    }
  }
  return shift;
}

// Inverse of Scene's layout (ComputeNodeRect): the Position and Size that produce `rect` inside
// `parent`, for any anchors and pivot.
void RectToTransform(RectTransformComponent &rt, const UIScreenRect &rect, const UIScreenRect &parent,
                     float scale) {
  CE_PROFILE_FUNCTION();
  const glm::vec2 parentSize = parent.Max - parent.Min;
  const glm::vec2 anchorMinPx = parent.Min + rt.AnchorMin * parentSize;
  const glm::vec2 anchorSize = (rt.AnchorMax - rt.AnchorMin) * parentSize;
  const glm::vec2 size = rect.Max - rect.Min;

  rt.Size = (size - anchorSize) / scale;
  rt.Position = (rect.Min + size * rt.Pivot - anchorMinPx - anchorSize * rt.Pivot) / scale;
}

} // namespace

void EditorLayer::UpdateUIDrag() {
  CE_PROFILE_FUNCTION();
  if (!m_UIDrag.Active)
    return;

  Entity e = m_CurrentScene->GetEntityByUUID(m_UIDrag.Entity);
  if (m_SceneState != SceneState::Edit || !e || !e.HasComponent<RectTransformComponent>() ||
      !Input::IsMouseButtonPressed(MouseCode::ButtonLeft)) {
    EndUIDrag();
    return;
  }

  glm::vec2 p;
  if (!MouseToCanvas(e.GetUUID(), p))
    return;

  const glm::vec2 delta = p - m_UIDrag.StartCanvas;
  const bool gridSnap = Input::IsKeyPressed(KeyCode::LeftControl);
  const bool symmetric = Input::IsKeyPressed(KeyCode::LeftAlt) || Input::IsKeyPressed(KeyCode::RightAlt);
  const bool keepAspect = Input::IsKeyPressed(KeyCode::LeftShift) || Input::IsKeyPressed(KeyCode::RightShift);
  const float snapDistance = 8.0f * CanvasUnitsPerScreenPixel(e.GetUUID());
  const UIScreenRect &parent = m_UIDrag.ParentRect;
  const bool parentSnap = m_UIDrag.HasParent && !gridSnap;

  m_UIDrag.SnapX = m_UIDrag.SnapY = NAN;
  auto &rt = e.GetComponent<RectTransformComponent>();
  const RectTransformComponent before = rt;

  if (m_UIDrag.Edges == 0) {
    // ---- Move ----
    glm::vec2 offset = delta;
    if (parentSnap) {
      // Snap whichever of the rect's edges is closest to a parent edge, per axis.
      const UIScreenRect moved{m_UIDrag.StartRect.Min + delta, m_UIDrag.StartRect.Max + delta};
      float sx = NAN, sy = NAN, sx2 = NAN, sy2 = NAN;
      const float dxMin = SnapToNearest(moved.Min.x, {parent.Min.x, parent.Max.x}, snapDistance, sx);
      const float dxMax = SnapToNearest(moved.Max.x, {parent.Min.x, parent.Max.x}, snapDistance, sx2);
      const float dyMin = SnapToNearest(moved.Min.y, {parent.Min.y, parent.Max.y}, snapDistance, sy);
      const float dyMax = SnapToNearest(moved.Max.y, {parent.Min.y, parent.Max.y}, snapDistance, sy2);

      auto pick = [](float a, float sa, float b, float sb, float &snapped) {
        const bool hasA = !std::isnan(sa), hasB = !std::isnan(sb);
        if (hasA && (!hasB || std::abs(a) <= std::abs(b))) { snapped = sa; return a; }
        if (hasB) { snapped = sb; return b; }
        return 0.0f;
      };
      offset.x += pick(dxMin, sx, dxMax, sx2, m_UIDrag.SnapX);
      offset.y += pick(dyMin, sy, dyMax, sy2, m_UIDrag.SnapY);
    }

    // Position is in unscaled canvas units, so undo the canvas scale.
    glm::vec2 pos = m_UIDrag.StartPosition + offset / m_UIDrag.Scale;
    if (gridSnap) { // snap to a 10-unit grid
      constexpr float grid = 10.0f;
      pos = glm::round(pos / grid) * grid;
    }
    rt.Position = pos;
  } else {
    // ---- Resize ----
    const int edges = m_UIDrag.Edges;
    const UIScreenRect &start = m_UIDrag.StartRect;
    UIScreenRect r = start;
    if (edges & UIEdge_Left)   r.Min.x += delta.x;
    if (edges & UIEdge_Right)  r.Max.x += delta.x;
    if (edges & UIEdge_Bottom) r.Min.y += delta.y;
    if (edges & UIEdge_Top)    r.Max.y += delta.y;

    // Shift on a corner keeps the starting aspect ratio, following the axis that moved most.
    const bool corner = (edges & (UIEdge_Left | UIEdge_Right)) && (edges & (UIEdge_Bottom | UIEdge_Top));
    const glm::vec2 startSize = start.Max - start.Min;
    const bool aspect = keepAspect && corner && startSize.x > 0.0f && startSize.y > 0.0f;
    if (aspect) {
      const float ratio = startSize.x / startSize.y;
      float w = r.Max.x - r.Min.x, h = r.Max.y - r.Min.y;
      if (std::abs(w - startSize.x) / startSize.x >= std::abs(h - startSize.y) / startSize.y)
        h = w / ratio;
      else
        w = h * ratio;
      if (edges & UIEdge_Left)   r.Min.x = r.Max.x - w; else r.Max.x = r.Min.x + w;
      if (edges & UIEdge_Bottom) r.Min.y = r.Max.y - h; else r.Max.y = r.Min.y + h;
    }

    // Snap the edges being dragged to the parent's edges (skipped when it would break the aspect).
    if (parentSnap && !aspect) {
      float sx = NAN, sy = NAN;
      if (edges & UIEdge_Left)   r.Min.x += SnapToNearest(r.Min.x, {parent.Min.x, parent.Max.x}, snapDistance, sx);
      if (edges & UIEdge_Right)  r.Max.x += SnapToNearest(r.Max.x, {parent.Min.x, parent.Max.x}, snapDistance, sx);
      if (edges & UIEdge_Bottom) r.Min.y += SnapToNearest(r.Min.y, {parent.Min.y, parent.Max.y}, snapDistance, sy);
      if (edges & UIEdge_Top)    r.Max.y += SnapToNearest(r.Max.y, {parent.Min.y, parent.Max.y}, snapDistance, sy);
      m_UIDrag.SnapX = sx;
      m_UIDrag.SnapY = sy;
    }

    if (gridSnap) { // 10 unscaled canvas units, like moving
      const float grid = 10.0f * m_UIDrag.Scale;
      if (edges & UIEdge_Left)   r.Min.x = std::round(r.Min.x / grid) * grid;
      if (edges & UIEdge_Right)  r.Max.x = std::round(r.Max.x / grid) * grid;
      if (edges & UIEdge_Bottom) r.Min.y = std::round(r.Min.y / grid) * grid;
      if (edges & UIEdge_Top)    r.Max.y = std::round(r.Max.y / grid) * grid;
    }

    // Alt resizes around the centre: mirror the dragged edges onto the opposite ones.
    if (symmetric) {
      const glm::vec2 c = (start.Min + start.Max) * 0.5f;
      if (edges & UIEdge_Left)   r.Max.x = 2.0f * c.x - r.Min.x;
      if (edges & UIEdge_Right)  r.Min.x = 2.0f * c.x - r.Max.x;
      if (edges & UIEdge_Bottom) r.Max.y = 2.0f * c.y - r.Min.y;
      if (edges & UIEdge_Top)    r.Min.y = 2.0f * c.y - r.Max.y;
    }

    // Don't let an edge cross its opposite; the rect stops at zero size.
    if (edges & UIEdge_Left)   r.Min.x = std::min(r.Min.x, r.Max.x);
    if (edges & UIEdge_Right)  r.Max.x = std::max(r.Max.x, r.Min.x);
    if (edges & UIEdge_Bottom) r.Min.y = std::min(r.Min.y, r.Max.y);
    if (edges & UIEdge_Top)    r.Max.y = std::max(r.Max.y, r.Min.y);
    if (symmetric) {
      if (r.Min.x > r.Max.x) r.Min.x = r.Max.x = (start.Min.x + start.Max.x) * 0.5f;
      if (r.Min.y > r.Max.y) r.Min.y = r.Max.y = (start.Min.y + start.Max.y) * 0.5f;
    }

    RectToTransform(rt, r, parent, m_UIDrag.Scale);
  }

  if (rt.Position == before.Position && rt.Size == before.Size)
    return;

  rt.EditDirty = true;
  if (PrefabManager::TracksOverride(e, /*placement*/ true)) // not for the instance root itself
    rt.PrefabDirty = true;

  m_CurrentScene->MarkDirty();
}

void EditorLayer::UpdateUICursor() {
  CE_PROFILE_FUNCTION();
  int edges = 0;
  if (m_UIDrag.Active) {
    edges = m_UIDrag.Edges;
  } else if (m_SceneViewportPanel.IsHovered() && !ImGuizmo::IsUsing()) {
    Entity selected = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel")->GetSelectedEntity();
    glm::vec2 p;
    if (selected && MouseToCanvas(selected.GetUUID(), p))
      edges = HitTestUIHandle(selected, p);
  }
  if (edges == 0)
    return;

  const bool horizontal = edges & (UIEdge_Left | UIEdge_Right);
  const bool vertical = edges & (UIEdge_Bottom | UIEdge_Top);
  ImGuiMouseCursor cursor = ImGuiMouseCursor_ResizeAll;
  if (horizontal && vertical) {
    // Canvas Y is up, so bottom-left/top-right is the "/" diagonal on screen.
    const bool slash = ((edges & UIEdge_Left) && (edges & UIEdge_Bottom)) ||
                       ((edges & UIEdge_Right) && (edges & UIEdge_Top));
    cursor = slash ? ImGuiMouseCursor_ResizeNESW : ImGuiMouseCursor_ResizeNWSE;
  } else if (horizontal) {
    cursor = ImGuiMouseCursor_ResizeEW;
  } else if (vertical) {
    cursor = ImGuiMouseCursor_ResizeNS;
  }
  ImGui::SetMouseCursor(cursor);
}

void EditorLayer::RequestSceneChange(std::function<void()> action) {
  CE_PROFILE_FUNCTION();
  auto am = Project::GetActive()->GetEditorAssetManager();
  if (m_SceneState == SceneState::Edit && m_CurrentSceneHandle && am->IsDirty(m_CurrentSceneHandle)) {
    m_PendingSceneChange = std::move(action);
    m_OpenUnsavedPopup = true;
    return;
  }
  action();
}

void EditorLayer::DrawUnsavedChangesPopup() {
  CE_PROFILE_FUNCTION();
  constexpr const char *kTitle = "Unsaved Changes";
  if (m_OpenUnsavedPopup) {
    ImGui::OpenPopup(kTitle);
    m_OpenUnsavedPopup = false;
  }

  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove))
    return;

  auto am = Project::GetActive()->GetEditorAssetManager();
  const std::string &name = am->GetMetaData(m_CurrentSceneHandle).AssetName;

  ImGui::Text("'%s' has unsaved changes.", name.c_str());
  ImGui::TextDisabled("Save them before continuing?");
  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();

  // Closing the popup and running the change are separate: the change replaces scenes the panels are
  // drawing from, so it is deferred until this frame's UI is finished.
  auto finish = [&](bool proceed) {
    auto action = std::move(m_PendingSceneChange);
    m_PendingSceneChange = nullptr;
    ImGui::CloseCurrentPopup();
    if (proceed && action)
      Application::Get().SubmitToMainThread(std::move(action));
  };

  const ImVec2 button(100.0f, 0.0f);
  if (ImGui::Button("Save", button)) {
    if (am->SaveAsset(m_CurrentSceneHandle))
      finish(true);
    else
      finish(false); // the failure is already in the console; stay on the current scene
  }
  ImGui::SameLine();
  if (ImGui::Button("Discard", button))
    finish(true);
  ImGui::SameLine();
  if (ImGui::Button("Cancel", button) || ImGui::IsKeyPressed(ImGuiKey_Escape))
    finish(false);

  ImGui::EndPopup();
}

void EditorLayer::ImGuizmoDraw(Entity selectedEntity,
                               const glm::mat4 &cameraProjection,
                               glm::mat4 cameraView) {
  CE_PROFILE_FUNCTION();
  m_GizmoDrawnFrame = -1;
  if (!selectedEntity || m_GizmoType == -1 || selectedEntity.HasComponent<RectTransformComponent>()) {
    return;
  }
  m_GizmoDrawnFrame = ImGui::GetFrameCount(); // (one of the two below draws it)

  // Several selected: one gizmo at the centre of their combined bounds, applying its change to
  // all of them around that point (Unity's "Center" pivot).
  {
    std::vector<std::pair<Entity, std::pair<glm::vec3, glm::vec3>>> members;
    glm::vec3 groupMin, groupMax;
    if (SelectionGroupBounds(members, groupMin, groupMax) && members.size() > 1) {
      const bool ctrl = Input::IsKeyPressed(KeyCode::LeftControl) || Input::IsKeyPressed(KeyCode::RightControl);
      const bool snap = m_SnapEnabled != ctrl;
      const float step = m_GizmoType == ImGuizmo::OPERATION::ROTATE  ? m_SnapRotate
                         : m_GizmoType == ImGuizmo::OPERATION::SCALE ? m_SnapScale
                                                                     : m_SnapMove;
      const float snapValues[3] = {step, step, step};

      if (!m_GroupDragging) // a new drag starts from the box's current centre
        m_GroupPivot = glm::translate(glm::mat4(1.0f), (groupMin + groupMax) * 0.5f);
      glm::mat4 pivot = m_GroupPivot;
      const glm::mat4 before = pivot;
      ImGuizmo::Manipulate(glm::value_ptr(cameraView), glm::value_ptr(cameraProjection),
                           (ImGuizmo::OPERATION)m_GizmoType, ImGuizmo::WORLD, glm::value_ptr(pivot), nullptr,
                           snap ? snapValues : nullptr);
      m_GroupDragging = ImGuizmo::IsUsing();
      if (!m_GroupDragging)
        return;

      const glm::mat4 delta = pivot * glm::inverse(before);
      m_GroupPivot = pivot;
      for (auto &[member, bounds] : members) {
        glm::mat4 parentWorld(1.0f);
        if (Entity p = m_CurrentScene->GetEntityByUUID(member.GetComponent<RelationshipComponent>().Parent))
          parentWorld = p.GetWorldTransform();
        glm::vec3 pos, rot, scl;
        Math::DecomposeTransform(glm::inverse(parentWorld) * delta * member.GetWorldTransform(), pos, rot, scl);
        auto &mtc = member.GetComponent<TransformComponent>();
        mtc.LocalPosition = pos;
        mtc.LocalRotation += rot - mtc.LocalRotation;
        mtc.LocalScale = scl;
      }
      m_CurrentScene->MarkDirty();
      return;
    }
    m_GroupDragging = false;
  }

  // Entity transform
  auto &tc = selectedEntity.GetComponent<TransformComponent>();
  glm::mat4 transform = selectedEntity.GetWorldTransform();
  const glm::mat4 transformBefore = transform; // to apply the same change to the rest of the selection

  // Entity Children
  auto &rc = selectedEntity.GetComponent<RelationshipComponent>();

  // Snapping: the sidebar toggle, flipped while Ctrl is held. Steps per operation.
  const bool ctrl = Input::IsKeyPressed(KeyCode::LeftControl) || Input::IsKeyPressed(KeyCode::RightControl);
  const bool snap = m_SnapEnabled != ctrl;
  float snapValue = m_SnapMove;
  if (m_GizmoType == ImGuizmo::OPERATION::ROTATE)
    snapValue = m_SnapRotate;
  else if (m_GizmoType == ImGuizmo::OPERATION::SCALE)
    snapValue = m_SnapScale;

  float snapValues[3] = {snapValue, snapValue, snapValue};

  ImGuizmo::Manipulate(
      glm::value_ptr(cameraView), glm::value_ptr(cameraProjection),
      (ImGuizmo::OPERATION)m_GizmoType, m_GizmoWorldSpace ? ImGuizmo::WORLD : ImGuizmo::LOCAL,
      glm::value_ptr(transform), nullptr, snap ? snapValues : nullptr);

  if (ImGuizmo::IsUsing()) {
    // 1. Get the parent's world matrix (if a parent exists)
    glm::mat4 parentWorldMatrix = glm::mat4(1.0f);
    if (rc.Parent != 0) {
      Entity parent = m_CurrentScene->GetEntityByUUID(rc.Parent);
      if (parent) {
        parentWorldMatrix = parent.GetWorldTransform();
      }
    }

    // 2. Convert the manipulated World Matrix back into Local Space
    glm::mat4 localMatrix = glm::inverse(parentWorldMatrix) * transform;

    // 3. Decompose the local matrix
    glm::vec3 localPosition, localRotation, localScale;
    Math::DecomposeTransform(localMatrix, localPosition, localRotation,
                             localScale);

    // 4. Update your local component fields safely using your delta rotation
    // trick
    glm::vec3 deltaRotation = localRotation - tc.LocalRotation;
    tc.LocalPosition = localPosition;
    tc.LocalRotation += deltaRotation;
    tc.LocalScale = localScale;

    // Multi-selection: the same world-space change for every other selected entity (around the
    // primary's pivot, like Unity's "Center" handle mode). Children of a selected entity move
    // with it already, so only selection roots are touched.
    const glm::mat4 delta = transform * glm::inverse(transformBefore);
    auto hierarchy = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel");
    for (UUID id : hierarchy->GetSelectionRoots()) {
      Entity other = m_CurrentScene->GetEntityByUUID(id);
      if (!other || other == selectedEntity || other.HasComponent<RectTransformComponent>() ||
          selectedEntity.IsParentOf(other))
        continue;
      glm::mat4 parentWorld(1.0f);
      if (Entity p = m_CurrentScene->GetEntityByUUID(other.GetComponent<RelationshipComponent>().Parent))
        parentWorld = p.GetWorldTransform();
      glm::vec3 pos, rot, scl;
      Math::DecomposeTransform(glm::inverse(parentWorld) * delta * other.GetWorldTransform(), pos, rot, scl);
      auto &otc = other.GetComponent<TransformComponent>();
      otc.LocalPosition = pos;
      otc.LocalRotation += rot - otc.LocalRotation;
      otc.LocalScale = scl;
    }

    m_CurrentScene->MarkDirty();
  }
}

void EditorLayer::OnUpdateEditor(Time deltaTime) {
  CE_PROFILE_FUNCTION();
  if (m_SceneViewportPanel.IsActive()) {
    if (m_SceneViewportPanel.FramebufferResized()) {
      m_EditorCamera.SetViewportSize((float)m_SceneViewportPanel.GetWidth(),
                                     (float)m_SceneViewportPanel.GetHeight());
    }

    UpdateEditorCameraInput(deltaTime);
    m_EditorCamera.AllowEvents(!ImGuizmo::IsUsing() && !m_BlockMouseEvents && !m_UIDrag.Active && !m_CameraNavigating);
    m_EditorCamera.OnUpdate(deltaTime);

    UpdateUIDrag();

    m_SceneViewportPanel.BindFramebuffer();

    if (!m_LoadedPrefab)
      RenderCommand::Clear({0.1, 0.1, 0.12, 1.0});
    else
      RenderCommand::Clear({0.1, 0.17, 0.3, 1.0});

    m_SceneViewportPanel.ClearFramebufferAttachment(1, -1);

    m_CurrentScene->OnUpdateEditor(deltaTime, m_EditorCamera);

    auto [mx, my] = ImGui::GetMousePos();
    const glm::vec2 *viewportBounds = m_SceneViewportPanel.GetPanelBounds();
    mx -= viewportBounds[0].x;
    my -= viewportBounds[0].y;
    glm::vec2 viewportSize = viewportBounds[1] - viewportBounds[0];
    my = viewportSize.y - my;

    int mouseX = (int)mx;
    int mouseY = (int)my;

    if ((mouseX >= 0 && mouseY >= 0 && mouseX < (int)viewportSize.x &&
         mouseY < (int)viewportSize.y)) {
      // (a frame or two old, so it never waits for the GPU: reading it now stalled every frame)
      int pixelData = m_SceneViewportPanel.ReadPixelLatest(1, mouseX, mouseY);
      // (from a frame or two ago: the entity may be gone since)
      m_HoveredEntity = pixelData == -1 || !m_CurrentScene->GetReg().valid((entt::entity)pixelData)
                          ? Entity()
                          : Entity((entt::entity)pixelData, m_CurrentScene.get());
    }

    OnOverlayRender();

    m_SceneViewportPanel.UnbindFramebuffer();
  }

  if (m_SceneState == SceneState::Edit)
    RunEditorUpdate(deltaTime);

  // Undo history: started once the scene has run a frame, then fed every edit-mode frame.
  if (m_SceneState == SceneState::Edit && m_EditorScene && m_CurrentSceneHandle) {
    if (m_HistoryBeginPending) {
      m_HistoryBeginPending = false;
      m_History.Begin(m_EditorScene, m_CurrentSceneHandle);
    } else {
      const bool interacting = ImGui::IsAnyMouseDown() || ImGui::IsAnyItemActive() || m_UIDrag.Active ||
                               ImGuizmo::IsUsing();
      m_History.Update(interacting);
    }
  }
}

void EditorLayer::OnUpdateMainCameraPreview(Time deltaTime) {
  CE_PROFILE_FUNCTION();
  if (m_SceneCameraPanel.IsActive()) {
    m_SceneCameraPanel.FramebufferResized();

    m_SceneCameraPanel.BindFramebuffer();
    RenderCommand::Clear({0.1, 0.1, 0.1, 1.0});
    m_CurrentScene->OnUpdateMainCameraPreview(
        deltaTime, {(float)m_SceneCameraPanel.GetWidth(), (float)m_SceneCameraPanel.GetHeight()});
    m_SceneCameraPanel.UnbindFramebuffer();
  }
}
void EditorLayer::PushUIInput(SceneViewportPanel &panel) {
  CE_PROFILE_FUNCTION();
  if (!m_CurrentScene->IsRunning())
    return;

  UIInputFrame f;

  const glm::vec2 *b = panel.GetPanelBounds();           // screen-space min/max of the image
  const glm::vec2 panelSize = b[1] - b[0];
  const glm::vec2 fb{(float)panel.GetWidth(), (float)panel.GetHeight()};

  if (panelSize.x > 0.0f && panelSize.y > 0.0f) {
    const ImVec2 m = ImGui::GetMousePos();
    glm::vec2 local{m.x - b[0].x, m.y - b[0].y};
    const bool inside = local.x >= 0 && local.y >= 0 && local.x <= panelSize.x && local.y <= panelSize.y;

    local *= fb / panelSize;                             // panel pixels -> framebuffer pixels
    f.PointerValid = inside && panel.IsHovered();
    f.PointerPos = {local.x, fb.y - local.y};            // flip to Y-up
  }

  // Held state is sent even when outside, so presses that start outside get ignored
  // and drags that leave the view keep working.
  f.Buttons = {ImGui::IsMouseDown(0), ImGui::IsMouseDown(1), ImGui::IsMouseDown(2)};

  // The wheel (not the mouse's movement: that scrolled whatever the pointer passed over).
  const auto [wheelX, wheelY] = Input::GetMouseWheel();
  f.Scroll = f.PointerValid ? glm::vec2(wheelX, wheelY) : glm::vec2(0.0f);

  if (panel.IsFocused()) {
    if (Input::WasKeyTyped(KeyCode::Up))    f.Move = UINavDirection::Up;
    if (Input::WasKeyTyped(KeyCode::Down))  f.Move = UINavDirection::Down;
    if (Input::WasKeyTyped(KeyCode::Left))  f.Move = UINavDirection::Left;
    if (Input::WasKeyTyped(KeyCode::Right)) f.Move = UINavDirection::Right;
    f.Submit  = Input::WasKeyTyped(KeyCode::Enter) || Input::WasKeyTyped(KeyCode::KPEnter);
    f.Cancel  = Input::WasKeyTyped(KeyCode::Escape);
    f.TabNext = Input::WasKeyTyped(KeyCode::Tab) && !Input::IsModifierDown(KeyMod::Shift);
    f.TabPrev = Input::WasKeyTyped(KeyCode::Tab) && Input::IsModifierDown(KeyMod::Shift);
  }

  m_CurrentScene->SetUIInput(f);
}

void EditorLayer::OnUpdateRuntime(Time deltaTime) {
  CE_PROFILE_FUNCTION();
  if (m_SceneCameraPanel.IsActive()) {
    m_SceneCameraPanel.FramebufferResized();
    PushUIInput(m_SceneCameraPanel);

    m_SceneCameraPanel.BindFramebuffer();
    RenderCommand::Clear({0.1, 0.1, 0.1, 1.0});
    m_CurrentScene->OnUpdateRuntime(deltaTime, {(float)m_SceneCameraPanel.GetWidth(), (float)m_SceneCameraPanel.GetHeight()});

    m_SceneCameraPanel.UnbindFramebuffer();
  } else if (m_SceneViewportPanel.IsActive()) {
    m_SceneViewportPanel.BindFramebuffer();
    PushUIInput(m_SceneViewportPanel);

    RenderCommand::Clear({0.1, 0.1, 0.1, 1.0});

    m_CurrentScene->OnUpdateRuntime(deltaTime);

    m_SceneViewportPanel.UnbindFramebuffer();
  }
}

void EditorLayer::OnUpdateSimulation(Time deltaTime) {
  CE_PROFILE_FUNCTION();
  if (m_SceneViewportPanel.IsActive()) {
    if (m_SceneViewportPanel.FramebufferResized()) {
      m_EditorCamera.SetViewportSize((float)m_SceneViewportPanel.GetWidth(),
                                     (float)m_SceneViewportPanel.GetHeight());
    }

    UpdateEditorCameraInput(deltaTime); // Simulate uses the editor camera too
    m_EditorCamera.AllowEvents(!ImGuizmo::IsUsing() && !m_BlockMouseEvents && !m_UIDrag.Active && !m_CameraNavigating);

    m_EditorCamera.OnUpdate(deltaTime);

    m_SceneViewportPanel.BindFramebuffer();

    RenderCommand::Clear({0.1, 0.1, 0.1, 1.0});
    m_SceneViewportPanel.ClearFramebufferAttachment(1, -1);

    m_SimulationScene->OnUpdateSimulation(deltaTime, m_EditorCamera);

    auto [mx, my] = ImGui::GetMousePos();
    const glm::vec2 *viewportBounds = m_SceneViewportPanel.GetPanelBounds();
    mx -= viewportBounds[0].x;
    my -= viewportBounds[0].y;
    glm::vec2 viewportSize = viewportBounds[1] - viewportBounds[0];
    my = viewportSize.y - my;

    int mouseX = (int)mx;
    int mouseY = (int)my;

    if ((mouseX >= 0 && mouseY >= 0 && mouseX < (int)viewportSize.x &&
         mouseY < (int)viewportSize.y)) {
      // (a frame or two old, so it never waits for the GPU: reading it now stalled every frame)
      int pixelData = m_SceneViewportPanel.ReadPixelLatest(1, mouseX, mouseY);
      // (from a frame or two ago: the entity may be gone since)
      m_HoveredEntity = pixelData == -1 || !m_CurrentScene->GetReg().valid((entt::entity)pixelData)
                          ? Entity()
                          : Entity((entt::entity)pixelData, m_CurrentScene.get());
    }
    m_SceneViewportPanel.UnbindFramebuffer();

  }

  // The main camera's view goes to its own panel only (the scene view above shows the editor
  // camera). Sized like in edit mode, so fixed resolutions/aspects apply here too.
  if (m_SceneCameraPanel.IsActive()) {
    m_SceneCameraPanel.FramebufferResized();
    m_SceneCameraPanel.BindFramebuffer();

    RenderCommand::Clear({0.1, 0.1, 0.1, 1.0});
    m_SceneCameraPanel.ClearFramebufferAttachment(1, -1);
    m_SimulationScene->OnUpdateMainCameraPreview(
        deltaTime, {(float)m_SceneCameraPanel.GetWidth(), (float)m_SceneCameraPanel.GetHeight()});
    m_SceneCameraPanel.UnbindFramebuffer();
  }
}

void EditorLayer::UI_Viewport() {
  CE_PROFILE_FUNCTION();
  if (m_SceneViewportPanel.IsActive()) {
    if (m_FocusWindowPending && std::strcmp(m_FocusWindowPending, "Viewport") == 0) {
      BringWindowToFront("Viewport");
      m_FocusWindowPending = nullptr;
    }
    // Never scrolls: the image fills the window exactly, and overlays' zero-size marker items
    // (cursor resets after the tool strip, gizmo and handles) would otherwise add a few pixels
    // of item spacing below it and a scrollbar.
    ImGui::Begin("Viewport", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::SetScrollX(0.0f); // (one scrolled before stays put otherwise)
    ImGui::SetScrollY(0.0f);
    m_SceneViewportPanel.OnImGuiRender();
    if (ImGui::BeginDragDropTarget()) {
      // A prefab being dragged over: show it in place before it's dropped.
      if (const ImGuiPayload *peek = ImGui::GetDragDropPayload(); peek && peek->IsDataType("ASSET_BROWSER_ITEM")) {
        const char *raw = static_cast<const char *>(peek->Data);
        size_t len = (size_t)peek->DataSize;
        if (len > 0 && raw[len - 1] == '\0')
          --len;
        uint64_t handle = 0;
        if (std::from_chars(raw, raw + len, handle).ec == std::errc() &&
            AssetManager::GetAssetType(handle) == AssetType::Prefab)
          UpdateDragPreview(handle);
      }
      if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload("ASSET_BROWSER_ITEM")) {
        const char* raw_str = static_cast<const char*>(payload->Data);
        size_t len = static_cast<size_t>(payload->DataSize);
        if (len > 0 && raw_str[len - 1] == '\0') {
          --len;
        }
        std::string_view sv(raw_str, len);
        unsigned long value = 0;

        bool isAsset = false;
        auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), value);
        if (ec == std::errc())
          isAsset = true;
        if (isAsset) {
          AssetHandle handle = value;
          const AssetType type = AssetManager::GetAssetType(handle);

          switch (type) {
            case AssetType::Scene: {
              RequestSceneChange([this, handle] { OpenScene(handle); });
              break;
            }
            case AssetType::Texture2D: {
              if (m_HoveredEntity &&
                m_HoveredEntity.HasComponent<SpriteRendererComponent>())
                m_HoveredEntity.GetComponent<SpriteRendererComponent>().Texture =
                  handle;
              break;
            }
            case AssetType::Prefab: {
              if (m_DragPreview.Entity && m_DragPreview.Prefab == handle) {
                EndDragPreview(/*keep*/ true); // the preview is the placed object
                break;
              }
              Entity instance = m_CurrentScene->InstantiatePrefab(handle);
              glm::vec3 at;
              if (instance && MouseOnGrid(at)) // where it was dropped, on the grid's plane
                instance.GetComponent<TransformComponent>().LocalPosition = at;
              m_History.NotePossibleChange();
              break;
            }
            default:
              break;
          }
        }
      }
      ImGui::EndDragDropTarget();
    }
    // The drag left the viewport (or was cancelled): the preview goes.
    if (m_DragPreview.Entity && m_DragPreview.LastFrame != ImGui::GetFrameCount())
      EndDragPreview(/*keep*/ false);
    UI_ScriptViewport();
    UI_Gizmos();
    ImGui::End();
  } else if (m_DragPreview.Entity) {
    EndDragPreview(/*keep*/ false);
  }

  if (m_SceneCameraPanel.IsActive()) {
    if (m_FocusWindowPending && std::strcmp(m_FocusWindowPending, "Main Camera (preview)") == 0) {
      BringWindowToFront("Main Camera (preview)");
      m_FocusWindowPending = nullptr;
    }
    // Never scrolls: the image fills the window exactly, and overlays' zero-size marker items
    // (cursor resets after the tool strip, gizmo and handles) would otherwise add a few pixels
    // of item spacing below it and a scrollbar.
    ImGui::Begin("Main Camera (preview)", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::SetScrollX(0.0f); // (one scrolled before stays put otherwise)
    ImGui::SetScrollY(0.0f);
    m_SceneCameraPanel.OnImGuiRender();
    ImGui::End();
  }
  ApplyScriptCursor();
}

// The cursor shape a script asked for (Input::SetCursorShape: a link under a web page's
// pointer), over the game while it runs.
void EditorLayer::ApplyScriptCursor() {
  CE_PROFILE_FUNCTION();
  if (!m_CurrentScene || !m_CurrentScene->IsRunning() || Input::IsCursorOverridden())
    return;
  const Input::CursorShape shape = Input::GetCursorShape();
  if (shape == Input::CursorShape::Arrow)
    return;
  const bool overGame = m_SceneViewportPanel.IsHovered() || (m_SceneCameraPanel.IsActive() && m_SceneCameraPanel.IsHovered());
  if (overGame)
    ImGui::SetMouseCursor(shape == Input::CursorShape::Hand ? ImGuiMouseCursor_Hand : ImGuiMouseCursor_TextInput);
}

void EditorLayer::UI_Gizmos() {
  CE_PROFILE_FUNCTION();
  UpdateToolForSelection();
  UpdateUICursor();
  UI_ViewportOverlay();

  // A prefab that was just opened: frame it now that its first frame (and UI layout) exists.
  if (m_FramePrefabPending && m_CurrentScene && !m_CurrentScene->GetRootEntities().empty()) {
    m_FramePrefabPending = false;
    FrameEntity(m_CurrentScene->GetEntityByUUID(m_CurrentScene->GetRootEntities()[0]), /*resetRotation*/ true);
  }

  Entity selectedEntity =
      m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel")
          ->GetSelectedEntity();
  if (selectedEntity && m_GizmoType != -1) {
    auto &stateComponent = selectedEntity.GetComponent<ObjectStateComponent>();

    if (stateComponent.Locked)
      return;

    ImGuizmo::SetOrthographic(false);
    ImGuizmo::SetDrawlist();

    const glm::vec2 *viewportBounds = m_SceneViewportPanel.GetPanelBounds();

    ImGuizmo::SetRect(viewportBounds[0].x, viewportBounds[0].y,
                      viewportBounds[1].x - viewportBounds[0].x,
                      viewportBounds[1].y - viewportBounds[0].y);

    // Camera

    {
      const glm::mat4 &cameraProjection = m_EditorCamera.GetProjection();
      glm::mat4 cameraView = m_EditorCamera.GetViewMatrix();
      ImGuizmoDraw(selectedEntity, cameraProjection, cameraView);
    }
  }
}

// Unity-style status bar along the bottom: the latest console message (failed checks
// included), how long ago, and running counts. Clicking the message brings up the console.
void EditorLayer::UI_StatusBar() {
  CE_PROFILE_FUNCTION();
  const float height = ImGui::GetFrameHeight() + 4.0f;
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 2.0f));
  ImGui::PushStyleColor(ImGuiCol_WindowBg, EditorTheme::BgDeep);
  const ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings |
                                 ImGuiWindowFlags_NoScrollWithMouse;
  const bool open = ImGui::BeginViewportSideBar("##StatusBar", ImGui::GetMainViewport(), ImGuiDir_Down, height, flags);
  ImGui::PopStyleColor();
  ImGui::PopStyleVar();
  if (!open) {
    ImGui::End();
    return;
  }

  auto levelColor = [](DiagnosticLevel level) {
    switch (level) {
      case DiagnosticLevel::Warning: return EditorTheme::Warning;
      case DiagnosticLevel::Error:   return EditorTheme::Error;
      case DiagnosticLevel::Check:   return EditorTheme::Critical;
      case DiagnosticLevel::Trace:   return EditorTheme::Success;
      default:                       return EditorTheme::TextLabel;
    }
  };
  ImDrawList *dl = ImGui::GetWindowDrawList();
  const float centreY = ImGui::GetWindowPos().y + ImGui::GetWindowHeight() * 0.5f;

  // Right side first, so the message can use whatever is left: warning / error / check counts.
  struct Counter { DiagnosticLevel Level; const char *Tip; };
  const Counter counters[] = {{DiagnosticLevel::Warning, "Warnings"},
                              {DiagnosticLevel::Error, "Errors"},
                              {DiagnosticLevel::Check, "Failed checks (CE_API_CHECK)"}};
  float countersWidth = 0.0f;
  char countText[3][16];
  for (int i = 0; i < 3; ++i) {
    std::snprintf(countText[i], sizeof(countText[i]), "%u", Diagnostics::Count(counters[i].Level));
    countersWidth += 14.0f + ImGui::CalcTextSize(countText[i]).x + 12.0f;
  }

  // Scripts compiling in the background (hot reload): a spinner and what's being done.
  std::string compiling;
  if (m_ProjectActive && ScriptEngine::IsCompiling()) {
    compiling = ScriptEngine::GetCompileStatus();
    if (compiling.empty())
      compiling = "Compiling scripts";
  }
  const float compilingWidth = compiling.empty() ? 0.0f : std::min(ImGui::CalcTextSize(compiling.c_str()).x + 30.0f, 320.0f);

  // Latest message, clickable.
  const auto latest = Diagnostics::Latest();
  const float messageWidth = std::max(ImGui::GetContentRegionAvail().x - countersWidth - compilingWidth - 8.0f, 40.0f);
  const ImVec2 messageMin = ImGui::GetCursorScreenPos();
  if (ImGui::InvisibleButton("##LatestMessage", ImVec2(messageWidth, ImGui::GetFrameHeight())) && latest)
    ImGui::SetWindowFocus("Console");
  if (latest) {
    const ImVec4 color = levelColor(latest->Level);
    dl->AddCircleFilled(ImVec2(messageMin.x + 5.0f, centreY), 4.0f, ImGui::GetColorU32(color));
    std::string text = latest->Message;
    if (latest->Repeats > 1)
      text += "  (x" + std::to_string(latest->Repeats) + ")";
    if (!latest->Location.empty())
      text += "   " + latest->Location;
    const float textX = messageMin.x + 16.0f;
    ImGui::PushStyleColor(ImGuiCol_Text, latest->Level >= DiagnosticLevel::Warning ? color : EditorTheme::TextLabel);
    ImGui::RenderTextEllipsis(dl, ImVec2(textX, centreY - ImGui::GetTextLineHeight() * 0.5f),
                              ImVec2(messageMin.x + messageWidth, centreY + ImGui::GetTextLineHeight()),
                              messageMin.x + messageWidth, text.c_str(), nullptr, nullptr);
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("%s\n\nClick to open the console", text.c_str());
  }

  if (!compiling.empty()) {
    ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - countersWidth - compilingWidth);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##Compiling", ImVec2(compilingWidth, ImGui::GetFrameHeight()));
    // A spinner: an arc going round.
    const ImVec2 centre(p.x + 8.0f, centreY);
    const float t = (float)ImGui::GetTime() * 6.0f;
    dl->PathArcTo(centre, 5.0f, t, t + 4.2f, 16);
    dl->PathStroke(ImGui::GetColorU32(EditorTheme::AccentHovered), ImDrawFlags_None, 2.0f);
    ImGui::RenderTextEllipsis(dl, ImVec2(p.x + 20.0f, centreY - ImGui::GetTextLineHeight() * 0.5f),
                              ImVec2(p.x + compilingWidth - 6.0f, centreY + ImGui::GetTextLineHeight()),
                              p.x + compilingWidth - 6.0f, compiling.c_str(), nullptr, nullptr);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Scripts are compiling in the background; they load when it's done.\nErrors go to the console.");
  }

  // Counters, right-aligned.
  ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - countersWidth);
  for (int i = 0; i < 3; ++i) {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = 14.0f + ImGui::CalcTextSize(countText[i]).x;
    ImGui::InvisibleButton(counters[i].Tip, ImVec2(w, ImGui::GetFrameHeight()));
    const bool any = Diagnostics::Count(counters[i].Level) > 0;
    const ImVec4 c = any ? levelColor(counters[i].Level) : EditorTheme::TextDisabled;
    dl->AddCircleFilled(ImVec2(p.x + 4.0f, centreY), 4.0f, ImGui::GetColorU32(c));
    dl->AddText(ImVec2(p.x + 12.0f, centreY - ImGui::GetTextLineHeight() * 0.5f),
                ImGui::GetColorU32(any ? EditorTheme::Text : EditorTheme::TextDisabled), countText[i]);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("%s", counters[i].Tip);
    ImGui::SameLine(0.0f, 12.0f);
  }
  ImGui::End();
}

void EditorLayer::UI_Toolbar() {
  CE_PROFILE_FUNCTION();
  if (m_LoadedPrefab || EditorExtensions::IsEditingFocused()) // (editing a script, shader, mesh)
    return;

  ImGuiWindowClass tabWindowClass;
  tabWindowClass.DockNodeFlagsOverrideSet =
      ImGuiDockNodeFlags_NoTabBar | ImGuiDockNodeFlags_NoResizeFlagsMask_;
  ImGui::SetNextWindowClass(&tabWindowClass);

  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 2});
  ImGui::PushStyleVar(ImGuiStyleVar_ItemInnerSpacing, {0, 0});
  ImGuiWindowFlags tabStyle = ImGuiWindowFlags_NoDecoration |
                              ImGuiWindowFlags_NoScrollbar |
                              ImGuiWindowFlags_NoScrollWithMouse;

  ImGui::Begin("##toolbar", nullptr, tabStyle);
  {
    const ImVec4 actionSelected = EditorTheme::Selection;
    const ImVec4 actionHovered = EditorTheme::HeaderHovered;
    const ImVec4 actionActive = EditorTheme::Selection;

    bool canPop = true;
    bool hasPushedStartIcon = false;
    bool hasPushedPauseIcon = false;
    bool hasPushedSimulateIcon = false;

    float size = ImGui::GetWindowHeight() - 10.f;
    Ref<Texture2D> runtimeIcon = m_SceneState == SceneState::Play
                                     ? IconManager::GetIcon("StopIcon")
                                     : IconManager::GetIcon("StartIcon");
    Ref<Texture2D> pauseIcon = IconManager::GetIcon("PauseIcon");

    Ref<Texture2D> simulationIcon =
        m_SceneState == SceneState::Simulate
            ? IconManager::GetIcon("StopIcon")
            : IconManager::GetIcon("SimulateIcon");

    ImGui::SetCursorPosX((ImGui::GetWindowContentRegionMax().x * 0.5f - (size * 0.5f)));
    if (m_SceneState == SceneState::Play) {
      ImGui::PushStyleColor(ImGuiCol_Button, actionSelected);
      ImGui::PushStyleColor(ImGuiCol_ButtonHovered, actionHovered);
      ImGui::PushStyleColor(ImGuiCol_ButtonActive, actionActive);
      hasPushedStartIcon = true;
    }
    if (ImGui::ImageButton("##PLAY",
                           (ImTextureID)(uint64_t)runtimeIcon->GetImGuiTextureID(),
                           ImVec2(size, size), {0, 0}, {1, 1})) {
      if (m_SceneState == SceneState::Edit)
        OnScenePlay();
      else if (m_SceneState == SceneState::Play)
        OnSceneStop();
      canPop = false;
    }
    if ((m_SceneState == SceneState::Play && canPop) || (hasPushedStartIcon)) {
      ImGui::PopStyleColor(3);
      
    }
    ImGui::SameLine();
    // Paused: a blue button behind a white icon.
    if (m_IsScenePaused) {
      ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::Accent);
      ImGui::PushStyleColor(ImGuiCol_ButtonHovered, EditorTheme::AccentHovered);
      ImGui::PushStyleColor(ImGuiCol_ButtonActive, EditorTheme::AccentActive);
      hasPushedPauseIcon = true;
    }
    if (ImGui::ImageButton("##PAUSE",
                           (ImTextureID)(uint64_t)pauseIcon->GetImGuiTextureID(),
                           ImVec2(size, size), {1, 0}, {0, 1},
                           ImVec4(0, 0, 0, 0), ImVec4(1, 1, 1, 1))) {
      if (m_SceneState == SceneState::Edit || m_SceneState == SceneState::Play) {
        m_IsScenePaused = !m_IsScenePaused;
        OnScenePause(m_IsScenePaused);
      }
      canPop = false;
    }
    if (hasPushedPauseIcon) {
      ImGui::PopStyleColor(3);
    }
    ImGui::SameLine();
    if (m_SceneState == SceneState::Simulate) {
      ImGui::PushStyleColor(ImGuiCol_Button, actionSelected);
      ImGui::PushStyleColor(ImGuiCol_ButtonHovered, actionHovered);
      ImGui::PushStyleColor(ImGuiCol_ButtonActive, actionActive);
      hasPushedSimulateIcon = true;
    }
    if (ImGui::ImageButton(
            "##SIMULATE",
            (ImTextureID)(uint64_t)simulationIcon->GetImGuiTextureID(),
            ImVec2(size, size), {0, 0}, {1, 1})) {
      if (m_SceneState == SceneState::Edit)
        OnSceneSimulateStart();
      else if (m_SceneState == SceneState::Simulate)
        OnSceneSimulateStop();
      canPop = false;
    }
    if ((m_SceneState == SceneState::Simulate && canPop) || (hasPushedSimulateIcon)) {
      ImGui::PopStyleColor(3);
    }
    UI_ScriptToolbarButtons();

    ImGui::PopStyleVar(2);
  }
  ImGui::End();
}

void EditorLayer::UI_MenuBar() {
  CE_PROFILE_FUNCTION();
  if (!ImGui::BeginMenuBar())
    return;
  // Room around the menu titles, and padding inside the menus (the dockspace host it's drawn in
  // has none).
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(14.0f, 6.0f));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8.0f, 4.0f));

  const bool editing = m_SceneState == SceneState::Edit;
  const bool project = m_ProjectActive && Project::GetActive();
  auto hierarchy = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel");
  Entity selected = hierarchy ? hierarchy->GetSelectedEntity() : Entity{};

  // ---- File ----
  if (ImGui::BeginMenu("File")) {
    if (ImGui::MenuItem("New Project...", "Ctrl+Shift+N"))
      RequestSceneChange([this] { NewProject(); });
    if (ImGui::MenuItem("Open Project...", "Ctrl+Shift+O"))
      RequestSceneChange([this] { OpenProject(); });
    if (ImGui::MenuItem("Save Project", nullptr, false, project))
      SaveProject();
    ImGui::Separator();
    if (ImGui::BeginMenu("New Scene", project && editing)) {
      // Into the folder the Asset Browser is showing, like its own right-click menu.
      auto browser = m_PanelManager->GetPanel<AssetBrowserPanel>("AssetBrowserPanel");
      const std::filesystem::path folder = browser ? browser->GetCurrentDirectory() : Project::GetAssetDirectory();
      if (ImGui::MenuItem("Empty 2D Scene", "Ctrl+Alt+N"))
        RequestSceneChange([this, folder] { NewEmptyScene(folder); });
      if (ImGui::MenuItem("Sample 2D Scene", "Ctrl+N"))
        RequestSceneChange([this, folder] { NewSampleScene(folder); });
      ImGui::EndMenu();
    }
    if (ImGui::MenuItem("Save Scene", "Ctrl+S", false, project && editing)) {
      SaveScene();
      SaveProject();
    }
    if (ImGui::MenuItem("Save Scene As...", "Ctrl+Shift+S", false, project && editing)) {
      SaveSceneAs();
      SaveProject();
    }
    ImGui::Separator();
    // The Build panel: the project's build platforms, what they build for, and the build.
    if (ImGui::MenuItem("Build Settings...", "Ctrl+Shift+B", false, project && editing))
      m_PanelManager->SetPanelOpen("BuildPanel", true);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
      ImGui::SetTooltip("The game on its own, for the platforms this project builds for (Linux, Android...)");
    ImGui::Separator();
    if (ImGui::MenuItem("Exit"))
      // Asks about unsaved changes first, like switching scenes does.
      RequestSceneChange([] { Application::Get().Close(); });
    ImGui::EndMenu();
  }

  // ---- Edit ----
  if (ImGui::BeginMenu("Edit")) {
    const std::string undo = m_History.CanUndo() ? "Undo " + m_History.UndoLabel() : "Undo";
    const std::string redo = m_History.CanRedo() ? "Redo " + m_History.RedoLabel() : "Redo";
    if (ImGui::MenuItem(undo.c_str(), "Ctrl+Z", false, editing && m_History.CanUndo()))
      PerformUndo(false);
    if (ImGui::MenuItem(redo.c_str(), "Ctrl+Y", false, editing && m_History.CanRedo()))
      PerformUndo(true);
    ImGui::Separator();
    if (ImGui::MenuItem("Copy", "Ctrl+C", false, (bool)selected && editing))
      CopyEntity();
    if (ImGui::MenuItem("Paste", "Ctrl+V", false, editing))
      PasteEntity();
    if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, (bool)selected && editing))
      DuplicateEntity();
    if (ImGui::MenuItem("Delete", "Del", false, (bool)selected && editing))
      DeleteEntity();
    ImGui::Separator();
    if (ImGui::MenuItem("Frame Selected", "F", false, (bool)selected))
      FrameSelection();
    if (ImGui::MenuItem("Recenter View", "Z"))
      RecenterCamera();
    if (ImGui::MenuItem("2D View", nullptr, m_ViewMode == ViewMode::Mode2D))
      SetViewMode(m_ViewMode == ViewMode::Mode2D ? ViewMode::Mode3D : ViewMode::Mode2D);
    ImGui::MenuItem("Show All Gizmos", nullptr, &Project::GetConfig().ShowAllGizmos);
    if (ImGui::MenuItem("Show All Colliders", nullptr, &Project::GetConfig().ShowAllColliders))
      Project::SaveActive();
    ImGui::Separator();
    if (ImGui::MenuItem("Settings..."))
      SettingsPanel::Open();
    ImGui::Separator();
    if (ImGui::BeginMenu("Tool")) {
      struct T { const char *Name, *Key; ViewportTool Tool; };
      for (const T &t : {T{"Hand", "Q", ViewportTool::Hand}, T{"Move", "W", ViewportTool::Move},
                         T{"Rotate", "E", ViewportTool::Rotate}, T{"Scale", "R", ViewportTool::Scale},
                         T{"Rect", "T", ViewportTool::Rect}})
        if (ImGui::MenuItem(t.Name, t.Key, m_Tool == t.Tool))
          SetViewportTool(t.Tool);
      ImGui::Separator();
      ImGui::MenuItem("World Space Gizmo", nullptr, &m_GizmoWorldSpace);
      ImGui::MenuItem("Snapping", nullptr, &m_SnapEnabled);
      ImGui::EndMenu();
    }
    ImGui::EndMenu();
  }

  // ---- GameObject ----
  if (ImGui::BeginMenu("GameObject", project && editing && hierarchy)) {
    hierarchy->DrawCreateMenuItems(hierarchy->DefaultCreateParent());
    ImGui::Separator();
    if (ImGui::MenuItem("Create Empty Child", nullptr, false, (bool)selected))
      hierarchy->CreateEmpty(selected.GetUUID());
    ImGui::EndMenu();
  }

  // ---- Play ----
  if (ImGui::BeginMenu("Play", project)) {
    if (ImGui::MenuItem(editing ? "Play" : "Stop", "Ctrl+F5", m_SceneState == SceneState::Play))
      editing ? OnScenePlay() : OnSceneStop();
    if (ImGui::MenuItem(m_SceneState == SceneState::Simulate ? "Stop Simulating" : "Simulate", "Ctrl+F7",
                        m_SceneState == SceneState::Simulate, editing || m_SceneState == SceneState::Simulate))
      editing ? OnSceneSimulateStart() : OnSceneSimulateStop();
    if (ImGui::MenuItem("Pause", nullptr, m_IsScenePaused, !editing)) {
      m_IsScenePaused = !m_IsScenePaused;
      OnScenePause(m_IsScenePaused);
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Run in Player", "Ctrl+B", false, editing))
      RunInPlayer();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
      ImGui::SetTooltip("Save, then play the game in its own window (CatRuntime), from the start scene");
    ImGui::EndMenu();
  }

  // ---- Window ----
  if (ImGui::BeginMenu("Window")) {
    if (ImGui::MenuItem("New Inspector", nullptr, false, project))
      OpenNewInspector();
    ImGui::Separator();
    bool viewport = m_SceneViewportPanel.IsActive();
    if (ImGui::MenuItem("Viewport", nullptr, &viewport))
      m_SceneViewportPanel.SetActive(viewport);
    bool preview = m_SceneCameraPanel.IsActive();
    if (ImGui::MenuItem("Main Camera (preview)", nullptr, &preview, !m_LoadedPrefab))
      m_SceneCameraPanel.SetActive(preview);
    ImGui::Separator();
    for (const PanelData &panel : m_PanelManager->GetPanelData()) {
      // "InspectorPanel" -> "Inspector"
      std::string name = panel.ID;
      if (const size_t hash = name.find("Panel#"); hash != std::string::npos)
        name = name.substr(0, hash) + " " + name.substr(hash + 6); // "InspectorPanel#2" -> "Inspector 2"
      else if (name.size() > 5 && name.ends_with("Panel"))
        name.resize(name.size() - 5);
      if (ImGui::MenuItem(name.c_str(), nullptr, panel.IsOpen))
        m_PanelManager->SetPanelOpen(panel.ID, !panel.IsOpen);
    }
    ImGui::Separator();
    UI_LayoutMenu();
    ImGui::EndMenu();
  }

  // ---- Tools (scripts' "Tools/..." items join it) ----
  if (ImGui::BeginMenu("Tools", project)) {
    if (ImGui::MenuItem("XR Interaction Binds"))
      XRBindsPanel::Open();
    ImGui::EndMenu();
  }

  UI_ScriptMenus();

  // ---- Help ----
  if (ImGui::BeginMenu("Help")) {
    if (ImGui::MenuItem("Keyboard Shortcuts"))
      m_OpenShortcutsPopup = true;
    if (ImGui::MenuItem("About CatEngine"))
      m_OpenAboutPopup = true;
    ImGui::EndMenu();
  }

  ImGui::PopStyleVar(3);
  ImGui::EndMenuBar();
}

// Help dialogs, opened from the menu but drawn here at the top level (a popup opened inside a
// menu belongs to the menu's ID scope and would never be found from outside it).
void EditorLayer::UI_HelpPopups() {
  CE_PROFILE_FUNCTION();
  if (m_OpenShortcutsPopup) {
    ImGui::OpenPopup("Keyboard Shortcuts");
    m_OpenShortcutsPopup = false;
  }
  if (m_OpenAboutPopup) {
    ImGui::OpenPopup("About CatEngine");
    m_OpenAboutPopup = false;
  }

  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  if (ImGui::BeginPopupModal("Keyboard Shortcuts", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    static const std::pair<const char *, const char *> kShortcuts[] = {
        {"Q / W / E / R / T", "Hand / Move / Rotate / Scale / Rect tool"},
        {"Right-drag", "3D: look around (orbit after F; Shift turns in place)   2D: pan"},
        {"Right + W A S D Q E", "3D: fly   2D: move, Q/E zoom   (Shift faster, Alt slower)"},
        {"Right-click", "Leave orbit mode"},
        {"Middle-drag", "Pan"},
        {"Alt + left / middle / right drag", "Orbit / pan / zoom"},
        {"F", "Frame the selection"},
        {"Z  or  Home", "Look at the origin"},
        {"Ctrl (while dragging)", "Flip snapping"},
        {"Ctrl + C / V / D", "Copy / paste / duplicate"},
        {"Delete", "Delete the selection"},
        {"Ctrl + S / Ctrl + Shift + S", "Save scene / save as"},
        {"Ctrl + N / Ctrl + Alt + N", "New sample scene / new empty scene"},
        {"Ctrl + Shift + N / Ctrl + Shift + O", "New project / open project"},
        {"Ctrl + F5 / Ctrl + F7", "Play / simulate"},
    };
    if (ImGui::BeginTable("##Shortcuts", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
      for (const auto &[keys, action] : kShortcuts) {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::TextUnformatted(keys);
        ImGui::TableSetColumnIndex(1);
        ImGui::TextDisabled("%s", action);
      }
      ImGui::EndTable();
    }
    ImGui::Spacing();
    if (ImGui::Button("Close", ImVec2(-1.0f, 0.0f)) || ImGui::IsKeyPressed(ImGuiKey_Escape))
      ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }

  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  if (ImGui::BeginPopupModal("About CatEngine", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::TextUnformatted("CatEngine Editor");
    ImGui::TextDisabled("2D engine with scripting, UI and prefabs");
    ImGui::Spacing();
    ImGui::TextDisabled("ImGui %s", IMGUI_VERSION);
    ImGui::Spacing();
    if (ImGui::Button("Close", ImVec2(-1.0f, 0.0f)) || ImGui::IsKeyPressed(ImGuiKey_Escape))
      ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
}

void EditorLayer::SetEditorScene(AssetHandle handle, const Ref<Scene> &scene,
                                 bool isPrefab) {
  CE_PROFILE_FUNCTION();
  ScriptEngine::GetMutable().ClearEditorInstances(); // they belong to the scene being left
  m_EditorScene = scene;
  m_EditorScene->SetPrefabScene(isPrefab);
  m_EditorScene->OnViewportResize(m_SceneViewportPanel.GetWidth(), m_SceneViewportPanel.GetHeight());

  m_PanelManager->SetSceneContext(m_EditorScene);
  m_SceneViewportPanel.SetContext(m_EditorScene);
  m_SceneCameraPanel.SetContext(m_EditorScene);
  ScriptEngine::GetMutable().SetSceneContext(m_EditorScene);
  m_CurrentScene = m_EditorScene;
  m_CurrentSceneHandle = handle;
  SceneManager::SetActiveScene(handle);

  // Edits happen on this copy, so it is what the asset manager must save and check for dirt.
  Project::GetActive()->GetEditorAssetManager()->SetWorkingCopy(handle, m_EditorScene);

  m_History.End();
  m_HistoryBeginPending = true; // after its first frame (layout, prefab sync) has settled
}

void EditorLayer::SaveSceneAs() {
  CE_PROFILE_FUNCTION();

  if (m_SceneState != SceneState::Edit)
    return;

  m_EditorScenePath = FileDialog::SaveFile({{"CatEngine Scene", "catscene"}});
  if (!m_EditorScenePath.empty())
    SaveScene();
}

void EditorLayer::SaveScene() {
  CE_PROFILE_FUNCTION();

  if (m_SceneState != SceneState::Edit)
    return;

  if (!AssetManager::IsAssetHandleValid(m_CurrentSceneHandle)) {
    CE_API_WARN("Failed to find valid asset handle for current scene!");
    return;
  }

  auto sceneMetaData = Project::GetActive()->GetEditorAssetManager()->GetMetaData(m_CurrentSceneHandle);
  auto absPath = std::filesystem::absolute(Project::GetAssetDirectory() / sceneMetaData.SourceFilePath);
  CE_API_WARN("Attempting to save at {}", absPath.generic_string());

  Project::GetActive()->GetEditorAssetManager()->SaveAsset(m_CurrentSceneHandle);
}

// <dir>/<stem>.catscene, or <stem>1, <stem>2... when that's taken.
static std::filesystem::path UniqueScenePath(const std::filesystem::path &dir, const std::string &stem) {
  std::filesystem::path path = dir / (stem + ".catscene");
  for (int i = 1; std::filesystem::exists(path); ++i)
    path = dir / (stem + std::to_string(i) + ".catscene");
  return path;
}

void EditorLayer::NewSampleScene(const std::filesystem::path &loadPath) {
  CE_PROFILE_FUNCTION();
  const std::filesystem::path sample = std::filesystem::absolute(Application::Get().GetMainPath() / "Resources/Samples/SampleScene2D.catscene");
  const std::filesystem::path file = UniqueScenePath(loadPath, "SampleScene2D");
  std::filesystem::copy(sample, file);
  OpenNewSceneFile(file);
}

void EditorLayer::NewEmptyScene(const std::filesystem::path &loadPath) {
  CE_PROFILE_FUNCTION();
  const std::filesystem::path sample = std::filesystem::absolute(Application::Get().GetMainPath() / "Resources/Samples/EmptyScene2D.catscene");
  const std::filesystem::path file = UniqueScenePath(loadPath, "EmptyScene2D");
  std::filesystem::copy(sample, file);
  OpenNewSceneFile(file);
}

// The 3D (and VR) template's first scene, made here rather than copied: its meshes are the
// built-in primitives. A camera and a light over a ground, with a cube and a sphere that fall on
// it when played.
void EditorLayer::NewSampleScene3D(const std::filesystem::path &loadPath) {
  CE_PROFILE_FUNCTION();
  Ref<Scene> scene = CreateRef<Scene>();
  auto place = [](Entity e, glm::vec3 position, glm::vec3 degrees, glm::vec3 scale = glm::vec3(1.0f)) {
    auto &t = e.GetComponent<TransformComponent>();
    t.LocalPosition = position;
    t.LocalRotation = glm::radians(degrees);
    t.LocalScale = scale;
  };

  Entity camera = scene->CreateEntity("Main Camera");
  place(camera, {0.0f, 3.0f, 9.0f}, {-15.0f, 0.0f, 0.0f});
  auto &cc = camera.AddComponent<CameraComponent>();
  cc.Camera.SetProjectionType(SceneCamera::ProjectionType::Perspectice);
  cc.Primary = true;

  Entity light = scene->CreateEntity("Directional Light");
  place(light, {0.0f, 6.0f, 0.0f}, {-50.0f, -30.0f, 0.0f}); // (down and across: faces and sides differ)
  light.AddComponent<DirectionalLightComponent>();

  using Body = Rigidbody3DComponent::BodyType;
  auto body = [&](const char *name, MeshPrimitive shape, Body type, glm::vec3 position, glm::vec3 degrees,
                  glm::vec3 scale = glm::vec3(1.0f)) {
    Entity e = scene->CreateEntity(name);
    place(e, position, degrees, scale);
    e.AddComponent<MeshRendererComponent>(MeshLibrary::GetPrimitiveHandle(shape));
    e.AddComponent<Rigidbody3DComponent>().Type = type;
    return e;
  };
  body("Ground", MeshPrimitive::Cube, Body::Static, {0.0f, -0.25f, 0.0f}, {}, {20.0f, 0.5f, 20.0f})
      .AddComponent<BoxCollider3DComponent>();
  body("Cube", MeshPrimitive::Cube, Body::Dynamic, {-1.0f, 3.0f, 0.0f}, {20.0f, 30.0f, 10.0f})
      .AddComponent<BoxCollider3DComponent>();
  body("Sphere", MeshPrimitive::Sphere, Body::Dynamic, {1.2f, 5.0f, 0.5f}, {})
      .AddComponent<SphereCollider3DComponent>();

  const std::filesystem::path file = UniqueScenePath(loadPath, "SampleScene3D");
  if (!SceneSerializer::Serialize(file, scene)) {
    CE_CLI_ERROR("Couldn't write {}: starting from the 2D sample instead", file.string());
    NewSampleScene(loadPath);
    return;
  }
  OpenNewSceneFile(file);
}

// A scene file just written into the project: imported, and opened for editing.
void EditorLayer::OpenNewSceneFile(const std::filesystem::path &file) {
  CE_PROFILE_FUNCTION();
  auto assetManager = Project::GetActive()->GetEditorAssetManager();
  const AssetHandle sceneHandle = assetManager->ImportNewAsset(file);
  Ref<Scene> readOnlyScene = AssetManager::GetAsset<Scene>(sceneHandle);
  Ref<Scene> newScene = CreateRef<Scene>();
  readOnlyScene->CopyTo(newScene); // CopyTo sets the handle and clears dirty, so register after it
  Project::GetActive()->OpenScene(sceneHandle);
  SetEditorScene(sceneHandle, newScene, false);
  m_EditorScenePath = Project::GetAssetDirectory() / assetManager->GetSourceFilePath(sceneHandle);
  RestoreSceneCamera(); // (a new scene: the view its content needs, 2D or 3D)
}

void EditorLayer::OpenScene(const AssetHandle &handle) {
  CE_PROFILE_FUNCTION();
  auto assetManager = Project::GetActive()->GetEditorAssetManager();
  StoreSceneCamera(); // for the scene being left, before the handle changes
  if (!AssetManager::IsAssetHandleValid(handle)) {
    CE_API_ERROR("Scene Asset Handle is Invalid!");
    auto console = m_PanelManager->GetPanel<ConsolePanel>("ConsolePanel");
    console->WriteError("Scene Asset Handle: " + std::to_string(handle) + " is invalid!");
    return;
  }

  LoadingScreen::Scope loading("Loading " + assetManager->GetMetaData(handle).AssetName);
  // Its fonts are baked here too (they'd otherwise bake on the first frame that draws text);
  // planned unless this is part of a bigger job (opening the project) that counted it already.
  std::vector<AssetHandle> sceneFonts;
  {
    const size_t steps = PlanSceneLoad(handle, sceneFonts);
    if (!LoadingScreen::HasPlan())
      LoadingScreen::SetPlan(steps);
  }
  Ref<Scene> readOnlyScene = nullptr;
  Ref<Asset> asset = Project::GetActive()->GetEditorAssetManager()->GetAsset(handle);
  switch (asset->GetType()) {
    case AssetType::Scene: {
      readOnlyScene = (Ref<Scene> &)asset;
      m_LoadedPrefab = nullptr;
      m_SceneCameraPanel.SetActive(true);
      break;
    }
    case AssetType::Prefab: {
      Ref<Prefab> prefab = (Ref<Prefab> &)asset;
      readOnlyScene = prefab->GetScene();
      m_LoadedPrefab = prefab;
      m_SceneCameraPanel.SetActive(false);
      break;
    }
    default:
      return;
  }

  Ref<Scene> newScene = CreateRef<Scene>();
  readOnlyScene->CopyTo(newScene);   // CopyTo sets the handle and clears dirty, so register after it
  Project::GetActive()->OpenScene(handle);
  SetEditorScene(handle, newScene, m_LoadedPrefab != nullptr);
  m_EditorScenePath = Project::GetAssetDirectory() / assetManager->GetSourceFilePath(handle);
  RestoreSceneCamera();
  PreloadFonts(sceneFonts);
}

void EditorLayer::StoreSceneCamera() {
  CE_PROFILE_FUNCTION();
  if (!Project::GetActive() || m_CurrentSceneHandle == 0 || m_LoadedPrefab)
    return; // prefabs are framed fresh every time
  EditorCameraState state = m_EditorCamera.GetState();
  state.View3D = m_ViewMode == ViewMode::Mode3D;
  Project::GetConfig().SceneCameras[m_CurrentSceneHandle] = state;
}

void EditorLayer::RestoreSceneCamera() {
  CE_PROFILE_FUNCTION();
  if (m_LoadedPrefab) {
    SetViewMode(ViewMode::Mode2D, /*snapCamera*/ false);
    m_FramePrefabPending = true; // needs this frame's UI layout for its bounds
    return;
  }
  auto &cameras = Project::GetConfig().SceneCameras;
  if (auto it = cameras.find(m_CurrentSceneHandle); it != cameras.end()) {
    m_EditorCamera.SetState(it->second);
    SetViewMode(it->second.View3D ? ViewMode::Mode3D : ViewMode::Mode2D, /*snapCamera*/ false);
    return;
  }
  // A scene opened for the first time: the view its content needs. A 3D scene (meshes, 3D
  // physics or 3D lights) in 3D, looking down over the grid at an angle; otherwise 2D, face on.
  m_EditorCamera.SetState(EditorCameraState{});
  SetViewMode(SceneIs3D(m_CurrentScene) ? ViewMode::Mode3D : ViewMode::Mode2D, /*snapCamera*/ true);
}

bool EditorLayer::SceneIs3D(const Ref<Scene> &scene) {
  if (!scene)
    return false;
  auto any = [&](auto view) { return view.begin() != view.end(); };
  return any(scene->GetAllComponentsWith<MeshRendererComponent>()) || any(scene->GetAllComponentsWith<Rigidbody3DComponent>()) ||
         any(scene->GetAllComponentsWith<DirectionalLightComponent>()) || any(scene->GetAllComponentsWith<PointLightComponent>()) ||
         any(scene->GetAllComponentsWith<SpotLightComponent>());
}

bool EditorLayer::ComputeWorldBounds(Entity root, bool includeChildren, glm::vec3 &outMin, glm::vec3 &outMax) {
  CE_PROFILE_FUNCTION();
  return m_CurrentScene->ComputeEntityBounds(root, includeChildren, outMin, outMax); // shared with thumbnails
}

void EditorLayer::FrameEntity(Entity e, bool resetRotation) {
  CE_PROFILE_FUNCTION();
  glm::vec3 min, max;
  if (!e || !ComputeWorldBounds(e, true, min, max))
    return;
  const glm::vec3 center = (min + max) * 0.5f;
  const float radius = std::max(glm::length(max - min) * 0.5f, 0.5f);
  const bool flat = m_ViewMode == ViewMode::Mode2D;
  m_EditorCamera.Frame(center, radius, resetRotation || flat); // 2D frames face-on
  m_OrbitFocus = !flat; // 3D: right-drag now orbits this
}

// Unity-style navigation, without Alt (Alt + mouse is the camera's own orbit/pan/zoom):
//   right-drag      look around where the camera stands, and while held
//   W/S A/D Q/E     fly forward/back, strafe, down/up  (Shift faster, Alt slower)
//   middle-drag     pan, with any tool;  left-drag pans with the Hand tool
void EditorLayer::UpdateEditorCameraInput(float dt) {
  CE_PROFILE_FUNCTION();
  const ImVec2 m = ImGui::GetMousePos();
  const glm::vec2 mouse(m.x, m.y);
  const glm::vec2 delta = mouse - m_LastMouse;
  m_LastMouse = mouse;
  m_CameraNavigating = false;

  const bool alt = Input::IsKeyPressed(KeyCode::LeftAlt) || Input::IsKeyPressed(KeyCode::RightAlt);
  const bool lmb = Input::IsMouseButtonPressed(MouseCode::ButtonLeft);
  const bool rmb = Input::IsMouseButtonPressed(MouseCode::ButtonRight);
  const bool mmb = Input::IsMouseButtonPressed(MouseCode::ButtonMiddle);
  // A drag that started in the viewport keeps working outside it until released.
  const bool ours = m_SceneViewportPanel.IsMouseCaptured();

  // Hand panning starts with a click on the scene itself (not the toolbar or compass).
  if (m_Tool == ViewportTool::Hand && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
      m_SceneViewportPanel.IsHovered() && !m_OverlayHovered && !alt)
    m_HandPanning = true;
  if (!lmb)
    m_HandPanning = false;

  // Right click without dragging leaves orbit mode; dragging (past a few pixels) orbits.
  if (ImGui::IsMouseClicked(ImGuiMouseButton_Right) && m_SceneViewportPanel.IsHovered()) {
    m_RightPressPos = mouse;
    m_RightDragged = false;
  }
  if (rmb && glm::distance(mouse, m_RightPressPos) > 4.0f)
    m_RightDragged = true;
  if (ImGui::IsMouseReleased(ImGuiMouseButton_Right) && !m_RightDragged)
    m_OrbitFocus = false;

  if (!ours || ImGui::GetIO().WantTextInput)
    return;

  const bool flat = m_ViewMode == ViewMode::Mode2D;
  if (rmb && !alt && flat) {
    // 2D camera: right-drag pans; W/A/S/D move in the plane, Q/E zoom out/in.
    m_CameraNavigating = true;
    if (delta != glm::vec2(0.0f) && m_RightDragged)
      m_EditorCamera.PanPixels(delta);
    glm::vec2 move(0.0f);
    if (Input::IsKeyPressed(KeyCode::W)) move.y += 1.0f;
    if (Input::IsKeyPressed(KeyCode::S)) move.y -= 1.0f;
    if (Input::IsKeyPressed(KeyCode::D)) move.x += 1.0f;
    if (Input::IsKeyPressed(KeyCode::A)) move.x -= 1.0f;
    float zoom = 0.0f;
    if (Input::IsKeyPressed(KeyCode::E)) zoom -= 1.0f;
    if (Input::IsKeyPressed(KeyCode::Q)) zoom += 1.0f;
    if (move != glm::vec2(0.0f) || zoom != 0.0f) {
      const bool shift = Input::IsKeyPressed(KeyCode::LeftShift) || Input::IsKeyPressed(KeyCode::RightShift);
      float speed = 1.2f;
      if (shift) speed *= 3.0f;
      if (Input::IsKeyPressed(KeyCode::LeftAlt) || Input::IsKeyPressed(KeyCode::RightAlt)) speed *= 0.25f;
      EditorCameraState state = m_EditorCamera.GetState();
      if (move != glm::vec2(0.0f)) // in view widths per second, so it feels the same at any zoom
        state.FocalPoint += glm::vec3(glm::normalize(move), 0.0f) * std::max(state.Distance, 1.0f) * speed * dt;
      if (zoom != 0.0f)
        state.Distance = std::clamp(state.Distance * std::exp(zoom * speed * dt), 0.05f, 100000.0f);
      m_EditorCamera.SetState(state);
    }
    return;
  }

  if (rmb && !alt) {
    m_CameraNavigating = true;
    const bool shiftHeld = Input::IsKeyPressed(KeyCode::LeftShift) || Input::IsKeyPressed(KeyCode::RightShift);
    if (delta != glm::vec2(0.0f) && m_RightDragged) { // a plain click mustn't nudge the view
      if (m_OrbitFocus && !shiftHeld)
        m_EditorCamera.Orbit(delta);   // around what F framed
      else
        m_EditorCamera.FlyLook(delta); // turn in place
    }

    glm::vec3 move(0.0f);
    if (Input::IsKeyPressed(KeyCode::W)) move += m_EditorCamera.GetForwardDirection();
    if (Input::IsKeyPressed(KeyCode::S)) move -= m_EditorCamera.GetForwardDirection();
    if (Input::IsKeyPressed(KeyCode::D)) move += m_EditorCamera.GetRightDirection();
    if (Input::IsKeyPressed(KeyCode::A)) move -= m_EditorCamera.GetRightDirection();
    if (Input::IsKeyPressed(KeyCode::E)) move += m_EditorCamera.GetUpDirection();
    if (Input::IsKeyPressed(KeyCode::Q)) move -= m_EditorCamera.GetUpDirection();
    if (move != glm::vec3(0.0f)) {
      m_OrbitFocus = false; // flew away from it
      const bool shift = Input::IsKeyPressed(KeyCode::LeftShift) || Input::IsKeyPressed(KeyCode::RightShift);
      // Proportional to the zoom, so flying feels the same close up and far away.
      float speed = std::max(m_EditorCamera.GetDistance(), 1.0f) * 1.2f;
      if (shift) speed *= 3.0f;
      if (Input::IsKeyPressed(KeyCode::LeftAlt) || Input::IsKeyPressed(KeyCode::RightAlt)) speed *= 0.25f;
      m_EditorCamera.Move(glm::normalize(move) * speed * dt);
    }
    return;
  }

  if ((mmb && !alt) || m_HandPanning) {
    m_CameraNavigating = true;
    if (delta != glm::vec2(0.0f)) {
      m_EditorCamera.PanPixels(delta);
      m_OrbitFocus = false; // panned off it
    }
  }
}

void EditorLayer::PerformUndo(bool redo) {
  CE_PROFILE_FUNCTION();
  if (m_SceneState != SceneState::Edit || !m_History.IsActive())
    return;
  // Undo recreates entities, so hold on to the selection by its ID.
  auto hierarchy = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel");
  const Entity before = hierarchy->GetSelectedEntity();
  const UUID primary = before ? before.GetUUID() : UUID(0);
  const std::vector<UUID> selection = hierarchy->GetSelection();
  EndUIDrag();

  const bool done = redo ? m_History.Redo() : m_History.Undo();
  if (!done)
    return;
  hierarchy->SetSelection(selection, primary); // those that still exist
  m_PanelManager->GetPanel<InspectorPanel>("InspectorPanel")->UpdateEntitySelection();
}

void EditorLayer::SetViewMode(ViewMode mode, bool snapCamera) {
  CE_PROFILE_FUNCTION();
  m_ViewMode = mode;
  m_EditorCamera.SetRotationLocked(mode == ViewMode::Mode2D); // 2D: pan and zoom only
  if (!snapCamera)
    return;
  // Face the grid's plane: straight at XY in 2D, looking down over XZ at an angle in 3D.
  EditorCameraState state = m_EditorCamera.GetState();
  state.Pitch = mode == ViewMode::Mode2D ? 0.0f : 0.5f;
  state.Yaw = mode == ViewMode::Mode2D ? 0.0f : -0.6f;
  m_EditorCamera.SetState(state);
  m_OrbitFocus = false;
}

// The editor grid, on XY (2D) or XZ (3D), centred under what the camera looks at. Spacing
// steps by 10 with zoom (major lines every 10 cells); minor lines fade out as they get dense,
// so switching steps doesn't pop. The two axes through the origin are drawn in axis colours.
void EditorLayer::DrawEditorGrid() {
  CE_PROFILE_FUNCTION();
  const bool flat = m_ViewMode == ViewMode::Mode2D;
  const glm::vec3 f = m_EditorCamera.GetFocalPoint();
  const glm::vec2 centre = flat ? glm::vec2(f.x, f.y) : glm::vec2(f.x, f.z); // in the plane's (u, v)
  // In 3D the grid is depth-tested against the meshes: a hair below y = 0, so a floor lying exactly
  // on it hides it cleanly (level with it, the two would flicker).
  const float sink = flat ? 0.0f : -0.002f * std::max(m_EditorCamera.GetDistance(), 1.0f);
  auto P = [&](float u, float v) { return flat ? glm::vec3(u, v, 0.0f) : glm::vec3(u, sink, v); };

  // How much of the plane is in view, roughly, at the focal distance.
  const float distance = std::max(m_EditorCamera.GetDistance(), 0.01f);
  const float viewHeight = 2.0f * distance * std::tan(glm::radians(m_EditorCamera.GetFOV()) * 0.5f);
  const glm::vec2 *b = m_SceneViewportPanel.GetPanelBounds();
  const float aspect = std::max((b[1].x - b[0].x) / std::max(b[1].y - b[0].y, 1.0f), 1.0f);
  const float extent = viewHeight * aspect * (flat ? 0.75f : 2.5f); // 3D sees much further toward the horizon

  // About a dozen minor cells across the view.
  const float ideal = viewHeight / 12.0f;
  const float exponent = std::floor(std::log10(ideal));
  const float step = std::pow(10.0f, exponent);
  const float fade = 1.0f - (std::log10(ideal) - exponent); // 1 just after a step change, toward 0 before the next

  const int count = std::min((int)std::ceil(extent / step), 400);
  const glm::vec4 minor(1.0f, 1.0f, 1.0f, 0.07f * fade);
  const glm::vec4 major(1.0f, 1.0f, 1.0f, 0.16f);
  const glm::vec4 axisU = glm::vec4(0.80f, 0.28f, 0.28f, 0.75f);                                   // X
  const glm::vec4 axisV = flat ? glm::vec4(0.42f, 0.67f, 0.24f, 0.75f) : glm::vec4(0.25f, 0.47f, 0.84f, 0.75f); // Y or Z

  const long long cu = (long long)std::floor(centre.x / step), cv = (long long)std::floor(centre.y / step);
  const float u0 = centre.x - extent, u1 = centre.x + extent, v0 = centre.y - extent, v1 = centre.y + extent;
  for (int i = -count; i <= count; ++i) {
    // Lines of constant u (running along v), then constant v.
    for (int dir = 0; dir < 2; ++dir) {
      const long long k = (dir == 0 ? cu : cv) + i;
      const float a = (float)k * step;
      glm::vec4 color = (k % 10 == 0) ? major : minor;
      if (k == 0)
        color = dir == 0 ? axisV : axisU; // u = 0 is the V axis; v = 0 is the U (X) axis
      if (color.a <= 0.005f)
        continue;
      if (dir == 0)
        Renderer2D::DrawLine(P(a, v0), P(a, v1), color, -1);
      else
        Renderer2D::DrawLine(P(u0, a), P(u1, a), color, -1);
    }
  }
}

bool EditorLayer::SelectionGroupBounds(std::vector<std::pair<Entity, std::pair<glm::vec3, glm::vec3>>> &members,
                                       glm::vec3 &min, glm::vec3 &max) {
  CE_PROFILE_FUNCTION();
  members.clear();
  auto hierarchy = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel");
  if (!hierarchy || !m_CurrentScene)
    return false;
  for (UUID id : hierarchy->GetSelectionRoots()) {
    Entity e = m_CurrentScene->GetEntityByUUID(id);
    if (!e || e.HasComponent<RectTransformComponent>()) // UI moves with the rect tool
      continue;
    glm::vec3 a, b;
    if (!ComputeWorldBounds(e, true, a, b)) {
      const glm::vec3 p = e.GetComponent<TransformComponent>().WorldPosition; // no visuals: its position
      a = b = p;
    }
    if (members.empty()) {
      min = a;
      max = b;
    } else {
      min = glm::min(min, a);
      max = glm::max(max, b);
    }
    members.push_back({e, {a, b}});
  }
  return !members.empty();
}

// The entity's box in its own space (children included), drawn through its world transform: it
// turns and scales with the object. A flat (2D) object gets its outline.
// The selected entity's 3D colliders, as wireframes in green (triggers paler), where the physics
// will put them: the entity's position and turn, sizes times its scale.
void EditorLayer::DrawComponentGizmos() {
  CE_PROFILE_FUNCTION();
  Ref<Scene> scene = m_CurrentScene ? m_CurrentScene : m_EditorScene;
  if (!scene)
    return;
  auto hierarchy = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel");
  const bool all = Project::GetConfig().ShowAllGizmos;
  auto chosen = [&](Entity e) { return all || hierarchy->IsSelected(e.GetUUID()); };
  const glm::vec3 eye = m_EditorCamera.GetPosition();

  // Where an object is and which way it faces (scale left out).
  auto pose = [](Entity e, glm::vec3 &position, glm::quat &rotation) {
    glm::vec3 euler, scale;
    Math::DecomposeTransform(e.GetWorldTransform(), position, euler, scale);
    rotation = glm::quat(euler);
  };
  // Two unit axes across `axis`.
  auto across = [](const glm::vec3 &axis, glm::vec3 &u, glm::vec3 &v) {
    const glm::vec3 helper = std::abs(axis.y) > 0.95f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0);
    u = glm::normalize(glm::cross(axis, helper));
    v = glm::cross(axis, u);
  };
  auto circle = [](const glm::vec3 &center, const glm::vec3 &u, const glm::vec3 &v, float radius, const glm::vec4 &color) {
    constexpr int kSegments = 48;
    for (int i = 0; i < kSegments; ++i) {
      const float a0 = glm::two_pi<float>() * i / kSegments, a1 = glm::two_pi<float>() * (i + 1) / kSegments;
      Renderer2D::DrawLine(center + (u * std::cos(a0) + v * std::sin(a0)) * radius,
                           center + (u * std::cos(a1) + v * std::sin(a1)) * radius, color, -1);
    }
  };
  // A size that stays about the same on screen.
  auto screenSize = [&](const glm::vec3 &at, float fraction) {
    return std::max(glm::distance(eye, at), 0.5f) * fraction;
  };

  // ---- Cameras: an icon facing the view (click it to select the camera); the frustum ----
  const Ref<Texture2D> icon = IconManager::GetIcon("CameraIcon");
  const glm::mat4 facing(glm::vec4(m_EditorCamera.GetRightDirection(), 0.0f), glm::vec4(m_EditorCamera.GetUpDirection(), 0.0f),
                         glm::vec4(-m_EditorCamera.GetForwardDirection(), 0.0f), glm::vec4(0, 0, 0, 1));
  for (auto handle : scene->GetAllComponentsWith<CameraComponent>()) {
    Entity e{handle, scene.get()};
    auto &cc = e.GetComponent<CameraComponent>();
    glm::vec3 position;
    glm::quat rotation;
    pose(e, position, rotation);
    if (icon) {
      const float size = screenSize(position, 0.07f);
      const glm::mat4 billboard = glm::translate(glm::mat4(1.0f), position) * facing * glm::scale(glm::mat4(1.0f), glm::vec3(size));
      // Grey and see-through, so it marks the camera without hiding the scene behind it.
      Renderer2D::DrawQuad(billboard, icon, glm::vec4(0.62f, 0.62f, 0.62f, cc.Active ? 0.55f : 0.25f), 1.0f,
                           (int)(uint32_t)handle);
    }
    if (!chosen(e))
      continue;
    // What it sees, in the shape of its output (not whichever view last resized the scene's
    // cameras): a fixed ratio or resolution, or the game view's size.
    float aspect = 16.0f / 9.0f;
    if (cc.AspectMode == CameraAspectMode::Ratio && cc.AspectRatio.y > 0.0f)
      aspect = cc.AspectRatio.x / cc.AspectRatio.y;
    else if (cc.AspectMode == CameraAspectMode::Pixels && cc.Resolution.y > 0.0f)
      aspect = cc.Resolution.x / cc.Resolution.y;
    else if (m_SceneCameraPanel.GetWidth() > 0 && m_SceneCameraPanel.GetHeight() > 0)
      aspect = (float)m_SceneCameraPanel.GetWidth() / (float)m_SceneCameraPanel.GetHeight();
    const SceneCamera &camera = cc.Camera;
    glm::mat4 projection;
    if (camera.GetProjectionType() == SceneCamera::ProjectionType::Perspectice) {
      projection = glm::perspective(camera.GetPerspectiveVerticalFov(), aspect, camera.GetPerspectiveNearClip(),
                                    camera.GetPerspectiveFarClip());
    } else {
      const float h = camera.GetOrthographicSize() * 0.5f, w = h * aspect;
      projection = glm::ortho(-w, w, -h, h, camera.GetOrthographicNearClip(), camera.GetOrthographicFarClip());
    }
    // Its projection's corners, back in the world.
    const glm::mat4 view = glm::inverse(glm::translate(glm::mat4(1.0f), position) * glm::mat4_cast(rotation));
    const glm::mat4 toWorld = glm::inverse(projection * view);
    glm::vec3 corner[8];
    for (int c = 0; c < 8; ++c) {
      const glm::vec4 p = toWorld * glm::vec4(c & 1 ? 1.0f : -1.0f, c & 2 ? 1.0f : -1.0f, c & 4 ? 1.0f : -1.0f, 1.0f);
      corner[c] = glm::vec3(p) / p.w;
    }
    const glm::vec4 color(0.85f, 0.85f, 0.85f, 0.9f);
    static constexpr int kEdges[12][2] = {{0, 1}, {1, 3}, {3, 2}, {2, 0}, {4, 5}, {5, 7}, {7, 6}, {6, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    for (const auto &edge : kEdges)
      Renderer2D::DrawLine(corner[edge[0]], corner[edge[1]], color, -1);
    // The near clip plane: its rectangle, filled faintly so it shows even when it's small.
    {
      const glm::vec3 center = (corner[0] + corner[3]) * 0.5f;
      const glm::vec3 right = corner[1] - corner[0], up = corner[2] - corner[0];
      const glm::mat4 plane(glm::vec4(right, 0.0f), glm::vec4(up, 0.0f), glm::vec4(glm::normalize(glm::cross(right, up)), 0.0f),
                            glm::vec4(center, 1.0f));
      Renderer2D::DrawQuad(plane, glm::vec4(0.6f, 0.8f, 1.0f, 0.18f), -1);
      const glm::vec4 nearColor(0.6f, 0.8f, 1.0f, 1.0f);
      for (int i = 0; i < 4; ++i)
        Renderer2D::DrawLine(corner[kEdges[i][0]], corner[kEdges[i][1]], nearColor, -1);
    }
    // Which way is up: a small triangle over the near plane.
    const glm::vec3 top = (corner[2] + corner[3]) * 0.5f, height = (corner[2] - corner[0]) * 0.25f;
    Renderer2D::DrawLine(corner[2] + (corner[3] - corner[2]) * 0.3f, top + height, color, -1);
    Renderer2D::DrawLine(top + height, corner[3] + (corner[2] - corner[3]) * 0.3f, color, -1);
  }

  const glm::vec4 lightColor(1.0f, 0.86f, 0.3f, 1.0f), lightDim(1.0f, 0.86f, 0.3f, 0.45f);
  // ---- Directional lights: rays showing which way it shines ----
  for (auto handle : scene->GetAllComponentsWith<DirectionalLightComponent>()) {
    Entity e{handle, scene.get()};
    if (!chosen(e))
      continue;
    glm::vec3 position;
    glm::quat rotation;
    pose(e, position, rotation);
    const glm::vec3 dir = glm::normalize(rotation * glm::vec3(0.0f, 0.0f, -1.0f));
    glm::vec3 u, v;
    across(dir, u, v);
    const float radius = screenSize(position, 0.04f), length = radius * 4.0f;
    circle(position, u, v, radius, lightColor);
    Renderer2D::DrawLine(position, position + dir * length * 1.25f, lightColor, -1);
    for (int i = 0; i < 8; ++i) {
      const float a = glm::two_pi<float>() * i / 8.0f;
      const glm::vec3 from = position + (u * std::cos(a) + v * std::sin(a)) * radius;
      Renderer2D::DrawLine(from, from + dir * length, lightDim, -1);
    }
  }
  // ---- Spot lights: the cone it lights, out to its range ----
  for (auto handle : scene->GetAllComponentsWith<SpotLightComponent>()) {
    Entity e{handle, scene.get()};
    if (!chosen(e))
      continue;
    const auto &light = e.GetComponent<SpotLightComponent>();
    glm::vec3 position;
    glm::quat rotation;
    pose(e, position, rotation);
    const glm::vec3 dir = glm::normalize(rotation * glm::vec3(0.0f, 0.0f, -1.0f));
    glm::vec3 u, v;
    across(dir, u, v);
    auto cone = [&](float fullAngle, const glm::vec4 &color, bool edges) {
      const float half = glm::radians(glm::clamp(fullAngle, 0.5f, 178.0f) * 0.5f);
      // The cone's cap at the range: a circle on the sphere of that radius.
      const glm::vec3 center = position + dir * (light.Range * std::cos(half));
      const float radius = light.Range * std::sin(half);
      circle(center, u, v, radius, color);
      if (edges)
        for (int i = 0; i < 4; ++i) {
          const float a = glm::half_pi<float>() * i;
          Renderer2D::DrawLine(position, center + (u * std::cos(a) + v * std::sin(a)) * radius, color, -1);
        }
    };
    cone(light.OuterAngle, lightColor, true);
    if (light.InnerAngle > 0.5f && light.InnerAngle < light.OuterAngle - 0.5f)
      cone(light.InnerAngle, lightDim, false);
    Renderer2D::DrawLine(position, position + dir * light.Range, lightDim, -1);
  }
  // ---- Point lights: how far they reach ----
  for (auto handle : scene->GetAllComponentsWith<PointLightComponent>()) {
    Entity e{handle, scene.get()};
    if (!chosen(e))
      continue;
    const float range = e.GetComponent<PointLightComponent>().Range;
    const glm::vec3 position = glm::vec3(e.GetWorldTransform()[3]);
    circle(position, glm::vec3(1, 0, 0), glm::vec3(0, 1, 0), range, lightDim);
    circle(position, glm::vec3(1, 0, 0), glm::vec3(0, 0, 1), range, lightDim);
    circle(position, glm::vec3(0, 1, 0), glm::vec3(0, 0, 1), range, lightDim);
  }
}

// Colliders drawn: the selected objects' and every one above them (a body's colliders are often
// on its root, while a child is selected), every object's with Show All Colliders, and 2D ones
// with their own Show Collider Bounds ticked.
void EditorLayer::DrawColliderOverlays() {
  CE_PROFILE_FUNCTION();
  Ref<Scene> scene = m_CurrentScene ? m_CurrentScene : m_EditorScene;
  if (!scene)
    return;
  const bool all = Project::GetConfig().ShowAllColliders;
  std::unordered_set<UUID> shown;
  if (!all) {
    auto hierarchy = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel");
    for (UUID id : hierarchy->GetSelection())
      for (Entity e = scene->GetEntityByUUID(id); e && shown.insert(e.GetUUID()).second;)
        e = scene->GetEntityByUUID(e.GetComponent<RelationshipComponent>().Parent);
  }
  auto draw = [&](Entity e) {
    const bool show = all || shown.contains(e.GetUUID());
    if (show)
      DrawColliders3D(e);
    DrawColliders2D(e, show);
  };
  std::unordered_set<entt::entity> done;
  auto each = [&](auto view) {
    for (auto handle : view)
      if (done.insert(handle).second)
        draw(Entity{handle, scene.get()});
  };
  each(scene->GetAllComponentsWith<BoxCollider3DComponent>());
  each(scene->GetAllComponentsWith<SphereCollider3DComponent>());
  each(scene->GetAllComponentsWith<CapsuleCollider3DComponent>());
  each(scene->GetAllComponentsWith<MeshCollider3DComponent>());
  each(scene->GetAllComponentsWith<BoxCollider2DComponent>());
  each(scene->GetAllComponentsWith<CircleCollider2DComponent>());
}

// XR Grab Anchors drawn: all of the selected grabbable's (or the one above a selected object),
// coloured by strength: green Strong, yellow Moderate, red Weak. A handle is a line along its Z;
// its reach a ring at each end (one, at a point); a tick shows the fist's -Z and the back of the
// hand (+Y), the way the object sits in the hand.
void EditorLayer::DrawGrabAnchorOverlays() {
  CE_PROFILE_FUNCTION();
  Ref<Scene> scene = m_CurrentScene ? m_CurrentScene : m_EditorScene;
  if (!scene)
    return;
  auto hierarchy = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel");
  std::unordered_set<UUID> roots;
  for (UUID id : hierarchy->GetSelection())
    for (Entity e = scene->GetEntityByUUID(id); e; e = scene->GetEntityByUUID(e.GetComponent<RelationshipComponent>().Parent))
      if (e.HasComponent<XRGrabbableComponent>() || e.HasComponent<XRGrabAnchorComponent>()) {
        // (an anchor's own grabbable, else the anchor itself)
        Entity root = e;
        for (Entity up = e; up; up = scene->GetEntityByUUID(up.GetComponent<RelationshipComponent>().Parent))
          if (up.HasComponent<XRGrabbableComponent>()) {
            root = up;
            break;
          }
        roots.insert(root.GetUUID());
        break;
      }
  const glm::vec4 colors[3] = {{0.3f, 0.95f, 0.4f, 1.0f}, {1.0f, 0.85f, 0.2f, 1.0f}, {1.0f, 0.3f, 0.25f, 1.0f}};
  std::function<void(Entity, bool)> draw = [&](Entity e, bool top) {
    if (!top && e.HasComponent<XRGrabbableComponent>())
      return; // (another grabbable's anchors are its own)
    if (e.HasComponent<XRGrabAnchorComponent>()) {
      const auto &a = e.GetComponent<XRGrabAnchorComponent>();
      glm::vec3 position, rotation, scale;
      Math::DecomposeTransform(e.GetWorldTransform(), position, rotation, scale);
      const glm::quat q(rotation);
      const glm::vec4 color = colors[std::clamp((int)a.Strength, 0, 2)];
      const glm::vec3 axis = q * glm::vec3(0, 0, 1), u = q * glm::vec3(1, 0, 0), v = q * glm::vec3(0, 1, 0);
      const glm::vec3 from = position - axis * (a.Length * 0.5f), to = position + axis * (a.Length * 0.5f);
      Renderer2D::DrawLine(from, to, color, -1);
      for (const glm::vec3 &end : {from, to}) {
        constexpr int kSegments = 24;
        for (int i = 0; i < kSegments; ++i) {
          const float a0 = glm::two_pi<float>() * i / kSegments, a1 = glm::two_pi<float>() * (i + 1) / kSegments;
          Renderer2D::DrawLine(end + (u * std::cos(a0) + v * std::sin(a0)) * a.Radius,
                               end + (u * std::cos(a1) + v * std::sin(a1)) * a.Radius, color, -1);
        }
        if (a.Length <= 0.0f)
          break;
      }
      const float tick = std::max(a.Radius, 0.04f);
      Renderer2D::DrawLine(position, position - axis * tick * 1.5f, color, -1);           // (through the fist)
      Renderer2D::DrawLine(position, position + v * tick, glm::vec4(glm::vec3(color), 0.5f), -1); // (the back of the hand)
    }
    for (UUID child : e.GetComponent<RelationshipComponent>().Children)
      if (Entity c = scene->GetEntityByUUID(child))
        draw(c, false);
  };
  for (UUID id : roots)
    if (Entity root = scene->GetEntityByUUID(id))
      draw(root, true);
}

// An object's 2D colliders: `always`, or where Show Collider Bounds is ticked on them.
void EditorLayer::DrawColliders2D(Entity e, bool always) {
  CE_PROFILE_FUNCTION();
  if (!e.HasComponent<TransformComponent>())
    return;
  const auto &tc = e.GetComponent<TransformComponent>();
  if (e.HasComponent<CircleCollider2DComponent>()) {
    const auto &cc2D = e.GetComponent<CircleCollider2DComponent>();
    if (always || cc2D.ShowColliderBounds) {
      glm::vec3 position = tc.WorldPosition + glm::vec3(cc2D.Offset, 0.0001f);
      glm::vec3 scale = tc.WorldScale * glm::vec3(cc2D.Radius * 2.f);
      CircleRendererComponent crc;
      crc.Color = glm::vec4(0.2f, 0.2f, 0.95f, 1.0f);
      crc.Thickness = 0.025f;
      crc.Fade = 0.0001f;
      glm::mat4 transform = glm::translate(glm::mat4(1.f), position) * glm::scale(glm::mat4(1.f), scale);
      Renderer2D::DrawCircle(transform, crc, -1);
    }
  }
  if (e.HasComponent<BoxCollider2DComponent>()) {
    const auto &bc2D = e.GetComponent<BoxCollider2DComponent>();
    if (always || bc2D.ShowColliderBounds) {
      glm::vec3 scale = tc.WorldScale * glm::vec3(bc2D.Size * 2.f, 1.f);
      // (translated and rotated with the object first, then by its own offset and angle)
      glm::mat4 transform = glm::translate(glm::mat4(1.f), tc.WorldPosition) *
                            glm::rotate(glm::mat4(1.0f), tc.WorldRotation.z, glm::vec3(0, 0, 1)) *
                            glm::translate(glm::mat4(1.0f), glm::vec3(bc2D.Offset, 0.001f)) *
                            glm::rotate(glm::mat4(1.0f), glm::radians(bc2D.Rotation), glm::vec3(0, 0, 1)) *
                            glm::scale(glm::mat4(1.f), scale);
      Renderer2D::DrawRect(transform, glm::vec4(0.2f, 0.2f, 0.95f, 1.0f));
    }
  }
}

void EditorLayer::DrawColliders3D(Entity e) {
  CE_PROFILE_FUNCTION();
  glm::vec3 position, rotation, scale;
  Math::DecomposeTransform(e.GetWorldTransform(), position, rotation, scale);
  scale = glm::abs(scale);
  const glm::mat4 body = glm::translate(glm::mat4(1.0f), position) * glm::mat4_cast(glm::quat(rotation));
  auto color = [](const Collider3DMaterial &c) {
    return c.IsTrigger ? glm::vec4(0.55f, 1.0f, 0.55f, 0.6f) : glm::vec4(0.25f, 0.95f, 0.35f, 1.0f);
  };
  // A circle in a plane (two axes), `segments` lines.
  auto circle = [&](const glm::mat4 &m, const glm::vec3 &center, const glm::vec3 &u, const glm::vec3 &v, float r, const glm::vec4 &col,
                    float from = 0.0f, float to = glm::two_pi<float>()) {
    constexpr int kSegments = 40;
    for (int i = 0; i < kSegments; ++i) {
      const float a0 = from + (to - from) * i / kSegments, a1 = from + (to - from) * (i + 1) / kSegments;
      Renderer2D::DrawLine(glm::vec3(m * glm::vec4(center + (u * std::cos(a0) + v * std::sin(a0)) * r, 1.0f)),
                           glm::vec3(m * glm::vec4(center + (u * std::cos(a1) + v * std::sin(a1)) * r, 1.0f)), col, -1);
    }
  };
  const glm::vec3 X(1, 0, 0), Y(0, 1, 0), Z(0, 0, 1);
  if (e.HasComponent<BoxCollider3DComponent>()) {
    const auto &c = e.GetComponent<BoxCollider3DComponent>();
    const glm::vec3 half = c.Size * scale;
    const glm::mat4 m = body * glm::translate(glm::mat4(1.0f), c.Offset * scale) * glm::mat4_cast(glm::quat(glm::radians(c.Rotation)));
    DrawWireBounds(-half, half, color(c), m);
  }
  if (e.HasComponent<SphereCollider3DComponent>()) {
    const auto &c = e.GetComponent<SphereCollider3DComponent>();
    const float r = c.Radius * std::max({scale.x, scale.y, scale.z});
    const glm::vec3 o = c.Offset * scale;
    circle(body, o, X, Y, r, color(c));
    circle(body, o, Y, Z, r, color(c));
    circle(body, o, Z, X, r, color(c));
  }
  if (e.HasComponent<CapsuleCollider3DComponent>()) {
    const auto &c = e.GetComponent<CapsuleCollider3DComponent>();
    const float r = c.Radius * std::max(scale.x, scale.z), h = c.HalfHeight * scale.y;
    const glm::vec3 o = c.Offset * scale, top = o + Y * h, bottom = o - Y * h;
    circle(body, top, Z, X, r, color(c));
    circle(body, bottom, Z, X, r, color(c));
    circle(body, top, X, Y, r, color(c), 0.0f, glm::pi<float>());
    circle(body, top, Z, Y, r, color(c), 0.0f, glm::pi<float>());
    circle(body, bottom, X, Y, r, color(c), glm::pi<float>(), glm::two_pi<float>());
    circle(body, bottom, Z, Y, r, color(c), glm::pi<float>(), glm::two_pi<float>());
    for (const glm::vec3 side : {X, -X, Z, -Z})
      Renderer2D::DrawLine(glm::vec3(body * glm::vec4(top + side * r, 1.0f)), glm::vec3(body * glm::vec4(bottom + side * r, 1.0f)), color(c), -1);
  }
  if (e.HasComponent<MeshCollider3DComponent>()) {
    // The mesh's bounds (its hull would be busier than it helps).
    const auto &c = e.GetComponent<MeshCollider3DComponent>();
    AssetHandle handle = c.Mesh;
    if (!handle && e.HasComponent<MeshRendererComponent>())
      handle = e.GetComponent<MeshRendererComponent>().Mesh;
    if (Ref<Mesh> mesh = MeshLibrary::Get(handle))
      DrawWireBounds(mesh->GetBoundsMin() * scale + c.Offset * scale, mesh->GetBoundsMax() * scale + c.Offset * scale, color(c), body);
  }
}

void EditorLayer::DrawOrientedBounds(Entity e, const glm::vec4 &color) {
  CE_PROFILE_FUNCTION();
  const glm::mat4 world = e.GetWorldTransform();
  glm::vec3 lo, hi;
  if (std::abs(glm::determinant(glm::mat3(world))) > 1e-12f &&
      m_CurrentScene->ComputeEntityBounds(e, true, lo, hi, glm::inverse(world))) {
    DrawWireBounds(lo, hi, color, world);
  } else if (ComputeWorldBounds(e, true, lo, hi)) { // (a zero scale has no space of its own)
    DrawWireBounds(lo, hi, color);
  }
}

void EditorLayer::DrawWireBounds(const glm::vec3 &min, const glm::vec3 &max, const glm::vec4 &color,
                                 const glm::mat4 &transform) {
  CE_PROFILE_FUNCTION();
  // A point-sized box (an empty object) still shows as a small square.
  glm::vec3 lo = min, hi = max;
  const float tiny = 0.05f;
  for (int i = 0; i < 2; ++i)
    if (hi[i] - lo[i] < tiny) {
      lo[i] -= tiny * 0.5f;
      hi[i] += tiny * 0.5f;
    }
  glm::vec3 p[8];
  for (int i = 0; i < 8; ++i)
    p[i] = glm::vec3(transform * glm::vec4(i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z, 1.0f));
  static const int edges[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
  const bool flat = hi.z - lo.z < 1e-4f; // 2D: just the outline
  for (const auto &e : edges) {
    if (flat && (e[0] >= 4 || e[1] >= 4))
      continue;
    Renderer2D::DrawLine(p[e[0]], p[e[1]], color, -1);
  }
}

void EditorLayer::FrameSelection() {
  CE_PROFILE_FUNCTION();
  auto hierarchy = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel");
  glm::vec3 min(0.0f), max(0.0f);
  bool any = false;
  for (UUID id : hierarchy->GetSelection()) {
    glm::vec3 a, b;
    if (!ComputeWorldBounds(m_CurrentScene->GetEntityByUUID(id), true, a, b))
      continue;
    min = any ? glm::min(min, a) : a;
    max = any ? glm::max(max, b) : b;
    any = true;
  }
  if (!any)
    return;
  const bool flat = m_ViewMode == ViewMode::Mode2D;
  m_EditorCamera.Frame((min + max) * 0.5f, std::max(glm::length(max - min) * 0.5f, 0.5f), flat);
  m_OrbitFocus = !flat;
}

glm::vec3 EditorLayer::GridPoint(const glm::vec3 &p) const {
  CE_PROFILE_FUNCTION();
  return m_ViewMode == ViewMode::Mode2D ? glm::vec3(p.x, p.y, 0.0f) : glm::vec3(p.x, 0.0f, p.z);
}

bool EditorLayer::MouseOnGrid(glm::vec3 &out) {
  CE_PROFILE_FUNCTION();
  glm::vec3 origin, dir;
  if (!MouseRay({ImGui::GetMousePos().x, ImGui::GetMousePos().y}, origin, dir))
    return false;
  const glm::vec3 normal = m_ViewMode == ViewMode::Mode2D ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
  const float denom = glm::dot(normal, dir);
  if (std::abs(denom) < 1e-6f)
    return false;
  const float t = -glm::dot(normal, origin) / denom;
  if (t < 0.0f)
    return false; // the plane is behind the camera
  out = origin + dir * t;
  return true;
}

void EditorLayer::RecenterCamera() {
  CE_PROFILE_FUNCTION();
  m_OrbitFocus = false;
  // Back to the world origin, keeping the zoom, facing the grid the way the mode does.
  EditorCameraState state = m_EditorCamera.GetState();
  state.FocalPoint = glm::vec3(0.0f);
  m_EditorCamera.SetState(state);
  SetViewMode(m_ViewMode);
}

// ---- Viewport tools -------------------------------------------------------------------------

void EditorLayer::UpdateToolForSelection() {
  CE_PROFILE_FUNCTION();
  auto hierarchy = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel");
  Entity selected = hierarchy ? hierarchy->GetSelectedEntity() : Entity{};
  const UUID id = selected ? selected.GetUUID() : UUID(0);
  if (id == m_ToolSelection)
    return;
  m_ToolSelection = id;
  if (!selected)
    return;
  const bool ui = selected.HasComponent<RectTransformComponent>();
  if (ui && m_Tool != ViewportTool::Rect) {
    const ViewportTool before = m_Tool;
    SetViewportTool(ViewportTool::Rect);
    m_ToolBeforeAutoRect = before;
    m_ToolAutoRect = true;
  } else if (!ui && m_ToolAutoRect) {
    SetViewportTool(m_ToolBeforeAutoRect);
  }
}

void EditorLayer::SetViewportTool(ViewportTool tool) {
  CE_PROFILE_FUNCTION();
  m_ToolAutoRect = false; // any explicit choice (or the automatic one, which re-sets it) wins
  m_Tool = tool;
  switch (tool) {
    case ViewportTool::Hand:   m_GizmoType = -1; break;
    case ViewportTool::Move:   m_GizmoType = ImGuizmo::OPERATION::TRANSLATE; break;
    case ViewportTool::Rotate: m_GizmoType = ImGuizmo::OPERATION::ROTATE; break;
    case ViewportTool::Scale:  m_GizmoType = ImGuizmo::OPERATION::SCALE; break;
    case ViewportTool::Rect:   m_GizmoType = ImGuizmo::OPERATION::BOUNDS; break;
  }
}

namespace {

// Small vector icons for the tool sidebar, drawn in a square of side `s` at `p`.
void DrawToolIcon(ImDrawList *dl, int icon, ImVec2 p, float s, ImU32 col) {
  CE_PROFILE_FUNCTION();
  const ImVec2 c(p.x + s * 0.5f, p.y + s * 0.5f);
  const float r = s * 0.32f, t = 1.6f;
  switch (icon) {
    case 0: { // hand: a palm with four fingers
      dl->AddRectFilled(ImVec2(c.x - r * 0.7f, c.y - r * 0.1f), ImVec2(c.x + r * 0.7f, c.y + r * 0.9f), col, 3.0f);
      for (int i = 0; i < 4; ++i) {
        const float x = c.x - r * 0.6f + i * r * 0.4f;
        dl->AddRectFilled(ImVec2(x - 1.6f, c.y - r * 0.95f + (i == 0 || i == 3 ? r * 0.25f : 0.0f)), ImVec2(x + 1.6f, c.y), col, 1.6f);
      }
      break;
    }
    case 1: // move: four-way arrows
      dl->AddLine(ImVec2(c.x - r, c.y), ImVec2(c.x + r, c.y), col, t);
      dl->AddLine(ImVec2(c.x, c.y - r), ImVec2(c.x, c.y + r), col, t);
      dl->AddTriangleFilled(ImVec2(c.x + r + 2, c.y), ImVec2(c.x + r - 3, c.y - 3), ImVec2(c.x + r - 3, c.y + 3), col);
      dl->AddTriangleFilled(ImVec2(c.x - r - 2, c.y), ImVec2(c.x - r + 3, c.y - 3), ImVec2(c.x - r + 3, c.y + 3), col);
      dl->AddTriangleFilled(ImVec2(c.x, c.y - r - 2), ImVec2(c.x - 3, c.y - r + 3), ImVec2(c.x + 3, c.y - r + 3), col);
      dl->AddTriangleFilled(ImVec2(c.x, c.y + r + 2), ImVec2(c.x - 3, c.y + r - 3), ImVec2(c.x + 3, c.y + r - 3), col);
      break;
    case 2: // rotate: an open circle with an arrow head
      dl->PathArcTo(c, r, 0.6f, 5.6f, 20);
      dl->PathStroke(col, 0, t);
      dl->AddTriangleFilled(ImVec2(c.x + r * 0.82f + 3, c.y - r * 0.55f), ImVec2(c.x + r * 0.82f - 3, c.y - r * 0.55f),
                            ImVec2(c.x + r * 0.82f, c.y - r * 0.55f - 5), col);
      break;
    case 3: // scale: a small box growing from a corner
      dl->AddRect(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), col, 1.0f, 0, t);
      dl->AddRectFilled(ImVec2(c.x - r, c.y + r * 0.1f), ImVec2(c.x - r * 0.1f, c.y + r), col);
      break;
    case 4: // rect: a box with corner handles
      dl->AddRect(ImVec2(c.x - r, c.y - r * 0.75f), ImVec2(c.x + r, c.y + r * 0.75f), col, 0.0f, 0, t);
      for (float dx : {-r, r})
        for (float dy : {-r * 0.75f, r * 0.75f})
          dl->AddRectFilled(ImVec2(c.x + dx - 2.5f, c.y + dy - 2.5f), ImVec2(c.x + dx + 2.5f, c.y + dy + 2.5f), col);
      break;
    case 5: // frame selection: corner brackets
      for (float sx : {-1.0f, 1.0f})
        for (float sy : {-1.0f, 1.0f}) {
          const ImVec2 k(c.x + sx * r, c.y + sy * r);
          dl->AddLine(k, ImVec2(k.x - sx * r * 0.6f, k.y), col, t);
          dl->AddLine(k, ImVec2(k.x, k.y - sy * r * 0.6f), col, t);
        }
      dl->AddCircleFilled(c, 2.5f, col);
      break;
    case 6: // recenter: crosshair on a ring
      dl->AddCircle(c, r * 0.8f, col, 16, t);
      dl->AddLine(ImVec2(c.x - r, c.y), ImVec2(c.x + r, c.y), col, t);
      dl->AddLine(ImVec2(c.x, c.y - r), ImVec2(c.x, c.y + r), col, t);
      break;
    case 7: // snapping: a grid
      for (int i = -1; i <= 1; ++i) {
        dl->AddLine(ImVec2(c.x + i * r * 0.7f, c.y - r), ImVec2(c.x + i * r * 0.7f, c.y + r), col, 1.0f);
        dl->AddLine(ImVec2(c.x - r, c.y + i * r * 0.7f), ImVec2(c.x + r, c.y + i * r * 0.7f), col, 1.0f);
      }
      break;
    default: break;
  }
}

} // namespace

// Left side of the viewport: Unity's tool strip. Tools, gizmo space, snapping, frame, recenter.
void EditorLayer::UI_ViewportToolbar() {
  CE_PROFILE_FUNCTION();
  const glm::vec2 *b = m_SceneViewportPanel.GetPanelBounds();
  const float button = 28.0f, pad = 8.0f, gap = 2.0f, grip = 10.0f;
  ImDrawList *dl = ImGui::GetWindowDrawList();

  auto hierarchy = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel");
  Entity selectedEntity = hierarchy ? hierarchy->GetSelectedEntity() : Entity{};
  const bool uiSelected = selectedEntity && selectedEntity.HasComponent<RectTransformComponent>();

  struct Item { int Icon; const char *Tip; bool Active; std::function<void()> Click; bool SeparatorBefore = false; bool Enabled = true; };
  const bool world = m_GizmoWorldSpace;
  const bool flat = m_ViewMode == ViewMode::Mode2D;
  std::vector<Item> items = {
      {-2, flat ? "2D view: grid on X/Y (click for 3D)" : "3D view: grid on X/Z (click for 2D)", false,
       [this, flat] { SetViewMode(flat ? ViewMode::Mode3D : ViewMode::Mode2D); }},
      {0, "Hand tool: drag to pan  [Q]\nMiddle-drag pans with any tool", m_Tool == ViewportTool::Hand, [this] { SetViewportTool(ViewportTool::Hand); }, true},
      {1, "Move  [W]", m_Tool == ViewportTool::Move, [this] { SetViewportTool(ViewportTool::Move); }},
      {2, uiSelected ? "Rotate  [E]\n(not for UI: use Rect)" : "Rotate  [E]", m_Tool == ViewportTool::Rotate,
       [this] { SetViewportTool(ViewportTool::Rotate); }, false, !uiSelected},
      {3, uiSelected ? "Scale  [R]\n(not for UI: use Rect)" : "Scale  [R]", m_Tool == ViewportTool::Scale,
       [this] { SetViewportTool(ViewportTool::Scale); }, false, !uiSelected},
      {4, "Rect  [T]", m_Tool == ViewportTool::Rect, [this] { SetViewportTool(ViewportTool::Rect); }},
      {-1, world ? "Gizmo space: World (click for Local)" : "Gizmo space: Local (click for World)", false,
       [this] { m_GizmoWorldSpace = !m_GizmoWorldSpace; }, true},
      {7, "Snapping (Ctrl inverts while dragging)\nRight-click for step sizes", m_SnapEnabled, [this] { m_SnapEnabled = !m_SnapEnabled; }},
      {-3, Project::GetConfig().ShowAllGizmos ? "Gizmos: all objects (click for selected only)"
                                              : "Gizmos: selected objects only (click for all)",
       Project::GetConfig().ShowAllGizmos, [] { Project::GetConfig().ShowAllGizmos = !Project::GetConfig().ShowAllGizmos; }},
      {5, "Frame selection  [F]", false, [this] { FrameSelection(); }, true},
      {6, "Recenter on the origin  [Z]", false, [this] { RecenterCamera(); }},
  };

  // How tall the strip is (grip included), to place and clamp it and draw its backdrop.
  float height = grip;
  for (const Item &it : items)
    height += button + gap + (it.SeparatorBefore ? 7.0f : 0.0f);

  // Where it sits: dragged anywhere inside the viewport, kept inside if the panel shrinks.
  const glm::vec2 lo(b[0].x + pad, b[0].y + pad);
  const glm::vec2 hi(b[1].x - pad - button, b[1].y - pad - height);
  glm::vec2 at = glm::clamp(lo + m_ToolbarOffset, lo, glm::max(hi, lo));
  m_ToolbarOffset = at - lo;
  const ImVec2 start(at.x, at.y + grip);
  const ImVec2 stripMin(at.x - 3.0f, at.y - 3.0f);
  const ImVec2 stripMax(at.x + button + 3.0f, at.y + height + 1.0f);
  dl->AddRectFilled(stripMin, stripMax, ImGui::GetColorU32(ImVec4(EditorTheme::BgDeep.x, EditorTheme::BgDeep.y, EditorTheme::BgDeep.z, 0.88f)), 6.0f);
  dl->AddRect(stripMin, stripMax, ImGui::GetColorU32(EditorTheme::BorderLight), 6.0f);

  const ImVec2 backup = ImGui::GetCursorScreenPos();

  // Grip: drag to move the strip.
  ImGui::SetCursorScreenPos(ImVec2(at.x, at.y - 2.0f));
  ImGui::InvisibleButton("##ToolbarGrip", ImVec2(button, grip));
  if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f)) {
    const ImVec2 d = ImGui::GetIO().MouseDelta;
    m_ToolbarOffset += glm::vec2(d.x, d.y);
  }
  if (ImGui::IsItemHovered() || ImGui::IsItemActive())
    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
  for (int k = -1; k <= 1; ++k)
    dl->AddCircleFilled(ImVec2(at.x + button * 0.5f + k * 5.0f, at.y + grip * 0.35f), 1.4f,
                        ImGui::GetColorU32(EditorTheme::TextDisabled));

  float y = start.y;
  for (size_t i = 0; i < items.size(); ++i) {
    const Item &it = items[i];
    if (it.SeparatorBefore) {
      dl->AddLine(ImVec2(start.x + 4, y + 2), ImVec2(start.x + button - 4, y + 2), ImGui::GetColorU32(EditorTheme::BorderLight));
      y += 7.0f;
    }
    ImGui::SetCursorScreenPos(ImVec2(start.x, y));
    ImGui::PushID((int)i);
    ImGui::BeginDisabled(!it.Enabled);
    const bool clicked = ImGui::InvisibleButton("##Tool", ImVec2(button, button));
    ImGui::EndDisabled();
    const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
    if (it.Active || hovered)
      dl->AddRectFilled(ImVec2(start.x, y), ImVec2(start.x + button, y + button),
                        ImGui::GetColorU32(it.Active ? EditorTheme::Selection : EditorTheme::IconHovered), 4.0f);
    const ImU32 col = ImGui::GetColorU32(!it.Enabled ? EditorTheme::TextDisabled
                                         : it.Active || hovered ? EditorTheme::Text : EditorTheme::TextLabel);
    if (it.Icon >= 0) {
      DrawToolIcon(dl, it.Icon, ImVec2(start.x, y), button, col);
    } else { // the text toggles show their state: 2D/3D, Local/World
      const char *letter = it.Icon == -2 ? (flat ? "2D" : "3D") : it.Icon == -3 ? "G" : (world ? "W" : "L");
      const ImVec2 ts = ImGui::CalcTextSize(letter);
      dl->AddText(ImVec2(start.x + (button - ts.x) * 0.5f, y + (button - ts.y) * 0.5f), col, letter);
    }
    if (hovered)
      ImGui::SetTooltip("%s", it.Tip);
    if (clicked)
      it.Click();
    // Snap step sizes: opened and drawn inside this item's ID scope so the two match.
    if (it.Icon == 7) {
      if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
        ImGui::OpenPopup("##SnapSettings");
      if (ImGui::BeginPopup("##SnapSettings")) {
        ImGui::TextDisabled("Snap steps");
        ImGui::SetNextItemWidth(120.0f);
        ImGui::DragFloat("Move", &m_SnapMove, 0.05f, 0.01f, 100.0f, "%g");
        ImGui::SetNextItemWidth(120.0f);
        ImGui::DragFloat("Rotate", &m_SnapRotate, 1.0f, 1.0f, 180.0f, "%g deg");
        ImGui::SetNextItemWidth(120.0f);
        ImGui::DragFloat("Scale", &m_SnapScale, 0.01f, 0.01f, 10.0f, "%g");
        ImGui::EndPopup();
      }
    }
    ImGui::PopID();
    y += button + gap;
  }
  ImGui::SetCursorScreenPos(backup);
  ImGui::Dummy({}); // a cursor move must be followed by an item, or ImGui asserts at End()
  ImGui::Dummy({});

  if (ImGui::IsMouseHoveringRect(stripMin, stripMax))
    m_OverlayHovered = true;
}

// Top-right of the viewport: the world axes as the camera sees them.
void EditorLayer::UI_ViewportOverlay() {
  CE_PROFILE_FUNCTION();
  // A script handle under the cursor (or held) keeps clicks from picking through it.
  m_OverlayHovered = EditorScripting::IsHandleActive();
  if (!m_SceneViewportPanel.IsActive())
    return;
  const glm::vec2 *b = m_SceneViewportPanel.GetPanelBounds();
  const float pad = 8.0f, compassR = 24.0f, boxSize = compassR * 2.0f + 22.0f;
  if (b[1].x - b[0].x < boxSize * 3.0f || b[1].y - b[0].y < boxSize * 2.0f)
    return; // viewport too small

  UI_ViewportToolbar();

  ImDrawList *dl = ImGui::GetWindowDrawList();
  const ImVec2 min(b[1].x - boxSize - pad, b[0].y + pad);
  const ImVec2 max(min.x + boxSize, min.y + boxSize);
  dl->AddRectFilled(min, max, ImGui::GetColorU32(ImVec4(EditorTheme::BgDeep.x, EditorTheme::BgDeep.y, EditorTheme::BgDeep.z, 0.75f)), 8.0f);

  // Interactive: drag to orbit the camera, click an axis tip to look along it.
  const ImVec2 c((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f);
  const ImVec2 backup = ImGui::GetCursorScreenPos();
  ImGui::SetCursorScreenPos(min);
  // Read everything about the button here: the Dummy below becomes the "last item".
  const bool clicked = ImGui::InvisibleButton("##ViewGizmo", ImVec2(max.x - min.x, max.y - min.y));
  const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
  ImGui::SetCursorScreenPos(backup);
  ImGui::Dummy({}); // a cursor move must be followed by an item, or ImGui asserts at End()
  if (hovered || active)
    m_OverlayHovered = true;

  // Six tips: the positive axes labelled, the negative ones as smaller rings. Each is a view
  // direction to look from.
  const glm::mat3 viewRot = glm::mat3(m_EditorCamera.GetViewMatrix());
  struct Tip { glm::vec3 Dir; ImVec4 Color; const char *Label; bool Positive; float Depth; ImVec2 Pos; };
  Tip tips[6] = {{{1, 0, 0}, EditorTheme::AxisX, "X", true},  {{0, 1, 0}, EditorTheme::AxisY, "Y", true},
                 {{0, 0, 1}, EditorTheme::AxisZ, "Z", true},  {{-1, 0, 0}, EditorTheme::AxisX, "", false},
                 {{0, -1, 0}, EditorTheme::AxisY, "", false}, {{0, 0, -1}, EditorTheme::AxisZ, "", false}};
  for (Tip &t : tips) {
    const glm::vec3 v = viewRot * t.Dir;
    t.Pos = ImVec2(c.x + v.x * compassR, c.y - v.y * compassR);
    t.Depth = v.z; // toward the camera is +z
  }

  // The tip under the cursor (nearest-to-camera wins where they overlap).
  const ImVec2 mouse = ImGui::GetMousePos();
  int hoveredTip = -1;
  for (int i = 0; i < 6; ++i) {
    const float dx = mouse.x - tips[i].Pos.x, dy = mouse.y - tips[i].Pos.y;
    if (hovered && dx * dx + dy * dy <= 9.0f * 9.0f && (hoveredTip < 0 || tips[i].Depth > tips[hoveredTip].Depth))
      hoveredTip = i;
  }

  // Any interaction needs rotation, which 2D mode locks: it switches to 3D.
  auto ensure3D = [this] {
    if (m_ViewMode == ViewMode::Mode2D)
      SetViewMode(ViewMode::Mode3D, /*snapCamera*/ false);
  };
  if (active && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f)) {
    ensure3D();
    const ImVec2 d = ImGui::GetIO().MouseDelta;
    if (d.x != 0.0f || d.y != 0.0f)
      m_EditorCamera.Orbit(glm::vec2(d.x, d.y) * 1.5f); // a small widget, so a little faster
  } else if (clicked && !ImGui::IsMouseDragPastThreshold(ImGuiMouseButton_Left, 2.0f) && hoveredTip >= 0) {
    // A click (not the end of an orbit drag) on an axis: look from that side.
    const glm::vec3 from = tips[hoveredTip].Dir;
    if (from.z > 0.5f) {
      SetViewMode(ViewMode::Mode2D); // looking from +Z is the 2D face-on view
    } else {
      ensure3D();
      // Look from that side toward the focal point: camera at focal + dir * distance.
      EditorCameraState state = m_EditorCamera.GetState();
      constexpr float kHalfPi = 1.5707963f;
      if (std::abs(from.y) > 0.5f) {
        state.Pitch = from.y > 0.0f ? kHalfPi : -kHalfPi; // top / bottom
        state.Yaw = 0.0f;
      } else {
        state.Pitch = 0.0f;
        state.Yaw = from.x > 0.5f ? -kHalfPi : from.x < -0.5f ? kHalfPi : 3.1415927f; // +X, -X, -Z
      }
      m_EditorCamera.SetState(state);
    }
    m_OrbitFocus = m_ViewMode == ViewMode::Mode3D;
  }

  // Draw far tips first, so near ones sit on top.
  int order[6] = {0, 1, 2, 3, 4, 5};
  std::sort(std::begin(order), std::end(order), [&](int a, int b) { return tips[a].Depth < tips[b].Depth; });
  if (hovered || active)
    dl->AddCircleFilled(c, compassR + 10.0f, IM_COL32(255, 255, 255, 14), 32);
  for (int i : order) {
    const Tip &t = tips[i];
    ImVec4 color = t.Color;
    if (i == hoveredTip) {
      color.x = std::min(color.x * 1.3f, 1.0f);
      color.y = std::min(color.y * 1.3f, 1.0f);
      color.z = std::min(color.z * 1.3f, 1.0f);
    }
    const ImU32 col = ImGui::GetColorU32(color);
    if (t.Positive) {
      dl->AddLine(c, t.Pos, col, 2.0f);
      dl->AddCircleFilled(t.Pos, i == hoveredTip ? 8.5f : 7.0f, col, 12);
      const ImVec2 ts = ImGui::CalcTextSize(t.Label);
      dl->AddText(ImVec2(t.Pos.x - ts.x * 0.5f, t.Pos.y - ts.y * 0.5f), IM_COL32(255, 255, 255, 235), t.Label);
    } else {
      dl->AddCircleFilled(t.Pos, i == hoveredTip ? 6.0f : 4.5f, ImGui::GetColorU32(ImVec4(color.x, color.y, color.z, 0.45f)), 12);
      dl->AddCircle(t.Pos, i == hoveredTip ? 6.0f : 4.5f, col, 12, 1.5f);
    }
  }

  if (hovered && !active) {
    static const char *kNames[6] = {"Right (+X)", "Top (+Y)", "Front (+Z, 2D view)", "Left (-X)", "Bottom (-Y)", "Back (-Z)"};
    if (hoveredTip >= 0)
      ImGui::SetTooltip("Look from the %s", kNames[hoveredTip]);
    else
      ImGui::SetTooltip("Drag to orbit the view\nClick an axis to look along it");
  }
}


void EditorLayer::OpenPreviousScene() {
  CE_PROFILE_FUNCTION();
  auto &scenes = Project::GetOpenScenes();
  if (scenes.empty()) {
    NewEmptyScene(Project::GetAssetDirectory());
    return;
  }

  auto &handle = scenes.at(scenes.size() - 1);
  OpenScene(handle);
}

void EditorLayer::SaveProject() {
  CE_PROFILE_FUNCTION();
  StoreSceneCamera();
  Project::Save(m_CurrentProjectPath);
}

void EditorLayer::OpenProject() {
  CE_PROFILE_FUNCTION();
  std::filesystem::path filePath =
      FileDialog::OpenFile({{"CatEngine Project", "catproj"}});
  if (!filePath.empty())
    OpenProject(filePath); // cancelling the dialog does nothing (it used to start a broken empty project)
}

void EditorLayer::OpenProject(const std::filesystem::path &filePath) {
  CE_PROFILE_FUNCTION();
  if (filePath.extension().string() != ".catproj") {
    CE_CLI_WARN("Could not load {0} - Not a project file!",
                filePath.filename().string());
    return;
  }
  LoadingScreen::Scope loading("Opening " + filePath.stem().string());
  LoadingScreen::SetPlan(1); // the project file, until the rest is known
  // Nothing from the previous project carries over: copied entities belong to its scenes.
  m_Clipboard.clear();
  if (m_DragPreview.Entity)
    EndDragPreview(/*keep*/ false);
  LoadingScreen::Status("Reading " + filePath.filename().string());
  if (Project::Load(filePath)) {
    m_CurrentProjectPath = filePath;
    m_ProjectActive = true;
    {
      // The renderer is picked when the window opens: a project opened from inside the editor
      // asking for another one gets it on the next launch.
      const RenderAPI::API wanted = Project::GetConfig().Renderer;
      if (wanted != RenderAPI::Get() && RenderAPI::IsAvailable(wanted) && !RenderAPI::HasCommandLineOverride())
        CE_CLI_WARN("{} uses the {} renderer; this session is on {}. Settings > Graphics > Restart Now switches.",
                    Project::GetConfig().Name, RenderAPI::GetName(wanted), RenderAPI::GetName(RenderAPI::Get()));
    }

    // Everything opening involves, counted before any of it runs, so the bar is the whole job:
    // the start scene's entities and the fonts it needs baked, then the scripts to compile.
    {
      size_t steps = 1; // the project and its asset registry (done)
      std::vector<AssetHandle> fonts;
      const auto &openScenes = Project::GetConfig().OpenScenes;
      if (!openScenes.empty() && AssetManager::IsAssetHandleValid(openScenes.back()))
        steps += PlanSceneLoad(openScenes.back(), fonts);
      else
        steps += 1; // a new sample scene
      steps += ScriptEngine::GetMutable().PlanLoadWork();
      LoadingScreen::SetPlan(steps, 1);
    }
    Ref<AssetBrowserPanel> assetBrowser = m_PanelManager->GetPanel<AssetBrowserPanel>("AssetBrowserPanel");
    assetBrowser->SetCurrentDirectory(Project::GetConfig().LastLoadedAssetPath);
    auto &scenes = Project::GetConfig().OpenScenes;
    // We store scenes from most oldest to newest
    if (!scenes.empty()) {
      auto startScenePath = scenes.at(scenes.size() - 1);
      if (AssetManager::IsAssetHandleValid(startScenePath))
        OpenScene(startScenePath);
    } else {
      // A project's first scene goes in its Scenes folder (new projects have one).
      std::filesystem::path sceneDir = Project::GetAssetDirectory() / "Scenes";
      std::error_code ec;
      if (!std::filesystem::is_directory(sceneDir, ec))
        sceneDir = Project::GetAssetDirectory();
      if (m_NewProjectTemplate == ProjectTemplate::TwoD)
        NewSampleScene(sceneDir);
      else
        NewSampleScene3D(sceneDir);
    }
    // Its build platform updated since: everything is compiled again for it (a restart).
    if (CheckBuildPlatformVersion())
      return;
    LoadingScreen::Status("Starting the script engine");
    ScriptEngine::GetMutable().Init();
  }
}

// Creates a project on disk and opens it: <folder>/<Name>/<Name>.catproj with an Assets folder
// (Scenes, Scripts, Prefabs, Textures). Opening it adds the sample scene. (This used to swap in a
// blank in-memory Project with no directory or asset manager, which crashed on the next frame.)
void EditorLayer::UI_WelcomeScreen() {
  CE_PROFILE_FUNCTION();
  const ImGuiViewport *viewport = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(viewport->WorkPos);
  ImGui::SetNextWindowSize(viewport->WorkSize);
  ImGui::SetNextWindowViewport(viewport->ID);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGui::Begin("##Welcome", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDocking |
                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
  ImGui::PopStyleVar(2);

  // A centred card.
  const float width = 360.0f, buttonHeight = ImGui::GetFrameHeight() * 1.4f;
  const float height = ImGui::GetTextLineHeightWithSpacing() * 4.0f + buttonHeight * 3.0f +
                       ImGui::GetStyle().ItemSpacing.y * 6.0f;
  const ImVec2 avail = ImGui::GetContentRegionAvail();
  ImGui::SetCursorPos(ImVec2(std::max((avail.x - width) * 0.5f, 0.0f), std::max((avail.y - height) * 0.5f, 0.0f)));
  ImGui::BeginGroup();
  {
    ImGui::SetWindowFontScale(1.6f);
    ImGui::TextUnformatted("CatEngine");
    ImGui::SetWindowFontScale(1.0f);
    ImGui::TextDisabled("No project is open.");
    ImGui::Dummy(ImVec2(0.0f, ImGui::GetStyle().ItemSpacing.y));

    if (ImGui::Button("Open Project...", ImVec2(width, buttonHeight)))
      OpenProject(); // cancelling it returns here
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Ctrl+Shift+O");
    if (ImGui::Button("New Project...", ImVec2(width, buttonHeight)))
      NewProject();
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Ctrl+Shift+N");
    if (ImGui::Button("Quit", ImVec2(width, buttonHeight)))
      Application::Get().Close();
  }
  ImGui::EndGroup();
  ImGui::End();
}

void EditorLayer::NewProject() {
  CE_PROFILE_FUNCTION();
  std::filesystem::path chosen = FileDialog::SaveFile({{"CatEngine Project", "catproj"}});
  if (chosen.empty())
    return;
  std::string name = chosen.stem().string();
  if (name.empty())
    name = "NewProject";
  // Its own folder, unless the user already picked one named after the project.
  std::filesystem::path parent = chosen.parent_path();
  if (parent.filename() == name)
    parent = parent.parent_path();
  CreateProject(parent, name);
}

// <parent>/<name>/<name>.catproj with an Assets folder, then opened (an existing one is just
// opened). Also from the command line: CatEditor --new-project <parent> <name> (CatHub).
bool EditorLayer::ParseProjectTemplate(const std::string &name, ProjectTemplate &out) {
  std::string n = name;
  std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return (char)std::tolower(c); });
  if (n == "2d")
    out = ProjectTemplate::TwoD;
  else if (n == "3d")
    out = ProjectTemplate::ThreeD;
  else if (n == "vr")
    out = ProjectTemplate::VR;
  else
    return false;
  return true;
}

void EditorLayer::CreateProject(const std::filesystem::path &parent, const std::string &name, ProjectTemplate type) {
  CE_PROFILE_FUNCTION();
  const std::filesystem::path dir = parent / name;
  const std::filesystem::path projectFile = dir / (name + ".catproj");
  if (std::filesystem::exists(projectFile)) {
    CE_CLI_WARN("A project already exists at {}; opening it instead", projectFile.string());
    OpenProject(projectFile);
    return;
  }

  std::error_code ec;
  for (const char *sub : {"Scenes", "Scripts", "Prefabs", "Textures"})
    std::filesystem::create_directories(dir / "Assets" / sub, ec);
  if (ec) {
    CE_CLI_ERROR("Couldn't create the project folder {}: {}", dir.string(), ec.message());
    return;
  }

  {
    YAML::Emitter out;
    out << YAML::BeginMap << YAML::Key << "Project" << YAML::Value << YAML::BeginMap;
    out << YAML::Key << "Name" << YAML::Value << name;
    out << YAML::Key << "EngineVersion" << YAML::Value << CE_ENGINE_VERSION;
    out << YAML::Key << "AssetDirectory" << YAML::Value << "Assets";
    out << YAML::Key << "LastLoadedAssetPath" << YAML::Value << (dir / "Assets").string();
    out << YAML::Key << "OpenScenes" << YAML::Value << YAML::BeginSeq << YAML::EndSeq;
    out << YAML::Key << "SceneCameras" << YAML::Value << YAML::BeginSeq << YAML::EndSeq;
    if (type == ProjectTemplate::VR) // (a headset is rendered for through Vulkan)
      out << YAML::Key << "Renderer" << YAML::Value << RenderAPI::GetName(RenderAPI::API::Vulkan);
    out << YAML::EndMap << YAML::EndMap;
    std::ofstream fout(projectFile);
    fout << out.c_str();
    if (!fout) {
      CE_CLI_ERROR("Couldn't write {}", projectFile.string());
      return;
    }
  }

  // A fresh config, so nothing carries over from the project that was open.
  Project::GetConfig() = ProjectConfig{};
  m_NewProjectTemplate = type; // (its first scene: OpenProject makes it)
  OpenProject(projectFile);
  m_NewProjectTemplate = ProjectTemplate::TwoD;
  if (!m_ProjectActive)
    return;
  SaveProject(); // the sample scene is now its open scene
  if (type == ProjectTemplate::VR) {
    m_PendingXRRig = true;
  }
}

// A VR project's first scene: the XR Rig in place of the Main Camera (the rig's Head is the
// primary camera), then saved the frame after (the scene deletes entities at the end of one).
void EditorLayer::PlaceXRRigWhenReady() {
  if (m_SceneState != SceneState::Edit || !m_EditorScene)
    return;
  if (m_XRRigPlaced) {
    m_PendingXRRig = m_XRRigPlaced = false;
    SaveScene();
    CE_CLI_INFO("VR project ready: the XR Rig is in the scene");
    return;
  }
  // Where the camera stood (on the ground under it), facing its way.
  glm::vec3 place(0.0f);
  float yaw = 0.0f;
  if (Entity camera = m_EditorScene->FindEntityByName("Main Camera"); camera && camera.HasComponent<CameraComponent>()) {
    const auto &tc = camera.GetComponent<TransformComponent>();
    place = {tc.LocalPosition.x, 0.0f, tc.LocalPosition.z};
    const glm::vec3 forward = glm::quat(tc.LocalRotation) * glm::vec3(0.0f, 0.0f, -1.0f);
    yaw = std::atan2(-forward.x, -forward.z);
    m_EditorScene->DeleteEntity(camera);
  }
  Entity rig = XR::CreateRig(*m_EditorScene);
  rig.GetComponent<TransformComponent>().LocalPosition = place;
  rig.GetComponent<TransformComponent>().LocalRotation = {0.0f, yaw, 0.0f};
  m_XRRigPlaced = true;
}

void EditorLayer::OnScenePlay() {
  CE_PROFILE_FUNCTION();
  // Show the game: the main camera view to the front (opened if it was closed).
  if (!m_LoadedPrefab && m_SceneCameraPanel.FocusOnPlay()) {
    m_CameraViewOpenedForPlay = !m_SceneCameraPanel.IsActive();
    m_SceneCameraPanel.SetActive(true);
    m_FocusWindowPending = "Main Camera (preview)";
  }
  CE_PROFILE_FUNCTION();

  // Console "Clear on Play"
  if (auto console = m_PanelManager->GetPanel<ConsolePanel>("ConsolePanel"))
    console->OnPlayStarted();

  EndUIDrag();

  // The scene played: the open one, or the project's start scene (Settings > Scenes).
  AssetHandle played = m_CurrentSceneHandle;
  if (!m_LoadedPrefab && Project::GetConfig().Scenes.PlayFromStartScene)
    if (const AssetHandle start = SceneManager::GetStartScene())
      played = start;
  Ref<Scene> runtime = MakeRuntimeScene(played);
  if (!runtime)
    return;

  m_SceneState = SceneState::Play;
  StartRuntimeScene(runtime, played);
  // Scripts change scene through the SceneManager: made at the end of a frame (ProcessPending).
  SceneManager::SetLoader([this](AssetHandle scene) { ChangeRuntimeScene(scene); });
  // A script's Application::Quit stops Play (next frame: not in the middle of its own update).
  Application::Get().SetQuitHandler([this] {
    Application::Get().SubmitToMainThread([this] {
      if (m_SceneState == SceneState::Play || m_SceneState == SceneState::Pause)
        OnSceneStop();
    });
  });
}

// The game as a folder of its own (GameBuilder), into the folder picked (remembered for next
// time); `run`: then started from there, as a player would.
void EditorLayer::BuildGame(bool pickFolder, bool run) {
  CE_PROFILE_FUNCTION();
  if (m_SceneState != SceneState::Edit || m_CurrentProjectPath.empty())
    return;
  std::string &directory = Project::GetConfig().Player.BuildDirectory;
  if (pickFolder || directory.empty()) {
    const std::string start = directory.empty() ? Project::GetProjectDirectory().string() : directory;
    const std::string picked = FileDialog::PickFolder(start);
    if (picked.empty())
      return;
    directory = picked;
  }
  if (!m_LoadedPrefab)
    SaveScene();
  SaveProject();

  auto console = m_PanelManager->GetPanel<ConsolePanel>("ConsolePanel");
  auto panel = m_PanelManager->GetPanel<BuildPanel>("BuildPanel");
  auto log = [&](const std::string &line, bool error) {
    if (console)
      error ? console->WriteError(line) : console->WriteLog(line);
    if (panel)
      panel->AddLog(line);
  };
  // The target chosen in the Build panel.
  const PlayerSettings &player = Project::GetConfig().Player;
  const GameBuilder::Result result =
      GameBuilder::Build(player.BuildPlatform, player.BuildArchitecture, player.BuildDevice, directory);
  for (const std::string &step : result.Steps) // ("Error: ..." ones: the scripts' compile errors)
    log("Build: " + step, step.rfind("Error: ", 0) == 0);
  if (!result.Succeeded) {
    log("Build failed: " + result.Error, true);
    return;
  }
  log("Built " + result.Folder.string(), false);
  if (!run)
    return;
  if (result.Launcher.empty()) {
    log("Build: the game can't be started on this computer (it's for another one)", true);
    return;
  }
  const std::string launcher = result.Launcher.string();
  const pid_t child = fork(); // (twice: the game isn't left as the editor's zombie)
  if (child == 0) {
    if (fork() == 0) {
      setsid();
      execl(launcher.c_str(), launcher.c_str(), (char *)nullptr);
      _exit(127);
    }
    _exit(0);
  }
  if (child > 0)
    waitpid(child, nullptr, 0);
}

// The game in its own window, as a player would see it: the open scene and the project saved
// first (the player reads them from disk), then CatRuntime started on the project, on its own.
void EditorLayer::RunInPlayer() {
  CE_PROFILE_FUNCTION();
  if (m_SceneState != SceneState::Edit || m_CurrentProjectPath.empty())
    return;
  if (!m_LoadedPrefab)
    SaveScene();
  SaveProject();

  std::error_code ec;
  const std::filesystem::path exe = std::filesystem::read_symlink("/proc/self/exe", ec);
  std::filesystem::path player = exe.parent_path().parent_path() / "CatRuntime" / "CatRuntime"; // (build/CatRuntime)
  if (ec || !std::filesystem::exists(player, ec))
    player = exe.parent_path() / "CatRuntime"; // (installed side by side)
  if (!std::filesystem::exists(player, ec)) {
    CE_API_ERROR("Run in Player: CatRuntime isn't built (cmake --build build --target CatRuntime)");
    if (auto console = m_PanelManager->GetPanel<ConsolePanel>("ConsolePanel"))
      console->WriteError("Run in Player: CatRuntime isn't built (cmake --build build --target CatRuntime)");
    return;
  }
  const std::string program = player.string(), project = std::filesystem::absolute(m_CurrentProjectPath).string();
  // Twice forked: the game is the child's child, so it never lingers as the editor's zombie
  // (and the editor's own child handling, the script compiler's, is left alone).
  const pid_t child = fork();
  if (child == 0) {
    if (fork() == 0) {
      setsid();
      execl(program.c_str(), program.c_str(), project.c_str(), (char *)nullptr);
      _exit(127);
    }
    _exit(0);
  }
  if (child > 0)
    waitpid(child, nullptr, 0);
  CE_API_INFO("Run in Player: {}", project);
}

// A fresh copy of a scene to play: the open scene as it is now (unsaved edits too), any other
// from its saved asset.
Ref<Scene> EditorLayer::MakeRuntimeScene(AssetHandle scene) {
  CE_PROFILE_FUNCTION();
  Ref<Scene> runtime = CreateRef<Scene>();
  if (scene == m_CurrentSceneHandle || !scene) {
    m_EditorScene->CopyTo(runtime);
    return runtime;
  }
  Ref<Scene> saved = AssetManager::GetAsset<Scene>(scene);
  if (!saved) {
    CE_API_ERROR("Couldn't load scene {} to play", (uint64_t)scene);
    return nullptr;
  }
  saved->CopyTo(runtime);
  return runtime;
}

// The game now runs `runtime`: every view and the script engine look at it, and it starts
// (physics, then its scripts).
void EditorLayer::StartRuntimeScene(const Ref<Scene> &runtime, AssetHandle handle) {
  CE_PROFILE_FUNCTION();
  m_RuntimeScene = runtime;
  m_PanelManager->SetSceneContext(m_RuntimeScene);
  m_SceneViewportPanel.SetContext(m_RuntimeScene);
  m_SceneCameraPanel.SetContext(m_RuntimeScene);
  ScriptEngine::GetMutable().SetSceneContext(m_RuntimeScene);

  m_RuntimeScene->OnRuntimeStart();
  if (m_IsScenePaused)
    m_RuntimeScene->OnPauseStart();

  m_CurrentScene = m_RuntimeScene;
  SceneManager::SetActiveScene(handle);
}

// While playing: the scene a script asked for, in place of the running one. The one being left
// stops first (its scripts' OnDestroy, its physics world goes), then the new one starts fresh.
void EditorLayer::ChangeRuntimeScene(AssetHandle scene) {
  CE_PROFILE_FUNCTION();
  if (m_SceneState != SceneState::Play && m_SceneState != SceneState::Pause)
    return;
  Ref<Scene> next = MakeRuntimeScene(scene);
  if (!next)
    return;
  // What was selected belonged to the scene being left.
  if (auto hierarchy = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel"))
    hierarchy->SetSelection({}, 0);
  m_RuntimeScene->OnRuntimeStop();
  StartRuntimeScene(next, scene);
  CE_API_INFO("Scene: {}", SceneManager::GetSceneName(scene));
}

void EditorLayer::OnScenePause(bool isPaused) {
  CE_PROFILE_FUNCTION();
  if (m_SceneState == SceneState::Edit)
    return;

  if (isPaused)
    m_CurrentScene->OnPauseStart();
  else
    m_CurrentScene->OnPauseStop();
}

void EditorLayer::OnSceneStop() {
  CE_PROFILE_FUNCTION();
  // Back to the scene view; the camera view closes again if Play opened it.
  if (m_FocusWindowPending || m_SceneCameraPanel.FocusOnPlay()) {
    if (m_CameraViewOpenedForPlay)
      m_SceneCameraPanel.SetActive(false);
    m_CameraViewOpenedForPlay = false;
    m_FocusWindowPending = "Viewport";
  }
  CE_PROFILE_FUNCTION();
  Input::ResetCursor(); // (a script's lock ends with the game)
  m_CursorLockEscaped = false;

  SceneManager::SetLoader(nullptr);
  SceneManager::CancelPending();
  SceneManager::SetActiveScene(m_CurrentSceneHandle);
  Application::Get().SetQuitHandler(nullptr);
  Application::Get().SetTargetFrameRate(0); // (a game's limit ends with it)

  m_SceneState = SceneState::Edit;
  m_RuntimeScene->OnRuntimeStop();
  m_RuntimeScene = nullptr;
  Database::CloseAll(); // (what the game's scripts opened: they've stopped)

  m_PanelManager->SetSceneContext(m_EditorScene);

  m_SceneViewportPanel.SetContext(m_EditorScene);
  m_SceneCameraPanel.SetContext(m_EditorScene);
  ScriptEngine::GetMutable().SetSceneContext(m_EditorScene);

  m_CurrentScene = m_EditorScene;
}

void EditorLayer::OnSceneSimulateStart() {
  CE_PROFILE_FUNCTION();

  // Console "Clear on Play"
  if (auto console = m_PanelManager->GetPanel<ConsolePanel>("ConsolePanel"))
    console->OnPlayStarted();

  m_SceneState = SceneState::Simulate;

  m_SimulationScene = CreateRef<Scene>();

  m_EditorScene->CopyTo(m_SimulationScene);

  m_PanelManager->SetSceneContext(m_SimulationScene);

  m_SceneViewportPanel.SetContext(m_SimulationScene);
  m_SceneCameraPanel.SetContext(m_SimulationScene);
  ScriptEngine::GetMutable().SetSceneContext(m_SimulationScene);
  m_SimulationScene->OnSimulationStart();
  m_CurrentScene = m_SimulationScene;
}

void EditorLayer::OnSceneSimulateStop() {
  CE_PROFILE_FUNCTION();

  m_SceneState = SceneState::Edit;
  m_SimulationScene->OnSimulationStop();

  m_SimulationScene = nullptr;

  m_PanelManager->SetSceneContext(m_EditorScene);

  m_SceneViewportPanel.SetContext(m_EditorScene);
  m_SceneCameraPanel.SetContext(m_EditorScene);
  ScriptEngine::GetMutable().SetSceneContext(m_EditorScene);
  m_CurrentScene = m_EditorScene;
}

// Entity actions work on the selection's top-most entities (a selected child of a selected
// parent goes along with its parent rather than being handled twice).
void EditorLayer::DuplicateEntity() {
  CE_PROFILE_FUNCTION();
  if (m_SceneState != SceneState::Edit)
    return;
  auto hierarchy = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel");
  std::vector<UUID> copies;
  for (UUID id : hierarchy->GetSelectionRoots())
    if (Entity e = m_CurrentScene->GetEntityByUUID(id)) {
      // Beside the original, with the whole hierarchy under it, fresh IDs throughout.
      Entity copy = SceneSnapshot::CloneSubtree(m_CurrentScene, e, e.GetComponent<RelationshipComponent>().Parent, " (Copy)");
      if (copy)
        copies.push_back(copy.GetUUID());
    }
  if (copies.empty())
    return;
  hierarchy->SetSelection(copies, copies.back());
  m_PanelManager->GetPanel<InspectorPanel>("InspectorPanel")->UpdateEntitySelection();
  m_CurrentScene->MarkDirty();
  m_History.NotePossibleChange();
}

void EditorLayer::DeleteEntity() {
  CE_PROFILE_FUNCTION();
  if (m_SceneState != SceneState::Edit)
    return;
  auto hierarchy = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel");
  const std::vector<UUID> roots = hierarchy->GetSelectionRoots();
  for (UUID id : roots)
    if (Entity e = m_CurrentScene->GetEntityByUUID(id))
      m_CurrentScene->DeleteEntity(e); // children go with it
  if (roots.empty())
    return;
  hierarchy->SelectOnly({});
  m_PanelManager->GetPanel<InspectorPanel>("InspectorPanel")->UpdateEntitySelection();
  m_History.NotePossibleChange();
}

void EditorLayer::CopyEntity() {
  CE_PROFILE_FUNCTION();
  m_Clipboard = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel")->GetSelectionRoots();
}

void EditorLayer::PasteEntity() {
  CE_PROFILE_FUNCTION();
  if (m_SceneState != SceneState::Edit)
    return;
  std::vector<UUID> pasted;
  for (UUID id : m_Clipboard) {
    Entity source = m_CurrentScene->GetEntityByUUID(id);
    if (!source)
      continue; // deleted since it was copied
    const UUID parent = source.GetComponent<RelationshipComponent>().Parent;
    if (Entity copy = SceneSnapshot::CloneSubtree(m_CurrentScene, source,
                                                  m_CurrentScene->GetEntityByUUID(parent) ? parent : UUID(0), ""))
      pasted.push_back(copy.GetUUID());
  }
  if (pasted.empty())
    return;
  auto hierarchy = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel");
  hierarchy->SetSelection(pasted, pasted.back());
  m_PanelManager->GetPanel<InspectorPanel>("InspectorPanel")->UpdateEntitySelection();
  m_CurrentScene->MarkDirty();
  m_History.NotePossibleChange();
}

void EditorLayer::OnEvent(Event &e) {
  CE_PROFILE_FUNCTION();
  EventDispatcher dispatcher(e);
  m_EditorCamera.OnEvent(e);
  dispatcher.Dispatch<WindowResizeEvent>(
      BIND_EVENT_FN(EditorLayer::OnWindowResize));
  dispatcher.Dispatch<KeyPressedEvent>(BIND_EVENT_FN(EditorLayer::OnProjectShortcut));
  // Other shortcuts and viewport clicks all act on the open project/scene.
  if (!m_ProjectActive || e.Handled)
    return;
  dispatcher.Dispatch<WindowDropEvent>(BIND_EVENT_FN(EditorLayer::OnFilesDropped));
  dispatcher.Dispatch<KeyPressedEvent>(
      BIND_EVENT_FN(EditorLayer::OnKeyPressed));
  dispatcher.Dispatch<MouseButtonPressedEvent>(
      BIND_EVENT_FN(EditorLayer::OnMouseButtonPressed));
  dispatcher.Dispatch<MouseButtonReleasedEvent>(
      BIND_EVENT_FN(EditorLayer::OnMouseButtonReleased));
}

bool EditorLayer::OnWindowResize(WindowResizeEvent &e) {
  CE_PROFILE_FUNCTION();
  Renderer::OnWindowResize(e.GetWidth(), e.GetHeight());

  return false;
}

bool EditorLayer::OnProjectShortcut(KeyPressedEvent &e) {
  CE_PROFILE_FUNCTION();
  const bool control = Input::IsKeyPressed(KeyCode::LeftControl) || Input::IsKeyPressed(KeyCode::RightControl);
  const bool shift = Input::IsKeyPressed(KeyCode::LeftShift) || Input::IsKeyPressed(KeyCode::RightShift);
  if (!control || !shift || e.IsRepeat() || ImGui::GetIO().WantTextInput)
    return false;
  if (e.GetKeyCode() != KeyCode::N && e.GetKeyCode() != KeyCode::O)
    return false;
  const bool create = e.GetKeyCode() == KeyCode::N;
  auto action = [this, create] {
    if (create)
      NewProject();
    else
      OpenProject();
  };
  // With a project open, unsaved changes are asked about first (as the File menu does).
  if (m_ProjectActive)
    RequestSceneChange(action);
  else
    Application::Get().SubmitToMainThread(action); // the file dialog, outside event handling
  return true;
}

bool EditorLayer::OnKeyPressed(KeyPressedEvent &e) {
  CE_PROFILE_FUNCTION();
  if (HandleScriptShortcut(e))
    return true;
  // A module's editor has the keyboard (a code editor, the Mesh Editor): its keys are its own,
  // not the scene's (Ctrl+Z, Ctrl+S, F, Delete...).
  if (EditorExtensions::IsKeyboardCaptured())
    return false;

  bool control = Input::IsKeyPressed(KeyCode::LeftControl) ||
                 Input::IsKeyPressed(KeyCode::RightControl);
  bool shift = Input::IsKeyPressed(KeyCode::LeftShift) ||
               Input::IsKeyPressed(KeyCode::RightShift);
  // The game has the keyboard (a script's text focus, Input::CaptureKeyboard): only stopping it
  // (Ctrl+F5, Ctrl+F7) is the editor's.
  if (m_SceneState != SceneState::Edit && Input::IsKeyboardCaptured() &&
      !(control && (e.GetKeyCode() == KeyCode::F5 || e.GetKeyCode() == KeyCode::F7)))
    return false;
  // Anything a shortcut does (delete, paste, duplicate...) is picked up by the history.
  m_History.NotePossibleChange();

  // Undo / redo (text fields keep their own undo while typing).
  if (control && !ImGui::GetIO().WantTextInput) {
    if (e.GetKeyCode() == KeyCode::Z) {
      PerformUndo(/*redo*/ shift);
      return true;
    }
    if (e.GetKeyCode() == KeyCode::Y) {
      PerformUndo(/*redo*/ true);
      return true;
    }
  }

  // Camera shortcuts, not while typing into a field.
  if (!ImGui::GetIO().WantTextInput && !control && !shift && m_SceneState == SceneState::Edit) {
    if (e.GetKeyCode() == KeyCode::F) {
      FrameSelection();
      return true;
    }
    if (e.GetKeyCode() == KeyCode::Home || e.GetKeyCode() == KeyCode::Z) {
      RecenterCamera();
      return true;
    }
  }

  // Shortcuts
  switch (e.GetKeyCode()) {
  case KeyCode::C: {
    if (ImGui::GetIO().WantTextInput) // copying text, not the entity
      break;
    if (control && shift) {
    } else if (control)
      CopyEntity();
    break;
  }
  case KeyCode::D: {
    if (ImGui::GetIO().WantTextInput)
      break;
    if (control && shift) {
    } else if (control)
      DuplicateEntity();
    break;
  }
  case KeyCode::V: {
    if (ImGui::GetIO().WantTextInput) // pasting text, not an entity
      break;
    if (control && shift) {
    } else if (control)
      PasteEntity();
    break;
  }
  case KeyCode::S: {
    // The code editors (Sources, Shader Editor) save their own file with Ctrl+S.
    if (control && shift) {
      SaveSceneAs();
      SaveProject();
    } else if (control) {
      SaveScene();
      SaveProject();
    }
    break;
  }
  case KeyCode::O: {
    if (control && !shift) { // Ctrl+Shift+O is Open Project
      // OpenScene();
      SaveProject();
    }
    break;
  }
  case KeyCode::N: {
    // Ctrl+N: sample scene, Ctrl+Alt+N: empty scene (Ctrl+Shift+N is New Project).
    const bool alt = Input::IsKeyPressed(KeyCode::LeftAlt) || Input::IsKeyPressed(KeyCode::RightAlt);
    if (control && !shift) {
      RequestSceneChange([this, alt] {
        if (alt)
          NewEmptyScene(Project::GetAssetDirectory());
        else
          NewSampleScene(Project::GetAssetDirectory());
      });
    }
    break;
  }
  case KeyCode::F5: {
    if (control)
      m_SceneState == SceneState::Edit ? OnScenePlay() : OnSceneStop();
    break;
  }
  case KeyCode::B: {
    if (control && m_SceneState == SceneState::Edit && !ImGui::GetIO().WantTextInput)
      shift ? m_PanelManager->SetPanelOpen("BuildPanel", true) : RunInPlayer();
    break;
  }
  case KeyCode::F7: {
    if (control)
      m_SceneState == SceneState::Edit ? OnSceneSimulateStart()
                                       : OnSceneSimulateStop();
    break;
  }
  case KeyCode::Q: {
    // While flying (right button held) these move the camera instead.
    if (!m_BlockKeyboardEvents && !control && !Input::IsMouseButtonPressed(MouseCode::ButtonRight))
      SetViewportTool(ViewportTool::Hand);
    break;
  }
  case KeyCode::W: {
    // While flying (right button held) these move the camera instead.
    if (!m_BlockKeyboardEvents && !control && !Input::IsMouseButtonPressed(MouseCode::ButtonRight))
      SetViewportTool(ViewportTool::Move);
    break;
  }
  case KeyCode::E: {
    // While flying (right button held) these move the camera instead.
    if (!m_BlockKeyboardEvents && !control && !Input::IsMouseButtonPressed(MouseCode::ButtonRight))
      SetViewportTool(ViewportTool::Rotate);
    break;
  }
  case KeyCode::R: {
    // While flying (right button held) these move the camera instead.
    if (!m_BlockKeyboardEvents && !control && !Input::IsMouseButtonPressed(MouseCode::ButtonRight))
      SetViewportTool(ViewportTool::Scale);
    break;
  }
  case KeyCode::T: {
    if (!m_BlockKeyboardEvents && !control && !Input::IsMouseButtonPressed(MouseCode::ButtonRight))
      SetViewportTool(ViewportTool::Rect);
    break;
  }
  case KeyCode::Delete: {
    DeleteEntity();
    break;
  }
  default:
    break;
  }

  return false;
}

bool EditorLayer::OnMouseButtonPressed(MouseButtonPressedEvent &e) {
  CE_PROFILE_FUNCTION();
  // Never change selection while a UI drag is in progress, or for a click on the overlay.
  if (m_UIDrag.Active || m_OverlayHovered)
    return false;

  bool alt = Input::IsKeyPressed(KeyCode::LeftAlt) ||
             Input::IsKeyPressed(KeyCode::RightAlt);
  if (m_Tool == ViewportTool::Hand && e.GetMouseButton() == MouseCode::ButtonLeft)
    return false; // the Hand tool only pans
  if (Input::IsMouseButtonPressed(MouseCode::ButtonLeft)) {
    if (m_SceneViewportPanel.IsHovered() && !ImGuizmo::IsOver()) {
      // A resize handle on the selected element wins over picking whatever is underneath.
      // Alt is allowed here: Alt+drag resizes around the centre.
      auto hierarchyPanel = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel");
      Entity selected = hierarchyPanel->GetSelectedEntity();
      glm::vec2 handlePoint;
      if (selected && MouseToCanvas(selected.GetUUID(), handlePoint))
        if (int edges = HitTestUIHandle(selected, handlePoint); edges && BeginUIResize(selected, edges))
          return false;
    }

    // Not a click on the gizmo: pressing on a handle (over it, not yet "using" it until ImGuizmo
    // sees the press) used to pick whatever was behind it too. (Its hover test reuses the last
    // gizmo drawn, so it only counts while one is.)
    const bool onGizmo = m_GizmoDrawnFrame >= ImGui::GetFrameCount() - 1 && (ImGuizmo::IsOver() || ImGuizmo::IsUsing());
    if (m_SceneViewportPanel.IsHovered() && !onGizmo && !alt) {
      Entity picked = m_HoveredEntity;

      // UI elements are picked by a ray against each canvas, which is exact and has no
      // one-frame lag, whichever camera or world position the canvas is at.
      glm::vec3 rayOrigin, rayDir;
      const bool haveRay = m_SceneState == SceneState::Edit &&
                           MouseRay({ImGui::GetMousePos().x, ImGui::GetMousePos().y}, rayOrigin, rayDir);
      if (haveRay) {
        if (Entity ui = m_CurrentScene->PickUI(rayOrigin, rayDir))
          picked = ui;
      }

      auto hierarchy = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel");
      Entity current = hierarchy->GetSelectedEntity();
      const ImVec2 mouse = ImGui::GetMousePos();

      // Is the pointer inside `e`'s rect, measured in e's own canvas?
      auto contains = [&](Entity e) {
        const UIScreenRect *r = (haveRay && e) ? m_CurrentScene->GetUIRect(e.GetUUID()) : nullptr;
        glm::vec2 p;
        return r && m_CurrentScene->RayToCanvas(e.GetUUID(), rayOrigin, rayDir, p) && r->Contains(p);
      };

      // Ctrl+click adds or removes from the selection: what's clicked if it's inside something
      // already selected, otherwise its root (the same first-click rule as a plain click).
      if (Input::IsKeyPressed(KeyCode::LeftControl) || Input::IsKeyPressed(KeyCode::RightControl)) {
        if (picked) {
          bool inside = false;
          for (UUID id : hierarchy->GetSelection()) {
            Entity s = m_CurrentScene->GetEntityByUUID(id);
            inside |= s && (s == picked || s.IsParentOf(picked));
          }
          hierarchy->ToggleSelection(inside ? picked : picked.GetRootParent());
          m_PanelManager->GetPanel<InspectorPanel>("InspectorPanel")->UpdateEntitySelection();
        }
        return false;
      }

      // Pressing on the selection (or something inside it) drags the selection. Selecting one
      // level deeper waits for the release, so a press-and-drag never changes what moves.
      if (current && picked && (picked == current || current.IsParentOf(picked))) {
        m_PendingPick = {true, picked.GetUUID(), {mouse.x, mouse.y}};
        if (CanEditUIRect(current) && contains(current))
          BeginUIDrag(current);
        return false;
      }

      // Anything else selects right away (its root, by the drill-down rule), and only what
      // ends up selected can be dragged.
      SelectFromViewport(picked);
      Entity selected = hierarchy->GetSelectedEntity();
      if (CanEditUIRect(selected) && contains(selected))
        BeginUIDrag(selected);
    }
  }

  return false;
}

void EditorLayer::SelectFromViewport(Entity picked) {
  CE_PROFILE_FUNCTION();
  auto hierarchy = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel");
  Entity before = hierarchy->GetSelectedEntity();
  hierarchy->SetSelectedEntity(picked);
  // Re-selecting the same entity would only reset panel state.
  if (hierarchy->GetSelectedEntity() != before)
    m_PanelManager->GetPanel<InspectorPanel>("InspectorPanel")->UpdateEntitySelection();
}

bool EditorLayer::OnMouseButtonReleased(MouseButtonReleasedEvent &e) {
  CE_PROFILE_FUNCTION();
  if (e.GetMouseButton() != MouseCode::ButtonLeft || !m_PendingPick.Active)
    return false;

  const PendingViewportPick pick = m_PendingPick;
  m_PendingPick = {};

  // Moved more than a few pixels: it was a drag of the selection, not a click into it.
  const ImVec2 mouse = ImGui::GetMousePos();
  if (glm::length(glm::vec2(mouse.x, mouse.y) - pick.PressScreen) > 4.0f)
    return false;

  if (Entity picked = m_CurrentScene->GetEntityByUUID(pick.Entity))
    SelectFromViewport(picked);
  return false;
}


// =============================================================================================
// Scripts extending the editor (the script core's CatEngine::Editor / Gizmos / Handles)
// =============================================================================================

void EditorLayer::SetupEditorScripting() {
  CE_PROFILE_FUNCTION();
  auto &host = EditorScripting::GetHost();
  host.GetSelection = [this] {
    auto hierarchy = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel");
    std::vector<UUID> selection = hierarchy->GetSelection();
    // The inspected one last (Selection::Active()).
    if (Entity primary = hierarchy->GetSelectedEntity()) {
      selection.erase(std::remove(selection.begin(), selection.end(), primary.GetUUID()), selection.end());
      selection.push_back(primary.GetUUID());
    }
    return selection;
  };
  host.SetSelection = [this](const std::vector<UUID> &ids) {
    auto hierarchy = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel");
    hierarchy->SetSelection(ids, ids.empty() ? UUID(0) : ids.back());
    m_PanelManager->GetPanel<InspectorPanel>("InspectorPanel")->UpdateEntitySelection();
  };
  host.RecordUndo = [this](const std::string &label) { m_History.SetNextLabel(label); };
  host.PerformUndo = [this](bool redo) {
    // Not mid-call: the script may be iterating the scene this would rebuild.
    Application::Get().SubmitToMainThread([this, redo] { PerformUndo(redo); });
  };
  host.IsPlaying = [this] { return m_SceneState != SceneState::Edit; };
  host.SceneViewMouseOver = [this] { return m_SceneViewportPanel.IsActive() && m_SceneViewportPanel.IsHovered(); };
  host.SceneViewMouseWorld = [this](glm::vec3 &out) {
    glm::vec3 at;
    if (!m_SceneViewportPanel.IsActive() || !m_SceneViewportPanel.IsHovered() || !MouseOnGrid(at))
      return false;
    out = GridPoint(at);
    return true;
  };
}

std::vector<std::pair<Entity, ScriptComponent>> EditorLayer::ScriptsInScene() {
  CE_PROFILE_FUNCTION();
  std::vector<std::pair<Entity, ScriptComponent>> scripts;
  if (!m_CurrentScene)
    return scripts;
  for (auto id : m_CurrentScene->GetAllComponentsWith<ScriptComponentContainer>()) {
    Entity e{id, m_CurrentScene.get()};
    for (const ScriptComponent &sc : e.GetComponent<ScriptComponentContainer>().Scripts)
      if (!sc.ClassName.empty())
        scripts.emplace_back(e, sc);
  }
  return scripts;
}

// Script field changes made by editor code: saved like an inspector edit.
static void MarkScriptEdited(Entity e, UUID scriptID) {
  CE_PROFILE_FUNCTION();
  if (!e || !e.HasComponent<ScriptComponentContainer>())
    return;
  auto &container = e.GetComponent<ScriptComponentContainer>();
  container.EditDirty = true;
  for (ScriptComponent &sc : container.Scripts)
    if (sc.ScriptID == scriptID)
      sc.EditDirty = true;
}

void EditorLayer::RunEditorUpdate(float dt) {
  CE_PROFILE_FUNCTION();
  if (!m_CurrentScene || m_CurrentScene->IsRunning())
    return;
  ScriptEngine &engine = ScriptEngine::GetMutable();
  bool changed = false;
  for (auto &[entity, script] : ScriptsInScene()) {
    if (!engine.ClassHasMethod(script.ClassName, "OnEditorUpdate"))
      continue;
    if (!m_CurrentScene->GetEntityByUUID(entity.GetUUID()))
      continue; // removed by an earlier script this frame
    Ref<ScriptInstance> instance = engine.GetEditorInstance(entity, script);
    if (!instance)
      continue;
    instance->Invoke("OnEditorUpdate", dt);
    if (engine.PullEditorFields(entity, script, instance)) {
      MarkScriptEdited(entity, script.ScriptID);
      changed = true;
    }
  }
  if (changed) {
    m_CurrentScene->MarkDirty();
    m_History.NotePossibleChange();
  }
}

void EditorLayer::DrawScriptGizmos() {
  CE_PROFILE_FUNCTION();
  if (!m_CurrentScene)
    return;
  ScriptEngine &engine = ScriptEngine::GetMutable();
  auto hierarchy = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel");
  const bool running = m_SceneState != SceneState::Edit;
  for (auto &[entity, script] : ScriptsInScene()) {
    const bool always = engine.ClassHasMethod(script.ClassName, "OnDrawGizmos");
    // "Show All Gizmos" draws the selected-only gizmos for every object too.
    const bool selected = (Project::GetConfig().ShowAllGizmos || hierarchy->IsSelected(entity.GetUUID())) &&
                          engine.ClassHasMethod(script.ClassName, "OnDrawGizmosSelected");
    if (!always && !selected)
      continue;
    // Play mode draws the live objects; edit mode the edit-mode ones (with the inspector's values).
    Ref<ScriptInstance> instance = running ? engine.GetEntityScriptInstance(entity.GetUUID(), script.ScriptID)
                                           : engine.GetEditorInstance(entity, script);
    if (!instance)
      continue;
    EditorScripting::BeginGizmos();
    if (always)
      instance->Invoke("OnDrawGizmos");
    if (selected)
      instance->Invoke("OnDrawGizmosSelected");
    EditorScripting::EndGizmos();
  }
}

bool EditorLayer::WorldToScreen(const glm::vec3 &world, glm::vec2 &screen) {
  CE_PROFILE_FUNCTION();
  const glm::vec2 *b = m_SceneViewportPanel.GetPanelBounds();
  const glm::vec4 clip = m_EditorCamera.GetViewProjection() * glm::vec4(world, 1.0f);
  if (clip.w <= 1e-5f)
    return false; // behind the camera
  const glm::vec3 ndc = glm::vec3(clip) / clip.w;
  screen = {b[0].x + (ndc.x * 0.5f + 0.5f) * (b[1].x - b[0].x), b[0].y + (0.5f - ndc.y * 0.5f) * (b[1].y - b[0].y)};
  return true;
}

void EditorLayer::UI_ScriptViewport() {
  CE_PROFILE_FUNCTION();
  ImDrawList *dl = ImGui::GetWindowDrawList();

  // Gizmo labels from this frame's OnDrawGizmos.
  for (const auto &label : EditorScripting::TakeGizmoLabels()) {
    glm::vec2 screen;
    if (!WorldToScreen(label.Position, screen))
      continue;
    const ImVec2 size = ImGui::CalcTextSize(label.Text.c_str());
    const ImVec2 at(screen.x - size.x * 0.5f, screen.y - size.y * 0.5f);
    dl->AddRectFilled(ImVec2(at.x - 4, at.y - 2), ImVec2(at.x + size.x + 4, at.y + size.y + 2), IM_COL32(20, 20, 20, 170), 3.0f);
    dl->AddText(at, ImGui::GetColorU32(ImVec4(label.Color.r, label.Color.g, label.Color.b, std::max(label.Color.a, 0.6f))),
                label.Text.c_str());
  }

  // OnSceneGUI (handles) for the selected objects' scripts.
  if (!m_CurrentScene || m_LoadedPrefab)
    return;
  ScriptEngine &engine = ScriptEngine::GetMutable();
  auto hierarchy = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel");
  const bool running = m_SceneState != SceneState::Edit;
  EditorScripting::ViewportContext viewport;
  viewport.WorldToScreen = [this](const glm::vec3 &world, glm::vec2 &screen) { return WorldToScreen(world, screen); };
  viewport.ScreenToWorld = [this](const glm::vec2 &screen, const glm::vec3 &through, glm::vec3 &world) {
    glm::vec3 origin, dir;
    if (!MouseRay(screen, origin, dir))
      return false;
    // The plane the scene view works in, through the handle: XY in 2D, XZ in 3D.
    const bool flat = m_ViewMode == ViewMode::Mode2D;
    const glm::vec3 normal = flat ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
    const float denom = glm::dot(normal, dir);
    if (std::abs(denom) < 1e-6f)
      return false;
    const float t = glm::dot(normal, through - origin) / denom;
    if (t < 0.0f)
      return false;
    world = origin + dir * t;
    if (m_SnapEnabled != (ImGui::GetIO().KeyCtrl)) { // the move tool's snapping applies
      const float step = m_SnapMove;
      world.x = std::round(world.x / step) * step;
      world.y = flat ? std::round(world.y / step) * step : world.y;
      world.z = flat ? world.z : std::round(world.z / step) * step;
    }
    return true;
  };
  bool changed = false;
  for (auto &[entity, script] : ScriptsInScene()) {
    if (!hierarchy->IsSelected(entity.GetUUID()) || !engine.ClassHasMethod(script.ClassName, "OnSceneGUI"))
      continue;
    Ref<ScriptInstance> instance = running ? engine.GetEntityScriptInstance(entity.GetUUID(), script.ScriptID)
                                           : engine.GetEditorInstance(entity, script);
    if (!instance)
      continue;
    EditorScripting::BeginHandles(viewport, entity.GetUUID().uuid() ^ (uint64_t)script.ScriptID);
    instance->Invoke("OnSceneGUI");
    EditorScripting::EndHandles();
    if (!running && engine.PullEditorFields(entity, script, instance)) {
      MarkScriptEdited(entity, script.ScriptID);
      changed = true;
    }
  }
  if (changed)
    m_CurrentScene->MarkDirty(); // the history records it when the drag ends
}

// "Ctrl+Shift+E" -> modifiers + key. Letters, digits, F1-F12, Delete, Space, Enter.
static bool ParseShortcut(const std::string &text, bool &ctrl, bool &shift, bool &alt, int &key) {
  CE_PROFILE_FUNCTION();
  ctrl = shift = alt = false;
  key = -1;
  std::stringstream ss(text);
  for (std::string part; std::getline(ss, part, '+');) {
    std::string p;
    for (char c : part)
      if (!std::isspace((unsigned char)c))
        p += (char)std::toupper((unsigned char)c);
    if (p == "CTRL" || p == "CONTROL" || p == "CMD") ctrl = true;
    else if (p == "SHIFT") shift = true;
    else if (p == "ALT") alt = true;
    else if (p.size() == 1 && std::isalnum((unsigned char)p[0])) key = (int)p[0]; // GLFW: A-Z / 0-9 = ASCII
    else if (p.size() >= 2 && p[0] == 'F' && std::isdigit((unsigned char)p[1])) key = (int)KeyCode::F1 + std::stoi(p.substr(1)) - 1;
    else if (p == "DELETE" || p == "DEL") key = (int)KeyCode::Delete;
    else if (p == "SPACE") key = (int)KeyCode::Space;
    else if (p == "ENTER" || p == "RETURN") key = (int)KeyCode::Enter;
    else return false;
  }
  return key >= 0;
}

bool EditorLayer::HandleScriptShortcut(const KeyPressedEvent &e) {
  CE_PROFILE_FUNCTION();
  if (e.IsRepeat() || ImGui::GetIO().WantTextInput)
    return false;
  const bool ctrl = Input::IsKeyPressed(KeyCode::LeftControl) || Input::IsKeyPressed(KeyCode::RightControl);
  const bool shift = Input::IsKeyPressed(KeyCode::LeftShift) || Input::IsKeyPressed(KeyCode::RightShift);
  const bool alt = Input::IsKeyPressed(KeyCode::LeftAlt) || Input::IsKeyPressed(KeyCode::RightAlt);
  for (const auto &item : EditorScripting::GetMenuItems()) {
    bool c, s, a;
    int key;
    if (item.Shortcut.empty() || !ParseShortcut(item.Shortcut, c, s, a, key))
      continue;
    if (key == (int)e.GetKeyCode() && c == ctrl && s == shift && a == alt) {
      RunScriptCallback(item.Function);
      return true;
    }
  }
  return false;
}

void EditorLayer::RunScriptCallback(void (*function)()) {
  CE_PROFILE_FUNCTION();
  if (!function)
    return;
  function();
  // Whatever it did to the scene becomes an undo step (named by Undo::Record if it called it).
  if (m_CurrentScene)
    m_CurrentScene->MarkDirty();
  m_History.NotePossibleChange();
}

void EditorLayer::UI_ScriptMenus() {
  CE_PROFILE_FUNCTION();
  // ImGui appends to a menu opened again by name, so "Edit/..." lands in the real Edit menu.
  // Items are copied: running one may reload scripts (which rebuilds the list).
  const std::vector<EditorScripting::MenuItem> items = EditorScripting::GetMenuItems();
  for (const auto &item : items) {
    std::vector<std::string> parts;
    std::stringstream ss(item.Path);
    for (std::string part; std::getline(ss, part, '/');)
      if (!part.empty())
        parts.push_back(part);
    if (parts.size() < 2)
      parts.insert(parts.begin(), "Scripts"); // a bare name goes in a Scripts menu
    size_t opened = 0;
    for (; opened + 1 < parts.size(); ++opened)
      if (!ImGui::BeginMenu(parts[opened].c_str()))
        break;
    if (opened + 1 == parts.size() &&
        ImGui::MenuItem(parts.back().c_str(), item.Shortcut.empty() ? nullptr : item.Shortcut.c_str()))
      RunScriptCallback(item.Function);
    for (size_t i = 0; i < opened; ++i)
      ImGui::EndMenu();
  }

  // Script windows under Window.
  auto &windows = EditorScripting::GetWindows();
  bool any = false;
  for (const auto &w : windows)
    any |= w.Draw != nullptr;
  if (any && ImGui::BeginMenu("Window")) {
    ImGui::SeparatorText("Scripts");
    for (auto &w : windows)
      if (w.Draw)
        ImGui::MenuItem(w.Title.c_str(), nullptr, &w.Open);
    ImGui::EndMenu();
  }
}

void EditorLayer::UI_ScriptToolbarButtons() {
  CE_PROFILE_FUNCTION();
  const std::vector<EditorScripting::ToolbarButton> buttons = EditorScripting::GetToolbarButtons();
  for (size_t i = 0; i < buttons.size(); ++i) {
    ImGui::SameLine(0.0f, i == 0 ? 24.0f : 4.0f);
    ImGui::PushID((int)i);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8.0f, 2.0f));
    if (ImGui::Button(buttons[i].Label.c_str()))
      RunScriptCallback(buttons[i].Function);
    ImGui::PopStyleVar();
    if (!buttons[i].Tooltip.empty() && ImGui::IsItemHovered())
      ImGui::SetTooltip("%s", buttons[i].Tooltip.c_str());
    ImGui::PopID();
  }
}

void EditorLayer::UI_ScriptWindows() {
  CE_PROFILE_FUNCTION();
  for (auto &w : EditorScripting::GetWindows()) {
    if (!w.Open || !w.Draw)
      continue;
    ImGui::SetNextWindowSize(ImVec2(320.0f, 240.0f), ImGuiCond_FirstUseEver);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 8.0f));
    const bool visible = ImGui::Begin(w.Title.c_str(), &w.Open);
    ImGui::PopStyleVar();
    if (visible) {
      void (*draw)() = w.Draw;
      draw();
      EditorScripting::PopLeftoverIDs();
    }
    ImGui::End();
  }
}


// =============================================================================================
// Drag preview: a prefab dragged from the Asset Browser shows in the scene before it's dropped
// =============================================================================================

// Shows a window: selects its tab if it's docked (focus alone doesn't switch a dock node's tab,
// and the viewport panels drop focus as soon as the cursor isn't over them), then focuses it.
// Another inspector, following the selection until it's locked. Closing it removes it.
void EditorLayer::OpenNewInspector() {
  CE_PROFILE_FUNCTION();
  const int number = ++m_InspectorCount;
  const std::string id = "InspectorPanel#" + std::to_string(number);
  auto inspector = m_PanelManager->AddPanel<InspectorPanel>(id.c_str(), true);
  // Titled plain "Inspector" like the main one; the ## suffix only keeps its ImGui ID unique.
  inspector->SetWindowName("Inspector##" + id, /*closable*/ true);
  inspector->SetSceneContext(m_CurrentScene);
  inspector->UpdateEntitySelection();
}

size_t EditorLayer::PlanSceneLoad(AssetHandle scene, std::vector<AssetHandle> &fonts) {
  CE_PROFILE_FUNCTION();
  fonts.clear();
  auto assetManager = Project::GetActive()->GetEditorAssetManager();
  if (!assetManager || !AssetManager::IsAssetHandleValid(scene))
    return 0;
  const Asset::MetaData &meta = assetManager->GetMetaData(scene);
  if (meta.Type != AssetType::Scene)
    return 0; // prefabs report their own progress as they load
  std::vector<AssetHandle> used;
  const size_t inFile = SceneSerializer::PlanLoad(Project::GetAssetDirectory() / meta.SourceFilePath, used);
  // A scene already in memory isn't read from disk again: only its fonts may be left to do.
  const size_t entities = assetManager->IsAssetLoaded(scene) ? 0 : inFile;
  for (AssetHandle font : used) {
    if (!font)
      font = assetManager->GetDefaultFont();
    if (font && !assetManager->IsAssetLoaded(font) && std::find(fonts.begin(), fonts.end(), font) == fonts.end())
      fonts.push_back(font);
  }
  return entities + fonts.size();
}

void EditorLayer::PreloadFonts(const std::vector<AssetHandle> &fonts) {
  CE_PROFILE_FUNCTION();
  auto assetManager = Project::GetActive()->GetEditorAssetManager();
  if (!assetManager)
    return;
  for (AssetHandle font : fonts) {
    LoadingScreen::Step("Rebaking " + assetManager->GetMetaData(font).AssetName);
    assetManager->GetAsset(font); // baked and cached now, not on the first frame that draws text
  }
}

void EditorLayer::BringWindowToFront(const char *name) {
  CE_PROFILE_FUNCTION();
  ImGuiWindow *window = ImGui::FindWindowByName(name);
  if (!window) {
    ImGui::SetNextWindowFocus(); // not created yet: focused as it begins
    return;
  }
  if (window->DockNode && window->DockNode->TabBar)
    window->DockNode->TabBar->NextSelectedTabId = window->TabId;
  ImGui::FocusWindow(window);
}

// ImGui focuses every window as it first appears, so the last one drawn takes focus, and a
// focused docked window's tab is selected every frame: a module's panel (drawn after the
// Viewport, e.g. the Shader Editor) would come up in front of the tab the layout saved as
// selected. Until the user does something, a focused window that isn't its dock node's saved
// tab hands focus back to the one that is.
void EditorLayer::KeepSavedTabSelection() {
  CE_PROFILE_FUNCTION();
  if (m_SavedTabsSettled)
    return;
  ImGuiContext &g = *ImGui::GetCurrentContext();
  ImGuiIO &io = ImGui::GetIO();
  bool userActed = false;
  for (int button = 0; button < ImGuiMouseButton_COUNT; ++button)
    userActed |= io.MouseClicked[button];
  for (ImGuiKey key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_NamedKey_END; key = (ImGuiKey)(key + 1))
    userActed |= ImGui::IsKeyPressed(key, false) && !ImGui::IsLRModKey(key);
  if (userActed || ImGui::GetFrameCount() > 300) {
    m_SavedTabsSettled = true;
    m_SavedSelectedTabs.clear();
    return;
  }

  if (m_SavedSelectedTabs.empty())
    return; // no saved layout

  ImGuiWindow *focused = g.NavWindow ? g.NavWindow->RootWindow : nullptr;
  if (!focused || !focused->DockNode || !focused->DockNode->TabBar)
    return;
  auto saved = m_SavedSelectedTabs.find(focused->DockNode->ID);
  if (saved == m_SavedSelectedTabs.end() || saved->second == focused->TabId)
    return;
  for (ImGuiWindow *window : focused->DockNode->Windows)
    if (window->TabId == saved->second) {
      focused->DockNode->TabBar->NextSelectedTabId = window->TabId;
      ImGui::FocusWindow(window);
      return;
    }
}

void EditorLayer::UpdateCursorLock() {
  CE_PROFILE_FUNCTION();
  if (m_SceneState != SceneState::Play) {
    if (Input::IsCursorLocked() || !Input::IsCursorVisible())
      Input::ResetCursor(); // (only the game locks or hides it)
    return;
  }
  // The game view: the camera preview where it's showing, else the scene view.
  auto showing = [](const char *name) -> ImGuiWindow * {
    ImGuiWindow *window = ImGui::FindWindowByName(name);
    return window && window->WasActive && !window->Hidden ? window : nullptr;
  };
  ImGuiWindow *game = m_SceneCameraPanel.IsActive() ? showing("Main Camera (preview)") : nullptr;
  if (!game)
    game = showing("Viewport");
  if (game) {
    const ImVec2 origin = ImGui::GetMainViewport()->Pos;
    const ImVec2 center = game->InnerRect.GetCenter();
    Input::SetCursorLockCenter(center.x - origin.x, center.y - origin.y);
  }
  if (!Input::IsCursorLocked())
    m_CursorLockEscaped = false;
  // A script's lock (and hiding) holds only while the game is what's selected: the game view is the focused
  // panel and the editor's window has focus. Escape lets go until the game view is clicked.
  ImGuiContext &g = *ImGui::GetCurrentContext();
  auto inGame = [&](ImGuiWindow *window) { return game && window && (window == game || window->RootWindow == game); };
  if (Input::IsCursorLockActive() && ImGui::IsKeyPressed(ImGuiKey_Escape, false))
    m_CursorLockEscaped = true;
  else if (m_CursorLockEscaped && inGame(g.HoveredWindow) && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
    m_CursorLockEscaped = false;
  const bool windowFocused = Application::Get().GetWindow().IsFocused();
  Input::SuspendCursorLock(m_CursorLockEscaped || !windowFocused || !inGame(g.NavWindow));
}

// ---- Dropped files ----------------------------------------------------------------------------

// Files or folders dropped on the editor from outside: imported into the folder the Assets panel
// is showing. A file the engine can import is copied in and made an asset; a folder is copied
// whole (a model's textures and buffers stay beside it) if anything in it can be imported, and
// everything importable in it is. Anything else is left out.
bool EditorLayer::OnFilesDropped(WindowDropEvent &e) {
  CE_PROFILE_FUNCTION();
  auto am = Project::GetActive()->GetEditorAssetManager();
  auto browser = m_PanelManager->GetPanel<AssetBrowserPanel>("AssetBrowserPanel");
  const std::filesystem::path target = std::filesystem::absolute(browser ? browser->GetCurrentDirectory() : Project::GetAssetDirectory());
  const std::filesystem::path assets = std::filesystem::absolute(Project::GetAssetDirectory());
  auto importable = [](const std::filesystem::path &p) {
    return AssetTypes::IsSourceExtension(AssetTypes::NormalizeExtension(p.extension().string()));
  };
  // A name not taken in `dir` ("Name", "Name_1"...).
  auto freeName = [](const std::filesystem::path &dir, const std::filesystem::path &name) {
    std::filesystem::path out = dir / name;
    for (int i = 1; std::filesystem::exists(out); ++i)
      out = dir / (name.stem().string() + "_" + std::to_string(i) + name.extension().string());
    return out;
  };

  int imported = 0, skipped = 0;
  std::vector<std::filesystem::path> toImport;
  std::error_code ec;
  for (const std::filesystem::path &dropped : e.GetPaths()) {
    // Already inside the project: nothing to copy (it's imported where it is).
    const bool inside = std::filesystem::relative(dropped, assets, ec).string().rfind("..", 0) != 0 && !ec;
    if (std::filesystem::is_directory(dropped, ec)) {
      std::vector<std::filesystem::path> found;
      for (auto it = std::filesystem::recursive_directory_iterator(dropped, ec); it != std::filesystem::recursive_directory_iterator(); ++it)
        if (it->is_regular_file() && importable(it->path()))
          found.push_back(it->path());
      if (found.empty()) {
        ++skipped;
        continue; // (nothing in it the engine can use)
      }
      if (inside) {
        toImport.insert(toImport.end(), found.begin(), found.end());
        continue;
      }
      const std::filesystem::path copy = freeName(target, dropped.filename());
      std::filesystem::copy(dropped, copy, std::filesystem::copy_options::recursive, ec);
      if (ec) {
        CE_API_ERROR("Couldn't copy {} into the project: {}", dropped.string(), ec.message());
        continue;
      }
      for (const auto &file : found)
        toImport.push_back(copy / std::filesystem::relative(file, dropped));
    } else if (importable(dropped)) {
      if (inside) {
        toImport.push_back(dropped);
        continue;
      }
      const std::filesystem::path copy = freeName(target, dropped.filename());
      if (std::filesystem::copy_file(dropped, copy, ec))
        toImport.push_back(copy);
      else
        CE_API_ERROR("Couldn't copy {} into the project: {}", dropped.string(), ec.message());
    } else {
      ++skipped;
    }
  }
  for (const auto &file : toImport) {
    bool already = false;
    const auto relative = std::filesystem::relative(file, assets, ec);
    for (const auto &[handle, meta] : am->GetAssetRegistry())
      already |= meta.SourceFilePath == relative;
    if (!already && am->ImportNewAsset(file))
      ++imported;
  }
  const std::string message = "Imported " + std::to_string(imported) + " asset(s)" +
                              (skipped ? " (" + std::to_string(skipped) + " dropped item(s) had nothing importable)" : "");
  CE_API_INFO("{}", message);
  if (auto console = m_PanelManager->GetPanel<ConsolePanel>("ConsolePanel"))
    console->WriteLog(message);
  return true;
}

// ---- Layouts --------------------------------------------------------------------------------

namespace {
// The built-in layouts, in the menu's order.
const char *const kPresets[] = {"Default", "Tall", "Wide", "Scripting", "Minimal"};
} // namespace

void EditorLayer::UI_LayoutMenu() {
  CE_PROFILE_FUNCTION();
  if (!ImGui::BeginMenu("Layout"))
    return;
  for (const char *preset : kPresets)
    if (ImGui::MenuItem(preset))
      ApplyPresetLayout(preset);
  const std::vector<std::string> saved = EditorLayouts::List();
  if (!saved.empty()) {
    ImGui::SeparatorText("Saved");
    for (const std::string &name : saved)
      if (ImGui::MenuItem(name.c_str()))
        ApplySavedLayout(name);
  }
  ImGui::Separator();
  if (ImGui::MenuItem("Save Layout As..."))
    m_LayoutNamePopup = true;
  if (ImGui::BeginMenu("Delete Layout", !saved.empty())) {
    for (const std::string &name : saved)
      if (ImGui::MenuItem(name.c_str()))
        EditorLayouts::Delete(name);
    ImGui::EndMenu();
  }
  ImGui::EndMenu();
}

// The name for "Save Layout As...", asked for in a small popup.
void EditorLayer::UI_SaveLayoutPopup() {
  CE_PROFILE_FUNCTION();
  static std::string s_Name;
  if (m_LayoutNamePopup) {
    ImGui::OpenPopup("Save Layout");
    s_Name.clear();
    m_LayoutNamePopup = false;
  }
  if (!ImGui::BeginPopupModal("Save Layout", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    return;
  ImGui::TextUnformatted("Where every panel is, and which are open:");
  if (ImGui::IsWindowAppearing())
    ImGui::SetKeyboardFocusHere();
  const bool enter = ImGui::InputTextWithHint("##LayoutName", "Layout name", &s_Name, ImGuiInputTextFlags_EnterReturnsTrue);
  const std::vector<std::string> existing = EditorLayouts::List();
  if (std::find(existing.begin(), existing.end(), s_Name) != existing.end())
    ImGui::TextDisabled("(replaces the saved layout of that name)");
  ImGui::BeginDisabled(s_Name.empty());
  if (ImGui::Button("Save", ImVec2(100.0f, 0.0f)) || (enter && !s_Name.empty())) {
    EditorLayouts::Layout layout;
    layout.Name = s_Name;
    layout.Ini = ImGui::SaveIniSettingsToMemory();
    for (const PanelData &panel : m_PanelManager->GetPanelData())
      if (panel.IsOpen)
        layout.OpenPanels.push_back(panel.ID);
    if (m_SceneViewportPanel.IsActive())
      layout.OpenPanels.push_back("Viewport");
    if (m_SceneCameraPanel.IsActive())
      layout.OpenPanels.push_back("Main Camera (preview)");
    if (!EditorLayouts::Save(layout))
      CE_API_ERROR("Couldn't save the layout '{}' in {}", layout.Name, EditorLayouts::Directory().string());
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ImGui::Button("Cancel", ImVec2(100.0f, 0.0f)) || ImGui::IsKeyPressed(ImGuiKey_Escape))
    ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
}

// Which panels a layout shows: those in `open` (others closed). Extra inspectors are left alone.
void EditorLayer::OpenOnlyPanels(const std::vector<std::string> &open) {
  auto has = [&](const std::string &id) { return std::find(open.begin(), open.end(), id) != open.end(); };
  for (const PanelData &panel : m_PanelManager->GetPanelData())
    if (panel.ID.rfind("InspectorPanel#", 0) != 0)
      m_PanelManager->SetPanelOpen(panel.ID, has(panel.ID));
  m_SceneViewportPanel.SetActive(has("Viewport"));
  m_SceneCameraPanel.SetActive(has("Main Camera (preview)") && !m_LoadedPrefab);
}

void EditorLayer::ApplyPresetLayout(const std::string &preset) {
  CE_PROFILE_FUNCTION();
  std::vector<std::string> open = {"SceneHierarchyPanel", "InspectorPanel", "AssetBrowserPanel", "ConsolePanel", "Viewport",
                                   "Main Camera (preview)"};
  if (preset == "Scripting")
    open.push_back("SourcesPanel");
  else if (preset == "Minimal")
    open = {"InspectorPanel", "Viewport", "Main Camera (preview)"};
  OpenOnlyPanels(open);
  m_PendingPreset = preset; // (built as the dockspace is next drawn)
}

void EditorLayer::ApplySavedLayout(const std::string &name) {
  CE_PROFILE_FUNCTION();
  EditorLayouts::Layout layout;
  if (!EditorLayouts::Load(name, layout))
    return;
  OpenOnlyPanels(layout.OpenPanels);
  ImGuiLayer::QueueIniLoad(layout.Ini);
}

// A preset: where each panel docks, built from nothing (the dockspace's old layout goes).
// Every one keeps the toolbar's strip along the top.
void EditorLayer::BuildPresetLayout(ImGuiID dockspace, const std::string &preset) {
  CE_PROFILE_FUNCTION();
  const ImVec2 size = ImGui::GetContentRegionAvail();
  ImGui::DockBuilderRemoveNode(dockspace);
  ImGui::DockBuilderAddNode(dockspace, ImGuiDockNodeFlags_DockSpace);
  ImGui::DockBuilderSetNodeSize(dockspace, size);

  ImGuiID rest = dockspace;
  const ImGuiID toolbar = ImGui::DockBuilderSplitNode(rest, ImGuiDir_Up, 34.0f / std::max(size.y, 100.0f), nullptr, &rest);
  ImGui::DockBuilderDockWindow("##toolbar", toolbar);
  auto split = [](ImGuiID &node, ImGuiDir dir, float ratio) { return ImGui::DockBuilderSplitNode(node, dir, ratio, nullptr, &node); };

  if (preset == "Tall") {
    // Hierarchy over the Assets on the left, the Inspector right, the views over the Console.
    const ImGuiID left = split(rest, ImGuiDir_Left, 0.22f);
    ImGuiID leftTop = left;
    const ImGuiID leftBottom = split(leftTop, ImGuiDir_Down, 0.5f);
    const ImGuiID right = split(rest, ImGuiDir_Right, 0.26f);
    const ImGuiID bottom = split(rest, ImGuiDir_Down, 0.25f);
    ImGui::DockBuilderDockWindow("Hierarchy", leftTop);
    ImGui::DockBuilderDockWindow("Assets", leftBottom);
    ImGui::DockBuilderDockWindow("Inspector", right);
    ImGui::DockBuilderDockWindow("Console", bottom);
    ImGui::DockBuilderDockWindow("Viewport", rest);
    ImGui::DockBuilderDockWindow("Main Camera (preview)", rest);
    ImGui::DockBuilderDockWindow("Sources", rest);
  } else if (preset == "Wide") {
    // The views as big as they go: the Assets and Console tabbed in a low strip.
    const ImGuiID left = split(rest, ImGuiDir_Left, 0.17f);
    const ImGuiID right = split(rest, ImGuiDir_Right, 0.22f);
    const ImGuiID bottom = split(rest, ImGuiDir_Down, 0.22f);
    ImGui::DockBuilderDockWindow("Hierarchy", left);
    ImGui::DockBuilderDockWindow("Inspector", right);
    ImGui::DockBuilderDockWindow("Assets", bottom);
    ImGui::DockBuilderDockWindow("Console", bottom);
    ImGui::DockBuilderDockWindow("Viewport", rest);
    ImGui::DockBuilderDockWindow("Main Camera (preview)", rest);
    ImGui::DockBuilderDockWindow("Sources", rest);
  } else if (preset == "Scripting") {
    // The code in the middle, the scene beside it, the Console under it.
    const ImGuiID left = split(rest, ImGuiDir_Left, 0.18f);
    ImGuiID leftTop = left;
    const ImGuiID leftBottom = split(leftTop, ImGuiDir_Down, 0.45f);
    const ImGuiID right = split(rest, ImGuiDir_Right, 0.30f);
    ImGuiID rightTop = right;
    const ImGuiID rightBottom = split(rightTop, ImGuiDir_Down, 0.5f);
    const ImGuiID bottom = split(rest, ImGuiDir_Down, 0.25f);
    ImGui::DockBuilderDockWindow("Hierarchy", leftTop);
    ImGui::DockBuilderDockWindow("Assets", leftBottom);
    ImGui::DockBuilderDockWindow("Viewport", rightTop);
    ImGui::DockBuilderDockWindow("Main Camera (preview)", rightTop);
    ImGui::DockBuilderDockWindow("Inspector", rightBottom);
    ImGui::DockBuilderDockWindow("Console", bottom);
    ImGui::DockBuilderDockWindow("Sources", rest);
  } else if (preset == "Minimal") {
    // The views and the Inspector, nothing else.
    const ImGuiID right = split(rest, ImGuiDir_Right, 0.25f);
    ImGui::DockBuilderDockWindow("Inspector", right);
    ImGui::DockBuilderDockWindow("Viewport", rest);
    ImGui::DockBuilderDockWindow("Main Camera (preview)", rest);
    ImGui::DockBuilderDockWindow("Sources", rest);
  } else { // Default
    // Hierarchy left, Inspector right, the Assets and Console under the scene view and the game.
    const ImGuiID left = split(rest, ImGuiDir_Left, 0.16f);
    const ImGuiID right = split(rest, ImGuiDir_Right, 0.2f);
    const ImGuiID bottom = split(rest, ImGuiDir_Down, 0.3f);
    ImGuiID bottomLeft = bottom;
    const ImGuiID bottomRight = split(bottomLeft, ImGuiDir_Right, 0.42f);
    ImGuiID views = rest;
    const ImGuiID game = split(views, ImGuiDir_Right, 0.5f);
    ImGui::DockBuilderDockWindow("Hierarchy", left);
    ImGui::DockBuilderDockWindow("Inspector", right);
    ImGui::DockBuilderDockWindow("Assets", bottomLeft);
    ImGui::DockBuilderDockWindow("Console", bottomRight);
    ImGui::DockBuilderDockWindow("Viewport", views);
    ImGui::DockBuilderDockWindow("Sources", views);
    ImGui::DockBuilderDockWindow("Main Camera (preview)", game);
  }
  ImGui::DockBuilderFinish(dockspace);
}

void EditorLayer::UpdateDragPreview(AssetHandle prefab) {
  CE_PROFILE_FUNCTION();
  if (!m_CurrentScene || m_SceneState != SceneState::Edit)
    return;
  m_DragPreview.LastFrame = ImGui::GetFrameCount();

  Entity preview = m_DragPreview.Entity ? m_CurrentScene->GetEntityByUUID(m_DragPreview.Entity) : Entity{};
  if (!preview || m_DragPreview.Prefab != prefab) {
    if (preview)
      EndDragPreview(false);
    m_DragPreview.LastFrame = ImGui::GetFrameCount();
    // The real instance, so it looks exactly as it will (size, children, sprites...). Nothing is
    // recorded while the mouse is held, so a cancelled drag leaves no undo step.
    preview = m_CurrentScene->InstantiatePrefab(prefab);
    if (!preview)
      return;
    m_DragPreview.Entity = preview.GetUUID();
    m_DragPreview.Prefab = prefab;
  }

  // Under the cursor, on the grid's plane (the move tool's snapping applies).
  glm::vec3 at;
  if (MouseOnGrid(at) && !preview.HasComponent<RectTransformComponent>()) {
    if (m_SnapEnabled != ImGui::GetIO().KeyCtrl) {
      const float step = m_SnapMove;
      at = glm::round(at / step) * step;
    }
    preview.GetComponent<TransformComponent>().LocalPosition = GridPoint(at);
  }
}

void EditorLayer::EndDragPreview(bool keep) {
  CE_PROFILE_FUNCTION();
  const UUID id = m_DragPreview.Entity;
  m_DragPreview = {};
  if (!m_CurrentScene || !id)
    return;
  Entity preview = m_CurrentScene->GetEntityByUUID(id);
  if (!preview)
    return;
  if (keep) {
    auto hierarchy = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel");
    hierarchy->SelectOnly(preview);
    m_PanelManager->GetPanel<InspectorPanel>("InspectorPanel")->UpdateEntitySelection();
    m_History.NotePossibleChange();
  } else {
    m_CurrentScene->DeleteEntity(preview);
  }
}

} // namespace CatEngine
