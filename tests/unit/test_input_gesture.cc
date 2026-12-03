#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>

#include "mooncake_ui/core/gesture.h"
#include "mooncake_ui/core/input.h"
#include "mooncake_ui/render/types.h"

namespace {

using namespace mcui::core;

#define CHECK(...)                                                              \
  do {                                                                          \
    if (!(__VA_ARGS__)) {                                                       \
      std::cerr << __func__ << ':' << __LINE__ << ": " << #__VA_ARGS__ << '\n'; \
      return false;                                                             \
    }                                                                           \
  } while (false)

using mcui::render::Point;

bool TapAndNonPointerEvents() {
  GestureRecognizer recognizer({120, 120});
  GestureEvent output[2]{};
  CHECK(recognizer.ProcessPointer({InputEventType::kPointerUp, 0, {4, 5}}, output, 2) == 0);
  CHECK(recognizer.ProcessPointer({InputEventType::kPointerDown, 100, {40, 50}}, output, 2) == 0);
  CHECK(recognizer.IsPointerDown());
  CHECK(recognizer.ProcessPointer({.type = InputEventType::kKeyDown, .key = KeyCode::kSelect},
                                  output, 2) == 0);
  CHECK(recognizer.ProcessPointer({InputEventType::kPointerMove, 110, {47, 43}}, output, 2) == 0);
  CHECK(!recognizer.IsDragging());
  CHECK(recognizer.ProcessPointer({InputEventType::kPointerUp, 120, {46, 45}}, output, 2) == 1);
  CHECK(output[0].type == GestureType::kTap && output[0].elapsed_ms == 20);
  CHECK(output[0].start_pos.x == 40 && output[0].pos.y == 45);
  CHECK(!recognizer.IsPointerDown() && !recognizer.IsDragging());
  return true;
}

bool TapRequiresReleaseWithinDragThreshold() {
  GestureRecognizer recognizer({120, 120}, {.drag_threshold_px = 8});
  constexpr InputEvent kDown{InputEventType::kPointerDown, 100, {20, 20}};
  GestureEvent output[2]{};
  CHECK(recognizer.ProcessPointer(kDown, output, 2) == 0);
  CHECK(recognizer.ProcessPointer({InputEventType::kPointerUp, 120, {80, 80}}, output, 2) == 0);
  CHECK(!recognizer.IsPointerDown() && !recognizer.IsDragging());

  CHECK(recognizer.ProcessPointer(kDown, output, 2) == 0);
  CHECK(recognizer.ProcessPointer({InputEventType::kPointerUp, 120, {20, 12}}, output, 2) == 0);
  CHECK(!recognizer.IsPointerDown());

  CHECK(recognizer.ProcessPointer(kDown, output, 2) == 0);
  CHECK(recognizer.ProcessPointer({InputEventType::kPointerUp, 120, {27, 20}}, output, 2) == 1);
  CHECK(output[0].type == GestureType::kTap);
  return true;
}

bool NonpositiveDragThresholdRejectsStationaryTap() {
  constexpr InputEvent kDown{InputEventType::kPointerDown, 100, {20, 20}};
  constexpr InputEvent kUp{InputEventType::kPointerUp, 120, kDown.pos};
  GestureEvent output;
  GestureRecognizer zero_threshold({120, 120}, {.drag_threshold_px = 0});
  CHECK(zero_threshold.ProcessPointer(kDown, &output, 1) == 0);
  CHECK(zero_threshold.ProcessPointer(kUp, &output, 1) == 0);

  GestureRecognizer negative_threshold({120, 120}, {.drag_threshold_px = -1});
  CHECK(negative_threshold.ProcessPointer(kDown, &output, 1) == 0);
  CHECK(negative_threshold.ProcessPointer(kUp, &output, 1) == 0);
  return true;
}

bool DragThresholdAndTruncation() {
  GestureRecognizer recognizer({120, 120});
  GestureEvent output[2]{};
  recognizer.ProcessPointer({InputEventType::kPointerDown, 10, {50, 40}}, nullptr, 2);
  recognizer.ProcessPointer({InputEventType::kPointerMove, 11, {54, 43}}, nullptr, 2);
  CHECK(recognizer.ProcessPointer({InputEventType::kPointerMove, 12, {58, 46}}, output, 2) == 2);
  CHECK(output[0].type == GestureType::kDragStart && output[0].delta.x == 8);
  CHECK(output[1].type == GestureType::kDragMove && output[1].delta.x == 4 &&
        output[1].delta.y == 3);
  CHECK(recognizer.IsDragging() && recognizer.Tick(900, output, 2) == 0);

  output[1].type = GestureType::kNone;
  CHECK(recognizer.ProcessPointer({InputEventType::kPointerMove, 13, {59, 45}}, output, 1) == 1);
  CHECK(output[0].delta.x == 1 && output[0].delta.y == -1 && output[1].type == GestureType::kNone);
  CHECK(recognizer.ProcessPointer({InputEventType::kPointerUp, 500, {93, 45}}, output, 2) == 1);
  CHECK(output[0].type == GestureType::kDragEnd && !recognizer.IsDragging());

  recognizer.ProcessPointer({InputEventType::kPointerDown, 0, {-32768, 0}}, nullptr, 0);
  CHECK(recognizer.ProcessPointer({InputEventType::kPointerMove, 1, {32767, 0}}, output, 1) == 1);
  CHECK(output[0].delta.x == std::numeric_limits<int16_t>::max());
  CHECK(recognizer.ProcessPointer({InputEventType::kPointerUp, 2, {32767, 0}}, output, 0) == 0);
  CHECK(!recognizer.IsPointerDown());
  return true;
}

bool LongPressWithTimeAndCapacityLimits() {
  GestureRecognizer recognizer({120, 120});
  GestureEvent output[2]{};
  recognizer.ProcessPointer({InputEventType::kPointerDown, 100, {50, 50}}, output, 2);
  CHECK(recognizer.Tick(50, output, 2) == 1 && output[0].elapsed_ms == 0);
  CHECK(recognizer.Tick(400, output, 2) == 1);
  CHECK(output[0].type == GestureType::kLongPressProgress && output[0].progress == 0.5f);
  CHECK(recognizer.Tick(700, output, 2) == 2);
  CHECK(output[0].progress == 1.0f && output[1].type == GestureType::kLongPress);
  CHECK(recognizer.Tick(5000, output, 2) == 0);
  CHECK(recognizer.ProcessPointer({InputEventType::kPointerMove, 710, {70, 50}}, output, 2) == 0);
  CHECK(recognizer.ProcessPointer({InputEventType::kPointerUp, 750, {70, 50}}, output, 2) == 0);

  recognizer.ProcessPointer({InputEventType::kPointerDown, 0, {50, 50}}, output, 2);
  CHECK(recognizer.Tick(5000, nullptr, 2) == 0 && recognizer.Tick(5001, output, 2) == 0);
  CHECK(recognizer.ProcessPointer({InputEventType::kPointerUp, 5002, {50, 50}}, output, 2) == 0);

  GestureRecognizer no_hold({120, 120}, {.long_press_ms = 0});
  no_hold.ProcessPointer({InputEventType::kPointerDown, 0, {}}, output, 2);
  CHECK(no_hold.Tick(5000, output, 2) == 0);
  no_hold.Reset();
  CHECK(!no_hold.IsPointerDown());
  return true;
}

bool SingleSlotLongPress() {
  GestureRecognizer recognizer({120, 120});
  GestureEvent output;
  CHECK(recognizer.ProcessPointer({InputEventType::kPointerDown, 100, {50, 40}}, &output, 1) == 0);
  CHECK(recognizer.Tick(99, &output, 1) == 1);
  CHECK(output.type == GestureType::kLongPressProgress && output.elapsed_ms == 0 &&
        output.progress == 0.0f);
  CHECK(recognizer.ProcessPointer({InputEventType::kPointerMove, 300, {54, 43}}, &output, 1) == 0);
  CHECK(recognizer.Tick(699, &output, 1) == 1);
  CHECK(output.type == GestureType::kLongPressProgress && output.elapsed_ms == 599 &&
        output.progress > 0.0f && output.progress < 1.0f);
  CHECK(recognizer.Tick(700, &output, 1) == 1);
  CHECK(output.type == GestureType::kLongPress && output.progress == 1.0f &&
        output.elapsed_ms == 600);
  CHECK(output.start_pos.x == 50 && output.start_pos.y == 40 && output.pos.x == 54 &&
        output.pos.y == 43);
  CHECK(recognizer.Tick(701, &output, 1) == 0);
  CHECK(recognizer.ProcessPointer({InputEventType::kPointerUp, 702, {54, 43}}, &output, 1) == 0);

  recognizer.ProcessPointer({InputEventType::kPointerDown, 0xffffff00u, {50, 40}}, &output, 1);
  CHECK(recognizer.Tick(0x157u, &output, 1) == 1);
  CHECK(output.type == GestureType::kLongPressProgress && output.elapsed_ms == 599);
  CHECK(recognizer.Tick(0x158u, &output, 1) == 1);
  CHECK(output.type == GestureType::kLongPress && output.progress == 1.0f &&
        output.elapsed_ms == 600);

  recognizer.ProcessPointer({InputEventType::kPointerDown, 100, {50, 40}}, &output, 1);
  output.type = GestureType::kNone;
  CHECK(recognizer.Tick(700, &output, 0) == 0 && output.type == GestureType::kNone);
  CHECK(recognizer.Tick(701, &output, 1) == 0);
  CHECK(recognizer.ProcessPointer({InputEventType::kPointerUp, 702, {50, 40}}, &output, 1) == 0);
  return true;
}

bool SwipeAndAllEdges() {
  struct Case {
    Point from;
    Point to;
    SwipeDirection direction;
    GestureType gesture;
  };
  constexpr Case kCases[]{
      {{40, 40}, {80, 80}, SwipeDirection::kRight, GestureType::kSwipe},
      {{100, 50}, {64, 50}, SwipeDirection::kLeft, GestureType::kEdgeSwipe},
      {{19, 50}, {55, 50}, SwipeDirection::kRight, GestureType::kEdgeSwipe},
      {{50, 100}, {50, 64}, SwipeDirection::kUp, GestureType::kEdgeSwipe},
      {{50, 19}, {50, 55}, SwipeDirection::kDown, GestureType::kEdgeSwipe},
      {{20, 50}, {56, 50}, SwipeDirection::kRight, GestureType::kSwipe},
  };
  GestureRecognizer recognizer({120, 120});
  GestureEvent output[2]{};
  for (const auto& test : kCases) {
    recognizer.ProcessPointer({InputEventType::kPointerDown, 10, test.from}, output, 2);
    CHECK(recognizer.ProcessPointer({InputEventType::kPointerMove, 25, test.to}, output, 2) == 2);
    CHECK(recognizer.ProcessPointer({InputEventType::kPointerUp, 360, test.to}, output, 2) == 2);
    CHECK(output[0].type == GestureType::kDragEnd);
    CHECK(output[1].type == test.gesture && output[1].direction == test.direction);
  }
  return true;
}

bool LongPressAcrossClockWrap() {
  GestureRecognizer recognizer({120, 120});
  GestureEvent output[2]{};
  recognizer.ProcessPointer({InputEventType::kPointerDown, 0xffffff00u, {50, 50}}, output, 2);
  CHECK(recognizer.Tick(0xfffffeffu, output, 2) == 1 && output[0].elapsed_ms == 0);
  CHECK(recognizer.Tick(0x157u, output, 2) == 1 && output[0].elapsed_ms == 599);
  CHECK(recognizer.Tick(0x200u, output, 2) == 2);
  CHECK(output[0].type == GestureType::kLongPressProgress && output[0].progress == 1.0f);
  CHECK(output[1].type == GestureType::kLongPress && output[1].elapsed_ms == 768);
  return true;
}
}

bool RunTests() {
  return TapAndNonPointerEvents() && TapRequiresReleaseWithinDragThreshold() &&
         NonpositiveDragThresholdRejectsStationaryTap() && DragThresholdAndTruncation() &&
         LongPressWithTimeAndCapacityLimits() && SingleSlotLongPress() &&
         LongPressAcrossClockWrap() && SwipeAndAllEdges();
}
