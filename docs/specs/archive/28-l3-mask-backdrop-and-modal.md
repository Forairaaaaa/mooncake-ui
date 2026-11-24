# Spec 28：L3 模态隔离桥接、通用蒙版裁剪与可选毛玻璃背景

- **Spec 编号**：28
- **状态**：`Accepted`（已验收并归档）
- **所属 Phase**：v1.6 垂直升级收官（L1 Core `AlphaMaskDesc` + L1 可选 `MCUI_RENDER_EFFECTS` + L2 `LayerStack` → L3 `mcui::kit`）
- **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/ARCHITECTURE.md`、`include/mooncake_ui/kit/style.h`、`include/mooncake_ui/kit/builder.h`、`src/kit/builder.cc`、`src/kit/default_styles.cc`、`include/mooncake_ui/core/layer_stack.h`、`include/mooncake_ui/render/canvas.h`、`include/mooncake_ui/render/effects.h`
- **依赖的已验收 Spec**：Spec 01–27（`docs/specs/archive/`），基线提交 `937fb98`

## 1. 范围与非目标（Scope & Non-Goals）

### 本阶段目标（In Scope）
1. **L3 模态隔离桥接（`PageContext::min_z_layer` → `PageBuilder`）**：
   - 在 `PageContext` 真实末尾（`styles` 之后）追加 `uint8_t min_z_layer = 0`，直接承接 L2 `LayerStack::MinInteractiveZLayer()`。
   - 当 `context_.z_layer < context_.min_z_layer` 时，`PageBuilder` 覆盖全部焦点消费者（含禁用 `Slider` 与 `ScrollView` 焦点自动滚入）、自动阻断指针/按键/手势投递、统一清除下层残留的指针与按键按压状态及拖拽滚动，同时继续向 `next_hits` 注册下层布局条目以便模态关闭后恢复焦点与后续帧命中。
   - `PageBuilder::AcceptsPointer` 同步透传 `context_.min_z_layer` 至 `HitRegistry::HitTest(pos, context_.min_z_layer)`。
2. **Core 通用 `Alpha8` 蒙版作用域（零可选开关依赖）**：
   - `PageBuilder` 新增 `WithAlphaMask(const render::AlphaMaskDesc* mask, Fn&& body)`，基于 `Canvas::EnterClipScope` 自动隔离与恢复蒙版。
   - `CardProps` 与 `ScrollViewProps` 真实末尾追加 `const render::AlphaMaskDesc* content_mask = nullptr`，支持对卡片子内容或滚动内容施加零堆通用蒙版，且卡片背景与滚动条保持继承父蒙版而不被自身 `content_mask` 误伤、滚动条继续处于独立视口裁剪隔离之内。
3. **可选毛玻璃与遮罩背景控件（`Backdrop` + `#if MCUI_RENDER_EFFECTS` 渐进增强）**：
   - 新增 `BackdropProps`、`PageBuilder::Backdrop` 与 `StyleHooks::draw_backdrop`（追加在 `StyleHooks::draw_image` 之后）。
   - 开启 `MCUI_RENDER_EFFECTS`、提供有效 `const render::StackBlurPassParams* blur`（`radius > 0`）且父 `Canvas` 为单位变换时，通过 `Canvas::CustomPixelPass` + `render::EffectsPassStackBlur` 渲染单遍毛玻璃；关闭 `MCUI_RENDER_EFFECTS`、`blur == nullptr`、`blur->radius == 0` 或父 `Canvas` 存在非单位变换时，自动退化为 `Canvas::FillRect(fallback_tint)`，且 ALL OFF 下 `libmcui_kit.a` 完整符号表零 Effects 符号残留。
4. **单元测试与回归覆盖**：
   - 在 `tests/unit/test_kit.cc` 补齐 `min_z_layer` 模态阻断（含禁用 `Slider`、离屏焦点滚动抑制、`CustomInteractive` 跨帧按压清理）、`WithAlphaMask` / `Card::content_mask` / `ScrollView::content_mask`（含自定义 `draw_scrollbar` 状态隔离）、`Backdrop` 退化/父变换对照及 `#if MCUI_RENDER_EFFECTS` 高对比度透明 tint 毛玻璃像素回放单测。

### 非目标（Non-Goals）
- 不修改 L1（`include/mooncake_ui/render/`、`src/render/`）或 L2（`include/mooncake_ui/core/`、`src/core/`）任何源码。
- 不修改 `CMakeLists.txt` 或 `include/mooncake_ui/kit/theme.h`。
- 不在 L3 内置应用层弹窗路由器或动态离屏分配；`AlphaMaskDesc` 像素与 `StackBlurPassParams` 均遵循零拷贝借用契约由调用方托管。

## 2. 目录与文件清单（允许修改白名单）

仅允许修改以下 5 个文件：
1. `include/mooncake_ui/kit/style.h`
2. `include/mooncake_ui/kit/builder.h`
3. `src/kit/default_styles.cc`
4. `src/kit/builder.cc`
5. `tests/unit/test_kit.cc`

## 3. 公开 API、数据结构与核心不变量

所有新增字段均追加在对应结构体**真实末尾**并附带默认成员初始化器，保持仓库既有直接调用与位置聚合初始化在相同功能宏配置下重新编译后的源码兼容。

### 3.1 `include/mooncake_ui/kit/style.h`

条件包含 `mooncake_ui/render/effects.h`（仅 `#if MCUI_RENDER_EFFECTS`），新增 `BackdropProps`，并在 `StyleHooks` 真实末尾（`draw_image` **之后**）追加 `draw_backdrop`：

```cpp
#if MCUI_RENDER_EFFECTS
#include "mooncake_ui/render/effects.h"
#endif

namespace mcui::kit {

struct BackdropProps {
  core::WidgetId id = core::kInvalidWidgetId;
  render::Color fallback_tint = render::Color::FromHex(0x000000, 140);
  int16_t width = 0;
  int16_t height = 0;
  uint32_t content_version = 0;
#if MCUI_RENDER_EFFECTS
  const render::StackBlurPassParams* blur = nullptr;
#endif
};

struct StyleHooks {
  // ... 既有字段保持原顺序不变，至 draw_image 结束 ...
  void (*draw_backdrop)(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                        const BackdropProps& props, const Theme& theme, void* user_data) = nullptr;
};

}
```

### 3.2 `include/mooncake_ui/kit/builder.h`

1. `CardProps` 真实末尾（`background` 之后）追加：
   ```cpp
   const render::AlphaMaskDesc* content_mask = nullptr;
   ```
2. `ScrollViewProps` 真实末尾（`scroll_config` 之后）追加：
   ```cpp
   const render::AlphaMaskDesc* content_mask = nullptr;
   ```
3. `PageContext` 真实末尾（`styles` 之后）追加：
   ```cpp
   uint8_t min_z_layer = 0;
   ```
4. `PageBuilder` 新增公开方法：
   ```cpp
   template <typename Fn>
   void WithAlphaMask(const render::AlphaMaskDesc* mask, Fn&& body);

   render::Rect Backdrop(const BackdropProps& props);
   ```

### 3.3 `PageContext::min_z_layer` 模态隔离不变量

1. **`HasFocus(id)` 统一遵守层级门槛**：
   - `HasFocus(id)` 判定为 `context_.z_layer >= context_.min_z_layer && context_.focus != nullptr && context_.focus->Focused() == id`（自动覆盖禁用 `Slider` 等直接调用 `HasFocus(id)` 的消费者；`min_z_layer == 0` 时与既有行为一致）。
2. **`AcceptsPointer(id, pos)`**：
   - 当 `context_.prev_hits != nullptr`，调用 `context_.prev_hits->HitTest(pos, context_.min_z_layer)`（替代 `HitTest(pos)`）。下层阻断本身不依赖 `prev_hits` 是否非空。
3. **`PrepareInteraction` 严格执行顺序与跨帧按压清理**：
   - 先按既有逻辑向 `context_.next_hits` 注册 `HitEntry` 并按 `needs_slot` 取 `route.slot`。
   - 随后判定 `const bool blocked = context_.z_layer < context_.min_z_layer;`：
     - 若 `blocked`：
       - 置 `route.focused = false`、`route.input = nullptr`、`route.gesture = nullptr`（**绝不执行 `TrackFocusedChild(rect)`**，防止被阻断的离屏子项触发下层 `ScrollView` 自动滚入）；
       - 若 `route.slot != nullptr`，统一清除**全部来源**（`kPointer` 与 `kKey`）的标准按压状态（`pressed = false`、`press_source = core::PressSource::kNone`、`hold_confirmed = false`、`hold_elapsed_ms = 0`），覆盖 `Button`/`Switch`/`Slider` 及 `CustomInteractive`（`CustomInteractive` 回调与绘制仍照常执行）。
     - 若 `!blocked`：按既有逻辑计算 `route.focused`、在 `scroll_ != nullptr && route.focused` 时执行 `TrackFocusedChild(rect)`，再执行滚拖消耗与 `AcceptsPointer` 过滤。
4. **`ScrollView` 阻断与拖拽取消策略**：
   - 在 `BeginScrollView` 中，当 `context_.z_layer < context_.min_z_layer` 时：
     - 不将 `context_.gesture` 传入 `UpdateScroll`；
     - 若 `scroll.slot != nullptr && scroll.slot->scroll.dragging`，调用 `scroll.slot->scroll.EndDrag(0.0f)` 结束拖拽并清零速度（若当前越界仍允许既有弹簧回弹，已松手的惯性滑行不进入 `dragging` 分支）。
5. **宿主协同契约**：
   - 宿主负责消费触发关闭模态的该次事件、在下一帧切换新的 `prev_hits`（移除已关闭模态的命中条目），并在调用 `FocusManager` 导航时传入相同的 `min_z_layer`；保留下层 `next_hits` 注册确保模态关闭后的新帧可立即恢复焦点与独立点击。

### 3.4 `AlphaMaskDesc` 通用蒙版作用域不变量

1. **L1 蒙版模型继承（Spec 20）**：
   - `Canvas` 仅维护单个活动蒙版：内层有效蒙版替换外层蒙版，退出作用域时恢复为进入前的父蒙版。
   - `AlphaMaskDesc::origin` 为**设备坐标**，不会随 `ScrollView` 滚动偏移或父 `Canvas` 变换自动移动；蒙版透明像素不影响 `HitRegistry` 命中矩形。
2. **`PageBuilder::WithAlphaMask(const render::AlphaMaskDesc* mask, Fn&& body)`**：
   - 若 `context_.canvas == nullptr` 或 `(mask != nullptr && !mask->Valid())`：不修改画布蒙版，直接执行 `body()`。
   - 否则调用 `guard = canvas->EnterClipScope(canvas->Clip())`：
     - 若 `guard.active`：当 `mask == nullptr` 时调用 `canvas->ClearAlphaMask()`（显式暂停外层蒙版），否则调用 `canvas->SetAlphaMask(mask)`；执行 `body()` 后经 RAII 析构调用 `canvas->ExitClipScope(guard)` 恢复进入前的父蒙版与裁剪状态。
     - 若 `!guard.active`（裁剪栈已达 8 层）：不修改画布蒙版，沿用当前蒙版并安全执行 `body()`（绝不泄漏无法恢复的蒙版）。
3. **`CardProps::content_mask`**：
   - `Card` 自身背景（`RoundRect` / `NineSlice` / `StyleHooks::draw_card`）在 `content_mask` 之外绘制，继续继承父蒙版。
   - 当 `props.content_mask == nullptr` 时，子内容继承父蒙版；仅当 `props.content_mask != nullptr && props.content_mask->Valid()` 时，按与 `WithAlphaMask` 相同的 `EnterClipScope` 机制对子内容施加 `props.content_mask`（满裁剪栈时沿用当前蒙版并安全执行 `body()`），`Card` 结束时自动恢复。
4. **`ScrollViewProps::content_mask` 与滚动条裁剪隔离**：
   - `ScrollView` 复用自身 `scroll.clip_guard`：在 `BeginScrollView` 中，当 `scroll.clip_guard.active && props.content_mask != nullptr && props.content_mask->Valid()` 时调用 `canvas->SetAlphaMask(props.content_mask)`；`props.content_mask == nullptr` 时继承父蒙版。若 `ScrollView` 自身 `EnterClipScope` 失败（第 8 层），沿用既有行为清空 `visible_clip`，子项继续布局，可见绘制与指针命中受抑制，离屏可聚焦条目仍按既有规则注册。
   - 在 `EndScrollView` 中：
     1. 先调用 `canvas->ExitClipScope(scroll.clip_guard)`，精确恢复进入 `ScrollView` 前的父裁剪、父蒙版、父变换与质量；
     2. 随后若 `props.show_scrollbar && max_offset > 0.0f && !scroll.visible_clip.Empty()`：当 `canvas != nullptr` 时，顺序开启短命 `bar_guard = canvas->EnterClipScope(scroll.visible_clip)`（不增加峰值裁剪栈深），仅在 `bar_guard.active` 时调用 `DrawStyled(scroll.visible_clip, &StyleHooks::draw_scrollbar, ...)` 并立即 `canvas->ExitClipScope(bar_guard)`（确保滚动条继承父蒙版、避开 `content_mask`，且自定义 `draw_scrollbar` 即使调用 `ResetClip()` 或更改 mask/transform/quality 也无法突破 `scroll.visible_clip` 或泄漏给后续兄弟控件）。
5. **零拷贝借用与跨帧版本契约**：
   - `AlphaMaskDesc` 对象及其 `mask` 像素存储须在录制直至该帧 `DisplayList` 最后一次回放完成前保持有效且内容稳定；同址覆写蒙版像素时，调用方须递增 `AlphaMaskDesc::version` 以触发 L1 脏区更新。

### 3.5 `Backdrop` 控件与可选毛玻璃不变量

1. **布局与自动 ID**：
   - `PageBuilder::Backdrop(const BackdropProps& props)` 调用 `ResolveId(props.id)`，经 `AllocateRect(props.width, props.height)` 分配矩形（沿用既有布局规则：`ZStack` 中默认 `0×0` 填满当前容器，普通 `VStack`/`HStack` 取主轴剩余空间，直接作为 `ScrollView` 子项时主轴尺寸 `0` 产生空矩形需显式指定主轴尺寸），再经 `DrawStyled(rect, &StyleHooks::draw_backdrop, id, rect, props)` 绘制。
2. **默认绘制 `DrawBackdrop`（坐标语义统一与渐进退化）**：
   - **毛玻璃路径（仅 `#if MCUI_RENDER_EFFECTS`）**：仅当 `props.blur != nullptr && props.blur->radius > 0 && canvas.Transform().IsIdentity()` 时，调用 `canvas.CustomPixelPass(SubDrawId(id, 0), rect, render::EffectsPassStackBlur, props.blur, props.blur->radius, props.content_version)`，入队失败时计 1 次 `dropped_cmds`。
   - **退化色块路径（`MCUI_RENDER_EFFECTS` 关闭、`props.blur == nullptr`、`props.blur->radius == 0`，或父 `Canvas` 存在非单位变换）**：
     - 若 `props.fallback_tint.a == 0`：合法无操作（0 命令、0 `dropped_cmds`）。
     - 否则调用 `canvas.FillRect(SubDrawId(id, 0), rect, props.fallback_tint)`，入队失败时计 1 次 `dropped_cmds`。
3. **逐命令蒙版语义、录制/回放归属与零拷贝借用**：
   - 继承 Spec 20 的 L1 逐命令蒙版语义：`Canvas::CustomPixelPass`（与 `Canvas::Clear`）不绑定 `AlphaMaskDesc`，因此活动蒙版下毛玻璃 pass 仍作用于矩形区域，而退化 `FillRect` 受蒙版约束。
   - 录制与回放分离：`rect.Empty()` 由 `IsVisible` 拦截；空有效裁剪下 `CustomPixelPass` 合法跳过返回 `true`，非空 `FillRect` 仍尝试入队；入队失败（`DisplayList` 满或重复 ID）计 1 次 `dropped_cmds`。回放阶段若 `EffectsScratch` 不足或 `Alpha8` 目标配非零噪声，由 L1 回放返回 `kScratchExhausted` / `kInvalidConfig`，L3 不在回放期自动补画 tint。
   - `#if MCUI_RENDER_EFFECTS` 下 `props.blur` 指向的 `render::StackBlurPassParams` 对象须在录制直至最后一次回放完成前保持有效且内容稳定；同址修改 `blur` 参数（如 `tint`/`noise`）时须递增 `BackdropProps::content_version` 以触发脏区更新。

### 3.6 全局硬红线
- 严格遵循 `L3 → L2 → L1` 单向依赖。
- 严格满足 `-fno-exceptions -fno-rtti`、`-Wall -Wextra` 零警告。
- `libmcui_kit.a` 在 ALL OFF 与 ALL ON 下均**零隐式堆分配**（`nm -u -C` 零 `malloc`/`calloc`/`realloc`/`free`/`operator new`/`operator delete`）。
- ALL OFF 下 `libmcui_kit.a` 完整符号表（`nm -C`）**零 Effects 符号残留**（无 `EffectsPassStackBlur` / `StackBlur` / `CustomPixelPass`）。
- 5 个白名单文件全部位于非 `examples/` 目录，严格遵守**零注释**规范。

## 4. 边界条件与错误处理

- `PageContext::min_z_layer == 0`（默认）：对任何 `uint8_t z_layer` 均满足 `z_layer >= 0`，与既有行为（含禁用 `Slider` 焦点语义）100% 一致。
- `WithAlphaMask` / `CardProps::content_mask` / `ScrollViewProps::content_mask` 传入无效 `AlphaMaskDesc`（`!Valid()`）：安全忽略，不覆盖既有蒙版、不报错、不计 `dropped_cmds`。
- `WithAlphaMask(nullptr, body)` 嵌套在有效外层蒙版内：仅在 `body` 期间清除蒙版，退出后自动恢复外层蒙版；`Card`/`ScrollView` 的 `content_mask == nullptr` 继承父蒙版。
- 裁剪栈已达 8 层时：`WithAlphaMask` / `Card(content_mask)` 沿用当前蒙版并执行 `body()` 不泄漏；`ScrollView` 按既有行为清空 `visible_clip`。
- `Backdrop` 在 `rect.Empty()` 时由 `IsVisible(rect)` 拦截；非单位父变换时统一走 `FillRect` 退化路径；`fallback_tint.a == 0` 跳过不计数；入队失败计 1 次 `dropped_cmds`。

## 5. 可执行验收标准（Acceptance Criteria）

1. **ALL OFF 干净构建与全量单测**（默认 7 个 L1 可选开关全关）：
   - `cmake --preset headless` 与 `cmake --build` 零警告通过。
   - `ctest --test-dir build/headless --output-on-failure` 全部通过（**13/13**），且 `test_kit` 覆盖：
     - `PageContext::min_z_layer`：`z_layer < min_z_layer` 时 `Button`/`Switch`/`Slider`（含**禁用且原本持焦的 `Slider`** 返回 `focused == false` 且无焦点环，对照 `min_z_layer == 0` 保留既有行为）不响应点击/按键/手势、离屏焦点子项不改变下层 `ScrollView` 偏移、`CustomInteractive` 跨帧（按下→开模态→超过长按阈值→释放，覆盖 `kPointer` 与 `kKey`、有槽/无槽/无 Canvas）清除残留按压、`ScrollView` 残留拖拽被 `EndDrag(0.0f)` 结束、`next_hits` 仍保留下层条目；覆盖旧 `prev_hits`、空 `prev_hits`、`z_layer == min_z_layer` 正常交互及模态关闭切表后的下一次独立点击；
     - `AlphaMaskDesc`：部分重叠两张 mask 嵌套替换与恢复、`WithAlphaMask(nullptr, ...)` 临时暂停外层蒙版、非零 `origin`、非零滚动偏移、无效 `AlphaMaskDesc` 忽略、满裁剪栈（第 8 层 guard）下 `WithAlphaMask`/`Card`/`ScrollView` 各自预期行为，以及同址改写蒙版像素递增 `AlphaMaskDesc::version` 触发连续两帧脏区更新；
     - `CardProps::content_mask`（卡片背景继承父蒙版、子内容受 `content_mask` 约束）与 `ScrollViewProps::content_mask`（滚动内容受 `content_mask` 约束、滚动条继承父蒙版；自定义 `draw_scrollbar` 主动 `ResetClip()`、越界填充并修改 mask/transform/quality 时视口外像素与后续兄弟命令不受污染）；
     - `Backdrop` 默认退化为 `FillRect(fallback_tint)`、`fallback_tint.a == 0` 跳过不计数、父平移与部分裁剪下退化行为、`StyleHooks::draw_backdrop` 覆写及 `DisplayList` 满计 1 次 `dropped_cmds`。
2. **ALL ON 干净构建与全量单测**（7 个 L1 可选开关全开，含 `MCUI_RENDER_EFFECTS=ON`）：
   - 7 开关全开配置与构建零警告通过，`ctest --output-on-failure` 全部通过（**17/17**）。
   - `test_kit` 在 `#if MCUI_RENDER_EFFECTS` 下验证：
     - `Backdrop` 在单位父变换且 `blur != nullptr && blur->radius > 0` 时录制 `kCustomPass`（`EffectsPassStackBlur`、`read_radius == blur->radius`、`content_version` 透传），在 `blur == nullptr`、`blur->radius == 0` 或**非单位父变换**（与 OFF 对照）时退化为 `FillRect`；同址改写 `blur` 参数并递增 `content_version` 触发跨帧脏区更新；
     - 同一活动蒙版下分别回放 blur（pass 不受蒙版约束）与 tint（`FillRect` 受蒙版约束）符合 Spec 20 逐命令语义；
     - 真实毛玻璃像素回放：在高对比度边界底图上以**透明 tint（`a = 0`）+ 零噪声（`noise_amplitude = 0`）**经 `SoftwareRasterizer` + `RenderToSurface` + `EffectsScratch` 回放，断言边缘两侧因模糊产生预期像素变化且矩形外逐像素不变。
3. **Sanitizer 检查**：
   - ASan + UBSan 下运行 `test_kit`（ALL OFF 与 ALL ON）全部通过，零报告。
4. **零堆与零符号残留检查**：
   - `nm -u -C` 检查 ALL OFF 与 ALL ON 构建出的 `libmcui_kit.a`，零隐式堆分配/释放符号。
   - `nm -C`（完整符号表）检查 ALL OFF 构建出的 `libmcui_kit.a`，零 `EffectsPassStackBlur` / `StackBlur` / `CustomPixelPass` 符号残留。
5. **零注释、白名单与格式检查**：
   - 仅修改 §2 所列 5 个文件，无新增注释，三层单向依赖无破坏，`git diff --check` 通过。

## 6. 变更日志（Changelog）

- **2026-11-24**：初稿起草（`Draft`）。
- **2026-11-24**：按 `astra` 第 1 轮只读审查意见完成全部 3 条 P0、5 条 P1 与 1 条 P2 修订：`HasFocus` 统一遵守 `min_z_layer` 且 `PrepareInteraction` 先判模态阻断再跟踪焦点并统一清除 `kPointer`/`kKey` 标准按压；`EndScrollView` 退出内容 guard 后顺序开启短命 `bar_guard` 绘制滚动条（峰值栈深不变且防自定义 hook 越界/状态泄漏）；`DrawBackdrop` 限定仅在单位父变换下走 `CustomPixelPass`、非单位变换统一退化为 `FillRect`；补齐宿主协同契约、Spec 20 蒙版嵌套/坐标/满栈/逐命令语义、跨帧版本递增与录制/回放失败归属，以及高对比度透明 tint 零噪声毛玻璃像素验收。
- **2026-11-24**：`astra` 第 2 轮复核给出 `READY_TO_FREEZE`，正式冻结为 `Ready`。
- **2026-11-24**：验收通过（ALL OFF 13/13、ALL ON 17/17、ASan+UBSan、零堆与 ALL OFF 零 Effects 符号残留），归档至 `docs/specs/archive/`。
