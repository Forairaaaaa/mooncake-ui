#include <array>
#include <cstring>
#include <iostream>
#include <limits>
#include <utility>
#include <vector>

#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/dirty_tracker.h"
#include "mooncake_ui/render/software_rasterizer.h"
#include "mooncake_ui/render/surface.h"

namespace {

using namespace mcui::render;

static_assert(sizeof(DirtyTracker) <= 192);
static_assert(sizeof(Compositor) <= 384);
static_assert(sizeof(Canvas) <= 512);
static_assert(sizeof(SoftwareRasterizer) <= 128);
#if !MCUI_RENDER_VECTOR && !MCUI_RENDER_TTF
static_assert(sizeof(DrawCmd) <= 128);
#else
static_assert(sizeof(DrawCmd) <= 256);
#endif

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

bool IndexedDisplayListProbesAndFallsBack() {
  static_assert(DisplayList::RecommendedIndexCapacity(0) == 0);
  static_assert(DisplayList::RecommendedIndexCapacity(1) == 4);
  static_assert(DisplayList::RecommendedIndexCapacity(256) == 512);
  static_assert(DisplayList::RecommendedIndexCapacity(std::numeric_limits<std::size_t>::max()) ==
                std::numeric_limits<std::size_t>::max() / 2 + 1);
  static_assert(StaticDisplayList<5>::kIndexCapacity == 16);
  DrawCmd indexed_commands[4]{}, linear_commands[4]{};
  std::array<int32_t, 8> slots;
  slots.fill(17);
  DisplayList indexed(indexed_commands, 4, slots.data(), slots.size());
  DisplayList linear(linear_commands, 4);
  CHECK(indexed.HasIndex() && !linear.HasIndex());
  CHECK((slots == std::array<int32_t, 8>{-1, -1, -1, -1, -1, -1, -1, -1}));
  for (uint32_t id : {0u, 1u, 4u, 1u, UINT32_MAX, 5u}) {
    CHECK(indexed.TryPush(Fill(id, {1, 2, 3, 4})) == linear.TryPush(Fill(id, {1, 2, 3, 4})));
    for (uint32_t key : {0u, 1u, 4u, 5u, UINT32_MAX}) {
      CHECK(indexed.FindIndexById(key) == linear.FindIndexById(key));
      const DrawCmd* found = indexed.FindById(key);
      CHECK(found == nullptr ? linear.FindById(key) == nullptr : found->id == key);
    }
  }
  CHECK(slots[0] == 0 && slots[1] == 1 && slots[2] == 2);
  indexed.Clear();
  CHECK((slots == std::array<int32_t, 8>{-1, -1, -1, -1, -1, -1, -1, -1}));
  CHECK(indexed.FindIndexById(1) == -1 && indexed.Push(Fill(1, {})));
  indexed.Clear();

  slots.fill(99);
  for (const std::size_t invalid_capacity : {0u, 1u, 2u, 4u, 6u}) {
    DisplayList fallback(indexed_commands, 4, slots.data(), invalid_capacity);
    CHECK(!fallback.HasIndex() && fallback.Push(Fill(3, {})) &&
          fallback.FindIndexById(3) == 0 && fallback.FindIndexById(7) == -1);
    fallback.Clear();
  }
  CHECK((slots == std::array<int32_t, 8>{99, 99, 99, 99, 99, 99, 99, 99}));
  CHECK(!DisplayList(nullptr, 4, slots.data(), slots.size()).HasIndex());
  CHECK(!DisplayList(indexed_commands, 0, slots.data(), slots.size()).HasIndex());
  CHECK(!DisplayList(indexed_commands, 4, nullptr, slots.size()).HasIndex());
  StaticDisplayList<0> empty;
  CHECK(!empty.List().HasIndex() && !empty.List().Push(Fill(3, {})));
  return true;
}

bool IndexedDisplayListTransfersBorrow() {
  DrawCmd source_storage[4]{}, other_storage[2]{};
  int32_t source_slots[8]{}, other_slots[4]{};
  DisplayList source(source_storage, 4, source_slots, 8);
  DrawCmd command = Fill(21, {});
  CHECK(source.Push(command));

  DisplayList copy(source);
  CHECK(!copy.HasIndex() && copy.Data() == source.Data() && copy.Capacity() == 4 &&
        copy.Count() == 1 && copy.FindIndexById(21) == 0);
  copy.Clear();
  CHECK(source.FindIndexById(21) == 0);
  DisplayList assigned(other_storage, 2, other_slots, 4);
  assigned = source;
  CHECK(!assigned.HasIndex() && assigned.FindIndexById(21) == 0);
  assigned.Clear();
  DisplayList& same = source;
  source = same;
  CHECK(source.HasIndex() && source.FindIndexById(21) == 0);

  DisplayList moved(std::move(source));
  CHECK(moved.HasIndex() && moved.FindIndexById(21) == 0 && moved.Data() == source_storage);
  CHECK(!source.HasIndex() && source.Data() == nullptr && source.Count() == 0 &&
        source.Capacity() == 0);
  DisplayList next(other_storage, 2, other_slots, 4);
  CHECK(next.Push(Fill(17, {})));
  next = std::move(moved);
  CHECK(next.HasIndex() && next.FindIndexById(21) == 0 && next.FindById(17) == nullptr);
  CHECK(!moved.HasIndex() && moved.Data() == nullptr && moved.Count() == 0 &&
        moved.Capacity() == 0);
  DisplayList& same_next = next;
  next = std::move(same_next);
  CHECK(next.HasIndex() && next.FindIndexById(21) == 0 && next.Data() == source_storage);

  DisplayList other(other_storage, 2, other_slots, 4);
  CHECK(other.Push(Fill(17, {})));
  next.Swap(other);
  CHECK(next.HasIndex() && next.Data() == other_storage && next.Capacity() == 2 &&
        next.FindIndexById(17) == 0 && next.FindById(21) == nullptr);
  CHECK(other.HasIndex() && other.Data() == source_storage && other.Capacity() == 4 &&
        other.FindIndexById(21) == 0 && other.FindById(17) == nullptr);
  next.Clear();
  CHECK(other.FindIndexById(21) == 0);
  other.Swap(copy);
  CHECK(!other.HasIndex() && other.Count() == 0 && copy.HasIndex() &&
        copy.FindIndexById(21) == 0);
  return true;
}

bool NineSliceAppendKeepsIndexAndRejectsDuplicates() {
  StaticDisplayList<12> indexed;
  DrawCmd linear_storage[12]{};
  DisplayList linear(linear_storage, 12);
  const uint16_t image[9]{};
  const SurfaceView src = SurfaceView::FromRgb565(image, 3, 3, 3);
  constexpr Rect kDst{10, 12, 12, 9};
  for (DisplayList* list : {&indexed.List(), &linear}) {
    Canvas canvas(*list, {0, 0, 100, 80});
    CHECK(canvas.FillRect(15, {0, 0, 2, 2}, {}));
    CHECK(!canvas.BlitNineSlice(10, src, {0, 0, 3, 3}, {1, 1, 1, 1}, kDst));
    CHECK(list->Count() == 1 && list->FindIndexById(10) == -1);
    CHECK(canvas.BlitNineSlice(20, src, {0, 0, 3, 3}, {1, 1, 1, 1}, kDst));
    CHECK(list->Count() == 10 && list->TryPush(Fill(26, {})) == PushStatus::kDuplicateId);
    CHECK(!canvas.BlitNineSlice(40, src, {0, 0, 3, 3}, {1, 1, 1, 1}, kDst));
    CHECK(list->Count() == 10 && list->FindIndexById(40) == -1);
  }
  for (uint32_t id = 10; id < 32; ++id) {
    CHECK(indexed.List().FindIndexById(id) == linear.FindIndexById(id));
  }
  indexed.List().Swap(linear);
  CHECK(!indexed.List().HasIndex() && linear.HasIndex());
  for (std::size_t i = 0; i < linear.Count(); ++i) {
    CHECK(linear.FindById(linear.Data()[i].id) == linear.Data() + i);
  }
  return true;
}

DirtyResult BruteChanges(const DisplayList& prev, const DisplayList& curr, DisplayCaps caps) {
  const auto lookup = [](const DisplayList& list, uint32_t id) {
    for (std::size_t i = 0; i < list.Count(); ++i) {
      if (list.Data()[i].id == id) {
        return i;
      }
    }
    return list.Count();
  };
  const auto visible = [](const DrawCmd& cmd) { return cmd.bounds.Intersect(cmd.clip); };
  DirtyTracker reference(kSeparate);
  for (std::size_t i = 0; i < curr.Count(); ++i) {
    const DrawCmd& cmd = curr.Data()[i];
    const auto old = lookup(prev, cmd.id);
    if (old == prev.Count()) {
      reference.Invalidate(visible(cmd));
    } else if (!DrawCmdContentEquals(prev.Data()[old], cmd)) {
      reference.Invalidate(visible(prev.Data()[old]));
      reference.Invalidate(visible(cmd));
    }
  }
  for (std::size_t i = 0; i < prev.Count(); ++i) {
    const DrawCmd& cmd = prev.Data()[i];
    if (lookup(curr, cmd.id) == curr.Count()) {
      reference.Invalidate(visible(cmd));
    }
  }
  for (std::size_t i = 0; i < curr.Count(); ++i) {
    const DrawCmd& a = curr.Data()[i];
    const auto old_i = lookup(prev, a.id);
    if (old_i == prev.Count()) {
      continue;
    }
    for (std::size_t j = i + 1; j < curr.Count(); ++j) {
      const DrawCmd& b = curr.Data()[j];
      const auto old_j = lookup(prev, b.id);
      if (old_j == prev.Count()) {
        continue;
      }
      const DrawCmd& old_a = prev.Data()[old_i];
      const DrawCmd& old_b = prev.Data()[old_j];
      const bool curr_before = a.z_layer <= b.z_layer;
      const bool prev_before = old_a.z_layer < old_b.z_layer ||
                               (old_a.z_layer == old_b.z_layer && old_i < old_j);
      if (curr_before == prev_before) {
        continue;
      }
      const Rect a_visible = visible(a);
      const Rect b_visible = visible(b);
      Rect area = a_visible.Intersect(b_visible);
#if MCUI_RENDER_EFFECTS
      const auto affected = [&](const DrawCmd& pass, Rect changed) {
        if (pass.type != CmdType::kCustomPass || changed.Empty()) {
          return Rect{};
        }
        const auto r = pass.payload.custom_pass.read_radius;
        return visible(pass).Intersect({static_cast<int16_t>(changed.x - r),
                                        static_cast<int16_t>(changed.y - r),
                                        static_cast<int16_t>(changed.width + 2 * r),
                                        static_cast<int16_t>(changed.height + 2 * r)});
      };
      area = area.Union(affected(a, b_visible)).Union(affected(b, a_visible));
#endif
      reference.Invalidate(area);
    }
  }
  return reference.Compute(curr, curr, caps);
}

bool MatchesDirtyResult(const DirtyResult& actual, const DirtyResult& expect) {
  CHECK(actual.count == expect.count && actual.full_frame == expect.full_frame &&
        IsRect(actual.union_rect, expect.union_rect.x, expect.union_rect.y,
               expect.union_rect.width, expect.union_rect.height));
  for (std::size_t i = 0; i < DirtyResult::kMaxCapacity; ++i) {
    const Rect& rect = expect.rects[i];
    CHECK(IsRect(actual.rects[i], rect.x, rect.y, rect.width, rect.height));
  }
  return true;
}

bool LayerCacheEditsMatchBruteChanges() {
  constexpr std::array<uint8_t, 12> kLayers{0, 3, 7, 15, 64, 128, 200, 255, 21, 33, 100, 224};
  constexpr std::size_t kCapacity = 2 * kLayers.size();
  for (const std::size_t layer_count : {std::size_t{8}, kLayers.size()}) {
    const std::size_t count = 2 * layer_count;
    std::array<DrawCmd, kCapacity> baseline{};
    StaticDisplayList<kCapacity> previous;
    DisplayList& prev = previous.List();
    for (std::size_t i = 0; i < count; ++i) {
      const std::size_t layer_index = i % layer_count;
      baseline[i] = Fill(static_cast<uint32_t>(i + 1),
                         {static_cast<int16_t>(10 + 6 * layer_index),
                          static_cast<int16_t>(10 + 2 * (i / layer_count)), 8, 8});
      baseline[i].z_layer = kLayers[layer_index];
      CHECK(prev.Push(baseline[i]));
    }

    auto commands = baseline;
    const auto matches = [&](std::size_t dirty_count) {
      StaticDisplayList<kCapacity> current;
      DisplayList& curr = current.List();
      for (std::size_t i = 0; i < count; ++i) {
        CHECK(curr.Push(commands[i]));
      }
      const DirtyResult expect = BruteChanges(prev, curr, kCaps);
      CHECK(expect.count == dirty_count);
      DirtyTracker tracker(kSeparate);
      return MatchesDirtyResult(tracker.Compute(prev, curr, kCaps), expect);
    };

    CHECK(matches(0));
    std::swap(commands[0], commands[1]);
    CHECK(matches(0));
    commands = baseline;
    std::swap(commands[layer_count - 1], commands[count - 1]);
    CHECK(matches(1));
    commands = baseline;
    std::swap(commands[count - 2].z_layer, commands[count - 1].z_layer);
    CHECK(matches(1));
    commands = baseline;
    commands[0] = Fill(100, {4, 54, 6, 6});
    commands[0].z_layer = kLayers.front();
    CHECK(matches(2));
  }
  return true;
}

bool LargeEditsMatchBruteOrderDiff() {
  constexpr std::size_t kCount = 256;
  constexpr DisplayCaps kLargeCaps{.width = 320, .height = 240};
  constexpr Rect kLargeScreen{0, 0, 320, 240};
  enum class Edit { kHead, kMiddle, kTail, kSameLayer, kCrossLayer, kInterleaveLayers };
  for (const bool with_pass : {false, true}) {
#if !MCUI_RENDER_EFFECTS
    if (with_pass) {
      continue;
    }
#endif
    StaticDisplayList<kCount + 1> baseline;
    DisplayList& prev = baseline.List();
    for (std::size_t i = 0; i < kCount; ++i) {
      DrawCmd cmd = Fill(static_cast<uint32_t>(i + 1),
                         {static_cast<int16_t>((i % 16) * 17 + 10),
                          static_cast<int16_t>((i / 16) * 12 + 10), 6, 6});
      cmd.clip = kLargeScreen;
      cmd.z_layer = i % 4 == 3 ? 255 : static_cast<uint8_t>(i % 4);
      if (i == 60) {
        cmd.bounds = {75, 80, 6, 6};
      } else if (i == 64) {
        cmd.bounds = {80, 81, 6, 6};
#if MCUI_RENDER_EFFECTS
        if (with_pass) {
          cmd.type = CmdType::kCustomPass;
          cmd.bounds = {87, 80, 6, 6};
          cmd.payload.custom_pass = {
              [](const PixelPassContext&) { return RenderStatus::kOk; }, nullptr, 8};
        }
#endif
      }
      CHECK(prev.Push(cmd));
    }
    for (const Edit edit : {Edit::kHead, Edit::kMiddle, Edit::kTail, Edit::kSameLayer,
                           Edit::kCrossLayer, Edit::kInterleaveLayers}) {
      StaticDisplayList<kCount + 1> recorded;
      DisplayList& curr = recorded.List();
      const std::size_t insert = edit == Edit::kHead     ? 0
                                 : edit == Edit::kMiddle ? kCount / 2
                                                        : kCount;
      const bool inserts = edit == Edit::kHead || edit == Edit::kMiddle || edit == Edit::kTail;
      for (std::size_t i = 0; i <= kCount; ++i) {
        if (inserts && i == insert) {
          DrawCmd cmd = Fill(10001, {294, 207, 9, 8});
          cmd.clip = kLargeScreen;
          CHECK(curr.Push(cmd));
        }
        if (i == kCount || (edit == Edit::kMiddle && i == 130)) {
          continue;
        }
        std::size_t source = i;
        if (edit == Edit::kSameLayer) {
          source = i == 60 ? 64 : i == 64 ? 60 : i;
        } else if (edit == Edit::kInterleaveLayers) {
          source = i == 60 ? 61 : i == 61 ? 60 : i;
        }
        DrawCmd cmd = prev.Data()[source];
        if (edit == Edit::kCrossLayer && i == 60) {
          cmd.z_layer = 255;
        }
        CHECK(curr.Push(cmd));
      }
      const auto matches = [&](const DisplayList& before, const DisplayList& after) {
        const DirtyResult expect = BruteChanges(before, after, kLargeCaps);
        DirtyTracker tracker(kSeparate);
        const DisplayList linear_copy(after);
        for (const DisplayList* input : {&after, &linear_copy}) {
          CHECK(MatchesDirtyResult(tracker.Compute(before, *input, kLargeCaps), expect));
        }
        if (edit == Edit::kInterleaveLayers) {
          CHECK(expect.count == 0);
        } else {
          CHECK(expect.count != 0);
        }
        return true;
      };
      CHECK(matches(prev, curr) && matches(curr, prev));
    }
  }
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

bool TracksVisibleDamageWhileScrolling() {
  constexpr Rect kViewport{20, 10, 12, 16};
  DrawCmd a = Fill(1, {16, 6, 40, 10});
  a.clip = kViewport;
  DrawCmd b = a;
  b.bounds.y = 14;
  DisplayList prev(&a, 1), curr(&b, 1);
  CHECK(prev.Push(a) && curr.Push(b));
  DirtyTracker tracker(kSeparate);
  const auto dirty = tracker.Compute(prev, curr, kCaps);
  CHECK(dirty.count == 1 && IsRect(dirty.rects[0], 20, 10, 12, 14));
  return true;
}

bool MovingClipErasesOldDamageAndSkipsInvisibleCommands() {
  DrawCmd a = Fill(1, {10, 10, 60, 35});
  a.clip = {15, 14, 10, 12};
  DrawCmd b = a;
  b.clip.x = 30;
  DisplayList prev(&a, 1), curr(&b, 1);
  CHECK(prev.Push(a) && curr.Push(b));
  DirtyTracker tracker(kSeparate);
  auto dirty = tracker.Compute(prev, curr, kCaps);
  CHECK(dirty.count == 2 && IsRect(dirty.rects[0], 15, 14, 10, 12) &&
        IsRect(dirty.rects[1], 30, 14, 10, 12));

  a = b;
  b.bounds.x = 44;
  dirty = tracker.Compute(prev, curr, kCaps);
  CHECK(dirty.count == 1 && IsRect(dirty.rects[0], 30, 14, 10, 12));
  a = b;
  CHECK(tracker.Compute(prev, curr, kCaps).count == 0);
  const DisplayList empty;
  CHECK(tracker.Compute(empty, curr, kCaps).count == 0);
  CHECK(tracker.Compute(prev, empty, kCaps).count == 0);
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

  a[1].z_layer = 0;
  a[0].clip = {21, 10, 5, 20};
  a[1].clip = {19, 17, 8, 4};
  b[0] = a[1];
  b[1] = a[0];
  dirty = tracker.Compute(prev, curr, kCaps);
  CHECK(dirty.count == 1 && IsRect(dirty.rects[0], 21, 17, 3, 4));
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

constexpr Rect kArcScreen{0, 0, 320, 240};
constexpr DisplayCaps kArcCaps{.width = kArcScreen.width, .height = kArcScreen.height};

enum class ArcDamage { kReplay, kSmaller, kFallback, kNone };

bool VerifyArcReplay(DrawCmd before, DrawCmd after, ArcDamage expected, Rect required = {}) {
  DisplayList prev(&before, 1), curr(&after, 1);
  CHECK(prev.Push(before) && curr.Push(after));
  DirtyTracker tracker(kSeparate);
  const DirtyResult dirty = tracker.Compute(prev, curr, kArcCaps);
  if (expected == ArcDamage::kFallback) {
    CHECK(MatchesDirtyResult(dirty, BruteChanges(prev, curr, kArcCaps)));
  } else if (expected == ArcDamage::kSmaller) {
    int32_t dirty_pixels = 0;
    for (std::size_t i = 0; i < dirty.count; ++i) {
      dirty_pixels += dirty.rects[i].Area();
    }
    const Rect old_visible = before.bounds.Intersect(before.clip);
    const Rect new_visible = after.bounds.Intersect(after.clip);
    CHECK(dirty_pixels > 0 && 2 * dirty_pixels < old_visible.Union(new_visible).Area());
  } else if (expected == ArcDamage::kNone) {
    CHECK(dirty.count == 0);
  }
  if (!required.Empty()) {
    bool covered = false;
    for (std::size_t i = 0; i < dirty.count; ++i) {
      covered |= dirty.rects[i].Contains(required);
    }
    CHECK(covered);
  }

  std::vector<uint16_t> incremental(kArcScreen.Area());
  std::vector<uint16_t> full(kArcScreen.Area());
  SoftwareRasterizer rasterizer;
  const auto replay = [&](const Surface& target, const Rect& region, const DrawCmd& cmd) {
    rasterizer.FillRectRaw(target, {}, region, Color::FromHex(0x123456), nullptr);
    rasterizer.Draw(target, {}, region.Intersect(cmd.clip), cmd, nullptr);
  };
  for (const PixelFormat format : {PixelFormat::kRgb565, PixelFormat::kRgb565Swapped}) {
    const Surface actual{incremental.data(), kArcScreen.width, kArcScreen.height,
                         kArcScreen.width, format};
    const Surface reference{full.data(), kArcScreen.width, kArcScreen.height,
                            kArcScreen.width, format};
    replay(actual, kArcScreen, before);
    replay(reference, kArcScreen, after);
    const std::size_t bytes = full.size() * sizeof(full[0]);
    if (expected == ArcDamage::kSmaller) {
      CHECK(std::memcmp(incremental.data(), full.data(), bytes) != 0);
    }
    for (std::size_t i = 0; i < dirty.count; ++i) {
      replay(actual, dirty.rects[i], after);
    }
    CHECK(std::memcmp(incremental.data(), full.data(), bytes) == 0);
  }
  return true;
}

struct ArcCase {
  Point center;
  int16_t radius;
  int16_t thickness;
  int16_t old_start;
  int16_t old_end;
  int16_t new_start;
  int16_t new_end;
  ArcDamage expected;
  Rect clip = kArcScreen;
  Color color = Color::FromHex(0xF2C180, 177);
};

bool CheckCanvasArc(const ArcCase& test, Rect required = {}) {
  StaticDisplayList<1> prev, curr;
  Canvas old_canvas(prev.List(), kArcScreen), new_canvas(curr.List(), kArcScreen);
  old_canvas.SetClip(test.clip);
  new_canvas.SetClip(test.clip);
  CHECK(old_canvas.Arc(1, test.center, test.radius, test.thickness, test.old_start,
                       test.old_end, test.color));
  CHECK(new_canvas.Arc(1, test.center, test.radius, test.thickness, test.new_start,
                       test.new_end, test.color));
  const DrawCmd& before = prev.List().Data()[0];
  const DrawCmd& after = curr.List().Data()[0];
  CHECK(VerifyArcReplay(before, after, test.expected, required));
  CHECK(VerifyArcReplay(after, before, test.expected, required));
  return true;
}

bool CanvasArcSweepChangesMatchFullReplay() {
  constexpr ArcCase kCases[] = {
      {{50, 40}, 20, 2, 0, 870, 0, 900, ArcDamage::kSmaller},
      {{160, 120}, 93, 18, 450, 890, 450, 910, ArcDamage::kSmaller},
      {{160, 120}, 93, 18, 450, 1790, 450, 1810, ArcDamage::kSmaller},
      {{160, 120}, 93, 18, 450, 2690, 450, 2710, ArcDamage::kSmaller},
      {{160, 120}, 93, 18, 450, 3590, 450, 3610, ArcDamage::kSmaller},
      {{160, 120}, 96, 12, 3580, 4400, 20, 840, ArcDamage::kSmaller},
      {{160, 120}, 89, 22, 1850, 5450, 1850, 5350, ArcDamage::kSmaller},
      {{160, 120}, 89, 22, 1850, 5450, 1850, 3650, ArcDamage::kFallback},
      {{160, 120}, 89, 22, 0, 5, 0, 1805, ArcDamage::kFallback},
      {{160, 120}, 89, 22, 0, 900, 900, 1800, ArcDamage::kFallback},
      {{160, 120}, 89, 22, 0, 1, 1, 0, ArcDamage::kFallback},
      {{160, 120}, 89, 22, 32767, -32768, 0, -3600, ArcDamage::kNone},
      {{160, 120}, 89, 22, -3595, -2600, 5, 1000, ArcDamage::kNone},
      {{160, 120}, 89, 22, 3200, 3200, 3200, 3220, ArcDamage::kReplay},
      {{160, 120}, 89, 22, 3200, 3200, 3205, 3220, ArcDamage::kFallback},
      {{160, 120}, 14, 42, 200, 1980, 200, 2020, ArcDamage::kReplay, {145, 85, 50, 65}},
      {{160, 120}, 0, 1, 0, 0, 0, 15, ArcDamage::kReplay},
      {{-32760, 120}, 32767, 100, 3570, 3599, 3570, 3601, ArcDamage::kReplay},
      {{32760, 120}, 32730, 30, 1750, 1799, 1750, 1801, ArcDamage::kReplay},
  };
  for (const ArcCase& test : kCases) {
    if (!CheckCanvasArc(test)) {
      std::cerr << "angles " << test.old_start << ',' << test.old_end << " -> " << test.new_start
                << ',' << test.new_end << '\n';
      return false;
    }
  }

  constexpr ArcCase kStationaryRay{{160, 120}, 110, 12, 2534, 3634, 2534, 3644,
                                   ArcDamage::kSmaller, kArcScreen, Color::FromHex(0xFDFDFD)};
  CHECK(CheckCanvasArc(kStationaryRay, {128, 14, 1, 1}));
  return true;
}

DrawCmd RawArc(Rect bounds, int16_t end) {
  DrawCmd cmd{.id = 1, .type = CmdType::kArc, .bounds = bounds, .clip = kArcScreen,
              .color = Color::FromHex(0xF2C180, 177)};
  cmd.payload.arc = {{50, 40}, 20, 2, 0, end};
  return cmd;
}

bool UnsafeArcBoundsUseCompleteDamage() {
  DrawCmd before = RawArc({20, 10, 60, 60}, 1790);
  DrawCmd after = RawArc({20, 10, 60, 43}, 1800);
  CHECK(VerifyArcReplay(before, after, ArcDamage::kFallback));
  CHECK(VerifyArcReplay(after, before, ArcDamage::kFallback));

  const std::vector<uint8_t> zeros(kArcScreen.Area());
  const AlphaMaskDesc mask{SurfaceView::FromAlpha8(zeros.data(), kArcScreen.width,
                                                  kArcScreen.height, kArcScreen.width)};
  constexpr BlendMode kModes[] = {
      BlendMode::kSrc,
#if MCUI_RENDER_EFFECTS
      BlendMode::kDstIn,
      BlendMode::kSrcIn,
#endif
  };
  for (const BlendMode blend : kModes) {
    for (const bool full : {false, true}) {
      before = RawArc({20, 10, 60, 60}, full ? 3600 : 870);
      after = RawArc({20, 10, 61, 60}, full ? -3600 : 900);
      before.alpha_mask = after.alpha_mask = &mask;
      before.alpha_mask_hash = after.alpha_mask_hash = 1;
      before.blend_mode = after.blend_mode = blend;
      CHECK(VerifyArcReplay(before, after, ArcDamage::kFallback, {80, 40, 1, 1}));
      CHECK(VerifyArcReplay(after, before, ArcDamage::kFallback, {80, 40, 1, 1}));
    }
  }
  return true;
}

}

bool RunTests() {
  return GeometryAndSurface() && DisplayListRejectsInvalidPushes() &&
         IndexedDisplayListProbesAndFallsBack() && IndexedDisplayListTransfersBorrow() &&
         NineSliceAppendKeepsIndexAndRejectsDuplicates() && LayerCacheEditsMatchBruteChanges() &&
         LargeEditsMatchBruteOrderDiff() && DetectsMovesAndUsesHints() &&
         TracksVisibleDamageWhileScrolling() &&
         MovingClipErasesOldDamageAndSkipsInvisibleCommands() &&
         DetectsOnlyReversedDrawOrder() && AlignsAndRechecksOverlapBeforeThreshold() &&
         MergesByOverheadAndCapacity() && CanvasArcSweepChangesMatchFullReplay() &&
         UnsafeArcBoundsUseCompleteDamage();
}
