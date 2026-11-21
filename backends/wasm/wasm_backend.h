#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/display_backend.h"

namespace mcui::backend {

struct ChannelMessage {
  static constexpr std::size_t kMaxNameLen = 32;
  static constexpr std::size_t kMaxPayloadLen = 128;
  char name[kMaxNameLen]{};
  char payload[kMaxPayloadLen]{};
};

using ChannelHandler = void (*)(const char* payload, void* user_data);

class ChannelBus {
 public:
  static constexpr std::size_t kMaxHandlers = 16;
  static constexpr std::size_t kMaxOutboundQueue = 32;

  bool RegisterHandler(const char* name, ChannelHandler handler, void* user_data);
  bool DispatchInbound(const char* name, const char* payload) const;
  bool EmitOutbound(const char* name, const char* payload);
  bool PopOutbound(ChannelMessage& out);
  std::size_t OutboundCount() const;

 private:
  struct Handler {
    char name[ChannelMessage::kMaxNameLen]{};
    ChannelHandler callback = nullptr;
    void* user_data = nullptr;
  };

  const Handler* FindHandler(const char* name) const;

  std::array<Handler, kMaxHandlers> handlers_{};
  std::size_t handler_count_ = 0;
  std::array<ChannelMessage, kMaxOutboundQueue> outbound_{};
  std::size_t outbound_head_ = 0;
  std::size_t outbound_count_ = 0;
};

class WasmBackend : public render::IDisplayBackend {
 public:
  explicit WasmBackend(render::DisplayCaps caps);

  render::DisplayCaps Caps() const override;
  void BeginFrame(const render::Rect& union_dirty) override;
  void Present(const render::Rect& area, const render::Surface& src) override;
  void EndFrame() override;

  const uint8_t* RgbaFramebuffer() const;
  std::size_t RgbaByteCount() const;
  std::size_t LastFrameDirtyRectCount() const;
  const render::Rect* LastFrameDirtyRects() const;
  std::string ExportStatsJson(const render::FrameStats& stats) const;

  ChannelBus& Channels();
  const ChannelBus& Channels() const;

 private:
  render::DisplayCaps caps_;
  std::vector<uint8_t> rgba_;
  std::vector<render::Rect> dirty_rects_;
  ChannelBus channels_;
};

}
