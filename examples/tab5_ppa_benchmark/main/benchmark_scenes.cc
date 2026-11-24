#include "benchmark_scenes.h"

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "esp_heap_caps.h"

#include "../../shared/studio_fonts.h"

namespace tab5 {
namespace {

using namespace mcui::render;

constexpr Color kCanvas = Color::FromHex(0x101925);
constexpr Color kInk = Color::FromHex(0xe8eff5);
constexpr StackBlurPassParams kBlur{.radius = 6};

int16_t Coord(unsigned value) { return static_cast<int16_t>(value); }

void Seed(const Surface& surface, unsigned bias) {
  for (int y = 0; y < surface.height; ++y) {
    auto* row = surface.RowPtr(y);
    for (int x = 0; x < surface.width; ++x) {
      const unsigned r = (x / 12 + y / 36 + bias) & 31;
      const unsigned g = (x / 18 + y / 11 + bias * 2) & 63;
      const unsigned b = (x / 16 + y / 20 + bias * 3) & 31;
      row[x] = static_cast<uint16_t>((r << 11) | (g << 5) | b);
    }
  }
}

Matrix2D RotateAt(int degrees, int x, int y, int width, int height) {
  switch (degrees) {
    case 90:
      return {0, -1, 1, 0, static_cast<float>(x), static_cast<float>(y + width)};
    case 180:
      return {-1, 0, 0, -1, static_cast<float>(x + width), static_cast<float>(y + height)};
    case 270:
      return {0, 1, -1, 0, static_cast<float>(x + height), static_cast<float>(y)};
    default:
      return Matrix2D::Translate(x, y);
  }
}

bool FillHeavy(Canvas& canvas, unsigned frame) {
  const auto dx = Coord((frame % 21) * 9);
  return canvas.FillRect(2, {static_cast<int16_t>(56 + dx), 76, 620, 310},
                         Color::FromHex(0xe13b29)) &&
         canvas.FillRect(3, {390, 130, 620, 320}, Color::FromHex(0x31c35a)) &&
         canvas.FillRect(4, {640, 350, 555, 270}, Color::FromHex(0x295bdf)) &&
         canvas.FillRect(5, {201, 373, 290, 147}, Color::FromHex(0xc27f35)) &&
         canvas.FillRect(6, {1207, Coord(652 + frame % 7), 73, 62}, Color::FromHex(0x8b63d5)) &&
         canvas.FillRect(7, {Coord(1025 + (frame % 15) * 3), 24, 7, 145},
                         Color::FromHex(0xe3c580)) &&
         canvas.RoundRect(8, {84, 495, 238, 94}, 16, Color::FromHex(0x293f52)) &&
         canvas.Text(9, {108, 528}, "Fill", kStudioTitleFont, kInk);
}

bool BlitBlend(Canvas& canvas, const Assets& assets, unsigned frame) {
  const auto& bg = assets.background.surface;
  const auto& card = assets.card.surface;
  const auto fg = SurfaceView::FromSurface(card);
  const auto& alpha = assets.alpha.surface;
  constexpr uint8_t kOpacities[] = {1, 127, 128, 254};
  if (!canvas.Blit(2, {70, 105}, bg.pixels, bg.width, bg.height, bg.stride_px) ||
      !canvas.BlitSurface(3, fg, {Coord(84 + (frame % 19) * 11), 445})) {
    return false;
  }
  for (unsigned i = 0; i < std::size(kOpacities); ++i) {
    const auto block = SurfaceView::FromSurface(card.SubSurface({32, 27, 132, 121}));
    if (!canvas.BlitTransform(
            4 + i, block,
            Matrix2D::Translate(760 + (i % 2) * 170 + (frame % 9) * 7, 119 + (i / 2) * 166),
            SampleMode::kNearest, 0, BlendMode::kSrcOver, kOpacities[i])) {
      return false;
    }
  }
  Color tint = Color::FromHex(0x70b4e8);
  if (!canvas.AlphaMask(8, {754, Coord(487 + (frame % 9) * 4)}, alpha.BytesData(), alpha.width,
                        alpha.height, alpha.EffectiveStrideBytes(), 8, tint)) {
    return false;
  }
  tint.a = 128;
  return canvas.AlphaMask(9, {989, Coord(491 + (frame % 11) * 4)}, alpha.BytesData(), alpha.width,
                          alpha.height, alpha.EffectiveStrideBytes(), 8, tint);
}

bool SrmTransform(Canvas& canvas, const Assets& assets, PpaPolicy policy, unsigned frame) {
  const auto sub = assets.card.surface.SubSurface({23, 19, 164, 103});
  const auto card = SurfaceView::FromSurface(sub);
  const int motion = (frame % 18) * 5;
  if (!canvas.PushClip({58, 85, 240, 175}) ||
      !canvas.BlitTransform(2, card, RotateAt(90, 55 + motion, 67, sub.width, sub.height),
                            SampleMode::kNearest) ||
      !canvas.PopClip() ||
      !canvas.BlitTransform(3, card, RotateAt(180, 314 + motion, 130, sub.width, sub.height),
                            SampleMode::kNearest) ||
      !canvas.BlitTransform(4, card, RotateAt(270, 593 + motion, 83, sub.width, sub.height),
                            SampleMode::kNearest)) {
    return false;
  }
  if (policy == PpaPolicy::kStrictExact) {
    return true;
  }
  constexpr int kScaleSteps[] = {8, 12, 16, 17, 24};
  const auto square = SurfaceView::FromSurface(assets.square.surface);
  for (unsigned i = 0; i < std::size(kScaleSteps); ++i) {
    const float scale = kScaleSteps[i] / 16.0f;
    const float x = i < 4 ? 20 + i * 184 + motion : 888;
    const float y = i < 4 ? 399 : 311 + (frame % 5) * 5;
    auto matrix = Matrix2D::Scale(scale, scale);
    matrix.tx = x;
    matrix.ty = y;
    if (!canvas.BlitTransform(5 + i, square, matrix, SampleMode::kBilinear, 0, BlendMode::kSrcOver,
                              255, false, {}, EdgeMode::kClamp)) {
      return false;
    }
  }
  return true;
}

bool MixedUiEffects(Canvas& canvas, const Assets& assets, unsigned frame) {
  const auto& bg = assets.background.surface;
  const auto& card = assets.card.surface;
  const auto sub = SurfaceView::FromSurface(card.SubSurface({11, 17, 116, 138}));
  return canvas.FillRect(2, {209, 93, 876, 539}, Color::FromHex(0x384b65)) &&
         canvas.Blit(3, {320, 180}, bg.pixels, bg.width, bg.height, bg.stride_px) &&
         canvas.CustomPixelPass(4, kBlurArea, EffectsPassStackBlur, &kBlur, 6) &&
         canvas.RoundRect(5, {316, 209, 302, 116}, 17, Color::FromHex(0x1c2b3c)) &&
         canvas.Text(6, {340, 248}, "Stack blur", kStudioTitleFont, kInk) &&
         canvas.BlitSurface(7, sub, {Coord(16 + (frame % 12) * 6), 430}) &&
         canvas.FillRect(8, {29, Coord(650 + frame % 7), 17, 61}, Color::FromHex(0x39a7b4));
}

SelfCheck Check(const char* name, bool result, const char* reason) {
  return {name, result ? "PASS" : "FAIL", result ? nullptr : reason};
}

bool Equal(const Surface& actual, const Surface& expected) {
  if (actual.width != expected.width || actual.height != expected.height) {
    return false;
  }
  for (int y = 0; y < actual.height; ++y) {
    if (std::memcmp(actual.RowPtr(y), expected.RowPtr(y), actual.width * sizeof(uint16_t)) != 0) {
      return false;
    }
  }
  return true;
}

DrawCmd ImageCmd(const Surface& src, const Matrix2D& matrix, Rect final_rect,
                 uint8_t opacity = 255) {
  DrawCmd cmd{};
  cmd.type = CmdType::kBlitSurface;
  cmd.bounds = final_rect;
  cmd.clip = final_rect;
  cmd.payload.blit_surface = {SurfaceView::FromSurface(src), matrix, SampleMode::kNearest, opacity,
                              EdgeMode::kClamp};
  return cmd;
}

bool NoBorrows(const PpaRasterizer& rasterizer, const Surface& surface) {
  const auto* slot = rasterizer.Inspect(surface.BytesData());
  return slot != nullptr && slot->owner == Owner::kCpu && slot->read_borrows == 0 &&
         slot->write_borrows == 0 && !slot->needs_m2c;
}

struct PassProbe {
  unsigned calls = 0;
  Rect work{};
};

RenderStatus ProbePass(const PixelPassContext& ctx) {
  if (!ctx.validate_only) {
    auto& probe = *static_cast<PassProbe*>(const_cast<void*>(ctx.user_data));
    ++probe.calls;
    probe.work = ctx.input_rect;
    for (int y = 0; y < ctx.output.height; ++y) {
      std::fill_n(ctx.output.RowPtr(y), ctx.output.width, Color::FromHex(0x31a5c2).ToRgb565());
    }
  }
  return RenderStatus::kOk;
}

}

Buffer::~Buffer() { heap_caps_free(surface.BytesData()); }

bool Buffer::Allocate(CacheAlignment alignment, int16_t width, int16_t height, PixelFormat format,
                      int16_t stride_px, std::size_t guard_bytes) {
  const int16_t stride = stride_px == 0 ? width : stride_px;
  const auto bpp = BytesPerPixel(format);
  const std::size_t line = alignment.valid() ? alignment.psram : 16;
  std::size_t raw = 0;
  if (!CheckedMulSize(stride * bpp, height, raw) || !CheckedAddSize(raw, guard_bytes, raw)) {
    return false;
  }
  size = raw;
  if (alignment.valid()) {
    if (!CheckedAddSize(raw, line - 1, size)) {
      return false;
    }
    size &= ~(line - 1);
  }
  void* ptr = heap_caps_aligned_alloc(line, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (ptr == nullptr) {
    return false;
  }
  surface = Surface::FromBytes(ptr, width, height, stride * bpp, format);
  return surface.Valid();
}

bool Buffer::Register(PpaRasterizer& rasterizer, bool writable) const {
  return rasterizer.Register({.alloc_base = surface.BytesData(),
                              .alloc_bytes = size,
                              .format = surface.format,
                              .parent_width = surface.width,
                              .parent_height = surface.height,
                              .parent_stride_bytes = surface.EffectiveStrideBytes(),
                              .writable = writable});
}

bool Assets::Init(CacheAlignment alignment) {
  if (!background.Allocate(alignment, 640, 360) || !card.Allocate(alignment, 320, 240) ||
      !square.Allocate(alignment, 128, 128) ||
      !alpha.Allocate(alignment, 128, 128, PixelFormat::kAlpha8)) {
    return false;
  }
  Seed(background.surface, 2);
  Seed(card.surface, 6);
  const auto& smooth = square.surface;
  for (int y = 0; y < smooth.height; ++y) {
    auto* row = smooth.RowPtr(y);
    for (int x = 0; x < smooth.width; ++x) {
      row[x] = static_cast<uint16_t>(((x / 9) << 11) | (((x + y) / 9) << 5) | (y / 9));
    }
  }
  constexpr uint8_t kAlpha[] = {0, 1, 127, 128, 254, 255};
  for (int y = 0; y < alpha.surface.height; ++y) {
    auto* row = alpha.surface.RowAlpha8(y);
    for (int x = 0; x < alpha.surface.width; ++x) {
      row[x] = kAlpha[(x / 16 + y / 24) % std::size(kAlpha)];
    }
  }
  return true;
}

bool Assets::Register(PpaRasterizer& rasterizer) const {
  return background.Register(rasterizer, false) && card.Register(rasterizer, false) &&
         square.Register(rasterizer, false) && alpha.Register(rasterizer, false);
}

void Difference::Compare(const Surface& actual, const Surface& reference, int frame,
                         unsigned limit) {
  for (int y = 0; y < actual.height; ++y) {
    const auto* a = actual.RowPtr(y);
    const auto* b = reference.RowPtr(y);
    for (int x = 0; x < actual.width; ++x) {
      if (a[x] == b[x]) {
        continue;
      }
      if (mismatched_pixels++ == 0) {
        first_frame = frame;
        first_x = x;
        first_y = y;
      }
      const auto r = static_cast<uint8_t>(std::abs((a[x] >> 11) - (b[x] >> 11)));
      const auto g = static_cast<uint8_t>(std::abs(((a[x] >> 5) & 63) - ((b[x] >> 5) & 63)));
      const auto blue = static_cast<uint8_t>(std::abs((a[x] & 31) - (b[x] & 31)));
      max_r5_diff = std::max(max_r5_diff, r);
      max_g6_diff = std::max(max_g6_diff, g);
      max_b5_diff = std::max(max_b5_diff, blue);
      over_threshold_pixels += r > limit || g > limit || blue > limit;
    }
  }
}

const char* Name(Scene scene) {
  constexpr const char* kNames[] = {"fill_heavy", "blit_blend", "srm_transform",
                                    "mixed_ui_effects"};
  return kNames[static_cast<unsigned>(scene)];
}

const char* Name(PpaPolicy policy) {
  return policy == PpaPolicy::kStrictExact ? "strict_exact" : "experimental_approx";
}

const char* Name(Refresh refresh) { return refresh == Refresh::kFull ? "full" : "dirty"; }

bool BuildScene(DisplayList& list, const Assets& assets, SceneConfig config, unsigned frame) {
  list.Clear();
  Canvas canvas(list, kScreen);
  if (!canvas.Clear(1, kCanvas)) {
    return false;
  }
  switch (config.scene) {
    case Scene::kFillHeavy:
      return FillHeavy(canvas, frame);
    case Scene::kBlitBlend:
      return BlitBlend(canvas, assets, frame);
    case Scene::kSrmTransform:
      return SrmTransform(canvas, assets, config.policy, frame);
    case Scene::kMixedUiEffects:
      return MixedUiEffects(canvas, assets, frame);
  }
  return false;
}

OffscreenChecks RunOffscreenChecks(PpaRasterizer& rasterizer, SoftwareRasterizer& software,
                                   PpaFrameCounters& counters, const Assets& assets,
                                   const Surface& a, const Surface& b, const Buffer& padded,
                                   const Surface& reference, EffectsScratch scratch) {
  OffscreenChecks checks;
  rasterizer.set_policy(PpaPolicy::kStrictExact);
  const Rect bounds{0, 0, a.width, a.height};
  const Surface expected = reference.SubSurface(bounds);
  const Surface expected_b = reference.SubSurface({a.width, 0, a.width, a.height});
  constexpr Color kBase = Color::FromHex(0x985237);
  constexpr Color kOverlay = Color::FromHex(0x47aa32);

  {
    const Surface copy = a.SubSurface({19, 11, 160, 96});
    const Surface saved = expected.SubSurface({19, 11, 160, 96});
    const Rect clip{0, 0, copy.width, copy.height};
    const auto cmd = ImageCmd(b, {}, bounds);
    Seed(b, 1);
    const auto before = counters.raster_srm_copy_ops;
    rasterizer.Draw(copy, {}, clip, cmd, nullptr);
    const auto before_finish = counters.explicit_cache_sync_calls;
    rasterizer.FinishSurface(copy);
    const bool release = NoBorrows(rasterizer, a) && NoBorrows(rasterizer, b) &&
                         counters.explicit_cache_sync_calls == before_finish + 1;
    software.Draw(saved, {}, clip, cmd, nullptr);
    const bool old_matches = Equal(copy, saved);
    Seed(b, 13);
    const auto before_rewrite = counters.explicit_cache_sync_calls;
    rasterizer.Draw(copy, {}, clip, cmd, nullptr);
    const bool cleaned_again = counters.explicit_cache_sync_calls == before_rewrite + 2;
    rasterizer.FinishSurface(copy);
    software.Draw(saved, {}, clip, cmd, nullptr);
    checks.source_borrow = Check(
        checks.source_borrow.name,
        release && old_matches && cleaned_again && Equal(copy, saved) && NoBorrows(rasterizer, a) &&
            NoBorrows(rasterizer, b) && counters.raster_srm_copy_ops == before + 2,
        "source read borrow did not return to CPU or edited source did not reach SRM");
  }

  {
    std::array<DrawCmd, 8> commands{};
    DisplayList list(commands.data(), commands.size());
    Canvas canvas(list, bounds);
    PassProbe gpu_pass;
    PassProbe sw_pass;
    constexpr Rect kPassArea{9, 12, 93, 93};
    constexpr Rect kSecondTile{141, 16, 103, 87};
    const bool scene_built = canvas.CustomPixelPass(1, kPassArea, ProbePass, &gpu_pass) &&
                             canvas.FillRect(2, kSecondTile, kOverlay);
    const EffectsScratch limited{scratch.data, std::size_t{128} * 128 * 4};
    const auto fill_before = counters.raster_fill_ops;
    const auto finish_before = rasterizer.matched_finishes();
    const bool device_ok = scene_built && RenderToSurface(rasterizer, a, list, kBase, true, nullptr,
                                                          limited) == RenderStatus::kOk;
    const bool geometry = gpu_pass.calls == 1 && gpu_pass.work.width == 128 &&
                          gpu_pass.work.height == 128 && gpu_pass.work.x == 0;
    const auto finish_count = rasterizer.matched_finishes() - finish_before;
    list.Clear();
    const bool sw_scene = canvas.CustomPixelPass(1, kPassArea, ProbePass, &sw_pass) &&
                          canvas.FillRect(2, kSecondTile, kOverlay);
    const bool sw_ok = sw_scene && RenderToSurface(software, expected, list, kBase, true, nullptr,
                                                   limited) == RenderStatus::kOk;
    const bool matches = device_ok && sw_ok && Equal(a, expected);
    checks.effects_to_ppa = Check(
        checks.effects_to_ppa.name,
        geometry && matches && a.RowPtr(12)[9] == Color::FromHex(0x31a5c2).ToRgb565() &&
            a.RowPtr(16)[141] == kOverlay.ToRgb565() && counters.raster_fill_ops > fill_before,
        "CPU Effects pixels were damaged across the following PPA tile");
    checks.offscreen_4 = Check(checks.offscreen_4.name,
                               geometry && matches && finish_count != 0 && NoBorrows(rasterizer, a),
                               "boundary 4 did not complete the original view of the right tile");

    list.Clear();
    const auto fifth_before = rasterizer.matched_finishes();
    const auto fifth_fill = counters.raster_fill_ops;
    const bool ok = canvas.FillRect(1, {17, 9, 121, 64}, kOverlay) &&
                    RenderToSurface(rasterizer, a, list, kBase) == RenderStatus::kOk &&
                    RenderToSurface(software, expected, list, kBase) == RenderStatus::kOk;
    checks.offscreen_5 = Check(checks.offscreen_5.name,
                               ok && Equal(a, expected) && NoBorrows(rasterizer, a) &&
                                   rasterizer.matched_finishes() > fifth_before &&
                                   counters.raster_fill_ops > fifth_fill,
                               "boundary 5 did not return the original view with complete pixels");
  }

  {
    constexpr uint8_t kGuard = 0x6d;
    const auto& surface = padded.surface;
    auto* base = surface.BytesData();
    std::memset(base, kGuard, padded.size);
    const auto before = counters.raster_fill_ops;
    rasterizer.FillRectRaw(surface, {}, bounds, kOverlay, nullptr);
    rasterizer.FinishSurface(surface);
    software.FillRectRaw(expected, {}, bounds, kOverlay, nullptr);
    bool intact = true;
    for (int y = 0; y < surface.height; ++y) {
      const auto* row = surface.RowBytes(y);
      intact &= std::all_of(row + surface.width * 2, row + surface.EffectiveStrideBytes(),
                            [=](uint8_t value) { return value == kGuard; });
    }
    const auto physical = surface.EffectiveStrideBytes() * surface.height;
    intact &= std::all_of(base + physical, base + padded.size,
                          [=](uint8_t value) { return value == kGuard; });
    checks.padding =
        Check(checks.padding.name,
              intact && Equal(surface, expected) && NoBorrows(rasterizer, surface) &&
                  counters.raster_fill_ops > before,
              "RGB565 fill changed padding, tail sentinels or pixels outside the block");
  }

  {
    const auto src = assets.card.surface.SubSurface({23, 19, 130, 88});
    const Rect positive{31, 10, 88, 130};
    const Rect cropped{40, 17, 65, 95};
    const Rect mirror_area{22, 20, 130, 88};
    const Matrix2D mirror{-1, 0, 0, 1, 152, 20};
    const Rect scale_area{19, 17, 195, 132};
    const Matrix2D scaled{1.5f, 0, 0, 1.5f, 19, 17};
    bool ok = true;
    for (unsigned i = 0; i < 3; ++i) {
      rasterizer.set_policy(i == 0 ? PpaPolicy::kStrictExact : PpaPolicy::kExperimentalApprox);
      Seed(a, 2);
      Seed(expected, 2);
      const auto cmd = i == 0   ? ImageCmd(src, RotateAt(90, 31, 10, 130, 88), positive)
                       : i == 1 ? ImageCmd(src, mirror, mirror_area)
                                : ImageCmd(src, scaled, scale_area, 128);
      const Rect clip = i == 0 ? cropped : cmd.bounds;
      const auto prior = counters;
      rasterizer.Draw(a, {}, clip, cmd, nullptr);
      rasterizer.FinishSurface(a);
      software.Draw(expected, {}, clip, cmd, nullptr);
      ok &= Equal(a, expected) && NoBorrows(rasterizer, a);
      if (i == 0) {
        ok &= counters.raster_srm_rotate_ops == prior.raster_srm_rotate_ops + 1;
      } else {
        ok &= counters.raster_srm_copy_ops == prior.raster_srm_copy_ops &&
              counters.raster_srm_rotate_ops == prior.raster_srm_rotate_ops &&
              counters.raster_srm_scale_ops == prior.raster_srm_scale_ops &&
              counters.sw_fallback_ops == prior.sw_fallback_ops + 1;
      }
    }
    checks.srm = Check(checks.srm.name, ok, "SRM rotation, mirror or alpha scale gate failed");
  }

  {
    const auto prior = counters;
    rasterizer.set_policy(PpaPolicy::kExperimentalApprox);
    const auto src = assets.card.surface.SubSurface({31, 17, 139, 86});
    const Rect rect{13, 11, 139, 86};
    const auto blend = ImageCmd(src, Matrix2D::Translate(13, 11), rect, 127);
    const auto to_b = ImageCmd(a, {}, bounds);
    auto sw_from_b = ImageCmd(b, {}, bounds);
    sw_from_b.dither = true;
    const Rect tail{33, 105, 197, 17};
    rasterizer.FillRectRaw(a, {}, bounds, kBase, nullptr);
    rasterizer.Draw(a, {}, rect, blend, nullptr);
    rasterizer.Draw(b, {}, bounds, to_b, nullptr);
    rasterizer.Draw(a, {}, bounds, sw_from_b, nullptr);
    rasterizer.FillRectRaw(a, {}, tail, kOverlay, nullptr);
    rasterizer.FinishSurface(a);

    software.FillRectRaw(expected, {}, bounds, kBase, nullptr);
    software.Draw(expected, {}, rect, blend, nullptr);
    software.Draw(expected_b, {}, bounds, ImageCmd(expected, {}, bounds), nullptr);
    const bool a_released = NoBorrows(rasterizer, a);
    const bool b_released = NoBorrows(rasterizer, b);
    Difference diff_a;
    Difference diff_b;
    if (b_released) {
      diff_b.Compare(b, expected_b, 0, 1);
    }
    if (a_released && b_released) {
      // Dither can amplify Blend rounding at quantization boundaries.
      software.Draw(expected, {}, bounds, sw_from_b, nullptr);
      software.FillRectRaw(expected, {}, tail, kOverlay, nullptr);
      diff_a.Compare(a, expected, 0, 0);
    }
    const uint32_t fills = counters.raster_fill_ops - prior.raster_fill_ops;
    const uint32_t blends = counters.raster_blend_rgb565_ops - prior.raster_blend_rgb565_ops;
    const uint32_t copies = counters.raster_srm_copy_ops - prior.raster_srm_copy_ops;
    const uint32_t fallbacks = counters.sw_fallback_ops - prior.sw_fallback_ops;
    checks.ordering = Check(
        checks.ordering.name,
        diff_a.over_threshold_pixels == 0 && diff_b.over_threshold_pixels == 0 && a_released &&
            b_released && fills == 2 && blends == 1 && copies == 1 && fallbacks == 1,
        "Fill, Blend, SRM, software, and PPA did not preserve dependencies");
    if (checks.ordering.reason != nullptr) {
      const auto print_diff = [](const char* plane, const Difference& diff) {
        std::printf(
            "[tab5] cross_engine_ordering %s over_threshold_pixels=%" PRIu64
            " max_r5_diff=%u max_g6_diff=%u max_b5_diff=%u first_mismatch=[%d,%d,%d]\n",
            plane, diff.over_threshold_pixels, unsigned{diff.max_r5_diff},
            unsigned{diff.max_g6_diff}, unsigned{diff.max_b5_diff}, diff.first_frame, diff.first_x,
            diff.first_y);
      };
      if (a_released && b_released) {
        print_diff("a", diff_a);
      } else {
        std::puts("[tab5] cross_engine_ordering a pixel comparison unavailable before release");
      }
      if (b_released) {
        print_diff("b", diff_b);
      } else {
        std::puts("[tab5] cross_engine_ordering b pixel comparison unavailable before release");
      }
      std::printf(
          "[tab5] cross_engine_ordering NoBorrows(a)=%d NoBorrows(b)=%d fill_delta=%" PRIu32
          " blend_rgb565_delta=%" PRIu32 " srm_copy_delta=%" PRIu32 " sw_fallback_delta=%" PRIu32
          "\n",
          a_released, b_released, fills, blends, copies, fallbacks);
      std::fflush(stdout);
    }
  }

  {
    rasterizer.set_policy(PpaPolicy::kStrictExact);
    const auto drains = rasterizer.queue_full_drains();
    const auto fills = counters.raster_fill_ops;
    Seed(a, 8);
    Seed(expected, 8);
    rasterizer.set_consume_completions(false);
    for (int16_t i = 0; i < 5; ++i) {
      const Rect rect{13, static_cast<int16_t>(5 + i * 21), 143, 17};
      const auto color = Color::FromHex(0x326812 + i * 0x100703);
      rasterizer.FillRectRaw(a, {}, rect, color, nullptr);
      software.FillRectRaw(expected, {}, rect, color, nullptr);
    }
    rasterizer.FinishSurface(a);
    rasterizer.set_consume_completions(true);
    checks.queue = Check(
        checks.queue.name,
        Equal(a, expected) && NoBorrows(rasterizer, a) && rasterizer.queue_high_water() == 4 &&
            rasterizer.queue_full_drains() == drains + 1 && counters.raster_fill_ops == fills + 5,
        "four-slot high-water or fifth-submission drain did not match");
  }
  return checks;
}

}
