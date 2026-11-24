#pragma once

#include "mooncake_ui/render/draw_cmd.h"
#include "mooncake_ui/render/surface.h"
#include "mooncake_ui/render/types.h"

namespace mcui::render {

class DisplayList;

class IRasterizer {
 public:
  virtual ~IRasterizer() = default;
  virtual RenderStatus PrepareFrame(const DisplayList&, const Rect&) { return RenderStatus::kOk; }
  virtual void FillRectRaw(const Surface& target, const Point& target_origin,
                           const Rect& clip_screen, Color color, const IMaskSpanProvider* mask) = 0;
  virtual void Draw(const Surface& target, const Point& target_origin, const Rect& clip_screen,
                    const DrawCmd& cmd, const IMaskSpanProvider* mask) = 0;
  virtual void FinishSurface(const Surface&) {}
};

}
