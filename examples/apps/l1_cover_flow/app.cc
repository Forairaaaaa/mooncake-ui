#include "common/example_app.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <numbers>

#include "l1_cover_flow_assets.h"
#include "mooncake_ui/core/animator.h"
#include "mooncake_ui/render/owned_surface.h"
#include "mooncake_ui/render/software_rasterizer.h"

namespace mcui::examples {
namespace {

using namespace render;
namespace assets = cover_flow::assets;

constexpr float kStageWidth = 320;
constexpr float kStageHeight = 240;
constexpr float kStatusBarHeight = 20;
constexpr float kCameraY = 120;
constexpr float kCoverY = 104;
constexpr float kCoverSize = 128;
constexpr float kFocalLength = 236;
constexpr float kReflectionDepth = 0.48f;
constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kShelfYaw = 84 * kPi / 180;
constexpr float kSideZ = 60;
constexpr float kFirstSideX = 93.7f;
constexpr float kStackStep = 27.6f;
constexpr float kFastPullbackZ = 34.0f;

constexpr float kScrollTrackGain = 8.0f;
constexpr float kScrollAccel = 34.0f;
constexpr float kMaxScrollSpeed = 11.0f;
constexpr uint32_t kSubStepMs = 4;

// Critically damped L2 spring configs (stiffness = omega^2, damping = 2 * omega).
constexpr core::SpringConfig kCruiseAttackSpring{42.25f, 13.0f, 1e-4f};
constexpr core::SpringConfig kCruiseReleaseSpring{90.25f, 19.0f, 1e-4f};
constexpr core::SpringConfig kFlowLeanSpring{121.0f, 22.0f, 1e-4f};
constexpr core::SpringConfig kFlipSpring{256.0f, 32.0f, 0.003f};
constexpr core::SpringConfig kSlotXSpring{576.0f, 48.0f, 0.05f};
constexpr core::SpringConfig kSlotZSpring{210.25f, 29.0f, 0.05f};
constexpr core::SpringConfig kSlotYawSpring{210.25f, 29.0f, 1e-4f};

constexpr int16_t kCoverTexSize = 256;
constexpr int16_t kStatusTexWidth = 640;
constexpr int16_t kStatusTexHeight = 40;
constexpr int16_t kCardTexWidth = 524;
constexpr int16_t kCardTexHeight = 424;
constexpr float kCardY = 134;
constexpr int16_t kCaptionTexWidth = 520;
constexpr int16_t kCaptionTexHeight = 96;

constexpr uint32_t kDemoOpenMs = 1600;
constexpr uint32_t kDemoCloseMs = 4400;
constexpr uint32_t kDemoBurstMs = 5100;
constexpr uint32_t kDemoLengthMs = 6720;
constexpr uint32_t kDemoTrackMs = 600;

constexpr auto kWhite = Color::FromHex(0xffffff);
constexpr auto kBlack = Color::FromHex(0x0a0a0d);

struct Track {
  const char* title;
  const char* duration;
};

constexpr int kFallbackTrackCount = 10;
constexpr int kVisibleRows = 7;

struct FallbackAlbum {
  const char* title;
  const char* artist;
  Track tracks[kFallbackTrackCount];
};

constexpr FallbackAlbum kFallbackAlbums[] = {
    {"Hollow Sound", "Aster House",
     {{"Dry Lake", "3:37"}, {"In the Pines", "4:10"}, {"Milepost", "3:29"},
      {"Window Seat", "4:16"}, {"Hollow Sound", "3:48"}, {"Switchback", "4:01"},
      {"Overlook", "3:52"}, {"Clear Creek", "4:24"}, {"Night Crossing", "3:43"},
      {"Last Lantern", "4:35"}}},
    {"North Room", "Alma Vale",
     {{"Lamplight", "3:45"}, {"Half Closed", "3:26"}, {"April Rain", "4:05"},
      {"Written Down", "3:55"}, {"North Room", "4:22"}, {"Postscript", "3:41"},
      {"Blue Curtain", "4:18"}, {"Quiet Hall", "3:34"}, {"Morning Frost", "4:09"},
      {"Long Shadow", "4:46"}}},
    {"In the Reeds", "The Brass Fields",
     {{"River Mile", "3:48"}, {"Back Channel", "4:04"}, {"In the Reeds", "3:32"},
      {"Pale Sky", "3:57"}, {"Stone Steps", "4:12"}, {"Downstream", "3:45"},
      {"Old Pier", "4:29"}, {"Silver Marsh", "3:38"}, {"Cedar Bend", "4:15"},
      {"Harbor Bell", "4:52"}}},
    {"September", "Mara Ellis",
     {{"Dandelion", "3:10"}, {"Late Summer", "4:13"}, {"Bail Out", "3:34"},
      {"Maple Lane", "4:06"}, {"September", "3:49"}, {"Turning Leaf", "3:54"},
      {"Porch Light", "4:21"}, {"First Chill", "3:28"}, {"Open Field", "4:17"},
      {"October Wind", "4:40"}}},
    {"Low Tide", "Pacific Line",
     {{"Soundings", "3:28"}, {"Still Water", "4:12"}, {"Breakwater", "3:40"},
      {"Between Ports", "4:05"}, {"Blue Hour", "3:17"}, {"Going Ashore", "3:52"},
      {"Foghorn", "4:31"}, {"Salt Drift", "3:44"}, {"Night Ferry", "4:19"},
      {"Calm Sea", "4:55"}}},
    {"Solar Static", "Eli Voss",
     {{"Receiver", "3:14"}, {"Sunspots", "3:45"}, {"Day Signal", "4:11"},
      {"Field Notes", "3:22"}, {"Shortwave", "4:36"}, {"Afterimage", "3:56"},
      {"Carrier Wave", "4:08"}, {"Horizon Line", "3:39"}, {"Warm Drift", "4:27"},
      {"Clear Channel", "4:44"}}},
    {"Night Index", "Velvet Circuit",
     {{"First Light", "5:44"}, {"Raise the Roof", "4:53"}, {"Night Index", "5:12"},
      {"Glass Avenue", "5:58"}, {"Slow Return", "4:38"}, {"Thin Air", "4:14"},
      {"After Hours", "4:58"}, {"Signal Lamp", "4:26"}, {"Deep Echo", "5:04"},
      {"Closing Bell", "4:42"}}},
    {"Moss Radio", "Golden Hour",
     {{"Green Room", "3:18"}, {"Rain Study", "4:02"}, {"High Meadow", "3:46"},
      {"Open Window", "3:12"}, {"Sunday Drive", "4:27"}, {"Home Again", "3:51"},
      {"Fern Trail", "4:14"}, {"Woodsmoke", "3:35"}, {"Creek Bed", "4:09"},
      {"Dusk Chorus", "4:38"}}},
    {"Soft Signal", "June Reed",
     {{"Paper Moon", "3:36"}, {"Soft Signal", "4:04"}, {"Quiet Company", "3:57"},
      {"Side Street", "3:09"}, {"Out of Town", "4:22"}, {"Letters", "3:44"},
      {"Corner Cafe", "4:16"}, {"Rainy Glass", "3:52"}, {"Late Train", "4:31"},
      {"Starlight", "4:19"}}},
    {"Parallel Lines", "Lake District",
     {{"First Rail", "3:26"}, {"Northbound", "4:19"}, {"Parallel Lines", "4:06"},
      {"Passing Towns", "3:58"}, {"The Crossing", "3:25"}, {"Terminus", "4:48"},
      {"Iron Bridge", "4:11"}, {"Mile Marker", "3:47"}, {"Night Express", "4:29"},
      {"Station Glow", "4:53"}}},
    {"Daymark", "The Headlands",
     {{"Landfall", "3:43"}, {"Headland Road", "4:25"}, {"White Marker", "3:59"},
      {"West Wind", "3:27"}, {"Daymark", "4:13"}, {"The Long Walk", "3:49"},
      {"Sea Wall", "4:32"}, {"Cliff Path", "3:54"}, {"North Beacon", "4:18"},
      {"Tide Pool", "4:41"}}},
    {"Westbound", "Cedar Atlas",
     {{"Brake Lights", "3:19"}, {"Overpass", "4:40"}, {"County Line", "4:03"},
      {"Motel Sign", "3:31"}, {"Westbound", "3:52"}, {"State Road", "4:17"},
      {"Rest Stop", "3:46"}, {"Red Desert", "4:28"}, {"High Plains", "4:05"},
      {"Coastline", "4:49"}}},
    {"Still Life", "Hotel Pines",
     {{"Cut Flowers", "3:26"}, {"Still Life", "4:26"}, {"Studio Keys", "3:54"},
      {"Tungsten", "4:02"}, {"Last Exposure", "3:36"}, {"Porcelain", "3:48"},
      {"Silver Frame", "4:15"}, {"Window Shade", "3:41"}, {"Quiet Noon", "4:22"},
      {"Evening Lamp", "4:37"}}},
};
constexpr int kFallbackAlbumCount = static_cast<int>(std::size(kFallbackAlbums));

struct AlbumView {
  const char* title;
  const char* artist;
  int track_count;
  const render::SurfaceView* cover;
  const assets::BakedTrack* baked_tracks;
  const Track* fallback_tracks;

  const char* TrackTitle(int i) const {
    return baked_tracks != nullptr ? baked_tracks[i].title : fallback_tracks[i].title;
  }
  const char* TrackDuration(int i) const {
    return baked_tracks != nullptr ? baked_tracks[i].duration : fallback_tracks[i].duration;
  }
};

int CatalogCount() {
  return assets::AlbumCount() > 0 ? assets::AlbumCount() : kFallbackAlbumCount;
}

AlbumView CatalogAlbum(int index) {
  if (assets::AlbumCount() > 0) {
    const auto* a = assets::AlbumAt(index);
    return {a->title, a->artist, a->track_count, a->cover, a->tracks, nullptr};
  }
  const auto& a = kFallbackAlbums[index];
  return {a.title, a.artist, kFallbackTrackCount, nullptr, nullptr, a.tracks};
}

constexpr int kSlotRadius = 8;
constexpr int kSlotCount = 2 * kSlotRadius + 1;
constexpr int kDemoAlbum = 6;

enum class FlowState { kBrowse, kOpening, kOpen, kClosing };
enum class TextAlign { kLeft, kCenter, kRight };

struct CoverSlot {
  int item = 0;
  bool active = false;
  core::SpringState x;
  core::SpringState z;
  core::SpringState yaw;
};

struct TargetSlotPose {
  float x = 0;
  float z = 0;
  float yaw = 0;
};

int AlbumIndex(int item) {
  const int count = CatalogCount();
  return (item % count + count) % count;
}

float Smoothstep(float t) {
  t = std::clamp(t, 0.0f, 1.0f);
  return t * t * (3 - 2 * t);
}

// C-infinity soft unit clamp: linear near 0, asymptotically +/-1 with zero kink at |x| = 1.
float SoftClamp(float x) {
  const float x2 = x * x;
  const float x6 = x2 * x2 * x2;
  return x / std::pow(1.0f + x6, 1.0f / 6.0f);
}

uint8_t Byte(float value) {
  return static_cast<uint8_t>(std::lround(value));
}

void DrawText(Canvas& canvas, uint32_t id, const char* text, const BitmapFont* font,
              int x, int baseline, Color color, TextAlign align = TextAlign::kLeft,
              int max_width = 0) {
  if (font == nullptr || text == nullptr) {
    return;
  }
  char fitted[96];
  const char* draw_text = text;
  if (max_width > 0) {
    const std::size_t len = std::strlen(text);
    if (font->MeasureText(text, len).width > max_width) {
      std::size_t cut = std::min(len, sizeof(fitted) - 4);
      while (cut > 0) {
        std::memcpy(fitted, text, cut);
        std::memcpy(fitted + cut, "...", 4);
        if (font->MeasureText(fitted, cut + 3).width <= max_width) {
          break;
        }
        --cut;
      }
      if (cut == 0) {
        std::memcpy(fitted, "...", 4);
      }
      draw_text = fitted;
    }
  }
  if (align != TextAlign::kLeft) {
    const int width = font->MeasureText(draw_text, std::strlen(draw_text)).width;
    x -= align == TextAlign::kCenter ? width / 2 : width;
  }
  const Point origin{static_cast<int16_t>(x), static_cast<int16_t>(baseline - font->baseline)};
  canvas.Text(id, origin, draw_text, *font, color);
}

Color Gradient(Color top, Color middle, Color bottom, float t, float middle_at) {
  return t < middle_at ? Color::Lerp(top, middle, t / middle_at)
                       : Color::Lerp(middle, bottom, (t - middle_at) / (1 - middle_at));
}

float NoteHeadDistance(float x, float y) {
  const float major = 0.9205f * x - 0.3907f * y;
  const float minor = 0.3907f * x + 0.9205f * y;
  return (std::hypot(major / 0.115f, minor / 0.079f) - 1) * 0.079f;
}

float NoteDistance(float x, float y) {
  constexpr float kLeftStem = 0.362f;
  constexpr float kRightStem = 0.720f;
  constexpr float kHalfStem = 0.029f;
  const float beam_top = 0.215f - 0.255f * (x - kLeftStem);
  const float beam = std::max({kLeftStem - kHalfStem - x, x - kRightStem - kHalfStem,
                               beam_top - y, y - beam_top - 0.152f});
  const float left_stem = std::max({std::abs(x - kLeftStem) - kHalfStem,
                                    beam_top - y, y - 0.745f});
  const float right_stem = std::max({std::abs(x - kRightStem) - kHalfStem,
                                     beam_top - y, y - 0.682f});
  return std::min({beam, left_stem, right_stem, NoteHeadDistance(x - 0.278f, y - 0.752f),
                   NoteHeadDistance(x - 0.636f, y - 0.688f)});
}

void PaintSleeve(const Surface& surface) {
  const float pixel = 1.0f / surface.width;
  for (int y = 0; y < surface.height; ++y) {
    auto* row = surface.RowArgb8888(y);
    const float v = (y + 0.5f) * pixel;
    const Color slate = Gradient(Color::FromHex(0x567596), Color::FromHex(0x345274),
                                 Color::FromHex(0x1d3450), v, 0.48f);
    const Color note_fill = Color::Lerp(Color::FromHex(0xcddae6), Color::FromHex(0xb5c6d6), v);
    for (int x = 0; x < surface.width; ++x) {
      const float u = (x + 0.5f) * pixel;
      const float shadow = 1 - Smoothstep((NoteDistance(u - 0.010f, v - 0.014f) + pixel) / 0.024f);
      const Color bg = Color::Lerp(slate, Color::FromHex(0x0c192a), 0.30f * shadow);
      const float note = std::clamp(0.5f - NoteDistance(u, v) / pixel, 0.0f, 1.0f);
      row[x] = Color::Lerp(bg, note_fill, note).ToPremulArgb8888();
    }
  }
}

void PaintStatusBar(OwnedSurface& bar) {
  const Surface surface = bar.MutableSurface();
  for (int y = 0; y < surface.height; ++y) {
    auto* row = surface.RowArgb8888(y);
    Color fill;
    if (y >= surface.height - 2) {
      fill = Color::FromHex(0x7995a3);
    } else {
      const float t = static_cast<float>(y) / (surface.height - 3);
      fill = Color::Lerp(Color::FromHex(0xfeffff), Color::FromHex(0xb1b6b9), t);
    }
    const uint32_t premul = fill.ToPremulArgb8888();
    for (int x = 0; x < surface.width; ++x) {
      row[x] = premul;
    }
  }

  for (int bar_idx = 0; bar_idx < 2; ++bar_idx) {
    const int bx0 = 548 + bar_idx * 11;
    const int bx1 = bx0 + 7;
    for (int y = 10; y < 29; ++y) {
      auto* row = surface.RowArgb8888(y);
      const float t = static_cast<float>(y - 10) / 18.0f;
      const Color inner = Gradient(Color::FromHex(0x3e86ae), Color::FromHex(0x58c7ef),
                                   Color::FromHex(0x4381a8), t, 0.45f);
      for (int x = bx0; x < bx1; ++x) {
        const bool edge = x == bx0 || x == bx1 - 1 || y == 10 || y == 28;
        row[x] = (edge ? Color::FromHex(0x2d6485) : inner).ToPremulArgb8888();
      }
    }
  }

  constexpr int kBatX0 = 578;
  constexpr int kBatX1 = 624;
  constexpr int kBatY0 = 10;
  constexpr int kBatY1 = 29;
  constexpr int kFillX1 = 615;
  for (int y = kBatY0; y < kBatY1; ++y) {
    auto* row = surface.RowArgb8888(y);
    const float t = static_cast<float>(y - kBatY0) / (kBatY1 - kBatY0 - 1);
    const Color base_green = Color::FromHex(0xa5e07f);
    Color green;
    if (t < 0.38f) {
      green = Color::Lerp(base_green, Color::FromHex(0xd2f0bf), Smoothstep(t / 0.38f));
    } else {
      green = Color::Lerp(Color::FromHex(0x84b365), Color::FromHex(0x63874c),
                          (t - 0.38f) / 0.62f);
    }
    const Color empty = Color::Lerp(Color::FromHex(0x54585b), Color::FromHex(0xa8acb0), t);
    for (int x = kBatX0; x < kBatX1; ++x) {
      const bool border = x <= kBatX0 + 1 || x >= kBatX1 - 2 || y <= kBatY0 + 1 || y >= kBatY1 - 2;
      const Color c = border ? Color::FromHex(0x626262) : (x < kFillX1 ? green : empty);
      row[x] = c.ToPremulArgb8888();
    }
    if (y >= 15 && y < 24) {
      for (int x = kBatX1; x < kBatX1 + 4; ++x) {
        const bool cap_edge = x == kBatX1 + 3 || y == 15 || y == 23;
        row[x] = (cap_edge ? Color::FromHex(0x626262) : Color::FromHex(0xc4c4c4)).ToPremulArgb8888();
      }
    }
  }

  StaticDisplayList<1> lettering;
  Canvas canvas(lettering.List(), {0, 0, kStatusTexWidth, kStatusTexHeight});
  DrawText(canvas, 1, "Cover Flow", assets::StatusFont(), 14, 28, kBlack);
  SoftwareRasterizer rasterizer;
  (void)bar.RenderTo(rasterizer, lettering.List(), {}, false);
}

struct SleevePose {
  float x;
  float y;
  float z;
  float yaw;
  float width;
  float height;
  float left_light;
  float right_light;
  float reflection_alpha;
  bool back = false;
};

using Quad = std::array<MeshVertex, 4>;

struct ProjectedSleeve {
  Quad face;
  Quad mirror;
  SurfaceView texture{};
  uint32_t texture_version = 0;
  uint32_t id = 0;
  bool valid = false;
  bool dither = false;
};

class CoverFlow final : public IExampleApp {
 public:
  const char* Name() const override { return "l1_cover_flow"; }

  bool Init(const ExampleHostContext& host) override {
    if (host.allocator == nullptr) {
      return false;
    }
    scale_ = std::min(host.caps.width / kStageWidth, host.caps.height / kStageHeight);
    stage_left_ = (host.caps.width - kStageWidth * scale_) * 0.5f;
    stage_top_ = (host.caps.height - kStageHeight * scale_) * 0.5f;
    center_ = {host.caps.width * 0.5f, stage_top_ + kCameraY * scale_};
    stage_clip_ = {static_cast<int16_t>(std::lround(stage_left_)),
                   static_cast<int16_t>(std::lround(stage_top_)),
                   static_cast<int16_t>(std::lround(kStageWidth * scale_)),
                   static_cast<int16_t>(std::lround(kStageHeight * scale_))};
    const int16_t bar_h = static_cast<int16_t>(std::lround(kStatusBarHeight * scale_));
    viewport_clip_ = {stage_clip_.x, static_cast<int16_t>(stage_clip_.y + bar_h),
                      stage_clip_.width, static_cast<int16_t>(stage_clip_.height - bar_h)};
    extra_x_ = (kFirstSideX - kStackStep) / SoftClamp(kXSlope);
    selected_item_ = kDemoAlbum;
    flip_item_ = kDemoAlbum;
    selected_track_ = 0;
    scroll_offset_ = 0;
    position_ = selected_item_ - 1;
    velocity_ = 0;
    cruise_.SnapTo(0);
    flow_lean_.SnapTo(0);
    flip_.SnapTo(0);
    state_ = FlowState::kBrowse;
    demo_ms_ = 0;
    demo_burst_triggered_ = false;
    interactive_ = pointer_pressed_ = false;
    card_album_ = card_track_ = card_scroll_ = caption_album_ = -1;
    for (auto& slot : slots_) {
      slot.active = false;
    }
    SyncSlots(true);
    if (!Allocate(*host.allocator, cover_, kCoverTexSize, kCoverTexSize) ||
        !Allocate(*host.allocator, status_bar_, kStatusTexWidth, kStatusTexHeight) ||
        !Allocate(*host.allocator, card_, kCardTexWidth, kCardTexHeight) ||
        !Allocate(*host.allocator, caption_, kCaptionTexWidth, kCaptionTexHeight)) {
      Shutdown();
      return false;
    }
    PaintSleeve(cover_.MutableSurface());
    PaintStatusBar(status_bar_);
    return true;
  }

  void Shutdown() override {
    cover_.Destroy();
    status_bar_.Destroy();
    card_.Destroy();
    caption_.Destroy();
  }

  void Update(uint32_t dt_ms, uint32_t) override {
    if (interactive_) {
      UpdatePhysics(dt_ms);
    } else {
      UpdateDemo(dt_ms);
    }
  }

  void OnInput(const core::InputEvent& event) override {
    using core::InputEventType;
    using core::KeyCode;
    switch (event.type) {
      case InputEventType::kKeyDown:
        switch (event.key) {
          case KeyCode::kLeft: MoveSelection(-1); break;
          case KeyCode::kRight: MoveSelection(1); break;
          case KeyCode::kUp:
          case KeyCode::kDown:
            if (state_ == FlowState::kOpen || state_ == FlowState::kOpening) {
              MoveSelection(event.key == KeyCode::kUp ? -1 : 1);
            }
            break;
          case KeyCode::kSelect: Toggle(); break;
          case KeyCode::kBack:
            TakeControl();
            if (state_ == FlowState::kOpening || state_ == FlowState::kOpen) {
              state_ = FlowState::kClosing;
            }
            break;
          default: break;
        }
        break;
      case InputEventType::kEncoderDelta:
        if (event.encoder_delta != 0) {
          MoveSelection(event.encoder_delta);
        }
        break;
      case InputEventType::kEncoderClick:
        Toggle();
        break;
      case InputEventType::kPointerDown:
        pointer_pressed_ = HitCenter(event.pos);
        TakeControl();
        break;
      case InputEventType::kPointerUp:
        if (pointer_pressed_ && HitCenter(event.pos)) {
          Toggle();
        }
        pointer_pressed_ = false;
        break;
      default:
        break;
    }
  }

  void Render(Canvas& canvas) override {
    canvas.Clear(1, kWhite);
    const auto stage_scope = canvas.EnterClipScope(stage_clip_);

    {
      const auto view_scope = canvas.EnterClipScope(viewport_clip_);
      std::array<const CoverSlot*, kSlotCount> order{};
      int count = 0;
      for (const auto& slot : slots_) {
        if (slot.active) {
          order[count++] = &slot;
        }
      }
      const bool flipping = flip_.value > 0.005f;
      std::sort(order.begin(), order.begin() + count, [&](const CoverSlot* a, const CoverSlot* b) {
        const bool a_hero = flipping && a->item == flip_item_;
        const bool b_hero = flipping && b->item == flip_item_;
        if (a_hero != b_hero) {
          return b_hero;
        }
        const float ax = std::abs(a->x.value);
        const float bx = std::abs(b->x.value);
        return ax == bx ? a->item < b->item : ax > bx;
      });

      std::array<ProjectedSleeve, kSlotCount> sleeves{};
      for (int i = 0; i < count; ++i) {
        sleeves[i] = ProjectSleeve(*order[i]);
      }
      for (int i = 0; i < count; ++i) {
        DrawSleeve(canvas, sleeves[i], true);
      }
      for (int i = 0; i < count; ++i) {
        DrawSleeve(canvas, sleeves[i], false);
      }
      DrawCaption(canvas, AlbumIndex(CenteredItem()));
      canvas.ExitClipScope(view_scope);
    }

    const float bar_scale = scale_ * 0.5f;
    const Matrix2D bar_transform{.a = bar_scale,
                                 .d = bar_scale,
                                 .tx = stage_left_,
                                 .ty = stage_top_};
    canvas.BlitTransform(42, status_bar_.View(), bar_transform, SampleMode::kBilinear,
                         status_bar_.Version(), BlendMode::kSrcOver);

    canvas.ExitClipScope(stage_scope);
  }

 private:
  static constexpr float kXSlope = 1.05f;
  static constexpr float kYawSlope = 1.24f;
  static constexpr float kZSlope = 1.34f;

  static bool Allocate(IAllocator& allocator, OwnedSurface& surface,
                       int16_t width, int16_t height) {
    return surface.Create(allocator, width, height, PixelFormat::kArgb8888) == RenderStatus::kOk;
  }

  int CenteredItem() const { return static_cast<int>(std::round(position_)); }

  float Flip() const { return std::clamp(flip_.value, 0.0f, 1.0f); }

  int CurrentTrackCount() const {
    return std::max(1, CatalogAlbum(AlbumIndex(selected_item_)).track_count);
  }

  void ClampScroll() {
    const int total = CurrentTrackCount();
    selected_track_ = std::clamp(selected_track_, 0, total - 1);
    if (selected_track_ < scroll_offset_) {
      scroll_offset_ = selected_track_;
    } else if (selected_track_ >= scroll_offset_ + kVisibleRows) {
      scroll_offset_ = selected_track_ - kVisibleRows + 1;
    }
    scroll_offset_ = std::clamp(scroll_offset_, 0, std::max(0, total - kVisibleRows));
  }

  TargetSlotPose ComputeTargetPose(int item) const {
    const float delta = static_cast<float>(item - position_);
    const float cruise = std::clamp(cruise_.value, 0.0f, 1.0f);
    const float focus = 1.0f - 0.55f * cruise;
    const float soft_x = SoftClamp(kXSlope * delta);
    const float soft_yaw = SoftClamp(kYawSlope * delta);
    const float soft_z = SoftClamp(kZSlope * delta);

    const float x = kStackStep * delta + extra_x_ * focus * soft_x;
    const float z = kSideZ * (1.0f - focus * (1.0f - soft_z * soft_z)) + kFastPullbackZ * cruise;
    const float yaw_norm = std::clamp(soft_yaw + (1.0f - focus) * flow_lean_.value, -1.0f, 1.0f);
    return {.x = x, .z = z, .yaw = kShelfYaw * yaw_norm};
  }

  void SyncSlots(bool snap) {
    const int center = CenteredItem();
    const int min_item = center - kSlotRadius;
    const int max_item = center + kSlotRadius;
    std::array<bool, kSlotCount> present{};

    for (auto& slot : slots_) {
      if (slot.active && slot.item >= min_item && slot.item <= max_item) {
        present[slot.item - min_item] = true;
      } else {
        slot.active = false;
      }
    }

    int free_idx = 0;
    for (int offset = 0; offset < kSlotCount; ++offset) {
      if (present[offset]) {
        continue;
      }
      while (free_idx < kSlotCount && slots_[free_idx].active) {
        ++free_idx;
      }
      if (free_idx >= kSlotCount) {
        break;
      }
      const int item = min_item + offset;
      const TargetSlotPose target = ComputeTargetPose(item);
      auto& slot = slots_[free_idx++];
      slot.item = item;
      slot.active = true;
      slot.x.SnapTo(target.x);
      if (!snap && velocity_ != 0.0) {
        slot.x.velocity = static_cast<float>(-velocity_) * kStackStep;
        slot.x.active = true;
      }
      slot.z.SnapTo(target.z);
      slot.yaw.SnapTo(target.yaw);
    }
  }

  void StepPhysicsSubstep(uint32_t dt_ms) {
    const double dt = dt_ms * 0.001;
    // Velocity-bounded critically damped scroll kinematics (zero overshoot, zero spike).
    const double error = static_cast<double>(selected_item_) - position_;
    const double desired_vel =
        std::clamp(error * kScrollTrackGain, static_cast<double>(-kMaxScrollSpeed),
                   static_cast<double>(kMaxScrollSpeed));
    const double alpha = 1.0 - std::exp(-static_cast<double>(kScrollAccel) * dt);
    velocity_ += (desired_vel - velocity_) * alpha;
    position_ += velocity_ * dt;
    if (std::abs(static_cast<double>(selected_item_) - position_) < 0.0004 &&
        std::abs(velocity_) < 0.004) {
      position_ = selected_item_;
      velocity_ = 0;
    }

    const float speed = static_cast<float>(std::abs(velocity_));
    const float target_cruise = std::clamp((speed - 7.5f) / 3.5f, 0.0f, 1.0f);
    cruise_.SetTarget(target_cruise);
    cruise_.Step(dt_ms, target_cruise > cruise_.value ? kCruiseAttackSpring : kCruiseReleaseSpring);

    const float target_lean = std::clamp(static_cast<float>(-velocity_) * 0.055f, -0.38f, 0.38f);
    flow_lean_.SetTarget(target_lean);
    flow_lean_.Step(dt_ms, kFlowLeanSpring);

    const float flip_target =
        (state_ == FlowState::kOpening || state_ == FlowState::kOpen) ? 1.0f : 0.0f;
    flip_.SetTarget(flip_target);
    flip_.Step(dt_ms, kFlipSpring);
    if (state_ == FlowState::kOpening && flip_.value >= 0.985f) {
      state_ = FlowState::kOpen;
    } else if (state_ == FlowState::kClosing && flip_.value <= 0.015f) {
      state_ = FlowState::kBrowse;
    }

    SyncSlots(false);
    for (auto& slot : slots_) {
      if (!slot.active) {
        continue;
      }
      const TargetSlotPose target = ComputeTargetPose(slot.item);
      slot.x.SetTarget(target.x);
      slot.x.Step(dt_ms, kSlotXSpring);
      slot.z.SetTarget(target.z);
      slot.z.Step(dt_ms, kSlotZSpring);
      slot.yaw.SetTarget(target.yaw);
      slot.yaw.Step(dt_ms, kSlotYawSpring);
    }
  }

  void UpdatePhysics(uint32_t dt_ms) {
    // Substep at <= 4 ms for identical physical trajectories across 30/60/120 Hz hosts.
    uint32_t remaining = std::min(dt_ms, 100u);
    while (remaining > 0) {
      const uint32_t step = std::min(remaining, kSubStepMs);
      StepPhysicsSubstep(step);
      remaining -= step;
    }
  }

  void UpdateDemo(uint32_t dt_ms) {
    while (dt_ms > 0) {
      const uint32_t boundary = demo_ms_ < kDemoOpenMs ? kDemoOpenMs :
                                demo_ms_ < kDemoCloseMs ? kDemoCloseMs :
                                demo_ms_ < kDemoBurstMs ? kDemoBurstMs : kDemoLengthMs;
      const uint32_t step = std::min(dt_ms, boundary - demo_ms_);
      UpdatePhysics(step);
      demo_ms_ += step;
      dt_ms -= step;
      if (demo_ms_ == kDemoOpenMs) {
        flip_item_ = selected_item_;
        state_ = FlowState::kOpening;
      } else if (demo_ms_ == kDemoCloseMs) {
        state_ = FlowState::kClosing;
      } else if (demo_ms_ == kDemoBurstMs && !demo_burst_triggered_) {
        demo_burst_triggered_ = true;
        selected_item_ += 4;
      } else if (demo_ms_ == kDemoLengthMs) {
        demo_ms_ = 0;
        demo_burst_triggered_ = false;
        ++selected_item_;
        selected_track_ = 0;
        scroll_offset_ = 0;
      } else if (state_ == FlowState::kOpen && demo_ms_ > kDemoOpenMs + 420) {
        const uint32_t open_elapsed = demo_ms_ - kDemoOpenMs - 420;
        selected_track_ = static_cast<int>(std::min(open_elapsed / kDemoTrackMs, 3u));
        ClampScroll();
      }
    }
  }

  void TakeControl() {
    if (interactive_) {
      return;
    }
    interactive_ = true;
    if (state_ == FlowState::kBrowse) {
      selected_item_ = CenteredItem();
    }
  }

  void MoveSelection(int delta) {
    TakeControl();
    if (state_ == FlowState::kBrowse || state_ == FlowState::kClosing) {
      state_ = FlowState::kBrowse;
      selected_item_ += delta;
    } else if (state_ == FlowState::kOpen || state_ == FlowState::kOpening) {
      selected_track_ = std::clamp(selected_track_ + delta, 0, CurrentTrackCount() - 1);
      ClampScroll();
    }
  }

  void Toggle() {
    TakeControl();
    switch (state_) {
      case FlowState::kBrowse: {
        const int target = CenteredItem();
        selected_item_ = target;
        if (flip_item_ != target) {
          flip_.SnapTo(0.0f);
          flip_item_ = target;
        }
        selected_track_ = 0;
        scroll_offset_ = 0;
        state_ = FlowState::kOpening;
        break;
      }
      case FlowState::kOpening:
      case FlowState::kOpen:
        state_ = FlowState::kClosing;
        break;
      case FlowState::kClosing:
        selected_item_ = flip_item_;
        state_ = FlowState::kOpening;
        break;
    }
  }

  static constexpr int16_t kBorderWidth = 2;
  static constexpr int16_t kHeaderHeight = 88;
  static constexpr int16_t kRowHeight = 48;
  static constexpr int16_t kTextLeft = 22;
  static constexpr int16_t kDurationRight = 496;
  static constexpr int16_t kScrollX0 = 508;
  static constexpr int16_t kScrollX1 = 514;

  void PaintCard(const Surface& surface, int track_count) const {
    constexpr auto kBorder = Color::FromHex(0xb0b8c2);
    constexpr auto kBody = Color::FromHex(0xffffff);
    constexpr auto kThumb = Color::FromHex(0x4b5563);
    const int selected_row = selected_track_ - scroll_offset_;
    const int selection_y = kHeaderHeight + selected_row * kRowHeight;

    const int track_top = kHeaderHeight + 8;
    const int track_bot = surface.height - 8;
    const int track_span = track_bot - track_top;
    const bool show_scroll = track_count > kVisibleRows;
    const int thumb_h =
        show_scroll ? std::max(36, (track_span * kVisibleRows) / track_count) : track_span;
    const int max_scroll = std::max(1, track_count - kVisibleRows);
    const int thumb_top = track_top + ((track_span - thumb_h) * scroll_offset_) / max_scroll;
    const int thumb_bot = thumb_top + thumb_h;

    for (int y = 0; y < surface.height; ++y) {
      Color fill = kBody;
      if (y >= kBorderWidth && y < kHeaderHeight) {
        const float t = static_cast<float>(y - kBorderWidth) / (kHeaderHeight - kBorderWidth - 1);
        fill = Color::Lerp(Color::FromHex(0x6585ad), Color::FromHex(0x789ab3), t);
        if (y >= kHeaderHeight - kBorderWidth) {
          fill = Color::FromHex(0x6d87a3);
        }
      } else if (selected_row >= 0 && selected_row < kVisibleRows &&
                 y >= selection_y && y < selection_y + kRowHeight) {
        const float t = static_cast<float>(y - selection_y) / (kRowHeight - 1);
        fill = Color::Lerp(Color::FromHex(0x3cb8ff), Color::FromHex(0x347ab5), t);
        if (y >= selection_y + kRowHeight - kBorderWidth) {
          fill = Color::FromHex(0x2b689c);
        }
      }

      auto* pixels = surface.RowArgb8888(y);
      const bool in_thumb_y = show_scroll && y >= thumb_top && y < thumb_bot;
      for (int x = 0; x < surface.width; ++x) {
        Color ink = fill;
        if (x < kBorderWidth || x >= surface.width - kBorderWidth || y < kBorderWidth) {
          ink = kBorder;
        } else if (in_thumb_y && x >= kScrollX0 && x < kScrollX1) {
          ink = kThumb;
        }
        pixels[x] = ink.ToPremulArgb8888();
      }
    }
  }

  void PrepareCard(int index) {
    if (index == card_album_ && selected_track_ == card_track_ && scroll_offset_ == card_scroll_) {
      return;
    }
    const AlbumView album = CatalogAlbum(index);
    PaintCard(card_.MutableSurface(), album.track_count);

    StaticDisplayList<2 + 2 * kVisibleRows> lettering;
    Canvas canvas(lettering.List(), {0, 0, kCardTexWidth, kCardTexHeight});
    constexpr int kHeaderMaxW = kCardTexWidth - 2 * kTextLeft;
    constexpr int kTrackMaxW = kDurationRight - kTextLeft - 76;
    DrawText(canvas, 1, album.title, assets::CardTitleFont(), kTextLeft, 41, kWhite,
             TextAlign::kLeft, kHeaderMaxW);
    DrawText(canvas, 2, album.artist, assets::CardArtistFont(), kTextLeft, 71,
             Color::FromHex(0xebf3fa), TextAlign::kLeft, kHeaderMaxW);

    for (int row = 0; row < kVisibleRows; ++row) {
      const int track_index = scroll_offset_ + row;
      if (track_index >= album.track_count) {
        break;
      }
      const int baseline = kHeaderHeight + row * kRowHeight + 33;
      const auto id = static_cast<uint32_t>(3 + row * 2);
      const bool selected = track_index == selected_track_;
      const Color text_color = selected ? kWhite : kBlack;
      DrawText(canvas, id, album.TrackTitle(track_index), assets::CardTrackFont(), kTextLeft,
               baseline, text_color, TextAlign::kLeft, kTrackMaxW);
      DrawText(canvas, id + 1, album.TrackDuration(track_index), assets::CardTrackFont(),
               kDurationRight, baseline, text_color, TextAlign::kRight);
    }

    SoftwareRasterizer rasterizer;
    if (card_.RenderTo(rasterizer, lettering.List(), {}, false) == RenderStatus::kOk) {
      card_album_ = index;
      card_track_ = selected_track_;
      card_scroll_ = scroll_offset_;
    }
  }

  SleevePose Pose(const CoverSlot& slot) const {
    const float turn = std::clamp(std::abs(slot.yaw.value) / kShelfYaw, 0.0f, 1.0f);
    const float flip = Flip();
    const float near_light = std::lerp(255.0f, 252.0f, turn);
    const float far_light = std::lerp(255.0f, 185.0f, turn);
    const bool facing_right = slot.yaw.value < 0;
    SleevePose pose{
        .x = slot.x.value * scale_,
        .y = (kCoverY - kCameraY) * scale_,
        .z = slot.z.value * scale_,
        .yaw = slot.yaw.value,
        .width = kCoverSize * scale_,
        .height = kCoverSize * scale_,
        .left_light = facing_right ? near_light : far_light,
        .right_light = facing_right ? far_light : near_light,
        .reflection_alpha = std::lerp(0.38f, 0.30f, turn)};

    if (slot.item == flip_item_ && flip > 0.0f) {
      pose.x *= 1 - flip;
      pose.y = std::lerp(pose.y, (kCardY - kCameraY) * scale_, flip);
      pose.z = pose.z * (1 - flip) + 12 * std::sin(kPi * flip) * scale_;
      pose.yaw = std::lerp(pose.yaw, kPi, flip);
      pose.back = pose.yaw > kPi * 0.5f;
      if (pose.back) {
        pose.yaw -= kPi;
      }
      pose.width = std::lerp(kCoverSize, kCardTexWidth * 0.5f, flip) * scale_;
      pose.height = std::lerp(kCoverSize, kCardTexHeight * 0.5f, flip) * scale_;
      pose.left_light = std::lerp(pose.left_light, 255.0f, flip);
      pose.right_light = std::lerp(pose.right_light, 255.0f, flip);
      pose.reflection_alpha *= pose.back ? 0 : std::max(1 - 2 * flip, 0.0f);
    } else if (flip > 0.0f) {
      const float side_sign = slot.item < flip_item_ ? -1.0f : 1.0f;
      pose.x += side_sign * 12 * flip * scale_;
    }
    return pose;
  }

  bool Project(const SleevePose& pose, int texture_width, int texture_height, bool reflection,
               Quad& quad) const {
    const auto left = Byte(pose.left_light);
    const auto right = Byte(pose.right_light);
    const auto alpha = reflection ? Byte(255 * pose.reflection_alpha) : uint8_t{255};
    const auto bottom_alpha = reflection ? uint8_t{0} : alpha;
    const float height = pose.height * (reflection ? kReflectionDepth : 1.0f);
    // Sampling to the center of the opaque last texel keeps both faces flush with the seam.
    const float last_row = texture_height - 0.5f;
    return ProjectQuad3D({.center = center_,
                          .width = pose.width,
                          .height = height,
                          .yaw_rad = pose.yaw,
                          .translate_x = pose.x,
                          .translate_y = pose.y + (reflection ? (pose.height + height) * 0.5f : 0),
                          .translate_z = pose.z,
                          .focal_length = kFocalLength * scale_,
                          .src_v0 = reflection ? last_row : 0.0f,
                          .src_u1 = static_cast<float>(texture_width),
                          .src_v1 = reflection ? last_row - texture_height * kReflectionDepth
                                               : last_row,
                          .top_left = {left, left, left, alpha},
                          .top_right = {right, right, right, alpha},
                          .bottom_right = {right, right, right, bottom_alpha},
                          .bottom_left = {left, left, left, bottom_alpha}}, quad.data());
  }

  ProjectedSleeve ProjectSleeve(const CoverSlot& slot) {
    const SleevePose pose = Pose(slot);
    if (std::abs(std::abs(pose.yaw) - kPi * 0.5f) < 1e-5f) {
      return {};
    }
    const int index = AlbumIndex(slot.item);
    SurfaceView view{};
    uint32_t version = 1;
    bool dither = false;
    if (pose.back) {
      PrepareCard(index);
      view = card_.View();
      version = card_.Version();
    } else {
      const AlbumView album = CatalogAlbum(index);
      if (album.cover != nullptr) {
        view = *album.cover;
        version = 1;
      } else {
        view = cover_.View();
        version = cover_.Version();
        dither = true;
      }
    }
    ProjectedSleeve sleeve;
    if (!Project(pose, view.width, view.height, false, sleeve.face) ||
        !Project(pose, view.width, view.height, true, sleeve.mirror)) {
      return {};
    }

    // Both polygons share identical projected seam vertices, including their depth.
    for (int i = 0; i < 2; ++i) {
      const auto& corner = sleeve.face[3 - i];
      sleeve.mirror[i].x = corner.x;
      sleeve.mirror[i].y = corner.y;
      sleeve.mirror[i].w = corner.w;
    }
    sleeve.texture = view;
    sleeve.texture_version = version;
    const auto slot_index = static_cast<uint32_t>(&slot - slots_.data());
    sleeve.id = 100 + 2 * slot_index;
    sleeve.valid = true;
    sleeve.dither = dither;
    return sleeve;
  }

  static void DrawSleeve(Canvas& canvas, const ProjectedSleeve& sleeve, bool reflection) {
    if (!sleeve.valid) {
      return;
    }
    const auto& quad = reflection ? sleeve.mirror : sleeve.face;
    if (reflection && quad[0].color.a == 0) {
      return;
    }
    // The hosts bind a FrameArena to retain the projected vertices.
    canvas.BlitQuad(sleeve.id + !reflection, sleeve.texture, quad.data(), SampleMode::kBilinear,
                    sleeve.texture_version, BlendMode::kSrcOver, 255, sleeve.dither);
  }

  const CoverSlot* FindSlot(int item) const {
    for (const auto& slot : slots_) {
      if (slot.active && slot.item == item) {
        return &slot;
      }
    }
    return nullptr;
  }

  bool HitCenter(Point point) const {
    const int item = state_ == FlowState::kBrowse ? CenteredItem() : selected_item_;
    const CoverSlot* slot = FindSlot(item);
    if (slot == nullptr) {
      return false;
    }
    const SleevePose pose = Pose(*slot);
    Quad quad;
    if (!Project(pose, kCoverTexSize, kCoverTexSize, false, quad)) {
      return false;
    }
    const auto cross = [](const MeshVertex& a, const MeshVertex& b, float x, float y) {
      return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
    };
    const float orientation = cross(quad[0], quad[1], quad[2].x, quad[2].y);
    if (std::abs(orientation) < 1.0f) {
      return false;
    }
    for (int i = 0; i < 4; ++i) {
      if (cross(quad[i], quad[(i + 1) % 4], point.x, point.y) * orientation < 0) {
        return false;
      }
    }
    return true;
  }

  void DrawCaption(Canvas& canvas, int index) {
    const auto opacity = Byte(255 * std::max(1 - 3.5f * Flip(), 0.0f));
    if (opacity == 0) {
      return;
    }
    if (index != caption_album_) {
      StaticDisplayList<2> lettering;
      Canvas caption(lettering.List(), {0, 0, kCaptionTexWidth, kCaptionTexHeight});
      const AlbumView album = CatalogAlbum(index);
      DrawText(caption, 1, album.title, assets::CaptionFont(), kCaptionTexWidth / 2, 34, kBlack,
               TextAlign::kCenter, kCaptionTexWidth - 16);
      DrawText(caption, 2, album.artist, assets::CaptionFont(), kCaptionTexWidth / 2, 70, kBlack,
               TextAlign::kCenter, kCaptionTexWidth - 16);
      SoftwareRasterizer rasterizer;
      if (caption_.RenderTo(rasterizer, lettering.List(), Color::FromHex(0, 0)) !=
          RenderStatus::kOk) {
        return;
      }
      caption_album_ = index;
    }

    const float text_scale = scale_ * 0.5f;
    const Matrix2D transform{.a = text_scale,
                             .d = text_scale,
                             .tx = center_.x - kCaptionTexWidth * text_scale * 0.5f,
                             .ty = stage_top_ + 204 * scale_ - 34 * text_scale};
    canvas.BlitTransform(40, caption_.View(), transform, SampleMode::kBilinear,
                         caption_.Version(), BlendMode::kSrcOver, opacity);
  }

  OwnedSurface cover_;
  OwnedSurface status_bar_;
  OwnedSurface card_;
  OwnedSurface caption_;
  std::array<CoverSlot, kSlotCount> slots_{};
  PointF center_;
  Rect stage_clip_;
  Rect viewport_clip_;
  float stage_left_ = 0;
  float stage_top_ = 0;
  float scale_ = 1;
  float extra_x_ = 0;
  double position_ = 0;
  double velocity_ = 0;
  core::SpringState cruise_;
  core::SpringState flow_lean_;
  core::SpringState flip_;
  uint32_t demo_ms_ = 0;
  int selected_item_ = 0;
  int flip_item_ = 0;
  int selected_track_ = 0;
  int scroll_offset_ = 0;
  int card_album_ = -1;
  int card_track_ = -1;
  int card_scroll_ = -1;
  int caption_album_ = -1;
  FlowState state_ = FlowState::kBrowse;
  bool demo_burst_triggered_ = false;
  bool interactive_ = false;
  bool pointer_pressed_ = false;
};

}

IExampleApp& GetExampleApp() {
  static CoverFlow app;
  return app;
}

}
