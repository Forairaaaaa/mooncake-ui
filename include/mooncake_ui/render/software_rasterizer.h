#pragma once

#include "mooncake_ui/render/rasterizer.h"

namespace mcui::render {

class SoftwareRasterizer : public IRasterizer {
 public:
#if defined(MCUI_RENDER_VECTOR)
  void SetVectorScratch(VectorScratch scratch);
  std::size_t VectorScratchCapacityBytes() const;
  std::size_t LastVectorScratchPeakBytes() const;
  RenderStatus PrepareFrame(const DisplayList& list, const Rect& viewport) override;
#endif
  void FillRectRaw(const Surface& target, const Point& target_origin, const Rect& clip_screen,
                   Color color, const IMaskSpanProvider* mask) override;
  void Draw(const Surface& target, const Point& target_origin, const Rect& clip_screen,
            const DrawCmd& cmd, const IMaskSpanProvider* mask) override;

#if defined(MCUI_RENDER_VECTOR)
 private:
  using CoverageRow = void (*)(void*, int, int, int, const float*);

  bool MeasureVectorScratch(const DrawCmd& cmd, const Rect& viewport);
  void RasterizeVector(const DrawCmd& cmd, const Rect& clip, void* context, CoverageRow row);
  void DrawVector(const Surface& target, Point origin, const Rect& clip, const DrawCmd& cmd,
                  const IMaskSpanProvider* mask);

  VectorScratch vector_scratch_{};
  std::size_t last_vector_scratch_peak_bytes_ = 0;
#endif
};

}
