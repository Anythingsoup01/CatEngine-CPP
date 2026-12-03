#pragma once

#include "CatScriptCore/InternalCalls/InternalCalls.h"
#include "CatScriptCore/Types/Vector.h"

#include <cstdint>
#include <string>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// The game as a program: quitting it, its window, time and frame rate.
//
//   if (Input::KeyPressed(KeyCode::Escape)) Application::Quit();
//
// In the editor, Quit stops Play, and the window functions leave the editor's window alone.
// ---------------------------------------------------------------------------------------------
class Application {
public:
  // Closes the game (at the end of this frame); in the editor, stops Play.
  static void Quit() {
    if (Application_Quit)
      Application_Quit();
  }
  static void Exit() { Quit(); }

  static bool IsEditor() { return Application_IsEditor && Application_IsEditor(); }
  static bool IsPlaying() { return Application_IsPlaying && Application_IsPlaying(); }
  // No window, screen or UI: a dedicated server (CatRuntime --headless or --server-config).
  // Skip what only a player sees there (UI, effects, sound). (API 15)
  static bool IsHeadless() { return Application_IsHeadless && Application_IsHeadless(); }
  static std::string GetProductName() {
    const char *name = Application_GetProductName ? Application_GetProductName() : nullptr;
    return name ? std::string(name) : std::string();
  }
  // The project's Assets folder, absolute ("" before API 7). A package's own files are under
  // Packages/<Name> there.
  // Where the game keeps what it writes between runs (API 19): <data home>/CatEngine/<game>/, or a
  // dedicated server's DataFolder. Made when asked for.
  static std::string GetDataPath() {
    const char *path = Application_GetDataPath ? Application_GetDataPath() : nullptr;
    return path ? std::string(path) : std::string();
  }
  static std::string GetAssetsPath() {
    const char *path = Application_GetAssetsPath ? Application_GetAssetsPath() : nullptr;
    return path ? std::string(path) : std::string();
  }
  // What the project chose for a package's setting (Settings > <package>, declared in its
  // package.yaml), else the package's default, else `fallback` (an engine before API 7, or a
  // setting the package doesn't declare).
  static std::string GetPackageSetting(const std::string &package, const std::string &name, const std::string &fallback = "") {
    const char *value = Application_GetPackageSetting ? Application_GetPackageSetting(package.c_str(), name.c_str()) : nullptr;
    return value ? std::string(value) : fallback;
  }

  // On Android: the app's Java VM (a JavaVM *) and its activity (a jobject), which libraries that
  // talk to Java need (OpenXR's loader: XrLoaderInitInfoAndroidKHR). False elsewhere, or before
  // API 13.
  static bool GetAndroidContext(void *&javaVM, void *&activity) {
    javaVM = activity = nullptr;
    return Application_GetAndroidContext && Application_GetAndroidContext(&javaVM, &activity);
  }

  // ---- The screen ----
  // What the game draws into, in pixels (the window; in the editor, the game view).
  static Vector2 GetScreenSize() {
    Vector2 size(0.0f, 0.0f);
    if (Application_GetScreenSize)
      Application_GetScreenSize(&size);
    return size;
  }
  static float GetScreenWidth() { return GetScreenSize().X; }
  static float GetScreenHeight() { return GetScreenSize().Y; }
  static void SetFullscreen(bool fullscreen) {
    if (Application_SetFullscreen)
      Application_SetFullscreen(fullscreen);
  }
  static bool IsFullscreen() { return Application_IsFullscreen && Application_IsFullscreen(); }
  static void SetTitle(const std::string &title) {
    if (Application_SetTitle)
      Application_SetTitle(title.c_str());
  }

  // ---- Time ----
  static float GetTime() { return Application_GetTime ? Application_GetTime() : 0.0f; } // seconds since it started
  static int64_t GetFrameCount() { return Application_GetFrameCount ? Application_GetFrameCount() : 0; }
  // Frames a second at most (0: no limit).
  static void SetTargetFrameRate(int framesPerSecond) {
    if (Application_SetTargetFrameRate)
      Application_SetTargetFrameRate(framesPerSecond);
  }
  static int GetTargetFrameRate() { return Application_GetTargetFrameRate ? Application_GetTargetFrameRate() : 0; }

  // A web page (http, https), an email (mailto) or a file (file://), in what the system opens it with.
  static void OpenURL(const std::string &url) {
    if (Application_OpenURL)
      Application_OpenURL(url.c_str());
  }
};

} // namespace CatEngine
