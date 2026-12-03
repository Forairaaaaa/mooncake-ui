#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>

#include <drm_mode.h>

#include "mooncake_ui/render/display_backend.h"
#include "mooncake_ui/render/owned_surface.h"

namespace mcui::examples {

class DrmDisplay final : public render::IDisplayBackend {
 public:
  DrmDisplay() = default;
  ~DrmDisplay() override;

  DrmDisplay(const DrmDisplay&) = delete;
  DrmDisplay& operator=(const DrmDisplay&) = delete;

  bool Open(const char* device, int rotation, render::IAllocator& allocator);
  bool Close();
  render::DisplayCaps Caps() const override { return caps_; }
  render::Surface RenderSurface() { return surface_.MutableSurface(); }
  void set_mask(const render::IMaskSpanProvider* mask) { caps_.mask = mask; }
  uint32_t refresh_hz() const { return mode_.vrefresh; }
  uint32_t present_us() const;
  bool flip_paces_frames() const { return flip_confirmed_; }
  bool ok() const { return ok_; }

  void BeginFrame(const render::Rect& damage) override;
  void Present(const render::Rect& area, const render::Surface& src) override;
  void EndFrame() override;

 private:
  using Clock = std::chrono::steady_clock;

  struct Buffer {
    uint8_t* pixels = nullptr;
    std::size_t size = 0;
    uint32_t pitch = 0;
    uint32_t handle = 0;
    uint32_t fb_id = 0;
  };

  bool TryOpen(const char* device, int rotation, render::IAllocator& allocator, bool verbose);
  bool CreateBuffer(Buffer& buffer, uint32_t fourcc);
  void DestroyBuffer(Buffer& buffer);
  bool SetScanout(uint32_t fb_id) const;
  bool CommitAtomicDamage(uint32_t fb_id) const;
  bool WaitForFlip() const;
  bool FlushDirty(uint32_t fb_id);
  bool ShowBackBuffer();
  void Copy(const render::Rect& area, const render::Surface& src);
  render::Point ToPhysical(int16_t x, int16_t y) const;
  drm_mode_rect ToPhysicalDamage(const render::Rect& area) const;

  int fd_ = -1;
  int rotation_ = 0;
  int front_ = 0;
  bool active_ = false;
  bool ok_ = false;
  bool use_flip_ = true;
  bool flip_confirmed_ = false;
  bool use_dirty_ = true;
  uint32_t connector_id_ = 0;
  uint32_t fourcc_ = 0;
  uint32_t damage_plane_id_ = 0;
  std::array<uint32_t, 2> damage_props_{};
  drm_mode_modeinfo mode_{};
  drm_mode_crtc original_{};
  std::array<Buffer, 2> buffers_{};
  render::DisplayCaps caps_{};
  render::OwnedSurface surface_;
  std::array<render::Rect, render::DirtyResult::kMaxCapacity> dirty_{};
  std::size_t dirty_count_ = 0;
  render::Rect frame_damage_{};
  Clock::duration present_time_{};
};

}
