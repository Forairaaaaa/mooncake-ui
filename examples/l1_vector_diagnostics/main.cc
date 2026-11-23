#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <numbers>
#include <string>

#include "../shared/studio_fonts.h"
#include "headless_backend.h"
#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/software_rasterizer.h"

namespace {

using mcui::backend::HeadlessBackend;
using namespace mcui::render;

constexpr Rect kScreen{0, 0, 320, 240};
constexpr Rect kGaugeCard{8, 36, 140, 112};
constexpr Rect kWaveCard{8, 152, 140, 80};
constexpr Rect kWaveBox{16, 176, 124, 48};
constexpr Rect kFillCard{156, 36, 156, 56};
constexpr Rect kStrokeCard{156, 96, 156, 80};
constexpr Rect kPaintCard{156, 180, 156, 52};
constexpr Rect kRightSide{152, 0, 168, 240};
constexpr Rect kPatternBox{164, 199, 66, 16};
constexpr Rect kReflectBox{238, 199, 66, 16};
constexpr Point kGaugeCenter{78, 103};
constexpr std::array<int16_t, 3> kStrokeCenters{186, 234, 282};
constexpr int kPatternSize = 14;
constexpr int kStripHeight = 16;
constexpr std::size_t kCommandCapacity = 80;
constexpr std::size_t kScratchCapacity = 32 * 1024;

constexpr Color kBackground = Color::FromHex(0x101010);
constexpr Color kSurface = Color::FromHex(0x181818);
constexpr Color kBorder = Color::FromHex(0x282828);
constexpr Color kTrack = Color::FromHex(0x383838);
constexpr Color kGuide = Color::FromHex(0x686868);
constexpr Color kPrimary = Color::FromHex(0xe8e8e8);
constexpr Color kSecondary = Color::FromHex(0xa8a8a8);
constexpr Color kSignal = Color::FromHex(0x85d8d4);
constexpr Color kFillSample = Color::FromHex(0xc5b7ee);
constexpr Color kStrokeSample = Color::FromHex(0xe0c8a2);
constexpr Color kTransparent = Color::FromHex(0, 0);

constexpr StrokeStyle kGaugeStroke{6, 4, LineCap::kRound, LineJoin::kRound};
constexpr StrokeStyle kWaveStroke{2, 4, LineCap::kRound, LineJoin::kRound};
constexpr float Radians(float degrees) { return degrees * std::numbers::pi_v<float> / 180; }

constexpr ConicGradient kGaugeGradient{
    .start_angle_rad = Radians(135),
    .sweep_angle_rad = Radians(250),
    .stops = {{0, Color::FromHex(0x5a85a8)},
              {0.48f, Color::FromHex(0x66b8c3)},
              {0.78f, Color::FromHex(0xb9e7d4)},
              {1, Color::FromHex(0xe3eac7)}},
    .stop_count = 4,
};
constexpr StrokePattern kGaugeTickTrack{
    .dashes = {2.0f, 5.0f},
    .dash_count = 2,
};
constexpr RadialGradient kHubGradient{
    .center = {-2, -2},
    .radius = 9,
    .stops = {{0, Color::FromHex(0xf0f7ed)},
              {0.52f, Color::FromHex(0x93c6c1)},
              {1, Color::FromHex(0x405d65)}},
    .stop_count = 3,
};
constexpr LinearGradient kWaveGradient{
    .p0 = {0, 8},
    .p1 = {0, kWaveBox.height},
    .stops = {{0, Color::FromHex(0x71c9c8, 144)}, {1, Color::FromHex(0x5ba7b3, 34)}},
    .stop_count = 2,
};

template <std::size_t Capacity>
struct PathStorage {
  PathVerb verbs[Capacity]{};
  PointF points[Capacity]{};
  PathBuilder path{verbs, Capacity, points, Capacity};

  PathView View() const { return path.View(); }
};

Matrix2D Pose(Point origin, float angle = 0) {
  return Matrix2D::Multiply(Matrix2D::Translate(origin.x, origin.y), Matrix2D::Rotate(angle));
}

bool BuildStar(PathBuilder& path) {
  PointF vertices[5];
  for (int i = 0; i < 5; ++i) {
    const float angle = Radians(144.0f * i - 90);
    vertices[i] = {11 * std::cos(angle), 11 * std::sin(angle)};
  }
  return path.AddPolygon(vertices, std::size(vertices));
}

bool DrawCard(Canvas& canvas, uint32_t& id, Rect box, const char* title) {
  return canvas.RoundRect(id++, box, 8, kSurface, 1, kBorder) &&
         canvas.Text(id++, {static_cast<int16_t>(box.x + 8), static_cast<int16_t>(box.y + 3)},
                     title, kStudioBodyFont, kPrimary);
}

bool CenterCaption(Canvas& canvas, uint32_t& id, int16_t x, int16_t y, const char* text) {
  const int width = kStudioCaptionFont.MeasureText(text, 24).width;
  return canvas.Text(id++, {static_cast<int16_t>(x - width / 2), y}, text, kStudioCaptionFont,
                     kSecondary);
}

class VectorShowcase {
 public:
  bool Prepare(SoftwareRasterizer& rasterizer, std::size_t& scratch_peak) {
    constexpr PointF kNeedle[] = {{-9, -4.5f}, {31, 0}, {-9, 4.5f}};
    constexpr PointF kJoin[] = {{-8, 6}, {0, -7}, {8, 6}};
    if (!(track_.path.AddSvgPath("M-34.404 22.943 A42 40 0 1 1 34.404 22.943") &&
          ticks_.path.AddSvgPath("M-28.670 18.928 A35 33 0 1 1 28.670 18.928") &&
          needle_.path.AddPolygon(kNeedle, std::size(kNeedle)) && hub_.path.AddCircle(0, 0, 7) &&
          BuildStar(star_.path) && cap_.path.MoveTo(-11, 0) && cap_.path.LineTo(11, 0) &&
          BuildCapGuides(cap_guides_.path) &&
          join_.path.AddPolygon(kJoin, std::size(kJoin), false) &&
          plot_.path.AddRect(0, 0, kWaveBox.width, kWaveBox.height) &&
          plot_outline_.path.AddRoundRect(0.5f, 0.5f, kWaveBox.width - 1, kWaveBox.height - 1, 6,
                                          6) &&
          BuildWave() &&
          swatch_.path.AddRoundRect(0, 0, kPatternBox.width, kPatternBox.height, 3, 3) &&
          BakeWaveMask(rasterizer))) {
      return false;
    }
    scratch_peak = rasterizer.LastVectorScratchPeakBytes();
    if (!BakePattern(rasterizer)) {
      return false;
    }
    scratch_peak = std::max(scratch_peak, rasterizer.LastVectorScratchPeakBytes());
    return true;
  }

  void Advance(int frame) {
    if (frame == 2) {
      // Stroke and area share these points. The two PathViews retain their original addresses.
      wave_.points[1].y = 28;
      wave_.points[2].y = 18;
      wave_.points[4].y = 1;
      wave_.points[5].y = 50;
      wave_.points[7].y = 11;
      wave_.points[8].y = 3;
      ++wave_version_;
      progress_.trim_end = tick_progress_.trim_end = 0.75f;
    } else if (frame == 3) {
      pattern_.local_transform = Pose({5, 2}, Radians(13));
      reflect_.local_transform = Matrix2D::Translate(6, 0);
      ++paint_version_;
    }
  }

  bool Record(DisplayList& list) const {
    list.Clear();
    Canvas canvas(list, kScreen);
    uint32_t id = 1;
    return canvas.Clear(id++, kBackground) &&
           canvas.Text(id++, {8, 5}, "Vector diagnostics", kStudioTitleFont, kPrimary) &&
           canvas.Text(id++, {272, 12}, "RGB565", kStudioCaptionFont, kSecondary) &&
           DrawGauge(canvas, id) && DrawWave(canvas, id) && DrawFillSamples(canvas, id) &&
           DrawStrokeSamples(canvas, id) && DrawPaintSamples(canvas, id);
  }

 private:
  static bool BuildCapGuides(PathBuilder& path) {
    for (float x : {-11.0f, 11.0f}) {
      if (!(path.MoveTo(x, -7) && path.LineTo(x, -3) && path.MoveTo(x, 3) && path.LineTo(x, 7))) {
        return false;
      }
    }
    return true;
  }

  bool BuildWave() {
    auto& path = wave_.path;
    if (!(path.MoveTo(-8, 30) && path.CubicTo(8, 46, 29, 5, 41, 17) &&
          path.CubicTo(56, 30, 68, 43, 82, 30) && path.CubicTo(96, 15, 113, 26, 132, 13))) {
      return false;
    }
    wave_line_ = path.View();
    return path.LineTo(132, 54) && path.LineTo(-8, 54) && path.Close();
  }

  bool BakeWaveMask(SoftwareRasterizer& rasterizer) {
    DrawCmd commands[1]{};
    DisplayList list(commands, std::size(commands));
    Canvas canvas(list, {0, 0, kWaveBox.width, kWaveBox.height});
    const Surface mask =
        Surface::FromAlpha8(wave_mask_.data(), kWaveBox.width, kWaveBox.height, kWaveBox.width);
    return canvas.FillPath(1, plot_outline_.View(), Paint::Solid(kPrimary)) &&
           RenderToSurface(rasterizer, mask, list, kTransparent) == RenderStatus::kOk &&
           wave_mask_.front() == 0 && wave_mask_[kWaveBox.Area() / 2 + kWaveBox.width / 2] == 255;
  }

  bool BakePattern(SoftwareRasterizer& rasterizer) {
    constexpr PointF kDiamond[] = {{7, 2.75f}, {11.25f, 7}, {7, 11.25f}, {2.75f, 7}};
    PathStorage<8> diamond, dot;
    if (!diamond.path.AddPolygon(kDiamond, std::size(kDiamond)) || !dot.path.AddRect(6, 6, 2, 2)) {
      return false;
    }

    DrawCmd commands[2]{};
    DisplayList list(commands, std::size(commands));
    Canvas canvas(list, {0, 0, kPatternSize, kPatternSize});
    const Surface tile =
        Surface::FromArgb8888(pattern_tile_.data(), kPatternSize, kPatternSize, kPatternSize);
    return canvas.FillPath(1, diamond.View(), Paint::Solid(Color::FromHex(0x78cfc7, 156))) &&
           canvas.FillPath(2, dot.View(), Paint::Solid(Color::FromHex(0xd7f0e1, 196))) &&
           RenderToSurface(rasterizer, tile, list, kTransparent) == RenderStatus::kOk &&
           pattern_tile_.front() == 0 && pattern_tile_[5 * kPatternSize + 7] >> 24 == 156;
  }

  bool DrawGauge(Canvas& canvas, uint32_t& id) const {
    const Matrix2D center = Pose(kGaugeCenter);
    StrokeStyle sweep = kGaugeStroke;
    sweep.pattern = &progress_;
    const StrokeStyle ticks{2, 4, LineCap::kButt, LineJoin::kRound, &kGaugeTickTrack};
    StrokeStyle active_ticks = ticks;
    active_ticks.pattern = &tick_progress_;
    const Matrix2D rotation = Pose(kGaugeCenter, Radians(145 + 250 * progress_.trim_end));
    const StrokeStyle sharp{1.2f, 10, LineCap::kButt, LineJoin::kMiter};
    return DrawCard(canvas, id, kGaugeCard, "Sweep") &&
           canvas.Text(id++, {103, 42}, "SVG arc", kStudioCaptionFont, kSecondary) &&
           canvas.StrokePath(id++, track_.View(), Paint::Solid(kTrack), kGaugeStroke, center) &&
           canvas.StrokePath(id++, track_.View(), Paint::Conic(&kGaugeGradient), sweep, center, 0,
                             BlendMode::kSrcOver, 255, true) &&
           canvas.StrokePath(id++, ticks_.View(), Paint::Solid(kGuide), ticks, center) &&
           canvas.StrokePath(id++, ticks_.View(), Paint::Solid(kSecondary), active_ticks, center) &&
           canvas.FillPath(id++, needle_.View(), Paint::Solid(kPrimary), FillRule::kNonZero,
                           rotation) &&
           canvas.StrokePath(id++, needle_.View(), Paint::Solid(kPrimary), sharp, rotation) &&
           canvas.FillPath(id++, hub_.View(), Paint::Radial(&kHubGradient), FillRule::kNonZero,
                           center, 0, BlendMode::kSrcOver, 255, true) &&
           CenterCaption(canvas, id, 49, 130, "0") && CenterCaption(canvas, id, 109, 130, "100");
  }

  bool DrawWave(Canvas& canvas, uint32_t& id) const {
    if (!(DrawCard(canvas, id, kWaveCard, "Waveform") &&
          canvas.Text(id++, {101, 158}, "Alpha8", kStudioCaptionFont, kSecondary))) {
      return false;
    }

    const Matrix2D origin = Matrix2D::Translate(kWaveBox.x, kWaveBox.y);
    const SurfaceView mask =
        SurfaceView::FromAlpha8(wave_mask_.data(), kWaveBox.width, kWaveBox.height, kWaveBox.width);
    const ClipGuard guard = canvas.EnterClipScope(kWaveBox);
    const bool plotted =
        guard.active && canvas.SetAlphaMask(mask, {kWaveBox.x, kWaveBox.y}) &&
        canvas.FillPath(id++, plot_.View(), Paint::Solid(kBackground), FillRule::kNonZero,
                        origin) &&
        canvas.FillPath(id++, wave_.View(), Paint::Linear(&kWaveGradient), FillRule::kNonZero,
                        origin, wave_version_, BlendMode::kSrcOver, 255, true) &&
        canvas.StrokePath(id++, wave_line_, Paint::Solid(kSignal), kWaveStroke, origin,
                          wave_version_);
    canvas.ExitClipScope(guard);
    return plotted &&
           canvas.StrokePath(id++, plot_outline_.View(), Paint::Solid(kTrack), {1}, origin);
  }

  bool DrawFillSamples(Canvas& canvas, uint32_t& id) const {
    const Paint ink = Paint::Solid(kFillSample);
    return DrawCard(canvas, id, kFillCard, "Fill rules") &&
           canvas.FillPath(id++, star_.View(), ink, FillRule::kNonZero, Pose({200, 65})) &&
           canvas.FillPath(id++, star_.View(), ink, FillRule::kEvenOdd, Pose({268, 65})) &&
           CenterCaption(canvas, id, 200, 73, "NonZero") &&
           CenterCaption(canvas, id, 268, 73, "EvenOdd");
  }

  bool DrawStrokeSamples(Canvas& canvas, uint32_t& id) const {
    constexpr std::array kCaps{LineCap::kButt, LineCap::kRound, LineCap::kSquare};
    constexpr std::array kJoins{LineJoin::kMiter, LineJoin::kRound, LineJoin::kBevel};
    constexpr std::array kCapLabels{"Butt", "Round", "Square"};
    constexpr std::array kJoinLabels{"Miter", "Round", "Bevel"};
    if (!DrawCard(canvas, id, kStrokeCard, "Caps & joins")) {
      return false;
    }
    for (std::size_t i = 0; i < kStrokeCenters.size(); ++i) {
      const int16_t x = kStrokeCenters[i];
      const Matrix2D cap_at = Pose({x, 120});
      const StrokeStyle cap_style{7, 4, kCaps[i], LineJoin::kMiter};
      const StrokeStyle join_style{7, 4, LineCap::kButt, kJoins[i]};
      if (!(canvas.StrokePath(id++, cap_guides_.View(), Paint::Solid(kGuide), {1}, cap_at) &&
            canvas.StrokePath(id++, cap_.View(), Paint::Solid(kStrokeSample), cap_style, cap_at) &&
            CenterCaption(canvas, id, x, 127, kCapLabels[i]) &&
            canvas.StrokePath(id++, join_.View(), Paint::Solid(kStrokeSample), join_style,
                              Pose({x, 154})) &&
            CenterCaption(canvas, id, x, 161, kJoinLabels[i]))) {
        return false;
      }
    }
    return true;
  }

  bool DrawPaintSamples(Canvas& canvas, uint32_t& id) const {
    return DrawCard(canvas, id, kPaintCard, "Paint") &&
           canvas.RoundRect(id++, kPatternBox, 3, kBorder) &&
           canvas.FillPath(id++, swatch_.View(), Paint::Pattern(&pattern_), FillRule::kNonZero,
                           Pose({kPatternBox.x, kPatternBox.y}), paint_version_) &&
           canvas.FillPath(id++, swatch_.View(), Paint::Linear(&reflect_), FillRule::kNonZero,
                           Pose({kReflectBox.x, kReflectBox.y}), paint_version_,
                           BlendMode::kSrcOver, 255, true) &&
           CenterCaption(canvas, id, kPatternBox.x + kPatternBox.width / 2, 215, "Repeat") &&
           CenterCaption(canvas, id, kReflectBox.x + kReflectBox.width / 2, 215, "Reflect");
  }

  PathStorage<18> track_, ticks_, hub_, plot_outline_, swatch_;
  PathStorage<8> needle_, star_, cap_, cap_guides_, join_, plot_;
  PathStorage<16> wave_;
  PathView wave_line_{};
  std::array<uint8_t, kWaveBox.Area()> wave_mask_{};
  std::array<uint32_t, kPatternSize * kPatternSize> pattern_tile_{};
  SurfacePattern pattern_{
      .surface =
          SurfaceView::FromArgb8888(pattern_tile_.data(), kPatternSize, kPatternSize, kPatternSize),
      .local_transform = Matrix2D::Translate(-2, 1),
      .tile_x = TileMode::kRepeat,
      .tile_y = TileMode::kRepeat,
  };
  LinearGradient reflect_{
      .p1 = {13, 0},
      .stops = {{0, Color::FromHex(0x485884)},
                {0.48f, Color::FromHex(0x947fa9)},
                {1, Color::FromHex(0xe1b4b4)}},
      .stop_count = 3,
      .spread = SpreadMode::kReflect,
  };
  StrokePattern progress_{.trim_end = 0.46f};
  StrokePattern tick_progress_{.dashes = {2.0f, 5.0f}, .dash_count = 2, .trim_end = 0.46f};
  uint32_t wave_version_ = 0;
  uint32_t paint_version_ = 0;
};

using Regions = std::array<Rect, 2>;

struct FrameExpectation {
  RenderStatus status;
  bool full_frame;
  Regions allowed;
  Regions must_change;
};

constexpr FrameExpectation kFrames[] = {
    {RenderStatus::kOk, true, {kScreen, {}}, {}},
    {RenderStatus::kOk, false, {kGaugeCard, kWaveCard}, {kGaugeCard, kWaveBox}},
    {RenderStatus::kOk, false, {kPaintCard, {}}, {kPatternBox, kReflectBox}},
    {RenderStatus::kIdle, false, {}, {}},
};

uint32_t OutsidePixels(Rect rect, const Regions& allowed) {
  return rect.Area() - rect.Intersect(allowed[0]).Area() - rect.Intersect(allowed[1]).Area();
}

struct ReplayAudit {
  uint32_t replayed = 0;
  uint32_t right_replayed = 0;
  uint32_t outside_replayed = 0;
  uint32_t outside_cleared = 0;
  std::size_t scratch_peak = 0;
};

// Inspect the clips that reach the actual software rasterizer, including the idle attempt.
class AuditedRasterizer : public IRasterizer {
 public:
  explicit AuditedRasterizer(SoftwareRasterizer& rasterizer) : rasterizer_(rasterizer) {}

  void Reset(Regions allowed) {
    allowed_ = allowed;
    audit_ = {};
  }

  ReplayAudit audit() const { return audit_; }

  RenderStatus PrepareFrame(const DisplayList& list, const Rect& viewport) override {
    const RenderStatus status = rasterizer_.PrepareFrame(list, viewport);
    audit_.scratch_peak = rasterizer_.LastVectorScratchPeakBytes();
    return status;
  }

  void FillRectRaw(const Surface& target, const Point& origin, const Rect& clip, Color color,
                   const IMaskSpanProvider* mask) override {
    audit_.outside_cleared += OutsidePixels(clip, allowed_);
    rasterizer_.FillRectRaw(target, origin, clip, color, mask);
  }

  void Draw(const Surface& target, const Point& origin, const Rect& clip, const DrawCmd& cmd,
            const IMaskSpanProvider* mask) override {
    audit_.replayed += clip.Area();
    audit_.right_replayed += clip.Intersect(kRightSide).Area();
    audit_.outside_replayed += OutsidePixels(clip, allowed_);
    rasterizer_.Draw(target, origin, clip, cmd, mask);
  }

 private:
  SoftwareRasterizer& rasterizer_;
  Regions allowed_{};
  ReplayAudit audit_{};
};

struct FrameReport {
  FrameStats stats;
  ReplayAudit audit;
  uint32_t begins;
  uint32_t presents;
  uint32_t ends;
};

FrameReport Render(Compositor& compositor, HeadlessBackend& backend, AuditedRasterizer& rasterizer,
                   const Regions& allowed, const DisplayList& list) {
  const uint32_t begins = backend.BeginFrameCount();
  const uint32_t presents = backend.PresentCallCount();
  const uint32_t ends = backend.EndFrameCount();
  rasterizer.Reset(allowed);
  const FrameStats stats = compositor.RenderFrame(list);
  return {stats, rasterizer.audit(), backend.BeginFrameCount() - begins,
          backend.PresentCallCount() - presents, backend.EndFrameCount() - ends};
}

bool CheckReport(const FrameReport& report, const FrameExpectation& expected,
                 const HeadlessBackend& backend) {
  const auto& [stats, audit, begins, presents, ends] = report;
  if (stats.status != expected.status || stats.full_frame != expected.full_frame ||
      stats.replayed_pixels != audit.replayed || audit.outside_replayed != 0 ||
      audit.outside_cleared != 0) {
    return false;
  }
  if (stats.status == RenderStatus::kIdle) {
    return begins == 0 && presents == 0 && ends == 0 && stats.dirty_rect_count == 0 &&
           stats.dirty_pixels == 0 && stats.replayed_pixels == 0 && audit.scratch_peak == 0;
  }
  if (begins != 1 || ends != 1 || presents == 0 || presents != backend.LastFrameDirtyRectCount() ||
      stats.dirty_pixels == 0 || audit.scratch_peak == 0 ||
      (expected.full_frame && stats.dirty_pixels != kScreen.Area())) {
    return false;
  }

  uint32_t submitted_pixels = 0;
  for (std::size_t i = 0; i < backend.LastFrameDirtyRectCount(); ++i) {
    const Rect rect = backend.LastFrameDirtyRects()[i];
    if (OutsidePixels(rect, expected.allowed) != 0) {
      return false;
    }
    submitted_pixels += rect.Area();
  }
  return submitted_pixels == stats.dirty_pixels;
}

bool CheckChangedPixels(const uint16_t* before, const uint16_t* after,
                        const FrameExpectation& expected) {
  Regions required = expected.must_change;
  for (int16_t y = 0; y < kScreen.height; ++y) {
    for (int16_t x = 0; x < kScreen.width; ++x) {
      const int offset = y * kScreen.width + x;
      if (before[offset] == after[offset]) {
        continue;
      }
      const Rect pixel{x, y, 1, 1};
      if (OutsidePixels(pixel, expected.allowed) != 0) {
        return false;
      }
      for (Rect& region : required) {
        if (region.Contains(pixel)) {
          region = {};
        }
      }
    }
  }
  return required[0].Empty() && required[1].Empty();
}

const char* StatusName(RenderStatus status) {
  switch (status) {
    case RenderStatus::kOk:
      return "ok";
    case RenderStatus::kIdle:
      return "idle";
    case RenderStatus::kInvalidConfig:
      return "invalid_config";
    case RenderStatus::kScratchExhausted:
      return "scratch_exhausted";
  }
  return "unknown";
}

bool SaveFrame(const HeadlessBackend& backend, const FrameReport& report, const FrameReport& tiled,
               const std::filesystem::path& dir, int frame) {
  const auto name = "frame_0" + std::to_string(frame);
  const auto png = dir / (name + ".png");
  const auto overlay = dir / (name + "_dirty.png");
  const auto& stats = report.stats;
  std::ofstream json(dir / (name + ".json"));
  json << std::boolalpha << "{\"width\":" << kScreen.width << ",\"height\":" << kScreen.height
       << ",\"status\":\"" << StatusName(stats.status) << "\",\"full_frame\":" << stats.full_frame
       << ",\"dirty_rect_count\":" << stats.dirty_rect_count
       << ",\"dirty_pixels\":" << stats.dirty_pixels
       << ",\"replayed_pixels\":" << stats.replayed_pixels
       << ",\"right_replayed_pixels\":" << report.audit.right_replayed
       << ",\"strip_right_replayed_pixels\":" << tiled.audit.right_replayed
       << ",\"outside_replayed_pixels\":" << report.audit.outside_replayed
       << ",\"strip_outside_replayed_pixels\":" << tiled.audit.outside_replayed
       << ",\"scratch_peak_bytes\":" << report.audit.scratch_peak
       << ",\"direct_strip_equal\":true,\"full_reference_equal\":true,\"dirty_rects\":[";
  for (std::size_t i = 0; i < report.presents; ++i) {
    const Rect rect = backend.LastFrameDirtyRects()[i];
    json << (i == 0 ? "" : ",") << "{\"x\":" << rect.x << ",\"y\":" << rect.y
         << ",\"width\":" << rect.width << ",\"height\":" << rect.height << '}';
  }
  json << "]}\n";
  json.close();
  // The backend retains its last submitted rectangles when the compositor stays idle.
  return json && backend.SavePng(png.c_str()) &&
         (report.presents == 0 ? backend.SavePng(overlay.c_str())
                               : backend.SaveDirtyOverlayPng(overlay.c_str()));
}

}

int main(int argc, char** argv) {
  const std::filesystem::path dir = argc > 1 ? argv[1] : ".";
  std::error_code error;
  std::filesystem::create_directories(dir, error);
  if (error) {
    std::cerr << "Cannot create " << dir << '\n';
    return 1;
  }

  constexpr DisplayCaps kCaps{
      .width = kScreen.width, .height = kScreen.height, .align_x = 2, .align_y = 2};
  constexpr DirtyConfig kDirty{.merge_overhead_px = 0};
  HeadlessBackend direct(kCaps), strips(kCaps);
  SoftwareRasterizer software;
  alignas(std::max_align_t) std::byte scratch[kScratchCapacity];
  software.SetVectorScratch({scratch, sizeof(scratch)});
  SoftwareRasterizer reference;
  alignas(std::max_align_t) std::byte reference_scratch[kScratchCapacity];
  reference.SetVectorScratch({reference_scratch, sizeof(reference_scratch)});
  AuditedRasterizer rasterizer(software);
  uint16_t direct_pixels[kScreen.Area()]{}, previous_pixels[kScreen.Area()]{};
  uint16_t reference_pixels[kScreen.Area()]{};
  const Surface reference_target{reference_pixels, kScreen.width, kScreen.height, kScreen.width};
  uint16_t strip_a[kScreen.width * kStripHeight]{}, strip_b[kScreen.width * kStripHeight]{};
  DrawCmd direct_history[kCommandCapacity]{}, strip_history[kCommandCapacity]{};
  DrawCmd commands[kCommandCapacity]{};
  Compositor full(direct, rasterizer,
                  {.primary_surface = {direct_pixels, kScreen.width, kScreen.height, kScreen.width},
                   .prev_cmd_storage = direct_history,
                   .prev_cmd_capacity = kCommandCapacity,
                   .dirty_config = kDirty});
  Compositor partial(strips, rasterizer,
                     {.mode = RenderMode::kPartialStrip,
                      .primary_surface = {strip_a, kScreen.width, kStripHeight, kScreen.width},
                      .secondary_surface = {strip_b, kScreen.width, kStripHeight, kScreen.width},
                      .prev_cmd_storage = strip_history,
                      .prev_cmd_capacity = kCommandCapacity,
                      .dirty_config = kDirty});
  DisplayList list(commands, std::size(commands));
  VectorShowcase showcase;
  std::size_t peak = 0;
  if (!showcase.Prepare(software, peak)) {
    std::cerr << "Could not build showcase paths or offscreen assets\n";
    return 1;
  }

  for (std::size_t i = 0; i < std::size(kFrames); ++i) {
    const int frame = static_cast<int>(i + 1);
    const FrameExpectation& expected = kFrames[i];
    showcase.Advance(frame);
    if (!showcase.Record(list)) {
      std::cerr << "Could not record showcase frame " << frame << '\n';
      return 1;
    }

    const FrameReport a = Render(full, direct, rasterizer, expected.allowed, list);
    const FrameReport b = Render(partial, strips, rasterizer, expected.allowed, list);
    const uint16_t* pixels = direct.Framebuffer();
    if (!CheckReport(a, expected, direct) || !CheckReport(b, expected, strips) ||
        a.stats.dirty_pixels != b.stats.dirty_pixels ||
        a.audit.scratch_peak != b.audit.scratch_peak ||
        (frame == 2 && (a.audit.right_replayed != 0 || b.audit.right_replayed != 0)) ||
        !std::equal(pixels, pixels + kScreen.Area(), strips.Framebuffer()) ||
        RenderToSurface(reference, reference_target, list, kBackground) != RenderStatus::kOk ||
        !std::equal(std::begin(reference_pixels), std::end(reference_pixels), pixels) ||
        !CheckChangedPixels(previous_pixels, pixels, expected) ||
        !SaveFrame(direct, a, b, dir, frame)) {
      std::cerr << "Frame " << frame << " failed: " << StatusName(a.stats.status) << "/"
                << StatusName(b.stats.status) << ", dirty " << a.stats.dirty_pixels << "/"
                << b.stats.dirty_pixels << ", replayed outside expected region "
                << a.audit.outside_replayed << "/" << b.audit.outside_replayed << '\n';
      return 1;
    }
    std::copy_n(pixels, kScreen.Area(), previous_pixels);
    peak = std::max(peak, a.audit.scratch_peak);
  }

  std::cout << "4 frames matched direct, 320x16 strips and full reference byte for byte, "
            << "frame 4 idle, peak vector scratch " << peak << " bytes\n";
  return 0;
}
