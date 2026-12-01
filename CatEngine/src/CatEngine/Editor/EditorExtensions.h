#pragma once

#include "CatEngine/AssetManager/Asset.h"

#include <filesystem>
#include <functional>
#include <string>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// EditorExtensions: where modules hook into the editor, so the core never names a module.
//
//   Asset openers   "Edit a Shader asset"         -> the Shader Editor (the Inspector's Edit button)
//   File openers    "double-click a .cpp"         -> the Sources panel (else the desktop's app)
//   Settings pages  extra pages in Edit > Settings (the Code Editor's, the language servers')
//   Keyboard        "a text editor has the keyboard": the editor's own shortcuts (Ctrl+S
//                   saving the scene) step aside
//   Editing focus   "a script / shader / mesh is being edited": the scene's panels (the
//                   Inspector, the Hierarchy, the play toolbar) step aside
//
// Register from EngineModule::OnLoad. Everything is cleared when the modules unload.
// ---------------------------------------------------------------------------------------------
class EditorExtensions {
public:
  // ---- Assets ----
  // `label` is the menu item, e.g. "Open in Shader Editor".
  static void RegisterAssetOpener(AssetType type, std::string label, std::function<void(AssetHandle)> open);
  static bool CanOpenAsset(AssetType type);
  static const std::string *GetAssetOpenerLabel(AssetType type); // null if none
  static bool OpenAsset(AssetHandle handle);                      // false if nothing opens its type
  // With the type given: also for handles that aren't project assets (built-in meshes).
  static bool OpenAsset(AssetHandle handle, AssetType type);

  // ---- Files (not assets: scripts, text) ----
  struct FileOpener {
    std::string Label; // "Open in Sources"
    std::function<bool(const std::filesystem::path &)> CanOpen;
    std::function<void(const std::filesystem::path &)> Open;
  };
  static void RegisterFileOpener(FileOpener opener);
  static const FileOpener *FindFileOpener(const std::filesystem::path &path);
  // A module's opener, or the desktop's default app for it.
  static void OpenFile(const std::filesystem::path &path);

  // ---- Settings pages ----
  enum class SettingsSection { Project, Editor };
  struct SettingsPage {
    std::string Name; // shown in the list, and its saved selection
    SettingsSection Section = SettingsSection::Project;
    std::function<void()> Draw;
    std::string Tooltip;
  };
  static void RegisterSettingsPage(SettingsPage page);
  static const std::vector<SettingsPage> &GetSettingsPages();

  // ---- Keyboard ----
  // True while the module's text editing has the keyboard.
  static void RegisterKeyboardCapture(std::function<bool()> captured);
  static bool IsKeyboardCaptured();

  // ---- Editing focus ----
  // True while the module's editor is the one being worked in (its tab is showing): the
  // Inspector, Hierarchy and play toolbar aren't drawn then (not closed), and their space goes
  // to the rest of the layout until they return.
  static void RegisterEditingFocus(std::function<bool()> focused);
  static bool IsEditingFocused();

  // ---- Bookkeeping (ModuleManager) ----
  static void SetCurrentOwner(const std::string &module);
  static void Clear();
};

} // namespace CatEngine
