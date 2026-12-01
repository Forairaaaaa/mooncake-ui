# Spec 57: L1 栈帧隔离与自动化发版门禁（`headless-all` / 栈预算 / 零隐式堆）

* **Spec 编号**：`57-l1-stack-budget-and-release-gates`
* **状态**：`Accepted`
* **所属阶段**：v0.1.x — Engineering Hardening & Release Gates
* **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `docs/L1_ARCHITECTURE.md`
  4. `docs/specs/archive/56-l1-arc-incremental-dirty.md`（Spec 56 `DirtyTracker` 圆弧增量脏区）
  5. `src/render/dirty_tracker.cc`
  6. `CMakePresets.json`
  7. `tests/unit/test_dirty_tracker.cc` 与 `tests/unit/test_kit.cc`
  8. 本 Spec（`docs/specs/57-l1-stack-budget-and-release-gates.md`）
* **依赖的已验收 Spec**：Spec 42（`DirtyTracker` 栈缩减）、Spec 44（`PageBuilder` 按需重复 ID 表）、Spec 56（`kArc` 增量脏区）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 背景与问题根因
C152 UserDemo（ESP32-S3，10 KiB 任务栈）在历次跨版本回归中反复暴露出上游 Host 单测未能提前拦截的三类问题：
1. **函数入口栈帧与栈对象静默膨胀**：v1.10 `DirtyTracker::Compute` 增至 1,296 B、v1.11 `PageBuilder` 增加 1,024 B 局部表、以及 Spec 56 中模板函数 `TryAddArcChanges` 被 GCC/Clang `-O2` 内联进 `DirtyTracker::Compute`，导致无 `kArc` 变化场景也多扣入口栈帧（Xtensa `432 B → 624 B`、`+192 B`；AppleClang arm64 `672 B`）。
2. **ALL-ON 扩展组合与零隐式堆检查缺少一键门禁**：现有 `CMakePresets.json` 仅有 ALL-OFF 的 `headless` 预设；7 扩展全开（`MCUI_RENDER_VECTOR/EFFECTS/TTF/QOI/PNG/JPEG/GIF`）构建与单测、`nm -u` 零隐式堆检查、以及 Python 工具单测全靠人工拼命令执行。
3. **核心对象体积缺少编译期硬上限**：桌面 Host 有 8 MiB 栈，若未来改动误将大数组塞入 `DirtyTracker`、`Compositor`、`Canvas`、`DrawCmd` 或 `PageBuilder`，现有单测不会报警。

### 1.2 本阶段范围
1. **`DirtyTracker::Compute` 圆弧差分路径栈帧隔离（`src/render/dirty_tracker.cc`）**：
   * 将 `TryAddArcChanges` 重构为**非模板**且带 `noinline` 属性（兼容 GCC/Clang：`#if defined(__GNUC__) || defined(__clang__)` 使用 `__attribute__((noinline))`）的内部函数，例如：
     `bool ComputeArcChanges(const DrawCmd& old, const DrawCmd& cmd, const Rect& screen, std::array<Rect, 2>& out, std::size_t& out_count)`；
   * 在 `AddChanges` 仅当 `old.type == CmdType::kArc && cmd.type == CmdType::kArc` 时调用该函数，并将返回的 `0..2` 个矩形传给 `add(...)`；
   * 保持 Spec 56 全部数学语义、守卫条件与逐字节输出 **100% 不变**，消除非 `kArc` 路径在 `DirtyTracker::Compute` 入口栈帧上的临时量驻留。
2. **核心类型 `static_assert(sizeof(...))` 预算门禁（`tests/unit/test_dirty_tracker.cc`、`tests/unit/test_kit.cc`）**：
   * 在 `tests/unit/test_dirty_tracker.cc` 中增加 L1 核心类型的编译期大小硬上限断言（同时兼容 32/64 位与 ALL-OFF / ALL-ON）；
   * 在 `tests/unit/test_kit.cc` 中增加 `PageBuilder` 的编译期大小硬上限断言，防止再次误入百字节级以上栈数组。
3. **`headless-all` 预设与一键发版门禁脚本（`CMakePresets.json`、`tools/check_gates.py`、`tests/unit/test_check_gates.py`）**：
   * 在 `CMakePresets.json` 中新增 `headless-all`（configure / build / test）预设，启用全部 7 个可选 L1 扩展模块 + `MCUI_BUILD_HEADLESS=ON` + `BUILD_TESTING=ON` + `CMAKE_BUILD_TYPE=Release`；
   * 新增仅使用 Python 标准库的 `tools/check_gates.py`，一条命令串行/集中执行并汇总 4 项硬门禁：
     1. **双矩阵编译与 CTest**：`headless`（ALL OFF）与 `headless-all`（ALL ON）构建 + 全量 `ctest`；
     2. **零隐式堆符号检查**：检查 `headless` 与 `headless-all` 下 `libmcui_render.a` 和 `libmcui_core.a` 的 `nm -u` 输出，要求 `malloc` / `calloc` / `realloc` / `free` / `operator new`（含 `[]`）全部为 `0`（仅允许编译器为虚析构生成的既有 `operator delete` 引用）；
     3. **编译器函数栈帧上限检查**：对核心库 `src/render/`、`src/core/`、`src/kit/` 源文件在 `-O2` 下启用 `-Wframe-larger-than=<limit>` 检查（全局默认上限 `1024 B`，对 `DirtyTracker::Compute` 单独强制上限 `<= 512 B`），超限即红灯失败；
     4. **Python 工具单元测试**：执行 `python3 -m unittest discover -s tests/unit -p 'test_*.py'`。
   * 新增 `tests/unit/test_check_gates.py` 对 `tools/check_gates.py` 的符号过滤、栈帧告警解析与阈值裁决逻辑进行单元测试。

### 1.3 明确非目标（Non-Goals）
* **不修改** `include/` 下任何公开头文件与 API 签名。
* **不修改** `CMakeLists.txt`、`backends/`、`examples/` 或 `src/render/software_rasterizer.cc`。
* **不在本 Spec 中新增** 多帧生命周期 / 双字节序 / 16 行双条带回归用例或扩展 `examples/platforms/headless` 参数（这些归入后续 **Spec 58**）。
* **不引入** 任何第三方 Python 包或外部二进制依赖（`tools/check_gates.py` 仅依赖 Python 3.9+ 标准库及本机已有 `cmake` / `ctest` / `nm` / `c++`）。

---

## 2. 目录与文件清单（精确白名单）

仅允许修改或新增以下 6 个文件（严禁改动白名单外文件）：

| 路径 | 操作 | 变更摘要 |
| :--- | :--- | :--- |
| `src/render/dirty_tracker.cc` | 修改 | 将 `TryAddArcChanges` 抽离为非模板 `noinline` 的 `ComputeArcChanges`，降低 `DirtyTracker::Compute` 入口栈帧 |
| `CMakePresets.json` | 修改 | 新增 `headless-all` configure / build / test 预设（开启全部 7 个可选 L1 扩展） |
| `tests/unit/test_dirty_tracker.cc` | 修改 | 增加 L1 核心类型 `static_assert(sizeof(...))` 预算守卫 |
| `tests/unit/test_kit.cc` | 修改 | 增加 `PageBuilder` 的 `static_assert(sizeof(...))` 预算守卫 |
| `tools/check_gates.py` | 新增 | 零外部依赖一键门禁脚本（双矩阵 CTest、零隐式堆、栈帧上限、Python 工具单测） |
| `tests/unit/test_check_gates.py` | 新增 | `tools/check_gates.py` 解析与阈值判定逻辑的单元测试 |

---

## 3. 公开 API、数据结构与核心不变量

本 Spec 不新增或修改任何 C++ 公开 API。核心实现约束如下：

### 3.1 `DirtyTracker::Compute` 栈帧隔离约束（`src/render/dirty_tracker.cc`）
* 定义非模板内部函数：
  ```cpp
  #if defined(__GNUC__) || defined(__clang__)
  __attribute__((noinline))
  #endif
  bool ComputeArcChanges(const DrawCmd& old, const DrawCmd& cmd, const Rect& screen,
                         std::array<Rect, 2>& out, std::size_t& out_count)
  ```
* `AddChanges` 内在 `!DrawCmdContentEquals(old, cmd)` 分支中，仅当 `old.type == CmdType::kArc && cmd.type == CmdType::kArc && cmd.dirty_hint.Empty()` 时调用 `ComputeArcChanges(old, cmd, screen, arc_rects, arc_count)`；返回 `true` 时循环对 `0..arc_count` 调用 `add(arc_rects[k])` 并 `continue`，返回 `false` 时走既有全包围盒回退路径。
* **行为零变化不变量**：`ComputeArcChanges` 入口先将 `out_count = 0`，保留 Spec 56 全部守卫与 4 类分支，并延续既有 `add_sector` 的可见区域裁剪过滤逻辑——仅将与可见区域相交后**非空**的矩形按原顺序写入 `out[out_count++]`：
  * 双整圆：0 个候选扇区，返回 `true` 且 `out_count = 0`；
  * 整圆↔非整圆：最多 1 个候选扇区，裁剪后 `out_count` 为 `0..1`；
  * 同起点：最多 2 个候选扇区，裁剪后 `out_count` 为 `0..2`；
  * 异起点：最多 2 个候选扇区，保持先 `start` 差值扇区、后 `end` 差值扇区的原始顺序，裁剪后 `out_count` 为 `0..2`。
  * 返回 `false` 时调用方忽略 `out` 与 `out_count`，直接走既有全包围盒回退路径；对全部输入产生与原 `TryAddArcChanges` 完全一致的 `DirtyResult`。
* **栈帧收益目标与内部隔离授权**：在宿主机 Release（`-O2`）的 `headless` 与 `headless-all` 双矩阵下，`DirtyTracker::Compute` 入口栈帧必须降至 `<= 512 B`（基线为 `672 B`）。若仅隔离 `ComputeArcChanges` 仍不足以达标，授权在 `src/render/dirty_tracker.cc` 内部按以下优先级继续做零语义变更的栈帧隔离：
  1. 优先将条件/冷路径（如 `AddOrderChanges`，以及 `MCUI_RENDER_EFFECTS` 下含 `RectBuffer` 拷贝的 `PropagatePassChanges`）抽离为非模板 `__attribute__((noinline))` 内部函数，并可优化 `DirtyResult` 返回路径以利 NRVO；
  2. 若完成第 1 步后任一配置下 `DirtyTracker::Compute` 仍 `> 512 B`，授权将 `AddChanges` 一并抽离为非模板 `__attribute__((noinline))` 内部函数；
  3. 全部抽离出的内部函数均须满足 `<= 1024 B`，且不得改变任何公开 API 或 Spec 56 行为。

### 3.2 核心类型 `static_assert(sizeof(...))` 预算（兼容 32/64 位与 ALL-OFF/ALL-ON）
* 在 `tests/unit/test_dirty_tracker.cc` 中断言：
  * `sizeof(DirtyTracker) <= 192`（当前 64 位实测 `160 B`）
  * `sizeof(Compositor) <= 384`（当前 64 位实测 `336 B`）
  * `sizeof(Canvas) <= 512`（当前 64 位实测 `440 B`）
  * `sizeof(SoftwareRasterizer) <= 128`（当前 64 位 ALL-OFF `16 B`，留足 ALL-ON 成员余量）
  * `DrawCmd`：当 `!MCUI_RENDER_VECTOR && !MCUI_RENDER_TTF` 时 `sizeof(DrawCmd) <= 128`（当前 `120 B`），否则 `sizeof(DrawCmd) <= 256`。
* 在 `tests/unit/test_kit.cc` 中断言：
  * `sizeof(PageBuilder) <= 1408`（当前 64 位实测 `1328 B`，任何回归性的百字节/千字节栈表都会立刻触发编译失败）。

### 3.3 `CMakePresets.json` 的 `headless-all` 预设
* `configurePresets` 新增 `headless-all`：
  * `generator`: `"Unix Makefiles"`
  * `binaryDir`: `"${sourceDir}/build/headless-all"`
  * `cacheVariables`: `CMAKE_BUILD_TYPE=Release`、`CMAKE_EXPORT_COMPILE_COMMANDS=ON`、`MCUI_BUILD_HEADLESS=ON`、`BUILD_TESTING=ON`，以及全部 7 个模块设为 `"ON"`（`MCUI_RENDER_VECTOR`、`MCUI_RENDER_EFFECTS`、`MCUI_RENDER_TTF`、`MCUI_RENDER_CODEC_QOI`、`MCUI_RENDER_CODEC_PNG`、`MCUI_RENDER_CODEC_JPEG`、`MCUI_RENDER_CODEC_GIF`）。
* 允许同时在既有 `headless` 的 `cacheVariables` 中补充 `CMAKE_EXPORT_COMPILE_COMMANDS=ON`，便于门禁 3 直接从双矩阵 `compile_commands.json` 复用精确的编译器、宏定义与 `third_party/` 头文件路径。
* 同步在 `buildPresets` 与 `testPresets` 中补充 `headless-all` 条目（`testPresets` 开启 `outputOnFailure: true`）。

### 3.4 `tools/check_gates.py` 契约
* 仅使用 Python 3.9+ 标准库，支持以下 CLI 参数：
  * `--skip-build`（跳过 CMake 构建/CTest，仅用于已有构建目录的快速复检，默认关闭）；
  * `--json`（以 JSON 格式输出结构化门禁结果）；
  * `--max-frame-bytes <int>`（默认 `1024`，全局函数栈帧上限）；
  * `--max-dirty-compute-bytes <int>`（默认 `512`，`DirtyTracker::Compute` 专用栈帧上限）。
* **门禁 1（双矩阵构建与单测）**：依次执行 `headless` 与 `headless-all` 的 `cmake --preset`、`cmake --build --preset`、`ctest --preset`。
* **门禁 2（零隐式堆符号检查）**：对 `build/headless/libmcui_render.a`、`build/headless/libmcui_core.a`、`build/headless-all/libmcui_render.a`、`build/headless-all/libmcui_core.a` 执行 `nm -u`；禁止出现任何未定义默认堆分配符号（跨平台兼容 macOS 前导下划线与 Linux ELF 符号名：`malloc`、`calloc`、`realloc`、`free`、Itanium C++ `operator new` / `operator new[]` 如 `_Znwm`/`_Znam`/`_Znwj`/`_Znaj`；允许编译器为虚析构生成的既有 `operator delete` 引用）。
* **门禁 3（编译器栈帧检查，含存量棘轮机制）**：基于 `headless` 与 `headless-all` 双矩阵 `compile_commands.json`（或对应构建配置下的编译器与编译选项），对 `src/render/*.cc`、`src/core/*.cc`、`src/kit/*.cc` 在 `-O2 -fno-exceptions -fno-rtti -Wframe-larger-than=<limit>` 下编译至临时目标文件并自动清理，检查：
  * **全局默认上限**：除下方存量棘轮表列出的 5 个既有函数外，所有核心库函数栈帧必须 `<= max_frame_bytes`（默认 `1024 B`）；
  * **`DirtyTracker::Compute` 专用上限**：对 `src/render/dirty_tracker.cc` 额外以 `min(max_frame_bytes, max_dirty_compute_bytes)`（或 `0`）采集精确栈帧，强制 `DirtyTracker::Compute <= max_dirty_compute_bytes`（默认 `512 B`）；
  * **存量棘轮豁免上限表（Ratchet Baseline Overrides）**：针对 Spec 57 之前已存在、位于白名单之外的 5 个既有函数，设立只降不升的硬上限（任一函数超过各自上限或任意其他函数超过 `max_frame_bytes` 均判 FAIL；后续在独立优化 Spec 中逐项消除并移出此表）：
    * `Canvas::BlitNineSlice`（`src/render/canvas.cc`，基线 ALL-OFF `1600 B` / ALL-ON `2080 B`）：`<= 2176 B`
    * `PageBuilder::NumberFlow`（`src/kit/number_flow.cc`，基线 `1456 B`）：`<= 1536 B`
    * `ProbeJpegHeader`（`src/render/codec_jpeg.cc`，ALL-ON 基线 `1248 B`）：`<= 1344 B`
    * `GifDecoder::Open`（`src/render/codec_gif.cc`，ALL-ON 基线 `1200 B`）：`<= 1280 B`
    * `detail::RasterizeTtf`（`src/render/ttf_font.cc`，ALL-ON 基线 `1088 B`）：`<= 1152 B`
    * （注：若用户显式传入大于某存量上限的 `--max-frame-bytes`，则该函数的生效上限取 `max(max_frame_bytes, override_bytes)`。）
  * 兼容 Clang（`warning: stack frame size (N) exceeds limit (M) in '...'`）与 GCC（`warning: the frame size of N bytes is larger than M bytes`）两类诊断格式；若发现超限函数，明确列出文件名、函数名、实测字节数与生效上限并判 FAIL。
* **门禁 4（Python 工具单测）**：执行 `python3 -m unittest discover -s tests/unit -p 'test_*.py'`，全部通过方为 PASS。
* 任一门禁失败时进程返回非零退出码（`1`），全部通过返回 `0`。

---

## 4. 边界条件与错误处理

* 严格遵守 `AGENTS.md` §3.1 极简不变量注释规则（`src/`、`tests/`、`tools/` 默认不写废话注释；`tools/check_gates.py` 允许极简 CLI usage/docstring 与必要不变量说明）。
* 严格保持 C++20、`-fno-exceptions -fno-rtti`、`-Wall -Wextra` 零警告（ALL OFF 与 ALL ON 均零警告）。
* `tools/check_gates.py` 产生的临时 `.o` 文件必须写入 `tempfile.TemporaryDirectory()` 并在退出时自动清理，严禁污染源码树或工作区。
* 跨平台工具检测：在找不到 `cmake`/`ctest`/`nm`/C++ 编译器时输出清晰错误信息并返回非零码，禁止抛出未捕获堆栈崩溃。

---

## 5. 可执行验收标准（Acceptance Criteria）

1. **双矩阵全量构建与单测零警告全绿**：
   * `cmake --preset headless && cmake --build --preset headless --clean-first && ctest --preset headless --output-on-failure`（零警告，13/13 全绿）。
   * `cmake --preset headless-all && cmake --build --preset headless-all --clean-first && ctest --preset headless-all --output-on-failure`（零警告，全部单测全绿，含 `test_vector`、`test_effects`、`test_ttf`、`test_codecs` 共 17/17）。
2. **一键门禁全绿**：
   * `python3 tools/check_gates.py` 退出码 `0`，4 项门禁全部 `PASS`，并在 `[HANDOFF]` 中报告 `DirtyTracker::Compute` 优化前后的宿主机实测栈帧字节数（须满足 `<= 512 B`）以及双矩阵下各核心翻译单元的最大栈帧值（须满足全局 `<= 1024 B` 且 5 个存量函数不超出 §3.4 棘轮上限）。
   * `python3 tools/check_gates.py --skip-build --json` 退出码 `0` 且输出合法 JSON。
3. **Python 单元测试全绿**：
   * `python3 -m unittest discover -s tests/unit -p 'test_*.py'` 全部通过（含新增 `test_check_gates.py`）。
4. **白名单与规范自检**：
   * `git diff --name-only` 与未跟踪文件仅包含 §2 白名单内 6 个文件（允许 Architect 维护的未提交本 Spec `docs/specs/57-l1-stack-budget-and-release-gates.md` 存在，Implementer 不得修改本 Spec），`git diff --check` 通过，非 `examples/` 符合极简不变量注释规则；**不执行 `git commit`**。

---

## 6. 变更日志（Changelog）

* **2026-11-30（Architect 起草并冻结 `Ready`）**：吸收 C152 UserDemo 回归基准反馈，冻结 `DirtyTracker::Compute` 栈帧隔离、核心类型 `sizeof` 硬断言、`headless-all` 预设与 `tools/check_gates.py` 自动化发版门禁方案；多帧生命周期与双字节序/双条带回归留作 Spec 58。
* **2026-11-30（Architect 裁决 `[SPEC_BLOCKER]` 修订 §3.1）**：明确区分裁剪前候选扇区数与裁剪后非空矩形数 `out_count`（入口清零 `out_count = 0`，仅写入与可见区域相交非空的矩形并保留原顺序：整圆↔非整圆 `0..1`、同起点 `0..2`、异起点 `0..2`），与 Spec 56 既有 `add_sector` 行为严格一致。
* **2026-11-30（Architect 裁决 `[SPEC_BLOCKER]` 修订 §3.3 / §3.4 / §5）**：全量实测双矩阵（ALL-OFF / ALL-ON）发现 5 个位于白名单外的既有存量函数超过 `1024 B`（`Canvas::BlitNineSlice` 1600/2080 B、`PageBuilder::NumberFlow` 1456 B、`ProbeJpegHeader` 1248 B、`GifDecoder::Open` 1200 B、`detail::RasterizeTtf` 1088 B）。为保持 Spec 57 的 6 文件白名单且不放松全局 `1024 B` 门禁，在 §3.4 引入精确的 5 函数**存量棘轮豁免上限表**（只降不升，后续独立 Spec 治理），并允许在 `CMakePresets.json` 的 `headless` / `headless-all` 中启用 `CMAKE_EXPORT_COMPILE_COMMANDS=ON` 供门禁 3 复用双矩阵精确编译参数。
* **2026-11-30（Architect 裁决 `[SPEC_BLOCKER]` 修订 §3.1）**：实测仅抽离 `ComputeArcChanges` 后 `DirtyTracker::Compute` 降至 576 B（`headless`）/ 592 B（`headless-all`），距 `512 B` 上限差 64–80 B。维持 `<= 512 B` 硬上限不变，授权在 `src/render/dirty_tracker.cc` 内部优先对条件/冷路径（`AddOrderChanges`、`PropagatePassChanges`）做非模板 `noinline` 隔离并优化 `DirtyResult` NRVO；若仍超 `512 B`，授权进一步将 `AddChanges` 设为非模板 `noinline`。
* **2026-11-30（Architect 最终验收 `Accepted` 并归档）**：独立复验 6 文件白名单、`dirty_tracker.cc` diff、`PYTHONDONTWRITEBYTECODE=1 python3 -B tools/check_gates.py`（4/4 PASS）与 `--skip-build --json`（`DirtyTracker::Compute` 双矩阵均 `480 B <= 512 B`，4 份静态库 0 隐式堆分配符号，Python 单测 51 tests OK）全部通过；归档至 `docs/specs/archive/57-l1-stack-budget-and-release-gates.md`。
