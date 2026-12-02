#pragma once

#include "CatScriptCore/InternalCalls/InternalCalls.h"
#include "CatScriptCore/Scene/Component/Property.h"
#include "CatScriptCore/Asset/AudioClip.h"

#include <cstdint>

namespace CatEngine {

// Plays its audio clip, into a mixer bus (see the Audio Mixer).
struct AudioSource {
  // Whether it belongs to an object (one from a missing component or field is empty).
  explicit operator bool() const { return m_EntityID != 0; }
public:
  AudioSource() = default;
  AudioSource(uint64_t entityID) : m_EntityID(entityID) {}

  void Play() const { AudioSource_Play(m_EntityID); }   // from where it was paused, or the start
  void Pause() const { AudioSource_Pause(m_EntityID); }
  void Stop() const { AudioSource_Stop(m_EntityID); }   // and back to the start
  bool IsPlaying() const { return AudioSource_IsPlaying(m_EntityID); }
  // The clip once more on top of whatever is playing (footsteps, shots): it plays to the end by itself.
  void PlayOneShot(float volume = 1.0f) const { AudioSource_PlayOneShot(m_EntityID, volume); }

  AudioClip GetClip() const { return AudioClip(AudioSource_GetClip(m_EntityID)); }
  void SetClip(const AudioClip &clip) const { AudioSource_SetClip(m_EntityID, clip.GetAssetID()); } // (stops what was playing)
  float GetTime() const { return AudioSource_GetTime(m_EntityID); } // seconds into the clip

  Property<float> volume() const { return {m_EntityID, AudioSource_GetVolume, AudioSource_SetVolume}; }
  Property<float> pitch() const { return {m_EntityID, AudioSource_GetPitch, AudioSource_SetPitch}; }
  Property<bool> loop() const { return {m_EntityID, AudioSource_GetLoop, AudioSource_SetLoop}; }

  static constexpr const char *TypeName = "AudioSource";
  uint64_t GetEntityID() const { return m_EntityID; }
  template <typename F> void ForEachField(F &&field) const {
    field("volume", volume());
    field("pitch", pitch());
    field("loop", loop());
  }

private:
  uint64_t m_EntityID = 0;
};

} // namespace CatEngine
