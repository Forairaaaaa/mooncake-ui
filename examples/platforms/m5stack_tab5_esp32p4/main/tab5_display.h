#pragma once

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include <M5GFX.h>
#include <driver/ppa.h>
#include <esp_attr.h>
#include <esp_cache.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_private/esp_cache_private.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <lgfx/v1/platforms/esp32p4/Panel_DSI.hpp>

#include "mooncake_ui/render/display_backend.h"

namespace mcui::examples::m5stack_tab5_esp32p4 {

inline constexpr char kTag[] = "m5stack_tab5_esp32p4";

class Tab5Display final : public M5GFX {
 public:
  bool InitNoClear() { return init_impl(true, false); }
};

class Tab5DisplayBackend final : public render::IDisplayBackend {
 public:
  Tab5DisplayBackend() = default;
  Tab5DisplayBackend(const Tab5DisplayBackend&) = delete;
  Tab5DisplayBackend& operator=(const Tab5DisplayBackend&) = delete;

  ~Tab5DisplayBackend() override {
    DrainPpa();
    if (DisablePpa()) {
      for (auto*& buf : strip_buffers_) {
        heap_caps_free(buf);
        buf = nullptr;
      }
    }
  }

  bool Init(uint8_t rotation = 0) {
    if (rotation > 3 || !display_.InitNoClear()) {
      ESP_LOGE(kTag, "M5GFX initialization failed (rotation=%u)", static_cast<unsigned>(rotation));
      return false;
    }
    const auto board = display_.getBoard();
    if (board != lgfx::board_t::board_M5Tab5 && board != lgfx::board_t::board_M5Tab5X) {
      ESP_LOGE(kTag, "Unsupported M5GFX board: %d", static_cast<int>(board));
      return false;
    }

    rotation_ = rotation;
    display_.setBrightness(0);
    display_.setRotation(rotation_);
    display_.setColorDepth(lgfx::color_depth_t::rgb565_nonswapped);
    display_.setAutoDisplay(false);

    auto* panel = static_cast<lgfx::Panel_DSI*>(display_.panel());
    const auto config = panel->config();
    native_width_ = config.panel_width;
    native_height_ = config.panel_height;
    width_ = display_.width();
    height_ = display_.height();
    scanout_buffer_ = static_cast<uint16_t*>(panel->config_detail().buffer);
    const bool transposed = rotation_ % 2 != 0;
    if (scanout_buffer_ == nullptr || width_ <= 0 || height_ <= 0 ||
        width_ != (transposed ? native_height_ : native_width_) ||
        height_ != (transposed ? native_width_ : native_height_)) {
      ESP_LOGE(kTag, "Invalid DPI scanout buffer or dimensions (%dx%d, logical %dx%d)",
               native_width_, native_height_, width_, height_);
      return false;
    }

    frame_bytes_ = static_cast<std::size_t>(width_) * height_ * sizeof(uint16_t);
    std::memset(scanout_buffer_, 0, frame_bytes_);
    if (!SyncScanoutRows(0, native_height_)) {
      return false;
    }

    for (std::size_t i = 0; i < strip_sem_.size(); ++i) {
      strip_sem_[i] = xSemaphoreCreateBinaryStatic(&strip_sem_storage_[i]);
    }

    if (!AllocateStripBuffers()) {
      return false;
    }

    InitPpa(*panel, config.offset_rotation);
    display_.setBrightness(200);
    const char* scanout = ppa_client_ != nullptr ? "async PPA SRM burst=64"
                          : rotation_ == 0       ? "CPU row copy"
                                                 : "CPU rotation";
    ESP_LOGI(kTag,
             "DPI initialized (%dx%d, 2x %dx%d %s strips=%zu B each, %s, free_int=%zu B)",
             width_, height_, width_, strip_height_,
             strips_in_internal_ram_ ? "SRAM" : "PSRAM", strip_bytes_, scanout,
             heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA));
    return true;
  }

  render::DisplayCaps Caps() const override {
    if (ppa_client_ == nullptr) {
      return {width_, height_, 1, 1, render::PixelFormat::kRgb565, nullptr};
    }
    const uint8_t align_x = kPpaAlignment;
    const uint8_t align_y = rotation_ == 0 ? 1 : kPpaAlignment;
    return {width_, height_, align_x, align_y, render::PixelFormat::kRgb565, nullptr};
  }

  render::Surface PrimaryStripSurface() const { return MakeStripSurface(0); }
  render::Surface SecondaryStripSurface() const { return MakeStripSurface(1); }

  bool has_touch() const { return display_.touch() != nullptr; }

  bool ReadTouch(render::Point& point) {
    lgfx::touch_point_t sample{};
    if (display_.getTouch(&sample) == 0) {
      return false;
    }
    point = {static_cast<int16_t>(std::clamp<int>(sample.x, 0, width_ - 1)),
             static_cast<int16_t>(std::clamp<int>(sample.y, 0, height_ - 1))};
    return true;
  }

  bool present_ok() const { return present_ok_; }
  int64_t present_us() const { return present_us_; }

  void BeginFrame(const render::Rect&) override { present_us_ = 0; }

  void WaitSurfaceReady(const render::Surface& surface) override {
    const int slot = SlotIndex(surface);
    if (slot >= 0) {
      WaitSlot(slot);
    }
  }

  void Present(const render::Rect& area, const render::Surface& src) override {
    if (!present_ok_ || area.Empty()) {
      return;
    }
    const int64_t start_us = esp_timer_get_time();
    const int slot = SlotIndex(src);
    if (slot >= 0) {
      WaitSlot(slot);
    }

    if (ppa_client_ != nullptr && slot >= 0 &&
        src.EffectiveStrideBytes() == static_cast<std::size_t>(area.width) * sizeof(uint16_t)) {
      const esp_err_t result = SubmitPpaAsync(area, src, slot);
      if (result == ESP_OK) {
        strip_in_flight_[slot] = true;
        present_us_ += esp_timer_get_time() - start_us;
        return;
      }
      ESP_LOGW(kTag, "PPA submit failed: %s; falling back to CPU copy", esp_err_to_name(result));
      DrainPpa();
      if (!DisablePpa()) {
        present_ok_ = false;
        present_us_ += esp_timer_get_time() - start_us;
        return;
      }
    }

    if (!SubmitCpu(area, src)) {
      present_ok_ = false;
    }
    present_us_ += esp_timer_get_time() - start_us;
  }

  void EndFrame() override { DrainPpa(); }

 private:
  static constexpr uint8_t kPpaAlignment = 16;
  static constexpr std::size_t kStripAlignBytes = 128;
  static constexpr std::size_t kMinFreeInternalAfterStrips = 48 * 1024;
  static constexpr uint32_t kPpaWaitLogIntervalMs = 500;
  static constexpr uint32_t kPpaFatalTimeoutMs = 5000;

  static bool IRAM_ATTR OnPpaTransDone(ppa_client_handle_t, ppa_event_data_t*, void* user_data) {
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(static_cast<SemaphoreHandle_t>(user_data), &woken);
    return woken == pdTRUE;
  }

  render::Surface MakeStripSurface(int slot) const {
    return render::Surface::FromBytes(strip_buffers_[slot], width_, strip_height_,
                                      static_cast<std::size_t>(width_) * sizeof(uint16_t),
                                      render::PixelFormat::kRgb565);
  }

  int SlotIndex(const render::Surface& surface) const {
    const void* data = surface.BytesData();
    if (data == strip_buffers_[0]) {
      return 0;
    }
    if (data == strip_buffers_[1]) {
      return 1;
    }
    return -1;
  }

  bool AllocateStripBuffers() {
    constexpr std::array<int16_t, 4> kCandidateHeights = {64, 48, 32, 16};
    const std::size_t free_internal =
        heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    for (int16_t candidate : kCandidateHeights) {
      const int16_t rows = std::min(candidate, height_);
      const std::size_t raw_bytes =
          static_cast<std::size_t>(width_) * static_cast<std::size_t>(rows) * sizeof(uint16_t);
      const std::size_t aligned_bytes =
          (raw_bytes + kStripAlignBytes - 1) & ~(kStripAlignBytes - 1);
      if (aligned_bytes * 2 + kMinFreeInternalAfterStrips > free_internal) {
        continue;
      }
      auto* a = static_cast<uint16_t*>(heap_caps_aligned_alloc(
          kStripAlignBytes, aligned_bytes,
          MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT));
      auto* b = static_cast<uint16_t*>(heap_caps_aligned_alloc(
          kStripAlignBytes, aligned_bytes,
          MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT));
      if (a != nullptr && b != nullptr) {
        strip_buffers_ = {a, b};
        strip_height_ = rows;
        strip_bytes_ = aligned_bytes;
        strips_in_internal_ram_ = true;
        return true;
      }
      heap_caps_free(a);
      heap_caps_free(b);
    }

    const int16_t fallback_rows = std::min<int16_t>(64, height_);
    const std::size_t raw_bytes = static_cast<std::size_t>(width_) *
                                  static_cast<std::size_t>(fallback_rows) * sizeof(uint16_t);
    const std::size_t aligned_bytes =
        (raw_bytes + kStripAlignBytes - 1) & ~(kStripAlignBytes - 1);
    auto* a = static_cast<uint16_t*>(heap_caps_aligned_alloc(
        kStripAlignBytes, aligned_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    auto* b = static_cast<uint16_t*>(heap_caps_aligned_alloc(
        kStripAlignBytes, aligned_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (a == nullptr || b == nullptr) {
      heap_caps_free(a);
      heap_caps_free(b);
      ESP_LOGE(kTag, "Strip buffer allocation failed (%zu bytes x2)", aligned_bytes);
      return false;
    }
    strip_buffers_ = {a, b};
    strip_height_ = fallback_rows;
    strip_bytes_ = aligned_bytes;
    strips_in_internal_ram_ = false;
    return true;
  }

  void InitPpa(const lgfx::Panel_DSI& panel, uint8_t offset_rotation) {
    std::size_t alignment = 0;
    if (panel.getBusDSI() == nullptr || offset_rotation != 0 ||
        native_width_ % kPpaAlignment != 0 || native_height_ % kPpaAlignment != 0 ||
        esp_cache_get_alignment(MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA, &alignment) != ESP_OK ||
        alignment == 0 || reinterpret_cast<std::uintptr_t>(scanout_buffer_) % alignment != 0 ||
        frame_bytes_ % alignment != 0) {
      ESP_LOGW(kTag, "DPI scanout does not meet PPA requirements; using CPU copy");
      return;
    }

    ppa_client_config_t config{};
    config.oper_type = PPA_OPERATION_SRM;
    config.max_pending_trans_num = 2;
    config.data_burst_length = PPA_DATA_BURST_LENGTH_64;
    const auto result = ppa_register_client(&config, &ppa_client_);
    if (result != ESP_OK) {
      ESP_LOGW(kTag, "PPA registration failed: %s; using CPU copy", esp_err_to_name(result));
      return;
    }
    ppa_event_callbacks_t cbs{};
    cbs.on_trans_done = &Tab5DisplayBackend::OnPpaTransDone;
    const auto cb_result = ppa_client_register_event_callbacks(ppa_client_, &cbs);
    if (cb_result != ESP_OK) {
      ESP_LOGW(kTag, "PPA callback registration failed: %s; using CPU copy",
               esp_err_to_name(cb_result));
      DisablePpa();
    }
  }

  bool DisablePpa() {
    if (ppa_client_ == nullptr) {
      return true;
    }
    const auto result = ppa_unregister_client(ppa_client_);
    if (result != ESP_OK) {
      ESP_LOGE(kTag, "PPA unregister failed: %s", esp_err_to_name(result));
      return false;
    }
    ppa_client_ = nullptr;
    return true;
  }

  // Never return while a PPA transaction is still in flight: Compositor immediately reuses
  // strip_buffers_[slot] on return, and ~Tab5DisplayBackend destroys strip_sem_storage_.
  void WaitSlot(int slot) {
    if (!strip_in_flight_[slot]) {
      return;
    }
    const int64_t wait_start = esp_timer_get_time();
    uint32_t waited_ms = 0;
    while (xSemaphoreTake(strip_sem_[slot], pdMS_TO_TICKS(kPpaWaitLogIntervalMs)) != pdTRUE) {
      waited_ms += kPpaWaitLogIntervalMs;
      if (waited_ms >= kPpaFatalTimeoutMs) {
        ESP_LOGE(kTag,
                 "PPA strip hung for %" PRIu32 " ms (slot=%d); aborting to protect DMA buffer",
                 waited_ms, slot);
        std::abort();
      }
      ESP_LOGW(kTag, "PPA strip wait pending %" PRIu32 " ms (slot=%d); holding buffer", waited_ms,
               slot);
    }
    strip_in_flight_[slot] = false;
    present_us_ += esp_timer_get_time() - wait_start;
  }

  void DrainPpa() {
    WaitSlot(0);
    WaitSlot(1);
  }

  bool SyncScanoutRows(int top, int bottom) const {
    const auto row_bytes = static_cast<std::size_t>(native_width_) * sizeof(uint16_t);
    auto* scanout = reinterpret_cast<uint8_t*>(scanout_buffer_);
    constexpr auto kSyncFlags = ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED;
    const auto result =
        esp_cache_msync(scanout + top * row_bytes, (bottom - top) * row_bytes, kSyncFlags);
    if (result != ESP_OK) {
      ESP_LOGE(kTag, "DPI cache synchronization failed: %s", esp_err_to_name(result));
    }
    return result == ESP_OK;
  }

  render::Rect ToPhysical(const render::Rect& area) const {
    switch (rotation_) {
      case 1:
        return {static_cast<int16_t>(native_width_ - area.Bottom()), area.x, area.height,
                area.width};
      case 2:
        return {static_cast<int16_t>(native_width_ - area.Right()),
                static_cast<int16_t>(native_height_ - area.Bottom()), area.width, area.height};
      case 3:
        return {area.y, static_cast<int16_t>(native_height_ - area.Right()), area.height,
                area.width};
      default:
        return area;
    }
  }

  esp_err_t SubmitPpaAsync(const render::Rect& area, const render::Surface& src, int slot) const {
    constexpr ppa_srm_rotation_angle_t kAngles[] = {
        PPA_SRM_ROTATION_ANGLE_0, PPA_SRM_ROTATION_ANGLE_270, PPA_SRM_ROTATION_ANGLE_180,
        PPA_SRM_ROTATION_ANGLE_90};
    const auto target = ToPhysical(area);
    ppa_srm_oper_config_t config{};
    config.in.buffer = src.BytesData();
    config.in.pic_w = static_cast<uint32_t>(area.width);
    config.in.pic_h = static_cast<uint32_t>(area.height);
    config.in.block_w = static_cast<uint32_t>(area.width);
    config.in.block_h = static_cast<uint32_t>(area.height);
    config.in.block_offset_x = 0;
    config.in.block_offset_y = 0;
    config.in.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
    config.out.buffer = scanout_buffer_;
    config.out.buffer_size = frame_bytes_;
    config.out.pic_w = static_cast<uint32_t>(native_width_);
    config.out.pic_h = static_cast<uint32_t>(native_height_);
    config.out.block_offset_x = static_cast<uint32_t>(target.x);
    config.out.block_offset_y = static_cast<uint32_t>(target.y);
    config.out.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
    config.rotation_angle = kAngles[rotation_];
    config.scale_x = 1.0f;
    config.scale_y = 1.0f;
    config.alpha_update_mode = PPA_ALPHA_NO_CHANGE;
    config.mode = PPA_TRANS_MODE_NON_BLOCKING;
    config.user_data = strip_sem_[slot];
    return ppa_do_scale_rotate_mirror(ppa_client_, &config);
  }

  bool SubmitCpu(const render::Rect& area, const render::Surface& src) const {
    if (rotation_ == 0) {
      const auto row_bytes = static_cast<std::size_t>(area.width) * sizeof(uint16_t);
      for (int y = 0; y < area.height; ++y) {
        const auto* row = reinterpret_cast<const uint16_t*>(src.RowBytes(y));
        std::memcpy(scanout_buffer_ + (area.y + y) * native_width_ + area.x, row, row_bytes);
      }
      return SyncScanoutRows(area.y, area.Bottom());
    }

    const auto target = ToPhysical(area);
    const auto origin = ToPhysical({area.x, area.y, 1, 1});
    const int step_x[] = {1, native_width_, -1, -native_width_};
    const int step_y[] = {native_width_, -1, -native_width_, 1};
    const int start_offset = origin.y * native_width_ + origin.x;
    for (int y = 0; y < area.height; ++y) {
      const auto* row = reinterpret_cast<const uint16_t*>(src.RowBytes(y));
      const int row_offset = start_offset + y * step_y[rotation_];
      for (int x = 0; x < area.width; ++x) {
        scanout_buffer_[row_offset + x * step_x[rotation_]] = row[x];
      }
    }
    return SyncScanoutRows(target.y, target.Bottom());
  }

  Tab5Display display_;
  ppa_client_handle_t ppa_client_ = nullptr;
  std::array<uint16_t*, 2> strip_buffers_{};
  std::array<StaticSemaphore_t, 2> strip_sem_storage_{};
  std::array<SemaphoreHandle_t, 2> strip_sem_{};
  std::array<bool, 2> strip_in_flight_{};
  uint16_t* scanout_buffer_ = nullptr;
  std::size_t frame_bytes_ = 0;
  std::size_t strip_bytes_ = 0;
  int64_t present_us_ = 0;
  int16_t width_ = 0;
  int16_t height_ = 0;
  int16_t strip_height_ = 0;
  int16_t native_width_ = 0;
  int16_t native_height_ = 0;
  uint8_t rotation_ = 0;
  bool strips_in_internal_ram_ = false;
  bool present_ok_ = true;
};

}
