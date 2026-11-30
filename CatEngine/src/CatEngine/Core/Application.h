#pragma once

#include "Window.h"

#include "CatEngine/Event/ApplicationEvent.h"
#include "CatEngine/Event/Event.h"
#include "CatEngine/ImGui/ImGuiLayer.h"
#include "CatEngine/Layer/Layer.h"
#include "CatEngine/Layer/LayerStack.h"
#include "CatEngine/Scripting/ScriptEngine.h"

namespace CatEngine {

struct ApplicationCommandLineArgs {
public:
  const char *operator[](int index) const {
    CE_API_ASSERT(index < Count, "");
    return Args[index];
  }

public:
  int Count = 0;
  char **Args = nullptr;
};

struct ApplicationSpecification {
  std::string Name = "CatEngine";
  std::string WorkingDirectory;
  ApplicationCommandLineArgs CommandlineArgs;
};

class Application {
  friend class ScriptEngine;

public:
  Application(const ApplicationSpecification &spec);
  ~Application();

  void Run();
  void OnEvent(Event &e);

  void PushLayer(Layer *layer);
  void PushOverlay(Layer *overlay);

  void CreateNewSampleScene(const std::filesystem::path &loadPath);
  void CreateNewEmptyScene(const std::filesystem::path &loadPath);

  void OpenSceneFromHandle(const AssetHandle &handle);
  void OpenPreviousScene();

  void PopLayer(Layer *layer);
  void PopOverlay(Layer *overlay);

  static Application &Get() { return *s_Instance; }
  Window &GetWindow() { return m_Window; }
  void SubmitToMainThread(const std::function<void()> &function);

  const std::filesystem::path &GetMainPath() const {
    return m_CatEngineFilesPath;
  }

  const ApplicationSpecification &GetSpecification() const {
    return m_Specification;
  }

  void Close() { m_Running = false; }

private:
  bool OnWindowClose(WindowCloseEvent &e);
  bool OnWindowResize(WindowResizeEvent &e);
  void ExecuteMainThreadQueue();

private:
  ApplicationSpecification m_Specification;

  bool m_Running = false;
  bool m_Minimized = false;

  Window m_Window;
  float m_LastFrameTime = 0.0f;

  ImGuiLayer *m_ImGuiLayer;
  LayerStack m_LayerStack;

  ScriptEngine m_ScriptEngine;

  std::vector<std::function<void()>> m_MainThreadQueue;
  std::mutex m_MainThreadQueueMutex;

  static inline Application *s_Instance = nullptr;

  std::filesystem::path m_CatEngineFilesPath;
};

Application *CreateApplication(const ApplicationCommandLineArgs &args);

} // namespace CatEngine
