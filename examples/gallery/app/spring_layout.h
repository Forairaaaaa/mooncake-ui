#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "mooncake_ui/core/animator.h"
#include "mooncake_ui/render/types.h"

namespace mcui::gallery {

inline int ScaleExtent(int extent, float fraction, int minimum, int maximum) {
  return std::min(extent, std::clamp(static_cast<int>(std::lround(extent * fraction)),
                                     minimum, maximum));
}

inline render::Rect Box(int x, int y, int width, int height) {
  return {static_cast<int16_t>(x), static_cast<int16_t>(y),
          static_cast<int16_t>(width), static_cast<int16_t>(height)};
}

inline render::Rect CenterBox(const render::Rect& area, int width, int height) {
  return Box(area.x + (area.width - width) / 2, area.y + (area.height - height) / 2,
             width, height);
}

class SpringScalar {
 public:
  void SnapTo(float value) { spring_.SnapTo(value); }
  void SetTarget(float value) { spring_.SetTarget(value); }
  void Step(uint32_t dt_ms) {
    spring_.Step(dt_ms, {.stiffness = 260.0f, .damping = 26.0f});
  }
  float Value() const { return spring_.value; }
  bool Active() const { return spring_.active; }

 private:
  core::SpringState spring_{};
};

class SpringLayout {
 public:
  void Configure(int width, int height, int radius, bool snap) {
    const int short_side = std::min(width, height);
    const int padding = ScaleExtent(short_side, 0.06f, 8, 24);
    const int corner_inset = radius == 0 ? 0 : static_cast<int>(std::ceil(radius * 0.293f)) + 1;
    const int inset = std::max(padding, corner_inset);
    safe_ = Box(inset, inset, width - 2 * inset, height - 2 * inset);
    const int short_safe_side = std::min(safe_.width, safe_.height);
    const int heading = ScaleExtent(short_safe_side, 0.13f, 17, 76);
    const int footer = ScaleExtent(safe_.height, 0.05f, 8, 14);
    const int gap = ScaleExtent(safe_.height, 0.026f, 3, 12);
    title_ = Box(safe_.x, safe_.y, safe_.width, heading);
    dots_ = Box(safe_.x, safe_.Bottom() - footer, safe_.width, footer);
    available_ = Box(safe_.x, title_.Bottom() + gap, safe_.width,
                     dots_.y - title_.Bottom() - 2 * gap);
    Target(center_x_, available_.x + available_.width * 0.5f, snap);
    Target(center_y_, available_.y + available_.height * 0.5f, snap);
    Target(width_, ScaleExtent(available_.width, 0.82f, 120, 720), snap);
    Target(height_, ScaleExtent(available_.height, 0.86f, 76, 540), snap);
  }

  void Step(uint32_t dt_ms) {
    center_x_.Step(dt_ms);
    center_y_.Step(dt_ms);
    width_.Step(dt_ms);
    height_.Step(dt_ms);
  }

  bool Active() const {
    return center_x_.Active() || center_y_.Active() || width_.Active() || height_.Active();
  }

  const render::Rect& Safe() const { return safe_; }
  const render::Rect& Title() const { return title_; }
  const render::Rect& Dots() const { return dots_; }

  render::Rect Content() const {
    // Resizing can leave the previous spring position outside the new safe area.
    const int width = std::clamp<int>(std::lround(width_.Value()),
                                      std::min(110, int{available_.width}), available_.width);
    const int height = std::clamp<int>(std::lround(height_.Value()),
                                       std::min(73, int{available_.height}), available_.height);
    const int x = std::clamp<int>(std::lround(center_x_.Value() - width * 0.5f), available_.x,
                                  available_.Right() - width);
    const int y = std::clamp<int>(std::lround(center_y_.Value() - height * 0.5f), available_.y,
                                  available_.Bottom() - height);
    return Box(x, y, width, height);
  }

 private:
  static void Target(SpringScalar& scalar, float value, bool snap) {
    if (snap) {
      scalar.SnapTo(value);
    } else {
      scalar.SetTarget(value);
    }
  }

  render::Rect safe_{};
  render::Rect title_{};
  render::Rect dots_{};
  render::Rect available_{};
  SpringScalar center_x_{};
  SpringScalar center_y_{};
  SpringScalar width_{};
  SpringScalar height_{};
};

}
