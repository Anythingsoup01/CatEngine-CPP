#include "cepch.h" // IWYU pragma: keep

#include "EditorPreferences.h"

#include "CatEngine/Core/Application.h"

#include <yaml-cpp/yaml.h>

namespace CatEngine {

namespace {

std::filesystem::path PreferencesPath() { CE_PROFILE_FUNCTION(); return Application::Get().GetMainPath() / "EditorPreferences.yaml"; }

const char *kSlotKeys[] = {"EditorUI", "CodeEditor", "ShaderEditor"};

void WriteChoice(YAML::Emitter &out, const char *key, const FontChoice &choice) {
  CE_PROFILE_FUNCTION();
  out << YAML::Key << key << YAML::Value << YAML::BeginMap;
  out << YAML::Key << "Path" << YAML::Value << choice.Path.string();
  out << YAML::Key << "Size" << YAML::Value << choice.Size;
  out << YAML::EndMap;
}

FontChoice ReadChoice(const YAML::Node &node) {
  CE_PROFILE_FUNCTION();
  FontChoice c;
  if (!node)
    return c;
  c.Path = node["Path"].as<std::string>("");
  c.Size = node["Size"].as<float>(0.0f);
  if (c.Size > 0.0f)
    c.Size = std::clamp(c.Size, EditorFonts::kMinSize, EditorFonts::kMaxSize);
  return c;
}

} // namespace

EditorPreferencesData &EditorPreferences::Get() {
  CE_PROFILE_FUNCTION();
  static EditorPreferencesData s_Data;
  return s_Data;
}

void EditorPreferences::Save() {
  CE_PROFILE_FUNCTION();
  const EditorPreferencesData &data = Get();
  YAML::Emitter out;
  out << YAML::BeginMap;
  out << YAML::Key << "Fonts" << YAML::Value << YAML::BeginMap;
  WriteChoice(out, "Global", data.Fonts.Global);
  for (int i = 0; i < (int)EditorFontSlot::Count; ++i)
    WriteChoice(out, kSlotKeys[i], data.Fonts.Slots[i]);
  out << YAML::EndMap;
  out << YAML::EndMap;
  std::ofstream file(PreferencesPath());
  file << out.c_str();
  if (!file)
    CE_API_ERROR("Couldn't write {}", PreferencesPath().string());
}

void EditorPreferences::Load() {
  CE_PROFILE_FUNCTION();
  std::error_code ec;
  if (!std::filesystem::exists(PreferencesPath(), ec))
    return;
  try {
    const YAML::Node root = YAML::LoadFile(PreferencesPath().string());
    EditorPreferencesData &data = Get();
    if (const YAML::Node fonts = root["Fonts"]) {
      data.Fonts.Global = ReadChoice(fonts["Global"]);
      for (int i = 0; i < (int)EditorFontSlot::Count; ++i)
        data.Fonts.Slots[i] = ReadChoice(fonts[kSlotKeys[i]]);
    }
    if (const YAML::Node ce = root["CodeEditor"]) { // (from before it was a project setting)
      CodeEditorSettings legacy;
      legacy.Style = ce["Keys"].as<std::string>("Standard") == "Vim" ? CodeEditorStyle::Advanced : CodeEditorStyle::Generic;
      legacy.VimEscapeSequence = ce["VimEscapeSequence"].as<std::string>("");
      if (legacy.VimEscapeSequence.size() != 2)
        legacy.VimEscapeSequence.clear();
      legacy.RelativeLineNumbers = ce["RelativeLineNumbers"].as<bool>(true);
      data.LegacyCodeEditorStyle = legacy;
    }
  } catch (const YAML::Exception &e) {
    CE_API_ERROR("Couldn't read {}: {}", PreferencesPath().string(), e.what());
  }
}

} // namespace CatEngine
