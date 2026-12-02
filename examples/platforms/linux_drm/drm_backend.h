#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>

#include <xf86drmMode.h>

#include "mooncake_ui/render/display_backend.h"
#include "scanout_damage.h"

namespace mcui::examples {

class DrmBackend final : public render::IDisplayBackend {
 public:
  DrmBackend() = default;
  ~DrmBackend() override;
  DrmBackend(const DrmBackend&) = delete;
  DrmBackend& operator=(const DrmBackend&) = delete;

  bool Open(const char* device, uint32_t connector_id);
  bool Start(const render::Surface& shadow);
  bool Restore();
  bool ok() const { return ok_; }
  std::chrono::steady_clock::duration present_time() const { return present_time_; }

  render::DisplayCaps Caps() const override { return caps_; }
  void BeginFrame(const render::Rect&) override { present_time_ = {}; }
  void Present(const render::Rect& area, const render::Surface&) override;
  void EndFrame() override;

 private:
  struct Buffer {
    uint32_t id = 0;
    uint32_t handle = 0;
    uint32_t pitch = 0;
    std::size_t size = 0;
    uint8_t* pixels = nullptr;
  };

  bool TryDevice(const char* device, uint32_t connector_id);
  bool CreateBuffer(Buffer& buffer);
  void DestroyBuffer(Buffer& buffer);
  bool WaitForFlip();
  static void FlipComplete(int, unsigned, unsigned, unsigned, void* data);

  int fd_ = -1;
  uint32_t connector_id_ = 0;
  drmModeModeInfo mode_{};
  drmModeCrtc saved_crtc_{};
  bool modeset_ = false;
  bool flip_pending_ = false;
  bool ok_ = true;
  std::size_t front_ = 0;
  std::array<Buffer, 2> buffers_{};
  render::DisplayCaps caps_{};
  render::Surface shadow_{};
  ScanoutDamage damage_{};
  std::chrono::steady_clock::duration present_time_{};
};

}
