#pragma once

#include "CatEngine/Core/UUID.h"

namespace CatEngine {

struct EventSystemComponent {
  bool PointerInput = true;            // mouse/touch: hover, press, click, drag, scroll
  bool NavigationInput = true;         // keyboard/gamepad: move, tab, submit, cancel
  bool DeselectOnEmptyClick = true;    // pressing a non-selectable clears the selection
  float DragThreshold = 8.0f;          // pixels before a press becomes a drag
  float DoubleClickTime = 0.3f;        // seconds between clicks of a multi-click
  UUID FirstSelected = 0;              // where keyboard navigation starts (0 = first navigable)

  bool EditDirty = false;
  bool PrefabDirty = false;
};

}
