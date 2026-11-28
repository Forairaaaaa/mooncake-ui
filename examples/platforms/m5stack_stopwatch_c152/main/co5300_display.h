#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include <M5GFX.h>
#include <lgfx/v1/panel/Panel_AMOLED.hpp>

#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "mooncake_ui/render/display_backend.h"

namespace mcui::examples::m5stack_stopwatch_c152 {

inline constexpr int16_t kDisplayWidth = 468;
inline constexpr int16_t kDisplayHeight = 466;
inline constexpr int16_t kStripRows = 32;
inline constexpr auto kDisplayFormat = render::PixelFormat::kRgb565Swapped;
inline constexpr render::Rect kDisplayBounds{0, 0, kDisplayWidth, kDisplayHeight};
inline constexpr gpio_num_t kTearPin = GPIO_NUM_38;
inline constexpr uint32_t kDmaCaps = MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT;

class Panel_CO5300 final : public lgfx::Panel_AMOLED {
 public:
  Panel_CO5300() {
    _cfg.memory_width = _cfg.panel_width = 480;
    _cfg.memory_height = _cfg.panel_height = 480;
    _write_depth = _read_depth = lgfx::color_depth_t::rgb565_2Byte;
  }

 protected:
  const uint8_t* getInitCommands(uint8_t listno) const override {
    static constexpr uint8_t kList0[] = {
        0x11, CMD_INIT_DELAY, 150,
        0xC4, 1, 0x80,
        0x35, 1, 0x80,
        0x44, 2, 0x01, 0xD2,
        0x53, 1, 0x20,
        0x20, 0,
        0x36, 1, 0x00,
        0x51, 1, 0xA0,
        0x29, 0,
        0xFF, 0xFF,
    };
    return listno == 0 ? kList0 : nullptr;
  }
};

class M5StopWatchDisplay final : public lgfx::LGFX_Device {
 public:
  void setTearScanline(uint16_t scanline) {
    const uint8_t commands[] = {
        0x44, 2, static_cast<uint8_t>(scanline >> 8), static_cast<uint8_t>(scanline), 0xFF, 0xFF,
    };
    panel_instance_.command_list(commands);
    vTaskDelay(pdMS_TO_TICKS(34));
  }

 protected:
  bool init_impl(bool use_reset, bool use_clear) override {
    auto bus_config = bus_.config();
    bus_config.spi_host = SPI2_HOST;
    bus_config.freq_write = 80'000'000;
    bus_config.freq_read = 10'000'000;
    bus_config.spi_mode = 0;
    bus_config.spi_3wire = true;
    bus_config.dma_channel = SPI_DMA_CH_AUTO;
    bus_config.pin_sclk = GPIO_NUM_40;
    bus_config.pin_io0 = GPIO_NUM_41;
    bus_config.pin_io1 = GPIO_NUM_42;
    bus_config.pin_io2 = GPIO_NUM_46;
    bus_config.pin_io3 = GPIO_NUM_45;
    bus_.config(bus_config);

    auto panel_config = panel_instance_.config();
    panel_config.panel_width = kDisplayWidth;
    panel_config.panel_height = kDisplayHeight;
    panel_config.offset_x = 6;
    panel_config.offset_y = 0;
    panel_config.pin_cs = GPIO_NUM_39;
    panel_config.pin_rst = GPIO_NUM_NC;
    panel_config.readable = false;
    panel_config.bus_shared = false;
    panel_instance_.config(panel_config);
    panel_instance_.setBus(&bus_);
    setPanel(&panel_instance_);
    lgfx::pinMode(kTearPin, lgfx::pin_mode_t::input_pullup);

    if (!lgfx::LGFX_Device::init_impl(use_reset, use_clear)) {
      return false;
    }
    panel_instance_.setBrightness(128);
    return true;
  }

 private:
  lgfx::Bus_SPI bus_;
  Panel_CO5300 panel_instance_;
};

class RoundScreenMask final : public render::IMaskSpanProvider {
 public:
  explicit RoundScreenMask(int16_t diameter) {
    for (int y = 0; y < kDisplayHeight; ++y) {
      const int dy = 2 * y + 1 - kDisplayHeight;
      const int extent = static_cast<int>(std::sqrt(diameter * diameter - dy * dy));
      const auto left = static_cast<int16_t>((diameter - extent) / 2);
      rows_[y] = {left, static_cast<int16_t>(diameter - left)};
    }
  }

  render::Span RowSpan(int16_t y) const override {
    return y >= 0 && y < kDisplayHeight ? rows_[y] : render::Span{};
  }

 private:
  std::array<render::Span, kDisplayHeight> rows_{};
};

class TearSync {
 public:
  explicit TearSync(gpio_num_t pin) : pin_(pin) {}
  TearSync(const TearSync&) = delete;
  TearSync& operator=(const TearSync&) = delete;

  ~TearSync() {
    if (attached_) {
      gpio_isr_handler_remove(pin_);
    }
    if (owns_service_) {
      gpio_uninstall_isr_service();
    }
  }

  esp_err_t Attach() {
    semaphore_ = xSemaphoreCreateBinaryStatic(&storage_);
    if (semaphore_ == nullptr) {
      return ESP_ERR_NO_MEM;
    }
    gpio_config_t config{};
    config.pin_bit_mask = uint64_t{1} << pin_;
    config.mode = GPIO_MODE_INPUT;
    config.pull_up_en = GPIO_PULLUP_ENABLE;
    config.intr_type = GPIO_INTR_POSEDGE;
    esp_err_t result = gpio_config(&config);
    if (result != ESP_OK) {
      return result;
    }
    result = gpio_install_isr_service(0);
    owns_service_ = result == ESP_OK;
    if (!owns_service_ && result != ESP_ERR_INVALID_STATE) {
      return result;
    }
    result = gpio_isr_handler_add(pin_, OnEdge, this);
    attached_ = result == ESP_OK;
    return result;
  }

  void WaitForEdge() {
    xSemaphoreTake(semaphore_, 0);
    xSemaphoreTake(semaphore_, pdMS_TO_TICKS(25));
  }

 private:
  static void OnEdge(void* arg) {
    auto& sync = *static_cast<TearSync*>(arg);
    BaseType_t task_woken = pdFALSE;
    xSemaphoreGiveFromISR(sync.semaphore_, &task_woken);
    if (task_woken == pdTRUE) {
      portYIELD_FROM_ISR();
    }
  }

  gpio_num_t pin_;
  StaticSemaphore_t storage_{};
  SemaphoreHandle_t semaphore_ = nullptr;
  bool owns_service_ = false;
  bool attached_ = false;
};

class DmaStripBackend final : public render::IDisplayBackend {
 public:
  static constexpr std::size_t kStripBytes = kDisplayWidth * kStripRows * sizeof(uint16_t);

  DmaStripBackend(M5StopWatchDisplay& device, TearSync& tear_sync)
      : device_(device), tear_sync_(tear_sync) {}
  DmaStripBackend(const DmaStripBackend&) = delete;
  DmaStripBackend& operator=(const DmaStripBackend&) = delete;

  ~DmaStripBackend() override {
    CloseFrame();
    for (auto* strip : strips_) {
      heap_caps_free(strip);
    }
  }

  bool Init() {
    for (auto*& strip : strips_) {
      strip = heap_caps_aligned_alloc(32, kStripBytes, kDmaCaps);
      if (strip == nullptr) {
        return false;
      }
    }
    device_.setSwapBytes(false);
    device_.initDMA();
    return true;
  }

  render::Surface Strip(std::size_t slot) const {
    return render::Surface::FromBytes(strips_[slot], kDisplayWidth, kStripRows,
                                     kDisplayWidth * sizeof(uint16_t), kDisplayFormat);
  }

  render::DisplayCaps Caps() const override {
    return {kDisplayWidth, kDisplayHeight, 2, 2, kDisplayFormat, &mask_};
  }

  void BeginFrame(const render::Rect& area) override {
    CloseFrame();
    device_.startWrite();
    frame_open_ = true;
    wait_for_tear_ = area.Contains(kDisplayBounds);
  }

  void WaitSurfaceReady(const render::Surface& surface) override {
    if (in_flight_ == surface.pixels) {
      WaitForDma();
    }
  }

  void Present(const render::Rect& area, const render::Surface& src) override {
    if (!frame_open_ || area.Empty() || !kDisplayBounds.Contains(area) ||
        ((area.x | area.y | area.width | area.height) & 1) != 0 ||
        !src.Valid() || src.format != kDisplayFormat || src.width != area.width ||
        src.height != area.height || src.EffectiveStrideBytes() != area.width * 2 ||
        (src.pixels != strips_[0] && src.pixels != strips_[1])) {
      return;
    }
    WaitForDma();
    if (wait_for_tear_) {
      tear_sync_.WaitForEdge();
      wait_for_tear_ = false;
    }
    device_.pushImageDMA(area.x, area.y, area.width, area.height, src.pixels);
    in_flight_ = src.pixels;
  }

  void EndFrame() override { frame_ended_ = true; }

  void ReleaseCompletedFrame() {
    if (frame_ended_ && !device_.dmaBusy()) {
      CloseFrame();
    }
  }

 private:
  void WaitForDma() {
    if (in_flight_ != nullptr) {
      device_.waitDMA();
      in_flight_ = nullptr;
    }
  }

  void CloseFrame() {
    if (frame_open_) {
      WaitForDma();
      device_.endWrite();
      frame_open_ = false;
      frame_ended_ = false;
    }
  }

  M5StopWatchDisplay& device_;
  TearSync& tear_sync_;
  RoundScreenMask mask_{kDisplayWidth};
  std::array<void*, 2> strips_{};
  const uint16_t* in_flight_ = nullptr;
  bool frame_open_ = false;
  bool frame_ended_ = false;
  bool wait_for_tear_ = false;
};

}
