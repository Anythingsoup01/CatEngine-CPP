#include "cepch.h" // IWYU pragma: keep

#include "PanelManager.h"

#include "CatEngine/Core/Application.h"

#include <yaml-cpp/yaml.h>

namespace CatEngine {

PanelManager::PanelManager() {
  CE_PROFILE_FUNCTION();
  s_Instance = this;
  m_LayoutPath = Application::Get().GetMainPath() / "EditorLayout.yaml";
}

PanelManager::~PanelManager() { CE_PROFILE_FUNCTION(); m_Panels.clear(); }

PanelData &PanelManager::GetPanelData(const std::string &panelID) {
  CE_PROFILE_FUNCTION();
  for (auto &panel : m_Panels) {
    if (panelID == panel.ID)
      return panel;
  }
  static PanelData s_NullPanelData{"NULL_PANEL", nullptr, false};

  return s_NullPanelData;
}

const PanelData &PanelManager::GetPanelData(const std::string &panelID) const {
  CE_PROFILE_FUNCTION();
  for (auto &panel : m_Panels) {
    if (panelID == panel.ID)
      return panel;
  }
  static PanelData s_NullPanelData{"NULL_PANEL", nullptr, false};

  return s_NullPanelData;
}

void PanelManager::RemovePanel(const std::string &strID) {
  CE_PROFILE_FUNCTION();
  for (auto it = m_Panels.begin(); it != m_Panels.end(); it++) {
    auto &panel = *it;
    if (panel.ID != strID)
      continue;

    m_Panels.erase(it);
    return;
  }

  CE_API_ERROR("Couldn't find panels with id {}", strID);
}

void PanelManager::OnImGuiRender() {
  CE_PROFILE_FUNCTION();
  for (auto &panel : m_Panels) {
    bool closedThisFrame = false;

    if (panel.IsOpen) {
      panel.Panel->OnImGuiRender(panel.IsOpen);
      closedThisFrame = !panel.IsOpen;
    }

    if (closedThisFrame)
      Serialize();
    // However it was closed (its X, or from outside: the menu, a layout), it hears about it once.
    if (panel.WasOpen && !panel.IsOpen)
      panel.Panel->OnClosed();
    panel.WasOpen = panel.IsOpen;
  }
}

void PanelManager::OnEvent(Event &e) {
  CE_PROFILE_FUNCTION();
  for (auto &panel : m_Panels) {
    panel.Panel->OnEvent(e);
  }
}

void PanelManager::SetSceneContext(const Ref<Scene> &context) {
  CE_PROFILE_FUNCTION();
  for (auto &panel : m_Panels) {
    panel.Panel->SetSceneContext(context);
  }
}

void PanelManager::Serialize() const {
  CE_PROFILE_FUNCTION();
  YAML::Emitter out;
  out << YAML::BeginMap;

  out << YAML::Key << "Panels" << YAML::Value << YAML::BeginSeq;
  for (const auto &panel : m_Panels) {
    out << YAML::BeginMap;
    out << YAML::Key << "ID" << YAML::Value << panel.ID;
    out << YAML::Key << "IsOpen" << YAML::Value << panel.IsOpen;
    out << YAML::Key << "State" << YAML::Value << YAML::BeginMap;
    if (panel.Panel)
      panel.Panel->SaveState(out);
    out << YAML::EndMap;
    out << YAML::EndMap;
  }
  for (const auto &[id, yaml] : m_KeptPanels) {
    if (std::any_of(m_Panels.begin(), m_Panels.end(), [&](const PanelData &p) { return p.ID == id; }))
      continue; // (made since)
    try {
      out << YAML::Load(yaml);
    } catch (const YAML::Exception &) {
    }
  }
  out << YAML::EndSeq;

  out << YAML::EndMap;

  std::ofstream fout(m_LayoutPath);
  fout << out.c_str();
  fout.close();
}

void PanelManager::Deserialize() {
  CE_PROFILE_FUNCTION();
  const std::filesystem::path &layoutPath = m_LayoutPath;
  if (!std::filesystem::exists(layoutPath))
    return;

  YAML::Node data;
  try {
    data = YAML::LoadFile(layoutPath.string());
  } catch (const YAML::Exception &e) {
    CE_API_ERROR("Failed to read EditorLayout.yaml: {}", e.what());
    return;
  }
  if (!data["Panels"]) {
    CE_API_ERROR("Failed to load EditorLayout.yaml from {}!",
                 layoutPath.parent_path().string());
    return;
  }

  m_KeptPanels.clear();
  for (auto panelNode : data["Panels"]) {
    const std::string id = panelNode["ID"].as<std::string>("");
    if (id.empty())
      continue;

    PanelData *panelData = &GetPanelData(id);
    if (panelData->ID == "NULL_PANEL") {
      Ref<EditorPanel> made = m_Factory ? m_Factory(id) : nullptr;
      if (!made) {
        // A panel this editor doesn't have now (its module is off, or gone): kept as it was.
        m_KeptPanels.emplace_back(id, YAML::Dump(panelNode));
        continue;
      }
      m_Panels.push_back(PanelData{id, made, false});
      panelData = &m_Panels.back();
    }

    panelData->IsOpen = panelNode["IsOpen"].as<bool>(panelData->IsOpen);
    if (const YAML::Node state = panelNode["State"]; state && state.IsMap() && panelData->Panel) {
      try {
        panelData->Panel->LoadState(state);
      } catch (const YAML::Exception &e) {
        CE_API_WARN("Couldn't restore panel '{}': {}", id, e.what());
      }
    }
  }
}

} // namespace CatEngine
