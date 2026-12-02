#pragma once

#include "CatEngine/Animation/AnimationClip.h"
#include "CatEngine/Editor/EditorPanel.h"

#include <unordered_map>

namespace CatEngine {

class Scene;

// ---------------------------------------------------------------------------------------------
// The keyframe editor: an animation clip's tracks on a timeline, played back live on the object
// selected in the Hierarchy (its children by name). Scrub or play to preview; move the object
// and press a track's key button (or Key All) to record its value at the playhead. Keys ease
// between each other as set (linear, ease in / out, step). Previewing never changes the scene:
// the values are put back when preview ends.
// ---------------------------------------------------------------------------------------------
class AnimationPanel : public EditorPanel {
public:
  void OnImGuiRender(bool &isOpen) override;
  void SetSceneContext(const Ref<Scene> &context) override;
  void OnClosed() override { Restore(); m_Playing = false; m_Recording = false; }
  void SaveState(YAML::Emitter &out) const override;
  void LoadState(const YAML::Node &state) override;

  static void Open(AssetHandle clip);

private:
  Ref<AnimationClip> GetClip() const;
  Entity GetTarget() const;
  void DrawToolbar(AnimationClip &clip);
  void DrawTimeline(AnimationClip &clip, Entity target);
  void DrawKeyEditor(AnimationClip &clip);
  void DrawAddTrackPopup(AnimationClip &clip, Entity target);
  void AddKey(AnimationClip &clip, size_t track, Entity target);
  void ApplyPreview(AnimationClip &clip, Entity target);
  // Recording: what the selected object's animatable values are now (after the preview put them).
  void TakeBaseline(Entity selected);
  // Keys whatever changed on it since (a gizmo drag, an Inspector edit...) at the playhead.
  void RecordChanges(AnimationClip &clip, Entity target, Entity selected);
  Entity GetSelected() const;
  void Restore();
  void Changed(); // the clip was edited: unsaved, and re-previewed

private:
  AssetHandle m_Clip = 0;
  Ref<Scene> m_Context;
  UUID m_Target = 0;
  bool m_LockTarget = false;

  float m_Time = 0.0f;
  bool m_Playing = false;
  bool m_Preview = true;
  bool m_Recording = false;
  bool m_LockedByRecord = false; // (recording locked the target: unlocked again when it stops)
  struct BaselineValue {
    glm::vec4 Value;
    std::string Text;
  };
  UUID m_BaselineFor = 0;
  std::unordered_map<int, BaselineValue> m_Baseline; // by AnimProperty
  bool m_NeedsApply = true;
  float m_PixelsPerSecond = 160.0f;
  float m_Snap = 1.0f / 30.0f; // key times round to this (0: off)

  int m_SelTrack = -1, m_SelKey = -1;
  bool m_DraggingKey = false;

  // What preview changed, to put back: (object, property) -> its value before.
  struct Saved {
    UUID Entity;
    AnimProperty Property;
    glm::vec4 Value;
    std::string Text;
  };
  std::vector<Saved> m_Saved;
};

} // namespace CatEngine
