#include <algorithm>
#include <array>
#include <cstring>
#include <iostream>
#include <memory>
#include <string>

#include "headless_backend.h"
#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/software_rasterizer.h"
#include "mooncake_ui/render/text_layout.h"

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
  Span RowSpan(int16_t y) const override {
    constexpr int16_t kCenterX = 39;
    constexpr int16_t kCenterY = 28;
    constexpr int16_t kRadius = 24;
    const int dy = y - kCenterY;
    if (dy * dy > kRadius * kRadius) {
      return {};
    }
    int dx = 0;
    while ((dx + 1) * (dx + 1) + dy * dy <= kRadius * kRadius) {
      ++dx;
    }
    return {static_cast<int16_t>(kCenterX - dx), static_cast<int16_t>(kCenterX + dx + 1)};
  }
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

}

bool RunTests() {
  return BuffersMatchWithEmptyDeleteAndAlpha(PixelFormat::kRgb565) &&
         BuffersMatchWithEmptyDeleteAndAlpha(PixelFormat::kRgb565Swapped) &&
         RespectsMaskAndTargetClipping() && CullsByDrawOrderWithoutClearing() &&
         HandlesHistoryOverflowAndInvalidSurfaces() && RejectsInvalidHardwareConfiguration() &&
         SkipsHistoryCopyOnlyForEquivalentCommands() && UpdatesOnlyReorderedOverlap() &&
         ClipsAndTruncatesPrimitiveInput() && WaitsBeforeWritingEachStrip() &&
         ByteSpansRespectWideStridesAndFinalRowPadding() &&
         DistinguishesFrameStatusAndRefreshesVersionedResources() &&
         RejectsOverlappingBuffersByByteRange() && OffscreenRejectsAliasesBeforeClearing() &&
         OffscreenClearCoversPixelsOutsideTheReplayMask() &&
         RotatedBlitDoesNotCullItsBackground() && ClipScopeRestoresTransformAndQuality() &&
         MaskedRoundRectMatchesIndependentlyMaskedPixels() && AlphaMaskBlendAndAliases() &&
         AlphaMaskHistoryAndOcclusion() &&
         MovingMaskMatchesIndependentReference() && BitmapLayoutWrapsAndSplitsUtf8();
}
