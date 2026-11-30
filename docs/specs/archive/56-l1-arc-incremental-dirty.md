# Spec 56: L1 `DirtyTracker` 同几何 `kArc` 扫角增量脏区优化

* **Spec 编号**：`56-l1-arc-incremental-dirty`
* **状态**：`Accepted`
* **所属阶段**：v1.13 — L1 Dirty Tracking Optimization
* **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `docs/L1_ARCHITECTURE.md`
  4. `docs/specs/archive/55-l1-arc-fastpath.md`（Spec 55 `DrawArc` 比特精确不变量与 `kArc` 性能基线）
  5. `src/render/dirty_tracker.cc`
  6. `src/render/canvas.cc`（重点 `Canvas::Arc` 的象限极值扇区包围盒计算）
  7. `tests/unit/test_dirty_tracker.cc`
  8. 本 Spec（`docs/specs/56-l1-arc-incremental-dirty.md`）
* **依赖的已验收 Spec**：Spec 48（`l1_benchmark`）、Spec 49（`headless` 宿主与 `--verify-pixels`）、Spec 54（`l3_meters`）、Spec 55（`DrawArc` 实心段与射线裁剪快路径）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 背景与根因
Spec 55 将 `l3_meters` 在 C152 上的纯光栅耗时压低近 5× 后，真机与无头日志中仍存在明显的**重绘面积放大**：
* 在 `l3_meters` 第 1 页半圆与第 3 页三层同心圆的稳态弹簧动画阶段，进度弧每帧仅 `end_deg_10` 变化数度，但 `DirtyTracker::AddChanges` 检测到 `!DrawCmdContentEquals(old, cmd)` 且 `cmd.dirty_hint.Empty()` 后，直接将 `DirtyBounds(old)` 与 `DirtyBounds(cmd)`（整个外环包围盒：C152 约 `4.3–5.6 万 px`、Tab5 约 `9.0–11.8 万 px`）全部标脏。
* 这导致 `Compositor` 每帧被迫清空整块外环区域、重绘全部 3 条未变化的背景轨道与 3 条完整前景弧，并向屏幕传输整块矩形区域（同时拖高 CPU 回放像素数与显示总线 `present_us`）。

### 1.2 本阶段范围
1. **`DirtyTracker` 同几何 `kArc` 扫角增量脏区计算（`src/render/dirty_tracker.cc`）**：
   * 在 `AddChanges` 中，当 `old` 与 `cmd` 均为 `CmdType::kArc`、内容发生变化、`cmd.dirty_hint.Empty()`、且除 `(start_deg_10, end_deg_10)` 外的全部绘制状态与圆弧几何完全一致时，计算两帧圆弧之间实际发生像素变化的**最小增量扇区包围盒**，替代全圆包围盒标脏；
   * 覆盖四类扫角变化情形：
     * **起点不变、仅扫角增减**（进度弧主场景，如 `l3_meters` / `ProgressArc`）：仅标脏增量扫角扇区 `[start + min(old_sweep, new_sweep), start + max(old_sweep, new_sweep)]` +（当 `min_sweep > 0` 时）起点射线处极窄径向段（防止 `middle_angle` 的 1-ULP binary32 舍入在静止起点抗锯齿边上产生 ±1 LSB 像素差异）；
     * **起止角同向小步平移**（如旋转加载环）：仅标脏起点变化扇区与终点变化扇区；
     * **整圆与非整圆切换**（`full` ↔ `!full`，缺口 `< 180°`）：仅标脏缺口扇区（其起止端点同时覆盖两端切边抗锯齿邻域）；
     * **双整圆等价**（`old_full && new_full` 且其余参数完全一致）：`DrawArc` 忽略 `start_deg_10`/`end_deg_10`，产生 0 像素变化，无需标脏；
   * 任意不满足安全前提的情形（颜色/透明度/裁切/图层/混合模式/抖动/蒙版/几何变化、手动窄化 `bounds`、大跨度 `>= 180°` 变化、非法半径/线宽或坐标防溢出边界），一律无条件回退原有 `DirtyBounds(old)` + `DirtyBounds(cmd)` 全包围盒标脏。
2. **单元与逐像素差分回归测试（`tests/unit/test_dirty_tracker.cc`）**：
   * 新增单元测试同时验证：
     * **面积收敛**：典型大半径圆弧小步推进/回退/旋转/整圆切换场景，脏区总面积显著小于全包围盒（远小于 `DirtyBounds(old) ∪ DirtyBounds(cmd)`）；
     * **逐像素零偏差（核心安全门禁）**：用 `SoftwareRasterizer` 先整帧渲染 `prev`，再仅按 `DirtyTracker::Compute` 返回的 `DirtyResult.rects` 局部重清并重绘 `curr`，与全帧直接重绘 `curr` 的帧缓冲逐字节 `memcmp == 0`（覆盖 `Canvas::Arc` 典型进度弧确认命中增量而非误回退、进度增减、起点 1-ULP 边界、跨 0°/90°/180°/270° 象限、旋转环、`full ↔ !full`、`sweep == 0`、实心盘 `radius <= half_thickness`、半透明、`kRgb565` / `kRgb565Swapped`、局部 `clip`、极端 `±32760` 坐标、手动裁窄 `bounds` 安全回退，以及带全零 `Alpha8` 掩码 + `kSrc`（及 `MCUI_RENDER_EFFECTS` 下 `kDstIn`/`kSrcIn`）且有效 `bounds` 变化的双整圆/部分弧安全回退）。

### 1.3 明确非目标（Non-Goals）
* **不修改** `include/` 下任何公开头文件与 API 签名。
* **不修改** `src/render/software_rasterizer.cc`、`src/render/canvas.cc`、`CMakeLists.txt`、`backends/`、`examples/` 或其他源码文件。
* **不引入** 有损脏区近似：增量脏区回放结果必须与全帧重绘 **100% 逐字节比特精确一致**。
* **不引入** 堆分配、大栈数组或跨层依赖。

---

## 2. 目录与文件清单（精确白名单）

仅允许修改以下 2 个文件（严禁修改或新增白名单外文件）：

| 路径 | 操作 | 变更摘要 |
| :--- | :--- | :--- |
| `src/render/dirty_tracker.cc` | 修改 | 在 `AddChanges` 中新增同几何 `kArc` 扫角增量扇区脏区计算与安全回退守卫 |
| `tests/unit/test_dirty_tracker.cc` | 修改 | 新增 `kArc` 增量脏区面积收敛、边界安全回退及增量回放 vs 全帧渲染逐字节一致性单测 |

---

## 3. 公开 API、数据结构与核心不变量

本 Spec 不新增或修改任何公开 API 或数据结构。所有逻辑封装在 `src/render/dirty_tracker.cc` 匿名命名空间与 `AddChanges` 内。

### 3.1 触发前置条件（任一不满足即回退全包围盒）
仅当以下全部条件同时满足时，才尝试 `kArc` 增量脏区路径（否则走原有 `dirty_hint` 或 `DirtyBounds(old) + DirtyBounds(cmd)` 逻辑）：
1. `cmd.dirty_hint.Empty()`（保留调用方显式 `dirty_hint` 的既有优先级）；
2. `old.type == CmdType::kArc && cmd.type == CmdType::kArc`；
3. 非角度绘制状态完全相同：
   * `old.z_layer == cmd.z_layer`
   * `old.clip == cmd.clip`
   * `old.color == cmd.color`
   * `old.opaque == cmd.opaque`
   * `old.content_version == cmd.content_version`
   * `old.blend_mode == cmd.blend_mode`
   * `old.dither == cmd.dither`
   * `old.alpha_mask_hash == cmd.alpha_mask_hash`
   * `(old.alpha_mask != nullptr) == (cmd.alpha_mask != nullptr)`
4. 圆弧几何合法且一致：
   * `old.payload.arc.center == cmd.payload.arc.center`
   * `old.payload.arc.radius == cmd.payload.arc.radius`
   * `old.payload.arc.thickness == cmd.payload.arc.thickness`
   * `old.payload.arc.radius >= 0 && old.payload.arc.thickness > 0`
5. **零掩码清零（`ClearZeroMask`）安全守卫**：
   * 设 `visible_old = DirtyBounds(old)`、`visible_new = DirtyBounds(cmd)`，`union_visible = visible_old.Union(visible_new)`；
   * 当 `cmd.alpha_mask != nullptr` 且 `cmd.blend_mode` 会触发 `SoftwareRasterizer` 的 `ClearZeroMask()`（即 `cmd.blend_mode == BlendMode::kSrc`，以及 `MCUI_RENDER_EFFECTS` 启用时的 `BlendMode::kDstIn`、`BlendMode::kSrcIn`）时，`ClearZeroMask()` 会在整块 `bounds ∩ clip` 内清零掩码为 0 的背景像素（含圆弧外区域）。此时**仅当 `visible_old == visible_new`** 才允许进入增量脏区路径（包括双整圆 0 脏区）；若 `visible_old != visible_new`，无条件回退至 `DirtyBounds(old) + DirtyBounds(cmd)`。
6. **非手动裁窄 `bounds` 守卫（与 `Canvas::Arc` 径向钳位一致）**：
   * 对任意 `kArc` 命令，定义其在 `int64_t` 坐标系下的**规范覆盖包围盒** `CanonicalArcBounds(cmd, clip)`（与 `Canvas::Arc` 保持一致）：
     * 整数径向包围盒：`leading = int64_t{radius} + (int64_t{thickness} + 1) / 2`、`trailing = int64_t{radius} + int64_t{thickness} / 2 + 1`，即 `radial = [cx - leading, cy - leading, cx + trailing, cy + trailing)`（对任意 `int16_t` 合法参数均为 `DrawArc` 可触及像素的 100% 精确无损超集）；
     * 若为整圆（`full == true`），取 `canonical = radial`；
     * 若为非整圆（`full == false`），按 §3.2 计算未钳位扇区包围盒并与 `radial` 求交（若交集为空则回退 `radial`，与 `Canvas::Arc` 一致），得到 `canonical`；
     * 将 `canonical` 与 `clip`（以 `int64_t` 边界 `[clip.x, clip.y, int64_t{clip.x} + clip.width, int64_t{clip.y} + clip.height)` 表示）求交得到 `canonical_clipped`。
   * 要求 `old.bounds`（以 `int64_t` 边界表示）完全包含 `CanonicalArcBounds(old, old.clip)`，且 `cmd.bounds` 完全包含 `CanonicalArcBounds(cmd, cmd.clip)`（当 `canonical_clipped` 为空时视为满足；对所有 `Canvas::Arc` 生成的命令恒成立；若调用方手动构造了裁窄 `bounds` 的原始 `DrawCmd` 或无法满足该包含关系，守卫自动触发并安全回退至 `DirtyBounds(old) + DirtyBounds(cmd)`，防止漏脏）。

### 3.2 扇区包围盒函数 `ArcSectorBounds` 不变量
对给定合法圆弧 `(center, radius, thickness)`、规范起点 `start_deg_10 ∈ [0, 3600)`、扫角 `sweep_deg_10 ∈ [0, 3600]` 及裁切范围 `clip_rect`：
* `outer = radius + thickness * 0.5f + 0.5f`、`inner = std::max(0.0f, radius - thickness * 0.5f - 0.5f)`、`kPad = 2.0f`（与 `Canvas::Arc` 保持一致；覆盖 `0.5 px` 像素中心偏移 + `0.5 px` 抗锯齿宽度 + Spec 55 证明的 `< 0.12 px` binary32 误差上界，单边留有 `> 0.88 px` 安全余量）。
* 若 `sweep_deg_10 >= 3600`：包围盒为 `[center.x - outer - kPad, center.y - outer - kPad, center.x + outer + kPad, center.y + outer + kPad]`（经 `int64_t` 运算后与 `clip_rect` 求交并安全转 `Rect`）。
* 若 `sweep_deg_10 < 3600`（含 `sweep_deg_10 == 0`，表示单条射线上的径向段）：
  * 采集 `start_deg_10`、`start_deg_10 + sweep_deg_10` 及严格落在开区间 `(start_deg_10, start_deg_10 + sweep_deg_10)` 内的全部象限极值角（`900` 的整数倍），对每个角度取 `inner * (cos, sin)` 与 `outer * (cos, sin)` 扩展 `[min_x, max_x] × [min_y, max_y]`；
  * 使用 `int64_t` 计算 `floor(center.x + min_x - kPad)`、`floor(center.y + min_y - kPad)`、`ceil(center.x + max_x + kPad)`、`ceil(center.y + max_y + kPad)`，与 `clip_rect`（以 `int64_t` 边界表示）求交后再安全转为 `Rect`，彻底杜绝 `±32760` 极端坐标的 `int16_t` 溢出 UB（增量矩形保留 `kPad = 2.0f` 保守余量，并经 `union_visible` 裁切；与 `radial` 径向包围盒求交亦为等价无损操作）。

### 3.3 四类扫角差异的精确增量划分（100% 逐像素无损证明）
按 `DrawArc` 相同规则（用 32 位 `int` 防 `int16_t` 减法溢出）归一化：
* `old_delta = int{old.payload.arc.end_deg_10} - old.payload.arc.start_deg_10`、`old_full = std::abs(old_delta) >= 3600`、`old_start = (old.payload.arc.start_deg_10 % 3600 + 3600) % 3600`、`old_sweep = (old_delta % 3600 + 3600) % 3600`；
* 同理计算 `new_delta`、`new_full`、`new_start`、`new_sweep`。

分类发射（所有输出矩形均与 `union_visible` 求交后送入 `add(...)`）：
1. **双整圆（`old_full && new_full`）**：
   * `DrawArc` 在 `full == true` 时完全不读取 `start_deg_10` / `end_deg_10`，两帧像素 100% 一致，发射 0 个脏区矩形。
2. **整圆 ↔ 非整圆（`old_full != new_full`）**：
   * 取非整圆一侧的 `(p_start, p_sweep)`，缺口扫角 `gap = 3600 - p_sweep`；
   * 若 `gap < 1800`：发射单个矩形 `ArcSectorBounds((p_start + p_sweep) % 3600, gap, union_visible)`（其两端角即 `p_start + p_sweep` 与 `p_start`，经 `kPad = 2.0f` 同时覆盖整圆/缺口过渡区及两端切边抗锯齿邻域）；
   * 否则回退全包围盒。
3. **双非整圆且起点相同（`!old_full && !new_full && old_start == new_start`）**：
   * 若 `old_sweep == new_sweep`：两帧归一化后的 `start` 与 `sweep` 完全一致，`DrawArc` 像素 100% 相同，发射 0 个脏区矩形；
   * 设 `lo = std::min(old_sweep, new_sweep)`、`hi = std::max(old_sweep, new_sweep)`、`span = hi - lo`；
   * 若 `span < 1800`：
     * 发射移动增量扇区：`ArcSectorBounds((old_start + lo) % 3600, span, union_visible)`；
     * 若 `lo > 0`：额外发射静止起点射线窄段 `ArcSectorBounds(old_start, 0, union_visible)`（典型面积仅 ~120 px，用于覆盖因 `half_sweep` 变化导致 `middle_angle` 在 binary32 中产生 1–2 ULP 变化、进而可能翻转静止起点抗锯齿边上个别像素 ±1 LSB 的极小概率情况；当 `lo == 0` 时起点已包含在移动增量扇区内，无需重复发射）；
   * 否则回退全包围盒。
4. **双非整圆且起点不同（`!old_full && !new_full && old_start != new_start`）**：
   * 仅当 `old_sweep > 0 && new_sweep > 0` 时计算最短有符号角差 `d_start = SignedAngleDelta(old_start, new_start)`、`d_end = SignedAngleDelta((old_start + old_sweep) % 3600, (new_start + new_sweep) % 3600)`（均归一化到 `[-1800, 1800)`）；
   * 仅当满足同伦保序关系 `old_sweep + d_end - d_start == new_sweep`（将旧弧展开为实轴区间 `[s, e] = [old_start, old_start + old_sweep]`、新弧取 `[s + d_start, e + d_end]`，该等式保证新区间长度恰为 `new_sweep ∈ (0, 3600)`；沿两端点线性移动时区间长度恒介于两正扫角之间、未发生退化或补弧翻转，因而任意角域归属发生变化的角度必被某一端点扫过；投影回圆周后两端点移动扇区之并必覆盖两弧角域对称差与全部切边抗锯齿邻域，无需假定两弧内部相交）且 `std::abs(d_start) + std::abs(d_end) < 1800` 时：
     * 发射起点变化扇区：`ArcSectorBounds(d_start >= 0 ? old_start : new_start, std::abs(d_start), union_visible)`；
     * 发射终点变化扇区：`ArcSectorBounds(d_end >= 0 ? (old_start + old_sweep) % 3600 : (new_start + new_sweep) % 3600, std::abs(d_end), union_visible)`；
   * 否则回退全包围盒。

**数学无损结论**：
* **零脏区等价分支**（第 1 类双整圆，以及第 3 类归一化 `old_start == new_start && old_sweep == new_sweep` 的双非整圆）：两帧进入 `DrawArc` 的全部有效输入（双整圆仅用相同径向参数；双非整圆使用完全相同的归一化 `start`/`sweep` 与径向参数，从而产生逐位一致的 `middle_angle`/`half_sweep` 与角向/径向覆盖度），且满足 §3.1 零掩码清零守卫，因此所有像素两帧最终输出 100% 逐字节相同，发射 0 个脏区矩形无损。
* **非零变化扇区发射分支**（第 2 类、第 3 类 `old_sweep != new_sweep`、第 4 类）：结合 Spec 55 §3.3 的 binary32 角距误差上界（`0.110 px < 0.15 px`），凡位于上述发射矩形之外的任意像素，在 `old` 与 `cmd` 两帧中要么同在扇区外（覆盖度均为 `0`），要么同在两帧的严格扇区内（覆盖度均仅由相同的 `radial_distance` 决定，与 `middle_angle`/`half_sweep` 无关），且 `ClearZeroMask` 行为一致。因此增量脏区回放与全帧渲染在所有像素格式与混合模式下均 **100% 逐字节等价**。

---

## 4. 边界条件与错误处理

* 严格遵守 `AGENTS.md` §3.1 极简不变量注释规则（`src/` 与 `tests/` 默认不写注释）。
* 严格保持 C++20、`-fno-exceptions -fno-rtti`、`-Wall -Wextra` 零警告。
* 严格保持 L1 热路径零隐式堆分配（`libmcui_render.a` 无新增堆分配符号），无大栈数组。
* 必须安全处理：`int16_t` 极值角度（如 `-32768` / `32767`，防 `end - start` 16 位溢出）、`radius == 0`、`thickness == 1`、`radius <= half_thickness`（实心盘无内孔）、`sweep == 0`、`old_start == new_start` 但 `end_deg_10` 跨 3600 整圈等效、`center` 在 `±32760` 极限坐标、`MCUI_RENDER_EFFECTS` 下 `CustomPass` 读半径传播（自动复用 `add(...)` 后接 `PropagatePassChanges`）。

---

## 5. 可执行验收标准（Acceptance Criteria）

1. **核心库全量单测零警告全绿**：
   * `cmake --preset headless && cmake --build --preset headless --clean-first && ctest --preset headless --output-on-failure` 零警告通过，13/13 全绿（包含 `tests/unit/test_dirty_tracker.cc` 新增的 `kArc` 增量面积收敛、边界安全回退及增量回放 vs 全帧渲染逐字节 `memcmp == 0` 单测）。
   * 额外验证 `-DMCUI_RENDER_EFFECTS=ON` 下 `test_dirty_tracker` 编译零警告并通过。
2. **Headless 像素一致性门禁全通过（`l1_benchmark` 与 `l3_meters`）**：
   * `l1_benchmark`（`320×240` 与 `468×466`，`--frames 670 --verify-pixels`）：`pixel_mismatches=0`、`PIXEL_VERIFY: PASS`、`RESULT: PASS`。
   * `l3_meters`（`468×466 --round` 与 `720×1280`，`--verify-pixels` 完整跑完 5 页）：`pixel_mismatches=0`、`PIXEL_VERIFY: PASS`、`RESULT: PASS`；并在 `[HANDOFF]` 中报告优化前后同配置下第 1 页半圆与第 3 页三环的 **`dirty_px`（或脏区占比）与渲染耗时对比**（预期稳态动画帧的 `dirty_px` 显著下降）。
3. **零隐式堆、白名单与规范自检**：
   * 核查 `nm -u build/headless/libmcui_render.a`：`malloc`/`calloc`/`realloc`/`free`/`operator new` 全部为 `0`，无新增 `operator delete` 引用；
   * `git diff --name-only` 仅包含 §2 白名单内 2 个源码文件（允许 Architect 维护的未提交本 Spec `docs/specs/56-l1-arc-incremental-dirty.md` 存在，Implementer 不得修改本 Spec），`git diff --check` 通过，非 `examples/` 符合极简不变量注释规则；**不执行 `git commit`**。

---

## 6. 变更日志（Changelog）

* **2026-11-29（Architect 起草并冻结 `Ready`）**：基于 Spec 54/55 双板实机与无头日志，冻结 `DirtyTracker` 同几何 `kArc` 扫角增量扇区脏区方案（含静止起点射线 1-ULP 防护、手动窄化 `bounds` 安全回退与全合法坐标 `int64_t` 防溢出约束）。
* **2026-11-29（Architect 裁决 Blocker #1 并修订 §1.2/§3.1/§3.2）**：
  1. 修正 §3.1 非手动裁窄 `bounds` 守卫：改为按 `Canvas::Arc` 一致的 `int64_t` 整数径向边界（`leading`/`trailing`）+ 扇区钳位 + `clip` 求交计算 `CanonicalArcBounds`，解决未钳位 `kPad = 2.0f` 导致正常 `Canvas::Arc` 命令误回退的问题；增量矩形保留 §3.2 的 `kPad = 2.0f` 保守余量。
  2. 新增 §3.1 零掩码清零（`ClearZeroMask`）安全守卫：当 `alpha_mask != nullptr` 且 `blend_mode` 为 `kSrc`（及 `MCUI_RENDER_EFFECTS` 下的 `kDstIn`/`kSrcIn`）且 `DirtyBounds(old) != DirtyBounds(cmd)` 时无条件回退全包围盒，堵住双整圆或部分弧因 `bounds` 变化导致 `ClearZeroMask()` 漏清背景的逐像素反例；两类反例同步写入 §1.2 回归单测要求。
* **2026-11-30（Architect 裁决 Blocker #2 并修订 §3.3 数学证明措辞）**：采纳方案 1，将 §3.3 节末无损证明拆分为「零脏区等价分支」（双整圆径向一致；归一化 `start`/`sweep` 相同的双非整圆角向与径向输入完全一致，保留角向抗锯齿切边等价覆盖度）与「非零变化扇区发射分支」（发射矩形外像素同在扇区外或同在严格扇区内），消除原全称证明措辞对 `sweep == 0` 等价弧切边像素的表述漏洞（无需改动业务源码）。
* **2026-11-30（Architect 裁决 Blocker #3 并修订 §3.3 第 4 类同伦证明措辞）**：采纳方案 1，修正 §3.3 第 4 类「共享同一内部」的不准确表述，改为实轴展开区间 `[s, e] → [s + d_start, e + d_end]` 的同伦端点扫过证明（保序等式保证区间长度恒在两正扫角之间，投影回圆周后两端点移动扇区之并必覆盖两弧角域对称差，无需两弧内部相交；算法与业务源码无需改动）。
* **2026-11-30（Architect 最终验收 `Accepted` 并归档）**：独立复验源码 diff、headless 零警告构建与 13/13 单测、`l3_meters`（`468×466 --round` 与 `720×1280`，1313 帧 `--verify-pixels` 均 `pixel_mismatches=0`）与 `nm -u` 零新增堆符号全部通过；`l3_meters` 稳态 `dirty_px` 下降 `95.9%–97.1%`；归档至 `docs/specs/archive/56-l1-arc-incremental-dirty.md`。
