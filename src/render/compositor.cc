#include "mooncake_ui/render/compositor.h"

#include <algorithm>
#include <bitset>
#include <limits>

#include "mooncake_ui/render/font.h"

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
  if (!cmd.opaque || (cmd.blend_mode != BlendMode::kSrcOver && cmd.blend_mode != BlendMode::kSrc) ||
      !cmd.clip.Contains(area) || !cmd.bounds.Contains(area)) {
    return false;
  }
  switch (cmd.type) {
    case CmdType::kFillRect:
      return cmd.color.a == 255;
    case CmdType::kRoundRect: {
      const auto& shape = cmd.payload.round_rect;
      return shape.radius <= 0 && cmd.color.a == 255 &&
             (shape.border_width <= 0 || shape.border_color.a == 255);
    }
    case CmdType::kBlit: {
      const auto& blit = cmd.payload.blit;
      return blit.pixels != nullptr && blit.src_w > 0 && blit.src_h > 0 &&
             blit.src_stride >= blit.src_w && cmd.color.a == 255 &&
             Rect{blit.dst.x, blit.dst.y, blit.src_w, blit.src_h}.Contains(area);
    }
    case CmdType::kBlitSurface: {
      const auto& blit = cmd.payload.blit_surface;
      if (blit.opacity != 255 || BytesPerPixel(blit.src.format) != 2 || !blit.src.Valid() ||
          !detail::IsIntegerTranslation(blit.transform)) {
        return false;
      }
      const float x = blit.transform.tx;
      const float y = blit.transform.ty;
      return x <= area.x && y <= area.y && x + blit.src.width >= area.x + area.width &&
             y + blit.src.height >= area.y + area.height;
    }
    case CmdType::kLine:
    case CmdType::kArc:
    case CmdType::kText:
    case CmdType::kAlphaMask:
#if defined(MCUI_RENDER_VECTOR)
    case CmdType::kFillPath:
    case CmdType::kStrokePath:
#endif
      return false;
  }
  return false;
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

void Replay(IRasterizer& rasterizer, const DisplayList& list, const DrawPlan& plan,
            const Surface& target, Point origin, const Rect& tile, const IMaskSpanProvider* mask,
            uint32_t* replayed_pixels) {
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
          if (replayed_pixels != nullptr) {
            const uint32_t remaining = std::numeric_limits<uint32_t>::max() - *replayed_pixels;
            *replayed_pixels += std::min(remaining, static_cast<uint32_t>(clip.Area()));
          }
        }
      }
    }
  }
}

void DrawTile(IRasterizer& rasterizer, const DisplayList& list, const DrawPlan& plan,
              const Surface& target, Point origin, const Rect& tile, Color clear_color,
              const IMaskSpanProvider* mask, uint32_t& replayed_pixels) {
  if (!plan.covered) {
    rasterizer.FillRectRaw(target, origin, tile, clear_color, mask);
  }
  Replay(rasterizer, list, plan, target, origin, tile, mask, &replayed_pixels);
}

ByteRange SourceBytes(const DrawCmd& cmd) {
  switch (cmd.type) {
    case CmdType::kBlit: {
      const auto& blit = cmd.payload.blit;
      return SurfaceView::FromRgb565(blit.pixels, blit.src_w, blit.src_h, blit.src_stride)
          .ByteSpan();
    }
    case CmdType::kAlphaMask: {
      const auto& mask = cmd.payload.alpha_mask;
      if (mask.src_w <= 0 || (mask.bpp != 1 && mask.bpp != 4 && mask.bpp != 8)) {
        return {};
      }
      const auto row_bytes = static_cast<int16_t>((mask.src_w * mask.bpp + 7) / 8);
      return SurfaceView::FromAlpha8(mask.mask_data, row_bytes, mask.src_h, mask.src_stride_bytes)
          .ByteSpan();
    }
    case CmdType::kBlitSurface:
      return cmd.payload.blit_surface.src.ByteSpan();
#if defined(MCUI_RENDER_VECTOR)
    case CmdType::kFillPath:
    case CmdType::kStrokePath: {
      const auto& paint = cmd.payload.vector_path.paint;
      return paint.type == PaintType::kPattern && paint.shader.pattern != nullptr
                 ? paint.shader.pattern->surface.ByteSpan()
                 : ByteRange{};
    }
#endif
    case CmdType::kText: {
      const BitmapFont* font = cmd.payload.text.font;
      if (font == nullptr || font->bitmap_data == nullptr) {
        return {};
      }
      const auto base = reinterpret_cast<std::uintptr_t>(font->bitmap_data);
      if (font->bitmap_size > std::numeric_limits<std::uintptr_t>::max() - base) {
        return {};
      }
      return {base, base + font->bitmap_size};
    }
    case CmdType::kFillRect:
    case CmdType::kRoundRect:
    case CmdType::kLine:
    case CmdType::kArc:
      return {};
  }
  return {};
}

bool CanRender(const CompositorConfig& config, const DisplayCaps& caps, Size alignment) {
  const Surface& primary = config.primary_surface;
  const Surface& secondary = config.secondary_surface;
  if (caps.width <= 0 || caps.height <= 0 || caps.width % alignment.width != 0 ||
      caps.height % alignment.height != 0 || !primary.Valid() || primary.format != caps.format) {
    return false;
  }
  if (secondary.BytesData() != nullptr && (!secondary.Valid() || secondary.format != caps.format ||
                                           primary.ByteSpan().Overlaps(secondary.ByteSpan()))) {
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
                 Size alignment, const IMaskSpanProvider* mask, bool& use_secondary,
                 uint32_t& replayed_pixels) {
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
      const uint8_t bpp = BytesPerPixel(active.format);
      const Surface surface =
          active.EffectiveStrideBytes() == active.width * bpp
              ? Surface::FromBytes(active.BytesData(), width, height, width * bpp, active.format)
              : active.SubSurface({0, 0, width, height});
      backend.WaitSurfaceReady(surface);
      DrawTile(rasterizer, list, plan, surface, {tile.x, tile.y}, tile, config.clear_color, mask,
               replayed_pixels);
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
    return {.status = RenderStatus::kInvalidConfig};
  }
  DirtyTracker pending_dirty = dirty_tracker_;
  const DirtyResult dirty = pending_dirty.Compute(prev_, curr, caps);
  if (dirty.count != 0) {
    const RenderStatus status = rasterizer_.PrepareFrame(curr, {0, 0, caps.width, caps.height});
    if (status != RenderStatus::kOk) {
      return {.status = status};
    }
  }
  dirty_tracker_ = pending_dirty;
  if (dirty.count == 0 && SameCommands(prev_, curr)) {
    return {.status = RenderStatus::kIdle};
  }

  FrameStats stats{};
  stats.status = dirty.count == 0 ? RenderStatus::kIdle : RenderStatus::kOk;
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
                 caps.mask, stats.replayed_pixels);
        backend_.Present(rect, config_.primary_surface.SubSurface(rect));
      } else {
        RenderTiles(backend_, rasterizer_, curr, plan, rect, config_, alignment, caps.mask,
                    use_secondary, stats.replayed_pixels);
      }
    }
    backend_.EndFrame();
  }

  if (!prev_.CopyFrom(curr)) {
    InvalidateAll();
    if (dirty.count != 0 && config_.prev_cmd_storage != nullptr) {
      stats.status = RenderStatus::kScratchExhausted;
    }
  }
  return stats;
}

RenderStatus RenderToSurface(IRasterizer& rasterizer, const Surface& target,
                             const DisplayList& list, Color clear_color, bool clear,
                             const IMaskSpanProvider* mask) {
  const ByteRange target_bytes = target.ByteSpan();
  if (target_bytes.Empty()) {
    return RenderStatus::kInvalidConfig;
  }
  for (std::size_t i = 0; i < list.Count(); ++i) {
    const DrawCmd& cmd = list.Data()[i];
    if (target_bytes.Overlaps(SourceBytes(cmd))) {
      return RenderStatus::kInvalidConfig;
    }
#if defined(MCUI_RENDER_VECTOR)
    if ((cmd.type == CmdType::kFillPath || cmd.type == CmdType::kStrokePath) &&
        target_bytes.Overlaps(cmd.payload.vector_path.alpha_mask.ByteSpan())) {
      return RenderStatus::kInvalidConfig;
    }
#endif
  }
  const Rect bounds{0, 0, target.width, target.height};
  const RenderStatus status = rasterizer.PrepareFrame(list, bounds);
  if (status != RenderStatus::kOk) {
    return status;
  }
  if (clear) {
    const DrawCmd cmd{
        .bounds = bounds, .clip = bounds, .color = clear_color, .blend_mode = BlendMode::kSrc};
    rasterizer.Draw(target, {}, bounds, cmd, nullptr);
  }
  Replay(rasterizer, list, PlanDraw(list, bounds), target, {}, bounds, mask, nullptr);
  return RenderStatus::kOk;
}
}
