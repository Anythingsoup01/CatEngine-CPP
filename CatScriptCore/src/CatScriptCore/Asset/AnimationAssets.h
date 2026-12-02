#pragma once

#include "CatScriptCore/InternalCalls/InternalCalls.h"

#include <cstdint>

namespace CatEngine {

// An animation clip in the project (a script field: drop one on it in the Inspector).
struct AnimationClip {
protected:
  uint64_t m_AssetID = 0;
public:
  AnimationClip() = default;
  AnimationClip(const uint64_t &assetID) : m_AssetID(assetID) {}
  const uint64_t &GetAssetID() const { return m_AssetID; }
  operator bool() const { return m_AssetID != 0; }

  float GetDuration() const { return AnimationClip_GetDuration(m_AssetID); } // seconds
  bool IsLooping() const { return AnimationClip_IsLooping(m_AssetID); }
};

// An animator controller in the project (give it to an Animator to swap its state machine).
struct AnimatorController {
protected:
  uint64_t m_AssetID = 0;
public:
  AnimatorController() = default;
  AnimatorController(const uint64_t &assetID) : m_AssetID(assetID) {}
  const uint64_t &GetAssetID() const { return m_AssetID; }
  operator bool() const { return m_AssetID != 0; }
};

}
