#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/compositor.h"
#include "ppa_rasterizer.h"
#include "tab5_dsi_backend.h"

namespace tab5 {

inline constexpr mcui::render::Rect kScreen{0, 0, Tab5DsiBackend::kWidth, Tab5DsiBackend::kHeight};
inline constexpr mcui::render::Rect kBlurArea{240, 120, 800, 480};
inline constexpr std::size_t kMaxCommands = 48;
inline constexpr std::size_t kWarmupFrames = 5;
inline constexpr std::size_t kVerifyFrames = 5;
inline constexpr std::size_t kTimedFrames = 30;

enum class Scene { kFillHeavy, kBlitBlend, kSrmTransform, kMixedUiEffects };
enum class Refresh { kFull, kDirty };
enum class RunMode { kSoftware, kStrict, kApprox };

struct SceneConfig {
  Scene scene;
  PpaPolicy policy;
};

inline constexpr std::array<SceneConfig, 6> kConfigurations{{
    {Scene::kFillHeavy, PpaPolicy::kStrictExact},
    {Scene::kBlitBlend, PpaPolicy::kStrictExact},
    {Scene::kBlitBlend, PpaPolicy::kExperimentalApprox},
    {Scene::kSrmTransform, PpaPolicy::kStrictExact},
    {Scene::kSrmTransform, PpaPolicy::kExperimentalApprox},
    {Scene::kMixedUiEffects, PpaPolicy::kStrictExact},
}};

struct Buffer {
  mcui::render::Surface surface{};
  std::size_t size = 0;

  Buffer() = default;
  Buffer(const Buffer&) = delete;
  Buffer& operator=(const Buffer&) = delete;
  ~Buffer();

  bool Allocate(CacheAlignment alignment, int16_t width, int16_t height,
                mcui::render::PixelFormat format = mcui::render::PixelFormat::kRgb565,
                int16_t stride_px = 0, std::size_t guard_bytes = 0);
  bool Register(PpaRasterizer& rasterizer, bool writable) const;
};

struct Assets {
  Buffer background;
  Buffer card;
  Buffer square;
  Buffer alpha;

  bool Init(CacheAlignment alignment);
  bool Register(PpaRasterizer& rasterizer) const;
};

struct Difference {
  uint64_t mismatched_pixels = 0;
  uint64_t over_threshold_pixels = 0;
  uint8_t max_r5_diff = 0;
  uint8_t max_g6_diff = 0;
  uint8_t max_b5_diff = 0;
  int first_frame = -1;
  int first_x = -1;
  int first_y = -1;

  void Compare(const mcui::render::Surface& actual, const mcui::render::Surface& reference,
               int frame, unsigned limit);
};

const char* Name(Scene scene);
const char* Name(PpaPolicy policy);
const char* Name(Refresh refresh);

bool BuildScene(mcui::render::DisplayList& list, const Assets& assets, SceneConfig config,
                unsigned frame);

struct SelfCheck {
  const char* name;
  const char* status;
  const char* reason = nullptr;
};

struct OffscreenChecks {
  SelfCheck effects_to_ppa{"cpu_effects_to_ppa", "SKIP"};
  SelfCheck source_borrow{"writable_source_borrow", "SKIP"};
  SelfCheck offscreen_4{"render_to_surface_4", "SKIP"};
  SelfCheck offscreen_5{"render_to_surface_5", "SKIP"};
  SelfCheck padding{"padding_tail_sentinels", "SKIP"};
  SelfCheck srm{"srm_positive_negative", "SKIP"};
  SelfCheck ordering{"cross_engine_ordering", "SKIP"};
  SelfCheck queue{"queue_limit", "SKIP"};
};

OffscreenChecks RunOffscreenChecks(PpaRasterizer& rasterizer,
                                   mcui::render::SoftwareRasterizer& software,
                                   PpaFrameCounters& counters, const Assets& assets,
                                   const mcui::render::Surface& a, const mcui::render::Surface& b,
                                   const Buffer& padded, const mcui::render::Surface& reference,
                                   mcui::render::EffectsScratch scratch);

}
