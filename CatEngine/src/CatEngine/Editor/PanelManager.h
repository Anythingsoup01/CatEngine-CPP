#pragma once

#include "CatEngine/Core/Hash.h"

#include "EditorPanel.h"

namespace CatEngine {
struct PanelData {
  std::string ID = "";
  Ref<EditorPanel> Panel = nullptr;
  bool IsOpen = false;
  bool WasOpen = false; // (last frame: to tell the panel when it closes)
};

class PanelManager {
public:
  PanelManager();
  ~PanelManager();

  PanelData &GetPanelData(const std::string &panelID);
  const PanelData &GetPanelData(const std::string &panelID) const;

  void RemovePanel(const std::string &panelID);

  void OnImGuiRender();

  void OnEvent(Event &e);

  void SetSceneContext(const Ref<Scene> &context);

  // EditorLayout.yaml: every panel's ID, whether it's open, and its state (EditorPanel::SaveState).
  void Serialize() const;
  // Restores that for the panels that exist. A saved panel that doesn't exist yet (an extra
  // Inspector) is made by the factory, if one is set and knows the ID.
  void Deserialize();
  using PanelFactory = std::function<Ref<EditorPanel>(const std::string &panelID)>;
  void SetPanelFactory(PanelFactory factory) { m_Factory = std::move(factory); }

  static PanelManager &Get() { return *s_Instance; }
  static PanelManager *TryGet() { return s_Instance; } // null before the editor creates it
  // A panel by id, or null: also without an editor (the runtime has no panels).
  template <typename TPanel> static Ref<TPanel> FindPanel(const std::string &id) {
    return s_Instance ? s_Instance->GetPanel<TPanel>(id) : nullptr;
  }

  template <typename TPanel>
  Ref<TPanel> AddPanel(const PanelData &panelData) {
    static_assert(
        std::is_base_of<EditorPanel, TPanel>::value,
        "PanelManager::AddPanel requires TPanel to inherit from EditorPanel");


    // Instead of returning null or breaking, we just return the already existing panel
    // that way we can have multiple instances of the same panel.
    // Though as of right now they will be exactly the same,
    // I plan to make it to where they can be locked, allowing the user
    // to see specific entities only
    for (auto &panel : m_Panels) {
      if (panel.ID == panelData.ID) {
        return (Ref<TPanel> &)panel.Panel;
      }
    }

    m_Panels.push_back(panelData);
    return (Ref<TPanel> &)panelData.Panel;
  }

  template <typename TPanel, typename... TArgs>
  Ref<TPanel> AddPanel(const char *strID,
                       bool isOpenByDefault, TArgs &&...args) {
    return AddPanel<TPanel>(
        PanelData{strID, CreateRef<TPanel>(std::forward<TArgs>(args)...),
                  isOpenByDefault});
  }

  template <typename TPanel> Ref<TPanel> GetPanel(const std::string &strID) {
    static_assert(
        std::is_base_of<EditorPanel, TPanel>::value,
        "PanelManager::AddPanel requires TPanel to inherit from EditorPanel");

    uint32_t id = Hash::GenerateFNVHash(strID);

    for (auto &panel : m_Panels) {
      if (panel.ID == strID) {
        return (Ref<TPanel> &)panel.Panel;
      }
    }

    CE_API_ERROR("Couldn't find panel with id '{0}'", strID.c_str());
    return nullptr;
  }

private:
  std::vector<PanelData> m_Panels;
  PanelFactory m_Factory;
  // Worked out up front: the layout is also saved while the editor shuts down, after
  // Application::Get() has gone.
  std::filesystem::path m_LayoutPath;
  // Saved panels nobody here makes (a module that's off this session): written back as they
// were, so their state (open tabs, unsaved edits) is still there when the module returns.
  std::vector<std::pair<std::string, std::string>> m_KeptPanels; // id, its YAML

public:
  // For the Window menu: every panel and whether it is open. Changing it saves the layout.
  const std::vector<PanelData> &GetPanelData() const { return m_Panels; }
  void SetPanelOpen(const std::string &id, bool open) {
    for (auto &panel : m_Panels)
      if (panel.ID == id && panel.IsOpen != open) {
        panel.IsOpen = open;
        Serialize();
      }
  }
  static inline PanelManager *s_Instance;
};
} // namespace CatEngine
