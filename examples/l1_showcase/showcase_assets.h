#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>
#include <initializer_list>

#include "../shared/media_ttf.h"
#include "mooncake_ui/render/canvas.h"
#include "showcase_backend.h"
#include "showcase_ttf.h"

namespace mcui::showcase {

inline constexpr Color kGround = Color::FromHex(0x101010);
inline constexpr Color kInk = Color::FromHex(0x202721);
inline constexpr Color kAmber = Color::FromHex(0xe0b78e);
inline constexpr float kPi = 3.14159265358979323846f;
inline constexpr float kTau = 2 * kPi;

constexpr uint16_t FontU16(std::size_t offset) {
  return (uint16_t{examples::kMediaFont[offset]} << 8) | examples::kMediaFont[offset + 1];
}

constexpr uint32_t FontU32(std::size_t offset) {
  return (uint32_t{FontU16(offset)} << 16) | FontU16(offset + 2);
}

constexpr std::size_t FontTable(uint32_t tag) {
  for (std::size_t i = 0; i < FontU16(4); ++i) {
    const std::size_t entry = 12 + i * 16;
    if (FontU32(entry) == tag) {
      return FontU32(entry + 8);
    }
  }
  return 0;
}

inline Size MediaFontCell(float quantized_size) {
  constexpr auto kHead = FontTable(0x68656164);
  constexpr auto kHhea = FontTable(0x68686561);
  constexpr auto kLoca = FontTable(0x6c6f6361);
  constexpr auto kGlyf = FontTable(0x676c7966);
  constexpr auto kMaxp = FontTable(0x6d617870);
  static_assert(kHead != 0 && kHhea != 0 && kLoca != 0 && kGlyf != 0 && kMaxp != 0);
  constexpr int kAscent = static_cast<int16_t>(FontU16(kHhea + 4));
  constexpr int kDescent = static_cast<int16_t>(FontU16(kHhea + 6));
  constexpr bool kLongOffsets = FontU16(kHead + 50) == 1;
  const auto offset = [](std::size_t glyph) {
    return kLongOffsets ? FontU32(kLoca + glyph * 4) : FontU16(kLoca + glyph * 2) * 2u;
  };
  const float scale = quantized_size / (kAscent - kDescent);
  const auto bound = [scale](std::size_t at) { return static_cast<int16_t>(FontU16(at)) * scale; };
  int width = 1;
  int height = 1;
  for (std::size_t i = 0; i < FontU16(kMaxp + 4); ++i) {
    if (offset(i) == offset(i + 1)) {
      continue;
    }
    const auto glyph = kGlyf + offset(i);
    width = std::max(width,
                     static_cast<int>(std::ceil(bound(glyph + 6)) - std::floor(bound(glyph + 2))));
    height = std::max(
        height, static_cast<int>(std::ceil(-bound(glyph + 4)) - std::floor(-bound(glyph + 8))));
  }
  return {Coord(width), Coord(height)};
}

constexpr Rect Box(int x, int y, int w, int h) { return {Coord(x), Coord(y), Coord(w), Coord(h)}; }

constexpr Point At(int x, int y) { return {Coord(x), Coord(y)}; }
inline Point Pixel(const ShowcaseViewport& view, PointF p) {
  return At(std::lround(p.x * view.scale), std::lround(p.y * view.scale));
}

inline PointF Polar(PointF center, float radius, float angle) {
  return {center.x + radius * std::cos(angle), center.y + radius * std::sin(angle)};
}

inline Matrix2D Compose(const Matrix2D& outer, const Matrix2D& inner) {
  return Matrix2D::Multiply(outer, inner);
}

inline Matrix2D PixelScale(const ShowcaseViewport& view) {
  return Matrix2D::Scale(view.scale, view.scale);
}

inline float LogicalWidth(const ShowcaseViewport& view) { return view.width / view.scale; }

inline float FontSize(const ShowcaseViewport& view, float em) {
  constexpr auto kHead = FontTable(0x68656164);
  constexpr auto kHhea = FontTable(0x68686561);
  constexpr float kLinePerEm =
      (static_cast<int16_t>(FontU16(kHhea + 4)) - static_cast<int16_t>(FontU16(kHhea + 6))) /
      static_cast<float>(FontU16(kHead + 18));
  return std::round(em * view.scale * kLinePerEm * 4) / 4;
}

inline float WeatherTtfSize(const ShowcaseViewport& view) {
  return FontSize(view, view.round() ? 21 : 32);
}

inline std::size_t StripEffectsBytes(const ShowcaseViewport& view) {
  const std::size_t halo_tile = kStripRows + 2 * std::lround(18 * view.scale);
  return std::max<std::size_t>(22000 + std::max(0, view.height - 240) * 64,
                               6 * halo_tile * halo_tile);
}

inline Paint Linear(FrameArena& arena, PointF from, PointF to,
                    std::initializer_list<GradientStop> stops) {
  auto* gradient = arena.Alloc<LinearGradient>();
  if (gradient == nullptr) return {};
  *gradient = {.p0 = from, .p1 = to, .stop_count = static_cast<uint8_t>(stops.size())};
  std::copy(stops.begin(), stops.end(), gradient->stops);
  return Paint::Linear(gradient);
}

inline Paint Radial(FrameArena& arena, PointF center, float radius,
                    std::initializer_list<GradientStop> stops) {
  auto* gradient = arena.Alloc<RadialGradient>();
  if (gradient == nullptr) return {};
  *gradient = {
      .center = center, .radius = radius, .stop_count = static_cast<uint8_t>(stops.size())};
  std::copy(stops.begin(), stops.end(), gradient->stops);
  return Paint::Radial(gradient);
}

constexpr Color Hex(uint32_t rgb, uint8_t alpha = 255) { return Color::FromHex(rgb, alpha); }

inline constexpr PathVerb kRectVerbs[]{PathVerb::kMoveTo, PathVerb::kLineTo, PathVerb::kLineTo,
                                       PathVerb::kLineTo, PathVerb::kClose};
inline constexpr PointF kUnitRectPoints[]{{0, 0}, {1, 0}, {1, 1}, {0, 1}};
inline constexpr PathView kUnitRect{kRectVerbs, kUnitRectPoints, 5, 4};
inline constexpr PathVerb kSegmentVerbs[]{PathVerb::kMoveTo, PathVerb::kLineTo};
inline constexpr PointF kUnitSegmentPoints[]{{0, 0}, {1, 0}};
inline constexpr PathView kUnitSegment{kSegmentVerbs, kUnitSegmentPoints, 2, 2};

inline bool Hairline(Canvas& canvas, uint32_t id, PointF from, PointF to, float width,
                     Color color) {
  const PointF d{to.x - from.x, to.y - from.y};
  const float length = std::hypot(d.x, d.y);
  if (length == 0) return true;
  const Matrix2D matrix{d.x, d.y, -d.y / length, d.x / length, from.x, from.y};
  return canvas.StrokePath(id, kUnitSegment, Paint::Solid(color), {width}, matrix);
}

inline constexpr PathVerb kCircleVerbs[]{PathVerb::kMoveTo,  PathVerb::kCubicTo, PathVerb::kCubicTo,
                                         PathVerb::kCubicTo, PathVerb::kCubicTo, PathVerb::kClose};
inline constexpr float kBezierCircle = 0.55228475f;
inline constexpr PointF kCirclePoints[]{{1, 0},  {1, kBezierCircle},   {kBezierCircle, 1},
                                        {0, 1},  {-kBezierCircle, 1},  {-1, kBezierCircle},
                                        {-1, 0}, {-1, -kBezierCircle}, {-kBezierCircle, -1},
                                        {0, -1}, {kBezierCircle, -1},  {1, -kBezierCircle},
                                        {1, 0}};
inline constexpr PathView kUnitCircle{kCircleVerbs, kCirclePoints, 6, 13};

inline bool Disk(Canvas& canvas, uint32_t id, PointF center, float rx, float ry, const Paint& paint,
                 BlendMode blend = BlendMode::kSrcOver, bool dither = false) {
  return canvas.FillPath(id, kUnitCircle, paint, FillRule::kNonZero,
                         Compose(Matrix2D::Translate(center.x, center.y), Matrix2D::Scale(rx, ry)),
                         0, blend, 255, dither);
}

consteval std::array<uint32_t, 64> HalftoneTile() {
  std::array<uint32_t, 64> dots{};
  for (int y = 0; y < 8; ++y) {
    for (int x = 0; x < 8; ++x) {
      int hits = 0;
      for (int sy = 0; sy < 4; ++sy) {
        for (int sx = 0; sx < 4; ++sx) {
          const float px = x + (sx + .5f) / 4;
          const float py = y + (sy + .5f) / 4;
          for (const float center : {2.0f, 6.0f}) {
            const float dx = px - center, dy = py - center;
            hits += dx * dx + dy * dy <= 1.18f * 1.18f;
          }
        }
      }
      dots[y * 8 + x] =
          Hex(0x654079, static_cast<uint8_t>((hits * 171 + 8) / 16)).ToPremulArgb8888();
    }
  }
  return dots;
}

consteval std::array<uint32_t, 112 * 112> PaperGrain() {
  std::array<uint32_t, 112 * 112> tile{};
  uint32_t state = 12;
  for (auto& texel : tile) {
    state = state * 1664525 + 1013904223;
    const uint32_t rgb = state < .52 * 4294967296.0 ? 0x121212 : 0xfcfcfc;
    state = state * 1664525 + 1013904223;
    const auto alpha = static_cast<uint8_t>((((uint64_t{state} * 100) >> 32) * 37 + 50) / 100);
    texel = Hex(rgb, alpha).ToPremulArgb8888();
  }
  return tile;
}

inline constexpr auto kDots = HalftoneTile();
inline constexpr auto kGrain = PaperGrain();
inline const SurfacePattern kDotPattern{
    SurfaceView::FromArgb8888(kDots.data(), 8, 8, 8), {}, TileMode::kRepeat, TileMode::kRepeat};
inline const SurfacePattern kGrainPattern{SurfaceView::FromArgb8888(kGrain.data(), 112, 112, 112),
                                          {},
                                          TileMode::kRepeat,
                                          TileMode::kRepeat};

struct VerifyFrame {
  const ShowcaseViewport& view;
  const ShowcaseBackend& strip;
  const DisplayList& list;
  const FrameStats& stats;
  uint32_t frame;

  uint16_t Pixel(Point p) const { return strip.pixels()[p.y * view.width + p.x]; }
  bool WasPresented(Point p) const {
    const Rect cell{p.x, p.y, 1, 1};
    for (std::size_t i = 0; i < strip.rect_count(); ++i) {
      if (strip.rects()[i].Contains(cell)) {
        return true;
      }
    }
    return false;
  }
};

class Scene : public IShowcasePage {
 public:
  Scene(const char* id, const char* title) : id_(id), title_(title) {}

  const char* Id() const override { return id_; }
  const char* Title() const override { return title_; }
  bool Enter(IAllocator&, SoftwareRasterizer&, const ShowcaseViewport& view) override {
    const float w = LogicalWidth(view);
    background_ = {{{0, 0}, {w, 0}, {w, 240}, {0, 240}}};
    return font_.Init(examples::kMediaFont, sizeof(examples::kMediaFont), 1) &&
           semibold_.Init(kShowcaseSemibold, sizeof(kShowcaseSemibold), 2);
  }
  void Exit() override {}
  virtual bool ResetPlayback() { return true; }
  virtual bool AssertPixels(const VerifyFrame&) { return true; }
  virtual bool AssertMotion(const VerifyFrame&) { return true; }

 protected:
  bool Background(Canvas& canvas, uint32_t id, const Paint& paint, bool dither = true) const {
    return paint.type != PaintType::kSolid &&
           canvas.FillPath(id, {kRectVerbs, background_.data(), 5, 4}, paint, FillRule::kNonZero,
                           {}, 0, BlendMode::kSrcOver, 255, dither);
  }

  int Width(const char* text, float size, bool semibold = false) const {
    return (semibold ? semibold_ : font_).MeasureTextWidth(text, size);
  }
  bool Label(Canvas& canvas, uint32_t id, Point baseline, const char* value, float size,
             Color color, bool semibold = false) const {
    const auto& font = semibold ? semibold_ : font_;
    baseline.y -= font.Metrics(size).ascent;
    return canvas.TextTtf(id, baseline, value, font, size, color);
  }

  bool Tracked(Canvas& canvas, const ShowcaseViewport& view, uint32_t id, PointF baseline,
               const char* value, float em, float tracking, Color color, float align = 0) const {
    const auto size = FontSize(view, em);
    const float step = (em * .60f + tracking) * view.scale;
    const std::size_t count = std::strlen(value);
    const float origin = baseline.x * view.scale - (step * count - tracking * view.scale) * align;
    const int y = Pixel(view, baseline).y - semibold_.Metrics(size).ascent;
    bool ok = true;
    for (std::size_t i = 0; i < count; ++i) {
      if (value[i] == ' ') continue;
      const int center = std::lround(origin + step * i + (step - tracking * view.scale) * .5f);
      char glyph[]{value[i], '\0'};
      ok &= canvas.TextTtfN(id + i, At(center - Width(glyph, size, true) / 2, y), value + i, 1,
                            semibold_, size, color);
    }
    return ok;
  }

  TtfFont font_;
  TtfFont semibold_;

 private:
  const char* id_;
  const char* title_;
  std::array<PointF, 4> background_{};
};

}  // namespace mcui::showcase
