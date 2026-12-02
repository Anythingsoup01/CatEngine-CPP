#pragma once

#include "CatEngine/Animation/AnimatorController.h"
#include "CatEngine/Editor/EditorPanel.h"

namespace CatEngine {

class Scene;

// ---------------------------------------------------------------------------------------------
// The animator controller's state graph: states (each plays a clip) joined by transitions.
//   Left:   the parameters scripts set (Animator.SetFloat / SetBool / SetTrigger...)
//   Middle: the graph. Right-click empty space for a new state, a state to make a transition
//           from it (then click where it goes), set it as the default or delete it. Drag states
//           to arrange them; right / middle drag pans.
//   Right:  the selected state's or transition's settings (clip, speed; conditions, exit time,
//           blend duration).
// While the game runs, the state the selected object's Animator is in lights up.
// ---------------------------------------------------------------------------------------------
class AnimatorPanel : public EditorPanel {
public:
  void OnImGuiRender(bool &isOpen) override;
  void SetSceneContext(const Ref<Scene> &context) override { m_Context = context; }
  void SaveState(YAML::Emitter &out) const override;
  void LoadState(const YAML::Node &state) override;

  static void Open(AssetHandle controller);

private:
  Ref<AnimatorController> GetController() const;
  void DrawParameters(AnimatorController &c);
  void DrawGraph(AnimatorController &c);
  void DrawSelection(AnimatorController &c);
  const AnimatorPlayback *LivePlayback(AnimatorController &c) const;
  void Changed();

private:
  AssetHandle m_Controller = 0;
  Ref<Scene> m_Context;
  glm::vec2 m_Pan{300.0f, 200.0f};
  // Selection: a state, a transition, or nothing.
  int m_SelState = -1, m_SelTransition = -1;
  // Making a transition: from this state (or Any State) to where the next click lands.
  bool m_Linking = false;
  int m_LinkFrom = 0;
  int m_Dragging = -3; // the state being dragged (-1 Any State, -2 Entry, -3 none)
};

} // namespace CatEngine
