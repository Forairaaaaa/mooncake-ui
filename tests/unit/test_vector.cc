#include "mooncake_ui/render/draw_cmd.h"

#if MCUI_RENDER_VECTOR

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <memory>
#include <numbers>
#include <numeric>
#include <string>
#include <utility>

#include "headless_backend.h"
#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/software_rasterizer.h"
#include "mooncake_ui/render/std_allocator.h"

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

bool ParsesSvgPathData() {
  PathBuffer path;
  CHECK(
      path.builder.AddSvgPath("M10-5 11,-4 L12-3 l1 2 H14 h2 V2 v3 "
                              "C17 6 18 7 19 8 c1 1 2 2 3 3 S25 14 26 15 s2 2 3 3 "
                              "Q30 19 31 20 q1 2 3 4 T36 26 t2 2 "
                              "A3 2 0 0 1 42 28 a3,2 0 014,0 Z m.5.5 l1e-3-.5 z"));
  const auto view = path.View();
  CHECK(view.Valid());
  constexpr PointF kBeforeArcs[] = {
      {10, -5}, {11, -4}, {12, -3}, {13, -1}, {14, -1}, {16, -1}, {16, 2},
      {16, 5},  {17, 6},  {18, 7},  {19, 8},  {20, 9},  {21, 10}, {22, 11},
      {23, 12}, {25, 14}, {26, 15}, {27, 16}, {28, 17}, {29, 18}, {30, 19},
      {31, 20}, {32, 22}, {34, 24}, {36, 26}, {36, 26}, {36, 26}, {38, 28},
  };
  for (std::size_t i = 0; i < std::size(kBeforeArcs); ++i) {
    CHECK(view.points[i].x == kBeforeArcs[i].x && view.points[i].y == kBeforeArcs[i].y);
  }
  CHECK(view.verbs[view.verb_count - 4] == PathVerb::kClose);
  CHECK(view.verbs[view.verb_count - 3] == PathVerb::kMoveTo);
  CHECK(view.points[view.point_count - 3].x == 46);
  CHECK(view.points[view.point_count - 2].x == 10.5f);
  CHECK(view.points[view.point_count - 1].x == 10.501f);
  CHECK(view.points[view.point_count - 1].y == -5);

  for (bool large : {false, true}) {
    for (bool sweep : {false, true}) {
      path.builder.Clear();
      char data[] = "M0 0 A10 10 0 0010 0";
      data[14] = large ? '1' : '0';
      data[15] = sweep ? '1' : '0';
      CHECK(path.builder.AddSvgPath(data));
      CHECK(path.builder.VerbCount() == (large ? 5 : 2));
      CHECK((path.points[1].y < 0) == sweep);
      CHECK(path.points[path.builder.PointCount() - 1].x == 10);
      for (std::size_t i = 3; i < path.builder.PointCount(); i += 3) {
        const PointF start = path.points[i - 3];
        const PointF end = path.points[i];
        CHECK(std::hypot(end.x - start.x, end.y - start.y) <= 10 * std::sqrt(2.0f) + 0.001f);
      }
    }
  }
  path.builder.Clear();
  CHECK(path.builder.AddSvgPath("M0 0 A-10 4 90 0 1 8 0 A0 5 0 1 0 10 0 A1 1 0 0 1 10 0"));
  CHECK(path.builder.VerbCount() == 4 && path.verbs[3] == PathVerb::kLineTo);
  CHECK(std::abs(path.points[3].x - 4) < 0.0001f && std::abs(path.points[3].y + 10) < 0.0001f);
  path.builder.Clear();
  CHECK(path.builder.AddSvgPath("M0 0 A1 1 0 0 1 8 0"));
  CHECK(path.builder.VerbCount() == 3 && path.points[3].y == -4);
  return true;
}

bool RollsBackSvgPathData() {
  PathVerb verbs[3]{};
  PointF points[3]{};
  PathBuilder builder(verbs, std::size(verbs), points, std::size(points));
  CHECK(builder.MoveTo(9, 8));
  const char bounded[] = {'M', '1', ' ', '2', '!'};
  CHECK(builder.AddSvgPath(bounded, 4) && builder.VerbCount() == 2);
  CHECK(builder.AddSvgPath(" \t\r\n") && builder.AddSvgPath("", 0));
  CHECK(!builder.AddSvgPath(nullptr));
  CHECK(!builder.AddSvgPath("M0 0\0L2 3", 9));
  for (const char* invalid :
       {"L0 0", "M,0 0", "M0,,0", "M0 0,", "M0 0 2", "M. 0", "M0 0Z1", "M0 0S,2 3 4 5", "M0 0X2 3",
        "M1e- 2", "M1e100 0", "M0 0A2 2 0 2 0 1 1", "M0 0 12 12 13 13 L99 1e+"}) {
    CHECK(!builder.AddSvgPath(invalid));
    CHECK(builder.VerbCount() == 2 && builder.PointCount() == 2 && !builder.Overflowed());
    CHECK(points[0].x == 9 && points[0].y == 8 && points[1].x == 1 && points[1].y == 2);
  }
  CHECK(!builder.AddSvgPath("M0 0 2 3") && builder.Overflowed());
  CHECK(!builder.AddSvgPath("M0 0,L4") && builder.Overflowed() && builder.VerbCount() == 2);
  CHECK(builder.AddSvgPath("M3 4") && builder.VerbCount() == 3);
  std::string oversized = "M0 0";
  for (int i = 0; i < 65535; ++i) {
    oversized += " 0 0";
  }
  builder.Clear();
  CHECK(!builder.AddSvgPath(oversized.c_str()) && builder.Overflowed() && builder.View().Empty());
  return true;
}

class CountingAllocator final : public IAllocator {
 public:
  void* Allocate(const AllocRequest& request) override {
    if (++attempts == fail_at) {
      return nullptr;
    }
    for (Block& block : blocks_) {
      if (block.ptr == nullptr) {
        block = {heap_.Allocate(request), request};
        live += block.ptr != nullptr;
        return block.ptr;
      }
    }
    return nullptr;
  }

  void Deallocate(void* ptr, const AllocRequest& request) override {
    for (Block& block : blocks_) {
      if (block.ptr == ptr && ptr != nullptr) {
        matched &= block.request.bytes == request.bytes &&
                   block.request.alignment == request.alignment &&
                   block.request.domain == request.domain;
        heap_.Deallocate(ptr, block.request);
        block = {};
        --live;
        return;
      }
    }
    matched = false;
  }

  std::size_t attempts = 0;
  std::size_t fail_at = 0;
  std::size_t live = 0;
  bool matched = true;

 private:
  struct Block {
    void* ptr = nullptr;
    AllocRequest request{};
  };

  StdHeapAllocator heap_;
  std::array<Block, 4> blocks_{};
};

bool OwnsSvgPathsTransactionally() {
  CountingAllocator allocator;
  OwnedPath path;
  CHECK(!path.Valid() && path.Version() == 0);
  CHECK(path.Create(allocator, 0, 4) == RenderStatus::kInvalidConfig && allocator.attempts == 0);
  CHECK(path.Create(allocator, 8, 8) == RenderStatus::kOk && path.Version() == 1);
  CHECK(path.Valid() && path.VerbCapacity() == 8 && path.PointCapacity() == 8);
  CHECK(path.Builder().AddSvgPath("M3 5 l2 4z"));
  path.MarkDirty();
  const PathView initial = path.View();
  const auto unchanged = [&] {
    const PathView v = path.View();
    return path.Version() == 2 && v.verbs == initial.verbs && v.points == initial.points &&
           v.verb_count == 3 && v.point_count == 2 && v.points[1].x == 5 && v.points[1].y == 9 &&
           allocator.live == 2 && allocator.matched;
  };
  for (auto change : {0, 1, 2}) {
    for (auto fail : {1, 2}) {
      allocator.fail_at = allocator.attempts + fail;
      const RenderStatus result = change == 0   ? path.Create(allocator, 9, 9)
                                  : change == 1 ? path.Reserve(allocator, 12, 16)
                                                : path.CreateFromSvg(allocator, "M0 0 L4 4");
      CHECK(result == RenderStatus::kScratchExhausted && unchanged());
    }
  }
  const auto attempts = allocator.attempts;
  CHECK(path.CreateFromSvg(allocator, "   ") == RenderStatus::kInvalidConfig);
  CHECK(path.CreateFromSvg(allocator, "M0 0 L2") == RenderStatus::kInvalidConfig);
  CHECK(allocator.attempts == attempts && unchanged());
  CHECK(path.Reserve(allocator, 12, 4, MemoryDomain::kPsramPreferred) == RenderStatus::kOk);
  CHECK(path.Version() == 3 && path.VerbCapacity() == 12 && path.PointCapacity() == 8);
  CHECK(path.View().point_count == 2 && path.View().points[1].y == 9 && allocator.live == 2);
  CHECK(path.CreateFromSvg(allocator, "M0 0L2 3z", 9) == RenderStatus::kOk);
  CHECK(path.Version() == 4 && path.VerbCapacity() == 3 && path.PointCapacity() == 2);
  OwnedPath moved(std::move(path));
  CHECK(!path.Valid() && path.Version() == 0 && moved.Version() == 4);
  CHECK(path.Create(allocator, 4, 4) == RenderStatus::kOk && allocator.live == 4);
  path = std::move(moved);
  CHECK(!moved.Valid() && path.Version() == 4 && allocator.live == 2);
  CHECK(std::as_const(path).Builder().View().points[1].x == 2);
  path.Destroy();
  CHECK(!path.Valid() && path.Version() == 0 && path.View().Empty());
  CHECK(allocator.live == 0 && allocator.matched);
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

bool FillsConvexShapesSymmetrically() {
  VectorFixture f;
  PathBuffer circle, ellipse, round_rect, diamond;
  constexpr PointF kDiamond[] = {{20, 10}, {30, 20}, {20, 30}, {10, 20}};
  CHECK(circle.builder.AddCircle(20, 20, 10));
  CHECK(ellipse.builder.AddEllipse(20, 20, 12, 7));
  CHECK(round_rect.builder.AddRoundRect(7, 12, 26, 16, 5, 4));
  CHECK(diamond.builder.AddPolygon(kDiamond, std::size(kDiamond)));

  AlphaImage non_zero{}, even_odd{};
  for (const PathView path : {circle.View(), ellipse.View(), round_rect.View(), diamond.View()}) {
    f.list.Clear();
    CHECK(f.canvas.FillPath(1, path, kSolid, FillRule::kNonZero));
    CHECK(f.Render(AlphaTarget(non_zero)) == RenderStatus::kOk);
    f.list.Clear();
    CHECK(f.canvas.FillPath(1, path, kSolid, FillRule::kEvenOdd));
    CHECK(f.Render(AlphaTarget(even_odd)) == RenderStatus::kOk);
    CHECK(non_zero == even_odd && At(non_zero, 20, 20) == 255 && At(non_zero, 0, 0) == 0);
    CHECK(std::any_of(non_zero.begin(), non_zero.end(), [](uint8_t alpha) {
      return alpha > 0 && alpha < 255;
    }));
    for (int y = 0; y < kView.height; ++y) {
      for (int x = 0; x < kView.width; ++x) {
        CHECK(At(non_zero, x, y) == At(non_zero, kView.width - 1 - x, y));
        CHECK(At(non_zero, x, y) == At(non_zero, x, kView.height - 1 - y));
      }
    }
  }
  CHECK(At(non_zero, 10, 19) == 128 && At(non_zero, 9, 19) == 0);
  return true;
}

bool FillsCoincidentVerticesAndClippedIntervals() {
  VectorFixture f;
  PathBuffer path;
  AlphaImage pixels{};
  constexpr PointF kTriangle[] = {{18, 10.9375f}, {22, 14.9375f}, {14, 14.9375f}};
  CHECK(path.builder.AddPolygon(kTriangle, std::size(kTriangle)));
  for (FillRule rule : {FillRule::kNonZero, FillRule::kEvenOdd}) {
    f.list.Clear();
    CHECK(f.canvas.FillPath(1, path.View(), kSolid, rule));
    CHECK(f.Render(AlphaTarget(pixels)) == RenderStatus::kOk);
    for (int x = 0; x < kView.width; ++x) {
      CHECK(At(pixels, x, 10) == 0);
    }
    CHECK(At(pixels, 17, 11) == 143 && At(pixels, 18, 11) == 143);
    CHECK(At(pixels, 17, 12) == 255 && At(pixels, 18, 12) == 255);
  }

  path.builder.Clear();
  CHECK(path.builder.AddRect(-2.75f, -3.25f, 6.75f, 5.75f));
  constexpr Point kOrigin{-4, -3};
  for (const Rect clip : {Rect{-3, -2, 10, 6}, Rect{-2, -2, 9, 6}}) {
    Canvas canvas(f.list, clip);
    for (FillRule rule : {FillRule::kNonZero, FillRule::kEvenOdd}) {
      f.list.Clear();
      pixels.fill(0);
      CHECK(canvas.FillPath(1, path.View(), kSolid, rule));
      f.rasterizer.Draw(AlphaTarget(pixels), kOrigin, clip, f.commands[0], nullptr);
      for (int y = 0; y < kView.height; ++y) {
        for (int x = 0; x < kView.width; ++x) {
          const int screen_x = x + kOrigin.x;
          const int screen_y = y + kOrigin.y;
          int alpha = 0;
          if (screen_x >= clip.x && screen_x < 4 && screen_y >= clip.y && screen_y <= 2) {
            const int eighths = (screen_x == -3 ? 3 : 4) * (screen_y == 2 ? 1 : 2);
            alpha = (eighths * 255 + 4) / 8;
          }
          CHECK(At(pixels, x, y) == alpha);
        }
      }
    }
  }
  return true;
}

bool FillsFourCrossingsByWinding() {
  VectorFixture f;
  PathBuffer nested, hole, self_intersection;
  constexpr PointF kReverseInner[] = {{14, 14}, {14, 26}, {26, 26}, {26, 14}};
  constexpr PointF kIntersecting[] = {{28, 12}, {28, 28}, {4, 28},  {4, 4},   {28, 4},
                                      {28, 12}, {36, 12}, {36, 36}, {12, 36}, {12, 12}};
  CHECK(nested.builder.AddRect(6, 6, 28, 28) && nested.builder.AddRect(14, 14, 12, 12));
  CHECK(hole.builder.AddRect(6, 6, 28, 28) &&
        hole.builder.AddPolygon(kReverseInner, std::size(kReverseInner)));
  CHECK(self_intersection.builder.AddPolygon(kIntersecting, std::size(kIntersecting)));
  struct Case {
    PathView path;
    Rect first;
    Rect second;
    int second_direction;
  };
  const Case cases[] = {
      {nested.View(), {6, 6, 28, 28}, {14, 14, 12, 12}, 1},
      {hole.View(), {6, 6, 28, 28}, {14, 14, 12, 12}, -1},
      {self_intersection.View(), {4, 4, 24, 24}, {12, 12, 24, 24}, 1},
  };
  AlphaImage pixels{};
  for (const auto& test : cases) {
    for (FillRule rule : {FillRule::kNonZero, FillRule::kEvenOdd}) {
      f.list.Clear();
      CHECK(f.canvas.FillPath(1, test.path, kSolid, rule));
      CHECK(f.Render(AlphaTarget(pixels)) == RenderStatus::kOk);
      for (int16_t y = 0; y < kView.height; ++y) {
        for (int16_t x = 0; x < kView.width; ++x) {
          const Rect pixel{x, y, 1, 1};
          const int winding = test.first.Contains(pixel) +
                              test.second.Contains(pixel) * test.second_direction;
          const bool filled = rule == FillRule::kNonZero ? winding != 0 : (winding & 1) != 0;
          CHECK(At(pixels, x, y) == (filled ? 255 : 0));
        }
      }
    }
  }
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

bool CutsPatternInLocalSpace() {
  VectorFixture f;
  PathBuffer path;
  AlphaImage pixels{};
  StrokePattern pattern{.dashes = {6, 4}, .dash_count = 2, .dash_offset = 2};
  StrokeStyle style{2, 4, LineCap::kButt, LineJoin::kMiter, &pattern};
  const auto draw = [&](Matrix2D transform = {}) {
    f.list.Clear();
    return f.canvas.StrokePath(1, path.View(), kSolid, style, transform) &&
           f.Render(AlphaTarget(pixels)) == RenderStatus::kOk;
  };
  CHECK(path.builder.AddSvgPath("M4 12H36"));
  CHECK(draw());
  CHECK(At(pixels, 4, 11) == 255 && At(pixels, 7, 11) == 255 && At(pixels, 8, 11) == 0);
  CHECK(At(pixels, 11, 11) == 0 && At(pixels, 12, 11) == 255);
  const AlphaImage forward = pixels;
  pattern.dash_offset = -8;
  CHECK(draw() && pixels == forward);
  pattern.dash_offset = 22;
  CHECK(draw() && pixels == forward);
  CHECK(draw(Matrix2D::Scale(0.5f, 2)));
  for (int x = 0; x < kView.width / 2; ++x) {
    CHECK(At(pixels, x, 22) == At(forward, 2 * x, 11));
  }

  pattern = {.dashes = {4, 2, 3}, .dash_count = 3};
  CHECK(draw());
  CHECK(At(pixels, 4, 11) == 255 && At(pixels, 8, 11) == 0 && At(pixels, 10, 11) == 255);
  CHECK(At(pixels, 13, 11) == 0 && At(pixels, 17, 11) == 255 && At(pixels, 19, 11) == 0);
  CHECK(At(pixels, 22, 11) == 255);
  pattern = {.dashes = {0, 6}, .dash_count = 2};
  style.cap = LineCap::kRound;
  CHECK(draw() && At(pixels, 4, 11) > 0 && At(pixels, 7, 11) == 0 && At(pixels, 10, 11) > 0);
  style.cap = LineCap::kButt;
  CHECK(draw() && At(pixels, 4, 11) == 0 && At(pixels, 10, 11) == 0);

  pattern = {.dashes = {6, 4},
             .dash_count = 2,
             .dash_offset = 2,
             .trim_start = 0.375f,
             .trim_end = 0.75f,
             .trim_offset = 1.5f};
  CHECK(draw());
  CHECK(At(pixels, 32, 11) == 255 && At(pixels, 35, 11) == 255 && At(pixels, 31, 11) == 0);
  CHECK(At(pixels, 4, 11) == 255 && At(pixels, 7, 11) == 255 && At(pixels, 8, 11) == 0);

  path.builder.Clear();
  CHECK(path.builder.AddSvgPath("M8 8H24V24H8Z"));
  style.width = 4;
  pattern = {.dashes = {10, 4},
             .dash_count = 2,
             .dash_offset = 2,
             .trim_start = 0.375f,
             .trim_end = 0.625f,
             .trim_offset = 1.5625f};
  CHECK(draw() && At(pixels, 6, 6) == 255 && At(pixels, 7, 10) == 255);
  CHECK(At(pixels, 11, 8) == 255 && At(pixels, 14, 8) == 0 && At(pixels, 16, 8) == 255);
  pattern.dash_count = 0;
  pattern.trim_start = 1;
  pattern.trim_end = 0;
  CHECK(draw() && At(pixels, 6, 6) == 255 && At(pixels, 23, 25) == 255);
  pattern.trim_end = 1;
  CHECK(draw() && f.list.Count() == 0);
  pattern.dash_count = 9;
  CHECK(!draw());
  pattern.dash_count = 2;
  pattern.dashes[0] = -1;
  CHECK(!draw());
  pattern.dashes[0] = 0;
  pattern.dashes[1] = 0;
  CHECK(!draw());
  pattern.dashes[0] = std::numeric_limits<float>::max();
  pattern.dashes[1] = pattern.dashes[0];
  CHECK(!draw());
  pattern.dashes[0] = 1;
  pattern.dashes[1] = 1;
  pattern.trim_offset = std::numeric_limits<float>::quiet_NaN();
  CHECK(!draw());
  return true;
}

bool CapsPatternIntervals() {
  VectorFixture f;
  PathBuffer path;
  CHECK(path.builder.AddSvgPath("M4 14H36"));
  StrokePattern pattern{.dashes = {0.0078125f, 0.0078125f}, .dash_count = 2};
  const auto record = [&] {
    f.list.Clear();
    return f.canvas.StrokePath(1, path.View(), kSolid, {.pattern = &pattern});
  };
  alignas(std::max_align_t) std::byte scratch[192 * 1024];
  f.rasterizer.SetVectorScratch({scratch, sizeof(scratch)});
  AlphaImage pixels{};
  CHECK(record() && f.Render(AlphaTarget(pixels)) == RenderStatus::kOk);
  pattern.dashes[0] = pattern.dashes[1] = 0.0078f;
  CHECK(record() && f.Render(AlphaTarget(pixels)) == RenderStatus::kScratchExhausted);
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

bool SolidSpansPreservePartialCoverage() {
  VectorFixture f;
  PathBuffer path;
  CHECK(path.builder.AddRect(1.5f, 1, 34, 3));
  constexpr Color kBackground = Color::FromHex(0x0000ff);
  for (const auto format : {PixelFormat::kRgb565, PixelFormat::kRgb565Swapped}) {
    std::array<uint16_t, kView.Area()> pixels{};
    const Surface target{pixels.data(), kView.width, kView.height, kView.width, format};
    const auto encode = [&](Color color) {
      return format == PixelFormat::kRgb565 ? color.ToRgb565() : color.ToRgb565Swapped();
    };
    const auto draw = [&](uint8_t paint_alpha, uint8_t opacity) {
      f.list.Clear();
      return f.canvas.FillPath(1, path.View(), Paint::Solid(Color::FromHex(0xff0000, paint_alpha)),
                               FillRule::kNonZero, {}, 0, BlendMode::kSrcOver, opacity) &&
             f.Render(target, kBackground) == RenderStatus::kOk;
    };
    CHECK(draw(255, 255));
    CHECK(At(pixels, 0, 2) == encode(kBackground));
    CHECK(At(pixels, 1, 2) == encode({128, 0, 127}));
    CHECK(At(pixels, 16, 2) == encode(kRed) && At(pixels, 34, 2) == encode(kRed));
    CHECK(At(pixels, 35, 2) == encode({128, 0, 127}));
    for (const bool alpha_in_paint : {true, false}) {
      CHECK(draw(alpha_in_paint ? 128 : 255, alpha_in_paint ? 255 : 128));
      CHECK(At(pixels, 1, 2) == encode({64, 0, 191}));
      CHECK(At(pixels, 16, 2) == encode({128, 0, 127}));
    }
  }
  return true;
}

bool GradientSpansMatchClippedReplay() {
  VectorFixture f;
  PathBuffer path;
  CHECK(path.builder.AddRect(0, 0, kView.width, kView.height));
  ArgbImage full{};
  const auto render = [&](Paint paint) {
    f.list.Clear();
    CHECK(f.canvas.FillPath(1, path.View(), paint));
    CHECK(f.Render(ArgbTarget(full)) == RenderStatus::kOk);
    ArgbImage clipped{};
    for (const Rect clip : {Rect{0, 0, 7, 40}, Rect{7, 0, 12, 40}, Rect{19, 0, 21, 40}}) {
      f.rasterizer.Draw(ArgbTarget(clipped), {}, clip, *f.list.Data(), nullptr);
    }
    CHECK(full == clipped);
    return true;
  };
  LinearGradient linear{
      .p1 = {7, 0}, .stops = {{0, kBlack}, {1, kWhite}}, .stop_count = 2,
      .local_transform = {1, 0, -0.25f, 1}};
  for (const SpreadMode spread : {SpreadMode::kClamp, SpreadMode::kRepeat, SpreadMode::kReflect}) {
    linear.spread = spread;
    CHECK(render(Paint::Linear(&linear)));
    for (int x = 0; x < kView.width; ++x) {
      float t = (x + 0.5f + 0.25f * 6.5f) / 7;
      if (spread == SpreadMode::kRepeat) {
        t -= std::floor(t);
      } else if (spread == SpreadMode::kReflect) {
        t = 1 - std::abs(std::fmod(t, 2.0f) - 1);
      } else {
        t = std::clamp(t, 0.0f, 1.0f);
      }
      CHECK(std::abs(static_cast<int>(At(full, x, 6) & 255) - std::lround(t * 255)) <= 1);
    }
  }

  RadialGradient radial{.center = {13.5f, 6.5f},
                       .radius = 23,
                       .stops = {{0, kBlack}, {1, kWhite}},
                       .stop_count = 2};
  CHECK(render(Paint::Radial(&radial)));
  for (int x = 0; x < kView.width; ++x) {
    const auto expected = std::lround(std::min(1.0f, std::abs(x - 13) / 23.0f) * 255);
    CHECK(std::abs(static_cast<int>(At(full, x, 6) & 255) - expected) <= 1);
  }
  radial.center.x = -0x1p70f;
  radial.radius = 0x1p71f;
  CHECK(render(Paint::Radial(&radial)) && At(full, 19, 6) == 0xff808080);
  radial.radius = 0;
  CHECK(render(Paint::Radial(&radial)) && At(full, 19, 6) == 0xffffffff);
  return true;
}

bool SamplesConicGradient() {
  constexpr float kPi = std::numbers::pi_v<float>;
  VectorFixture f;
  PathBuffer path;
  CHECK(path.builder.AddRect(0, 0, kView.width, kView.height));
  ConicGradient gradient{.center = {10.5f, 10.5f},
                         .sweep_angle_rad = kPi,
                         .stops = {{1, kWhite}, {0, kBlack}},
                         .stop_count = 2};
  const auto record = [&](bool dither = false) {
    f.list.Clear();
    return f.canvas.FillPath(1, path.View(), Paint::Conic(&gradient), FillRule::kNonZero, {}, 0,
                             BlendMode::kSrc, 255, dither);
  };
  ArgbImage argb{};
  const auto draw = [&] { return record() && f.Render(ArgbTarget(argb)) == RenderStatus::kOk; };
  CHECK(draw() && At(argb, 10, 10) == 0xff000000 && At(argb, 18, 10) == 0xff000000);
  CHECK(At(argb, 10, 18) == 0xff808080 && At(argb, 2, 10) == 0xffffffff);
  CHECK(At(argb, 10, 2) == 0xffffffff);
  gradient.sweep_angle_rad = -kPi;
  CHECK(draw() && At(argb, 10, 2) == 0xff808080 && At(argb, 10, 18) == 0xffffffff);
  gradient.sweep_angle_rad = -0.0f;
  CHECK(draw() && At(argb, 10, 10) == 0xffffffff && At(argb, 10, 18) == 0xffffffff);
  gradient.sweep_angle_rad = 2 * kPi;
  CHECK(draw());
  CHECK((At(argb, 10, 18) & 0xff) == 64);
  CHECK((At(argb, 2, 10) & 0xff) == 128);
  CHECK((At(argb, 38, 11) & 0xff) <= 2 && (At(argb, 38, 9) & 0xff) >= 253);
  gradient.start_angle_rad = kPi;
  CHECK(draw() && At(argb, 2, 10) == 0xff000000);
  CHECK((At(argb, 0, 9) & 0xff) <= 5 && (At(argb, 0, 11) & 0xff) >= 250);
  gradient.start_angle_rad = 0;
  gradient.sweep_angle_rad = kPi / 2;
  gradient.spread = SpreadMode::kRepeat;
  CHECK(draw() && At(argb, 10, 2) == 0xff000000);
  gradient.spread = SpreadMode::kReflect;
  CHECK(draw() && At(argb, 10, 2) == 0xffffffff && At(argb, 2, 10) == 0xff000000);
  gradient.spread = SpreadMode::kClamp;
  gradient.sweep_angle_rad = 2 * kPi;
  gradient.center = {};
  gradient.local_transform =
      Matrix2D::Multiply(Matrix2D::Translate(12.5f, 13.5f), Matrix2D::Rotate(kPi / 2));
  CHECK(draw() && At(argb, 6, 13) == 0xff404040);
  gradient.local_transform = {};
  gradient.stops[0].color = gradient.stops[1].color = Color::FromHex(0x7a7a7a);
  std::array<uint16_t, kView.Area()> rgb{}, swapped{};
  CHECK(record(true));
  CHECK(f.Render({rgb.data(), kView.width, kView.height, kView.width}) == RenderStatus::kOk);
  CHECK(f.Render({swapped.data(), kView.width, kView.height, kView.width,
                  PixelFormat::kRgb565Swapped}) == RenderStatus::kOk);
  CHECK(At(rgb, 0, 0) == Color::FromHex(0x7a7a7a).ToRgb565());
  CHECK(At(rgb, 1, 0) == Color::FromRgb(126, 124, 126).ToRgb565());
  CHECK(At(rgb, 1, 1) == Color::FromRgb(124, 123, 124).ToRgb565());
  for (std::size_t i = 0; i < rgb.size(); ++i) {
    CHECK(swapped[i] == static_cast<uint16_t>((rgb[i] << 8) | (rgb[i] >> 8)));
  }
  gradient.stops[0].color = gradient.stops[1].color = Color::FromHex(0xa06020, 128);
  CHECK(draw() && At(argb, 10, 10) == 0x80503010);
  gradient.start_angle_rad = std::numeric_limits<float>::infinity();
  CHECK(!record() && !f.canvas.FillPath(1, path.View(), Paint::Conic(nullptr)));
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

bool RepeatPatternGuardsIntegerConversion() {
  VectorFixture f;
  PathBuffer path;
  ArgbImage pixels{};
  CHECK(path.builder.AddRect(0, 0, kView.width, kView.height));
  constexpr int16_t kTileWidth = 512;
  std::array<uint32_t, kTileWidth * 2> texels;
  for (std::size_t i = 0; i < texels.size(); ++i) {
    texels[i] = 0xff000000u | static_cast<uint32_t>(i);
  }
  SurfacePattern pattern{.surface = SurfaceView::FromArgb8888(texels.data(), kTileWidth, 2,
                                                              kTileWidth),
                         .tile_x = TileMode::kRepeat,
                         .tile_y = TileMode::kRepeat,
                         .sample_mode = SampleMode::kNearest};
  const auto draw = [&] {
    f.list.Clear();
    return f.canvas.FillPath(1, path.View(), Paint::Pattern(&pattern)) &&
           f.Render(ArgbTarget(pixels)) == RenderStatus::kOk;
  };
  const auto wraps_correctly = [&](float translate) {
    pattern.local_transform = Matrix2D::Translate(translate, 1);
    CHECK(draw());
    for (int x = 0; x < kView.width; ++x) {
      const float floor = std::floor(x + 0.5f - translate);
      const int wrapped = static_cast<int>(std::fmod(floor, pattern.surface.width));
      const int tx = wrapped < 0 ? wrapped + pattern.surface.width : wrapped;
      CHECK(At(pixels, x, 0) == texels[kTileWidth + tx]);
    }
    return true;
  };
  CHECK(wraps_correctly(17) && wraps_correctly(0.5f));
  constexpr float kLimit = 0x1p31f;
  for (const float sign : {-1.0f, 1.0f}) {
    CHECK(wraps_correctly(sign * std::nextafter(kLimit, 0.0f)));
    CHECK(wraps_correctly(sign * kLimit));
    CHECK(wraps_correctly(sign * std::nextafter(kLimit, 0x1p32f)));
  }
  pattern.surface.width = 3;
  CHECK(wraps_correctly(17) && wraps_correctly(kLimit));
  pattern.surface.width = kTileWidth;
  pattern.local_transform = Matrix2D::Scale(0x1p-126f, 0x1p126f);
  CHECK(draw() && At(pixels, 0, 0) == texels[0] && At(pixels, 39, 0) == 0);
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
  const AlphaMaskDesc mask{SurfaceView::FromSurface(mask_target), {8, 8}, 31};
  CHECK(f.canvas.SetAlphaMask(&mask));
  const ClipGuard guard = f.canvas.EnterClipScope(kView);
  f.canvas.ClearAlphaMask();
  CHECK(f.canvas.FillPath(1, path.View(), Paint::Solid(kRed)));
  f.canvas.ExitClipScope(guard);
  const AlphaMaskDesc invalid{};
  CHECK(!f.canvas.SetAlphaMask(&invalid));
  LinearGradient linear{.p1 = {40, 0}, .stops = {{0, kBlack}, {1, kBlue}}, .stop_count = 2};
  CHECK(f.canvas.FillPath(2, path.View(), Paint::Linear(&linear), FillRule::kNonZero, {}, 0,
                          BlendMode::kSrc));
  CHECK(f.commands[0].alpha_mask == nullptr);
  CHECK(f.commands[1].alpha_mask == &mask);
  ArgbImage argb{};
  CHECK(f.Render(ArgbTarget(argb)) == RenderStatus::kOk);
  CHECK(At(argb, 5, 5) == 0 && At(argb, 8, 8) == 0);
  CHECK(At(argb, 16, 16) == 0xff000069);
  CHECK(f.Render(mask_target) == RenderStatus::kInvalidConfig);
  CHECK(mask_data[8 * kView.width + 8] == 255);

  f.list.Clear();
  f.canvas.ClearAlphaMask();
  const SurfacePattern alias{.surface = SurfaceView::FromSurface(ArgbTarget(argb))};
  CHECK(f.canvas.FillPath(1, path.View(), Paint::Pattern(&alias)));
  CHECK(f.Render(ArgbTarget(argb)) == RenderStatus::kInvalidConfig);
  CHECK(At(argb, 5, 5) == 0 && At(argb, 16, 16) == 0xff000069);
  return true;
}

bool RejectsAliasesWithBorrowedVectorInputs() {
  VectorFixture f;
  PathVerb verbs[]{PathVerb::kMoveTo, PathVerb::kLineTo, PathVerb::kLineTo, PathVerb::kClose};
  PointF points[]{{1, 1}, {9, 1}, {9, 9}};
  const PathView path{verbs, points, std::size(verbs), std::size(points)};
  LinearGradient linear{.p1 = {9, 0}, .stops = {{0, kRed}, {1, kBlue}}, .stop_count = 2};
  RadialGradient radial{.radius = 9, .stops = {{0, kRed}, {1, kBlue}}, .stop_count = 2};
  ConicGradient conic{.stops = {{0, kRed}, {1, kBlue}}, .stop_count = 2};
  uint8_t pattern_pixel = 255;
  SurfacePattern pattern{.surface = SurfaceView::FromAlpha8(&pattern_pixel, 1, 1, 1)};
  StrokePattern stroke{.dashes = {3, 2}, .dash_count = 2};

  const auto rejects_overlap = [&](auto& resource) {
    std::array<std::byte, sizeof(resource)> before;
    std::memcpy(before.data(), &resource, before.size());
    uint8_t* last_byte = reinterpret_cast<uint8_t*>(&resource) + before.size() - 1;
    const Surface aliased = Surface::FromAlpha8(last_byte, 1, 1, 1);
    CHECK(f.Render(aliased, kWhite) == RenderStatus::kInvalidConfig);
    CHECK(std::memcmp(&resource, before.data(), before.size()) == 0);
#if MCUI_RENDER_EFFECTS
    CHECK(f.canvas.CustomPixelPass(2, kView, [](const PixelPassContext&) {
      return RenderStatus::kOk;
    }));
    uint8_t pixel = 123;
    const Surface target = Surface::FromAlpha8(&pixel, 1, 1, 1);
    CHECK(RenderToSurface(f.rasterizer, target, f.list, kWhite, true, nullptr,
                          {&resource, sizeof(resource)}) == RenderStatus::kInvalidConfig);
    CHECK(pixel == 123 && std::memcmp(&resource, before.data(), before.size()) == 0);
    CHECK(f.list.Count() == 2);
#endif
    f.list.Clear();
    return true;
  };
  CHECK(f.canvas.FillPath(1, path, kSolid) && rejects_overlap(verbs));
  CHECK(f.canvas.FillPath(1, path, kSolid) && rejects_overlap(points));
  CHECK(f.canvas.FillPath(1, path, Paint::Linear(&linear)) && rejects_overlap(linear));
  CHECK(f.canvas.FillPath(1, path, Paint::Radial(&radial)) && rejects_overlap(radial));
  CHECK(f.canvas.FillPath(1, path, Paint::Conic(&conic)) && rejects_overlap(conic));
  CHECK(f.canvas.FillPath(1, path, Paint::Pattern(&pattern)) && rejects_overlap(pattern));
  CHECK(f.canvas.FillPath(1, path, Paint::Pattern(&pattern)) && rejects_overlap(pattern_pixel));
  CHECK(f.canvas.StrokePath(1, path, kSolid, {.pattern = &stroke}) && rejects_overlap(stroke));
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

bool DiffsNewPaintsWithoutReadingHistoricalResources() {
  VectorFixture f;
  PathBuffer path;
  CHECK(path.builder.AddSvgPath("M6 6H26V26H6Z"));
  DrawCmd history[12]{};
  std::array<uint16_t, kView.Area()> backbuffer{};
  HeadlessBackend backend({.width = kView.width, .height = kView.height});
  Compositor compositor(
      backend, f.rasterizer,
      {.primary_surface = {backbuffer.data(), kView.width, kView.height, kView.width},
       .prev_cmd_storage = history,
       .prev_cmd_capacity = std::size(history)});
  const StrokePattern original{.dashes = {6, 4}, .dash_count = 2};
  const ConicGradient sweep{.center = {16, 16}, .stops = {{0, kBlue}, {1, kRed}}, .stop_count = 2};
  const auto record = [&](const StrokePattern& pattern, const ConicGradient& gradient) {
    f.list.Clear();
    return f.canvas.StrokePath(1, path.View(), Paint::Conic(&gradient),
                               {.width = 4, .pattern = &pattern});
  };
  {
    const StrokePattern pattern = original;
    const ConicGradient gradient = sweep;
    CHECK(record(pattern, gradient));
    CHECK(compositor.RenderFrame(f.list).status == RenderStatus::kOk);
    CHECK(backend.Framebuffer()[5 * kView.width + 8] != kBlack.ToRgb565());
  }
  auto heap_pattern = std::make_unique<StrokePattern>(original);
  auto heap_gradient = std::make_unique<ConicGradient>(sweep);
  CHECK(record(*heap_pattern, *heap_gradient));
  CHECK(compositor.RenderFrame(f.list).status == RenderStatus::kIdle);
  heap_gradient.reset();
  heap_pattern.reset();

  auto pattern = original;
  auto gradient = sweep;
  CHECK(record(pattern, gradient) && compositor.RenderFrame(f.list).status == RenderStatus::kIdle);
  pattern.dashes[7] = std::numeric_limits<float>::quiet_NaN();
  CHECK(record(pattern, gradient) && compositor.RenderFrame(f.list).status == RenderStatus::kIdle);
  const StrokePattern same = pattern;
  CHECK(record(same, gradient) && compositor.RenderFrame(f.list).status == RenderStatus::kIdle);
  for (float StrokePattern::* member : {&StrokePattern::dash_offset, &StrokePattern::trim_start,
                                        &StrokePattern::trim_end, &StrokePattern::trim_offset}) {
    pattern.*member = 0.25f;
    CHECK(record(pattern, gradient) && compositor.RenderFrame(f.list).status == RenderStatus::kOk);
    pattern.*member = original.*member;
    CHECK(record(pattern, gradient) && compositor.RenderFrame(f.list).status == RenderStatus::kOk);
  }
  pattern.dashes[1] = 5;
  CHECK(record(pattern, gradient) && compositor.RenderFrame(f.list).status == RenderStatus::kOk);
  pattern.dash_count = 1;
  CHECK(record(pattern, gradient) && compositor.RenderFrame(f.list).status == RenderStatus::kOk);
  gradient.start_angle_rad = 0.5f;
  CHECK(record(pattern, gradient) && compositor.RenderFrame(f.list).status == RenderStatus::kOk);
  gradient.sweep_angle_rad = -1.0f;
  CHECK(record(pattern, gradient) && compositor.RenderFrame(f.list).status == RenderStatus::kOk);
  return true;
}

bool SignedZeroInConicGradientKeepsFrameIdle() {
  VectorFixture f;
  PathBuffer path;
  CHECK(path.builder.AddRect(4, 4, 20, 20));
  ConicGradient gradient{.center = {14, 14}, .start_angle_rad = +0.0f,
                         .stops = {{0, kRed}, {1, kBlue}}, .stop_count = 2};
  DrawCmd history[1]{};
  uint16_t pixels[kView.Area()]{};
  HeadlessBackend backend({.width = kView.width, .height = kView.height});
  Compositor compositor(backend, f.rasterizer,
                        {.primary_surface = {pixels, kView.width, kView.height, kView.width},
                         .prev_cmd_storage = history,
                         .prev_cmd_capacity = std::size(history)});
  ArgbImage positive{}, negative{};
  CHECK(f.canvas.FillPath(1, path.View(), Paint::Conic(&gradient)));
  CHECK(f.Render(ArgbTarget(positive)) == RenderStatus::kOk && At(positive, 5, 5) != 0);
  CHECK(compositor.RenderFrame(f.list).status == RenderStatus::kOk);
  const DrawCmd first = f.commands[0];

  gradient.start_angle_rad = -0.0f;
  f.list.Clear();
  CHECK(f.canvas.FillPath(1, path.View(), Paint::Conic(&gradient)));
  CHECK(f.Render(ArgbTarget(negative)) == RenderStatus::kOk && positive == negative);
  CHECK(DrawCmdContentEquals(first, f.commands[0]));
  const auto idle = compositor.RenderFrame(f.list);
  CHECK(idle.status == RenderStatus::kIdle && idle.dirty_rect_count == 0 && idle.dirty_pixels == 0);
  return true;
}

bool MaskPremultipliesBeforeScaling() {
  VectorFixture f;
  PathBuffer path;
  CHECK(path.builder.AddRect(0, 0, 10, 10));
  constexpr uint8_t alpha[] = {0, 128, 255};
  const AlphaMaskDesc mask{SurfaceView::FromAlpha8(alpha, 3, 1, 3), {3, 3}};
  CHECK(f.canvas.SetAlphaMask(&mask));
  const auto paint = Paint::Solid(Color::FromRgb(29, 0, 0, 128));
  CHECK(f.canvas.FillPath(1, path.View(), paint));
  ArgbImage pixels{};
  CHECK(f.Render(ArgbTarget(pixels)) == RenderStatus::kOk);
  CHECK(At(pixels, 2, 3) == 0 && At(pixels, 3, 3) == 0 && At(pixels, 4, 3) == 0x40080000 &&
        At(pixels, 5, 3) == 0x800f0000 && At(pixels, 6, 3) == 0);

  constexpr BlendMode modes[] = {BlendMode::kSrc,
#if MCUI_RENDER_EFFECTS
                                 BlendMode::kDstIn, BlendMode::kSrcIn,
#endif
  };
  for (const auto mode : modes) {
    f.list.Clear();
    CHECK(f.canvas.FillPath(1, path.View(), paint, FillRule::kNonZero, {}, 0, mode));
    CHECK(f.commands[0].bounds.Contains({2, 3, 5, 1}));
    CHECK(f.Render(ArgbTarget(pixels), kWhite) == RenderStatus::kOk);
    CHECK(At(pixels, 2, 3) == 0 && At(pixels, 3, 3) == 0 && At(pixels, 6, 3) == 0 &&
          At(pixels, 18, 3) == 0xffffffff);
#if MCUI_RENDER_EFFECTS
    CHECK(At(pixels, 4, 3) == (mode == BlendMode::kDstIn ? 0x40404040 : 0x40080000));
#else
    CHECK(At(pixels, 4, 3) == 0x40080000);
#endif
  }
  f.list.Clear();
  CHECK(f.canvas.FillPath(1, path.View(), paint, FillRule::kNonZero, {}, 0, BlendMode::kSrc, 0));
  CHECK(f.Render(ArgbTarget(pixels), kWhite) == RenderStatus::kOk);
  CHECK(At(pixels, 4, 3) == 0 && At(pixels, 5, 3) == 0);
  return true;
}

bool PaintAddressesDoNotAffectDiff() {
  struct Descriptors {
    LinearGradient linear{.p1 = {20, 0}, .stops = {{0, kRed}, {1, kBlue}}, .stop_count = 2};
    RadialGradient radial{.center = {9, 9}, .radius = 12,
                           .stops = {{0, kRed}, {1, kBlue}}, .stop_count = 2};
    ConicGradient conic{.center = {8, 8}, .stops = {{0, kRed}, {1, kBlue}}, .stop_count = 2};
    SurfacePattern pattern;
    StrokePattern stroke{.dashes = {3, 2}, .dash_count = 2};
  };
  constexpr uint32_t bitmap[] = {0xff99aabb};
  auto first = std::make_unique<Descriptors>();
  first->pattern.surface = SurfaceView::FromArgb8888(bitmap, 1, 1, 1);
  const auto second = std::make_unique<Descriptors>(*first);
  VectorFixture f;
  PathBuffer path;
  CHECK(path.builder.AddRect(4, 4, 20, 20));
  DrawCmd history[std::size(f.commands)]{};
  uint16_t pixels[kView.Area()]{};
  HeadlessBackend backend({.width = kView.width, .height = kView.height});
  Compositor compositor(backend, f.rasterizer,
                        {.primary_surface = {pixels, kView.width, kView.height, kView.width},
                         .prev_cmd_storage = history,
                         .prev_cmd_capacity = std::size(history)});
  const auto record = [&](const Descriptors& paint) {
    f.list.Clear();
    return f.canvas.FillPath(1, path.View(), Paint::Linear(&paint.linear)) &&
           f.canvas.FillPath(2, path.View(), Paint::Radial(&paint.radial)) &&
           f.canvas.FillPath(3, path.View(), Paint::Conic(&paint.conic)) &&
           f.canvas.FillPath(4, path.View(), Paint::Pattern(&paint.pattern)) &&
           f.canvas.StrokePath(5, path.View(), kSolid,
                               {2, 4, LineCap::kButt, LineJoin::kMiter, &paint.stroke});
  };
  CHECK(record(*first) && compositor.RenderFrame(f.list).status == RenderStatus::kOk);
  first.reset();
  CHECK(record(*second));
  const auto idle = compositor.RenderFrame(f.list);
  CHECK(idle.status == RenderStatus::kIdle && idle.dirty_pixels == 0);
  second->linear.p1.x += 1;
  CHECK(record(*second) && compositor.RenderFrame(f.list).status == RenderStatus::kOk);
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
  const AlphaMaskDesc mask{SurfaceView::FromAlpha8(coverage.data(), kWidth, kHeight, kWidth)};
  CHECK(canvas.SetAlphaMask(&mask));
  ConicGradient gradient{.center = {130, 18}, .stops = {{0, kRed}, {1, kBlue}}, .stop_count = 2};
  CHECK(canvas.FillPath(1, path.View(), Paint::Conic(&gradient), FillRule::kEvenOdd, {}, 0,
                        BlendMode::kSrcOver, 255, true));
  const StrokePattern pattern{.dashes = {7, 4, 3},
                              .dash_count = 3,
                              .dash_offset = -5,
                              .trim_start = 0.125f,
                              .trim_end = 0.875f,
                              .trim_offset = 0.75f};
  const StrokeStyle style{3.5f, 3, LineCap::kRound, LineJoin::kRound, &pattern};
  CHECK(canvas.StrokePath(2, path.View(), kSolid, style, Matrix2D::Scale(0.94f, 1.05f), 0,
                          BlendMode::kSrcOver, 176, true));
  CHECK(f.rasterizer.PrepareFrame(f.list, view) == RenderStatus::kOk);
  const std::size_t required_scratch = f.rasterizer.LastVectorScratchPeakBytes();
  f.rasterizer.SetVectorScratch({f.scratch, required_scratch});
  DrawCmd prev_a[12]{}, prev_b[12]{}, prev_c[12]{};
  uint16_t direct_pixels[kWidth * kHeight]{}, strip_a[kWidth * kStrip]{},
      strip_b[kWidth * kStrip]{}, narrow[kNarrow * kStrip]{};
  uint16_t reference[kWidth * kHeight]{};
  alignas(std::max_align_t) std::byte reference_scratch[48 * 1024];
  SoftwareRasterizer reference_rasterizer;
  reference_rasterizer.SetVectorScratch({reference_scratch, sizeof(reference_scratch)});
  CHECK(RenderToSurface(reference_rasterizer, {reference, kWidth, kHeight, kWidth}, f.list,
                        kBlack) == RenderStatus::kOk);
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
  CHECK(std::equal(std::begin(reference), std::end(reference), direct_pixels));
  CHECK(std::equal(std::begin(direct_pixels), std::end(direct_pixels), strips.Framebuffer()));
  CHECK(std::equal(std::begin(direct_pixels), std::end(direct_pixels), tiles.Framebuffer()));
  return true;
}

bool MatchesConicAcrossTargetFormats() {
  constexpr int16_t kWidth = 48;
  constexpr int16_t kHeight = 48;
  constexpr int16_t kStrip = 16;
  const Rect screen{0, 0, kWidth, kHeight};
  VectorFixture f;
  Canvas canvas(f.list, screen);
  PathBuffer path;
  CHECK(path.builder.AddEllipse(24.4f, 25, 22, 19));
  const ConicGradient gradient{
      .center = {18.5f, 23.5f},
      .start_angle_rad = -0.63f,
      .sweep_angle_rad = -2.8f,
      .stops = {{0, Color::FromHex(0xdd8534, 123)}, {1, Color::FromHex(0x29777c)}},
      .stop_count = 2,
      .spread = SpreadMode::kReflect};
  CHECK(canvas.FillPath(1, path.View(), Paint::Conic(&gradient), FillRule::kNonZero, {}, 0,
                        BlendMode::kSrcOver, 255, true));
  for (const PixelFormat format :
       {PixelFormat::kRgb565, PixelFormat::kRgb565Swapped, PixelFormat::kArgb8888}) {
    const int32_t stride = kWidth * BytesPerPixel(format);
    std::array<uint32_t, kWidth * kHeight> whole{}, tiled{};
    CHECK(RenderToSurface(f.rasterizer,
                          Surface::FromBytes(whole.data(), kWidth, kHeight, stride, format), f.list,
                          kTransparent) == RenderStatus::kOk);
    auto* bytes = reinterpret_cast<uint8_t*>(tiled.data());
    for (int16_t y = 0; y < kHeight; y += kStrip) {
      const Rect clip{0, y, kWidth, kStrip};
      const Surface target = Surface::FromBytes(bytes + stride * y, kWidth, kStrip, stride, format);
      f.rasterizer.Draw(target, {0, y}, clip, f.commands[0], nullptr);
    }
    CHECK(whole == tiled);
  }
  return true;
}

bool MeasuresScratchForVisibleWidth() {
  constexpr Rect kWideView{0, 0, 466, 40};
  constexpr Rect kNarrowPath{200, 4, 12, 31};
  VectorFixture f;
  Canvas canvas(f.list, kWideView);
  PathBuffer path;
  CHECK(path.builder.AddRect(0, kNarrowPath.y, kNarrowPath.width, kNarrowPath.height));
  CHECK(canvas.FillPath(1, path.View(), kSolid, FillRule::kNonZero, Matrix2D::Scale(40, 1)));
  CHECK(f.commands[0].bounds.width == kWideView.width);
  CHECK(f.rasterizer.PrepareFrame(f.list, kWideView) == RenderStatus::kOk);
  const std::size_t wide_peak = f.rasterizer.LastVectorScratchPeakBytes();

  f.list.Clear();
  CHECK(canvas.FillPath(1, path.View(), kSolid, FillRule::kNonZero,
                        Matrix2D::Translate(kNarrowPath.x, 0)));
  const Rect bounds = f.commands[0].bounds;
  CHECK(bounds.width == kNarrowPath.width + 2);
  std::array<uint16_t, kWideView.Area()> reference{}, direct{}, tiled{};
  const Surface reference_target{reference.data(), kWideView.width, kWideView.height,
                                 kWideView.width};
  CHECK(f.Render(reference_target, kBlack) == RenderStatus::kOk);
  const std::size_t peak = f.rasterizer.LastVectorScratchPeakBytes();
  CHECK(peak > 1 && peak < wide_peak);
  const std::size_t coverage_savings = (kWideView.width - bounds.width) * sizeof(float);
  CHECK(wide_peak - peak == coverage_savings);
  for (int16_t y = 0; y < kWideView.height; ++y) {
    for (int16_t x = 0; x < kWideView.width; ++x) {
      CHECK(reference[y * kWideView.width + x] ==
            (kNarrowPath.Contains({x, y, 1, 1}) ? kWhite.ToRgb565() : kBlack.ToRgb565()));
    }
  }

  direct.fill(0x1234);
  const Surface direct_target{direct.data(), kWideView.width, kWideView.height, kWideView.width};
  DrawCmd previous[1]{};
  HeadlessBackend backend({.width = kWideView.width, .height = kWideView.height});
  Compositor compositor(backend, f.rasterizer,
                        {.primary_surface = direct_target,
                         .prev_cmd_storage = previous,
                         .prev_cmd_capacity = std::size(previous),
                         .clear_color = kBlack});
  f.rasterizer.SetVectorScratch({f.scratch, peak - 1});
  CHECK(f.rasterizer.PrepareFrame(f.list, kWideView) == RenderStatus::kScratchExhausted);
  CHECK(compositor.RenderFrame(f.list).status == RenderStatus::kScratchExhausted);
  CHECK(backend.BeginFrameCount() == 0 && backend.PresentCallCount() == 0 &&
        backend.EndFrameCount() == 0);
  CHECK(std::all_of(direct.begin(), direct.end(), [](uint16_t pixel) { return pixel == 0x1234; }));

  f.rasterizer.SetVectorScratch({f.scratch, peak});
  CHECK(compositor.RenderFrame(f.list).status == RenderStatus::kOk && direct == reference);
  CHECK(f.rasterizer.LastVectorScratchPeakBytes() == peak);
  const int16_t split_odd = bounds.x + 5;
  const int16_t split_even = bounds.x + 6;
  for (int16_t y = 0; y < kWideView.height; y += 8) {
    const int16_t split = y % 16 == 0 ? split_odd : split_even;
    const Rect tiles[]{{bounds.x, y, static_cast<int16_t>(split - bounds.x), 8},
                       {split, y, static_cast<int16_t>(bounds.Right() - split), 8}};
    for (const Rect& tile : tiles) {
      const Surface target{tiled.data() + tile.y * kWideView.width + tile.x, tile.width,
                           tile.height, kWideView.width};
      f.rasterizer.Draw(target, {tile.x, tile.y}, tile, f.commands[0], nullptr);
    }
  }
  CHECK(tiled == reference);
  return true;
}

bool TransformsFillAndStrokePaths() {
  VectorFixture f;
  PathBuffer fill, stroke;
  CHECK(fill.builder.AddRect(3, 4, 4, 3));
  CHECK(stroke.builder.MoveTo(5, 12) && stroke.builder.LineTo(11, 12));
  const auto record = [&] {
    f.list.Clear();
    return f.canvas.FillPath(1, fill.View(), kSolid) &&
           f.canvas.StrokePath(2, stroke.View(), kSolid, {2});
  };

  AlphaImage original{}, pixels{};
  CHECK(record() && f.list.Count() == 2);
  const Rect original_bounds[]{f.commands[0].bounds, f.commands[1].bounds};
  CHECK(f.Render(AlphaTarget(original)) == RenderStatus::kOk);
  CHECK(At(original, 4, 5) == 255 && At(original, 7, 12) == 255);
  const auto check_translation = [&](int dx, int dy) {
    CHECK(record() && f.list.Count() == 2);
    for (std::size_t i = 0; i < f.list.Count(); ++i) {
      const Rect& actual = f.commands[i].bounds;
      const Rect& initial = original_bounds[i];
      CHECK(actual.x == initial.x + dx && actual.y == initial.y + dy &&
            actual.width == initial.width && actual.height == initial.height);
    }
    CHECK(f.Render(AlphaTarget(pixels)) == RenderStatus::kOk);
    for (int y = 0; y < kView.height; ++y) {
      for (int x = 0; x < kView.width; ++x) {
        CHECK(At(pixels, x, y) == (x >= dx && y >= dy ? At(original, x - dx, y - dy) : 0));
      }
    }
    return true;
  };

  CHECK(f.canvas.PushTransform(Matrix2D::Translate(15, 10)));
  CHECK(check_translation(15, 10));
  const ClipGuard guard = f.canvas.EnterClipScope(kView);
  CHECK(guard.active && f.canvas.PushTransform(Matrix2D::Translate(2, 3)));
  CHECK(check_translation(17, 13));
  f.canvas.ExitClipScope(guard);
  CHECK(check_translation(15, 10));
  CHECK(f.canvas.PopTransform());
  CHECK(check_translation(0, 0));
  return true;
}

bool MeasuresExactPatternScratch() {
  VectorFixture f;
  PathBuffer path;
  CHECK(path.builder.AddSvgPath("M3 20C8 0 30 42 37 19 A12 12 0 0 1 15 30"));
  const StrokePattern pattern{.dashes = {2, 1, 3},
                              .dash_count = 3,
                              .trim_start = 0.2f,
                              .trim_end = 0.95f,
                              .trim_offset = 0.625f};
  CHECK(f.canvas.StrokePath(1, path.View(), kSolid,
                            {3, 4, LineCap::kRound, LineJoin::kRound, &pattern}));
  std::array<uint16_t, kView.Area()> backbuffer;
  backbuffer.fill(0x1234);
  const auto before = backbuffer;
  DrawCmd previous[12]{};
  HeadlessBackend backend({.width = kView.width, .height = kView.height});
  const Surface target{backbuffer.data(), kView.width, kView.height, kView.width};
  Compositor compositor(backend, f.rasterizer,
                        {.primary_surface = target,
                         .prev_cmd_storage = previous,
                         .prev_cmd_capacity = std::size(previous)});
  CHECK(f.rasterizer.PrepareFrame(f.list, kView) == RenderStatus::kOk);
  const std::size_t peak = f.rasterizer.LastVectorScratchPeakBytes();
  CHECK(peak > 1);
  f.rasterizer.SetVectorScratch({f.scratch, peak - 1});
  CHECK(compositor.RenderFrame(f.list).status == RenderStatus::kScratchExhausted);
  CHECK(backend.BeginFrameCount() == 0 && backend.PresentCallCount() == 0);
  CHECK(backend.EndFrameCount() == 0 && backbuffer == before);
  CHECK(f.Render(target, kBlack) == RenderStatus::kScratchExhausted && backbuffer == before);
  f.rasterizer.SetVectorScratch({f.scratch, peak});
  CHECK(compositor.RenderFrame(f.list).status == RenderStatus::kOk);
  CHECK(backend.BeginFrameCount() == 1 && backend.PresentCallCount() == 1);
  const auto direct = backbuffer;
  CHECK(f.Render(target, kBlack) == RenderStatus::kOk && backbuffer == direct);
  std::cout << "Pattern scratch peak=" << peak << ", peak-1 rejected before BeginFrame/Present\n";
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
  std::cout << "VECTOR=ON, pointer=" << sizeof(void*) << " B, DrawCmd=" << sizeof(DrawCmd)
            << " B\n";
  return ValidatesPathsAndBuildsGeometry() && ParsesSvgPathData() && RollsBackSvgPathData() &&
         OwnsSvgPathsTransactionally() && FillsByLocalWinding() &&
         FillsConvexShapesSymmetrically() && FillsCoincidentVerticesAndClippedIntervals() &&
         FillsFourCrossingsByWinding() &&
         StrokesCapsJoinsAndDegeneracies() && CutsPatternInLocalSpace() && CapsPatternIntervals() &&
         SamplesGradientsAndDithers() && SolidSpansPreservePartialCoverage() &&
         GradientSpansMatchClippedReplay() && SamplesConicGradient() &&
         TilesPatternInLocalSpace() && RepeatPatternGuardsIntegerConversion() &&
         CompositesIntoFourFormats() && AppliesMaskAndRejectsAliases() &&
         RejectsAliasesWithBorrowedVectorInputs() &&
         RejectsInvalidRecordingAndSkipsInvisiblePaths() &&
         DiffsOldAndNewBoundsWithoutReadingHistoricalResources() &&
         DiffsNewPaintsWithoutReadingHistoricalResources() &&
         SignedZeroInConicGradientKeepsFrameIdle() && MaskPremultipliesBeforeScaling() &&
         PaintAddressesDoNotAffectDiff() && MatchesDirectAndTiledFrames() &&
         MatchesConicAcrossTargetFormats() && MeasuresScratchForVisibleWidth() &&
         TransformsFillAndStrokePaths() && MeasuresExactPatternScratch() &&
         VerticalClipKeepsSpanningEdgesWithinScratch() && ExhaustionHasNoOutputSideEffects();
}

#else

#include <iostream>

bool RunTests() {
  std::cout << "VECTOR=OFF, pointer=" << sizeof(void*)
            << " B, DrawCmd=" << sizeof(mcui::render::DrawCmd) << " B\n";
  return true;
}

#endif
