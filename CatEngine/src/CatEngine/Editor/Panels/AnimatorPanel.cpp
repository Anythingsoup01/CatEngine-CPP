#include "cepch.h" // IWYU pragma: keep
#include "CatEngine/Editor/ImGui/CEImGui.h"

#include "AnimatorPanel.h"
#include "AnimationPanel.h"
#include "SceneHierarchyPanel.h"

#include "CatEngine/AssetManager/AssetManager.h"
#include "CatEngine/Core/Formatter.h"
#include "CatEngine/Editor/PanelManager.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Scene/Components/Components.h"
#include "CatEngine/Scene/Entity.h"
#include "CatEngine/Scene/Scene.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

namespace CatEngine {

static constexpr const char *kPanelID = "AnimatorPanel";
static const ImVec2 kNodeSize(160.0f, 44.0f);

void AnimatorPanel::Open(AssetHandle controller) {
  auto panel = PanelManager::Get().GetPanel<AnimatorPanel>(kPanelID);
  if (!panel)
    return;
  if (panel->m_Controller != controller) {
    panel->m_Controller = controller;
    panel->m_SelState = panel->m_SelTransition = -1;
    panel->m_Linking = false;
  }
  PanelManager::Get().GetPanelData(kPanelID).IsOpen = true;
}

void AnimatorPanel::SaveState(YAML::Emitter &out) const {
  out << YAML::Key << "Controller" << YAML::Value << m_Controller;
  out << YAML::Key << "Pan" << YAML::Value << m_Pan;
}

void AnimatorPanel::LoadState(const YAML::Node &state) {
  m_Controller = state["Controller"].as<AssetHandle>(AssetHandle(0));
  m_Pan = state["Pan"].as<glm::vec2>(m_Pan);
}

Ref<AnimatorController> AnimatorPanel::GetController() const {
  if (m_Controller == 0 || !Project::GetActive())
    return nullptr;
  auto am = Project::GetActive()->GetEditorAssetManager();
  if (am->GetAssetType(m_Controller) != AssetType::AnimatorController)
    return nullptr;
  return std::static_pointer_cast<AnimatorController>(am->GetAsset(m_Controller));
}

void AnimatorPanel::Changed() { Project::GetActive()->GetEditorAssetManager()->MarkDirty(m_Controller); }

// The playback of the selected object's Animator, when the game runs and it plays this controller.
const AnimatorPlayback *AnimatorPanel::LivePlayback(AnimatorController &) const {
  if (!m_Context || !m_Context->IsRunning())
    return nullptr;
  auto hierarchy = PanelManager::FindPanel<SceneHierarchyPanel>("SceneHierarchyPanel");
  Entity e = hierarchy ? hierarchy->GetSelectedEntity() : Entity{};
  if (!e || !m_Context->GetEntityByUUID(e.GetUUID()))
    return nullptr;
  e = m_Context->GetEntityByUUID(e.GetUUID());
  if (!e.HasComponent<AnimatorComponent>() || e.GetComponent<AnimatorComponent>().Controller != m_Controller)
    return nullptr;
  return m_Context->GetAnimatorPlayback(e);
}

// ---- Parameters -------------------------------------------------------------------------------

void AnimatorPanel::DrawParameters(AnimatorController &c) {
  ImGui::SeparatorText("Parameters");
  if (ImGui::Button("+ Parameter"))
    ImGui::OpenPopup("NewParam");
  if (ImGui::BeginPopup("NewParam")) {
    static const char *kTypes[] = {"Float", "Int", "Bool", "Trigger"};
    for (int t = 0; t < 4; ++t)
      if (ImGui::MenuItem(kTypes[t])) {
        std::string name = kTypes[t];
        for (int n = 1; c.FindParam(name); ++n)
          name = std::string(kTypes[t]) + std::to_string(n);
        c.Params.push_back({name, (AnimParamType)t, 0.0f});
        Changed();
      }
    ImGui::EndPopup();
  }
  const AnimatorPlayback *live = LivePlayback(c);
  int remove = -1;
  for (int i = 0; i < (int)c.Params.size(); ++i) {
    AnimParam &p = c.Params[i];
    ImGui::PushID(i);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 96.0f);
    std::string name = p.Name;
    if (ImGui::InputText("##Name", &name, ImGuiInputTextFlags_EnterReturnsTrue) && !name.empty() && !c.FindParam(name)) {
      for (AnimTransition &t : c.Transitions) // (conditions follow the rename)
        for (AnimCondition &cond : t.Conditions)
          if (cond.Param == p.Name)
            cond.Param = name;
      p.Name = name;
      Changed();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(60.0f);
    // The default (or, while the game runs, the live value).
    float value = p.Default;
    if (live) {
      auto it = live->Values.find(p.Name);
      value = p.Type == AnimParamType::Trigger ? (live->Triggers.contains(p.Name) ? 1.0f : 0.0f)
                                               : (it != live->Values.end() ? it->second : p.Default);
    }
    ImGui::BeginDisabled(live != nullptr);
    switch (p.Type) {
      case AnimParamType::Float:
        if (ImGui::DragFloat("##V", &value, 0.01f))
          p.Default = value, Changed();
        break;
      case AnimParamType::Int: {
        int v = (int)value;
        if (ImGui::DragInt("##V", &v))
          p.Default = (float)v, Changed();
        break;
      }
      case AnimParamType::Bool:
      case AnimParamType::Trigger: {
        bool v = value > 0.5f;
        if (ImGui::Checkbox(p.Type == AnimParamType::Trigger ? "##T" : "##B", &v) && p.Type == AnimParamType::Bool)
          p.Default = v ? 1.0f : 0.0f, Changed();
        break;
      }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::SmallButton("x"))
      remove = i;
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Remove (and the conditions using it)");
    ImGui::PopID();
  }
  if (remove >= 0) {
    const std::string name = c.Params[remove].Name;
    for (AnimTransition &t : c.Transitions)
      std::erase_if(t.Conditions, [&](const AnimCondition &cond) { return cond.Param == name; });
    c.Params.erase(c.Params.begin() + remove);
    Changed();
  }
  if (c.Params.empty())
    ImGui::TextDisabled("None yet. Scripts set them:\nanimator.SetFloat(\"Speed\", 2.0f);");
}

// ---- The graph --------------------------------------------------------------------------------

static float DistanceToSegment(ImVec2 p, ImVec2 a, ImVec2 b) {
  const ImVec2 ab(b.x - a.x, b.y - a.y), ap(p.x - a.x, p.y - a.y);
  const float len = ab.x * ab.x + ab.y * ab.y;
  const float t = len > 0.0f ? std::clamp((ap.x * ab.x + ap.y * ab.y) / len, 0.0f, 1.0f) : 0.0f;
  const float dx = a.x + ab.x * t - p.x, dy = a.y + ab.y * t - p.y;
  return std::sqrt(dx * dx + dy * dy);
}

void AnimatorPanel::DrawGraph(AnimatorController &c) {
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const ImVec2 size = ImGui::GetContentRegionAvail();
  ImGuiIO &io = ImGui::GetIO();
  ImDrawList *dl = ImGui::GetWindowDrawList();
  ImGui::InvisibleButton("##Canvas", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
  const bool canvasHovered = ImGui::IsItemHovered();
  if (ImGui::IsItemActive() && (ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f) || ImGui::IsMouseDragging(ImGuiMouseButton_Right, 4.0f)))
    m_Pan += glm::vec2(io.MouseDelta.x, io.MouseDelta.y);
  auto toScreen = [&](glm::vec2 p) { return ImVec2(origin.x + m_Pan.x + p.x, origin.y + m_Pan.y + p.y); };
  const glm::vec2 mouseGraph(io.MousePos.x - origin.x - m_Pan.x, io.MousePos.y - origin.y - m_Pan.y);

  dl->PushClipRect(origin, ImVec2(origin.x + size.x, origin.y + size.y), true);
  dl->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(30, 30, 35, 255));
  const float grid = 32.0f;
  for (float x = std::fmod(m_Pan.x, grid); x < size.x; x += grid)
    dl->AddLine(ImVec2(origin.x + x, origin.y), ImVec2(origin.x + x, origin.y + size.y), IM_COL32(255, 255, 255, 10));
  for (float y = std::fmod(m_Pan.y, grid); y < size.y; y += grid)
    dl->AddLine(ImVec2(origin.x, origin.y + y), ImVec2(origin.x + size.x, origin.y + y), IM_COL32(255, 255, 255, 10));

  // Node centres: states by index, Any State as -1, Entry as -2.
  auto center = [&](int node) {
    const glm::vec2 p = node == -1 ? c.AnyStatePosition : node == -2 ? c.EntryPosition : c.States[node].Position;
    return ImVec2(toScreen(p).x + kNodeSize.x * 0.5f, toScreen(p).y + kNodeSize.y * 0.5f);
  };
  const AnimatorPlayback *live = LivePlayback(c);

  // Transitions (under the nodes): a line with an arrow halfway; two-way pairs sit side by side.
  int clickedTransition = -1;
  auto arrow = [&](ImVec2 a, ImVec2 b, ImU32 color, float thickness, int pairOffset) {
    ImVec2 d(b.x - a.x, b.y - a.y);
    const float len = std::max(std::sqrt(d.x * d.x + d.y * d.y), 1.0f);
    d = ImVec2(d.x / len, d.y / len);
    const ImVec2 n(-d.y * 6.0f * pairOffset, d.x * 6.0f * pairOffset);
    a = ImVec2(a.x + n.x, a.y + n.y);
    b = ImVec2(b.x + n.x, b.y + n.y);
    dl->AddLine(a, b, color, thickness);
    const ImVec2 m((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
    dl->AddTriangleFilled(ImVec2(m.x + d.x * 7.0f, m.y + d.y * 7.0f), ImVec2(m.x - d.x * 5.0f - d.y * 6.0f, m.y - d.y * 5.0f + d.x * 6.0f),
                          ImVec2(m.x - d.x * 5.0f + d.y * 6.0f, m.y - d.y * 5.0f - d.x * 6.0f), color);
    return std::pair(a, b);
  };
  if (!c.States.empty())
    arrow(center(-2), center(std::clamp(c.DefaultState, 0, (int)c.States.size() - 1)), IM_COL32(230, 140, 50, 200), 2.0f, 0);
  for (int i = 0; i < (int)c.Transitions.size(); ++i) {
    const AnimTransition &t = c.Transitions[i];
    const bool twoWay = std::any_of(c.Transitions.begin(), c.Transitions.end(),
                                    [&](const AnimTransition &o) { return o.From == t.To && o.To == t.From; });
    const bool selected = i == m_SelTransition;
    const bool active = live && live->Next == t.To && (t.From == live->State || t.From == AnimTransition::kAnyState);
    const ImU32 color = selected ? IM_COL32(255, 210, 80, 255) : active ? IM_COL32(90, 200, 255, 255) : IM_COL32(200, 200, 210, 200);
    auto [a, b] = arrow(center(t.From), center(t.To), color, selected ? 3.0f : 2.0f, twoWay ? 1 : 0);
    if (canvasHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && DistanceToSegment(io.MousePos, a, b) < 6.0f)
      clickedTransition = i;
  }

  // Nodes.
  int hoveredNode = -3;
  auto node = [&](int id, const std::string &label, ImU32 fill, bool selected, float progress) {
    const glm::vec2 p = id == -1 ? c.AnyStatePosition : id == -2 ? c.EntryPosition : c.States[id].Position;
    const ImVec2 a = toScreen(p), b(a.x + kNodeSize.x, a.y + kNodeSize.y);
    const bool hovered = io.MousePos.x >= a.x && io.MousePos.x <= b.x && io.MousePos.y >= a.y && io.MousePos.y <= b.y && canvasHovered;
    if (hovered)
      hoveredNode = id;
    dl->AddRectFilled(a, b, fill, 6.0f);
    if (progress >= 0.0f) // (playing: how far through its clip)
      dl->AddRectFilled(ImVec2(a.x + 4.0f, b.y - 6.0f), ImVec2(a.x + 4.0f + (kNodeSize.x - 8.0f) * progress, b.y - 3.0f), IM_COL32(90, 200, 255, 255), 2.0f);
    dl->AddRect(a, b, selected ? IM_COL32(255, 210, 80, 255) : hovered ? IM_COL32(220, 220, 230, 255) : IM_COL32(0, 0, 0, 120), 6.0f, 0,
                selected ? 2.5f : 1.5f);
    const ImVec2 ts = ImGui::CalcTextSize(label.c_str());
    dl->AddText(ImVec2(a.x + (kNodeSize.x - ts.x) * 0.5f, a.y + (kNodeSize.y - ts.y) * 0.5f - 2.0f), IM_COL32(240, 240, 245, 255), label.c_str());
  };
  node(-2, "Entry", IM_COL32(50, 120, 60, 255), false, -1.0f);
  node(-1, "Any State", IM_COL32(40, 110, 120, 255), false, -1.0f);
  for (int i = 0; i < (int)c.States.size(); ++i) {
    const bool playing = live && live->State == i;
    float progress = -1.0f;
    if (playing) {
      const float n = live->Normalized(c, i, live->Time);
      progress = n - std::floor(n);
    }
    const ImU32 fill = playing ? IM_COL32(50, 90, 140, 255) : i == c.DefaultState ? IM_COL32(150, 90, 40, 255) : IM_COL32(70, 70, 80, 255);
    node(i, c.States[i].Name, fill, i == m_SelState, progress);
  }

  // Making a transition: a line to the mouse until the target is clicked.
  if (m_Linking) {
    dl->AddLine(center(m_LinkFrom), io.MousePos, IM_COL32(255, 210, 80, 200), 2.0f);
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && canvasHovered) {
      if (hoveredNode >= 0 && hoveredNode != m_LinkFrom) {
        AnimTransition t;
        t.From = m_LinkFrom;
        t.To = hoveredNode;
        t.HasExitTime = m_LinkFrom != AnimTransition::kAnyState; // (from a state: when its clip ends, by default)
        c.Transitions.push_back(t);
        m_SelTransition = (int)c.Transitions.size() - 1;
        m_SelState = -1;
        Changed();
      }
      m_Linking = false;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::IsMouseClicked(ImGuiMouseButton_Right))
      m_Linking = false;
  } else {
    // Select and drag.
    if (canvasHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
      if (hoveredNode != -3) {
        m_Dragging = hoveredNode;
        m_SelState = hoveredNode >= 0 ? hoveredNode : -1;
        m_SelTransition = -1;
      } else if (clickedTransition >= 0) {
        m_SelTransition = clickedTransition;
        m_SelState = -1;
      } else {
        m_SelState = m_SelTransition = -1;
      }
    }
    if (m_Dragging != -3 && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      glm::vec2 &p = m_Dragging == -1 ? c.AnyStatePosition : m_Dragging == -2 ? c.EntryPosition : c.States[m_Dragging].Position;
      if (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f) {
        p += glm::vec2(io.MouseDelta.x, io.MouseDelta.y);
        Changed();
      }
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
      m_Dragging = -3;
    // Double-click a state: its clip in the Animation panel.
    if (hoveredNode >= 0 && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && c.States[hoveredNode].Clip)
      AnimationPanel::Open(c.States[hoveredNode].Clip);
  }
  dl->PopClipRect();

  // Context menus.
  static int s_MenuNode = -3;
  static glm::vec2 s_MenuAt{0.0f};
  if (canvasHovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && !ImGui::IsMouseDragPastThreshold(ImGuiMouseButton_Right) && !m_Linking) {
    s_MenuNode = hoveredNode;
    s_MenuAt = mouseGraph - glm::vec2(kNodeSize.x, kNodeSize.y) * 0.5f;
    ImGui::OpenPopup("GraphMenu");
  }
  if (ImGui::BeginPopup("GraphMenu")) {
    if (s_MenuNode == -3) {
      if (ImGui::MenuItem("Create State")) {
        std::string name = "State";
        for (int n = 1; c.FindState(name) >= 0; ++n)
          name = "State " + std::to_string(n);
        c.States.push_back({name, 0, 1.0f, s_MenuAt});
        m_SelState = (int)c.States.size() - 1;
        m_SelTransition = -1;
        Changed();
      }
    } else if (s_MenuNode != -2) {
      if (ImGui::MenuItem("Make Transition")) {
        m_Linking = true;
        m_LinkFrom = s_MenuNode;
      }
      if (s_MenuNode >= 0) {
        if (ImGui::MenuItem("Set as Default", nullptr, false, c.DefaultState != s_MenuNode)) {
          c.DefaultState = s_MenuNode;
          Changed();
        }
        if (ImGui::MenuItem("Edit Clip", nullptr, false, c.States[s_MenuNode].Clip != 0))
          AnimationPanel::Open(c.States[s_MenuNode].Clip);
        ImGui::Separator();
        if (ImGui::MenuItem("Delete State")) {
          c.RemoveState(s_MenuNode);
          m_SelState = m_SelTransition = -1;
          Changed();
        }
      }
    } else {
      ImGui::TextDisabled("The default state (orange) plays first.");
    }
    ImGui::EndPopup();
  }
  if (m_Linking) {
    ImGui::SetCursorScreenPos(ImVec2(origin.x + 8.0f, origin.y + 6.0f));
    ImGui::TextColored(EditorTheme::Warning, "Click the state the transition goes to (Esc to cancel)");
  } else if (c.States.empty()) {
    ImGui::SetCursorScreenPos(ImVec2(origin.x + 8.0f, origin.y + 6.0f));
    ImGui::TextDisabled("Right-click to create a state.");
  }
}

// ---- The selection's settings -----------------------------------------------------------------

void AnimatorPanel::DrawSelection(AnimatorController &c) {
  auto am = Project::GetActive()->GetEditorAssetManager();
  if (m_SelState >= 0 && m_SelState < (int)c.States.size()) {
    AnimState &s = c.States[m_SelState];
    ImGui::SeparatorText("State");
    std::string name = s.Name;
    if (ImGui::InputText("Name", &name, ImGuiInputTextFlags_EnterReturnsTrue) && !name.empty() && c.FindState(name) < 0) {
      s.Name = name;
      Changed();
    }
    const bool valid = s.Clip != 0 && am->GetAssetType(s.Clip) == AssetType::AnimationClip;
    if (ImGui::BeginCombo("Clip", valid ? am->GetMetaData(s.Clip).AssetName.c_str() : "None")) {
      if (ImGui::Selectable("None", s.Clip == 0)) {
        s.Clip = 0;
        Changed();
      }
      for (const auto &[h, md] : am->GetAssetRegistry())
        if (md.Type == AssetType::AnimationClip && ImGui::Selectable((md.AssetName + "##" + std::to_string(h)).c_str(), h == s.Clip)) {
          s.Clip = h;
          Changed();
        }
      ImGui::EndCombo();
    }
    if (ImGui::BeginDragDropTarget()) {
      if (const ImGuiPayload *p = ImGui::AcceptDragDropPayload("ASSET_BROWSER_ITEM")) {
        uint64_t parsed = 0;
        const char *raw = static_cast<const char *>(p->Data);
        std::from_chars(raw, raw + std::strlen(raw), parsed);
        if (am->GetAssetType(parsed) == AssetType::AnimationClip) {
          s.Clip = parsed;
          Changed();
        }
      }
      ImGui::EndDragDropTarget();
    }
    if (valid && ImGui::Button("Edit Clip", ImVec2(-1.0f, 0.0f)))
      AnimationPanel::Open(s.Clip);
    if (ImGui::DragFloat("Speed", &s.Speed, 0.01f, 0.0f, 10.0f))
      Changed();
    if (m_SelState != c.DefaultState && ImGui::Button("Set as Default", ImVec2(-1.0f, 0.0f))) {
      c.DefaultState = m_SelState;
      Changed();
    }
    // Its transitions, to pick one.
    ImGui::SeparatorText("Transitions Out");
    for (int i = 0; i < (int)c.Transitions.size(); ++i)
      if (c.Transitions[i].From == m_SelState &&
          ImGui::Selectable(("-> " + c.States[c.Transitions[i].To].Name + "##" + std::to_string(i)).c_str())) {
        m_SelTransition = i;
        m_SelState = -1;
        break;
      }
    return;
  }
  if (m_SelTransition >= 0 && m_SelTransition < (int)c.Transitions.size()) {
    AnimTransition &t = c.Transitions[m_SelTransition];
    ImGui::SeparatorText("Transition");
    ImGui::TextUnformatted((std::string(t.From == AnimTransition::kAnyState ? "Any State" : c.States[t.From].Name) + "  ->  " +
                            c.States[t.To].Name).c_str());
    if (ImGui::Checkbox("Has Exit Time", &t.HasExitTime))
      Changed();
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Wait until the clip has played this far (1 = its end) before going");
    if (t.HasExitTime && ImGui::DragFloat("Exit Time", &t.ExitTime, 0.01f, 0.0f, 10.0f, "%.2f"))
      Changed();
    if (ImGui::DragFloat("Blend (s)", &t.Duration, 0.005f, 0.0f, 10.0f, "%.3f")) {
      t.Duration = std::max(t.Duration, 0.0f);
      Changed();
    }
    ImGui::SeparatorText("Conditions (all must hold)");
    int remove = -1;
    for (int i = 0; i < (int)t.Conditions.size(); ++i) {
      AnimCondition &cond = t.Conditions[i];
      ImGui::PushID(i);
      const AnimParam *param = c.FindParam(cond.Param);
      ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.4f);
      if (ImGui::BeginCombo("##Param", param ? cond.Param.c_str() : "(pick)")) {
        for (const AnimParam &p : c.Params)
          if (ImGui::Selectable(p.Name.c_str(), p.Name == cond.Param)) {
            cond.Param = p.Name;
            cond.Op = p.Type == AnimParamType::Bool || p.Type == AnimParamType::Trigger ? AnimConditionOp::IsTrue : AnimConditionOp::Greater;
            Changed();
          }
        ImGui::EndCombo();
      }
      ImGui::SameLine();
      if (param && param->Type == AnimParamType::Trigger) {
        ImGui::TextDisabled("is set");
      } else if (param && param->Type == AnimParamType::Bool) {
        ImGui::SetNextItemWidth(80.0f);
        int op = cond.Op == AnimConditionOp::IsFalse ? 1 : 0;
        if (ImGui::Combo("##Op", &op, "is true\0is false\0")) {
          cond.Op = op ? AnimConditionOp::IsFalse : AnimConditionOp::IsTrue;
          Changed();
        }
      } else if (param) {
        ImGui::SetNextItemWidth(46.0f);
        int op = std::clamp((int)cond.Op, 0, 3);
        if (ImGui::Combo("##Op", &op, ">\0<\0==\0!=\0")) {
          cond.Op = (AnimConditionOp)op;
          Changed();
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 26.0f);
        if (ImGui::DragFloat("##Th", &cond.Threshold, 0.01f))
          Changed();
      }
      ImGui::SameLine();
      if (ImGui::SmallButton("x"))
        remove = i;
      ImGui::PopID();
    }
    if (remove >= 0) {
      t.Conditions.erase(t.Conditions.begin() + remove);
      Changed();
    }
    ImGui::BeginDisabled(c.Params.empty());
    if (ImGui::Button("+ Condition", ImVec2(-1.0f, 0.0f))) {
      AnimCondition cond;
      cond.Param = c.Params.front().Name;
      cond.Op = c.Params.front().Type == AnimParamType::Float || c.Params.front().Type == AnimParamType::Int ? AnimConditionOp::Greater
                                                                                                             : AnimConditionOp::IsTrue;
      t.Conditions.push_back(cond);
      Changed();
    }
    ImGui::EndDisabled();
    if (c.Params.empty())
      ImGui::TextDisabled("Add a parameter first (left).");
    if (!t.HasExitTime && t.Conditions.empty())
      ImGui::TextColored(EditorTheme::Warning, "With no exit time and no conditions it never fires.");
    ImGui::Spacing();
    if (ImGui::Button("Delete Transition", ImVec2(-1.0f, 0.0f))) {
      c.Transitions.erase(c.Transitions.begin() + m_SelTransition);
      m_SelTransition = -1;
      Changed();
    }
    return;
  }
  ImGui::TextDisabled("Select a state or a transition.");
}

void AnimatorPanel::OnImGuiRender(bool &isOpen) {
  CE_PROFILE_FUNCTION();
  ImGui::SetNextWindowSize(ImVec2(1000.0f, 520.0f), ImGuiCond_FirstUseEver);
  Ref<AnimatorController> controller = GetController();
  auto am = Project::GetActive() ? Project::GetActive()->GetEditorAssetManager() : nullptr;
  std::string title = "Animator";
  if (controller)
    title += " - " + am->GetMetaData(m_Controller).AssetName + (am->IsDirty(m_Controller) ? " *" : "");
  title += "###AnimatorPanel";
  if (!ImGui::Begin(title.c_str(), &isOpen)) {
    ImGui::End();
    return;
  }
  if (!controller) {
    ImGui::TextDisabled("No animator controller open. Double-click one in the Assets panel, or make one:");
    ImGui::TextDisabled("Assets panel > right-click > Create Animation > Animator Controller.");
    ImGui::End();
    return;
  }
  if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput) {
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_S))
      am->SaveAsset(m_Controller);
    if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
      if (m_SelState >= 0 && m_SelState < (int)controller->States.size()) {
        controller->RemoveState(m_SelState);
        m_SelState = -1;
        Changed();
      } else if (m_SelTransition >= 0 && m_SelTransition < (int)controller->Transitions.size()) {
        controller->Transitions.erase(controller->Transitions.begin() + m_SelTransition);
        m_SelTransition = -1;
        Changed();
      }
    }
  }
  ImGui::BeginDisabled(!am->IsDirty(m_Controller));
  if (ImGui::Button("Save"))
    am->SaveAsset(m_Controller);
  ImGui::EndDisabled();
  ImGui::SameLine();
  ImGui::TextDisabled(LivePlayback(*controller) ? "Live: the selected object's Animator" :
                                                  "Right-click: create states and transitions. Drag to arrange; right / middle drag pans.");

  const float side = 250.0f;
  if (ImGui::BeginChild("##Params", ImVec2(side, 0.0f), ImGuiChildFlags_Borders))
    DrawParameters(*controller);
  ImGui::EndChild();
  ImGui::SameLine();
  if (ImGui::BeginChild("##Graph", ImVec2(ImGui::GetContentRegionAvail().x - side - ImGui::GetStyle().ItemSpacing.x, 0.0f),
                        ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
    DrawGraph(*controller);
  ImGui::EndChild();
  ImGui::SameLine();
  if (ImGui::BeginChild("##Selection", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders))
    DrawSelection(*controller);
  ImGui::EndChild();
  ImGui::End();
}

} // namespace CatEngine
