# Spec 31B：L1 无损光栅化热路径提速（DrawRoundRect 与 FillPath）

- **Spec 编号**：Spec 31B（`docs/specs/31-c152-field-hardening-roadmap.md` 第二切片）
- **状态**：`Accepted`（已验收归档至 `docs/specs/archive/`）
- **所属 Phase**：v1.8 Field Hardening（Slice 31B）
- **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/ARCHITECTURE.md`、`docs/L1_ARCHITECTURE.md`
- **依赖的已验收 Spec**：v1.7 基线（Spec 01–30，尤其是 Spec 01 L1 Render Core、Spec 14/21 Vector Rasterizer）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 范围
本切片在**严格保持逐像素 bit-exact 保真**的前提下，对两处已实证的 L1 软件光栅化热路径做无损提速：
1. **L1 `DrawRoundRect` 保守实心跨度快路径（`src/render/software_rasterizer.cc`）**：
   - 仅针对 `Legacy == true`（RGB565 / RGB565Swapped、`BlendMode::kSrcOver`、无 `alpha_mask`、无 `dither`）且不透明无描边（`cmd.color.a == 255 && border == 0`）的圆角矩形与正圆盘；
   - 在上下圆角行（含正圆盘的全部行）通过 `±0.55f` 保守裕量跳过外部零覆盖区间，并对内部 100% 满覆盖实心区间直接调用 `area.PaintRow`（`std::fill_n`），仅对左右抗锯齿边缘像素执行逐像素 SDF `Coverage` 计算。
2. **L1 `MCUI_RENDER_VECTOR` `IntegrateRow` 双反向交点快路径（`src/render/vector_rasterizer.cc`）**：
   - 在 8× 子扫描线积分循环中，当某条子扫描线恰好收集到 2 个反向交点（`count == 2 && crossings[0].direction != crossings[1].direction`）时，跳过 `SortCrossings` 与通用 `winding` 循环，直接按 `[min(x0, x1), max(x0, x1)]` 调用 `AddInterval`；`count == 0` 时直接跳过；其余情况完整回退至通用路径。

### 1.2 非目标
* 严禁引入 `QualityHint::kFast` 锯齿降级，严禁修改 `DrawCmd::round_rect` 载荷或 `DrawCmdContentEquals`。
* 严禁并存直段法与实心跨度两套圆角快路径。
* 不修改带描边（`border > 0`）、半透明（`cmd.color.a < 255`）或非 `Legacy`（ARGB8888 / Alpha8 / 蒙版 / 抖动 / Effects 混合模式）的 `DrawRoundRect` 路径。
* 不修改 `MeasureVectorScratch` 或 `SoftwareRasterizer::DrawVector` 的裁剪与预检逻辑（归属 Spec 31C）。
* 不修改任何公开头文件（`include/` 零改动），不触碰 L2（`mcui::core`）与 L3（`mcui::kit`）源码。

---

## 2. 目录与文件清单

仅允许修改以下文件：
* `src/render/software_rasterizer.cc`
* `src/render/vector_rasterizer.cc`
* `tests/unit/test_raster_quality.cc`
* `tests/unit/test_vector.cc`

> 严禁修改 `include/` 下任何文件；严格遵守 `AGENTS.md` §3.1，非 `examples/` 代码默认不写注释（仅允许在 `±0.55f` 保守裕量等非显而易见数学不变量处保留最多 1–2 句简短说明，禁止废话注释、TODO/FIXME 或废弃代码）。

---

## 3. 公开 API、数据结构与核心不变量

本切片无公开 API 与数据结构变更。

### 3.1 `DrawRoundRect` 保守实心跨度快路径（`src/render/software_rasterizer.cc`）
触发条件：
* 编译期 `if constexpr (Legacy)`（已由 `SoftwareRasterizer::Draw` 保证：`cmd.alpha_mask == nullptr && BytesPerPixel(target.format) == 2 && cmd.blend_mode == BlendMode::kSrcOver && !cmd.dither`）；
* 运行期 `border == 0 && cmd.color.a == 255`（`radius == 0` 已由函数入口 `Fill(area, cmd.color)` 提前返回）。

数学依据与核心不变量（`±0.55f` 保守裕量）：
1. 既有 `Coverage(float d)` 定义为 `static_cast<uint8_t>(std::clamp(0.5f - d, 0.0f, 1.0f) * 255.0f + 0.5f)`：
   - 当 `d <= -0.5f` 时，`Coverage(d) == 255` 恒成立；
   - 当 `d >= 0.5f` 时，`Coverage(d) == 0` 恒成立。
2. 令 `inner_x = outer.half_width - outer.radius`、`inner_y = outer.half_height - outer.radius`（因 `radius <= std::min(width, height) / 2`，恒有 `inner_x >= 0`、`inner_y >= 0`）。对 `VisitRows` 给出的行 `y` 与可见列区间 `[first, last)`：
   - 既有中段直边行（`row >= middle_inset && row < height - middle_inset`）保持直接 `area.PaintRow`；
   - 对上下圆角行（`dy = std::abs(y + 0.5f - center_y)`，`qy = dy - inner_y > 0.0f`，涵盖正圆盘 `width == height == 2 * radius` 的全部行）：
     - **保守外包裁剪（`r_outer = outer.radius + 0.55f`）**：
       - 若 `qy >= r_outer`，整行满足 `outer.Distance(dx, dy) >= qy - outer.radius >= 0.55f > 0.5f`，`Coverage == 0`，直接 `return`；
       - 否则令 `outer_half_x = inner_x + std::sqrt(r_outer * r_outer - qy * qy)`，活跃扫描区间收窄为：
         ```cpp
         const int span_first =
             std::clamp(static_cast<int>(std::floor(center_x - outer_half_x - 0.5f)), first, last);
         const int span_last =
             std::clamp(static_cast<int>(std::ceil(center_x + outer_half_x - 0.5f)) + 1, span_first, last);
         ```
         对区间外任意像素 `x < span_first` 或 `x >= span_last`，均有 `|x + 0.5f - center_x| > outer_half_x`，从而 `outer.Distance(dx, dy) > 0.5f`、`Coverage == 0`。
     - **保守实心内段（`r_solid = outer.radius - 0.55f`）**：
       - 若 `r_solid > 0.0f && qy < r_solid`，令 `solid_half_x = inner_x + std::sqrt(r_solid * r_solid - qy * qy)`，实心满覆盖区间为：
         ```cpp
         const int solid_first =
             std::clamp(static_cast<int>(std::ceil(center_x - solid_half_x - 0.5f)), span_first, span_last);
         const int solid_last =
             std::clamp(static_cast<int>(std::floor(center_x + solid_half_x - 0.5f)) + 1, solid_first, span_last);
         ```
       - 在全部 `int16_t` 合法坐标下（`|center_x| <= 49152 < 2^16`），IEEE-754 单精度 1 ULP `<= 2^-8 ≈ 0.00390625`，数次浮点运算累积误差 `< 0.02f`，严格小于 `0.55f - 0.50f = 0.05f` 裕量。故对任意 `x ∈ [solid_first, solid_last)`，必满足 `outer.Distance(dx, dy) < -0.5f` 且 `Coverage == 255`，调用 `area.PaintRow(area.Advance(pixels, solid_first - first), solid_first, solid_last, y, cmd.color)` 与原逐像素 `PutColor` **逐比特完全一致**。
     - **左右抗锯齿边缘**：`[span_first, solid_first)` 与 `[solid_last, span_last)`（当无实心内段时为整段 `[span_first, span_last)`）继续走原逐像素 `Coverage(outer.Distance(dx, dy))` 抗锯齿写入。
3. 所有区间均严格夹紧在 `[first, last)` 内，自动尊重 `IMaskSpanProvider` 圆屏行掩码与窄条带裁剪。

### 3.2 `IntegrateRow` 双反向交点快路径（`src/render/vector_rasterizer.cc`）
位于 `IntegrateRow` 的 8× 子扫描线循环内部，在 `const std::size_t count = active.Collect(sub_y, work.crossings);` 之后：
1. 若 `count == 0`：直接 `continue`。
2. 若 `count == 2 && work.crossings[0].direction != work.crossings[1].direction`：
   - 跳过 `SortCrossings` 与通用 `winding` 循环；
   - 令 `const float x0 = work.crossings[0].x; const float x1 = work.crossings[1].x;`：
     - 若 `x0 < x1`，调用 `AddInterval(work.coverage, left, right, x0, x1, range)`；
     - 否则若 `x1 < x0`，调用 `AddInterval(work.coverage, left, right, x1, x0, range)`；
     - 若 `x0 == x1`，不写入任何区间（与通用循环同点抵消 `winding == 0` 完全等价）；
   - 执行 `continue`。
3. 等价性不变量：
   - `Edge::direction` 仅取 `+1` 或 `-1`，故 `direction` 不等即 `d0 + d1 == 0`；
   - 无论 `FillRule::kNonZero`（`winding != 0`）还是 `FillRule::kEvenOdd`（`(winding & 1) != 0`），当 `x0 != x1` 时较小交点处必由外入内（`winding = ±1`），较大交点处必由内出外（`winding = 0`），当 `x0 == x1` 时同点抵消恒为外；
   - 直接复用 `AddInterval` 保证负 `left`、边界夹紧、整数右端点（`ceilf(end) - 1`）与单像素覆盖度积分与原路径 100% 逐比特一致。
4. 其余所有情况（`count == 1`、`count == 2` 同向防御性分支、`count >= 3` 多轮廓/凹形/自交）完整回退至既有 `SortCrossings` + `winding` 循环。

---

## 4. 边界条件与错误处理

* 全程禁用 C++ 异常与 RTTI（`-fno-exceptions -fno-rtti`），零隐式堆分配。
* `DrawRoundRect`：
  - `radius == 0 / 1 / 2`、`width` 或 `height` 为奇数/偶数、正圆盘（`width == height == 2 * radius`）、负原点部分裁出画布、`IMaskSpanProvider` 裁剪与窄条带切片均不得越界写入，且与原逐像素 SDF 结果 bit-exact 一致；
  - `solid_first > solid_last` 或 `span_first >= span_last` 时不得调用负长度 `std::fill_n`；
  - 带描边、半透明与非 `Legacy` 路径不受影响。
* `IntegrateRow`：
  - `MCUI_RENDER_VECTOR=OFF` 时物理不参与编译、零符号残留；
  - 交点重合（尖角顶点）、整数右端点、负裁剪原点、以及通过 `FillPath` 构造的多轮廓（含同向嵌套/孔洞）与自交路径（`count >= 4` 含同向交点）均须逐像素等价于通用环绕积分；保留 `count == 2` 同向防御性回退分支，不新增内部合成交点测试入口。

---

## 5. 可执行验收标准（Acceptance Criteria）

1. **默认配置（`MCUI_RENDER_VECTOR=OFF`）零警告构建与全量单测**：
   ```bash
   cmake --preset headless
   cmake --build --preset headless
   ctest --preset headless --output-on-failure
   ```
   全目标零警告编译通过，全部测试项 100% 通过。
2. **矢量开启配置（`MCUI_RENDER_VECTOR=ON`）零警告构建与全量单测**：
   ```bash
   cmake -S . -B build/headless-vector -DCMAKE_BUILD_TYPE=Release -DMCUI_BUILD_HEADLESS=ON -DBUILD_TESTING=ON -DMCUI_RENDER_VECTOR=ON
   cmake --build build/headless-vector
   ctest --test-dir build/headless-vector --output-on-failure
   ```
   全目标零警告编译通过，全部测试项（含 `test_vector`）100% 通过（验证完成后不要向 git 提交任何 `build/` 产物）。
3. **新增必填单元测试用例**：
   - `tests/unit/test_raster_quality.cc`：新增不透明无描边 `RoundRect` bit-exact 差分测试，用独立逐像素 SDF 参考实现对照 `SoftwareRasterizer` 渲染缓冲逐像素校验完全一致，覆盖：
     1) `PixelFormat::kRgb565` 与 `PixelFormat::kRgb565Swapped` 两字节序；
     2) 奇偶宽高、正圆盘（`w == h == 2 * r`）、极小半径（`0 / 1 / 2`）、大半径胶囊；
     3) 负原点部分裁出画布、窄条带切片裁剪与圆屏 `IMaskSpanProvider` 掩码；
     4) 带描边与半透明 `RoundRect` 维持原渲染结果不回归。
   - `tests/unit/test_vector.cc`：新增 `FillPath` 双反向交点快路径回归测试，覆盖：
     1) 简单凸形（圆/椭圆/圆角矩形/菱形）在 `FillRule::kNonZero` 与 `FillRule::kEvenOdd` 下的像素覆盖度与对称性/参考值一致；
     2) 顶点交点重合（`x0 == x1`）、整数右端点对齐与负裁剪/负原点路径；
     3) 多轮廓（同向嵌套与反向孔洞）与自交路径，验证通过真实 `FillPath` 触发的 `count >= 4` 含同向交点通用回退并正确区分 `kNonZero` 与 `kEvenOdd`（不要求构造不可达的 `count == 2` 同向合成输入，保留代码中的防御性方向校验即可）。
4. **合规自检**：
   - 确认所有修改文件符合 `AGENTS.md` §3.1 极简不变量注释规范（无废话注释、无 TODO/FIXME、无注释掉的废弃代码）；
   - 确认 `include/` 零改动、未破坏三层单向依赖、热路径零隐式堆分配；
   - 确认 `git diff` 仅包含第 2 节清单内 4 个文件，无临时产物残留。

---

## 6. 变更日志（Changelog）

* **2026-11-25（v1.1）**：裁决 `[SPEC_BLOCKER]`（采纳方案 1）：因闭合路径单行交点方向和恒为零，`FillPath` 无法产生 `count == 2` 同向输入；明确保留代码中的同向双交点防御性回退分支，单测通过真实 `FillPath` 的多轮廓（同向嵌套/孔洞）与自交路径覆盖 `count >= 4` 含同向交点通用回退与 `kNonZero`/`kEvenOdd` 差异，不新增内部测试注入入口。
* **2026-11-25**：冻结 Spec 31B 为 `Ready`。
