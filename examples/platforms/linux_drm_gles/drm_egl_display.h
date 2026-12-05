#pragma once

#include <cstdint>
#include <memory>

namespace mcui::examples {

class DrmEglDisplay {
 public:
  DrmEglDisplay();
  ~DrmEglDisplay();
  DrmEglDisplay(const DrmEglDisplay&) = delete;
  DrmEglDisplay& operator=(const DrmEglDisplay&) = delete;

  bool Init(const char* path);
  bool Present();
  int16_t width() const;
  int16_t height() const;
  static void* LoadProc(const char* name, void* user_data);

 private:
  struct State;
  std::unique_ptr<State> state_;
};

}
