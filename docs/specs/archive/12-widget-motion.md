# Spec 12: 可选控件弹簧动画体系（三层控制 + `SpringState` 接入 L3）

* **Spec 编号**：`12-widget-motion`
* **状态**：`Accepted`
* **目标阶段**：v0.6（将 L2 `SpringState` 接入 L3 高频控件，并支持全局/局部/单控件三级开关）
* **依赖的已验收 Spec**：`docs/specs/archive/01`–`11`（均已 `Accepted`）
* **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/ARCHITECTURE.md`、`docs/DESIGN_SYSTEM.md`
* **编码约束提醒**：Google C++20（`-fno-exceptions -fno-rtti`）、`snake_case.h/.cc`、**非 `examples/` 严禁写任何注释**、核心层零动态堆分配、严禁引入 GPL 依赖。

## 1. 范围与非目标

### 本阶段必须交付
1. **三层可选动画开关（零破坏向后兼容）**：
   * **整页级（`Theme`）**：在 `Theme` 末尾追加 `bool animate_widgets = false;` 与 `core::SpringConfig motion_spring{};`（默认 `false`，保持既有无头单测与静态快照 100% 兼容；彩色高帧率屏一键开启，墨水屏/低功耗模式零开销关闭）。
   * **局部作用域级（`PageBuilder`）**：新增语法糖 `WithMotion(bool enabled, Fn&& body)`（基于 `WithTheme` 栈上 RAII，零额外成员开销；弹簧物理参数统一由宿主整页通过 `StepAll(dt_ms, theme.motion_spring)` 控制，不增大 `WidgetStateSlot` 体积）。
   * **单控件级（`MotionMode`）**：在 `style.h` 新增 `enum class MotionMode : uint8_t { kInherit = 0, kDisabled = 1, kEnabled = 2 };`，并在 `SwitchProps`、`SegmentedControlProps`、`SliderProps`、`ProgressBarProps`、`ProgressArcProps` 末尾追加 `MotionMode motion = MotionMode::kInherit;`。
2. **首帧落位不乱飞（`WidgetStateSlot`）**：
   * 在 `mcui::core::WidgetStateSlot` 末尾追加 `bool spring_initialized = false;`。
   * 控件首次创建状态槽、或当前动画关闭时，一律 `SnapTo(target)` 精准落位（`spring.active = false`）；后续帧目标值变化且动画开启时，调用 `SetTarget(target)` 由宿主 `UiStateStore::StepAll(dt_ms, theme.motion_spring)` 平滑推进，停稳后 `HasActiveAnimations()` 自动归 `false`。
3. **5 个 L3 控件接入平滑弹簧过渡（零破坏 `StyleHooks` 签名）**：
   * **`Switch`**：`ToggleableResult` 末尾追加 `float visual_position = 0.0f;`（`UpdateToggleable` 设默认 `checked ? 1.0f : 0.0f`）；动画开启时圆球位置与轨道颜色（RGB 线性插值）随 `visual_position ∈ [0, 1]` 丝滑过渡。
   * **`SegmentedControl`**：`SegmentedControlResult` 末尾追加 `float visual_position = 0.0f;`（默认等于 `selected`）；仅当本控件动画开启时申请 `state_store` 槽位，关闭时保持零槽位占用；`DrawSegmented` 根据 `visual_position` 连续插值选中胶囊的左右边界，实现弹性滑移。
   * **`Slider`**：保留既有指针按下即跟手逻辑——指针拖拽期间（含 `kPointerDown` 至 `kPointerUp`，即 `state.dragging == true`）强制 `SnapTo(state.normalized)` 保持零滞后跟手；在非拖拽改值（实体按键、旋钮步进、预设切换或外部修改 `Binding`/`Observable`）时走弹簧平滑过渡（仅影响绘制视觉值，返回给调用方的 `RangeResult::normalized` 保持逻辑精确值）。
   * **`ProgressBar` & `ProgressArc`**：仅当动画开启时申请 `state_store` 槽位平滑插值进度值（关闭时零槽位占用）。
4. **板端示例接入与回归测试**：
   * 升级 `examples/shared/m5unified_demo_page.h`：开启 `theme_.animate_widgets = true;`，在 `Tick()` 中调用 `state_.StepAll(dt_ms, theme_.motion_spring)`，并确保 `slots_` 容量足够容纳所有带动画控件（`dropped_slots == 0`）。
   * 完善 `tests/unit/test_kit.cc` 覆盖三级开关优先级、首帧不乱飞、`Switch`/`SegmentedControl`/`Slider`/`ProgressBar`/`ProgressArc` 动画中间帧与收敛静止、`Slider` 拖拽零滞后、`MotionMode::kDisabled` 零槽位占用等场景。

### 本阶段明确不做（Non-Goals）
* 不引入独立动画调度线程、动态堆分配或改变 `StyleHooks` 函数指针签名。
* 不在本阶段做全屏多页转场快照（留待后续 Spec）。
* 不修改 `mcui::core::SpringState` 既有数值积分公式。

## 2. 目录与文件清单

```text
mooncake-ui/
├── include/mooncake_ui/
│   ├── core/
│   │   ├── state_store.h                   (更新: WidgetStateSlot 末尾新增 spring_initialized)
│   │   └── behaviors.h                     (更新: ToggleableResult 末尾新增 visual_position)
│   └── kit/
│       ├── theme.h                         (更新: 末尾新增 animate_widgets 与 motion_spring)
│       ├── style.h                         (更新: 新增 MotionMode、5 个控件 Props 新增 motion、SegmentedControlResult 新增 visual_position)
│       └── builder.h                       (更新: 新增 WithMotion 与动画解析辅助声明)
├── src/
│   ├── core/
│   │   └── behaviors.cc                    (更新: UpdateToggleable 设置默认 visual_position)
│   └── kit/
│       ├── default_styles.cc               (更新: DrawSwitch 连续圆球位移+轨道插值、DrawSegmented 连续胶囊滑移)
│       └── builder.cc                      (更新: 实现 ResolveMotion / AnimateValue 及 5 个控件动画接入)
├── examples/shared/
│   └── m5unified_demo_page.h               (更新: 启用 animate_widgets、Tick 调 StepAll、校核 slots_ 容量)
└── tests/unit/
    └── test_kit.cc                         (更新: 控件动画三级开关、首帧落位、插值中间帧、拖拽零滞后与槽位复用测试)
```

## 3. 冻结的公开 API 与核心不变量

### 3.1 `WidgetStateSlot` 与 `ToggleableResult`（`mcui::core`）

* `include/mooncake_ui/core/state_store.h` — `WidgetStateSlot` 末尾追加：
  ```cpp
  bool spring_initialized = false;
  ```
* `include/mooncake_ui/core/behaviors.h` — `ToggleableResult` 末尾追加：
  ```cpp
  float visual_position = 0.0f;
  ```
  `UpdateToggleable` 返回时将 `result.visual_position = result.checked ? 1.0f : 0.0f;`。

### 3.2 `Theme`、`MotionMode` 与 `PageBuilder::WithMotion`（`mcui::kit`）

* `include/mooncake_ui/kit/theme.h` — `Theme` 末尾追加（需 `#include "mooncake_ui/core/animator.h"`）：
  ```cpp
  bool animate_widgets = false;
  core::SpringConfig motion_spring{};
  ```
* `include/mooncake_ui/kit/style.h` — 新增 `MotionMode` 并追加至对应结构体末尾：
  ```cpp
  enum class MotionMode : uint8_t {
    kInherit = 0,
    kDisabled = 1,
    kEnabled = 2,
  };
  ```
  * `ProgressBarProps`、`ProgressArcProps`、`SwitchProps`、`SliderProps`、`SegmentedControlProps` 各自末尾追加 `MotionMode motion = MotionMode::kInherit;`。
  * `SegmentedControlResult` 末尾追加 `float visual_position = 0.0f;`。
* `include/mooncake_ui/kit/builder.h` — `PageBuilder` 新增：
  ```cpp
  template <typename Fn>
  void WithMotion(bool enabled, Fn&& body);
  ```

### 3.3 动画解析、首帧不乱飞与绘制插值不变量

* **三级开关优先级**：
  * `MotionMode::kEnabled` → 强制开启动画；
  * `MotionMode::kDisabled` → 强制关闭动画；
  * `MotionMode::kInherit` → 跟随当前作用域 `theme_.animate_widgets`。
* **统一值解析 `AnimateValue(core::WidgetStateSlot* slot, float target, bool animate)`**：
  1. 若 `slot == nullptr`：直接返回 `target`。
  2. 若 `!animate` 或 `!slot->spring_initialized`：调用 `slot->spring.SnapTo(target); slot->spring_initialized = true;` 并返回 `target`。
  3. 否则（`animate && slot->spring_initialized`）：调用 `slot->spring.SetTarget(target);` 并返回 `slot->spring.value`。
* **按需槽位申请（零浪费）**：
  * `SegmentedControl`、`ProgressBar`、`ProgressArc` 仅在有效动画开关为 `true` 时向 `state_store` 申请槽位；关闭时不申请槽位、不增加 `dropped_slots`。
* **控件具体行为**：
  * **`Switch`**：
    * 计算 `visual_pos = std::clamp(AnimateValue(route.slot, state.checked ? 1.0f : 0.0f, animate), 0.0f, 1.0f)`，将 `state.visual_position = visual_pos`（同时返回与传给 `DrawSwitch`）。
    * `DrawSwitch` 按 `t = std::clamp(state.visual_position, 0.0f, 1.0f)` 连续计算圆球位置 `x = inset + lround((rect.width - 2 * inset - diameter) * t)`；启用态轨道颜色在关闭色与开启色之间按 `t` 做 RGB 线性插值，圆球颜色在关闭圆球色与开启圆球色之间按 `t` 做线性插值（`t == 0` 和 `t == 1` 时像素与 Spec 10 Rev 4 逐字节一致！）。
  * **`SegmentedControl`**：
    * 计算 `visual_pos = std::clamp(AnimateValue(route.slot, static_cast<float>(state.selected), animate), 0.0f, static_cast<float>(last))`，赋值给 `state.visual_position`。
    * `DrawSegmented` 根据 `visual_position`（分解为基准段 `i = floor(pos)` 与小数比例 `f = pos - i`）对相邻两段 `SegmentRect(i)` 与 `SegmentRect(min(i + 1, count - 1))` 的 `x` 与 `Right()` 做线性插值，得到平滑移动的选中胶囊矩形（`f == 0` 时与 Spec 10 Rev 4 逐字节一致！）。
  * **`Slider`**：
    * 沿用既有 `UpdateRange` 按下即跟手语义：当 `state.dragging == true`（包含轨道 `kPointerDown` 至 `kPointerUp` 期间）时，强制 `AnimateValue(route.slot, state.normalized, false)`（零滞后跟手）；当 `state.dragging == false`（如按键、旋钮步进或外部绑定改值）时，`visual_norm = std::clamp(AnimateValue(route.slot, state.normalized, animate), 0.0f, 1.0f)`。
    * 将 `visual_state = state; visual_state.normalized = visual_norm;` 传给 `DrawSlider`；函数返回值 `state.normalized` 仍为逻辑精确值。
  * **`ProgressBar` & `ProgressArc`**：
    * `target = NormalizeProgress(props.value)`，开启运动时取槽位并用 `std::clamp(AnimateValue(slot, target, true), 0.0f, 1.0f)` 传入绘制钩子。

## 4. 边界条件与错误处理

* `state_store == nullptr` 或槽位已满（`slot == nullptr`）时，所有控件安全回退到瞬时目标值，绝不崩溃。
* `animate_widgets == false`（默认主题）下，全部 5 个控件输出与 Spec 10 Rev 4 逐字节一致，零破坏既有快照和单测。
* `visual_position` 传入 `NaN` / `Inf` 或越界值时，绘制层必须安全钳位至有效范围。
* 非 `examples/` 全部 C/C++ 文件严格保持 **0 注释**、核心层 **0 动态堆分配**、`-Wall -Wextra -fno-exceptions -fno-rtti` 零警告。

## 5. 验收标准（Acceptance Criteria）

1. **构建与红线**：
   * `cmake --preset headless && cmake --build --preset headless --clean-first` 零警告通过。
   * `source .tools/emsdk/emsdk_env.sh && cmake --build --preset wasm` 零警告通过。
   * 非 `examples/` 全部 C/C++ 文件 **0 条注释**，核心三层 **0 动态堆分配**。
2. **单元测试全绿（`ctest --preset headless --output-on-failure` 及 ASan/UBSan 11/11）**：
   * `test_kit` 覆盖：
     * 三级开关优先级（`Theme::animate_widgets`、`WithMotion` 作用域嵌套与恢复、单控件 `MotionMode::kEnabled/kDisabled` 覆盖）；
     * 首帧不乱飞：初始 `Switch(true)` / `SegmentedControl(2)` / `Slider(70%)` / `ProgressBar(0.8f)` 在首帧直接落位且 `HasActiveAnimations() == false`；
     * 平滑过渡与收敛：切换 `Switch`、`SegmentedControl`、非拖拽改 `Slider` 及 `ProgressBar`/`ProgressArc` 目标值后，`HasActiveAnimations() == true`，经 `StepAll(16)` 后出现严格位于起点和终点之间的中间 `visual_position` 与中间像素位置，持续步进后收敛至目标且 `HasActiveAnimations() == false`；
     * `Slider` 拖拽零滞后：拖拽过程中直接跟随目标，无弹簧拖尾；
     * `MotionMode::kDisabled` 下 `SegmentedControl` / `ProgressBar` / `ProgressArc` 不消耗 `state_store` 槽位。
3. **跨工具链与示例验证**：
   * 若 OrbStack 容器可用，验证 `idf.py build`（`esp32`）与 `pio run -e m5stack-core2` 均编译通过，且 `m5unified_demo_page.h` 的 `dropped_slots == 0`。

## 6. 变更日志（Changelog）

* **2026-11-22（Accepted）**：架构与视觉复核通过（`headless` / `wasm` 零警告、`ctest` 11/11 全绿、0 注释、核心层 0 堆分配、板端双工具链编译通过、`review.png` 中间帧与收敛态验证平滑准确，用户实测通过）。
* **2026-11-22（Rev 2 — 裁决 2 项 `[SPEC_BLOCKER]`）**：
  1. 采纳方案 B：移除 `WithMotion(bool, SpringConfig, Fn)` 重载，仅保留 `WithMotion(bool enabled, Fn&& body)`，弹簧参数统一由宿主整页通过 `StepAll(dt_ms, theme.motion_spring)` 控制，避免为每个 `WidgetStateSlot` 增加额外配置存储开销。
  2. 采纳方案 B：保留 `UpdateRange` 既有轨道按下即跟手语义（`state.dragging == true` 期间强制 `SnapTo` 零滞后），`Slider` 弹簧过渡明确作用于非拖拽改值（实体按键、旋钮步进与外部绑定/预设改值）。
* **2026-11-22（Rev 1）**：冻结 Spec 12（三层可选控件弹簧动画控制、`WidgetStateSlot::spring_initialized` 首帧落位机制，以及 `Switch` / `SegmentedControl` / `Slider` / `ProgressBar` / `ProgressArc` 弹簧过渡接入），状态设为 `Ready`。
