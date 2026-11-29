#include "co5300_display.h"

#include <algorithm>
#include <cinttypes>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <type_traits>

#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "common/example_app.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/software_rasterizer.h"

namespace mcui::examples::m5stack_stopwatch_c152 {
namespace {

constexpr char kTag[] = "m5stack_stopwatch_c152";
constexpr int kI2cTimeoutMs = 50;
constexpr uint8_t kI2cSleepMask = 0x0F;
constexpr uint32_t kI2cStandardHz = 100'000;
constexpr uint32_t kI2cFastHz = 400'000;
constexpr int kI2cProbeRetryMs = 5;
constexpr int kIoeWakeTimeoutMs = 10;
constexpr int kIoeWakeSettleMs = 10;
constexpr int kIoeWakeRetryMs = 800;
#if defined(MCUI_C152_TOUCH)
constexpr bool kEnableTouch = true;
#else
constexpr bool kEnableTouch = false;
#endif

enum class ProbeMode { kReadIdentity, kWakeBeforeRead };

class I2cDevice {
 public:
  I2cDevice() = default;
  I2cDevice(const I2cDevice&) = delete;
  I2cDevice& operator=(const I2cDevice&) = delete;
  ~I2cDevice() { Reset(); }

  bool Probe(i2c_master_bus_handle_t bus, uint16_t address, std::span<const uint8_t> registers,
             ProbeMode mode = ProbeMode::kReadIdentity) {
    const bool wake_before_read = mode == ProbeMode::kWakeBeforeRead;
    for (uint32_t speed_hz : {kI2cStandardHz, kI2cFastHz}) {
      i2c_device_config_t config{};
      config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
      config.device_address = address;
      config.scl_speed_hz = speed_hz;
      if (i2c_master_bus_add_device(bus, &config, &handle_) != ESP_OK) {
        return false;
      }
      if (wake_before_read) {
        Wake(bus, address);
      }
      bool found = ReadProbeRegisters(registers);
      if (!found && (!wake_before_read || speed_hz == kI2cStandardHz)) {
        if (wake_before_read) {
          ESP_LOGI(kTag, "IOE1 0x%02x: retrying wake in %d ms",
                   static_cast<unsigned>(address), kIoeWakeRetryMs);
          vTaskDelay(pdMS_TO_TICKS(kIoeWakeRetryMs));
          Wake(bus, address);
        } else {
          vTaskDelay(pdMS_TO_TICKS(kI2cProbeRetryMs));
        }
        found = ReadProbeRegisters(registers);
      }
      if (!found) {
        Reset();
        continue;
      }
      ESP_LOGI(kTag, "I2C device 0x%02x at %" PRIu32 " Hz",
               static_cast<unsigned>(address), speed_hz);
      return true;
    }
    return false;
  }

  bool Read(uint8_t reg, uint8_t& value) const {
    return Read(reg, {&value, 1}, kI2cTimeoutMs);
  }

  bool Read(uint8_t reg, std::span<uint8_t> values, int timeout_ms) const {
    const auto result =
        i2c_master_transmit_receive(handle_, &reg, 1, values.data(), values.size(), timeout_ms);
    return result == ESP_OK;
  }

  bool Write(uint8_t reg, uint8_t value) const {
    const uint8_t data[] = {reg, value};
    return i2c_master_transmit(handle_, data, sizeof(data), kI2cTimeoutMs) == ESP_OK;
  }

  bool Update(uint8_t reg, uint8_t clear, uint8_t set) const {
    uint8_t value = 0;
    if (Read(reg, value) && Write(reg, static_cast<uint8_t>((value & ~clear) | set))) {
      return true;
    }
    ESP_LOGE(kTag, "I2C register 0x%02x update failed", static_cast<unsigned>(reg));
    return false;
  }

 private:
  static void Wake(i2c_master_bus_handle_t bus, uint16_t address) {
    // The address probe can wake IOE1 even when the device does not acknowledge it.
    (void)i2c_master_probe(bus, address, kIoeWakeTimeoutMs);
    vTaskDelay(pdMS_TO_TICKS(kIoeWakeSettleMs));
  }

  bool ReadProbeRegisters(std::span<const uint8_t> registers) const {
    for (uint8_t reg : registers) {
      uint8_t value = 0;
      if (!Read(reg, value)) {
        return false;
      }
    }
    return true;
  }

  void Reset() {
    if (handle_ != nullptr) {
      i2c_master_bus_rm_device(handle_);
      handle_ = nullptr;
    }
  }

  i2c_master_dev_handle_t handle_ = nullptr;
};

bool InitPm1(i2c_master_bus_handle_t bus) {
  constexpr uint8_t kDeviceId[] = {0x00};
  constexpr uint8_t kI2cConfig = 0x09;
  constexpr uint8_t kWatchdogCount = 0x0A;
  constexpr uint8_t kHoldConfig = 0x07;
  constexpr uint8_t kPowerConfig = 0x06;
  constexpr uint8_t kButtonConfig = 0x49;

  I2cDevice pm1;
  if (!pm1.Probe(bus, 0x6E, kDeviceId) ||
      !pm1.Update(kI2cConfig, kI2cSleepMask, 0) ||
      !pm1.Update(kI2cConfig, kI2cSleepMask, 0) ||
      !pm1.Write(kWatchdogCount, 0) ||
      !pm1.Update(kHoldConfig, 0, 0x20) ||
      !pm1.Update(kPowerConfig, 0, 0x01) ||
      !pm1.Update(kButtonConfig, 0, 0x01)) {
    ESP_LOGE(kTag, "PM1 initialization failed");
    return false;
  }
  ESP_LOGI(kTag, "PM1 initialized");
  return true;
}

bool InitIoe1(i2c_master_bus_handle_t bus) {
  constexpr uint8_t kIdentityRegisters[] = {0x00, 0x02};
  constexpr uint8_t kI2cConfig = 0x23;
  constexpr uint8_t kGpioMode = 0x03;
  constexpr uint8_t kGpioOutput = 0x05;
  constexpr uint8_t kGpioInput = 0x07;
  constexpr uint8_t kGpioPullUp = 0x09;
  constexpr uint8_t kGpioPullDown = 0x0B;
  constexpr uint8_t kGpioDrive = 0x13;
  constexpr uint8_t kTouchReset = kEnableTouch ? 1u << 3 : 0;
  constexpr uint8_t kOledReset = 1u << 4;
  constexpr uint8_t kOledPower = 1u << 7;
  constexpr uint8_t kOledPinsMask = kOledReset | kOledPower;
  constexpr uint8_t kOutputPins = kOledPinsMask | kTouchReset;
  constexpr int kReadbackAttempts = 15;

  I2cDevice ioe1;
  if ((!ioe1.Probe(bus, 0x4F, kIdentityRegisters, ProbeMode::kWakeBeforeRead) &&
       !ioe1.Probe(bus, 0x6F, kIdentityRegisters, ProbeMode::kWakeBeforeRead)) ||
      !ioe1.Update(kI2cConfig, kI2cSleepMask, 0) ||
      !ioe1.Update(kI2cConfig, kI2cSleepMask, 0) ||
      !ioe1.Update(kGpioPullUp, kOutputPins, 0) ||
      !ioe1.Update(kGpioPullDown, kOutputPins, 0) ||
      !ioe1.Update(kGpioDrive, kOutputPins, 0) ||
      !ioe1.Update(kGpioMode, 0, kOutputPins) ||
      !ioe1.Update(kGpioOutput, kTouchReset, kOledPinsMask)) {
    ESP_LOGE(kTag, "IOE1 initialization failed");
    return false;
  }
  for (int attempt = 0; attempt < kReadbackAttempts; ++attempt) {
    uint8_t input = 0;
    if (ioe1.Read(kGpioInput, input) && (input & kOledPower) != 0) {
      if constexpr (kEnableTouch) {
        vTaskDelay(pdMS_TO_TICKS(10));
        if (!ioe1.Update(kGpioOutput, 0, kTouchReset)) {
          ESP_LOGE(kTag, "CST820B reset failed");
          return false;
        }
      }
      vTaskDelay(pdMS_TO_TICKS(50));
      ESP_LOGI(kTag, "IOE1 initialized, L3B_EN high");
      return true;
    }
    if (attempt + 1 < kReadbackAttempts) {
      ioe1.Update(kGpioOutput, 0, kOledPower);
      vTaskDelay(pdMS_TO_TICKS(80));
    }
  }
  ESP_LOGE(kTag, "IOE1 L3B_EN readback timed out");
  return false;
}

i2c_master_bus_handle_t InitBoardPower() {
  i2c_master_bus_config_t config{};
  config.i2c_port = I2C_NUM_0;
  config.sda_io_num = GPIO_NUM_47;
  config.scl_io_num = GPIO_NUM_48;
  config.clk_source = I2C_CLK_SRC_DEFAULT;
  config.glitch_ignore_cnt = 7;
  config.flags.enable_internal_pullup = true;
  i2c_master_bus_handle_t bus = nullptr;
  const esp_err_t result = i2c_new_master_bus(&config, &bus);
  if (result != ESP_OK) {
    ESP_LOGE(kTag, "I2C initialization failed: %s", esp_err_to_name(result));
    return nullptr;
  }
  if (InitPm1(bus) && InitIoe1(bus)) {
    return bus;
  }
  i2c_del_master_bus(bus);
  return nullptr;
}

class TouchInput {
 public:
  bool Init(i2c_master_bus_handle_t bus) {
    constexpr uint8_t kIdentityRegisters[]{0xA7, 0xA9};
    if (!device_.Probe(bus, 0x15, kIdentityRegisters)) {
      ESP_LOGE(kTag, "CST820B initialization failed");
      return false;
    }
    ESP_LOGI(kTag, "CST820B touch ready");
    return true;
  }

  void Poll(IExampleApp& app, uint32_t now_ms) {
    constexpr uint32_t kSampleMs = 8;
    constexpr uint32_t kReleaseTimeoutMs = 48;
    if (now_ms - last_sample_ms_ < kSampleMs) {
      return;
    }
    last_sample_ms_ = now_ms;
    uint8_t data[5]{};
    const bool read = device_.Read(0x02, data, 12);
    if (read) {
      last_response_ms_ = now_ms;
    } else if (!down_ || now_ms - last_response_ms_ < kReleaseTimeoutMs) {
      return;
    }

    const bool touched = read && (data[0] & 0x0Fu) != 0 && (data[1] >> 6) != 1;
    const render::Point point{
        static_cast<int16_t>(std::min<int>(((data[1] & 0x0F) << 8) | data[2], kDisplayWidth - 1)),
        static_cast<int16_t>(std::min<int>(((data[3] & 0x0F) << 8) | data[4], kDisplayHeight - 1))};
    if (touched && (!down_ || point.x != position_.x || point.y != position_.y)) {
      const auto type =
          down_ ? core::InputEventType::kPointerMove : core::InputEventType::kPointerDown;
      app.OnInput({.type = type, .timestamp_ms = now_ms, .pos = point});
      position_ = point;
    } else if (!touched && down_) {
      app.OnInput({.type = core::InputEventType::kPointerUp, .timestamp_ms = now_ms,
                   .pos = position_});
    }
    down_ = touched;
  }

 private:
  I2cDevice device_;
  uint32_t last_sample_ms_ = 0;
  uint32_t last_response_ms_ = 0;
  render::Point position_{};
  bool down_ = false;
};

class SnapshotAllocator final : public render::IAllocator {
 public:
  void* Allocate(const render::AllocRequest& request) override {
    if (!request.Valid() || request.domain != render::MemoryDomain::kPsramPreferred) {
      return nullptr;
    }
    return heap_caps_aligned_alloc(std::max(request.alignment, alignof(void*)), request.bytes,
                                   MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  }

  void Deallocate(void* ptr, const render::AllocRequest&) override { heap_caps_free(ptr); }
};

struct Telemetry {
  uint32_t frames = 0;
  uint64_t render_us = 0;
  uint32_t dirty_rects = 0;
  uint32_t dirty_pixels = 0;

  void Record(const render::FrameStats& stats, uint64_t elapsed_us) {
    ++frames;
    render_us += elapsed_us;
    dirty_rects += stats.dirty_rect_count;
    dirty_pixels += stats.dirty_pixels;
  }

  void Log(const char* app_name, int64_t elapsed_us) const {
    const double fps = frames * 1'000'000.0 / elapsed_us;
    const uint32_t divisor = frames == 0 ? 1 : frames;
    ESP_LOGI(kTag,
             "app=%s fps=%.1f render_us=%" PRIu64 " dirty_rects=%" PRIu32
             " dirty_px=%" PRIu32 " free_dma=%zu stack_hwm=%" PRIu32,
             app_name, fps, render_us / divisor, dirty_rects / divisor, dirty_pixels / divisor,
             heap_caps_get_free_size(kDmaCaps),
             static_cast<uint32_t>(uxTaskGetStackHighWaterMark(nullptr)));
  }
};

void RunApp(DmaStripBackend& backend, i2c_master_bus_handle_t bus) {
  const render::DisplayCaps caps = backend.Caps();
  auto& app = GetExampleApp();
  SnapshotAllocator allocator;
  TouchInput touch;
  const bool touch_ready = kEnableTouch && touch.Init(bus);
  if (!app.Init({.caps = caps, .allocator = kEnableTouch ? &allocator : nullptr})) {
    ESP_LOGE(kTag, "App initialization failed: %s", app.Name());
    return;
  }

  // Keep both frame lists out of the 10 KiB main-task stack.
  constexpr std::size_t kDisplayListCapacity = kEnableTouch ? 256 : 128;
  static render::StaticDisplayList<kDisplayListCapacity> current;
  static render::StaticDisplayList<kDisplayListCapacity> history;
  auto& list = current.List();
  render::SoftwareRasterizer rasterizer;
  render::Compositor compositor(backend, rasterizer,
                                {.mode = render::RenderMode::kPartialStrip,
                                 .primary_surface = backend.Strip(0),
                                 .secondary_surface = backend.Strip(1),
                                 .prev_cmd_storage = history.List().MutableData(),
                                 .prev_cmd_capacity = history.List().Capacity()});

  int64_t telemetry_start = esp_timer_get_time();
  uint32_t last_ms = static_cast<uint32_t>(telemetry_start / 1'000);
  Telemetry telemetry;
  for (;;) {
    const auto now_ms = static_cast<uint32_t>(esp_timer_get_time() / 1'000);
    if (touch_ready) {
      touch.Poll(app, now_ms);
    }
    app.Update(now_ms - last_ms, now_ms);
    last_ms = now_ms;
    if (app.NeedsRedraw()) {
      const int64_t start_us = esp_timer_get_time();
      render::Canvas canvas(list, kDisplayBounds);
      app.Render(canvas);
      const auto stats = compositor.RenderFrameSwap(list);
      const int64_t elapsed_us = esp_timer_get_time() - start_us;
      if (stats.status == render::RenderStatus::kOk) {
        telemetry.Record(stats, elapsed_us);
      } else if (stats.status != render::RenderStatus::kIdle) {
        ESP_LOGE(kTag, "Render failed: %d", static_cast<int>(stats.status));
        app.Shutdown();
        return;
      }
      const auto frame_us = static_cast<uint32_t>(
          std::clamp<int64_t>(elapsed_us, 0, std::numeric_limits<uint32_t>::max()));
      app.OnFrameComplete({stats, frame_us, 0, frame_us});
    }
    backend.ReleaseCompletedFrame();
    const int64_t now_us = esp_timer_get_time();
    if (now_us - telemetry_start >= 1'000'000) {
      telemetry.Log(app.Name(), now_us - telemetry_start);
      telemetry_start = now_us;
      telemetry = {};
    }
    vTaskDelay(1);
  }
}

}
}

extern "C" void app_main() {
  using namespace mcui::examples::m5stack_stopwatch_c152;
  using Bus = std::remove_pointer_t<i2c_master_bus_handle_t>;
  const std::unique_ptr<Bus, decltype(&i2c_del_master_bus)> bus(InitBoardPower(),
                                                              i2c_del_master_bus);
  if (!bus) {
    return;
  }

  M5StopWatchDisplay display;
  if (!display.init_without_reset()) {
    ESP_LOGE(kTag, "CO5300 initialization failed");
    return;
  }
  ESP_LOGI(kTag, "CO5300 initialized (%dx%d)", kDisplayWidth, kDisplayHeight);

  TearSync tear_sync(kTearPin);
  DmaStripBackend backend(display, tear_sync);
  if (!backend.Init()) {
    ESP_LOGE(kTag, "DMA strip allocation failed");
    return;
  }
  ESP_LOGI(kTag, "DMA initialized: 2 x %zu byte strips", DmaStripBackend::kStripBytes);

  const esp_err_t tear_result = tear_sync.Attach();
  if (tear_result != ESP_OK) {
    ESP_LOGE(kTag, "TE initialization failed: %s", esp_err_to_name(tear_result));
    return;
  }
  display.setTearScanline(380);
  ESP_LOGI(kTag, "TE attached on GPIO %d, scanline 380", static_cast<int>(kTearPin));
  RunApp(backend, bus.get());
}
