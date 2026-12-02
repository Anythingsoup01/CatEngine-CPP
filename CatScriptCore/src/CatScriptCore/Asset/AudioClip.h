#pragma once

#include "CatScriptCore/InternalCalls/InternalCalls.h"

#include <cstdint>

namespace CatEngine {

// A sound file in the project (a script field: drop one on it in the Inspector).
struct AudioClip {
protected:
  uint64_t m_AssetID = 0;
public:
  AudioClip() = default;
  AudioClip(const uint64_t &assetID) : m_AssetID(assetID) {}
  const uint64_t &GetAssetID() const { return m_AssetID; }
  operator bool() const { return m_AssetID != 0; }

  float GetDuration() const { return AudioClip_GetDuration(m_AssetID); } // seconds
};

}
