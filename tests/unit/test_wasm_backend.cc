#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <new>
#include <string>
#include <string_view>

#include "wasm_backend.h"

namespace {

std::size_t rejected_array_bytes = 0;

}

void* operator new[](std::size_t size, const std::nothrow_t&) noexcept {
  return size == rejected_array_bytes ? nullptr : ::operator new[](size);
}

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

using Rgba = std::array<uint8_t, 4>;

Rgba Pixel(const WasmBackend& backend, int x, int y) {
  Rgba rgba{};
  std::copy_n(backend.RgbaFramebuffer() + (y * backend.Caps().width + x) * 4, 4, rgba.begin());
  return rgba;
}

class Mask : public IMaskSpanProvider {
 public:
  Span RowSpan(int16_t y) const override { return y == 0 ? Span{1, 3} : Span{}; }
};

void CopyPayload(const char* payload, void* user_data) {
  auto& result = *static_cast<std::array<char, ChannelMessage::kMaxPayloadLen>*>(user_data);
  std::copy_n(payload, std::strlen(payload) + 1, result.begin());
}

bool ConvertsBothFormatsWithMaskAndStride() {
  Mask mask;
  for (const PixelFormat format : {PixelFormat::kRgb565, PixelFormat::kRgb565Swapped}) {
    WasmBackend backend({.width = 4, .height = 2, .mask = &mask});
    CHECK(backend.RgbaByteCount() == 32);
    const uint8_t* rgba = backend.RgbaFramebuffer();
    CHECK(rgba != nullptr);
    const auto encode = [format](Color color) {
      return format == PixelFormat::kRgb565 ? color.ToRgb565() : color.ToRgb565Swapped();
    };
    const uint16_t white = encode(Color::FromHex(0xffffff));
    uint16_t pixels[]{white,
                      white,
                      encode(Color::FromHex(0x7b7d7b)),
                      encode(Color::FromHex(0x0000ff)),
                      0,
                      white,
                      white,
                      white,
                      white,
                      0};
    backend.BeginFrame({0, 0, 4, 2});
    backend.Present({-1, 0, 4, 2}, {pixels, 4, 2, 5, format});
    backend.EndFrame();

    CHECK(backend.RgbaFramebuffer() == rgba);
    CHECK(Pixel(backend, 0, 0) == Rgba{});
    CHECK(Pixel(backend, 1, 0) == Rgba{123, 125, 123, 255});
    CHECK(Pixel(backend, 2, 0) == Rgba{0, 0, 255, 255});
    CHECK(Pixel(backend, 3, 0) == Rgba{});
    CHECK(Pixel(backend, 1, 1) == Rgba{});
    CHECK(backend.LastFrameDirtyRectCount() == 1);
    const Rect& rect = backend.LastFrameDirtyRects()[0];
    CHECK(rect.x == 0 && rect.y == 0 && rect.width == 3 && rect.height == 2);

    const auto json = backend.ExportStatsJson({7, 1, 5, 2, false});
    CHECK(json == R"({"width":4,"height":2,"cmd_count":7,"dirty_rect_count":1,"dirty_pixels":5,)"
                  R"("dirty_pixel_ratio":0.625,"culled_cmds":2,"full_frame":false,)"
                  R"("ignored_transform_cmds":0,"dirty_rects":[)"
                  R"({"x":0,"y":0,"width":3,"height":2}]})");
    CHECK(backend.ExportStatsJson({7, 1, 5, 2, true}, 12).find(
              R"("full_frame":true,"ignored_transform_cmds":12,"dirty_rects":[)") !=
          std::string::npos);
    backend.BeginFrame({});
    CHECK(backend.LastFrameDirtyRectCount() == 0);
    CHECK(Pixel(backend, 2, 0) == Rgba{0, 0, 255, 255});
  }
  return true;
}

bool IgnoresInvalidFrames() {
  WasmBackend empty({.width = -2, .height = 5});
  uint16_t pixel = 0xffff;
  empty.BeginFrame({});
  empty.Present({0, 0, 1, 1}, {&pixel, 1, 1, 1});
  empty.EndFrame();
  CHECK(empty.RgbaFramebuffer() == nullptr && empty.RgbaByteCount() == 0);
  CHECK(empty.LastFrameDirtyRectCount() == 0);

  WasmBackend backend({.width = 1, .height = 1});
  backend.BeginFrame({});
  backend.Present({0, 0, 1, 1}, {&pixel, 1, 1, 0});
  backend.Present({1, 1, 1, 1}, {&pixel, 1, 1, 1});
  backend.Present({0, 0, 1, 0}, {&pixel, 1, 1, 1});
  backend.EndFrame();
  CHECK(backend.LastFrameDirtyRectCount() == 0 && Pixel(backend, 0, 0) == Rgba{});
  return true;
}

bool ResizesWithoutLosingChannelsOrFailedFrame() {
  WasmBackend backend({.width = 2, .height = 2, .align_x = 2, .align_y = 2});
  auto& bus = backend.Channels();
  std::array<char, ChannelMessage::kMaxPayloadLen> received{};
  CHECK(bus.RegisterHandler("input", CopyPayload, &received));
  CHECK(bus.EmitOutbound("first", "1") && bus.EmitOutbound("second", "2"));
  uint16_t pixel = 0xffff;
  backend.BeginFrame({0, 0, 1, 1});
  backend.Present({0, 0, 1, 1}, {&pixel, 1, 1, 1});
  backend.EndFrame();
  const uint8_t* old_frame = backend.RgbaFramebuffer();
  const auto old_json = backend.ExportStatsJson({});
  Mask mask;
  CHECK(!backend.Resize({.width = 0, .height = 4, .mask = &mask}));
  CHECK(!backend.Resize({.width = 4, .height = -1}));
  rejected_array_bytes = 4 * 3 * 4;
  const bool allocated = backend.Resize({.width = 4, .height = 3, .mask = &mask});
  rejected_array_bytes = 0;
  CHECK(!allocated);
  CHECK(backend.Caps().width == 2 && backend.Caps().height == 2);
  CHECK(backend.Caps().align_x == 2 && backend.Caps().align_y == 2 && !backend.Caps().mask);
  CHECK(backend.RgbaFramebuffer() == old_frame && backend.RgbaByteCount() == 16);
  CHECK(Pixel(backend, 0, 0) == Rgba{255, 255, 255, 255});
  CHECK(backend.LastFrameDirtyRectCount() == 1 && backend.ExportStatsJson({}) == old_json);
  CHECK(bus.OutboundCount() == 2 && bus.DispatchInbound("input", "failed"));
  CHECK(std::string_view(received.data()) == "failed");

  CHECK(backend.Resize({.width = 4, .height = 3, .mask = &mask}));
  CHECK(backend.Caps().width == 4 && backend.Caps().height == 3 && backend.Caps().mask == &mask);
  CHECK(backend.RgbaByteCount() == 48 && backend.LastFrameDirtyRectCount() == 0);
  const uint8_t* new_frame = backend.RgbaFramebuffer();
  CHECK(std::all_of(new_frame, new_frame + backend.RgbaByteCount(),
                    [](uint8_t p) { return p == 0; }));
  uint16_t row[]{pixel, pixel, pixel, pixel};
  backend.BeginFrame({0, 0, 4, 1});
  backend.Present({0, 0, 4, 1}, {row, 4, 1, 4});
  backend.EndFrame();
  CHECK(Pixel(backend, 0, 0) == Rgba{} && Pixel(backend, 3, 0) == Rgba{});
  CHECK(Pixel(backend, 1, 0) == Rgba{255, 255, 255, 255});
  CHECK(Pixel(backend, 2, 0) == Rgba{255, 255, 255, 255});
  CHECK(backend.Resize({.width = 801, .height = 1}));
  CHECK(backend.RgbaByteCount() == 801 * 4 && backend.LastFrameDirtyRectCount() == 0);
  CHECK(bus.DispatchInbound("input", "resized") && std::string_view(received.data()) == "resized");
  ChannelMessage message;
  CHECK(bus.PopOutbound(message) && std::string_view(message.name) == "first");
  CHECK(bus.PopOutbound(message) && std::string_view(message.name) == "second");
  CHECK(bus.OutboundCount() == 0);
  return true;
}

bool RegistersAndDispatchesChannels() {
  WasmBackend backend({});
  ChannelBus& bus = backend.Channels();
  const ChannelBus& read_bus = static_cast<const WasmBackend&>(backend).Channels();
  std::array<char, ChannelMessage::kMaxPayloadLen> received{};
  CHECK(!bus.RegisterHandler(nullptr, CopyPayload, &received));
  CHECK(!bus.RegisterHandler("", CopyPayload, &received));
  CHECK(!bus.RegisterHandler("temperature", nullptr, &received));
  CHECK(bus.RegisterHandler("temperature", CopyPayload, &received));
  CHECK(!bus.RegisterHandler("temperature", CopyPayload, &received));
  CHECK(!read_bus.DispatchInbound("missing", "21"));
  CHECK(!read_bus.DispatchInbound("temperature", nullptr));
  CHECK(!read_bus.DispatchInbound(nullptr, "21"));
  CHECK(read_bus.DispatchInbound("temperature", "21"));
  CHECK(std::strcmp(received.data(), "21") == 0);

  const std::string prefix(ChannelMessage::kMaxNameLen - 1, 'x');
  const std::string long_name = prefix + "suffix";
  const std::string long_payload(ChannelMessage::kMaxPayloadLen + 5, 'y');
  CHECK(bus.RegisterHandler(long_name.c_str(), CopyPayload, &received));
  CHECK(!bus.RegisterHandler(prefix.c_str(), CopyPayload, &received));
  CHECK(read_bus.DispatchInbound(long_name.c_str(), long_payload.c_str()));
  CHECK(std::strlen(received.data()) == ChannelMessage::kMaxPayloadLen - 1);
  CHECK(std::string_view(received.data()) == long_payload.substr(0, received.size() - 1));

  for (std::size_t i = 2; i < ChannelBus::kMaxHandlers; ++i) {
    char name[32];
    std::snprintf(name, sizeof(name), "channel_%zu", i);
    CHECK(bus.RegisterHandler(name, CopyPayload, &received));
  }
  CHECK(!bus.RegisterHandler("capacity", CopyPayload, &received));
  return true;
}

bool QueuesOutboundMessagesInOrder() {
  ChannelBus bus;
  ChannelMessage event;
  CHECK(!bus.PopOutbound(event));
  CHECK(!bus.EmitOutbound(nullptr, "payload"));
  CHECK(!bus.EmitOutbound("name", nullptr));
  const std::string name(40, 'n');
  const std::string payload(140, 'p');
  CHECK(bus.EmitOutbound(name.c_str(), payload.c_str()));
  for (std::size_t i = 1; i < ChannelBus::kMaxOutboundQueue; ++i) {
    const std::string value = std::to_string(i);
    CHECK(bus.EmitOutbound("channel", value.c_str()));
  }
  CHECK(bus.OutboundCount() == ChannelBus::kMaxOutboundQueue);
  CHECK(!bus.EmitOutbound("channel", "full"));
  CHECK(bus.PopOutbound(event));
  CHECK(std::string_view(event.name) == name.substr(0, sizeof(event.name) - 1));
  CHECK(std::string_view(event.payload) == payload.substr(0, sizeof(event.payload) - 1));
  CHECK(bus.EmitOutbound("wrapped", "last"));
  for (std::size_t i = 1; i < ChannelBus::kMaxOutboundQueue; ++i) {
    CHECK(bus.PopOutbound(event));
    CHECK(std::string_view(event.name) == "channel");
    CHECK(std::string_view(event.payload) == std::to_string(i));
  }
  CHECK(bus.PopOutbound(event));
  CHECK(std::string_view(event.name) == "wrapped" && std::string_view(event.payload) == "last");
  CHECK(bus.OutboundCount() == 0 && !bus.PopOutbound(event));
  return true;
}

}

bool RunTests() {
  return ConvertsBothFormatsWithMaskAndStride() && IgnoresInvalidFrames() &&
         ResizesWithoutLosingChannelsOrFailedFrame() &&
         RegistersAndDispatchesChannels() && QueuesOutboundMessagesInOrder();
}
