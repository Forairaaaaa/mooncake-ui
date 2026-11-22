#pragma once

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/render/dirty_tracker.h"
#include "mooncake_ui/render/display_backend.h"
#include "mooncake_ui/render/display_list.h"
#include "mooncake_ui/render/rasterizer.h"
#include "mooncake_ui/render/surface.h"
#include "mooncake_ui/render/types.h"

namespace mcui::render {

enum class RenderMode : uint8_t {
  kDirectBuffer = 0,
  kPartialStrip = 1,
};

struct FrameStats {
  uint32_t cmd_count = 0;
  uint32_t dirty_rect_count = 0;
  uint32_t dirty_pixels = 0;
  uint32_t culled_cmds = 0;
  bool full_frame = false;
  RenderStatus status = RenderStatus::kOk;
  uint32_t replayed_pixels = 0;
};

struct CompositorConfig {
  RenderMode mode = RenderMode::kDirectBuffer;
  Surface primary_surface{};
  Surface secondary_surface{};
  DrawCmd* prev_cmd_storage = nullptr;
  std::size_t prev_cmd_capacity = 0;
  Color clear_color = Color::FromHex(0x000000);
  DirtyConfig dirty_config{};
#if defined(MCUI_RENDER_EFFECTS)
  EffectsScratch effects_scratch{};
#endif
};

class Compositor {
 public:
  Compositor(IDisplayBackend& backend, IRasterizer& rasterizer, const CompositorConfig& config);

  void Invalidate(const Rect& rect);
  void InvalidateAll();
  FrameStats RenderFrame(const DisplayList& curr);
#if defined(MCUI_RENDER_EFFECTS)
  std::size_t LastEffectsScratchPeakBytes() const;
#endif

 private:
  IDisplayBackend& backend_;
  IRasterizer& rasterizer_;
  CompositorConfig config_;
  DirtyTracker dirty_tracker_;
  DisplayList prev_;
#if defined(MCUI_RENDER_EFFECTS)
  std::size_t last_effects_scratch_peak_bytes_ = 0;
#endif
};

RenderStatus RenderToSurface(IRasterizer& rasterizer, const Surface& target,
                             const DisplayList& list, Color clear_color = Color::FromHex(0, 0),
                             bool clear = true, const IMaskSpanProvider* mask = nullptr);
#if defined(MCUI_RENDER_EFFECTS)
RenderStatus RenderToSurface(IRasterizer& rasterizer, const Surface& target,
                             const DisplayList& list, Color clear_color, bool clear,
                             const IMaskSpanProvider* mask, EffectsScratch effects_scratch);
#endif
}
