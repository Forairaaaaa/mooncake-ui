#pragma once

#include <algorithm>
#include <concepts>
#include <cstdint>

#include "mooncake_ui/render/display_backend.h"

namespace mcui::backend {

struct M5GfxBackendConfig {
  uint8_t align_x = 1;
  uint8_t align_y = 1;
  bool use_dma = true;
  bool byte_swap_565 = true;
  const render::IMaskSpanProvider* mask = nullptr;
};

template <typename Device>
concept LgfxDisplayLike =
    requires(Device& d, int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* data) {
      { d.width() } -> std::convertible_to<int32_t>;
      { d.height() } -> std::convertible_to<int32_t>;
      d.startWrite();
      d.endWrite();
      d.pushImage(x, y, w, h, data);
    };

template <typename Device>
concept LgfxDmaCapable =
    requires(Device& d, int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* data) {
      d.pushImageDMA(x, y, w, h, data);
      d.waitDMA();
    };

template <typename Device>
concept LgfxSwapBytesCapable = requires(Device& d, bool swap) {
  d.setSwapBytes(swap);
};

template <LgfxDisplayLike Device>
class M5GfxBackend : public render::IDisplayBackend {
 public:
  M5GfxBackend(Device& device, M5GfxBackendConfig config = {}) : device_(device), config_(config) {}

  render::DisplayCaps Caps() const override {
    return {
        static_cast<int16_t>(device_.width()),
        static_cast<int16_t>(device_.height()),
        config_.align_x,
        config_.align_y,
        config_.byte_swap_565 ? render::PixelFormat::kRgb565Swapped : render::PixelFormat::kRgb565,
        config_.mask};
  }

  void BeginFrame(const render::Rect&) override {
    if constexpr (LgfxSwapBytesCapable<Device>) {
      device_.setSwapBytes(!config_.byte_swap_565);
    }
    device_.startWrite();
    dma_in_flight_ = false;
    dma_pixels_ = nullptr;
  }

  void WaitSurfaceReady(const render::Surface& surface) override {
    if (dma_in_flight_ && surface.pixels != nullptr && surface.pixels == dma_pixels_) {
      WaitForDma();
    }
  }

  void Present(const render::Rect& area, const render::Surface& src) override {
    if (!src.Valid() || area.Empty()) {
      return;
    }
    const int32_t width = std::min(area.width, src.width);
    const int32_t height = std::min(area.height, src.height);
    WaitForDma();
    if (src.stride_px == width) {
      if constexpr (LgfxDmaCapable<Device>) {
        if (config_.use_dma) {
          device_.pushImageDMA(area.x, area.y, width, height, src.pixels);
          dma_in_flight_ = true;
          dma_pixels_ = src.pixels;
          return;
        }
      }
      device_.pushImage(area.x, area.y, width, height, src.pixels);
      return;
    }
    for (int16_t row = 0; row < height; ++row) {
      device_.pushImage(area.x, area.y + row, width, 1, src.RowPtr(row));
    }
  }

  void EndFrame() override {
    WaitForDma();
    device_.endWrite();
  }

 private:
  void WaitForDma() {
    if constexpr (LgfxDmaCapable<Device>) {
      if (dma_in_flight_) {
        device_.waitDMA();
        dma_in_flight_ = false;
        dma_pixels_ = nullptr;
      }
    }
  }

  Device& device_;
  M5GfxBackendConfig config_;
  bool dma_in_flight_ = false;
  const uint16_t* dma_pixels_ = nullptr;
};

}
