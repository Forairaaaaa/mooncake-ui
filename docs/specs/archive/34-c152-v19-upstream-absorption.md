# Spec 34: C152 实机上游吸收更新（L1 无损光栅/脏区提速、轻量 API 与 Skill 沉淀）

* **Spec 编号**：`34-c152-v19-upstream-absorption`
* **状态**：`Accepted`
* **所属阶段**：v1.9 Field Performance & Ergonomics Absorption
* **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `docs/ARCHITECTURE.md`
  4. `docs/L1_ARCHITECTURE.md`
  5. 本 Spec（`docs/specs/34-c152-v19-upstream-absorption.md`）
  6. `include/mooncake_ui/render/types.h`、`src/render/canvas.cc`、`src/render/software_rasterizer.cc`、`include/mooncake_ui/kit/number_flow.h`、`src/kit/number_flow.cc`、`tools/sync_skill_refs.py`
* **依赖的已验收基线**：`main` 分支提交 `f90ef5c`（Spec 01–33 全部归档）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 目标范围（In Scope）

本 Spec 仅吸收经过防污染审查、**高 ROI、纯无损、严格通用**的五项上游能力与经验：

1. **L1 `Canvas::Arc` 短圆弧精确扇区包围盒（`src/render/canvas.cc`）**：
   * 对扫角 `|end_deg_10 - start_deg_10| < 3600` 的部分圆弧，按起止角与跨越的象限（`0° / 90° / 180° / 270°`）计算精确环形扇区包围盒并保留抗锯齿余量（`kPad = 2.0f`），与原整圆边界求交收紧 `DrawCmd::bounds`；全圆路径保持不变。
2. **L1 `SoftwareRasterizer` 仿射贴图双无损快路径（`src/render/software_rasterizer.cc`）**：
   * **`ARGB8888` 双线性四邻点同色快路径**：当 `SampleMode::kBilinear` 且源格式为 `PixelFormat::kArgb8888` 时，单次读取 4 个打包预乘 `uint32_t` 像素；若 `p00 == p10 && p00 == p01 && p00 == p11`（涵盖大面积全透明与纯色区域）直接返回，跳过 4 通道浮点双线性插值；混合边缘仍走原插值，与原路径 **bit-exact 一致**。
   * **仿射贴图宽行单调扫描线裁剪**：在 `DrawTransformedSurface` 中，当行宽 `last - first >= 32`、`inverse.a != 0.0f && inverse.b != 0.0f` 且不违反 Effects 零覆盖混合语义（`clamp || !BlendsZeroCoverage(cmd.blend_mode)`）时，利用线性投影单调性对 X/Y 源界二分收窄每行采样区间 `[sample_first, sample_last)`，与窄列逐像素路径 **bit-exact 一致**。
3. **L3 `NumberFlowProps::roll_crossfade` 开关（`include/mooncake_ui/kit/number_flow.h`、`src/kit/number_flow.cc`）**：
   * 新增 `bool roll_crossfade = true;`（100% 向后兼容）；关闭后已有字位滚动时两枚字形保持配置的不透明度（纯机械滚轮位移风格），新增/退出字位仍正常淡入淡出。
4. **L1 `Color::Lerp` 直通道颜色插值工具（`include/mooncake_ui/render/types.h`）**：
   * 新增 `static constexpr Color Lerp(Color from, Color to, float t);`，统一提供直通道 `r/g/b/a` 四舍五入插值与 `[0, 1]` / 非有限值安全钳制语义。
5. **API 参考、Skill 经验同步与全量回归单测**：
   * 在 `tests/unit/test_raster_quality.cc`、`tests/unit/test_kit.cc` 补全全部专项回归与差分验证单测（并确保 `MCUI_RENDER_EFFECTS=ON` 与 `ALL ON` 组合下同样通过）。
   * 更新 `docs/api/render-core.md`、`docs/api/kit.md`，执行 `python3 tools/sync_skill_refs.py` 同步至 `skills/mooncake-ui/references/api/` 并确认 `--check` 零漂移。
   * 在 `skills/mooncake-ui/references/rendering-tricks.md` 与 `skills/mooncake-ui/references/performance-and-caching.md` 沉淀 3 条去敏后的通用工程法则（少图元直绘 vs 旋转透明贴图权衡、短圆弧脏区边界收益、关闭面板内置 PSRAM FB 改走双内部 DMA SRAM 条带排查要点），**严禁写入任何 C152 私有板级驱动或项目路径细节**。

### 1.2 明确非目标（Non-Goals — 严格防污染红线）

* **严禁引入任何板级硬件驱动或引脚常量**：不引入 `Panel_CO5300`、GPIO TE、扫描线配置、CST820、`M5PM1`/`M5IOE1` 等宿主板级代码。
* **严禁新增像素格式或降画质快路径**：不引入 `RGB565A8`，不引入锯齿化快速旋转或牺牲抗锯齿的开关。
* **严禁修改 `BitmapFont` ABI（不引入稀疏字偶距表）**。
* **本 Spec 不实现离线彩色 `SurfaceView` 烘焙脚本**（`tools/asset_baker/bake_image.py` 留待后续独立通用工具切片，不照搬下游 PAM-only 脚本）。
* **严禁改动 `examples/gallery/`**（保持 Spec 33 验收基线不变，可复用 `Color::Lerp` 留待后续自然重构，本 Spec 聚焦库本体、单测与文档/Skill）。

---

## 2. 目录与文件清单

| 文件路径 | 操作 | 职责说明 |
| :--- | :--- | :--- |
| `include/mooncake_ui/render/types.h` | 修改 | 新增 `Color::Lerp(Color from, Color to, float t)` |
| `src/render/canvas.cc` | 修改 | `Canvas::Arc` 部分圆弧精确扇区包围盒计算 |
| `src/render/software_rasterizer.cc` | 修改 | `SampleBilinear<FlatArgb>` 四邻点同色快路径 + `ClipAffineSamples` 宽行单调扫描线裁剪 |
| `include/mooncake_ui/kit/number_flow.h` | 修改 | `NumberFlowProps` 新增 `bool roll_crossfade = true;` |
| `src/kit/number_flow.cc` | 修改 | 按 `props_.roll_crossfade` 控制已有字位滚动透明度 |
| `tests/unit/test_raster_quality.cc` | 修改 | 新增 `PartialArcBoundsContainAntialiasing`、`AffineWideRowsMatchNarrowReference`、`ArgbFlatBilinearMatchesReference`、`ColorLerpClampsAndRounds` |
| `tests/unit/test_kit.cc` | 修改 | 新增 `NumberFlowRollCrossfadeCanBeDisabled` |
| `docs/api/render-core.md` | 修改 | 补充 `Color::Lerp` 与 `Canvas::Arc` 紧边界说明 |
| `docs/api/kit.md` | 修改 | 补充 `NumberFlowProps::roll_crossfade` |
| `skills/mooncake-ui/references/api/*.md` | 同步生成 | 通过 `python3 tools/sync_skill_refs.py` 自动同步 |
| `skills/mooncake-ui/references/rendering-tricks.md` | 修改 | 补充通用工程经验（图元直绘 vs 旋转贴图、短弧脏区） |
| `skills/mooncake-ui/references/performance-and-caching.md` | 修改 | 补充通用排查要点（关闭面板内置 PSRAM FB 改走双内部 DMA SRAM 条带） |

---

## 3. 公开 API、数据结构与核心不变量

### 3.1 `Color::Lerp` 契约（`include/mooncake_ui/render/types.h`）

```cpp
struct Color {
  // ... 既有成员与方法保持完全不变
  static constexpr Color Lerp(Color from, Color to, float t) {
    const float clamped = !(t > 0.0f) ? 0.0f : (t >= 1.0f ? 1.0f : t);
    const auto mix = [clamped](uint8_t a, uint8_t b) {
      const float value = static_cast<float>(a) + (static_cast<float>(b) - a) * clamped;
      return static_cast<uint8_t>(value + 0.5f);
    };
    return {mix(from.r, to.r), mix(from.g, to.g), mix(from.b, to.b), mix(from.a, to.a)};
  }
};
```

* **不变量**：
  * 直通道（non-premultiplied）逐通道 `r/g/b/a` 插值并按 `+ 0.5f` 四舍五入（例如 `Color::Lerp(0x3a3a3a, 0x53bd65, 0.5f)` 恒得 `0x477c50`）。
  * `t <= 0.0f` 或 `NaN` 返回 `from`；`t >= 1.0f` 或 `+inf` 返回 `to`。
  * 纯 `constexpr`，零堆分配、零运行时 `<cmath>` 依赖。

### 3.2 `Canvas::Arc` 短圆弧包围盒契约（`src/render/canvas.cc`）

* 当 `std::abs(int{end_deg_10} - start_deg_10) < 3600` 时：
  * 角度规范化必须与 `SoftwareRasterizer::DrawArc` 完全一致：`start = (start_deg_10 % 3600 + 3600) % 3600`，`sweep = (delta % 3600 + 3600) % 3600`，`end = start + sweep`。
  * 采样点覆盖 `start`、`end` 及开区间 `(start, end)` 内所有 90° 象限角（`900` 倍数），结合 `outer = radius + thickness * 0.5f + 0.5f` 与 `inner = std::max(0.0f, radius - thickness * 0.5f - 0.5f)` 推导扇区极值，外扩 `kPad = 2.0f` 抗锯齿余量后与整圆 `bounds` 求交；仅在交集非空时替换 `bounds`。
  * **像素保真不变量**：适用于 `Canvas::Arc` 原生记录的 `BlendMode::kSrcOver` 命令（含 `AlphaMaskDesc` 与 `IMaskSpanProvider`）——在 `kRgb565`、`kRgb565Swapped` 及平铺/整帧模式下，使用收紧 `bounds` 渲染的结果必须与使用全屏无界 `bounds` 渲染的结果 **逐像素 bit-exact 一致**。若调用方通过 `DisplayList::MutableData()` 手动将已记录命令改写为清除型混合模式（`kSrc`、`kDstIn`、`kSrcIn`）并配合 `AlphaMaskDesc` 使用，则 `DrawCmd::bounds` 即为该命令的清除范围，调用方须自行同步维护目标 `bounds`（与 `Canvas::Line` 等既有几何命令边界语义一致）。

### 3.3 `SoftwareRasterizer` 仿射贴图快路径契约（`src/render/software_rasterizer.cc`）

* **两条快路径协同**：
  * `DrawBlitSurface` 对整数平移继续走 `DrawTranslatedSurface`；对非整数平移且可逆的仿射变换，按 `blit.sample_mode == SampleMode::kBilinear && src.format == PixelFormat::kArgb8888` 分派 `DrawTransformedSurface<true>` 或 `DrawTransformedSurface<false>`。
  * `SampleBilinear<true>` 读取 4 个打包预乘 `uint32_t`（越界返回 `0`），当 `p00 == p10 && p00 == p01 && p00 == p11` 时直接返回 `PremulPixel::FromPacked(p00)`；否则调用原 `InterpolateTexels`。
  * `DrawTransformedSurface` 内当 `clip_samples && last - first >= 32` 时，对 `inverse.TransformPoint({x + 0.5f, y + 0.5f})` 的 X/Y 源界执行单调二分裁剪 `ClipAffineSamples`；其中 `clip_samples` 要求 `inverse.a != 0.0f && inverse.b != 0.0f` 且在开启 `MCUI_RENDER_EFFECTS` 时满足 `clamp || !BlendsZeroCoverage(cmd.blend_mode)`。
* **像素保真与零堆不变量**：
  * 必须覆盖 `kRgb565`、`kRgb565Swapped`、`kArgb8888`、`kAlpha8`（含非整数平移、旋转、翻转、剪切、透明/钳制边界、透明/混合透明度及 Effects `kDstIn`/`kSrcIn`），与原逐像素路径 **bit-exact 一致**。
  * 不引入任何动态内存分配，保持 `libmcui_render.a` 零隐式堆分配符号红线。

### 3.4 `NumberFlowProps::roll_crossfade` 契约（`include/mooncake_ui/kit/number_flow.h`、`src/kit/number_flow.cc`）

* `NumberFlowProps` 尾部新增 `bool roll_crossfade = true;`。
* 当 `roll_crossfade == true` 时，保持既有淡化系数（离开字形 `1.0f - fraction * 0.65f`，进入字形 `0.35f + fraction * 0.65f`）；当 `roll_crossfade == false` 时，两枚滚动字形系数均为 `1.0f`（保留槽位自身 `slot.opacity` 与配置颜色 alpha），位数增减的进出场淡入淡出逻辑不变。

---

## 4. 边界条件与错误处理

1. **角度与浮点边界**：`Canvas::Arc` 需安全处理 `start_deg_10 == end_deg_10`（零扫角）、负角（如 `-200..200`）、`end_deg_10 < start_deg_10`（跨 0° 逆向扫角如 `1800..0`、`3550..85`）、`radius == 0`、`thickness == 1`、圆心在视口外等情况，绝不产生空交集漏画或整型溢出。
2. **非有限坐标与极端矩阵**：`ClipAffineSamples` 在 `!std::isfinite(left) || !std::isfinite(right)` 时安全跳过裁剪回退原循环；`Color::Lerp` 对 `NaN` / `±inf` 无未定义行为。
3. **注释红线（`AGENTS.md` §3.1）**：`include/`、`src/`、`tests/` 严守极简不变量注释规则（仅允许 1–2 句可验证的数学/几何不变量说明，严禁废话注释与 TODO）。

---

## 5. 可执行验收标准（Acceptance Criteria）

Implementer 交付 `[HANDOFF]` 前必须实测以下全部检查并贴出真实输出：

1. **默认 Headless 全量构建与单测（ALL OFF 扩展）**：
   ```sh
   cmake --preset headless
   cmake --build --preset headless --clean-first
   ctest --preset headless --output-on-failure
   ```
   必须零编译警告，14/14 全部通过。
2. **开启 Effects + Vector + TTF 组合回归（验证 Effects 混合模式守卫与全套单测）**：
   ```sh
   cmake -S . -B build/headless-ext -DCMAKE_BUILD_TYPE=Release -DMCUI_BUILD_HEADLESS=ON -DBUILD_TESTING=ON \
     -DMCUI_RENDER_VECTOR=ON -DMCUI_RENDER_EFFECTS=ON -DMCUI_RENDER_TTF=ON
   cmake --build build/headless-ext --clean-first
   ctest --test-dir build/headless-ext --output-on-failure
   rm -rf build/headless-ext
   ```
   必须零编译警告，全部测试通过（包含 `test_raster_quality` 中 Effects `kDstIn`/`kSrcIn` 分支、`test_vector`、`test_effects`、`test_ttf`、`test_kit`）。
3. **WASM 预设零回归构建**：
   ```sh
   source .tools/emsdk/emsdk_env.sh
   cmake --preset wasm
   cmake --build --preset wasm --clean-first
   ```
   必须零警告编出 `build/wasm/` 全部产物。
4. **API 文档与 Skill 同步校验 + 红线核查**：
   ```sh
   python3 tools/sync_skill_refs.py --check
   ```
   必须输出 `OK: 7 API reference files in sync.`；且确认：
   * `git diff --name-only` 仅包含 §2 白名单文件（未触碰 `examples/` 或 `backends/`）；
   * `skills/mooncake-ui/references/` 中无任何 C152 私有板级硬件或项目路径污染；
   * `include/`、`src/`、`tests/` 符合 `AGENTS.md` §3.1 极简不变量注释红线；
   * `nm` 检查 `build/headless/libmcui_render.a` 无新增隐式堆分配符号（`malloc`/`calloc`/`realloc`/`free`/`operator new`）。

---

## 6. 变更日志（Changelog）

* **2026-11-26（Accepted / Architect）**：完成阶段性终审（Headless 14/14、VECTOR+EFFECTS+TTF 扩展组合 17/17、WASM 零回归、`sync_skill_refs.py --check` 零漂移、`libmcui_render.a` 零隐式堆符号、Skill 去敏核查通过），标记 `Accepted` 并归档至 `docs/specs/archive/`。
* **2026-11-26**：初版冻结为 `Ready`（Architect）。经防污染审查后，吸收 C152 实机验证的高价值无损能力（短圆弧精确包围盒、`ARGB8888` 同色双线性快路径、仿射宽行扫描线裁剪、`NumberFlowProps::roll_crossfade`、`Color::Lerp`）及去敏后的 Skill 工程法则；明确拒绝板级驱动、`RGB565A8`、降画质开关与 `BitmapFont` 字偶距扩张。
* **2026-11-26（Blocker 裁决 #1，Sub-Architect）**：采纳方案 1 修订 §3.2——明确 `Canvas::Arc` 收紧 `bounds` 与全屏参考的 bit-exact 像素保真契约限定于 `Canvas::Arc` 原生记录的 `BlendMode::kSrcOver` 命令；若调用方通过 `DisplayList::MutableData()` 改用清除型混合（`kSrc`/`kDstIn`/`kSrcIn`）并启用 `AlphaMaskDesc`，须同步维护 `DrawCmd::bounds` 作为清除范围（不扩张 `DrawCmd` 字段或白名单）。
* **2026-11-26（预检通过，Sub-Architect）**：`codex 6.2 sol` 交付 `[HANDOFF]` 后完成全量代码 diff 审查、headless（14/14 零警告）、headless-ext（VECTOR+EFFECTS+TTF，17/17 零警告）、wasm（零警告）、`sync_skill_refs.py --check`（7/7 同步）、`nm` 零隐式堆符号与白名单/注释/Skill 零污染复核，状态更新为 `In Review`，移交主 Architect 终审。
