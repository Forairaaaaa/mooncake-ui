#pragma once

#include "mooncake_ui/core/hit_test.h"
#include "mooncake_ui/core/id.h"
#include "mooncake_ui/core/input.h"

namespace mcui::core {

class FocusManager {
 public:
  WidgetId Focused() const;
  bool SetFocus(WidgetId id, const HitRegistry& registry);
  void ClearFocus();
  WidgetId Sync(const HitRegistry& registry);
  WidgetId MoveNext(const HitRegistry& registry);
  WidgetId MovePrev(const HitRegistry& registry);
  WidgetId HandleNavigation(const InputEvent& event, const HitRegistry& registry);

 private:
  WidgetId MoveBy(int steps, const HitRegistry& registry);

  WidgetId focused_ = kInvalidWidgetId;
};

}
