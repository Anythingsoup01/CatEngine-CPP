#pragma once

#include "CatScriptCore/InternalCalls/InternalCalls.h"
#include "CatScriptCore/Asset/AudioClip.h"

#include <string>

namespace CatEngine {

// The live mix (the Audio Mixer's buses). Changes last until play stops; the project's own mix
// is what the Audio Mixer panel sets.
struct Audio {
  static void SetBusVolume(const std::string &bus, float db) { Audio_SetBusVolume(bus.c_str(), db); } // -80 (silent) to +12
  static float GetBusVolume(const std::string &bus) { return Audio_GetBusVolume(bus.c_str()); }
  static void SetBusMute(const std::string &bus, bool mute) { Audio_SetBusMute(bus.c_str(), mute); }
  // A clip played once, on its own, into a bus (UI clicks, pickups...).
  static void PlayOneShot(const AudioClip &clip, const std::string &bus = "Master", float volume = 1.0f) {
    Audio_PlayClip(clip.GetAssetID(), bus.c_str(), volume);
  }
};

} // namespace CatEngine
