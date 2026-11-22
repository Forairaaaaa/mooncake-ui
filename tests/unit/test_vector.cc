#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <memory>
#include <numbers>
#include <numeric>

#include "headless_backend.h"
#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/software_rasterizer.h"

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

constexpr Rect kView{0, 0, 40, 40};
constexpr Color kTransparent{0, 0, 0, 0};
constexpr Color kBlack = Color::FromHex(0);
constexpr Color kWhite = Color::FromHex(0xffffff);
constexpr Color kRed = Color::FromHex(0xff0000);
constexpr Color kBlue = Color::FromHex(0x0000ff);
constexpr Paint kSolid = Paint::Solid(kWhite);

struct PathBuffer {
  PathVerb verbs[128]{};
  PointF points[128]{};
  PathBuilder builder{verbs, std::size(verbs), points, std::size(points)};

  PathView View() const { return builder.View(); }
};

struct VectorFixture {
  DrawCmd commands[12]{};
  DisplayList list{commands, std::size(commands)};
  Canvas canvas{list, kView};
  SoftwareRasterizer rasterizer;
  alignas(std::max_align_t) std::byte scratch[48 * 1024];

  VectorFixture() { rasterizer.SetVectorScratch({scratch, sizeof(scratch)}); }

  RenderStatus Render(const Surface& target, Color clear = kTransparent) {
    return RenderToSurface(rasterizer, target, list, clear);
  }
};

using AlphaImage = std::array<uint8_t, kView.Area()>;
using ArgbImage = std::array<uint32_t, kView.Area()>;

Surface AlphaTarget(AlphaImage& pixels) {
  return Surface::FromAlpha8(pixels.data(), kView.width, kView.height, kView.width);
}

Surface ArgbTarget(ArgbImage& pixels) {
  return Surface::FromArgb8888(pixels.data(), kView.width, kView.height, kView.width);
}

template <typename Image>
auto At(const Image& image, int x, int y) {
  return image[y * kView.width + x];
}

bool ValidatesPathsAndBuildsGeometry() {
  PathBuffer path;
  auto& builder = path.builder;
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const float infinity = std::numeric_limits<float>::infinity();
  CHECK(!path.View().Valid() && path.View().Empty());
  CHECK(!builder.LineTo(2, 2) && !builder.QuadTo(1, 1, 2, 2) && !builder.Close());
  CHECK(!builder.MoveTo(nan, 2) && !builder.AddCircle(0, 0, infinity));
  CHECK(!builder.AddRect(3, 4, -1, 2) && !builder.AddRoundRect(0, 0, 1, 1, nan, 0));
  CHECK(builder.MoveTo(1, 2) && builder.LineTo(3, 4) && builder.QuadTo(4, 5, 6, 7));
  CHECK(builder.CubicTo(7, 8, 8, 9, 10, 11) && builder.Close() && path.View().Valid());
  const RectF bounds = path.View().ComputeBounds();
  CHECK(bounds.left == 1 && bounds.top == 2 && bounds.right == 10 && bounds.bottom == 11);
  CHECK(builder.VerbCount() == 5 && builder.PointCount() == 7);

  CHECK(builder.AddRect(0, 0, 10, 10) && builder.VerbCount() == 10);
  CHECK(builder.AddRoundRect(0, 0, 10, 12, -1, 9) && builder.VerbCount() == 15);
  CHECK(builder.AddRoundRect(0, 0, 10, 12, 60, 60) && builder.VerbCount() == 25);
  CHECK(path.points[15].x == 5 && path.points[19].y == 6);
  CHECK(builder.AddCircle(4, 4, 2) && builder.AddEllipse(3, 3, 2, 4));
  const PointF polygon[] = {{1, 1}, {1, 3}, {3, 1}};
  CHECK(builder.AddPolygon(polygon, 3, false) && path.View().Valid());
  PathView malformed = path.View();
  --malformed.point_count;
  CHECK(!malformed.Valid());
  malformed = path.View();
  malformed.points = nullptr;
  CHECK(!malformed.Valid());
  path.verbs[0] = PathVerb::kLineTo;
  CHECK(!path.View().Valid());
  path.verbs[0] = PathVerb::kMoveTo;
  path.verbs[1] = static_cast<PathVerb>(255);
  CHECK(!path.View().Valid());
  path.verbs[1] = PathVerb::kLineTo;
  path.points[0].y = nan;
  CHECK(!path.View().Valid());

  PathVerb verbs[] = {PathVerb::kClose, PathVerb::kClose, PathVerb::kClose};
  PointF points[] = {{-1, -1}, {-1, -1}, {95, 96}};
  PathBuilder bounded(verbs, 2, points, 2);
  CHECK(bounded.MoveTo(2, 3) && !bounded.AddCircle(5, 5, 1));
  CHECK(bounded.Overflowed() && bounded.VerbCount() == 1 && bounded.PointCount() == 1);
  CHECK(verbs[1] == PathVerb::kClose && points[1].y == -1);
  CHECK(!bounded.QuadTo(1, 2, 3, 4) && bounded.LineTo(4, 5) && !bounded.Close());
  CHECK(points[2].x == 95 && points[2].y == 96 && verbs[2] == PathVerb::kClose);
  bounded.Clear();
  CHECK(!bounded.Overflowed() && bounded.View().Empty());
  PathBuilder unconfigured;
  CHECK(!unconfigured.MoveTo(0, 0) && unconfigured.Overflowed());
  return true;
}

bool FillsByLocalWinding() {
  VectorFixture f;
  PathBuffer path;
  AlphaImage pixels{};
  const auto draw = [&](FillRule rule) {
    f.list.Clear();
    return f.canvas.FillPath(1, path.View(), kSolid, rule) &&
           f.Render(AlphaTarget(pixels)) == RenderStatus::kOk;
  };
  CHECK(path.builder.AddCircle(20, 20, 13) && path.builder.AddCircle(20, 20, 6));
  CHECK(draw(FillRule::kNonZero) && At(pixels, 20, 20) == 255);
  CHECK(draw(FillRule::kEvenOdd) && At(pixels, 20, 20) == 0);
  CHECK(At(pixels, 28, 20) == 255 && At(pixels, 0, 0) == 0);

  path.builder.Clear();
  PointF star[5];
  for (int i = 0; i < 5; ++i) {
    const float angle = (0.8f * i - 0.5f) * std::numbers::pi_v<float>;
    star[i] = {20 + 14 * std::cos(angle), 20 + 14 * std::sin(angle)};
  }
  CHECK(path.builder.AddPolygon(star, std::size(star)));
  CHECK(draw(FillRule::kNonZero) && At(pixels, 20, 20) == 255);
  CHECK(draw(FillRule::kEvenOdd) && At(pixels, 20, 20) == 0);

  path.builder.Clear();
  CHECK(path.builder.AddRect(9, 10, 0.5f, 1) && path.builder.AddRect(9, 10, 0.5f, 1));
  CHECK(draw(FillRule::kNonZero) && At(pixels, 9, 10) >= 127 && At(pixels, 9, 10) <= 128);
  CHECK(At(pixels, 8, 10) == 0 && At(pixels, 10, 10) == 0);
  CHECK(draw(FillRule::kEvenOdd) && At(pixels, 9, 10) == 0);

  path.builder.Clear();
  constexpr PointF bowtie[] = {{9, 10}, {10, 11}, {9, 11}, {10, 10}};
  CHECK(path.builder.AddPolygon(bowtie, std::size(bowtie)));
  CHECK(draw(FillRule::kNonZero) && At(pixels, 9, 10) == 128);
  CHECK(draw(FillRule::kEvenOdd) && At(pixels, 9, 10) == 128);
  return true;
}

bool StrokesCapsJoinsAndDegeneracies() {
  VectorFixture f;
  PathBuffer path;
  AlphaImage pixels{};
  const auto draw = [&](StrokeStyle style) {
    f.list.Clear();
    return f.canvas.StrokePath(1, path.View(), kSolid, style) &&
           f.Render(AlphaTarget(pixels)) == RenderStatus::kOk;
  };
  CHECK(path.builder.MoveTo(10, 20) && path.builder.LineTo(20, 20));
  CHECK(draw({8, 4, LineCap::kButt}) && At(pixels, 8, 19) == 0);
  CHECK(At(pixels, 10, 16) == 255 && At(pixels, 20, 20) == 0);
  CHECK(draw({8, 4, LineCap::kRound}) && At(pixels, 8, 19) == 255);
  CHECK(At(pixels, 6, 16) == 0);
  CHECK(draw({8, 4, LineCap::kSquare}) && At(pixels, 6, 16) == 255);
  CHECK(At(pixels, 23, 23) == 255 && At(pixels, 24, 20) == 0);

  path.builder.Clear();
  CHECK(path.builder.MoveTo(10, 25) && path.builder.LineTo(20, 25) && path.builder.LineTo(20, 12));
  const auto covered = [&] { return std::accumulate(pixels.begin(), pixels.end(), 0); };
  CHECK(draw({8, 4, LineCap::kButt, LineJoin::kBevel}));
  const auto bevel = pixels;
  const int bevel_area = covered();
  CHECK(draw({8, 4, LineCap::kButt, LineJoin::kRound}) && covered() > bevel_area);
  const int round_area = covered();
  CHECK(draw({8, 4, LineCap::kButt, LineJoin::kMiter}) && covered() > round_area);
  CHECK(At(pixels, 23, 28) == 255);
  CHECK(draw({8, 1, LineCap::kButt, LineJoin::kMiter}) && pixels == bevel);

  path.builder.Clear();
  CHECK(path.builder.MoveTo(10, 10) && path.builder.LineTo(20, 20));
  CHECK(draw({10, 1, LineCap::kSquare, LineJoin::kMiter}));
  CHECK(At(pixels, 19, 26) != 0);

  path.builder.Clear();
  CHECK(path.builder.MoveTo(15, 15) && path.builder.LineTo(15, 15));
  CHECK(draw({4, 4, LineCap::kButt}) && covered() == 0);
  CHECK(draw({4, 4, LineCap::kRound}) && At(pixels, 15, 15) == 255);
  CHECK(draw({4, 4, LineCap::kSquare}) && At(pixels, 13, 13) == 255);
  CHECK(path.builder.LineTo(std::nextafter(15.0f, 16.0f), 15));
  CHECK(draw({4, 4, LineCap::kRound}) && At(pixels, 15, 15) == 255);
  return true;
}

bool SamplesGradientsAndDithers() {
  VectorFixture f;
  PathBuffer path;
  ArgbImage argb{};
  CHECK(path.builder.AddRect(0, 0, kView.width, kView.height));
  LinearGradient linear{.p1 = {4, 0}, .stops = {{1, kWhite}, {0, kBlack}}, .stop_count = 2};
  const auto draw = [&] {
    f.list.Clear();
    return f.canvas.FillPath(1, path.View(), Paint::Linear(&linear)) &&
           f.Render(ArgbTarget(argb)) == RenderStatus::kOk;
  };
  CHECK(draw() && At(argb, 5, 1) == 0xffffffff && At(argb, 0, 1) == 0xff202020);
  linear.spread = SpreadMode::kRepeat;
  CHECK(draw() && At(argb, 5, 1) == 0xff606060);
  linear.spread = SpreadMode::kReflect;
  CHECK(draw() && At(argb, 5, 1) == 0xff9f9f9f);
  linear.spread = SpreadMode::kClamp;
  linear.local_transform = Matrix2D::Translate(2, 0);
  CHECK(draw() && At(argb, 2, 1) == 0xff202020);
  linear.local_transform = Matrix2D::Scale(0, 1);
  CHECK(draw() && At(argb, 2, 1) == 0);
  linear.local_transform = Matrix2D::Identity();
  linear.p1 = linear.p0;
  CHECK(draw() && At(argb, 5, 1) == 0xffffffff);

  RadialGradient radial{
      .center = {4.5f, 4.5f}, .radius = 4, .stops = {{0, kWhite}, {1, kBlack}}, .stop_count = 2};
  f.list.Clear();
  CHECK(f.canvas.FillPath(1, path.View(), Paint::Radial(&radial)));
  CHECK(f.Render(ArgbTarget(argb)) == RenderStatus::kOk);
  CHECK(At(argb, 4, 4) == 0xffffffff && At(argb, 6, 4) == 0xff808080 &&
        At(argb, 8, 4) == 0xff000000);

  linear.p1 = {4, 0};
  linear.stops[0] = {0, Color::FromHex(0x7a7a7a)};
  linear.stops[1] = {1, Color::FromHex(0x7a7a7a)};
  std::array<uint16_t, kView.Area()> rgb{};
  const Surface rgb_target{rgb.data(), kView.width, kView.height, kView.width};
  f.list.Clear();
  CHECK(f.canvas.FillPath(1, path.View(), Paint::Linear(&linear), FillRule::kNonZero,
                          Matrix2D::Identity(), 0, BlendMode::kSrcOver, 255, true));
  CHECK(f.Render(rgb_target) == RenderStatus::kOk);
  CHECK(At(rgb, 0, 0) == Color::FromHex(0x7a7a7a).ToRgb565());
  CHECK(At(rgb, 1, 0) == Color::FromRgb(126, 124, 126).ToRgb565());
  CHECK(At(rgb, 1, 1) == Color::FromRgb(124, 123, 124).ToRgb565());
  return true;
}

bool TilesPatternInLocalSpace() {
  VectorFixture f;
  PathBuffer path;
  ArgbImage pixels{};
  CHECK(path.builder.AddRect(0, 0, kView.width, kView.height));
  const uint32_t texels[] = {0xffff0000, 0xff0000ff, 0xff00ff00, 0xffffffff};
  SurfacePattern pattern{.surface = SurfaceView::FromArgb8888(texels, 2, 2, 2),
                         .local_transform = Matrix2D::Translate(1, 1),
                         .sample_mode = SampleMode::kNearest};
  const auto draw = [&] {
    f.list.Clear();
    return f.canvas.FillPath(1, path.View(), Paint::Pattern(&pattern)) &&
           f.Render(ArgbTarget(pixels)) == RenderStatus::kOk;
  };
  CHECK(draw() && At(pixels, 0, 1) == texels[0] && At(pixels, 4, 1) == texels[1]);
  pattern.tile_x = TileMode::kRepeat;
  pattern.tile_y = TileMode::kRepeat;
  CHECK(draw() && At(pixels, 0, 1) == texels[1] && At(pixels, 1, 0) == texels[2]);
  CHECK(At(pixels, 3, 1) == texels[0] && At(pixels, 4, 1) == texels[1]);
  pattern.tile_x = TileMode::kMirror;
  pattern.tile_y = TileMode::kMirror;
  CHECK(draw() && At(pixels, 0, 1) == texels[0] && At(pixels, 1, 0) == texels[0]);
  CHECK(At(pixels, 3, 1) == texels[1] && At(pixels, 4, 1) == texels[0]);
  pattern.local_transform = Matrix2D::Translate(0.5f, 1);
  pattern.sample_mode = SampleMode::kBilinear;
  pattern.tile_x = TileMode::kRepeat;
  CHECK(draw() && At(pixels, 1, 1) == 0xff800080 && At(pixels, 2, 1) == 0xff800080);
  return true;
}

bool CompositesIntoFourFormats() {
  VectorFixture f;
  PathBuffer path;
  CHECK(path.builder.AddRect(2, 2, 6, 6));
  const Paint red = Paint::Solid(Color::FromHex(0xff0000, 128));
  const Paint blue = Paint::Solid(Color::FromHex(0x0000ff, 128));
  CHECK(f.canvas.FillPath(1, path.View(), red, FillRule::kNonZero, {}, 0, BlendMode::kSrc));
  CHECK(f.canvas.FillPath(2, path.View(), blue));
  ArgbImage argb{};
  AlphaImage alpha{};
  CHECK(f.Render(ArgbTarget(argb)) == RenderStatus::kOk);
  CHECK(At(argb, 2, 2) == 0xc0400080 && At(argb, 0, 0) == 0);
  CHECK(f.Render(AlphaTarget(alpha)) == RenderStatus::kOk);
  CHECK(At(alpha, 2, 2) == 192 && At(alpha, 0, 0) == 0);

  std::array<uint16_t, kView.Area()> rgb{}, swapped{};
  const Surface dst{rgb.data(), kView.width, kView.height, kView.width};
  const Surface swp{swapped.data(), kView.width, kView.height, kView.width,
                    PixelFormat::kRgb565Swapped};
  CHECK(f.Render(dst, kWhite) == RenderStatus::kOk && f.Render(swp, kWhite) == RenderStatus::kOk);
  CHECK(At(rgb, 2, 2) == Color::FromRgb(127, 0, 128).ToRgb565());
  CHECK(At(swapped, 2, 2) == Color::FromRgb(127, 0, 128).ToRgb565Swapped());

  CHECK(f.canvas.FillPath(3, path.View(), Paint::Solid(kTransparent), FillRule::kNonZero, {}, 0,
                          BlendMode::kSrc));
  CHECK(f.Render(ArgbTarget(argb), kWhite) == RenderStatus::kOk);
  CHECK(f.Render(AlphaTarget(alpha), kWhite) == RenderStatus::kOk);
  CHECK(At(argb, 2, 2) == 0 && At(argb, 0, 0) == 0xffffffff);
  CHECK(At(alpha, 2, 2) == 0 && At(alpha, 0, 0) == 255);
  return true;
}

bool AppliesMaskAndRejectsAliases() {
  VectorFixture f;
  PathBuffer path, mask_path;
  AlphaImage mask_data{};
  CHECK(mask_path.builder.AddCircle(8, 8, 5));
  CHECK(f.canvas.FillPath(1, mask_path.View(), kSolid));
  const Surface mask_target = Surface::FromAlpha8(mask_data.data(), 16, 16, kView.width);
  CHECK(f.Render(mask_target) == RenderStatus::kOk);
  CHECK(mask_data[8 * kView.width + 8] == 255 && mask_data[0] == 0);
  CHECK(path.builder.AddRect(0, 0, kView.width, kView.height));

  f.list.Clear();
  const SurfaceView mask = SurfaceView::FromSurface(mask_target);
  CHECK(f.canvas.SetAlphaMask(mask, {8, 8}, 31));
  const ClipGuard guard = f.canvas.EnterClipScope(kView);
  f.canvas.ClearAlphaMask();
  CHECK(f.canvas.FillPath(1, path.View(), Paint::Solid(kRed)));
  f.canvas.ExitClipScope(guard);
  CHECK(!f.canvas.SetAlphaMask({}));
  LinearGradient linear{.p1 = {40, 0}, .stops = {{0, kBlack}, {1, kBlue}}, .stop_count = 2};
  CHECK(f.canvas.FillPath(2, path.View(), Paint::Linear(&linear), FillRule::kNonZero, {}, 0,
                          BlendMode::kSrc));
  CHECK(f.commands[0].payload.vector_path.alpha_mask.data == nullptr);
  CHECK(f.commands[1].payload.vector_path.alpha_mask_version == 31);
  ArgbImage argb{};
  CHECK(f.Render(ArgbTarget(argb)) == RenderStatus::kOk);
  CHECK(At(argb, 5, 5) == 0xffff0000 && At(argb, 8, 8) == 0xffff0000);
  CHECK(At(argb, 16, 16) == 0xff000069);
  CHECK(f.Render(mask_target) == RenderStatus::kInvalidConfig);
  CHECK(mask_data[8 * kView.width + 8] == 255);

  f.list.Clear();
  f.canvas.ClearAlphaMask();
  const SurfacePattern alias{.surface = SurfaceView::FromSurface(ArgbTarget(argb))};
  CHECK(f.canvas.FillPath(1, path.View(), Paint::Pattern(&alias)));
  CHECK(f.Render(ArgbTarget(argb)) == RenderStatus::kInvalidConfig);
  CHECK(At(argb, 5, 5) == 0xffff0000);
  return true;
}

bool RejectsInvalidRecordingAndSkipsInvisiblePaths() {
  VectorFixture f;
  PathBuffer path;
  CHECK(path.builder.AddRect(2, 2, 12, 12));
  const float nan = std::numeric_limits<float>::quiet_NaN();
  CHECK(!f.canvas.FillPath(1, path.View(), Paint::Linear(nullptr)));
  CHECK(
      !f.canvas.FillPath(1, path.View(), kSolid, FillRule::kNonZero, Matrix2D::Translate(nan, 2)));
  CHECK(!f.canvas.StrokePath(1, path.View(), kSolid, {nan}));
  CHECK(!f.canvas.StrokePath(1, path.View(), kSolid, {2, 0.5f}));
  LinearGradient linear{.p1 = {40, 0}, .stops = {{0, kBlack}, {nan, kWhite}}, .stop_count = 2};
  CHECK(!f.canvas.FillPath(1, path.View(), Paint::Linear(&linear)));
  CHECK(f.canvas.FillPath(1, path.View(), kSolid, FillRule::kNonZero, {}, 0, BlendMode::kSrc, 0));
  CHECK(f.canvas.FillPath(1, path.View(), kSolid, FillRule::kNonZero, Matrix2D::Scale(1, 0)));
  CHECK(f.canvas.FillPath(1, path.View(), kSolid, FillRule::kNonZero, Matrix2D::Translate(50, 0)));
  CHECK(f.list.Count() == 0);
  f.rasterizer.SetVectorScratch({});
  CHECK(f.rasterizer.PrepareFrame(f.list, kView) == RenderStatus::kOk);
  return true;
}

bool DiffsOldAndNewBoundsWithoutReadingHistoricalResources() {
  VectorFixture f;
  DrawCmd history[12]{};
  std::array<uint16_t, kView.Area()> backbuffer{};
  HeadlessBackend backend({.width = kView.width, .height = kView.height});
  Compositor compositor(
      backend, f.rasterizer,
      {.primary_surface = {backbuffer.data(), kView.width, kView.height, kView.width},
       .prev_cmd_storage = history,
       .prev_cmd_capacity = std::size(history)});
  auto path = std::make_unique<PathBuffer>();
  CHECK(path->builder.AddRect(5, 5, 8, 8));
  auto gradient = std::make_unique<LinearGradient>(
      LinearGradient{.p1 = {10, 0}, .stops = {{0, kWhite}, {1, kWhite}}, .stop_count = 2});
  const auto record = [&](uint32_t version) {
    f.list.Clear();
    return f.canvas.FillPath(1, path->View(), Paint::Linear(gradient.get()), FillRule::kNonZero, {},
                             version, BlendMode::kSrcOver, 255, false, {5, 5, 1, 1});
  };
  CHECK(record(0) && compositor.RenderFrame(f.list).status == RenderStatus::kOk);
  CHECK(record(0) && compositor.RenderFrame(f.list).status == RenderStatus::kIdle);

  path->points[1].x = 20;
  path->points[2].x = 20;
  CHECK(record(1));
  const FrameStats changed = compositor.RenderFrame(f.list);
  CHECK(changed.status == RenderStatus::kOk && !changed.full_frame && changed.dirty_pixels > 1);
  CHECK(backend.Framebuffer()[10 * kView.width + 18] == kWhite.ToRgb565());
  CHECK(compositor.RenderFrame(f.list).status == RenderStatus::kIdle);

  gradient->stops[0].color = kRed;
  gradient->stops[1].color = kRed;
  CHECK(record(1) && compositor.RenderFrame(f.list).status == RenderStatus::kOk);
  CHECK(backend.Framebuffer()[10 * kView.width + 18] == kRed.ToRgb565());

  auto new_path = std::make_unique<PathBuffer>();
  auto new_gradient = std::make_unique<LinearGradient>(*gradient);
  CHECK(new_path->builder.AddRect(25, 5, 8, 8));
  path->verbs[0] = static_cast<PathVerb>(255);
  gradient->stop_count = 255;
  const DrawCmd snapshot = f.commands[0];
  path = std::move(new_path);
  gradient = std::move(new_gradient);
  CHECK(DrawCmdContentEquals(snapshot, history[0]));
  CHECK(record(1) && compositor.RenderFrame(f.list).status == RenderStatus::kOk);
  CHECK(backend.Framebuffer()[10 * kView.width + 18] == kBlack.ToRgb565());
  CHECK(backend.Framebuffer()[10 * kView.width + 30] == kRed.ToRgb565());
  return true;
}

bool MatchesDirectAndTiledFrames() {
  constexpr int16_t kWidth = 320;
  constexpr int16_t kHeight = 48;
  constexpr int16_t kStrip = 16;
  constexpr int16_t kNarrow = 96;
  VectorFixture f;
  const Rect view{0, 0, kWidth, kHeight};
  Canvas canvas(f.list, view);
  PathBuffer path;
  CHECK(path.builder.AddEllipse(123.3f, 23.6f, 94.4f, 18.7f));
  CHECK(path.builder.MoveTo(40, 26) && path.builder.QuadTo(150, 60, 280, 15));
  std::array<uint8_t, kWidth * kHeight> coverage;
  for (std::size_t i = 0; i < coverage.size(); ++i) {
    coverage[i] = 80 + i % 176;
  }
  CHECK(canvas.SetAlphaMask(SurfaceView::FromAlpha8(coverage.data(), kWidth, kHeight, kWidth)));
  RadialGradient gradient{
      .center = {130, 18}, .radius = 97, .stops = {{0, kRed}, {1, kBlue}}, .stop_count = 2};
  CHECK(canvas.FillPath(1, path.View(), Paint::Radial(&gradient), FillRule::kEvenOdd, {}, 0,
                        BlendMode::kSrcOver, 255, true));
  CHECK(canvas.StrokePath(2, path.View(), kSolid, {3.5f, 3, LineCap::kRound, LineJoin::kRound}, {},
                          0, BlendMode::kSrcOver, 176, true));
  CHECK(f.rasterizer.PrepareFrame(f.list, view) == RenderStatus::kOk);
  const std::size_t required_scratch = f.rasterizer.LastVectorScratchPeakBytes();
  f.rasterizer.SetVectorScratch({f.scratch, required_scratch});
  DrawCmd prev_a[12]{}, prev_b[12]{}, prev_c[12]{};
  uint16_t direct_pixels[kWidth * kHeight]{}, strip_a[kWidth * kStrip]{},
      strip_b[kWidth * kStrip]{}, narrow[kNarrow * kStrip]{};
  const DisplayCaps caps{.width = kWidth, .height = kHeight, .align_x = 2, .align_y = 2};
  HeadlessBackend direct(caps), strips(caps), tiles(caps);
  Compositor a(direct, f.rasterizer,
               {.primary_surface = {direct_pixels, kWidth, kHeight, kWidth},
                .prev_cmd_storage = prev_a,
                .prev_cmd_capacity = std::size(prev_a)});
  Compositor b(strips, f.rasterizer,
               {.mode = RenderMode::kPartialStrip,
                .primary_surface = {strip_a, kWidth, kStrip, kWidth},
                .secondary_surface = {strip_b, kWidth, kStrip, kWidth},
                .prev_cmd_storage = prev_b,
                .prev_cmd_capacity = std::size(prev_b)});
  Compositor c(tiles, f.rasterizer,
               {.mode = RenderMode::kPartialStrip,
                .primary_surface = {narrow, kNarrow, kStrip, kNarrow},
                .prev_cmd_storage = prev_c,
                .prev_cmd_capacity = std::size(prev_c)});
  const auto first = a.RenderFrame(f.list);
  if (first.status != RenderStatus::kOk) {
    std::cerr << "Vector tiles preflight " << static_cast<int>(first.status) << ", scratch "
              << f.rasterizer.LastVectorScratchPeakBytes() << '\n';
  }
  CHECK(first.status == RenderStatus::kOk);
  CHECK(b.RenderFrame(f.list).status == RenderStatus::kOk);
  CHECK(c.RenderFrame(f.list).status == RenderStatus::kOk);
  CHECK(strips.PresentCallCount() == 3 && tiles.PresentCallCount() == 12);
  CHECK(std::equal(std::begin(direct_pixels), std::end(direct_pixels), strips.Framebuffer()));
  CHECK(std::equal(std::begin(direct_pixels), std::end(direct_pixels), tiles.Framebuffer()));
  return true;
}

bool VerticalClipKeepsSpanningEdgesWithinScratch() {
  VectorFixture f;
  PathBuffer path;
  constexpr PointF kSpanning[] = {{3, -8}, {9, -8}, {28, 46}, {22, 46}};
  constexpr Rect kBand{0, 8, kView.width, 16};
  CHECK(path.builder.AddPolygon(kSpanning, std::size(kSpanning)));
  for (int i = 0; i < 8; ++i) {
    CHECK(path.builder.AddRect(12 + 3 * i, 0, 2, 6));
    CHECK(path.builder.AddRect(1 + 3 * i, 28, 2, 8));
  }
  CHECK(f.canvas.FillPath(1, path.View(), kSolid));
  AlphaImage reference{}, band{};
  CHECK(f.Render(AlphaTarget(reference)) == RenderStatus::kOk);
  const std::size_t full_peak = f.rasterizer.LastVectorScratchPeakBytes();
  CHECK(f.rasterizer.PrepareFrame(f.list, kBand) == RenderStatus::kOk);
  const std::size_t band_peak = f.rasterizer.LastVectorScratchPeakBytes();
  CHECK(band_peak < full_peak);
  f.rasterizer.SetVectorScratch({f.scratch, band_peak});
  CHECK(f.rasterizer.PrepareFrame(f.list, kView) == RenderStatus::kScratchExhausted);
  f.rasterizer.Draw(AlphaTarget(band), {}, kBand, f.commands[0], nullptr);
  for (int y = 0; y < kView.height; ++y) {
    for (int x = 0; x < kView.width; ++x) {
      CHECK(At(band, x, y) == (y >= kBand.y && y < kBand.Bottom() ? At(reference, x, y) : 0));
    }
  }
  CHECK(At(band, 13, 16) == 255);
  return true;
}

bool ExhaustionHasNoOutputSideEffects() {
  VectorFixture f;
  PathBuffer simple, complex;
  CHECK(simple.builder.AddRect(2, 2, 2, 2) && complex.builder.AddCircle(20, 20, 16));
  CHECK(f.canvas.FillPath(1, simple.View(), kSolid));
  CHECK(f.canvas.StrokePath(2, complex.View(), kSolid, {7, 4, LineCap::kRound, LineJoin::kRound}));
  std::array<uint16_t, kView.Area()> backbuffer;
  backbuffer.fill(0x1234);
  DrawCmd history[12]{};
  HeadlessBackend backend({.width = kView.width, .height = kView.height});
  const Surface target{backbuffer.data(), kView.width, kView.height, kView.width};
  Compositor compositor(backend, f.rasterizer,
                        {.primary_surface = target,
                         .prev_cmd_storage = history,
                         .prev_cmd_capacity = std::size(history)});
  const auto unchanged = [&] {
    return std::all_of(backbuffer.begin(), backbuffer.end(),
                       [](uint16_t pixel) { return pixel == 0x1234; });
  };
  for (std::size_t size : {1, 512}) {
    f.rasterizer.SetVectorScratch({f.scratch + 1, size});
    CHECK(f.rasterizer.VectorScratchCapacityBytes() == size);
    CHECK(compositor.RenderFrame(f.list).status == RenderStatus::kScratchExhausted);
    CHECK(backend.BeginFrameCount() == 0 && backend.PresentCallCount() == 0 &&
          backend.EndFrameCount() == 0 && unchanged());
    CHECK(f.Render(target, kWhite) == RenderStatus::kScratchExhausted && unchanged());
    f.rasterizer.Draw(target, {}, kView, f.commands[1], nullptr);
    CHECK(unchanged());
  }
  f.rasterizer.SetVectorScratch({f.scratch + 1, sizeof(f.scratch) - 1});
  const FrameStats retry = compositor.RenderFrame(f.list);
  CHECK(retry.status == RenderStatus::kOk && retry.full_frame && !unchanged());
  CHECK(f.rasterizer.LastVectorScratchPeakBytes() > 512);
  CHECK(backend.BeginFrameCount() == 1 && backend.PresentCallCount() == 1);
  return true;
}

}

bool RunTests() {
  return ValidatesPathsAndBuildsGeometry() && FillsByLocalWinding() &&
         StrokesCapsJoinsAndDegeneracies() && SamplesGradientsAndDithers() &&
         TilesPatternInLocalSpace() && CompositesIntoFourFormats() &&
         AppliesMaskAndRejectsAliases() && RejectsInvalidRecordingAndSkipsInvisiblePaths() &&
         DiffsOldAndNewBoundsWithoutReadingHistoricalResources() && MatchesDirectAndTiledFrames() &&
         VerticalClipKeepsSpanningEdgesWithinScratch() && ExhaustionHasNoOutputSideEffects();
}
