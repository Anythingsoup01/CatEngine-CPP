#pragma once

#include "CatEngine/Editor/EditorPanel.h"
#include "CatEngine/Editor/ImGui/EditorFonts.h"

#include <string>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// Settings (Edit > Settings...): a page list on the left, the page on the right.
//   Project (saved in the .catproj, applied at once):
//     Code Editor       style (Generic: VS Code / Advanced: LazyVim), tab size, auto-indent...
//     Scene View        gizmos for every object
//     Graphics          the renderer (Vulkan / OpenGL); applies on restart ("Restart Now")
//     Language Servers  on/off, and each server's status
//   Editor (yours, every project; EditorPreferences.yaml):
//     Fonts             a Global font, and Editor UI / Code Editor / Shader Editor fonts that
//                       follow it unless set
// ---------------------------------------------------------------------------------------------
class SettingsPanel : public EditorPanel {
public:
  void OnImGuiRender(bool &isOpen) override;
  void SaveState(YAML::Emitter &out) const override;
  void LoadState(const YAML::Node &state) override;

  static void Open();

private:
  // (Saved by number in the layout: new pages go at the end.)
  enum class Page { CodeEditor, SceneView, LanguageServers, Fonts, Graphics, Count };
  void DrawCodeEditorPage();
  void DrawSceneViewPage();
  void DrawGraphicsPage();
  void DrawLanguageServersPage();
  void DrawFontsPage();
  // One font row; returns true when the choice changed.
  bool FontRow(const char *label, FontChoice &choice, const char *defaultLabel, ImFont *previewFont,
               float previewSize, const char *previewText, const char *id);

private:
  Page m_Page = Page::CodeEditor;
  std::string m_FontSearch;
  bool m_FocusFontSearch = false;
};

} // namespace CatEngine
