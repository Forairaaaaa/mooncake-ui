#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>

#include "gl_api.h"
#include "mooncake_ui/render/display_list.h"

namespace mcui::backend {

struct GlesConfig {
  GlProfile profile = GlProfile::kGles300;
  std::size_t max_cached_textures = 64;
  std::size_t max_fallback_textures = 64;
  uint8_t max_blur_levels = 4;
};

struct GlesFrameTarget {
  GlUint framebuffer = 0;
  int16_t width = 0;
  int16_t height = 0;
  render::Color clear_color = render::Color::FromHex(0x000000, 255);
  bool clear = true;
  bool round_mask = false;
};

struct GlesFrameStats {
  render::RenderStatus status = render::RenderStatus::kOk;
  uint32_t commands_processed = 0;
  uint32_t native_draw_calls = 0;
  uint32_t fallback_draw_calls = 0;
  uint32_t gpu_blur_passes = 0;
  uint32_t texture_uploads = 0;
  uint32_t texture_cache_hits = 0;
};

class GlesRenderer {
 public:
  GlesRenderer();
  ~GlesRenderer();
  GlesRenderer(const GlesRenderer&) = delete;
  GlesRenderer& operator=(const GlesRenderer&) = delete;

  render::RenderStatus Init(const GlApi& api, const GlesConfig& config = {});
  // Shutdown, destruction, cache invalidation, and reinitialization require the owning GL context
  // to be current.
  void Shutdown();
  bool Initialized() const;

  void InvalidateTextureCache();
  // With the owning context current, a valid target size, and desktop user clip distances
  // disabled, replay owns raster and unpack state. On all exits it binds the target FBO and
  // viewport, unbinds program, VAO, array buffer and textures/samplers on units 0–3, selects
  // unit 0, and disables scissor and blending.
  GlesFrameStats RenderDisplayList(const render::DisplayList& list, const GlesFrameTarget& target);

  const char* LastError() const;

 private:
  struct State;
  std::unique_ptr<State> state_;
  char error_[1024]{};
};

}
