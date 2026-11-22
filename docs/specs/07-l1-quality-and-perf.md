# Spec 07: L1 渲染品质与异步双条带 DMA 性能升级

* **Spec 编号**：`07-l1-quality-and-perf`
* **状态**：`Accepted`
* **目标阶段**：Phase 7（L1 抗锯齿、蒙版着色图标与双条带异步 DMA 流水线）
* **依赖的已验收 Spec**：`01-l1-render-core`（`Accepted`）、`02-gfx-and-wasm`（`Accepted`）、`05-esp-idf-component`（`Accepted`）
* **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/ARCHITECTURE.md`、`docs/specs/01-l1-render-core.md`、`docs/specs/02-gfx-and-wasm.md`
* **编码约束提醒**：Google C++20（`-fno-exceptions -fno-rtti`）、`snake_case.h/.cc`、**非 `examples/` 严禁写任何注释**、L1 热路径零动态堆分配、严禁引入 GPL 依赖。

## 1. 范围与非目标

### 本阶段必须交付
1. **`SoftwareRasterizer` 单精度 SDF 抗锯齿与热路径提速（`src/render/software_rasterizer.cc`）**：
   * `kRoundRect`：采用单精度 `float` SDF 1px 抗锯齿圆角；中间非圆角水平带（无边框内部区域）走 `std::fill_n` 快速填充路径，消除逐像素圆角判定开销。
   * `kLine`：采用单精度 `float` 线段距离场 1px 抗锯齿与圆端帽，替换原有 `double` 内循环。
   * `kArc`：采用单精度 `float` 径向与角度边界抗锯齿，消除内循环 `double` 计算并保持早退剪枝。
   * **强不变量**：升级后同一场景在 `kDirectBuffer` 与 `kPartialStrip` 下最终整帧像素依然保持 **100% 逐字节一致**。
2. **着色透明蒙版图标原语（`CmdType::kAlphaMask` + `Canvas::AlphaMask`）**：
   * 在 `draw_cmd.h`、`display_list.cc`、`canvas.h/.cc`、`software_rasterizer.cc` 中新增 `CmdType::kAlphaMask`，支持 `1-bit`、`4-bit`、`8-bit` 行紧致透明蒙版按 `cmd.color` 实时着色混合，用于主题化 UI 图标零拷贝绘制。
3. **异步双条带 DMA 同步契约（`IDisplayBackend::WaitSurfaceReady` + `M5GfxBackend`）**：
   * 在 `IDisplayBackend` 新增向后兼容虚方法 `virtual void WaitSurfaceReady(const Surface&) {}`（默认空实现）。
   * `Compositor` 在 `kPartialStrip` 模式下，每次向条带缓冲写入像素（`DrawTile`）前调用 `backend_.WaitSurfaceReady(surface)`。
   * `M5GfxBackend` 解除 Phase 2 对多块条带禁用 DMA 的限制：记录当前在途 DMA 的源缓冲指针 `dma_pixels_`，在 `WaitSurfaceReady(surface)` 检测到缓冲指针重合时先调用 `waitDMA()`，实现 **CPU 渲染条带 N+1 与 SPI/QSPI DMA 发送条带 N 真正并发且零缓冲踩踏**。
4. **单元测试扩展（`tests/unit/`）**：
   * 新增 `test_raster_quality.cc` 并更新 `test_m5gfx_backend.cc`、`test_compositor.cc`，接入 `ctest --preset headless`（共 11 组单测）。

### 本阶段明确不做（Non-Goals）
* 不在本 Spec 引入 `PlutoSVG`、`ThorVG` 或 `Clay`（保持零外部第三方库硬依赖）。
* 不修改 L2（`mcui::core`）与 L3（`mcui::kit`）的公开 API。
* 不改动既有 `examples/` 的外部行为（保持 100% 回归兼容）。

## 2. 目录与文件清单

```text
mooncake-ui/
├── CMakeLists.txt                            (更新: 新增 test_raster_quality 单测目标)
├── include/mooncake_ui/render/
│   ├── draw_cmd.h                            (更新: 新增 CmdType::kAlphaMask 与 payload.alpha_mask)
│   ├── canvas.h                              (更新: 新增 Canvas::AlphaMask)
│   └── display_backend.h                     (更新: 新增 virtual void WaitSurfaceReady(const Surface&) {})
├── src/render/
│   ├── display_list.cc                       (更新: DrawCmdContentEquals 支持 kAlphaMask)
│   ├── canvas.cc                             (更新: 实现 Canvas::AlphaMask)
│   ├── compositor.cc                         (更新: kPartialStrip 绘制前调用 WaitSurfaceReady)
│   └── software_rasterizer.cc                (更新: SDF 抗锯齿、kRoundRect 中段快路径与 kAlphaMask)
├── backends/m5gfx/
│   └── m5gfx_backend.h                       (更新: 实现 WaitSurfaceReady 与 dma_pixels_ 追踪)
└── tests/unit/
    ├── test_raster_quality.cc                (新增: 抗锯齿平滑度、双模式一致性与 kAlphaMask 1/4/8-bit 测试)
    ├── test_m5gfx_backend.cc                 (更新: 延迟读取源缓冲的异步双条带 DMA 零踩踏回归测试)
    └── test_compositor.cc                    (更新: 验证 WaitSurfaceReady 调用顺序与双缓冲乒乓)
```

## 3. 冻结的公开 API 与核心不变量

### 3.1 `CmdType::kAlphaMask` 与 `Canvas::AlphaMask`（命名空间 `mcui::render`）

```cpp
enum class CmdType : uint8_t {
  kFillRect = 0,
  kRoundRect = 1,
  kLine = 2,
  kArc = 3,
  kText = 4,
  kBlit = 5,
  kAlphaMask = 6,
};
```

在 `DrawCmd::payload` 联合体中新增：

```cpp
    struct {
      const uint8_t* mask_data;
      int16_t src_w;
      int16_t src_h;
      int16_t src_stride_bytes;
      Point dst;
      uint8_t bpp;
    } alpha_mask;
```

在 `Canvas` 中新增：

```cpp
  bool AlphaMask(uint32_t id,
                 Point dst,
                 const uint8_t* mask_data,
                 int16_t src_w,
                 int16_t src_h,
                 int16_t src_stride_bytes,
                 uint8_t bpp,
                 Color color,
                 const Rect& dirty_hint = {});
```

* **不变量**：
  * `DrawCmd` 保持 `std::is_trivially_copyable_v<DrawCmd>`。
  * 合法 `bpp` 仅限 `1`、`4`、`8`；对应最小行步幅要求：
    * `bpp == 1`：`src_stride_bytes >= (src_w + 7) / 8`，bit 7 对应最左像素（`0` 透明，`1` 覆盖度 `255`）。
    * `bpp == 4`：`src_stride_bytes >= (src_w + 1) / 2`，高 4 位对应偶数 `x`、低 4 位对应奇数 `x`，覆盖度 `cov = (nibble * 255 + 7) / 15`。
    * `bpp == 8`：`src_stride_bytes >= src_w`，每像素 1 字节直接作为覆盖度 `cov`。
  * 最终混合 Alpha 为 `eff_a = (cov * cmd.color.a + 127) / 255`；`eff_a == 0` 跳过，`eff_a == 255` 直接写入 `cmd.color`（不读目标像素），其余做 RGB565 Alpha 混合（正确支持 `kRgb565` 与 `kRgb565Swapped`）。
  * `Canvas::AlphaMask` 遇到 `mask_data == nullptr`、`src_w <= 0`、`src_h <= 0`、非法 `bpp` 或 `src_stride_bytes` 小于最小行步幅时返回 `false`；`cmd.opaque` 恒为 `false`。
  * `DrawCmdContentEquals` 比较 `mask_data`、`src_w`、`src_h`、`src_stride_bytes`、`dst`、`bpp`。

### 3.2 `SoftwareRasterizer` 单精度 SDF 抗锯齿规则

* **覆盖度映射**：对像素中心 `(x + 0.5f, y + 0.5f)` 计算有符号距离 `sd`（图形内 `< 0`、边界 `= 0`、图形外 `> 0`），抗锯齿覆盖度为 `cov_f = std::clamp(0.5f - sd, 0.0f, 1.0f)`，量化为 `uint8_t cov = static_cast<uint8_t>(cov_f * 255.0f + 0.5f)`，并与 `cmd.color.a` 组合为 `eff_a = (cov * cmd.color.a + 127) / 255`。
* **`kRoundRect`**：
  * `radius <= 0` 且 `border_width <= 0` 且 `cmd.color.a == 255` 时直接走 `Fill` 快路径。
  * `radius > 0` 时，中间非圆角区域（`y >= bounds.y + radius && y < bounds.Bottom() - radius`）的内部纯填充区间（扣减左右 `border_width` 后）在 `cmd.color.a == 255` 下使用 `std::fill_n` 快速填充，仅对圆角与边框边界做 SDF 抗锯齿。
  * 带边框时，外轮廓 SDF 与内轮廓 SDF 分别决定外边缘抗锯齿和边框/填充过渡混合。
* **`kLine`**：单精度 `float` 点到线段距离 `d`，`sd = d - thickness * 0.5f`；内循环禁止使用 `double`。
* **`kArc`**：单精度 `float` 径向距离 `r = std::sqrt(dx * dx + dy * dy)`，径向有符号距离 `sd_r = std::abs(r - radius) - thickness * 0.5f`；当 `sd_r >= 0.5f` 时直接跳过不计算角度；非整圆时对起止角度端面结合弧长距离做 1px 平滑过渡。
* **双模式逐像素一致**：所有 SDF 计算严格基于屏幕绝对坐标 `(x, y)`，与 `target_origin` 及条带切分位置无关，确保 `kDirectBuffer` 与 `kPartialStrip` 逐字节一致。

### 3.3 `IDisplayBackend::WaitSurfaceReady` 与异步双条带 DMA 契约

在 `include/mooncake_ui/render/display_backend.h` 的 `IDisplayBackend` 中新增：

```cpp
  virtual void WaitSurfaceReady(const Surface&) {}
```

* **`Compositor`（`src/render/compositor.cc`）**：
  * 在 `kPartialStrip` 的 `RenderTiles` 循环中，选中 `surface`（`primary` 或 `secondary`）后、调用 `DrawTile(...)` 写入像素**之前**，必须调用 `backend_.WaitSurfaceReady(surface)`。
* **`M5GfxBackend`（`backends/m5gfx/m5gfx_backend.h`）**：
  * 新增成员变量 `const uint16_t* dma_pixels_ = nullptr;`。
  * `BeginFrame`：复位 `dma_in_flight_ = false`、`dma_pixels_ = nullptr`。
  * `WaitSurfaceReady(const Surface& surface)`：若 `dma_in_flight_ && surface.pixels != nullptr && surface.pixels == dma_pixels_`，调用 `WaitForDma()`。
  * `Present(area, src)`：在发起新的传输前调用 `WaitForDma()`（确保总线空闲）；若发起 `pushImageDMA`，记录 `dma_in_flight_ = true`、`dma_pixels_ = src.pixels`；`WaitForDma()` 完成 `device_.waitDMA()` 后将 `dma_in_flight_ = false`、`dma_pixels_ = nullptr`。
  * `EndFrame`：调用 `WaitForDma()` 后再调用 `device_.endWrite()`。
  * **结果**：配置双内部 SRAM 条带缓冲（`primary_surface` + `secondary_surface`）且 `use_dma = true` 时，CPU 渲染条带 N+1 与 DMA 推送条带 N 并发执行；当条带 N+2 再次复用 `primary_surface` 前，`WaitSurfaceReady` 保证条带 N 的 DMA 已完成，彻底杜绝源缓冲踩踏。

## 4. 边界条件与错误处理

* **无异常与 RTTI**：全部改动在 `-Wall -Wextra -fno-exceptions -fno-rtti` 下零警告编译，L1 热路径零动态堆分配。
* **`kAlphaMask` 防御**：`mask_data == nullptr`、`src_w <= 0`、`src_h <= 0`、非 `{1, 4, 8}` 的 `bpp` 或 `src_stride_bytes` 不足时安全忽略不崩溃、不越界读。
* **单缓冲条带 + `use_dma = true` 安全兜底**：即使调用方在 `kPartialStrip` 下只提供了 `primary_surface`（无 `secondary_surface`）且开启了 `use_dma = true`，由于 `WaitSurfaceReady(primary_surface)` 会在复用前触发 `waitDMA()`，依然绝对不会发生源缓冲踩踏！

## 5. 验收标准（Acceptance Criteria）

1. **编译与风格**：
   * `cmake --preset headless && cmake --build --preset headless --clean-first` 零警告通过。
   * `source .tools/emsdk/emsdk_env.sh && cmake --build --preset wasm` 零警告通过。
   * 除 `examples/` 外，全部 C/C++ 文件 **0 条注释**，L1 渲染层 **0 动态堆分配**。
2. **单元测试全绿（`ctest --preset headless --output-on-failure`，共 11 组测试）**：
   * 原有 10 组单测全部保持通过。
   * `test_raster_quality`：
     * 验证斜线 `kLine`、圆角 `kRoundRect`（含边框）与 `kArc` 边界存在平滑抗锯齿过渡像素（严格介于背景色与前景色之间），且 `kRoundRect` 内部实心区域像素精确等于目标色。
     * 验证含抗锯齿 `kRoundRect`/`kLine`/`kArc` 与 `kAlphaMask` 的复杂场景在 `kDirectBuffer` 与 `kPartialStrip`（高度 16px 条带）下最终整帧像素 **100% 逐字节一致**。
     * 验证 `kAlphaMask` 在 `1-bit`、`4-bit`、`8-bit`、不同着色与 `kRgb565`/`kRgb565Swapped` 及 `IMaskSpanProvider` 裁剪下的精确像素输出，以及非法参数安全防御。
   * `test_m5gfx_backend` & `test_compositor`：
     * 新增**延迟读取 DMA Mock 测试**：Mock 设备在 `pushImageDMA` 时仅保存指针不拷贝像素，直到 `waitDMA()` 被调用时才读取源指针内容；配合 `Compositor` 的 `kPartialStrip`（分别测试单条带与双条带乒乓模式、`use_dma = true`），验证最终重建的整帧图像与 `kDirectBuffer` 参考帧 **100% 逐字节一致**，且双条带模式下 `WaitSurfaceReady` 不会在切换到空闲另一条带时错误阻塞。

## 6. 变更日志（Changelog）

* **2026-11-21（Accepted）**：架构侧完成 Phase 7 全项实测验收（`headless` 与 `wasm` 双预设零警告编译、11/11 单元测试全绿含延迟读取 DMA Mock 与双模式逐字节一致验证、非 `examples/` 0 注释、L1 渲染层 0 堆分配、`software_rasterizer.cc` 0 处 `double`），状态更新为 `Accepted`。
* **2026-11-21（Rev 1）**：冻结 Phase 7 L1 单精度 SDF 抗锯齿（`RoundRect`/`Line`/`Arc`）、`kAlphaMask`（1/4/8-bit 着色蒙版图标）与 `IDisplayBackend::WaitSurfaceReady` 异步双条带 DMA 同步契约，状态设为 `Ready`。
