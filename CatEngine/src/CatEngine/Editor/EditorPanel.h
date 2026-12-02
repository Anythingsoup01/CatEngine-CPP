#pragma once

#include "CatEngine/Event/Event.h"
#include "CatEngine/Scene/Scene.h"

namespace YAML {
class Emitter;
class Node;
} // namespace YAML

namespace CatEngine {
class EditorPanel {
public:
  virtual ~EditorPanel() = default;

  virtual void OnImGuiRender(bool &isOpen) = 0;
  virtual void OnEvent(Event &e) {}
  virtual void SetSceneContext(const Ref<Scene> &context) {}
  // After it closes (its X, the Window menu, a layout change...).
  virtual void OnClosed() {}

  // What the panel shows and how (its open asset, lock, zoom...), kept between sessions in
  // EditorLayout.yaml by the PanelManager. SaveState writes keys into a map that's already open;
  // LoadState gets that map back (keys may be missing: the panel keeps its defaults). Asset and
  // entity IDs saved here may not exist when loaded (another project), so check before use.
  virtual void SaveState(YAML::Emitter &out) const {}
  virtual void LoadState(const YAML::Node &state) {}
};
} // namespace CatEngine
