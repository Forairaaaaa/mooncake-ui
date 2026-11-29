# Spec 51: L1 RGB565 半透明行混合快路径与半透明 `RoundRect` 内部直段优化

* **Spec 编号**：`51-l1-rgb565-alpha-and-roundrect-fastpath`
* **状态**：`Accepted`
* **所属阶段**：v1.12 — L1 Rasterizer Hotpath Optimization
* **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `docs/L1_ARCHITECTURE.md`
  4. `src/render/software_rasterizer.cc`（重点 70–120 行、290–520 行）
  5. `tests/unit/test_raster_quality.cc`
  6. 本 Spec（`docs/specs/51-l1-rgb565-alpha-and-roundrect-fastpath.md`）
* **依赖的已验收 Spec**：Spec 48（`l1_benchmark`）、Spec 49（`headless` 宿主与 `--verify-pixels`）、Spec 50（轴对齐 RGB565 缩放快路径）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 背景与问题根因
Spec 50 将 `P05_BlitNineSlice` 在 Tab5（`1280×720`）提速 31×、在 C152（`468×466`）提速 9.4× 后，`l1_benchmark` 暴露出的新头号热点集中在半透明图元与圆角矩形：
* **`P02_AlphaRect`**：Tab5 `render_us = 397.6 ms`（`156 ns/px`，对比不透明 `P01` 仅 `20.7 ns/px` 慢 7.5×）、C152 `61.1 ms`。
* **`C04_OverlapAlpha`**：Tab5 `render_us = 195.0 ms`、C152 `40.2 ms`。
* **`P03_SdfRoundRect`**：Tab5 `render_us = 189.4 ms`、C152 `45.2 ms`。

根因位于 `src/render/software_rasterizer.cc` 两处：
1. **`RasterArea<true>::PaintRow` 未针对半透明常量色做行级外提**：当 `0 < color.a < 255` 时逐像素调用 `PutLegacyPixel`，反复执行 `a == 0`/`a != 255`/`swapped` 分支、`src * alpha` 乘法、`DecodeRgb565`、3 次 `Div255Round` 与 `ToRgb565`，且未利用扫描线上常见同色像素连续段（run-length）复用混合结果。
2. **`DrawRoundRect` 三处实心/直边快路径人为限制了 `cmd.color.a == 255`**：导致所有半透明圆角矩形（`C04_OverlapAlpha` 与 `P03_SdfRoundRect` 中的半透明项）全部退化为逐像素 SDF `sqrt` + `PutColor`。

### 本阶段范围
1. **100% 比特精确的 RGB565 半透明行混合快路径（`src/render/software_rasterizer.cc`）**：
   * 在 `RasterArea<true>::PaintRow` 中，针对 `0 < color.a < 255` 新增编译期特化 `<bool Swapped>` 的行混合函数 `PaintAlphaRowRgb565`：
     * 循环外预计算 `src_r * a`、`src_g * a`、`src_b * a`、`inv_a = 255 - a`。
     * 循环内使用 1-entry 同色像素缓存（`last_in` / `last_out`），连续相同背景像素直接复写 `last_out`，缓存未命中时执行与 `PutLegacyPixel` **100% 比特精确一致**的 `DecodeRgb565` + `Div255Round` + 打包输出。
     * `color.a == 0` 直接提前返回。
2. **解锁半透明 `DrawRoundRect` 全部三处几何直段快路径（`src/render/software_rasterizer.cc`）**：
   * 当 `Legacy && border == 0 && cmd.color.a == 0` 时直接返回。
   * **中部水平带**（`(Legacy || cmd.color.a == 255) && has_interior && row >= middle_inset && row < height - middle_inset`）：仅在 `Legacy` 路径移除 `cmd.color.a == 255` 限制（对 `Legacy` 下所有 `cmd.color.a` 与 `border_color.a` 均 100% 比特精确，且 `border == 0` 时无需为左右零宽边框调用 `PaintRow`）；非 `Legacy` 路径保留 `cmd.color.a == 255` 守卫，确保 RGB565 `BlendMode::kSrc` 零 alpha 填充像素与逐像素 SDF 语义一致。
   * **无边框圆角行解析实心段**（`Legacy && border == 0`）：将 `cmd.color.a == 255` 放宽为 `cmd.color.a > 0`，内部 `[solid_first, solid_last)` 区间直接调用 `PaintRow` 命中 `PaintAlphaRowRgb565`。
   * **有边框顶/底直边段**（`Legacy && border > 0 && border <= radius && has_interior`）：移除 `cmd.color.a == 255 && shape.border_color.a == 255` 限制（顶/底直边段 `outer_coverage == 255`，`row < border || row >= height - border` 时 `inner_coverage == 0` 严格为边框色，其余行 `inner_coverage == 255` 严格为填充色，对任意透明度均 100% 比特精确）。
3. **单测补强（`tests/unit/test_raster_quality.cc`）**：
   * 新增测试验证：
     * 半透明 RGB565 `FillRect` 在 `kRgb565` 与 `kRgb565Swapped` 下（覆盖平坦背景、渐变/交替像素背景、单像素行、多级 `alpha`）与逐像素参考 `Div255Round` 公式 **100% 比特一致**。
     * 半透明无边框及有边框 `RoundRect`（含 `border <= radius`、`border > radius`、`border == 0`、`alpha == 0/96/128/160/255`）与逐像素 SDF 参考结果 **100% 比特一致**，且局部裁剪/分条带回放与整屏渲染 **0 像素偏差**。

### 明确非目标（Non-Goals）
* **不修改** 任何公开头文件（`include/`）、`CMakeLists.txt`、`backends/`、`examples/` 或其他源码文件。
* **不做** 5-bit 近似 alpha 混合（本 Spec 严格保持与 `PutLegacyPixel` **100% 比特精确**，零视觉漂移）。
* **不引入** 堆分配、查表大静态数组或芯片专属汇编。

---

## 2. 目录与文件清单（精确白名单）

仅允许修改以下 2 个文件（严禁修改或新增白名单外文件）：

| 路径 | 操作 | 变更摘要 |
| :--- | :--- | :--- |
| `src/render/software_rasterizer.cc` | 修改 | 新增 100% 比特精确的 `PaintAlphaRowRgb565<Swapped>`；放宽 `DrawRoundRect` 三处直段/实心段快路径至半透明情形 |
| `tests/unit/test_raster_quality.cc` | 修改 | 新增半透明 RGB565 行混合与半透明 `RoundRect` 比特精确性及裁剪/分条带一致性的回归单测 |

---

## 3. 核心算法、不变量与实现约束

### 3.1 `PaintAlphaRowRgb565<Swapped>`（100% 比特精确不变量）

* 在 `RasterArea<true>::PaintRow(uint16_t* row, int first, int last, int y, Color color)` 中：
  * `const int count = last - first;` 若 `count <= 0 || color.a == 0` 直接返回。
  * 若 `color.a == 255`：保持原有 `std::fill_n` 快路径。
  * 若 `0 < color.a < 255`：分派至 `PaintAlphaRowRgb565<true>` 或 `PaintAlphaRowRgb565<false>`：
    * 循环外预计算：
      ```cpp
      const int alpha = color.a;
      const int inv_alpha = 255 - alpha;
      const int src_r = color.r * alpha;
      const int src_g = color.g * alpha;
      const int src_b = color.b * alpha;
      ```
    * 混合单个像素 `blend_one(uint16_t raw)`：
      * `const uint16_t px = Swapped ? SwapBytes(raw) : raw;`
      * `const Color dst = DecodeRgb565(px);`
      * `const uint8_t r = Div255Round(src_r + dst.r * inv_alpha);`
      * `const uint8_t g = Div255Round(src_g + dst.g * inv_alpha);`
      * `const uint8_t b = Div255Round(src_b + dst.b * inv_alpha);`
      * `const uint16_t out = Color::FromRgb(r, g, b).ToRgb565();`
      * 返回 `Swapped ? SwapBytes(out) : out;`
    * 1-entry 连续同色缓存：
      * 先处理 `row[0]` 初始化 `last_in = row[0]`、`last_out = blend_one(last_in)`、`row[0] = last_out`；
      * `for (int i = 1; i < count; ++i)`：若 `row[i] == last_in`，直接写 `row[i] = last_out`；否则更新 `last_in = row[i]`、`last_out = blend_one(last_in)`、`row[i] = last_out`。
* **数学等价性**：对于所有 `raw ∈ [0, 65535]`、所有 `color` 与 `Swapped ∈ {false, true}`，`PaintAlphaRowRgb565` 的每个输出像素与逐像素 `PutLegacyPixel` **完全比特一致**。

### 3.2 `DrawRoundRect` 半透明快路径不变量

1. **零 Alpha 提前退出**：当 `Legacy && border == 0 && cmd.color.a == 0` 时直接返回（不遍历任何行）。
2. **中部水平带**（`(Legacy || cmd.color.a == 255) && has_interior && row >= middle_inset && row < height - middle_inset`）：
   * 将原有 `cmd.color.a == 255` 放宽为 `(Legacy || cmd.color.a == 255)`，仅对 `Legacy`（RGB565/RGB565Swapped `kSrcOver`、无 `alpha_mask`、无 `dither`）解锁半透明中部水平带；非 `Legacy` 保持原 `cmd.color.a == 255` 守卫，避免 RGB565 `BlendMode::kSrc` 在 `cmd.color.a == 0` 且带边框时与 `RoundRectColor` 逐像素结果不一致。
   * 仅当 `first < fill_first` 时绘制左边框（`shape.border_color`）；仅当 `fill_first < fill_last` 且 `!SkipMiddleFill` 时绘制内部填充（`cmd.color`）；仅当 `fill_last < last` 时绘制右边框（`shape.border_color`）。
   * 注意：`TryDrawRoundRect`（硬件加速器路径）仍保留 `if (cmd.color.a != 255) return false;`，不受影响。
3. **无边框圆角行解析实心段**（`Legacy && border == 0`）：
   * 仅将 `cmd.color.a == 255` 改为 `cmd.color.a > 0`，其余解析边界公式保持不变（`kCoverageMargin = 0.55f` 保证 `[solid_first, solid_last)` 内每像素 `outer.Distance(dx, dy) <= -0.55f`，几何覆盖率严格为 `255`）。
4. **有边框顶/底直边段**（`Legacy && border > 0 && border <= radius && has_interior`）：
   * 去除 `&& cmd.color.a == 255 && shape.border_color.a == 255` 限制（直边段内 `outer_coverage == 255`，且在 `row < border || row >= height - border` 时 `inner.Distance >= +0.5f` 故 `inner_coverage == 0` 严格输出 `shape.border_color`，其余行 `inner.Distance <= -0.5f` 故 `inner_coverage == 255` 严格输出 `cmd.color`）。
   * 注意：当 `border == 0` 或 `border > radius` 时仍保持原有条件，不越界进入此分支。

---

## 4. 边界条件与错误处理

* 严格满足 `AGENTS.md` §3.1 极简不变量注释规则（`src/` 与 `tests/` 默认不写注释）。
* 严格保持 L1 热路径零隐式堆分配，不引入大静态数组。
* 覆盖 `count == 0`、`count == 1`、`color.a == 0`、`color.a == 255`、`border_color.a == 0`、`radius == 0`、`border == radius`、`border > radius` 以及非-Legacy 路径（`kArgb8888`、`kAlpha8`、`BlendMode::kSrc`、`alpha_mask != nullptr`、`dither == true`）零回归。
* 全量编译 C++20、`-Wall -Wextra -fno-exceptions -fno-rtti` 零警告。

---

## 5. 可执行验收标准（Acceptance Criteria）

1. **核心库全量单测零回归**：
   * `cmake --preset headless && cmake --build --preset headless --clean-first && ctest --preset headless --output-on-failure` 零警告、13/13 全通过（含新增的半透明 RGB565 行混合与半透明 `RoundRect` 比特精确单测）。
2. **Headless 基准与像素一致性门禁全通过 + 性能实测对比**：
   * `cmake -S examples/platforms/headless -B build/examples/headless-bench -DMCUI_EXAMPLE_APP=l1_benchmark && cmake --build build/examples/headless-bench --clean-first` 零警告编译通过。
   * `./build/examples/headless-bench/mcui_example_headless --frames 670 --verify-pixels` 退出码 `0`，`pixel_mismatches=0`，`PIXEL_VERIFY: PASS`，`RESULT: PASS`，并在 `[HANDOFF]` 中报告优化后的 `P02_AlphaRect`、`P03_SdfRoundRect` 与 `C04_OverlapAlpha` 的 `p50_us`（对比 Spec 50 基线 `320×240`：`P02 = 312 µs`、`P03 = 126 µs`、`C04 = 141 µs` 应有显著下降）。
   * 额外验证 `468×466`：`./build/examples/headless-bench/mcui_example_headless --width 468 --height 466 --frames 670 --verify-pixels` 退出码 `0` 且 `PIXEL_VERIFY: PASS`。
3. **白名单与规范自检**：
   * `git status --short` 确认仅修改 §2 白名单内的 2 个文件（`docs/specs/51-l1-rgb565-alpha-and-roundrect-fastpath.md` 除外，严禁修改本 Spec），`git diff --check` 通过，非 `examples/` 目录符合极简不变量注释规则。

---

## 6. 变更日志（Changelog）

* **2026-11-28**：初稿冻结为 `Ready`。
* **2026-11-28（修订 1）**：裁决 `[SPEC_BLOCKER]`——将 §1 与 §3.2 第 2 项中部水平带放宽条件限定为 `(Legacy || cmd.color.a == 255)`，保持非 `Legacy`（含 RGB565 `BlendMode::kSrc`）与逐像素 `RoundRectColor` 语义 100% 比特一致。
