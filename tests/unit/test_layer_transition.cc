#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>

#include "mooncake_ui/core/layer_stack.h"
#include "mooncake_ui/core/transition.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/display_list.h"
#include "mooncake_ui/render/software_rasterizer.h"

namespace {

using namespace mcui::core;
using namespace mcui::render;

#define CHECK(...)                                                         \
  do {                                                                     \
    if (!(__VA_ARGS__)) {                                                  \
      std::cerr << __func__ << ':' << __LINE__ << ": " << #__VA_ARGS__       \
                << '\n';                                                    \
      return false;                                                        \
    }                                                                      \
  } while (false)

constexpr LayerEntry kBase{.id = 1};
constexpr LayerEntry kModalA{.id = 2, .z_layer = 10, .modal = true};
constexpr LayerEntry kModalB{.id = 3, .z_layer = 20, .modal = true};
constexpr LayerEntry kHud{.id = 4, .z_layer = 15};
constexpr LayerEntry kToast{.id = 5, .z_layer = 30};
constexpr Rect kHitBounds{0, 0, 8, 8};
constexpr HitEntry kBaseHit{.id = 101, .bounds = kHitBounds, .focusable = true};
constexpr HitEntry kModalAHit{.id = 102, .bounds = kHitBounds, .z_layer = 10, .focusable = true};
constexpr HitEntry kModalBHit{.id = 103, .bounds = kHitBounds, .z_layer = 20, .focusable = true};
constexpr HitEntry kHudHit{.id = 104, .bounds = kHitBounds, .z_layer = 15, .focusable = true};
constexpr HitEntry kToastHit{.id = 105, .bounds = {8, 0, 8, 8}, .z_layer = 30, .focusable = true};

bool NoSavedFocus(const LayerEntry& layer) {
  return layer.saved_focus == kInvalidWidgetId && layer.saved_focus_z == 0 &&
         layer.saved_focus_layer_id == kInvalidWidgetId;
}

bool LayerStorageAndOrder() {
  LayerEntry storage[3]{};
  for (LayerStack stack : {LayerStack{}, LayerStack(nullptr, 3), LayerStack(storage, 0)}) {
    CHECK(stack.Count() == 0 && stack.Capacity() == 0 && stack.Empty());
    CHECK(stack.Data() == nullptr && stack.Top() == nullptr && stack.TopModal() == nullptr);
    CHECK(stack.FindById(1) == nullptr && !stack.HasModal() && stack.MinInteractiveZLayer() == 0);
    CHECK(stack.AcceptsLayer(0) && stack.AcceptsLayer(255));
    CHECK(!stack.ShouldDismissTopModal({.type = GestureType::kTap}));
    CHECK(!stack.Push(kBase) && !stack.Pop() && !stack.Remove(1));
  }

  LayerStack layers(storage, 3);
  CHECK(layers.Data() == storage && layers.Capacity() == 3);
  CHECK(!layers.Push({}) && !layers.Remove(kInvalidWidgetId));
  CHECK(layers.Push(kBase));
  CHECK(!layers.Push({.id = kBase.id, .z_layer = 20}));
  CHECK(!layers.Push({.id = 6, .z_layer = 0}));
  CHECK(layers.Push(kModalA));
  CHECK(!layers.Push({.id = 6, .z_layer = 9}) && !layers.Push({.id = 6, .z_layer = 10}));
  CHECK(layers.Push(kToast) && !layers.Push({.id = 6, .z_layer = 90}));
  CHECK(layers.Top() == &storage[2] && layers.TopModal() == &storage[1]);
  CHECK(layers.Remove(kModalA.id) && !layers.HasModal() && layers.Top() == &storage[1]);
  CHECK(layers.FindById(kToast.id) == layers.Top() && layers.Top()->id == kToast.id);
  CHECK(!layers.Remove(kModalA.id) && layers.Pop() && layers.Count() == 1);
  CHECK(layers.Push({.id = 6, .z_layer = 255}));
  CHECK(!layers.Push({.id = 7, .z_layer = 255}) && !layers.Push({.id = 7, .z_layer = 0}));
  layers.Clear();
  CHECK(layers.Empty() && layers.Data() == storage && storage[0].id == kBase.id);
  CHECK(layers.Push(kBase) && layers.Pop() && !layers.Pop());
  return true;
}

bool ModalInputAndNavigation() {
  LayerEntry storage[4]{};
  LayerStack layers(storage, 4);
  CHECK(layers.Push(kBase) && layers.Push(kModalA));
  CHECK(layers.MinInteractiveZLayer() == 10 && !layers.AcceptsLayer(9));
  CHECK(layers.Push(kModalB) && layers.Push(kToast));
  const uint8_t min_z = layers.MinInteractiveZLayer();
  CHECK(layers.TopModal()->id == kModalB.id && min_z == 20);
  CHECK(!layers.AcceptsLayer(10) && layers.AcceptsLayer(20) && layers.AcceptsLayer(30));

  HitEntry entries[8]{};
  HitRegistry hits(entries, 8);
  CHECK(hits.Register(kBaseHit) && hits.Register(kModalAHit));
  CHECK(hits.Register({.id = 106, .bounds = {16, 0, 8, 8}, .z_layer = 10, .focusable = true}));
  CHECK(hits.Register(kModalBHit) && hits.Register(kToastHit));
  CHECK(hits.Register({.id = 107, .z_layer = 30, .focusable = true}));
  CHECK(hits.Register({.id = 108, .bounds = kHitBounds, .z_layer = 31, .focusable = true,
                       .enabled = false}));
  CHECK(hits.Register({.id = 109, .bounds = {32766, 0, 2, 2}, .z_layer = 30}));
  CHECK(hits.HitTest({1, 1}, min_z) == kModalBHit.id);
  CHECK(hits.HitTest({8, 0}, min_z) == kToastHit.id);
  CHECK(hits.HitTest({16, 0}) == 106 && hits.HitTest({16, 0}, min_z) == kInvalidWidgetId);
  CHECK(hits.HitTest({32766, 1}, min_z) == 109 &&
        hits.HitTest({32767, 1}, min_z) == kInvalidWidgetId);

  FocusManager focus;
  CHECK(focus.SetFocus(kModalAHit.id, hits) && focus.Sync(hits, min_z) == kInvalidWidgetId);
  CHECK(focus.SetFocus(kModalBHit.id, hits, min_z));
  CHECK(!focus.SetFocus(kBaseHit.id, hits, min_z) && focus.Focused() == kModalBHit.id);
  CHECK(focus.MoveNext(hits, min_z) == kToastHit.id && focus.MoveNext(hits, min_z) == 107);
  CHECK(focus.MoveNext(hits, min_z) == kModalBHit.id && focus.MovePrev(hits, min_z) == 107);
  const auto navigate = [&](const InputEvent& event) {
    return focus.HandleNavigation(event, hits, min_z);
  };
  CHECK(navigate({.type = InputEventType::kKeyDown, .key = KeyCode::kRight}) == kModalBHit.id);
  CHECK(navigate({.type = InputEventType::kKeyDown, .key = KeyCode::kUp}) == 107);
  CHECK(navigate({.type = InputEventType::kEncoderDelta, .encoder_delta = 2}) == kToastHit.id);
  CHECK(navigate({.type = InputEventType::kEncoderDelta, .encoder_delta = -1}) == kModalBHit.id);
  CHECK(focus.SetFocus(kModalAHit.id, hits));
  CHECK(navigate({.type = InputEventType::kKeyDown, .key = KeyCode::kSelect}) == kInvalidWidgetId);
  CHECK(focus.SetFocus(kModalAHit.id, hits));
  CHECK(navigate({.type = InputEventType::kEncoderDelta}) == kInvalidWidgetId);
  CHECK(focus.MoveNext(hits, 255) == kInvalidWidgetId);
  return true;
}

bool FocusCaptureAndHostRestore() {
  LayerEntry storage[2]{};
  LayerStack layers(storage, 2);
  HitEntry entries[2]{};
  HitRegistry hits(entries, 2);
  FocusManager focus;
  LayerEntry modal = kModalA;
  modal.saved_focus = 800;
  modal.saved_focus_z = 80;
  modal.saved_focus_layer_id = 801;
  modal.saved_focus_from_empty = true;

  CHECK(layers.Push(modal) && NoSavedFocus(*layers.Top()) &&
        !layers.Top()->saved_focus_from_empty && layers.Pop());
  CHECK(layers.Push(modal, &focus, &hits) && NoSavedFocus(*layers.Top()) &&
        layers.Top()->saved_focus_from_empty && layers.Pop());
  CHECK(hits.Register(kBaseHit) && focus.SetFocus(kBaseHit.id, hits));
  CHECK(layers.Push(modal, &focus) && NoSavedFocus(*layers.Top()));
  CHECK(focus.Focused() == kInvalidWidgetId && layers.Pop());
  CHECK(focus.SetFocus(kBaseHit.id, hits));
  CHECK(!layers.Push({}, &focus, &hits) && focus.Focused() == kBaseHit.id);
  hits.Clear();
  CHECK(layers.Push(modal, &focus, &hits) && NoSavedFocus(*layers.Top()));
  CHECK(focus.Focused() == kInvalidWidgetId && layers.Pop());

  CHECK(hits.Register(kBaseHit) && focus.SetFocus(kBaseHit.id, hits));
  CHECK(layers.Push(modal, &focus, &hits));
  CHECK(layers.Top()->saved_focus == kBaseHit.id && layers.Top()->saved_focus_z == 0 &&
        layers.Top()->saved_focus_layer_id == kInvalidWidgetId);
  CHECK(layers.Pop(&focus, &hits) && focus.Focused() == kBaseHit.id);
  CHECK(layers.Push(kBase, &focus, &hits) && NoSavedFocus(*layers.Top()));
  CHECK(layers.Pop(&focus, &hits) && focus.Focused() == kBaseHit.id);
  CHECK(layers.Push(modal, &focus, &hits) && hits.Register(kModalAHit));
  CHECK(focus.SetFocus(kModalAHit.id, hits) && layers.Pop(&focus));
  CHECK(focus.Focused() == kInvalidWidgetId);
  return true;
}

bool MiddleModalFocusChain() {
  for (bool rebuild : {false, true}) {
    LayerEntry storage[3]{};
    LayerStack layers(storage, 3);
    HitEntry entries[3]{};
    HitRegistry hits(entries, 3);
    FocusManager focus;
    CHECK(hits.Register(kBaseHit) && hits.Register(kModalAHit) && hits.Register(kModalBHit));
    CHECK(layers.Push(kBase) && focus.SetFocus(kBaseHit.id, hits));
    CHECK(layers.Push(kModalA, &focus, &hits) && focus.Focused() == kInvalidWidgetId);
    CHECK(focus.SetFocus(kModalAHit.id, hits));
    CHECK(layers.Push(kModalB, &focus, &hits) && layers.Top()->saved_focus_layer_id == kModalA.id);
    CHECK(layers.Pop(&focus, &hits) && focus.Focused() == kModalAHit.id);
    CHECK(layers.Push(kModalB, &focus, &hits));
    CHECK(focus.SetFocus(kModalBHit.id, hits) && layers.Remove(kModalA.id, &focus, &hits));
    CHECK(focus.Focused() == kModalBHit.id && layers.Top()->saved_focus_layer_id == kBase.id);
    CHECK(layers.Top()->saved_focus == kBaseHit.id && layers.Top()->saved_focus_z == kBase.z_layer);
    if (rebuild) {
      hits.Clear();
      CHECK(hits.Register(kBaseHit) && hits.Register(kModalBHit));
    }
    CHECK(layers.Pop(&focus, &hits) && focus.Focused() == kBaseHit.id);
  }
  return true;
}

bool DeletedOwnerAndFocusAboveModal() {
  LayerEntry storage[5]{};
  LayerStack layers(storage, 5);
  HitEntry entries[5]{};
  HitRegistry hits(entries, 5);
  FocusManager focus;
  CHECK(hits.Register(kBaseHit) && hits.Register(kModalAHit) && hits.Register(kModalBHit));
  CHECK(hits.Register(kHudHit) && hits.Register(kToastHit));

  CHECK(layers.Push(kBase) && focus.SetFocus(kBaseHit.id, hits));
  CHECK(layers.Push(kModalB, &focus, &hits) && layers.Top()->saved_focus_layer_id == kBase.id);
  CHECK(layers.Remove(kBase.id, &focus, &hits));
  CHECK(focus.SetFocus(kModalBHit.id, hits) && layers.Pop(&focus, &hits));
  CHECK(layers.Empty() && focus.Focused() == kInvalidWidgetId);

  CHECK(layers.Push(kBase) && focus.SetFocus(kBaseHit.id, hits));
  CHECK(layers.Push(kModalA, &focus, &hits) && layers.Push(kHud));
  CHECK(focus.SetFocus(kHudHit.id, hits) && layers.Push(kModalB, &focus, &hits));
  CHECK(layers.Remove(kModalA.id, &focus, &hits));
  CHECK(layers.Top()->saved_focus == kHudHit.id && layers.Top()->saved_focus_layer_id == kHud.id &&
        layers.Top()->saved_focus_z == kHud.z_layer);
  CHECK(layers.Pop(&focus, &hits) && focus.Focused() == kHudHit.id);

  CHECK(layers.Push(kModalB, &focus, &hits) && layers.Push(kToast));
  CHECK(focus.SetFocus(kToastHit.id, hits) && layers.Remove(kModalB.id, &focus, &hits));
  CHECK(focus.Focused() == kToastHit.id && layers.Top()->id == kToast.id);
  CHECK(layers.Pop(&focus, &hits) && focus.Focused() == kToastHit.id);
  hits.Clear();
  CHECK(hits.Register(kHudHit));
  CHECK(focus.Sync(hits, layers.MinInteractiveZLayer()) == kInvalidWidgetId);
  return true;
}

bool OutsideTapDismissesOnlyTopModal() {
  LayerEntry storage[4]{};
  LayerStack layers(storage, 4);
  LayerEntry modal = kModalA;
  modal.content_bounds = {5, 5, 10, 10};
  LayerEntry toast = kToast;
  toast.content_bounds = {20, 20, 4, 4};
  const auto tap = [&](Point start, Point end) {
    return layers.ShouldDismissTopModal(
        {.type = GestureType::kTap, .start_pos = start, .pos = end});
  };

  CHECK(layers.Push(modal) && !tap({0, 0}, {0, 0}) && layers.Pop());
  modal.dismiss_on_outside = true;
  CHECK(layers.Push(modal));
  CHECK(tap({0, 0}, {0, 0}) && !tap({5, 5}, {5, 5}) && !tap({14, 14}, {14, 14}));
  CHECK(tap({15, 14}, {14, 15}) && !tap({14, 14}, {15, 14}) && !tap({0, 0}, {14, 14}));
  CHECK(!layers.ShouldDismissTopModal({.type = GestureType::kLongPress}));
  CHECK(layers.Push(kHud) && tap({0, 0}, {0, 0}));
  CHECK(layers.Push(kModalB) && !tap({0, 0}, {0, 0}));
  CHECK(layers.Pop() && layers.Push(toast));
  CHECK(!tap({20, 20}, {20, 20}) && !tap({0, 0}, {23, 23}) && !tap({20, 20}, {0, 0}));
  CHECK(tap({24, 23}, {23, 24}));
  CHECK(layers.Pop() && layers.Pop() && layers.Pop());
  modal.content_bounds = {};
  CHECK(layers.Push(modal) && !tap({0, 0}, {0, 0}));
  return true;
}

constexpr uint16_t kRed = 0xf800;
constexpr uint16_t kBlue = 0x001f;
constexpr uint16_t kImage[4 * 3]{
    kRed, kRed, kRed, kRed, kRed, kRed, kRed, kRed, kRed, kRed, kRed, kRed};
const SurfaceView kSnapshot = SurfaceView::FromRgb565(kImage, 4, 3, 4);

bool Near(float actual, float expected) {
  return std::abs(actual - expected) < 0.0001f;
}

bool EmptyFocusChainRequiresSuccessfulCapture() {
  constexpr LayerEntry kModalC{.id = 6, .z_layer = 30, .modal = true};
  HitEntry entries[2]{};
  HitRegistry valid_registry(entries, 2);
  HitEntry stale_entries[1]{};
  HitRegistry stale_registry(stale_entries, 1);
  CHECK(valid_registry.Register(kBaseHit) && valid_registry.Register(kModalAHit));
  CHECK(stale_registry.Register(kBaseHit));

  for (const bool three_layers : {false, true}) {
    LayerEntry storage[4]{};
    LayerStack layers(storage, 4);
    FocusManager focus;
    CHECK(layers.Push(kBase) && focus.SetFocus(kBaseHit.id, valid_registry));
    CHECK(layers.Push(kModalA, &focus, &valid_registry) && focus.Focused() == kInvalidWidgetId);
    CHECK(layers.Push(kModalB, &focus, &valid_registry) &&
          layers.Top()->saved_focus_from_empty);
    if (three_layers) {
      CHECK(layers.Push(kModalC, &focus, &valid_registry) &&
            layers.Top()->saved_focus_from_empty);
      CHECK(layers.Remove(kModalB.id, &focus, &valid_registry) &&
            layers.Top()->saved_focus_from_empty);
    }
    CHECK(layers.Remove(kModalA.id, &focus, &valid_registry) &&
          layers.Top()->saved_focus == kBaseHit.id &&
          layers.Top()->saved_focus_layer_id == kBase.id &&
          !layers.Top()->saved_focus_from_empty && focus.Focused() == kInvalidWidgetId);
    CHECK(layers.Pop(&focus, &valid_registry) && focus.Focused() == kBaseHit.id);
  }
  for (const int capture_case : {0, 1, 2}) {
    LayerEntry storage[3]{};
    LayerStack layers(storage, 3);
    FocusManager focus;
    CHECK(layers.Push(kBase) && focus.SetFocus(kBaseHit.id, valid_registry));
    CHECK(layers.Push(kModalA, &focus, &valid_registry));
    if (capture_case == 2) {
      CHECK(focus.SetFocus(kModalAHit.id, valid_registry));
    }
    CHECK(layers.Push(kModalB, capture_case == 0 ? nullptr : &focus,
                      capture_case == 2 ? &stale_registry : nullptr));
    CHECK(NoSavedFocus(*layers.Top()) && !layers.Top()->saved_focus_from_empty);
    CHECK(layers.Remove(kModalA.id, &focus, &valid_registry) && NoSavedFocus(*layers.Top()));
    CHECK(layers.Pop(&focus, &valid_registry) && focus.Focused() == kInvalidWidgetId);
  }
  return true;
}

bool TransitionState() {
  SnapshotTransition transition;
  CHECK(!transition.Active() && transition.Progress() == 1.0f && !transition.Step(16));
  CHECK(transition.Kind() == TransitionKind::kSlideLeft);
  constexpr std::array kinds{TransitionKind::kNone, TransitionKind::kFade,
                             TransitionKind::kSlideLeft, TransitionKind::kSlideRight,
                             TransitionKind::kSlideUp, TransitionKind::kSlideDown,
                             TransitionKind::kScaleFade};
  for (TransitionKind kind : kinds) {
    transition.Start({.kind = kind, .spring = {.stiffness = 180.0f, .damping = 6.0f}});
    CHECK(transition.Kind() == kind && transition.Config().spring.damping == 6.0f);
    CHECK(transition.Active() == (kind != TransitionKind::kNone));
    CHECK(transition.Progress() == (kind == TransitionKind::kNone ? 1.0f : 0.0f));
    SpringState reference{.value = transition.Progress(), .target = 1.0f,
                          .active = transition.Active()};
    bool overshot = false;
    for (int step = 0; step < 600 && transition.Active(); ++step) {
      CHECK(transition.Step(16) == reference.Step(16, transition.Config().spring));
      CHECK(transition.Progress() == reference.value && transition.Active() == reference.active);
      overshot |= transition.Progress() > 1.0f;
    }
    CHECK(overshot == (kind != TransitionKind::kNone));
    CHECK(!transition.Active() && transition.Progress() == 1.0f && !transition.Step(16));
  }

  transition.Start();
  transition.Cancel();
  CHECK(!transition.Active() && transition.Progress() == 1.0f && !transition.Step(16));
  transition.Start();
  transition.Finish();
  CHECK(!transition.Active() && transition.Progress() == 1.0f && !transition.Step(16));
  transition.Start({.spring = {.stiffness = 0.0f}});
  CHECK(transition.Active() && transition.Step(0));
  CHECK(!transition.Active() && transition.Progress() == 1.0f);
  return true;
}

bool SlideGeometry() {
  struct Slide {
    TransitionKind kind;
    float x;
    float y;
  };
  constexpr Slide slides[]{{TransitionKind::kSlideLeft, -4.0f, 0.0f},
                           {TransitionKind::kSlideRight, 4.0f, 0.0f},
                           {TransitionKind::kSlideUp, 0.0f, -3.0f},
                           {TransitionKind::kSlideDown, 0.0f, 3.0f}};
  DrawCmd commands[2]{};
  DisplayList list(commands, 2);
  Canvas canvas(list, {0, 0, 20, 20});
  const Rect viewport{7, 8, 4, 3};
  for (const Slide& slide : slides) {
    list.Clear();
    SnapshotTransition transition;
    transition.Start({.kind = slide.kind, .sample = SampleMode::kNearest, .dither = true});
    CHECK(transition.Step(32));
    const float progress = transition.Progress();
    CHECK(progress > 0.0f && progress < 1.0f);
    CHECK(transition.Compose(canvas, 10, viewport, kSnapshot, kSnapshot, 15, 16));
    CHECK(list.Count() == 2 && commands[0].id == 10 && commands[1].id == 11);
    CHECK(commands[0].content_version == 15 && commands[1].content_version == 16);
    CHECK(commands[0].dither && commands[1].dither);
    const auto& from = commands[0].payload.blit_surface;
    const auto& to = commands[1].payload.blit_surface;
    CHECK(from.src.data == kImage && to.src.data == kImage);
    CHECK(from.opacity == 255 && to.opacity == 255);
    CHECK(Near(from.transform.tx, viewport.x + slide.x * progress));
    CHECK(Near(from.transform.ty, viewport.y + slide.y * progress));
    CHECK(Near(to.transform.tx, viewport.x - slide.x * (1.0f - progress)));
    CHECK(Near(to.transform.ty, viewport.y - slide.y * (1.0f - progress)));
  }
  return true;
}

bool FadeAndScaleGeometry() {
  DrawCmd commands[2]{};
  DisplayList list(commands, 2);
  Canvas canvas(list, {0, 0, 20, 20});
  const Rect viewport{5, 7, 7, 5};
  SnapshotTransition transition;
  transition.Start({.kind = TransitionKind::kFade});
  CHECK(transition.Compose(canvas, 1, viewport, {}, kSnapshot) && list.Count() == 0);
  CHECK(transition.Step(64));
  const auto alpha = static_cast<uint8_t>(std::lround(transition.Progress() * 255.0f));
  CHECK(alpha > 0 && alpha < 255);
  CHECK(transition.Compose(canvas, 1, viewport, kSnapshot, kSnapshot) && list.Count() == 2);
  CHECK(commands[0].payload.blit_surface.opacity == 255);
  CHECK(commands[1].payload.blit_surface.opacity == alpha);
  list.Clear();
  CHECK(transition.Compose(canvas, 1, viewport, kSnapshot, {}) && list.Count() == 1);
  CHECK(commands[0].id == 1 && commands[0].payload.blit_surface.opacity == 255 - alpha);
  list.Clear();
  CHECK(transition.Compose(canvas, 1, viewport, {}, kSnapshot) && list.Count() == 1);
  CHECK(commands[0].id == 2 && commands[0].payload.blit_surface.opacity == alpha);

  constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
  constexpr float kInf = std::numeric_limits<float>::infinity();
  for (float scale_from : {0.0f, -1.0f, kNaN, kInf, 0.05f, 3.0f}) {
    list.Clear();
    transition.Start({.kind = TransitionKind::kScaleFade, .scale_from = scale_from});
    CHECK(transition.Step(64));
    CHECK(transition.Compose(canvas, 1, viewport, kSnapshot, kSnapshot) && list.Count() == 2);
    const auto& to = commands[1].payload.blit_surface;
    const float start = scale_from == 0.05f ? 0.1f : (scale_from == 3.0f ? 2.0f : 0.92f);
    const float scale = start + (1.0f - start) * transition.Progress();
    CHECK(to.opacity == alpha && commands[0].payload.blit_surface.opacity == 255);
    CHECK(Near(to.transform.a, scale) && Near(to.transform.d, scale));
    CHECK(Near(to.transform.tx, viewport.x + (viewport.width - kSnapshot.width * scale) * 0.5f));
    CHECK(Near(to.transform.ty, viewport.y + (viewport.height - kSnapshot.height * scale) * 0.5f));
  }
  list.Clear();
  transition.Finish();
  CHECK(transition.Compose(canvas, 1, viewport, {}, kSnapshot) && list.Count() == 1);
  const auto& matrix = commands[0].payload.blit_surface.transform;
  CHECK(matrix.a == 1.0f && matrix.d == 1.0f && matrix.tx == 6.5f && matrix.ty == 8.0f);
  return true;
}

bool PremultipliedFadeReplay() {
  constexpr uint32_t kSolidRed = 0xffff0000;
  constexpr uint32_t kFrom[]{kSolidRed, kSolidRed, kSolidRed, kSolidRed, kSolidRed, kSolidRed};
  constexpr uint32_t kTo[]{0x80000080, 0};
  uint32_t pixels[8 * 8]{};
  Surface target = Surface::FromArgb8888(pixels, 8, 8, 8);
  DrawCmd commands[2]{};
  DisplayList list(commands, 2);
  Canvas canvas(list, {0, 0, 8, 8});
  SnapshotTransition transition;
  transition.Start({.kind = TransitionKind::kFade});
  transition.Finish();
  CHECK(transition.Compose(canvas, 1, {2, 3, 2, 2}, SurfaceView::FromArgb8888(kFrom, 3, 2, 3),
                           SurfaceView::FromArgb8888(kTo, 2, 1, 2)));
  SoftwareRasterizer rasterizer;
  CHECK(RenderToSurface(rasterizer, target, list) == RenderStatus::kOk);
  CHECK(target.RowArgb8888(3)[2] == 0xff7f0080 && target.RowArgb8888(3)[3] == kSolidRed);
  CHECK(target.RowArgb8888(4)[2] == kSolidRed && target.RowArgb8888(4)[3] == kSolidRed);
  CHECK(target.RowArgb8888(3)[1] == 0 && target.RowArgb8888(3)[4] == 0);
  return true;
}

bool ParentTransformsAndDeviceClip() {
  constexpr int16_t kW = 120;
  constexpr int16_t kH = 24;
  uint16_t pixels[kW * kH]{};
  Surface target{pixels, kW, kH, kW};
  SoftwareRasterizer rasterizer;
  DrawCmd command{};
  DisplayList list(&command, 1);
  Canvas canvas(list, {0, 0, kW, kH});
  SnapshotTransition transition;
  transition.Start({.kind = TransitionKind::kNone, .sample = SampleMode::kNearest});
  const Rect viewport{2, 3, 2, 2};

  const auto verify = [&](const Matrix2D& parent, const Rect& clip, float x, float y, float scale,
                          bool fast, Point first_pixel) {
    list.Clear();
    CHECK(canvas.PushTransform(parent));
    CHECK(transition.Compose(canvas, 10, viewport, kSnapshot, kSnapshot));
    CHECK(canvas.PopTransform() && list.Count() == 1 && command.id == 11);
    CHECK(command.clip.x == clip.x && command.clip.y == clip.y &&
          command.clip.width == clip.width && command.clip.height == clip.height);
    const auto& blit = command.payload.blit_surface;
    CHECK(blit.transform.a == scale && blit.transform.d == scale);
    CHECK(blit.transform.tx == x && blit.transform.ty == y);
    CHECK(blit.sample_mode == (fast ? SampleMode::kBilinear : SampleMode::kNearest));
    CHECK(blit.edge_mode == (fast ? EdgeMode::kTransparent : EdgeMode::kClamp));

    CHECK(RenderToSurface(rasterizer, target, list, Color::FromHex(0x0000ff)) == RenderStatus::kOk);
    CHECK(target.RowPtr(first_pixel.y)[first_pixel.x] == kRed);
    CHECK(target.RowPtr(clip.Bottom() - 1)[clip.Right() - 1] == kRed);
    CHECK(target.RowPtr(first_pixel.y)[clip.x - 1] == kBlue);
    CHECK(target.RowPtr(first_pixel.y)[clip.Right()] == kBlue);
    CHECK(target.RowPtr(clip.y - 1)[first_pixel.x] == kBlue);
    CHECK(target.RowPtr(clip.Bottom())[first_pixel.x] == kBlue);
    CHECK(canvas.Clip().width == kW && canvas.Clip().height == kH);
    return true;
  };
  CHECK(verify(Matrix2D::Translate(100, 0), {102, 3, 2, 2}, 102, 3, 1, true, {102, 3}));
  CHECK(verify(Matrix2D::Translate(0.75f, 0), {2, 3, 3, 2}, 2.75f, 3, 1, false, {3, 3}));
  CHECK(verify(Matrix2D::Scale(2, 2), {4, 6, 4, 4}, 4, 6, 2, false, {4, 6}));

  list.Clear();
  CHECK(canvas.PushTransform(Matrix2D::Scale(0, 0)));
  CHECK(transition.Compose(canvas, 10, viewport, kSnapshot, kSnapshot) && list.Count() == 0);
  CHECK(canvas.PopTransform() && canvas.PushTransform({1, 1, 1, 1}));
  CHECK(!transition.Compose(canvas, 10, viewport, kSnapshot, kSnapshot) && list.Count() == 0);
  CHECK(canvas.Clip().width == kW && canvas.Clip().height == kH && canvas.PopTransform());
  return true;
}

bool WideViewportSurvivesParentTranslation() {
  constexpr Rect kLocal{32765, 0, 8, 4};
  constexpr auto kParent = Matrix2D::Translate(-32760, 0);
  const Rect device = kParent.TransformBounds(kLocal);
  CHECK(device.x == 5 && device.y == 0 && device.width == 8 && device.height == 4);
  std::array<uint16_t, 32> snapshot_pixels;
  snapshot_pixels.fill(kRed);
  const auto snapshot = SurfaceView::FromRgb565(snapshot_pixels.data(), 8, 4, 8);
  DrawCmd command{};
  DisplayList list(&command, 1);
  Canvas canvas(list, {0, 0, 16, 6});
  SnapshotTransition transition;
  transition.Start({.kind = TransitionKind::kNone});
  CHECK(canvas.PushTransform(kParent) && transition.Compose(canvas, 1, kLocal, {}, snapshot));
  CHECK(canvas.PopTransform() && list.Count() == 1 && command.clip.x == device.x &&
        command.clip.width == device.width && command.clip.height == device.height);
  std::array<uint16_t, 16 * 6> pixels{};
  const Surface target{pixels.data(), 16, 6, 16};
  SoftwareRasterizer rasterizer;
  CHECK(RenderToSurface(rasterizer, target, list, Color::FromHex(0x0000ff)) == RenderStatus::kOk);
  for (int16_t y = 0; y < target.height; ++y) {
    for (int16_t x = 0; x < target.width; ++x) {
      CHECK(target.RowPtr(y)[x] == (device.Contains({x, y, 1, 1}) ? kRed : kBlue));
    }
  }
  return true;
}

bool RecordingFailureAndClipRestoration() {
  DrawCmd commands[4]{};
  const Rect viewport{2, 2, 4, 3};
  DisplayList list(commands, 4);
  Canvas canvas(list, {0, 0, 20, 20});
  SnapshotTransition transition;
  for (std::size_t i = 0; i < Canvas::kMaxClipStackDepth; ++i) {
    CHECK(canvas.PushClip({1, 1, 18, 18}));
  }

  transition.Start({.kind = TransitionKind::kNone});
  CHECK(transition.Compose(canvas, 10, viewport, {}, {}));
  CHECK(transition.Compose(canvas, 10, viewport, kSnapshot, {}));
  CHECK(transition.Compose(canvas, 10, {}, kSnapshot, kSnapshot));
  CHECK(!transition.Compose(canvas, 10, viewport, {}, kSnapshot));
  transition.Start({.kind = TransitionKind::kFade});
  CHECK(transition.Compose(canvas, 10, viewport, {}, kSnapshot));
  CHECK(!transition.Compose(canvas, 10, viewport, kSnapshot, kSnapshot) && list.Count() == 0);
  for (std::size_t i = 0; i < Canvas::kMaxClipStackDepth; ++i) {
    CHECK(canvas.PopClip());
  }
  CHECK(!canvas.PopClip());

  transition.Finish();
  DrawCmd single{};
  DisplayList one_slot(&single, 1);
  Canvas limited(one_slot, {0, 0, 20, 20});
  CHECK(!transition.Compose(limited, 10, viewport, kSnapshot, kSnapshot));
  CHECK(one_slot.Count() == 1 && single.id == 10 && limited.Clip().width == 20);
  CHECK(!transition.Compose(limited, 30, viewport, {}, kSnapshot) && one_slot.Count() == 1);

  CHECK(canvas.FillRect(11, viewport, Color::FromHex(0)));
  CHECK(!transition.Compose(canvas, 10, viewport, kSnapshot, kSnapshot));
  CHECK(list.Count() == 2 && commands[1].id == 10 && canvas.Clip().width == 20);
  CHECK(!transition.Compose(canvas, 11, viewport, kSnapshot, kSnapshot));
  CHECK(list.Count() == 2 && list.FindById(12) == nullptr && canvas.Clip().width == 20);

  constexpr uint32_t kMax = std::numeric_limits<uint32_t>::max();
  CHECK(transition.Compose(canvas, kMax, viewport, kSnapshot, kSnapshot));
  CHECK(list.Count() == 4 && commands[2].id == kMax - 1 && commands[3].id == kMax);
  return true;
}

}

bool RunTests() {
  return LayerStorageAndOrder() && ModalInputAndNavigation() && FocusCaptureAndHostRestore() &&
         MiddleModalFocusChain() && DeletedOwnerAndFocusAboveModal() &&
         EmptyFocusChainRequiresSuccessfulCapture() &&
         OutsideTapDismissesOnlyTopModal() && TransitionState() && SlideGeometry() &&
         FadeAndScaleGeometry() && PremultipliedFadeReplay() && ParentTransformsAndDeviceClip() &&
         WideViewportSurvivesParentTranslation() && RecordingFailureAndClipRestoration();
}
