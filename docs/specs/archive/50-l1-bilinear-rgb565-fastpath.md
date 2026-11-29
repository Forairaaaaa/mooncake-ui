# Spec 50: L1 轴对齐 RGB565 缩放快路径与 `InterpolateTexels` 去 `std::lerp` 优化

* **Spec 编号**：`50-l1-bilinear-rgb565-fastpath`
* **状态**：`Accepted`
* **所属阶段**：v1.12 — L1 Rasterizer Hotpath Optimization
* **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `docs/L1_ARCHITECTURE.md`
  4. `src/render/software_rasterizer.cc`（重点 900–1150 行）
  5. `tests/unit/test_raster_quality.cc`
  6. 本 Spec（`docs/specs/50-l1-bilinear-rgb565-fastpath.md`）
* **依赖的已验收 Spec**：Spec 48（`l1_benchmark`）、Spec 49（`headless` 宿主与 `--verify-pixels` 像素一致性门禁）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 背景与问题根因
Spec 48 的 `l1_benchmark` 在 M5Stack StopWatch C152（ESP32-S3, `468×466`, `kRgb565Swapped`）实机上暴露出显著热点：`P05_BlitNineSlice` 在仅 `69k` 回放像素下耗时 **`316.8 ms`**（对比 `P01_SolidRect` `111k` 像素仅 `7.5 ms`）。根因位于 `src/render/software_rasterizer.cc` 的 `DrawTransformedSurface<false>` → `SampleBilinear<false>` → `InterpolateTexels<false>`：
1. `InterpolateTexels<false>` 每像素调用 **12 次 `std::lerp<float>`**（C++20 `libstdc++` 带大量 IEEE-754 单调性/NaN/Inf 分支）。
2. `BlitNineSlice` 的 4 条拉伸边与中心块均为轴对齐正缩放+平移（`b == 0 && c == 0 && a > 0 && d > 0`），却每像素重复执行完整仿射 `TransformPoint`、`std::floor`、`std::clamp`、4 次带 `switch(format)` 的 `ReadTexel` 以及 `PutPremulPixel` → `Quantize`。

### 本阶段范围
1. **新增轴对齐不透明 RGB565→RGB565 缩放快路径（`src/render/software_rasterizer.cc`）**：
   * 覆盖 `BlitNineSlice` 与常规轴对齐 `BlitTransform`（`kNearest` 与 `kBilinear`、`kRgb565` 与 `kRgb565Swapped` 全部 4 种源/目标字节序组合）。
   * 扫描线外提 `y0`/`y1`/`wy` 与源行指针，内循环采用 64 位 16.16 定点数水平步进 + 纯整数 5/6/5 双线性插值（零浮点、零 `floorf`、零 `std::lerp`、零 `switch(format)`），并保证跨任意脏区裁剪与分条带回放的**绝对像素一致性（0 偏差）**。
2. **通用 `InterpolateTexels` 去 `std::lerp`（`src/render/software_rasterizer.cc`）**：
   * 将 `InterpolateTexels` 中对有界 `[0, 255]` 通道与 `[0, 1]` 权重的 `std::lerp<float>` 统一替换为无分支线性插值 `a + (b - a) * t`，同时惠及旋转、`kArgb8888` 与 `kAlpha8` 的双线性缩放。
3. **单测补强（`tests/unit/test_raster_quality.cc`）**：
   * 新增针对轴对齐 RGB565 快路径的精度校验（与浮点参考双线性公式逐通道 `<= 1` LSB）、4 种 `kRgb565`/`kRgb565Swapped` 字节序组合校验、平坦区域零舍入漂移校验，以及分条带/局部裁剪与整屏渲染 **0 像素偏差**校验。

### 明确非目标（Non-Goals）
* **不修改** 任何公开头文件（`include/`）、`CMakeLists.txt`、`backends/`、`examples/`、`docs/`（除架构侧维护的本 Spec）。
* **不引入** 堆分配、查表大静态数组或芯片专属 SIMD 汇编（保持纯可移植 C++20）。
* **不改变** `EdgeMode::kTransparent`、`opacity != 255`、扩展混合模式（`blend > kSrc`）、`dither == true`、`alpha_mask != nullptr` 或非轴对齐仿射矩阵（旋转/错切/负缩放）的行为边界（这些继续走通用 `DrawTransformedSurface`）。

---

## 2. 目录与文件清单（精确白名单）

仅允许修改以下 2 个文件（严禁修改或新增白名单外文件）：

| 路径 | 操作 | 变更摘要 |
| :--- | :--- | :--- |
| `src/render/software_rasterizer.cc` | 修改 | 新增轴对齐不透明 RGB565 缩放快路径并在 `DrawBlitSurface` 中派发；清理 `InterpolateTexels` 中的 `std::lerp<float>` |
| `tests/unit/test_raster_quality.cc` | 修改 | 新增轴对齐 RGB565 缩放快路径精度、4 种字节序组合及分块/裁剪回放一致性单测 |

---

## 3. 核心算法、不变量与实现约束

### 3.1 `DrawAxisAlignedRgb565Surface` 命中条件与安全边界

在 `DrawBlitSurface(const RasterArea<false>& area, const DrawCmd& cmd)` 中，于 `IsIntegerTranslation` 检查之后、`Invert` 成功之后，满足以下**全部**条件时进入轴对齐 RGB565 快路径（否则回落原有 `DrawTransformedSurface`）：
1. **格式与混合**：`BytesPerPixel(src.format) == 2`、`BytesPerPixel(area.target.format) == 2`、`area.alpha_mask == nullptr`、`!area.dither`、`blit.opacity == 255`、`blit.edge_mode == EdgeMode::kClamp`、`cmd.blend_mode <= BlendMode::kSrc`（无论 `MCUI_RENDER_EFFECTS` 开或关，均只处理 `kSrcOver` 与 `kSrc`）。
2. **轴对齐正缩放**：`blit.transform.b == 0.0f && blit.transform.c == 0.0f && blit.transform.a > 0.0f && blit.transform.d > 0.0f`，且 `inverse.a > 0.0f && inverse.d > 0.0f && std::isfinite(inverse.a) && std::isfinite(inverse.d) && std::isfinite(inverse.tx) && std::isfinite(inverse.ty)`。
3. **定点数上下限护栏（防零步长与防溢出）**：`src.width > 0 && src.height > 0`；
   * **最小逆步长下限（防极大缩放量化为 0）**：`inverse.a >= 0x1p-16f && inverse.d >= 0x1p-16f`（对应双轴正向缩放 `<= 65536×`，并保证 16.16 定点步长 `du_fp >= 1 && dv_fp >= 1`）。
   * **最大坐标与步长上限（防 16.16 定点溢出且与重放裁剪无关）**：`inverse.a <= 0x1p20f && inverse.d <= 0x1p20f`，且以 `double` 计算的固定命令边界 `cmd.bounds` 四端逆变换坐标 `u(cmd.bounds.x)`、`u(cmd.bounds.Right() - 1)`、`v(cmd.bounds.y)`、`v(cmd.bounds.Bottom() - 1)`（其中 `u(x) = inverse.a * (x + 0.5) + inverse.tx`、`v(y) = inverse.d * (y + 0.5) + inverse.ty`）绝对值均 `<= 0x1p20`（`1048576.0`），确保乘以 `65536.0` 转为 `int64_t` 绝对不溢出（由凸性自动覆盖中点锚点）。
   * **固定命令边界精度护栏（保逐通道 `<= 1` LSB）**：按 §3.2 固定中点锚定公式计算 `cmd.bounds` 四端定点坐标与 `double` 逆变换坐标的最大偏差：`max_u_err = max(|u_pos_fp(cmd.bounds.x) / 65536.0 - u(cmd.bounds.x)|, |u_pos_fp(cmd.bounds.Right() - 1) / 65536.0 - u(cmd.bounds.Right() - 1)|)`，`max_v_err = max(|v_pos_fp(cmd.bounds.y) / 65536.0 - v(cmd.bounds.y)|, |v_pos_fp(cmd.bounds.Bottom() - 1) / 65536.0 - v(cmd.bounds.Bottom() - 1)|)`，要求 `max_u_err <= 0x1p-9 && max_v_err <= 0x1p-9`（单轴漂移 `<= 1/512` 纹素，双轴总漂移 `<= 1/256` 纹素，确保 5/6/5 双线性结果与浮点参考逐通道 `<= 1` LSB）。
   * 严禁使用随重放变化的 `area.clip` 参与上述任何派发判定；超出任一上/下限或精度护栏时，静默回落 `DrawTransformedSurface<false>`。

### 3.2 跨裁剪/分条带 0 偏差不变量（CRITICAL）

* **固定命令中点锚定定点数步进**：
  * `const int anchor_x = cmd.bounds.x + cmd.bounds.width / 2;`、`const int anchor_y = cmd.bounds.y + cmd.bounds.height / 2;`（仅依赖固定 `cmd.bounds`，与 `area.clip`/`origin`/分条带无关）。
  * `const int64_t du_fp = std::llround(static_cast<double>(inverse.a) * 65536.0);`（由 §3.1 护栏保证 `du_fp >= 1`）
  * `const int64_t dv_fp = std::llround(static_cast<double>(inverse.d) * 65536.0);`（由 §3.1 护栏保证 `dv_fp >= 1`）
  * `const int64_t u_anchor_fp = std::llround((static_cast<double>(inverse.a) * (static_cast<double>(anchor_x) + 0.5) + static_cast<double>(inverse.tx)) * 65536.0);`
  * `const int64_t v_anchor_fp = std::llround((static_cast<double>(inverse.d) * (static_cast<double>(anchor_y) + 0.5) + static_cast<double>(inverse.ty)) * 65536.0);`
  * 对任意屏幕像素 `x`，其源空间坐标定点数严格等于 `u_pos_fp(x) = u_anchor_fp + int64_t{x - anchor_x} * du_fp`（循环内以 `u_pos_fp += du_fp` 步进）。
  * 对任意屏幕行 `y`，其源空间坐标定点数严格等于 `v_pos_fp(y) = v_anchor_fp + int64_t{y - anchor_y} * dv_fp`（每扫描线按绝对坐标 `y` 计算一次）。
  * 有效采样区间判定严格基于 `0 <= u_pos_fp < (int64_t{src.width} << 16)` 与 `0 <= v_pos_fp < (int64_t{src.height} << 16)`。
  * **结果**：无论整屏渲染、局部脏区裁剪还是 32 行 `kPartialStrip` 分条带回放，同一屏幕坐标 `(x, y)` 得到的 `u_pos_fp`、`v_pos_fp`、采样索引与输出像素 **100% 比特一致**。

### 3.3 纯整数 RGB565 采样与混合（`SrcSwapped` / `DstSwapped` 编译期特化）

* 以模板参数 `<bool SrcSwapped, bool DstSwapped, bool Bilinear>` 特化内循环，消除分支与 `switch(format)`：
  * **`kNearest`（`!Bilinear`）**：`const int sx = static_cast<int>(u_pos_fp >> 16);` 直接从 `row0[sx]` 读取 `uint16_t`，若 `SrcSwapped != DstSwapped` 做一次 `SwapBytes`，写入目标 `uint16_t*`（通过 `StorePixel` / `ReadPixel` 保持严格对齐安全）。
  * **`kBilinear`（`Bilinear`）**：
    * 扫描线外提：`v_tex_fp = std::clamp<int64_t>(v_pos_fp - 32768, 0, int64_t{src.height - 1} << 16)`，`y0 = v_tex_fp >> 16`，`y1 = std::min(y0 + 1, src.height - 1)`，`wy = ((v_tex_fp & 0xFFFF) + 128) >> 8`（范围 `0..256`）。
    * 像素内循环：`u_tex_fp = std::clamp<int64_t>(u_pos_fp - 32768, 0, int64_t{src.width - 1} << 16)`，`x0 = u_tex_fp >> 16`，`x1 = std::min(x0 + 1, src.width - 1)`，`wx = ((u_tex_fp & 0xFFFF) + 128) >> 8`（范围 `0..256`）。
    * 当 `y0 == y1 || wy == 0`（如九宫格上下拉伸边或 1:1 高度）：走 1D 2-texel 混合（`r = (r00 * (256 - wx) + r10 * wx + 128) >> 8`，同 `g`/`b`）；若 `c00 == c10` 直接输出。
    * 否则 2D 4-texel 混合：若 `c00 == c10 && c00 == c01 && c00 == c11` 直接输出；否则以 `w00 = (256 - wx) * (256 - wy)`、`w10 = wx * (256 - wy)`、`w01 = (256 - wx) * wy`、`w11 = wx * wy`（总和恒为 `65536`）做纯 32 位整数加权 `(r00*w00 + r10*w10 + r01*w01 + r11*w11 + 32768) >> 16`（同 `g`/`b`），打包 `(r << 11) | (g << 5) | b`，按 `DstSwapped` 决定是否 `SwapBytes` 后写入。

### 3.4 `InterpolateTexels` 去 `std::lerp`

* 在 `src/render/software_rasterizer.cc` 的 `InterpolateTexels` 中，移除 `std::lerp<float>` 调用，统一使用 `a + (b - a) * t`（其中 `a, b ∈ [0, 255]`、`t ∈ [0, 1]` 均为有限有界浮点，最终结果 `+ 0.5f` 转 `uint8_t`）。

---

## 4. 边界条件与错误处理

* 严格满足 `AGENTS.md` §3.1 极简不变量注释规则（`src/` 与 `tests/` 默认不写注释，仅允许在定点数锚点或防溢出等非显而易见不变量旁写 1–2 句简短说明）。
* 严格保持 L1 热路径零隐式堆分配，`libmcui_render.a` 不引入任何堆分配符号。
* 覆盖 `src.width == 1`、`src.height == 1`、极小目标区域（`1×1`）、极大缩放与极小缩放（触发护栏安全回落），严禁除零、越界读或整型溢出。
* 全量编译 C++20、`-Wall -Wextra -fno-exceptions -fno-rtti` 零警告。

---

## 5. 可执行验收标准（Acceptance Criteria）

1. **核心库全量单测零回归（默认配置 + 扩展开启）**：
   * `cmake --preset headless && cmake --build --preset headless --clean-first && ctest --preset headless --output-on-failure` 零警告、13/13 全通过（含新增的轴对齐 RGB565 快路径精度/字节序/分条带一致性测试）。
2. **Headless 基准与像素一致性门禁全通过 + 性能实测对比**：
   * `cmake -S examples/platforms/headless -B build/examples/headless-bench -DMCUI_EXAMPLE_APP=l1_benchmark && cmake --build build/examples/headless-bench --clean-first` 零警告编译通过。
   * `./build/examples/headless-bench/mcui_example_headless --frames 670 --verify-pixels` 退出码 `0`，`pixel_mismatches=0`，`PIXEL_VERIFY: PASS`，`RESULT: PASS`，并在 `[HANDOFF]` 中报告优化后的 `P05_BlitNineSlice` `p50_us`（对比 Spec 49 基线约 `340 µs` 应有显著下降）。
   * 额外验证 `468×466`：`./build/examples/headless-bench/mcui_example_headless --width 468 --height 466 --frames 670 --verify-pixels` 退出码 `0` 且 `PIXEL_VERIFY: PASS`。
3. **白名单与规范自检**：
   * `git status --short` 确认仅修改 §2 白名单内的 2 个文件（`docs/specs/50-l1-bilinear-rgb565-fastpath.md` 除外，严禁修改本 Spec），`git diff --check` 通过，非 `examples/` 目录符合极简不变量注释规则。

---

## 6. 变更日志（Changelog）

* **2026-11-28**：初稿冻结为 `Ready`。
* **2026-11-28（[SPEC_BLOCKER] 裁决修订）**：在 §3.1 与 §3.2 中明确双轴最小逆步长下限 `inverse.a >= 0x1p-16f && inverse.d >= 0x1p-16f`（保证 `du_fp >= 1 && dv_fp >= 1`），并对称明确 `dv_fp` 与 `v0_pos_fp` 的绝对锚点步进公式；极大缩放（单轴缩放 `> 65536×`）触发护栏并静默回落 `DrawTransformedSurface<false>`。
* **2026-11-28（[SPEC_BLOCKER] #2 裁决修订）**：将 §3.1 上限护栏的边界检查基准由随重放变化的 `area.clip` 改为固定命令边界 `cmd.bounds`（`cmd.bounds.x`、`cmd.bounds.Right() - 1`、`cmd.bounds.y`、`cmd.bounds.Bottom() - 1`），确保同一命令在整屏、脏区裁剪与分条带重放中始终命中同一路径，严格满足 §3.2 的 0 像素偏差不变量。
* **2026-11-28（[SPEC_BLOCKER] #3 裁决修订）**：将 §3.2 定点锚点由 `(0, 0)` 改为固定命令中点 `(anchor_x, anchor_y) = (cmd.bounds.x + cmd.bounds.width / 2, cmd.bounds.y + cmd.bounds.height / 2)`（消除大平移偏移引入的累积漂移且保持 100% 裁剪/分条带一致），并在 §3.1 增加基于 `cmd.bounds` 四端的精度护栏 `max_u_err <= 0x1p-9 && max_v_err <= 0x1p-9`（超限时回落 `DrawTransformedSurface<false>`），严格保证快路径全定义域内逐通道 `<= 1` LSB。
