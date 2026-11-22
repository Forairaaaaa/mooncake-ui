# Spec 11: L3 `PageBuilder` 局部主题覆写语法糖与一等公民自定义交互控件

* **Spec 编号**：`11-kit-extensibility`
* **状态**：`Accepted`
* **目标阶段**：v0.5（补齐单控件/局部区域属性覆写与自定义交互控件派生能力）
* **依赖的已验收 Spec**：`docs/specs/archive/01`–`10`（均已 `Accepted`）
* **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/ARCHITECTURE.md`、`docs/DESIGN_SYSTEM.md`
* **编码约束提醒**：Google C++20（`-fno-exceptions -fno-rtti`）、`snake_case.h/.cc`、**非 `examples/` 严禁写任何注释**、核心层零动态堆分配、严禁引入 GPL 依赖。

## 1. 范围与非目标

### 本阶段必须交付
1. **作用域局部主题与样式覆写（`PageBuilder`）**：
   * 新增只读访问器 `CurrentTheme()` 与 `CurrentStyles()`。
   * 新增栈上 RAII 作用域方法 `WithTheme(const Theme&, Fn&&)`、`WithTheme(PatchFn&&, BodyFn&&)`（就地修改当前主题副本，退出作用域自动恢复）与 `WithStyles(const StyleHooks&, Fn&&)`，零额外成员数组与零堆分配，支持任意嵌套深度。
   * 提供高频极简语法糖：`WithAccent(Color accent, Fn&&)`、`WithAccent(Color accent, Color on_accent, Fn&&)` 与 `WithRadius(int16_t radius, Fn&&)`。
2. **一等公民自定义交互控件入口（`PageBuilder::CustomInteractive`）**：
   * 新增 `CustomInteractiveProps` 与 `CustomInteraction` 结构体及 `PageBuilder::CustomInteractive(const CustomInteractiveProps&, Fn&&)`。
   * 自动复用 `PageBuilder` 内部 `PrepareInteraction`（`next_hits` 视口裁剪注册、离屏可聚焦条目注册、`state_store` 取槽、`prev_hits` 遮挡过滤、滚动中吞指针与按压取消、焦点自动滚入视口）与 `Canvas::EnterClipScope` 裁剪深度锁。
   * 统一兼容纯输入路由 pass（`canvas == nullptr`）与渲染 pass（`canvas != nullptr`），回调签名 `fn(render::Canvas* canvas, const CustomInteraction& interaction)`；滚出 `ScrollView` 视口外或裁剪栈满时仍以 `canvas = nullptr` 执行交互逻辑而不发射无效绘制。
3. **完整回归测试（`tests/unit/test_kit.cc`）**：
   * 覆盖作用域换肤/换钩子的嵌套与恢复、多按钮循环局部改色、语法糖边界，以及 `CustomInteractive` 的触摸点击、按键/旋钮焦点导航、`ScrollView` 离屏焦点跟随、滚动吞指针与 `ClipGuard` 隔离。

### 本阶段明确不做（Non-Goals）
* 不在各个 `*Props` 结构体中堆积大量逐字段 `*_color_override` 冗余字段。
* 不引入 C++ OOP 控件继承树、虚拟控件对象或动态堆分配。
* 不修改现有 10 个内置控件的默认视觉样式与 `Theme` 结构体字段布局。

## 2. 目录与文件清单

```text
mooncake-ui/
├── include/mooncake_ui/kit/
│   └── builder.h                           (更新: 新增 CurrentTheme/CurrentStyles、WithTheme/WithStyles/WithAccent/WithRadius、CustomInteractiveProps/CustomInteraction/CustomInteractive)
├── src/kit/
│   └── builder.cc                          (更新: 实现 CurrentTheme/CurrentStyles，PrepareInteraction 支持 focusable 参数)
└── tests/unit/
    └── test_kit.cc                         (更新: 局部主题/样式覆写与 CustomInteractive 完整回归测试)
```

## 3. 冻结的公开 API 与核心不变量

### 3.1 作用域局部主题与样式覆写（`include/mooncake_ui/kit/builder.h`）

在 `PageBuilder` 中新增（需 `#include <concepts>`）：

```cpp
  const Theme& CurrentTheme() const;
  const StyleHooks& CurrentStyles() const;

  template <typename Fn>
  void WithTheme(const Theme& theme, Fn&& body);

  template <typename PatchFn, typename BodyFn>
    requires std::invocable<PatchFn, Theme&>
  void WithTheme(PatchFn&& patch, BodyFn&& body);

  template <typename Fn>
  void WithStyles(const StyleHooks& styles, Fn&& body);

  template <typename Fn>
  void WithAccent(render::Color accent, Fn&& body);

  template <typename Fn>
  void WithAccent(render::Color accent, render::Color on_accent, Fn&& body);

  template <typename Fn>
  void WithRadius(int16_t radius, Fn&& body);
```

* **不变量**：
  * `WithTheme` / `WithStyles` 通过栈上 RAII 守卫保存并替换 `theme_` / `styles_`，`body()` 结束后无条件恢复原值；嵌套调用按 LIFO 精确还原，不增加 `PageBuilder` 对象体积，不触发任何堆分配。
  * `WithTheme(PatchFn&& patch, BodyFn&& body)` 先拷贝当前 `theme_` 到局部变量，调用 `patch(next_theme)`，再委托给 `WithTheme(next_theme, body)`。
  * `WithAccent(accent, body)` 仅修改 `accent`；`WithAccent(accent, on_accent, body)` 同时修改 `accent` 与 `on_accent`。
  * `WithRadius(radius, body)` 将 `theme.radius` 置为 `std::max<int16_t>(0, radius)`（作用于读取 `theme.radius` 的控件如 `Card`、`ListItem`、`Slider` 焦点框等；全圆角胶囊控件保持其胶囊语义）。
  * `WithTheme` 作用域内创建 `VStack`/`Card`/`ScrollView` 时，`DefaultSpacing` 读取的是当前生效的 `theme_`。

### 3.2 一等公民自定义交互控件（`include/mooncake_ui/kit/builder.h`）

```cpp
struct CustomInteractiveProps {
  core::WidgetId id = core::kInvalidWidgetId;
  bool enabled = true;
  bool focusable = true;
  bool needs_slot = true;
  int16_t width = 0;
  int16_t height = 0;
};

struct CustomInteraction {
  core::WidgetId id = core::kInvalidWidgetId;
  render::Rect rect{};
  render::Rect hit_rect{};
  core::WidgetStateSlot* slot = nullptr;
  const core::InputEvent* input = nullptr;
  const core::GestureEvent* gesture = nullptr;
  uint32_t dt_ms = 0;
  bool focused = false;
  bool visible = false;
};
```

在 `PageBuilder` 中新增：

```cpp
  template <typename Fn>
  render::Rect CustomInteractive(const CustomInteractiveProps& props, Fn&& fn);
```

* **不变量**：
  1. `placement = AllocateRect(props.width, props.height)`，`rect = placement.ToRect()`，`id = ResolveId(props.id)`。
  2. 调用 `PrepareInteraction(id, placement, props.enabled, props.needs_slot, props.focusable)`：
     * 向 `next_hits` 注册时透传 `props.focusable`；
     * 当处于 `ScrollView` 内且 `hit_rect.Empty()` 时，仅当 `!placement.Empty() && props.enabled && props.focusable` 才注册空矩形可聚焦条目（`focusable == false` 的离屏自定义控件不占用 `next_hits` 槽位）；
     * `focused` 仅在 `props.focusable && props.enabled` 且 `context_.focus->Focused() == id` 时为 `true`（并触发 `ScrollView` 的 `TrackFocusedChild`）。
  3. 构造 `CustomInteraction info{id, rect, route.hit_rect, route.slot, route.input, route.gesture, context_.dt_ms, route.focused, IsVisible(rect)}`。
  4. **绘制与裁剪安全**：
     * 当 `context_.canvas != nullptr && info.visible` 时，进入 `CanvasScope{*canvas, canvas->EnterClipScope(rect)}`；若 `scope.guard.active`，设置 `canvas->SetLayer(context_.z_layer)` 后调用 `fn(canvas, info)`，退出作用域自动恢复外层裁剪深度与图层；若 `!scope.guard.active`（裁剪栈满），以 `fn(nullptr, info)` 退化执行交互。
     * 当 `context_.canvas == nullptr || !info.visible` 时，直接调用 `fn(nullptr, info)`，确保纯输入路由 pass 与离屏控件的按键/状态更新不被跳过。
  5. 返回 `rect`。

## 4. 边界条件与错误处理

* `WithRadius` 传入负数时钳位为 `0`。
* `CustomInteractive` 在 `props.needs_slot == false` 时不向 `state_store` 申请槽位（`info.slot == nullptr` 且不增加 `diagnostics_.dropped_slots`）。
* `CustomInteractive` 回调内部无论多调用 `PushClip`、主动 `PopClip` 或修改 `SetLayer`，退出后外层 `Canvas` 裁剪矩形、裁剪深度与图层必须 100% 恢复。
* 非 `examples/` 全部 C/C++ 文件严格保持 **0 注释**、核心层 **0 动态堆分配**、`-Wall -Wextra -fno-exceptions -fno-rtti` 零警告。

## 5. 验收标准（Acceptance Criteria）

1. **构建与红线**：
   * `cmake --preset headless && cmake --build --preset headless --clean-first` 零警告通过。
   * `source .tools/emsdk/emsdk_env.sh && cmake --build --preset wasm` 零警告通过。
   * 非 `examples/` 全部 C/C++ 文件 **0 条注释**，核心三层 **0 动态堆分配**。
2. **单元测试全绿（`ctest --preset headless --output-on-failure` 及 ASan/UBSan 11/11）**：
   * `test_kit` 覆盖：
     * `WithTheme`（传对象与传 patch lambda 两种重载）嵌套覆盖与退出精确恢复；
     * `WithAccent`（单参/双参）、`WithRadius`（含负数钳位）与 `WithStyles` 局部覆写；
     * 循环内为多个 `Button` 局部改色，验证每个按钮落入 `DisplayList` 的填充色独立正确且退出循环后 `CurrentTheme()` 未被污染；
     * `CustomInteractive`：覆盖纯路由 pass（`canvas == nullptr`）与渲染 pass、`UpdateClickable` 点击触发、`focusable = false` 不占离屏命中槽、`ScrollView` 中离屏时 `canvas == nullptr` 但按键/旋钮焦点导航可将其自动滚入视口、滚动中自动取消按压态并吞掉指针手势，以及回调内异常 `PushClip`/`PopClip`/`SetLayer` 退出后外层完全恢复。
3. **跨工具链验证**：
   * 若 OrbStack 容器可用，验证 `idf.py build`（`esp32`）与 `pio run -e m5stack-core2` 编译通过。

## 6. 变更日志（Changelog）

* **2026-11-22（Accepted）**：架构复核通过（`headless` / `wasm` 零警告、`ctest` 11/11 全绿、0 注释、核心层 0 堆分配、`PageBuilder` 栈上 RAII 守卫零成员膨胀、`CustomInteractive` 裁剪与交互路由完整闭环）。
* **2026-11-22（Rev 1）**：冻结 Spec 11（`PageBuilder` 作用域局部主题/样式覆写、高频语法糖与 `CustomInteractive` 一等公民自定义交互控件入口），状态设为 `Ready`。
