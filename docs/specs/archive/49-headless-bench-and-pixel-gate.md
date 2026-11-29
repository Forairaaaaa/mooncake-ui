# Spec 49: Headless 宿主、像素一致性门禁与 L1 算法微基准（`examples/platforms/headless/`）

* **Spec 编号**：`49-headless-bench-and-pixel-gate`
* **状态**：`Accepted`
* **所属阶段**：v1.12 — Examples Many-to-Many Architecture (Phase 5: Headless Host, Pixel Gate & L1 Microbench)
* **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `docs/ARCHITECTURE.md`
  4. `backends/headless/headless_backend.h`
  5. `include/mooncake_ui/render/compositor.h`、`include/mooncake_ui/render/display_list.h`、`include/mooncake_ui/render/dirty_tracker.h`
  6. `examples/common/example_app.h`、`examples/platforms/sdl/CMakeLists.txt`、`examples/platforms/sdl/main.cc`
  7. 本 Spec（`docs/specs/49-headless-bench-and-pixel-gate.md`）
* **依赖的已验收 Spec**：Spec 45（`examples/` 骨架）、Spec 48（`l1_benchmark` + `ExampleFrameReport`）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 背景与设计目标
在 `examples/platforms/` 下新增零外部依赖的原生 `headless` 平台工程，补齐轨道 B 两项能力：
1. **无头示例宿主 + 增量/全量逐像素一致性门禁（`mcui_example_headless`）**：
   * 遵循与 `sdl` / `wasm` 一致的 `MCUI_HEADLESS_SUPPORTED_APPS` + `-DMCUI_EXAMPLE_APP=<name>` 机制，在无窗口、无 SDL/Emscripten 依赖的纯命令行环境中驱动任意支持的 `IExampleApp`（`l1_hello_world`、`l1_benchmark`），回传真实微秒级 `ExampleFrameReport`。
   * 提供 `--verify-pixels` 门禁模式：每帧在 `Compositor::RenderFrameSwap` 之前通过 `RenderToSurface(..., clear=true)` 生成强制全量参考帧，随后与增量脏区渲染后的 `HeadlessBackend::Framebuffer()` 逐像素比对，防止任何脏区漏绘带来虚假高性能。
2. **纯 L1 算法微基准（`mcui_l1_microbench`）**：
   * 突破 `IExampleApp` 宿主固定 `StaticDisplayList<128>` 与显示刷新率限制，在零光栅化（logic-only）模式下，跨 `N ∈ {16, 64, 256, 1024}` 验证 `DisplayList` 录制、O(1) Ping-Pong `Swap` 与 `DirtyTracker::Compute` 扩展性（其中顺序稳定快路径 `D03`–`D05` 为 O(N)，重排回退路径 `D06` 覆盖并实测既有 O(N²) `AddOrderChanges` 路径），支持可选 `--json <path>` 输出便于 CI 回归。

### 明确非目标（Non-Goals）
* **不修改** 仓库根目录 `CMakeLists.txt`、`CMakePresets.json`、`include/`、`src/`、`backends/`、`tests/`、`docs/`、`AGENTS.md` 或 `skills/`。
* **不引入** Google Benchmark 或任何第三方基准/JSON 库（保持零外部依赖）。
* **不修改** `examples/common/example_app.h`、`examples/apps/` 或其他 4 个平台目录。
* **不开启** 任何 `MCUI_RENDER_*` 可选扩展（7 个扩展保持默认 `OFF`）。

---

## 2. 目录与文件清单（精确白名单）

仅允许新增或修改以下 5 个文件（严禁修改或新增白名单外文件）：

| 路径 | 操作 | 变更摘要 |
| :--- | :--- | :--- |
| `examples/platforms/headless/CMakeLists.txt` | 新增 | 独立 CMake 工程，产出 `mcui_example_headless` 与 `mcui_l1_microbench` 两个可执行目标 |
| `examples/platforms/headless/main.cc` | 新增 | `HeadlessBackend` 宿主主循环、`--verify-pixels` 逐像素比对门禁与可选 `--json` / `--save-png` 输出 |
| `examples/platforms/headless/microbench.cc` | 新增 | 纯 L1 `DisplayList` / `DirtyTracker` 规模扩展微基准（`N = 16, 64, 256, 1024`）与可选 `--json` 输出 |
| `examples/platforms/headless/README.md` | 新增 | 面向外部使用者的精简构建与运行说明（与其余 4 份平台 README 风格一致，无开发期语料污染） |
| `examples/README.md` | 修改 | 在 `Platforms` 表中补充 `headless` 条目 |

---

## 3. 公开契约、数据结构与核心不变量

### 3.1 `examples/platforms/headless/CMakeLists.txt`

* 独立 `project(mcui_example_headless LANGUAGES CXX)`，C++20、`-Wall -Wextra -fno-exceptions -fno-rtti`，`set(CMAKE_CXX_EXTENSIONS OFF)`。
* 若未指定 `CMAKE_BUILD_TYPE` 且为单配置生成器（`NOT CMAKE_CONFIGURATION_TYPES`），默认设置为 `Release`（避免微基准在未优化 `-O0` 下失真）。
* 声明支持列表：
  * `set(MCUI_HEADLESS_SUPPORTED_APPS l1_hello_world l1_benchmark)`
  * `set(MCUI_EXAMPLE_APP l1_benchmark CACHE STRING "Example app to build")`
  * 不在列表内时 `message(FATAL_ERROR ...)`。
* 强制 `MCUI_BUILD_HEADLESS=ON`、`MCUI_BUILD_WASM=OFF`、`BUILD_TESTING=OFF`，通过 `add_subdirectory(../../.. mooncake-ui EXCLUDE_FROM_ALL)` 引入主库，通过 `add_subdirectory(../../apps/${MCUI_EXAMPLE_APP} example_app)` 引入选中 App。
* 产出两个目标：
  1. `mcui_example_headless`（`main.cc`），链接 `mcui_headless` 与 `mcui_example_${MCUI_EXAMPLE_APP}`。
  2. `mcui_l1_microbench`（`microbench.cc`），仅链接 `mcui::render`。

### 3.2 `examples/platforms/headless/main.cc`（`mcui_example_headless`）

* **命令行参数**：
  * `--width W`、`--height H`（默认 `320×240`，夹紧 `[64, 1920]`）。
  * `--frames N`（默认 `670`，`0` 表示非法或由 CLI 校验拒绝；须为正整数，最多运行 `N` 帧）。
  * `--verify-pixels`（可选开关，默认关闭）：开启每帧增量/全量逐像素一致性门禁。
  * `--save-png <path>`（可选）：运行结束后调用 `HeadlessBackend::SavePng(path)` 导出最终帧 PNG。
  * `--json <path>`（可选）：运行结束后写出精简 JSON 汇总（含 `app`、`width`、`height`、`frames_executed`、`rendered_frames`、`idle_frames`、`pixel_verify_enabled`、`pixel_mismatches`、`status`）。
  * 未知参数或缺失值时向 `stderr` 打印用法并返回非零退出码 `1`。
* **宿主主循环与计时不变量**：
  * 使用 `render::StdHeapAllocator` + `render::OwnedSurface`（`kRgb565`）、`backend::HeadlessBackend`、`render::SoftwareRasterizer`、`render::StaticDisplayList<128>`（`current` + `history`）与 `render::Compositor`（`RenderMode::kDirectBuffer`、`clear_color = Color::FromHex(0x000000)`）。
  * 每帧以固定 `dt_ms = 16` 调用 `app.Update(16, frame * 16)`；当 `app.NeedsRedraw()` 为 `true` 时：
    1. 构建 `Canvas` 并调用 `app.Render(canvas)`（记录 `render_start = Clock::now()` 覆盖 `Canvas` + `app.Render` + `Compositor::RenderFrameSwap`）。
    2. **像素门禁顺序（开启 `--verify-pixels` 时，严禁计入 `frame_us`！）**：
       * 先结束第一段计时或分段计时：`t0 = Clock::now()` → `Canvas` + `app.Render(canvas)` → `t1 = Clock::now()`。
       * 在 `Compositor::RenderFrameSwap(list)` **之前**（此时 `list` 仍持有本帧命令），用独立的 `SoftwareRasterizer` 与参考 `OwnedSurface`（同分辨率 `kRgb565`）执行 `RenderToSurface(ref_rasterizer, ref_surface, list, Color::FromHex(0x000000), true, caps.mask)`（校验返回 `RenderStatus::kOk`）。
       * 再计时 `t2 = Clock::now()` → `const auto stats = compositor.RenderFrameSwap(list)` → `t3 = Clock::now()`；令 `frame_us = Microseconds((t1 - t0) + (t3 - t2))`（彻底排除参考全量渲染与像素比对开销）。
       * 若 `stats.status != kOk && stats.status != kIdle`，打印错误并返回 `1`。
       * 逐像素比对 `backend.Framebuffer()` 与 `ref_surface.pixels`（共 `width * height` 个 `uint16_t`）：若存在任何像素不一致，立即记录首个不匹配像素的 `(frame, x, y, expected, actual)`，累计 `pixel_mismatches`，打印清晰诊断并在运行结束时返回非零退出码 `1`。
    3. 按 Spec 48 契约回传 `ExampleFrameReport{stats, frame_us, 0, frame_us}` 给 `app.OnFrameComplete(...)`（`present_us = 0`，因 `HeadlessBackend` 为纯内存拷贝）。
  * 未开启 `--verify-pixels` 时不分配参考表面、不调用 `RenderToSurface`，仅直接执行 `t0` → `Canvas` + `app.Render` + `Compositor::RenderFrameSwap` → `t1`。
  * 运行结束后打印一行清晰摘要（含 `PIXEL_VERIFY: PASS|FAIL|SKIPPED`），若 `--verify-pixels` 检出任意像素不一致则返回 `1`，否则返回 `0`。

### 3.3 `examples/platforms/headless/microbench.cc`（`mcui_l1_microbench`）

* **命令行参数**：
  * `--json <path>`（可选）：导出全部微基准结果的 JSON 文件。
  * 未知参数返回非零退出码 `1`。
* **规模与样本配置**：
  * 命令规模梯度：`N ∈ {16, 64, 256, 1024}`（通过模板函数 `RunScale<N>()` 实例化 `StaticDisplayList<N>`，静态分配或 `std::unique_ptr` 分配避免大栈帧，严禁在栈上放 `StaticDisplayList<1024>`！）。
  * 虚拟屏幕：`DisplayCaps{.width = 480, .height = 480, .format = PixelFormat::kRgb565}`；`DirtyTracker` 使用默认 `DirtyConfig{}`。
  * 样本数：`kWarmupIters = 5`、`kSamples = 30`；每个样本内部执行固定批量循环（`D02_Swap` 每样本至少 `50000` 次成对 `Swap`；`D01` / `D03`–`D06` 根据 `N` 选定合理批量如 `max(16, 4096 / N)` 次迭代，确保单样本耗时远高于时钟粒度）。
  * 使用 `volatile uint64_t sink` 吸收每次迭代结果（如 `list.Count()`、`dirty.count`、`dirty.union_rect.width`），防止编译器 `-O2/-O3` 死代码消除。
* **6 项算法微基准（覆盖 4 个 `N` 梯度，共 `24` 行）**：
  1. `D01_Record`：`list.Clear()` + `Canvas` 循环录制 `N` 个不透明 `FillRect`（网格排布，确保全部 `Push` 成功）。
  2. `D02_Swap`：两个已填充 `N` 条命令的 `StaticDisplayList<N>` 反复调用 `a.Swap(b)`（验证 O(1) 常数级耗时，不随 `N` 线性膨胀）。
  3. `D03_DiffStatic`：两份完全一致的 `N` 命令列表调用 `DirtyTracker::Compute(prev, curr, caps)`；断言每次 `dirty.count == 0 && !dirty.full_frame`。
  4. `D04_DiffSparse`：仅修改第 `N / 2` 条命令的颜色（原位更新），调用 `DirtyTracker::Compute`；断言 `dirty.count == 1 && !dirty.full_frame`。
  5. `D05_DiffDense`：修改 50%（偶数索引）命令的颜色，调用 `DirtyTracker::Compute`；断言 `dirty.count > 0 || dirty.full_frame`。
  6. `D06_DiffReorder`：保留相同 `N` 条命令集合但交换相邻两两绘制顺序（Z-order 变化，且相邻成对命令的矩形区域须存在重叠以确保 `AddOrderChanges` 产出非空脏区），调用 `DirtyTracker::Compute`；本项覆盖并实测既有 O(N²) `AddOrderChanges` 重排回退路径（不要求 O(N)），断言 `dirty.count > 0 || dirty.full_frame`。
* **输出格式与门禁**：
  * 原地排序 30 个样本计算 `p50_ns`、`p95_ns`、`max_ns`（单位：纳秒/单次操作）与 `ns_per_cmd`（`p50_ns / N`，`D02_Swap` 可输出 `0.00` 或 `p50_ns / N`）。
  * 标准输出打印对齐表格，末尾打印 `sink` 校验值与 `RESULT: PASS`（若有任意断言失败则输出 `RESULT: FAIL` 并返回非零退出码 `1`）。

### 3.4 文档规范

* `examples/platforms/headless/README.md`：面向外部使用者，简洁覆盖 `Build`、`Run example app`（含 `--verify-pixels`）、`Run L1 microbenchmark` 与 `Options`，严禁出现开发期内部语料。
* `examples/README.md`：`Platforms` 表加入 `headless` 一行，链接到 `platforms/headless/README.md`。

---

## 4. 边界条件与错误处理

* 所有新增 C++ 代码必须满足 C++20、`-Wall -Wextra -fno-exceptions -fno-rtti` 零警告。
* `microbench.cc` 中 `StaticDisplayList<1024>` 体积较大，必须通过 `std::unique_ptr` 或静态存储分配，严禁作为局部栈变量直接分配导致栈溢出。
* `--json` 与 `--save-png` 若目标文件无法打开写入，向 `stderr` 报错并返回非零退出码 `1`。
* 遵守 `AGENTS.md` §3.1 注释规范（`examples/` 允许简洁准确的引导注释，禁止 `TODO`/`FIXME` 或废弃注释代码）。

---

## 5. 可执行验收标准（Acceptance Criteria）

1. **核心库零回归**：
   * `cmake --preset headless && cmake --build --preset headless --clean-first && ctest --preset headless --output-on-failure` 零警告、13/13 全通过。
2. **Headless 宿主（`l1_benchmark` + 像素一致性门禁）**：
   * `cmake -S examples/platforms/headless -B build/examples/headless-bench -DMCUI_EXAMPLE_APP=l1_benchmark && cmake --build build/examples/headless-bench --clean-first` 零警告编译通过。
   * `./build/examples/headless-bench/mcui_example_headless --frames 670 --verify-pixels --json build/examples/headless-bench/summary.json` 退出码 `0`，输出 `RESULT: PASS` 与 `PIXEL_VERIFY: PASS`（`pixel_mismatches == 0`），并生成合法 JSON 文件。
   * 额外验证 `64×64` 与 `468×466` 分辨率：`--width 64 --height 64 --frames 670 --verify-pixels` 与 `--width 468 --height 466 --frames 670 --verify-pixels` 均退出码 `0` 且 `PIXEL_VERIFY: PASS`。
3. **Headless 宿主（`l1_hello_world` + 像素门禁 + 非法 App 拦截）**：
   * `cmake -S examples/platforms/headless -B build/examples/headless-hello -DMCUI_EXAMPLE_APP=l1_hello_world && cmake --build build/examples/headless-hello --clean-first && ./build/examples/headless-hello/mcui_example_headless --frames 60 --verify-pixels` 零警告编译通过，退出码 `0` 且 `PIXEL_VERIFY: PASS`。
   * 非法 App 拦截：`cmake -S examples/platforms/headless -B build/examples/headless-invalid -DMCUI_EXAMPLE_APP=nonexistent` 返回非零退出码。
4. **L1 算法微基准（`mcui_l1_microbench`）**：
   * `./build/examples/headless-bench/mcui_l1_microbench --json build/examples/headless-bench/microbench.json` 退出码 `0`，打印完整 24 行表格（`D01`–`D06` × `N = 16, 64, 256, 1024`），输出 `RESULT: PASS`，并生成合法 JSON 文件。
5. **白名单与 Git 整洁检查**：
   * `git status --short` 确认仅包含 §2 白名单内的 5 个文件（`docs/specs/49-headless-bench-and-pixel-gate.md` 除外，严禁修改本 Spec），严禁提交 `build/` 或临时文件。

---

## 6. 变更日志（Changelog）

* **2026-11-28**：初稿冻结为 `Ready`。
* **2026-11-28（Rev 1）**：裁决 `[SPEC_BLOCKER]`——澄清 §1 与 §3.3 `D06_DiffReorder`：`DirtyTracker::Compute` 的 O(N) 扩展性目标仅适用于顺序稳定快路径（`D03`–`D05`），`D06_DiffReorder` 覆盖并实测既有 O(N²) `AddOrderChanges` 重排路径，并明确相邻交换对须矩形重叠以确保触发非空脏区断言。
