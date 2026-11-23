#pragma once

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/render/draw_cmd.h"

namespace mcui::render {

enum class PushStatus : uint8_t {
  kOk,
  kFull,
  kDuplicateId,
};

class DisplayList {
 public:
  DisplayList() = default;
  DisplayList(DrawCmd* storage, std::size_t capacity);

  void Clear();
  bool Push(const DrawCmd& cmd);
  PushStatus TryPush(const DrawCmd& cmd);
  std::size_t Count() const;
  std::size_t Capacity() const;
  const DrawCmd* Data() const;
  DrawCmd* MutableData();
  const DrawCmd* FindById(uint32_t id) const;
  int32_t FindIndexById(uint32_t id) const;

 private:
  friend class Canvas;
  friend class Compositor;

  void Append(const DrawCmd* commands, std::size_t count);
  bool CopyFrom(const DisplayList& source);

  DrawCmd* storage_ = nullptr;
  std::size_t capacity_ = 0;
  std::size_t count_ = 0;
};

}
