#pragma once

#include "AudioMixerSettings.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// Sound output (miniaudio). Every sound plays into a mixer bus; each bus is a group that mixes
// its inputs, meters them and sends them on to its Output bus, ending at Master and the speakers:
//
//   sound ─┐
//   sound ─┼─> [Music group] -> meter ─┐
//          │                           ├─> [Master group] -> meter -> speakers
//   sound ─┴─> [SFX group]   -> meter ─┘
//
// The mixer is the active project's (ProjectConfig::Audio): changes there apply on the next Update.
// Without an audio device everything here quietly does nothing.
// ---------------------------------------------------------------------------------------------
class AudioEngine {
public:
  using SoundID = uint32_t; // 0 = none

  static bool Init();
  static void Shutdown();
  static bool IsAvailable();
  // Once a frame: picks up mixer changes.
  static void Update();

  // ---- Mixer ----
  // The level a bus played at since the last call (0..1, linear peak), per side.
  static glm::vec2 TakePeak(const std::string &bus);
  // From scripts: changes the live mix only (not the project's settings).
  static void SetBusVolume(const std::string &bus, float db);
  static float GetBusVolume(const std::string &bus);
  static void SetBusMute(const std::string &bus, bool mute);
  static void ResetBusOverrides(); // (when play stops: back to the project's mix)

  // ---- Sounds ----
  static SoundID CreateSound(const std::filesystem::path &file, const std::string &bus, bool spatial);
  static void DestroySound(SoundID id);
  static void Play(SoundID id);   // from where it was paused, or the start once it's finished
  static void Pause(SoundID id);
  static void Stop(SoundID id);   // and back to the start
  static bool IsPlaying(SoundID id);
  static void SetVolume(SoundID id, float linear);
  static void SetPitch(SoundID id, float pitch);
  static void SetLooping(SoundID id, bool loop);
  static void SetPosition(SoundID id, const glm::vec3 &position);
  static void SetRange(SoundID id, float minDistance, float maxDistance);
  static void SetBus(SoundID id, const std::string &bus);
  static float GetCursor(SoundID id); // seconds in

  // Fire and forget: plays to the end on the bus, then frees itself.
  static void PlayOneShot(const std::filesystem::path &file, const std::string &bus, float volume = 1.0f);

  static void SetListener(const glm::vec3 &position, const glm::vec3 &forward, const glm::vec3 &up);

  // ---- Editor preview (the Inspector's play button): one sound at a time, on Master ----
  static void PlayPreview(const std::filesystem::path &file);
  static void StopPreview();
  static bool IsPreviewing(const std::filesystem::path &file);

private:
  static std::vector<SoundID> &OneShots();
  static void ReapOneShots();
};

} // namespace CatEngine
