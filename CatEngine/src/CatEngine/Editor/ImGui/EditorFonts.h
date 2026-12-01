#pragma once

#include <filesystem>
#include <string>
#include <vector>

struct ImFont;

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// The editor's fonts, a user preference (all projects): EditorPreferences.yaml next to
// EditorLayout.yaml.
//
// Three uses (slots): the editor's UI, the code editors (Sources), the Shader Editor's code. Each
// is a font file and a size, or "default": then it follows the Global choice, and if that's
// default too, the engine's own font for that use (Open Sans for the UI, JetBrains Mono for
// code). The engine's fonts are always loaded first, so a custom font that's missing or broken
// falls back to them.
// ---------------------------------------------------------------------------------------------
struct FontChoice {
  std::filesystem::path Path; // empty: default
  float Size = 0.0f;          // 0: default

  bool IsDefault() const { return Path.empty() && Size <= 0.0f; }
  bool operator==(const FontChoice &) const = default;
};

enum class EditorFontSlot { EditorUI = 0, CodeEditor, ShaderEditor, Count };

struct EditorFontSettings {
  FontChoice Global;
  FontChoice Slots[(int)EditorFontSlot::Count];

  FontChoice &operator[](EditorFontSlot slot) { return Slots[(int)slot]; }
  const FontChoice &operator[](EditorFontSlot slot) const { return Slots[(int)slot]; }
  bool operator==(const EditorFontSettings &other) const {
    if (!(Global == other.Global))
      return false;
    for (int i = 0; i < (int)EditorFontSlot::Count; ++i)
      if (!(Slots[i] == other.Slots[i]))
        return false;
    return true;
  }
};

class EditorFonts {
public:
  static constexpr float kDefaultSize = 16.0f;
  static constexpr float kMinSize = 8.0f, kMaxSize = 48.0f;

  // Loads the engine's fonts, then the user's choices. Before the first frame.
  static void Init();

  static const EditorFontSettings &GetSettings();
  // Saves them and applies them between frames (fonts can't change mid-frame).
  static void SetSettings(const EditorFontSettings &settings);

  // Draw with a slot's font (and size) until Pop.
  static void Push(EditorFontSlot slot);
  static void Pop();

  // What a slot ends up using, for the UI: its file and size, and whether that came from the
  // slot itself, Global, or the engine.
  struct Resolved {
    ImFont *Font = nullptr;
    float Size = kDefaultSize;
    std::filesystem::path Path;
    enum class From { Slot, Global, Engine } Source = From::Engine;
  };
  static const Resolved &Get(EditorFontSlot slot);
  static ImFont *GetGlobalFont();     // what Global resolves to (for its preview)
  static float GetGlobalSize();
  static const char *SlotName(EditorFontSlot slot);
  static std::filesystem::path EngineDefaultPath(EditorFontSlot slot);
  static const std::string &GetError(); // the last font that failed to load, and why

  // Fonts installed on this machine (and the engine's), for a picker. Scanned once.
  struct InstalledFont {
    std::string Name; // from the file name: "JetBrainsMono-Regular"
    std::filesystem::path Path;
  };
  static const std::vector<InstalledFont> &GetInstalledFonts();

private:
  static void Apply();
  static ImFont *Load(const std::filesystem::path &path);
  static void SaveSettings();
  static void LoadSettings();
};

} // namespace CatEngine
