#include "cepch.h" // IWYU pragma: keep

#include "XRBindsPanel.h"

#include "CatEngine/Editor/ImGui/CEImGui.h"
#include "CatEngine/Editor/PanelManager.h"
#include "CatEngine/Project/Project.h"

#include <imgui.h>
#include <yaml-cpp/yaml.h>

#include <algorithm>

namespace CatEngine {

namespace {
constexpr const char *kPanelID = "XRBindsPanel";

// The inputs of `profile` that can drive `action`.
std::vector<const XRBindings::Input *> FittingInputs(const XRBindings::Profile &profile, const XRBindings::Action &action) {
  std::vector<const XRBindings::Input *> out;
  for (const XRBindings::Input &input : profile.Inputs)
    if (XRBindings::Fits(action.Type, input.Type))
      out.push_back(&input);
  return out;
}
} // namespace

void XRBindsPanel::Open() {
  if (PanelManager *panels = PanelManager::TryGet()) {
    if (auto panel = panels->GetPanel<XRBindsPanel>(kPanelID))
      panel->m_Loaded = false;
    panels->SetPanelOpen(kPanelID, true);
    ImGui::SetWindowFocus("XR Interaction Binds");
  }
}

void XRBindsPanel::SaveState(YAML::Emitter &out) const { out << YAML::Key << "Profile" << YAML::Value << m_Profile; }
void XRBindsPanel::LoadState(const YAML::Node &state) {
  if (state["Profile"])
    m_Profile = state["Profile"].as<int>(m_Profile);
}

void XRBindsPanel::DrawBinding(XRBindings::Binding &binding, const XRBindings::Profile &profile, const XRBindings::Action &action,
                               bool &remove, bool &changed) {
  const std::vector<const XRBindings::Input *> inputs = FittingInputs(profile, action);
  std::vector<std::string> names;
  int current = -1;
  for (size_t i = 0; i < inputs.size(); ++i) {
    std::string name = inputs[i]->Path;
    if (inputs[i]->On != XRBindings::Hands::Both)
      name += std::string(" (") + XRBindings::HandsName(inputs[i]->On) + " only)";
    names.push_back(name);
    if (binding.Input == inputs[i]->Path)
      current = (int)i;
  }
  if (current < 0) { // (one this controller doesn't have: shown so it can be changed or removed)
    names.insert(names.begin(), binding.Input + " (not on this controller)");
    current = 0;
  }
  std::vector<const char *> labels;
  for (const std::string &n : names)
    labels.push_back(n.c_str());
  const int shownBefore = current;
  if (ImGuiDraw::Combo("Input", current, labels) && current != shownBefore) {
    const size_t offset = names.size() - inputs.size();
    if ((size_t)current >= offset) {
      const XRBindings::Input *input = inputs[current - offset];
      binding.Input = input->Path;
      if (input->On != XRBindings::Hands::Both)
        binding.On = input->On; // (an input one hand has can't be bound on both)
      changed = true;
    }
  }
  int hand = (int)binding.On;
  const XRBindings::Input *input = XRBindings::FindInput(profile, binding.Input);
  if (ImGuiDraw::Combo("Hand", hand, {"Both", "Left", "Right"}) && hand != (int)binding.On) {
    const auto wanted = (XRBindings::Hands)hand;
    if (input && input->On != XRBindings::Hands::Both && wanted != input->On)
      CE_CLI_WARN("XR Interaction Binds: {} is only on the {} controller.", binding.Input, XRBindings::HandsName(input->On));
    else {
      binding.On = wanted;
      changed = true;
    }
  }
  if (ImGui::Button("Remove"))
    remove = true;
  ImGui::Dummy(ImVec2(0.0f, 4.0f));
}

void XRBindsPanel::OnImGuiRender(bool &isOpen) {
  CE_PROFILE_FUNCTION();
  if (!ImGui::Begin("XR Interaction Binds", &isOpen)) {
    ImGui::End();
    return;
  }
  if (!Project::GetActive()) {
    ImGui::TextDisabled("Open a project to edit its bindings.");
    ImGui::End();
    return;
  }
  if (!m_Loaded) {
    m_Bindings = XRBindings::Load();
    m_Loaded = true;
  }
  const auto &profiles = XRBindings::Profiles();
  std::vector<const char *> profileNames;
  for (const auto &p : profiles)
    profileNames.push_back(p.Name);
  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextDisabled("Which controller input drives each of the XR Rig's actions. Saved in the project; "
                      "a running game picks them up on the next Play.");
  ImGui::PopTextWrapPos();
  m_Profile = std::clamp(m_Profile, 0, (int)profiles.size() - 1);
  ImGuiDraw::Combo("Controller", m_Profile, profileNames);
  m_Profile = std::clamp(m_Profile, 0, (int)profiles.size() - 1);
  const XRBindings::Profile &profile = profiles[m_Profile];
  ImGui::TextDisabled("%s", profile.Path);
  ImGui::Separator();

  bool changed = false;
  for (const XRBindings::Action &action : XRBindings::Actions()) {
    int count = 0;
    for (const auto &b : m_Bindings)
      count += b.Profile == profile.Path && b.Action == action.Name;
    const std::string title = std::string(action.Label) + (count ? "  (" + std::to_string(count) + ")" : "  (unbound)");
    ImGui::PushID(action.Name);
    if (ImGui::TreeNodeEx("##action", ImGuiTreeNodeFlags_SpanAvailWidth, "%s", title.c_str())) {
      for (size_t i = 0; i < m_Bindings.size(); ++i) {
        XRBindings::Binding &b = m_Bindings[i];
        if (b.Profile != profile.Path || b.Action != action.Name)
          continue;
        bool remove = false;
        ImGui::PushID((int)i);
        DrawBinding(b, profile, action, remove, changed);
        ImGui::PopID();
        if (remove) {
          m_Bindings.erase(m_Bindings.begin() + (std::ptrdiff_t)i);
          changed = true;
          break; // (drawn again next frame)
        }
      }
      const std::vector<const XRBindings::Input *> inputs = FittingInputs(profile, action);
      if (inputs.empty()) {
        ImGui::TextDisabled("This controller has nothing that can drive it.");
      } else if (ImGui::Button("Add Binding")) {
        m_Bindings.push_back({profile.Path, action.Name, inputs.front()->On, inputs.front()->Path});
        changed = true;
      }
      ImGui::TreePop();
    }
    ImGui::PopID();
  }

  ImGui::Separator();
  if (ImGui::Button((std::string("Reset ") + profile.Name + " to Defaults").c_str())) {
    std::erase_if(m_Bindings, [&](const auto &b) { return b.Profile == profile.Path; });
    for (const auto &b : XRBindings::Defaults())
      if (b.Profile == profile.Path)
        m_Bindings.push_back(b);
    changed = true;
  }
  if (ImGui::Button("Reset All to Defaults")) {
    m_Bindings = XRBindings::Defaults();
    changed = true;
  }
  if (changed)
    XRBindings::Save(m_Bindings);
  ImGui::End();
}

} // namespace CatEngine
