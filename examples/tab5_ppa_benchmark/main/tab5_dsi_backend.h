#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include <M5Unified.h>

#include "m5gfx_backend.h"
#include "mooncake_ui/render/display_backend.h"
#include "ppa_rasterizer.h"

namespace tab5 {

class Tab5DsiBackend final : public mcui::render::IDisplayBackend {
 public:
  static constexpr int16_t kWidth = 1280;
  static constexpr int16_t kHeight = 720;

  explicit Tab5DsiBackend(M5GFX& display, PpaFrameCounters& counters);
  ~Tab5DsiBackend() override;

  bool Init(CacheAlignment alignment, bool internal_display_initialized);
  void Bind(const mcui::render::Surface& primary, std::size_t alloc_bytes);
  void ForceFallback(bool force);
  bool VerifyReadback(const mcui::render::Surface& expected);
  bool fast() const { return client_ != nullptr && !forced_fallback_; }
  uint64_t present_us() const { return present_us_; }
  std::size_t region_count() const { return region_count_; }
  const auto& regions() const { return regions_; }
  bool regions_overflowed() const { return regions_overflowed_; }

  mcui::render::DisplayCaps Caps() const override;
  void BeginFrame(const mcui::render::Rect& dirty) override;
  void WaitSurfaceReady(const mcui::render::Surface&) override {}
  void Present(const mcui::render::Rect& area, const mcui::render::Surface& src) override;
  void EndFrame() override {}

 private:
  bool CanPresent(const mcui::render::Rect& area, const mcui::render::Surface& src) const;
  bool PresentFast(const mcui::render::Rect& area);
  void TakeCpuOwnership();

  M5GFX& display_;
  PpaFrameCounters& counters_;
  mcui::backend::M5GfxBackend<M5GFX> fallback_;
  mcui::render::Surface bound_primary_{};
  std::size_t bound_bytes_ = 0;
  std::size_t cache_line_ = 0;
  ppa_client_handle_t client_ = nullptr;
  PpaSignal signal_{};
  PpaSignal::Token token_{};
  void* dpi_fb_ = nullptr;
  bool device_owns_fb_ = false;
  bool forced_fallback_ = false;
  uint64_t present_us_ = 0;
  std::array<mcui::render::Rect, 128> regions_{};
  std::size_t region_count_ = 0;
  bool regions_overflowed_ = false;
};

}
