#pragma once

#include "mooncake_ui/render/types.h"

namespace mcui::render::detail {

constexpr uint8_t ScaleChannel(int value, int alpha) {
  return static_cast<uint8_t>((value * alpha + 127) / 255);
}

constexpr uint16_t Quantize(Color color, PixelFormat format, int x, int y, bool dither) {
  if (dither) {
    constexpr uint8_t kBayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    const int threshold = kBayer[y & 3][x & 3];
    const auto bias = [threshold](int channel, int step) {
      return static_cast<uint8_t>(std::min(255, channel + (threshold * step) / 16));
    };
    color = {bias(color.r, 8), bias(color.g, 4), bias(color.b, 8), color.a};
  }
  return format == PixelFormat::kRgb565Swapped ? color.ToRgb565Swapped() : color.ToRgb565();
}

}
