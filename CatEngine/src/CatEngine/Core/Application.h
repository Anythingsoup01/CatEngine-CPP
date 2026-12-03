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
  // The window (the editor's default; a game's from its project's Player settings).
  uint32_t WindowWidth = 1280, WindowHeight = 720;
  bool Fullscreen = false;
  bool VSync = false;
  bool IsEditor = false; // the editor (Play) rather than a game of its own
  // No window, no GPU, no UI (a dedicated server): the game runs on the null renderer, as fast
  // as HeadlessFrameRate allows, until it's closed (Ctrl+C, SIGTERM, a script's Quit).
  bool Headless = false;
  int HeadlessFrameRate = 60;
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

  // ---- For the game (scripts' Application) ----
  // The game asks to quit: whatever runs it decides how (the editor stops Play; a player closes).
  void RequestQuit() {
    if (m_QuitHandler)
      m_QuitHandler();
    else
      Close();
  }
  void SetQuitHandler(std::function<void()> handler) { m_QuitHandler = std::move(handler); }
  bool IsEditor() const { return m_Specification.IsEditor; }
  bool IsHeadless() const { return m_Specification.Headless; }
  bool HasWindow() const { return !m_Specification.Headless; }
  // Frames a second at most (0: as fast as it can, or the display's with VSync).
  void SetTargetFrameRate(int framesPerSecond) { m_TargetFrameRate = std::max(0, framesPerSecond); }
  int GetTargetFrameRate() const { return m_TargetFrameRate; }
  uint64_t GetFrameCount() const { return m_FrameCount; }

  // Closes the app and starts it again, with `args` as its arguments (the editor: the project
  // file), for settings that only apply at start-up, like the renderer. RequestRestart asks the
  // layers first, so the editor can offer to save unsaved changes (cancelling keeps it running).
  void RequestRestart(std::vector<std::string> args);
  void Restart(std::vector<std::string> args);
  // Called by Main once the app is gone: if a restart was asked for, replaces this process with
  // a new one (the launch's own options are kept: the profiler's; not --renderer, so the
  // project's choice applies). Returns only if there's nothing to do or it failed.
  static void RelaunchIfRequested(int argc, char **argv, const std::vector<char *> &appArgs);

private:
  bool OnWindowClose(WindowCloseEvent &e);
  bool OnWindowResize(WindowResizeEvent &e);
  void ExecuteMainThreadQueue();

private:
  ApplicationSpecification m_Specification;

  bool m_Running = false;
  std::function<void()> m_QuitHandler;
  int m_TargetFrameRate = 0;
  uint64_t m_FrameCount = 0;
  bool m_Minimized = false;

  Window m_Window;
  float m_LastFrameTime = 0.0f;

  ImGuiLayer *m_ImGuiLayer = nullptr; // (none when headless)
  LayerStack m_LayerStack;

  ScriptEngine m_ScriptEngine;

  std::vector<std::function<void()>> m_MainThreadQueue;
  std::mutex m_MainThreadQueueMutex;

  static inline Application *s_Instance = nullptr;
  static inline std::optional<std::vector<std::string>> s_RestartArgs;

  std::filesystem::path m_CatEngineFilesPath;
};

Application *CreateApplication(const ApplicationCommandLineArgs &args);

} // namespace CatEngine
