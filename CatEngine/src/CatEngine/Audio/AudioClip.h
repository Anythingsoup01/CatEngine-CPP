#pragma once

#include "CatEngine/AssetManager/Asset.h"

#include <filesystem>

namespace CatEngine {

// A sound file (.wav, .mp3, .flac, .ogg). Played through the AudioEngine, which streams or decodes
// it itself: the asset only knows where it is and what's in it.
class AudioClip : public Asset {
public:
  static AssetType GetStaticType() { return AssetType::AudioClip; }
  AssetType GetType() const override { return GetStaticType(); }

  const std::filesystem::path &GetPath() const { return m_Path; } // absolute
  float GetDuration() const { return m_Duration; }                // seconds
  uint32_t GetSampleRate() const { return m_SampleRate; }
  uint32_t GetChannels() const { return m_Channels; }

  // Reads the file's length and format; null (and logs) if it isn't a sound miniaudio can read.
  static Ref<AudioClip> Load(const std::filesystem::path &path);

private:
  std::filesystem::path m_Path;
  float m_Duration = 0.0f;
  uint32_t m_SampleRate = 0, m_Channels = 0;
};

} // namespace CatEngine
