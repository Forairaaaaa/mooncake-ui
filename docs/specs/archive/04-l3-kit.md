# Spec 04: L3 可组合 UI 库与声明式页面层（`mcui::kit`）

* **Spec 编号**：`04-l3-kit`
* **状态**：`Accepted`
* **目标阶段**：Phase 4
* **依赖的已验收 Spec**：`01-l1-render-core`（`Accepted`）、`02-gfx-and-wasm`（`Accepted`）、`03-l2-core`（`Accepted`）
* **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/ARCHITECTURE.md`、`docs/specs/01-l1-render-core.md`、`docs/specs/03-l2-core.md`
* **编码约束提醒**：Google C++20（`-fno-exceptions -fno-rtti`）、`snake_case.h/.cc`、**非 `examples/` 严禁写任何注释**、`mcui::kit` 全生命周期零动态堆分配、严格单向依赖（`mcui::kit` → `mcui::core` + `mcui::render`）。

## 1. 范围与非目标

### 本阶段必须交付
1. CMake 新增独立静态库 Target `mcui_kit`（别名 `mcui::kit`），`PUBLIC` 链接 `mcui::core` 与 `mcui::render`。
2. `mcui::kit` 完整核心模块（零堆分配、无宏声明式 API）：
   * 值语义 `Theme` Token 与 `DefaultDarkTheme()`（`theme.h`）
   * 可插拔 `StyleHooks` 渲染钩子（支持单控件外观覆写与主题派生）（`style.h`）
   * 无宏 SwiftUI 风格声明式 `PageBuilder`、单遍栈式布局容器（`VStack`、`HStack`、`ZStack`、`Card`、`Spacer`）、精简 MCU 控件集（`Label`、`Divider`、`ProgressBar`、`ProgressArc`、`Button`、`Switch`、`Slider`）与 `CustomCanvas` 降层逃生舱（`builder.h`）
3. 单元测试（`tests/unit/test_kit.cc`），接入 `ctest --preset headless`。
4. 完整三层闭环示例（`examples/l3_settings_demo/main.cc`，允许简洁引导注释）：
   * 演示 L3 声明式设置页 + L2 `Observable<T>` 响应式绑定与焦点/手势交互 + L1 `CustomCanvas` 实时自定义绘图 + `HeadlessBackend` 输出交互前后 PNG、脏区标注 PNG 与统计 JSON。

### 本阶段明确不做（Non-Goals）
* 不引入 `Clay`、`PlutoSVG` 或任何外部依赖。
* 不实现重型桌面控件（如多行富文本编辑器、复杂表格、虚拟键盘）。
* 不强制任何宿主 App 生命周期框架（`PageBuilder` 仅负责单帧构建，状态管理与页面切换完全留给宿主）。

## 2. 目录与文件清单

```text
mooncake-ui/
├── CMakeLists.txt                       (更新: 新增 mcui_kit、l3_settings_demo 与 test_kit)
├── include/mooncake_ui/render/
│   └── canvas.h                         (小幅增量: 新增 Layer/Clip 只读访问与 PushClip/PopClip 作用域裁剪)
├── src/render/
│   └── canvas.cc                        (小幅增量: 实现固定深度裁剪上限栈)
├── include/mooncake_ui/kit/
│   ├── theme.h                          (新增)
│   ├── style.h                          (新增)
│   └── builder.h                        (新增)
├── src/kit/
│   ├── theme.cc                         (新增)
│   ├── default_styles.cc                (新增)
│   └── builder.cc                       (新增)
├── examples/l3_settings_demo/
│   └── main.cc                          (新增)
└── tests/unit/
    └── test_kit.cc                      (新增)
```

## 3. 冻结的公开 API 与核心不变量

所有核心符号位于命名空间 `mcui::kit`。

### 3.1 `theme.h`

```cpp
enum class TextRole : uint8_t {
  kTitle = 0,
  kBody = 1,
  kCaption = 2,
};

struct Theme {
  render::Color bg = render::Color::FromHex(0x101614);
  render::Color surface = render::Color::FromHex(0x1b2520);
  render::Color surface_pressed = render::Color::FromHex(0x28362f);
  render::Color accent = render::Color::FromHex(0x75e3b7);
  render::Color accent_muted = render::Color::FromHex(0x2e4c41);
  render::Color border = render::Color::FromHex(0x3a4a42);
  render::Color focus_ring = render::Color::FromHex(0xffbd6c);
  render::Color text_primary = render::Color::FromHex(0xeaf0ec);
  render::Color text_secondary = render::Color::FromHex(0x95a59d);
  render::Color disabled = render::Color::FromHex(0x4c5751);

  const render::BitmapFont* title_font = nullptr;
  const render::BitmapFont* body_font = nullptr;
  uint8_t title_scale = 2;
  uint8_t body_scale = 1;
  uint8_t caption_scale = 1;

  int16_t radius = 6;
  int16_t padding = 10;
  int16_t gap = 8;
  int16_t button_height = 32;
  int16_t slider_height = 28;
  int16_t switch_width = 48;
  int16_t switch_height = 26;
  int16_t progress_height = 10;
  int16_t divider_thickness = 1;
};

Theme DefaultDarkTheme();
```

### 3.2 `style.h`

```cpp
struct LabelProps {
  core::WidgetId id = core::kInvalidWidgetId;
  const char* text = "";
  TextRole role = TextRole::kBody;
  render::Color color_override{};
  bool use_color_override = false;
  int16_t width = 0;
  int16_t height = 0;
};

struct DividerProps {
  core::WidgetId id = core::kInvalidWidgetId;
  int16_t thickness = 0;
};

struct ProgressBarProps {
  core::WidgetId id = core::kInvalidWidgetId;
  float value = 0.0f;
  int16_t width = 0;
  int16_t height = 0;
};

struct ProgressArcProps {
  core::WidgetId id = core::kInvalidWidgetId;
  float value = 0.0f;
  int16_t size = 64;
  int16_t thickness = 6;
};

struct ButtonProps {
  core::WidgetId id = core::kInvalidWidgetId;
  const char* label = "";
  bool enabled = true;
  uint32_t hold_confirm_ms = 0;
  int16_t width = 0;
  int16_t height = 0;
};

struct SwitchProps {
  core::WidgetId id = core::kInvalidWidgetId;
  core::Binding<bool> value{};
  bool enabled = true;
  int16_t width = 0;
  int16_t height = 0;
};

struct SliderProps {
  core::WidgetId id = core::kInvalidWidgetId;
  core::Binding<float> value{};
  float min_value = 0.0f;
  float max_value = 100.0f;
  float step = 0.0f;
  core::Axis axis = core::Axis::kHorizontal;
  bool enabled = true;
  int16_t width = 0;
  int16_t height = 0;
};

struct CustomCanvasProps {
  core::WidgetId id = core::kInvalidWidgetId;
  int16_t width = 0;
  int16_t height = 0;
};

struct StyleHooks {
  void (*draw_card)(render::Canvas& canvas,
                    core::WidgetId id,
                    const render::Rect& rect,
                    const Theme& theme,
                    void* user_data) = nullptr;
  void (*draw_label)(render::Canvas& canvas,
                     core::WidgetId id,
                     const render::Rect& rect,
                     const LabelProps& props,
                     const Theme& theme,
                     void* user_data) = nullptr;
  void (*draw_divider)(render::Canvas& canvas,
                       core::WidgetId id,
                       const render::Rect& rect,
                       const Theme& theme,
                       void* user_data) = nullptr;
  void (*draw_progress_bar)(render::Canvas& canvas,
                            core::WidgetId id,
                            const render::Rect& rect,
                            float normalized,
                            const Theme& theme,
                            void* user_data) = nullptr;
  void (*draw_progress_arc)(render::Canvas& canvas,
                            core::WidgetId id,
                            const render::Rect& rect,
                            float normalized,
                            int16_t thickness,
                            const Theme& theme,
                            void* user_data) = nullptr;
  void (*draw_button)(render::Canvas& canvas,
                      core::WidgetId id,
                      const render::Rect& rect,
                      const ButtonProps& props,
                      const core::ClickableResult& state,
                      const Theme& theme,
                      void* user_data) = nullptr;
  void (*draw_switch)(render::Canvas& canvas,
                      core::WidgetId id,
                      const render::Rect& rect,
                      const SwitchProps& props,
                      const core::ToggleableResult& state,
                      const Theme& theme,
                      void* user_data) = nullptr;
  void (*draw_slider)(render::Canvas& canvas,
                      core::WidgetId id,
                      const render::Rect& rect,
                      const SliderProps& props,
                      const core::RangeResult& state,
                      const Theme& theme,
                      void* user_data) = nullptr;
  void* user_data = nullptr;
};

constexpr uint32_t SubDrawId(core::WidgetId widget_id, uint32_t slot);
```

* **不变量**：
  * `SubDrawId(widget_id, slot)` 复用 `core::CombineId(widget_id, 0x9e3779b9u + slot)`：内置 `mcui::kit` 控件固定使用连续紧凑槽位 `slot ∈ [0, 15]`（单个内置控件发射指令不超过 4 条，使用 `0..3`）。自定义 `StyleHooks` / `CustomCanvas` 绘制方与显式指定 `WidgetId` 的调用方负责保持帧内 ID 唯一；若发生哈希碰撞，`DisplayList::Push` 安全返回 `false` 拒绝重复指令且不崩溃。
  * `StyleHooks` 中任何函数指针为 `nullptr` 时自动使用内置默认绘制实现（位于 `src/kit/default_styles.cc`）；当用户传入非空函数指针时完全替换该控件的绘制逻辑。

### 3.3 `builder.h`

```cpp
struct StackProps {
  int16_t gap = -1;
  int16_t padding = 0;
  int16_t width = 0;
  int16_t height = 0;
};

struct CardProps {
  core::WidgetId id = core::kInvalidWidgetId;
  int16_t gap = -1;
  int16_t padding = -1;
  int16_t width = 0;
  int16_t height = 0;
};

struct PageContext {
  render::Canvas* canvas = nullptr;
  render::Rect viewport{};
  core::UiStateStore* state_store = nullptr;
  const core::HitRegistry* prev_hits = nullptr;
  core::HitRegistry* next_hits = nullptr;
  const core::FocusManager* focus = nullptr;
  const core::InputEvent* input = nullptr;
  const core::GestureEvent* gesture = nullptr;
  uint32_t dt_ms = 0;
  uint8_t z_layer = 0;
  const Theme* theme = nullptr;
  const StyleHooks* styles = nullptr;
};

class PageBuilder {
 public:
  static constexpr std::size_t kMaxLayoutDepth = 16;

  explicit PageBuilder(const PageContext& context);

  bool PushId(const char* name);
  bool PushId(uint32_t index);
  bool PopId();

  void ClearBackground();
  void Spacer(int16_t size);

  template <typename Fn>
  void VStack(const StackProps& props, Fn&& body);

  template <typename Fn>
  void HStack(const StackProps& props, Fn&& body);

  template <typename Fn>
  void ZStack(const StackProps& props, Fn&& body);

  template <typename Fn>
  void Card(const CardProps& props, Fn&& body);

  render::Rect Label(const LabelProps& props);
  render::Rect Divider(const DividerProps& props = {});
  render::Rect ProgressBar(const ProgressBarProps& props);
  render::Rect ProgressArc(const ProgressArcProps& props);

  core::ClickableResult Button(const ButtonProps& props);
  core::ToggleableResult Switch(const SwitchProps& props);
  core::RangeResult Slider(const SliderProps& props);

  template <typename Fn>
  render::Rect CustomCanvas(const CustomCanvasProps& props, Fn&& draw_fn);
};
```

* **L1 `Canvas` 作用域裁剪最小增量（授权修改 `include/mooncake_ui/render/canvas.h` 与 `src/render/canvas.cc`）**：
  ```cpp
  // 在 mcui::render::Canvas 中新增（固定容量栈 kMaxClipStackDepth = 8，零堆分配）:
  static constexpr std::size_t kMaxClipStackDepth = 8;
  uint8_t Layer() const;
  Rect Clip() const;
  bool PushClip(const Rect& clip);
  bool PopClip();
  ```
  * `Canvas` 内部维护固定深度裁剪上限栈（根元素为 `viewport_`）。`SetClip(r)` 始终裁剪至 `active_bounds.Intersect(r)`；`ResetClip()` 将 `clip_` 恢复为当前 `active_bounds`（而非整屏 `viewport_`），防止回调扩大裁剪区。`PushClip(r)` 保存当前 `clip_` 并将 `clip_.Intersect(r)` 压入作为新 `active_bounds`（满栈返回 `false`）；`PopClip()` 弹出上限并恢复压栈前的 `clip_`（根层返回 `false`）。
* **单遍栈式布局确定性规则（无二遍布局、零堆分配）**：
  1. 构造 `PageBuilder` 时以 `viewport` 为根 `VStack`（`gap = theme.gap`、`padding = 0`）；若 `context.theme == nullptr`，使用内置 `DefaultDarkTheme()`。
  2. **参数默认值**：`StackProps::gap < 0` 或 `CardProps::gap < 0` 时取 `theme.gap`；`CardProps::padding < 0` 时取 `theme.padding`。
  3. **子项矩形分配（`AllocateRect(req_w, req_h)`）**：
     * 在 `VStack` 中：`w = req_w > 0 ? min(req_w, inner.width) : inner.width`；`h = req_h > 0 ? req_h : max(0, inner.Bottom() - cursor_y)`；放置于 `{inner.x, cursor_y, w, h}`，并推进 `cursor_y += h + gap`。
     * 在 `HStack` 中：`w = req_w > 0 ? req_w : max(0, inner.Right() - cursor_x)`；`h = req_h > 0 ? min(req_h, inner.height) : inner.height`；放置于 `{cursor_x, inner.y, w, h}`，并推进 `cursor_x += w + gap`。
     * 在 `ZStack` 中：`w = req_w > 0 ? min(req_w, inner.width) : inner.width`；`h = req_h > 0 ? min(req_h, inner.height) : inner.height`；放置于 `{inner.x, inner.y, w, h}`，不推进游标。
     * **`Card` 排列方向**：`Card` 内部严格按 `VStack` 排列子项（在其扣减自身 `padding` 后的 `inner` 内）。
     * **`Spacer(size)` 规则**：在 `VStack` 或 `HStack` 中且 `size > 0` 时，作为普通子项沿主轴占用 `size` 并计入常规 `gap`（复用 `AllocateRect`）；在 `ZStack` 中或 `size <= 0` 时为空操作（不推进游标、不引入 `gap`）。
     * 所有分配结果均裁剪到当前容器 `inner` 范围；容器内部再扣减自身 `padding` 形成子容器 `inner`。
     * 达到 `kMaxLayoutDepth` 时安全跳过子块，严禁越界。
  4. **各控件默认尺寸（当 `props.width == 0` / `props.height == 0` 时）**：
     * `Label`：高度按所用字体 `line_height`（或内置 `7 * scale`）加 `4px` 留白；宽度在 `HStack` 中按文本测量宽度，在 `VStack` 中填满父宽。
     * `Divider`：在 `VStack` 中宽度填满、高度取 `thickness > 0 ? thickness : theme.divider_thickness`；在 `HStack` 中高度填满、宽度取 `thickness`。
     * `ProgressBar`：默认高度 `theme.progress_height`。
     * `ProgressArc`：默认宽高均为 `props.size > 0 ? props.size : 64`。
     * `Button`：默认高度 `theme.button_height`（在 `HStack` 中若 `width == 0` 取文本宽 + `2 * theme.padding`）。
     * `Switch`：默认宽高为 `theme.switch_width × theme.switch_height`。
     * `Slider`：水平轴默认高度 `theme.slider_height`（宽度填满）；垂直轴默认宽度 `theme.slider_height`（高度填满或取 `props.height`）。
  5. **ID 解析与防冲突**：
     * 若 `props.id != kInvalidWidgetId`：若 `IdStack` 非空则返回 `CombineId(id_stack_.Current(), props.id)`，否则直接用 `props.id`。
     * 若 `props.id == kInvalidWidgetId`：按顺序生成 `CombineId(id_stack_.Current(), 0x80000000u + auto_seq_++)`（`ClearBackground` 固定占用 `0x7fffffffu`）。
  6. **输入遮挡与焦点路由**：
     * 每个交互控件（`Button`、`Switch`、`Slider`）在计算出 `rect` 后，若 `next_hits != nullptr`，自动注册 `HitEntry{id, rect, context.z_layer, true, props.enabled}`。
     * 焦点判定：`is_focused = (context.focus != nullptr && context.focus->Focused() == id)`。
     * 指针事件过滤：若 `context.prev_hits != nullptr` 且 `context.input` 为 `kPointerDown`（或 `context.gesture` 为 `kTap`），仅当 `prev_hits->HitTest(pos)` 返回 `kInvalidWidgetId` 或等于当前控件 `id` 时才把该指针事件投递给该控件（防止被上层遮挡的控件误触发；非 `kPointerDown` 如 `kPointerUp`/`kPointerMove` 正常透传以保证已按下/拖拽中的控件能正确结束）。
  7. **`CustomCanvas` 逃生舱**：
     * 分配 `rect` 后，保存 `prev_layer = canvas->Layer()`，调用 `canvas->PushClip(rect)`（仅当压栈成功时调用 `draw_fn(*context.canvas, rect, resolved_id)`），退出前无条件调用 `canvas->PopClip()` 并 `canvas->SetLayer(prev_layer)`；回调内即使调用 `SetClip` 或 `ResetClip` 也无法突破 `rect` 与外层裁剪的交集上限。

## 4. 边界条件与错误处理

* **编译与零堆红线**：`mcui::kit`（`include/mooncake_ui/kit/` 与 `src/kit/`）及本次新增的 `Canvas` 作用域裁剪在 `-Wall -Wextra -fno-exceptions -fno-rtti` 下零警告编译，全生命周期零动态堆分配。
* **空指针安全**：`context.canvas == nullptr` 时所有构建与绘制调用安全跳过（布局与交互仍可按 `viewport` 正常运行）；`context.state_store == nullptr`、`context.prev_hits == nullptr`、`context.next_hits == nullptr`、`context.focus == nullptr`、`context.input == nullptr`、`context.gesture == nullptr`、`context.styles == nullptr` 均安全降级不崩溃。
* **进度归一化**：`ProgressBar` 与 `ProgressArc` 对 `NaN`/`Inf` 按 `0.0f` 处理，其余钳位到 `[0.0f, 1.0f]`。

## 5. 验收标准（Acceptance Criteria）

1. **编译与风格**：
   * `cmake --preset headless && cmake --build --preset headless --clean-first` 零警告通过。
   * 除 `examples/` 外，全部新增与修改的 C++/头文件 **0 条注释**。
   * `include/mooncake_ui/kit/`、`src/kit/` 与 `include/mooncake_ui/render/canvas.h` / `src/render/canvas.cc` **0 动态堆分配**，且保持 `mcui::kit` → `mcui::core` + `mcui::render` 严格单向依赖。
2. **单元测试全绿（`ctest --preset headless --output-on-failure`，共 10 组测试）**：
   * 原有 9 组测试全部保持通过。
   * `test_kit`：
     * 验证 `VStack` / `HStack` / `ZStack` / `Card`（垂直排列） / `Spacer`（正尺寸计入 `gap`，`size <= 0` 与 `ZStack` 中为空操作）的坐标、间距与裁剪计算准确无越界。
     * 验证 `Button`（点击 + 长按确认进度）、`Switch`（翻转 `Observable<bool>` + 只读绑定不变化）、`Slider`（拖拽 + 焦点旋钮 + `step` 量化）全交互正常，且 `next_hits` 正确注册焦点与命中区。
     * 验证 `prev_hits` 遮挡过滤阻止下层重叠按钮窃取上层点击。
     * 验证 `StyleHooks` 覆写单个控件绘制函数时生效且不破坏交互行为。
     * 验证 `CustomCanvas` 严格锁定裁剪上限（回调内调 `ResetClip()` / `SetClip(viewport)` 均无法越出分配矩形），且退出后正确恢复外层 `clip` 与 `z_layer`。
     * 验证整页构建后所有提交给 `DisplayList` 的指令无一因重复 ID 失败。
3. **三层无头闭环示例**：
   * 运行 `l3_settings_demo` 示例，验证设置页完整渲染（含标题、滑条、开关、`CustomCanvas` 实时波形条与长按按钮）、交互更新 `Observable`、成功导出交互前后 PNG、脏区标注 PNG 与 JSON 诊断，且局部更新帧 `dirty_pixels` 显著小于全屏。

## 6. 变更日志（Changelog）

* **2026-11-21（Accepted）**：架构侧完成 Phase 4 全项实测验收（`headless` 与 `wasm` 双预设零警告编译、10/10 单元测试全绿、`l3_settings_demo` 三层闭环局刷率 4.13%、非 `examples/` 0 注释、`mcui::kit` 与 `Canvas` 0 堆分配），状态更新为 `Accepted`。
* **2026-11-21（Rev 2 — 裁决 3 项 `[SPEC_BLOCKER]`）**：
  1. 授权在 L1 `Canvas` 增量新增 `Layer()`、`Clip()` 与固定深度作用域裁剪栈 `PushClip()`/`PopClip()`（`kMaxClipStackDepth = 8`，零堆分配），使 `ResetClip()`/`SetClip()` 严格受当前上限约束，`CustomCanvas` 退出时无条件恢复外层 `clip` 与 `z_layer`。
  2. 保留 `SubDrawId` 公式并明确内置控件槽位范围 `slot ∈ [0, 15]`、自定义绘制方帧内 ID 唯一性责任以及碰撞时 `DisplayList::Push` 安全拒绝行为。
  3. 明确 `Card` 内部按 `VStack` 排列；正尺寸 `Spacer` 作为普通子项沿主轴占位并计入 `gap`，在 `ZStack` 中或 `size <= 0` 时为空操作。
* **2026-11-21（Rev 1）**：冻结 Phase 4 `mcui::kit` 的 `Theme`、`StyleHooks`、单遍栈式 `PageBuilder`、精简 MCU 控件集、`CustomCanvas` 逃生舱、ID 派生与遮挡过滤契约，状态设为 `Ready`。
