#include "tab5_dsi_backend.h"

#include <cstdint>

#include "esp_cache.h"
#include "esp_memory_utils.h"
#include "esp_timer.h"
#include "lgfx/v1/platforms/esp32p4/Panel_DSI.hpp"

namespace tab5 {

using namespace mcui::render;

namespace {

constexpr std::size_t kDpiBytes = std::size_t{Tab5DsiBackend::kWidth} * Tab5DsiBackend::kHeight * 2;
constexpr Rect kScreen{0, 0, Tab5DsiBackend::kWidth, Tab5DsiBackend::kHeight};

}

Tab5DsiBackend::Tab5DsiBackend(M5GFX& display, PpaFrameCounters& counters)
    : display_(display),
      counters_(counters),
      fallback_(display, {.use_dma = false, .byte_swap_565 = false}) {}

Tab5DsiBackend::~Tab5DsiBackend() {
  TakeCpuOwnership();
  if (client_ != nullptr && ppa_unregister_client(client_) != ESP_OK) {
    PpaFatalFault("failed to release an idle display client");
  }
}

bool Tab5DsiBackend::Init(CacheAlignment alignment, bool internal_display_initialized) {
  display_.setRotation(1);
  if (!alignment.valid() || !internal_display_initialized ||
      display_.getBoard() != m5::board_t::board_M5Tab5 || display_.width() != kWidth ||
      display_.height() != kHeight || display_.getColorDepth() != lgfx::rgb565_nonswapped) {
    return false;
  }

  auto* display_panel = display_.getPanel();
  if (display_panel == nullptr) {
    return false;
  }
  const auto panel_config = display_panel->config();
  if (panel_config.panel_width != kHeight || panel_config.panel_height != kWidth ||
      panel_config.memory_width != kHeight || panel_config.memory_height != kWidth ||
      panel_config.offset_rotation != 0) {
    return false;
  }
  auto* panel = static_cast<lgfx::Panel_DSI*>(display_panel);
  void* fb = panel->config_detail().buffer;
  if (fb == nullptr || !esp_ptr_external_ram(fb) ||
      reinterpret_cast<uintptr_t>(fb) % alignment.psram != 0 || kDpiBytes % alignment.psram != 0) {
    return false;
  }
  display_.waitDisplay();
  while (display_.getStartCount() != 0) {
    display_.endWrite();
  }
  if (!CacheSync(fb, kDpiBytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M, counters_)) {
    return false;
  }
  signal_.Init();
  ppa_client_config_t config{};
  config.oper_type = PPA_OPERATION_SRM;
  config.max_pending_trans_num = 1;
  config.data_burst_length = PPA_DATA_BURST_LENGTH_128;
  if (ppa_register_client(&config, &client_) != ESP_OK) {
    return false;
  }
  if (!signal_.Attach(client_)) {
    if (ppa_unregister_client(client_) != ESP_OK) {
      PpaFatalFault("failed to release a display client during initialization");
    }
    client_ = nullptr;
    return false;
  }
  token_.signal = &signal_;
  dpi_fb_ = fb;
  cache_line_ = alignment.psram;
  return true;
}

void Tab5DsiBackend::Bind(const Surface& primary, std::size_t alloc_bytes) {
  bound_primary_ = primary;
  bound_bytes_ = alloc_bytes;
}

void Tab5DsiBackend::ForceFallback(bool force) {
  if (force) {
    TakeCpuOwnership();
  }
  forced_fallback_ = force;
}

DisplayCaps Tab5DsiBackend::Caps() const {
  return {kWidth, kHeight, 1, 1, PixelFormat::kRgb565, nullptr};
}

void Tab5DsiBackend::BeginFrame(const Rect&) {
  const int64_t start = esp_timer_get_time();
  region_count_ = 0;
  regions_overflowed_ = false;
  present_us_ = esp_timer_get_time() - start;
}

bool Tab5DsiBackend::CanPresent(const Rect& area, const Surface& src) const {
  return fast() && kScreen.Contains(area) && bound_primary_.Valid() &&
         bound_primary_.width == kWidth && bound_primary_.height == kHeight &&
         bound_primary_.format == PixelFormat::kRgb565 &&
         bound_primary_.EffectiveStrideBytes() == kWidth * 2 && bound_bytes_ >= kDpiBytes &&
         reinterpret_cast<uintptr_t>(bound_primary_.BytesData()) % cache_line_ == 0 &&
         esp_ptr_external_ram(bound_primary_.BytesData()) &&
         esp_ptr_external_ram(bound_primary_.BytesData() + kDpiBytes - 1) &&
         bound_primary_.BytesData() != dpi_fb_ &&
         SameView(SurfaceView::FromSurface(src),
                  SurfaceView::FromSurface(bound_primary_.SubSurface(area)));
}

bool Tab5DsiBackend::PresentFast(const Rect& area) {
  if (!device_owns_fb_ && !CacheSync(dpi_fb_, kDpiBytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M, counters_)) {
    return false;
  }
  ppa_srm_oper_config_t config{};
  config.in.buffer = bound_primary_.BytesData();
  config.in.pic_w = kWidth;
  config.in.pic_h = kHeight;
  config.in.block_offset_x = area.x;
  config.in.block_offset_y = area.y;
  config.in.block_w = area.width;
  config.in.block_h = area.height;
  config.in.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
  config.out.buffer = dpi_fb_;
  config.out.buffer_size = kDpiBytes;
  config.out.pic_w = kHeight;
  config.out.pic_h = kWidth;
  config.out.block_offset_x = kHeight - area.y - area.height;
  config.out.block_offset_y = area.x;
  config.out.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
  config.rotation_angle = PPA_SRM_ROTATION_ANGLE_270;
  config.scale_x = 1;
  config.scale_y = 1;
  config.mode = PPA_TRANS_MODE_NON_BLOCKING;
  config.user_data = &token_;
  token_.completed.store(false, std::memory_order_relaxed);
  const int64_t start = esp_timer_get_time();
  const esp_err_t result = ppa_do_scale_rotate_mirror(client_, &config);
  counters_.ppa_submit_us += esp_timer_get_time() - start;
  if (result == ESP_ERR_INVALID_ARG) {
    return false;
  }
  if (result != ESP_OK) {
    PpaFatalFault("display SRM submission failed without a safe rollback");
  }
  signal_.Wait(token_.completed, counters_);
  device_owns_fb_ = true;
  ++counters_.display_srm_ops;
  return true;
}

void Tab5DsiBackend::Present(const Rect& area, const Surface& src) {
  if (area.Empty() || !src.Valid()) {
    return;
  }
  const int64_t start = esp_timer_get_time();
  if (region_count_ < regions_.size()) {
    regions_[region_count_++] = area;
  } else {
    regions_overflowed_ = true;
  }
  if (!CanPresent(area, src) || !PresentFast(area)) {
    TakeCpuOwnership();
    fallback_.BeginFrame(area);
    fallback_.Present(area, src);
    fallback_.EndFrame();
  }
  present_us_ += esp_timer_get_time() - start;
}

void Tab5DsiBackend::TakeCpuOwnership() {
  if (device_owns_fb_) {
    if (!CacheSync(dpi_fb_, kDpiBytes, ESP_CACHE_MSYNC_FLAG_DIR_M2C, counters_)) {
      PpaFatalFault("DPI frame buffer cache M2C failed");
    }
    device_owns_fb_ = false;
  }
}

bool Tab5DsiBackend::VerifyReadback(const Surface& expected) {
  TakeCpuOwnership();
  if (dpi_fb_ == nullptr || expected.width != kWidth || expected.height != kHeight) {
    return false;
  }
  const auto* fb = static_cast<const uint16_t*>(dpi_fb_);
  for (int y = 0; y < kHeight; ++y) {
    const auto* row = expected.RowPtr(y);
    for (int x = 0; x < kWidth; ++x) {
      if (row[x] != fb[x * kHeight + kHeight - 1 - y]) {
        return false;
      }
    }
  }
  return true;
}

}
