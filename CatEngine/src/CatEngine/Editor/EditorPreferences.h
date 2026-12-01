#pragma once

#include "CatEngine/Editor/CodeEditor/CodeEditorSettings.h"
#include "CatEngine/Editor/ImGui/EditorFonts.h"

#include <optional>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// The user's editor preferences, the same in every project: EditorPreferences.yaml next to
// EditorLayout.yaml (Settings > Editor). Fonts (applied through EditorFonts) and the code
// editors' keys (Vim...).
// ---------------------------------------------------------------------------------------------
struct EditorPreferencesData {
  EditorFontSettings Fonts;
  // The editor style chosen before it became a project setting (Settings > Code Editor):
  // what a project that hasn't chosen one starts with.
  std::optional<CodeEditorSettings> LegacyCodeEditorStyle;
};

class EditorPreferences {
public:
  static EditorPreferencesData &Get();
  static void Load(); // missing keys keep their defaults
  static void Save();
};

} // namespace CatEngine
