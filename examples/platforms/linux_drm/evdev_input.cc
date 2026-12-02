#include "evdev_input.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <ctime>

#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "common/example_app.h"

namespace mcui::examples {
namespace {

int16_t ClampPosition(int64_t value, int16_t extent) {
  return static_cast<int16_t>(std::clamp<int64_t>(value, 0, extent - 1));
}

int16_t ScalePosition(const input_absinfo& axis, int16_t extent) {
  const auto offset = int64_t{axis.value} - axis.minimum;
  const auto range = int64_t{axis.maximum} - axis.minimum;
  return ClampPosition(offset * (extent - 1) / range, extent);
}

core::KeyCode TranslateKey(uint16_t code) {
  switch (code) {
    case KEY_UP:
      return core::KeyCode::kUp;
    case KEY_DOWN:
      return core::KeyCode::kDown;
    case KEY_LEFT:
      return core::KeyCode::kLeft;
    case KEY_RIGHT:
      return core::KeyCode::kRight;
    case KEY_ENTER:
    case KEY_KPENTER:
    case KEY_SPACE:
      return core::KeyCode::kSelect;
    case KEY_ESC:
      return core::KeyCode::kBack;
    default:
      return core::KeyCode::kNone;
  }
}

}

EvdevInput::~EvdevInput() {
  if (fd_ >= 0) {
    close(fd_);
  }
}

bool EvdevInput::Open(const char* path, render::DisplayCaps caps) {
  if (path == nullptr) {
    return true;
  }
  fd_ = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
  if (fd_ < 0) {
    std::perror(path);
    return false;
  }
  int version = 0;
  if (ioctl(fd_, EVIOCGVERSION, &version) < 0) {
    std::fprintf(stderr, "%s is not an evdev input device.\n", path);
    return false;
  }
  caps_ = caps;
  int clock_id = CLOCK_MONOTONIC;
  monotonic_timestamps_ = ioctl(fd_, EVIOCSCLOCKID, &clock_id) == 0;
  absolute_ = ioctl(fd_, EVIOCGABS(ABS_X), &abs_x_) == 0 &&
              ioctl(fd_, EVIOCGABS(ABS_Y), &abs_y_) == 0 &&
              abs_x_.maximum > abs_x_.minimum && abs_y_.maximum > abs_y_.minimum;
  pos_ = absolute_ ? render::Point{ScalePosition(abs_x_, caps.width),
                                  ScalePosition(abs_y_, caps.height)}
                   : render::Point{static_cast<int16_t>(caps.width / 2),
                                   static_cast<int16_t>(caps.height / 2)};
  sent_pos_ = pos_;
  return true;
}

bool EvdevInput::Read(IExampleApp& app, uint32_t now_ms, bool& changed) {
  std::array<input_event, 32> events;
  for (int batch = 0; batch < 8; ++batch) {
    const auto count = read(fd_, events.data(), sizeof(events));
    if (count < 0 && (errno == EAGAIN || errno == EINTR)) {
      return true;
    }
    if (count <= 0 || count % sizeof(input_event) != 0) {
      std::fputs("Could not read from the evdev input device.\n", stderr);
      return false;
    }
    for (std::size_t i = 0; i < static_cast<std::size_t>(count) / sizeof(input_event); ++i) {
      const auto& event = events[i];
      if (event.type == EV_SYN && event.code == SYN_DROPPED) {
        std::fputs("The evdev queue overran. Restart to reset input state.\n", stderr);
        return false;
      }
      const uint32_t timestamp = monotonic_timestamps_
                                     ? static_cast<uint32_t>(event.input_event_sec) * 1000u +
                                           static_cast<uint32_t>(event.input_event_usec / 1000)
                                     : now_ms;
      Handle(event, app, timestamp, changed);
    }
  }
  return true;
}

void EvdevInput::Handle(const input_event& event, IExampleApp& app, uint32_t now_ms,
                        bool& changed) {
  if (event.type == EV_SYN && event.code == SYN_REPORT) {
    FlushPointer(app, now_ms, changed);
  } else if (absolute_ && event.type == EV_ABS) {
    if (event.code == ABS_X) {
      abs_x_.value = event.value;
      pos_.x = ScalePosition(abs_x_, caps_.width);
    } else if (event.code == ABS_Y) {
      abs_y_.value = event.value;
      pos_.y = ScalePosition(abs_y_, caps_.height);
    }
  } else if (!absolute_ && event.type == EV_REL) {
    if (event.code == REL_X) {
      pos_.x = ClampPosition(int64_t{pos_.x} + event.value, caps_.width);
    } else if (event.code == REL_Y) {
      pos_.y = ClampPosition(int64_t{pos_.y} + event.value, caps_.height);
    }
  } else if (event.type == EV_KEY && (event.value == 0 || event.value == 1)) {
    if (event.code == (absolute_ ? BTN_TOUCH : BTN_LEFT)) {
      down_ = event.value != 0;
    } else {
      const auto key = TranslateKey(event.code);
      if (key != core::KeyCode::kNone) {
        const auto type = event.value == 0 ? core::InputEventType::kKeyUp
                                           : core::InputEventType::kKeyDown;
        app.OnInput({.type = type, .timestamp_ms = now_ms, .key = key});
        changed = true;
      }
    }
  }
}

void EvdevInput::FlushPointer(IExampleApp& app, uint32_t now_ms, bool& changed) {
  using core::InputEventType;
  if (down_ != sent_down_) {
    const auto type = down_ ? InputEventType::kPointerDown : InputEventType::kPointerUp;
    app.OnInput({.type = type, .timestamp_ms = now_ms, .pos = pos_});
    changed = true;
  } else if ((down_ || !absolute_) && (pos_.x != sent_pos_.x || pos_.y != sent_pos_.y)) {
    app.OnInput({.type = InputEventType::kPointerMove, .timestamp_ms = now_ms, .pos = pos_});
    changed = true;
  }
  sent_down_ = down_;
  sent_pos_ = pos_;
}

}
