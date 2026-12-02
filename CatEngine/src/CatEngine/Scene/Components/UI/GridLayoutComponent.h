#pragma once

#include <glm/glm.hpp>

#include <cstdint>

namespace CatEngine {

// How many columns (or rows) the grid has.
enum class GridConstraint : uint8_t {
  Flexible = 0, // as many columns as fit the width (as many rows as fit the height when it only scrolls sideways)
  FixedColumns,
  FixedRows,
};

// The order the cells fill in.
enum class GridStartAxis : uint8_t { Horizontal = 0, Vertical };

// Where the grid sits when it's narrower than its rect.
enum class GridAlignment : uint8_t { Start = 0, Center, End };

enum class ScrollbarVisibility : uint8_t {
  Hidden = 0, // never drawn (the wheel still scrolls)
  Auto,       // drawn while the content overflows
  Always,
};

// Lays out the UI children of its entity in equal cells (the children's own Rect Transforms are
// ignored), clips them to its rect (Mask) and scrolls them: the mouse wheel over it, or its
// scrollbars. Children's children lay out inside their cell as usual.
struct GridLayoutComponent {
  glm::vec2 CellSize{100.0f, 100.0f};   // canvas units
  glm::vec2 Spacing{8.0f, 8.0f};
  glm::vec4 Padding{8.0f, 8.0f, 8.0f, 8.0f}; // left, top, right, bottom
  GridConstraint Constraint = GridConstraint::Flexible;
  int ConstraintCount = 3;              // columns or rows, for the Fixed constraints
  GridStartAxis StartAxis = GridStartAxis::Horizontal;
  GridAlignment Alignment = GridAlignment::Start;

  bool Mask = true;                     // children are cut off at the grid's edges
  bool ScrollHorizontal = false;
  bool ScrollVertical = true;
  float ScrollSensitivity = 40.0f;      // canvas units a wheel step
  ScrollbarVisibility HorizontalScrollbar = ScrollbarVisibility::Auto;
  ScrollbarVisibility VerticalScrollbar = ScrollbarVisibility::Auto;
  float ScrollbarWidth = 10.0f;         // canvas units
  glm::vec4 ScrollbarColor{1.0f, 1.0f, 1.0f, 0.55f};
  glm::vec4 ScrollbarTrackColor{0.0f, 0.0f, 0.0f, 0.25f};

  // ---- Runtime (not saved) ----
  glm::vec2 Scroll{0.0f};      // how far the content is scrolled, canvas units (x right, y down)
  glm::vec2 ContentSize{0.0f}; // the last layout's content and visible size, in canvas pixels
  glm::vec2 ViewSize{0.0f};
  float LayoutScale = 1.0f;

  bool EditDirty = false;
  bool PrefabDirty = false;

  glm::vec2 MaxScroll() const { // canvas units
    return glm::max(ContentSize - ViewSize, glm::vec2(0.0f)) / (LayoutScale > 0.0f ? LayoutScale : 1.0f);
  }
  bool ShowsBar(int axis) const { // 0 horizontal, 1 vertical
    const bool scrolls = axis == 0 ? ScrollHorizontal : ScrollVertical;
    const ScrollbarVisibility v = axis == 0 ? HorizontalScrollbar : VerticalScrollbar;
    if (!scrolls || v == ScrollbarVisibility::Hidden)
      return false;
    return v == ScrollbarVisibility::Always || ContentSize[axis] > ViewSize[axis] + 0.5f;
  }
};

} // namespace CatEngine
