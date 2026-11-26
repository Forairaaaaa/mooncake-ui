#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "mooncake_ui/render/types.h"

namespace mcui::gallery {

class RoundedRectMask : public render::IMaskSpanProvider {
 public:
  void Configure(int16_t width, int16_t height, int16_t corner_radius) {
    width_ = std::max<int16_t>(0, width);
    height_ = std::max<int16_t>(0, height);
    radius_ = std::clamp<int16_t>(corner_radius, 0, std::min(width_, height_) / 2);
  }

  int16_t CornerRadius() const { return radius_; }

  render::Span RowSpan(int16_t y) const override {
    if (y < 0 || y >= height_ || width_ == 0) {
      return {};
    }
    const bool circle = width_ == height_ && radius_ != 0 && radius_ == width_ / 2;
    const double radius = circle ? width_ * 0.5 : radius_;
    const double edge_distance = std::min<int>(y, height_ - 1 - y) + 0.5;
    if (edge_distance >= radius) {
      return {0, width_};
    }
    // Evaluate at pixel centers so reflected rows and columns have identical coverage.
    const double dy = radius - edge_distance;
    const double chord = std::sqrt(radius * radius - dy * dy);
    const auto inset = static_cast<int16_t>(std::ceil(radius - chord - 0.5));
    return {inset, static_cast<int16_t>(width_ - inset)};
  }

 private:
  int16_t width_ = 0;
  int16_t height_ = 0;
  int16_t radius_ = 0;
};

}
