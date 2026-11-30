#pragma once

namespace CatEngine {

// A full-window loading screen with a progress bar, for work that blocks the main thread
// (opening a project, loading a scene). It draws its own frames while the work runs:
//
//   LoadingScreen::Scope loading("Opening " + name);   // shows it (scopes nest)
//   LoadingScreen::Status("Rebaking " + fontName);      // what's happening now
//   LoadingScreen::Progress(i, count, "Loading " + entityName);  // with a real percentage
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
  // A determinate step: done of total, with what's being done.
  static void Progress(size_t done, size_t total, const std::string &text);

  static bool IsActive();

private:
  static void RenderIfDue(bool force);
  static void Render();
};

} // namespace CatEngine
