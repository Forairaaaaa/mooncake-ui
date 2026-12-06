#pragma once

#include <cstdint>

#include "mooncake_ui/core/input.h"
#include "mooncake_ui/render/allocator.h"
#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/display_backend.h"

namespace mcui::examples {

struct ExampleHostContext {
  mcui::render::DisplayCaps caps{};
  mcui::render::IAllocator* allocator = nullptr;
};

struct ExampleFrameReport {
  mcui::render::FrameStats stats{};
  uint32_t render_us = 0;
  uint32_t present_us = 0;
  uint32_t frame_us = 0;
};

class IExampleApp {
 public:
  virtual ~IExampleApp() = default;
  virtual const char* Name() const = 0;
  virtual bool Init(const ExampleHostContext& host) = 0;
  virtual bool Resize(const ExampleHostContext& host) {
    Shutdown();
    return Init(host);
  }
  virtual void Update(uint32_t dt_ms, uint32_t now_ms) = 0;
  virtual void Render(mcui::render::Canvas& canvas) = 0;
  virtual void OnInput(const mcui::core::InputEvent& event) { (void)event; }
  virtual void OnFrameComplete(const ExampleFrameReport& report) { (void)report; }
  virtual bool NeedsRedraw() const { return true; }
  virtual void Shutdown() {}
};

#ifndef MCUI_EXAMPLE_ENTRY_FN
#define MCUI_EXAMPLE_ENTRY_FN GetExampleApp
#endif

IExampleApp& GetExampleApp();

}
