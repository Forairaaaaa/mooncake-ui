# Spec 08: v0.2 边界安全加固、硬件契约收紧与性能优化

* **Spec 编号**：`08-v02-hardening-and-perf`
* **状态**：`Accepted`
* **目标阶段**：v0.2 Hardening（基于 v0.1 跨模型独立审计结果）
* **依赖的已验收 Spec**：`docs/specs/archive/01`–`07`（均已 `Accepted`）
* **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/ARCHITECTURE.md`
* **编码约束提醒**：Google C++20（`-fno-exceptions -fno-rtti`）、`snake_case.h/.cc`、**非 `examples/` 严禁写任何注释**、核心层零动态堆分配、严禁引入 GPL 依赖。

## 1. 范围与非目标

### 本阶段必须交付
1. **`[P0]` `Canvas` 作用域裁剪深度锁与 `CustomCanvas` 安全隔离**：
   * 在 `mcui::render::Canvas` 新增 `ClipGuard`、`EnterClipScope(const Rect&)` 与 `ExitClipScope(const ClipGuard&)`，锁定 `PopClip()` 深度下限，确保 `CustomCanvas` 回调无论多压、少弹、主动 `PopClip()` 还是改图层，退出后外层 `clip`、`clip_depth` 与 `z_layer` 100% 精确恢复。
2. **`[P1]` 输入归属收口与 32 位时钟回绕修复（`mcui::core` + `mcui::kit`）**：
   * `WidgetStateSlot` 区分按压来源（`press_source`：无 / 指针 / 焦点键）；`UpdateClickable` 在焦点离开或收到 `kKeyUp(kSelect)` 时立即取消按键按压态，消除失焦后误触发长按确认。
   * `PageBuilder::PrepareInteraction` 按 `prev_hits->HitTest(gesture->start_pos)` 过滤 `kDragStart` / `kDragMove`；`UpdateRange` 仅在已进入拖拽状态时响应 `kDragMove`，杜绝重叠滑块同时串动。
   * `GestureRecognizer` 采用有符号 32 位差值计算经过时间，同时支持 49.7 天自然回绕与小幅时钟倒退防御。
3. **`[P1]` `Surface → Present` 硬件契约收紧与窄脏区条带紧密打包（`mcui::render`）**：
   * `Compositor::CanRender` 强制校验 `primary_surface.format == caps.format`、有效 `secondary_surface` 格式一致且与 `primary_surface` 像素内存区间不重叠、以及 `kPartialStrip` 下 `primary_surface` 宽高满足 `align_x` / `align_y` 最小步长。
   * `Compositor::RenderTiles` 按 `align_x` / `align_y` 对齐切块步长，确保每次 `Present` 的 `tile` 坐标与尺寸满足面板硬件对齐；同时当条带缓冲本身紧密连续（`stride_px == width`）时，以 `stride_px = tile.width` 紧密打包当前 tile，使窄脏区（如 40×32）在 `M5GfxBackend` 中直接命中单次整块 `pushImageDMA` 快路径，不再退化为逐行 `pushImage`。
4. **热路径与诊断优化**：
   * `DirtyTracker::AddChanges` 增加同下标同 ID 的 O(1) 快路径，将稳定帧 Diff 从 O(N²) 降至 O(N)；`Compositor::RenderFrame` 在无变化帧跳过无意义的 `prev_.CopyFrom(curr)`。
   * `WasmBackend` 脏区记录容量上限收敛为固定小常量 `kMaxRecordedDirtyRects = 64`（消除 ~450 KiB 过度预留）。
   * `PageBuilder` 增加零堆分配轻量诊断 `PageDiagnostics`（`dropped_cmds`、`dropped_hits`、`dropped_slots`）。
5. **板端示例去重与构建清理**：
   * 抽取 `examples/shared/m5unified_demo_page.h` 供 `examples/esp_idf_m5unified/` 与 `examples/pio_m5unified/` 共享；将大命令数组移出任务栈放入静态/持久存储；将 `page.Draw` 纳入完整帧耗时统计；修正 `examples/pio_m5unified/platformio.ini` 避免 `-fno-rtti` 传入 C 编译单元产生告警。

### 本阶段明确不做（Non-Goals）
* 不引入全局 UI 单例、二遍布局、堆扩容或保留式控件树。
* 不重写 `SoftwareRasterizer` 定点光栅或移除现有抗锯齿路径。
* 不更改 `mcui::render` / `mcui::core` / `mcui::kit` 的三层单向依赖方向。

## 2. 目录与文件清单

```text
mooncake-ui/
├── include/mooncake_ui/
│   ├── render/
│   │   └── canvas.h                        (更新: 新增 ClipGuard / EnterClipScope / ExitClipScope)
│   ├── core/
│   │   └── state_store.h                   (更新: WidgetStateSlot 新增 PressSource)
│   └── kit/
│       └── builder.h                       (更新: CustomCanvas 改用 ClipGuard, 新增 PageDiagnostics)
├── src/
│   ├── render/
│   │   ├── canvas.cc                       (更新: 裁剪深度下限锁与作用域恢复)
│   │   ├── dirty_tracker.cc                (更新: 同下标同 ID 快路径)
│   │   └── compositor.cc                   (更新: 格式/非重叠/对齐校验、对齐切块、紧密 tile 打包、静止帧跳过拷贝)
│   ├── core/
│   │   ├── gesture.cc                      (更新: 32 位自然回绕与倒退区分)
│   │   └── behaviors.cc                    (更新: 按压来源追踪、失焦取消按键长按、Range 拖拽归属防串动)
│   └── kit/
│       └── builder.cc                      (更新: Drag 遮挡过滤、Diagnostics 统计)
├── backends/wasm/
│   └── wasm_backend.cc                     (更新: 脏区记录预留上限改为 64)
├── examples/
│   ├── shared/
│   │   └── m5unified_demo_page.h           (新增: 共享板端页面与输入路由，含简洁引导注释)
│   ├── esp_idf_m5unified/main/main.cc      (更新: 复用共享页面、命令数组移出栈、完整帧计时)
│   └── pio_m5unified/
│       ├── platformio.ini                  (更新: 仅向 C++ 传 -fno-rtti)
│       └── src/main.cpp                    (更新: 复用共享页面、命令数组移出栈、完整帧计时)
└── tests/unit/
    ├── test_compositor.cc                  (更新: 对齐/格式/非重叠/紧密 tile/静止帧回归测试)
    ├── test_m5gfx_backend.cc               (更新: 窄脏区紧密 tile 单次 DMA 与严格对齐校验)
    ├── test_input_gesture.cc               (更新: 32 位回绕 0xffffff00 -> 0x200 长按与小幅倒退测试)
    ├── test_animator_behaviors.cc          (更新: 失焦松键不误确认、Range 半路 DragMove 不串动)
    └── test_kit.cc                         (更新: CustomCanvas 异常压弹栈恢复、重叠滑块不串动、PageDiagnostics)
```

## 3. 冻结的公开 API 与核心不变量

### 3.1 `Canvas` 作用域裁剪锁（`include/mooncake_ui/render/canvas.h`）

```cpp
struct ClipGuard {
  std::size_t saved_depth = 0;
  std::size_t saved_min_depth = 0;
  Rect saved_clip{};
  uint8_t saved_layer = 0;
  bool active = false;
};
```

在 `mcui::render::Canvas` 中新增：

```cpp
  ClipGuard EnterClipScope(const Rect& clip);
  void ExitClipScope(const ClipGuard& guard);
```

* **不变量**：
  * `Canvas` 新增私有成员 `std::size_t min_clip_depth_ = 0;`。
  * `PopClip()` 当 `clip_depth_ <= min_clip_depth_` 时返回 `false` 且不做任何修改。
  * `EnterClipScope(clip)`：保存当前 `clip_depth_`、`min_clip_depth_`、`clip_`、`z_layer_`；若 `clip_depth_ == kMaxClipStackDepth`，返回 `active = false`；否则将 `clip_.Intersect(clip)` 压栈、将 `min_clip_depth_` 置为新 `clip_depth_` 并设置 `clip_` 为该交集，返回 `active = true`。
  * `ExitClipScope(guard)`：若 `!guard.active` 直接返回；否则无条件恢复 `clip_depth_ = guard.saved_depth`、`min_clip_depth_ = guard.saved_min_depth`、`clip_ = guard.saved_clip`、`z_layer_ = guard.saved_layer`。
  * `PageBuilder::CustomCanvas` 改为调用 `EnterClipScope(rect)`；仅当 `guard.active` 时执行 `draw_fn(*canvas, rect, resolved_id)`，退出前无条件调用 `ExitClipScope(guard)`。

### 3.2 输入归属与 32 位时钟回绕（`mcui::core` + `mcui::kit`）

* **`WidgetStateSlot`**（`include/mooncake_ui/core/state_store.h`）：
  ```cpp
  enum class PressSource : uint8_t {
    kNone = 0,
    kPointer = 1,
    kKey = 2,
  };
  ```
  在 `WidgetStateSlot` 中新增 `PressSource press_source = PressSource::kNone;`（保留原有 `bool pressed = false;`）。
* **`UpdateClickable`**（`src/core/behaviors.cc`）：
  * `kPointerDown` 命中 `bounds`：置 `pressed = true, press_source = PressSource::kPointer`。
  * `kKeyDown(kSelect)` 且 `is_focused`（长按模式）：置 `pressed = true, press_source = PressSource::kKey`。
  * 若当前 `slot->press_source == PressSource::kKey` 且（`!is_focused` 或收到 `kKeyUp(kSelect)`）：立即清空 `pressed = false, press_source = PressSource::kNone, hold_confirmed = false, hold_elapsed_ms = 0`。
* **`UpdateRange`**（`src/core/behaviors.cc`）与 **`PageBuilder::PrepareInteraction`**（`src/kit/builder.cc`）：
  * `PageBuilder::PrepareInteraction` 对 `kDragStart` 与 `kDragMove` 均使用 `AcceptsPointer(id, gesture->start_pos)` 做遮挡过滤；`kDragEnd` 正常透传以便已拖拽控件结束拖拽。
  * `UpdateRange`：
    * `kDragStart` 仅在 `ContainsPoint(bounds, gesture->start_pos)` 时置 `dragging = true` 并更新值。
    * `kDragMove` 仅在当前已 `dragging == true` 时更新值，**绝不因指针滑入另一滑块矩形而凭空进入拖拽**。
* **`GestureRecognizer`**（`src/core/gesture.cc`）：
  * 经过时间计算统一使用 `const auto diff = static_cast<int32_t>(now_ms - start_ms); return diff < 0 ? 0u : static_cast<uint32_t>(diff);`。

### 3.3 `Compositor` 硬件契约收紧与紧密 tile 打包（`src/render/compositor.cc`）

* **`CanRender` 严格校验（同时适用于 `kDirectBuffer` 与 `kPartialStrip`）**：
  1. 设 `step_x = max(1, caps.align_x)`、`step_y = max(1, caps.align_y)`；要求 `caps.width > 0 && caps.height > 0 && caps.width % step_x == 0 && caps.height % step_y == 0`（屏幕尺寸必须能被面板对齐步长整除，从而保证任意边缘脏区与全帧刷新在 `Present` 时均严格满足对齐；`DirtyTracker` 单独调用仍保持既有任意尺寸裁剪行为）。
  2. `config.primary_surface.Valid() && config.primary_surface.format == caps.format`。
  3. 若 `config.secondary_surface.Valid()`：要求 `config.secondary_surface.format == caps.format`，且两块缓冲的像素内存区间 `[pixels, pixels + stride_px * height)` 互不重叠（按 `std::uintptr_t` 比较）。
  4. `kDirectBuffer` 要求 `primary_surface.width >= caps.width && primary_surface.height >= caps.height`。
  5. `kPartialStrip` 要求 `primary_surface.width >= step_x && primary_surface.height >= step_y`（允许缓冲尺寸非步长整数倍，如 `align_x = 4` 配 31 像素宽条带合法，切块时自动按 `max_w = (31 / 4) * 4 = 28` 切分；小于步长如宽 3 则拒绝）。
* **`RenderTiles` 对齐切块与紧密打包**：
  * 计算对齐后的单块最大宽高：`max_w = (primary.width / step_x) * step_x`、`max_h = (primary.height / step_y) * step_y`（`secondary` 仅当同样满足该块尺寸且 `Valid()` 时参与乒乓交替）。
  * 每个 tile 宽度取 `min(dirty.Right() - x, max_w)`，高度取 `min(dirty.Bottom() - y, max_h)`——由于 `dirty` 已按 `(step_x, step_y)` 对齐且 `max_w`/`max_h` 为步长整数倍，每一块 tile 的 `(x, y, width, height)` 均满足硬件对齐。
  * **紧密打包**：当选中条带缓冲 `active.stride_px == active.width` 时，直接构造 `Surface tile_surface{active.pixels, tile_w, tile_h, tile_w, active.format}`（零拷贝、零额外内存，`stride_px == tile_w` 恒成立，使 `M5GfxBackend` 对任意窄脏区均走单次 `pushImageDMA`）；否则回退 `active.SubSurface({0, 0, tile_w, tile_h})`。
* **静止帧跳过 `CopyFrom`**：若 `dirty.count == 0` 且 `prev_.Count() == curr.Count()` 且逐项 `prev_[i].id == curr[i].id && DrawCmdContentEquals(prev_[i], curr[i])`，直接返回空 `FrameStats`，跳过 `prev_.CopyFrom(curr)`。

### 3.4 `PageDiagnostics`（`include/mooncake_ui/kit/builder.h`）

```cpp
struct PageDiagnostics {
  uint32_t dropped_cmds = 0;
  uint32_t dropped_hits = 0;
  uint32_t dropped_slots = 0;
};
```

在 `PageBuilder` 中新增：

```cpp
  const PageDiagnostics& Diagnostics() const;
```

* `next_hits->Register(...)` 返回 `false` 时 `++diagnostics_.dropped_hits`。
* `state_store != nullptr && state_store->GetOrCreate(id) == nullptr` 时 `++diagnostics_.dropped_slots`。
* `PageBuilder` 内置背景绘制及默认样式调用 `Canvas::*` 返回 `false` 时 `++diagnostics_.dropped_cmds`（通过跟踪调用前后 `DisplayList::Count()` 或辅助返回值记录，零额外堆分配）。

## 4. 边界条件与错误处理

* **既有单测对齐**：若 `tests/unit/test_compositor.cc` 中存在与新硬件契约冲突的旧测试参数（如 `secondary_surface.format != caps.format` 或屏幕尺寸不能被 `align_x`/`align_y` 整除），更新为合法硬件配置；对宽 `31` 配 `align_x = 4` 的合法条带验证其按 `max_w = 28` 对齐切块，并新增反向测试断言屏幕不能整除步长、格式不一致、重叠双缓冲及小于对齐步长的条带均被 `CanRender` 安全拒绝。
* **零堆与零注释红线**：`include/`、`src/`、`backends/`、`tests/` 全部 C/C++ 文件继续保持 0 注释、核心层 0 动态堆分配、`-Wall -Wextra -fno-exceptions -fno-rtti` 零警告。

## 5. 验收标准（Acceptance Criteria）

1. **编译与风格**：
   * `cmake --preset headless && cmake --build --preset headless --clean-first` 零警告通过。
   * `source .tools/emsdk/emsdk_env.sh && cmake --build --preset wasm` 零警告通过。
   * 除 `examples/` 外，全部 C/C++ 文件 **0 条注释**；核心层（`render`/`core`/`kit`）**0 动态堆分配**。
2. **单元测试全绿（`ctest --preset headless --output-on-failure`，11/11）**：
   * `test_kit`：覆盖 `CustomCanvas` 回调多 `PushClip` 未弹、主动 `PopClip`、改 `SetLayer` 后外层状态 100% 恢复；覆盖重叠滑块拖动仅改变顶层滑块；覆盖 `PageDiagnostics` 准确计数命令满、命中满、状态槽满。
   * `test_animator_behaviors`：覆盖 Select 按下 → 失焦 → 松键不触发 `confirmed`；覆盖 `UpdateRange` 未经按下/拖拽起点命中时不响应半路 `kDragMove`。
   * `test_input_gesture`：覆盖 32 位时间戳跨零回绕（`0xffffff00 → 0x200`）正常触发 600 ms 长按，同时保留小幅倒退（`now < start` 差值 `< 0`）返回 `0` 的测试。
   * `test_compositor` & `test_m5gfx_backend`：覆盖严格 Mock 逐块验证 `Present` 对齐与格式一致、屏幕不能整除步长/非法格式/重叠双缓冲/小于对齐步长条带被拒绝、`align_x = 4` 配 31 像素宽条带按 `max_w = 28` 切块、窄脏区（如 40×32 在 320 宽条带缓冲上）以 `stride_px == 40` 单次整块触发 `pushImageDMA`。
3. **跨工具链与示例验证**：
   * 若 OrbStack 容器可用，验证 `idf.py build`（`esp32`）与 `pio run -e m5stack-core2`（零 `-fno-rtti` C 编译告警）均通过。

## 6. 变更日志（Changelog）

* **2026-11-21（Accepted）**：架构复核通过（`headless` / `wasm` 零警告、`ctest` 11/11 全绿、0 注释、核心层 0 堆分配、板端双工具链复核无阻塞）。接受 §2 文件清单的两处合理补充：`src/kit/default_styles.cc`（默认样式逐条计数 `dropped_cmds`）与 `examples/pio_m5unified/cxx_flags.py`（通过 SCons `CXXFLAGS` 仅向 C++ 单元注入 `-fno-rtti`）。
* **2026-11-21（Rev 2 — 裁决 `[SPEC_BLOCKER]`）**：明确 `Compositor::CanRender` 在 `kDirectBuffer` 与 `kPartialStrip` 两种模式下均要求 `caps.width % step_x == 0 && caps.height % step_y == 0`（保证每次 `Present` 严格对齐；`DirtyTracker` 独立调用保持既有裁剪测试）；修正 §4 描述，明确 `align_x = 4` 配 31 像素宽条带合法并按 `max_w = 28` 切块，仅 `< step_x` 的条带被拒绝。
* **2026-11-21（Rev 1）**：基于 v0.1 独立审计报告冻结 v0.2 加固与性能优化 Spec，状态设为 `Ready`。
