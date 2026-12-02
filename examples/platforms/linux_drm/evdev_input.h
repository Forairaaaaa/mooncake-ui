#pragma once

#include <cstdint>

#include <linux/input.h>

#include "mooncake_ui/render/types.h"

namespace mcui::examples {

class IExampleApp;

class EvdevInput {
 public:
  EvdevInput() = default;
  ~EvdevInput();
  EvdevInput(const EvdevInput&) = delete;
  EvdevInput& operator=(const EvdevInput&) = delete;

  bool Open(const char* path, render::DisplayCaps caps);
  bool Read(IExampleApp& app, uint32_t now_ms, bool& changed);
  int fd() const { return fd_; }

 private:
  void Handle(const input_event& event, IExampleApp& app, uint32_t now_ms, bool& changed);
  void FlushPointer(IExampleApp& app, uint32_t now_ms, bool& changed);

  int fd_ = -1;
  render::DisplayCaps caps_{};
  input_absinfo abs_x_{};
  input_absinfo abs_y_{};
  bool monotonic_timestamps_ = false;
  bool absolute_ = false;
  render::Point pos_{};
  render::Point sent_pos_{};
  bool down_ = false;
  bool sent_down_ = false;
};

}
