#pragma once

namespace CatEngine {

// A full-window loading screen with a progress bar, for work that blocks the main thread
// (opening a project, loading a scene). It draws its own frames while the work runs:
//
//   LoadingScreen::Scope loading("Opening " + name);   // shows it (scopes nest)
//   LoadingScreen::SetPlan(steps);                      // everything that will be done, counted first
//   LoadingScreen::Step("Rebaking " + fontName);        // one step done: the bar moves
//   LoadingScreen::Status("...");                       // just the text
//
// The plan belongs to the outermost scope: work started inside it (a scene loaded while a
// project opens) checks HasPlan() and only steps, since it was counted already.
//
// Status/Progress do nothing when no scope is open, so code that also runs during normal
// editing (font baking, scene deserialization) can report unconditionally.
class LoadingScreen {
public:
  // Begin/End as an object: the screen goes away even if the work throws.
  class Scope {
  public:
    explicit Scope(const std::string &title) { Begin(title); }
    ~Scope() { End(); }

    Scope(const Scope &) = delete;
    Scope &operator=(const Scope &) = delete;
  };

  static void Begin(const std::string &title);
  static void End();

  // Text under the bar; the bar keeps its progress (or animates if there's none).
  static void Status(const std::string &text);
  // The whole job's size in steps (replacing any earlier plan); `done` already finished.
  static void SetPlan(size_t total, size_t done = 0);
  static bool HasPlan();
  // One planned step, with what it is. Without a plan it only sets the text.
  static void Step(const std::string &text);
  // Done of total for work that wasn't planned (ignored while a plan is running).
  static void Progress(size_t done, size_t total, const std::string &text);

  static bool IsActive();

private:
  static void RenderIfDue(bool force);
  static void Render();

public:
  // Releases its ImGui context (and the renderer backend's objects for it).
  static void Shutdown();
};

} // namespace CatEngine
