#include <algorithm>
#include <array>
#include <iostream>
#include <string_view>

#include "m5gfx_backend.h"

namespace {

using namespace mcui::backend;
using namespace mcui::render;

#define CHECK(...)                                                              \
  do {                                                                          \
    if (!(__VA_ARGS__)) {                                                       \
      std::cerr << __func__ << ':' << __LINE__ << ": " << #__VA_ARGS__ << '\n'; \
      return false;                                                             \
    }                                                                           \
  } while (false)

struct Device {
  static constexpr int kWidth = 10;
  static constexpr int kHeight = 8;
  std::array<uint16_t, kWidth * kHeight> pixels{};
  std::array<char, 24> calls{};
  std::size_t call_count = 0;

  int width() { return kWidth; }
  int height() { return kHeight; }
  void startWrite() { Record('b'); }
  void endWrite() { Record('e'); }
  void pushImage(int x, int y, int w, int h, const uint16_t* data) {
    Record('p');
    Copy(x, y, w, h, data);
  }

  void Record(char call) { calls[call_count++] = call; }
  std::string_view Log() const { return {calls.data(), call_count}; }
  uint16_t Pixel(int x, int y) const { return pixels[y * kWidth + x]; }

  void Copy(int x, int y, int w, int h, const uint16_t* data) {
    for (int row = 0; row < h; ++row) {
      std::copy_n(data + row * w, w, pixels.data() + (y + row) * kWidth + x);
    }
  }
};

struct DmaDevice : Device {
  void pushImageDMA(int x, int y, int w, int h, const uint16_t* data) {
    Record('d');
    dma_x = x;
    dma_y = y;
    dma_w = w;
    dma_h = h;
    pending = data;
  }
  void waitDMA() {
    Record('w');
    Copy(dma_x, dma_y, dma_w, dma_h, pending);
    pending = nullptr;
  }

  int dma_x = 0;
  int dma_y = 0;
  int dma_w = 0;
  int dma_h = 0;
  const uint16_t* pending = nullptr;
};

class Mask : public IMaskSpanProvider {
 public:
  Span RowSpan(int16_t) const override { return {0, Device::kWidth}; }
};

static_assert(LgfxDisplayLike<Device> && LgfxDisplayLike<DmaDevice>);
static_assert(!LgfxDmaCapable<Device> && LgfxDmaCapable<DmaDevice>);

bool UsesDmaAndWaitsBeforeTheNextTransfer() {
  DmaDevice device;
  Mask mask;
  M5GfxBackend backend(device, {.align_x = 2, .align_y = 4, .mask = &mask});
  const auto caps = backend.Caps();
  CHECK(caps.width == 10 && caps.height == 8 && caps.align_x == 2 && caps.align_y == 4);
  CHECK(caps.format == PixelFormat::kRgb565Swapped && caps.mask == &mask);

  uint16_t first[]{1, 2, 3, 4, 5, 6, 7, 8};
  uint16_t second[]{9, 10, 11, 12};
  uint16_t strided[]{13, 14, 99, 15, 16, 99};
  backend.BeginFrame({});
  backend.Present({1, 1, 8, 4}, {first, 4, 2, 4});
  CHECK(device.Log() == "bd");
  backend.Present({1, 1, 0, 4}, {first, 4, 2, 4});
  CHECK(device.Log() == "bd");
  backend.Present({1, 3, 4, 1}, {second, 4, 1, 4});
  CHECK(device.Log() == "bdwd");
  CHECK(device.Pixel(1, 1) == 1 && device.Pixel(4, 2) == 8 && device.Pixel(5, 2) == 0);
  backend.Present({3, 4, 2, 2}, {strided, 2, 2, 3});
  CHECK(device.Log() == "bdwdwpp");
  backend.Present({1, 6, 4, 1}, {second, 4, 1, 4});
  backend.EndFrame();

  CHECK(device.Log() == "bdwdwppdwe");
  CHECK(device.Pixel(1, 3) == 9 && device.Pixel(4, 3) == 12);
  CHECK(device.Pixel(3, 4) == 13 && device.Pixel(4, 4) == 14);
  CHECK(device.Pixel(3, 5) == 15 && device.Pixel(4, 5) == 16 && device.Pixel(5, 5) == 0);
  CHECK(device.Pixel(4, 6) == 12);
  backend.BeginFrame({});
  backend.EndFrame();
  CHECK(device.Log() == "bdwdwppdwebe");
  return true;
}

bool SupportsSynchronousDevicesAndDmaOptOut() {
  Device device;
  M5GfxBackend backend(device, {.byte_swap_565 = false});
  CHECK(backend.Caps().format == PixelFormat::kRgb565);
  uint16_t strided[]{3, 4, 99, 5, 6, 99};
  uint16_t contiguous[]{7, 8};
  backend.BeginFrame({});
  backend.Present({2, 2, 2, 2}, {strided, 2, 2, 3});
  backend.Present({4, 2, 2, 1}, {contiguous, 2, 1, 2});
  backend.Present({2, 2, 2, 2}, {strided, 2, 2, 1});
  backend.EndFrame();
  CHECK(device.Log() == "bpppe");
  CHECK(device.Pixel(2, 2) == 3 && device.Pixel(3, 2) == 4);
  CHECK(device.Pixel(2, 3) == 5 && device.Pixel(3, 3) == 6);
  CHECK(device.Pixel(4, 2) == 7 && device.Pixel(5, 2) == 8);

  DmaDevice dma;
  M5GfxBackend synchronous(dma, {.use_dma = false});
  synchronous.BeginFrame({});
  synchronous.Present({4, 2, 2, 1}, {contiguous, 2, 1, 2});
  synchronous.EndFrame();
  CHECK(dma.Log() == "bpe");
  CHECK(dma.Pixel(5, 2) == 8);
  return true;
}

}

bool RunTests() {
  return UsesDmaAndWaitsBeforeTheNextTransfer() && SupportsSynchronousDevicesAndDmaOptOut();
}
