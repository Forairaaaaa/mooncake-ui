#include "mooncake_ui/kit/state_store.h"

#include <cstdlib>
#include <limits>
#include <new>
#include <utility>

namespace mcui::kit {

KitStateStore::KitStateStore(render::IAllocator* allocator) : allocator_(allocator) {
  static_assert(alignof(Entry) <= alignof(std::max_align_t));
  static_assert(alignof(RollerState) <= alignof(std::max_align_t));
  static_assert(alignof(NumberFlowState) <= alignof(std::max_align_t));
}

KitStateStore::~KitStateStore() { Clear(); }

KitStateStore::KitStateStore(KitStateStore&& other) noexcept { *this = std::move(other); }

KitStateStore& KitStateStore::operator=(KitStateStore&& other) noexcept {
  if (this != &other) {
    Clear();
    allocator_ = std::exchange(other.allocator_, nullptr);
    entries_ = std::exchange(other.entries_, nullptr);
    count_ = std::exchange(other.count_, 0);
    capacity_ = std::exchange(other.capacity_, 0);
    current_frame_ = std::exchange(other.current_frame_, 0);
  }
  return *this;
}

void KitStateStore::Clear() {
  for (std::size_t i = 0; i < count_; ++i) {
    DestroyState(entries_[i].kind, entries_[i].state);
  }
  FreeBytes(entries_, capacity_ * sizeof(Entry), alignof(Entry));
  entries_ = nullptr;
  count_ = 0;
  capacity_ = 0;
}

void KitStateStore::BeginFrame(uint32_t frame_index) { current_frame_ = frame_index; }

void KitStateStore::PruneStale(uint32_t max_idle_frames) {
  if (max_idle_frames == std::numeric_limits<uint32_t>::max()) {
    return;
  }
  for (std::size_t i = 0; i < count_;) {
    auto& entry = entries_[i];
    if (static_cast<uint32_t>(current_frame_ - entry.last_frame) <= max_idle_frames) {
      ++i;
      continue;
    }
    DestroyState(entry.kind, entry.state);
    entry = entries_[--count_];
  }
}

RollerState* KitStateStore::GetOrCreateRoller(core::WidgetId id) {
  return static_cast<RollerState*>(GetOrCreate(id, Kind::kRoller));
}

RollerState* KitStateStore::FindRoller(core::WidgetId id) {
  return const_cast<RollerState*>(std::as_const(*this).FindRoller(id));
}

const RollerState* KitStateStore::FindRoller(core::WidgetId id) const {
  const auto* entry = FindEntry(id);
  return entry != nullptr && entry->kind == Kind::kRoller
             ? static_cast<const RollerState*>(entry->state)
             : nullptr;
}

NumberFlowState* KitStateStore::GetOrCreateNumberFlow(core::WidgetId id) {
  return static_cast<NumberFlowState*>(GetOrCreate(id, Kind::kNumberFlow));
}

NumberFlowState* KitStateStore::FindNumberFlow(core::WidgetId id) {
  return const_cast<NumberFlowState*>(std::as_const(*this).FindNumberFlow(id));
}

const NumberFlowState* KitStateStore::FindNumberFlow(core::WidgetId id) const {
  const auto* entry = FindEntry(id);
  return entry != nullptr && entry->kind == Kind::kNumberFlow
             ? static_cast<const NumberFlowState*>(entry->state)
             : nullptr;
}

bool KitStateStore::HasActiveAnimations() const {
  for (std::size_t i = 0; i < count_; ++i) {
    const auto& entry = entries_[i];
    if (entry.kind == Kind::kRoller
            ? static_cast<const RollerState*>(entry.state)->IsActive()
            : static_cast<const NumberFlowState*>(entry.state)->IsActive()) {
      return true;
    }
  }
  return false;
}

std::size_t KitStateStore::Count() const { return count_; }

void* KitStateStore::AllocBytes(std::size_t bytes, std::size_t alignment) {
  return allocator_ == nullptr
             ? std::malloc(bytes)
             : allocator_->Allocate({bytes, alignment, render::MemoryDomain::kDefault});
}

void KitStateStore::FreeBytes(void* ptr, std::size_t bytes, std::size_t alignment) {
  if (ptr == nullptr) {
    return;
  }
  if (allocator_ == nullptr) {
    std::free(ptr);
  } else {
    allocator_->Deallocate(ptr, {bytes, alignment, render::MemoryDomain::kDefault});
  }
}

void KitStateStore::DestroyState(Kind kind, void* state) {
  if (kind == Kind::kRoller) {
    static_cast<RollerState*>(state)->~RollerState();
    FreeBytes(state, sizeof(RollerState), alignof(RollerState));
  } else {
    static_cast<NumberFlowState*>(state)->~NumberFlowState();
    FreeBytes(state, sizeof(NumberFlowState), alignof(NumberFlowState));
  }
}

void* KitStateStore::GetOrCreate(core::WidgetId id, Kind kind) {
  if (id == core::kInvalidWidgetId) {
    return nullptr;
  }
  auto* entry = FindEntry(id);
  if (entry != nullptr && entry->kind == kind) {
    entry->last_frame = current_frame_;
    return entry->state;
  }
  const bool roller = kind == Kind::kRoller;
  void* state = roller ? AllocBytes(sizeof(RollerState), alignof(RollerState))
                       : AllocBytes(sizeof(NumberFlowState), alignof(NumberFlowState));
  if (state == nullptr) {
    return nullptr;
  }
  if (roller) {
    new (state) RollerState{};
  } else {
    new (state) NumberFlowState{};
  }
  if (entry != nullptr) {
    const auto previous = *entry;
    *entry = {id, kind, current_frame_, state};
    DestroyState(previous.kind, previous.state);
  } else {
    std::size_t required;
    if (!render::CheckedAddSize(count_, 1, required) || !EnsureCapacity(required)) {
      DestroyState(kind, state);
      return nullptr;
    }
    new (&entries_[count_++]) Entry{id, kind, current_frame_, state};
  }
  return state;
}

KitStateStore::Entry* KitStateStore::FindEntry(core::WidgetId id) {
  return const_cast<Entry*>(std::as_const(*this).FindEntry(id));
}

const KitStateStore::Entry* KitStateStore::FindEntry(core::WidgetId id) const {
  for (std::size_t i = 0; i < count_; ++i) {
    if (entries_[i].id == id) {
      return &entries_[i];
    }
  }
  return nullptr;
}

bool KitStateStore::EnsureCapacity(std::size_t required) {
  if (required <= capacity_) {
    return true;
  }
  std::size_t capacity = 4;
  std::size_t bytes;
  if (capacity_ != 0 && !render::CheckedAddSize(capacity_, capacity_, capacity)) {
    return false;
  }
  if (capacity < required || !render::CheckedMulSize(capacity, sizeof(Entry), bytes)) {
    return false;
  }
  auto* entries = static_cast<Entry*>(AllocBytes(bytes, alignof(Entry)));
  if (entries == nullptr) {
    return false;
  }
  for (std::size_t i = 0; i < count_; ++i) {
    new (&entries[i]) Entry(entries_[i]);
  }
  FreeBytes(entries_, capacity_ * sizeof(Entry), alignof(Entry));
  entries_ = entries;
  capacity_ = capacity;
  return true;
}

}
