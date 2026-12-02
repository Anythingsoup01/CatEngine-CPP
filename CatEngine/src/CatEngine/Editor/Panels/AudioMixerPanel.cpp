#include "cepch.h" // IWYU pragma: keep
#include "CatEngine/Editor/ImGui/CEImGui.h"

#include "AudioMixerPanel.h"

#include "CatEngine/Audio/AudioEngine.h"
#include "CatEngine/Project/Project.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

namespace CatEngine {

// The fader's travel: most of it around the useful levels, 0 dB about two thirds up.
static float DbToFader(float db) {
  if (db <= AudioMixerSettings::kMinDb)
    return 0.0f;
  return std::clamp(std::pow(10.0f, (db - AudioMixerSettings::kMaxDb) / 60.0f), 0.0f, 1.0f);
}
static float FaderToDb(float t) {
  if (t <= 0.0005f)
    return AudioMixerSettings::kMinDb;
  return std::clamp(AudioMixerSettings::kMaxDb + 60.0f * std::log10(t), AudioMixerSettings::kMinDb, AudioMixerSettings::kMaxDb);
}

// Whether `bus` sends (through any chain) to `target`.
static bool SendsTo(const AudioMixerSettings &mixer, const std::string &bus, const std::string &target) {
  const AudioBus *b = mixer.Find(bus);
  for (size_t guard = 0; b && guard <= mixer.Buses.size(); ++guard) {
    if (b->Output == target)
      return true;
    b = mixer.Find(b->Output);
  }
  return false;
}

void AudioMixerPanel::DrawMeter(const std::string &bus, const glm::vec2 &min, const glm::vec2 &max) {
  MeterState &m = m_Meters[bus];
  const float dt = ImGui::GetIO().DeltaTime;
  const glm::vec2 peak = AudioEngine::TakePeak(bus);
  for (int side = 0; side < 2; ++side) {
    m.Level[side] = std::max(peak[side], m.Level[side] * std::pow(0.02f, dt)); // (falls ~34 dB a second)
    if (peak[side] >= m.Hold[side]) {
      m.Hold[side] = peak[side];
      m.HoldTime[side] = 1.5f;
    } else if ((m.HoldTime[side] -= dt) <= 0.0f) {
      m.Hold[side] = std::max(m.Hold[side] * std::pow(0.05f, dt), 0.0f);
    }
  }
  ImDrawList *dl = ImGui::GetWindowDrawList();
  const float gap = 2.0f, w = (max.x - min.x - gap) * 0.5f, h = max.y - min.y;
  for (int side = 0; side < 2; ++side) {
    const float x0 = min.x + side * (w + gap);
    dl->AddRectFilled(ImVec2(x0, min.y), ImVec2(x0 + w, max.y), IM_COL32(18, 18, 22, 255), 2.0f);
    const float level = DbToFader(AudioMixerSettings::ToDb(m.Level[side]));
    // Green to -12 dB, yellow to 0, red above.
    const float yellowAt = DbToFader(-12.0f), redAt = DbToFader(0.0f);
    auto band = [&](float from, float to, ImU32 color) {
      const float a = std::min(level, from), b = std::min(level, to);
      if (b > a)
        dl->AddRectFilled(ImVec2(x0, max.y - b * h), ImVec2(x0 + w, max.y - a * h), color);
    };
    band(0.0f, yellowAt, IM_COL32(70, 200, 90, 255));
    band(yellowAt, redAt, IM_COL32(225, 200, 60, 255));
    band(redAt, 1.0f, IM_COL32(235, 70, 60, 255));
    const float hold = DbToFader(AudioMixerSettings::ToDb(m.Hold[side]));
    if (hold > 0.0f)
      dl->AddLine(ImVec2(x0, max.y - hold * h), ImVec2(x0 + w, max.y - hold * h),
                  hold >= redAt ? IM_COL32(255, 90, 80, 255) : IM_COL32(230, 230, 230, 200), 2.0f);
  }
}

bool AudioMixerPanel::DrawStrip(size_t index, float height) {
  AudioMixerSettings &mixer = Project::GetConfig().Audio;
  AudioBus &bus = mixer.Buses[index];
  const bool master = bus.Name == "Master";
  bool finished = false;
  const float width = 96.0f;

  ImGui::PushID((int)index);
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4.0f, 5.0f));
  ImGui::BeginChild("##Strip", ImVec2(width, height), ImGuiChildFlags_Borders,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  const float inner = ImGui::GetContentRegionAvail().x;

  // Name (double-click to rename; Master can't be).
  if (m_Renaming == index) {
    ImGui::SetNextItemWidth(inner);
    if (ImGui::IsWindowAppearing() || !ImGui::IsAnyItemActive())
      ImGui::SetKeyboardFocusHere();
    if (ImGui::InputText("##Name", &m_RenameBuffer, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll) ||
        ImGui::IsItemDeactivated()) {
      const std::string old = bus.Name;
      if (!m_RenameBuffer.empty() && m_RenameBuffer != old && !mixer.Find(m_RenameBuffer)) {
        for (AudioBus &other : mixer.Buses) // (whatever sent to it still does)
          if (other.Output == old)
            other.Output = m_RenameBuffer;
        mixer.Buses[index].Name = m_RenameBuffer;
        finished = true;
      }
      m_Renaming = SIZE_MAX;
    }
  } else {
    const ImVec2 size(inner, ImGui::GetFrameHeight());
    ImGui::PushStyleColor(ImGuiCol_Button, master ? EditorTheme::HeaderActive : EditorTheme::Header);
    ImGui::Button(bus.Name.c_str(), size);
    ImGui::PopStyleColor();
    if (!master && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
      m_Renaming = index;
      m_RenameBuffer = bus.Name;
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip(master ? "Everything ends up here, then the speakers" : "Double-click to rename; right-click for more");
  }

  // Pan: a knob (drag up / down or sideways; double-click centres it).
  {
    const float radius = 13.0f;
    const ImVec2 cursor = ImGui::GetCursorScreenPos();
    const ImVec2 center(cursor.x + inner * 0.5f, cursor.y + radius + 2.0f);
    ImGui::InvisibleButton("##Pan", ImVec2(inner, radius * 2.0f + 4.0f));
    if (ImGui::IsItemActive()) {
      const ImVec2 d = ImGui::GetIO().MouseDelta;
      bus.Pan = std::clamp(bus.Pan + (d.x - d.y) * 0.01f, -1.0f, 1.0f);
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
      bus.Pan = 0.0f;
      finished = true;
    }
    finished |= ImGui::IsItemDeactivatedAfterEdit() || (ImGui::IsItemDeactivated() && ImGui::GetIO().MouseDragMaxDistanceSqr[0] > 0.0f);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddCircleFilled(center, radius, IM_COL32(40, 40, 46, 255), 24);
    const float start = IM_PI * 0.75f, sweep = IM_PI * 1.5f;
    dl->PathArcTo(center, radius - 2.0f, start, start + sweep, 24);
    dl->PathStroke(IM_COL32(70, 70, 78, 255), 0, 3.0f);
    const float mid = start + sweep * 0.5f, at = start + sweep * (bus.Pan * 0.5f + 0.5f);
    dl->PathArcTo(center, radius - 2.0f, std::min(mid, at), std::max(mid, at), 16);
    dl->PathStroke(IM_COL32(90, 170, 255, 255), 0, 3.0f);
    dl->AddLine(center, ImVec2(center.x + std::cos(at) * (radius - 4.0f), center.y + std::sin(at) * (radius - 4.0f)),
                IM_COL32(230, 230, 235, 255), 2.0f);
    if (ImGui::IsItemHovered() || ImGui::IsItemActive())
      ImGui::SetTooltip(std::abs(bus.Pan) < 0.005f ? "Pan: centre" : "Pan: %.0f%% %s", std::abs(bus.Pan) * 100.0f, bus.Pan < 0.0f ? "left" : "right");
  }

  // Fader and meter, side by side.
  const float bottomRows = ImGui::GetFrameHeight() * (master ? 2.0f : 3.0f) + 5.0f * (master ? 2.0f : 3.0f) + 18.0f;
  const float faderHeight = std::max(ImGui::GetContentRegionAvail().y - bottomRows, 60.0f);
  {
    const ImVec2 cursor = ImGui::GetCursorScreenPos();
    const float faderW = inner * 0.5f;
    ImGui::InvisibleButton("##Fader", ImVec2(faderW, faderHeight));
    const float pad = 8.0f, travel = faderHeight - pad * 2.0f;
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f)) {
      const float t = 1.0f - (ImGui::GetIO().MousePos.y - cursor.y - pad) / travel;
      bus.VolumeDb = FaderToDb(std::clamp(t, 0.0f, 1.0f));
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
      bus.VolumeDb = 0.0f;
      finished = true;
    }
    finished |= ImGui::IsItemDeactivated() && ImGui::GetIO().MouseDragMaxDistanceSqr[0] > 0.0f;
    // Mouse wheel: half a dB a notch.
    if (ImGui::IsItemHovered() && ImGui::GetIO().MouseWheel != 0.0f) {
      bus.VolumeDb = std::clamp(bus.VolumeDb + ImGui::GetIO().MouseWheel * 0.5f, AudioMixerSettings::kMinDb, AudioMixerSettings::kMaxDb);
      finished = true;
    }
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float cx = cursor.x + faderW * 0.5f;
    dl->AddRectFilled(ImVec2(cx - 2.0f, cursor.y + pad), ImVec2(cx + 2.0f, cursor.y + pad + travel), IM_COL32(15, 15, 18, 255), 2.0f);
    for (float db : {12.0f, 6.0f, 0.0f, -6.0f, -12.0f, -24.0f, -48.0f}) { // scale marks
      const float y = cursor.y + pad + (1.0f - DbToFader(db)) * travel;
      dl->AddLine(ImVec2(cursor.x + 2.0f, y), ImVec2(cursor.x + 7.0f, y), IM_COL32(120, 120, 130, 255));
      if (db == 0.0f)
        dl->AddLine(ImVec2(cursor.x + faderW - 7.0f, y), ImVec2(cursor.x + faderW - 2.0f, y), IM_COL32(120, 120, 130, 255));
    }
    const float y = cursor.y + pad + (1.0f - DbToFader(bus.VolumeDb)) * travel;
    const bool hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
    dl->AddRectFilled(ImVec2(cx - 12.0f, y - 6.0f), ImVec2(cx + 12.0f, y + 6.0f), hot ? IM_COL32(215, 215, 222, 255) : IM_COL32(175, 175, 185, 255), 3.0f);
    dl->AddLine(ImVec2(cx - 10.0f, y), ImVec2(cx + 10.0f, y), IM_COL32(40, 40, 46, 255), 2.0f);
    ImGui::SameLine();
    const ImVec2 meterMin = ImGui::GetCursorScreenPos();
    DrawMeter(bus.Name, {meterMin.x + 4.0f, meterMin.y + pad}, {meterMin.x + inner - faderW - 4.0f, meterMin.y + pad + travel});
    ImGui::Dummy(ImVec2(inner - faderW - 4.0f, faderHeight));
  }

  // Level readout.
  const std::string level = bus.VolumeDb <= AudioMixerSettings::kMinDb ? "-inf dB" : std::format("{:+.1f} dB", bus.VolumeDb);
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (inner - ImGui::CalcTextSize(level.c_str()).x) * 0.5f);
  ImGui::TextDisabled("%s", level.c_str());

  // Mute / Solo.
  const float half = (inner - 4.0f) * 0.5f;
  auto toggle = [&](const char *label, bool &value, ImVec4 on, const char *tip) {
    ImGui::PushStyleColor(ImGuiCol_Button, value ? on : EditorTheme::Button);
    ImGui::PushStyleColor(ImGuiCol_Text, value ? ImVec4(0.08f, 0.08f, 0.1f, 1.0f) : ImGui::GetStyleColorVec4(ImGuiCol_Text));
    if (ImGui::Button(label, ImVec2(half, 0.0f))) {
      value = !value;
      finished = true;
    }
    ImGui::PopStyleColor(2);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("%s", tip);
  };
  toggle("M", bus.Mute, ImVec4(0.95f, 0.45f, 0.35f, 1.0f), "Mute");
  ImGui::SameLine(0.0f, 4.0f);
  if (master)
    ImGui::Dummy(ImVec2(half, 0.0f));
  else
    toggle("S", bus.Solo, ImVec4(0.95f, 0.85f, 0.35f, 1.0f), "Solo: only soloed buses play");

  // Output.
  if (!master) {
    ImGui::SetNextItemWidth(inner);
    if (ImGui::BeginCombo("##Output", ("> " + bus.Output).c_str(), ImGuiComboFlags_HeightLarge)) {
      for (const AudioBus &other : mixer.Buses) {
        // (not itself, nor a bus that already sends to it: that would loop)
        if (other.Name == bus.Name || SendsTo(mixer, other.Name, bus.Name))
          continue;
        if (ImGui::Selectable(other.Name.c_str(), other.Name == bus.Output)) {
          mixer.Buses[index].Output = other.Name;
          finished = true;
        }
      }
      ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Where this bus sends its sound");
  }
  ImGui::EndChild();
  ImGui::PopStyleVar();

  if (!master && ImGui::BeginPopupContextItem("##StripMenu")) {
    if (ImGui::MenuItem("Rename")) {
      m_Renaming = index;
      m_RenameBuffer = bus.Name;
    }
    if (ImGui::MenuItem("Reset")) {
      AudioBus &b = mixer.Buses[index];
      b.VolumeDb = 0.0f;
      b.Pan = 0.0f;
      b.Mute = b.Solo = false;
      finished = true;
    }
    if (ImGui::MenuItem("Delete")) {
      const std::string name = bus.Name, output = bus.Output;
      for (AudioBus &other : mixer.Buses) // (what sent to it now sends where it did)
        if (other.Output == name)
          other.Output = output;
      mixer.Buses.erase(mixer.Buses.begin() + (long)index);
      m_Meters.erase(name);
      finished = true;
    }
    ImGui::EndPopup();
  }
  ImGui::PopID();
  return finished;
}

void AudioMixerPanel::OnImGuiRender(bool &isOpen) {
  CE_PROFILE_FUNCTION();
  ImGui::SetNextWindowSize(ImVec2(760.0f, 420.0f), ImGuiCond_FirstUseEver); // (floating, the first time)
  ImGui::SetNextWindowSizeConstraints(ImVec2(260.0f, 300.0f), ImVec2(FLT_MAX, FLT_MAX));
  if (!ImGui::Begin("Audio Mixer###AudioMixerPanel", &isOpen)) {
    ImGui::End();
    return;
  }
  if (!Project::GetActive()) {
    ImGui::TextDisabled("No project open.");
    ImGui::End();
    return;
  }
  AudioMixerSettings &mixer = Project::GetConfig().Audio;
  bool finished = false;

  if (ImGui::Button("+ Bus")) {
    std::string name = "Bus";
    for (int n = 1; mixer.Find(name); ++n)
      name = "Bus " + std::to_string(n);
    mixer.Buses.push_back(AudioBus{name, 0.0f, 0.0f, false, false, "Master"});
    finished = true;
  }
  ImGui::SameLine();
  if (!AudioEngine::IsAvailable())
    ImGui::TextColored(EditorTheme::Warning, "No audio device: changes are saved, but nothing plays.");
  else
    ImGui::TextDisabled("Double-click a fader for 0 dB, the pan knob to centre it. Right-click a bus for more.");

  // The buses left to right, Master apart on the right.
  const float height = ImGui::GetContentRegionAvail().y;
  const float masterWidth = 96.0f + ImGui::GetStyle().ItemSpacing.x * 2.0f + 4.0f;
  ImGui::BeginChild("##Buses", ImVec2(ImGui::GetContentRegionAvail().x - masterWidth, height), ImGuiChildFlags_None,
                    ImGuiWindowFlags_HorizontalScrollbar);
  const float stripHeight = ImGui::GetContentRegionAvail().y - ImGui::GetStyle().ScrollbarSize;
  size_t drawn = 0;
  for (size_t i = 0; i < mixer.Buses.size(); ++i) {
    if (mixer.Buses[i].Name == "Master")
      continue;
    if (drawn++ > 0)
      ImGui::SameLine();
    const size_t before = mixer.Buses.size();
    finished |= DrawStrip(i, stripHeight);
    if (mixer.Buses.size() != before)
      break; // (one was deleted: the rest draw next frame)
  }
  if (drawn == 0)
    ImGui::TextDisabled("Only Master so far: add buses (Music, Effects, Voice...)\nand set each Audio Source's Output Bus.");
  ImGui::EndChild();
  ImGui::SameLine();
  ImGui::BeginChild("##Master", ImVec2(0.0f, height));
  for (size_t i = 0; i < mixer.Buses.size(); ++i)
    if (mixer.Buses[i].Name == "Master") {
      finished |= DrawStrip(i, stripHeight);
      break;
    }
  ImGui::EndChild();

  if (finished)
    Project::SaveActive();
  ImGui::End();
}

} // namespace CatEngine
