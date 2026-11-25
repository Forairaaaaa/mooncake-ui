# Spec 31A：输入手势单槽长按与 Slider 裁剪值域修复

- **Spec 编号**：Spec 31A（`docs/specs/31-c152-field-hardening-roadmap.md` 首个切片）
- **状态**：`Accepted`（已验收归档至 `docs/specs/archive/`）
- **所属 Phase**：v1.8 Field Hardening（Slice 31A）
- **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/ARCHITECTURE.md`
- **依赖的已验收 Spec**：v1.7 基线（Spec 01–30，尤其是 Spec 03 L2 Core、Spec 09 ScrollView、Spec 28/29 模态与跨层加固）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 范围
本切片仅修复两处已实证的 L2/L3 输入交互正确性缺陷：
1. **L2 `GestureRecognizer::Tick` 单槽容量吞没 `kLongPress` Bug**：
   - 修复到达长按阈值且 `max_out == 1` 时只发出 `kLongPressProgress`、永久丢失 `kLongPress` 的问题；
   - 保持 `max_out >= 2` 与 `max_out == 0 || out_events == nullptr` 的既有契约不变，并补充针对性单测。
2. **L3 `PageBuilder::Slider` 滚动裁剪后取值失真 Bug**：
   - 在 `mcui::core::RangeConfig` 末尾新增可选指针 `const render::Rect* hit_bounds = nullptr;`，将“可见起拖/按下命中区”与“完整逻辑轨道值域区”解耦；
   - 更新 `mcui::core::UpdateRange` 与 `mcui::kit::PageBuilder::Slider`，确保 Slider 在 `ScrollView` 内半露出或全裁剪时，既不能在裁剪区外起拖，又在可见区点击/拖动时始终按完整逻辑轨道归一化取值。

### 1.2 非目标
* 不修改 `GestureRecognizer::ProcessPointer` 的单次事件上限或事件顺序（`ProcessPointer` 单次仍最多产生 2 个事件，如 `kDragStart` + `kDragMove` 或 `kDragEnd` + `kSwipe`/`kEdgeSwipe`）。
* 不修改 `Slider` 的默认视觉样式、外扩绘制裁剪行为或按下即取值策略（不做拖动阈值/松手提交扩展）。
* 不改变 `ScrollView` 对同轴 `kDragStart` 手势的既有滚动接管优先级（`scroll_->consumes_pointer` 清除子控件指针按压并拦截后续指针/手势）。
* 不触碰 L1 `mcui::render` 任何源码与头文件。

---

## 2. 目录与文件清单

仅允许修改以下文件：
* `include/mooncake_ui/core/behaviors.h`
* `src/core/behaviors.cc`
* `src/core/gesture.cc`
* `src/kit/builder.cc`
* `tests/unit/test_input_gesture.cc`
* `tests/unit/test_animator_behaviors.cc`
* `tests/unit/test_kit.cc`

> `include/mooncake_ui/core/gesture.h` 无需改动签名；严格遵守 `AGENTS.md` §3.1，非 `examples/` 代码禁止新增废话注释或 API 说明性注释（跨模块契约由本 Spec 承载）。

---

## 3. 公开 API、数据结构与核心不变量

### 3.1 L2 `GestureRecognizer::Tick` 契约（`src/core/gesture.cc`）
保持现有函数签名不变：
```cpp
std::size_t Tick(uint32_t now_ms, GestureEvent* out_events, std::size_t max_out);
```
核心行为与不变量：
1. 若 `!pointer_down_ || dragging_ || long_press_fired_ || config_.long_press_ms == 0`，返回 `0`。
2. 计算 `elapsed = Elapsed(now_ms)`、`progress = std::min(1.0f, static_cast<float>(elapsed) / config_.long_press_ms)`，并更新 `long_press_fired_ = elapsed >= config_.long_press_ms`。
3. 若 `out_events == nullptr || max_out == 0`，保持既有契约直接返回 `0`（不破坏 `test_input_gesture.cc` 既有空输出消费状态测试）。
4. 若未到达阈值（`!long_press_fired_`），写入 `out_events[0]` 为 `GestureType::kLongPressProgress` 并返回 `1`。
5. 若已到达阈值（`long_press_fired_`）：
   - 当 `max_out == 1`：将 `out_events[0]` 写为 `GestureType::kLongPress`（`progress == 1.0f`、`elapsed_ms == elapsed`、`start_pos == start_pos_`、`pos == last_pos_`），返回 `1`。
   - 当 `max_out >= 2`：保持既有顺序，`out_events[0]` 为 `GestureType::kLongPressProgress`（`progress == 1.0f`），`out_events[1]` 为 `GestureType::kLongPress`（同字段），返回 `2`。
6. 长按触发后，后续 `Tick()` 返回 `0`，抬手 `ProcessPointer(kPointerUp)` 不触发 `kTap` 且返回 `0`。

### 3.2 L2 `RangeConfig` 与 `UpdateRange` 契约（`include/mooncake_ui/core/behaviors.h`、`src/core/behaviors.cc`）
在 `RangeConfig` **结构体末尾**新增可选指针字段（保持全部既有聚合初始化 100% 向后兼容）：
```cpp
struct RangeConfig {
  WidgetId id = kInvalidWidgetId;
  render::Rect bounds{};
  float min_value = 0.0f;
  float max_value = 100.0f;
  float step = 0.0f;
  Axis axis = Axis::kHorizontal;
  bool enabled = true;
  const render::Rect* hit_bounds = nullptr;
};
```
核心行为与不变量：
1. 令 `const render::Rect& hit = config.hit_bounds != nullptr ? *config.hit_bounds : config.bounds;`。
2. **命中与起拖判定严格使用 `hit`**：
   - `GestureType::kDragStart` 仅当 `ContainsPoint(hit, gesture->start_pos)` 为真时置 `dragging = true` 并更新 `pos = gesture->pos`；
   - `InputEventType::kPointerDown` 仅当 `ContainsPoint(hit, input->pos)` 为真时置 `dragging = true`；
   - 当 `config.hit_bounds != nullptr` 且 `hit.Empty()`（例如被 `ScrollView` 完全裁剪不可见）时，`ContainsPoint(hit, ...)` 必为 `false`，不得起拖或触发数值变更。
3. **已捕获拖动中的移动判定**：
   - `GestureType::kDragMove` 且 `dragging == true`：沿用既有语义，不限制 `hit` 或 `bounds`，直接取 `pos = gesture->pos`，后续按完整 `config.bounds` 归一化并钳制至 `[min_value, max_value]`（支持捕获后拖到轨道两端甚至超出视口边界）；
   - `InputEventType::kPointerDown`（在 `hit` 内起拖当帧）与 `InputEventType::kPointerMove`（`dragging == true`）：检查 `ContainsPoint(config.bounds, input->pos)`，保留 `test_animator_behaviors.cc` 既有“原始 `kPointerMove` 移出 `config.bounds` 外不触发 `changed`”的契约，同时允许半裁剪起拖后继续拖向完整轨道 `config.bounds` 内的端点。
4. **值域归一化分母严格使用完整逻辑轨道 `config.bounds`**：
   - 水平轴使用 `config.bounds.x` 与 `config.bounds.width`，垂直轴使用 `config.bounds.y` 与 `config.bounds.height`，严禁使用 `hit` 替代分母。
5. **键盘与旋钮步进**：完全不受 `hit_bounds` 影响，焦点激活时按原步进逻辑运行。

### 3.3 L3 `PageBuilder::Slider` 契约（`src/kit/builder.cc`）
将 `PageBuilder::Slider` 中对 `core::UpdateRange` 的调用更新为传入完整逻辑矩形 `rect` 与可见命中框指针 `&route.hit_rect`：
```cpp
const auto state = core::UpdateRange(
    {id, rect, props.min_value, props.max_value, props.step, props.axis, props.enabled,
     &route.hit_rect},
    route.slot, props.value, route.input, route.gesture,
    props.enabled ? route.focused : HasFocus(id));
```
不变量：
* `PrepareInteraction` 注册到 `next_hits` 的仍为裁剪后的可见 `route.hit_rect`（不改变焦点与遮挡命中语义）；
* `Slider` 被 `ScrollView`（横向或纵向）部分裁剪时，同一逻辑轨道坐标点按下得到与全显时完全一致的 `value` 与 `normalized`；
* `Slider` 被裁剪遮挡的部分区域按下不能起拖；完全滚出视口（`route.hit_rect.Empty()`）时按下不能起拖；
* 保持 `ScrollView` 对同轴 `kDragStart` 手势的既有滚动接管优先级不变；当父 `ScrollView` 未接管拖动（例如异轴 `kDragStart`/`kDragMove`，或无滚动手势拦截的 `kPointerDown`/`kPointerMove`）时，Slider 捕获拖动后可沿完整逻辑轨道 `rect` 拖至两端。

---

## 4. 边界条件与错误处理

* 全程禁用 C++ 异常与 RTTI（`-fno-exceptions -fno-rtti`），无任何隐式堆分配。
* `config.bounds` 宽高为 `0` 或 `1` 时，`std::max(1, extent - 1)` 防止除零；`min_value >= max_value` 或非有限值维持原防御逻辑。
* `config.hit_bounds != nullptr` 且其指向空矩形（`width <= 0 || height <= 0`）时，不得回退到 `config.bounds`，必须判定为不可命中。
* `GestureRecognizer::Tick` 在 32 位时间戳自然回绕与时间倒退场景下，单槽与双槽行为均须保持正确。

---

## 5. 可执行验收标准（Acceptance Criteria）

1. **构建零警告**：
   ```bash
   cmake --preset headless
   cmake --build --preset headless
   ```
   全目标零警告编译通过。
2. **全量单测绿灯**：
   ```bash
   ctest --preset headless --output-on-failure
   ```
   全部测试项 100% 通过。
3. **新增必填单元测试用例**：
   - `tests/unit/test_input_gesture.cc`：新增单槽长按完整测试，覆盖阈值前（`kLongPressProgress`）、正好到阈值（`max_out == 1` 返回 `1` 且 `type == kLongPress && progress == 1.0f`）、重复 `Tick` 返回 `0`、松手返回 `0`、以及 32 位时间戳回绕下单槽触发 `kLongPress`；同时保留双槽与 `max_out == 0` 既有断言。
   - `tests/unit/test_animator_behaviors.cc`：新增 `RangeConfig::hit_bounds` 专项测试，覆盖：
     1) `hit_bounds == nullptr` 默认行为不变；
     2) `hit_bounds` 为 `bounds` 子集时，裁剪区外按下/起拖无效、可见区内按下按完整 `bounds` 归一化取值、捕获后 `kDragMove` 拖至端点及超界均正确钳制到 `min_value`/`max_value`；
     3) `hit_bounds` 指向空矩形时不可起拖，但聚焦状态下键盘/旋钮步进仍有效。
   - `tests/unit/test_kit.cc`：新增 `ScrollView` 内横向与纵向 `Slider` 裁剪测试，验证：
     1) 同一逻辑轨道触点在全显与半裁剪视口下得到完全相同的 `value` 与 `normalized`（例如宽 100 px、0–100 水平 Slider 在视口宽 100 与视口宽 50 下点同一轨道点 `(49, y)` 均得 `49.0f * 100.0f / 99.0f`，不再跳变到 `100.0f`）；
     2) 在 `ScrollView` 可见视口外的 Slider 区域按下不能起拖；
     3) 在父 `ScrollView` 未接管拖动时（例如异轴 `kDragStart`/`kDragMove`，或无滚动手势拦截的 `kPointerDown`/`kPointerMove`），捕获拖动后可继续拖到完整逻辑轨道端点；键盘/旋钮步进保持原值。
4. **合规自检**：
   - 确认所有修改文件无废话注释、无 TODO/FIXME、无注释掉的废弃代码；
   - 确认未破坏 `mcui::kit` → `mcui::core` → `mcui::render` 单向依赖；
   - 确认 `git diff` 仅包含第 2 节清单内文件，无临时产物残留。

---

## 6. 变更日志（Changelog）

* **2026-11-25（v1.1）**：裁决 `[SPEC_BLOCKER]`（采纳方案 1）：明确保留 `ScrollView` 对同轴 `kDragStart` 的既有滚动接管优先级，§3.3 与 §5 第 3 项的端点拖动验收仅适用于父 `ScrollView` 未接管拖动的场景（异轴 `kDragStart`/`kDragMove` 或无滚动手势拦截的 `kPointerDown`/`kPointerMove`）。
* **2026-11-25**：冻结 Spec 31A 为 `Ready`。
