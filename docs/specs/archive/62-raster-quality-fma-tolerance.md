# Spec 62: 圆角矩形参考比对的 FMA 容差（GCC 下 `test_raster_quality` 修复）

* **Spec 编号**：`62-raster-quality-fma-tolerance`
* **状态**：`Accepted`
* **所属阶段**：v0.1.x — Engineering Hardening & Release Gates
* **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `tests/unit/test_raster_quality.cc`（`RasterMatchesReference`、`RoundRectScanlinesMatchReference`、`Rgb565Channels`，以及第 1267 行附近已有的 `<= 1` 容差先例）
  4. `docs/L1_ARCHITECTURE.md` §3.3（第 101 行 `DrawRoundRect` 实心区间与"bit-for-bit"表述）
  5. 本 Spec（`docs/specs/62-raster-quality-fma-tolerance.md`）
* **依赖的已验收 Spec**：Spec 51（RGB565 alpha 与 RoundRect 快路径）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 根因（Architect 已实测）
* 环境：Linux ARM64，GCC 13.3，`headless` 预设。
* GCC 默认 `-ffp-contract=fast`，会把 `a*b+c` 合并成 FMA 指令；Apple Clang 默认不做这种合并。整个构建加上 `-ffp-contract=off` 后测试通过；只在库或只在测试一侧关闭都不能通过，因为库实现与测试参考实现各自独立计算 SDF。
* 整个测试套件里，只有 `RoundRectScanlinesMatchReference` 的一个极端用例不一致：`view {-16416,-32768,65,17}`、`bounds {-32768,-32768,32767,32766}`、`radius 16383`、`kRgb565`。非平铺模式下，`(12,0)` 与 `(50,0)` 两个圆角边缘像素的 **R 通道差 1**（`0xddea` 与 `0xd5ea`，R5 为 27 与 26）。在 ±32768 量级的坐标下，`float` 中间值的一次舍入差异就足以让 SDF 覆盖率跳一级。
* ESP32-S3（xtensa，`madd.s`）与 ESP32-P4（riscv，`fmadd.s`）的 GCC 默认也会生成 FMA，因此真机像素与 macOS 模拟器之间本来就可能存在这 1 LSB 的差异。
* **Owner 裁决**：采用测试容差方案，不修改库的编译选项（保留 MCU 上 FMA 带来的性能）。

### 1.2 本阶段范围
1. **`tests/unit/test_raster_quality.cc`**：
   * `RasterMatchesReference` 新增一个默认值为 `0` 的参数 `int channel_tolerance`。为 `0` 时保持现有的 `memcmp` 逐字节比较，行为完全不变；大于 `0` 时，对 `kRgb565` / `kRgb565Swapped` 逐像素解码成 R5/G6/B5（`kRgb565Swapped` 需要先交换字节）后逐通道比较，要求每个通道 `|actual - expected| <= channel_tolerance`。对其他格式传入非零容差时，测试直接判失败（`CHECK(false)`）。
   * `RoundRectScanlinesMatchReference` 的 `Case` 新增字段 `int channel_tolerance = 0`。**只有** §1.1 中的极端用例设为 `1`，其余用例保持 `0`（逐字节）。
   * 其他所有调用方（Arc、Line 等）不改动，继续逐字节比较。
2. **`docs/L1_ARCHITECTURE.md`**（Architect 维护，Implementer 不改）：在 §3.3 第 101 行之后补一句跨编译器说明。

### 1.3 明确非目标（Non-Goals）
* **不修改** `include/`、`src/`、`backends/`、`CMakeLists.txt`、`CMakePresets.json`、`idf_component.yml`、`library.json`、`tools/`。
* **不放宽**其他任何测试的逐字节比较。
* **不引入** `-ffp-contract` 等编译选项。

---

## 2. 目录与文件清单（精确白名单）

| 路径 | 操作 | 变更摘要 |
| :--- | :--- | :--- |
| `tests/unit/test_raster_quality.cc` | 修改 | 可选通道容差参数；仅极端 RoundRect 用例设为 ±1 |
| `docs/L1_ARCHITECTURE.md` | Architect 修改 | 跨编译器 1 LSB 说明（Implementer 不得改动） |

---

## 3. 核心不变量

* 对现有每个调用点，`channel_tolerance == 0` 时的判定结果与改动前逐字节一致。
* 容差只作用于 RGB565 的单个通道，不允许整像素差值或跨通道累加。
* 极端用例在平铺与非平铺两种模式、两种字节序下都以 ±1 容差比较。

---

## 4. 边界条件

* 遵守 `AGENTS.md` §3.1：`tests/` 中不写废话注释。允许为 FMA 容差写 1 句不变量说明，例如"GCC/xtensa/riscv 的 FMA 收缩会在 ±32768 坐标附近让 SDF 覆盖率偏差 1 级"。
* `headless` 与 `headless-all` 下零警告。

---

## 5. 可执行验收标准（Acceptance Criteria）

1. macOS / Apple Clang：`PYTHONDONTWRITEBYTECODE=1 python3 -B tools/check_gates.py` 输出 `5/5 PASS`。
2. Linux GCC（Docker 容器，使用 `./tools/dev_shell.sh`）：配置并构建 `headless-all` 到 `build/gcc-headless-all`（例如 `cmake --preset headless-all -B build/gcc-headless-all`）后，`ctest --test-dir build/gcc-headless-all` 通过 **17/17**；同一容器内的 `headless` 预设通过 **13/13**。
3. 负向验证（不提交）：在 Apple Clang 下临时把极端用例的容差改回 `0`，测试仍然通过（说明 Clang 下逐字节一致）；在 GCC 下临时改回 `0`，测试失败（说明容差确实是必需的）。两次验证完成后都要恢复。
4. `git diff --name-only` 仅包含 `tests/unit/test_raster_quality.cc`（另允许 Architect 未提交的 `docs/` 改动存在）；`git diff --check` 通过；**不执行 `git commit`**。

---

## 6. 变更日志（Changelog）

* **2026-12-01（Architect 起草并冻结 `Ready`）**：Spec 60 期间，在 GCC 复核中发现该失败，并确认它在 HEAD 上就存在。Architect 在容器中定位到根因是 FMA 收缩，并只出现在一个极端用例的 2 个像素上。Owner 裁决采用 ±1 测试容差方案。
* **2026-12-01（Architect 最终验收 `Accepted` 并归档）**：复核 diff，确认只有极端用例启用 ±1 通道容差，其余调用点保持 `memcmp` 逐字节比较，行尾填充区域仍逐字节检查。独立复验 Apple Clang 与 Docker ARM64 GCC 13.3 下的 `test_raster_quality` 均通过；Implementer 报告的两种编译器 CTest（13/13、17/17）、零容差负向验证与 `5/5 PASS` 门禁结果一致。归档至 `docs/specs/archive/62-raster-quality-fma-tolerance.md`。
