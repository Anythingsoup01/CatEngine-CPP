#pragma once

#include "CatScriptCore/Asset/AnimationAssets.h"
#include "CatScriptCore/InternalCalls/InternalCalls.h"
#include "CatScriptCore/Scene/Component/Property.h"

#include <cstdint>
#include <string>

namespace CatEngine {

// Plays an Animator Controller: set its parameters and its transitions pick the clip.
struct Animator {
  explicit operator bool() const { return m_EntityID != 0; }
public:
  Animator() = default;
  Animator(uint64_t entityID) : m_EntityID(entityID) {}

  // ---- Parameters (as named in the Animator panel) ----
  void SetFloat(const std::string &name, float value) const { Animator_SetFloat(m_EntityID, name.c_str(), value); }
  void SetInt(const std::string &name, int value) const { Animator_SetFloat(m_EntityID, name.c_str(), (float)value); }
  void SetBool(const std::string &name, bool value) const { Animator_SetFloat(m_EntityID, name.c_str(), value ? 1.0f : 0.0f); }
  void SetTrigger(const std::string &name) const { Animator_SetTrigger(m_EntityID, name.c_str(), true); }
  void ResetTrigger(const std::string &name) const { Animator_SetTrigger(m_EntityID, name.c_str(), false); }
  float GetFloat(const std::string &name) const { return Animator_GetFloat(m_EntityID, name.c_str()); }
  int GetInt(const std::string &name) const { return (int)Animator_GetFloat(m_EntityID, name.c_str()); }
  bool GetBool(const std::string &name) const { return Animator_GetFloat(m_EntityID, name.c_str()) > 0.5f; }

  // ---- States ----
  // Straight to a state (blending over `blend` seconds), whatever the transitions say.
  void Play(const std::string &state, float blend = 0.0f) const { Animator_Play(m_EntityID, state.c_str(), blend); }
  bool IsInState(const std::string &state) const { return Animator_IsInState(m_EntityID, state.c_str()); }
  std::string GetStateName() const { return Animator_GetStateName(m_EntityID); }
  float GetStateTime() const { return Animator_GetStateTime(m_EntityID); } // seconds into it
  bool IsInTransition() const { return Animator_IsInTransition(m_EntityID); }

  Property<float> speed() const { return {m_EntityID, Animator_GetSpeed, Animator_SetSpeed}; }
  AnimatorController GetController() const { return AnimatorController(Animator_GetController(m_EntityID)); }
  void SetController(const AnimatorController &controller) const { Animator_SetController(m_EntityID, controller.GetAssetID()); }

  static constexpr const char *TypeName = "Animator";
  uint64_t GetEntityID() const { return m_EntityID; }
  template <typename F> void ForEachField(F &&field) const { field("speed", speed()); }

private:
  uint64_t m_EntityID = 0;
};

}
