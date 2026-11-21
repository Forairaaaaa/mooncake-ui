#pragma once

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/render/types.h"

namespace mcui::render {

struct Surface {
  uint16_t* pixels = nullptr;
  int16_t width = 0;
  int16_t height = 0;
  int16_t stride_px = 0;
  PixelFormat format = PixelFormat::kRgb565;

  constexpr bool Valid() const {
    return pixels != nullptr && width > 0 && height > 0 && stride_px >= width;
  }

  uint16_t* RowPtr(int16_t y) const {
    return Valid() && y >= 0 && y < height ? pixels + static_cast<std::size_t>(y) * stride_px
                                           : nullptr;
  }

  Surface SubSurface(const Rect& rect) const {
    if (!Valid() || !Rect{0, 0, width, height}.Contains(rect)) {
      return {};
    }
    return {RowPtr(rect.y) + rect.x, rect.width, rect.height, stride_px, format};
  }
};

}
