#pragma once

#include "../showcase_assets.h"

namespace mcui::showcase {

class FrostedWeather final : public Scene {
 public:
  FrostedWeather() : Scene(kPageIds[2], "Chicago") {}

  bool Enter(IAllocator& alloc, SoftwareRasterizer& raster, const ShowcaseViewport& view) override {
    if (!Scene::Enter(alloc, raster, view)) return false;
    const auto [left, top, width, height, radius, fit] = Layout(view);
    if (tint_.Create(alloc, 12, 24) != RenderStatus::kOk ||
        !tint_.Builder().AddRoundRect(left, top, width, height, radius, radius) ||
        cloud_base_.Create(alloc, 12, 24) != RenderStatus::kOk ||
        !cloud_base_.Builder().AddRoundRect(2, -7, 23, 9, 4.5f, 4.5f)) {
      return false;
    }
    const Point start = Pixel(view, {left, top});
    const Point end = Pixel(view, {left + width, top + height});
    card_ = Box(start.x, start.y, end.x - start.x, end.y - start.y);
    glass_ = {
        .blur = {.radius = static_cast<uint16_t>(std::max(1L, std::lround(18 * fit * view.scale))),
                 .noise_amplitude = 2,
                 .noise_seed = 817},
        .card = card_,
        .radius = radius * view.scale,
        .spare = {}};
    // The compositor reserves its tile planes. The rounded callback borrows a separate
    // blur workspace when that leaves too little room for the horizontal color plane.
    const auto bytes = StripEffectsBytes(view) / 4 * 3;
    if (blur_scratch_.Init(alloc, bytes, 8) != RenderStatus::kOk) return false;
    glass_.spare = {blur_scratch_.AllocRaw(bytes, 8), bytes};
    return true;
  }

  void Exit() override {
    tint_.Destroy();
    cloud_base_.Destroy();
    blur_scratch_.Release();
  }

  bool RecordFrame(DisplayList& list, FrameArena& arena, uint32_t frame,
                   const ShowcaseViewport& view) override {
    Canvas c(list, view.bounds());
    const auto card = Layout(view);
    const float w = LogicalWidth(view);
    const float t = frame / 11.0f;
    const float halo_x =
        (view.round() ? w / 2 : w * 151 / 320) + 26 * card.fit * (t * t * (3 - 2 * t));
    const float halo_y = card.top - 4 * card.fit;
    const Point halo_end = Pixel(view, {0, card.top});
    bool ok = c.PushTransform(PixelScale(view));
    ok &= Sky(c, arena, w);
    ok &= c.PopTransform();
    ok &= c.PushClip(Box(0, 0, view.width, halo_end.y));
    ok &= c.PushTransform(PixelScale(view));
    const auto halo =
        Radial(arena, {}, 1,
               {{0, Hex(0xe5e8aa, 0x99)}, {.46f, Hex(0xb9ce80, 0x5d)}, {1, Hex(0xb9ce80, 0)}});
    ok &= halo.type == PaintType::kRadialGradient;
    ok &= Disk(c, 10, {halo_x, halo_y}, 30.4f * card.fit, 10.4f * card.fit, halo,
               BlendMode::kScreen, true);
    ok &= c.PopTransform();
    ok &= c.PopClip();
    ok &= c.CustomPixelPass(11, card_, BlurGlass, &glass_, glass_.blur.radius);
    ok &= c.PushTransform(PixelScale(view));
    const auto tint = Linear(arena, {card.left, card.top}, {card.left + card.width, card.top},
                             {{0, Hex(0x141e18, 0xc4)},
                              {view.round() ? .91f : .81f, Hex(0x141d17, 0xbd)},
                              {1, Hex(0x141d17, 0x84)}});
    ok &= tint.type == PaintType::kLinearGradient &&
          c.FillPath(12, tint_.View(), tint, FillRule::kNonZero, {}, 0, BlendMode::kSrcOver, 255,
                     true);
    ok &= c.PopTransform();
    ok &= Typography(c, arena, view, card);
    return ok;
  }

  bool AssertPixels(const VerifyFrame& f) override {
    const auto card = Layout(f.view);
    const float w = LogicalWidth(f.view);
    const float x = f.view.round() ? w / 2 : w * 151 / 320;
    const Point edge = Pixel(f.view, {x, card.top});
    uint64_t hash = kFnvBasis;
    for (int y = edge.y; y < edge.y + 2; ++y) {
      for (int px = edge.x - 4; px <= edge.x + 4; ++px) {
        HashBytes(hash, f.Pixel(At(px, y)), 2);
      }
    }
    if (f.frame == 0) first_edge_hash_ = hash;
    return f.frame != 11 || hash != first_edge_hash_;
  }

  bool AssertMotion(const VerifyFrame& f) override {
    return f.frame == 0 ||
           (!f.stats.full_frame && f.stats.dirty_pixels < f.view.visible_pixels / 3);
  }

 private:
  struct Card {
    float left;
    float top;
    float width;
    float height;
    float radius;
    float fit;
  };

  static Card Layout(const ShowcaseViewport& view) {
    const float w = LogicalWidth(view);
    const bool round = view.round();
    const float fit = std::min(1.0f, w / (round ? 240 : 320));
    const float left = (round ? 40 : 16) * fit;
    const float top = round ? 120 - 82 * fit : 13;
    return {left, top, w - 2 * left, 240 - 2 * top, (round ? 21 : 25) * fit, fit};
  }

  bool Sky(Canvas& c, FrameArena& arena, float w) const {
    bool ok = Background(c, 1,
                         Linear(arena, {0, 0}, {w * .34f, 240},
                                {{0, Hex(0x829960)},
                                 {.32f, Hex(0x69834e)},
                                 {.64f, Hex(0x3d6447)},
                                 {1, Hex(0x708752)}}));
    struct Light {
      float x, y, rx, ry;
      uint32_t center, fade;
    };
    constexpr Light kLights[]{
        {.53f, 5, .41f, 104, 0xcece99, 0xafb27c},  {.98f, 41, .25f, 133, 0x244b37, 0x49663e},
        {.11f, 125, .23f, 61, 0xa7b96a, 0x899f59}, {.32f, 161, .22f, 91, 0x28543e, 0x3e6445},
        {.68f, 147, .25f, 90, 0xa4a87a, 0x808e64}, {.91f, 205, .24f, 78, 0xd5cda8, 0xa9b179},
        {.44f, 237, .16f, 42, 0x94ae73, 0x7f9b67},
    };
    uint32_t id = 2;
    for (const auto& light : kLights) {
      const auto paint =
          Radial(arena, {}, 1,
                 {{0, Hex(light.center)}, {.48f, Hex(light.fade, 0xa6)}, {1, Hex(light.fade, 0)}});
      ok &= paint.type == PaintType::kRadialGradient;
      ok &= Disk(c, id++, {light.x * w, light.y}, light.rx * w, light.ry, paint,
                 BlendMode::kSrcOver, true);
    }
    return ok;
  }

  struct Glass {
    StackBlurPassParams blur;
    Rect card;
    float radius;
    EffectsScratch spare;
  };

  static uint16_t BlendCoverage(uint16_t background, uint16_t effect, unsigned alpha) {
    const auto mix = [alpha](unsigned a, unsigned b) {
      return (a * (255 - alpha) + b * alpha + 127) / 255;
    };
    return static_cast<uint16_t>((mix(background >> 11, effect >> 11) << 11) |
                                 (mix((background >> 5) & 63, (effect >> 5) & 63) << 5) |
                                 mix(background & 31, effect & 31));
  }

  static RenderStatus BlurGlass(const PixelPassContext& ctx) {
    const auto& glass = *static_cast<const Glass*>(ctx.user_data);
    auto blur = ctx;
    blur.user_data = &glass.blur;
    const auto bytes = StackBlurScratchBytes(ctx.input_rect.width, ctx.input_rect.height,
                                             glass.blur.radius, ctx.input.format);
    if (glass.spare.size_bytes >= bytes) blur.scratch = glass.spare;
    const auto status = EffectsPassStackBlur(blur);
    if (ctx.validate_only || status != RenderStatus::kOk) return status;

    const float r = glass.radius;
    const auto& card = glass.card;
    for (int y = ctx.output_rect.y; y < ctx.output_rect.Bottom(); ++y) {
      const float dy = std::max(card.y + r - y - .5f, y + .5f - (card.Bottom() - r));
      if (dy <= 0) continue;
      auto* out = ctx.output.RowPtr(Coord(y - ctx.output_rect.y));
      const auto* src =
          reinterpret_cast<const uint16_t*>(ctx.input.RowBytes(Coord(y - ctx.input_rect.y)));
      for (int x = ctx.output_rect.x; x < ctx.output_rect.Right(); ++x) {
        const float dx = std::max(card.x + r - x - .5f, x + .5f - (card.Right() - r));
        if (dx <= 0) continue;
        const auto alpha =
            static_cast<unsigned>(255 * std::clamp(r + .5f - std::hypot(dx, dy), 0.0f, 1.0f));
        auto& pixel = out[x - ctx.output_rect.x];
        pixel = BlendCoverage(src[x - ctx.input_rect.x], pixel, alpha);
      }
    }
    return RenderStatus::kOk;
  }

  bool Typography(Canvas& c, FrameArena& arena, const ShowcaseViewport& view,
                  const Card& card) const {
    constexpr Color kWhite = Hex(0xfaf7ff), kMuted = Hex(0xaca7bb);
    const bool round = view.round();
    const float size = (round ? 21 : 32) * card.fit;
    const float leading = (round ? 24 : 34) * card.fit;
    const float x = card.left + (round ? 16 : 22) * card.fit;
    const float y = card.top + (round ? 37 : 48) * card.fit;
    const float sunny_y = y + 3 * leading + (round ? 8 : 11) * card.fit;
    const float px = FontSize(view, size);
    const auto line = [&](uint32_t id, float start, float baseline, const char* first,
                          Color first_color, const char* second, Color second_color) {
      auto origin = Pixel(view, {start, baseline});
      const bool a = Label(c, id, origin, first, px, first_color, first_color.r == kWhite.r);
      origin.x +=
          Width(first, px, first_color.r == kWhite.r) + std::lround(size * view.scale * .32f);
      return a && Label(c, id + 1, origin, second, px, second_color, second_color.r == kWhite.r);
    };
    bool ok = line(20, x, y, "28°C", kWhite, "now", kMuted);
    ok &= line(22, x, y + leading, "in", kMuted, "Chicago", kWhite);
    ok &= line(24, x, y + 2 * leading, "feels", kMuted, "38°C", kWhite);
    ok &= Icon(c, arena, view, x + (round ? 1 : 2) * card.fit, sunny_y,
               (round ? .65f : .94f) * card.fit);
    ok &= line(26, x + (round ? 25 : 36) * card.fit, sunny_y, "sunny", kWhite, "next", kMuted);
    ok &= Label(c, 28, Pixel(view, {x, sunny_y + leading}), "4 hours", px, kMuted);
    return ok;
  }

  bool Icon(Canvas& c, FrameArena& arena, const ShowcaseViewport& view, float x, float y,
            float scale) const {
    const auto position = Matrix2D::Translate(x, y - 3 * scale);
    bool ok = c.PushTransform(
        Compose(PixelScale(view), Compose(position, Matrix2D::Scale(scale, scale))));
    ok &= Disk(c, 30, {20, -13}, 8, 8, Paint::Solid(Hex(0xffda52)));
    const auto cloud_lobe = [&](uint32_t id, PointF center, float r) {
      const auto color = Linear(arena, {0, (-14 - center.y) / r}, {0, (1 - center.y) / r},
                                {{0, Hex(0xf1f6ff)}, {1, Hex(0xbecbe0)}});
      return color.type == PaintType::kLinearGradient && Disk(c, id, center, r, r, color);
    };
    ok &= cloud_lobe(31, {7, -6}, 5);
    ok &= cloud_lobe(32, {13, -9}, 7);
    ok &= cloud_lobe(33, {20, -5}, 5);
    const auto cloud = Linear(arena, {0, -14}, {0, 1}, {{0, Hex(0xf1f6ff)}, {1, Hex(0xbecbe0)}});
    ok &= cloud.type == PaintType::kLinearGradient && c.FillPath(34, cloud_base_.View(), cloud);
    return c.PopTransform() && ok;
  }

  Rect card_{};
  Glass glass_{};
  OwnedPath tint_;
  OwnedPath cloud_base_;
  FrameArena blur_scratch_;
  uint64_t first_edge_hash_ = 0;
};

}  // namespace mcui::showcase
