#include <algorithm>
#include <array>
#include <cstring>
#include <iostream>
#include <limits>
#include <utility>

#include "headless_backend.h"
#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/draw_id.h"
#include "mooncake_ui/render/frame_arena.h"
#include "mooncake_ui/render/owned_surface.h"
#include "mooncake_ui/render/software_rasterizer.h"
#include "mooncake_ui/render/std_allocator.h"

#if MCUI_RENDER_TTF
#include "fixtures/media_ttf.h"
#endif

namespace {

using mcui::backend::HeadlessBackend;
using namespace mcui::render;

#define CHECK(...)                                                              \
  do {                                                                          \
    if (!(__VA_ARGS__)) {                                                       \
      std::cerr << __func__ << ':' << __LINE__ << ": " << #__VA_ARGS__ << '\n'; \
      return false;                                                             \
    }                                                                           \
  } while (false)

class CountingAllocator final : public IAllocator {
 public:
  void* Allocate(const AllocRequest& request) override {
    if (++attempts == fail_at) {
      return nullptr;
    }
    for (Block& block : blocks_) {
      if (block.ptr == nullptr) {
        block = {heap_.Allocate(request), request};
        live += block.ptr != nullptr;
        allocations += block.ptr != nullptr;
        return block.ptr;
      }
    }
    return nullptr;
  }

  void Deallocate(void* ptr, const AllocRequest& request) override {
    for (Block& block : blocks_) {
      if (block.ptr == ptr && ptr != nullptr) {
        matching_requests &= request.bytes == block.request.bytes &&
                             request.alignment == block.request.alignment &&
                             request.domain == block.request.domain;
        heap_.Deallocate(ptr, block.request);
        block = {};
        --live;
        ++releases;
        return;
      }
    }
    matching_requests = false;
  }

  std::size_t attempts = 0;
  std::size_t fail_at = 0;
  std::size_t live = 0;
  std::size_t allocations = 0;
  std::size_t releases = 0;
  bool matching_requests = true;

 private:
  struct Block {
    void* ptr = nullptr;
    AllocRequest request{};
  };

  StdHeapAllocator heap_;
  std::array<Block, 4> blocks_{};
};

class PrepareProbe : public SoftwareRasterizer {
 public:
  RenderStatus PrepareFrame(const DisplayList& list, const Rect& bounds) override {
    ++prepare_calls;
    return failure == RenderStatus::kOk ? SoftwareRasterizer::PrepareFrame(list, bounds) : failure;
  }

  RenderStatus failure = RenderStatus::kOk;
  int prepare_calls = 0;
};

bool ChecksSizesAlignmentAndDomains() {
  constexpr auto kMax = std::numeric_limits<std::size_t>::max();
  std::size_t result = 5;
  CHECK(!CheckedAddSize(kMax, 1, result) && result == 5);
  CHECK(!CheckedMulSize(kMax, 2, result) && result == 5);
  CHECK(CheckedAddSize(kMax - 1, 1, result) && result == kMax);
  CHECK(CheckedMulSize(7, 9, result) && result == 63);
  CHECK(CheckedMulSize(kMax, 0, result) && result == 0);

  StdHeapAllocator allocator;
  for (std::size_t alignment : {1, 2, 16, 32, 64}) {
    const AllocRequest request{33, alignment, MemoryDomain::kPsramPreferred};
    void* ptr = allocator.Allocate(request);
    CHECK(ptr && reinterpret_cast<std::uintptr_t>(ptr) % alignment == 0);
    std::memset(ptr, 0xab, request.bytes);
    allocator.Deallocate(ptr, request);
  }
  CHECK(allocator.Allocate({0, 16}) == nullptr);
  CHECK(allocator.Allocate({16, 0}) == nullptr);
  CHECK(allocator.Allocate({16, 3}) == nullptr);
  CHECK(allocator.Allocate({kMax, 1}) == nullptr);
  CHECK(allocator.Allocate({32, 16, MemoryDomain::kDmaSram}) == nullptr);
  CHECK(allocator.Allocate({32, 16, MemoryDomain::kPsramRequired}) == nullptr);
  return true;
}

bool UsesFixedArenaWithTransactionalCopies() {
  alignas(64) std::byte buffer[129]{};
  FrameArena arena(buffer + 1, 128);
  struct alignas(32) Descriptor {
    uint32_t value;
  };
  CHECK(arena.Valid() && arena.CapacityBytes() == 128 && arena.RemainingBytes() == 128);
  Descriptor* first = arena.Alloc<Descriptor>();
  CHECK(first != nullptr && reinterpret_cast<std::uintptr_t>(first) % 32 == 0);
  CHECK(first->value == 0);
  first->value = 19;
  const std::size_t mark = arena.Checkpoint();
  const char* text = arena.CopyString("panel-alpha", 5);
  CHECK(text != nullptr && std::strcmp(text, "panel") == 0);
  const uint8_t bytes[]{42, 0, 15};
  const void* copied = arena.CopyBytes(bytes, sizeof(bytes), 8);
  CHECK(copied != nullptr && reinterpret_cast<std::uintptr_t>(copied) % 8 == 0);
  CHECK(std::memcmp(copied, bytes, sizeof(bytes)) == 0);
  const char* empty = arena.CopyString(nullptr, 0);
  CHECK(empty != nullptr && *empty == '\0');
  const std::size_t peak = arena.PeakBytes();
  CHECK(peak == arena.UsedBytes() && peak > mark);

  constexpr auto kMax = std::numeric_limits<std::size_t>::max();
  CHECK(arena.CopyBytes(nullptr, sizeof(bytes)) == nullptr);
  CHECK(arena.CopyBytes(bytes, 0) == nullptr);
  CHECK(arena.CopyBytes(bytes, 128) == nullptr);
  CHECK(arena.CopyBytes(bytes, sizeof(bytes), 3) == nullptr);
  CHECK(arena.CopyString(nullptr, 1) == nullptr);
  CHECK(arena.CopyString("x", kMax) == nullptr);
  CHECK(arena.CopyString("x", 128) == nullptr);
  CHECK(arena.Alloc<Descriptor>(kMax) == nullptr);
  CHECK(arena.Alloc<Descriptor>(0) == nullptr);
  CHECK(arena.AllocRaw(kMax) == nullptr && arena.UsedBytes() == peak);
  arena.Rollback(peak + 1);
  CHECK(arena.UsedBytes() == peak);
  arena.Rollback(mark);
  CHECK(arena.UsedBytes() == mark && arena.CopyString("panel", 5) == text);
  FrameArena moved(std::move(arena));
  CHECK(!arena.Valid() && moved.Valid() && first->value == 19);
  arena = std::move(moved);
  CHECK(arena.Valid() && !moved.Valid());
  arena.Reset();
  CHECK(arena.PeakBytes() == peak && arena.UsedBytes() == 0);
  CHECK(arena.Alloc<Descriptor>() == first);
  arena.Release();
  CHECK(!arena.Valid() && arena.PeakBytes() == 0 && arena.AllocRaw(1) == nullptr);
  return true;
}

bool PreservesObjectsAcrossEachAllocationFailure() {
  for (std::size_t failure = 1; failure <= 4; ++failure) {
    CountingAllocator allocator;
    allocator.fail_at = failure;
    {
      FrameArena arena;
      OwnedSurface image;
      CHECK(arena.Init(allocator, 64, 5) == RenderStatus::kInvalidConfig);
      CHECK(allocator.attempts == 0);
      const auto init_arena = [&](std::size_t bytes) {
        return arena.Init(allocator, bytes, 32, MemoryDomain::kPsramPreferred);
      };
      const auto make_image = [&](int16_t width) {
        return image.Create(allocator, width, 3, PixelFormat::kArgb8888, MemoryDomain::kDefault,
                            32);
      };
      auto arena_status = init_arena(64);
      auto image_status = make_image(5);
      CHECK(arena_status == (failure == 1 ? RenderStatus::kScratchExhausted : RenderStatus::kOk));
      CHECK(image_status == (failure == 2 ? RenderStatus::kScratchExhausted : RenderStatus::kOk));
      auto* old = arena.Alloc<uint32_t>();
      if (old != nullptr) {
        *old = 21;
      }
      const void* old_image = image.View().data;
      if (old_image != nullptr) {
        image.MutableSurface().RowArgb8888(0)[0] = 0xff123456u;
        image.MarkDirty();
      }

      arena_status = init_arena(96);
      image_status = make_image(7);
      CHECK(arena_status == (failure == 3 ? RenderStatus::kScratchExhausted : RenderStatus::kOk));
      CHECK(image_status == (failure == 4 ? RenderStatus::kScratchExhausted : RenderStatus::kOk));
      if (failure == 3) {
        CHECK(arena.CapacityBytes() == 64 && arena.UsedBytes() == sizeof(uint32_t) && *old == 21);
        CHECK(init_arena(96) == RenderStatus::kOk);
      }
      if (failure == 4) {
        CHECK(image.View().data == old_image && image.View().width == 5 && image.Version() == 2);
        CHECK(image.MutableSurface().RowArgb8888(0)[0] == 0xff123456u);
        CHECK(make_image(7) == RenderStatus::kOk);
      }
      CHECK(allocator.live == 2 && arena.Valid() && arena.CapacityBytes() == 96);
      CHECK(image.Valid() && image.View().width == 7 && image.Version() == 1);
      CHECK(image.View().stride_bytes == 32);
      CHECK(reinterpret_cast<std::uintptr_t>(image.View().data) % 32 == 0);
    }
    CHECK(allocator.live == 0 && allocator.allocations == allocator.releases);
    CHECK(allocator.matching_requests);
  }
  return true;
}

bool PublishesSurfaceVersionOnlyOnSuccess() {
  constexpr Rect kBounds{0, 0, 8, 6};
  CountingAllocator allocator;
  OwnedSurface image;
  CHECK(!image.Valid() && image.Version() == 0);
  CHECK(image.Create(allocator, 0, 1, PixelFormat::kArgb8888) == RenderStatus::kInvalidConfig);
  CHECK(image.Create(allocator, 1, 1, static_cast<PixelFormat>(255)) ==
        RenderStatus::kInvalidConfig);
  CHECK(image.Create(allocator, 8, 6, PixelFormat::kArgb8888) == RenderStatus::kOk);
  const void* original = image.View().data;
  CHECK(image.MutableSurface().Valid() && image.Version() == 1);
  DrawCmd storage[2]{};
  DisplayList list(storage, 2);
  Canvas canvas(list, kBounds);
  PrepareProbe rasterizer;
  constexpr Color kShade = Color::FromHex(0xdecafe, 128);
  CHECK(canvas.FillRect(1, kBounds, kShade));
  CHECK(image.RenderTo(rasterizer, list) == RenderStatus::kOk && image.Version() == 2);
  CHECK(image.MutableSurface().RowArgb8888(0)[0] == kShade.ToPremulArgb8888());
  rasterizer.failure = RenderStatus::kScratchExhausted;
  CHECK(image.RenderTo(rasterizer, list) == RenderStatus::kScratchExhausted &&
        image.Version() == 2);
  CHECK(image.MutableSurface().RowArgb8888(0)[0] == kShade.ToPremulArgb8888());
  rasterizer.failure = RenderStatus::kOk;
  CHECK(canvas.BlitSurface(2, image.View(), {}));
  CHECK(image.RenderTo(rasterizer, list) == RenderStatus::kInvalidConfig && image.Version() == 2);
  CHECK(rasterizer.prepare_calls == 2);
  image.MarkDirty();
  OwnedSurface moved(std::move(image));
  CHECK(!image.Valid() && image.Version() == 0 && moved.Version() == 3);
  CHECK(image.Create(allocator, 1, 1, PixelFormat::kAlpha8) == RenderStatus::kOk);
  image = std::move(moved);
  CHECK(!moved.Valid() && image.View().data == original && image.Version() == 3);
  CHECK(allocator.live == 1);
  image.Destroy();
  image.Destroy();
  CHECK(!image.Valid() && allocator.live == 0 && allocator.allocations == allocator.releases);
  CHECK(allocator.matching_requests);
  return true;
}

bool GeneratesStableIdsAndDiagnosesPushes() {
  DrawIdGen ids;
  const uint32_t root_id = ids.Id("volume");
  CHECK(root_id != 0 && !ids.PopScope());
  {
    DrawIdScopeGuard page(ids, "settings");
    CHECK(page.Active());
    const uint32_t volume = ids.Id("volume");
    CHECK(volume != root_id && ids.Id(17u) != ids.Id(17u, 2));
    CHECK(ids.Id("brightness") != volume && ids.Id("volume") == volume);
    CHECK(ids.PushScope(10u) && ids.Id("volume") != volume && ids.PopScope());
    CHECK(ids.Id("volume") == volume);
  }
  CHECK(ids.Depth() == 0 && ids.Id("volume") == root_id);
  for (std::size_t i = 0; i < DrawIdGen::kMaxScopeDepth; ++i) {
    CHECK(ids.PushScope(static_cast<uint32_t>(i)));
  }
  {
    DrawIdScopeGuard overflow(ids, "unused");
    CHECK(!overflow.Active());
  }
  CHECK(ids.Depth() == DrawIdGen::kMaxScopeDepth);
  ids.Reset();
  CHECK(ids.Id("volume") == root_id);

  DrawCmd storage[2]{};
  DisplayList list(storage, 2);
  CHECK(list.TryPush(DrawCmd{.id = 7}) == PushStatus::kOk);
  CHECK(list.TryPush(DrawCmd{.id = 7}) == PushStatus::kDuplicateId);
  CHECK(list.Count() == 1 && list.Push(DrawCmd{.id = 0}));
  CHECK(list.TryPush(DrawCmd{.id = 8}) == PushStatus::kFull && list.Count() == 2);
  CHECK(!list.Push(DrawCmd{.id = 7}));
  DisplayList no_storage(nullptr, 2);
  CHECK(no_storage.TryPush(DrawCmd{.id = 0}) == PushStatus::kFull);
  return true;
}

constexpr Rect kSource{1, 1, 8, 7};
constexpr NineSliceInsets kInsets{3, 2, 2, 3};
constexpr Rect kViewport{0, 0, 320, 80};

bool RecordsSubSurfaceAndNineSliceAtomically() {
  uint32_t pixels[10 * 9]{};
  const auto source = SurfaceView::FromArgb8888(pixels, 10, 9, 10);
  DrawCmd storage[10]{};
  DisplayList list(storage, 10);
  Canvas canvas(list, kViewport);
  CHECK(!canvas.BlitSubSurface(7, source, {-1, 1, 3, 3}, {}));
  CHECK(!canvas.BlitSubSurface(7, source, {1, 1, 32767, 3}, {}));
  CHECK(canvas.BlitSubSurface(7, source, kSource, {1, 2}, 4, BlendMode::kSrc, true, {1, 2, 1, 1}));
  const DrawCmd& cmd = storage[0];
  CHECK(cmd.payload.blit_surface.src.data == pixels + 11);
  CHECK(cmd.payload.blit_surface.src.width == 8 && cmd.payload.blit_surface.src.height == 7);
  CHECK(cmd.payload.blit_surface.src.stride_bytes == 40 && cmd.content_version == 4 && cmd.dither);
  CHECK(cmd.dirty_hint.x == 1 && cmd.dirty_hint.y == 2 && cmd.blend_mode == BlendMode::kSrc);
  CHECK(cmd.payload.blit_surface.edge_mode == EdgeMode::kTransparent);
  DrawCmd clamp_cmd = cmd;
  clamp_cmd.payload.blit_surface.edge_mode = EdgeMode::kClamp;
  CHECK(!DrawCmdContentEquals(cmd, clamp_cmd));
  const Rect destination{10, 12, 20, 15};
  CHECK(!canvas.BlitNineSlice(0xfffffff8u, source, kSource, kInsets, destination));
  CHECK(!canvas.BlitNineSlice(100, source, {1, 1, 10, 7}, kInsets, destination));
  CHECK(!canvas.BlitNineSlice(100, source, kSource, {3, 2, 6, 3}, destination));
  CHECK(!canvas.BlitNineSlice(100, source, kSource, {3, -1, 6, 3}, destination));
  CHECK(!canvas.BlitNineSlice(100, source, kSource, kInsets, {0, 0, 0, 2}));
  CHECK(list.Count() == 1);
  CHECK(canvas.PushTransform(Matrix2D::Scale(0, 1)));
  canvas.SetClip({});
  CHECK(!canvas.BlitNineSlice(100, source, kSource, kInsets, destination, SampleMode::kBilinear, 0,
                              BlendMode::kSrcOver, 0));
  CHECK(list.Count() == 1 && canvas.PopTransform());
  canvas.ResetClip();
  CHECK(list.Push(DrawCmd{.id = 108}));
  std::array<std::byte, sizeof(storage)> before;
  std::memcpy(before.data(), storage, sizeof(storage));
  const auto unchanged = [&] { return std::memcmp(storage, before.data(), sizeof(storage)) == 0; };
  CHECK(!canvas.BlitNineSlice(100, source, kSource, kInsets, destination));
  CHECK(list.Count() == 2 && unchanged());
  CHECK(canvas.BlitNineSlice(100, source, kSource, kInsets, destination, SampleMode::kBilinear, 0,
                             BlendMode::kSrc, 0));
  CHECK(list.Count() == 2 && unchanged());
  CHECK(!canvas.BlitNineSlice(200, source, kSource, kInsets, destination));
  CHECK(list.Count() == 2 && unchanged());

  canvas.SetClip({10, 12, 18, 15});
  CHECK(!canvas.BlitNineSlice(101, source, kSource, kInsets, destination));
  CHECK(list.Count() == 2 && unchanged());
  CHECK(canvas.BlitNineSlice(100, source, kSource, kInsets, destination));
  constexpr std::array<uint32_t, 6> kVisible{100, 101, 103, 104, 106, 107};
  CHECK(list.Count() == kVisible.size() + 2);
  for (std::size_t i = 0; i < kVisible.size(); ++i) {
    CHECK(storage[2 + i].id == kVisible[i]);
    CHECK(storage[2 + i].payload.blit_surface.edge_mode == EdgeMode::kClamp);
  }

  list.Clear();
  DisplayList tight(storage, 3);
  Canvas clipped(tight, kViewport);
  clipped.SetClip({10, 12, 18, 15});
  CHECK(tight.Push(DrawCmd{.id = 105}));
  CHECK(clipped.BlitNineSlice(100, source, kSource, {3, 0, 2, 0}, destination));
  CHECK(tight.Count() == tight.Capacity());
  CHECK(storage[1].id == 103 && storage[2].id == 104);

  canvas.ResetClip();
  CHECK(canvas.PushTransform(Matrix2D::Translate(4, -1)));
  CHECK(canvas.BlitNineSlice(0xfffffff7u, source, kSource, kInsets, {20, 19, 3, 4}));
  CHECK(list.Count() == 4);
  CHECK(storage[0].id == 0xfffffff7u && storage[3].id == 0xffffffffu);
  CHECK(storage[0].bounds.x == 24 && storage[0].bounds.y == 18);
  CHECK(storage[0].bounds.width == 1 && storage[0].bounds.height == 1);
  CHECK(storage[3].bounds.x == 25 && storage[3].bounds.y == 19);
  CHECK(storage[3].bounds.width == 2 && storage[3].bounds.height == 3);
  return true;
}

bool NineSliceCommandsAndFailureAtomicity() {
  const uint16_t pixels[10 * 9]{};
  const auto source = SurfaceView::FromRgb565(pixels, 10, 9, 10);
  constexpr Rect kDestination{10, 12, 20, 15};
  constexpr uint32_t kBaseId = 100;
  DrawCmd storage[10]{};
  int32_t index[16]{};
  for (const auto failure : {0, 1, 2}) {
    DisplayList list(storage, failure == 1 ? 9 : 10, index, std::size(index));
    Canvas canvas(list, kViewport);
    CHECK(canvas.FillRect(failure == 2 ? 108 : 7, {0, 0, 5, 5}, Color::FromHex(0xff8888)));
    std::array<std::byte, sizeof(storage)> before;
    std::memcpy(before.data(), storage, sizeof(storage));
    if (failure == 0) {
      CHECK(canvas.PushTransform(Matrix2D::Scale(0, 1)));
    }
    CHECK(!canvas.BlitNineSlice(kBaseId, source, kSource, kInsets, kDestination));
    CHECK(list.Count() == 1 && std::memcmp(before.data(), storage, sizeof(storage)) == 0);
    CHECK(list.FindById(storage[0].id) == &storage[0] && list.FindById(kBaseId) == nullptr);
  }

  DisplayList list(storage, std::size(storage), index, std::size(index));
  Canvas canvas(list, kViewport);
  canvas.SetLayer(3);
  CHECK(canvas.BlitNineSlice(kBaseId, source, kSource, kInsets, kDestination,
                             SampleMode::kNearest, 25, BlendMode::kSrc, 255, true));
  constexpr int16_t kSourceX[]{1, 4, 7, 9};
  constexpr int16_t kSourceY[]{1, 3, 5, 8};
  constexpr int16_t kDestX[]{10, 13, 28, 30};
  constexpr int16_t kDestY[]{12, 14, 24, 27};
  CHECK(list.Count() == 9);
  for (uint32_t cell = 0; cell < list.Count(); ++cell) {
    const auto col = cell % 3;
    const auto row = cell / 3;
    const auto src_w = static_cast<int16_t>(kSourceX[col + 1] - kSourceX[col]);
    const auto src_h = static_cast<int16_t>(kSourceY[row + 1] - kSourceY[row]);
    const auto dst_w = static_cast<int16_t>(kDestX[col + 1] - kDestX[col]);
    const auto dst_h = static_cast<int16_t>(kDestY[row + 1] - kDestY[row]);
    const auto src = SurfaceView::FromRgb565(pixels + 10 * kSourceY[row] + kSourceX[col],
                                             src_w, src_h, 10);
    const Matrix2D transform{.a = static_cast<float>(dst_w) / src_w,
                             .d = static_cast<float>(dst_h) / src_h,
                             .tx = static_cast<float>(kDestX[col]),
                             .ty = static_cast<float>(kDestY[row])};
    const DrawCmd expected{
        .id = kBaseId + cell,
        .z_layer = 3,
        .type = CmdType::kBlitSurface,
        .opaque = src_w == dst_w && src_h == dst_h,
        .bounds = {kDestX[col], kDestY[row], dst_w, dst_h},
        .clip = kViewport,
        .color = Color::FromHex(0xffffff),
        .payload = {.blit_surface = {src, transform, SampleMode::kNearest, 255, EdgeMode::kClamp}},
        .content_version = 25,
        .blend_mode = BlendMode::kSrc,
        .dither = true,
    };
    const auto& cmd = storage[cell];
    CHECK(cmd.id == expected.id && list.FindById(cmd.id) == &cmd);
    CHECK(DrawCmdContentEquals(cmd, expected));
    CHECK(cmd.dirty_hint.x == 0 && cmd.dirty_hint.y == 0 && cmd.dirty_hint.width == 0 &&
          cmd.dirty_hint.height == 0 && cmd.alpha_mask == nullptr);
  }
  return true;
}

bool SameBounds(const Rect& a, const Rect& b) {
  return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

bool TransformsSurfaceDrawing() {
  constexpr Rect kView{0, 0, 48, 40};
  constexpr int16_t kDx = 20;
  constexpr int16_t kDy = 17;
  constexpr Color kWhite = Color::FromHex(0xffffff);
  std::array<uint32_t, 9> source_pixels;
  source_pixels.fill(kWhite.ToPremulArgb8888());
  constexpr uint8_t kAlpha[]{255, 255, 255, 255};
  const SurfaceView source = SurfaceView::FromArgb8888(source_pixels.data(), 3, 3, 3);
  const SurfaceView alpha = SurfaceView::FromAlpha8(kAlpha, 2, 2, 2);
  DrawCmd commands[14]{};
  DisplayList list(commands, std::size(commands));
  Canvas canvas(list, kView);
  CHECK(canvas.PushTransform(Matrix2D::Translate(kDx, kDy)));
  CHECK(canvas.BlitSurface(1, source, {2, 2}));
  CHECK(canvas.BlitSubSurface(2, source, {1, 1, 2, 2}, {7, 2}));
  CHECK(canvas.BlitTransform(3, source, {.a = 2, .d = 2, .tx = 11, .ty = 2},
                             SampleMode::kNearest));
  CHECK(canvas.BlitNineSlice(4, source, {0, 0, 3, 3}, {1, 1, 1, 1}, {2, 12, 8, 6}));
  CHECK(canvas.AlphaMaskTransform(13, alpha, Matrix2D::Translate(14, 12), kWhite));

  constexpr Rect kLocalBounds[]{
      {2, 2, 3, 3},  {7, 2, 2, 2},  {11, 2, 6, 6},
      {2, 12, 1, 1}, {3, 12, 6, 1}, {9, 12, 1, 1},
      {2, 13, 1, 4}, {3, 13, 6, 4}, {9, 13, 1, 4},
      {2, 17, 1, 1}, {3, 17, 6, 1}, {9, 17, 1, 1},
      {14, 12, 2, 2},
  };
  CHECK(list.Count() == std::size(kLocalBounds));
  std::array<Rect, std::size(kLocalBounds)> expected{};
  for (std::size_t i = 0; i < expected.size(); ++i) {
    expected[i] = kLocalBounds[i];
    expected[i].x += kDx;
    expected[i].y += kDy;
    CHECK(SameBounds(commands[i].bounds, expected[i]));
  }
  std::array<uint32_t, kView.Area()> pixels{};
  const Surface target = Surface::FromArgb8888(pixels.data(), kView.width, kView.height,
                                              kView.width);
  SoftwareRasterizer rasterizer;
  CHECK(RenderToSurface(rasterizer, target, list) == RenderStatus::kOk);
  for (int16_t y = 0; y < kView.height; ++y) {
    for (int16_t x = 0; x < kView.width; ++x) {
      const bool painted = std::any_of(expected.begin(), expected.end(), [&](const Rect& rect) {
        return rect.Contains({x, y, 1, 1});
      });
      CHECK(pixels[y * kView.width + x] == (painted ? kWhite.ToPremulArgb8888() : 0));
    }
  }

#if MCUI_RENDER_EFFECTS
  CHECK(canvas.CustomPixelPass(14, {2, 2, 5, 4},
                               [](const PixelPassContext&) { return RenderStatus::kOk; }));
  CHECK(list.Count() == std::size(commands));
  CHECK(SameBounds(commands[13].bounds, {2 + kDx, 2 + kDy, 5, 4}));
#endif
  return true;
}

bool TranslatesBasicDrawingAndKeepsClearInDeviceCoordinates() {
  constexpr Rect kView{0, 0, 64, 48};
  constexpr int16_t kDx = 23;
  constexpr int16_t kDy = 17;
  constexpr Color kWhite = Color::FromHex(0xffffff);
  constexpr Glyph kGlyph{'A', 1, 1, 0, 0, 1, 0};
  constexpr uint8_t kGlyphBits[]{0x80};
  const BitmapFont bitmap_font{1, 0, FontBpp::k1Bit, &kGlyph, 1, kGlyphBits, sizeof(kGlyphBits)};
  constexpr uint16_t kPixel = kWhite.ToRgb565();
  constexpr uint8_t kAlpha[]{255};
  const AlphaMaskAsset mask{kAlpha, 1, 1, 1, 8};
#if MCUI_RENDER_TTF
  TtfFont ttf;
  using mcui::examples::kMediaFont;
  CHECK(ttf.Init(kMediaFont, sizeof(kMediaFont), 1));
#endif

  const auto record = [&](Canvas& canvas, int16_t dx, int16_t dy) {
    const auto point = [&](int16_t x, int16_t y) -> Point {
      return {static_cast<int16_t>(x + dx), static_cast<int16_t>(y + dy)};
    };
    const auto rect = [&](int16_t x, int16_t y, int16_t width, int16_t height) -> Rect {
      const Point origin = point(x, y);
      return {origin.x, origin.y, width, height};
    };
    CHECK(canvas.Clear(1, Color::FromHex(0)));
    CHECK(canvas.FillRect(2, rect(2, 3, 4, 5), kWhite));
    CHECK(canvas.RoundRect(3, rect(4, 7, 8, 5), 2, kWhite));
    CHECK(canvas.Line(4, point(9, 2), point(17, 4), 2, kWhite));
    CHECK(canvas.Arc(5, point(16, 11), 4, 2, 0, 2700, kWhite));
    CHECK(canvas.Text(6, point(2, 15), "A", 1, kWhite));
    CHECK(canvas.Text(7, point(8, 15), "A", bitmap_font, kWhite));
    CHECK(canvas.Blit(8, point(16, 3), &kPixel, 1, 1, 1));
    CHECK(canvas.AlphaMask(9, point(14, 3), kAlpha, 1, 1, 1, 8, kWhite));
    CHECK(canvas.AlphaMask(10, point(14, 5), mask, kWhite));
#if MCUI_RENDER_TTF
    CHECK(canvas.TextTtf(11, point(2, 18), "A", ttf, 12, kWhite));
    CHECK(canvas.TextTtfN(12, point(16, 18), "AB", 1, ttf, 12, kWhite));
#endif
    return true;
  };

  DrawCmd expected[12]{}, transformed[12]{};
  DisplayList expected_list(expected, std::size(expected));
  DisplayList transformed_list(transformed, std::size(transformed));
  Canvas expected_canvas(expected_list, kView);
  Canvas transformed_canvas(transformed_list, kView);
  CHECK(transformed_canvas.PushTransform(Matrix2D::Translate(kDx, kDy)));
  CHECK(record(expected_canvas, kDx, kDy) && record(transformed_canvas, 0, 0));
#if MCUI_RENDER_TTF
  CHECK(expected_list.Count() == 12);
#else
  CHECK(expected_list.Count() == 10);
#endif
  CHECK(transformed_list.Count() == expected_list.Count() &&
        transformed_canvas.IgnoredTransformCount() == 0);
  CHECK(SameBounds(expected[0].bounds, kView) && SameBounds(transformed[0].bounds, kView));
  for (std::size_t i = 0; i < expected_list.Count(); ++i) {
    CHECK(expected[i].id == transformed[i].id &&
          DrawCmdContentEquals(expected[i], transformed[i]));
  }
  return true;
}

bool RestoresTransformsAcrossClipScopes() {
  constexpr Rect kView{0, 0, 48, 40};
  constexpr Rect kSetClip{3, 4, 35, 30};
  constexpr Rect kPushedClip{5, 6, 30, 24};
  constexpr Rect kOuterClip{7, 8, 22, 19};
  constexpr Rect kInnerClip{8, 9, 20, 17};
  constexpr Rect kMaskBounds{9, 10, 2, 2};
  constexpr Matrix2D kTranslation = Matrix2D::Translate(20, 12);
  constexpr uint8_t kAlpha[]{255, 255, 255, 255};
  const AlphaMaskDesc mask{SurfaceView::FromAlpha8(kAlpha, 2, 2, 2), {9, 10}};
  DrawCmd commands[1]{};
  DisplayList list(commands, std::size(commands));
  Canvas canvas(list, kView);
  const auto has_transform = [&](const Matrix2D& expected) {
    const Matrix2D actual = canvas.Transform();
    return actual.a == expected.a && actual.b == expected.b && actual.c == expected.c &&
           actual.d == expected.d && actual.tx == expected.tx && actual.ty == expected.ty;
  };
  CHECK(canvas.PushTransform(kTranslation));
  canvas.SetClip(kSetClip);
  CHECK(SameBounds(canvas.Clip(), kSetClip));
  CHECK(canvas.PushClip(kPushedClip) && SameBounds(canvas.Clip(), kPushedClip));
  const ClipGuard outer = canvas.EnterClipScope(kOuterClip);
  CHECK(outer.active && SameBounds(canvas.Clip(), kOuterClip));
  CHECK(!canvas.PopTransform() && !canvas.PopClip() && has_transform(kTranslation));
  CHECK(canvas.SetAlphaMask(&mask));
  CHECK(canvas.FillRect(1, {-20, -12, kView.width, kView.height}, Color::FromHex(0xffffff)));
  CHECK(list.Count() == 1 && commands[0].alpha_mask == &mask);
  CHECK(SameBounds(commands[0].clip, kMaskBounds) && SameBounds(commands[0].bounds, kView));
  std::array<uint8_t, kView.Area()> pixels{};
  const Surface target = Surface::FromAlpha8(pixels.data(), kView.width, kView.height, kView.width);
  SoftwareRasterizer rasterizer;
  CHECK(RenderToSurface(rasterizer, target, list) == RenderStatus::kOk);
  CHECK(std::count(pixels.begin(), pixels.end(), 255) == kMaskBounds.Area());
  CHECK(pixels[10 * kView.width + 9] == 255 && pixels[11 * kView.width + 10] == 255);

  constexpr Matrix2D kScale = Matrix2D::Scale(2, 3);
  constexpr Matrix2D kScaled = Matrix2D::Multiply(kTranslation, kScale);
  CHECK(canvas.PushTransform(kScale) && has_transform(kScaled));
  const ClipGuard inner = canvas.EnterClipScope(kInnerClip);
  CHECK(inner.active && SameBounds(canvas.Clip(), kInnerClip) && !canvas.PopTransform());
  CHECK(canvas.PushTransform(Matrix2D::Translate(2, 3)));
  canvas.ExitClipScope(inner);
  CHECK(has_transform(kScaled) && SameBounds(canvas.Clip(), kOuterClip));
  CHECK(canvas.PopTransform() && has_transform(kTranslation) && !canvas.PopTransform());
  CHECK(canvas.PushTransform(kScale));
  canvas.ExitClipScope(outer);
  CHECK(has_transform(kTranslation) && SameBounds(canvas.Clip(), kPushedClip));
  CHECK(canvas.AlphaMask() == nullptr);
  CHECK(canvas.PopClip() && SameBounds(canvas.Clip(), kSetClip));
  CHECK(canvas.PopTransform() && canvas.Transform().IsIdentity() && !canvas.PopTransform());
  return true;
}

bool MaskedZeroOpacityNineSliceRecordsNothing() {
  constexpr Rect view{0, 0, 20, 20};
  constexpr Rect source_rect{0, 0, 3, 3};
  constexpr NineSliceInsets insets{1, 1, 1, 1};
  constexpr uint32_t white = 0xffffffffu;
  std::array<uint32_t, source_rect.Area()> source_pixels;
  source_pixels.fill(white);
  const SurfaceView source = SurfaceView::FromArgb8888(source_pixels.data(), 3, 3, 3);
  std::array<uint8_t, 8 * 8> coverage;
  coverage.fill(255);
  const AlphaMaskDesc mask{SurfaceView::FromAlpha8(coverage.data(), 8, 8, 8), {6, 6}};
  std::array<uint32_t, view.Area()> pixels;
  const Surface target = Surface::FromArgb8888(pixels.data(), view.width, view.height, view.width);
  DrawCmd commands[9]{};
  DisplayList list(commands, std::size(commands));
  Canvas canvas(list, view);
  SoftwareRasterizer rasterizer;
  CHECK(canvas.SetAlphaMask(&mask));
  for (BlendMode blend : {BlendMode::kSrcOver, BlendMode::kSrc}) {
    pixels.fill(white);
    const std::size_t before = list.Count();
    CHECK(canvas.BlitNineSlice(1, source, source_rect, insets, view, SampleMode::kBilinear,
                               0, blend, 0));
    CHECK(list.Count() == before);
    CHECK(RenderToSurface(rasterizer, target, list, {}, false) == RenderStatus::kOk);
    CHECK(std::count(pixels.begin(), pixels.end(), white) == 400);
  }
  CHECK(canvas.PushTransform(Matrix2D::Scale(0, 1)));
  CHECK(!canvas.BlitNineSlice(1, source, source_rect, insets, view, SampleMode::kBilinear,
                             0, BlendMode::kSrc, 0));
  CHECK(list.Count() == 0);
  return true;
}

bool ClampsBilinearSamplesWithinEachCell() {
  const uint32_t pixels[4]{0x80400000u, 0x80004000u, 0x80000040u, 0x80404040u};
  const auto source = SurfaceView::FromArgb8888(pixels, 2, 2, 2);
  uint32_t output[6 * 6]{};
  const auto surface = Surface::FromArgb8888(output, 6, 6, 6);
  const Rect bounds{0, 0, 6, 6};
  DrawCmd storage[1]{};
  DisplayList list(storage, 1);
  Canvas canvas(list, bounds);
  SoftwareRasterizer rasterizer;
  CHECK(canvas.BlitNineSlice(0, source, {0, 0, 2, 2}, {}, {1, 1, 4, 4}));
  CHECK(RenderToSurface(rasterizer, surface, list) == RenderStatus::kOk);
  CHECK(list.Count() == 1 && storage[0].id == 4);
  CHECK(output[7] == pixels[0] && output[10] == pixels[1]);
  CHECK(output[25] == pixels[2] && output[28] == pixels[3]);
  CHECK(output[14] == 0x80281010u);
  for (int i = 0; i < 6; ++i) {
    CHECK(output[i] == 0 && output[30 + i] == 0 && output[6 * i] == 0 && output[6 * i + 5] == 0);
  }
  return true;
}

Color CompositeOverRgb565(Color source, uint16_t background) {
  const uint32_t premul = source.ToPremulArgb8888();
  const auto channel = [&](int shift, int value, int precision) {
    const int expanded = (value << (8 - precision)) | (value >> (2 * precision - 8));
    const int foreground = (premul >> shift) & 0xff;
    return static_cast<uint8_t>(foreground + (expanded * (255 - source.a) + 127) / 255);
  };
  return Color::FromRgb(channel(16, background >> 11, 5), channel(8, (background >> 5) & 63, 6),
                        channel(0, background & 31, 5));
}

bool MatchesIndependentFullFrameWithZeroFrameAllocations() {
  constexpr Color kBackdrop = Color::FromHex(0x282830);
  constexpr std::array<Color, 9> kColors{
      Color::FromHex(0xdc7850, 120), Color::FromHex(0xa0a8c0, 140), Color::FromHex(0xecb860, 152),
      Color::FromHex(0x68b8c8, 132), Color::FromHex(0xb0d0a8, 128), Color::FromHex(0xe8a0b8, 172),
      Color::FromHex(0xb898c8, 152), Color::FromHex(0x58a8a0, 112), Color::FromHex(0x88a8e8, 160)};
  const DisplayCaps caps{.width = kViewport.width, .height = kViewport.height};
  HeadlessBackend direct_backend(caps);
  HeadlessBackend strip_backend(caps);
  PrepareProbe rasterizer;
  std::array<uint16_t, kViewport.Area()> direct_pixels{}, reference_pixels{};
  uint16_t primary[320 * 16]{};
  uint16_t secondary[320 * 16]{};
  DrawCmd direct_previous[9]{}, strip_previous[9]{};
  Compositor direct(direct_backend, rasterizer,
                    {.primary_surface = {direct_pixels.data(), 320, kViewport.height, 320},
                     .prev_cmd_storage = direct_previous,
                     .prev_cmd_capacity = 9,
                     .clear_color = kBackdrop});
  Compositor strip(strip_backend, rasterizer,
                   {.mode = RenderMode::kPartialStrip,
                    .primary_surface = {primary, 320, 16, 320},
                    .secondary_surface = {secondary, 320, 16, 320},
                    .prev_cmd_storage = strip_previous,
                    .prev_cmd_capacity = 9,
                    .clear_color = kBackdrop});
  const Surface reference{reference_pixels.data(), 320, kViewport.height, 320};
  CountingAllocator allocator;
  FrameArena arena;
  CHECK(arena.Init(allocator, 9 * sizeof(DrawCmd) + 10 * 9 * sizeof(uint32_t)) ==
        RenderStatus::kOk);

  constexpr Rect destinations[]{
      {11, 13, 82, 47}, {27, 24, 117, 38}, {58, 31, 3, 4}, {58, 31, 3, 4}};
  constexpr std::array<int16_t, 3> widths[]{{3, 77, 2}, {3, 112, 2}, {1, 0, 2}, {1, 0, 2}};
  constexpr std::array<int16_t, 3> heights[]{{2, 42, 3}, {2, 33, 3}, {1, 0, 3}, {1, 0, 3}};
  const std::size_t setup_allocations = allocator.attempts;
  for (std::size_t frame = 0; frame < std::size(destinations); ++frame) {
    DrawCmd* command_storage = arena.Alloc<DrawCmd>(9);
    uint32_t* texture = arena.Alloc<uint32_t>(10 * 9);
    CHECK(command_storage != nullptr && texture != nullptr);
    DisplayList commands(command_storage, 9);
    Canvas canvas(commands, kViewport);
    for (int row = 0; row < 7; ++row) {
      const int cell_row = row < 2 ? 0 : row >= 4 ? 2 : 1;
      for (int col = 0; col < 8; ++col) {
        const int cell_col = col < 3 ? 0 : col >= 6 ? 2 : 1;
        texture[(row + 1) * 10 + col + 1] = kColors[cell_row * 3 + cell_col].ToPremulArgb8888();
      }
    }
    const auto source = SurfaceView::FromArgb8888(texture, 10, 9, 10);
    CHECK(canvas.BlitNineSlice(100, source, kSource, kInsets, destinations[frame]));
    const auto status = frame == 3 ? RenderStatus::kIdle : RenderStatus::kOk;
    const auto direct_stats = direct.RenderFrame(commands);
    const auto strip_stats = strip.RenderFrame(commands);
    CHECK(direct_stats.status == status && strip_stats.status == status);
    CHECK(frame == 0 || (!direct_stats.full_frame && !strip_stats.full_frame));

    DrawCmd expected[9]{};
    DisplayList expected_list(expected, 9);
    Canvas expected_canvas(expected_list, kViewport);
    int16_t y = destinations[frame].y;
    for (int row = 0; row < 3; ++row) {
      int16_t x = destinations[frame].x;
      for (int col = 0; col < 3; ++col) {
        const uint32_t cell = row * 3 + col;
        const Rect rect{x, y, widths[frame][col], heights[frame][row]};
        if (!rect.Empty()) {
          CHECK(expected_canvas.FillRect(
              cell, rect, CompositeOverRgb565(kColors[cell], kBackdrop.ToRgb565())));
        }
        x += rect.width;
      }
      y += heights[frame][row];
    }
    CHECK(RenderToSurface(rasterizer, reference, expected_list, kBackdrop) == RenderStatus::kOk);
    const auto bytes = reference_pixels.size() * sizeof(uint16_t);
    CHECK(std::memcmp(reference_pixels.data(), direct_backend.Framebuffer(), bytes) == 0);
    CHECK(std::memcmp(reference_pixels.data(), strip_backend.Framebuffer(), bytes) == 0);
    CHECK(allocator.attempts == setup_allocations && allocator.live == 1);
    CHECK(arena.UsedBytes() != 0);
    arena.Reset();
  }
  CHECK(rasterizer.prepare_calls == 10);
  arena.Release();
  CHECK(allocator.live == 0 && allocator.releases == 1 && allocator.matching_requests);
  return true;
}

}

bool RunTests() {
  return ChecksSizesAlignmentAndDomains() && UsesFixedArenaWithTransactionalCopies() &&
         PreservesObjectsAcrossEachAllocationFailure() && PublishesSurfaceVersionOnlyOnSuccess() &&
         GeneratesStableIdsAndDiagnosesPushes() && RecordsSubSurfaceAndNineSliceAtomically() &&
         NineSliceCommandsAndFailureAtomicity() &&
         TransformsSurfaceDrawing() && TranslatesBasicDrawingAndKeepsClearInDeviceCoordinates() &&
         RestoresTransformsAcrossClipScopes() && MaskedZeroOpacityNineSliceRecordsNothing() &&
         ClampsBilinearSamplesWithinEachCell() &&
         MatchesIndependentFullFrameWithZeroFrameAllocations();
}
