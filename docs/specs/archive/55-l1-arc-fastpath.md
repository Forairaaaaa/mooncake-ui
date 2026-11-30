# Spec 55: L1 `DrawArc` 粗环实心段快路径与射线角度区间裁剪

* **Spec 编号**：`55-l1-arc-fastpath`
* **状态**：`Accepted`
* **所属阶段**：v1.13 — L1 Rasterizer Hotpath Optimization
* **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `docs/L1_ARCHITECTURE.md`
  4. `docs/specs/archive/25-l1-arc-scanline-optimization.md`（Spec 25 逐行环带扫描基线）
  5. `src/render/software_rasterizer.cc`（重点 `DrawArc` 及 `RasterArea::PaintRow`）
  6. `tests/unit/test_raster_quality.cc`（重点 `DrawArcReference` 与现有 `ArcScanlinesMatch*` 用例）
  7. 本 Spec（`docs/specs/55-l1-arc-fastpath.md`）
* **依赖的已验收 Spec**：Spec 25（`DrawArc` 逐行环带区间）、Spec 48（`l1_benchmark`）、Spec 49（`headless` 宿主与 `--verify-pixels`）、Spec 51（`PaintAlphaRowRgb565`）、Spec 54（`l3_meters`）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 背景与实机根因
Spec 54（`l3_meters`）在双板实机回归中暴露出大半径粗圆弧的严重软件光栅化瓶颈：
* **M5Stack StopWatch C152（ESP32-S3 240 MHz，468×466）**：第 1 页半圆单次更新 `40–66 ms`，第 3 页三层同心圆 `94–103 ms`（约 `4–9 fps`），第 2/4/5 页仅 `3–4 ms`。
* **M5Stack Tab5（ESP32-P4 360 MHz，720×1280）**：第 3 页三层同心圆拆分统计为 `render_us = 84–92 ms`、`present_us = 4.3–4.8 ms`（CPU 软件光栅占 **~95%**），导致 280 ms 切页淡入淡出仅能渲染 2–3 帧。

根因位于 `src/render/software_rasterizer.cc` 中的 `DrawArc`：
1. **缺少粗环内部实心段 `PaintRow` 快路径**：Spec 25 仅针对 `thickness = 2` 细环跳过了环带外侧与内圆空心区；面对 `l3_meters`（Tab5 上 `stroke = 30, r = 156/113/70`）及 `ProgressArc` 等粗环场景，超过 90% 的环带像素处于覆盖度必为 `255` 的内部实心带，却仍逐像素执行 `std::sqrt` + `Coverage()` + `PutColor()`。
2. **部分圆弧全圈逐像素 `std::atan2`**：当 `!full` 时，`DrawArc` 仍扫描完整 360° 环带并对全部候选像素调用 `std::sqrt` 与 `std::atan2(dy, dx)`，未利用起止边界射线在线性扫描行上剔除扇区外像素或免除扇区内部像素的 `atan2` 计算。

### 1.2 本阶段范围
1. **`DrawArc` 逐行径向实心段 `PaintRow` 快路径（`src/render/software_rasterizer.cc`）**：
   * 在扫描行内解析计算外实心圆与内实心圆的保守整数水平区间，使覆盖度严格为 `255` 的内部实心区间直接调用 `area.PaintRow(...)`（在 `Legacy` RGB565/RGB565Swapped 下自动命中 `std::fill_n` 或 Spec 51 的 `PaintAlphaRowRgb565`），消除内部像素的 `sqrt` 与逐像素混合开销。
2. **`DrawArc` 逐行起止射线角度区间裁剪（`src/render/software_rasterizer.cc`）**：
   * 对部分圆弧（`!full`）按起止射线内法向量，在每条扫描行上以 `O(1)` 线性区间运算将环带扫描段划分为三类：
     * **严格扇区外**：按参考路径计算的 `angle_distance >= 0.5f`，覆盖度必为 `0`，整段跳过（零 `sqrt`、零 `atan2`）；
     * **严格扇区内**：按参考路径计算的 `angle_distance <= -0.5f`，省略 `atan2` 后覆盖度与完整 SDF 严格等价（`Coverage(max(radial_distance, angle_distance)) == Coverage(radial_distance)`）；其中落在径向实心带内的区间直接 `area.PaintRow(...)`，径向实心带之外的径向抗锯齿边缘区间仅执行径向 `sqrt`；
     * **起止切边过渡区（沿射线法向构造带宽 `2 × kMargin = 1.30 px`；沿扫描行的水平回退长度取决于射线倾角及环带/裁剪区间，近水平时可覆盖整段）**：回退现有精确 `distance(dx, dy)`（含 `sqrt` + `atan2`），保证 **100% 逐像素比特精确一致**。
3. **厚弧与全角度位级一致性单测补强（`tests/unit/test_raster_quality.cc`）**：
   * 覆盖大半径粗环（含 `l3_meters` 典型尺寸 `r=156/113/70, stroke=30` 及半圆 `1800..3600`）、全扫角边界（`sweep ∈ {0, 1, 2, 450, 900, 1799, 1800, 1801, 2700, 3598, 3599, 3600}`）、跨 0°/180°/±90° 水平与垂直射线、小半径退化（实心盘无内孔 `radius <= half_thickness`）、不透明与半透明、全部 4 种像素格式、全部混合模式、`dither`、`alpha_mask`、`IMaskSpanProvider` 以及分条带/局部裁剪回放，与独立暴力参考 `DrawArcReference` **逐字节 0 差异**。

### 1.3 明确非目标（Non-Goals）
* **不修改** `include/` 下任何公开头文件与 API 签名。
* **不修改** `src/render/dirty_tracker.cc`（`kArc` 扫角增量脏区优化归入后续 Spec 56，保持本 Spec 聚焦且可独立验真）。
* **不修改** `CMakeLists.txt`、`backends/`、`examples/` 或其他源码文件。
* **不做** 有损角度/径向近似：必须与现行 `DrawArc` / `DrawArcReference` 保持 **100% 逐字节比特精确一致**。
* **不引入** 堆分配、大静态查表数组或芯片专属汇编。

---

## 2. 目录与文件清单（精确白名单）

仅允许修改以下 2 个文件（严禁修改或新增白名单外文件）：

| 路径 | 操作 | 变更摘要 |
| :--- | :--- | :--- |
| `src/render/software_rasterizer.cc` | 修改 | 优化 `DrawArc`：增加逐行径向实心段 `PaintRow` 快路径与部分圆弧起止射线半平面区间裁剪 |
| `tests/unit/test_raster_quality.cc` | 修改 | 新增厚圆弧、全扫角边界、水平/垂直射线、半透明及全格式/分条带回放的逐字节一致性单测 |

---

## 3. 公开 API、数据结构与核心不变量

本 Spec 不新增或修改任何公开 API 或数据结构。所有优化均封装在 `src/render/software_rasterizer.cc` 的匿名命名空间 / `DrawArc` 内部，并严格遵守以下数学与工程不变量：

### 3.1 比特精确性前提（全格式、全混合模式适用）
* 当某像素精确 SDF 满足 `sdf <= -0.5f` 时，`Coverage(sdf) == 255`，`WithCoverage(cmd.color, 255) == cmd.color`，调用 `area.PaintRow(area.Advance(pixels, s0 - first), s0, s1, y, cmd.color)` 对 `Legacy`（RGB565 / RGB565Swapped `kSrcOver`）与非 `Legacy`（`kArgb8888`、`kAlpha8`、`dither`、`alpha_mask`、任意 `BlendMode`）均与逐像素 `PutColor(..., WithCoverage(cmd.color, 255))` **100% 比特精确等价**。
* 当某像素精确 SDF 满足 `sdf >= 0.5f` 时，`Coverage(sdf) == 0`；`ClearZeroMask()` 已在 `SoftwareRasterizer::Draw` 入口先行完成，故跳过该像素在所有格式与混合模式下均 **100% 比特精确等价**。

### 3.2 径向实心带解析区间不变量
设 `radius = static_cast<float>(arc.radius)`、`half_thickness = arc.thickness * 0.5f`、`constexpr float kMargin = 0.65f`（相对 `0.5f` 留出 `0.15 px` 浮点舍入安全余量，避免极大坐标下的 ULP 泄漏）：
* 外实心半径：`outer_solid = radius + half_thickness - kMargin`。
* 内实心半径：`inner_solid = std::max(0.0f, radius - half_thickness + kMargin)`。
* 仅当 `outer_solid > inner_solid` 时存在径向实心带；否则（例如 `thickness <= 1` 细环）径向实心区间为空，退化为仅走径向边缘 `sqrt`（仍享受扇区外跳过与扇区内免 `atan2`）。
* 在扫描行 `y`（`dy = y + 0.5f - cy`，`dy2 = dy * dy`），对给定水平范围 `[span_first, span_last)`：
  * 若 `dy2 < outer_solid * outer_solid`：
    * `outer_solid_dx = std::sqrt(outer_solid * outer_solid - dy2)`
    * 保守向内收缩至外实心圆内：
      * `os_first = clamp_to_int(std::ceil(cx - outer_solid_dx - 0.5f), span_first, span_last)`
      * `os_last = clamp_to_int(std::floor(cx + outer_solid_dx - 0.5f) + 1.0f, os_first, span_last)`
    * 若 `inner_solid > 0.0f && dy2 < inner_solid * inner_solid`：
      * `inner_solid_dx = std::sqrt(inner_solid * inner_solid - dy2)`
      * 保守向外避开内实心圆孔：
        * `is_first = clamp_to_int(std::floor(cx - inner_solid_dx - 0.5f) + 1.0f, os_first, os_last)`
        * `is_last = clamp_to_int(std::ceil(cx + inner_solid_dx - 0.5f), os_first, os_last)`
      * 本行径向实心区间为至多 2 段：`[os_first, is_first)` 与 `[is_last, os_last)`。
    * 否则本行径向实心区间为 1 段：`[os_first, os_last)`。
  * **验证不变量（覆盖度严格等价与保守浮点误差上界）**：`kMargin = 0.65f` 为构造余量（相对饱和阈值 `0.5f` 留有 `0.15 px` 安全余量）；上述任意实心区间内任一整数 `x`，按参考路径计算的 `radial_distance` 严格满足 `radial_distance <= -0.5f` 且 `Coverage(radial_distance) == 255`。
    * **合法坐标域保守舍入误差上界证明（binary32，单位舍入 `u = 2^-24`）**：对全部合法 `int16_t` 参数（`cx, cy, x, y ∈ [-32768, 32767]`、`radius ∈ [0, 32767]`、`thickness ∈ [1, 32767]`），`radius`、`half_thickness <= 16383.5`、`dx`、`dy`（`|dx|, |dy| <= 65536`）均在 binary32 中精确表示，且构造半径 `s_exact <= 49150.5`。① **构造半径舍入**：`s = fl(s_exact)` 误差 `<= u · 49151 < 0.003 px`。② **平方差与开方**：`fl(s*s)`、`fl(dy*dy)` 与减法总绝对误差 `|δ| <= 3u · s^2`，由 `|sqrt(s^2 + δ) - s| = |δ| / (sqrt(s^2 + δ) + s) <= |δ| / s` 及 `sqrtf` 自身 `<= u · s` 舍入，映射为精确半径偏差 `<= 4u · s < 0.012 px`（若 `fl(dy*dy) >= fl(inner_solid^2)` 跳过内孔，同理有 `|dy| >= inner_solid · (1 - u) >= inner_solid - 0.002 px`）。③ **钳位前端点运算**：`cx ± dx_bound - 0.5f` 钳位前幅值严格 `< 32768 + 49151 + 0.5 < 2^17`（binary32 最大 `ulp = 2^-7 = 0.0078125 px`），两次浮点加减总误差 `<= 2^-7 < 0.008 px`；随后 `ceil`/`floor` 与钳位至 `[span.first, span.last]` 仅缩小区间或保持成员不变，因 `|∂r/∂x| <= 1` 贡献 `<= 0.008 px`。④ **参考路径舍入**：实心段内像素 `r_exact <= 49151`，参考路径 `fl(dx*dx + dy*dy)` 乘加与 `sqrtf` 引入 `<= 2u · r_exact < 0.006 px`，`fl(|r - radius| - half_thickness)` 两次减法（幅值 `<= 49151`，`ulp <= 2^-8`）再引入 `<= 2^-8 < 0.004 px`，合计 `<= 0.010 px`。综上，全路径总误差上界 `0.003 + 0.012 + 0.008 + 0.010 = 0.033 px < 0.05 px << 0.15 px`，故参考路径恒满足 `radial_distance < -0.60f < -0.5f` 与 `Coverage(radial_distance) == 255`。

### 3.3 起止射线半平面角度区间裁剪不变量（`!full`）
保持 `middle_angle` 与 `half_sweep` 计算与原实现完全一致，定义两条边界射线角及指向弧内部的单位法向量：
* `start_angle = middle_angle - half_sweep`，内法向量 `n0 = (-std::sin(start_angle), std::cos(start_angle))`；
* `end_angle = middle_angle + half_sweep`，内法向量 `n1 = (std::sin(end_angle), -std::cos(end_angle))`；
* 像素中心 `(dx, dy)` 到两条射线的有符号法向距离为 `d0 = dx * n0.x + dy * n0.y`、`d1 = dx * n1.x + dy * n1.y`。

**数学保真与保守浮点误差上界证明**：对任意角偏离 `α ≥ 0` 与任意 `r ≥ 0`，恒有 `sin(α) ≤ α`，故精确弧长距离 `r · α ≥ r · sin(α) = |d|`。取 `kMargin = 0.65f` 为构造余量（相对 `±0.5f` 留有 `0.15 px` 误差预算）：
* **合法 `int16_t` 域角距误差上界（binary32，单位舍入 `u = 2^-24`）**：环带内参与角度评估的像素满足 `r <= outer <= 49151`（超出 `outer2` 的像素在参考与快路径均返回 `0.5f` 覆盖度为 `0`）。① **起止角构造**：`fl(middle_angle ± half_sweep)`（幅值 `<= 2π`，`ulp <= 2^-21`）误差 `<= 2^-22 rad`，乘 `r` 贡献 `<= 0.012 px`。② **法向量 `sinf`/`cosf`**：按保守 `2 ulp`（`<= 2^-22`）计，`|Δnx·dx + Δny·dy| <= √2 · 2^-22 · r <= 0.017 px`。③ **扫描行分类（常规与近水平分支）**：常规分支（`|nx| >= 1e-6f`）中 `offset = fl(dy*ny)` 误差 `<= 0.003 px`，`rhs = fl(±kMargin - offset)` 误差 `<= 0.003 px`，`fl(rhs * fl(1/nx))` 在影响 `[span.first, span.last]` 成员资格范围内（`|rhs/nx| <= 65537`）映射回 `d` 的误差 `<= 2u · 65537 · |nx| <= 0.008 px`，`(cx - 0.5f) + t` 在 `[-32768, 32767]` 边界附近（`ulp <= 2^-8`）贡献 `<= 0.002 px`，合计 `<= 0.016 px`（区间外远端交点经钳位不改变成员资格）；近水平分支（`|nx| < 1e-6f`）直接评估两端点 `dx*nx + dy*ny`，误差 `< 0.003 px`。④ **参考路径角距**：`atan2f`（保守 `2 ulp`：`<= 2^-21 rad`）、`atan2f - middle_angle`（`<= 2^-22 rad`）、`2π - angle`（含 `2π` 常量共 `<= 2^-21 rad`）及 `offset - half_sweep`（`<= 2^-23 rad`）累计角误差 `<= 11 · 2^-23 rad`，乘 `r <= 49151` 贡献 `<= 0.065 px`（乘 `r` 自身舍入与 `sqrtf` 在 `0.65 px` 量级贡献 `< 1e-5 px`）。四项总误差上界 `0.012 + 0.017 + 0.016 + 0.065 = 0.110 px < 0.12 px < 0.15 px`。
* **严格在扇区外（覆盖度必为 `0`）**：
  * 由上述上界，下列区域内按参考路径计算的 `angle_distance >= 0.65f - 0.12f = 0.53f > 0.5f`，故 `Coverage == 0`，整段跳过与参考路径逐字节等价。
  * 凸扇区（`sweep <= 1800`）：`d0 <= -kMargin || d1 <= -kMargin`；等价地，可见区为 `{d0 > -kMargin} ∩ {d1 > -kMargin}`（单段区间），其余部分整段跳过。
  * 优角扇区（`sweep > 1800`）：`d0 <= -kMargin && d1 <= -kMargin`（单段排除区间），从扫描段中剔除并跳过。
* **严格在扇区内（免 `atan2`，覆盖度严格等价）**：
  * 由上述上界，下列区域内按参考路径计算的 `angle_distance <= -0.65f + 0.12f = -0.53f < -0.5f`：当 `radial_distance <= -0.5f` 时两者均使 `Coverage == 255`；当 `radial_distance > -0.5f` 时 `radial_distance > angle_distance` 主导 `max`，故恒有 `Coverage(max(radial_distance, angle_distance)) == Coverage(radial_distance)`，省略 `atan2` 保持逐字节覆盖度一致。
  * 凸扇区（`sweep <= 1800`）：`d0 >= kMargin && d1 >= kMargin`（单段区间；当 `sweep == 0` 时自然退化为空）。
  * 优角扇区（`sweep > 1800`）：`d0 >= kMargin || d1 >= kMargin`（至多 2 段区间；由于 `sweep > 180°`，近 `end_angle` 处恒有 `d0 < d1`、近 `start_angle` 处恒有 `d1 < d0`，不可能出现一条边落在过渡带而另一条边误判为严格内部的情形）。
  * 落在严格扇区内的任意区间（以及 `full == true` 的全部环带区间）只需：
    * 与径向实心区间求交的部分 → 直接 `area.PaintRow(...)`（**零 `sqrt`、零 `atan2`**）；
    * 剩余径向边缘部分（径向实心带之外的径向抗锯齿边缘区间，沿径向构造带宽各约 `1.15 px`，沿扫描行水平长度随切向倾角变化）→ 仅计算 `Coverage(std::abs(std::sqrt(dx * dx + dy2) - radius) - half_thickness)`（**零 `atan2`**）。
* **切边过渡区**：可见区中不属于严格扇区内的剩余区间（沿射线法向构造带宽 `2 × kMargin = 1.30 px`；沿扫描行的水平回退长度取决于射线倾角及环带、裁剪区间，近水平时可覆盖整段），调用原有精确 `distance(dx, dy)`（含 `sqrt` + `atan2`）。

### 3.4 扫描行半平面求交防溢出约束
* 求解 `dx * nx + dy * ny >= threshold`（`dx = x + 0.5f - cx`）时：
  * 必须处理 `nx == 0.0f`（水平射线如 `0° / 180°`，典型场景为 `l3_meters` 第 1 页半圆 `1800..3600`）及极小 `|nx|` 避免除零或 `inf`/`NaN`；
  * 当 `std::abs(nx) < 1e-6f` 且 `dy * ny` 接近阈值时，保守按全行不裁剪/落入过渡区回退精确路径，严禁因浮点除法溢出漏画像素；
  * 所有浮点到 `int` 转换必须先经浮点钳位到 `[first, last]` 再转 `int`，禁止极端坐标（`±32760`）下出现 UB。

---

## 4. 边界条件与错误处理

* 严格遵守 `AGENTS.md` §3.1 极简不变量注释规则（`src/` 与 `tests/` 默认不写注释，仅可在非显而易见的数学不变量旁留 1–2 句简短说明）。
* 严格保持 C++20、`-fno-exceptions -fno-rtti`、`-Wall -Wextra` 零警告。
* 严格保持 L1 热路径零隐式堆分配（`libmcui_render.a` 无隐式堆分配符号），无大栈数组。
* 必须安全处理：`arc.radius == 0`、`arc.thickness == 1`、`radius <= half_thickness`（无内孔实心扇形/实心圆）、`sweep == 0`（单像素抗锯齿射线）、`sweep == 1 / 1799 / 1800 / 1801 / 3599 / 3600`、负起止角与跨多圈角度、`center` 在 `±32760` 极限坐标、窄 `clip` 与非零 `origin` 分条带。

---

## 5. 可执行验收标准（Acceptance Criteria）

1. **核心库全量单测零警告全绿**：
   * `cmake --preset headless && cmake --build --preset headless --clean-first && ctest --preset headless --output-on-failure` 零警告通过，全部单测绿灯（包含 `tests/unit/test_raster_quality.cc` 新增的厚圆弧/全扫角/全格式/半透明/分条带位级一致回归用例，均通过 `DrawArcReference` 逐字节 `memcmp == 0` 校验）。
2. **Headless 基准与像素一致性门禁全通过（含 `P04_ArcLine` 前后对比）**：
   * 在修改代码前先采样当前基线，修改后同配置复测：
     * `cmake -S examples/platforms/headless -B build/examples/headless-bench -DMCUI_EXAMPLE_APP=l1_benchmark && cmake --build build/examples/headless-bench --clean-first` 零警告。
     * `./build/examples/headless-bench/mcui_example_headless --frames 670 --verify-pixels` 退出码 `0`、`pixel_mismatches=0`、`PIXEL_VERIFY: PASS`、`RESULT: PASS`。
     * `./build/examples/headless-bench/mcui_example_headless --width 468 --height 466 --frames 670 --verify-pixels` 退出码 `0`、`PIXEL_VERIFY: PASS`。
     * 在 `[HANDOFF]` 中报告 `P04_ArcLine` 优化前后的 `p50_us`（`320×240` 与 `468×466`）。
3. **`l3_meters` 实测渲染耗时对比（Headless Host）**：
   * `cmake -S examples/platforms/headless -B build/examples/headless-meters -DMCUI_EXAMPLE_APP=l3_meters && cmake --build build/examples/headless-meters --clean-first` 零警告。
   * 分别在 `468×466`（模拟 C152）与 `720×1280`（模拟 Tab5）运行 `l3_meters`（至少覆盖第 1 页半圆与第 3 页三环），在 `[HANDOFF]` 中报告优化前后同参数下的渲染耗时对比（预期第 1 页与第 3 页在 Host 上有显著倍数级下降）。
4. **零隐式堆、白名单与规范自检**：
   * 核查 `nm -u build/headless/libmcui_render.a` 与 `docs/L1_ARCHITECTURE.md` §1 一致：`malloc` / `calloc` / `realloc` / `free` / `operator new` 全部为 `0`；允许编译器为虚基类 deleting destructor 生成、热路径不可达的既有 `operator delete` 引用（确认本次改动未新增任何堆分配或新的 `operator delete` 引用）；
   * `git status --short` 确认 Implementer 仅修改 §2 白名单内 2 个源码文件（允许 Architect 维护的本 Spec `docs/specs/55-l1-arc-fastpath.md` 在最终归档提交前保持未跟踪/已修订状态，Implementer 不得修改本 Spec），`git diff --name-only` 仅包含 §2 白名单内 2 个文件，`git diff --check` 通过，非 `examples/` 符合极简不变量注释规则；**不执行 `git commit`**。

---

## 6. 变更日志（Changelog）

* **2026-11-29（Architect 起草并冻结 `Ready`）**：基于 Spec 54（`l3_meters`）在 C152 与 Tab5 的真机串口日志，冻结 `DrawArc` 粗环实心段 `PaintRow` 与起止射线半平面区间裁剪方案；`DirtyTracker` 圆弧增量脏区留作 Spec 56。
* **2026-11-29（Architect 裁决 `[SPEC_BLOCKER]` 修订 §1.2 / §3.3）**：采纳方案 1，将「严格扇区内」不变量从「角度项不主导 SDF」精确修订为「`angle_distance <= -kMargin < -0.5f`，省略 `atan2` 后 `Coverage(max(radial_distance, angle_distance)) == Coverage(radial_distance)` 覆盖度严格等价」；保留 §3.3 半平面区间判定、`PaintRow` 快路径与 100% 逐字节验收标准。
* **2026-11-29（Architect 裁决 `[SPEC_BLOCKER]` 修订 §5 第 4 项）**：采纳方案 1，与 `docs/L1_ARCHITECTURE.md` §1 对齐：`nm -u` 门禁要求 `malloc`/`calloc`/`realloc`/`free`/`operator new` 全部为 `0`，明确允许编译器为虚析构（deleting destructor）生成的、热路径不可达的既有 `operator delete` 引用，保持 §2 两文件白名单不变。
* **2026-11-29（Architect 裁决 `[SPEC_BLOCKER]` 修订 §3.2）**：采纳方案 2，将径向实心区间不变量精确修订为以覆盖度等价为准（`kMargin = 0.65f` 为构造余量，区间内按参考路径计算的 `radial_distance <= -0.5f` 且 `Coverage(radial_distance) == 255`）。
* **2026-11-29（Architect 裁决 `[SPEC_BLOCKER]` 修订 §3.2 证明与 §6）**：采纳方案 2，用覆盖钳位前中间量（`< 2^17`、`ulp = 2^-7`）、`dy2 >= inner2` 跳过内孔边界及参考路径 `dx*dx + dy*dy` / `sqrtf` / 减法舍入的完整保守证明替换原 `< 0.012 px` 估算，证明全合法 `int16_t` 域总误差上界 `0.033 px < 0.05 px << 0.15 px`。
* **2026-11-29（Architect 裁决 `[SPEC_BLOCKER]` 修订 §1.2 / §3.3 与 §6）**：采纳方案 1，将角度分类的 `kMargin = 0.65f` 明确为构造余量，严格内/外部验收条件分别修订为参考路径 `angle_distance <= -0.5f` 与 `angle_distance >= 0.5f`（覆盖度严格等价），并在 §3.3 补齐覆盖起止角、`sinf`/`cosf`、常规与近水平分类分支及参考路径 `atan2f`/减法的完整保守误差上界证明（总误差 `0.110 px < 0.12 px < 0.15 px`）。
* **2026-11-29（Architect 裁决 `[SPEC_BLOCKER]` 修订 §1.2 / §3.3 带宽描述）**：采纳方案 1，将切边过渡区宽度描述精确修订为「沿射线法向构造带宽 `2 × kMargin = 1.30 px`，沿扫描行水平回退长度取决于射线倾角及环带/裁剪区间（近水平时可覆盖整段）」，并同步精确化径向边缘带宽表述（沿径向构造带宽各约 `1.15 px`，水平长度随切向倾角变化），保留现行分类算法与逐字节验收标准。
* **2026-11-29（Architect 审查收口修订 §5 第 4 项与状态）**：响应横向审查 `[REVIEW_VERDICT]` 的 P1，明确 `git status --short` 允许 Architect 维护的未提交本 Spec 文件存在，Implementer 变更范围以 `git diff --name-only` 严格限定为 §2 两源码文件为准；关闭 P1，状态更新为 `In Review`，移交主架构窗口做最终验收与归档。
* **2026-11-29（Architect 最终验收 `Accepted` 并归档）**：独立复验源码 diff、headless 零警告构建与 13/13 单测、`l1_benchmark --verify-pixels`（`320×240` 与 `468×466` 均 `pixel_mismatches=0`）与 `nm -u` 零新增堆符号全部通过；C152 实机第 1 页 `4.94×`、第 3 页 `4.74×` 提速；归档至 `docs/specs/archive/55-l1-arc-fastpath.md`。
