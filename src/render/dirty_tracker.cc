#include "mooncake_ui/render/dirty_tracker.h"

#include <algorithm>
#include <array>
#include <limits>

namespace mcui::render {
namespace {

using RectBuffer = std::array<Rect, DirtyResult::kMaxCapacity + 1>;

int32_t ExtraArea(const Rect& a, const Rect& b, const Rect& combined) {
  return combined.Area() - a.Area() - b.Area();
}

void MergePair(RectBuffer& rects, std::size_t& count, std::size_t i, std::size_t j) {
  rects[i] = rects[i].Union(rects[j]);
  std::move(rects.begin() + j + 1, rects.begin() + count, rects.begin() + j);
  --count;
}

bool MergeFirst(RectBuffer& rects, std::size_t& count, int64_t merge_overhead) {
  for (std::size_t i = 0; i < count; ++i) {
    for (std::size_t j = i + 1; j < count; ++j) {
      const Rect& a = rects[i];
      const Rect& b = rects[j];
      if (a.TouchesOrIntersects(b) ||
          (merge_overhead >= 0 && ExtraArea(a, b, a.Union(b)) <= merge_overhead)) {
        MergePair(rects, count, i, j);
        return true;
      }
    }
  }
  return false;
}

void MergeUntilLimit(RectBuffer& rects, std::size_t& count, std::size_t limit) {
  while (count > limit) {
    int32_t best_extra = std::numeric_limits<int32_t>::max();
    int32_t best_area = std::numeric_limits<int32_t>::max();
    std::size_t best_i = 0;
    std::size_t best_j = 1;
    for (std::size_t i = 0; i < count; ++i) {
      for (std::size_t j = i + 1; j < count; ++j) {
        const Rect combined = rects[i].Union(rects[j]);
        const int32_t area = combined.Area();
        const int32_t extra = ExtraArea(rects[i], rects[j], combined);
        if (extra < best_extra || (extra == best_extra && area < best_area)) {
          best_extra = extra;
          best_area = area;
          best_i = i;
          best_j = j;
        }
      }
    }
    MergePair(rects, count, best_i, best_j);
  }
}

void MergeNearby(RectBuffer& rects, std::size_t& count, int64_t merge_overhead) {
  while (MergeFirst(rects, count, merge_overhead)) {
  }
}

void AppendRect(RectBuffer& rects, std::size_t& count, const Rect& rect, uint32_t merge_overhead) {
  if (rect.Empty()) {
    return;
  }
  rects[count++] = rect;
  if (count == rects.size()) {
    MergeNearby(rects, count, merge_overhead);
    MergeUntilLimit(rects, count, DirtyResult::kMaxCapacity);
  }
}

bool DrawsBefore(const DrawCmd& a, std::size_t a_index, const DrawCmd& b, std::size_t b_index) {
  return a.z_layer == b.z_layer ? a_index < b_index : a.z_layer < b.z_layer;
}

Rect DirtyBounds(const DrawCmd& cmd) {
  return cmd.bounds.Intersect(cmd.clip);
}

#if MCUI_RENDER_EFFECTS
Rect PassOutputAffectedBy(const DrawCmd& pass, const Rect& change) {
  const Rect bounds = pass.bounds.Intersect(pass.clip);
  if (bounds.Empty() || change.Empty()) {
    return {};
  }
  const int radius = pass.payload.custom_pass.read_radius;
  const int left = std::max<int>(bounds.x, int{change.x} - radius);
  const int top = std::max<int>(bounds.y, int{change.y} - radius);
  const int right = std::min(bounds.x + bounds.width, change.x + change.width + radius);
  const int bottom = std::min(bounds.y + bounds.height, change.y + change.height + radius);
  if (left >= right || top >= bottom) {
    return {};
  }
  return {static_cast<int16_t>(left), static_cast<int16_t>(top),
          static_cast<int16_t>(right - left), static_cast<int16_t>(bottom - top)};
}

template <typename AddRect>
void PropagatePassChanges(const DisplayList& curr, const RectBuffer& rects,
                          const std::size_t& count, const AddRect& add) {
  if (count == 0) {
    return;
  }
  int next_layer = 0;
  while (next_layer <= std::numeric_limits<uint8_t>::max()) {
    const int layer = next_layer;
    next_layer = std::numeric_limits<uint8_t>::max() + 1;
    for (std::size_t i = 0; i < curr.Count(); ++i) {
      const DrawCmd& cmd = curr.Data()[i];
      if (cmd.type != CmdType::kCustomPass) {
        continue;
      }
      if (cmd.z_layer > layer) {
        next_layer = std::min(next_layer, int{cmd.z_layer});
      } else if (cmd.z_layer == layer) {
        const RectBuffer inputs = rects;
        const std::size_t input_count = count;
        for (std::size_t j = 0; j < input_count; ++j) {
          const Rect affected = PassOutputAffectedBy(cmd, inputs[j]);
          if (!inputs[j].Contains(affected)) {
            add(affected);
          }
        }
      }
    }
  }
}
#endif

bool UsesCompleteBounds(CmdType type) {
  switch (type) {
    case CmdType::kBlitSurface:
#if MCUI_RENDER_TTF
    case CmdType::kTtfText:
#endif
#if MCUI_RENDER_EFFECTS
    case CmdType::kCustomPass:
#endif
#if MCUI_RENDER_VECTOR
    case CmdType::kFillPath:
    case CmdType::kStrokePath:
#endif
      return true;
    default:
      return false;
  }
}

template <typename AddRect>
void AddOrderChanges(const DisplayList& prev, const DisplayList& curr, const AddRect& add) {
  for (std::size_t i = 0; i < curr.Count(); ++i) {
    const DrawCmd& a = curr.Data()[i];
    const int32_t old_i = prev.FindIndexById(a.id);
    if (old_i < 0) {
      continue;
    }
    const Rect a_bounds = DirtyBounds(a);
    for (std::size_t j = i + 1; j < curr.Count(); ++j) {
      const DrawCmd& b = curr.Data()[j];
      const Rect b_bounds = DirtyBounds(b);
      Rect intersection = a_bounds.Intersect(b_bounds);
#if MCUI_RENDER_EFFECTS
      if (a.type == CmdType::kCustomPass) {
        intersection = intersection.Union(PassOutputAffectedBy(a, b_bounds));
      }
      if (b.type == CmdType::kCustomPass) {
        intersection = intersection.Union(PassOutputAffectedBy(b, a_bounds));
      }
#endif
      if (intersection.Empty()) {
        continue;
      }
      const int32_t old_j = prev.FindIndexById(b.id);
      if (old_j >= 0 && DrawsBefore(a, i, b, j) !=
                            DrawsBefore(prev.Data()[old_i], old_i, prev.Data()[old_j], old_j)) {
        add(intersection);
      }
    }
  }
}

template <typename AddRect>
void AddChanges(const DisplayList& prev, const DisplayList& curr, const AddRect& add) {
  constexpr std::size_t kMaxTrackedLayers = 8;
  struct LayerCursor {
    int32_t last_old_index;
    uint8_t z_layer;
  };
  std::array<LayerCursor, kMaxTrackedLayers> tracked_layers{};
  static_assert(sizeof(tracked_layers) <= 64);
  std::size_t tracked_count = 0;
  bool order_may_change = false;
  for (std::size_t i = 0; i < curr.Count(); ++i) {
    const DrawCmd& cmd = curr.Data()[i];
    const int32_t old_index = i < prev.Count() && prev.Data()[i].id == cmd.id
                                  ? static_cast<int32_t>(i)
                                  : prev.FindIndexById(cmd.id);
    if (old_index < 0) {
      add(DirtyBounds(cmd));
      continue;
    }

    const DrawCmd& old = prev.Data()[old_index];
    if (!order_may_change) {
      if (old.z_layer != cmd.z_layer) {
        order_may_change = true;
      } else {
        const auto end = tracked_layers.begin() + tracked_count;
        const auto layer = std::find_if(tracked_layers.begin(), end, [&](const LayerCursor& entry) {
          return entry.z_layer == cmd.z_layer;
        });
        if (layer == end) {
          if (tracked_count < kMaxTrackedLayers) {
            tracked_layers[tracked_count++] = {old_index, cmd.z_layer};
          } else {
            order_may_change = true;
          }
        } else if (old_index <= layer->last_old_index) {
          order_may_change = true;
        } else {
          layer->last_old_index = old_index;
        }
      }
    }
    if (!DrawCmdContentEquals(old, cmd)) {
      if (cmd.dirty_hint.Empty() || UsesCompleteBounds(old.type) || UsesCompleteBounds(cmd.type) ||
          old.content_version != cmd.content_version || old.blend_mode != cmd.blend_mode ||
          old.dither != cmd.dither || old.alpha_mask_hash != cmd.alpha_mask_hash ||
          (old.alpha_mask != nullptr) != (cmd.alpha_mask != nullptr)) {
        add(DirtyBounds(old));
        add(DirtyBounds(cmd));
      } else {
        add(cmd.dirty_hint);
      }
    }
  }

  for (std::size_t i = 0; i < prev.Count(); ++i) {
    const DrawCmd& cmd = prev.Data()[i];
    if ((i >= curr.Count() || curr.Data()[i].id != cmd.id) && curr.FindById(cmd.id) == nullptr) {
      add(DirtyBounds(cmd));
    }
  }

  if (order_may_change) {
    AddOrderChanges(prev, curr, add);
  }
}

DirtyResult FullFrame(const Rect& screen) {
  DirtyResult result;
  result.rects[0] = screen;
  result.count = 1;
  result.union_rect = screen;
  result.full_frame = true;
  return result;
}

}

DirtyTracker::DirtyTracker(DirtyConfig config) : config_(config) {}

void DirtyTracker::Invalidate(const Rect& rect) {
  constexpr int16_t kMaxDimension = std::numeric_limits<int16_t>::max();
  constexpr Rect kLargestScreen{0, 0, kMaxDimension, kMaxDimension};
  if (!invalidate_all_) {
    AppendRect(manual_, manual_count_, rect.Intersect(kLargestScreen), config_.merge_overhead_px);
  }
}

void DirtyTracker::InvalidateAll() {
  manual_count_ = 0;
  invalidate_all_ = true;
}

DirtyResult DirtyTracker::Compute(const DisplayList& prev, const DisplayList& curr,
                                  const DisplayCaps& caps) {
  const Rect screen{0, 0, caps.width, caps.height};
  const bool full_frame = invalidate_all_;
  invalidate_all_ = false;
  if (screen.Empty() || full_frame) {
    manual_count_ = 0;
    return screen.Empty() ? DirtyResult{} : FullFrame(screen);
  }

  RectBuffer rects{};
  std::size_t count = 0;
  const auto add = [&](const Rect& rect) {
    AppendRect(rects, count, rect.Intersect(screen), config_.merge_overhead_px);
  };
  for (std::size_t i = 0; i < manual_count_; ++i) {
    add(manual_[i]);
  }
  manual_count_ = 0;
  AddChanges(prev, curr, add);

#if MCUI_RENDER_EFFECTS
  PropagatePassChanges(curr, rects, count, add);
#endif

  MergeNearby(rects, count, config_.merge_overhead_px);
  const auto limit = std::clamp<std::size_t>(config_.max_rects, 1, DirtyResult::kMaxCapacity);
  MergeUntilLimit(rects, count, limit);
  for (std::size_t i = 0; i < count; ++i) {
    rects[i] = rects[i].AlignTo(caps.align_x, caps.align_y, screen);
  }
  MergeNearby(rects, count, -1);

  DirtyResult result;
  result.count = count;
  int64_t dirty_pixels = 0;
  for (std::size_t i = 0; i < count; ++i) {
    result.rects[i] = rects[i];
    result.union_rect = result.union_rect.Union(rects[i]);
    dirty_pixels += rects[i].Area();
  }
  if (count != 0 && dirty_pixels * 100 >= static_cast<int64_t>(screen.Area()) *
                                              config_.full_frame_threshold_percent) {
    return FullFrame(screen);
  }
  return result;
}

}
