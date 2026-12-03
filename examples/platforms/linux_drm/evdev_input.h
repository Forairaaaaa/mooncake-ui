#pragma once

#include <cstdint>
#include <vector>

namespace mcui::examples {

class IExampleApp;

class EvdevInput {
 public:
  struct PollResult {
    bool changed = false;
    bool quit = false;
  };

  EvdevInput(const char* path, int16_t width, int16_t height, int rotation);
  ~EvdevInput();

  EvdevInput(const EvdevInput&) = delete;
  EvdevInput& operator=(const EvdevInput&) = delete;

  PollResult Poll(IExampleApp& app, uint32_t now_ms);

 private:
  struct Device;

  bool AddDevice(const char* path);

  int physical_width_;
  int physical_height_;
  int rotation_;
  std::vector<Device> devices_;
};

}
