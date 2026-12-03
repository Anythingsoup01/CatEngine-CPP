#include "cepch.h" // IWYU pragma: keep
#include "Application.h"
#include "JobSystem.h"
#include "CatEngine/XR/XR.h"
#include "CatEngine/Database/Database.h"
#include "CatEngine/Audio/AudioEngine.h"
#include "CatEngine/Renderer/ExternalRendering.h"
#include "CatEngine/Core/LoadingScreen.h"

#include "CatEngine/Renderer/RenderAPI.h"
#include "CatEngine/Renderer/Renderer.h"

#include "CatEngine/Scripting/ScriptEngine.h"
#include "CatEngine/Network/Network.h"
#include "CatEngine/Physics/Physics.h"
#include "CatEngine/Core/Input.h"
#include "CatEngine/Event/KeyEvent.h"
#include "CatEngine/Event/MouseEvent.h"

#include <imgui.h>

#include "TimeStep.h"

#include <cerrno>
#include <chrono>
#include <thread>
#include <cstring>

#include <atomic>
#include <csignal>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

extern bool g_ApplicationRunning;

namespace CatEngine {

namespace {
// Ctrl+C and SIGTERM (a service manager stopping a server, a launcher closing the game) end it as
// closing its window does, at the end of a frame: it leaves a server it's on, a server tells its
// players. (A headless player has no window to close: this is how it stops.)
std::atomic<bool> s_StopRequested = false;
extern "C" void OnStopSignal(int) { s_StopRequested = true; }
} // namespace

Application::Application(const ApplicationSpecification &spec)
    : m_Specification(spec) {
  CE_PROFILE_FUNCTION();
  s_Instance = this;

  RenderAPI::Set(spec.Headless ? RenderAPI::API::None : RenderAPI::Resolve());
  CE_API_INFO("Renderer: {}", spec.Headless ? "none (headless)" : RenderAPI::GetName(RenderAPI::Get()));
  s_StopRequested = false;
  std::signal(SIGINT, OnStopSignal);
  std::signal(SIGTERM, OnStopSignal);
  if (spec.Headless)
    m_TargetFrameRate = std::max(1, spec.HeadlessFrameRate);

  m_CatEngineFilesPath = std::filesystem::current_path();

  WindowProps window(spec.Name, spec.WindowWidth, spec.WindowHeight);
  window.Fullscreen = spec.Fullscreen;
  m_Window.Init(window);
  m_Window.SetVSync(spec.VSync);
  m_Window.SetEventCallback(BIND_EVENT_FN(Application::OnEvent));

  Renderer::Init();
  AudioEngine::Init(); // (no device: sound is just off)

  if (!spec.Headless) {
    m_ImGuiLayer = new ImGuiLayer();
    PushOverlay(m_ImGuiLayer);
  }
}

Application::~Application() {
  CE_PROFILE_FUNCTION();
  // The layers first: they own scenes (a game still running, say) whose teardown uses the
  // renderer, the script engine and physics, so those go after.
  m_LayerStack.Clear();
  JobSystem::Shutdown(); // (what's still running finishes: it holds only its own copies)
  Network::Shutdown();
  XR::Shutdown(); // (the headset let go of before the renderer it drew with)
  Database::CloseAll();

  Renderer::Shutdown();
  AudioEngine::Shutdown();

  ScriptEngine::GetMutable().Shutdown();
  Physics::Get().Stop();
  PhysicsBackends::Shutdown();

  s_Instance = nullptr;

  g_ApplicationRunning = false;
}

void Application::Run() {
  CE_PROFILE_FUNCTION();
  m_Running = true;
  while (m_Running) {
    CE_PROFILE_FRAME(); // (the update's --profile-frames)
    float time = Time::GetTime();
    Time deltaTime = time - m_LastFrameTime;
    m_LastFrameTime = time;

    Input::UpdateCursor(); // (the lock's mode, and this frame's mouse movement)
    Input::PublishTyping(); // (what was typed since the last frame)
    Input::PublishPointer(); // (the wheel, and the cursor shape scripts asked for)
    AudioEngine::Update(); // (mixer changes; finished one-shots)
    if (!m_Minimized) {
      for (Layer *layer : m_LayerStack)
        layer->OnUpdate(deltaTime);
      ExternalRendering::ExecuteQueued(); // (what scripts asked to render this frame)
    }

    if (m_ImGuiLayer) {
      m_ImGuiLayer->Begin();
      for (Layer *layer : m_LayerStack)
        layer->OnImGuiDraw();
      m_ImGuiLayer->End();
    }

    m_Window.OnUpdate();

    ExecuteMainThreadQueue();
    if (!m_Minimized) // (minimized, nothing updates: a headset still on keeps its session)
      XR::EndOfFrame();
    ++m_FrameCount;
    if (s_StopRequested) {
      CE_API_INFO("Stopping (signal)");
      m_Running = false;
    }
    // A frame rate the game asked for: the rest of the frame's time slept away.
    if (m_TargetFrameRate > 0) {
      const float frameEnd = time + 1.0f / (float)m_TargetFrameRate;
      while (Time::GetTime() < frameEnd - 0.002f)
        std::this_thread::sleep_for(std::chrono::microseconds(500));
    }
  }
}

void Application::OnEvent(Event &e) {
  CE_PROFILE_FUNCTION();
  EventDispatcher dispatcher(e);
  dispatcher.Dispatch<WindowCloseEvent>(
      BIND_EVENT_FN(Application::OnWindowClose));
  dispatcher.Dispatch<WindowResizeEvent>(
      BIND_EVENT_FN(Application::OnWindowResize));

  // The loading screen keeps polling events so the window stays responsive; none of them may
  // reach the editor half-way through a load.
  if (LoadingScreen::IsActive())
    return;

  // Typing, for scripts (Input::GetTypedText) — not what goes into the editor's own fields.
  if (!ImGui::GetCurrentContext() || !ImGui::GetIO().WantTextInput) {
    if (e.GetEventType() == EventType::KeyTyped)
      Input::AddTyped((uint32_t)static_cast<KeyTypedEvent &>(e).GetKeyCode());
    else if (e.GetEventType() == EventType::KeyPressed)
      Input::AddTypedKey(static_cast<KeyPressedEvent &>(e).GetKeyCode());
  }

  // The wheel, for the game's UI and scripts (Input::GetMouseWheel): taken before the layers,
  // since the editor's panels (the game view is one) mark it handled.
  if (e.GetEventType() == EventType::MouseScrolled) {
    auto &scrolled = static_cast<MouseScrolledEvent &>(e);
    Input::AddWheel(scrolled.GetXOffset(), scrolled.GetYOffset());
  }

  for (auto it = m_LayerStack.rbegin(); it != m_LayerStack.rend(); ++it) {
    if (e.Handled)
      break;
    (*it)->OnEvent(e);
  }
}

void Application::PushLayer(Layer *layer) {
  CE_PROFILE_FUNCTION();
  m_LayerStack.PushLayer(layer);
  layer->OnAttach();
}

void Application::PushOverlay(Layer *layer) {
  CE_PROFILE_FUNCTION();
  m_LayerStack.PushLayer(layer);
  layer->OnAttach();
}

// Scene changes that replace the open scene go through Layer::RequestSceneChange, so a layer that
// tracks unsaved work (the editor) can prompt first. The default implementation runs the action
// immediately.
void Application::CreateNewSampleScene(const std::filesystem::path &loadPath) {
  CE_PROFILE_FUNCTION();
  for (auto *layer : m_LayerStack) {
    layer->RequestSceneChange([layer, loadPath] { layer->NewSampleScene(loadPath); });
  }
}

void Application::CreateNewEmptyScene(const std::filesystem::path &loadPath) {
  CE_PROFILE_FUNCTION();
  for (auto *layer : m_LayerStack) {
    layer->RequestSceneChange([layer, loadPath] { layer->NewEmptyScene(loadPath); });
  }
}

void Application::OpenSceneFromHandle(const AssetHandle &handle) {
  CE_PROFILE_FUNCTION();
  for (auto *layer : m_LayerStack) {
    layer->RequestSceneChange([layer, handle] { layer->OpenScene(handle); });
  }
}

// Not gated: this is used to recover after the open scene was deleted.
void Application::OpenPreviousScene() {
  CE_PROFILE_FUNCTION();
  for (auto *layer : m_LayerStack) {
    layer->OpenPreviousScene();
  }
}

void Application::PopLayer(Layer *layer) {
  CE_PROFILE_FUNCTION();
  layer->OnDetach();
  m_LayerStack.PopLayer(layer);
}

void Application::PopOverlay(Layer *layer) {
  CE_PROFILE_FUNCTION();
  layer->OnDetach();
  m_LayerStack.PopLayer(layer);
}

void Application::SubmitToMainThread(const std::function<void()> &function) {
  CE_PROFILE_FUNCTION();
  std::scoped_lock<std::mutex> lock(m_MainThreadQueueMutex);
  m_MainThreadQueue.emplace_back(function);
}

void Application::RequestRestart(std::vector<std::string> args) {
  CE_PROFILE_FUNCTION();
  for (auto *layer : m_LayerStack)
    layer->RequestSceneChange([args] { Application::Get().Restart(args); });
}

void Application::Restart(std::vector<std::string> args) {
  CE_PROFILE_FUNCTION();
  s_RestartArgs = std::move(args);
  m_Running = false;
}

void Application::RelaunchIfRequested(int argc, char **argv, const std::vector<char *> &appArgs) {
  CE_PROFILE_FUNCTION();
  if (!s_RestartArgs || argc < 1)
    return;
  // argv[0], then the options this launch took for itself (anything the app didn't get: the
  // profiler's), minus --renderer, then the app's new arguments.
  std::vector<std::string> args{argv[0]};
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    if (arg == "--renderer") {
      ++i; // and its value
      continue;
    }
    if (arg.starts_with("--renderer="))
      continue;
    if (std::find(appArgs.begin(), appArgs.end(), argv[i]) == appArgs.end())
      args.emplace_back(arg);
  }
  for (const std::string &arg : *s_RestartArgs)
    args.push_back(arg);
  s_RestartArgs.reset();

  std::vector<char *> execArgs;
  for (std::string &arg : args)
    execArgs.push_back(arg.data());
  execArgs.push_back(nullptr);

  CE_API_INFO("Restarting...");
  spdlog::shutdown(); // (flushes the logs: exec doesn't run destructors)
#if defined(_WIN32)
  _execv(argv[0], execArgs.data());
#else
  // /proc/self/exe: this executable even if argv[0] was a relative path or a symlink.
  execv("/proc/self/exe", execArgs.data());
  execv(argv[0], execArgs.data());
#endif
  std::fprintf(stderr, "CatEngine: restart failed (%s); start it again by hand\n", std::strerror(errno));
}

bool Application::OnWindowClose(WindowCloseEvent &e) {
  CE_PROFILE_FUNCTION();
  m_Running = false;
  return true;
}

bool Application::OnWindowResize(WindowResizeEvent &e) {
  CE_PROFILE_FUNCTION();
  if (e.GetWidth() == 0 || e.GetHeight() == 0) {
    m_Minimized = true;
    return false;
  }

  m_Minimized = false;

  return false;
}

void Application::ExecuteMainThreadQueue() {
  CE_PROFILE_FUNCTION();
  std::vector<std::function<void()>> copy;
  {
    std::scoped_lock<std::mutex> lock(m_MainThreadQueueMutex);
    copy = std::move(m_MainThreadQueue);
    m_MainThreadQueue.clear();
  }

  for (auto &function : copy)
    function();
}

} // namespace CatEngine
