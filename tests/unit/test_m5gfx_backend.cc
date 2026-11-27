#include <algorithm>
#include <array>
#include <cstring>
#include <iostream>
#include <string_view>

#include "m5gfx_backend.h"
#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/software_rasterizer.h"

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

struct SwapDevice : DmaDevice {
  void setSwapBytes(bool swap) {
    Record('s');
    swap_bytes = swap;
  }

  uint16_t WirePixel(int x, int y) const {
    const uint16_t pixel = Pixel(x, y);
    return swap_bytes ? static_cast<uint16_t>((pixel << 8) | (pixel >> 8)) : pixel;
  }

  bool swap_bytes = false;
};

class Mask : public IMaskSpanProvider {
 public:
  Span RowSpan(int16_t) const override { return {0, Device::kWidth}; }
};

static_assert(LgfxDisplayLike<Device> && LgfxDisplayLike<DmaDevice>);
static_assert(!LgfxDmaCapable<Device> && LgfxDmaCapable<DmaDevice>);
static_assert(!LgfxSwapBytesCapable<DmaDevice> && LgfxSwapBytesCapable<SwapDevice>);

bool UsesDmaAndWaitsBeforeTheNextTransfer() {
  DmaDevice device;
  Mask mask;
  uint16_t alternate[4]{};
  M5GfxBackend backend(device, {.align_x = 2,
                               .align_y = 4,
                               .mask = &mask,
                               .dma_staging_capacity_px = std::size(alternate),
                               .dma_staging_pixels_alt = alternate});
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
  uint16_t staging[4]{};
  M5GfxBackend backend(device, {.byte_swap_565 = false,
                               .dma_staging_pixels = staging,
                               .dma_staging_capacity_px = std::size(staging)});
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
  M5GfxBackend synchronous(dma, {.use_dma = false,
                                  .dma_staging_pixels = staging,
                                  .dma_staging_capacity_px = std::size(staging)});
  synchronous.BeginFrame({});
  synchronous.Present({2, 2, 2, 2}, {strided, 2, 2, 3});
  synchronous.Present({4, 2, 2, 1}, {contiguous, 2, 1, 2});
  synchronous.EndFrame();
  CHECK(dma.Log() == "bpppe");
  CHECK(dma.Pixel(2, 3) == 5 && dma.Pixel(3, 3) == 6 && dma.Pixel(5, 2) == 8);
  return true;
}

bool MatchesPixelByteOrder(bool pre_swapped, bool use_dma) {
  SwapDevice device;
  device.swap_bytes = pre_swapped;
  M5GfxBackend backend(device, {.use_dma = use_dma, .byte_swap_565 = pre_swapped});
  SoftwareRasterizer rasterizer;
  uint16_t pixels[2]{};
  const Surface surface{pixels, 2, 1, 2, backend.Caps().format};
  rasterizer.FillRectRaw(surface, {}, {0, 0, 1, 1}, Color::FromHex(0xff0000), nullptr);
  rasterizer.FillRectRaw(surface, {}, {1, 0, 1, 1}, Color::FromHex(0x0000ff), nullptr);
  CHECK(pixels[0] == (pre_swapped ? 0x00f8 : 0xf800));
  CHECK(pixels[1] == (pre_swapped ? 0x1f00 : 0x001f));

  const Rect area{2, 3, 2, 1};
  backend.BeginFrame(area);
  CHECK(device.Log() == "sb" && device.swap_bytes == !pre_swapped);
  backend.Present(area, surface);
  backend.EndFrame();
  CHECK(device.Log() == (use_dma ? "sbdwe" : "sbpe"));
  CHECK(device.WirePixel(2, 3) == 0x00f8 && device.WirePixel(3, 3) == 0x1f00);
  return true;
}

class DmaTraceRasterizer : public SoftwareRasterizer {
 public:
  explicit DmaTraceRasterizer(DmaDevice& device) : device_(device) {}

  void FillRectRaw(const Surface& target, const Point& origin, const Rect& clip, Color color,
                   const IMaskSpanProvider* mask) override {
    device_.Record('r');
    SoftwareRasterizer::FillRectRaw(target, origin, clip, color, mask);
  }

 private:
  DmaDevice& device_;
};

bool DelayedDmaKeepsStripPixels(bool double_buffered) {
  constexpr int16_t kWidth = Device::kWidth;
  constexpr int16_t kHeight = Device::kHeight;
  constexpr int16_t kStripHeight = 2;
  constexpr Rect kView{0, 0, kWidth, kHeight};
  std::array<uint16_t, kWidth * kHeight> frame{};
  std::array<uint16_t, kWidth * kStripHeight> first{};
  std::array<uint16_t, kWidth * kStripHeight> second{};
  std::array<DrawCmd, 3> commands{};
  std::array<DrawCmd, 3> direct_history{};
  std::array<DrawCmd, 3> strip_history{};
  DisplayList list(commands.data(), commands.size());
  Canvas canvas(list, kView);
  CHECK(canvas.FillRect(1, {0, 0, kWidth, 2}, Color::FromHex(0xff0000)));
  CHECK(canvas.RoundRect(2, {1, 2, 8, 5}, 2, Color::FromHex(0x01ff40)));
  CHECK(canvas.Line(3, {0, 7}, {9, 2}, 2, Color::FromHex(0x0055ff, 180)));

  Device direct_device;
  M5GfxBackend direct_backend(direct_device);
  SoftwareRasterizer rasterizer;
  constexpr PixelFormat kFormat = PixelFormat::kRgb565Swapped;
  Compositor direct(
      direct_backend, rasterizer,
      {.primary_surface = {frame.data(), kWidth, kHeight, kWidth, kFormat},
       .prev_cmd_storage = direct_history.data(),
       .prev_cmd_capacity = direct_history.size()});

  DmaDevice dma_device;
  M5GfxBackend strip_backend(dma_device, {.use_dma = true});
  DmaTraceRasterizer trace_rasterizer(dma_device);
  const Surface secondary =
      double_buffered ? Surface{second.data(), kWidth, kStripHeight, kWidth, kFormat} : Surface{};
  Compositor strip(
      strip_backend, trace_rasterizer,
      {.mode = RenderMode::kPartialStrip,
       .primary_surface = {first.data(), kWidth, kStripHeight, kWidth, kFormat},
       .secondary_surface = secondary,
       .prev_cmd_storage = strip_history.data(),
       .prev_cmd_capacity = strip_history.size()});

  CHECK(direct.RenderFrame(list).full_frame && strip.RenderFrame(list).full_frame);
  CHECK(direct_device.Log() == "bpe");
  CHECK(dma_device.Log() ==
        (double_buffered ? "b" "rd" "rwd" "rwd" "rwd" "we" : "b" "rd" "wrd" "wrd" "wrd" "we"));
  CHECK(dma_device.pending == nullptr);
  CHECK(std::memcmp(direct_device.pixels.data(), dma_device.pixels.data(),
                    frame.size() * sizeof(uint16_t)) == 0);
  return true;
}

struct WideDmaDevice {
  static constexpr int16_t kWidth = 320;
  static constexpr int16_t kHeight = 64;

  int width() { return kWidth; }
  int height() { return kHeight; }
  void startWrite() {
    dma_calls = 0;
    sync_calls = 0;
  }
  void endWrite() {}
  void pushImage(int32_t, int32_t, int32_t, int32_t, const uint16_t*) { ++sync_calls; }
  void pushImageDMA(int16_t x, int16_t y, int16_t w, int16_t h, const uint16_t* data) {
    ++dma_calls;
    area = {x, y, w, h};
    pending = data;
  }
  void waitDMA() {
    first_pixel = pending[0];
    last_pixel = pending[area.Area() - 1];
    pending = nullptr;
  }

  Rect area{};
  const uint16_t* pending = nullptr;
  uint16_t first_pixel = 0;
  uint16_t last_pixel = 0;
  int dma_calls = 0;
  int sync_calls = 0;
};

bool SendsNarrowDirtyStripInOneDmaTransfer() {
  constexpr int16_t kWidth = WideDmaDevice::kWidth;
  constexpr int16_t kHeight = WideDmaDevice::kHeight;
  constexpr int16_t kRows = 32;
  constexpr Rect kDirty{280, 32, 40, 32};
  constexpr Color kFill = Color::FromHex(0x3ac56d);
  uint16_t pixels[kWidth * kRows]{};
  DrawCmd history[1]{};
  DrawCmd commands[1]{};
  DisplayList list(commands, 1);
  Canvas canvas(list, {0, 0, kWidth, kHeight});
  WideDmaDevice device;
  M5GfxBackend backend(device, {.align_x = 8, .align_y = 4});
  SoftwareRasterizer rasterizer;
  Compositor compositor(backend, rasterizer,
                        {.mode = RenderMode::kPartialStrip,
                         .primary_surface = {pixels, kWidth, kRows, kWidth, backend.Caps().format},
                         .prev_cmd_storage = history,
                         .prev_cmd_capacity = 1});
  CHECK(compositor.RenderFrame(list).full_frame);
  CHECK(canvas.FillRect(1, kDirty, kFill));
  const auto stats = compositor.RenderFrame(list);
  CHECK(!stats.full_frame && stats.dirty_rect_count == 1 && stats.dirty_pixels == kDirty.Area());
  CHECK(device.dma_calls == 1 && device.sync_calls == 0 && device.pending == nullptr);
  CHECK(device.area.x == kDirty.x && device.area.y == kDirty.y &&
        device.area.width == kDirty.width && device.area.height == kDirty.height);
  CHECK(device.first_pixel == kFill.ToRgb565Swapped() &&
        device.last_pixel == kFill.ToRgb565Swapped());
  return true;
}

struct StagingDevice : DmaDevice {
  void waitDMA() {
    if (observed_staging != nullptr && pending != observed_staging) {
      observed_overlap = observed_staging[0] == expected_staging_pixel;
      observed_staging = nullptr;
    }
    DmaDevice::waitDMA();
  }

  const uint16_t* observed_staging = nullptr;
  uint16_t expected_staging_pixel = 0;
  bool observed_overlap = false;
};

bool PacksNarrowDirectBufferDirtyRects(bool double_buffered, bool aliased, std::size_t capacity) {
  constexpr Rect kScreen{0, 0, Device::kWidth, Device::kHeight};
  constexpr Rect kDirty{2, 1, 3, 5};
  constexpr Color kColor = Color::FromHex(0x3ac56d);
  uint16_t primary[7]{};
  uint16_t alternate[7]{};
  uint16_t framebuffer[kScreen.Area()]{};
  DrawCmd commands[1]{};
  DrawCmd history[1]{};
  StagingDevice device;
  device.expected_staging_pixel = kColor.ToRgb565();
  M5GfxBackend backend(device, {.byte_swap_565 = false,
                               .dma_staging_pixels = primary,
                               .dma_staging_capacity_px = capacity,
                               .dma_staging_pixels_alt = aliased ? primary :
                                                         double_buffered ? alternate : nullptr});
  SoftwareRasterizer rasterizer;
  Compositor compositor(backend, rasterizer,
                        {.mode = RenderMode::kDirectBuffer,
                         .primary_surface = {framebuffer, kScreen.width, kScreen.height,
                                             kScreen.width},
                         .prev_cmd_storage = history,
                         .prev_cmd_capacity = std::size(history)});
  DisplayList list(commands, std::size(commands));
  Canvas canvas(list, kScreen);
  CHECK(compositor.RenderFrame(list).full_frame && device.Log() == "bdwe");
  device.call_count = 0;
  device.observed_staging = alternate;
  CHECK(canvas.FillRect(1, kDirty, kColor));
  const auto stats = compositor.RenderFrame(list);
  CHECK(stats.status == RenderStatus::kOk && stats.dirty_rect_count == 1 &&
        stats.dirty_pixels == kDirty.Area());
  CHECK(device.Log() == (capacity < kDirty.width ? "bpppppe" : "bdwdwdwe"));
  CHECK(device.pending == nullptr && device.observed_overlap == double_buffered);
  for (int y = 0; y < kScreen.height; ++y) {
    for (int x = 0; x < kScreen.width; ++x) {
      const bool dirty =
          x >= kDirty.x && x < kDirty.Right() && y >= kDirty.y && y < kDirty.Bottom();
      CHECK(device.Pixel(x, y) == (dirty ? kColor.ToRgb565() : 0));
    }
  }
  return true;
}

bool KeepsStagedDmaInFlightAcrossPresents(bool double_buffered) {
  StagingDevice device;
  uint16_t primary[2]{};
  uint16_t alternate[2]{};
  uint16_t first[]{1, 2, 99};
  uint16_t second[]{3, 4, 99};
  M5GfxBackend backend(device, {.dma_staging_pixels = primary,
                               .dma_staging_capacity_px = std::size(primary),
                               .dma_staging_pixels_alt = double_buffered ? alternate : nullptr});
  const Surface first_view{first, 2, 1, 3};
  backend.BeginFrame({});
  backend.Present({0, 0, 2, 1}, first_view);
  CHECK(device.Log() == "bd" && device.pending == primary);
  backend.WaitSurfaceReady(first_view);
  CHECK(device.Log() == "bd" && device.pending == primary);
  device.observed_staging = alternate;
  device.expected_staging_pixel = 3;
  backend.Present({4, 1, 2, 1}, {second, 2, 1, 3});
  const Surface last{double_buffered ? alternate : primary, 2, 1, 2};
  CHECK(device.Log() == "bdwd" && device.pending == last.pixels);
  CHECK(device.Pixel(0, 0) == 1 && device.Pixel(1, 0) == 2);
  CHECK(device.observed_overlap == double_buffered);
  backend.WaitSurfaceReady(last);
  CHECK(device.Log() == "bdwdw" && device.pending == nullptr);
  CHECK(device.Pixel(4, 1) == 3 && device.Pixel(5, 1) == 4);
  backend.EndFrame();
  CHECK(device.Log() == "bdwdwe");
  return true;
}
}

bool RunTests() {
  return UsesDmaAndWaitsBeforeTheNextTransfer() && SupportsSynchronousDevicesAndDmaOptOut() &&
         MatchesPixelByteOrder(true, false) && MatchesPixelByteOrder(false, false) &&
         MatchesPixelByteOrder(true, true) && MatchesPixelByteOrder(false, true) &&
         DelayedDmaKeepsStripPixels(false) && DelayedDmaKeepsStripPixels(true) &&
         SendsNarrowDirtyStripInOneDmaTransfer() &&
         PacksNarrowDirectBufferDirtyRects(false, false, 7) &&
         PacksNarrowDirectBufferDirtyRects(true, false, 7) &&
         PacksNarrowDirectBufferDirtyRects(false, true, 7) &&
         PacksNarrowDirectBufferDirtyRects(false, false, 2) &&
         PacksNarrowDirectBufferDirtyRects(false, false, 0) &&
         KeepsStagedDmaInFlightAcrossPresents(false) && KeepsStagedDmaInFlightAcrossPresents(true);
}
