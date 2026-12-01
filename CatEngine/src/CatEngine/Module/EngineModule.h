#pragma once

#include "CatEngine/Core/TimeStep.h"

// ---------------------------------------------------------------------------------------------
// EngineModule: an optional feature built as its own shared library (see the CatModules repo).
// CatEngine loads the enabled ones when the editor starts (ModuleManager; Modules.ini says
// which), so turning one on or off takes a restart, not a rebuild.
//
// A module implements this and declares it once:
//
//   class CodeEditorModule : public CatEngine::EngineModule {
//     void OnLoad() override { PanelManager::Get().AddPanel<SourcesPanel>("SourcesPanel", false); ... }
//   };
//   CE_DECLARE_MODULE(CodeEditorModule)
//
// It reaches the editor through the engine's own API (PanelManager, AssetManager...) and hooks
// in where the core offers it: EditorExtensions (asset and file openers, settings pages...).
// ---------------------------------------------------------------------------------------------
namespace CatEngine {

class EngineModule {
public:
  virtual ~EngineModule() = default;

  // After the editor's own panels exist and before their saved layout is restored: add panels
  // and register hooks here.
  virtual void OnLoad() {}
  // Every editor frame, before anything draws.
  virtual void OnUpdate(Time deltaTime) { (void)deltaTime; }
  // When the editor closes, after the panels saved their state. (The library itself stays
  // loaded until the process ends: its panels may still be destroyed after this.)
  virtual void OnUnload() {}
};

} // namespace CatEngine

// Bumped when EngineModule (or what modules rely on) changes incompatibly: a module built for
// another version isn't loaded.
#define CE_MODULE_ABI_VERSION 1

#if defined(_WIN32)
#define CE_MODULE_EXPORT extern "C" __declspec(dllexport)
#else
#define CE_MODULE_EXPORT extern "C" __attribute__((visibility("default")))
#endif

#define CE_DECLARE_MODULE(ModuleClass)                                                                                 \
  CE_MODULE_EXPORT ::CatEngine::EngineModule *CatEngine_CreateModule() { return new ModuleClass(); }                 \
  CE_MODULE_EXPORT int CatEngine_ModuleABI() { return CE_MODULE_ABI_VERSION; }
