#include "mooncake_ui/core/focus.h"

#include <cstddef>

namespace mcui::core {
namespace {

bool IsFocusable(const HitEntry& entry) { return entry.enabled && entry.focusable; }

}

WidgetId FocusManager::Focused() const { return focused_; }

bool FocusManager::SetFocus(WidgetId id, const HitRegistry& registry) {
  const HitEntry* entry = registry.FindById(id);
  if (entry == nullptr || !IsFocusable(*entry)) {
    return false;
  }
  focused_ = id;
  return true;
}

void FocusManager::ClearFocus() { focused_ = kInvalidWidgetId; }

WidgetId FocusManager::Sync(const HitRegistry& registry) {
  if (!SetFocus(focused_, registry)) {
    ClearFocus();
  }
  return focused_;
}

WidgetId FocusManager::MoveNext(const HitRegistry& registry) { return MoveBy(1, registry); }

WidgetId FocusManager::MovePrev(const HitRegistry& registry) { return MoveBy(-1, registry); }

WidgetId FocusManager::HandleNavigation(const InputEvent& event, const HitRegistry& registry) {
  if (event.type == InputEventType::kKeyDown) {
    switch (event.key) {
      case KeyCode::kRight:
      case KeyCode::kDown:
        return MoveNext(registry);
      case KeyCode::kLeft:
      case KeyCode::kUp:
        return MovePrev(registry);
      default:
        break;
    }
  }
  if (event.type == InputEventType::kEncoderDelta && event.encoder_delta != 0) {
    return MoveBy(event.encoder_delta, registry);
  }
  return Sync(registry);
}

WidgetId FocusManager::MoveBy(int steps, const HitRegistry& registry) {
  const HitEntry* entries = registry.Data();
  const std::size_t count = registry.Count();
  std::size_t focusable_count = 0;
  std::size_t current = count;
  for (std::size_t i = 0; i < count; ++i) {
    if (IsFocusable(entries[i])) {
      if (entries[i].id == focused_) {
        current = focusable_count;
      }
      ++focusable_count;
    }
  }
  ClearFocus();
  if (focusable_count == 0) {
    return focused_;
  }

  std::size_t target = 0;
  if (steps > 0) {
    const std::size_t advance = static_cast<std::size_t>(steps) % focusable_count;
    target = current == count ? (static_cast<std::size_t>(steps) - 1) % focusable_count
                              : (current + advance) % focusable_count;
  } else {
    const std::size_t retreat = static_cast<std::size_t>(-steps) % focusable_count;
    const std::size_t from = current == count ? 0 : current;
    target = (from + focusable_count - retreat) % focusable_count;
  }

  for (std::size_t i = 0; i < count; ++i) {
    if (IsFocusable(entries[i]) && target-- == 0) {
      focused_ = entries[i].id;
      break;
    }
  }
  return focused_;
}

}
