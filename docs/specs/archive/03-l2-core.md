# Spec 03: L2 Headless 控件骨架与响应式基础层（`mcui::core`）

* **Spec 编号**：`03-l2-core`
* **状态**：`Accepted`
* **目标阶段**：Phase 3
* **依赖的已验收 Spec**：`01-l1-render-core`（`Accepted`）、`02-gfx-and-wasm`（`Accepted`）
* **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/ARCHITECTURE.md`、`docs/specs/01-l1-render-core.md`
* **编码约束提醒**：Google C++20（`-fno-exceptions -fno-rtti`）、`snake_case.h/.cc`、**非 `examples/` 严禁写任何注释**、`mcui::core` 全生命周期零动态堆分配、严格单向依赖（`mcui::core` 仅依赖 `mcui::render` 基础几何类型，严禁包含光栅化/绘制实现或视觉主题）。

## 1. 范围与非目标

### 本阶段必须交付
1. CMake 新增独立静态库 Target `mcui_core`（别名 `mcui::core`），`PUBLIC` 链接 `mcui::render`。
2. `mcui::core` 完整 Headless 基础模块（零堆分配、零视觉样式）：
   * 编译期 `WidgetId` 与作用域 `IdStack`（`id.h`）
   * 侵入式零堆分配 `Observable<T>` 与通用 `Binding<T>`（`observable.h`）
   * MCU 统一输入事件（触摸 + 实体键 + 旋钮）与 `GestureRecognizer`（`input.h`、`gesture.h`）
   * 扁平 `HitRegistry` 命中表与 `FocusManager` 焦点环导航（`hit_test.h`、`focus.h`）
   * `SpringState`、`ScrollState` 与固定容量 `UiStateStore`（支持 `NeedsFrame()` 空闲休眠判定）（`animator.h`、`state_store.h`）
   * Headless 交互原语：`ClickableBehavior`、`ToggleableBehavior`、`RangeBehavior`（`behaviors.h`）
3. 单元测试（`tests/unit/`）：
   * `test_observable.cc`、`test_input_gesture.cc`、`test_focus_hit.cc`、`test_animator_behaviors.cc`，接入 `ctest --preset headless`。
4. 纯 L2 + L1 示例（`examples/l2_headless_panel/`，允许简洁引导注释）：
   * 演示宿主以普通结构体 + `Observable<float>` 驱动自定义开关、滑条与长按确认按钮，经 `HeadlessBackend` 输出交互前后的 PNG 与诊断统计，并验证动画收敛后 `HasActiveAnimations() == false` 进入空闲休眠。

### 本阶段明确不做（Non-Goals）
* 不引入 `Clay` 布局库（显式 `Rect` 优先，Clay 适配器作为后续可选扩展）。
* 不实现任何 L3 视觉控件、`Theme` 或 `PageBuilder`（属于 Phase 4 `04-l3-kit`）。
* 不在 `mcui::core` 内编写任何像素绘制或 `Canvas` 调用逻辑。

## 2. 目录与文件清单

```text
mooncake-ui/
├── CMakeLists.txt                            (更新: 新增 mcui_core、L2 示例与 4 组单测)
├── include/mooncake_ui/core/
│   ├── id.h                                  (新增)
│   ├── observable.h                          (新增)
│   ├── input.h                               (新增)
│   ├── gesture.h                             (新增)
│   ├── hit_test.h                            (新增)
│   ├── focus.h                               (新增)
│   ├── animator.h                            (新增)
│   ├── state_store.h                         (新增)
│   └── behaviors.h                           (新增)
├── src/core/
│   ├── id.cc                                 (新增)
│   ├── observable.cc                         (新增)
│   ├── gesture.cc                            (新增)
│   ├── hit_test.cc                           (新增)
│   ├── focus.cc                              (新增)
│   ├── animator.cc                           (新增)
│   ├── state_store.cc                        (新增)
│   └── behaviors.cc                          (新增)
├── examples/l2_headless_panel/
│   └── main.cc                               (新增)
└── tests/unit/
    ├── test_observable.cc                    (新增)
    ├── test_input_gesture.cc                 (新增)
    ├── test_focus_hit.cc                     (新增)
    └── test_animator_behaviors.cc            (新增)
```

## 3. 冻结的公开 API 与核心不变量

所有核心符号位于命名空间 `mcui::core`。

### 3.1 `id.h`

```cpp
using WidgetId = uint32_t;
constexpr WidgetId kInvalidWidgetId = 0;

constexpr WidgetId HashId(const char* name);
constexpr WidgetId CombineId(WidgetId parent, uint32_t child);

class IdStack {
 public:
  static constexpr std::size_t kMaxDepth = 16;

  bool Push(const char* name);
  bool Push(uint32_t index);
  bool Pop();
  void Clear();
  WidgetId Current() const;
  WidgetId Resolve(const char* name) const;
  WidgetId Resolve(uint32_t index) const;
  std::size_t Depth() const;
};
```

* **不变量**：
  * `HashId` 使用 32 位 FNV-1a（offset basis `2166136261u`，prime `16777619u`）；`name == nullptr || name[0] == '\0'` 返回 `kInvalidWidgetId`（`0`）；非空串若哈希结果恰好为 `0` 则映射为 `1`。
  * `CombineId(parent, child)` 在 `parent == kInvalidWidgetId` 时返回非零混合哈希；任意合法组合结果均不为 `0`（若为 `0` 映射为 `1`）。
  * `IdStack::Push` 满深度（`Depth() == kMaxDepth`）或 `name` 为空时返回 `false` 且不修改栈；`Pop` 空栈返回 `false`。
  * `Resolve(name)` 在空栈时等价于 `HashId(name)`；非空栈时返回 `CombineId(Current(), HashId(name))`（若 `name` 为空则返回 `kInvalidWidgetId`）。

### 3.2 `observable.h`

```cpp
using NotifyCallback = void (*)(void* user_data);

class ObservableBase;

class ObserverNode {
 public:
  ObserverNode() = default;
  ObserverNode(NotifyCallback callback, void* user_data);
  ~ObserverNode();

  ObserverNode(const ObserverNode&) = delete;
  ObserverNode& operator=(const ObserverNode&) = delete;
  ObserverNode(ObserverNode&&) = delete;
  ObserverNode& operator=(ObserverNode&&) = delete;

  void SetCallback(NotifyCallback callback, void* user_data);
  void Detach();
  bool Attached() const;
};

class ObservableBase {
 public:
  ObservableBase() = default;
  ~ObservableBase();

  ObservableBase(const ObservableBase&) = delete;
  ObservableBase& operator=(const ObservableBase&) = delete;

  void Subscribe(ObserverNode& node);
  void Unsubscribe(ObserverNode& node);
  std::size_t ObserverCount() const;

 protected:
  void NotifyAll();
};

template <typename T>
class Observable : public ObservableBase {
 public:
  explicit Observable(T initial = {});

  const T& Get() const;
  bool Set(const T& value);
};

template <typename T>
class Binding {
 public:
  using Getter = T (*)(const void* ctx);
  using Setter = void (*)(void* ctx, const T& value);

  Binding() = default;
  static Binding FromObservable(Observable<T>& obs);
  static Binding FromPointer(T* ptr);
  static Binding FromCallbacks(void* ctx, Getter getter, Setter setter = nullptr);

  bool Valid() const;
  bool ReadOnly() const;
  T Get() const;
  bool Set(const T& value) const;
};
```

* **不变量**：
  * `ObserverNode` 与 `ObservableBase` 构成侵入式双向链表，**全程零堆分配**。
  * **双向析构安全**：无论 `ObserverNode` 先析构还是 `ObservableBase` 先析构，双方指针均自动清零摘链，绝不产生悬空指针。
  * `Subscribe(node)` 若 `node` 已挂载于任何 `ObservableBase`（包括自身），先自动 `Detach()` 再挂入，防止重复入链或环链。
  * **回调重入安全**：`NotifyAll()` 遍历链表时必须先缓存 `next` 指针再调用当前节点的回调，允许回调内部安全调用 `node.Detach()` 或 `Unsubscribe(node)`。
  * `Observable<T>::Set(value)` 仅当 `!(value == value_)` 时更新值、调用 `NotifyAll()` 并返回 `true`；值未变化时返回 `false` 且不通知。
  * `Binding<T>::Get()` 在 `!Valid()` 时返回 `T{}`；`Set()` 在 `!Valid() || ReadOnly()` 时返回 `false`。

### 3.3 `input.h` & `gesture.h`

```cpp
enum class InputEventType : uint8_t {
  kPointerDown = 0,
  kPointerMove = 1,
  kPointerUp = 2,
  kKeyDown = 3,
  kKeyUp = 4,
  kEncoderDelta = 5,
  kEncoderClick = 6,
};

enum class KeyCode : uint16_t {
  kNone = 0,
  kUp = 1,
  kDown = 2,
  kLeft = 3,
  kRight = 4,
  kSelect = 5,
  kBack = 6,
  kMenu = 7,
  kUser0 = 100,
  kUser1 = 101,
  kUser2 = 102,
  kUser3 = 103,
};

struct InputEvent {
  InputEventType type = InputEventType::kPointerDown;
  uint32_t timestamp_ms = 0;
  render::Point pos{};
  KeyCode key = KeyCode::kNone;
  int16_t encoder_delta = 0;
};

enum class GestureType : uint8_t {
  kNone = 0,
  kTap = 1,
  kLongPressProgress = 2,
  kLongPress = 3,
  kDragStart = 4,
  kDragMove = 5,
  kDragEnd = 6,
  kSwipe = 7,
  kEdgeSwipe = 8,
};

enum class SwipeDirection : uint8_t {
  kNone = 0,
  kLeft = 1,
  kRight = 2,
  kUp = 3,
  kDown = 4,
};

struct GestureConfig {
  int16_t drag_threshold_px = 8;
  uint32_t long_press_ms = 600;
  int16_t swipe_min_distance_px = 36;
  uint32_t swipe_max_duration_ms = 350;
  int16_t edge_margin_px = 20;
};

struct GestureEvent {
  GestureType type = GestureType::kNone;
  render::Point start_pos{};
  render::Point pos{};
  render::Point delta{};
  SwipeDirection direction = SwipeDirection::kNone;
  float progress = 0.0f;
  uint32_t elapsed_ms = 0;
};

class GestureRecognizer {
 public:
  explicit GestureRecognizer(render::Size viewport, GestureConfig config = {});

  void Reset();
  std::size_t ProcessPointer(const InputEvent& event,
                             GestureEvent* out_events,
                             std::size_t max_out);
  std::size_t Tick(uint32_t now_ms,
                   GestureEvent* out_events,
                   std::size_t max_out);
  bool IsPointerDown() const;
  bool IsDragging() const;
};
```

* **确定性状态机不变量**：
  * 仅处理 `kPointerDown`、`kPointerMove`、`kPointerUp`，其他 `InputEventType` 返回 `0`。
  * `kPointerDown`：记录 `start_pos`、`last_pos`、`down_time_ms`，清除 `dragging` 与 `long_press_fired`。
  * `kPointerMove`（仅在按下状态生效）：
    * 未进入拖拽且 `!long_press_fired` 时，若 `max(|pos.x - start_pos.x|, |pos.y - start_pos.y|) >= drag_threshold_px`，置 `dragging = true` 并依次输出 `kDragStart`（`delta = pos - start_pos`）与 `kDragMove`（`delta = pos - last_pos`）。
    * 已进入拖拽时输出 `kDragMove`（`delta = pos - last_pos`）。
    * 更新 `last_pos = pos`。
  * `Tick(now_ms)`（仅在按下、未拖拽且 `!long_press_fired` 且 `long_press_ms > 0` 时生效）：
    * 计算 `elapsed = now_ms >= down_time_ms ? now_ms - down_time_ms : 0`、`progress = min(1.0f, float(elapsed) / float(long_press_ms))`。
    * 输出 `kLongPressProgress`；若 `elapsed >= long_press_ms`，置 `long_press_fired = true` 并额外输出 `kLongPress`。
  * `kPointerUp`（仅在按下状态生效）：
    * 若 `dragging`：输出 `kDragEnd`；同时计算总位移 `dx = pos.x - start_pos.x`、`dy = pos.y - start_pos.y` 与主方向（`|dx| >= |dy|` 选水平，否则选垂直）。若主方向距离 `>= swipe_min_distance_px` 且 `elapsed <= swipe_max_duration_ms`，判定是否为边缘滑动（`kDown` 且 `start_pos.y < edge_margin_px`；`kUp` 且 `start_pos.y >= viewport.height - edge_margin_px`；`kRight` 且 `start_pos.x < edge_margin_px`；`kLeft` 且 `start_pos.x >= viewport.width - edge_margin_px`），输出 `kEdgeSwipe` 或 `kSwipe`。
    * 若 `!dragging && !long_press_fired`：输出 `kTap`。
    * 复位按下状态。
  * 若 `out_events == nullptr || max_out == 0`，状态机仍正常更新但返回 `0`，严禁越界写。

### 3.4 `hit_test.h` & `focus.h`

```cpp
struct HitEntry {
  WidgetId id = kInvalidWidgetId;
  render::Rect bounds{};
  uint8_t z_layer = 0;
  bool focusable = false;
  bool enabled = true;
};

class HitRegistry {
 public:
  HitRegistry() = default;
  HitRegistry(HitEntry* storage, std::size_t capacity);

  void Clear();
  bool Register(const HitEntry& entry);
  std::size_t Count() const;
  const HitEntry* Data() const;
  const HitEntry* FindById(WidgetId id) const;
  WidgetId HitTest(render::Point p) const;
};

class FocusManager {
 public:
  WidgetId Focused() const;
  bool SetFocus(WidgetId id, const HitRegistry& registry);
  void ClearFocus();
  WidgetId Sync(const HitRegistry& registry);
  WidgetId MoveNext(const HitRegistry& registry);
  WidgetId MovePrev(const HitRegistry& registry);
  WidgetId HandleNavigation(const InputEvent& event, const HitRegistry& registry);
};
```

* **不变量**：
  * `HitRegistry::Register` 拒绝 `entry.id == kInvalidWidgetId`、`entry.bounds.Empty()`、满容量或重复 `id`，返回 `false`。
  * `HitTest(p)` 返回所有 `enabled == true` 且包含 `p`（`x <= p.x < Right()` 且 `y <= p.y < Bottom()`）的条目中 `(z_layer, index)` 最大的 `WidgetId`；无命中返回 `kInvalidWidgetId`。
  * `FocusManager` 仅聚焦 `enabled && focusable` 的条目：`Sync` 若当前焦点已失效则清除为 `kInvalidWidgetId`；`MoveNext` / `MovePrev` 在有效可聚焦条目中循环移动（无有效项返回 `kInvalidWidgetId`）；`HandleNavigation` 将 `kRight`/`kDown` 或 `encoder_delta > 0` 映射为 `MoveNext`，将 `kLeft`/`kUp` 或 `encoder_delta < 0` 映射为 `MovePrev`（按 `|encoder_delta|` 步进）。

### 3.5 `animator.h` & `state_store.h`

```cpp
struct SpringConfig {
  float stiffness = 180.0f;
  float damping = 22.0f;
  float rest_epsilon = 0.01f;
};

struct SpringState {
  float value = 0.0f;
  float velocity = 0.0f;
  float target = 0.0f;
  bool active = false;

  void SetTarget(float new_target);
  void SnapTo(float new_value);
  bool Step(uint32_t dt_ms, const SpringConfig& config = {});
};

struct ScrollConfig {
  float deceleration = 6.0f;
  float min_velocity = 5.0f;
  float max_overscroll = 40.0f;
  SpringConfig bounce_spring{};
};

struct ScrollState {
  float offset = 0.0f;
  float velocity = 0.0f;
  float min_offset = 0.0f;
  float max_offset = 0.0f;
  bool dragging = false;
  bool active = false;

  void SetRange(float min_val, float max_val);
  void BeginDrag();
  void DragBy(float delta, const ScrollConfig& config = {});
  void EndDrag(float release_velocity_px_per_sec);
  bool Step(uint32_t dt_ms, const ScrollConfig& config = {});
};

struct WidgetStateSlot {
  WidgetId id = kInvalidWidgetId;
  uint32_t last_frame = 0;
  SpringState spring{};
  ScrollState scroll{};
  bool pressed = false;
  bool hold_confirmed = false;
  uint32_t hold_elapsed_ms = 0;
};

class UiStateStore {
 public:
  UiStateStore() = default;
  UiStateStore(WidgetStateSlot* storage, std::size_t capacity);

  void Clear();
  void BeginFrame(uint32_t frame_index);
  void PruneStale(uint32_t max_idle_frames = 1);
  WidgetStateSlot* GetOrCreate(WidgetId id);
  WidgetStateSlot* Find(WidgetId id);
  const WidgetStateSlot* Find(WidgetId id) const;
  bool StepAll(uint32_t dt_ms,
               const SpringConfig& spring_cfg = {},
               const ScrollConfig& scroll_cfg = {});
  bool HasActiveAnimations() const;
  std::size_t Count() const;
};
```

* **不变量**：
  * **`Step` / `StepAll` 返回值语义**：统一表示**本次步进是否引起了状态变化（含精确归位的最后一帧）**，以便宿主渲染最后一帧；动画是否仍在运行统一由 `active` 与 `HasActiveAnimations()` 判定。
  * **`SpringState::Step(dt_ms)` 合法系数与稳定积分**：
    * 合法系数要求：`stiffness > 0`、`damping > 0`、`rest_epsilon > 0` 且均为有限浮点数（`std::isfinite`）。若任一系数非法（含 `stiffness <= 0` 或 `damping <= 0` 或 `NaN`/`Inf`），或 `value`/`velocity`/`target` 非有限数，则立即安全归位（`value = std::isfinite(target) ? target : 0.0f; velocity = 0.0f; active = false`），绝不发散或死循环。
    * 稳定子步：将 `dt_ms` 拆分为不超过 `min(0.01f, 0.5f / sqrt(stiffness))` 秒的子步做半隐式欧拉积分（`accel = stiffness * (target - value) - damping * velocity`）；当 `|target - value| <= rest_epsilon && |velocity| <= rest_epsilon` 时精确对齐 `value = target, velocity = 0, active = false`。
  * **`ScrollState`**：
    * 若 `deceleration <= 0` 或非有限数，惯性阶段立即停止；`min_velocity` 与 `max_overscroll` 按 `>= 0` 钳位。
    * `dragging == false` 时：处于 `[min_offset, max_offset]` 内按指数阻尼 `velocity *= exp(-deceleration * dt)` 减速，低于 `min_velocity` 归零停止；越界时用 `bounce_spring` 弹回边界并精确归位。
  * `UiStateStore` 不拥有 `storage`，零堆分配；`GetOrCreate(id)` 刷新 `last_frame = current_frame_`，满容量或 `id == kInvalidWidgetId` 返回 `nullptr`。
  * `PruneStale(max_idle_frames)` 回收 `current_frame_ - slot.last_frame > max_idle_frames` 的槽位。
  * `HasActiveAnimations()` 返回是否存在任意 `slot.spring.active || slot.scroll.active`——供宿主驱动空闲休眠。

### 3.6 `behaviors.h`

```cpp
struct ClickableConfig {
  WidgetId id = kInvalidWidgetId;
  render::Rect bounds{};
  bool enabled = true;
  uint32_t hold_confirm_ms = 0;
};

struct ClickableResult {
  bool pressed = false;
  bool focused = false;
  float hold_progress = 0.0f;
  bool clicked = false;
  bool confirmed = false;
};

ClickableResult UpdateClickable(const ClickableConfig& config,
                                WidgetStateSlot* slot,
                                const InputEvent* input,
                                const GestureEvent* gesture,
                                uint32_t dt_ms,
                                bool is_focused);

struct ToggleableResult {
  bool checked = false;
  bool pressed = false;
  bool focused = false;
  bool changed = false;
};

ToggleableResult UpdateToggleable(const ClickableConfig& config,
                                  WidgetStateSlot* slot,
                                  const Binding<bool>& value,
                                  const InputEvent* input,
                                  const GestureEvent* gesture,
                                  uint32_t dt_ms,
                                  bool is_focused);

enum class Axis : uint8_t {
  kHorizontal = 0,
  kVertical = 1,
};

struct RangeConfig {
  WidgetId id = kInvalidWidgetId;
  render::Rect bounds{};
  float min_value = 0.0f;
  float max_value = 100.0f;
  float step = 0.0f;
  Axis axis = Axis::kHorizontal;
  bool enabled = true;
};

struct RangeResult {
  float value = 0.0f;
  float normalized = 0.0f;
  bool dragging = false;
  bool focused = false;
  bool changed = false;
};

RangeResult UpdateRange(const RangeConfig& config,
                        WidgetStateSlot* slot,
                        const Binding<float>& value,
                        const InputEvent* input,
                        const GestureEvent* gesture,
                        bool is_focused);
```

* **不变量**：
  * 所有 Behavior 均为纯无状态函数（仅读写调用方传入的 `WidgetStateSlot*` 与 `Binding<T>`），无任何像素绘制。
  * `UpdateClickable`：
    * 若 `!config.enabled`，复位 `slot->pressed = false, slot->hold_confirmed = false, slot->hold_elapsed_ms = 0` 并返回全零状态。
    * **普通点击模式（`hold_confirm_ms == 0`）**：支持原始触摸（`kPointerDown` 落在 `bounds` 内置 `pressed = true`；`kPointerUp` 落在 `bounds` 内且原为 `pressed` 触发 `clicked = true`）、派生手势（`kTap` 落在 `bounds` 内触发 `clicked = true`；调用方对同一次触摸在原始事件与 `kTap` 中二选一投递，不重复投递）以及焦点确认（`is_focused && (kKeyDown(kSelect) || kEncoderClick)`）。
    * **长按确认模式（`hold_confirm_ms > 0`）**：**仅由具备按下与松开生命周期的输入**（`kPointerDown`/`kPointerUp` 或 `is_focused && (kKeyDown(kSelect)/kKeyUp(kSelect))`）置位/清除 `pressed` 并累计 `hold_elapsed_ms += dt_ms`；`kTap` 与 `kEncoderClick` 不绕过长按阈值。当 `pressed && !hold_confirmed` 且 `hold_elapsed_ms >= hold_confirm_ms` 时置 `hold_confirmed = true` 并返回一次 `confirmed = true`；松开时清除 `pressed`、`hold_confirmed` 与 `hold_elapsed_ms`。
  * `UpdateToggleable` & `UpdateRange` 的 `changed` 统一语义：
    * **`changed` 严格定义为**：`value.Set(next)` 返回 `true` **且** 写后读回 `value.Get()` 确实与写入前不同（覆盖只读/无效 `Binding` 以及回调 setter 拒绝或裁剪写入的情况）。
  * `UpdateToggleable`：当内部 `UpdateClickable` 触发 `clicked` 或 `confirmed` 时尝试向 `Binding<bool>` 写入 `!prev_checked`，按上述统一语义返回 `changed` 与最新 `checked`。
  * `UpdateRange`：
    * `max_value <= min_value` 或 `!config.enabled` 时只读返回当前值，不修改绑定。
    * 触摸在 `bounds` 内按下或拖拽（`kPointerDown`/`kPointerMove` 或 `kDragStart`/`kDragMove`）按轴向坐标线性映射至 `[min_value, max_value]`；焦点状态下 `kEncoderDelta` / `kLeft`/`kRight`（水平）或 `kUp`/`kDown`（垂直）按 `step > 0 ? step : (max - min) / 20.0f` 增减。
    * 若 `step > 0`，对结果按 `min_value + round((v - min_value) / step) * step` 量化并裁剪到 `[min_value, max_value]`，按统一语义写入并返回 `changed`。

## 4. 边界条件与错误处理

* **编译与零堆红线范围**：`mcui::core`（`include/mooncake_ui/core/` 与 `src/core/`）在 `-Wall -Wextra -fno-exceptions -fno-rtti` 下零警告编译，且**全生命周期零动态堆分配**；示例 `examples/l2_headless_panel/` 复用既有 `HeadlessBackend` 导出诊断，不改动 Phase 1 后端契约。
* **空指针与非法参数防御**：所有接收指针参数的函数（`slot == nullptr`、`input == nullptr`、`gesture == nullptr`、`storage == nullptr`）均必须安全处理，绝不崩溃或越界。
* **时间回绕/大 `dt_ms`**：`SpringState::Step`、`ScrollState::Step` 与 `GestureRecognizer::Tick` 对 `dt_ms == 0` 或超大 `dt_ms`（如 5000ms）及非法物理系数均安全收敛，不出现 `NaN` / `Inf`。

## 5. 验收标准（Acceptance Criteria）

1. **编译与风格**：
   * `cmake --preset headless && cmake --build --preset headless --clean-first` 零警告通过。
   * 除 `examples/` 外，全部新增与修改的 C++/头文件 **0 条注释**。
   * `include/mooncake_ui/core/` 与 `src/core/` **0 动态堆分配**（无 `new`/`delete`/`malloc`/`free`/`std::vector`/`std::string`/`std::function`），且**不引入任何 `software_rasterizer.h` / `canvas.h` / `compositor.h`**（仅允许依赖 `types.h`）。
2. **单元测试全绿（`ctest --preset headless --output-on-failure`，共 9 组测试）**：
   * 原有 5 组测试全部保持通过。
   * `test_observable`：验证 `IdStack` 作用域隔离与深度上限、`Observable<T>` 仅值变化时通知、先析构 `ObserverNode` 与先析构 `Observable` 两种顺序均无悬空指针、回调内自摘链重入安全、`Binding<T>` 三种构造方式（`FromObservable` / `FromPointer` / `FromCallbacks`）。
   * `test_input_gesture`：验证 `Tap`、拖拽阈值与 `DragStart/Move/End`、`LongPressProgress` 与单次 `LongPress`、`Swipe` 与四向 `EdgeSwipe` 判定。
   * `test_focus_hit`：验证 `HitRegistry` 按 `(z_layer, index)` 命中顶层、禁用项跳过、`FocusManager` 按键/旋钮循环导航与焦点失效后 `Sync` 恢复。
   * `test_animator_behaviors`：验证 `SpringState`（含非法系数 `stiffness <= 0` 立即归位与末帧 `Step` 返回 `true` 同时 `active == false`）与 `ScrollState`（含越界回弹）在任意 `dt_ms` 下无 `NaN` 且最终 `active == false`、`UiStateStore::PruneStale` 回收、`Clickable`（含长按模式拒绝 `kTap`/`kEncoderClick` 绕过与单次 `confirmed`）、`Toggleable` 与 `Range`（含只读绑定返回 `changed == false`、拖拽 + 旋钮 + `step` 量化）全行为。
3. **无头示例闭环**：
   * 运行 `l2_headless_panel` 示例，验证交互更新 `Observable`、触发动画并最终 `HasActiveAnimations() == false`，成功导出交互前后 PNG 与统计 JSON。

## 6. 变更日志（Changelog）

* **2026-11-21（Accepted）**：架构侧完成 Phase 3 全项实测验收（零警告编译、9/9 单元测试全绿、`l2_headless_panel` 示例闭环通过且最终 `active_animations=false` / `needs_frame=false`、非 `examples/` 0 注释、`mcui::core` 0 堆分配与严格单向依赖），状态更新为 `Accepted`。
* **2026-11-21（Rev 2 — 裁决 4 项 `[SPEC_BLOCKER]`）**：
  1. 冻结 `SpringConfig` / `ScrollConfig` 合法系数范围、非法系数立即安全归位规则与稳定子步上限；明确 `Step` / `StepAll` 的 `bool` 返回值表示本次步进是否引起状态变化（含末帧归位），动画活跃状态由 `active` / `HasActiveAnimations()` 判定。
  2. 明确 `UpdateClickable` 在 `hold_confirm_ms > 0` 时仅响应具备按下/松开生命周期的输入（`kTap` 与 `kEncoderClick` 不绕过长按），并在 `WidgetStateSlot` 中增加 `hold_confirmed` 标志；普通触摸由调用方在原始事件与 `kTap` 中二选一投递。
  3. 统一 `UpdateToggleable` 与 `UpdateRange` 的 `changed` 语义为“`Set` 返回 `true` 且写后读回值确实变化”，保证只读/无效/裁剪绑定行为一致。
  4. 明确零堆分配硬红线严格覆盖 `mcui::core` 全生命周期，示例 `l2_headless_panel` 正常复用既有 `HeadlessBackend`。
* **2026-11-21（Rev 1）**：冻结 Phase 3 `mcui::core` 全部 9 个公开头文件签名、侵入式响应式生命周期安全契约、全硬件输入/手势/焦点状态机、弹簧/滚动与空闲休眠机制及 Headless 交互原语，状态设为 `Ready`。
