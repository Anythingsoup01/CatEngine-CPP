#include "cepch.h" // IWYU pragma: keep
#include "CatEngine/Editor/ImGui/CEImGui.h"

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
#include <misc/cpp/imgui_stdlib.h>

namespace CatEngine {

static constexpr const char *kPanelID = "AnimationPanel";

void AnimationPanel::Open(AssetHandle clip) {
  auto panel = PanelManager::Get().GetPanel<AnimationPanel>(kPanelID);
  if (!panel)
    return;
  if (panel->m_Clip != clip) {
    panel->m_Recording = false;
    panel->Restore();
    panel->m_Clip = clip;
    panel->m_Time = 0.0f;
    panel->m_SelTrack = panel->m_SelKey = -1;
    panel->m_NeedsApply = true;
  }
  PanelManager::Get().GetPanelData(kPanelID).IsOpen = true;
}

void AnimationPanel::SetSceneContext(const Ref<Scene> &context) {
  if (context == m_Context)
    return;
  Restore(); // (on the scene it was previewed on)
  m_Playing = false;
  m_Recording = false;
  m_Context = context;
  m_NeedsApply = true;
}

void AnimationPanel::SaveState(YAML::Emitter &out) const {
  out << YAML::Key << "Clip" << YAML::Value << m_Clip;
  out << YAML::Key << "PixelsPerSecond" << YAML::Value << m_PixelsPerSecond;
  out << YAML::Key << "Snap" << YAML::Value << m_Snap;
}

void AnimationPanel::LoadState(const YAML::Node &state) {
  m_Clip = state["Clip"].as<AssetHandle>(AssetHandle(0));
  m_PixelsPerSecond = std::clamp(state["PixelsPerSecond"].as<float>(160.0f), 10.0f, 4000.0f);
  m_Snap = std::max(state["Snap"].as<float>(1.0f / 30.0f), 0.0f);
}

Ref<AnimationClip> AnimationPanel::GetClip() const {
  if (m_Clip == 0 || !Project::GetActive())
    return nullptr;
  auto am = Project::GetActive()->GetEditorAssetManager();
  if (am->GetAssetType(m_Clip) != AssetType::AnimationClip)
    return nullptr;
  return std::static_pointer_cast<AnimationClip>(am->GetAsset(m_Clip));
}

Entity AnimationPanel::GetTarget() const {
  return m_Context && m_Target ? m_Context->GetEntityByUUID(m_Target) : Entity{};
}

void AnimationPanel::Changed() {
  Project::GetActive()->GetEditorAssetManager()->MarkDirty(m_Clip);
  m_NeedsApply = true;
}

// ---- Preview ----------------------------------------------------------------------------------

void AnimationPanel::Restore() {
  if (m_Context)
    for (const Saved &s : m_Saved)
      if (Entity e = m_Context->GetEntityByUUID(s.Entity))
        AnimBinding::Write(e, s.Property, s.Value, s.Text);
  m_Saved.clear();
}

void AnimationPanel::ApplyPreview(AnimationClip &clip, Entity target) {
  if (!target || !m_Preview || (m_Context && m_Context->IsRunning()))
    return;
  for (const AnimTrack &track : clip.Tracks) {
    if (track.Muted)
      continue;
    Entity e = AnimBinding::Resolve(target, track.Path);
    if (!e || !AnimBinding::Has(e, track.Property))
      continue;
    const bool saved = std::any_of(m_Saved.begin(), m_Saved.end(), [&](const Saved &s) {
      return s.Entity == e.GetUUID() && s.Property == track.Property;
    });
    if (!saved) { // (first time it's touched: remember what to put back)
      Saved s{e.GetUUID(), track.Property, {}, {}};
      AnimBinding::Read(e, track.Property, s.Value, s.Text);
      m_Saved.push_back(s);
    }
    glm::vec4 v;
    std::string text;
    if (track.Sample(m_Time, v, text))
      AnimBinding::Write(e, track.Property, v, text);
  }
}

void AnimationPanel::AddKey(AnimationClip &clip, size_t index, Entity target) {
  AnimTrack &track = clip.Tracks[index];
  Entity e = AnimBinding::Resolve(target, track.Path);
  AnimKey key;
  key.Time = std::clamp(m_Time, 0.0f, clip.Duration);
  if (e && !AnimBinding::Read(e, track.Property, key.Value, key.Text))
    return;
  if (!e && !track.Sample(m_Time, key.Value, key.Text)) // (no object: the curve's own value there)
    return;
  for (AnimKey &k : track.Keys)
    if (std::abs(k.Time - key.Time) < 1e-3f) { // (one there already: its value is replaced)
      k.Value = key.Value;
      k.Text = key.Text;
      Changed();
      return;
    }
  if (!track.Keys.empty())
    key.Interpolation = track.Keys.front().Interpolation;
  track.Keys.push_back(key);
  track.SortKeys();
  Changed();
}

// ---- Recording --------------------------------------------------------------------------------

Entity AnimationPanel::GetSelected() const {
  auto hierarchy = PanelManager::FindPanel<SceneHierarchyPanel>("SceneHierarchyPanel");
  Entity e = hierarchy ? hierarchy->GetSelectedEntity() : Entity{};
  return e && m_Context ? m_Context->GetEntityByUUID(e.GetUUID()) : Entity{};
}

void AnimationPanel::TakeBaseline(Entity selected) {
  m_Baseline.clear();
  m_BaselineFor = selected ? selected.GetUUID() : UUID(0);
  if (!selected)
    return;
  for (int p = 0; p < (int)AnimProperty::Count; ++p) {
    BaselineValue v;
    if (AnimBinding::Read(selected, (AnimProperty)p, v.Value, v.Text))
      m_Baseline[p] = v;
  }
}

void AnimationPanel::RecordChanges(AnimationClip &clip, Entity target, Entity selected) {
  std::string path;
  if (!target || !selected || !AnimBinding::PathOf(target, selected, path)) {
    m_Baseline.clear();
    m_BaselineFor = 0;
    return;
  }
  if (selected.GetUUID() != m_BaselineFor) { // (a new selection: what it is now is the start)
    TakeBaseline(selected);
    return;
  }
  const float time = std::clamp(m_Snap > 0.0f ? std::round(m_Time / m_Snap) * m_Snap : m_Time, 0.0f, clip.Duration);
  for (auto &[p, before] : m_Baseline) {
    const AnimProperty property = (AnimProperty)p;
    BaselineValue now;
    if (!AnimBinding::Read(selected, property, now.Value, now.Text))
      continue;
    const int n = AnimPropertyComponents(property);
    bool changed = now.Text != before.Text;
    for (int c = 0; c < n && !changed; ++c)
      changed = std::abs(now.Value[c] - before.Value[c]) > 1e-5f;
    if (!changed)
      continue;
    AnimTrack *track = clip.FindTrack(path, property);
    if (!track) { // a new track: and if this isn't its start, the value before as its first key
      AnimTrack t;
      t.Path = path;
      t.Property = property;
      if (time > 1e-4f)
        t.Keys.push_back({0.0f, before.Value, before.Text, AnimInterpolation::Linear});
      clip.Tracks.push_back(std::move(t));
      track = &clip.Tracks.back();
      const bool saved = std::any_of(m_Saved.begin(), m_Saved.end(),
                                     [&](const Saved &s) { return s.Entity == selected.GetUUID() && s.Property == property; });
      if (!saved) // (so ending preview puts back the value from before recording)
        m_Saved.push_back({selected.GetUUID(), property, before.Value, before.Text});
    }
    bool replaced = false;
    for (AnimKey &k : track->Keys)
      if (std::abs(k.Time - time) < 1e-3f) {
        k.Value = now.Value;
        k.Text = now.Text;
        replaced = true;
      }
    if (!replaced) {
      AnimKey key{time, now.Value, now.Text, AnimInterpolation::Linear};
      if (!track->Keys.empty())
        key.Interpolation = track->Keys.front().Interpolation;
      track->Keys.push_back(key);
      track->SortKeys();
    }
    before = now;
    Project::GetActive()->GetEditorAssetManager()->MarkDirty(m_Clip); // (no re-preview: it already shows this)
  }
}

// ---- Drawing ----------------------------------------------------------------------------------

void AnimationPanel::DrawToolbar(AnimationClip &clip) {
  // Record: changes to the selected object become keys at the playhead.
  {
    const bool rec = m_Recording;
    ImGui::PushStyleColor(ImGuiCol_Button, rec ? ImVec4(0.78f, 0.18f, 0.16f, 1.0f) : EditorTheme::Button);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, rec ? ImVec4(0.88f, 0.25f, 0.22f, 1.0f) : EditorTheme::ButtonHovered);
    ImGui::BeginDisabled(!GetTarget());
    if (ImGui::Button(rec ? "Recording" : "Record", ImVec2(78.0f, 0.0f))) {
      m_Recording = !m_Recording;
      if (m_Recording) {
        m_Playing = false;
        m_Preview = true;
        m_LockedByRecord = !m_LockTarget; // (the animated object stays put while children are selected)
        m_LockTarget = true;
        TakeBaseline(GetSelected());
      } else if (m_LockedByRecord) {
        m_LockTarget = false;
        m_LockedByRecord = false;
      }
    }
    ImGui::EndDisabled();
    ImGui::PopStyleColor(2);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("Record: move, turn or change the selected object (or one under it)\nand it's keyed at the playhead. Tracks are made as needed.");
    ImGui::SameLine();
  }
  // Transport
  if (ImGui::Button("|<")) {
    m_Time = 0.0f;
    m_NeedsApply = true;
  }
  ImGui::SameLine();
  if (ImGui::Button(m_Playing ? "Pause" : "Play", ImVec2(52.0f, 0.0f)))
    m_Playing = !m_Playing;
  ImGui::SameLine();
  if (ImGui::Button(">|")) {
    m_Time = clip.Duration;
    m_NeedsApply = true;
  }
  ImGui::SameLine();
  ImGui::SetNextItemWidth(70.0f);
  if (ImGui::DragFloat("##Time", &m_Time, 0.01f, 0.0f, clip.Duration, "%.2f s"))
    m_NeedsApply = true;
  ImGui::SameLine();
  ImGui::TextDisabled("/");
  ImGui::SameLine();
  ImGui::SetNextItemWidth(70.0f);
  if (ImGui::DragFloat("##Duration", &clip.Duration, 0.01f, 0.05f, 600.0f, "%.2f s")) {
    clip.Duration = std::max(clip.Duration, 0.05f);
    Changed();
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("The clip's length");
  ImGui::SameLine();
  if (ImGui::Checkbox("Loop", &clip.Loop))
    Changed();
  ImGui::SameLine();
  if (ImGui::Checkbox("Preview", &m_Preview)) {
    if (!m_Preview)
      Restore();
    m_NeedsApply = true;
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Show the animation on the object while scrubbing and playing\n(put back as it was when this is off)");
  ImGui::SameLine();
  const int fps = m_Snap > 0.0f ? (int)std::round(1.0f / m_Snap) : 0;
  static const int kRates[] = {0, 12, 24, 30, 60}; // (the frame rates keys snap to)
  ImGui::SetNextItemWidth(90.0f);
  if (ImGui::BeginCombo("##SnapRate", fps ? (std::to_string(fps) + " fps").c_str() : "No snap")) {
    for (int r : kRates)
      if (ImGui::Selectable(r ? (std::to_string(r) + " fps").c_str() : "No snap", r == fps))
        m_Snap = r ? 1.0f / (float)r : 0.0f;
    ImGui::EndCombo();
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Key times round to this");
  ImGui::SameLine();
  ImGui::BeginDisabled(!GetTarget() || clip.Tracks.empty());
  if (ImGui::Button("Key All")) {
    Entity target = GetTarget();
    for (size_t i = 0; i < clip.Tracks.size(); ++i)
      AddKey(clip, i, target);
  }
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("A key on every track at the playhead, from the object's current values");
  ImGui::SameLine();
  auto am = Project::GetActive()->GetEditorAssetManager();
  ImGui::BeginDisabled(!am->IsDirty(m_Clip));
  if (ImGui::Button("Save"))
    am->SaveAsset(m_Clip);
  ImGui::EndDisabled();

  // What it plays on.
  Entity target = GetTarget();
  ImGui::TextDisabled("Animating:");
  ImGui::SameLine();
  ImGui::TextUnformatted(target ? target.GetName().c_str() : "(select an object in the Hierarchy)");
  ImGui::SameLine();
  if (ImGui::Checkbox("Lock", &m_LockTarget) && !m_LockTarget)
    m_NeedsApply = true;
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Keep animating this object when the selection changes");
}

void AnimationPanel::DrawAddTrackPopup(AnimationClip &clip, Entity target) {
  if (!ImGui::BeginPopup("AddTrack"))
    return;
  if (!target) {
    ImGui::TextDisabled("Select the object to animate first.");
    ImGui::EndPopup();
    return;
  }
  // The object and everything under it, by path, each with what it can animate.
  std::function<void(Entity, const std::string &)> list = [&](Entity e, const std::string &path) {
    const std::string label = path.empty() ? e.GetName() + " (itself)" : path;
    if (ImGui::BeginMenu((label + "##" + std::to_string((uint64_t)e.GetUUID())).c_str())) {
      for (int p = 0; p < (int)AnimProperty::Count; ++p) {
        const AnimProperty prop = (AnimProperty)p;
        if (!AnimBinding::Has(e, prop))
          continue;
        const bool exists = clip.FindTrack(path, prop) != nullptr;
        if (ImGui::MenuItem(AnimPropertyName(prop), nullptr, false, !exists)) {
          AnimTrack track;
          track.Path = path;
          track.Property = prop;
          clip.Tracks.push_back(track);
          AddKey(clip, clip.Tracks.size() - 1, target); // (starting from where it is now)
          Changed();
        }
      }
      ImGui::EndMenu();
    }
    for (UUID child : e.GetComponent<RelationshipComponent>().Children)
      if (Entity c = e.GetScene()->GetEntityByUUID(child))
        list(c, path.empty() ? c.GetName() : path + "/" + c.GetName());
  };
  list(target, "");
  ImGui::EndPopup();
}

void AnimationPanel::DrawTimeline(AnimationClip &clip, Entity target) {
  const float rowH = ImGui::GetFrameHeight() + 4.0f, rulerH = 22.0f, labelW = 250.0f;
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const ImVec2 avail = ImGui::GetContentRegionAvail();
  const float timelineX = origin.x + labelW;
  const float timelineW = std::max(avail.x - labelW, 50.0f);
  ImDrawList *dl = ImGui::GetWindowDrawList();
  ImGuiIO &io = ImGui::GetIO();
  auto timeToX = [&](float t) { return timelineX + 8.0f + t * m_PixelsPerSecond; };
  auto xToTime = [&](float x) { return (x - timelineX - 8.0f) / m_PixelsPerSecond; };
  auto snap = [&](float t) { return m_Snap > 0.0f ? std::round(t / m_Snap) * m_Snap : t; };

  // Ruler: seconds and their tenths; click or drag to scrub. Ctrl + wheel zooms.
  dl->AddRectFilled(ImVec2(timelineX, origin.y), ImVec2(timelineX + timelineW, origin.y + rulerH), IM_COL32(32, 32, 38, 255));
  const float step = m_PixelsPerSecond >= 300.0f ? 0.1f : m_PixelsPerSecond >= 60.0f ? 0.5f : 1.0f;
  dl->PushClipRect(ImVec2(timelineX, origin.y), ImVec2(timelineX + timelineW, origin.y + avail.y), true);
  for (float t = 0.0f; timeToX(t) < timelineX + timelineW && t <= clip.Duration + 1e-4f; t += step) {
    const bool whole = std::abs(t - std::round(t)) < 1e-3f;
    const float x = timeToX(t);
    dl->AddLine(ImVec2(x, origin.y + (whole ? 4.0f : 12.0f)), ImVec2(x, origin.y + rulerH), IM_COL32(120, 120, 130, 255));
    if (whole || step < 1.0f)
      dl->AddText(ImVec2(x + 3.0f, origin.y + 2.0f), IM_COL32(160, 160, 170, 255), std::format("{:.1f}", t).c_str());
  }
  // Past the end: shaded.
  const float endX = timeToX(clip.Duration);
  dl->AddRectFilled(ImVec2(endX, origin.y + rulerH), ImVec2(timelineX + timelineW, origin.y + avail.y), IM_COL32(0, 0, 0, 60));
  dl->PopClipRect();
  ImGui::SetCursorScreenPos(ImVec2(timelineX, origin.y));
  ImGui::InvisibleButton("##Ruler", ImVec2(timelineW, rulerH));
  if (ImGui::IsItemActive()) {
    m_Time = std::clamp(snap(xToTime(io.MousePos.x)), 0.0f, clip.Duration);
    m_Playing = false;
    m_NeedsApply = true;
  }

  // Tracks: a label column (mute, name, key and remove buttons) and their keys on the timeline.
  float y = origin.y + rulerH;
  int removeTrack = -1;
  for (int i = 0; i < (int)clip.Tracks.size(); ++i, y += rowH) {
    AnimTrack &track = clip.Tracks[i];
    ImGui::PushID(i);
    if (i % 2)
      dl->AddRectFilled(ImVec2(origin.x, y), ImVec2(timelineX + timelineW, y + rowH), IM_COL32(255, 255, 255, 8));
    ImGui::SetCursorScreenPos(ImVec2(origin.x + 2.0f, y + 2.0f));
    bool on = !track.Muted;
    if (ImGui::Checkbox("##On", &on)) {
      track.Muted = !on;
      Changed();
    }
    ImGui::SameLine();
    Entity e = AnimBinding::Resolve(target, track.Path);
    const std::string name = (track.Path.empty() ? "" : track.Path + " : ") + AnimPropertyName(track.Property);
    ImGui::AlignTextToFramePadding();
    if (target && (!e || !AnimBinding::Has(e, track.Property)))
      ImGui::TextColored(EditorTheme::Warning, "%s", name.c_str());
    else
      ImGui::TextUnformatted(name.c_str());
    if (ImGui::IsItemHovered() && target && !e)
      ImGui::SetTooltip("No object at this path under %s", target.GetName().c_str());
    ImGui::SetCursorScreenPos(ImVec2(timelineX - ImGui::GetFrameHeight() * 2.0f - 8.0f, y + 2.0f));
    ImGui::BeginDisabled(!target);
    if (ImGui::Button("+", ImVec2(ImGui::GetFrameHeight(), 0.0f)))
      AddKey(clip, i, target);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("Key the object's current value at the playhead");
    ImGui::SameLine(0.0f, 4.0f);
    if (ImGui::Button("x", ImVec2(ImGui::GetFrameHeight(), 0.0f)))
      removeTrack = i;
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Remove the track");

    // Keys: diamonds; drag to move, right-click for options. Double-click the row for a new key.
    ImGui::SetCursorScreenPos(ImVec2(timelineX, y));
    ImGui::InvisibleButton("##Row", ImVec2(timelineW, rowH));
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && target) {
      m_Time = std::clamp(snap(xToTime(io.MousePos.x)), 0.0f, clip.Duration);
      m_NeedsApply = true;
      AddKey(clip, i, target);
    }
    dl->PushClipRect(ImVec2(timelineX, y), ImVec2(timelineX + timelineW, y + rowH), true);
    // The curve's shape between keys, faintly (one line per eased segment).
    for (size_t k = 0; k + 1 < track.Keys.size(); ++k)
      dl->AddLine(ImVec2(timeToX(track.Keys[k].Time), y + rowH * 0.5f), ImVec2(timeToX(track.Keys[k + 1].Time), y + rowH * 0.5f),
                  track.Keys[k].Interpolation == AnimInterpolation::Step ? IM_COL32(120, 120, 120, 90) : IM_COL32(90, 160, 255, 90), 2.0f);
    dl->PopClipRect();
    int removeKey = -1;
    for (int k = 0; k < (int)track.Keys.size(); ++k) {
      AnimKey &key = track.Keys[k];
      const ImVec2 c(timeToX(key.Time), y + rowH * 0.5f);
      if (c.x < timelineX - 6.0f || c.x > timelineX + timelineW + 6.0f)
        continue;
      ImGui::PushID(k);
      ImGui::SetCursorScreenPos(ImVec2(c.x - 6.0f, c.y - 6.0f));
      ImGui::InvisibleButton("##Key", ImVec2(12.0f, 12.0f));
      const bool selected = m_SelTrack == i && m_SelKey == k;
      if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
        m_SelTrack = i;
        m_SelKey = k;
        m_Time = key.Time;
        m_NeedsApply = true;
      }
      if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f)) {
        key.Time = std::clamp(snap(xToTime(io.MousePos.x)), 0.0f, clip.Duration);
        m_Time = key.Time;
        m_DraggingKey = true;
        m_NeedsApply = true;
      }
      if (ImGui::IsItemDeactivated() && m_DraggingKey) { // (back in time order, the selection following it)
        m_DraggingKey = false;
        const float t = key.Time;
        track.SortKeys();
        for (int n = 0; n < (int)track.Keys.size(); ++n)
          if (track.Keys[n].Time == t)
            m_SelKey = n;
        Changed();
        ImGui::PopID();
        break;
      }
      if (ImGui::BeginPopupContextItem("##KeyMenu")) {
        for (int m = 0; m < 5; ++m)
          if (ImGui::MenuItem(AnimInterpolationName((AnimInterpolation)m), nullptr, (int)key.Interpolation == m,
                              !AnimPropertyIsDiscrete(track.Property) || m == (int)AnimInterpolation::Step)) {
            key.Interpolation = (AnimInterpolation)m;
            Changed();
          }
        ImGui::Separator();
        if (ImGui::MenuItem("Delete Key"))
          removeKey = k;
        ImGui::EndPopup();
      }
      const float r = selected || ImGui::IsItemHovered() ? 6.5f : 5.0f;
      const ImU32 color = selected ? IM_COL32(255, 210, 80, 255) : IM_COL32(220, 220, 230, 255);
      dl->AddQuadFilled(ImVec2(c.x, c.y - r), ImVec2(c.x + r, c.y), ImVec2(c.x, c.y + r), ImVec2(c.x - r, c.y), color);
      ImGui::PopID();
    }
    if (removeKey >= 0) {
      track.Keys.erase(track.Keys.begin() + removeKey);
      m_SelKey = -1;
      Changed();
    }
    ImGui::PopID();
  }
  if (removeTrack >= 0) {
    Restore(); // (its object goes back as it was)
    clip.Tracks.erase(clip.Tracks.begin() + removeTrack);
    m_SelTrack = m_SelKey = -1;
    Changed();
  }

  // Add a track.
  ImGui::SetCursorScreenPos(ImVec2(origin.x + 2.0f, y + 4.0f));
  if (ImGui::Button("+ Add Track"))
    ImGui::OpenPopup("AddTrack");
  DrawAddTrackPopup(clip, target);
  if (clip.Tracks.empty()) {
    ImGui::SameLine();
    ImGui::TextDisabled("Pick a property of the object (or of a child) to animate.");
  }

  // The playhead.
  const float px = timeToX(m_Time);
  if (px >= timelineX && px <= timelineX + timelineW) {
    dl->AddLine(ImVec2(px, origin.y), ImVec2(px, std::max(y, origin.y + rulerH + 40.0f)), IM_COL32(255, 90, 80, 255), 2.0f);
    dl->AddTriangleFilled(ImVec2(px - 6.0f, origin.y), ImVec2(px + 6.0f, origin.y), ImVec2(px, origin.y + 8.0f), IM_COL32(255, 90, 80, 255));
  }
  // Ctrl + wheel over the timeline: zoom.
  if (io.KeyCtrl && io.MouseWheel != 0.0f && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && io.MousePos.x > timelineX)
    m_PixelsPerSecond = std::clamp(m_PixelsPerSecond * (io.MouseWheel > 0.0f ? 1.15f : 1.0f / 1.15f), 10.0f, 4000.0f);
  ImGui::SetCursorScreenPos(ImVec2(origin.x, std::max(y + rowH + 8.0f, origin.y + rulerH)));
  ImGui::Dummy(ImVec2(1.0f, 1.0f));
}

void AnimationPanel::DrawKeyEditor(AnimationClip &clip) {
  if (m_SelTrack < 0 || m_SelTrack >= (int)clip.Tracks.size())
    return;
  AnimTrack &track = clip.Tracks[m_SelTrack];
  if (m_SelKey < 0 || m_SelKey >= (int)track.Keys.size())
    return;
  AnimKey &key = track.Keys[m_SelKey];
  ImGui::SeparatorText(("Key: " + std::string(AnimPropertyName(track.Property)) + " at " + std::format("{:.2f}", key.Time) + " s").c_str());
  bool changed = false;
  ImGui::SetNextItemWidth(120.0f);
  if (ImGui::DragFloat("Time", &key.Time, 0.01f, 0.0f, clip.Duration, "%.3f s")) {
    key.Time = std::clamp(key.Time, 0.0f, clip.Duration);
    changed = true;
  }
  ImGui::SameLine();
  const int n = AnimPropertyComponents(track.Property);
  if (track.Property == AnimProperty::SpriteRegion) {
    ImGui::SetNextItemWidth(220.0f);
    changed |= ImGui::InputText("Frame (region)", &key.Text);
  } else if (track.Property == AnimProperty::Active) {
    bool on = key.Value.x > 0.5f;
    if (ImGui::Checkbox("On", &on)) {
      key.Value.x = on ? 1.0f : 0.0f;
      changed = true;
    }
  } else if (n == 4) {
    ImGui::SetNextItemWidth(260.0f);
    changed |= ImGui::ColorEdit4("Value", &key.Value.x);
  } else {
    ImGui::SetNextItemWidth(260.0f);
    changed |= ImGui::DragScalarN("Value", ImGuiDataType_Float, &key.Value.x, n, 0.01f);
  }
  ImGui::SameLine();
  ImGui::SetNextItemWidth(120.0f);
  int interp = (int)key.Interpolation;
  if (!AnimPropertyIsDiscrete(track.Property) &&
      ImGui::Combo("To Next", &interp, "Linear\0Step\0Ease In\0Ease Out\0Ease In-Out\0")) {
    key.Interpolation = (AnimInterpolation)interp;
    changed = true;
  }
  if (changed) {
    if (ImGui::IsItemDeactivatedAfterEdit() || !ImGui::IsAnyItemActive())
      track.SortKeys();
    Changed();
  }
}

void AnimationPanel::OnImGuiRender(bool &isOpen) {
  CE_PROFILE_FUNCTION();
  ImGui::SetNextWindowSize(ImVec2(900.0f, 360.0f), ImGuiCond_FirstUseEver);
  Ref<AnimationClip> clip = GetClip();
  std::string title = "Animation";
  if (clip)
    title += " - " + Project::GetActive()->GetEditorAssetManager()->GetMetaData(m_Clip).AssetName;
  if (clip && Project::GetActive()->GetEditorAssetManager()->IsDirty(m_Clip))
    title += " *";
  if (m_Recording)
    title += "  [REC]";
  title += "###AnimationPanel";
  const bool visible = ImGui::Begin(title.c_str(), &isOpen);
  if (!isOpen || !visible) {
    m_Playing = false; // (closed: OnClosed puts the object back)
    ImGui::End();
    return;
  }

  // The object: the Hierarchy's selection (unless locked).
  if (!m_LockTarget)
    if (auto hierarchy = PanelManager::FindPanel<SceneHierarchyPanel>("SceneHierarchyPanel")) {
      Entity selected = hierarchy->GetSelectedEntity();
      const UUID id = selected && m_Context && m_Context->GetEntityByUUID(selected.GetUUID()) ? selected.GetUUID() : UUID(0);
      if (id != m_Target) {
        Restore();
        m_Target = id;
        m_NeedsApply = true;
      }
    }
  Entity target = GetTarget();

  if (!clip) {
    ImGui::TextDisabled("No clip open. Double-click an animation in the Assets panel, or make one:");
    ImGui::TextDisabled("Assets panel > right-click > Create Animation > Animation Clip.");
    ImGui::End();
    return;
  }
  if (m_Context && m_Context->IsRunning()) {
    Restore();
    ImGui::TextDisabled("Stop the game to edit animations (the Animator is playing them).");
    ImGui::End();
    return;
  }

  // Recording: key what changed since last frame (not while playing back).
  if (m_Recording && !target)
    m_Recording = false;
  if (m_Recording && !m_Playing)
    RecordChanges(*clip, target, GetSelected());

  // Playback.
  if (m_Playing) {
    m_Time += ImGui::GetIO().DeltaTime;
    if (m_Time > clip->Duration) {
      if (clip->Loop)
        m_Time = std::fmod(m_Time, std::max(clip->Duration, 1e-3f));
      else {
        m_Time = clip->Duration;
        m_Playing = false;
      }
    }
    m_NeedsApply = true;
  }
  if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput) {
    if (ImGui::IsKeyPressed(ImGuiKey_Space, false))
      m_Playing = !m_Playing;
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_S))
      Project::GetActive()->GetEditorAssetManager()->SaveAsset(m_Clip);
    if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) && m_SelTrack >= 0 && m_SelTrack < (int)clip->Tracks.size() &&
        m_SelKey >= 0 && m_SelKey < (int)clip->Tracks[m_SelTrack].Keys.size()) {
      clip->Tracks[m_SelTrack].Keys.erase(clip->Tracks[m_SelTrack].Keys.begin() + m_SelKey);
      m_SelKey = -1;
      Changed();
    }
  }

  DrawToolbar(*clip);
  ImGui::Separator();
  const float editorH = m_SelKey >= 0 ? ImGui::GetFrameHeightWithSpacing() * 2.0f + 8.0f : 0.0f;
  if (ImGui::BeginChild("##Timeline", ImVec2(0.0f, -editorH), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollWithMouse))
    DrawTimeline(*clip, target);
  ImGui::EndChild();
  DrawKeyEditor(*clip);

  if (m_NeedsApply) {
    ApplyPreview(*clip, target);
    m_NeedsApply = false;
    if (m_Recording) // (the preview moved things: that's not an edit)
      TakeBaseline(GetSelected());
  }
  if (m_Recording) { // a red frame round the panel while it records
    const ImVec2 a = ImGui::GetWindowPos(), b(a.x + ImGui::GetWindowWidth(), a.y + ImGui::GetWindowHeight());
    ImGui::GetForegroundDrawList()->AddRect(a, b, IM_COL32(220, 50, 45, 255), 0.0f, 0, 2.0f);
  }
  ImGui::End();
}

} // namespace CatEngine
