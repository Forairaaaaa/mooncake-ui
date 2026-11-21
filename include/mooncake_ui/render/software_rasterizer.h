#pragma once

#include "mooncake_ui/render/rasterizer.h"

namespace mcui::render {

class SoftwareRasterizer : public IRasterizer {
 public:
  void FillRectRaw(const Surface& target, const Point& target_origin, const Rect& clip_screen,
                   Color color, const IMaskSpanProvider* mask) override;
  void Draw(const Surface& target, const Point& target_origin, const Rect& clip_screen,
            const DrawCmd& cmd, const IMaskSpanProvider* mask) override;
};

}
