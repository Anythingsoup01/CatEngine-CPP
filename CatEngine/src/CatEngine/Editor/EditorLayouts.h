#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// Editor layouts the user saved (Window > Layout > Save Layout As...): where every panel docks
// and which are open. Kept per user, not per project: ~/.config/CatEngine/Layouts/<name>.layout.
// (The built-in presets are made by the editor itself.)
// ---------------------------------------------------------------------------------------------
namespace EditorLayouts {

struct Layout {
  std::string Name;
  std::string Ini;                     // ImGui's docking and window settings
  std::vector<std::string> OpenPanels; // panel IDs open in it (and "Viewport", "Main Camera (preview)")
};

std::filesystem::path Directory();
std::vector<std::string> List(); // the saved ones' names, sorted
bool Save(const Layout &layout);
bool Load(const std::string &name, Layout &layout);
bool Delete(const std::string &name);

} // namespace EditorLayouts

} // namespace CatEngine
