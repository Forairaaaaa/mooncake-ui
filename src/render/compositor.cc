#include "mooncake_ui/render/compositor.h"

#include <algorithm>
#include <bitset>
#include <limits>

namespace mcui::render {
namespace {

constexpr std::size_t kLayerCount = std::numeric_limits<uint8_t>::max() + 1;

struct DrawPlan {
  std::bitset<kLayerCount> layers;
  std::size_t first_index = 0;
  uint8_t first_layer = 0;
  bool covered = false;

  bool Skips(const DrawCmd& cmd, std::size_t index) const {
    return cmd.z_layer < first_layer || (cmd.z_layer == first_layer && index < first_index);
  }
};

Rect CommandClip(const DrawCmd& cmd, const Rect& area) {
  return area.Intersect(cmd.clip).Intersect(cmd.bounds);
}

bool Covers(const DrawCmd& cmd, const Rect& area) {
  if (!cmd.opaque || cmd.type == CmdType::kAlphaMask || !cmd.clip.Contains(area) ||
      !cmd.bounds.Contains(area)) {
    return false;
  }
  if (cmd.type == CmdType::kBlit) {
    const auto& blit = cmd.payload.blit;
    return blit.pixels != nullptr && blit.src_w > 0 && blit.src_h > 0 &&
           blit.src_stride >= blit.src_w && cmd.color.a == 255 &&
           Rect{blit.dst.x, blit.dst.y, blit.src_w, blit.src_h}.Contains(area);
  }
  return true;
}

DrawPlan PlanDraw(const DisplayList& list, const Rect& dirty) {
  DrawPlan plan;
  for (std::size_t i = 0; i < list.Count(); ++i) {
    const DrawCmd& cmd = list.Data()[i];
    if (CommandClip(cmd, dirty).Empty()) {
      continue;
    }
    plan.layers.set(cmd.z_layer);
    if (cmd.z_layer >= plan.first_layer && Covers(cmd, dirty)) {
      plan.first_layer = cmd.z_layer;
      plan.first_index = i;
      plan.covered = true;
    }
  }
  return plan;
}

uint32_t CountCulled(const DisplayList& list, const Rect& dirty, const DrawPlan& plan) {
  uint32_t count = 0;
  for (std::size_t i = 0; i < list.Count(); ++i) {
    const DrawCmd& cmd = list.Data()[i];
    if (plan.Skips(cmd, i) && !CommandClip(cmd, dirty).Empty()) {
      ++count;
    }
  }
  return count;
}

void DrawTile(IRasterizer& rasterizer, const DisplayList& list, const DrawPlan& plan,
              const Surface& target, Point origin, const Rect& tile, Color clear_color,
              const IMaskSpanProvider* mask) {
  if (!plan.covered) {
    rasterizer.FillRectRaw(target, origin, tile, clear_color, mask);
  }
  for (std::size_t layer = plan.first_layer; layer < kLayerCount; ++layer) {
    if (!plan.layers.test(layer)) {
      continue;
    }
    const std::size_t first = layer == plan.first_layer ? plan.first_index : 0;
    for (std::size_t i = first; i < list.Count(); ++i) {
      const DrawCmd& cmd = list.Data()[i];
      if (cmd.z_layer == layer) {
        const Rect clip = CommandClip(cmd, tile);
        if (!clip.Empty()) {
          rasterizer.Draw(target, origin, clip, cmd, mask);
        }
      }
    }
  }
}

bool SurfacesOverlap(const Surface& a, const Surface& b) {
  const auto a_start = reinterpret_cast<std::uintptr_t>(a.pixels);
  const auto b_start = reinterpret_cast<std::uintptr_t>(b.pixels);
  const auto byte_count = [](const Surface& surface) {
    return static_cast<std::uintptr_t>(surface.stride_px) * surface.height * sizeof(uint16_t);
  };
  return a_start <= b_start ? b_start - a_start < byte_count(a) : a_start - b_start < byte_count(b);
}

bool CanRender(const CompositorConfig& config, const DisplayCaps& caps, Size alignment) {
  const Surface& primary = config.primary_surface;
  const Surface& secondary = config.secondary_surface;
  if (caps.width <= 0 || caps.height <= 0 || caps.width % alignment.width != 0 ||
      caps.height % alignment.height != 0 || !primary.Valid() || primary.format != caps.format) {
    return false;
  }
  if (secondary.Valid() &&
      (secondary.format != caps.format || SurfacesOverlap(primary, secondary))) {
    return false;
  }
  switch (config.mode) {
    case RenderMode::kDirectBuffer:
      return primary.width >= caps.width && primary.height >= caps.height;
    case RenderMode::kPartialStrip:
      return primary.width >= alignment.width && primary.height >= alignment.height;
  }
  return false;
}

void RenderTiles(IDisplayBackend& backend, IRasterizer& rasterizer, const DisplayList& list,
                 const DrawPlan& plan, const Rect& dirty, const CompositorConfig& config,
                 Size alignment, const IMaskSpanProvider* mask, bool& use_secondary) {
  const Surface& primary = config.primary_surface;
  const Surface& secondary = config.secondary_surface;
  const int max_width = primary.width - primary.width % alignment.width;
  const int max_height = primary.height - primary.height % alignment.height;
  for (int y = dirty.y; y < dirty.Bottom();) {
    const auto height = static_cast<int16_t>(std::min(max_height, dirty.Bottom() - y));
    for (int x = dirty.x; x < dirty.Right();) {
      const auto width = static_cast<int16_t>(std::min(max_width, dirty.Right() - x));
      const Rect tile{static_cast<int16_t>(x), static_cast<int16_t>(y), width, height};
      const bool fits_secondary =
          secondary.Valid() && secondary.width >= width && secondary.height >= height;
      const bool selected_secondary = use_secondary && fits_secondary;
      const Surface& active = selected_secondary ? secondary : primary;
      const Surface surface = active.stride_px == active.width
                                  ? Surface{active.pixels, width, height, width, active.format}
                                  : active.SubSurface({0, 0, width, height});
      backend.WaitSurfaceReady(surface);
      DrawTile(rasterizer, list, plan, surface, {tile.x, tile.y}, tile, config.clear_color, mask);
      backend.Present(tile, surface);
      use_secondary = !selected_secondary;
      x += width;
    }
    y += height;
  }
}

bool SameCommands(const DisplayList& prev, const DisplayList& curr) {
  if (prev.Count() != curr.Count()) {
    return false;
  }
  for (std::size_t i = 0; i < curr.Count(); ++i) {
    const DrawCmd& a = prev.Data()[i];
    const DrawCmd& b = curr.Data()[i];
    if (a.id != b.id || !DrawCmdContentEquals(a, b)) {
      return false;
    }
  }
  return true;
}
}

Compositor::Compositor(IDisplayBackend& backend, IRasterizer& rasterizer,
                       const CompositorConfig& config)
    : backend_(backend),
      rasterizer_(rasterizer),
      config_(config),
      dirty_tracker_(config.dirty_config),
      prev_(config.prev_cmd_storage, config.prev_cmd_capacity) {
  InvalidateAll();
}

void Compositor::Invalidate(const Rect& rect) { dirty_tracker_.Invalidate(rect); }
void Compositor::InvalidateAll() { dirty_tracker_.InvalidateAll(); }

FrameStats Compositor::RenderFrame(const DisplayList& curr) {
  const DisplayCaps caps = backend_.Caps();
  const Size alignment{std::max<int16_t>(1, caps.align_x), std::max<int16_t>(1, caps.align_y)};
  if (!CanRender(config_, caps, alignment)) {
    InvalidateAll();
    return {};
  }
  const DirtyResult dirty = dirty_tracker_.Compute(prev_, curr, caps);
  if (dirty.count == 0 && SameCommands(prev_, curr)) {
    return {};
  }

  FrameStats stats{};
  if (dirty.count != 0) {
    stats.cmd_count = static_cast<uint32_t>(curr.Count());
    stats.dirty_rect_count = static_cast<uint32_t>(dirty.count);
    stats.full_frame = dirty.full_frame;

    backend_.BeginFrame(dirty.union_rect);
    bool use_secondary = false;
    for (std::size_t i = 0; i < dirty.count; ++i) {
      const Rect& rect = dirty.rects[i];
      stats.dirty_pixels += rect.Area();
      const DrawPlan plan = PlanDraw(curr, rect);
      if (plan.covered) {
        stats.culled_cmds += CountCulled(curr, rect, plan);
      }
      if (config_.mode == RenderMode::kDirectBuffer) {
        DrawTile(rasterizer_, curr, plan, config_.primary_surface, {}, rect, config_.clear_color,
                 caps.mask);
        backend_.Present(rect, config_.primary_surface.SubSurface(rect));
      } else {
        RenderTiles(backend_, rasterizer_, curr, plan, rect, config_, alignment, caps.mask,
                    use_secondary);
      }
    }
    backend_.EndFrame();
  }

  if (!prev_.CopyFrom(curr)) {
    InvalidateAll();
  }
  return stats;
}

}
