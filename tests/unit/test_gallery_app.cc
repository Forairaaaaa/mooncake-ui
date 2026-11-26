#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>

#include "gallery_app.h"
#include "wasm_backend.h"

namespace {

using mcui::backend::WasmBackend;
using mcui::core::InputEventType;
using mcui::core::KeyCode;
using mcui::gallery::FrameReport;
using mcui::gallery::GalleryApp;
using mcui::gallery::RoundedRectMask;
using mcui::render::RenderStatus;

#define CHECK(...)                                                              \
  do {                                                                          \
    if (!(__VA_ARGS__)) {                                                       \
      std::cerr << __func__ << ':' << __LINE__ << ": " << #__VA_ARGS__ << '\n'; \
      return false;                                                             \
    }                                                                           \
  } while (false)

struct Viewport {
  int16_t width;
  int16_t height;
  int16_t radius;
};

struct Fixture {
  GalleryApp app;
  WasmBackend backend{{}};
  uint32_t timestamp = 0;

  bool Configure(Viewport view, bool init = false) {
    const auto [width, height, radius] = view;
    if (!backend.Resize({.width = width, .height = height, .mask = &app.Mask()})) {
      return false;
    }
    return init ? app.Init(backend, width, height, radius)
                : app.Resize(backend, width, height, radius);
  }

  FrameReport Tick(uint32_t dt = 16) {
    timestamp += dt;
    return app.TickAndRender(backend, dt);
  }

  void Pointer(InputEventType type, int x, int y) {
    timestamp += 16;
    app.HandleInput({.type = type, .timestamp_ms = timestamp,
                     .pos = {static_cast<int16_t>(x), static_cast<int16_t>(y)}});
  }

  void Tap(int x, int y) {
    Pointer(InputEventType::kPointerDown, x, y);
    Pointer(InputEventType::kPointerUp, x, y);
  }

  const uint8_t* Pixel(int x, int y) const {
    const auto width = static_cast<std::size_t>(backend.Caps().width);
    return backend.RgbaFramebuffer() + (static_cast<std::size_t>(y) * width + x) * 4;
  }

  uint64_t Fingerprint() const {
    return Fingerprint({0, 0, backend.Caps().width, backend.Caps().height});
  }

  uint64_t Fingerprint(mcui::render::Rect area) const {
    uint64_t hash = 14695981039346656037ull;
    for (int y = area.y; y < area.Bottom(); ++y) {
      const uint8_t* pixels = Pixel(area.x, y);
      for (int byte = 0; byte < area.width * 4; ++byte) {
        hash = (hash ^ pixels[byte]) * 1099511628211ull;
      }
    }
    return hash;
  }
};

bool Good(const FrameReport& frame) {
  CHECK(frame.status == RenderStatus::kIdle || frame.status == RenderStatus::kOk);
  CHECK(frame.status == frame.stats.status);
  CHECK(frame.page_count == GalleryApp::kPageCount);
  CHECK(frame.diagnostics.dropped_cmds == 0);
  CHECK(frame.diagnostics.dropped_hits == 0);
  CHECK(frame.diagnostics.dropped_slots == 0);
  return true;
}

bool Settle(Fixture& fixture) {
  for (int i = 0; i < 180; ++i) {
    const auto frame = fixture.Tick();
    CHECK(Good(frame));
    if (!frame.animating) {
      const auto idle = fixture.Tick();
      CHECK(Good(idle) && idle.status == RenderStatus::kIdle && idle.stats.dirty_rect_count == 0);
      return true;
    }
  }
  CHECK(false);
}

bool HasSafeContent(const Fixture& fixture, Viewport view) {
  const auto [width, height, radius] = view;
  const int short_side = std::min(width, height);
  const int padding = std::clamp<int>(std::lround(short_side * 0.06f), 8, 24);
  const int inset = std::max(padding, static_cast<int>(std::ceil(radius * 0.293f)));
  const auto* background = fixture.Pixel(0, height / 2);
  int ink = 0;

  for (int y = 0; y < height; ++y) {
    const auto span = fixture.app.Mask().RowSpan(static_cast<int16_t>(y));
    for (int x = 0; x < width; ++x) {
      const auto* pixel = fixture.Pixel(x, y);
      const bool in_mask = x >= span.x_min && x < span.x_max;
      CHECK(pixel[3] == (in_mask ? 255 : 0));
      if (in_mask && !std::equal(pixel, pixel + 3, background)) {
        CHECK(x >= inset && x < width - inset && y >= inset && y < height - inset);
        ++ink;
      }
    }
  }
  CHECK(ink > 60);
  return true;
}

bool MaskClampsAndReflects() {
  RoundedRectMask mask;
  mask.Configure(160, 160, -10);
  CHECK(mask.CornerRadius() == 0);
  CHECK(mask.RowSpan(-1).Empty() && mask.RowSpan(160).Empty());
  CHECK(mask.RowSpan(0).x_min == 0 && mask.RowSpan(0).x_max == 160);
  mask.Configure(160, 160, 120);
  CHECK(mask.CornerRadius() == 80);
  CHECK(mask.RowSpan(0).x_min > 60 && mask.RowSpan(79).x_max == 160);
  for (int16_t y = 0; y < 160; ++y) {
    const auto span = mask.RowSpan(y);
    const auto opposite = mask.RowSpan(static_cast<int16_t>(159 - y));
    CHECK(span.x_min == opposite.x_min && span.x_max == opposite.x_max);
    CHECK(span.x_min + span.x_max == 160 && !span.Empty());
  }
  mask.Configure(320, 240, 24);
  CHECK(mask.RowSpan(0).x_min > 0 && mask.RowSpan(24).x_min == 0);
  CHECK(mask.RowSpan(239).x_max == mask.RowSpan(0).x_max);
  return true;
}

bool RendersEveryPageAtEverySize() {
  CHECK(GalleryApp::kPageCount == 8 && FrameReport{}.page_count == 8);
  constexpr std::array views{Viewport{240, 240, 120}, Viewport{320, 240, 0},
                             Viewport{240, 320, 24}, Viewport{640, 360, 16},
                             Viewport{160, 160, 80}, Viewport{800, 600, 300},
                             Viewport{960, 640, 32}, Viewport{1040, 728, 44},
                             Viewport{1200, 900, 450}, Viewport{160, 900, 80},
                             Viewport{1200, 160, 80}};
  Fixture fixture;
  bool init = true;
  for (const auto view : views) {
    CHECK(fixture.Configure(view, init));
    init = false;
    const auto resized = fixture.Tick();
    CHECK(Good(resized) && resized.status == RenderStatus::kOk && resized.stats.full_frame);
    CHECK(!resized.dark_theme);
    for (int page = 0; page < GalleryApp::kPageCount; ++page) {
      fixture.app.SetPage(page, false);
      CHECK(Settle(fixture));
      CHECK(fixture.app.PageIndex() == page);
      CHECK(HasSafeContent(fixture, view));
      if (page == 6) {
        for (int i = 0; i < 12; ++i) {
          fixture.app.HandleInput({.type = InputEventType::kEncoderDelta, .encoder_delta = 1});
          CHECK(Good(fixture.Tick()) && fixture.app.PageIndex() == 6);
        }
        CHECK(Settle(fixture) && HasSafeContent(fixture, view));
      }
    }
  }
  return true;
}

bool RoutesGesturesAndPreservesStateOnResize() {
  Fixture fixture;
  CHECK(!FrameReport{}.dark_theme && !fixture.app.DarkTheme());
  CHECK(fixture.Configure({320, 240, 0}, true));
  CHECK(Settle(fixture));
  const auto light = fixture.Pixel(0, 120)[0];
  fixture.Tap(114, 138);
  CHECK(Settle(fixture) && fixture.app.DarkTheme());
  CHECK(fixture.Pixel(0, 120)[0] < light - 150);
  fixture.Tap(206, 138);
  CHECK(Settle(fixture) && !fixture.app.DarkTheme());
  CHECK(fixture.Pixel(0, 120)[0] == light);

  fixture.Tap(130, 210);
  const auto transition = fixture.Tick();
  CHECK(Good(transition) && transition.animating && transition.page_index == 1);
  CHECK(fixture.Configure({160, 160, 80}));
  const auto resized = fixture.Tick();
  CHECK(Good(resized) && resized.stats.full_frame && resized.page_index == 1);
  CHECK(!fixture.app.Resize(fixture.backend, 240, 240, 120));
  CHECK(!fixture.app.Resize(fixture.backend, 159, 160, 0));
  CHECK(fixture.app.Mask().CornerRadius() == 80 && fixture.app.PageIndex() == 1);
  CHECK(Settle(fixture) && HasSafeContent(fixture, {160, 160, 80}));

  CHECK(fixture.Configure({320, 240, 0}));
  CHECK(Settle(fixture));
  const auto buttons = fixture.Fingerprint();
  fixture.Pointer(InputEventType::kPointerDown, 160, 135);
  const auto holding = fixture.Tick(300);
  CHECK(Good(holding) && holding.animating);
  CHECK(Good(fixture.Tick(300)));
  fixture.Pointer(InputEventType::kPointerUp, 160, 135);
  CHECK(Settle(fixture) && fixture.Fingerprint() != buttons);

  fixture.app.SetPage(3, false);
  CHECK(Settle(fixture));
  const int initial_fill = fixture.Pixel(230, 183)[0];
  fixture.Pointer(InputEventType::kPointerDown, 90, 145);
  fixture.Pointer(InputEventType::kPointerMove, 260, 145);
  fixture.Pointer(InputEventType::kPointerUp, 260, 145);
  CHECK(Settle(fixture) && fixture.app.PageIndex() == 3);
  CHECK(fixture.Pixel(230, 183)[0] < initial_fill - 80);

  fixture.Pointer(InputEventType::kPointerDown, 264, 78);
  fixture.Pointer(InputEventType::kPointerMove, 185, 78);
  fixture.Pointer(InputEventType::kPointerUp, 90, 78);
  CHECK(Good(fixture.Tick()) && fixture.app.PageIndex() == 4);
  CHECK(Settle(fixture));
  fixture.app.HandleInput({.type = InputEventType::kKeyDown, .key = KeyCode::kRight});
  CHECK(Settle(fixture) && fixture.app.PageIndex() == 5);

  const auto roller = fixture.Fingerprint();
  fixture.Pointer(InputEventType::kPointerDown, 160, 110);
  fixture.Pointer(InputEventType::kPointerMove, 162, 80);
  fixture.Pointer(InputEventType::kPointerMove, 272, 72);
  fixture.Pointer(InputEventType::kPointerUp, 272, 72);
  CHECK(Settle(fixture) && fixture.app.PageIndex() == 5);
  CHECK(fixture.Fingerprint() != roller);
  fixture.app.HandleInput({.type = InputEventType::kKeyDown, .key = KeyCode::kLeft});
  CHECK(Settle(fixture) && fixture.app.PageIndex() == 4);
  return true;
}

bool RandomButtonChangesNumberAndAnimates() {
  struct TestCase {
    Viewport view;
    int button_y;
    mcui::render::Rect digits;
  };
  constexpr std::array cases{TestCase{{160, 160, 80}, 102, {38, 54, 84, 33}},
                             TestCase{{320, 240, 0}, 163, {84, 76, 152, 55}}};
  for (const auto& test : cases) {
    Fixture fixture;
    CHECK(fixture.Configure(test.view, true));
    fixture.app.SetPage(4, false);
    CHECK(Settle(fixture));
    auto previous = fixture.Fingerprint(test.digits);
    for (int i = 0; i < 2; ++i) {
      fixture.Tap(test.view.width / 2, test.button_y);
      const auto frame = fixture.Tick();
      CHECK(Good(frame) && frame.animating && frame.page_index == 4);
      CHECK(Settle(fixture));
      const auto fingerprint = fixture.Fingerprint(test.digits);
      CHECK(fingerprint != previous);
      previous = fingerprint;
    }
  }
  return true;
}

bool ListControlsKeepTheirDragSequences() {
  Fixture fixture;
  CHECK(fixture.Configure({320, 240, 0}, true));
  fixture.app.SetPage(6, false);
  CHECK(Settle(fixture));

  const mcui::render::Rect sound{215, 95, 42, 26};
  const auto sound_before = fixture.Fingerprint(sound);
  fixture.Tap(235, 107);
  CHECK(Settle(fixture) && fixture.app.PageIndex() == 6);
  CHECK(fixture.Fingerprint(sound) != sound_before);
  fixture.Tap(235, 107);
  CHECK(Settle(fixture) && fixture.Fingerprint(sound) == sound_before);

  const mcui::render::Rect light_value{210, 133, 48, 22};
  const auto light_before = fixture.Fingerprint(light_value);
  fixture.Pointer(InputEventType::kPointerDown, 182, 166);
  fixture.Pointer(InputEventType::kPointerMove, 122, 166);
  CHECK(Good(fixture.Tick()) && fixture.Fingerprint(light_value) != light_before);
  const auto light_drag = fixture.Fingerprint(light_value);
  fixture.Pointer(InputEventType::kPointerMove, 50, 166);
  fixture.Pointer(InputEventType::kPointerUp, 50, 166);
  CHECK(Settle(fixture) && fixture.app.PageIndex() == 6);
  CHECK(fixture.Fingerprint(light_value) != light_drag);
  CHECK(fixture.Fingerprint(sound) == sound_before);

  fixture.Pointer(InputEventType::kPointerDown, 150, 166);
  fixture.Pointer(InputEventType::kPointerMove, 150, 117);
  CHECK(Good(fixture.Tick()) && fixture.Fingerprint(sound) == sound_before);
  fixture.Pointer(InputEventType::kPointerMove, 283, 117);
  fixture.Pointer(InputEventType::kPointerUp, 283, 117);
  CHECK(Settle(fixture) && fixture.app.PageIndex() == 6);
  CHECK(fixture.Fingerprint(sound) == sound_before);

  fixture.app.HandleInput({.type = InputEventType::kEncoderDelta, .encoder_delta = 1});
  CHECK(Settle(fixture));
  const mcui::render::Rect link_value{185, 162, 57, 17};
  const auto auto_mode = fixture.Fingerprint(link_value);
  fixture.Tap(140, 173);
  CHECK(Settle(fixture));
  const auto wifi = fixture.Fingerprint(link_value);
  CHECK(wifi != auto_mode);
  fixture.Tap(140, 173);
  CHECK(Settle(fixture));
  const auto ble = fixture.Fingerprint(link_value);
  CHECK(ble != wifi && ble != auto_mode);
  fixture.Tap(140, 173);
  CHECK(Settle(fixture) && fixture.Fingerprint(link_value) == auto_mode);
  fixture.app.HandleInput({.type = InputEventType::kEncoderDelta, .encoder_delta = -1});
  CHECK(Settle(fixture));

  const auto at_top = fixture.Fingerprint();
  fixture.app.HandleInput({.type = InputEventType::kEncoderDelta, .encoder_delta = 8});
  CHECK(Settle(fixture) && fixture.Fingerprint() != at_top);
  CHECK(HasSafeContent(fixture, {320, 240, 0}));
  const mcui::render::Rect motion{215, 88, 42, 28};
  const auto motion_before = fixture.Fingerprint(motion);
  fixture.Tap(235, 104);
  CHECK(Settle(fixture) && fixture.Fingerprint(motion) != motion_before);
  fixture.Tap(235, 104);
  CHECK(Settle(fixture) && fixture.Fingerprint(motion) == motion_before);

  const mcui::render::Rect timer_status{78, 150, 100, 24};
  const auto timer_before = fixture.Fingerprint(timer_status);
  fixture.Tap(235, 150);
  CHECK(Settle(fixture) && fixture.Fingerprint(timer_status) != timer_before);
  const auto first_test = fixture.Fingerprint(timer_status);
  fixture.Tap(235, 150);
  CHECK(Settle(fixture) && fixture.Fingerprint(timer_status) != first_test);

  fixture.app.HandleInput({.type = InputEventType::kEncoderDelta, .encoder_delta = -8});
  CHECK(Settle(fixture) && fixture.Fingerprint() == at_top);

  fixture.Pointer(InputEventType::kPointerDown, 160, 125);
  fixture.Pointer(InputEventType::kPointerMove, 162, 95);
  CHECK(Good(fixture.Tick()) && fixture.Fingerprint() != at_top);
  fixture.Pointer(InputEventType::kPointerMove, 253, 102);
  fixture.Pointer(InputEventType::kPointerUp, 253, 102);
  CHECK(Good(fixture.Tick()) && fixture.app.PageIndex() == 6);
  CHECK(Settle(fixture) && HasSafeContent(fixture, {320, 240, 0}));

  fixture.Pointer(InputEventType::kPointerDown, 241, 46);
  fixture.Pointer(InputEventType::kPointerMove, 170, 46);
  fixture.Pointer(InputEventType::kPointerUp, 91, 46);
  CHECK(Settle(fixture) && fixture.app.PageIndex() == 7);
  return true;
}

bool ListSliderStopsScrollInertia() {
  Fixture fixture;
  CHECK(fixture.Configure({320, 240, 0}, true));
  fixture.app.SetPage(6, false);
  CHECK(Settle(fixture));

  fixture.Pointer(InputEventType::kPointerDown, 140, 125);
  fixture.Pointer(InputEventType::kPointerMove, 140, 113);
  fixture.Pointer(InputEventType::kPointerUp, 140, 112);
  const auto coast = fixture.Tick();
  CHECK(Good(coast) && coast.animating && coast.page_index == 6);

  const mcui::render::Rect rail{61, 77, 52, 55};
  const auto rail_at_grab = fixture.Fingerprint(rail);
  fixture.Pointer(InputEventType::kPointerDown, 178, 150);
  const auto grabbed = fixture.Tick();
  CHECK(Good(grabbed) && !grabbed.animating && fixture.Fingerprint(rail) == rail_at_grab);
  const mcui::render::Rect light_value{210, 104, 48, 30};
  const auto value_at_grab = fixture.Fingerprint(light_value);
  fixture.Pointer(InputEventType::kPointerMove, 101, 150);
  CHECK(Good(fixture.Tick()) && fixture.Fingerprint(light_value) != value_at_grab);
  for (int i = 0; i < 5; ++i) {
    const auto held = fixture.Tick();
    CHECK(Good(held) && !held.animating && fixture.Fingerprint(rail) == rail_at_grab);
  }
  fixture.Pointer(InputEventType::kPointerUp, 101, 150);
  CHECK(Settle(fixture) && fixture.app.PageIndex() == 6);
  CHECK(fixture.Fingerprint(rail) == rail_at_grab);
  return true;
}

bool CompactListSwitchesAcceptTapsOutsideTheirTracks() {
  Fixture fixture;
  CHECK(fixture.Configure({160, 160, 80}, true));
  fixture.app.SetPage(6, false);
  CHECK(Settle(fixture));

  const mcui::render::Rect sound{92, 77, 34, 22};
  const auto sound_before = fixture.Fingerprint(sound);
  fixture.Tap(109, 72);
  CHECK(Settle(fixture) && fixture.Fingerprint(sound) != sound_before);
  fixture.Tap(109, 72);
  CHECK(Settle(fixture) && fixture.Fingerprint(sound) == sound_before);

  fixture.app.HandleInput({.type = InputEventType::kEncoderDelta, .encoder_delta = 8});
  CHECK(Settle(fixture));
  const mcui::render::Rect motion{92, 67, 34, 24};
  const auto motion_before = fixture.Fingerprint(motion);
  fixture.Tap(109, 64);
  CHECK(Settle(fixture) && fixture.Fingerprint(motion) != motion_before);
  fixture.Tap(109, 64);
  CHECK(Settle(fixture) && fixture.Fingerprint(motion) == motion_before);
  CHECK(fixture.app.PageIndex() == 6 && HasSafeContent(fixture, {160, 160, 80}));
  return true;
}

bool CanvasKeepsItsDragSequence() {
  Fixture fixture;
  CHECK(fixture.Configure({320, 240, 0}, true));
  fixture.app.SetPage(7, false);
  CHECK(Settle(fixture));

  const mcui::render::Rect pad_caption{84, 162, 148, 22};
  const auto pad_before = fixture.Fingerprint(pad_caption);
  fixture.Pointer(InputEventType::kPointerDown, 98, 109);
  CHECK(Good(fixture.Tick()) && fixture.Fingerprint(pad_caption) != pad_before);
  const auto down = fixture.Fingerprint(pad_caption);
  fixture.Pointer(InputEventType::kPointerMove, 245, 124);
  CHECK(Good(fixture.Tick()) && fixture.Fingerprint(pad_caption) != down);
  fixture.Pointer(InputEventType::kPointerUp, 259, 124);
  CHECK(Settle(fixture) && fixture.app.PageIndex() == 7);
  CHECK(HasSafeContent(fixture, {320, 240, 0}));

  fixture.Pointer(InputEventType::kPointerDown, 88, 46);
  fixture.Pointer(InputEventType::kPointerMove, 162, 46);
  fixture.Pointer(InputEventType::kPointerUp, 250, 46);
  CHECK(Settle(fixture) && fixture.app.PageIndex() == 6);
  fixture.Tap(202, 219);
  CHECK(Settle(fixture) && fixture.app.PageIndex() == 7);
  fixture.app.HandleInput({.type = InputEventType::kKeyDown, .key = KeyCode::kLeft});
  CHECK(Settle(fixture) && fixture.app.PageIndex() == 6);
  return true;
}

}

bool RunTests() {
  return MaskClampsAndReflects() && RendersEveryPageAtEverySize() &&
         RoutesGesturesAndPreservesStateOnResize() && RandomButtonChangesNumberAndAnimates() &&
         ListControlsKeepTheirDragSequences() && ListSliderStopsScrollInertia() &&
         CompactListSwitchesAcceptTapsOutsideTheirTracks() && CanvasKeepsItsDragSequence();
}
