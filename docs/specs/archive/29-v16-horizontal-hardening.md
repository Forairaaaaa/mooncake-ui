# Spec 29：v1.6 基线横向加固（Spec 26–28 审查收口）

- **Spec 编号**：29
- **状态**：`Accepted`（已验收并归档）
- **所属 Phase**：v1.6 横向加固（收口 v1.6 横向审查发现的全部 2 项 P0、8 项 P1 与 1 项 P2）
- **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/ARCHITECTURE.md`、`docs/specs/archive/26-l3-text-image-nineslice.md`、`docs/specs/archive/27-l2-layer-stack-and-transitions.md`、`docs/specs/archive/28-l3-mask-backdrop-and-modal.md`
- **依赖的已验收 Spec**：Spec 01–28（`docs/specs/archive/`），基线提交 `587ce3b`

## 1. 范围与非目标（Scope & Non-Goals）

### 本阶段目标（In Scope）
集中修复 v1.6 基线（Spec 26–28）横向审查确认的 11 项问题（2 P0 + 8 P1 + 1 P2，其中 #11 `README.md` 由 Architect/Owner 在归档收口时直接更新，不列入 Implementer 代码白名单），补齐对应回归测试与无头验收：

1. **P0-1 满裁剪栈 `WithAlphaMask` 防蒙版泄漏**：`Canvas` 新增只读 getter `AlphaMask() const`，`PageBuilder::WithAlphaMask`（及复用它的 `CardProps::content_mask`）在 `EnterClipScope` 失败（裁剪栈已满 8 层）时仍保留执行 `body()` 契约，并在退出前精确恢复进入前的 `alpha_mask`。
2. **P0-2 PlatformIO 宏解析与 ABI 一致性**：修复 `tools/pio_build.py`，区分 bare define（启用）与显式空替换 `-DX=`（报错终止），按不含 `'` 分隔符的可移植 64 位整数常量与“后定义覆盖先定义”规则解析 `MCUI_RENDER_*`，超范围或无法解析的值调用 `env.Exit(1)` 报错终止；新增通过脚本顶层入口验证的 `tests/unit/test_pio_build.py`。
3. **P1-3 `LayerStack::Remove` 中间无焦模态的恢复链续接**：在 `LayerEntry` 真实末尾追加内部状态字段 `bool saved_focus_from_empty = false;`（与既有 `saved_focus*` 同由 `LayerStack` 维护），精确区分“入栈时 `focus != nullptr && registry != nullptr` 且当时确实无焦”与“放弃捕获/失败捕获”，仅在前者允许移除中间模态时接续已校验恢复目标。
4. **P1-4 `CustomInteractive` 动态关闭 `needs_slot` 的旧槽按压清理**：`PageBuilder::PrepareInteraction` 在模态阻断分支中，当 `needs_slot == false` 时以零分配只读查找（`GetStateSlot(id, false)`）清理已有存活槽中的残留按压状态，且保持传给回调的 `route.slot == nullptr`。
5. **P1-5 多层 `PageBuilder` 默认 ID 隔离**：`z_layer == 0` 保持既有 ID 完全不变；`z_layer != 0` 时使用独立域分离标签 `kLayerSeedTag` 将 `context_.z_layer` 混入 `ClearBackground()` 背景 ID 并后置混入自动分配 ID（`id == kInvalidWidgetId`），在单个构建器自动序号 `< 0x80000000u` 内与 `z=0` + `PushId(uint32_t)` 输入编码结构正交。
6. **P1-6 跨层重叠 `ScrollView` 已命中高层条目时的滚拖阻断**：`PageBuilder::BeginScrollView` 在处理 `kDragStart` 时对照 `context_.prev_hits`，若 `start_pos` 命中更高层（`z_layer > context_.z_layer`）的有效条目则拒绝在本层启动滚拖（并明确无上层命中/空表/首帧时的宿主路由职责）。
7. **P1-7 `Image` 与 `NineSlice Card` 父变换下的统一可见性剔除与设备裁剪**：按最终选中的绘制路径判定（默认 `Image`、有效实例 `CardProps::background`、以及实例皮肤为空或无效且无自定义 `draw_card` hook 时回退至有效 `Theme::card_background`），对可见性剔除（`IsVisible`）与设备裁剪（`SetClip`）统一使用 `TransformBounds(rect)`。
8. **P1-8 `Matrix2D::TransformBounds` 大坐标宽整数防提前饱和**：以 `int32_t{rect.x} + rect.width` / `int32_t{rect.y} + rect.height` 计算局部半开右上角后再做仿射变换，修复大坐标快照经负平移回屏内被截短的问题。
9. **P1-9 Built-in 与 TTF 宽文本快慢路径对齐一致**：`default_styles.cc` 的 `DrawText` 快路径增加 `first.width < std::numeric_limits<int16_t>::max()` 约束；当单行宽触发 `int16_t` 饱和且对齐起点落在 `int16_t` 可表示范围内时，统一回退至保留宽精度的慢路径（`LayoutBuiltIn` / `DrawTtfTextLayout`），并明确饱和时的 ID 派生与裁剪栈语义。
10. **P1-10 `Canvas::PushSurfaceCommand` 与默认 `Image` 统一校验非法枚举**：`PushSurfaceCommand` 无条件校验 `ValidBlend` 与 `SampleMode <= kBilinear`；默认 `DrawImage` 在快慢分流前校验 `props.sample <= kBilinear`，覆盖 1:1 快路径与缩放慢路径。
11. **P2-11 文档基线版本号刷新（Architect/Owner 负责）**：`README.md` 指向 `docs/ARCHITECTURE.md` 的描述由 `v0.1` 刷新为 `v1.6`（本项由 Architect/Owner 直接处理，不属于 Implementer 白名单）。

### 非目标（Non-Goals）
- 不修改 `TextLayoutLine`、`Theme`、`BackdropProps`、`PageContext` 的字段布局或结构体 ABI（仅在 `LayerEntry` 真实末尾追加带默认初始化器的 `saved_focus_from_empty`）。
- 不修改 `src/render/text_layout.cc`（不改变 L1 对起点 `< INT16_MIN` 整行/整片跳过的既有几何契约）。
- 不改变 `PageBuilder` 默认面向单位父变换的整体设计，不将 `FillRect`/`RoundRect`/`Text`/`Backdrop` 改造为支持任意仿射变换。
- 不将 `ScrollView` 自身注册为 `HitRegistry` 条目（保持既有 `HitRegistry::Count()` 语义不变）。
- 不改动 `software_rasterizer.cc.o` 虚析构路径（其零分配口径继续以 Spec 22 为准）。

## 2. 目录与文件清单（Implementer 允许修改白名单）

Implementer 仅允许新增或修改以下 13 个文件（`README.md` 不在 Implementer 白名单内，由 Architect/Owner 在验收收口时单独更新）：
1. `include/mooncake_ui/render/matrix.h`（修改）
2. `include/mooncake_ui/render/canvas.h`（修改）
3. `src/render/canvas.cc`（修改）
4. `include/mooncake_ui/core/layer_stack.h`（修改）
5. `src/core/layer_stack.cc`（修改）
6. `include/mooncake_ui/kit/builder.h`（修改）
7. `src/kit/builder.cc`（修改）
8. `src/kit/default_styles.cc`（修改）
9. `tools/pio_build.py`（修改）
10. `tests/unit/test_compositor.cc`（修改）
11. `tests/unit/test_layer_transition.cc`（修改）
12. `tests/unit/test_kit.cc`（修改）
13. `tests/unit/test_pio_build.py`（新增）

## 3. 公开 API、数据结构与核心不变量

### 3.1 L1：`Canvas::AlphaMask`、`PushSurfaceCommand` 与 `Matrix2D::TransformBounds`

1. **`include/mooncake_ui/render/canvas.h` & `src/render/canvas.cc`**：
   - 新增只读查询方法（紧邻 `SetAlphaMask` / `ClearAlphaMask`）：
     ```cpp
     const AlphaMaskDesc* AlphaMask() const;
     ```
   - 返回当前活动的 `alpha_mask_` 借用指针（无活动蒙版时返回 `nullptr`）；返回值沿用 Spec 28 §3.4.5 的描述符与像素零拷贝借用生命周期契约，不转移所有权。
2. **`src/render/canvas.cc` — `Canvas::PushSurfaceCommand` 统一枚举校验**：
   - 无条件（移除 `!ValidBlend(cmd.blend_mode)` 外层的 `#if MCUI_RENDER_EFFECTS` 宏）校验 `!ValidBlend(cmd.blend_mode) || sample > SampleMode::kBilinear`；任一不合法时立即返回 `false` 且不向 `DisplayList` 入队（`DisplayList::Count()` 不变）。
   - 按各公开入口的实际形参覆盖：
     - `BlitSurface` / `BlitSubSurface`（无 `SampleMode` 形参）：非法 `BlendMode`（如 `BlendMode(255)`，或 ALL OFF 下的 Effects 混合模式）返回 `false`；
     - `BlitTransform` / `AlphaMaskTransform`：非法 `BlendMode` 或非法 `SampleMode`（如 `SampleMode(255)`）均返回 `false`。
3. **`include/mooncake_ui/render/matrix.h` — `Matrix2D::TransformBounds`**：
   - 将局部半开右上角从 `{static_cast<float>(rect.Right()), static_cast<float>(rect.Bottom())}` 改为：
     ```cpp
     {static_cast<float>(int32_t{rect.x} + rect.width),
      static_cast<float>(int32_t{rect.y} + rect.height)}
     ```
   - 先在宽精度中保留完整局部边界，再经 `detail::AffineBounds` 变换并按设备坐标范围 `[INT16_MIN, INT16_MAX]` 裁剪输出。

### 3.2 L2：`LayerEntry::saved_focus_from_empty` 与 `LayerStack::Remove` 恢复链接续

1. **`include/mooncake_ui/core/layer_stack.h`**：
   - 在 `LayerEntry` 真实末尾（`saved_focus_layer_id` 之后）追加带默认初始化器的内部维护字段：
     ```cpp
     bool saved_focus_from_empty = false;
     ```
   - 同既有 `saved_focus` / `saved_focus_z` / `saved_focus_layer_id`，该字段完全由 `LayerStack` 内部维护，调用方预填值在入栈时一律被归零覆盖（保持既有位置聚合初始化与直接调用源码兼容）。
2. **`src/core/layer_stack.cc` — `Push` 捕获来源标记**：
   - 每次成功 `Push(entry, focus, registry)` 先无条件将 `saved_focus = kInvalidWidgetId`、`saved_focus_z = 0`、`saved_focus_layer_id = kInvalidWidgetId`、`saved_focus_from_empty = false`。
   - 若 `layer.modal && focus != nullptr`：读取 `prev = focus->Focused()` 并调用 `focus->ClearFocus()`；
     - 当 `registry != nullptr && prev == kInvalidWidgetId`：置 `layer.saved_focus_from_empty = true`（标记入栈时确实无焦点，并非放弃或失败捕获）；
     - 当 `registry != nullptr && prev != kInvalidWidgetId` 且 `registry->FindById(prev) != nullptr`：按 Spec 27 既有逻辑记录 `saved_focus`、`saved_focus_z`、`saved_focus_layer_id`（`saved_focus_from_empty` 保持 `false`）；
     - 其他情况（`focus == nullptr`、`registry == nullptr` 或 `registry->FindById(prev) == nullptr`）：`saved_focus` 与 `saved_focus_from_empty` 均保持无效/`false`（明确标记放弃或失败捕获）。
3. **`src/core/layer_stack.cc` — `Remove` 中间模态接续规则**：
   - 当 `Remove(id, focus, registry)` 移除的层 `removed`（原下标 `index`）满足 `removed.modal && !was_top_modal` 时，从 `index + 1` 向上查找首个 `upper.modal == true` 的层 `upper`：
     - 满足以下任一条件时，将 `removed` 的 `(saved_focus, saved_focus_z, saved_focus_layer_id, saved_focus_from_empty)` 整体接续给 `upper`：
       1. `upper.saved_focus != kInvalidWidgetId && upper.saved_focus_layer_id == removed.id`（原有精确归属接续）；
       2. `upper.saved_focus == kInvalidWidgetId && upper.saved_focus_from_empty`（`upper` 入栈时确实无焦点；支持多层连续无焦模态 A → B → C 链式接续）。
     - 若 `upper` 为放弃捕获或失败捕获（`upper.saved_focus == kInvalidWidgetId && !upper.saved_focus_from_empty`），或 `upper` 保存的是非 `removed` 的其他层/栈外目标（`upper.saved_focus != kInvalidWidgetId && upper.saved_focus_layer_id != removed.id`），均保留 `upper` 原有字段不变。
     - 此分支不修改当前活跃焦点；当 `upper` 后续弹出时，仍须经 `RestoreFocus` 验证 `owner` 存活与 `registry` 有效性。

### 3.3 L3：`WithAlphaMask` 满栈恢复、`PrepareInteraction` 阻断清槽、多层默认 ID、跨层 `ScrollView`、仿射裁剪、宽文本与 `Image` 枚举校验

1. **`include/mooncake_ui/kit/builder.h` — `PageBuilder::WithAlphaMask` 满裁剪栈不泄漏**：
   - 当 `canvas == nullptr || (mask != nullptr && !mask->Valid())` 时，继续遵守 Spec 28 既有语义：不修改画布蒙版，直接执行 `body()`。
   - 否则在调用 `canvas->EnterClipScope(canvas->Clip())` 前记录 `const render::AlphaMaskDesc* const saved_mask = canvas->AlphaMask()`：
     - 若 `scope.guard.active` 为 `true`：按 Spec 28 既有逻辑设置/清除蒙版，退出时由 `CanvasScope` 调用 `ExitClipScope` 恢复全部状态；
     - 若 `scope.guard.active` 为 `false`（裁剪栈满 8 层）：不修改进入时的蒙版，照常执行 `body()`；在 `body()` 返回后（即使 `body()` 内自定义 hook 或直接持 `Canvas` 的回调调用了 `ClearAlphaMask()`/`SetAlphaMask()`），无条件按 `saved_mask` 恢复（`saved_mask == nullptr ? canvas->ClearAlphaMask() : static_cast<void>(canvas->SetAlphaMask(saved_mask))`）。
   - `CardProps::content_mask` 经由 `WithAlphaMask` 自动继承同一保护。
2. **`src/kit/builder.cc` — `PageBuilder::PrepareInteraction` 动态 `needs_slot` 阻断清槽**：
   - 在 `const bool blocked = context_.z_layer < context_.min_z_layer;` 分支中：
     - 保持 `route.slot` 为原有值（当 `needs_slot == false` 时传给 `CustomInteractive` 回调的 `info.slot` 仍为 `nullptr`）；
     - 使用局部指针 `core::WidgetStateSlot* existing = route.slot != nullptr ? route.slot : GetStateSlot(id, false);`（`create = false`，零槽位分配、绝不增加 `dropped_slots`），若 `existing != nullptr` 则调用 `ClearPress(*existing)`。
3. **`src/kit/builder.cc` — 多层 `PageBuilder` 默认 ID 隔离**：
   - 定义独立层域分离常量 `constexpr uint32_t kLayerSeedTag = 0x5a4c5952u;`（最高位为 `0`，与 `kFirstAutoId = 0x80000000u` 最高位为 `1` 的序列域结构正交）。
   - `ClearBackground()`：
     - `context_.z_layer == 0`：继续使用 `kBackgroundId`（`0x7fffffffu`）；
     - `context_.z_layer != 0`：使用 `core::CombineId(kBackgroundId, kLayerSeedTag ^ context_.z_layer)`。
   - `ResolveId(WidgetId id)`：
     - `id == core::kInvalidWidgetId`：
       - 先计算基础自动 ID：`const WidgetId base = core::CombineId(id_stack_.Current(), kFirstAutoId + auto_seq_++);`；
       - `context_.z_layer == 0`：直接返回 `base`（保持零层既有精确 ID 不变）；
       - `context_.z_layer != 0`：将层标签后置混入，返回 `core::CombineId(base, kLayerSeedTag ^ context_.z_layer)`（在单个 `PageBuilder` 自动序号 `auto_seq_ < 0x80000000u` 未回绕前提下，零层外层 `CombineId` 第二参最高位恒为 `1`、非零层恒为 `0`，任意 `z=0` 下 `PushId(uint32_t)` 均无法构造出与非零层相同的 `(lhs, rhs)` 输入对；32 位 FNV-1a 哈希提供确定性输入编码分离而非密码学无碰撞保证）。
     - `id != core::kInvalidWidgetId`：保持既有行为不变（`id_stack_.Depth() == 0 ? id : core::CombineId(id_stack_.Current(), id)`）。
   - 同 `z_layer` 下多 `PageBuilder` 共用表时，仍由宿主使用 `PushId(layer_id)` 区分，并由单层负责 `ClearBackground()`。
4. **`src/kit/builder.cc` — `BeginScrollView` 已命中高层条目时的跨层滚拖阻断**：
   - 在 `context_.z_layer >= context_.min_z_layer` 且 `context_.gesture != nullptr` 时：
     - 当 `context_.gesture->type == core::GestureType::kDragStart` 且 `context_.prev_hits != nullptr`：查询 `const WidgetId top_id = context_.prev_hits->HitTest(context_.gesture->start_pos, context_.min_z_layer);`；若 `top_id != core::kInvalidWidgetId`，取 `const core::HitEntry* top_hit = context_.prev_hits->FindById(top_id)`，若 `top_hit != nullptr && top_hit->z_layer > context_.z_layer`，则跳过本次 `UpdateScroll`（拒绝在本层起拖）。
     - 同层（`top_hit->z_layer == context_.z_layer`）或无更高层命中时照常进入 `UpdateScroll`；一旦本层 `state.dragging` 置为 `true`，后续 `kDragMove`/`kDragEnd` 持续由该层消费直至释放或被更高模态层阻断。
   - **宿主职责边界**：本机制基于 `prev_hits` 仲裁；当上层在 `start_pos` 处无任何 `HitRegistry` 条目（例如纯 `Label` 滚动视图、空白 padding、空 `prev_hits` 或首帧 `prev_hits` 尚未建立）时，若宿主希望整个上层视口独占手势，应由宿主按层视口拦截手势或在上层放置可命中背景面板。
5. **`src/kit/builder.cc` — `Image` 与 `NineSlice Card` 统一可见性与仿射设备裁剪**：
   - 定义设备包围盒辅助逻辑：当 `transform_aware && canvas != nullptr && !canvas->Transform().IsIdentity()` 时，计算 `const Rect device_rect = canvas->Transform().TransformBounds(rect);`；否则 `device_rect = rect`。
   - 对以下三条实际走仿射光栅的路径，**可见性剔除（`IsVisible(device_rect)`）与绘制裁剪（`canvas->SetClip(previous_clip.Intersect(device_rect))`）必须使用同一个 `device_rect`**（传入样式绘制函数的布局形参仍为局部 `rect`）：
     1. `BeginCard` 中 `props.background != nullptr && props.background->surface.Valid()`（直绘 `internal::DrawCardSkin`）；
     2. `BeginCard` 中未走有效实例皮肤且 `styles_.draw_card == nullptr && theme_.card_background != nullptr && theme_.card_background->surface.Valid()`（含 `props.background == nullptr` 与 `props.background` 非空但 `surface` 无效两种回退至主题九宫格皮肤的情形）；
     3. `PageBuilder::Image` 中 `styles_.draw_image == nullptr`（默认 `DrawImage` 走 `BlitSurface`/`BlitTransform`）。
   - 其他非仿射基础控件、`Backdrop` 与自定义 `draw_card`/`draw_image` hook 保持原有局部 `rect` 可见性与裁剪不变。
6. **`src/kit/default_styles.cc` — 宽文本快路径对齐防饱和与 `DrawImage` 枚举校验**：
   - **宽文本对齐（#9）**：`DrawText` 的 `fast` 条件增加 `&& first.width < std::numeric_limits<int16_t>::max()`。
     - **语义与保证范围**：当对齐后的逻辑起点 `x` 落在 `int16_t` 可表示范围 `[INT16_MIN, INT16_MAX]` 内时，触发 `int16_t` 饱和（`first.width == INT16_MAX`）的 Built-in 与 TTF 单行文本退出 Spec 26 单命令快路径，回退至保留宽精度的慢路径（`LayoutBuiltIn` / `DrawTtfTextLayout`），产出与慢路径一致的精确对齐起点；该饱和回退分支使用 `DrawIdGen` 派生 ID 并按既有慢路径规则申请 1 层 `PushClip(box)`（满 8 层裁剪栈时返回 `false` 并计 1 次 `dropped_cmds`）。
     - 若对齐后整行/整片起点 `< INT16_MIN`，继续沿用既有 L1/L3 慢路径行为（因 `Point` 为 `int16_t` 无法表示而跳过，不计错误）。BitmapFont 短串快路径（≤24 字节、`x_advance <= 255`）宽度上界为 6120，不会触发饱和。
   - **默认 `DrawImage` 枚举校验（#10）**：在 `DrawImage` 执行 1:1 `BlitSurface` vs 仿射 `BlitTransform` 分流**之前**，先校验 `props.sample <= render::SampleMode::kBilinear`；若非法，直接调用 `CountDropped(data, false); return;`（0 新增命令、恰好 1 次 `dropped_cmds`）。非法 `props.blend` 由下游 `BlitSurface`/`BlitTransform` 经 `PushSurfaceCommand` 统一拒收并计 1 次 `dropped_cmds`。`PageBuilder::Image` 继续返回分配到的局部布局 `Rect`；`src.Empty()`、`props.opacity == 0`（0 命令、0 drops）及自定义 `StyleHooks::draw_image` 保持既有规则不变。

### 3.4 PlatformIO 宏解析契约（`tools/pio_build.py`）

1. 保留 PlatformIO/SCons 下 `Import("env", "pio_lib_builder")` 的顶层执行入口；将核心处理逻辑封装为可独立调用的函数，同时顶层在 SCons 环境执行时直接调用该函数。
2. 对 `env.get("CPPDEFINES", [])` 中的 7 个 `MCUI_RENDER_*` 开关按出现顺序逐项解析（**后定义覆盖先定义**：启用则 `active.add(name)`，禁用则 `active.discard(name)`）：
   - **裸定义（bare define）**：字符串 `"MCUI_RENDER_X"`（不含 `=`）或二元组 `("MCUI_RENDER_X", None)` → 启用（`True`）。
   - **显式空替换**：字符串 `"MCUI_RENDER_X="` 或二元组 `("MCUI_RENDER_X", "")`（以及仅含空白字符的串）→ **非法**（与 C/C++ 预处理器 `#if MCUI_RENDER_X` 报错一致），输出明确错误至 `sys.stderr` 并调用 `env.Exit(1)`。
   - **整数值（SCons 预归一后的 Python `int`）**：若 `isinstance(value, int) and not isinstance(value, bool)`，须满足无告警十进制 64 位有符号范围 `-(1 << 63) + 1 <= value <= (1 << 63) - 1`（即 `[-9223372036854775807, 9223372036854775807]`；拒收 `-(1 << 63)` 以避免 SCons 输出十进制 `-9223372036854775808` 在 `-Wall -Wextra` 下触发编译器告警，超界一律报错 `env.Exit(1)`），范围内按 `value != 0` 决定启停（注：PlatformIO/SCons 解析 `build_flags` 时可能先将裸数字如 `08` 归一为 Python `int`，脚本按传入 `CPPDEFINES` 的值判定；`bool` 实例视为非法）。
   - **字符串整数字面量（可移植 64 位 C/C++ 整数字面量子集，禁用 `'` 分隔符以兼容 SCons POSIX 命令行传参）**：去除首尾空白后严格匹配：
     - 可选符号 `[+-]?`；
     - 十六进制 `0[xX][0-9a-fA-F]+`、二进制 `0[bB][01]+`、八进制 `0[0-7]*`、或十进制 `[1-9][0-9]*`；
     - 可选合法整数后缀：`(?:[uU](?:ll|LL|[lL])?|(?:ll|LL|[lL])[uU]?)?`（拒绝 `0UU`、`0ULu`、`1lL` 等非法后缀，且**禁止负号 `-` 与无符号后缀 `u`/`U` 组合**）。
     - **统一 64 位零告警范围校验**（确保宿主 Clang 与 Xtensa GCC 在 `-Wall -Wextra` 下预处理器真值一致且零告警，杜绝超 64 位常量截断为 0 引发 ABI 分裂）：
       - 无负号 `-` 且含无符号后缀（`u`/`U`）或为非十进制字面量（`0x`/`0b`/`0`）：须满足 `0 <= val <= (1 << 64) - 1`（`0xffffffffffffffff`）；
       - 带负号 `-` 的非十进制字面量（`0x`/`0b`/`0`，无 `u`/`U` 后缀）：须满足 `-(1 << 63) <= val <= 0`（如 `-0x8000000000000000` 在 Clang 与 Xtensa GCC 下均零告警通过）；
       - 无无符号后缀的十进制字面量（无论正负）：须满足 `-(1 << 63) + 1 <= val <= (1 << 63) - 1`（拒收十进制 `-9223372036854775808` 与 `9223372036854775808`）；
       - 超出上述范围的值（例如 `0x10000000000000000ULL`、`18446744073709551616U`、`9223372036854775808`、`-9223372036854775808`）一律向 `sys.stderr` 输出错误并调用 `env.Exit(1)`。
     - 范围内按 `val != 0` 启用、`val == 0` 禁用。
   - **其他任何值**（如 `foo`、`true`、`1+1`、`1.0`、`08` 字符串、`1'0UL`、`-1U` 等）：向 `sys.stderr` 输出包含宏名与原始值的明确错误消息，并调用 `env.Exit(1)` 终止构建（禁止静默启用）。

### 3.5 全局硬红线
- 严格遵循 `L3 → L2 → L1` 单向依赖。
- 严格满足 `-fno-exceptions -fno-rtti`、`-Wall -Wextra` 零警告。
- `libmcui_core.a` 与 `libmcui_kit.a` 零隐式堆分配/释放符号，`libmcui_render.a` 零隐式分配符号（`malloc`/`calloc`/`realloc`/`free`/`operator new`）；ALL OFF 下 `libmcui_kit.a` 完整符号表零 Effects/TTF 符号残留。
- 全部白名单 C++ 文件位于非 `examples/` 目录，严格遵守**零注释**规范。

## 4. 边界条件与错误处理

- **#1 满裁剪栈 `WithAlphaMask`**：父蒙版为有效指针或 `nullptr` 两种情形下，在压满 8 层裁剪栈时于 `WithAlphaMask` body 内通过 `draw_backdrop` hook 或直接持 `Canvas` 调用 `ClearAlphaMask()` / `SetAlphaMask(&other)`，退出后兄弟命令的 `alpha_mask` 必须精确恢复为进入前的 `saved_mask`（不使用在满栈时会跳过回调的 `CustomCanvas` 作为唯一触发手段）；传入无效 `AlphaMaskDesc` 仍沿用 Spec 28 的忽略并直接执行 body 语义。
- **#2 `tools/pio_build.py`**：通过脚本顶层执行验证 bare define、显式空替换 `-DX=` 报错、`0U`/`0UL`/`0x0`/`0b0`/`00`/`010`、64 位边界正例（`0xffffffffffffffffULL`、`(1<<63)-1`、`-9223372036854775807`、`-0x8000000000000000`）通过与越界/告警反例（`0x10000000000000000ULL`、`9223372036854775808`、十进制 `-9223372036854775808`、`-0x8000000000000001` 及 Python `int` `-(1<<63)` / `1<<64`）报错、两种覆盖顺序（`1`→`0U` 与 `0U`→`1`）、非法值（`foo`/`true`/`0UU`/`1+1`/`1lL`/`1'0UL`/`-1U`）触发 `env.Exit(1)` + stderr 输出，并核对 `env["CPPDEFINES"]` 与 `srcFilter` 最终产物。
- **#3 `LayerStack::Remove`**：成对验证：
  - **真实无焦正例**：Base(`101`) → Push A(保存 `101` 并清焦) → Push B(A 尚未获焦，传 `&focus, &valid_registry`，断言 `B.saved_focus_from_empty == true`) → Remove A → `layers.Pop(&focus, &valid_registry)` 恢复 `101`（以及 3 层无焦链 A→B→C）；
  - **放弃/失败捕获反例**：（a）`Push(B, nullptr, nullptr)`；（b）`Push(B, &focus, nullptr)`；（c）**先用有效表将焦点置于 A 上的控件 `102`**，再以缺少 `102` 的旧表调用 `Push(B, &focus, &stale_registry)`，断言 `B.saved_focus == kInvalidWidgetId && !B.saved_focus_from_empty` → Remove A → 以有效表 `layers.Pop(&focus, &valid_registry)`，三类反例最终焦点均清空（绝不继承 `101`）；同时保留既有存活 HUD、失活 owner、旧/新 registry 断言。
- **#4 `CustomInteractive`**：`needs_slot=true` 按下 → 模态阻断帧 `needs_slot=false`（传给回调 `info.slot == nullptr`、`dropped_slots == 0`、已有槽按压清零）→ 模态关闭恢复 `needs_slot=true` + `dt_ms=100` 不误触发 `confirmed`；无历史槽时 `needs_slot=false` 阻断零分配。
- **#5 多层 `PageBuilder` 默认 ID**：验证 `z=0` 与 `z=10` 共用表时各自 `ClearBackground()` 与无显式 ID 按钮零冲突（2 个独立槽、2 个 hit、各自命令完整入表、次帧点击正确归属）；**并专项验证 `z=0` + `PushId(10u)` 以及 `z=0` + `PushId(0x5a4c5958u)` 与 `z=10` 根作用域首个自动按钮均互不碰撞**（各自拥有独立 hit、独立槽与独立绘制命令）；保留 `z=0` 既有精确 ID 断言。
- **#6 重叠 `ScrollView`**：`z=1`（modal）与 `z=2`（HUD），`min_z_layer=1`，`prev_hits` 命中 `z=2` 子项时完整运行 `kDragStart → kDragMove → kDragEnd` 序列：仅 `z=2` 滚拖，`z=1` 保持 `dragging=false` 且 `offset == 0`；保留同层 `z=1` 子项拖滚与模态阻断 `EndDrag(0.0f)` 取消。
- **#7 `Image` 与 `NineSlice Card` 仿射裁剪与可见性**：`Scale(2, 2)`、非零局部框 `{10, 12, 4, 3}` 回放至 64×64 目标，覆盖（a）默认 `Image`、（b）有效实例 `CardProps::background`、（c）无效实例 `CardProps::background` + 有效主题 `Theme::card_background` + 无自定义 hook、以及（d）`ScrollView` 内局部框与 `visible_clip` 不交但变换后设备框相交的场景；逐像素断言 `{20, 24, 8, 6}` 内 48 个红像素及框外邻点无污染，`dropped_cmds == 0`。
- **#8 `Matrix2D::TransformBounds`**：`{32765, 0, 8, 4}` 经 `Translate(-32760, 0)` 输出 `{5, 0, 8, 4}`，`SnapshotTransition::Compose` 完整回放 32 像素。
- **#9 宽文本右对齐与居中对齐**：Built-in（`scale=255`，23 个 `A`，宽 4000 右对齐起点 `-30935` + 居中对齐对照）与 `#if MCUI_RENDER_TTF`（`100px`，609 个 `A`，宽 4000 右对齐起点 `-28809` 与慢路径一致 + 居中对齐对照）；覆盖饱和满裁剪栈返回 `false` 计 `dropped_cmds`。
- **#10 非法枚举统一拒收**：L1 覆盖 `BlitSurface`/`BlitSubSurface`（非法 `BlendMode(255)`）与 `BlitTransform`/`AlphaMaskTransform`（非法 `BlendMode(255)` 与 `SampleMode(255)`）在 ALL OFF 与 ALL ON 下返回 `false` 且表长不变；L3 `Image` 覆盖 **1:1 快路径**与**缩放慢路径**传 `SampleMode(255)` 与 `BlendMode(255)` 在 ALL OFF 与 ALL ON 下均返回有效布局矩形、0 新增命令、恰好计 1 次 `dropped_cmds`，且保留 `opacity == 0`（0 drops）与无效源（0 drops）语义。

## 5. 可执行验收标准（Acceptance Criteria）

1. **四组配置干净构建与全量 CTest**：
   - ALL OFF（`headless` 预设）：零警告，**13/13** 通过。
   - ALL ON（7 个可选开关全开）：零警告，**17/17** 通过。
   - 仅 `MCUI_RENDER_TTF=ON`：零警告，**14/14** 通过。
   - 仅 `MCUI_RENDER_EFFECTS=ON`：零警告，**14/14** 通过。
2. **新增/更新单元测试全覆盖**：
   - `test_compositor`、`test_layer_transition`、`test_kit` 覆盖 §4 全部 C++ 边界与回归断言。
   - `python3 -m unittest tests/unit/test_pio_build.py tests/unit/test_bake_icon.py` 全部通过（且 `test_pio_build.py` 经脚本顶层入口验证，并比对关键字面量与宿主 C++ 预处理器真值一致性）。
3. **无头示例视觉与诊断验收**：
   - 运行 `build/headless/l3_settings_demo` 输出至临时目录（结束后清理），确认暗色与亮色双主题 PNG、脏区标注图及全部 14 份 JSON 诊断报告生成正常，且 `dropped_cmds == 0`、`dropped_hits == 0`、`dropped_slots == 0`。
4. **Sanitizer 验证**：
   - ASan + UBSan（ALL OFF 与 ALL ON）下运行 `test_compositor`、`test_layer_transition`、`test_kit`，全部通过，零报告。
5. **零堆、符号隔离、零注释与格式检查**：
   - `nm -u -C` 确认 `libmcui_core.a`/`libmcui_kit.a` 零隐式堆分配/释放符号，`libmcui_render.a` 零分配符号；ALL OFF 下 `nm -C libmcui_kit.a` 零 Effects/TTF 符号残留。
   - 白名单文件无新增注释，`git diff --check` 通过。

## 6. 变更日志（Changelog）

- **2026-11-24**：初稿起草（`Draft`），汇总裁决 v1.6 横向审查全部 11 项发现（2 P0、8 P1、1 P2）。
- **2026-11-24**：按 `codex 6.2 astra` 第 1 轮只读审查意见完成全部 8 项修订（2 P0、5 P1、1 P2）。
- **2026-11-24**：按 `codex 6.2 astra` 第 2 轮只读审查意见完成剩余 3 项修订与 1 处术语修正：
  - **#2（P0）**：为字符串与 Python `int` 统一加入 64 位可表示范围校验（超界 `env.Exit(1)`，禁止负号配 `u`/`U` 后缀），禁用不兼容 SCons POSIX 命令行传参的 `'` 分隔符，并补充上界/上界+1 测试项；
  - **#3（P1）**：补齐 §4 失败捕获测试夹具（先用有效表将焦点置于 A 上的 `102`，再用缺少 `102` 的旧表 Push B 并断言 `!saved_focus_from_empty`）；
  - **#5（P1）**：将非零层标签改为后置混入 `CombineId(base, kLayerSeedTag ^ z_layer)`，在单个构建器自动序号 `< 0x80000000u` 内与 `z=0` 自动 ID 输入编码结构正交；
  - **#10（术语修正）**：将 §3.3.6 的 `!src.Valid()` 修正为 `src.Empty()`。
- **2026-11-24**：按 `codex 6.2 astra` 第 3 轮终核意见完成最后 3 处收口修订（#2 拒收十进制 `-9223372036854775808` 及 Python `int` `-(1<<63)` 并保留 `-0x8000000000000000` 为零告警下界正例；#3 校正 §4 `layers.Pop(&focus, &valid_registry)` 签名写法；#5 限定结构隔离前提为 `auto_seq_ < 0x80000000u`），正式冻结为 `Ready`。
- **2026-11-24**：验收通过（四组构建 ALL OFF 13/13、ALL ON 17/17、仅 TTF 14/14、仅 EFFECTS 14/14、ASan+UBSan、`l3_settings_demo` 14 份 JSON 零丢弃、Python 8/8 含 `pio_build.py` 超大整数安全十六进制回退、零堆与 ALL OFF 零符号残留、零注释），Architect 同步完成 `README.md` 基线版本刷新并归档至 `docs/specs/archive/`。
