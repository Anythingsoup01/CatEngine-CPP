#include "cepch.h" // IWYU pragma: keep
#include "Application.h"
#include "CatEngine/Core/LoadingScreen.h"

#include "CatEngine/Renderer/RenderAPI.h"
#include "CatEngine/Renderer/Renderer.h"

#include "CatEngine/Scripting/ScriptEngine.h"

#include "TimeStep.h"

extern bool g_ApplicationRunning;

namespace CatEngine {

Application::Application(const ApplicationSpecification &spec)
    : m_Specification(spec) {
  CE_PROFILE_FUNCTION();
  s_Instance = this;

  RenderAPI::Set(RenderAPI::API::OpenGL);

  m_CatEngineFilesPath = std::filesystem::current_path();

  m_Window.Init(WindowProps(spec.Name, 1280, 720));
  m_Window.SetVSync(false);
  m_Window.SetEventCallback(BIND_EVENT_FN(Application::OnEvent));

  Renderer::Init();

  m_ImGuiLayer = new ImGuiLayer();
  PushOverlay(m_ImGuiLayer);
}

Application::~Application() {
  CE_PROFILE_FUNCTION();

  Renderer::Shutdown();

  ScriptEngine::GetMutable().Shutdown();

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

    if (!m_Minimized) {
      for (Layer *layer : m_LayerStack)
        layer->OnUpdate(deltaTime);
    }

    m_ImGuiLayer->Begin();
    for (Layer *layer : m_LayerStack)
      layer->OnImGuiDraw();
    m_ImGuiLayer->End();

    m_Window.OnUpdate();

    ExecuteMainThreadQueue();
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
  for (auto *layer : m_LayerStack) {
    layer->RequestSceneChange([layer, loadPath] { layer->NewSampleScene(loadPath); });
  }
}

void Application::CreateNewEmptyScene(const std::filesystem::path &loadPath) {
  for (auto *layer : m_LayerStack) {
    layer->RequestSceneChange([layer, loadPath] { layer->NewEmptyScene(loadPath); });
  }
}

void Application::OpenSceneFromHandle(const AssetHandle &handle) {
  for (auto *layer : m_LayerStack) {
    layer->RequestSceneChange([layer, handle] { layer->OpenScene(handle); });
  }
}

// Not gated: this is used to recover after the open scene was deleted.
void Application::OpenPreviousScene() {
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
  std::scoped_lock<std::mutex> lock(m_MainThreadQueueMutex);
  m_MainThreadQueue.emplace_back(function);
}

bool Application::OnWindowClose(WindowCloseEvent &e) {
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
