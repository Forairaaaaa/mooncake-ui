#include "evdev_input.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <limits>
#include <string_view>
#include <utility>

#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "common/example_app.h"

namespace mcui::examples {
namespace {

using core::InputEvent;
using core::InputEventType;
using core::KeyCode;
using render::Point;

constexpr std::size_t kBitsPerWord = sizeof(unsigned long) * CHAR_BIT;
constexpr std::size_t kMaxMtSlots = 1024;

template <std::size_t Bits>
using BitMask = std::array<unsigned long, (Bits + kBitsPerWord - 1) / kBitsPerWord>;

template <std::size_t Words>
bool HasBit(const std::array<unsigned long, Words>& bits, unsigned code) {
  return (bits[code / kBitsPerWord] & (1UL << (code % kBitsPerWord))) != 0;
}

KeyCode TranslateKey(unsigned code) {
  switch (code) {
    case KEY_UP:
      return KeyCode::kUp;
    case KEY_DOWN:
      return KeyCode::kDown;
    case KEY_LEFT:
      return KeyCode::kLeft;
    case KEY_RIGHT:
      return KeyCode::kRight;
    case KEY_ENTER:
    case KEY_KPENTER:
    case KEY_SPACE:
    case KEY_OK:
    case KEY_SELECT:
      return KeyCode::kSelect;
    case KEY_ESC:
    case KEY_BACKSPACE:
    case KEY_BACK:
      return KeyCode::kBack;
    case KEY_MENU:
      return KeyCode::kMenu;
    default:
      return KeyCode::kNone;
  }
}

bool ReadAxis(int fd, unsigned code, input_absinfo& axis) {
  return ioctl(fd, EVIOCGABS(code), &axis) >= 0 && axis.maximum > axis.minimum;
}

int16_t ScaleAxis(int value, const input_absinfo& axis, int size) {
  const int64_t offset = int64_t{std::clamp(value, axis.minimum, axis.maximum)} - axis.minimum;
  return static_cast<int16_t>(offset * (size - 1) / (int64_t{axis.maximum} - axis.minimum));
}

enum class PointerKind { kNone, kRelative, kAbsolute, kMultiTouch, kMultiTouchSlots };

struct Contact {
  int tracking_id = -1;
  int x = 0;
  int y = 0;
};

}

struct EvdevInput::Device {
  int fd = -1;
  PointerKind pointer_kind = PointerKind::kNone;
  bool ctrl_left = false;
  bool ctrl_right = false;
  bool pressed = false;
  bool pointer_down = false;
  int mt_slot_minimum = 0;
  int64_t mt_slot = 0;
  int active_tracking_id = -1;
  std::vector<Contact> mt_slots;
  input_absinfo x_axis{};
  input_absinfo y_axis{};
  Point physical{};
  Point last_pos{};

  bool Configure(int width, int height) {
    BitMask<EV_CNT> ev{};
    if (ioctl(fd, EVIOCGBIT(0, sizeof(ev)), ev.data()) < 0) {
      return false;
    }
    const bool has_key = HasBit(ev, EV_KEY);
    const bool has_rel = HasBit(ev, EV_REL);
    const bool has_abs = HasBit(ev, EV_ABS);
    if (!has_key && !has_rel && !has_abs) {
      return false;
    }

    physical = {static_cast<int16_t>(width / 2), static_cast<int16_t>(height / 2)};
    if (has_abs && ReadAxis(fd, ABS_MT_POSITION_X, x_axis) &&
        ReadAxis(fd, ABS_MT_POSITION_Y, y_axis)) {
      pointer_kind = PointerKind::kMultiTouch;
      input_absinfo slot_axis{};
      if (ioctl(fd, EVIOCGABS(ABS_MT_SLOT), &slot_axis) == 0) {
        const int64_t count = int64_t{slot_axis.maximum} - slot_axis.minimum + 1;
        if (count <= 0 || count > static_cast<int64_t>(kMaxMtSlots)) {
          return false;
        }
        pointer_kind = PointerKind::kMultiTouchSlots;
        mt_slot_minimum = slot_axis.minimum;
        mt_slot = int64_t{slot_axis.value} - mt_slot_minimum;
        mt_slots.resize(static_cast<std::size_t>(count), {-1, x_axis.value, y_axis.value});
        ReadMtSlots(ABS_MT_POSITION_X, &Contact::x);
        ReadMtSlots(ABS_MT_POSITION_Y, &Contact::y);
        ReadMtSlots(ABS_MT_TRACKING_ID, &Contact::tracking_id);
      }
    } else if (has_abs && ReadAxis(fd, ABS_X, x_axis) && ReadAxis(fd, ABS_Y, y_axis)) {
      pointer_kind = PointerKind::kAbsolute;
      physical = {ScaleAxis(x_axis.value, x_axis, width), ScaleAxis(y_axis.value, y_axis, height)};
    } else if (has_rel) {
      BitMask<REL_CNT> rel{};
      if (ioctl(fd, EVIOCGBIT(EV_REL, sizeof(rel)), rel.data()) >= 0 &&
          (HasBit(rel, REL_X) || HasBit(rel, REL_Y))) {
        pointer_kind = PointerKind::kRelative;
      }
    }
    return true;
  }

  void ReadMtSlots(unsigned code, int Contact::*member) {
    std::array<int32_t, kMaxMtSlots + 1> values;
    values[0] = static_cast<int32_t>(code);
    if (ioctl(fd, EVIOCGMTSLOTS((mt_slots.size() + 1) * sizeof(int32_t)), values.data()) == 0) {
      for (std::size_t i = 0; i < mt_slots.size(); ++i) {
        mt_slots[i].*member = values[i + 1];
      }
    }
  }

  const Contact* ActiveContact() const {
    // InputEvent carries a single pointer. Keep its contact until that contact lifts.
    const Contact* first = nullptr;
    for (const auto& slot : mt_slots) {
      if (slot.tracking_id < 0) {
        continue;
      }
      if (slot.tracking_id == active_tracking_id) {
        return &slot;
      }
      if (first == nullptr) {
        first = &slot;
      }
    }
    return first;
  }

  Point ToLogical(const EvdevInput& owner) const {
    switch (owner.rotation_) {
      case 90:
        return {physical.y, static_cast<int16_t>(owner.physical_width_ - 1 - physical.x)};
      case 180:
        return {static_cast<int16_t>(owner.physical_width_ - 1 - physical.x),
                static_cast<int16_t>(owner.physical_height_ - 1 - physical.y)};
      case 270:
        return {static_cast<int16_t>(owner.physical_height_ - 1 - physical.y), physical.x};
      default:
        return physical;
    }
  }

  void Emit(IExampleApp& app, PollResult& res, InputEvent ev, uint32_t now_ms) {
    ev.timestamp_ms = now_ms;
    app.OnInput(ev);
    res.changed = true;
  }

  void SyncPointer(IExampleApp& app, const EvdevInput& owner, PollResult& res, uint32_t now_ms) {
    if (pointer_kind == PointerKind::kNone) {
      return;
    }
    bool down = pressed;
    int next_tracking_id = -1;
    if (pointer_kind == PointerKind::kMultiTouchSlots) {
      const Contact* contact = ActiveContact();
      down = contact != nullptr;
      if (contact != nullptr) {
        physical = {ScaleAxis(contact->x, x_axis, owner.physical_width_),
                    ScaleAxis(contact->y, y_axis, owner.physical_height_)};
        next_tracking_id = contact->tracking_id;
      }
    }
    const Point pos = ToLogical(owner);
    const bool released = pointer_down && (!down || next_tracking_id != active_tracking_id);
    if (released) {
      Emit(app, res, {.type = InputEventType::kPointerUp, .pos = down ? last_pos : pos}, now_ms);
      pointer_down = false;
    }
    if (down && !pointer_down) {
      Emit(app, res, {.type = InputEventType::kPointerDown, .pos = pos}, now_ms);
      pointer_down = true;
    } else if (!released && (pointer_down || pointer_kind == PointerKind::kRelative) &&
               (pos.x != last_pos.x || pos.y != last_pos.y)) {
      Emit(app, res, {.type = InputEventType::kPointerMove, .pos = pos}, now_ms);
    }
    active_tracking_id = next_tracking_id;
    last_pos = pos;
  }

  void HandleEvent(const input_event& ev, IExampleApp& app, const EvdevInput& owner,
                   PollResult& res, uint32_t now_ms) {
    if (ev.type == EV_KEY) {
      const bool down = ev.value != 0;
      if (ev.code == KEY_LEFTCTRL) {
        ctrl_left = down;
      } else if (ev.code == KEY_RIGHTCTRL) {
        ctrl_right = down;
      } else if (ev.code == BTN_TOUCH || ev.code == BTN_LEFT) {
        pressed = down;
      } else if (ev.value == 1 && (ev.code == KEY_Q || ev.code == KEY_C) &&
                 (ctrl_left || ctrl_right)) {
        res.quit = true;
      } else if (const KeyCode key = TranslateKey(ev.code); key != KeyCode::kNone) {
        Emit(app, res,
             {.type = down ? InputEventType::kKeyDown : InputEventType::kKeyUp, .key = key},
             now_ms);
      }
      return;
    }

    if (ev.type == EV_REL) {
      if ((ev.code == REL_WHEEL || ev.code == REL_DIAL) && ev.value != 0) {
        constexpr int kMin = std::numeric_limits<int16_t>::min();
        constexpr int kMax = std::numeric_limits<int16_t>::max();
        Emit(app, res,
             {.type = InputEventType::kEncoderDelta,
              .encoder_delta = static_cast<int16_t>(std::clamp(ev.value, kMin, kMax))},
             now_ms);
      } else if (pointer_kind == PointerKind::kRelative) {
        if (ev.code == REL_X) {
          physical.x = static_cast<int16_t>(
              std::clamp(int{physical.x} + ev.value, 0, owner.physical_width_ - 1));
        } else if (ev.code == REL_Y) {
          physical.y = static_cast<int16_t>(
              std::clamp(int{physical.y} + ev.value, 0, owner.physical_height_ - 1));
        }
      }
      return;
    }

    if (ev.type == EV_ABS) {
      if (pointer_kind == PointerKind::kAbsolute) {
        if (ev.code == ABS_X) {
          physical.x = ScaleAxis(ev.value, x_axis, owner.physical_width_);
        } else if (ev.code == ABS_Y) {
          physical.y = ScaleAxis(ev.value, y_axis, owner.physical_height_);
        }
      } else if (pointer_kind == PointerKind::kMultiTouch) {
        if (ev.code == ABS_MT_TRACKING_ID) {
          pressed = ev.value >= 0;
        } else if (ev.code == ABS_MT_POSITION_X) {
          physical.x = ScaleAxis(ev.value, x_axis, owner.physical_width_);
        } else if (ev.code == ABS_MT_POSITION_Y) {
          physical.y = ScaleAxis(ev.value, y_axis, owner.physical_height_);
        }
      } else if (pointer_kind == PointerKind::kMultiTouchSlots) {
        if (ev.code == ABS_MT_SLOT) {
          mt_slot = int64_t{ev.value} - mt_slot_minimum;
        } else if (mt_slot >= 0 && static_cast<uint64_t>(mt_slot) < mt_slots.size()) {
          Contact& slot = mt_slots[static_cast<std::size_t>(mt_slot)];
          if (ev.code == ABS_MT_TRACKING_ID) {
            slot.tracking_id = ev.value;
          } else if (ev.code == ABS_MT_POSITION_X) {
            slot.x = ev.value;
          } else if (ev.code == ABS_MT_POSITION_Y) {
            slot.y = ev.value;
          }
        }
      }
      return;
    }

    if (ev.type == EV_SYN && ev.code == SYN_REPORT) {
      SyncPointer(app, owner, res, now_ms);
    }
  }

  void Read(IExampleApp& app, const EvdevInput& owner, PollResult& res, uint32_t now_ms) {
    std::array<input_event, 32> batch{};
    for (int i = 0; i < 8; ++i) {
      const ssize_t n = read(fd, batch.data(), sizeof(batch));
      if (n < 0 && (errno == EAGAIN || errno == EINTR)) {
        return;
      }
      if (n <= 0 || n % sizeof(input_event) != 0) {
        if (pointer_down) {
          Emit(app, res, {.type = InputEventType::kPointerUp, .pos = last_pos}, now_ms);
          pointer_down = false;
        }
        close(fd);
        fd = -1;
        return;
      }
      const std::size_t count = static_cast<std::size_t>(n) / sizeof(input_event);
      for (std::size_t j = 0; j < count; ++j) {
        HandleEvent(batch[j], app, owner, res, now_ms);
        if (res.quit) {
          return;
        }
      }
    }
  }
};

EvdevInput::EvdevInput(const char* path, int16_t width, int16_t height, int rotation)
    : physical_width_(rotation == 90 || rotation == 270 ? height : width),
      physical_height_(rotation == 90 || rotation == 270 ? width : height),
      rotation_(rotation) {
  if (path != nullptr) {
    if (!AddDevice(path)) {
      std::fprintf(stderr, "Could not open evdev input %s; continuing without input.\n", path);
    }
    return;
  }

  DIR* dir = opendir("/dev/input");
  if (dir == nullptr) {
    return;
  }
  while (const auto* entry = readdir(dir)) {
    const std::string_view name = entry->d_name;
    if (!name.starts_with("event") || name.size() == 5 ||
        name.substr(5).find_first_not_of("0123456789") != std::string_view::npos) {
      continue;
    }
    char dev_path[sizeof("/dev/input/") + sizeof(entry->d_name)];
    std::snprintf(dev_path, sizeof(dev_path), "/dev/input/%s", entry->d_name);
    AddDevice(dev_path);
  }
  closedir(dir);
}

EvdevInput::~EvdevInput() {
  for (const auto& dev : devices_) {
    if (dev.fd >= 0) {
      close(dev.fd);
    }
  }
}

bool EvdevInput::AddDevice(const char* path) {
  Device dev;
  dev.fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
  if (dev.fd < 0) {
    return false;
  }
  if (!dev.Configure(physical_width_, physical_height_)) {
    close(dev.fd);
    return false;
  }
  dev.last_pos = dev.ToLogical(*this);
  devices_.push_back(std::move(dev));
  return true;
}

EvdevInput::PollResult EvdevInput::Poll(IExampleApp& app, uint32_t now_ms) {
  PollResult res{};
  for (auto& dev : devices_) {
    if (dev.fd >= 0) {
      dev.Read(app, *this, res, now_ms);
      if (res.quit) {
        break;
      }
    }
  }
  return res;
}

}
