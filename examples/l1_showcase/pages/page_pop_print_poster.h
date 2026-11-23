#pragma once

#include "../showcase_assets.h"

namespace mcui::showcase {

class PopPrintPoster final : public Scene {
 public:
  PopPrintPoster() : Scene(kPageIds[1], "The Overprint") {}

  bool Enter(IAllocator& alloc, SoftwareRasterizer& raster, const ShowcaseViewport& view) override {
    if (!Scene::Enter(alloc, raster, view) ||
        letters_.CreateFromSvg(alloc, kInkOutline) != RenderStatus::kOk ||
        wheel_.Create(alloc, 40, 48) != RenderStatus::kOk) {
      return false;
    }
    PointF teeth[32];
    for (int i = 0; i < 32; ++i) {
      teeth[i] = Polar({}, i % 2 == 0 ? 171 : 114, i * kTau / 32);
    }
    const float w = LogicalWidth(view);
    plates_ = {{{-154, -14},
                {140, -14},
                {140, 88},
                {-154, 88},
                {0, 9},
                {w, 36},
                {w, 56},
                {0, 32},
                {0, 197},
                {w, 164},
                {w, 179},
                {0, 229}}};
    const float em = view.round() ? 9 : 10;
    constexpr auto kFontViewport = ShowcaseViewport{};
    const float size = FontSize(kFontViewport, em);
    if (tag_.Create(alloc, 320, 600) != RenderStatus::kOk) return false;
    constexpr char kTag[] = "THE OVERPRINT";
    const float step = em * .60f + 1.1f;
    for (std::size_t i = 0; i < sizeof(kTag) - 1; ++i) {
      if (kTag[i] == ' ') continue;
      const char glyph[]{kTag[i], 0};
      const float x = 6 + step * i + (em * .60f - Width(glyph, size, true)) / 2;
      if (!semibold_.BuildGlyphPath(kTag[i], size, tag_.Builder(), {x, 13})) return false;
    }
    return wheel_.Builder().AddPolygon(teeth, std::size(teeth)) &&
           wheel_.Builder().AddCircle(0, 0, 28);
  }

  void Exit() override {
    tag_.Destroy();
    wheel_.Destroy();
    letters_.Destroy();
  }

  bool RecordFrame(DisplayList& list, FrameArena&, uint32_t frame,
                   const ShowcaseViewport& view) override {
    Canvas c(list, view.bounds());
    const bool round = view.round();
    const float w = LogicalWidth(view);
    const float phase = std::sin(frame * kTau / 12 + .21f);
    const float fit = round ? std::min(1.0f, w / 240) : std::min(1.0f, w / 320);
    const float ox = round ? (w - 240 * fit) * .5f : 0;
    bool ok = c.Clear(1, Hex(0xf4e760));
    ok &= c.PushTransform(PixelScale(view));
    const float sy = round ? fit : 1;
    const auto composition =
        Compose(Matrix2D::Translate(ox, 120 * (1 - sy)), Matrix2D::Scale(fit, sy));
    ok &= Plates(c, view, composition, phase);
    ok &= Lettering(c, round, composition, phase);
    const auto grain = Paint::Pattern(&kGrainPattern);
    ok &= Background(c, 12, grain, false);
    const PointF tag = round ? PointF{55, 163} : PointF{22, 189};
    const auto label =
        Compose(composition, Compose(Matrix2D::Translate(tag.x, tag.y), Matrix2D::Rotate(-.105f)));
    ok &= c.FillPath(13, kUnitRect, Paint::Solid(kKey), FillRule::kNonZero,
                     Compose(label, Matrix2D::Scale(round ? 133 : 182, 19)));
    ok &= c.FillPath(24, tag_.View(), Paint::Solid(Hex(0xfff385)), FillRule::kNonZero, label);
    ok &= Marks(c, round, composition);
    ok &= c.PopTransform();

    if (!round) {
      ok &= Tracked(c, view, 44, {299 * fit, 213}, "INK NO. 4", 7, .6f, kKey, 1);
    }
    return ok;
  }

  bool AssertPixels(const VerifyFrame& f) override {
    const auto p = Pixel(f.view, {LogicalWidth(f.view) / 2, 16 / f.view.scale});
    const Span above = f.view.RowSpan(p.y - 1);
    const Span below = f.view.RowSpan(p.y);
    if (p.x < above.x_min || p.x >= above.x_max || p.x < below.x_min || p.x >= below.x_max) {
      return true;
    }
    return f.frame != 0 || (f.WasPresented(At(p.x, p.y - 1)) && f.WasPresented(p));
  }

 private:
  inline static constexpr char kInkOutline[] =
      "M 0 0 H 29 V 19 H 23 V 76 H 29 V 96 H 0 V 76 H 6 V 19 H 0 Z "
      "M 35 0 H 55 L 75 49 V 0 H 93 V 96 H 73 L 53 47 V 96 H 35 Z "
      "M 100 0 H 120 V 37 L 144 0 H 168 L 137 45 L 172 96 H 145 L 120 59 V 96 H 100 Z";
  inline static constexpr Color kKey = Hex(0x281d42);

  bool Plates(Canvas& c, const ShowcaseViewport& view, const Matrix2D& composition,
              float phase) const {
    const auto wheel = Compose(
        composition,
        Compose(Matrix2D::Translate(view.round() ? 123 : 185, 116), Matrix2D::Rotate(-.12f)));
    const auto dots =
        Compose(wheel, Compose(Matrix2D::Translate(-33 + 3 * phase, 10), Matrix2D::Rotate(.23f)));
    bool ok = c.FillPath(2, wheel_.View(), Paint::Solid(Hex(0xf46d9c)), FillRule::kEvenOdd, wheel,
                         0, BlendMode::kMultiply);
    ok &= c.PushTransform(dots);
    ok &= Disk(c, 3, {44, -26}, 77, 77, Paint::Solid(Hex(0x70c8ef)), BlendMode::kMultiply);
    const auto* points = plates_.data();
    ok &= c.FillPath(4, {kRectVerbs, points, 5, 4}, Paint::Pattern(&kDotPattern),
                     FillRule::kNonZero, Matrix2D::Identity(), 0, BlendMode::kMultiply);
    ok &= c.PopTransform();
    ok &= c.FillPath(5, {kRectVerbs, points + 4, 5, 4}, Paint::Solid(Hex(0xf68e59)),
                     FillRule::kNonZero, Matrix2D::Identity(), 0, BlendMode::kMultiply);
    ok &= c.FillPath(6, {kRectVerbs, points + 8, 5, 4}, Paint::Solid(Hex(0xef799e)),
                     FillRule::kNonZero, Matrix2D::Identity(), 0, BlendMode::kMultiply);
    return ok;
  }

  bool Lettering(Canvas& c, bool round, const Matrix2D& composition, float phase) const {
    const auto position = Matrix2D::Translate(round ? 44 : 39, round ? 73 : 59);
    const auto proportions = Matrix2D::Scale(round ? .86f : 1.36f, round ? 1.04f : 1.23f);
    const auto ink =
        Compose(composition, Compose(position, Compose(Matrix2D::Rotate(-.11f), proportions)));
    const auto blue = Compose(ink, Matrix2D::Translate(5 + 1.3f * phase, 8));
    const auto pink = Compose(ink, Matrix2D::Translate(3, 4));
    constexpr StrokeStyle kStroke{.width = 4.5f, .join = LineJoin::kRound};
    const auto glyphs = letters_.View();
    const auto border = Paint::Solid(kKey);
    return c.FillPath(7, glyphs, Paint::Solid(Hex(0x4967bf)), FillRule::kNonZero, blue, 0,
                      BlendMode::kMultiply) &&
           c.FillPath(8, glyphs, Paint::Solid(Hex(0xf388ad)), FillRule::kNonZero, pink) &&
           c.StrokePath(9, glyphs, border, kStroke, pink) &&
           c.StrokePath(10, glyphs, border, kStroke, ink) &&
           c.FillPath(11, glyphs, Paint::Solid(Hex(0xfcf691)), FillRule::kNonZero, ink);
  }

  static bool Marks(Canvas& c, bool round, const Matrix2D& composition) {
    constexpr PointF kRect[]{{31, 53}, {282, 184}, {285, 66}};
    constexpr PointF kRound[]{{72, 56}, {170, 190}};
    const PointF* marks = round ? kRound : kRect;
    bool ok = c.PushTransform(composition);
    for (int i = 0; i < (round ? 2 : 3); ++i) {
      const auto [x, y] = marks[i];
      const auto ring = Compose(Matrix2D::Translate(x, y), Matrix2D::Scale(5, 5));
      ok &= c.StrokePath(14 + i * 3, kUnitCircle, Paint::Solid(kKey), {.width = .15f}, ring);
      ok &= Hairline(c, 15 + i * 3, {x - 8, y}, {x + 8, y}, .6f, kKey);
      ok &= Hairline(c, 16 + i * 3, {x, y - 8}, {x, y + 8}, .6f, kKey);
    }
    if (!round) ok &= Hairline(c, 23, {253, 198}, {299, 198}, .9f, kKey);
    return c.PopTransform() && ok;
  }

  std::array<PointF, 12> plates_{};
  OwnedPath letters_;
  OwnedPath tag_;
  OwnedPath wheel_;
};

}  // namespace mcui::showcase
