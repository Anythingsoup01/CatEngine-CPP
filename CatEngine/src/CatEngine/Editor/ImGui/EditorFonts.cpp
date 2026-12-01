#include "cepch.h" // IWYU pragma: keep

#include "EditorFonts.h"

#include "CatEngine/Core/Application.h"
#include "CatEngine/Editor/EditorPreferences.h"

#include <imgui.h>
#include <yaml-cpp/yaml.h>

namespace CatEngine {

namespace {

struct State {
  EditorFonts::Resolved Slots[(int)EditorFontSlot::Count];
  ImFont *GlobalFont = nullptr;
  float GlobalSize = EditorFonts::kDefaultSize;
  std::unordered_map<std::string, ImFont *> Loaded; // by path; ImGui keeps every font added
  std::unordered_set<std::string> Failed;           // not retried every apply
  std::string Error;
  bool Initialized = false;
};

EditorFontSettings &Prefs() { CE_PROFILE_FUNCTION(); return EditorPreferences::Get().Fonts; }

State &S() {
  CE_PROFILE_FUNCTION();
  static State s_State;
  return s_State;
}

} // namespace

const char *EditorFonts::SlotName(EditorFontSlot slot) {
  CE_PROFILE_FUNCTION();
  switch (slot) {
  case EditorFontSlot::EditorUI:     return "Editor UI";
  case EditorFontSlot::CodeEditor:   return "Code Editor";
  case EditorFontSlot::ShaderEditor: return "Shader Editor";
  default:                           return "";
  }
}

std::filesystem::path EditorFonts::EngineDefaultPath(EditorFontSlot slot) {
  CE_PROFILE_FUNCTION();
  const std::filesystem::path fonts = Application::Get().GetMainPath() / "Resources/Fonts";
  return slot == EditorFontSlot::EditorUI ? fonts / "OpenSans-Regular.ttf" : fonts / "JetBrainsMono-Regular.ttf";
}

ImFont *EditorFonts::Load(const std::filesystem::path &path) {
  CE_PROFILE_FUNCTION();
  State &s = S();
  const std::string key = path.string();
  if (auto it = s.Loaded.find(key); it != s.Loaded.end())
    return it->second;
  if (s.Failed.contains(key))
    return nullptr;

  std::error_code ec;
  if (!std::filesystem::is_regular_file(path, ec)) {
    s.Error = "Font not found: " + key;
    CE_API_WARN("{}", s.Error);
    s.Failed.insert(key);
    return nullptr;
  }
  ImFontConfig config;
  config.PixelSnapH = true; // whole-pixel glyph positions: sharper small text
  // ImGui 1.92 rasterises glyphs on demand at any size, so one load serves every size.
  ImFont *font = ImGui::GetIO().Fonts->AddFontFromFileTTF(key.c_str(), kDefaultSize, &config);
  if (!font) {
    s.Error = "Couldn't load the font " + key;
    CE_API_WARN("{}", s.Error);
    s.Failed.insert(key);
    return nullptr;
  }
  s.Loaded[key] = font;
  return font;
}

void EditorFonts::Init() {
  CE_PROFILE_FUNCTION();
  State &s = S();
  // The engine's fonts first: every slot can always fall back to them.
  ImFont *ui = Load(EngineDefaultPath(EditorFontSlot::EditorUI));
  Load(EngineDefaultPath(EditorFontSlot::CodeEditor));
  if (!ui) // not even Open Sans: ImGui's built-in font
    s.Loaded[EngineDefaultPath(EditorFontSlot::EditorUI).string()] = ImGui::GetIO().Fonts->AddFontDefault();
  s.Initialized = true;
  LoadSettings();
  Apply();
}

void EditorFonts::Apply() {
  CE_PROFILE_FUNCTION();
  State &s = S();
  // The engine's font for a slot; if that file is gone, the UI one (or ImGui's built-in, which
  // Init stored under the UI font's path when Open Sans was missing).
  auto engineFont = [&](EditorFontSlot slot) -> ImFont * {
    if (ImFont *f = Load(EngineDefaultPath(slot)))
      return f;
    if (ImFont *f = Load(EngineDefaultPath(EditorFontSlot::EditorUI)))
      return f;
    return ImGui::GetIO().Fonts->Fonts.empty() ? nullptr : ImGui::GetIO().Fonts->Fonts[0];
  };

  // Global: its own choice, or nothing (each slot then uses the engine's font for it).
  s.GlobalFont = Prefs().Global.Path.empty() ? nullptr : Load(Prefs().Global.Path);
  s.GlobalSize = Prefs().Global.Size > 0.0f ? Prefs().Global.Size : kDefaultSize;

  for (int i = 0; i < (int)EditorFontSlot::Count; ++i) {
    const auto slot = (EditorFontSlot)i;
    const FontChoice &choice = Prefs()[slot];
    Resolved r;
    r.Size = choice.Size > 0.0f ? choice.Size : s.GlobalSize;
    if (!choice.Path.empty() && (r.Font = Load(choice.Path))) {
      r.Path = choice.Path;
      r.Source = Resolved::From::Slot;
    } else if (s.GlobalFont) {
      r.Font = s.GlobalFont;
      r.Path = Prefs().Global.Path;
      r.Source = Resolved::From::Global;
    } else {
      r.Font = engineFont(slot);
      r.Path = EngineDefaultPath(slot);
      r.Source = Resolved::From::Engine;
    }
    s.Slots[i] = r;
  }

  const Resolved &ui = s.Slots[(int)EditorFontSlot::EditorUI];
  ImGui::GetIO().FontDefault = ui.Font;
  ImGui::GetStyle().FontSizeBase = ui.Size;
}

const EditorFontSettings &EditorFonts::GetSettings() { CE_PROFILE_FUNCTION(); return Prefs(); }

void EditorFonts::SetSettings(const EditorFontSettings &settings) {
  CE_PROFILE_FUNCTION();
  State &s = S();
  if (settings == Prefs())
    return;
  Prefs() = settings;
  s.Error.clear();
  SaveSettings();
  // Adding fonts and changing the default font is for between frames.
  Application::Get().SubmitToMainThread([] { Apply(); });
}

void EditorFonts::Push(EditorFontSlot slot) {
  CE_PROFILE_FUNCTION();
  const Resolved &r = Get(slot);
  ImGui::PushFont(r.Font, r.Size);
}

void EditorFonts::Pop() { CE_PROFILE_FUNCTION(); ImGui::PopFont(); }

const EditorFonts::Resolved &EditorFonts::Get(EditorFontSlot slot) { CE_PROFILE_FUNCTION(); return S().Slots[(int)slot]; }
ImFont *EditorFonts::GetGlobalFont() {
  CE_PROFILE_FUNCTION();
  return S().GlobalFont ? S().GlobalFont : Get(EditorFontSlot::EditorUI).Font;
}
float EditorFonts::GetGlobalSize() { CE_PROFILE_FUNCTION(); return S().GlobalSize; }
const std::string &EditorFonts::GetError() { CE_PROFILE_FUNCTION(); return S().Error; }

void EditorFonts::SaveSettings() { CE_PROFILE_FUNCTION(); EditorPreferences::Save(); }

void EditorFonts::LoadSettings() { CE_PROFILE_FUNCTION(); EditorPreferences::Load(); }

const std::vector<EditorFonts::InstalledFont> &EditorFonts::GetInstalledFonts() {
  CE_PROFILE_FUNCTION();
  static std::vector<InstalledFont> s_Fonts;
  static bool s_Scanned = false;
  if (s_Scanned)
    return s_Fonts;
  s_Scanned = true;

  std::vector<std::filesystem::path> roots = {Application::Get().GetMainPath() / "Resources/Fonts"};
#if defined(_WIN32)
  roots.push_back("C:/Windows/Fonts");
  if (const char *local = std::getenv("LOCALAPPDATA"))
    roots.push_back(std::filesystem::path(local) / "Microsoft/Windows/Fonts");
#elif defined(__APPLE__)
  roots.push_back("/System/Library/Fonts");
  roots.push_back("/Library/Fonts");
  if (const char *home = std::getenv("HOME"))
    roots.push_back(std::filesystem::path(home) / "Library/Fonts");
#else
  roots.push_back("/usr/share/fonts");
  roots.push_back("/usr/local/share/fonts");
  if (const char *home = std::getenv("HOME")) {
    roots.push_back(std::filesystem::path(home) / ".local/share/fonts");
    roots.push_back(std::filesystem::path(home) / ".fonts");
  }
#endif
  std::unordered_set<std::string> seen;
  constexpr size_t kLimit = 20000;
  for (const auto &root : roots) {
    std::error_code ec;
    for (auto it = std::filesystem::recursive_directory_iterator(root, std::filesystem::directory_options::skip_permission_denied, ec);
         !ec && it != std::filesystem::recursive_directory_iterator() && s_Fonts.size() < kLimit; it.increment(ec)) {
      if (!it->is_regular_file(ec))
        continue;
      std::string ext = it->path().extension().string();
      for (char &c : ext)
        c = (char)std::tolower((unsigned char)c);
      if (ext != ".ttf" && ext != ".otf") // (collections, .ttc, need a face index)
        continue;
      if (!seen.insert(it->path().string()).second)
        continue;
      s_Fonts.push_back({it->path().stem().string(), it->path()});
    }
  }
  std::sort(s_Fonts.begin(), s_Fonts.end(), [](const InstalledFont &a, const InstalledFont &b) {
    return a.Name == b.Name ? a.Path < b.Path : a.Name < b.Name;
  });
  return s_Fonts;
}

} // namespace CatEngine
