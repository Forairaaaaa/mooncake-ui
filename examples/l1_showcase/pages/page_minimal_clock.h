#pragma once

#include "../showcase_assets.h"

namespace mcui::showcase {

class MinimalClock final : public Scene {
 public:
  MinimalClock() : Scene(kPageIds[0], "Meridian") {}

  bool Enter(IAllocator& alloc, SoftwareRasterizer& raster, const ShowcaseViewport& view) override {
    if (!Scene::Enter(alloc, raster, view)) return false;
    const auto face = Layout(view);
    second_ = {{{-17 * face.dial_fit, 0}, {face.radius * .76f, 0}}};
    if (!face.has_panel) return true;
    if (digits_.Create(alloc, 240, 192) != RenderStatus::kOk) return false;
    constexpr const char* kDigits[][5]{{"010", "110", "010", "010", "111"},
                                       {"111", "101", "101", "101", "111"},
                                       {"0", "1", "0", "1", "0"},
                                       {"111", "101", "101", "101", "111"},
                                       {"111", "101", "111", "101", "111"}};
    float x = 0;
    for (const auto& digit : kDigits) {
      const int width = std::strlen(digit[0]);
      for (int y = 0; y < 5; ++y) {
        for (int col = 0; col < width; ++col) {
          if (digit[y][col] == '1' &&
              !digits_.Builder().AddRect(x + col * 3.58f, y * 3.58f, 3.35f, 3.35f)) {
            return false;
          }
        }
      }
      x += (width + 1) * 3.58f;
    }
    return true;
  }

  void Exit() override { digits_.Destroy(); }

  bool RecordFrame(DisplayList& list, FrameArena& arena, uint32_t frame,
                   const ShowcaseViewport& view) override {
    Canvas c(list, view.bounds());
    const auto face = Layout(view);
    const auto [x, y] = face.center;
    const float r = face.radius, dial_fit = face.dial_fit;
    bool ok = c.PushTransform(PixelScale(view));
    ok &= Background(c, 1,
                     Linear(arena, {0, 0}, {205, 240},
                            {{0, Hex(0xdfe3dc)}, {.5f, Hex(0xcdd2cb)}, {1, Hex(0xb8c0bb)}}));
    ok &= Disk(c, 2, face.center, r + dial_fit, r + dial_fit, Paint::Solid(Hex(0x929e98)));
    const auto bezel = MetalBezel(arena, r, dial_fit);
    const float inner = r - 4 * dial_fit;
    const auto dial = Radial(arena, {-13 * dial_fit / inner, -25 * dial_fit / inner},
                             (r + 40 * dial_fit) / inner, {{0, Hex(0xf3f4ed)}, {1, Hex(0xd9ded5)}});
    ok &= bezel.type == PaintType::kLinearGradient && dial.type == PaintType::kRadialGradient;
    ok &= Disk(c, 3, face.center, r - .7f * dial_fit, r - .7f * dial_fit, bezel,
               BlendMode::kSrcOver, true);
    ok &= Disk(c, 4, face.center, inner, inner, dial, BlendMode::kSrcOver, true);
    ok &= c.PopTransform();
    ok &= c.Arc(5, Pixel(view, face.center), Pixel(view, {r - 6 * dial_fit, 0}).x,
                std::max<int16_t>(1, Pixel(view, {.6f * dial_fit, 0}).x), 0, 3600, Hex(0x929c93));
    ok &= c.PushTransform(PixelScale(view));
    for (int tick = 0; tick < 60; ++tick) {
      const bool major = tick % 5 == 0;
      const float angle = tick * kTau / 60 - kPi / 2;
      ok &= Hairline(c, 10 + tick, Polar(face.center, r - 10 * dial_fit, angle),
                     Polar(face.center, r - (major ? 20 : 14) * dial_fit, angle),
                     (major ? 1.5f : .75f) * dial_fit, major ? kInk : Hex(0x677469));
    }
    ok &= Hairline(c, 70, {x - 19 * dial_fit, y + 37 * dial_fit},
                   {x + 19 * dial_fit, y + 37 * dial_fit}, .8f * dial_fit, Hex(0xa7af9f));
    const float unit = face.fit;
    if (!view.round() && face.has_panel) {
      ok &= Hairline(c, 77, {219 * unit, 29}, {219 * unit, 210}, .8f, Hex(0x86948a));
      ok &= Hairline(c, 78, {237 * unit, 142}, {297 * unit, 142}, .8f, Hex(0x86948a));
    }
    ok &= c.PopTransform();
    ok &= Hands(c, view, face);
    ok &= c.PushTransform(PixelScale(view));
    const float sec = (32 + frame * .25f) * kTau / 60 - kPi / 2;
    ok &= c.StrokePath(75, {kSegmentVerbs, second_.data(), 2, 2}, Paint::Solid(kRed),
                       {.width = 1.3f * dial_fit, .miter_limit = 1, .cap = LineCap::kRound},
                       Compose(Matrix2D::Translate(x, y), Matrix2D::Rotate(sec)));
    ok &= Disk(c, 79, face.center, 4.3f * dial_fit, 4.3f * dial_fit, Paint::Solid(kInk));
    ok &= Disk(c, 80, face.center, 2.1f * dial_fit, 2.1f * dial_fit, Paint::Solid(kMetal));
    if (!view.round() && face.has_panel) {
      ok &= Disk(c, 81, {241 * unit, 187}, 3, 3, Paint::Solid(kRed));
    }
    ok &= c.PopTransform();
    ok &= Labels(c, view, face);
    if (face.has_panel) ok &= Panel(c, view, face);
    ok &= Probes(c, arena, view, face, frame);
    return ok;
  }

  bool AssertPixels(const VerifyFrame& f) override {
    const auto face = Layout(f.view);
    const Point cap = Pixel(f.view, face.center);
    const Point probe = Probe(f.view, face);
    return f.Pixel(cap) == kHighlight.ToRgb565() &&
           f.Pixel(At(cap.x - 1, cap.y)) == kMetal.ToRgb565() &&
           f.Pixel(probe) == kInk.ToRgb565() && (f.frame != 5 || f.stats.culled_cmds > 0);
  }

  bool AssertMotion(const VerifyFrame& f) override {
    return f.frame == 0 ||
           (!f.stats.full_frame && f.stats.dirty_pixels < f.view.visible_pixels / 5 &&
            !f.WasPresented(
                Pixel(f.view, {Layout(f.view).center.x, 120 - 50 * Layout(f.view).dial_fit})));
  }

 private:
  struct Face {
    PointF center;
    float radius;
    float fit;
    float dial_fit;
    bool has_panel;
  };

  static Face Layout(const ShowcaseViewport& view) {
    const float w = LogicalWidth(view);
    if (view.round()) {
      const float fit = std::min(w / 240, 1.0f);
      return {{w / 2, 120}, 115 * fit, 1, fit, false};
    }
    if (w < 200) {
      const float fit = std::min(w / 205, 1.0f);
      return {{w / 2, 120}, 91 * fit, 1, fit, false};
    }
    const float fit = std::min(w / 320, 1.0f);
    return {{111 * fit, 120}, 91 * fit, fit, fit, true};
  }

  static Paint MetalBezel(FrameArena& arena, float radius, float fit) {
    const float edge = 80 * fit / (radius - .7f * fit);
    return Linear(
        arena, {-edge, -edge}, {edge, edge},
        {{0, Hex(0xf9fbf5)}, {.47f, Hex(0x979f96)}, {.54f, Hex(0xf4f5ee)}, {1, Hex(0xa4aba3)}});
  }

  static constexpr float kHour = 10.29f * kTau / 12 - kPi / 2;
  static constexpr Color kRed = Hex(0xb33124);
  static constexpr Color kMetal = Hex(0xd7d8d2);
  static constexpr Color kHighlight = Hex(0xe1e3dc);

  static bool Hands(Canvas& c, const ShowcaseViewport& view, const Face& face) {
    constexpr float kMinute = 8 * kTau / 60 - kPi / 2;
    const auto center = face.center;
    const PointF shadow{center.x, center.y + face.dial_fit};
    const float h = face.radius * .47f, m = face.radius * .68f;
    const auto line = [&](uint32_t id, PointF from, PointF to, float width, Color color) {
      return c.Line(id, Pixel(view, from), Pixel(view, to),
                    Pixel(view, {width * face.dial_fit, 0}).x, color);
    };
    return line(71, shadow, Polar(shadow, h, kHour), 6, Hex(0x111c17, 0x58)) &&
           line(72, center, Polar(center, h, kHour), 5.3f, kInk) &&
           line(73, shadow, Polar(shadow, m, kMinute), 4.7f, Hex(0x111c17, 0x43)) &&
           line(74, center, Polar(center, m, kMinute), 4, kInk);
  }

  bool Labels(Canvas& c, const ShowcaseViewport& view, const Face& face) const {
    const auto [x, y] = face.center;
    const float fit = face.dial_fit;
    const float vertical = (view.round() ? 77 : 58) * fit;
    const float horizontal = (view.round() ? 75 : 56) * fit;
    const float size = FontSize(view, (view.round() ? 14 : 12) * fit);
    const auto center = [&](uint32_t id, PointF p, const char* label, float px, Color color) {
      Point baseline = Pixel(view, p);
      baseline.x -= Width(label, px, true) / 2;
      return Label(c, id, baseline, label, px, color, true);
    };
    return center(82, {x, y - vertical + 5}, "12", size, kInk) &&
           center(83, {x + horizontal, y + 5}, "3", size, kInk) &&
           center(84, {x, y + vertical + 5}, "6", size, kInk) &&
           center(85, {x - horizontal, y + 5}, "9", size, kInk) &&
           Tracked(c, view, 86, {x, y - 37 * fit}, "MERIDIAN", 8 * fit, .85f * fit, kInk, 0.5f) &&
           Tracked(c, view, 94, {x, y + 52 * fit}, "QUARTZ", 7 * fit, .7f * fit, Hex(0x435045),
                   0.5f);
  }

  bool Panel(Canvas& c, const ShowcaseViewport& view, const Face& face) const {
    const float fit = face.fit;
    const auto top = Pixel(view, {233 * fit, 75});
    const auto end = Pixel(view, {304 * fit, 112});
    bool ok =
        c.RoundRect(100, Box(top.x, top.y, end.x - top.x, end.y - top.y), Pixel(view, {4, 0}).x,
                    Hex(0xaebaae), std::max<int16_t>(1, Pixel(view, {1, 0}).x), Hex(0x8a9b8d));
    ok &= c.FillPath(101, digits_.View(), Paint::Solid(kInk), FillRule::kNonZero,
                     Compose(PixelScale(view),
                             Compose(Matrix2D::Translate(240 * fit, 86), Matrix2D::Scale(fit, 1))));
    ok &= Tracked(c, view, 102, {237 * fit, 62}, "LOCAL", 8, 1.1f, Hex(0x35483d));
    ok &= Tracked(c, view, 113, {237 * fit, 163}, "UTC +01", 10, 0, kInk);
    ok &= Tracked(c, view, 120, {250 * fit, 190}, "RUN", 8, 0, Hex(0x394a3f));
    return ok;
  }

  static Point Probe(const ShowcaseViewport& view, const Face& face) {
    const Point p = Pixel(view, {face.center.x, face.center.y - face.radius + 14 * face.dial_fit});
    return At(p.x & ~1, p.y & ~1);
  }

  static bool Probes(Canvas& c, FrameArena& arena, const ShowcaseViewport& view, const Face& face,
                     uint32_t frame) {
    const Point p = Probe(view, face);
    const auto bounds = Box(p.x, p.y, 2, 2);
    // The top index contains a 2 × 2 registration patch outside the second hand’s damage.
    bool ok = true;
    if (frame >= 5) ok &= c.FillRect(112, bounds, kMetal);
    ok &= c.FillRect(109, bounds, frame == 5 ? kRed : kHighlight);
    if (frame < 5) ok &= c.FillRect(112, bounds, kMetal);
    ok &= c.FillRect(110, bounds, kInk);
    auto* mask = arena.Alloc<AlphaMaskDesc>();
    if (mask == nullptr) return false;
    const Point cap = Pixel(view, face.center);
    static constexpr uint8_t kCoverage[]{0, 255};
    *mask = {SurfaceView::FromAlpha8(kCoverage, 2, 1, 2), At(cap.x - 1, cap.y)};
    ok &= c.SetAlphaMask(mask) && c.FillRect(111, Box(cap.x - 1, cap.y, 2, 1), kHighlight);
    c.ClearAlphaMask();
    return ok;
  }

  std::array<PointF, 2> second_{};
  OwnedPath digits_;
};

}  // namespace mcui::showcase
