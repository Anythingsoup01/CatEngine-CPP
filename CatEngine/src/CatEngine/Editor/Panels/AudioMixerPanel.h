#pragma once

#include "CatEngine/Editor/EditorPanel.h"

#include <glm/glm.hpp>

#include <string>
#include <unordered_map>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// The project's audio mixer, laid out like a mixing desk: a channel strip per bus (fader, level
// meter, pan, mute / solo, where it outputs), Master on the right. Changes are heard straight
// away and saved with the project. Audio Sources pick their bus in the Inspector.
// ---------------------------------------------------------------------------------------------
class AudioMixerPanel : public EditorPanel {
public:
  void OnImGuiRender(bool &isOpen) override;

private:
  // Returns true when an edit finished (the project is saved then).
  bool DrawStrip(size_t index, float height);
  void DrawMeter(const std::string &bus, const glm::vec2 &min, const glm::vec2 &max);

  struct MeterState {
    glm::vec2 Level{0.0f}; // shown level (falls back smoothly)
    glm::vec2 Hold{0.0f};  // peak hold
    glm::vec2 HoldTime{0.0f};
  };
  std::unordered_map<std::string, MeterState> m_Meters;
  size_t m_Renaming = SIZE_MAX;
  std::string m_RenameBuffer;
};

} // namespace CatEngine
