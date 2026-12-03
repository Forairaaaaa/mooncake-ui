#if MCUI_RENDER_TTF

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <initializer_list>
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
constexpr uint16_t kAGlyphIndex = 1;
constexpr uint16_t kBGlyphIndex = 2;
constexpr uint16_t kCGlyphIndex = 3;

bool MatchesTtfDiag(const SoftwareRasterizer& rasterizer, const TtfPrepareDiag& expected) {
  const auto& diag = rasterizer.LastTtfDiag();
  return diag.last_failure == expected.last_failure && diag.glyph_index == expected.glyph_index &&
         diag.glyph_width == expected.glyph_width && diag.glyph_height == expected.glyph_height &&
         diag.cell_width == expected.cell_width && diag.cell_height == expected.cell_height &&
         diag.size_px_x4 == expected.size_px_x4;
}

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
    strip_comp.InvalidateAll();
    CHECK(strip_comp.RenderFrame(second.list).status == RenderStatus::kOk);
    CHECK(second.rasterizer.LastTtfScratchPeakBytes() == 0 && strip.bytes == direct.bytes);
  }
  return true;
}

bool RasterizedGlyphMatchesBaseline() {
  TtfFont font;
  CHECK(font.Init(kMediaFont, sizeof(kMediaFont), 1));
  Fixture<1> f;
  alignas(std::max_align_t) uint8_t scratch[4096]{};
  f.rasterizer.SetTtfCache(&f.cache, {scratch, sizeof(scratch)});
  CHECK(f.canvas.TextTtf(1, {4, 0}, "A", font, 20, kInk));
  CHECK(f.rasterizer.PrepareFrame(f.list, kScreen) == RenderStatus::kOk);
  CHECK(f.slots[0].occupied && f.slots[0].width == 11 && f.slots[0].height == 13);
  const auto peak = f.rasterizer.LastTtfScratchPeakBytes();
  CHECK(peak > 0);
  if constexpr (sizeof(void*) == 8 && alignof(std::max_align_t) == 8) {
    CHECK(peak == 1288);
  }
  uint64_t hash = 14695981039346656037ull;
  for (const auto pixel : f.atlas) {
    hash = (hash ^ pixel) * 1099511628211ull;
  }
  CHECK(hash == 0x49a73ed561eb5309ull);
  return true;
}

bool Rgb565TtfMatchesScalarBlend() {
  constexpr Rect kTarget{6, 6, 18, 19};
  constexpr Rect kCommandClip{10, 9, 12, 15};
  constexpr Rect kReplayClip{8, 11, 10, 13};
  constexpr int16_t kStride = 23;
  constexpr uint16_t kBackground = 0x5b7a;
  const auto expand5 = [](int channel) { return (channel << 3) | (channel >> 2); };
  const int bg_r = expand5(kBackground >> 11);
  const int bg_g = ((kBackground >> 3) & 0xfc) | ((kBackground >> 9) & 0x03);
  const int bg_b = expand5(kBackground & 31);
  const auto blend = [](int src, int dst, int alpha) {
    return (src * alpha + dst * (255 - alpha) + 127) / 255;
  };
  TtfFont font;
  CHECK(font.Init(kMediaFont, sizeof(kMediaFont), 1));
  Fixture<1> f;
  f.canvas.SetClip(kCommandClip);
  CHECK(f.canvas.TextTtf(1, {8, 7}, "A", font, 20, kInk) && f.list.Count() == 1);
  CHECK(f.rasterizer.PrepareFrame(f.list, kTarget) == RenderStatus::kOk);
  const auto* slot = f.cache.Find(1, 0, kAGlyphIndex, 80);
  CHECK(slot != nullptr && slot->pinned && slot->width == 11 && slot->height == 13);
  const auto* bitmap = f.cache.SlotPixels(0);
  auto& cmd = f.commands[0];
  const Rect visible = kTarget.Intersect(kReplayClip).Intersect(cmd.clip).Intersect(cmd.bounds);

  for (auto format : {PixelFormat::kRgb565, PixelFormat::kRgb565Swapped}) {
    const auto encode = [format](uint16_t pixel) {
      return format == PixelFormat::kRgb565 ? pixel
                                           : static_cast<uint16_t>((pixel << 8) | (pixel >> 8));
    };
    for (uint8_t alpha : {0, 121, 255}) {
      cmd.color.a = alpha;
      std::array<uint16_t, kStride * kTarget.height> pixels;
      pixels.fill(encode(kBackground));
      const Surface target{pixels.data(), kTarget.width, kTarget.height, kStride, format};
      f.rasterizer.Draw(target, {kTarget.x, kTarget.y}, kReplayClip, cmd, nullptr);
      bool has_partial = false;
      bool has_clipped = false;
      bool has_changed = false;
      for (int16_t y = 0; y < kTarget.height; ++y) {
        for (int16_t x = 0; x < kStride; ++x) {
          const Rect pixel{static_cast<int16_t>(kTarget.x + x),
                           static_cast<int16_t>(kTarget.y + y), 1, 1};
          uint16_t expected = kBackground;
          if (cmd.bounds.Contains(pixel)) {
            const int glyph_x = pixel.x - cmd.bounds.x;
            const int glyph_y = pixel.y - cmd.bounds.y;
            const int coverage = bitmap[glyph_y * f.cache.CellWidth() + glyph_x];
            if (visible.Contains(pixel)) {
              has_partial |= coverage > 0 && coverage < 255;
              const int opacity = (coverage * alpha + 127) / 255;
              const int r = blend(kInk.r, bg_r, opacity);
              const int g = blend(kInk.g, bg_g, opacity);
              const int b = blend(kInk.b, bg_b, opacity);
              expected = static_cast<uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
              has_changed |= expected != kBackground;
            } else {
              has_clipped |= coverage != 0;
            }
          }
          CHECK(pixels[y * kStride + x] == encode(expected));
        }
      }
      CHECK(has_partial && has_clipped && has_changed == (alpha != 0));
    }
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
  f.rasterizer.SetTtfOverflowPolicy(TtfOverflowPolicy::kStrictFail);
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
  CHECK(f.rasterizer.LastTtfDroppedGlyphs() == 1);
  CHECK(f.rasterizer.LastTtfDiag().last_failure == TtfFailureReason::kCacheSlotsExhausted);
  CHECK(RenderToSurface(f.rasterizer, target, f.list, kTransparent) ==
        RenderStatus::kScratchExhausted);
  CHECK(std::all_of(std::begin(pixels), std::end(pixels), [](auto x) { return x == 0xb5; }));
  f.list.Clear();
  CHECK(f.canvas.TextTtf(1, {}, "A", font, 100, kInk));
  CHECK(comp.RenderFrame(f.list).status == RenderStatus::kScratchExhausted);
  CHECK(MatchesTtfDiag(f.rasterizer, {.last_failure = TtfFailureReason::kGlyphExceedsCell,
                                     .glyph_index = kAGlyphIndex,
                                     .glyph_width = 54,
                                     .glyph_height = 61,
                                     .cell_width = 32,
                                     .cell_height = 32,
                                     .size_px_x4 = 400}));
  f.list.Clear();
  CHECK(f.canvas.TextTtf(1, {}, "B", font, 19, kInk));
  f.rasterizer.SetTtfCache(&f.cache, {f.scratch, 1});
  CHECK(comp.RenderFrame(f.list).status == RenderStatus::kScratchExhausted);
  CHECK(MatchesTtfDiag(f.rasterizer, {.last_failure = TtfFailureReason::kScratchExhausted,
                                     .glyph_index = kBGlyphIndex,
                                     .glyph_width = 10,
                                     .glyph_height = 12,
                                     .cell_width = 32,
                                     .cell_height = 32,
                                     .size_px_x4 = 76}));
  CHECK(backend.begins == 0 && backend.presents == 0);
  f.rasterizer.SetTtfCache(&f.cache, {f.scratch, sizeof(f.scratch)});
  CHECK(f.rasterizer.GetTtfOverflowPolicy() == TtfOverflowPolicy::kStrictFail);
  CHECK(f.rasterizer.LastTtfDroppedGlyphs() == 0 &&
        f.rasterizer.LastTtfScratchPeakBytes() == 0);
  CHECK(MatchesTtfDiag(f.rasterizer, {}));
  CHECK(comp.RenderFrame(f.list).status == RenderStatus::kOk);
  CHECK(backend.begins == 1 && backend.presents == 1);
  return true;
}

using AlphaFrame = std::array<uint8_t, kScreen.Area()>;

Surface AlphaTarget(AlphaFrame& pixels) {
  return Surface::FromAlpha8(pixels.data(), kScreen.width, kScreen.height, kScreen.width);
}

void SetFontU16(uint8_t* bytes, uint16_t value) {
  bytes[0] = static_cast<uint8_t>(value >> 8);
  bytes[1] = static_cast<uint8_t>(value);
}

bool ConvertsEmToPixelHeight() {
  TtfFont font;
  CHECK(font.PixelHeightForEm(16.0f) == 0.0f);
  CHECK(font.Init(kMediaFont, sizeof(kMediaFont), 1));
  CHECK(font.PixelHeightForEm(16.0f) == 19.359375f);
  for (float em : {0.0f, -1.0f, std::numeric_limits<float>::quiet_NaN(),
                   std::numeric_limits<float>::infinity()}) {
    CHECK(font.PixelHeightForEm(em) == 0.0f);
  }
  constexpr std::size_t kHeadOffset = 252;
  auto bytes = std::to_array(kMediaFont);
  SetFontU16(bytes.data() + kHeadOffset + 18, 0);
  CHECK(font.Init(bytes.data(), bytes.size(), 1) && font.PixelHeightForEm(16.0f) == 0.0f);
  return true;
}

constexpr std::size_t kLocaOffset = 1124;
constexpr std::size_t kGlyfOffset = 1344;
constexpr std::size_t kBGlyphOffset = 1398;
constexpr uint16_t kFixtureGlyphCount = 108;

bool ValidatesGlyphsLazily() {
  constexpr uint16_t kBGlyphSize = 122;
  constexpr char kText[] = "A B A";
  constexpr Point kOrigin{8, 4};
  constexpr int kSize = 20;
  auto bytes = std::to_array(kMediaFont);
  auto* glyph = bytes.data() + kBGlyphOffset;
  SetFontU16(glyph, 0);
  AlphaFrame expected{};
  {
    TtfFont font;
    Fixture<4> f;
    CHECK(font.Init(bytes.data(), bytes.size(), 1));
    CHECK(f.canvas.TextTtf(1, kOrigin, kText, font, kSize, kInk));
    CHECK(RenderToSurface(f.rasterizer, AlphaTarget(expected), f.list, kTransparent) ==
          RenderStatus::kOk);
    CHECK(std::any_of(expected.begin(), expected.end(), [](uint8_t pixel) { return pixel != 0; }));
  }

  const auto check_damaged = [&] {
    TtfFont font;
    CHECK(font.Init(bytes.data(), bytes.size(), 2));
    Fixture<4> f;
    f.rasterizer.SetTtfOverflowPolicy(TtfOverflowPolicy::kStrictFail);
    CHECK(f.canvas.TextTtf(1, kOrigin, "B", font, kSize, kInk) && f.list.Count() == 0);
    CHECK(f.canvas.TextTtf(1, kOrigin, kText, font, kSize, kInk));
    AlphaFrame pixels{};
    const auto target = AlphaTarget(pixels);
    CHECK(RenderToSurface(f.rasterizer, target, f.list, kTransparent) == RenderStatus::kOk);
    CHECK(pixels == expected && f.cache.PinnedSlots() == 1);
    CHECK(f.rasterizer.LastTtfDroppedGlyphs() == 0);

    Backend backend(PixelFormat::kAlpha8);
    Compositor comp(backend, f.rasterizer,
                    {.primary_surface = target,
                     .prev_cmd_storage = f.history,
                     .prev_cmd_capacity = std::size(f.history),
                     .clear_color = kTransparent});
    CHECK(comp.RenderFrame(f.list).status == RenderStatus::kOk);
    CHECK(backend.presents > 0 &&
          std::equal(expected.begin(), expected.end(), backend.bytes.begin()));
#if MCUI_RENDER_VECTOR
    PathVerb verbs[128]{};
    PointF points[128]{};
    PathBuilder path(verbs, std::size(verbs), points, std::size(points));
    CHECK(font.BuildGlyphPath('A', kSize, path));
    const auto saved_verbs = std::to_array(verbs);
    const auto saved_points = std::to_array(points);
    const auto previous_count = path.VerbCount();
    CHECK(!font.BuildGlyphPath('B', kSize, path));
    CHECK(path.VerbCount() == previous_count && !path.Overflowed());
    CHECK(std::equal(saved_verbs.begin(), saved_verbs.end(), verbs));
    CHECK(std::equal(saved_points.begin(), saved_points.end(), points, [](PointF a, PointF b) {
      return a.x == b.x && a.y == b.y;
    }));
#endif
    return true;
  };

  SetFontU16(glyph, 0xfffe);
  CHECK(check_damaged());

  SetFontU16(glyph, 1);
  SetFontU16(glyph + 10, 0);
  SetFontU16(glyph + 12, kBGlyphSize - 16);
  glyph[kBGlyphSize - 2] = 0x37;
  CHECK(check_damaged());

  SetFontU16(glyph, 0xffff);
  SetFontU16(glyph + 10, 2);
  SetFontU16(glyph + 12, kBGlyphIndex);
  SetFontU16(glyph + 14, 0);
  CHECK(check_damaged());
  return true;
}

class CompositeFontFixture {
 public:
  struct Component {
    uint16_t glyph_index;
    uint16_t flags = 0;
  };

  uint8_t* AddComposite(std::initializer_list<Component> components,
                        std::size_t instruction_bytes = 0) {
    auto* glyph = AppendGlyph(10 + 6 * components.size() + instruction_bytes);
    SetFontU16(glyph, 0xffff);
    auto* data = glyph + 10;
    for (auto it = components.begin(); it != components.end(); ++it, data += 6) {
      const uint16_t more = it + 1 == components.end() ? 0 : 0x20;
      SetFontU16(data, it->flags | more | 0x02);
      SetFontU16(data + 2, it->glyph_index);
    }
    return data;
  }

  void AddRectangleWithRepeatedPoints(std::size_t point_count) {
    const auto repeated_points = point_count - 4;
    const auto repeated_flag_bytes = 2 * ((repeated_points + 255) / 256);
    constexpr uint8_t kCornerFlags[] = {0x21, 0x21, 0x11, 0x21};
    constexpr int kDeltas[] = {7, 1321, -1321, 1490};
    auto* glyph = AppendGlyph(14 + std::size(kCornerFlags) + repeated_flag_bytes +
                              2 * std::size(kDeltas));
    SetFontU16(glyph, 1);
    SetFontU16(glyph + 10, static_cast<uint16_t>(point_count - 1));
    auto* data = std::copy(std::begin(kCornerFlags), std::end(kCornerFlags), glyph + 14);
    for (auto remaining = repeated_points; remaining > 0;) {
      const auto run = std::min(remaining, std::size_t{256});
      *data++ = 0x39;
      *data++ = static_cast<uint8_t>(run - 1);
      remaining -= run;
    }
    for (int delta : kDeltas) {
      SetFontU16(data, static_cast<uint16_t>(delta));
      data += 2;
    }
  }

  bool InitFont(TtfFont& font) {
    for (auto index = next_glyph_; index <= kFixtureGlyphCount; ++index) {
      SetLocation(index);
    }
    return font.Init(bytes_.data(), bytes_.size(), 2);
  }

 private:
  void SetLocation(std::size_t index) {
    SetFontU16(bytes_.data() + kLocaOffset + index * 2,
               static_cast<uint16_t>((next_offset_ - kGlyfOffset) / 2));
  }

  uint8_t* AppendGlyph(std::size_t size) {
    SetLocation(next_glyph_++);
    auto* glyph = bytes_.data() + next_offset_;
    std::fill_n(glyph, size, 0);
    std::copy_n(kMediaFont + kGlyfOffset + 2, 8, glyph + 2);
    next_offset_ += size;
    return glyph;
  }

  std::array<uint8_t, sizeof(kMediaFont)> bytes_ = std::to_array(kMediaFont);
  std::size_t next_offset_ = kBGlyphOffset;
  std::size_t next_glyph_ = kBGlyphIndex;
};

bool CheckCompositeGlyph(CompositeFontFixture& fixture, bool valid, TtfScratch scratch = {},
                         [[maybe_unused]] std::size_t path_capacity = 64) {
  constexpr char kText[] = "A B A";
  constexpr Point kOrigin{8, 4};
  constexpr int kSize = 20;
  auto blank_bytes = std::to_array(kMediaFont);
  SetFontU16(blank_bytes.data() + kBGlyphOffset, 0);
  TtfFont blank_font, font;
  CHECK(blank_font.Init(blank_bytes.data(), blank_bytes.size(), 1));
  CHECK(fixture.InitFont(font));
  Fixture<2> f;
  f.rasterizer.SetTtfOverflowPolicy(TtfOverflowPolicy::kStrictFail);
  AlphaFrame blank{}, pixels{};
  CHECK(f.canvas.TextTtf(1, kOrigin, kText, blank_font, kSize, kInk));
  CHECK(RenderToSurface(f.rasterizer, AlphaTarget(blank), f.list, kTransparent) ==
        RenderStatus::kOk);
  CHECK(std::any_of(blank.begin(), blank.end(), [](uint8_t pixel) { return pixel != 0; }));

  f.list.Clear();
  f.cache.Clear();
  if (scratch.Valid()) {
    f.rasterizer.SetTtfCache(&f.cache, scratch);
  }
  CHECK(f.canvas.TextTtf(1, kOrigin, "B", font, kSize, kInk));
  CHECK(f.list.Count() == static_cast<std::size_t>(valid));
  f.list.Clear();
  CHECK(f.canvas.TextTtf(1, kOrigin, kText, font, kSize, kInk));
  CHECK(RenderToSurface(f.rasterizer, AlphaTarget(pixels), f.list, kTransparent) ==
        RenderStatus::kOk);
  CHECK(f.cache.PinnedSlots() == (valid ? 2u : 1u));
  CHECK(f.rasterizer.LastTtfDroppedGlyphs() == 0);
  CHECK((pixels != blank) == valid);
#if MCUI_RENDER_VECTOR
  const auto verbs = std::make_unique_for_overwrite<PathVerb[]>(path_capacity);
  const auto points = std::make_unique_for_overwrite<PointF[]>(path_capacity);
  PathBuilder path(verbs.get(), path_capacity, points.get(), path_capacity);
  CHECK(font.BuildGlyphPath('B', kSize, path) == valid);
  CHECK(!path.Overflowed() && path.View().Empty() == !valid);
  CHECK(path.View().ComputeBounds().Empty() == !valid);
#endif
  return true;
}

bool ValidatesCompositeInstructionTail() {
  constexpr uint16_t kHaveInstructions = 0x0100;
  for (const auto tail_bytes : {0u, 2u, 4u}) {
    CompositeFontFixture fixture;
    auto* tail = fixture.AddComposite({{kAGlyphIndex, kHaveInstructions}, {kAGlyphIndex}},
                                      tail_bytes);
    if (tail_bytes >= 2) {
      SetFontU16(tail, 2);
    }
    CHECK(CheckCompositeGlyph(fixture, tail_bytes == 4));
  }
  return true;
}

bool ValidatesCompositeDepthBoundary() {
  constexpr int kMaxDepth = 32;
  for (const int depth : {kMaxDepth, kMaxDepth + 1}) {
    CompositeFontFixture fixture;
    for (int level = 0; level < depth; ++level) {
      const auto child = level + 1 == depth ? kAGlyphIndex
                                           : static_cast<uint16_t>(kBGlyphIndex + level + 1);
      fixture.AddComposite({{child}});
    }
    CHECK(CheckCompositeGlyph(fixture, depth == kMaxDepth));
  }
  return true;
}

bool ValidatesCompositePointBudgetBoundary() {
  constexpr std::size_t kBudget = 65'536;
  constexpr std::size_t kGlyphVisits = 1 + 3;
  constexpr auto kPointsPerRectangle = (kBudget - kGlyphVisits) / 2;
  constexpr std::size_t kScratchBytes = 4 * 1024 * 1024;
  const auto scratch = std::make_unique_for_overwrite<uint8_t[]>(kScratchBytes);
  for (const auto extra_points : {0u, 1u}) {
    CompositeFontFixture fixture;
    fixture.AddComposite({{kBGlyphIndex + 1}, {kBGlyphIndex + 2}, {0}});
    fixture.AddRectangleWithRepeatedPoints(kPointsPerRectangle);
    fixture.AddRectangleWithRepeatedPoints(kPointsPerRectangle + extra_points);
    CHECK(CheckCompositeGlyph(fixture, extra_points == 0, {scratch.get(), kScratchBytes},
                              UINT16_MAX));
  }
  return true;
}

bool SkipsOversizedAndScratchExhaustedGlyphs() {
  constexpr Rect kFill{260, 55, 12, 9};
  constexpr Point kTextOrigin{4, 4};
  constexpr Point kDroppedOrigin{120, 0};
  TtfFont font;
  CHECK(font.Init(kMediaFont, sizeof(kMediaFont), 1));
  Fixture<2> f;
  CHECK(f.rasterizer.GetTtfOverflowPolicy() == TtfOverflowPolicy::kSkipGlyph);
  AlphaFrame expected{}, pixels{};
  CHECK(f.canvas.FillRect(1, kFill, kInk));
  CHECK(f.canvas.TextTtf(2, kTextOrigin, "A", font, 20, kInk));
  CHECK(RenderToSurface(f.rasterizer, AlphaTarget(expected), f.list, kTransparent) ==
        RenderStatus::kOk);
  CHECK(expected[kFill.y * kScreen.width + kFill.x] == kInk.a);
  CHECK(std::any_of(expected.begin(), expected.begin() + kScreen.width * kFill.y,
                    [](uint8_t pixel) { return pixel != 0; }));

  f.cache.Clear();
  f.list.Clear();
  CHECK(f.canvas.FillRect(1, kFill, kInk));
  CHECK(f.canvas.TextTtf(3, kDroppedOrigin, "BB", font, 100, kInk));
  CHECK(f.canvas.TextTtf(2, kTextOrigin, "A", font, 20, kInk));
  const auto target = AlphaTarget(pixels);
  CHECK(RenderToSurface(f.rasterizer, target, f.list, kTransparent) == RenderStatus::kOk);
  CHECK(pixels == expected && f.rasterizer.LastTtfDroppedGlyphs() == 2);
  CHECK(f.cache.PinnedSlots() == 1);
  CHECK(MatchesTtfDiag(f.rasterizer, {.last_failure = TtfFailureReason::kGlyphExceedsCell,
                                     .glyph_index = kBGlyphIndex,
                                     .glyph_width = 44,
                                     .glyph_height = 61,
                                     .cell_width = 32,
                                     .cell_height = 32,
                                     .size_px_x4 = 400}));

  f.cache.Clear();
  f.list.Clear();
  CHECK(f.canvas.TextTtf(4, kTextOrigin, "BA", font, 20, kInk));
  CHECK(f.rasterizer.PrepareFrame(f.list, kScreen) == RenderStatus::kOk);
  CHECK(f.rasterizer.LastTtfDroppedGlyphs() == 0 && f.cache.PinnedSlots() == 2);
  CHECK(MatchesTtfDiag(f.rasterizer, {}));
  f.rasterizer.SetTtfCache(&f.cache, {f.scratch, 1});
  f.list.Clear();
  CHECK(f.canvas.FillRect(1, kFill, kInk));
  CHECK(f.canvas.TextTtf(3, kDroppedOrigin, "CC", font, 20, kInk));
  CHECK(f.canvas.TextTtf(2, kTextOrigin, "A", font, 20, kInk));
  CHECK(RenderToSurface(f.rasterizer, target, f.list, kTransparent) == RenderStatus::kOk);
  CHECK(pixels == expected && f.rasterizer.LastTtfDroppedGlyphs() == 2);
  CHECK(f.rasterizer.LastTtfDiag().last_failure == TtfFailureReason::kScratchExhausted);
  CHECK(f.cache.EvictionCount() == 1 && f.cache.UsedSlots() == 1 && f.cache.PinnedSlots() == 1);
  CHECK(!f.slots[0].occupied && !f.slots[0].pinned);

  f.rasterizer.SetTtfCache(nullptr, {f.scratch, sizeof(f.scratch)});
  CHECK(f.rasterizer.LastTtfDroppedGlyphs() == 0 && MatchesTtfDiag(f.rasterizer, {}));
  constexpr TtfPrepareDiag kMissing{.last_failure = TtfFailureReason::kMissingCacheOrScratch,
                                    .size_px_x4 = 80};
  CHECK(f.rasterizer.PrepareFrame(f.list, kScreen) == RenderStatus::kScratchExhausted);
  CHECK(MatchesTtfDiag(f.rasterizer, kMissing));
  TtfGlyphSlot unused_slot{};
  TtfGlyphCache invalid_cache(&unused_slot, 1, f.atlas, 1, 3, 5);
  f.rasterizer.SetTtfCache(&invalid_cache, {f.scratch, sizeof(f.scratch)});
  CHECK(f.rasterizer.PrepareFrame(f.list, kScreen) == RenderStatus::kScratchExhausted);
  CHECK(MatchesTtfDiag(f.rasterizer, kMissing));
  f.rasterizer.SetTtfCache(&f.cache, {});
  CHECK(f.rasterizer.PrepareFrame(f.list, kScreen) == RenderStatus::kScratchExhausted);
  CHECK(MatchesTtfDiag(f.rasterizer, {.last_failure = TtfFailureReason::kMissingCacheOrScratch,
                                     .cell_width = 32,
                                     .cell_height = 32,
                                     .size_px_x4 = 80}));
  CHECK(f.cache.PinnedSlots() == 1);
  f.rasterizer.SetTtfCache(&f.cache, {f.scratch, sizeof(f.scratch)});
  f.commands[1].payload.ttf_text.size_px_x4 = 0;
  CHECK(f.rasterizer.PrepareFrame(f.list, kScreen) == RenderStatus::kScratchExhausted);
  CHECK(MatchesTtfDiag(f.rasterizer, {.last_failure = TtfFailureReason::kInvalidCommand,
                                     .cell_width = 32,
                                     .cell_height = 32}));
  CHECK(f.rasterizer.LastTtfDroppedGlyphs() == 0);
  return true;
}

bool SkipsPinnedCacheOverflowAndRepaintsOnInvalidation() {
  constexpr Rect kFill{260, 55, 12, 9};
  constexpr Point kFirst{4, 4};
  constexpr Point kSecond{120, 4};
  TtfFont font;
  CHECK(font.Init(kMediaFont, sizeof(kMediaFont), 1));
  Fixture<1> f, reference;
  Backend backend(PixelFormat::kAlpha8);
  AlphaFrame pixels{}, expected{};
  Compositor comp(backend, f.rasterizer,
                  {.primary_surface = AlphaTarget(pixels),
                   .prev_cmd_storage = f.history,
                   .prev_cmd_capacity = std::size(f.history),
                   .clear_color = kTransparent});
  CHECK(f.canvas.FillRect(1, kFill, kInk));
  CHECK(f.canvas.TextTtf(2, kFirst, "A", font, 20, kInk));
  CHECK(f.canvas.TextTtf(3, kSecond, "BB", font, 20, kInk));
  CHECK(reference.canvas.FillRect(1, kFill, kInk));
  CHECK(reference.canvas.TextTtf(2, kFirst, "A", font, 20, kInk));
  CHECK(RenderToSurface(reference.rasterizer, AlphaTarget(expected), reference.list,
                        kTransparent) == RenderStatus::kOk);
  CHECK(comp.RenderFrame(f.list).status == RenderStatus::kOk);
  CHECK(pixels == expected && f.rasterizer.LastTtfDroppedGlyphs() == 2);
  CHECK(f.cache.PinnedSlots() == 1);
  CHECK(MatchesTtfDiag(f.rasterizer, {.last_failure = TtfFailureReason::kCacheSlotsExhausted,
                                     .glyph_index = kBGlyphIndex,
                                     .glyph_width = 10,
                                     .glyph_height = 13,
                                     .cell_width = 32,
                                     .cell_height = 32,
                                     .size_px_x4 = 80}));

  f.list.Clear();
  CHECK(f.canvas.FillRect(1, kFill, kInk));
  CHECK(f.canvas.TextTtf(3, kSecond, "BB", font, 20, kInk));
  const auto second_frame = comp.RenderFrame(f.list);
  CHECK(second_frame.status == RenderStatus::kOk && !second_frame.full_frame);
  CHECK(f.rasterizer.LastTtfDroppedGlyphs() == 0);
  CHECK(MatchesTtfDiag(f.rasterizer, {}));
  CHECK(f.cache.PinnedSlots() == 1);
  const auto second_bounds = f.list.Data()[1].bounds;
  for (int y = second_bounds.y; y < second_bounds.Bottom(); ++y) {
    const auto row = pixels.begin() + y * kScreen.width;
    CHECK(std::all_of(row + second_bounds.x, row + second_bounds.Right(),
                      [](uint8_t pixel) { return pixel == 0; }));
  }
  comp.Invalidate(second_bounds);
  CHECK(comp.RenderFrame(f.list).status == RenderStatus::kOk);
  CHECK(RenderToSurface(reference.rasterizer, AlphaTarget(expected), f.list, kTransparent) ==
        RenderStatus::kOk);
  CHECK(pixels == expected && std::equal(expected.begin(), expected.end(), backend.bytes.begin()));
  return true;
}

bool HandlesWideGlyphScanlineScratchExhaustion() {
  constexpr uint16_t kCellSize = 512;
  constexpr int kNarrowGlyphSizePx = 119;
  constexpr int kWideGlyphSizePx = 512;
  constexpr Point kWideOrigin{4, -100};
  constexpr Rect kFill{280, 60, 20, 10};
  TtfFont font;
  CHECK(font.Init(kMediaFont, sizeof(kMediaFont), 1));
  Fixture<1> f;
  TtfGlyphSlot slot{};
  uint8_t atlas[std::size_t{kCellSize} * kCellSize]{};
  alignas(std::max_align_t) uint8_t scratch[16 * 1024]{};
  TtfGlyphCache cache(&slot, 1, atlas, sizeof(atlas), kCellSize, kCellSize);
  f.rasterizer.SetTtfCache(&cache, {scratch, sizeof(scratch)});

  CHECK(f.canvas.TextTtf(1, {}, "A", font, kNarrowGlyphSizePx, kInk));
  CHECK(f.rasterizer.PrepareFrame(f.list, kScreen) == RenderStatus::kOk);
  CHECK(slot.occupied && slot.pinned && slot.width == 64);
  const auto tight_size = f.rasterizer.LastTtfScratchPeakBytes();
  CHECK(tight_size > 0);

  f.list.Clear();
  CHECK(f.canvas.FillRect(1, kFill, kInk));
  CHECK(f.canvas.TextTtf(2, kWideOrigin, "A", font, kWideGlyphSizePx, kInk));
  CHECK(f.rasterizer.PrepareFrame(f.list, kScreen) == RenderStatus::kOk);
  CHECK(slot.occupied && slot.pinned && slot.width > 64);
  const auto scanline_bytes = (std::size_t{slot.width} * 2 + 1) * sizeof(float);
  CHECK(tight_size < scanline_bytes);
  CHECK(f.rasterizer.LastTtfScratchPeakBytes() > scanline_bytes);

  for (const auto policy : {TtfOverflowPolicy::kSkipGlyph, TtfOverflowPolicy::kStrictFail}) {
    cache.Clear();
    f.rasterizer.SetTtfCache(&cache, {scratch, tight_size});
    f.rasterizer.SetTtfOverflowPolicy(policy);
    AlphaFrame pixels;
    pixels.fill(0xb5);
    const auto status = RenderToSurface(f.rasterizer, AlphaTarget(pixels), f.list, kTransparent);
    const auto failed_peak = f.rasterizer.LastTtfScratchPeakBytes();
    CHECK(failed_peak > 0 && failed_peak < tight_size);
    CHECK(f.rasterizer.LastTtfDroppedGlyphs() == 1);
    CHECK(cache.UsedSlots() == 0 && cache.PinnedSlots() == 0 && cache.EvictionCount() == 0);
    CHECK(!slot.occupied && !slot.pinned);
    if (policy == TtfOverflowPolicy::kSkipGlyph) {
      CHECK(status == RenderStatus::kOk);
      AlphaFrame expected{};
      for (int y = kFill.y; y < kFill.Bottom(); ++y) {
        std::fill_n(expected.begin() + y * kScreen.width + kFill.x, kFill.width, kInk.a);
      }
      CHECK(pixels == expected);
    } else {
      CHECK(status == RenderStatus::kScratchExhausted);
      CHECK(std::all_of(pixels.begin(), pixels.end(), [](uint8_t pixel) { return pixel == 0xb5; }));
    }
  }
  f.rasterizer.SetTtfCache(&cache, {scratch, sizeof(scratch)});
  CHECK(f.rasterizer.PrepareFrame(f.list, kScreen) == RenderStatus::kOk);
  CHECK(f.rasterizer.LastTtfDroppedGlyphs() == 0);
  CHECK(cache.UsedSlots() == 1 && cache.PinnedSlots() == 1 && cache.EvictionCount() == 0);
  CHECK(slot.occupied && slot.pinned && slot.width > 64);
  return true;
}

bool PinsLaterVisibleHitBeforeEvictingForMiss() {
  constexpr Rect kViewport{0, 0, 160, kScreen.height};
  TtfFont font;
  CHECK(font.Init(kMediaFont, sizeof(kMediaFont), 17, 1));
  Fixture<2> f;
  f.rasterizer.SetTtfOverflowPolicy(TtfOverflowPolicy::kStrictFail);

  CHECK(f.canvas.TextTtf(1, {}, "A", font, 20, kInk));
  CHECK(f.rasterizer.PrepareFrame(f.list, kViewport) == RenderStatus::kOk);
  f.list.Clear();
  CHECK(f.canvas.TextTtf(2, {}, "B", font, 20, kInk));
  CHECK(f.rasterizer.PrepareFrame(f.list, kViewport) == RenderStatus::kOk);
  CHECK(f.cache.Find(17, 1, kAGlyphIndex, 80) == &f.slots[0]);
  CHECK(f.cache.Find(17, 1, kBGlyphIndex, 80) == &f.slots[1]);
  CHECK(f.slots[0].last_used_frame < f.slots[1].last_used_frame);
  const uint8_t sentinel = static_cast<uint8_t>(f.atlas[0] ^ 0xff);
  f.atlas[0] = sentinel;

  f.list.Clear();
  CHECK(f.canvas.TextTtf(3, {}, "C", font, 20, kInk));
  CHECK(f.canvas.TextTtf(1, {30, 0}, "A", font, 20, kInk));
  CHECK(f.canvas.TextTtf(2, {200, 0}, "B", font, 20, kInk));
  CHECK(f.list.Count() == 3);
  CHECK(f.rasterizer.PrepareFrame(f.list, kViewport) == RenderStatus::kOk);
  CHECK(f.cache.Find(17, 1, kAGlyphIndex, 80) == &f.slots[0]);
  CHECK(f.cache.Find(17, 1, kCGlyphIndex, 80) == &f.slots[1]);
  CHECK(f.cache.Find(17, 1, kBGlyphIndex, 80) == nullptr);
  CHECK(f.slots[0].last_used_frame == f.slots[1].last_used_frame);
  CHECK(f.atlas[0] == sentinel);
  CHECK(f.cache.EvictionCount() == 1 && f.cache.PinnedSlots() == 2);
  CHECK(f.rasterizer.LastTtfDroppedGlyphs() == 0 && MatchesTtfDiag(f.rasterizer, {}));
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
  f.rasterizer.SetTtfOverflowPolicy(TtfOverflowPolicy::kStrictFail);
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
  return LoadsAndMeasuresFonts() && ConvertsEmToPixelHeight() && MatchesDirectAndStrip() &&
         RasterizedGlyphMatchesBaseline() && Rgb565TtfMatchesScalarBlend() &&
         SrcLeavesUncoveredPixels() &&
         PreflightFailureAndRetry() && ValidatesGlyphsLazily() &&
         ValidatesCompositeInstructionTail() && ValidatesCompositeDepthBoundary() &&
         ValidatesCompositePointBudgetBoundary() &&
         SkipsOversizedAndScratchExhaustedGlyphs() &&
         SkipsPinnedCacheOverflowAndRepaintsOnInvalidation() &&
         HandlesWideGlyphScanlineScratchExhaustion() &&
         PinsLaterVisibleHitBeforeEvictingForMiss() && LruAndHistoricalViews() &&
         LayoutUsesSizedRunsAndPinsEllipsis() && ArenaOwnsTtfStackText() &&
         MovingMaskMatchesTtfCompositors()
#if MCUI_RENDER_VECTOR
         && ExportsGlyphPath()
#endif
      ;
}

#endif
