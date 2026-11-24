# Spec 25: L1 `DrawArc` 逐行环带区间优化与示例帧时拆解

* **Spec 编号**：25
* **状态**：`Accepted`
* **所属 Phase**：L1 Hot-Path Optimization（v1.5）
* **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/L1_ARCHITECTURE.md`（v1.5 基线）、`src/render/software_rasterizer.cc`、`tests/unit/test_raster_quality.cc`、`examples/esp_idf_m5unified/main/main.cc`
* **依赖的已验收 Spec**：Spec 22（光栅热路径优化基线）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 背景与目标
在 M5Stack StopWatch（C152，466×466 圆屏 AMOLED）实机集成中，大半径细圆弧（`radius = 224 px`、`thickness = 2 px`）在现有 `SoftwareRasterizer::DrawArc` 中会遍历完整裁后包围盒（约 20 万像素），其中约 98% 为零覆盖像素，导致全屏渲染侧耗时约 67.2 ms；引入逐行内外圆水平区间裁剪后，同 `-O2` 实机耗时降至 9.73 ms（约 **6.9×** 加速）且逐像素一致。

本期交付两项聚焦改动：
1. **L1 `DrawArc` 逐行环带区间跳过（`src/render/software_rasterizer.cc`）**：
   * 对 `DrawArc` 按扫描行计算外圆弦宽与内圆空心区，仅遍历可能存在非零覆盖度的 1 段（顶/底）或 2 段（左/右）水平区间，跳过所有外侧与内圆空心零覆盖像素；
   * 覆盖 **全部像素格式（`kRgb565` / `kRgb565Swapped` / `kArgb8888` / `kAlpha8`）、Legacy 与非 Legacy 路径、全部混合模式、整圆与部分圆弧、带/不带 `IMaskSpanProvider` / `AlphaMaskDesc` / `dither`**，保持与原实现 **100% 逐像素位级一致**；
2. **ESP-IDF M5Unified 示例帧时拆解（`examples/esp_idf_m5unified/main/main.cc`）**：
   * 在示例侧用轻量计时包装 `M5GfxBackend`，将原合并的 `render_us` 拆分为 `render_us`（纯录制 + 光栅/Diff）、`present_wait_us`（`BeginFrame` + `WaitSurfaceReady` + `Present`）与 `end_frame_us`（`EndFrame` 末条 DMA 收口），并在串口日志中分别输出；
3. **逐像素一致性单测与性能回归（`tests/unit/test_raster_quality.cc`）**：
   * 新增 `DrawArc` 与独立暴力全包围盒参考的逐像素位级一致性测试（含 `466×466` `r=224, w=2` 整圆/部分圆弧、条带原点偏移、圆屏掩码、极小半径、溢出坐标与全格式/蒙版/抖动组合），并在 `[HANDOFF]` 中记录优化前后同配置同场景耗时对比。

### 1.2 明确非目标
* 不修改 `include/` 下任何公开头文件与 API 签名（`IDisplayBackend`、`IRasterizer`、`DrawCmd` 均不变）；
* 不修改 `backends/m5gfx/m5gfx_backend.h`；
* 不在本 Spec 中新增板级驱动（如 CO5300）或重写架构文档（异步条带/TE 范式已登记于 `docs/AI_REFERENCE_BACKLOG.md`，留待后续统一整理）。

---

## 2. 目录与文件清单

仅允许修改以下 3 个文件：

* `src/render/software_rasterizer.cc`（优化 `DrawArc` 逐行环带水平区间扫描）
* `tests/unit/test_raster_quality.cc`（新增 `DrawArc` 全覆盖逐像素位级一致单测）
* `examples/esp_idf_m5unified/main/main.cc`（示例侧帧时拆解为 `render_us`、`present_wait_us`、`end_frame_us`）

---

## 3. 核心算法、不变量与边界条件

### 3.1 `DrawArc` 逐行环带区间跳过（`src/render/software_rasterizer.cc`）
现有 `DrawArc` 对任意 `distance_squared < inner * inner || distance_squared > outer * outer` 的像素返回 `0.5f`（`Coverage(0.5f) == 0`）；`DrawAntialiasedShape` 在非 Legacy 路径显式跳过 `coverage == 0`（`ClearZeroMask()` 已在 `SoftwareRasterizer::Draw` 入口先行执行），在 Legacy 路径 `PutLegacyPixel` 对 `color.a == 0` 立即返回。因此跳过必为零覆盖的环带外/内空心像素在所有格式与混合模式下均严格保持原有像素语义。

* **前置跳过**：若 `arc.radius < 0 || arc.thickness <= 0 || area.SkipsColor(cmd.color)`，直接返回。
* **防溢出浮点→整数边界钳位**：
  * 设 `cx = static_cast<float>(arc.center.x)`、`cy = static_cast<float>(arc.center.y)`、`outer = radius + half_thickness + 0.5f`、`inner = std::max(0.0f, radius - half_thickness - 0.5f)`；
  * 垂直裁剪区间在转 `int` 前先以浮点钳位到 `[clip.y, clip.y + clip.height]`（例如 `v_top = std::max<float>(clip.y, std::floor(cy - outer - 0.5f))`、`v_bottom = std::min<float>(clip.y + clip.height, std::ceil(cy + outer + 0.5f) + 1.0f)`），避免极端大坐标/半径引发 `int` 溢出 UB；若 `v_top >= v_bottom` 直接返回。
* **逐行水平保守区间（保证绝不漏掉任何边界抗锯齿像素）**：
  * 对 `VisitRows(clip.x, top, clip.x + clip.width, bottom, ...)` 回调的每一行 `(pixels, first, last, y)`：
    * `py = y + 0.5f`、`dy = py - cy`、`dy2 = dy * dy`、`outer2 = outer * outer`；
    * 若 `dy2 > outer2`，跳过整行；
    * 计算 `outer_dx = std::sqrt(outer2 - dy2)`，外边界保守向外扩 1 px 并先以浮点钳位到 `[first, last]` 再转 `int`：
      * `span_first = ClampToInt(std::floor(cx - outer_dx - 0.5f) - 1.0f, first, last)`
      * `span_last = ClampToInt(std::ceil(cx + outer_dx - 0.5f) + 1.0f, first, last)`
      * 若 `span_first >= span_last` 跳过该行；
    * 计算内圆空心区：仅当 `inner > 0.0f && dy2 < inner * inner` 时，设 `inner_dx = std::sqrt(inner * inner - dy2)`，保守向内收缩保证孔内任意像素严格满足 `dx^2 + dy^2 < inner^2`：
      * `hole_first = ClampToInt(std::ceil(cx - inner_dx + 0.5f), span_first, span_last)`
      * `hole_last = ClampToInt(std::floor(cx + inner_dx - 0.5f), span_first, span_last)`
    * 若 `hole_first < hole_last`，依次对 `[span_first, hole_first)` 与 `[hole_last, span_last)` 调用同一像素着色闭环；否则对 `[span_first, span_last)` 单段调用；
    * **像素级 SDF 数学公式、抗锯齿 `Coverage()`、部分圆弧角度计算与 `PutColor` 逻辑保持与原实现完全一致**。
* **热路径零分配 & 注释合规**：0 堆分配；`src/render/software_rasterizer.cc` 与 `tests/unit/test_raster_quality.cc` 严格遵守 `AGENTS.md` §3.1 极简不变量注释规则。

### 3.2 `examples/esp_idf_m5unified/main/main.cc` 帧时拆解
* 在 `main.cc` 匿名命名空间内新增轻量 `TimedBackend : public render::IDisplayBackend`（包装 `M5GfxBackend`）：
  * `BeginFrame` / `WaitSurfaceReady` / `Present` 累加至 `present_wait_us_`；
  * `EndFrame` 单独累加至 `end_frame_us_`；
  * 每帧渲染前清零统计，`render_us = total_us - std::min(total_us, present_wait_us + end_frame_us)`（防止时钟抖动下溢）；
* 串口 1 秒周期 `ESP_LOGI` 输出同时包含 `render_us`、`present_wait_us`、`end_frame_us`（以及既有 `fps`、`dirty_rects`、`dirty_ratio`、`culled_cmds`、`free_internal_kb`）。

---

## 4. 可执行验收标准（Acceptance Criteria）

1. **逐像素位级一致单测全绿（`tests/unit/test_raster_quality.cc`）**：
   * 构造独立的暴力全包围盒 `DrawArc` 参考函数（保持原 `DrawArc` 精确公式），与优化后 `SoftwareRasterizer::Draw(kArc)` 逐字节比对，必须覆盖：
     * `466×466` 圆屏压测（`center={233, 233}`、`radius=224`、`thickness=2`，整圆 `0..3600` 与部分圆弧 `450..2250`），分别在 `kRgb565`、`kRgb565Swapped`、圆屏 `IMaskSpanProvider` 以及分条带非零 `target_origin` 下逐字节 0 差异；
     * 极小半径与实心圆退化（`radius ∈ {0, 1, 2, 3}`、`thickness ∈ {1, 2, 5, 12}`）；
     * 裁切与极端坐标安全（负中心 `{-10, 5}`、越界大中心 `{32760, 32760}`、宽 `radius`/`thickness` 无 UB/溢出）；
     * 全部 4 种像素格式（`kRgb565`、`kRgb565Swapped`、`kArgb8888`、`kAlpha8`）、`dither = true`、`AlphaMaskDesc`、`BlendMode::kSrc` / `kSrcOver` 逐字节 0 差异。
2. **全矩阵构建、Sanitizer、零隐式堆与性能对比**：
   * ALL OFF `ctest` **12/12** 全绿、零警告；ALL ON `ctest` **16/16** 全绿、零警告；
   * ASan + UBSan 跑通 `test_raster_quality`、`test_compositor` 与 `l1_showcase --self-test`，零越界/UB；
   * `nm -u libmcui_render.a`（ALL OFF 与 ALL ON）隐式堆分配符号为 **0**；
   * `examples/esp_idf_m5unified` 在统一 Docker（`espressif/idf:v5.4`，`esp32`）下零警告编译通过；
   * 在 `[HANDOFF]` 中记录优化前后同一 Release 配置下 `466×466`、`r=224, w=2` 整圆（`kRgb565` 与 `kRgb565Swapped`）单帧渲染耗时前后对比（改前先采基线）。
3. **红线与整洁**：
   * 仅修改 §2 指定的 3 个文件，非 `examples/` 无废话注释；`git diff --check` 通过，不执行 `git commit`。

---

## 5. 变更日志（Changelog）

* **2026-11-23（Architect 起草并冻结 `Ready`）**：
  * 吸收 M5Stack StopWatch（C152）实机集成反馈，冻结 `DrawArc` 逐行环带区间优化与 `esp_idf_m5unified` 帧时拆解方案；异步双条带/TE 范式另行记入 `docs/AI_REFERENCE_BACKLOG.md`。
* **2026-11-23（Architect 验收 `Accepted` 并归档）**：
  * ALL OFF 12/12、ALL ON 16/16、ASan+UBSan、`nm -u` 0 隐式堆符号、Docker ESP-IDF v5.4 `esp32` 零警告与 `466×466 r=224 w=2` 15.20×–16.26× 提速（逐字节一致）全部通过；归档至 `docs/specs/archive/25-l1-arc-scanline-optimization.md`。
