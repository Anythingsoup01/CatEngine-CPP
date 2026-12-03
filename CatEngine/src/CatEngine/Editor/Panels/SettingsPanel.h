#pragma once

#include "CatEngine/Packages/PackageManager.h"

#include "CatEngine/Editor/EditorPanel.h"
#include "CatEngine/Editor/ImGui/EditorFonts.h"

#include <string>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// Settings (Edit > Settings...): a page list on the left, the page on the right.
//   Project (saved in the .catproj, applied at once):
//     Scene View        gizmos for every object
//     Graphics          the renderer (Vulkan / OpenGL); applies on restart ("Restart Now")
//     XR                the headset the game is made for, the runtime's log, controller bindings
//   Editor (yours, every project; EditorPreferences.yaml):
//     Fonts             a Global font, and Editor UI / Code Editor / Shader Editor fonts that
//                       follow it unless set
//   Engine (Modules.ini):
//     Modules           which modules load (on a restart)
// Modules add pages of their own (EditorExtensions::RegisterSettingsPage): the Code Editor
// module's Code Editor and Language Servers pages.
// ---------------------------------------------------------------------------------------------
class SettingsPanel : public EditorPanel {
public:
  void OnImGuiRender(bool &isOpen) override;
  void SaveState(YAML::Emitter &out) const override;
  void LoadState(const YAML::Node &state) override;

  // Opens it (on `page`, by name, if given: "Player", "Graphics"...).
  static void Open(const std::string &page = "");

private:
  void DrawSceneViewPage();
  void DrawGraphicsPage();
  void DrawPhysicsPage();
  void DrawLayersPage();
  void DrawScenesPage();
  void DrawPlayerPage();
  void DrawXRPage();
  void DrawModulesPage();
  void DrawFontsPage();
  void DrawPackagePage(const InstalledPackage &package);
  // One font row; returns true when the choice changed.
  bool FontRow(const char *label, FontChoice &choice, const char *defaultLabel, ImFont *previewFont,
               float previewSize, const char *previewText, const char *id);

private:
  std::string m_Page = "Scene View"; // by name: modules add pages (EditorExtensions)
  static inline std::string s_RequestedPage; // (Open's, taken on the next draw)
  std::string m_FontSearch;
  bool m_FocusFontSearch = false;
  std::vector<InstalledPackage> m_Packages; // the ones with settings (re-read now and then)
  double m_PackagesReadAt = -1.0;
};

} // namespace CatEngine
