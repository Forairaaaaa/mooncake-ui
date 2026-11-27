#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <limits>
#include <memory>

#include "fixtures/media_ttf.h"
#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/frame_arena.h"
#include "mooncake_ui/render/software_rasterizer.h"
#include "mooncake_ui/render/text_layout.h"
#include "mooncake_ui/render/ttf.h"

namespace {

using namespace mcui::render;
using mcui::examples::kMediaFont;

#define CHECK(...)                                                              \
  do {                                                                          \
    if (!(__VA_ARGS__)) {                                                       \
      std::cerr << __func__ << ':' << __LINE__ << ": " << #__VA_ARGS__ << '\n'; \
      return false;                                                             \
    }                                                                           \
  } while (false)

constexpr Rect kScreen{0, 0, 320, 72};
constexpr int16_t kStripHeight = 16;
constexpr Color kInk{247, 176, 78, 221};
constexpr Color kTransparent{0, 0, 0, 0};

class Backend final : public IDisplayBackend {
 public:
  explicit Backend(PixelFormat format) : format_(format) {}

  DisplayCaps Caps() const override {
    return {.width = kScreen.width, .height = kScreen.height, .format = format_};
  }

  void BeginFrame(const Rect&) override { ++begins; }

  void Present(const Rect& rect, const Surface& src) override {
    ++presents;
    const int bpp = BytesPerPixel(format_);
    for (int y = 0; y < rect.height; ++y) {
      std::memcpy(bytes.data() + ((rect.y + y) * kScreen.width + rect.x) * bpp, src.RowBytes(y),
                  rect.width * bpp);
    }
  }

  void EndFrame() override {}

  alignas(uint32_t) std::array<uint8_t, kScreen.Area() * 4> bytes{};
  unsigned begins = 0;
  unsigned presents = 0;

 private:
  PixelFormat format_;
};

template <std::size_t Slots>
struct Fixture {
  DrawCmd commands[8]{};
  DrawCmd history[8]{};
  TtfGlyphSlot slots[Slots]{};
  uint8_t atlas[Slots * 32 * 32]{};
  uint8_t scratch[24 * 1024]{};
  DisplayList list{commands, std::size(commands)};
  Canvas canvas{list, kScreen};
  TtfGlyphCache cache{slots, Slots, atlas, sizeof(atlas), 32, 32};
  SoftwareRasterizer rasterizer;

  Fixture() { rasterizer.SetTtfCache(&cache, {scratch, sizeof(scratch)}); }
};

bool LoadsAndMeasuresFonts() {
  TtfFont font;
  CHECK(!font.Init(nullptr, 0, 1) && !font.Valid());
  for (std::size_t bytes = 0; bytes < 128; ++bytes) {
    CHECK(!font.Init(kMediaFont, bytes, 1));
  }
  CHECK(!font.Init(kMediaFont, sizeof(kMediaFont) / 2, 1));
  auto damaged = std::to_array(kMediaFont);
  damaged[0] = 0xff;
  CHECK(!font.Init(damaged.data(), damaged.size(), 1));
  damaged[0] = kMediaFont[0];
  damaged[20] = 0xff;
  CHECK(!font.Init(damaged.data(), damaged.size(), 1));
  CHECK(font.Init(kMediaFont, sizeof(kMediaFont), 63, 5));
  CHECK(font.Valid() && font.FontId() == 63 && font.FontVersion() == 5);
  CHECK(font.Data() == kMediaFont && font.DataSize() == sizeof(kMediaFont));
  const auto metrics = font.Metrics(20);
  CHECK(metrics.ascent > 0 && metrics.descent < 0 && metrics.line_height >= 20);
  CHECK(font.MeasureTextWidth("AV", 20) > 0 &&
        font.MeasureTextWidth("AV", 28) > font.MeasureTextWidth("AV", 20));
  CHECK(font.MeasureTextWidth("Caf\xc3\xa9", 20) > font.MeasureTextWidth("Caf", 20));
  CHECK(font.MeasureTextWidth("A\xf0\x9f", 20) ==
        font.MeasureTextWidth("A\xef\xbf\xbd\xef\xbf\xbd", 20));
  CHECK(font.MeasureTextWidth("Empty", std::numeric_limits<float>::infinity()) == 0);
  Fixture<4> context;
  CHECK(context.canvas.TextTtf(1, {}, "", font, 20, kInk) && context.list.Count() == 0);
  CHECK(!context.canvas.TextTtf(1, {}, nullptr, font, 20, kInk));
  CHECK(!context.canvas.TextTtf(1, {}, "A", font, -20, kInk));
  return true;
}

bool MatchesDirectAndStrip() {
  TtfFont font;
  CHECK(font.Init(kMediaFont, sizeof(kMediaFont), 1));
  for (const auto format : {PixelFormat::kRgb565, PixelFormat::kRgb565Swapped,
                            PixelFormat::kArgb8888, PixelFormat::kAlpha8}) {
    Backend direct(format), strip(format);
    Fixture<36> first, second;
    const int bpp = BytesPerPixel(format);
    const auto view = [format, bpp](void* pixels, int16_t height) {
      return Surface::FromBytes(pixels, kScreen.width, height, kScreen.width * bpp, format);
    };
    alignas(uint32_t) uint8_t full[kScreen.Area() * 4]{};
    alignas(uint32_t) uint8_t strips[2][kScreen.width * kStripHeight * 4]{};
    Compositor direct_comp(direct, first.rasterizer,
                           {.mode = RenderMode::kDirectBuffer,
                            .primary_surface = view(full, kScreen.height),
                            .prev_cmd_storage = first.history,
                            .prev_cmd_capacity = 8,
                            .clear_color = kTransparent});
    Compositor strip_comp(strip, second.rasterizer,
                          {.mode = RenderMode::kPartialStrip,
                           .primary_surface = view(strips[0], kStripHeight),
                           .secondary_surface = view(strips[1], kStripHeight),
                           .prev_cmd_storage = second.history,
                           .prev_cmd_capacity = 8,
                           .clear_color = kTransparent});
    for (auto* f : {&first, &second}) {
      CHECK(f->canvas.TextTtf(1, {8, 4}, "Caf\xc3\xa9 AV", font, 20, kInk, 0, BlendMode::kSrcOver,
                              true));
      CHECK(f->canvas.TextTtf(2, {14, 31}, "Small \xc2\xb0", font, 13.5f, kInk));
    }
    CHECK(direct_comp.RenderFrame(first.list).status == RenderStatus::kOk);
    CHECK(strip_comp.RenderFrame(second.list).status == RenderStatus::kOk);
    CHECK(direct.bytes == strip.bytes && strip.presents > 1 && direct.presents == 1);
    CHECK(std::any_of(direct.bytes.begin(), direct.bytes.end(), [](auto b) { return b != 0; }));
    CHECK(first.rasterizer.LastTtfScratchPeakBytes() > 0);
    CHECK(first.cache.PinnedSlots() == first.cache.UsedSlots() && first.cache.UsedSlots() > 7);
  }
  return true;
}

bool SrcLeavesUncoveredPixels() {
  TtfFont font;
  CHECK(font.Init(kMediaFont, sizeof(kMediaFont), 1));
  Fixture<1> f;
  CHECK(f.canvas.TextTtf(1, {4, 4}, "A", font, 20, kInk, 0, BlendMode::kSrc));
  uint16_t pixels[kScreen.Area()]{};
  const Surface target{pixels, kScreen.width, kScreen.height, kScreen.width};
  const Color background = Color::FromHex(0x12385d);
  CHECK(RenderToSurface(f.rasterizer, target, f.list, background) == RenderStatus::kOk);
  const auto& box = f.list.Data()[0].bounds;
  CHECK(target.RowPtr(box.y)[box.x] == background.ToRgb565());
  CHECK(std::find(std::begin(pixels), std::end(pixels), kInk.ToRgb565()) != std::end(pixels));
  return true;
}

bool PreflightFailureAndRetry() {
  TtfFont font;
  CHECK(font.Init(kMediaFont, sizeof(kMediaFont), 1));
  Fixture<4> f;
  Backend backend(PixelFormat::kAlpha8);
  uint8_t pixels[kScreen.Area()];
  std::fill(std::begin(pixels), std::end(pixels), 0xb5);
  const auto target = Surface::FromAlpha8(pixels, kScreen.width, kScreen.height, kScreen.width);
  Compositor comp(backend, f.rasterizer,
                  {.mode = RenderMode::kDirectBuffer,
                   .primary_surface = target,
                   .prev_cmd_storage = f.history,
                   .prev_cmd_capacity = 8});
  CHECK(f.canvas.TextTtf(1, {0, 0}, "ABCDEF", font, 20, kInk));
  CHECK(comp.RenderFrame(f.list).status == RenderStatus::kScratchExhausted);
  CHECK(backend.begins == 0 && backend.presents == 0 && f.cache.PinnedSlots() == 4);
  CHECK(RenderToSurface(f.rasterizer, target, f.list, kTransparent) ==
        RenderStatus::kScratchExhausted);
  CHECK(std::all_of(std::begin(pixels), std::end(pixels), [](auto x) { return x == 0xb5; }));
  f.list.Clear();
  CHECK(f.canvas.TextTtf(1, {}, "A", font, 100, kInk));
  CHECK(comp.RenderFrame(f.list).status == RenderStatus::kScratchExhausted);
  f.list.Clear();
  CHECK(f.canvas.TextTtf(1, {}, "B", font, 19, kInk));
  f.rasterizer.SetTtfCache(&f.cache, {f.scratch, 1});
  CHECK(comp.RenderFrame(f.list).status == RenderStatus::kScratchExhausted);
  CHECK(backend.begins == 0 && backend.presents == 0);
  f.rasterizer.SetTtfCache(&f.cache, {f.scratch, sizeof(f.scratch)});
  CHECK(comp.RenderFrame(f.list).status == RenderStatus::kOk);
  CHECK(backend.begins == 1 && backend.presents == 1);
  return true;
}

bool LruAndHistoricalViews() {
  TtfFont font;
  CHECK(font.Init(kMediaFont, sizeof(kMediaFont), 17, 1));
  Fixture<2> f;
  Backend backend(PixelFormat::kRgb565);
  uint16_t pixels[kScreen.Area()]{};
  Compositor comp(backend, f.rasterizer,
                  {.mode = RenderMode::kDirectBuffer,
                   .primary_surface = {pixels, kScreen.width, kScreen.height, kScreen.width},
                   .prev_cmd_storage = f.history,
                   .prev_cmd_capacity = 8});
  auto old_text = std::make_unique<char[]>(3);
  std::memcpy(old_text.get(), "AB", 3);
  auto old_font = std::make_unique<TtfFont>(font);
  CHECK(f.canvas.TextTtf(1, {}, old_text.get(), *old_font, 20, kInk, 0, BlendMode::kSrcOver, false,
                         {0, 0, 1, 1}));
  CHECK(comp.RenderFrame(f.list).status == RenderStatus::kOk);
  const auto old_pixels = backend.bytes;
  const auto a = f.slots[0].glyph_index;
  old_text.reset();
  old_font.reset();
  const auto render = [&](const char* text) {
    f.list.Clear();
    if (!f.canvas.TextTtf(1, {}, text, font, 20, kInk, 0, BlendMode::kSrcOver, false,
                          {0, 0, 1, 1})) {
      return RenderStatus::kInvalidConfig;
    }
    return comp.RenderFrame(f.list).status;
  };
  CHECK(render("AB") == RenderStatus::kIdle);
  CHECK(render("CD") == RenderStatus::kOk);
  CHECK(render("BA") == RenderStatus::kOk);
  CHECK(f.cache.EvictionCount() >= 4);
  CHECK(f.cache.Find(17, 1, a, 80) == &f.slots[1]);
  CHECK(render("AB") == RenderStatus::kOk && backend.bytes == old_pixels);
  CHECK(render("AB") == RenderStatus::kIdle && backend.bytes == old_pixels);
  return true;
}

bool LayoutUsesSizedRunsAndPinsEllipsis() {
  TtfFont font;
  CHECK(font.Init(kMediaFont, sizeof(kMediaFont), 18));
  constexpr float size = 20;
  constexpr char text[] = "AB\r\nABC";
  TextLayoutLine lines[2]{};
  TextLayoutOptions options{.max_width = 100, .max_lines = 1, .line_spacing = 3,
                            .align = TextAlign::kRight};
  const auto measured = LayoutTtfText(text, sizeof(text) - 1, font, size, options, lines, 2);
  CHECK(measured.truncated && !measured.overflowed && measured.line_count == 1);
  CHECK(lines[0].byte_length == 2 && lines[0].truncated_ellipsis && lines[0].y_offset == 0 &&
        lines[0].width == font.MeasureTextWidth("AB...", size));
  const auto wrapped = LayoutTtfText("AB CD", 5, font, size,
                                     {.max_width = font.MeasureTextWidth("AB", size)}, lines, 1);
  CHECK(wrapped.line_count >= 2 && wrapped.overflowed && lines[0].byte_length == 2);

  Fixture<2> f;
  constexpr Rect box{3, 2, 100, 34};
  DrawIdGen ids;
  CHECK(DrawTtfTextLayout(f.canvas, ids, 42, box, text, sizeof(text) - 1, font, size, kInk,
                          options));
  CHECK(f.list.Count() == 1 && f.commands[0].id == ids.Id(42, 0));
  const auto& run = f.commands[0].payload.ttf_text;
  CHECK(run.utf8 == text && run.text_len == 2 && run.ellipsis_dots == 3 &&
        run.origin.x == box.x + box.width - measured.bounds.width && run.origin.y == box.y);

  Backend backend(PixelFormat::kAlpha8);
  uint8_t pixels[kScreen.Area()];
  std::fill_n(pixels, std::size(pixels), 0xb5);
  const auto target = Surface::FromAlpha8(pixels, kScreen.width, kScreen.height, kScreen.width);
  Compositor comp(backend, f.rasterizer,
                  {.primary_surface = target,
                   .prev_cmd_storage = f.history, .prev_cmd_capacity = std::size(f.history)});
  CHECK(comp.RenderFrame(f.list).status == RenderStatus::kScratchExhausted);
  CHECK(backend.begins == 0 && backend.presents == 0 && f.cache.PinnedSlots() == 2);
  CHECK(RenderToSurface(f.rasterizer, target, f.list, kTransparent) ==
        RenderStatus::kScratchExhausted);
  CHECK(std::all_of(std::begin(pixels), std::end(pixels),
                    [](uint8_t value) { return value == 0xb5; }));

  Fixture<4> matched, expected;
  CHECK(!matched.canvas.TextTtfN(1, {}, nullptr, 1, font, size, kInk));
  CHECK(!matched.canvas.TextTtfN(1, {}, text, 2, font, size, kInk, 0, BlendMode::kSrcOver,
                                 false, {}, 4));
  CHECK(matched.canvas.TextTtfN(1, {}, nullptr, 0, font, size, kInk) &&
        matched.list.Count() == 0);
  CHECK(matched.canvas.TextTtfN(1, {}, text, 2, font, size, kInk, 0, BlendMode::kSrcOver,
                                false, {}, 3));
  CHECK(matched.canvas.TextTtfN(2, {0, 24}, nullptr, 0, font, size, kInk, 0,
                                BlendMode::kSrcOver, false, {}, 3));
  CHECK(expected.canvas.TextTtf(1, {}, "AB...", font, size, kInk));
  CHECK(expected.canvas.TextTtf(2, {0, 24}, "...", font, size, kInk));
  uint8_t reference[kScreen.Area()]{};
  CHECK(RenderToSurface(matched.rasterizer, target, matched.list, kTransparent) ==
        RenderStatus::kOk);
  const auto reference_target =
      Surface::FromAlpha8(reference, kScreen.width, kScreen.height, kScreen.width);
  CHECK(RenderToSurface(expected.rasterizer, reference_target, expected.list, kTransparent) ==
        RenderStatus::kOk);
  CHECK(std::equal(std::begin(pixels), std::end(pixels), reference));
  CHECK(matched.cache.PinnedSlots() == 3);
  return true;
}

bool ArenaOwnsTtfStackText() {
  TtfFont font;
  CHECK(font.Init(kMediaFont, sizeof(kMediaFont), 19));
  char storage[6]{};
  FrameArena arena(storage, sizeof(storage));
  Fixture<8> owned, reference;
  owned.canvas.SetFrameArena(&arena);
  {
    char text[64];
    CHECK(std::snprintf(text, sizeof(text), "%s", "AB") == 2);
    CHECK(owned.canvas.TextTtf(1, {0, 0}, text, font, 20, kInk));
    CHECK(std::snprintf(text, sizeof(text), "%s", "CDXX") == 4);
    CHECK(owned.canvas.TextTtfN(2, {0, 24}, text, 2, font, 20, kInk, 0, BlendMode::kSrcOver,
                                false, {}, 3));
    std::memset(text, 'X', sizeof(text));
  }
  CHECK(owned.commands[0].payload.ttf_text.utf8 == storage);
  CHECK(owned.commands[1].payload.ttf_text.utf8 == storage + 3);
  CHECK(std::memcmp(storage, "AB\0CD\0", sizeof(storage)) == 0 && arena.RemainingBytes() == 0);
  CHECK(!owned.canvas.TextTtf(3, {0, 48}, "A", font, 20, kInk));
  CHECK(!owned.canvas.TextTtfN(3, {0, 48}, "A", 1, font, 20, kInk));
  CHECK(owned.list.Count() == 2);
  CHECK(owned.canvas.TextTtfN(3, {0, 48}, nullptr, 0, font, 20, kInk, 0, BlendMode::kSrcOver,
                              false, {}, 3));
  CHECK(owned.list.Count() == 3 && arena.RemainingBytes() == 0);

  CHECK(reference.canvas.TextTtf(1, {0, 0}, "AB", font, 20, kInk));
  CHECK(reference.canvas.TextTtf(2, {0, 24}, "CD...", font, 20, kInk));
  CHECK(reference.canvas.TextTtf(3, {0, 48}, "...", font, 20, kInk));
  uint16_t owned_pixels[kScreen.Area()]{};
  uint16_t reference_pixels[kScreen.Area()]{};
  const Surface target{owned_pixels, kScreen.width, kScreen.height, kScreen.width};
  const Surface expected{reference_pixels, kScreen.width, kScreen.height, kScreen.width};
  Backend backend(PixelFormat::kRgb565);
  Compositor compositor(backend, owned.rasterizer,
                        {.primary_surface = target,
                         .prev_cmd_storage = owned.history,
                         .prev_cmd_capacity = std::size(owned.history)});
  CHECK(compositor.RenderFrame(owned.list).status == RenderStatus::kOk);
  CHECK(RenderToSurface(reference.rasterizer, expected, reference.list, kTransparent) ==
        RenderStatus::kOk);
  CHECK(std::memcmp(owned_pixels, reference_pixels, sizeof(owned_pixels)) == 0);
  CHECK(std::any_of(std::begin(owned_pixels), std::end(owned_pixels),
                    [](auto pixel) { return pixel != 0; }));

  FrameArena invalid;
  owned.canvas.SetFrameArena(&invalid);
  owned.list.Clear();
  CHECK(!owned.canvas.TextTtf(1, {}, "A", font, 20, kInk));
  CHECK(!owned.canvas.TextTtfN(1, {}, "A", 1, font, 20, kInk) && owned.list.Count() == 0);
  return true;
}

bool MovingMaskMatchesTtfCompositors() {
  TtfFont font;
  CHECK(font.Init(kMediaFont, sizeof(kMediaFont), 32));
  constexpr auto format = PixelFormat::kArgb8888;
  Backend direct(format), strip(format);
  Fixture<20> f, s, r;
  uint32_t frame[kScreen.Area()]{}, reference[kScreen.Area()]{};
  uint32_t tiles[2][kScreen.width * kStripHeight]{};
  const auto surface = [](uint32_t* pixels, int16_t height) {
    return Surface::FromArgb8888(pixels, kScreen.width, height, kScreen.width);
  };
  Compositor a(direct, f.rasterizer, {.primary_surface = surface(frame, kScreen.height),
                                     .prev_cmd_storage = f.history, .prev_cmd_capacity = 8,
                                     .clear_color = kTransparent});
  Compositor b(strip, s.rasterizer, {.mode = RenderMode::kPartialStrip,
                                    .primary_surface = surface(tiles[0], kStripHeight),
                                    .secondary_surface = surface(tiles[1], kStripHeight),
                                    .prev_cmd_storage = s.history, .prev_cmd_capacity = 8,
                                    .clear_color = kTransparent});

  uint8_t mask_data[55 * 48]{};
  for (std::size_t i = 0; i < std::size(mask_data); ++i) {
    mask_data[i] = 32 + (i % 8) * 31;
  }
  const auto view = SurfaceView::FromAlpha8(mask_data, 55, 48, 55);
  const AlphaMaskDesc masks[] = {{view, {7, 11}}, {view, {24, 17}}, {view, {24, 17}}};
  uint32_t first[kScreen.Area()]{};
  constexpr char run[] = {'M', 'o', 'v', 'e', '!'};
  for (std::size_t i = 0; i < std::size(masks); ++i) {
    f.list.Clear();
    CHECK(f.canvas.SetAlphaMask(&masks[i]));
    CHECK(f.canvas.TextTtf(1, {8, 7}, "Mask", font, 24, kInk));
    CHECK(f.canvas.TextTtfN(2, {8, 30}, run, 4, font, 24, kInk, 0, BlendMode::kSrcOver,
                            false, {}, 3));
    const auto status = i == 2 ? RenderStatus::kIdle : RenderStatus::kOk;
    CHECK(a.RenderFrame(f.list).status == status && b.RenderFrame(f.list).status == status);
    CHECK(RenderToSurface(r.rasterizer, surface(reference, kScreen.height), f.list, kTransparent) ==
          RenderStatus::kOk);
    CHECK(direct.bytes == strip.bytes);
    CHECK(std::memcmp(direct.bytes.data(), reference, sizeof(reference)) == 0);
    if (i == 0) {
      std::copy_n(reference, std::size(reference), first);
      CHECK(std::any_of(std::begin(first), std::end(first),
                        [](uint32_t value) { return value != 0; }));
    } else {
      CHECK(!std::equal(std::begin(first), std::end(first), reference));
    }
  }
  return true;
}

#if MCUI_RENDER_VECTOR
bool ExportsGlyphPath() {
  TtfFont font;
  CHECK(font.Init(kMediaFont, sizeof(kMediaFont), 1));
  PathVerb verbs[128]{};
  PointF points[128]{};
  PathBuilder builder(verbs, std::size(verbs), points, std::size(points));
  CHECK(font.BuildGlyphPath('A', 58, builder, {5, 55}));
  CHECK(builder.View().Valid() && !builder.View().ComputeBounds().Empty());
  CHECK(font.BuildGlyphPath(0xe9, 58, builder, {48, 55}));
  Fixture<4> f;
  alignas(std::max_align_t) uint8_t scratch[48 * 1024];
  f.rasterizer.SetVectorScratch({scratch, sizeof(scratch)});
  CHECK(f.canvas.FillPath(1, builder.View(), Paint::Solid(kInk)));
  uint8_t pixels[kScreen.Area()]{};
  const auto target = Surface::FromAlpha8(pixels, kScreen.width, kScreen.height, kScreen.width);
  CHECK(RenderToSurface(f.rasterizer, target, f.list, kTransparent) == RenderStatus::kOk);
  CHECK(std::any_of(std::begin(pixels), std::end(pixels), [](auto x) { return x != 0; }));
  return true;
}
#endif

}

bool RunTests() {
  return LoadsAndMeasuresFonts() && MatchesDirectAndStrip() && SrcLeavesUncoveredPixels() &&
         PreflightFailureAndRetry() && LruAndHistoricalViews() &&
         LayoutUsesSizedRunsAndPinsEllipsis() && ArenaOwnsTtfStackText() &&
         MovingMaskMatchesTtfCompositors()
#if MCUI_RENDER_VECTOR
         && ExportsGlyphPath()
#endif
      ;
}
