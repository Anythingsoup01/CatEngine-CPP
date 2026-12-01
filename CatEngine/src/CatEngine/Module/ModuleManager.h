#pragma once

#include "CatEngine/Core/TimeStep.h"

#include <filesystem>
#include <string>
#include <vector>

namespace CatEngine {

class EngineModule;

// ---------------------------------------------------------------------------------------------
// ModuleManager: finds the modules that were built, and loads the enabled ones.
//
// - A built module is a shared library with a manifest beside it, <Name>.module:
//     Name=ShaderEditor / DisplayName=... / Description=... / Requires=CodeEditor / Library=...
//   in the module directory: $CE_MODULES_PATH, the build's Modules/ (baked in at build time),
//   or Modules/ beside (or one up from) the executable.
// - Modules.ini (the repo root) turns them on and off: Name=ON|OFF, missing means on. Changes
//   apply on the next start (Settings > Modules has Restart Now).
// - A module needing another loads after it, and doesn't load if it's off or missing.
// ---------------------------------------------------------------------------------------------
struct ModuleInfo {
  std::string Name;
  std::string DisplayName;
  std::string Description;
  std::vector<std::string> Requires;
  std::filesystem::path Library;
  bool Loaded = false;   // in this session
  std::string Error;     // why it didn't load, if it was meant to
};

class ModuleManager {
public:
  // Reads the manifests and loads every enabled module (dependencies first). Once per run.
  static void LoadEnabled();
  static void Update(Time deltaTime);
  static void UnloadAll();

  static const std::vector<ModuleInfo> &All(); // every module found
  static const ModuleInfo *Find(const std::string &name);
  static bool IsLoaded(const std::string &name);
  static std::vector<std::filesystem::path> SearchPaths();

  // Modules.ini: what the next start loads.
  static std::filesystem::path ConfigPath();
  static bool IsEnabledInConfig(const std::string &name);
  // Writes Name=ON|OFF, keeping the file's comments and order. Turning a module on turns on the
  // ones it needs; turning one off turns off the ones that need it. False if it can't write.
  static bool SetEnabledInConfig(const std::string &name, bool enabled);
};

} // namespace CatEngine
