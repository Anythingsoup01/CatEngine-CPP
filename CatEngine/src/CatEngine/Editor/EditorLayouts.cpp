#include "cepch.h" // IWYU pragma: keep

#include "EditorLayouts.h"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <fstream>

namespace CatEngine::EditorLayouts {

namespace {

// A name as a file name ('/' and the like replaced).
std::string FileName(const std::string &name) {
  std::string file;
  for (char c : name)
    file += (c == '/' || c == '\\' || c == ':' || (unsigned char)c < 32) ? '_' : c;
  return file + ".layout";
}

} // namespace

std::filesystem::path Directory() {
  const char *config = std::getenv("XDG_CONFIG_HOME");
  const char *home = std::getenv("HOME");
  std::filesystem::path base = config && *config ? std::filesystem::path(config)
                               : home            ? std::filesystem::path(home) / ".config"
                                                 : std::filesystem::temp_directory_path();
  return base / "CatEngine" / "Layouts";
}

std::vector<std::string> List() {
  std::vector<std::string> names;
  std::error_code ec;
  for (const auto &entry : std::filesystem::directory_iterator(Directory(), ec))
    if (entry.path().extension() == ".layout") {
      try {
        const YAML::Node node = YAML::LoadFile(entry.path().string());
        names.push_back(node["Name"].as<std::string>(entry.path().stem().string()));
      } catch (const std::exception &) {
      }
    }
  std::sort(names.begin(), names.end());
  return names;
}

bool Save(const Layout &layout) {
  CE_PROFILE_FUNCTION();
  if (layout.Name.empty())
    return false;
  std::error_code ec;
  std::filesystem::create_directories(Directory(), ec);
  YAML::Emitter out;
  out << YAML::BeginMap;
  out << YAML::Key << "Name" << YAML::Value << layout.Name;
  out << YAML::Key << "OpenPanels" << YAML::Value << YAML::Flow << layout.OpenPanels;
  out << YAML::Key << "ImGui" << YAML::Value << YAML::Literal << layout.Ini;
  out << YAML::EndMap;
  std::ofstream file(Directory() / FileName(layout.Name));
  file << out.c_str();
  return (bool)file;
}

bool Load(const std::string &name, Layout &layout) {
  CE_PROFILE_FUNCTION();
  try {
    const YAML::Node node = YAML::LoadFile((Directory() / FileName(name)).string());
    layout.Name = node["Name"].as<std::string>(name);
    layout.Ini = node["ImGui"].as<std::string>("");
    layout.OpenPanels = node["OpenPanels"].as<std::vector<std::string>>(std::vector<std::string>{});
    return !layout.Ini.empty();
  } catch (const std::exception &e) {
    CE_API_ERROR("Couldn't read layout '{}': {}", name, e.what());
    return false;
  }
}

bool Delete(const std::string &name) {
  std::error_code ec;
  return std::filesystem::remove(Directory() / FileName(name), ec);
}

} // namespace CatEngine::EditorLayouts
