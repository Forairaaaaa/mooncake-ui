#include <array>
#include <iostream>

#include "mooncake_ui/render/dirty_tracker.h"
#include "mooncake_ui/render/surface.h"

namespace {

using namespace mcui::render;

#define CHECK(...)                                                              \
  do {                                                                          \
    if (!(__VA_ARGS__)) {                                                       \
      std::cerr << __func__ << ':' << __LINE__ << ": " << #__VA_ARGS__ << '\n'; \
      return false;                                                             \
    }                                                                           \
  } while (false)

constexpr DisplayCaps kCaps{.width = 100, .height = 80};
constexpr DirtyConfig kSeparate{.merge_overhead_px = 0};

bool IsRect(const Rect& rect, int x, int y, int width, int height) {
  return rect.x == x && rect.y == y && rect.width == width && rect.height == height;
}

DrawCmd Fill(uint32_t id, Rect bounds) {
  return {.id = id, .opaque = true, .bounds = bounds, .clip = {0, 0, kCaps.width, kCaps.height}};
}

bool GeometryAndSurface() {
  constexpr Rect kRect{-3, -1, 5, 4};
  constexpr Rect kBounds{-8, -8, 16, 16};
  constexpr Rect kAligned = kRect.AlignTo(4, 3, kBounds);
  static_assert(kAligned.x == -4 && kAligned.y == -3 && kAligned.Right() == 4 &&
                kAligned.Bottom() == 3 && kAligned.Area() == 48);
  static_assert(kRect.AlignTo(0, 0, kBounds).Area() == kRect.Area());
  static_assert(Rect{-3, 0, 3, 4}.TouchesOrIntersects({0, 4, 1, 1}));
  static_assert(!Rect{-3, 0, 3, 4}.Intersects({0, 0, 1, 1}));
  static_assert(!Rect{}.TouchesOrIntersects(kRect));
  static_assert(kBounds.Contains(kRect));
  static_assert(Span{-1, 0}.Empty() == false && Span{3, 3}.Empty());
  static_assert(Color::FromHex(0xff0000).ToRgb565() == 0xf800);
  static_assert(Color::FromHex(0xff0000).ToRgb565Swapped() == 0x00f8);
  CHECK(IsRect(kRect.Intersect({-1, -2, 5, 4}), -1, -1, 3, 3));
  CHECK(IsRect(kRect.Union({-1, -2, 5, 4}), -3, -2, 7, 5));
  CHECK(IsRect(Rect{32766, 2, 10, 2}.Intersect({0, 0, 32767, 10}), 32766, 2, 1, 2));

  std::array<uint16_t, 20> pixels{};
  const Surface padded{pixels.data(), 3, 4, 5};
  CHECK(padded.Valid());
  CHECK(padded.RowPtr(-1) == nullptr && padded.RowPtr(4) == nullptr);
  const Surface sub = padded.SubSurface({1, 1, 2, 3});
  CHECK(sub.Valid() && sub.RowPtr(2) == pixels.data() + 16);
  CHECK(!padded.SubSurface({2, 1, 2, 2}).Valid());
  CHECK(!Surface{pixels.data(), 5, 4, 4}.Valid());
  return true;
}

bool DisplayListRejectsInvalidPushes() {
  std::array<DrawCmd, 2> storage{};
  DisplayList list(storage.data(), storage.size());
  const DrawCmd cmd = Fill(12, {2, 2, 3, 3});
  CHECK(list.Push(cmd));
  CHECK(!list.Push(Fill(12, {3, 3, 4, 4})));
  CHECK(list.Count() == 1);
  CHECK(list.FindIndexById(12) == 0 && list.FindById(12) == list.Data());
  CHECK(IsRect(list.Data()[0].bounds, 2, 2, 3, 3));
  CHECK(list.FindById(99) == nullptr && list.FindIndexById(99) == -1);
  CHECK(list.Push(Fill(13, {4, 4, 3, 3})));
  CHECK(!list.Push(Fill(14, {4, 4, 3, 3})));
  CHECK(list.Count() == list.Capacity() && list.MutableData() == storage.data());
  list.Clear();
  CHECK(list.Count() == 0 && list.Push(cmd));
  DisplayList missing(nullptr, 4);
  CHECK(!missing.Push(cmd));
  return true;
}

bool DetectsMovesAndUsesHints() {
  std::array<DrawCmd, 1> a{};
  std::array<DrawCmd, 1> b{};
  DisplayList prev(a.data(), a.size());
  DisplayList curr(b.data(), b.size());
  DirtyTracker tracker(kSeparate);
  CHECK(prev.Push(Fill(1, {5, 5, 10, 10})) && curr.Push(a[0]));
  b[0].dirty_hint = {70, 60, 2, 2};
  CHECK(DrawCmdContentEquals(a[0], b[0]));
  CHECK(tracker.Compute(prev, curr, kCaps).count == 0);

  b[0].bounds.x = 8;
  DirtyResult dirty = tracker.Compute(prev, curr, kCaps);
  CHECK(dirty.count == 1 && IsRect(dirty.rects[0], 70, 60, 2, 2));
  b[0].dirty_hint = {};
  dirty = tracker.Compute(prev, curr, kCaps);
  CHECK(dirty.count == 1 && IsRect(dirty.union_rect, 5, 5, 13, 10));
  curr.Clear();
  dirty = tracker.Compute(prev, curr, kCaps);
  CHECK(dirty.count == 1 && IsRect(dirty.rects[0], 5, 5, 10, 10));
  return true;
}

bool DetectsOnlyReversedDrawOrder() {
  std::array<DrawCmd, 2> a{};
  std::array<DrawCmd, 2> b{};
  DisplayList prev(a.data(), a.size());
  DisplayList curr(b.data(), b.size());
  DirtyTracker tracker(kSeparate);
  CHECK(prev.Push(Fill(1, {10, 10, 14, 14})));
  CHECK(prev.Push(Fill(2, {19, 15, 14, 14})));
  CHECK(curr.Push(a[1]) && curr.Push(a[0]));
  DirtyResult dirty = tracker.Compute(prev, curr, kCaps);
  CHECK(dirty.count == 1 && IsRect(dirty.rects[0], 19, 15, 5, 9));

  b[0].color = Color::FromHex(0xff0000);
  b[0].dirty_hint = {60, 62, 2, 2};
  dirty = tracker.Compute(prev, curr, kCaps);
  CHECK(dirty.count == 2 && IsRect(dirty.rects[0], 60, 62, 2, 2) &&
        IsRect(dirty.rects[1], 19, 15, 5, 9));

  a[1].z_layer = 7;
  b[0] = a[1];
  CHECK(tracker.Compute(prev, curr, kCaps).count == 0);
  b[0].z_layer = 0;
  b[0].dirty_hint = {60, 62, 2, 2};
  dirty = tracker.Compute(prev, curr, kCaps);
  CHECK(dirty.count == 2 && IsRect(dirty.rects[1], 19, 15, 5, 9));
  return true;
}

bool AlignsAndRechecksOverlapBeforeThreshold() {
  const DisplayCaps caps{.width = 17, .height = 13, .align_x = 4, .align_y = 3};
  const DisplayList empty;
  DirtyTracker tracker({.full_frame_threshold_percent = 15, .merge_overhead_px = 0});
  tracker.Invalidate({1, 1, 1, 1});
  tracker.Invalidate({5, 4, 1, 1});
  tracker.Invalidate({2, 2, 1, 1});
  DirtyResult dirty = tracker.Compute(empty, empty, caps);
  CHECK(dirty.count == 1 && dirty.full_frame && IsRect(dirty.union_rect, 0, 0, 17, 13));

  DirtyTracker no_duplicate_area({.full_frame_threshold_percent = 7, .merge_overhead_px = 0});
  no_duplicate_area.Invalidate({0, 0, 1, 1});
  no_duplicate_area.Invalidate({2, 1, 1, 1});
  dirty = no_duplicate_area.Compute(empty, empty, caps);
  CHECK(dirty.count == 1 && !dirty.full_frame && IsRect(dirty.rects[0], 0, 0, 4, 3));
  CHECK(no_duplicate_area.Compute(empty, empty, caps).count == 0);

  DirtyTracker clip(kSeparate);
  clip.Invalidate({15, 11, 10, 10});
  dirty = clip.Compute(empty, empty, caps);
  CHECK(dirty.count == 1 && IsRect(dirty.rects[0], 12, 9, 5, 4));
  clip.InvalidateAll();
  CHECK(clip.Compute(empty, empty, {}).count == 0);
  CHECK(clip.Compute(empty, empty, caps).count == 0);

  DirtyTracker large;
  large.Invalidate({0, 0, 32767, 32767});
  CHECK(large.Compute(empty, empty, {.width = 32767, .height = 32767}).full_frame);
  return true;
}

bool MergesByOverheadAndCapacity() {
  const DisplayList empty;
  DirtyTracker tracker({.max_rects = 2, .merge_overhead_px = 0});
  tracker.Invalidate({1, 1, 1, 1});
  tracker.Invalidate({5, 1, 1, 1});
  tracker.Invalidate({9, 1, 1, 1});
  auto dirty = tracker.Compute(empty, empty, kCaps);
  CHECK(dirty.count == 2 && IsRect(dirty.rects[0], 1, 1, 5, 1) &&
        IsRect(dirty.rects[1], 9, 1, 1, 1));

  DirtyTracker cheap_merge({.max_rects = 0, .merge_overhead_px = 3});
  cheap_merge.Invalidate({1, 1, 1, 1});
  cheap_merge.Invalidate({5, 1, 1, 1});
  dirty = cheap_merge.Compute(empty, empty, kCaps);
  CHECK(dirty.count == 1 && IsRect(dirty.rects[0], 1, 1, 5, 1));

  DirtyTracker overflow({.max_rects = 255, .merge_overhead_px = 0});
  for (int16_t i = 0; i < 25; ++i) {
    overflow.Invalidate({static_cast<int16_t>(2 * i), 4, 1, 1});
  }
  dirty = overflow.Compute(empty, empty, kCaps);
  CHECK(dirty.count == DirtyResult::kMaxCapacity && !dirty.full_frame);
  for (int16_t i = 0; i < 25; ++i) {
    bool covered = false;
    for (std::size_t j = 0; j < dirty.count; ++j) {
      covered |= dirty.rects[j].Contains({static_cast<int16_t>(2 * i), 4, 1, 1});
    }
    CHECK(covered);
  }
  CHECK(overflow.Compute(empty, empty, kCaps).count == 0);
  return true;
}

}

bool RunTests() {
  return GeometryAndSurface() && DisplayListRejectsInvalidPushes() && DetectsMovesAndUsesHints() &&
         DetectsOnlyReversedDrawOrder() && AlignsAndRechecksOverlapBeforeThreshold() &&
         MergesByOverheadAndCapacity();
}
