#ifdef __EMSCRIPTEN__

#include <emscripten/emscripten.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <numbers>
#include <optional>
#include <string>

#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/software_rasterizer.h"
#include "wasm_backend.h"

namespace {

using mcui::backend::ChannelBus;
using mcui::backend::ChannelMessage;
using mcui::backend::WasmBackend;
using namespace mcui::render;

constexpr Rect kScreen{0, 0, 240, 240};
constexpr Point kCenter{120, 120};
constexpr std::size_t kCommandCapacity = 48;
constexpr Color kInk = Color::FromHex(0xe9ebd9);
constexpr Color kDim = Color::FromHex(0x77877f);
constexpr Color kLime = Color::FromHex(0xc4ef71);
constexpr Color kAmber = Color::FromHex(0xffbd6c);
constexpr uint8_t kPercentBitmap[]{
    0x0b, 0xd0, 0x07, 0x00, 0xb0, 0x0b, 0xb0, 0x00, 0x0d, 0xbd, 0x00, 0x00, 0x00, 0x0d,
    0x00, 0x00, 0x00, 0xb0, 0xbd, 0x00, 0x07, 0x0b, 0x00, 0xb0, 0x00, 0x00, 0xdb, 0x00,
};
constexpr Glyph kPercentGlyph{'%', 7, 7, 0, -7, 8, 0};
constexpr BitmapFont kPercentFont{
    8, 7, FontBpp::k4Bit, &kPercentGlyph, 1, kPercentBitmap, sizeof(kPercentBitmap)};

class DialMask : public IMaskSpanProvider {
 public:
  Span RowSpan(int16_t y) const override {
    const double dy = y + 0.5 - kCenter.y;
    const double radius = kScreen.width / 2.0;
    const double dx = std::sqrt(radius * radius - dy * dy);
    return {static_cast<int16_t>(std::ceil(kCenter.x - dx - 0.5)),
            static_cast<int16_t>(std::floor(kCenter.x + dx - 0.5) + 1)};
  }
};

Point DialPoint(int radius, int degrees) {
  const double angle = degrees * (std::numbers::pi / 180);
  return {static_cast<int16_t>(kCenter.x + std::lround(radius * std::cos(angle))),
          static_cast<int16_t>(kCenter.y + std::lround(radius * std::sin(angle)))};
}

void DrawDial(DisplayList& list, int level, bool amber_mode) {
  list.Clear();
  Canvas canvas(list, kScreen);
  const Color accent = amber_mode ? kAmber : kLime;
  const int angle = 140 + (level * 260 + 50) / 100;

  // Stable command IDs let the compositor update only the moving parts of the dial.
  canvas.Clear(1, Color::FromHex(0x131a18));
  canvas.Arc(2, kCenter, 105, 1, 0, 3600, Color::FromHex(0x35443b));
  canvas.Arc(3, kCenter, 87, 2, 1400, 4000, Color::FromHex(0x35443b));
  for (int i = 0; i <= 20; ++i) {
    const bool major = i % 5 == 0;
    const int tick = 140 + 13 * i;
    canvas.Line(10 + i, DialPoint(major ? 64 : 70, tick), DialPoint(77, tick), major ? 2 : 1,
                major ? kInk : kDim);
  }

  canvas.Text(31, {39, 151}, "0", 1, kDim);
  canvas.Text(32, {114, 36}, "50", 1, kDim);
  canvas.Text(33, {180, 151}, "100", 1, kDim);
  canvas.Text(34, {103, 187}, "OUTPUT", 1, kDim);
  canvas.RoundRect(35, {85, 146, 70, 34}, 6, Color::FromHex(0x222e26));
  char reading[4]{};
  std::snprintf(reading, sizeof(reading), "%03d", level);
  canvas.Text(36, {94, 155}, reading, 2, accent);
  canvas.Text(37, {134, 159}, "%", kPercentFont, kInk);
  canvas.Line(38, kCenter, DialPoint(60, angle), 3, accent);
  canvas.Arc(39, kCenter, 3, 7, 0, 3600, kInk);
}

class Dial {
 public:
  Dial()
      : backend_({.width = kScreen.width, .height = kScreen.height, .mask = &mask_}),
        compositor_(
            backend_, rasterizer_,
            {.primary_surface = {pixels_.data(), kScreen.width, kScreen.height, kScreen.width},
             .prev_cmd_storage = previous_.data(),
             .prev_cmd_capacity = previous_.size()}),
        list_(current_.data(), current_.size()),
        idle_stats_(backend_.ExportStatsJson({})) {}

  bool Init() {
    ChannelBus& bus = backend_.Channels();
    return backend_.RgbaFramebuffer() != nullptr && bus.RegisterHandler("level", &SetLevel, this) &&
           bus.RegisterHandler("mode", &ToggleMode, this) && bus.EmitOutbound("led", "lime");
  }

  bool Step(uint32_t dt_ms) {
    const int delta = target_ - level_;
    if (dt_ms > 0 && delta != 0) {
      const int increment = static_cast<int>(std::clamp(dt_ms / 3u, 1u, 10u));
      level_ += std::clamp(delta, -increment, increment);
    }
    DrawDial(list_, level_, amber_mode_);
    const FrameStats stats = compositor_.RenderFrame(list_);
    refreshed_ = stats.dirty_rect_count > 0;
    if (refreshed_) {
      frame_stats_ = backend_.ExportStatsJson(stats);
    }
    return refreshed_;
  }

  WasmBackend& backend() { return backend_; }
  const char* stats() const { return refreshed_ ? frame_stats_.c_str() : idle_stats_.c_str(); }

 private:
  static void SetLevel(const char* payload, void* user_data) {
    auto& dial = *static_cast<Dial*>(user_data);
    int value = 0;
    const char* end = payload + std::strlen(payload);
    const auto result = std::from_chars(payload, end, value);
    if (result.ec == std::errc{} && result.ptr == end) {
      dial.target_ = std::clamp(value, 0, 100);
    }
  }

  static void ToggleMode(const char* payload, void* user_data) {
    auto& dial = *static_cast<Dial*>(user_data);
    if (std::strcmp(payload, "toggle") == 0 &&
        dial.backend_.Channels().EmitOutbound("led", dial.amber_mode_ ? "lime" : "amber")) {
      dial.amber_mode_ = !dial.amber_mode_;
    }
  }

  DialMask mask_;
  WasmBackend backend_;
  SoftwareRasterizer rasterizer_;
  std::array<uint16_t, kScreen.Area()> pixels_{};
  std::array<DrawCmd, kCommandCapacity> previous_{};
  std::array<DrawCmd, kCommandCapacity> current_{};
  Compositor compositor_;
  DisplayList list_;
  std::string frame_stats_;
  std::string idle_stats_;
  int level_ = 42;
  int target_ = 42;
  bool amber_mode_ = false;
  bool refreshed_ = false;
};

std::optional<Dial> dial;

}

extern "C" {

EMSCRIPTEN_KEEPALIVE int32_t mcui_sim_init(void) {
  if (dial.emplace().Init()) {
    return 1;
  }
  dial.reset();
  return 0;
}

EMSCRIPTEN_KEEPALIVE int32_t mcui_sim_step(uint32_t dt_ms) {
  return dial.has_value() && dial->Step(dt_ms);
}

EMSCRIPTEN_KEEPALIVE int32_t mcui_sim_width(void) { return kScreen.width; }

EMSCRIPTEN_KEEPALIVE int32_t mcui_sim_height(void) { return kScreen.height; }

EMSCRIPTEN_KEEPALIVE const uint8_t* mcui_sim_rgba_ptr(void) {
  return dial.has_value() ? dial->backend().RgbaFramebuffer() : nullptr;
}

EMSCRIPTEN_KEEPALIVE int32_t mcui_sim_rgba_len(void) {
  return dial.has_value() ? static_cast<int32_t>(dial->backend().RgbaByteCount()) : 0;
}

EMSCRIPTEN_KEEPALIVE const char* mcui_sim_stats_json(void) {
  return dial.has_value() ? dial->stats() : "{}";
}

EMSCRIPTEN_KEEPALIVE int32_t mcui_sim_send(const char* name, const char* payload) {
  return dial.has_value() && dial->backend().Channels().DispatchInbound(name, payload);
}

EMSCRIPTEN_KEEPALIVE int32_t mcui_sim_poll_event(char* out_name, int32_t name_cap,
                                                 char* out_payload, int32_t payload_cap) {
  if (out_name == nullptr || out_payload == nullptr || name_cap <= 0 || payload_cap <= 0) {
    return -1;
  }
  if (!dial || dial->backend().Channels().OutboundCount() == 0) {
    return 0;
  }

  ChannelBus& channels = dial->backend().Channels();
  ChannelMessage event;
  if (name_cap < static_cast<int32_t>(sizeof(event.name)) ||
      payload_cap < static_cast<int32_t>(sizeof(event.payload))) {
    // Probe a copy so callers can retry a short buffer without consuming the event.
    ChannelBus probe = channels;
    probe.PopOutbound(event);
    if (std::strlen(event.name) >= static_cast<std::size_t>(name_cap) ||
        std::strlen(event.payload) >= static_cast<std::size_t>(payload_cap)) {
      return -1;
    }
  }
  channels.PopOutbound(event);
  std::memcpy(out_name, event.name, std::strlen(event.name) + 1);
  std::memcpy(out_payload, event.payload, std::strlen(event.payload) + 1);
  return 1;
}
}

#endif
