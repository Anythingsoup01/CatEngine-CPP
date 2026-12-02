#pragma once

#include "AnimationClip.h"

#include <unordered_map>
#include <unordered_set>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// An animator controller: which clip plays when. A graph of states (each plays a clip), joined by
// transitions that fire on conditions over the parameters scripts set (Speed > 0.1, Jump
// triggered...) and/or once the state's clip has played to its exit time. A transition blends
// the two clips over its duration. "Any State" transitions can fire from whatever is playing.
// ---------------------------------------------------------------------------------------------

enum class AnimParamType : uint8_t { Float = 0, Int, Bool, Trigger };

struct AnimParam {
  std::string Name;
  AnimParamType Type = AnimParamType::Float;
  float Default = 0.0f; // (bools and triggers: 0 or 1)
};

enum class AnimConditionOp : uint8_t { Greater = 0, Less, Equals, NotEquals, IsTrue, IsFalse };
const char *AnimConditionOpName(AnimConditionOp op);

struct AnimCondition {
  std::string Param;
  AnimConditionOp Op = AnimConditionOp::Greater;
  float Threshold = 0.0f;
};

struct AnimState {
  std::string Name = "State";
  AssetHandle Clip = 0;
  float Speed = 1.0f;
  glm::vec2 Position{0.0f}; // in the graph
};

struct AnimTransition {
  static constexpr int kAnyState = -1;
  int From = 0;             // a state index, or kAnyState
  int To = 0;
  bool HasExitTime = false; // wait for the clip to reach ExitTime (0..1 of its length) first
  float ExitTime = 1.0f;
  float Duration = 0.15f;   // the blend, seconds
  std::vector<AnimCondition> Conditions; // all must hold (none: only the exit time)
};

class AnimatorController : public Asset {
public:
  static AssetType GetStaticType() { return AssetType::AnimatorController; }
  AssetType GetType() const override { return GetStaticType(); }

  std::vector<AnimState> States;
  std::vector<AnimParam> Params;
  std::vector<AnimTransition> Transitions;
  int DefaultState = 0;
  glm::vec2 AnyStatePosition{-220.0f, -120.0f};
  glm::vec2 EntryPosition{-220.0f, 0.0f};

  int FindState(const std::string &name) const;
  const AnimParam *FindParam(const std::string &name) const;
  void RemoveState(int index); // (and the transitions to and from it)
};

namespace AnimatorSerializer {
bool Serialize(const std::filesystem::path &path, const AnimatorController &controller);
bool Deserialize(const std::filesystem::path &path, AnimatorController &controller);
} // namespace AnimatorSerializer

AssetHandle CreateNewAnimatorController(const std::filesystem::path &dir, const std::string &name);

// One animator's playback: where it is in its controller, and its parameters' values.
struct AnimatorPlayback {
  int State = -1;
  float Time = 0.0f;       // seconds into the state
  int Next = -1;           // blending into, or -1
  float NextTime = 0.0f;
  float Blend = 0.0f, BlendDuration = 0.0f;
  std::unordered_map<std::string, float> Values;
  std::unordered_set<std::string> Triggers;

  void Reset(const AnimatorController &controller);
  // Advances by dt (already scaled by the animator's speed), taking any transition that's due.
  void Advance(const AnimatorController &controller, float dt);
  // Writes the current pose (blended during a transition) onto `root` and its descendants.
  void Apply(const AnimatorController &controller, Entity root) const;
  bool Holds(const AnimatorController &controller, const AnimCondition &condition) const;
  float Normalized(const AnimatorController &controller, int state, float time) const;
};

} // namespace CatEngine
