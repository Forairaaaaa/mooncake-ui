#pragma once

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/core/id.h"
#include "mooncake_ui/kit/number_flow.h"
#include "mooncake_ui/kit/roller.h"
#include "mooncake_ui/render/allocator.h"

namespace mcui::kit {

class KitStateStore {
 public:
  explicit KitStateStore(render::IAllocator* allocator = nullptr);
  ~KitStateStore();
  KitStateStore(const KitStateStore&) = delete;
  KitStateStore& operator=(const KitStateStore&) = delete;
  KitStateStore(KitStateStore&& other) noexcept;
  KitStateStore& operator=(KitStateStore&& other) noexcept;

  void Clear();
  void BeginFrame(uint32_t frame_index);
  void PruneStale(uint32_t max_idle_frames = 1);

  RollerState* GetOrCreateRoller(core::WidgetId id);
  RollerState* FindRoller(core::WidgetId id);
  const RollerState* FindRoller(core::WidgetId id) const;

  NumberFlowState* GetOrCreateNumberFlow(core::WidgetId id);
  NumberFlowState* FindNumberFlow(core::WidgetId id);
  const NumberFlowState* FindNumberFlow(core::WidgetId id) const;

  bool HasActiveAnimations() const;
  std::size_t Count() const;

 private:
  enum class Kind : uint8_t { kRoller = 1, kNumberFlow = 2 };
  struct Entry {
    core::WidgetId id = core::kInvalidWidgetId;
    Kind kind = Kind::kRoller;
    uint32_t last_frame = 0;
    void* state = nullptr;
  };

  void* AllocBytes(std::size_t bytes, std::size_t alignment);
  void FreeBytes(void* ptr, std::size_t bytes, std::size_t alignment);
  void DestroyState(Kind kind, void* state);
  void* GetOrCreate(core::WidgetId id, Kind kind);
  Entry* FindEntry(core::WidgetId id);
  const Entry* FindEntry(core::WidgetId id) const;
  bool EnsureCapacity(std::size_t required);

  render::IAllocator* allocator_ = nullptr;
  Entry* entries_ = nullptr;
  std::size_t count_ = 0;
  std::size_t capacity_ = 0;
  uint32_t current_frame_ = 0;
};

}
