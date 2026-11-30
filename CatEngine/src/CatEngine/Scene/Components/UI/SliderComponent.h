#pragma once

#include "UITypes.h"

#include <cmath>
#include <string>

namespace CatEngine {

// A value between MinValue and MaxValue, set by pressing or dragging anywhere on the slider and
// with the arrow keys when selected. Each frame the value positions two optional children,
// given as paths relative to this entity ("Fill Area/Fill"): the fill is stretched from the
// start to the value, and the handle's anchors are moved to the value.
struct SliderComponent {
  float MinValue = 0.0f;
  float MaxValue = 1.0f;
  float Value = 0.5f;
  bool WholeNumbers = false;
  UISliderDirection Direction = UISliderDirection::LeftToRight;

  std::string FillPath = "Fill Area/Fill";
  std::string HandlePath = "Handle Slide Area/Handle";

  bool EditDirty = false;
  bool PrefabDirty = false;

  bool IsHorizontal() const {
    return Direction == UISliderDirection::LeftToRight || Direction == UISliderDirection::RightToLeft;
  }
  bool IsReversed() const {
    return Direction == UISliderDirection::RightToLeft || Direction == UISliderDirection::TopToBottom;
  }

  // Clamped to the range and rounded when WholeNumbers is on.
  float Sanitize(float v) const {
    const float lo = std::min(MinValue, MaxValue), hi = std::max(MinValue, MaxValue);
    v = std::clamp(v, lo, hi);
    return WholeNumbers ? std::round(v) : v;
  }

  float Normalized() const {
    return MaxValue != MinValue ? std::clamp((Value - MinValue) / (MaxValue - MinValue), 0.0f, 1.0f) : 0.0f;
  }
  void SetNormalized(float t) { Value = Sanitize(MinValue + std::clamp(t, 0.0f, 1.0f) * (MaxValue - MinValue)); }
};

} // namespace CatEngine
