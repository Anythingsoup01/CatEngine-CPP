#pragma once

#include "CatEngine/Editor/EditorPanel.h"
#include "CatEngine/XR/XRBindings.h"

#include <string>
#include <vector>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// Tools > XR Interaction Binds: which controller input drives which of the XR Rig's actions, per
// controller type. Kept in the project (Settings > XR); the rig reads them when its session
// starts, so a change shows on the next Play.
// ---------------------------------------------------------------------------------------------
class XRBindsPanel : public EditorPanel {
public:
  void OnImGuiRender(bool &isOpen) override;
  void OnClosed() override { m_Loaded = false; }
  void SaveState(YAML::Emitter &out) const override;
  void LoadState(const YAML::Node &state) override;

  static void Open();

private:
  void DrawBinding(XRBindings::Binding &binding, const XRBindings::Profile &profile, const XRBindings::Action &action,
                   bool &remove, bool &changed);

  bool m_Loaded = false; // (read again when opened: the project may have changed)
  std::vector<XRBindings::Binding> m_Bindings;
  int m_Profile = 1; // (Oculus Touch first: the commonest)
};

} // namespace CatEngine
