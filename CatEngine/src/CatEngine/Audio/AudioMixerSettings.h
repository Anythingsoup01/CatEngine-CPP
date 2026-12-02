#pragma once

#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace CatEngine {

// One channel strip of the mixer: what's played into it is mixed, then sent to its Output bus.
struct AudioBus {
  std::string Name;
  float VolumeDb = 0.0f;           // -80 (silent) to +12
  float Pan = 0.0f;                // -1 left, 1 right
  bool Mute = false;
  bool Solo = false;
  std::string Output = "Master";   // (Master's own output is the speakers)

  bool operator==(const AudioBus &) const = default;
};

// The project's mixer (Window > Audio Mixer), saved in the project file. Buses[0] is Master.
struct AudioMixerSettings {
  std::vector<AudioBus> Buses{AudioBus{"Master", 0.0f, 0.0f, false, false, ""}};

  bool operator==(const AudioMixerSettings &) const = default;

  static constexpr float kMinDb = -80.0f, kMaxDb = 12.0f;
  static float ToLinear(float db) { return db <= kMinDb ? 0.0f : std::pow(10.0f, db / 20.0f); }
  static float ToDb(float linear) { return linear <= 0.0001f ? kMinDb : 20.0f * std::log10(linear); }

  const AudioBus *Find(const std::string &name) const {
    for (const AudioBus &b : Buses)
      if (b.Name == name)
        return &b;
    return nullptr;
  }
  AudioBus *Find(const std::string &name) { return const_cast<AudioBus *>(std::as_const(*this).Find(name)); }
};

} // namespace CatEngine
