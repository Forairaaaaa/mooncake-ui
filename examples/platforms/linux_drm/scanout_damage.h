#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "mooncake_ui/render/surface.h"

namespace mcui::examples {

class ScanoutDamage {
 public:
  void Mark(render::Rect area) {
    for (auto& pending : pending_) {
      pending = pending.Union(area);
    }
  }

  void Sync(std::size_t index, const render::Surface& source, uint8_t* pixels, uint32_t pitch) {
    const auto area = pending_[index];
    for (int y = area.y; y < area.Bottom(); ++y) {
      const uint16_t* src = source.RowPtr(y) + area.x;
      uint8_t* dst = pixels + static_cast<std::size_t>(y) * pitch + area.x * 4;
      for (int x = 0; x < area.width; ++x, dst += 4) {
        const uint16_t pixel = src[x];
        const uint8_t r = pixel >> 11;
        const uint8_t g = (pixel >> 5) & 0x3f;
        const uint8_t b = pixel & 0x1f;
        dst[0] = (b << 3) | (b >> 2);
        dst[1] = (g << 2) | (g >> 4);
        dst[2] = (r << 3) | (r >> 2);
        dst[3] = 0;
      }
    }
    pending_[index] = {};
  }

 private:
  // Each scanout buffer keeps changes since it last received pixels from the shadow surface.
  std::array<render::Rect, 2> pending_{};
};

}
