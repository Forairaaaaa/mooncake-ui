#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include "headless_backend.h"
#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/frame_arena.h"
#include "mooncake_ui/render/software_rasterizer.h"
#include "mooncake_ui/render/text_layout.h"
#if MCUI_RENDER_TTF
#include "fixtures/media_ttf.h"
#include "mooncake_ui/render/ttf.h"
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

constexpr Color kBlack = Color::FromHex(0x000000);
constexpr Color kWhite = Color::FromHex(0xffffff);
constexpr Color kRed = Color::FromHex(0xff0000);
constexpr Color kBlue = Color::FromHex(0x0000ff);
constexpr Color kClear = Color::FromHex(0x183452);
constexpr uint16_t kSentinel = 0x76fa;
constexpr Rect kScreen{0, 0, 80, 58};

uint16_t Pixel(const HeadlessBackend& backend, int x, int y) {
  return backend.Framebuffer()[y * backend.Caps().width + x];
}

bool SamePixels(const HeadlessBackend& direct, const HeadlessBackend& strip) {
  return direct.FramebufferPixelCount() == strip.FramebufferPixelCount() &&
         std::memcmp(direct.Framebuffer(), strip.Framebuffer(),
                     direct.FramebufferPixelCount() * sizeof(uint16_t)) == 0;
}

class AlignedBackend : public HeadlessBackend {
 public:
  explicit AlignedBackend(DisplayCaps caps) : HeadlessBackend(caps) {}

  void Present(const Rect& area, const Surface& surface) override {
    const DisplayCaps caps = Caps();
    aligned &= area.x % caps.align_x == 0 && area.y % caps.align_y == 0 &&
               area.width % caps.align_x == 0 && area.height % caps.align_y == 0 &&
               surface.Valid() && surface.width == area.width && surface.height == area.height &&
               surface.format == caps.format;
    max_width = std::max(max_width, area.width);
    HeadlessBackend::Present(area, surface);
  }

  bool aligned = true;
  int16_t max_width = 0;
};

class CircleMask : public IMaskSpanProvider {
 public:
  explicit CircleMask(Point center = {39, 28}, int16_t radius = 24)
      : center_(center), radius_squared_(radius * radius) {}

  Span RowSpan(int16_t y) const override {
    const int dy = y - center_.y;
    if (dy * dy > radius_squared_) {
      return {};
    }
    int dx = 0;
    while ((dx + 1) * (dx + 1) + dy * dy <= radius_squared_) {
      ++dx;
    }
    return {static_cast<int16_t>(center_.x - dx), static_cast<int16_t>(center_.x + dx + 1)};
  }

 private:
  Point center_;
  int radius_squared_;
};

bool SubmitScene(DisplayList& list, bool updated, const uint16_t* sprite) {
  list.Clear();
  Canvas canvas(list, kScreen);
  canvas.SetLayer(8);
  if (!canvas.FillRect(1, {1, 1, 8, 3}, Color::FromHex(0xffffff, 128))) {
    return false;
  }
  canvas.SetLayer(2);
  canvas.SetClip({5, 4, 70, 49});
  if (!canvas.FillRect(2, {1, 1, 6, 7}, kBlack) ||
      !canvas.RoundRect(3, {5, 7, 24, 17}, 5, kRed, 2, kWhite) ||
      !canvas.Line(4, {-2, 23}, {67, 40}, 3, kBlue) ||
      !canvas.Arc(5, {38, 22}, 15, 3, 2700, 4000, kWhite) ||
      !canvas.Text(6, {7, 46}, "L1 5x7", 1, kWhite) || !canvas.Blit(7, {67, 28}, sprite, 2, 2, 3)) {
    return false;
  }
  canvas.ResetClip();
  if (updated) {
    return canvas.FillRect(9, {52, 2, 14, 8}, Color::FromHex(0x11ff11, 96));
  }
  return canvas.FillRect(8, {61, 46, 18, 11}, kRed);
}

bool BuffersMatchWithEmptyDeleteAndAlpha(PixelFormat format) {
  constexpr int16_t kDirectStride = 82;
  constexpr int16_t kTileWidth = 31;
  constexpr int16_t kTileHeight = 17;
  constexpr int16_t kTileStride = 34;
  const DisplayCaps caps{.width = kScreen.width,
                         .height = kScreen.height,
                         .align_x = 4,
                         .align_y = 2,
                         .format = format};
  std::array<uint16_t, kDirectStride * kScreen.height> direct_pixels;
  std::array<uint16_t, kTileStride * kTileHeight> strip_pixels;
  std::array<uint16_t, kTileStride * kTileHeight> second_pixels;
  direct_pixels.fill(kSentinel);
  strip_pixels.fill(kSentinel);
  second_pixels.fill(kSentinel);

  std::array<DrawCmd, 16> direct_previous{};
  std::array<DrawCmd, 16> strip_previous{};
  std::array<DrawCmd, 16> commands{};
  DisplayList list(commands.data(), commands.size());

  AlignedBackend direct_backend(caps);
  AlignedBackend strip_backend(caps);
  SoftwareRasterizer rasterizer;
  Compositor direct(
      direct_backend, rasterizer,
      {.primary_surface = {direct_pixels.data(), caps.width, caps.height, kDirectStride, format},
       .prev_cmd_storage = direct_previous.data(),
       .prev_cmd_capacity = direct_previous.size(),
       .clear_color = kClear,
       .dirty_config = {.merge_overhead_px = 0}});
  Compositor strip(
      strip_backend, rasterizer,
      {.mode = RenderMode::kPartialStrip,
       .primary_surface = {strip_pixels.data(), kTileWidth, kTileHeight, kTileStride, format},
       .secondary_surface = {second_pixels.data(), kTileWidth, kTileHeight, kTileStride, format},
       .prev_cmd_storage = strip_previous.data(),
       .prev_cmd_capacity = strip_previous.size(),
       .clear_color = kClear,
       .dirty_config = {.merge_overhead_px = 0}});
  const uint16_t clear =
      format == PixelFormat::kRgb565 ? kClear.ToRgb565() : kClear.ToRgb565Swapped();
  CHECK(direct.RenderFrame(list).full_frame && strip.RenderFrame(list).full_frame);
  CHECK(SamePixels(direct_backend, strip_backend));
  CHECK(Pixel(strip_backend, 0, 0) == clear);
  CHECK(strip_backend.PresentCallCount() == 12 && direct_backend.PresentCallCount() == 1);
  CHECK(strip_backend.max_width == 28);
  CHECK(second_pixels[0] != kSentinel);
  CHECK(direct_pixels[kScreen.width] == kSentinel && strip_pixels[kTileWidth] == kSentinel &&
        second_pixels[kTileWidth] == kSentinel);

  std::array<uint16_t, 6> sprite{0x07e0, 0x001f, kSentinel, 0xffe0, 0xf800, kSentinel};
  CHECK(SubmitScene(list, false, sprite.data()));
  const auto first_scene = direct.RenderFrame(list);
  CHECK(first_scene.dirty_pixels == strip.RenderFrame(list).dirty_pixels);
  CHECK(SamePixels(direct_backend, strip_backend));
  CHECK(Pixel(strip_backend, 63, 52) ==
        (format == PixelFormat::kRgb565 ? kRed.ToRgb565() : kRed.ToRgb565Swapped()));
  constexpr auto kGreen = Color::FromHex(0x00ff00);
  CHECK(Pixel(strip_backend, 67, 28) ==
        (format == PixelFormat::kRgb565 ? kGreen.ToRgb565() : kGreen.ToRgb565Swapped()));

  CHECK(SubmitScene(list, true, sprite.data()));
  const auto direct_stats = direct.RenderFrame(list);
  const auto strip_stats = strip.RenderFrame(list);
  CHECK(!direct_stats.full_frame && direct_stats.dirty_pixels == strip_stats.dirty_pixels);
  CHECK(SamePixels(direct_backend, strip_backend));
  CHECK(Pixel(strip_backend, 63, 52) == clear);

  const auto present = strip_backend.PresentCallCount();
  const auto begin = strip_backend.BeginFrameCount();
  const auto end = strip_backend.EndFrameCount();
  const auto unchanged = strip.RenderFrame(list);
  CHECK(unchanged.dirty_pixels == 0 && unchanged.cmd_count == 0 && !unchanged.full_frame);
  CHECK(direct.RenderFrame(list).dirty_rect_count == 0);
  CHECK(begin == strip_backend.BeginFrameCount() && end == strip_backend.EndFrameCount() &&
        present == strip_backend.PresentCallCount());
  CHECK(direct_backend.BeginFrameCount() == 3 && direct_backend.EndFrameCount() == 3 &&
        direct_backend.PresentCallCount() ==
            1 + first_scene.dirty_rect_count + direct_stats.dirty_rect_count);

  sprite[0] = 0xffff;
  direct.Invalidate({67, 28, 2, 2});
  strip.Invalidate({67, 28, 2, 2});
  CHECK(direct.RenderFrame(list).dirty_pixels == strip.RenderFrame(list).dirty_pixels);
  CHECK(SamePixels(direct_backend, strip_backend) && Pixel(strip_backend, 67, 28) == 0xffff);
  list.Clear();
  CHECK(direct.RenderFrame(list).dirty_pixels == strip.RenderFrame(list).dirty_pixels);
  CHECK(SamePixels(direct_backend, strip_backend) && Pixel(strip_backend, 67, 28) == clear);
  CHECK(direct_backend.aligned && strip_backend.aligned);
  return true;
}

bool RespectsMaskAndTargetClipping() {
  CircleMask mask;
  const DisplayCaps caps{.width = kScreen.width, .height = kScreen.height, .mask = &mask};
  std::array<uint16_t, kScreen.Area()> direct_pixels;
  std::array<uint16_t, 17 * 7> strip_pixels;
  direct_pixels.fill(kSentinel);
  strip_pixels.fill(kSentinel);
  std::array<DrawCmd, 4> previous_a{};
  std::array<DrawCmd, 4> previous_b{};
  std::array<DrawCmd, 4> commands{};
  DisplayList list(commands.data(), commands.size());
  Canvas canvas(list, kScreen);
  CHECK(canvas.Clear(1, kBlue));
  CHECK(canvas.FillRect(2, {8, 17, 70, 12}, Color::FromHex(0xffffff, 128)));

  SoftwareRasterizer rasterizer;
  HeadlessBackend direct_backend(caps);
  HeadlessBackend strip_backend(caps);
  Compositor direct(direct_backend, rasterizer,
                    {.primary_surface = {direct_pixels.data(), caps.width, caps.height, caps.width},
                     .prev_cmd_storage = previous_a.data(),
                     .prev_cmd_capacity = previous_a.size()});
  Compositor strip(strip_backend, rasterizer,
                   {.mode = RenderMode::kPartialStrip,
                    .primary_surface = {strip_pixels.data(), 17, 7, 17},
                    .prev_cmd_storage = previous_b.data(),
                    .prev_cmd_capacity = previous_b.size()});

  CHECK(direct.RenderFrame(list).full_frame && strip.RenderFrame(list).full_frame);
  CHECK(SamePixels(direct_backend, strip_backend));
  for (int16_t y = 0; y < caps.height; ++y) {
    const Span span = mask.RowSpan(y);
    for (int x = 0; x < caps.width; ++x) {
      const bool visible = x >= span.x_min && x < span.x_max;
      const int index = y * caps.width + x;
      CHECK(visible ? direct_pixels[index] != kSentinel : direct_pixels[index] == kSentinel);
      CHECK(visible ? Pixel(strip_backend, x, y) != 0 : Pixel(strip_backend, x, y) == 0);
    }
  }

  std::array<uint16_t, 35> offset_pixels;
  offset_pixels.fill(kSentinel);
  const Surface offset{offset_pixels.data(), 5, 5, 7, PixelFormat::kRgb565Swapped};
  rasterizer.FillRectRaw(offset, {37, 2}, {38, 1, 8, 5}, kBlue, &mask);
  for (int y = 0; y < 5; ++y) {
    const Span span = mask.RowSpan(static_cast<int16_t>(y + 2));
    for (int x = 0; x < 7; ++x) {
      const bool painted = y < 4 && x >= 1 && x < 5 && x + 37 >= span.x_min && x + 37 < span.x_max;
      CHECK(offset_pixels[y * 7 + x] == (painted ? kBlue.ToRgb565Swapped() : kSentinel));
    }
  }
  return true;
}

class CountingRasterizer : public SoftwareRasterizer {
 public:
  void FillRectRaw(const Surface& target, const Point& origin, const Rect& clip, Color color,
                   const IMaskSpanProvider* mask) override {
    ++clears;
    SoftwareRasterizer::FillRectRaw(target, origin, clip, color, mask);
  }

  void Draw(const Surface& target, const Point& origin, const Rect& clip, const DrawCmd& cmd,
            const IMaskSpanProvider* mask) override {
    ++draws;
    SoftwareRasterizer::Draw(target, origin, clip, cmd, mask);
  }

  int clears = 0;
  int draws = 0;
};

bool CullsByDrawOrderWithoutClearing() {
  std::array<uint16_t, kScreen.Area()> pixels{};
  std::array<DrawCmd, 8> previous{};
  std::array<DrawCmd, 8> commands{};
  DisplayList list(commands.data(), commands.size());
  Canvas canvas(list, kScreen);
  canvas.SetLayer(10);
  CHECK(canvas.FillRect(1, {4, 4, 8, 8}, Color::FromHex(0xffffff, 128)));
  canvas.SetLayer(3);
  CHECK(canvas.Clear(2, kBlue));
  canvas.SetLayer(8);
  CHECK(canvas.Clear(3, kBlack));
  canvas.SetLayer(0);
  CHECK(canvas.FillRect(4, {1, 1, 10, 10}, kRed));

  CountingRasterizer rasterizer;
  HeadlessBackend backend({.width = kScreen.width, .height = kScreen.height});
  Compositor compositor(
      backend, rasterizer,
      {.primary_surface = {pixels.data(), kScreen.width, kScreen.height, kScreen.width},
       .prev_cmd_storage = previous.data(),
       .prev_cmd_capacity = previous.size(),
       .clear_color = kRed});
  const auto stats = compositor.RenderFrame(list);
  CHECK(stats.culled_cmds == 2 && rasterizer.clears == 0 && rasterizer.draws == 2);
  CHECK(Pixel(backend, 3, 5) == kBlack.ToRgb565());
  CHECK(Pixel(backend, 4, 5) == Color::FromHex(0x808080).ToRgb565());

  CHECK(list.Push({.id = 5,
                   .z_layer = 20,
                   .type = CmdType::kBlit,
                   .opaque = true,
                   .bounds = kScreen,
                   .clip = kScreen,
                   .payload = {.blit = {}}}));
  compositor.InvalidateAll();
  CHECK(compositor.RenderFrame(list).culled_cmds == 2);
  CHECK(Pixel(backend, 3, 5) == kBlack.ToRgb565());
  return true;
}

bool HandlesHistoryOverflowAndInvalidSurfaces() {
  std::array<uint16_t, 64> pixels{};
  pixels.fill(kSentinel);
  std::array<DrawCmd, 2> guarded_history{DrawCmd{.id = 900}, DrawCmd{.id = 901}};
  std::array<DrawCmd, 2> commands{};
  DisplayList list(commands.data(), commands.size());
  Canvas canvas(list, {0, 0, 8, 8});
  CHECK(canvas.FillRect(1, {0, 0, 5, 5}, kRed) && canvas.FillRect(2, {4, 4, 4, 4}, kBlue));

  HeadlessBackend backend({.width = 8, .height = 8});
  SoftwareRasterizer rasterizer;
  Compositor compositor(backend, rasterizer,
                        {.primary_surface = {pixels.data(), 8, 8, 8},
                         .prev_cmd_storage = guarded_history.data(),
                         .prev_cmd_capacity = 1});
  const FrameStats overflow = compositor.RenderFrame(list);
  CHECK(overflow.status == RenderStatus::kScratchExhausted);
  CHECK(compositor.RenderFrame(list).status == RenderStatus::kScratchExhausted);
  CHECK(backend.BeginFrameCount() == 0 && backend.PresentCallCount() == 0);
  CHECK(backend.EndFrameCount() == 0);
  CHECK(std::all_of(pixels.begin(), pixels.end(),
                    [](uint16_t pixel) { return pixel == kSentinel; }));
  CHECK(std::all_of(backend.Framebuffer(), backend.Framebuffer() + backend.FramebufferPixelCount(),
                    [](uint16_t pixel) { return pixel == 0; }));
  CHECK(guarded_history[0].id == 900 && guarded_history[1].id == 901);
  list.Clear();
  CHECK(canvas.FillRect(1, {0, 0, 5, 5}, kRed));
  CHECK(compositor.RenderFrame(list).full_frame);
  CHECK(compositor.RenderFrame(list).dirty_rect_count == 0 && backend.BeginFrameCount() == 1);
  CHECK(guarded_history[0].id == 1 && guarded_history[1].id == 901);

  compositor.Invalidate({7, 7, 1, 1});
  CHECK(canvas.FillRect(2, {4, 4, 4, 4}, kBlue));
  CHECK(compositor.RenderFrame(list).status == RenderStatus::kScratchExhausted);
  CHECK(backend.BeginFrameCount() == 1 && backend.PresentCallCount() == 1);
  list.Clear();
  CHECK(canvas.FillRect(1, {0, 0, 5, 5}, kRed));
  const FrameStats recovered = compositor.RenderFrame(list);
  CHECK(recovered.status == RenderStatus::kOk && !recovered.full_frame);
  CHECK(recovered.dirty_pixels == 1 && backend.BeginFrameCount() == 2);

  Compositor no_history(backend, rasterizer, {.primary_surface = {pixels.data(), 8, 8, 8}});
  CHECK(no_history.RenderFrame(list).full_frame && no_history.RenderFrame(list).full_frame);
  Compositor invalid(backend, rasterizer, {.primary_surface = {pixels.data(), 7, 8, 8}});
  CHECK(invalid.RenderFrame(list).dirty_rect_count == 0 && backend.BeginFrameCount() == 4);
  return true;
}

bool RejectsInvalidHardwareConfiguration() {
  constexpr DisplayCaps kCaps{.width = 16, .height = 8, .align_x = 4, .align_y = 2};
  constexpr auto kSwapped = PixelFormat::kRgb565Swapped;
  uint16_t pixels[256]{};
  DrawCmd history[1]{};
  const DisplayList empty;
  SoftwareRasterizer rasterizer;
  for (const auto mode : {RenderMode::kDirectBuffer, RenderMode::kPartialStrip}) {
    const CompositorConfig base{
        .mode = mode,
        .primary_surface = {pixels, 16, 8, 16},
        .secondary_surface = {pixels + 128, 16, 8, 16},
        .prev_cmd_storage = history,
        .prev_cmd_capacity = 1,
    };
    const auto rejected = [&](DisplayCaps caps, const CompositorConfig& config) {
      AlignedBackend backend(caps);
      Compositor compositor(backend, rasterizer, config);
      const auto stats = compositor.RenderFrame(empty);
      return stats.dirty_rect_count == 0 && backend.BeginFrameCount() == 0 &&
             backend.PresentCallCount() == 0;
    };
    auto caps = kCaps;
    caps.width = 15;
    CHECK(rejected(caps, base));
    caps = kCaps;
    caps.height = 7;
    CHECK(rejected(caps, base));

    auto config = base;
    config.primary_surface.format = kSwapped;
    CHECK(rejected(kCaps, config));
    config = base;
    config.secondary_surface.format = kSwapped;
    CHECK(rejected(kCaps, config));
    config = base;
    config.secondary_surface.pixels = pixels + 127;
    CHECK(rejected(kCaps, config));
    config.primary_surface.pixels = pixels + 64;
    config.secondary_surface.pixels = pixels;
    CHECK(rejected(kCaps, config));
    if (mode == RenderMode::kPartialStrip) {
      config = base;
      config.primary_surface.width = 3;
      CHECK(rejected(kCaps, config));
      config = base;
      config.primary_surface.height = 1;
      CHECK(rejected(kCaps, config));
    }

    AlignedBackend backend(kCaps);
    Compositor compositor(backend, rasterizer, base);
    CHECK(compositor.RenderFrame(empty).full_frame && backend.aligned);
  }
  return true;
}

bool SkipsHistoryCopyOnlyForEquivalentCommands() {
  HeadlessBackend backend({.width = 8, .height = 8});
  SoftwareRasterizer rasterizer;
  uint16_t pixels[64]{};
  DrawCmd history[1]{};
  DrawCmd commands[1]{};
  DisplayList list(commands, 1);
  Canvas canvas(list, {0, 0, 8, 8});
  Compositor compositor(
      backend, rasterizer,
      {.primary_surface = {pixels, 8, 8, 8}, .prev_cmd_storage = history, .prev_cmd_capacity = 1});
  CHECK(canvas.FillRect(1, {10, 10, 2, 2}, kRed));
  CHECK(compositor.RenderFrame(list).full_frame && history[0].dirty_hint.Empty());
  commands[0].dirty_hint = {10, 10, 1, 1};
  CHECK(compositor.RenderFrame(list).dirty_rect_count == 0 && history[0].dirty_hint.Empty());

  commands[0].color = kBlue;
  CHECK(compositor.RenderFrame(list).dirty_rect_count == 0);
  CHECK(DrawCmdContentEquals(history[0], commands[0]) && !history[0].dirty_hint.Empty());
  commands[0].id = 2;
  CHECK(compositor.RenderFrame(list).dirty_rect_count == 0 && history[0].id == 2);
  CHECK(backend.BeginFrameCount() == 1 && backend.PresentCallCount() == 1);
  return true;
}

bool UpdatesOnlyReorderedOverlap() {
  constexpr Rect kView{0, 0, 20, 12};
  std::array<uint16_t, kView.Area()> pixels{};
  std::array<DrawCmd, 3> history{};
  std::array<DrawCmd, 3> commands{};
  DisplayList list(commands.data(), commands.size());
  Canvas canvas(list, kView);

  HeadlessBackend backend({.width = kView.width, .height = kView.height});
  SoftwareRasterizer rasterizer;
  Compositor compositor(backend, rasterizer,
                        {.primary_surface = {pixels.data(), kView.width, kView.height, kView.width},
                         .prev_cmd_storage = history.data(),
                         .prev_cmd_capacity = history.size(),
                         .dirty_config = {.merge_overhead_px = 0}});
  CHECK(canvas.FillRect(1, {1, 1, 8, 7}, kRed) && canvas.FillRect(2, {7, 6, 8, 4}, kBlue));
  CHECK(compositor.RenderFrame(list).full_frame);
  CHECK(Pixel(backend, 7, 6) == kBlue.ToRgb565());
  std::swap(commands[0], commands[1]);
  const auto stats = compositor.RenderFrame(list);
  CHECK(stats.dirty_pixels == 4 && stats.dirty_rect_count == 1);
  CHECK(Pixel(backend, 7, 6) == kRed.ToRgb565() && Pixel(backend, 9, 6) == kBlue.ToRgb565());
  CHECK(backend.LastFrameDirtyRectCount() == 1);
  const auto& rect = backend.LastFrameDirtyRects()[0];
  CHECK(rect.x == 7 && rect.y == 6 && rect.width == 2 && rect.height == 2);
  CHECK(backend.ExportStatsJson(stats).find("\"dirty_pixels\":4") != std::string::npos);
  return true;
}

bool ClipsAndTruncatesPrimitiveInput() {
  constexpr Rect kView{0, 0, 8, 8};
  std::array<DrawCmd, 4> commands{};
  DisplayList list(commands.data(), commands.size());
  Canvas canvas(list, kView);
  CHECK(canvas.Text(1, {0, 0}, "123456789012345678901234567890", 1, kWhite));
  CHECK(list.Data()[0].payload.text.text_len == 24);
  const uint16_t source = 0;
  CHECK(!canvas.Blit(2, {0, 0}, nullptr, 1, 1, 1));
  CHECK(!canvas.Blit(2, {0, 0}, &source, 1, 1, 0));
  CHECK(!canvas.Line(2, {0, 0}, {1, 1}, 0, kBlue));
  CHECK(!canvas.Arc(2, {0, 0}, -1, 1, 0, 3600, kBlue));
  canvas.SetClip({2, 3, 8, 7});
  CHECK(canvas.FillRect(3, kView, kRed));
  const auto& clip = list.Data()[1].clip;
  CHECK(clip.x == 2 && clip.y == 3 && clip.width == 6 && clip.height == 5);
  return true;
}

bool FailedLongTextRewindsArena() {
  constexpr char kText[] = "AAAAAAAAAAAAAAAAAAAAAAAAAA";
  constexpr char kNoInk[] = "ZZZZZZZZZZZZZZZZZZZZZZZZZZ";
  constexpr Glyph kGlyphs[] = {{'A', 1, 1, 0, 0, 1, 0}};
  constexpr uint8_t kBitmap[] = {0x80};
  const BitmapFont font{1, 0, FontBpp::k1Bit, kGlyphs, 1, kBitmap, sizeof(kBitmap)};
  for (const bool bitmap_font : {false, true}) {
    uint8_t arena_storage[128]{};
    FrameArena arena(arena_storage, sizeof(arena_storage));
    DrawCmd commands[2]{};
    DisplayList list(commands, std::size(commands));
    Canvas canvas(list, {0, 0, 32, 8}, &arena);
    const auto record = [&](uint32_t id) {
      return bitmap_font ? canvas.Text(id, {0, 0}, kText, font, kWhite)
                         : canvas.Text(id, {0, 0}, kText, 1, kWhite);
    };
    CHECK(record(1));
    const std::size_t used = arena.UsedBytes();
    CHECK(used == sizeof(kText) && commands[0].payload.text.is_external);
    CHECK(!record(1) && arena.UsedBytes() == used && list.Count() == 1);
    CHECK(!canvas.Text(2, {0, 0}, kNoInk, font, kWhite));
    CHECK(!canvas.Text(2, {100, 0}, kText, 255, kWhite));
    CHECK(arena.UsedBytes() == used && list.Count() == 1);
    CHECK(canvas.FillRect(2, {0, 0, 1, 1}, kRed));
    CHECK(!record(3) && arena.UsedBytes() == used && list.Count() == 2);
    CHECK(std::strcmp(commands[0].payload.text.external.ptr, kText) == 0);
  }
  return true;
}

struct StripTrace {
  struct Event {
    char step;
    const uint16_t* pixels;
  };

  void Add(char step, const Surface& surface) {
    if (count < events.size()) {
      events[count] = {step, surface.pixels};
    }
    ++count;
  }

  std::array<Event, 9> events{};
  std::size_t count = 0;
};

class StripTraceBackend : public HeadlessBackend {
 public:
  StripTraceBackend(DisplayCaps caps, StripTrace& trace) : HeadlessBackend(caps), trace_(trace) {}

  void WaitSurfaceReady(const Surface& surface) override { trace_.Add('w', surface); }

  void Present(const Rect& area, const Surface& surface) override {
    trace_.Add('p', surface);
    HeadlessBackend::Present(area, surface);
  }

 private:
  StripTrace& trace_;
};

class StripTraceRasterizer : public SoftwareRasterizer {
 public:
  explicit StripTraceRasterizer(StripTrace& trace) : trace_(trace) {}

  void FillRectRaw(const Surface& target, const Point& origin, const Rect& clip, Color color,
                   const IMaskSpanProvider* mask) override {
    trace_.Add('r', target);
    SoftwareRasterizer::FillRectRaw(target, origin, clip, color, mask);
  }

 private:
  StripTrace& trace_;
};

bool WaitsBeforeWritingEachStrip() {
  StripTrace trace;
  StripTraceBackend backend({.width = 8, .height = 5}, trace);
  StripTraceRasterizer rasterizer(trace);
  uint16_t primary[16]{};
  uint16_t secondary[16]{};
  DrawCmd previous[1]{};
  const DisplayList list;
  Compositor compositor(backend, rasterizer,
                        {.mode = RenderMode::kPartialStrip,
                         .primary_surface = {primary, 8, 2, 8},
                         .secondary_surface = {secondary, 8, 2, 8},
                         .prev_cmd_storage = previous,
                         .prev_cmd_capacity = 1});
  CHECK(compositor.RenderFrame(list).full_frame);
  CHECK(trace.count == trace.events.size());
  constexpr char kSteps[] = "wrp";
  const uint16_t* expected_buffers[]{primary, secondary, primary};
  for (std::size_t i = 0; i < trace.count; ++i) {
    CHECK(trace.events[i].step == kSteps[i % 3]);
    CHECK(trace.events[i].pixels == expected_buffers[i / 3]);
  }
  CHECK(compositor.RenderFrame(list).dirty_rect_count == 0 && trace.count == trace.events.size());
  return true;
}

class DeferredRasterizer : public IRasterizer {
 public:
  explicit DeferredRasterizer(SoftwareRasterizer& software) : software_(software) {}

  RenderStatus PrepareFrame(const DisplayList& list, const Rect& bounds) override {
    ++prepare_calls;
    return rejection == RenderStatus::kOk ? software_.PrepareFrame(list, bounds) : rejection;
  }

  void FillRectRaw(const Surface& target, const Point& origin, const Rect& clip, Color color,
                   const IMaskSpanProvider* mask) override {
    Enqueue({target, origin, clip, {.color = color}, mask, true});
  }

  void Draw(const Surface& target, const Point& origin, const Rect& clip, const DrawCmd& cmd,
            const IMaskSpanProvider* mask) override {
    Enqueue({target, origin, clip, cmd, mask});
  }

  void FinishSurface(const Surface& target) override {
    ++finish_calls;
    std::size_t remaining = 0;
    for (std::size_t i = 0; i < pending_; ++i) {
      const Work& work = queue_[i];
      const Surface& submitted = work.target;
      if (submitted.BytesData() != target.BytesData() || submitted.width != target.width ||
          submitted.height != target.height ||
          submitted.EffectiveStrideBytes() != target.EffectiveStrideBytes() ||
          submitted.format != target.format) {
        queue_[remaining++] = work;
      } else if (work.raw) {
        software_.FillRectRaw(submitted, work.origin, work.clip, work.cmd.color, work.mask);
      } else {
        software_.Draw(submitted, work.origin, work.clip, work.cmd, work.mask);
      }
    }
    pending_ = remaining;
  }

  std::size_t pending() const { return pending_; }

  RenderStatus rejection = RenderStatus::kOk;
  int prepare_calls = 0;
  int finish_calls = 0;

 private:
  struct Work {
    Surface target;
    Point origin;
    Rect clip;
    DrawCmd cmd;
    const IMaskSpanProvider* mask;
    bool raw = false;
  };

  void Enqueue(const Work& work) {
    if (pending_ == queue_.size()) {
      std::abort();
    }
    queue_[pending_++] = work;
  }

  SoftwareRasterizer& software_;
  std::array<Work, 16> queue_{};
  std::size_t pending_ = 0;
};

class DeferredBlitFillAccelerator : public IBlitFillAccelerator {
 public:
  bool TryFillRect(const Surface& target, const Point& origin, const Rect& clip, Color color,
                   BlendMode blend) override {
    Record(target, origin, clip);
    ++fill_calls;
    last_color = color;
    last_blend = blend;
    return !reject_fills && Enqueue(target, origin, clip,
                                    {.bounds = clip, .color = color, .blend_mode = blend});
  }

  bool TryBlitSurface(const Surface& target, const Point& origin, const Rect& clip,
                      const BlitSurfaceRequest& request) override {
    Record(target, origin, clip);
    ++blit_calls;
    last_blit = request;
    saw_blit_row_offset |= origin.y != 0;
    return !reject_blits && !request.src.ByteSpan().Overlaps(target.ByteSpan()) &&
           Enqueue(target, origin, clip,
                   {.type = CmdType::kBlitSurface,
                    .bounds = clip,
                    .color = request.tint_color,
                    .payload = {.blit_surface = {request.src, request.transform,
                                                 request.sample_mode, request.opacity,
                                                 request.edge_mode}},
                    .blend_mode = request.blend_mode});
  }

  void FinishSurface(const Surface& target) override {
    ++finish_calls;
    std::size_t remaining = 0;
    for (std::size_t i = 0; i < pending_; ++i) {
      const Work& work = queue_[i];
      const Surface& submitted = work.target;
      if (submitted.BytesData() == target.BytesData() && submitted.width == target.width &&
          submitted.height == target.height && submitted.format == target.format &&
          submitted.EffectiveStrideBytes() == target.EffectiveStrideBytes()) {
        software_.Draw(submitted, work.origin, work.clip, work.cmd, nullptr);
      } else {
        queue_[remaining++] = work;
      }
    }
    pending_ = remaining;
  }

  std::size_t pending() const { return pending_; }

  Rect last_clip{};
  Color last_color{};
  BlendMode last_blend = BlendMode::kSrcOver;
  BlitSurfaceRequest last_blit{};
  int fill_calls = 0;
  int blit_calls = 0;
  int finish_calls = 0;
  bool reject_fills = false;
  bool reject_blits = false;
  bool saw_blit_row_offset = false;

 private:
  struct Work {
    Surface target;
    Point origin;
    Rect clip;
    DrawCmd cmd;
  };

  void Record(const Surface& target, Point origin, const Rect& clip) {
    const Rect bounds{origin.x, origin.y, target.width, target.height};
    if (!target.Valid() || !bounds.Contains(clip) || clip.Right() != clip.x + clip.width ||
        clip.Bottom() != clip.y + clip.height) {
      std::abort();
    }
    last_clip = clip;
  }

  bool Enqueue(const Surface& target, Point origin, const Rect& clip, const DrawCmd& cmd) {
    if (pending_ == queue_.size()) {
      std::abort();
    }
    queue_[pending_++] = {target, origin, clip, cmd};
    return true;
  }

  SoftwareRasterizer software_;
  std::array<Work, 24> queue_{};
  std::size_t pending_ = 0;
};

bool EqualRect(const Rect& lhs, const Rect& rhs) {
  return lhs.x == rhs.x && lhs.y == rhs.y && lhs.width == rhs.width && lhs.height == rhs.height;
}

bool AcceleratorFillsPreserveOrderAndMasks() {
  constexpr Point kOrigin{4, 7};
  constexpr Rect kArea{4, 7, 4, 3};
  constexpr Rect kOutside{0, 0, 3, 3};
  constexpr Rect kWideClip{2, 6, 8, 5};
  constexpr Color kTransparentRed{255, 0, 0, 0};
  std::array<uint32_t, 15> pixels, expected;
  pixels.fill(0x12345678);
  expected = pixels;
  const auto target = Surface::FromArgb8888(pixels.data(), 4, 3, 5);
  const auto reference = Surface::FromArgb8888(expected.data(), 4, 3, 5);
  DeferredBlitFillAccelerator accelerator;
  SoftwareRasterizer software, rasterizer;
  CHECK(rasterizer.Accelerator() == nullptr);
  rasterizer.SetAccelerator(&accelerator);
  CHECK(rasterizer.Accelerator() == &accelerator);

  const auto clear = [&](Color color) {
    software.FillRectRaw(reference, kOrigin, kWideClip, color, nullptr);
    rasterizer.FillRectRaw(target, kOrigin, kWideClip, color, nullptr);
  };
  const auto draw = [&](const DrawCmd& cmd, const IMaskSpanProvider* mask = nullptr) {
    software.Draw(reference, kOrigin, kWideClip, cmd, mask);
    rasterizer.Draw(target, kOrigin, kWideClip, cmd, mask);
  };
  clear(Color::FromHex(0x0000ff, 200));
  CHECK(accelerator.fill_calls == 1 && accelerator.last_blend == BlendMode::kSrc &&
        accelerator.last_color.a == 200 && EqualRect(accelerator.last_clip, kArea));
  draw({.bounds = {3, 8, 4, 1}, .color = Color::FromHex(0xffffff, 96)});
  CHECK(accelerator.pending() == 2 && accelerator.finish_calls == 0);
  CHECK(EqualRect(accelerator.last_clip, {4, 8, 3, 1}));

  auto different_width = target;
  auto different_height = target;
  auto different_stride = target;
  auto different_format = target;
  --different_width.width;
  --different_height.height;
  different_stride.stride_bytes += 4;
  different_format.format = PixelFormat::kAlpha8;
  for (const auto& other : {reference, different_width, different_height, different_stride,
                            different_format}) {
    rasterizer.FinishSurface(other);
    CHECK(accelerator.pending() == 2 && pixels.front() == 0x12345678);
  }
  rasterizer.FinishSurface(target);
  CHECK(accelerator.pending() == 0 && pixels == expected);

  const int finishes = accelerator.finish_calls;
  rasterizer.FillRectRaw({}, kOrigin, kArea, kClear, nullptr);
  rasterizer.FillRectRaw(target, kOrigin, kOutside, kClear, nullptr);
  rasterizer.Draw({}, kOrigin, kArea, {.bounds = kArea, .color = kBlue}, nullptr);
  draw({.bounds = kOutside, .color = kBlue});
  draw({.bounds = kArea, .color = kTransparentRed});
  CHECK(accelerator.fill_calls == 2 && accelerator.finish_calls == finishes && pixels == expected);

  draw({.bounds = kArea, .color = kTransparentRed, .blend_mode = BlendMode::kSrc});
  CHECK(accelerator.pending() == 1 && accelerator.last_blend == BlendMode::kSrc &&
        accelerator.last_color.a == 0 && pixels.front() != 0);
  rasterizer.FinishSurface(target);
  CHECK(pixels == expected && pixels.front() == 0 && pixels[4] == 0x12345678);

  clear(kRed);
  const uint8_t coverage[] = {255, 128};
  const AlphaMaskDesc alpha_mask{SurfaceView::FromAlpha8(coverage, 2, 1, 2), {5, 8}};
  draw({.bounds = kArea, .clip = kArea, .color = kBlue, .blend_mode = BlendMode::kSrc,
        .alpha_mask = &alpha_mask});
  CHECK(accelerator.fill_calls == 4 && accelerator.pending() == 0 && pixels == expected);
  CHECK(pixels.front() == 0 && pixels[6] == kBlue.ToPremulArgb8888());

  class FirstColumn : public IMaskSpanProvider {
   public:
    Span RowSpan(int16_t) const override { return {4, 5}; }
  } mask;
  clear(kBlue);
  draw({.bounds = kArea, .color = kRed}, &mask);
  CHECK(accelerator.fill_calls == 5 && accelerator.pending() == 0 && pixels == expected);
  clear(kRed);
  draw({.bounds = kArea, .color = kBlue, .dither = true});
  CHECK(accelerator.fill_calls == 6 && accelerator.pending() == 0 && pixels == expected);

  clear(kBlue);
  accelerator.reject_fills = true;
  clear(kRed);
  CHECK(accelerator.fill_calls == 8 && accelerator.pending() == 0 && pixels == expected);
  draw({.bounds = kArea, .color = Color::FromHex(0xffffff, 128)});
  CHECK(accelerator.fill_calls == 9 && accelerator.pending() == 0 && pixels == expected);
  rasterizer.SetAccelerator(nullptr);
  CHECK(rasterizer.Accelerator() == nullptr);
  return true;
}

bool AcceleratorRoundRectsSplitAtTheSolidMiddle() {
  constexpr Point kOrigin{1, 2};
  constexpr Rect kArea{1, 2, 11, 11};
  constexpr int16_t kStride = 13;
  struct RoundRectCase {
    Rect bounds;
    Rect clip;
    Rect middle;
    int16_t radius;
    int16_t border;
    BlendMode blend = BlendMode::kSrcOver;
  };
  constexpr RoundRectCase kCases[]{
      {{2, 3, 8, 8}, kArea, {2, 3, 8, 8}, 0, 0},
      {{2, 3, 8, 8}, kArea, {2, 5, 8, 4}, 2, 0},
      {{2, 3, 9, 7}, {4, 5, 5, 8}, {4, 6, 5, 1}, 3, 1},
      {{2, 3, 9, 9}, kArea, {4, 5, 5, 5}, 0, 2, BlendMode::kSrc},
      {{2, 3, 8, 8}, {2, 3, 9, 2}, {}, 2, 1},
      {{2, 3, 8, 8}, kArea, {}, 4, 4},
  };
  for (const auto& shape : kCases) {
    for (bool reject : {false, true}) {
      std::array<uint16_t, kStride * kArea.height> pixels, expected;
      pixels.fill(kSentinel);
      expected = pixels;
      const Surface target{pixels.data(), kArea.width, kArea.height, kStride};
      const Surface reference{expected.data(), kArea.width, kArea.height, kStride};
      const DrawCmd cmd{.type = CmdType::kRoundRect,
                        .bounds = shape.bounds,
                        .color = kWhite,
                        .payload = {.round_rect = {shape.radius, shape.border,
                                                   Color::FromHex(0xff0000, 128)}},
                        .blend_mode = shape.blend};
      DeferredBlitFillAccelerator accelerator;
      SoftwareRasterizer software, rasterizer;
      rasterizer.SetAccelerator(&accelerator);
      const Color background = Color::FromHex(0x0000ff, 31);
      rasterizer.FillRectRaw(target, kOrigin, kArea, background, nullptr);
      software.FillRectRaw(reference, kOrigin, kArea, background, nullptr);
      CHECK(accelerator.last_color.a == 255 && accelerator.pending() == 1);
      accelerator.reject_fills = reject;
      rasterizer.Draw(target, kOrigin, shape.clip, cmd, nullptr);
      software.Draw(reference, kOrigin, shape.clip, cmd, nullptr);

      const bool delegated = !shape.middle.Empty();
      CHECK(accelerator.fill_calls == (delegated ? 2 : 1));
      CHECK(!delegated || EqualRect(accelerator.last_clip, shape.middle));
      if (reject || !delegated) {
        CHECK(accelerator.finish_calls == 1 && accelerator.pending() == 0 && pixels == expected);
      } else if (shape.radius == 0 && shape.border == 0) {
        CHECK(accelerator.finish_calls == 0 && accelerator.pending() == 2);
        CHECK(pixels[0] == kSentinel);
      } else {
        CHECK(accelerator.finish_calls == 1 && accelerator.pending() == 1);
        for (int16_t y = 0; y < kArea.height; ++y) {
          for (int16_t x = 0; x < kArea.width; ++x) {
            const Rect pixel{static_cast<int16_t>(kOrigin.x + x),
                             static_cast<int16_t>(kOrigin.y + y), 1, 1};
            const int offset = y * kStride + x;
            CHECK(pixels[offset] ==
                  (shape.middle.Contains(pixel) ? kBlue.ToRgb565() : expected[offset]));
          }
        }
      }
      rasterizer.FinishSurface(target);
      CHECK(accelerator.pending() == 0 && pixels == expected);
    }
  }

  constexpr Point kLargeOrigin{32766, 0};
  constexpr Rect kLargeBounds{32766, 0, 8, 8};
  constexpr Rect kRepresentableColumn{32766, 0, 1, 8};
  uint16_t pixels[64]{}, expected[64]{};
  const Surface target{pixels, 8, 8, 8}, reference{expected, 8, 8, 8};
  const DrawCmd cmd{.type = CmdType::kRoundRect,
                    .bounds = kLargeBounds,
                    .color = kWhite,
                    .payload = {.round_rect = {2, 2, Color::FromHex(0xff0000, 128)}}};
  DeferredBlitFillAccelerator accelerator;
  SoftwareRasterizer software, rasterizer;
  rasterizer.SetAccelerator(&accelerator);
  rasterizer.FillRectRaw(target, kLargeOrigin, kRepresentableColumn, kBlue, nullptr);
  software.FillRectRaw(reference, kLargeOrigin, kRepresentableColumn, kBlue, nullptr);
  rasterizer.Draw(target, kLargeOrigin, kLargeBounds, cmd, nullptr);
  software.Draw(reference, kLargeOrigin, kLargeBounds, cmd, nullptr);
  CHECK(accelerator.fill_calls == 1 && accelerator.finish_calls == 1 && accelerator.pending() == 0);
  CHECK(std::equal(std::begin(pixels), std::end(pixels), expected));
  return true;
}

bool InvalidBlitsPreservePendingWorkUnlessTheyClearZeroMask() {
  constexpr Rect kArea{0, 0, 2, 1};
  std::array<uint32_t, 2> pixels{kBlack.ToPremulArgb8888(), kBlack.ToPremulArgb8888()};
  const auto initial = pixels;
  const auto target = Surface::FromArgb8888(pixels.data(), 2, 1, 2);
  DeferredBlitFillAccelerator accelerator;
  SoftwareRasterizer rasterizer;
  rasterizer.SetAccelerator(&accelerator);
  rasterizer.FillRectRaw(target, {}, kArea, kRed, nullptr);
  CHECK(accelerator.pending() == 1 && accelerator.finish_calls == 0 && pixels == initial);

  class FirstColumn : public IMaskSpanProvider {
   public:
    Span RowSpan(int16_t) const override { return {0, 1}; }
  } row_mask;
  DrawCmd raw{.type = CmdType::kBlit,
              .bounds = kArea,
              .clip = kArea,
              .payload = {.blit = {nullptr, 2, 1, 2, {}}},
              .blend_mode = BlendMode::kSrcOver,
              .dither = true};
  DrawCmd surface{.type = CmdType::kBlitSurface,
                  .bounds = kArea,
                  .clip = kArea,
                  .payload = {.blit_surface = {{}, Matrix2D::Identity(), SampleMode::kNearest,
                                               255, EdgeMode::kClamp}}};
  rasterizer.Draw(target, {}, kArea, raw, nullptr);
  CHECK(accelerator.pending() == 1 && accelerator.finish_calls == 0 && pixels == initial);
  rasterizer.Draw(target, {}, kArea, surface, &row_mask);
  CHECK(accelerator.pending() == 1 && accelerator.finish_calls == 0 && pixels == initial);

  constexpr uint8_t kCoverage[]{0, 255};
  const AlphaMaskDesc alpha_mask{SurfaceView::FromAlpha8(kCoverage, 2, 1, 2)};
  raw.blend_mode = surface.blend_mode = BlendMode::kSrc;
  raw.alpha_mask = surface.alpha_mask = &alpha_mask;
  rasterizer.Draw(target, {}, kArea, raw, nullptr);
  CHECK(accelerator.pending() == 0 && accelerator.finish_calls == 1 && pixels[0] == 0 &&
        pixels[1] == kRed.ToPremulArgb8888());
  rasterizer.FillRectRaw(target, {}, kArea, kBlue, nullptr);
  CHECK(accelerator.pending() == 1);
  rasterizer.Draw(target, {}, kArea, surface, nullptr);
  CHECK(accelerator.pending() == 0 && accelerator.finish_calls == 2 && pixels[0] == 0 &&
        pixels[1] == kBlue.ToPremulArgb8888() && accelerator.blit_calls == 0);
  return true;
}

bool AcceleratorRgb565BlitsPreserveRoundingAndOverlap() {
  constexpr Rect kPixel{0, 0, 1, 1};
  constexpr uint16_t kSource = 0x2000;
  constexpr uint16_t kBackground = 0xc800;
  uint16_t pixel = kBackground, expected = kBackground;
  const Surface target{&pixel, 1, 1, 1}, reference{&expected, 1, 1, 1};
  DeferredBlitFillAccelerator accelerator;
  SoftwareRasterizer software, rasterizer;
  rasterizer.SetAccelerator(&accelerator);
  DrawCmd raw{.type = CmdType::kBlit,
              .bounds = kPixel,
              .color = Color::FromHex(0, 128),
              .payload = {.blit = {&kSource, 1, 1, 1, {}}}};
  DrawCmd surface{.type = CmdType::kBlitSurface,
                  .bounds = kPixel,
                  .payload = {.blit_surface = {SurfaceView::FromRgb565(&kSource, 1, 1, 1),
                                               Matrix2D::Identity(), SampleMode::kNearest, 128,
                                               EdgeMode::kClamp}}};
  rasterizer.Draw(target, {}, kPixel, raw, nullptr);
  software.Draw(reference, {}, kPixel, raw, nullptr);
  CHECK(accelerator.blit_calls == 0 && accelerator.finish_calls == 1 && pixel == expected &&
        pixel == 0x7000);

  pixel = expected = kBackground;
  rasterizer.Draw(target, {}, kPixel, surface, nullptr);
  software.Draw(reference, {}, kPixel, surface, nullptr);
  CHECK(accelerator.blit_calls == 1 && accelerator.pending() == 1 && pixel == kBackground);
  rasterizer.FinishSurface(target);
  CHECK(pixel == expected && pixel == 0x7800);

  raw.color.a = 0;
  surface.payload.blit_surface.opacity = 0;
  const int finishes = accelerator.finish_calls;
  rasterizer.Draw(target, {}, kPixel, raw, nullptr);
  rasterizer.Draw(target, {}, kPixel, surface, nullptr);
  CHECK(pixel == 0x7800 && accelerator.finish_calls == finishes && accelerator.blit_calls == 1);
  surface.payload.blit_surface.src = {};
  surface.payload.blit_surface.opacity = 255;
  rasterizer.Draw(target, {}, kPixel, surface, nullptr);
  auto invalid = raw;
  invalid.color.a = 255;
  const auto check_invalid = [&](decltype(raw.payload.blit) blit) {
    invalid.payload.blit = blit;
    rasterizer.Draw(target, {}, kPixel, invalid, nullptr);
  };
  check_invalid({nullptr, 1, 1, 1, {}});
  check_invalid({&kSource, 0, 1, 1, {}});
  check_invalid({&kSource, 1, 0, 1, {}});
  check_invalid({&kSource, 1, 1, 0, {}});
  CHECK(pixel == 0x7800 && accelerator.finish_calls == finishes && accelerator.blit_calls == 1);

  raw.blend_mode = BlendMode::kSrc;
  for (uint8_t alpha : {0, 128}) {
    raw.color.a = alpha;
    rasterizer.FillRectRaw(target, {}, kPixel, kBlue, nullptr);
    software.FillRectRaw(reference, {}, kPixel, kBlue, nullptr);
    rasterizer.Draw(target, {}, kPixel, raw, nullptr);
    software.Draw(reference, {}, kPixel, raw, nullptr);
    CHECK(accelerator.blit_calls == 1 && accelerator.pending() == 0 && pixel == expected &&
          pixel == kSource);
  }

  constexpr uint16_t kRed565 = kRed.ToRgb565();
  constexpr uint16_t kGreen565 = 0x07e0;
  constexpr uint16_t kBlue565 = kBlue.ToRgb565();
  constexpr Rect kRow{0, 0, 3, 1};
  constexpr Rect kShifted{1, 0, 2, 1};
  std::array<uint16_t, 3> row{kBlue565, kGreen565, kBlue565};
  const Surface row_target{row.data(), 3, 1, 3};
  raw.bounds = kShifted;
  raw.color.a = 255;
  raw.blend_mode = BlendMode::kSrcOver;
  raw.payload.blit = {row.data(), 2, 1, 2, {1, 0}};
  const int before_overlap = accelerator.finish_calls;
  rasterizer.FillRectRaw(row_target, {}, kPixel, kRed, nullptr);
  rasterizer.Draw(row_target, {}, kRow, raw, nullptr);
  CHECK(accelerator.blit_calls == 1 && accelerator.finish_calls == before_overlap + 1 &&
        accelerator.pending() == 0 && row == std::array{kRed565, kRed565, kRed565});

  row = {kRed565, kGreen565, kBlue565};
  surface.bounds = kShifted;
  surface.payload.blit_surface = {SurfaceView::FromRgb565(row.data(), 2, 1, 2),
                                  Matrix2D::Translate(1, 0), SampleMode::kNearest, 255,
                                  EdgeMode::kClamp};
  rasterizer.Draw(row_target, {}, kRow, surface, nullptr);
  CHECK(accelerator.blit_calls == 2 && accelerator.finish_calls == before_overlap + 2 &&
        accelerator.pending() == 0 && row == std::array{kRed565, kRed565, kGreen565});
  return true;
}

bool AcceleratorBlitRequestsMatchSoftware() {
  constexpr Rect kArea{0, 0, 16, 14};
  constexpr uint16_t kTexture[]{0xf800, 0x07e0, 0x001f, kSentinel,
                                 0xffff, 0x0000, 0xf81f, kSentinel,
                                 0x07ff, 0x8410, 0xffe0, kSentinel};
  constexpr uint8_t kAlpha[]{0, 64, 128, 255};
  const auto sprite = SurfaceView::FromRgb565(kTexture, 3, 3, 4);
  DrawCmd commands[16]{};
  DisplayList list(commands, std::size(commands));
  Canvas canvas(list, kArea);
  const Matrix2D affine{.a = 1.5f, .b = 0.25f, .c = -0.25f, .d = 1.25f,
                        .tx = 8.25f, .ty = 1.5f};
  const Color tint = Color::FromHex(0x7f21e0, 142);
  CHECK(canvas.Blit(1, {1, 1}, kTexture, 3, 3, 4) &&
        canvas.BlitSurface(2, sprite, {4, 2}) &&
        canvas.BlitSubSurface(3, sprite, {1, 1, 2, 2}, {6, 2}) &&
        canvas.BlitTransform(4, sprite, affine, SampleMode::kBilinear, 0, BlendMode::kSrcOver,
                             173) &&
        canvas.BlitNineSlice(10, sprite, {0, 0, 3, 3}, {1, 1, 1, 1}, {1, 5, 7, 8}) &&
        canvas.AlphaMaskTransform(30, SurfaceView::FromAlpha8(kAlpha, 2, 2, 2),
                                  Matrix2D::Translate(10, 6), tint, SampleMode::kNearest));
  CHECK(list.Count() == 14);
  commands[0].color.a = 128;
  commands[13].payload.blit_surface.opacity = 197;

  std::array<uint32_t, kArea.Area()> pixels{}, expected{};
  const auto target = Surface::FromArgb8888(pixels.data(), kArea.width, kArea.height, kArea.width);
  const auto reference =
      Surface::FromArgb8888(expected.data(), kArea.width, kArea.height, kArea.width);
  DeferredBlitFillAccelerator accelerator;
  SoftwareRasterizer software, rasterizer;
  rasterizer.SetAccelerator(&accelerator);
  rasterizer.Draw(target, {}, kArea, commands[0], nullptr);
  software.Draw(reference, {}, kArea, commands[0], nullptr);
  const auto& raw = accelerator.last_blit;
  CHECK(accelerator.pending() == 1 && raw.src.data == kTexture && raw.src.width == 3 &&
        raw.src.height == 3 && raw.src.stride_bytes == 8 && raw.src.format == PixelFormat::kRgb565);
  CHECK(raw.transform.tx == 1 && raw.transform.ty == 1 && raw.opacity == 128 &&
        raw.blend_mode == BlendMode::kSrcOver && raw.sample_mode == SampleMode::kNearest &&
        raw.edge_mode == EdgeMode::kClamp);
  for (std::size_t i = 1; i < list.Count(); ++i) {
    const DrawCmd& cmd = commands[i];
    rasterizer.Draw(target, {}, kArea, cmd, nullptr);
    software.Draw(reference, {}, kArea, cmd, nullptr);
    const auto& actual = accelerator.last_blit;
    const auto& blit = cmd.payload.blit_surface;
    CHECK(accelerator.pending() == i + 1 && EqualRect(accelerator.last_clip,
                                                      kArea.Intersect(cmd.bounds)));
    CHECK(actual.src.data == blit.src.data && actual.src.width == blit.src.width &&
          actual.src.height == blit.src.height &&
          actual.src.stride_bytes == blit.src.stride_bytes && actual.src.format == blit.src.format);
    CHECK(actual.transform.a == blit.transform.a && actual.transform.b == blit.transform.b &&
          actual.transform.c == blit.transform.c && actual.transform.d == blit.transform.d &&
          actual.transform.tx == blit.transform.tx && actual.transform.ty == blit.transform.ty);
    CHECK(actual.opacity == blit.opacity && actual.blend_mode == cmd.blend_mode &&
          actual.sample_mode == blit.sample_mode && actual.edge_mode == blit.edge_mode &&
          actual.tint_color.ToPremulArgb8888() == cmd.color.ToPremulArgb8888());
  }
  CHECK(accelerator.finish_calls == 0 && pixels != expected);

  accelerator.reject_blits = true;
  rasterizer.Draw(target, {}, kArea, commands[4], nullptr);
  software.Draw(reference, {}, kArea, commands[4], nullptr);
  CHECK(accelerator.finish_calls == 1 && accelerator.pending() == 0 && pixels == expected);
  return true;
}

#if MCUI_RENDER_EFFECTS
bool AcceleratorRoundRectsBlendEachPixelOnce() {
  constexpr Rect kArea{0, 0, 9, 8};
  constexpr Rect kBounds{1, 1, 7, 6};
  constexpr Rect kMiddle{2, 3, 5, 2};
  constexpr int kMiddlePixel = kMiddle.y * kArea.width + kMiddle.x;
  std::array<uint32_t, kArea.Area()> background;
  for (std::size_t i = 0; i < background.size(); ++i) {
    background[i] = Color::FromRgb(24 + i % 31, 31 + i % 17, 17 + i % 13).ToPremulArgb8888();
  }

  SoftwareRasterizer software;
  for (const bool split : {false, true}) {
    const DrawCmd cmd{.type = CmdType::kRoundRect,
                      .bounds = kBounds,
                      .color = Color::FromHex(0x142e3f),
                      .payload = {.round_rect = {static_cast<int16_t>(split ? 2 : 0),
                                                 static_cast<int16_t>(split ? 1 : 0),
                                                 Color::FromHex(0x624b25, 163)}},
                      .blend_mode = BlendMode::kAdd};
    auto expected = background;
    const auto reference =
        Surface::FromArgb8888(expected.data(), kArea.width, kArea.height, kArea.width);
    software.Draw(reference, {}, kArea, cmd, nullptr);
    CHECK(expected[kMiddlePixel] != background[kMiddlePixel]);
    const auto single_blend = expected;
    software.Draw(reference, {}, kArea, cmd, nullptr);
    CHECK(expected[kMiddlePixel] != single_blend[kMiddlePixel]);

    for (const bool reject : {false, true}) {
      auto pixels = background;
      const auto target =
          Surface::FromArgb8888(pixels.data(), kArea.width, kArea.height, kArea.width);
      DeferredBlitFillAccelerator accelerator;
      SoftwareRasterizer rasterizer;
      rasterizer.SetAccelerator(&accelerator);
      accelerator.reject_fills = reject;
      rasterizer.Draw(target, {}, kArea, cmd, nullptr);
      CHECK(accelerator.fill_calls == 1 && accelerator.last_blend == BlendMode::kAdd);
      CHECK(EqualRect(accelerator.last_clip, split ? kMiddle : kBounds));
      CHECK(accelerator.finish_calls == (split || reject ? 1 : 0));
      if (reject) {
        CHECK(accelerator.pending() == 0 && pixels == single_blend);
      } else {
        CHECK(accelerator.pending() == 1);
        for (int16_t y = 0; y < kArea.height; ++y) {
          for (int16_t x = 0; x < kArea.width; ++x) {
            const int offset = y * kArea.width + x;
            const bool cpu_painted = split && !kMiddle.Contains({x, y, 1, 1});
            CHECK(pixels[offset] == (cpu_painted ? single_blend[offset] : background[offset]));
          }
        }
        rasterizer.FinishSurface(target);
        CHECK(accelerator.pending() == 0 && pixels == single_blend);
      }
    }
  }
  return true;
}

bool AcceleratorForwardsExtendedBlends() {
  constexpr Rect kPixel{0, 0, 1, 1};
  constexpr uint16_t kSource = 0xf800;
  uint16_t pixel = 0, expected = 0;
  const Surface target{&pixel, 1, 1, 1}, reference{&expected, 1, 1, 1};
  DrawCmd fill{.bounds = kPixel, .color = Color::FromHex(0xff0000, 127)};
  DrawCmd raw{.type = CmdType::kBlit,
              .bounds = kPixel,
              .color = Color::FromHex(0, 127),
              .payload = {.blit = {&kSource, 1, 1, 1, {}}}};
  DrawCmd surface{.type = CmdType::kBlitSurface,
                  .bounds = kPixel,
                  .payload = {.blit_surface = {SurfaceView::FromRgb565(&kSource, 1, 1, 1),
                                               Matrix2D::Identity(), SampleMode::kNearest, 127,
                                               EdgeMode::kClamp}}};
  DeferredBlitFillAccelerator accelerator;
  SoftwareRasterizer software, rasterizer;
  rasterizer.SetAccelerator(&accelerator);
  for (const BlendMode blend : {BlendMode::kAdd, BlendMode::kMultiply, BlendMode::kScreen,
                                BlendMode::kDstIn, BlendMode::kSrcIn}) {
    fill.blend_mode = raw.blend_mode = surface.blend_mode = blend;
    for (const DrawCmd& cmd : {fill, raw, surface}) {
      const int finishes = accelerator.finish_calls;
      software.FillRectRaw(reference, {}, kPixel, kClear, nullptr);
      rasterizer.FillRectRaw(target, {}, kPixel, kClear, nullptr);
      accelerator.reject_fills = accelerator.reject_blits = true;
      const int attempts = accelerator.fill_calls + accelerator.blit_calls;
      rasterizer.Draw(target, {}, kPixel, cmd, nullptr);
      software.Draw(reference, {}, kPixel, cmd, nullptr);
      CHECK(accelerator.fill_calls + accelerator.blit_calls == attempts + 1);
      CHECK((cmd.type == CmdType::kFillRect ? accelerator.last_blend
                                           : accelerator.last_blit.blend_mode) == blend);
      CHECK(accelerator.finish_calls == finishes + 1 && accelerator.pending() == 0 &&
            pixel == expected);
      accelerator.reject_fills = accelerator.reject_blits = false;
    }
  }
  return true;
}
#endif

constexpr Rect kDeferredScreen{0, 0, 7, 5};
constexpr Rect kDeferredUpdate{3, 1, 2, 2};

bool RenderFrameSwapAlternatesIndexedBuffers() {
  constexpr Rect kArea{0, 0, 8, 8};
  uint16_t pixels[kArea.Area()]{};
  DrawCmd first[4]{}, second[4]{};
  int32_t first_slots[8]{}, second_slots[16]{};
  HeadlessBackend backend({.width = 8, .height = 8});
  SoftwareRasterizer rasterizer;
  Compositor compositor(backend, rasterizer,
                        {.primary_surface = {pixels, 8, 8, 8},
                         .prev_cmd_storage = second,
                         .prev_cmd_capacity = 4,
                         .prev_cmd_index_slots = second_slots,
                         .prev_cmd_index_capacity = std::size(second_slots)});
  DisplayList curr(first, 4, first_slots, std::size(first_slots));
  Canvas canvas(curr, kArea);
  for (int16_t x = 1; x <= 4; ++x) {
    DrawCmd* draw_buffer = x % 2 == 1 ? first : second;
    CHECK(curr.Data() == draw_buffer && curr.HasIndex() && curr.Count() == 0);
    CHECK(canvas.FillRect(1, {x, 1, 2, 2}, kRed));
    const FrameStats stats = compositor.RenderFrameSwap(curr);
    CHECK(stats.status == RenderStatus::kOk && stats.dirty_rect_count == 1 &&
          stats.full_frame == (x == 1));
    CHECK(stats.dirty_pixels == (x == 1 ? 64u : 6u));
    CHECK(curr.Data() != draw_buffer && curr.Capacity() == 4 && curr.HasIndex() &&
          curr.Count() == 0 && curr.FindIndexById(1) == -1);
    CHECK(Pixel(backend, x, 1) == kRed.ToRgb565() && Pixel(backend, x - 1, 1) == 0);
  }
  CHECK(canvas.FillRect(1, {4, 1, 2, 2}, kRed));
  CHECK(compositor.RenderFrameSwap(curr).status == RenderStatus::kIdle);
  CHECK(curr.Data() == first && curr.HasIndex() && curr.Count() == 0 &&
        curr.FindIndexById(1) == -1 && backend.BeginFrameCount() == 4);

  CHECK(canvas.FillRect(1, {15, 15, 2, 2}, kRed));
  CHECK(compositor.RenderFrameSwap(curr).status == RenderStatus::kOk);
  CHECK(curr.Data() == second && curr.Count() == 0 && Pixel(backend, 4, 1) == 0);
  CHECK(canvas.FillRect(2, {15, 15, 2, 2}, kRed));
  CHECK(compositor.RenderFrameSwap(curr).status == RenderStatus::kIdle);
  CHECK(curr.Data() == first && curr.Count() == 0 && backend.BeginFrameCount() == 5);
  return true;
}

bool RenderFrameSwapFailuresPreserveInput() {
  constexpr Rect kArea{0, 0, 8, 8};
  uint16_t pixels[kArea.Area()]{};
  DrawCmd history[2]{};
  int32_t history_slots[4]{};
  StaticDisplayList<2> recording;
  DisplayList& curr = recording.List();
  const DrawCmd* initial = curr.Data();
  Canvas canvas(curr, kArea);
  CHECK(canvas.FillRect(1, {2, 2, 2, 2}, kRed));
  HeadlessBackend backend({.width = 8, .height = 8});
  SoftwareRasterizer software;
  DeferredRasterizer rasterizer(software);
  const CompositorConfig config{.primary_surface = {pixels, 8, 8, 8},
                                .prev_cmd_storage = history,
                                .prev_cmd_capacity = 2,
                                .prev_cmd_index_slots = history_slots,
                                .prev_cmd_index_capacity = std::size(history_slots)};
  Compositor invalid(backend, rasterizer, {});
  CHECK(invalid.RenderFrameSwap(curr).status == RenderStatus::kInvalidConfig);
  CHECK(curr.Data() == initial && curr.HasIndex() && curr.FindIndexById(1) == 0);

  Compositor compositor(backend, rasterizer, config);
  rasterizer.rejection = RenderStatus::kScratchExhausted;
  CHECK(compositor.RenderFrameSwap(curr).status == RenderStatus::kScratchExhausted);
  CHECK(curr.Data() == initial && curr.HasIndex() && curr.FindIndexById(1) == 0 &&
        backend.BeginFrameCount() == 0);
  rasterizer.rejection = RenderStatus::kIdle;
  CHECK(compositor.RenderFrame(curr).status == RenderStatus::kIdle);
  CHECK(compositor.RenderFrameSwap(curr).status == RenderStatus::kInvalidConfig);
  CHECK(curr.Data() == initial && curr.HasIndex() && curr.Count() == 1 &&
        curr.FindIndexById(1) == 0 && backend.BeginFrameCount() == 0);
  rasterizer.rejection = RenderStatus::kOk;
  CHECK(compositor.RenderFrameSwap(curr).full_frame && curr.Data() == history &&
        curr.Count() == 0 && Pixel(backend, 2, 2) == kRed.ToRgb565());
  return true;
}

bool RenderFrameSwapInvalidatesAliasedHistoryAfterPreflightFailure() {
  constexpr Rect kArea{0, 0, 8, 8};
  constexpr Rect kBlock{2, 2, 2, 2};
  uint16_t pixels[kArea.Area()]{};
  DrawCmd first[2]{}, second[2]{};
  DisplayList curr(first, std::size(first));
  Canvas canvas(curr, kArea);
  HeadlessBackend backend({.width = kArea.width, .height = kArea.height});
  SoftwareRasterizer software;
  DeferredRasterizer rasterizer(software);
  Compositor compositor(backend, rasterizer,
                        {.primary_surface = {pixels, kArea.width, kArea.height, kArea.width},
                         .prev_cmd_storage = second,
                         .prev_cmd_capacity = std::size(second)});
  CHECK(canvas.FillRect(1, kBlock, kRed));
  CHECK(compositor.RenderFrameSwap(curr).status == RenderStatus::kOk && curr.Data() == second);
  CHECK(Pixel(backend, kBlock.x, kBlock.y) == kRed.ToRgb565());

  DisplayList alias(first, std::size(first));
  Canvas alias_canvas(alias, kArea);
  CHECK(alias_canvas.FillRect(1, kBlock, kBlue));
  rasterizer.rejection = RenderStatus::kScratchExhausted;
  CHECK(compositor.RenderFrameSwap(alias).status == RenderStatus::kScratchExhausted);
  CHECK(alias.Data() == first && !alias.HasIndex() && alias.Count() == 1 &&
        alias.FindIndexById(1) == 0 && alias.Data()[0].color.ToRgb565() == kBlue.ToRgb565());
  CHECK(backend.BeginFrameCount() == 1 && Pixel(backend, kBlock.x, kBlock.y) == kRed.ToRgb565());

  rasterizer.rejection = RenderStatus::kOk;
  CHECK(canvas.FillRect(1, kBlock, kBlue));
  const FrameStats recovered = compositor.RenderFrameSwap(curr);
  CHECK(recovered.status == RenderStatus::kOk && recovered.full_frame && curr.Count() == 0);
  CHECK(backend.BeginFrameCount() == 2 && Pixel(backend, kBlock.x, kBlock.y) == kBlue.ToRgb565());
  return true;
}

bool RenderFrameInvalidatesPartiallyOverlappingHistory() {
  constexpr Rect kArea{0, 0, 8, 8};
  constexpr Rect kOldBlock{1, 1, 2, 2};
  constexpr Rect kNewBlock{5, 5, 2, 2};
  for (const bool index_overlap : {false, true}) {
    for (const bool swap : {false, true}) {
      uint16_t pixels[kArea.Area()]{};
      DrawCmd history[3]{}, separate[2]{}, recording[2]{};
      int32_t slots[6]{};
      HeadlessBackend backend({.width = kArea.width, .height = kArea.height});
      SoftwareRasterizer rasterizer;
      Compositor compositor(backend, rasterizer,
                            {.primary_surface = {pixels, kArea.width, kArea.height, kArea.width},
                             .prev_cmd_storage = history,
                             .prev_cmd_capacity = 2,
                             .prev_cmd_index_slots = index_overlap ? slots : nullptr,
                             .prev_cmd_index_capacity = 4});
      DisplayList safe(recording, std::size(recording));
      Canvas safe_canvas(safe, kArea);
      CHECK(safe_canvas.FillRect(1, kOldBlock, kRed));
      CHECK(compositor.RenderFrame(safe).full_frame);
      CHECK(Pixel(backend, kOldBlock.x, kOldBlock.y) == kRed.ToRgb565());
      DrawCmd* const storage = index_overlap ? separate : history + 1;
      DisplayList aliased(storage, 2, index_overlap ? slots + 2 : nullptr, 4);
      Canvas alias_canvas(aliased, kArea);
      CHECK(alias_canvas.FillRect(2, kNewBlock, kBlue));
      const FrameStats stats = swap ? compositor.RenderFrameSwap(aliased)
                                    : compositor.RenderFrame(aliased);
      CHECK(stats.status == RenderStatus::kOk && stats.full_frame);
      CHECK(stats.dirty_pixels == kArea.Area() && aliased.Data() == storage);
      CHECK(aliased.Count() == (swap ? 0u : 1u));
      CHECK(aliased.FindIndexById(2) == (swap ? -1 : 0) && history[0].id == 1);
      CHECK(Pixel(backend, kOldBlock.x, kOldBlock.y) == kBlack.ToRgb565());
      CHECK(Pixel(backend, kNewBlock.x, kNewBlock.y) == kBlue.ToRgb565());
      safe.Clear();
      CHECK(safe_canvas.FillRect(2, kNewBlock, kBlue));
      CHECK(compositor.RenderFrame(safe).full_frame);
      CHECK(compositor.RenderFrame(safe).status == RenderStatus::kIdle);
    }
  }
  return true;
}

bool RenderFrameSwapFallbacksRefreshHistory() {
  constexpr Rect kArea{0, 0, 8, 8};
  uint16_t pixels[kArea.Area()]{};
  DrawCmd history[2]{};
  int32_t history_slots[4]{};
  StaticDisplayList<4> recording;
  DisplayList& curr = recording.List();
  const DrawCmd* initial = curr.Data();
  Canvas canvas(curr, kArea);
  HeadlessBackend backend({.width = 8, .height = 8});
  SoftwareRasterizer rasterizer;
  const Surface target{pixels, 8, 8, 8};
  Compositor compositor(backend, rasterizer,
                        {.primary_surface = target,
                         .prev_cmd_storage = history,
                         .prev_cmd_capacity = 2,
                         .prev_cmd_index_slots = history_slots,
                         .prev_cmd_index_capacity = std::size(history_slots)});
  CHECK(canvas.FillRect(0, {1, 1, 2, 2}, kWhite) &&
        canvas.FillRect(1, {5, 5, 2, 2}, kRed) &&
        canvas.FillRect(3, {0, 0, 1, 1}, kBlue));
  CHECK(compositor.RenderFrameSwap(curr).status == RenderStatus::kScratchExhausted);
  CHECK(curr.Data() == initial && curr.Count() == 3 && curr.FindIndexById(3) == 2);
  curr.Clear();
  const auto record = [&] {
    return canvas.FillRect(0, {1, 1, 2, 2}, kWhite) &&
           canvas.FillRect(1, {5, 5, 2, 2}, kRed);
  };
  CHECK(record() && compositor.RenderFrameSwap(curr).full_frame);
  CHECK(curr.Data() == initial && curr.HasIndex() && curr.Capacity() == 4 && curr.Count() == 0);
  CHECK(history[0].id == 0 && history[1].id == 1 && history_slots[0] == 0 && history_slots[1] == 1);
  CHECK(record() && compositor.RenderFrame(curr).status == RenderStatus::kIdle);
  CHECK(curr.Count() == 2 && curr.FindIndexById(0) == 0 && curr.FindIndexById(1) == 1);
  curr.Clear();
  CHECK(canvas.FillRect(1, {5, 5, 2, 2}, kRed));
  CHECK(compositor.RenderFrameSwap(curr).dirty_pixels == 4 && history_slots[0] == 0 &&
        history_slots[1] == -1 && history[0].id == 1 && curr.Count() == 0);

  DrawCmd alias_storage[2]{};
  Compositor aliased_history(backend, rasterizer,
                             {.primary_surface = target,
                              .prev_cmd_storage = alias_storage,
                              .prev_cmd_capacity = 2});
  CHECK(record() && aliased_history.RenderFrame(curr).full_frame);
  curr.Clear();
  DisplayList alias(alias_storage, 2);
  Canvas alias_canvas(alias, kArea);
  CHECK(alias_canvas.FillRect(1, {5, 5, 2, 2}, kBlue));
  CHECK(aliased_history.RenderFrameSwap(alias).full_frame && alias.Data() == alias_storage &&
        alias.Count() == 0 && Pixel(backend, 5, 5) == kBlue.ToRgb565());
  CHECK(record() && aliased_history.RenderFrameSwap(curr).full_frame && curr.Count() == 0);

  Compositor no_history(backend, rasterizer, {.primary_surface = target});
  for (int frame = 0; frame < 2; ++frame) {
    CHECK(record() && no_history.RenderFrameSwap(curr).full_frame);
    CHECK(curr.Data() == initial && curr.HasIndex() && curr.Count() == 0);
  }
  return true;
}

#if MCUI_RENDER_EFFECTS
bool RenderFrameSwapPreservesInputAfterCallbackError(RenderStatus rejection, bool validate_only,
                                                     bool swap) {
  constexpr Rect kArea{0, 0, 8, 8};
  constexpr Rect kBlock{2, 2, 2, 2};
  uint16_t pixels[kArea.Area()]{};
  uint16_t scratch[2 * kArea.Area()]{};
  DrawCmd history[2]{};
  int32_t history_slots[DisplayList::RecommendedIndexCapacity(std::size(history))]{};
  StaticDisplayList<2> recording;
  DisplayList& curr = recording.List();
  Canvas canvas(curr, kArea);
  HeadlessBackend backend({.width = 8, .height = 8});
  SoftwareRasterizer rasterizer;
  Compositor compositor(backend, rasterizer,
                        {.primary_surface = {pixels, 8, 8, 8},
                         .prev_cmd_storage = history,
                         .prev_cmd_capacity = std::size(history),
                         .effects_scratch = {scratch, sizeof(scratch)},
                         .prev_cmd_index_slots = history_slots,
                         .prev_cmd_index_capacity = std::size(history_slots)});
  const DrawCmd* first = curr.Data();
  CHECK(canvas.FillRect(1, kBlock, kRed));
  CHECK(compositor.RenderFrameSwap(curr).status == RenderStatus::kOk && curr.Data() == history);
  CHECK(Pixel(backend, kBlock.x, kBlock.y) == kRed.ToRgb565());

  struct PassState {
    RenderStatus rejection;
    bool validate_only;
  } state{rejection, validate_only};
  const auto callback = [](const PixelPassContext& ctx) {
    const auto& pass = *static_cast<const PassState*>(ctx.user_data);
    return ctx.validate_only == pass.validate_only ? pass.rejection : RenderStatus::kOk;
  };
  CHECK(canvas.FillRect(1, kBlock, kBlue) && canvas.CustomPixelPass(2, kBlock, callback, &state));
  const FrameStats failed =
      swap ? compositor.RenderFrameSwap(curr) : compositor.RenderFrame(curr);
  CHECK(failed.status == (swap ? RenderStatus::kInvalidConfig : rejection));
  CHECK(curr.Data() == history && curr.HasIndex() && curr.Count() == 2 &&
        curr.FindIndexById(1) == 0 && curr.FindIndexById(2) == 1);
  const uint32_t frame_calls = validate_only ? 1 : 2;
  CHECK(backend.BeginFrameCount() == frame_calls && backend.EndFrameCount() == frame_calls &&
        backend.PresentCallCount() == 1 && Pixel(backend, kBlock.x, kBlock.y) == kRed.ToRgb565());

  state.rejection = RenderStatus::kOk;
  const FrameStats recovered = compositor.RenderFrameSwap(curr);
  CHECK(recovered.status == RenderStatus::kOk && recovered.full_frame == !validate_only);
  CHECK(curr.Data() == first && curr.HasIndex() && curr.Count() == 0 &&
        backend.PresentCallCount() == 2 && Pixel(backend, kBlock.x, kBlock.y) == kBlue.ToRgb565());
  return true;
}
#endif

class SamplingDmaBackend : public IDisplayBackend {
 public:
  explicit SamplingDmaBackend(const DeferredRasterizer& rasterizer) : rasterizer_(rasterizer) {}

  DisplayCaps Caps() const override {
    return {.width = kDeferredScreen.width, .height = kDeferredScreen.height};
  }

  void WaitSurfaceReady(const Surface& src) override {
    if (waiting_ != nullptr || rasterizer_.pending() != 0) {
      std::abort();
    }
    waiting_ = src.BytesData();
  }

  void Present(const Rect& area, const Surface& src) override {
    if (!Sample(area, src)) {
      std::abort();
    }
  }

  struct SampledTile {
    Rect area;
    Surface src;
  };

  std::array<SampledTile, 9> samples{};
  int presents = 0;
  std::array<uint16_t, kDeferredScreen.Area()> device_pixels{};
  bool draw_update = false;
  bool strip = false;

 private:
  bool Sample(const Rect& area, const Surface& src) {
    CHECK(src.Valid() && src.width == area.width && src.height == area.height);
    CHECK(!strip || waiting_ == src.BytesData());
    for (int y = 0; y < area.height; ++y) {
      auto* device_row = device_pixels.data() + (area.y + y) * kDeferredScreen.width + area.x;
      std::copy_n(src.RowPtr(y), area.width, device_row);
      for (int x = 0; x < area.width; ++x) {
        const Rect pixel{static_cast<int16_t>(area.x + x), static_cast<int16_t>(area.y + y), 1, 1};
        const bool changed = draw_update && kDeferredUpdate.Contains(pixel);
        CHECK(device_row[x] == (changed ? kRed.ToRgb565() : kClear.ToRgb565()));
      }
    }
    CHECK(rasterizer_.pending() == 0);
    CHECK(presents < static_cast<int>(samples.size()));
    samples[presents++] = {area, src};
    waiting_ = nullptr;
    return true;
  }

  const DeferredRasterizer& rasterizer_;
  const uint8_t* waiting_ = nullptr;
};

bool DeferredDirectPresentAndSilentFrames() {
  constexpr int16_t kStride = 9;
  std::array<uint16_t, kStride * kDeferredScreen.height> pixels;
  pixels.fill(kSentinel);
  DrawCmd history{}, command{};
  DisplayList list(&command, 1);
  Canvas canvas(list, kDeferredScreen);
  SoftwareRasterizer software;
  DeferredRasterizer rasterizer(software);
  SamplingDmaBackend backend(rasterizer);
  const Surface target{pixels.data(), kDeferredScreen.width, kDeferredScreen.height, kStride};
  Compositor compositor(backend, rasterizer,
                        {.primary_surface = target,
                         .prev_cmd_storage = &history,
                         .prev_cmd_capacity = 1,
                         .clear_color = kClear});

  rasterizer.rejection = RenderStatus::kScratchExhausted;
  CHECK(compositor.RenderFrame(list).status == RenderStatus::kScratchExhausted);
  CHECK(rasterizer.prepare_calls == 1 && rasterizer.finish_calls == 0);
  CHECK(rasterizer.pending() == 0 && backend.presents == 0 && pixels.front() == kSentinel);

  rasterizer.rejection = RenderStatus::kOk;
  CHECK(compositor.RenderFrame(list).full_frame);
  CHECK(canvas.FillRect(1, kDeferredUpdate, kRed));
  backend.draw_update = true;
  CHECK(compositor.RenderFrame(list).status == RenderStatus::kOk);
  CHECK(backend.presents == 2 && rasterizer.finish_calls == 2);
  const auto& dirty = backend.samples[1];
  CHECK(kDeferredUpdate.Contains(dirty.area) && dirty.area.Contains(kDeferredUpdate));
  CHECK(dirty.src.pixels == target.RowPtr(kDeferredUpdate.y) + kDeferredUpdate.x);
  CHECK(dirty.src.EffectiveStrideBytes() == target.EffectiveStrideBytes());
  CHECK(pixels[kDeferredScreen.width] == kSentinel);
  CHECK(compositor.RenderFrame(list).status == RenderStatus::kIdle);
  CHECK(rasterizer.prepare_calls == 3 && rasterizer.finish_calls == 2);
  CHECK(rasterizer.pending() == 0 && backend.presents == 2);
  return true;
}

bool DeferredStripsPresentAndReuse() {
  constexpr int16_t kWidth = 3;
  constexpr int16_t kHeight = 2;
  DrawCmd command{};
  DisplayList list(&command, 1);
  Canvas canvas(list, kDeferredScreen);
  CHECK(canvas.FillRect(1, kDeferredUpdate, kRed));
  for (int16_t stride : {3, 5}) {
    uint16_t pixels[2][10];
    std::fill_n(pixels[0], std::size(pixels[0]), kSentinel);
    std::fill_n(pixels[1], std::size(pixels[1]), kSentinel);
    SoftwareRasterizer software;
    DeferredRasterizer rasterizer(software);
    SamplingDmaBackend backend(rasterizer);
    backend.draw_update = true;
    backend.strip = true;
    Compositor compositor(backend, rasterizer,
                          {.mode = RenderMode::kPartialStrip,
                           .primary_surface = {pixels[0], kWidth, kHeight, stride},
                           .secondary_surface = {pixels[1], kWidth, kHeight, stride},
                           .clear_color = kClear});
    CHECK(compositor.RenderFrame(list).full_frame);
    CHECK(backend.presents == 9 && rasterizer.finish_calls == 9 && rasterizer.pending() == 0);
    for (int i = 0; i < backend.presents; ++i) {
      const auto& sample = backend.samples[i];
      CHECK(sample.src.pixels == pixels[i % 2]);
      CHECK(sample.area.x == (i % 3) * kWidth && sample.area.y == (i / 3) * kHeight);
      CHECK(sample.area.width == (i % 3 == 2 ? 1 : kWidth));
      CHECK(sample.area.height == (i / 3 == 2 ? 1 : kHeight));
      const int stride_px = stride == kWidth ? sample.area.width : stride;
      CHECK(sample.src.EffectiveStrideBytes() == stride_px * 2);
    }
    if (stride > kWidth) {
      for (const auto& buffer : pixels) {
        CHECK(buffer[3] == kSentinel && buffer[4] == kSentinel &&
              buffer[8] == kSentinel && buffer[9] == kSentinel);
      }
    }
  }
  return true;
}

bool AcceleratorReplaysNonzeroStripOrigins() {
  constexpr DisplayCaps kCaps{.width = kDeferredScreen.width,
                              .height = kDeferredScreen.height,
                              .format = PixelFormat::kRgb565Swapped};
  constexpr int16_t kHeight = 2;
  constexpr int16_t kStride = 9;
  uint16_t pixels[2][kHeight * kStride]{}, expected[2][kHeight * kStride]{};
  constexpr uint16_t kSprite[]{0xf800, 0x07e0, kSentinel, 0x001f, 0x8410, kSentinel};
  DrawCmd commands[3]{};
  DisplayList list(commands, std::size(commands));
  Canvas canvas(list, kDeferredScreen);
  CHECK(canvas.FillRect(1, {1, 0, 6, 4}, Color::FromHex(0xffffff, 92)) &&
        canvas.RoundRect(2, {1, 1, 5, 4}, 1, kBlue, 1, kWhite) &&
        canvas.Blit(3, {2, 3}, kSprite, 2, 2, 3));
  HeadlessBackend backend(kCaps), reference(kCaps);
  DeferredBlitFillAccelerator accelerator;
  SoftwareRasterizer rasterizer, software;
  rasterizer.SetAccelerator(&accelerator);
  const auto config = [caps = kCaps](uint16_t (&buffer)[2][kHeight * kStride]) {
    return CompositorConfig{
        .mode = RenderMode::kPartialStrip,
        .primary_surface = {buffer[0], caps.width, kHeight, kStride, caps.format},
        .secondary_surface = {buffer[1], caps.width, kHeight, kStride, caps.format},
        .clear_color = kClear,
    };
  };
  Compositor actual(backend, rasterizer, config(pixels));
  Compositor baseline(reference, software, config(expected));
  CHECK(actual.RenderFrame(list).full_frame && baseline.RenderFrame(list).full_frame);
  CHECK(backend.PresentCallCount() == 3 && accelerator.saw_blit_row_offset &&
        accelerator.blit_calls == 2 && accelerator.fill_calls >= 3 && accelerator.pending() == 0);
  CHECK(SamePixels(backend, reference));
  CHECK(Pixel(backend, 2, 3) == kRed.ToRgb565Swapped());
  return true;
}

bool DeferredOffscreenOutputFeedsNextRender() {
  constexpr Rect kBounds{0, 0, 4, 3};
  constexpr int16_t kStride = 6;
  constexpr Rect kDraw{1, 1, 2, 1};
  std::array<uint32_t, kStride * kBounds.height> first, second;
  first.fill(0x11223344);
  second.fill(0x11223344);
  const Surface source =
      Surface::FromArgb8888(first.data(), kBounds.width, kBounds.height, kStride);
  const Surface output =
      Surface::FromArgb8888(second.data(), kBounds.width, kBounds.height, kStride);
  DrawCmd command{};
  DisplayList list(&command, 1);
  Canvas canvas(list, kBounds);
  SoftwareRasterizer software;
  DeferredRasterizer rasterizer(software);
  CHECK(canvas.FillRect(1, kDraw, kRed));
  CHECK(RenderToSurface(rasterizer, source, list, kBlue) == RenderStatus::kOk);
  list.Clear();
  CHECK(canvas.BlitSurface(2, SurfaceView::FromSurface(source), {}));
  CHECK(RenderToSurface(rasterizer, output, list, kBlack, false) == RenderStatus::kOk);
  for (int y = 0; y < kBounds.height; ++y) {
    for (int x = 0; x < kStride; ++x) {
      const Rect pixel{static_cast<int16_t>(x), static_cast<int16_t>(y), 1, 1};
      const Color color = kDraw.Contains(pixel) ? kRed : kBlue;
      const uint32_t expected = x < kBounds.width ? color.ToPremulArgb8888() : 0x11223344;
      CHECK(second[y * kStride + x] == expected);
    }
  }
  CHECK(rasterizer.finish_calls == 2 && rasterizer.pending() == 0 && first == second);
  return true;
}

class MixedRasterizer : public IRasterizer {
 public:
  MixedRasterizer(DeferredRasterizer& deferred, SoftwareRasterizer& software)
      : deferred_(deferred), software_(software) {}

  RenderStatus PrepareFrame(const DisplayList& list, const Rect& bounds) override {
    return deferred_.PrepareFrame(list, bounds);
  }

  void FillRectRaw(const Surface& target, const Point& origin, const Rect& clip, Color color,
                   const IMaskSpanProvider* mask) override {
    deferred_.FillRectRaw(target, origin, clip, color, mask);
  }

  void Draw(const Surface& target, const Point& origin, const Rect& clip, const DrawCmd& cmd,
            const IMaskSpanProvider* mask) override {
    if (cmd.id == 2) {
      FinishSurface(target);
      if (!DrawInSoftware(target, origin, clip, cmd, mask)) {
        std::abort();
      }
    } else {
      deferred_.Draw(target, origin, clip, cmd, mask);
    }
  }

  void FinishSurface(const Surface& target) override { deferred_.FinishSurface(target); }

  int software_draws = 0;

 private:
  bool DrawInSoftware(const Surface& target, const Point& origin, const Rect& clip,
                      const DrawCmd& cmd, const IMaskSpanProvider* mask) {
    CHECK(deferred_.pending() == 0);
    CHECK(target.RowArgb8888(clip.y - origin.y)[clip.x - origin.x] == kRed.ToPremulArgb8888());
    ++software_draws;
    software_.Draw(target, origin, clip, cmd, mask);
    return true;
  }

  DeferredRasterizer& deferred_;
  SoftwareRasterizer& software_;
};

bool DeferredWorkFinishesBeforeSoftwareFallback() {
  constexpr Rect kBounds{0, 0, 4, 2};
  constexpr Rect kDraw{1, 0, 2, 2};
  uint32_t pixels[kBounds.Area()]{}, expected[kBounds.Area()]{};
  const Surface target =
      Surface::FromArgb8888(pixels, kBounds.width, kBounds.height, kBounds.width);
  const Surface reference =
      Surface::FromArgb8888(expected, kBounds.width, kBounds.height, kBounds.width);
  DrawCmd commands[3]{};
  DisplayList list(commands, std::size(commands));
  Canvas canvas(list, kBounds);
  CHECK(canvas.FillRect(1, kDraw, kRed));
  CHECK(canvas.FillRect(2, kDraw, Color::FromHex(0x0000ff, 128)));
  CHECK(canvas.FillRect(3, kDraw, Color::FromHex(0xffffff, 64)));
  SoftwareRasterizer software;
  DeferredRasterizer deferred(software);
  MixedRasterizer mixed(deferred, software);
  CHECK(RenderToSurface(software, reference, list, {}, false) == RenderStatus::kOk);
  CHECK(RenderToSurface(mixed, target, list, {}, false) == RenderStatus::kOk);
  CHECK(mixed.software_draws == 1 && deferred.prepare_calls == 1 && deferred.finish_calls == 2);
  CHECK(deferred.pending() == 0 && std::equal(std::begin(pixels), std::end(pixels), expected));
  return true;
}

bool ByteSpansRespectWideStridesAndFinalRowPadding() {
  alignas(4) uint8_t bytes[48]{};
  constexpr PixelFormat kFormats[] = {PixelFormat::kRgb565, PixelFormat::kRgb565Swapped,
                                      PixelFormat::kArgb8888, PixelFormat::kAlpha8};
  for (PixelFormat format : kFormats) {
    const int bpp = BytesPerPixel(format);
    const auto base = reinterpret_cast<std::uintptr_t>(bytes);
    const Surface surface = Surface::FromBytes(bytes, 3, 3, 16, format);
    const SurfaceView view = SurfaceView::FromSurface(surface);
    CHECK(surface.Valid() && view.Valid() && surface.EffectiveStrideBytes() == 16);
    CHECK(surface.ByteSpan().begin == base && surface.ByteSpan().end == base + 32 + 3 * bpp);
    CHECK(view.ByteSpan().begin == base && view.ByteSpan().end == surface.ByteSpan().end);
    CHECK(surface.RowBytes(1) == bytes + 16 && view.RowBytes(2) == bytes + 32);
    CHECK(surface.RowBytes(-1) == nullptr && view.RowBytes(3) == nullptr);
    const Surface sub = surface.SubSurface({1, 1, 2, 2});
    CHECK(sub.Valid() && sub.BytesData() == bytes + 16 + bpp &&
          sub.RowBytes(1) == bytes + 32 + bpp);
    CHECK(sub.ByteSpan().end == surface.ByteSpan().end);
    CHECK(!surface.SubSurface({2, 2, 2, 2}).Valid());
    CHECK(!surface.ByteSpan().Overlaps({surface.ByteSpan().end, base + sizeof(bytes)}));
    if (bpp > 1) {
      CHECK(Surface::FromBytes(bytes + 1, 3, 3, 16, format).ByteSpan().Empty());
      CHECK(Surface::FromBytes(bytes, 3, 3, 15, format).ByteSpan().Empty());
    }
  }
  std::array<uint16_t, 32771> wide{};
  const Surface surface = Surface::FromBytes(wide.data(), 3, 2, 65536, PixelFormat::kRgb565Swapped);
  CHECK(surface.Valid() && surface.stride_px == 0 && surface.RowPtr(1) == wide.data() + 32768);
  const Surface sub = surface.SubSurface({1, 0, 2, 2});
  CHECK(sub.Valid() && sub.stride_px == 0 && sub.EffectiveStrideBytes() == 65536);
  CHECK(sub.pixels == wide.data() + 1 && sub.RowPtr(1) == wide.data() + 32769);
  CHECK(sub.ByteSpan().end == reinterpret_cast<std::uintptr_t>(wide.data() + wide.size()));
  return true;
}

bool DistinguishesFrameStatusAndRefreshesVersionedResources() {
  uint16_t src[4]{kRed.ToRgb565(), kRed.ToRgb565(), kRed.ToRgb565(), kRed.ToRgb565()};
  uint16_t pixels[8 * 8]{};
  DrawCmd history[1]{};
  DrawCmd command{};
  constexpr Rect kScreen{0, 0, 8, 8};
  constexpr Rect kHint{2, 2, 1, 1};
  const auto view = SurfaceView::FromRgb565(src, 2, 2, 2);
  DisplayList list(&command, 1);
  Canvas canvas(list, kScreen);
  CHECK(canvas.BlitSurface(1, view, {2, 2}, 0, BlendMode::kSrcOver, false, kHint));
  SoftwareRasterizer rasterizer;
  HeadlessBackend backend({.width = 8, .height = 8});
  Compositor compositor(
      backend, rasterizer,
      {.primary_surface = {pixels, 8, 8, 8}, .prev_cmd_storage = history, .prev_cmd_capacity = 1});
  CHECK(compositor.RenderFrame(list).status == RenderStatus::kOk);
  src[3] = kBlue.ToRgb565();
  CHECK(compositor.RenderFrame(list).status == RenderStatus::kIdle);
  CHECK(Pixel(backend, 3, 3) == kRed.ToRgb565());
  list.Clear();
  CHECK(canvas.BlitSurface(1, view, {2, 2}, 1, BlendMode::kSrcOver, false, kHint));
  const FrameStats changed = compositor.RenderFrame(list);
  CHECK(changed.status == RenderStatus::kOk && changed.dirty_pixels == 4);
  CHECK(changed.replayed_pixels == 4 && Pixel(backend, 3, 3) == kBlue.ToRgb565());
  CHECK(compositor.RenderFrame(list).status == RenderStatus::kIdle);

  command.payload.blit_surface.sample_mode = SampleMode::kNearest;
  CHECK(compositor.RenderFrame(list).status == RenderStatus::kOk);
  command.blend_mode = BlendMode::kSrc;
  CHECK(compositor.RenderFrame(list).status == RenderStatus::kOk);
  command.dither = true;
  CHECK(compositor.RenderFrame(list).status == RenderStatus::kOk);
  command.payload.blit_surface.transform.tx += 0.25f;
  CHECK(compositor.RenderFrame(list).status == RenderStatus::kOk);

  const CompositorConfig invalid_config{.primary_surface = {pixels, 7, 8, 8}};
  Compositor invalid(backend, rasterizer, invalid_config);
  CHECK(invalid.RenderFrame(list).status == RenderStatus::kInvalidConfig);
  return true;
}

bool RejectsOverlappingBuffersByByteRange() {
  uint32_t pixels[40]{};
  const auto primary = Surface::FromArgb8888(pixels, 4, 4, 5);
  const auto adjacent = Surface::FromArgb8888(pixels + 19, 4, 4, 5);
  const auto overlapping = Surface::FromArgb8888(pixels + 18, 4, 4, 5);
  CHECK(!primary.ByteSpan().Overlaps(adjacent.ByteSpan()));
  CHECK(primary.ByteSpan().Overlaps(overlapping.ByteSpan()));
  class ArgbBackend : public IDisplayBackend {
   public:
    DisplayCaps Caps() const override {
      return {.width = 4, .height = 4, .format = PixelFormat::kArgb8888};
    }
    void Present(const Rect&, const Surface&) override { ++presents; }

    int presents = 0;
  } backend;
  SoftwareRasterizer rasterizer;
  const DisplayList empty;
  Compositor invalid(backend, rasterizer,
                     {.primary_surface = primary, .secondary_surface = overlapping});
  CHECK(invalid.RenderFrame(empty).status == RenderStatus::kInvalidConfig);
  CHECK(backend.presents == 0);
  Compositor valid(backend, rasterizer,
                   {.primary_surface = primary, .secondary_surface = adjacent});
  CHECK(valid.RenderFrame(empty).status == RenderStatus::kOk);
  CHECK(backend.presents == 1);
  return true;
}

bool OffscreenRejectsAliasesBeforeClearing() {
  uint32_t pixels[8]{0xff00ff00, 0xff0000ff, 0, 0, 0xffffffff, 0xffff0000, 0, 0};
  const Surface target = Surface::FromArgb8888(pixels, 2, 2, 4);
  DrawCmd commands[2]{};
  DisplayList list(commands, 2);
  Canvas canvas(list, {0, 0, 2, 2});
  SoftwareRasterizer rasterizer;
  CHECK(canvas.FillRect(1, {0, 0, 2, 2}, kBlack));
  CHECK(canvas.BlitSurface(2, SurfaceView::FromArgb8888(pixels + 5, 1, 1, 1), {0, 0}));
  CHECK(RenderToSurface(rasterizer, target, list) == RenderStatus::kInvalidConfig);
  CHECK(pixels[0] == 0xff00ff00 && pixels[5] == 0xffff0000);
  list.Clear();
  CHECK(canvas.BlitSurface(1, SurfaceView::FromArgb8888(pixels + 6, 1, 1, 1), {0, 0}));
  pixels[6] = 0xff00ffff;
  CHECK(RenderToSurface(rasterizer, target, list, kBlack, false) == RenderStatus::kOk);
  CHECK(pixels[0] == 0xff00ffff && pixels[1] == 0xff0000ff && pixels[6] == 0xff00ffff);

  list.Clear();
  auto* raw = reinterpret_cast<uint8_t*>(pixels);
  CHECK(canvas.AlphaMask(1, {10, 10}, raw, 1, 1, 1, 4, kRed));
  CHECK(RenderToSurface(rasterizer, target, list) == RenderStatus::kInvalidConfig);
  CHECK(pixels[0] == 0xff00ffff);
  CHECK(RenderToSurface(rasterizer, {}, list) == RenderStatus::kInvalidConfig);
  return true;
}

bool RejectsBitmapFontMetadataAliases() {
  constexpr Rect kArea{0, 0, 1, 1};
  Glyph glyphs[] = {{'A', 1, 1, 0, 0, 1, 0}, {'Z', 1, 1, 0, 0, 1, 0}};
  constexpr uint8_t kBitmap[] = {0x80};
  BitmapFont font{1, 0, FontBpp::k1Bit, glyphs, std::size(glyphs), kBitmap, sizeof(kBitmap)};
  DrawCmd commands[2]{};
  DisplayList list(commands, std::size(commands));
  Canvas canvas(list, kArea);
  SoftwareRasterizer rasterizer;
  const auto verify_offscreen = [&](uint8_t* aliased_byte) {
    const uint8_t before = *aliased_byte;
    const auto target = Surface::FromAlpha8(aliased_byte, 1, 1, 1);
    return RenderToSurface(rasterizer, target, list) == RenderStatus::kInvalidConfig &&
           *aliased_byte == before;
  };
  CHECK(canvas.Text(1, {0, 0}, "A", font, kWhite));
  CHECK(verify_offscreen(&font.baseline));
  CHECK(verify_offscreen(reinterpret_cast<uint8_t*>(&glyphs[1].bitmap_offset)));

#if MCUI_RENDER_EFFECTS
  const auto verify_scratch = [&](EffectsScratch scratch) {
    uint16_t pixel = kSentinel;
    const Surface target{&pixel, 1, 1, 1};
    CHECK(RenderToSurface(rasterizer, target, list, kBlack, true, nullptr, scratch) ==
          RenderStatus::kInvalidConfig);
    CHECK(pixel == kSentinel);
    HeadlessBackend backend({.width = 1, .height = 1});
    Compositor compositor(backend, rasterizer,
                          {.primary_surface = target, .effects_scratch = scratch});
    CHECK(compositor.RenderFrame(list).status == RenderStatus::kInvalidConfig);
    CHECK(backend.BeginFrameCount() == 0 && pixel == kSentinel);
    return true;
  };
  const EffectsScratch descriptor_scratch{&font, sizeof(font)};
  const EffectsScratch glyph_scratch{&glyphs[1], sizeof(glyphs[1])};
  CHECK(verify_scratch(descriptor_scratch) && verify_scratch(glyph_scratch));
  const auto pass = [](const PixelPassContext&) { return RenderStatus::kOk; };
  CHECK(canvas.CustomPixelPass(2, kArea, pass));
  CHECK(verify_scratch(descriptor_scratch) && verify_scratch(glyph_scratch));
#endif

  list.Clear();
  CHECK(canvas.Text(1, {0, 0}, "A", font, kWhite));
  font.glyphs = nullptr;
  uint8_t pixel = kSentinel & 0xff;
  CHECK(RenderToSurface(rasterizer, Surface::FromAlpha8(&pixel, 1, 1, 1), list, kBlack, false) ==
        RenderStatus::kOk);
  CHECK(pixel == (kSentinel & 0xff));
  return true;
}

bool OffscreenClearCoversPixelsOutsideTheReplayMask() {
  class FirstColumn : public IMaskSpanProvider {
   public:
    Span RowSpan(int16_t) const override { return {0, 1}; }
  } mask;
  uint32_t pixels[2]{0xffffffff, 0xffffffff};
  DrawCmd command{};
  DisplayList list(&command, 1);
  Canvas canvas(list, {0, 0, 2, 1});
  CHECK(canvas.Clear(1, kRed));
  const Surface target = Surface::FromArgb8888(pixels, 2, 1, 2);
  SoftwareRasterizer rasterizer;
  CHECK(RenderToSurface(rasterizer, target, list, Color::FromHex(0, 0), true, &mask) ==
        RenderStatus::kOk);
  CHECK(pixels[0] == 0xffff0000 && pixels[1] == 0);
  return true;
}

bool RotatedBlitDoesNotCullItsBackground() {
  uint16_t src[16];
  std::fill_n(src, 16, kRed.ToRgb565());
  uint16_t pixels[64]{};
  DrawCmd commands[2]{};
  DrawCmd history[2]{};
  DisplayList list(commands, 2);
  Canvas canvas(list, {0, 0, 8, 8});
  CHECK(canvas.Clear(1, kBlue));
  const auto rotation =
      Matrix2D::Multiply(Matrix2D::Translate(4.0f, 1.0f), Matrix2D::Rotate(0.785398163f));
  CHECK(canvas.BlitTransform(2, SurfaceView::FromRgb565(src, 4, 4, 4), rotation,
                             SampleMode::kNearest));
  commands[1].opaque = true;
  HeadlessBackend backend({.width = 8, .height = 8});
  SoftwareRasterizer rasterizer;
  Compositor compositor(
      backend, rasterizer,
      {.primary_surface = {pixels, 8, 8, 8}, .prev_cmd_storage = history, .prev_cmd_capacity = 2});
  CHECK(compositor.RenderFrame(list).status == RenderStatus::kOk);
  constexpr Rect kCorner{1, 1, 1, 1};
  CHECK(commands[1].bounds.Contains(kCorner));
  pixels[1 + 8] = 0;
  compositor.Invalidate(kCorner);
  const auto stats = compositor.RenderFrame(list);
  CHECK(stats.culled_cmds == 0 && stats.replayed_pixels == 2);
  CHECK(Pixel(backend, 1, 1) == kBlue.ToRgb565());
  CHECK(Pixel(backend, 4, 3) == kRed.ToRgb565());
  return true;
}

bool ClipScopeRestoresTransformAndQuality() {
  DrawCmd commands[2]{};
  DisplayList list(commands, 2);
  Canvas canvas(list, {0, 0, 16, 16});
  CHECK(canvas.Quality() == QualityHint::kSmooth && canvas.Transform().IsIdentity());
  CHECK(canvas.PushTransform(Matrix2D::Translate(5.0f, 2.0f)));
  canvas.SetQuality(QualityHint::kFast);
  canvas.SetLayer(3);
  const ClipGuard guard = canvas.EnterClipScope({1, 1, 8, 8});
  CHECK(guard.active && !canvas.PopTransform());
  CHECK(canvas.PushTransform(Matrix2D::Scale(2.0f, 3.0f)));
  const PointF p = canvas.Transform().TransformPoint({1.0f, 1.0f});
  CHECK(p.x == 7.0f && p.y == 5.0f);
  canvas.SetQuality(QualityHint::kSmooth);
  const ClipGuard inner = canvas.EnterClipScope({2, 2, 2, 2});
  CHECK(inner.active && !canvas.PopTransform());
  CHECK(canvas.PushTransform(Matrix2D::Translate(1.0f, 0.0f)));
  canvas.SetLayer(9);
  CHECK(canvas.Transform().tx == 7.0f);
  canvas.ExitClipScope(inner);
  CHECK(canvas.Transform().tx == 5.0f && canvas.Transform().a == 2.0f);
  CHECK(canvas.Quality() == QualityHint::kSmooth && canvas.Layer() == 3);
  CHECK(canvas.PopTransform() && !canvas.PopTransform());
  canvas.ExitClipScope(guard);
  CHECK(canvas.Transform().tx == 5.0f && canvas.Transform().a == 1.0f);
  CHECK(canvas.Quality() == QualityHint::kFast && canvas.PopTransform());
  CHECK(canvas.Transform().IsIdentity() && !canvas.PopTransform());
  for (std::size_t i = 0; i < Canvas::kMaxTransformStackDepth; ++i) {
    CHECK(canvas.PushTransform(Matrix2D::Translate(1.0f, 0.0f)));
  }
  CHECK(!canvas.PushTransform(Matrix2D::Scale(2.0f, 2.0f)));
  CHECK(canvas.Transform().tx == Canvas::kMaxTransformStackDepth && canvas.Transform().a == 1.0f);
  return true;
}
bool AlphaMaskBlendAndAliases() {
  constexpr Rect view{0, 0, 6, 2};
  constexpr uint8_t coverage[] = {0, 128, 255};
  const AlphaMaskDesc mask{SurfaceView::FromAlpha8(coverage, 3, 1, 3), {1, 0}};
  constexpr uint32_t src[] = {0x80800000, 0x80800000, 0x80800000,
                              0x80800000, 0x80800000, 0x80800000};
  DrawCmd commands[3]{};
  DisplayList list(commands, std::size(commands));
  Canvas canvas(list, view);
  SoftwareRasterizer rasterizer;
  uint32_t pixels[view.Area()]{};
  const auto target = Surface::FromArgb8888(pixels, view.width, view.height, view.width);
  for (const auto blend : {BlendMode::kSrc, BlendMode::kSrcOver}) {
    list.Clear();
    CHECK(canvas.SetAlphaMask(&mask) && canvas.Clear(1, kBlue));
    CHECK(commands[0].alpha_mask == nullptr);
    const auto guard = canvas.EnterClipScope({0, 0, 5, 1});
    CHECK(guard.active && canvas.SetAlphaMask(nullptr));
    canvas.ExitClipScope(guard);
    canvas.SetClip({0, 0, 5, 1});
    CHECK(canvas.BlitSurface(2, SurfaceView::FromArgb8888(src, 6, 1, 6), {}, 0, blend));
    CHECK(commands[1].alpha_mask == &mask);
    CHECK(commands[1].bounds.width == 6);
    CHECK(commands[1].clip.width == (blend == BlendMode::kSrc ? 5 : 3));
    CHECK(RenderToSurface(rasterizer, target, list) == RenderStatus::kOk);
    const std::array<uint32_t, 6> replacement{0, 0, 0x40400000, 0x80800000, 0, 0xff0000ff};
    const std::array<uint32_t, 6> over{0xff0000ff, 0xff0000ff, 0xff4000bf,
                                       0xff80007f, 0xff0000ff, 0xff0000ff};
    const auto& expected = blend == BlendMode::kSrc ? replacement : over;
    CHECK(std::equal(expected.begin(), expected.end(), pixels));
    CHECK(std::all_of(pixels + 6, pixels + 12, [](uint32_t p) { return p == 0xff0000ff; }));
    canvas.ResetClip();
  }

  list.Clear();
  const AlphaMaskDesc pixel_alias{
      SurfaceView::FromAlpha8(reinterpret_cast<uint8_t*>(pixels), 6, 2, 6)};
  CHECK(canvas.SetAlphaMask(&pixel_alias) && canvas.FillRect(1, view, kWhite));
  CHECK(RenderToSurface(rasterizer, target, list) == RenderStatus::kInvalidConfig);
  CHECK(pixels[0] == 0xff0000ff);

  list.Clear();
  AlphaMaskDesc descriptor = mask;
  const auto desc_as_target =
      Surface::FromAlpha8(reinterpret_cast<uint8_t*>(&descriptor), 6, 2, 6);
  CHECK(canvas.SetAlphaMask(&descriptor) && canvas.FillRect(1, view, kWhite));
  CHECK(RenderToSurface(rasterizer, desc_as_target, list) == RenderStatus::kInvalidConfig);
  CHECK(descriptor.mask.data == coverage);
  return true;
}

bool MaskedRoundRectMatchesIndependentlyMaskedPixels() {
  constexpr Rect view{0, 0, 20, 20};
  constexpr Rect mask_rect{6, 6, 8, 8};
  constexpr Color transparent = Color::FromHex(0, 0);
  std::array<uint8_t, mask_rect.Area()> coverage;
  coverage.fill(255);
  const AlphaMaskDesc mask{
      SurfaceView::FromAlpha8(coverage.data(), mask_rect.width, mask_rect.height, mask_rect.width),
      {mask_rect.x, mask_rect.y}};
  uint32_t reference[view.Area()]{}, masked[view.Area()]{};
  DrawCmd reference_cmd{}, masked_cmd{};
  DisplayList reference_list(&reference_cmd, 1), masked_list(&masked_cmd, 1);
  Canvas reference_canvas(reference_list, view), masked_canvas(masked_list, view);
  SoftwareRasterizer rasterizer;
  CHECK(reference_canvas.RoundRect(1, view, 4, kWhite));
  CHECK(RenderToSurface(
            rasterizer, Surface::FromArgb8888(reference, view.width, view.height, view.width),
            reference_list, transparent) == RenderStatus::kOk);
  for (int y = 0; y < view.height; ++y) {
    for (int x = 0; x < view.width; ++x) {
      const uint8_t alpha = x >= mask_rect.x && x < mask_rect.Right() && y >= mask_rect.y &&
                                    y < mask_rect.Bottom()
                                ? coverage[(y - mask_rect.y) * mask_rect.width + x - mask_rect.x]
                                : 0;
      uint32_t& pixel = reference[y * view.width + x];
      uint32_t scaled = 0;
      for (int shift = 0; shift < 32; shift += 8) {
        const uint32_t channel = (pixel >> shift) & 0xffu;
        scaled |= ((channel * alpha + 127) / 255) << shift;
      }
      pixel = scaled;
    }
  }
  const auto visible = [](uint32_t pixel) { return pixel != 0; };
  CHECK(std::count_if(std::begin(reference), std::end(reference), visible) == 64);
  CHECK(masked_canvas.SetAlphaMask(&mask) && masked_canvas.RoundRect(1, view, 4, kWhite));
  CHECK(RenderToSurface(
            rasterizer, Surface::FromArgb8888(masked, view.width, view.height, view.width),
            masked_list, transparent) == RenderStatus::kOk);
  CHECK(masked[6 * view.width + 6] == 0xffffffffu);
  CHECK(std::count_if(std::begin(masked), std::end(masked), visible) == 64);
  CHECK(std::memcmp(reference, masked, sizeof(reference)) == 0);
  return true;
}

bool AlphaMaskHistoryAndOcclusion() {
  constexpr Rect view{0, 0, 12, 3};
  constexpr uint8_t coverage[] = {0, 128, 255};
  const AlphaMaskDesc spec{SurfaceView::FromAlpha8(coverage, 3, 1, 3), {4, 1}};
  auto first = std::make_unique<AlphaMaskDesc>(spec);
  auto second_desc = std::make_unique<AlphaMaskDesc>(spec);
  DrawCmd commands[2]{}, history[2]{};
  uint16_t pixels[view.Area()]{};
  DisplayList list(commands, std::size(commands));
  HeadlessBackend backend({.width = view.width, .height = view.height});
  SoftwareRasterizer rasterizer;
  Compositor compositor(backend, rasterizer,
                        {.primary_surface = {pixels, view.width, view.height, view.width},
                         .prev_cmd_storage = history,
                         .prev_cmd_capacity = std::size(history),
                         .dirty_config = {.merge_overhead_px = 0}});
  const auto record = [&](const AlphaMaskDesc* mask) {
    list.Clear();
    Canvas canvas(list, view);
    return canvas.SetAlphaMask(mask) && canvas.Clear(1, kBlue) &&
           canvas.FillRect(2, view, kRed, {6, 1, 1, 1});
  };
  CHECK(record(first.get()) && compositor.RenderFrame(list).status == RenderStatus::kOk);
  CHECK(Pixel(backend, 4, 1) == kBlue.ToRgb565() && Pixel(backend, 6, 1) == kRed.ToRgb565());
  first.reset();
  CHECK(record(second_desc.get()));
  auto stats = compositor.RenderFrame(list);
  CHECK(stats.status == RenderStatus::kIdle && stats.dirty_pixels == 0);

  ++second_desc->version;
  CHECK(record(second_desc.get()));
  stats = compositor.RenderFrame(list);
  CHECK(stats.status == RenderStatus::kOk && stats.dirty_pixels == 3 && stats.culled_cmds == 0);
  CHECK(Pixel(backend, 4, 1) == kBlue.ToRgb565());

  second_desc->origin.x += 2;
  CHECK(record(second_desc.get()));
  stats = compositor.RenderFrame(list);
  CHECK(stats.status == RenderStatus::kOk && stats.dirty_pixels == 5 && stats.culled_cmds == 0);
  CHECK(Pixel(backend, 6, 1) == kBlue.ToRgb565() && Pixel(backend, 8, 1) == kRed.ToRgb565());
  return true;
}

bool MovingMaskMatchesIndependentReference() {
  constexpr Rect view{0, 0, 320, 48};
  constexpr int16_t strip_height = 16;
  uint16_t full[view.Area()]{}, reference[view.Area()]{};
  uint16_t strips[2][view.width * strip_height]{};
  uint16_t sprite[20 * 24];
  std::fill_n(sprite, std::size(sprite), kRed.ToRgb565());
  uint8_t coverage[14 * 19];
  for (std::size_t i = 0; i < std::size(coverage); ++i) {
    coverage[i] = i % 3 == 0 ? 0 : i % 3 == 1 ? 128 : 255;
  }
  const auto stencil = SurfaceView::FromAlpha8(coverage, 14, 19, 14);
  const AlphaMaskDesc frames[] = {{stencil, {8, 10}}, {stencil, {14, 19}}, {stencil, {14, 19}}};
  DrawCmd commands[5]{}, history[2][5]{};
  DisplayList list(commands, std::size(commands));
  HeadlessBackend direct({.width = view.width, .height = view.height});
  HeadlessBackend strip({.width = view.width, .height = view.height});
  SoftwareRasterizer direct_rasterizer, strip_rasterizer, reference_rasterizer;
  Compositor direct_comp(direct, direct_rasterizer,
                         {.primary_surface = {full, view.width, view.height, view.width},
                          .prev_cmd_storage = history[0], .prev_cmd_capacity = 5});
  Compositor strip_comp(strip, strip_rasterizer,
                        {.mode = RenderMode::kPartialStrip,
                         .primary_surface = {strips[0], view.width, strip_height, view.width},
                         .secondary_surface = {strips[1], view.width, strip_height, view.width},
                         .prev_cmd_storage = history[1], .prev_cmd_capacity = 5});
  for (std::size_t i = 0; i < std::size(frames); ++i) {
    list.Clear();
    Canvas canvas(list, view);
    CHECK(canvas.SetAlphaMask(frames + i) && canvas.Clear(1, kBlue));
    CHECK(canvas.FillRect(2, {0, 0, 32, 42}, kWhite));
    CHECK(canvas.RoundRect(3, {5, 5, 25, 36}, 6, kBlack));
    CHECK(canvas.BlitSurface(4, SurfaceView::FromRgb565(sprite, 20, 24, 20), {9, 10}));
    CHECK(canvas.Text(5, {9, 16}, "A8", 1, kWhite));
    const auto expected = i == 2 ? RenderStatus::kIdle : RenderStatus::kOk;
    CHECK(direct_comp.RenderFrame(list).status == expected);
    CHECK(strip_comp.RenderFrame(list).status == expected);
    CHECK(RenderToSurface(reference_rasterizer, {reference, view.width, view.height, view.width},
                          list) == RenderStatus::kOk);
    CHECK(SamePixels(direct, strip) && std::equal(std::begin(full), std::end(full), reference));
    if (i == 0) {
      CHECK(Pixel(direct, 11, 10) == kBlue.ToRgb565());
      CHECK(Pixel(direct, 16, 14) != kBlue.ToRgb565());
    }
  }
  return true;
}

bool BitmapLayoutWrapsAndSplitsUtf8() {
  constexpr Glyph glyphs[] = {
      {' ', 0, 0, 0, 0, 1, 0}, {'.', 1, 1, 0, 0, 1, 0}, {'?', 1, 1, 0, 0, 1, 0},
      {'A', 1, 1, 0, 0, 2, 0}, {'B', 1, 1, 0, 0, 2, 0},
      {0xe9, 1, 1, 0, 0, 3, 0}, {0x20ac, 1, 1, 0, 0, 4, 0},
  };
  constexpr uint8_t pixels[] = {0x80};
  const BitmapFont font{5, 0, FontBpp::k1Bit, glyphs, std::size(glyphs), pixels, 1};
  constexpr char words[] = "AA BB CC\r\nA";
  TextLayoutLine lines[4]{};
  TextLayoutOptions options{.max_width = 7, .max_lines = 2, .line_spacing = 3};
  auto result = LayoutBitmapText(words, sizeof(words) - 1, font, options, lines, 1);
  CHECK(result.line_count == 2 && result.truncated && result.overflowed &&
        result.bounds.width == 7 && result.bounds.height == 13 && lines[0].byte_length == 2);
  result = LayoutBitmapText(words, sizeof(words) - 1, font, options, lines, std::size(lines));
  CHECK(!result.overflowed && lines[1].byte_offset == 3 && lines[1].byte_length == 2 &&
        lines[1].width == 7 && lines[1].y_offset == 8 && lines[1].truncated_ellipsis);
  options = {.max_width = 2, .max_lines = 1};
  result = LayoutBitmapText(words, sizeof(words) - 1, font, options, lines, std::size(lines));
  CHECK(result.truncated && lines[0].byte_length == 0 && !lines[0].truncated_ellipsis);
  constexpr char text[] = "é€é€é€é€é€é€";
  result =
      LayoutBitmapText(text, sizeof(text) - 1, font, {.max_width = 1}, lines, std::size(lines));
  CHECK(result.line_count == 12 && lines[0].byte_length == 2 && lines[1].byte_length == 3 &&
        result.overflowed);
  result = LayoutBitmapText("A\nB", 3, font, {}, nullptr, 0);
  CHECK(!result.overflowed && result.line_count == 2 && result.bounds.height == 10);

  DrawCmd commands[4]{};
  DisplayList list(commands, std::size(commands));
  Canvas canvas(list, {0, 0, 100, 30});
  DrawIdGen ids;
  for (const auto align : {TextAlign::kLeft, TextAlign::kCenter, TextAlign::kRight}) {
    list.Clear();
    CHECK(DrawBitmapTextLayout(canvas, ids, 5, {4, 3, 66, 20}, text, sizeof(text) - 1, font,
                              kWhite, {.align = align}, &result));
    CHECK(result.line_count == 1 && result.bounds.width == 42 && list.Count() == 2);
    const int x = align == TextAlign::kLeft ? 4 : align == TextAlign::kCenter ? 16 : 28;
    CHECK(commands[0].payload.text.origin.x == x && commands[0].payload.text.origin.y == 3);
    CHECK(commands[0].id == ids.Id(5, 0) && commands[1].id == ids.Id(5, 1));
    std::size_t offset = 0;
    for (const auto* cmd = list.Data(); cmd != list.Data() + list.Count(); ++cmd) {
      const auto& part = cmd->payload.text;
      CHECK(part.text_len <= 24 && std::memcmp(part.text, text + offset, part.text_len) == 0);
      for (std::size_t cursor = 0; cursor < part.text_len;) {
        const auto cp = DecodeUtf8Next(part.text, part.text_len, cursor);
        CHECK(cp == 0xe9 || cp == 0x20ac);
      }
      offset += part.text_len;
    }
    CHECK(offset == sizeof(text) - 1);
  }
  return true;
}

bool RejectsInvalidSurfaceEnums() {
  DrawCmd commands[2]{};
  DisplayList list(commands, 2);
  Canvas canvas(list, {0, 0, 8, 8});
  const uint16_t pixels[4]{};
  const uint8_t mask_pixels[4]{};
  const auto surface = SurfaceView::FromRgb565(pixels, 2, 2, 2);
  const SurfaceView mask{mask_pixels, 2, 2, 2, PixelFormat::kAlpha8};
  constexpr auto kBadBlend = static_cast<BlendMode>(255);
  constexpr auto kBadSample = static_cast<SampleMode>(255);
  constexpr auto kTransform = Matrix2D::Scale(2, 2);
  CHECK(canvas.BlitSurface(1, surface, {}));
  CHECK(!canvas.BlitSurface(2, surface, {}, 0, kBadBlend) && list.Count() == 1);
  CHECK(!canvas.BlitSubSurface(2, surface, {0, 0, 1, 1}, {}, 0, kBadBlend) &&
        list.Count() == 1);
  CHECK(!canvas.BlitTransform(2, surface, kTransform, SampleMode::kNearest, 0, kBadBlend) &&
        list.Count() == 1);
  CHECK(!canvas.BlitTransform(2, surface, kTransform, kBadSample) && list.Count() == 1);
  CHECK(!canvas.AlphaMaskTransform(2, mask, kTransform, {}, SampleMode::kNearest, 0, kBadBlend) &&
        list.Count() == 1);
  CHECK(!canvas.AlphaMaskTransform(2, mask, kTransform, {}, kBadSample) && list.Count() == 1);
#if !MCUI_RENDER_EFFECTS
  CHECK(!canvas.BlitSurface(2, surface, {}, 0, static_cast<BlendMode>(2)) && list.Count() == 1);
#endif
  return true;
}

bool CanvasTransformsCorePrimitivesAndExportsDiagnostics() {
  constexpr uint16_t sprite[]{0xffff, 0, 0xffff, 0};
  constexpr uint8_t mask[]{0, 0xff, 0, 0xff};
  constexpr uint8_t glyph_bits[]{0x80};
  constexpr Glyph glyph{'A', 1, 1, 0, 0, 2, 0};
  const BitmapFont bitmap{5, 0, FontBpp::k1Bit, &glyph, 1, glyph_bits, std::size(glyph_bits)};
  const AlphaMaskAsset asset{mask, 2, 2, 2, 8};
#if MCUI_RENDER_TTF
  TtfFont font;
  const auto& bytes = mcui::examples::kMediaFont;
  CHECK(font.Init(bytes, sizeof(bytes), 1));
#endif
  StaticDisplayList<12> reference_storage, actual_storage;
  DisplayList& expected = reference_storage.List();
  DisplayList& actual = actual_storage.List();
  Canvas reference(expected, kScreen);
  Canvas canvas(actual, kScreen);
  const auto submit = [&](Canvas& dst, int16_t dx, int16_t dy) {
    const auto point = [&](int16_t x, int16_t y) -> Point {
      return {static_cast<int16_t>(x + dx), static_cast<int16_t>(y + dy)};
    };
    const auto rect = [&](int16_t x, int16_t y, int16_t w, int16_t h) -> Rect {
      const Point p = point(x, y);
      return {p.x, p.y, w, h};
    };
    const Rect hint = rect(8, 9, 2, 3);
    const bool core = dst.Clear(1, kBlack) &&
                      dst.FillRect(2, rect(7, 8, 5, 4), kWhite, hint) &&
                      dst.RoundRect(3, rect(7, 8, 6, 6), 2, kWhite, 1, kRed, hint) &&
                      dst.Line(4, point(8, 9), point(12, 15), 2, kRed, hint) &&
                      dst.Arc(5, point(16, 19), 6, 2, 0, 900, kBlue, hint) &&
                      dst.Text(6, point(7, 6), "A", 1, kWhite, hint) &&
                      dst.Text(7, point(7, 6), "A", bitmap, kWhite, hint) &&
                      dst.Blit(8, point(9, 11), sprite, 2, 2, 2, true, hint) &&
                      dst.AlphaMask(9, point(9, 11), mask, 2, 2, 2, 8, kBlue, hint) &&
                      dst.AlphaMask(10, point(9, 11), asset, kBlue, hint);
#if MCUI_RENDER_TTF
    return core &&
           dst.TextTtf(11, point(10, 20), "A", font, 12, kWhite, 0, BlendMode::kSrcOver,
                       false, hint) &&
           dst.TextTtfN(12, point(10, 20), "AA", 1, font, 12, kWhite, 0, BlendMode::kSrcOver,
                        false, hint);
#else
    return core;
#endif
  };
  const auto matches_reference = [&] {
    CHECK(expected.Count() == actual.Count());
    for (std::size_t i = 0; i < expected.Count(); ++i) {
      const DrawCmd& a = actual.Data()[i];
      const DrawCmd& b = expected.Data()[i];
      CHECK(a.id == b.id && DrawCmdContentEquals(a, b));
      const Rect& hint = a.dirty_hint;
      CHECK(hint.x == b.dirty_hint.x && hint.y == b.dirty_hint.y &&
            hint.width == b.dirty_hint.width && hint.height == b.dirty_hint.height);
    }
    return true;
  };
  CHECK(canvas.PushTransform(Matrix2D::Translate(6, -5)));
  CHECK(submit(reference, 6, -5) && submit(canvas, 0, 0) && matches_reference());
  CHECK(canvas.PopTransform() && canvas.IgnoredTransformCount() == 0);
  expected.Clear();
  CHECK(submit(reference, 0, 0));
  for (const Matrix2D transform : {Matrix2D::Scale(2, 3), Matrix2D::Translate(0.5f, 0),
                                   Matrix2D::Rotate(0.5f)}) {
    actual.Clear();
    const uint32_t count = canvas.IgnoredTransformCount();
    CHECK(canvas.PushTransform(transform));
    CHECK(submit(canvas, 0, 0) && matches_reference() && canvas.PopTransform());
    CHECK(canvas.IgnoredTransformCount() == count + actual.Count() - 1);
  }
  HeadlessBackend backend({.width = kScreen.width, .height = kScreen.height});
  const uint32_t ignored = canvas.IgnoredTransformCount();
  CHECK(backend.ExportStatsJson({}).find(
            R"("full_frame":false,"ignored_transform_cmds":0,"dirty_rects":[)") !=
        std::string::npos);
  const std::string field =
      "\"full_frame\":true,\"ignored_transform_cmds\":" + std::to_string(ignored) +
      ",\"dirty_rects\":[";
  CHECK(backend.ExportStatsJson({.full_frame = true}, ignored).find(field) != std::string::npos);
  return true;
}

bool CanvasRejectsOverflowingTranslationsAndClearsHints() {
  StaticDisplayList<8> storage;
  DisplayList& list = storage.List();
  Canvas canvas(list, kScreen);
  constexpr uint16_t sprite[]{0xffff};
  constexpr uint8_t mask[]{0xff};
  for (float shift : {1e10f, -1e10f, 0x1.fffffep62f, -0x1.fffffep62f, 0x1p63f, -0x1p63f,
                      std::numeric_limits<float>::max()}) {
    CHECK(canvas.PushTransform(Matrix2D::Translate(shift, -shift)));
    CHECK(!canvas.FillRect(2, {1, 0, 2, 2}, kWhite) &&
          !canvas.RoundRect(3, {1, 0, 2, 2}, 1, kWhite) &&
          !canvas.Line(4, {1, 0}, {2, 2}, 1, kWhite) &&
          !canvas.Arc(5, {1, 0}, 2, 1, 0, 900, kWhite) &&
          !canvas.Text(6, {1, 0}, "A", 1, kWhite) &&
          !canvas.Blit(7, {1, 0}, sprite, 1, 1, 1) &&
          !canvas.AlphaMask(8, {1, 0}, mask, 1, 1, 1, 8, kWhite));
    CHECK(list.Count() == 0 && canvas.IgnoredTransformCount() == 0);
    CHECK(canvas.Clear(1, kBlack) && list.Count() == 1 && canvas.PopTransform());
    list.Clear();
  }

  CHECK(canvas.PushTransform(Matrix2D::Translate(6, 5)));
  const ClipGuard guard = canvas.EnterClipScope({0, 0, 20, 20});
  CHECK(canvas.PushTransform(Matrix2D::Translate(1, 2)));
  CHECK(canvas.FillRect(2, {1, 1, 5, 5}, kWhite, {32760, 1, 3, 1}));
  CHECK(list.Data()[0].bounds.x == 8 && list.Data()[0].bounds.y == 8 &&
        list.Data()[0].dirty_hint.Empty());
  canvas.ExitClipScope(guard);
  CHECK(canvas.RoundRect(3, {1, 1, 5, 5}, 1, kWhite, 0, {}, {32766, 1, 1, 1}));
  CHECK(list.Data()[1].bounds.x == 7 && list.Data()[1].bounds.y == 6 &&
        list.Data()[1].dirty_hint.Empty());
  CHECK(!canvas.FillRect(4, {80, 58, 2, 2}, kWhite));
  CHECK(!canvas.Line(5, {1, 1}, {32765, 1}, 1, kWhite));
  CHECK(canvas.PopTransform() && canvas.IgnoredTransformCount() == 0);

  Canvas edge(list, {-32768, 0, 40, 30});
  CHECK(edge.PushTransform(Matrix2D::Translate(-10, 0)));
  CHECK(edge.FillRect(6, {-32765, 1, 14, 8}, kWhite));
  const DrawCmd& clipped = *list.FindById(6);
  CHECK(clipped.bounds.x == -32768 && clipped.bounds.y == 1 && clipped.bounds.width == 7 &&
        clipped.bounds.height == 8);
  CHECK(!edge.RoundRect(7, {-32765, 1, 14, 8}, 1, kWhite));
  return true;
}

constexpr Rect kLifecycleScreen{0, 0, 192, 192};
constexpr Point kLifecycleCenter{96, 96};
constexpr int16_t kLifecycleStripRows = 16;
constexpr std::size_t kLifecycleCapacity = 8;
constexpr uint32_t kLifecycleBackground = 1;
constexpr Color kLifecycleClear = Color::FromHex(0);

class LifecycleCompositor {
 public:
  LifecycleCompositor(DisplayCaps caps, RenderMode mode)
      : backend_(caps),
        rows_(mode == RenderMode::kPartialStrip ? kLifecycleStripRows : caps.height),
        primary_(caps.width * rows_),
        secondary_(mode == RenderMode::kPartialStrip ? primary_.size() : 0),
        compositor_(backend_, rasterizer_,
                    {.mode = mode,
                     .primary_surface = {primary_.data(), caps.width, rows_, caps.width,
                                         caps.format},
                     .secondary_surface = secondary_.empty()
                                              ? Surface{}
                                              : Surface{secondary_.data(), caps.width, rows_,
                                                        caps.width, caps.format},
                     .prev_cmd_storage = history_.data(),
                     .prev_cmd_capacity = history_.size(),
                     .clear_color = kLifecycleClear,
                     .prev_cmd_index_slots = history_index_.data(),
                     .prev_cmd_index_capacity = history_index_.size()}) {}

  DisplayList& list() { return recording_.List(); }

  bool RenderAndCheck(const Surface& reference, bool idle, FrameStats& stats) {
    const auto presents = backend_.PresentCallCount();
    const DrawCmd* recorded = list().Data();
    stats = compositor_.RenderFrameSwap(list());
    CHECK(stats.status == (idle ? RenderStatus::kIdle : RenderStatus::kOk));
    CHECK(list().HasIndex() && list().Count() == 0);
    if (idle) {
      CHECK(stats.dirty_pixels == 0 && stats.replayed_pixels == 0 &&
            backend_.PresentCallCount() == presents);
    } else {
      CHECK(list().Data() != recorded && stats.dirty_pixels > 0 &&
            backend_.PresentCallCount() > presents);
    }
    CHECK(std::memcmp(backend_.Framebuffer(), reference.pixels,
                      backend_.FramebufferPixelCount() * sizeof(uint16_t)) == 0);
    return true;
  }

 private:
  HeadlessBackend backend_;
  SoftwareRasterizer rasterizer_;
  int16_t rows_;
  std::vector<uint16_t> primary_;
  std::vector<uint16_t> secondary_;
  StaticDisplayList<kLifecycleCapacity> recording_;
  std::array<DrawCmd, kLifecycleCapacity> history_{};
  std::array<int32_t, decltype(recording_)::kIndexCapacity> history_index_{};
  Compositor compositor_;
};

struct LifecycleAreas {
  uint64_t dirty = 0;
  uint64_t replayed = 0;

  void Add(const FrameStats& stats) {
    dirty += stats.dirty_pixels;
    replayed += stats.replayed_pixels;
  }

  bool BelowBaseline(const LifecycleAreas& baseline) const {
    return dirty * 5 < baseline.dirty * 4 && replayed * 5 < baseline.replayed * 4;
  }
};

template <typename Record, typename IsIdle>
bool RunLifecycle(int frames, const Record& record, const IsIdle& is_idle, bool check_areas) {
  const CircleMask mask(kLifecycleCenter, 94);
  for (const auto format : {PixelFormat::kRgb565, PixelFormat::kRgb565Swapped}) {
    const DisplayCaps caps{.width = kLifecycleScreen.width, .height = kLifecycleScreen.height,
                           .format = format, .mask = &mask};
    LifecycleCompositor direct(caps, RenderMode::kDirectBuffer);
    LifecycleCompositor strip(caps, RenderMode::kPartialStrip);
    SoftwareRasterizer reference_rasterizer;
    std::vector<uint16_t> pixels(kLifecycleScreen.Area());
    const Surface reference{pixels.data(), caps.width, caps.height, caps.width, format};
    Rect previous_bounds{};
    LifecycleAreas baseline, direct_area, strip_area;
    for (int frame = 0; frame < frames; ++frame) {
      DisplayList& list = direct.list();
      Canvas canvas(list, kLifecycleScreen);
      CHECK(canvas.Clear(kLifecycleBackground, kClear) && record(canvas, frame));
      Rect current_bounds{};
      for (std::size_t i = 0; i < list.Count(); ++i) {
        const DrawCmd& cmd = list.Data()[i];
        CHECK(strip.list().Push(cmd));
        if (cmd.id != kLifecycleBackground) {
          current_bounds = current_bounds.Union(cmd.bounds.Intersect(cmd.clip));
        }
      }
      const bool idle = is_idle(frame);
      if (check_areas && frame > 0 && !idle) {
        const Rect full_damage = previous_bounds.Union(current_bounds).Intersect(kLifecycleScreen);
        baseline.dirty += full_damage.Area();
        for (std::size_t i = 0; i < list.Count(); ++i) {
          const DrawCmd& cmd = list.Data()[i];
          baseline.replayed += full_damage.Intersect(cmd.bounds).Intersect(cmd.clip).Area();
        }
      }
      previous_bounds = current_bounds;
      CHECK(RenderToSurface(reference_rasterizer, reference, list, kLifecycleClear, true,
                            caps.mask) == RenderStatus::kOk);
      FrameStats direct_stats, strip_stats;
      if (!direct.RenderAndCheck(reference, idle, direct_stats) ||
          !strip.RenderAndCheck(reference, idle, strip_stats)) {
        std::cerr << __func__ << " frame " << frame << ", format " << static_cast<int>(format)
                  << '\n';
        return false;
      }
      if (frame > 0) {
        direct_area.Add(direct_stats);
        strip_area.Add(strip_stats);
      }
    }
    CHECK(!check_areas ||
          (direct_area.BelowBaseline(baseline) && strip_area.BelowBaseline(baseline)));
  }
  return true;
}

bool ArcScrollbarLifecycle() {
  constexpr int kDragEnd = 28;
  constexpr int kFadeStart = 36;
  constexpr int kRemove = 45;
  const auto record = [kDragEnd](Canvas& canvas, int frame) {
    if (frame == 0 || frame >= kRemove) {
      return true;
    }
    const int16_t start = 150 + (std::min(frame, kDragEnd) - 1) * 14;
    const int alpha = 255 - 25 * std::max(0, frame - kFadeStart + 1);
    const auto color = Color::FromHex(0x62c5ee, static_cast<uint8_t>(alpha));
    return canvas.Arc(2, kLifecycleCenter, 92, 7, start, start + 700, color);
  };
  const auto idle = [](int frame) {
    return (frame > kDragEnd && frame < kFadeStart) || frame > kRemove;
  };
  CHECK(RunLifecycle(50, record, idle, true));
  return true;
}

bool ThickMeterRingsLifecycle() {
  constexpr int kFrames = 40;
  constexpr int kAdvanceEnd = 22;
  constexpr int kFadeStart = 32;
  const auto record = [kAdvanceEnd](Canvas& canvas, int frame) {
    constexpr std::array<int16_t, 3> kRadii{78, 57, 35};
    constexpr std::array<int16_t, 3> kInitialSweeps{2100, 2250, 2420};
    constexpr std::array<uint32_t, 3> kColors{0x2f74ff, 0xd766e8, 0xff741f};
    const int step = std::min(frame, kAdvanceEnd);
    const int fade_step = std::max(0, frame - kFadeStart + 1);
    const int alpha = 255 - 255 * fade_step / (kFrames - kFadeStart);
    for (std::size_t i = 0; i < kRadii.size(); ++i) {
      const int16_t end = 2700 + kInitialSweeps[i] + step * (9 + static_cast<int>(i));
      const auto color = Color::FromHex(kColors[i], static_cast<uint8_t>(alpha));
      CHECK(canvas.Arc(2 + i, kLifecycleCenter, kRadii[i], 15, 2700, end, color));
    }
    return true;
  };
  const auto idle = [](int frame) { return frame > kAdvanceEnd && frame < kFadeStart; };
  CHECK(RunLifecycle(kFrames, record, idle, true));
  return true;
}

bool TranslucentPointerLifecycle() {
  constexpr int kRotateEnd = 26;
  const auto record = [kRotateEnd](Canvas& canvas, int frame) {
    constexpr int16_t kWidth = 7;
    constexpr int16_t kHeight = 24;
    static constexpr auto kTexture = [] {
      std::array<uint32_t, kWidth * kHeight> texture{};
      for (int y = 0; y < kHeight; ++y) {
        for (int x = 1; x < kWidth - 1; ++x) {
          if (y >= 5 || x == kWidth / 2) {
            texture[y * kWidth + x] = (x == 1 || x == kWidth - 2) ? 0x80703020 : 0xffff8844;
          }
        }
      }
      return texture;
    }();
    const auto sprite = SurfaceView::FromArgb8888(kTexture.data(), kWidth, kHeight, kWidth);
    const auto transform = Matrix2D::Multiply(
        Matrix2D::Translate(kLifecycleCenter.x, kLifecycleCenter.y),
        Matrix2D::Multiply(Matrix2D::Rotate(0.17f * std::min(frame, kRotateEnd)),
                           Matrix2D::Translate(-3.5f, -23.0f)));
    return canvas.BlitTransform(2, sprite, transform, SampleMode::kBilinear);
  };
  CHECK(RunLifecycle(36, record, [](int frame) { return frame > kRotateEnd; }, false));
  return true;
}

}

bool RunTests() {
#if MCUI_RENDER_EFFECTS
  if (!AcceleratorRoundRectsBlendEachPixelOnce() || !AcceleratorForwardsExtendedBlends() ||
      !RenderFrameSwapPreservesInputAfterCallbackError(RenderStatus::kInvalidConfig, false, true) ||
      !RenderFrameSwapPreservesInputAfterCallbackError(RenderStatus::kIdle, true, true) ||
      !RenderFrameSwapPreservesInputAfterCallbackError(RenderStatus::kIdle, false, true) ||
      !RenderFrameSwapPreservesInputAfterCallbackError(RenderStatus::kIdle, true, false) ||
      !RenderFrameSwapPreservesInputAfterCallbackError(RenderStatus::kIdle, false, false)) {
    return false;
  }
#endif
  return BuffersMatchWithEmptyDeleteAndAlpha(PixelFormat::kRgb565) &&
         BuffersMatchWithEmptyDeleteAndAlpha(PixelFormat::kRgb565Swapped) &&
         RespectsMaskAndTargetClipping() && CullsByDrawOrderWithoutClearing() &&
         HandlesHistoryOverflowAndInvalidSurfaces() && RejectsInvalidHardwareConfiguration() &&
         SkipsHistoryCopyOnlyForEquivalentCommands() && UpdatesOnlyReorderedOverlap() &&
         ClipsAndTruncatesPrimitiveInput() && FailedLongTextRewindsArena() &&
         WaitsBeforeWritingEachStrip() &&
         RenderFrameSwapAlternatesIndexedBuffers() && RenderFrameSwapFailuresPreserveInput() &&
         RenderFrameSwapInvalidatesAliasedHistoryAfterPreflightFailure() &&
         RenderFrameInvalidatesPartiallyOverlappingHistory() &&
         RenderFrameSwapFallbacksRefreshHistory() &&
         AcceleratorFillsPreserveOrderAndMasks() && AcceleratorRoundRectsSplitAtTheSolidMiddle() &&
         InvalidBlitsPreservePendingWorkUnlessTheyClearZeroMask() &&
         AcceleratorRgb565BlitsPreserveRoundingAndOverlap() &&
         AcceleratorBlitRequestsMatchSoftware() && AcceleratorReplaysNonzeroStripOrigins() &&
         DeferredDirectPresentAndSilentFrames() && DeferredStripsPresentAndReuse() &&
         DeferredOffscreenOutputFeedsNextRender() && DeferredWorkFinishesBeforeSoftwareFallback() &&
         ByteSpansRespectWideStridesAndFinalRowPadding() &&
         DistinguishesFrameStatusAndRefreshesVersionedResources() &&
         RejectsOverlappingBuffersByByteRange() && OffscreenRejectsAliasesBeforeClearing() &&
         RejectsBitmapFontMetadataAliases() && OffscreenClearCoversPixelsOutsideTheReplayMask() &&
         RotatedBlitDoesNotCullItsBackground() && ClipScopeRestoresTransformAndQuality() &&
         MaskedRoundRectMatchesIndependentlyMaskedPixels() && AlphaMaskBlendAndAliases() &&
         AlphaMaskHistoryAndOcclusion() &&
         MovingMaskMatchesIndependentReference() && BitmapLayoutWrapsAndSplitsUtf8() &&
         RejectsInvalidSurfaceEnums() && CanvasTransformsCorePrimitivesAndExportsDiagnostics() &&
         CanvasRejectsOverflowingTranslationsAndClearsHints() && ArcScrollbarLifecycle() &&
         ThickMeterRingsLifecycle() && TranslucentPointerLifecycle();
}
