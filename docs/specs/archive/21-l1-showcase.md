# Spec 21: L1 视觉展示与质量评估画廊（`l1_showcase` — Headless / WASM / ESP-IDF）

* **Spec 编号**：21
* **状态**：`Accepted`（已归档）
* **所属 Phase**：L1 Reference Showcase & Quality Suite（v1.5）
* **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/L1_ARCHITECTURE.md`（v1.4 基线）、`docs/DEVELOPMENT.md`
* **依赖的已验收 Spec**：`docs/specs/archive/01..20-*.md`（v1.4.1 基线，commit `ff53a13`）；本套件**严格纯 L1（仅依赖 `mcui::render`）**，不依赖 `mcui::core` 或 `mcui::kit`

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 本期范围
构建一套面向后续全部改动、重构与性能优化的纯 L1 能力展示、渲染排障与性能评估套件 **`l1_showcase`**，包含 **3 个风格鲜明、明暗冷暖反差强烈的独立展示页**：
1. **`minimal_clock`（Meridian 子午工业表）** — 银铝拉丝表盘、60 格精密刻度、信号红秒针局部刷新与矩形右侧点阵数字窗；
2. **`pop_print_poster`（The Overprint 叠印试张）** — 酸黄纸底、玫红镂空星轮 + 天青圆盘 + 半调网点与巨型矢量字 `INK` 的真实 `kMultiply` 专色错位叠印；
3. **`frosted_weather`（Chicago 芝加哥天气）** — 苔绿散景背景、卡外 halo 滑行光晕与单块大圆角深色磨砂毛玻璃天气卡。

套件支持动态任意偶数分辨率（`320×240 rect` / `240×240 round` / `466×466 round` 及 `[160, 1024]` 自定义尺寸）、逐帧三路一致性、全入口热路径零分配、`kIdle`、`--compare`、`--self-test`，并同步提供 Headless CLI、WASM 网页工作台与 ESP-IDF 5.4 真机工程。

### 1.2 明确非目标
* 不包含 L2/L3 控件、手势、焦点或 `PageBuilder`；
* 不修改 `include/mooncake_ui/` 与 `src/` 中的库生产代码（如实测暴露库 Bug，按 `[SPEC_BLOCKER]` 上报）；
* 不改变 `MCUI_RENDER_*` 默认全 `OFF` 时的现有构建目标与 12/12 单测行为。

## 2. 三页视觉规格与 L1 能力覆盖

> 所有逻辑坐标基于 `240 px` 高度基准坐标系（`scale = pixelH / 240.0f`，逻辑宽 `w = pixelW / scale`），运行时按当前 `ShowcaseViewport` 等比缩放至任意合法分辨率（含 `320×240`、`240×240`、`466×466`）。

### 2.1 `minimal_clock`（Meridian 子午工业表）
* **视觉设计**：
  * **背景**：斜向线性渐变银铝底面 `#dfe3dc → #cdd2cb → #b8c0bb`。
  * **表盘主体**：圆屏居中 `(120, 120), r=115` 铺满圆周；矩形屏居左 `(111, 120), r=91`。由外向内依次为外缘暗环 `#929e98`、斜向金属高光表圈渐变 `#f9fbf5 → #979f96 → #f4f5ee → #a4aba3`、内表盘径向渐变 `#f3f4ed → #d9ded5` 及细内圈 `#929c93`。
  * **刻度与字标**：60 格刻度（整点 12 格加粗 `#202721`，其余 `#677469`）；`12 / 3 / 6 / 9` 数字；上方宽字距 `MERIDIAN`，下方细线 `#a7af9f` 与 `QUARTZ`。
  * **指针与 12 帧动效**：圆头时针与分针（`#202721`，带偏移柔和阴影 `#111c1758` / `#111c1743`）；信号红 `#b33124` 带配重尾秒针按 `sec = (32 + frame * 0.25) * TAU/60 - PI/2` 逐帧小幅扫过；中心双层轴帽（`#202721` + `#d7d8d2`）。
  * **矩形屏右侧栏（`!round`）**：竖分割线 `x=219`（`#86948a`）、`LOCAL` 标签、圆角浅灰绿 LCD 窗（`#aebaae` 填 / `#8a9b8d` 边）内嵌 3×5 点阵数字 `10:08`、水平分隔线、`UTC +01` 与信号红状态点 + `RUN`。
* **L1 能力与工程验收事件**：Core 2D（`Clear`/`FillRect`/`RoundRect`/SDF `Line`/`Arc`/点阵数字/`TtfFont`）与 `Linear`/`RadialGradient`；秒针局部小脏区刷新、稳态 `kIdle`、遮挡剔除 `culled_cmds > 0` 与 `AlphaMaskDesc` 透出校验。

### 2.2 `pop_print_poster`（The Overprint 叠印试张）
* **视觉设计**：
  * **底纸**：高饱和酸黄纸底 `#f4e760`。
  * **底层 `kMultiply` 专色叠印**：倾斜 `-0.12 rad` 的 16 齿玫红 `#f46d9c` 镂空星轮（`EvenOdd` 中孔 `r=28`）；随帧微幅错位（`p = sin(frame * TAU/12 + 0.21)`）的天青 `#70c8ef` 圆盘与斜置 8×8 双点半调网点 `SurfacePattern`（`#654079ab`）；上下两条 `kMultiply` 贯穿斜切色带（暖橙 `#f68e59` 与粉红 `#ef799e`）。
  * **前景巨型矢量字 `INK`**：使用 SVG 轮廓路径（`PathBuilder::AddSvgPath` / `OwnedPath`），整体倾斜 `-0.11 rad` 分三层套印：底层 `kMultiply` 钴蓝 `#4967bf` 随 `p` 微移错位、中层粉红 `#f388ad` 带深紫黑 `#281d42` 圆角粗描边、顶层淡黄 `#fcf691` 带深紫黑粗描边。
  * **纸纹、标贴与套准星**：叠印细腻纸张噪点纹理；左下倾斜深紫黑 `#281d42` 标签条排宽字距淡黄 `#fff385` `THE OVERPRINT`（矩形屏右下角附细线与 `INK NO. 4`）；2–3 处印刷十字套准星标。
* **L1 能力与工程验收事件**：`AddSvgPath` / `OwnedPath`、`EvenOdd` 镂空、`SurfacePattern` 重复网点、`kMultiply` 真实专色相乘、粗描边 `Join::kRound`、纸张噪点纹理、跨 `y=15/16` 条带接缝三路一致与末帧 `kIdle`。

### 2.3 `frosted_weather`（Chicago 芝加哥天气）
* **视觉设计**：
  * **苔绿散景背景**：斜向线性渐变 `#829960 → #69834e → #3d6447 → #708752`，叠加 7 团柔和椭圆径向散景光斑（淡黄绿 `#cece99`/`#a7b96a`/`#d5cda8` 与深森林绿 `#244b37`/`#28543e` 交错）。
  * **卡外 halo 运动光晕**：在玻璃卡片上方边界之外（`haloY = top - 4`，裁剪于 `[0, top)`）以 `kScreen` 混合绘制随 `ease(frame/11)` 水平滑过的淡黄绿椭圆光晕，使玻璃卡顶边呈现柔和流动透光。
  * **单块深色磨砂毛玻璃卡**：大圆角矩形（Rect `left=16, top=13, r=25`；Round `left=40, top=38, r=21`），通过在线 `CustomPixelPass`（`EffectsPassStackBlur` + `FilterNoiseOverlay`）对底层实时磨砂模糊，并叠加横向微渐变深绿黑罩面 `#141e18c4 → #141d17bd → #141d1784`。
  * **双色调极简天气排版**：纯白 `#faf7ff` 与柔雾灰紫 `#aca7bb` 高对比排版 5 行（Rect `size=32, leading=34`；Round `size=21, leading=24`，均按 `scale` 缩放）：`28°C now` / `in Chicago` / `feels 38°C` / `[太阳+白云矢量图标] sunny next` / `4 hours`。
* **L1 能力与工程验收事件**：在线 `CustomPixelPass`（`EffectsPassStackBlur` + `FilterNoiseOverlay`）+ `kScreen` + `Linear`/`RadialGradient` + `TtfFont` 多字号渲染与 LRU；卡外 halo 顶部透光边缘像素变化验收；受限 `EffectsScratch` x/y 双向切块与全图一致、TTF 少 1 槽 `kScratchExhausted` 零提交、`466×466` 末尾 2 行条带与 `240×320 round` 80 空行边界。

## 3. 目录与文件清单

### 3.1 新增文件
* `examples/l1_showcase/showcase_types.h` — 动态视口（`ShowcaseMaskShape`、`ShowcaseViewport`、宽整数像素中心 `CircleMaskProvider`）、`ShowcaseAllocator`（Viewport / Scene / Host 三域分账、限额与第 N 次失败注入）、`PageMetrics`、`ShowcaseReport`、`IShowcasePage`（`kPageCount = 3`，ID 列表 `{"minimal_clock", "pop_print_poster", "frosted_weather"}`）
* `examples/l1_showcase/showcase_backend.h` — 预分配零堆 Headless 测量后端与单次转发 `TimingRasterizerProxy`
* `examples/l1_showcase/wasm_showcase_backend.h` — 示例侧可失败返回的预分配 WASM 后端（经 `ShowcaseAllocator` 分配 RGBA 与脏区缓冲，OOM 返回 `false` 并安全回退）
* `examples/l1_showcase/showcase_assets.h` & `examples/l1_showcase/showcase_ttf.h` — 内嵌离线字体与纹理资产
* `examples/l1_showcase/showcase_compare.h` — JSON 序列化/解析与 `--compare` 严格门禁比对器
* `examples/l1_showcase/pages/page_minimal_clock.h` — Meridian 子午工业表
* `examples/l1_showcase/pages/page_pop_print_poster.h` — The Overprint 叠印试张
* `examples/l1_showcase/pages/page_frosted_weather.h` — Chicago 芝加哥天气
* `examples/l1_showcase/showcase_runner.h` — 共享执行调度器（`correctness` / `perf` 模式、动态分辨率安全重建、逐帧三路可见像素校验、独立预期断言与指标聚合）
* `examples/l1_showcase/main_headless.cc` — Headless CLI 入口（含 C/C++ 全局堆分配探针钩子与 `--self-test`）
* `examples/l1_showcase/main_wasm.cc` & `examples/l1_showcase/index.html` — WASM 网页展示工作台
* `examples/l1_showcase_esp_idf/CMakeLists.txt`、`sdkconfig.defaults`、`main/CMakeLists.txt`、`main/idf_component.yml`、`main/Kconfig.projbuild`、`main/main.cc` — ESP-IDF 5.4 纯 L1 真机工程

### 3.2 修改文件
* `CMakeLists.txt` — 当全部 7 个 L1 可选模块开启时：注册 `l1_showcase`（Headless）与 `l1_showcase_wasm`（输出至独立子目录 `l1_showcase/`）
* `examples/shared/THIRD_PARTY_LICENSES.md` — 登记新增内嵌字体子集与原创示例资产许可

## 4. 共享工程契约与回归门禁

1. **动态视口与精确圆屏像素归属**：
   * Headless/WASM 支持 `width, height ∈ [160, 1024]` 偶数尺寸；宽整数像素中心判定 `(2x + 1 - W)² + (2y + 1 - H)² <= min(W, H)²`，保留原始奇偶端点（`240×240 round` = `45,244`、`466×466 round` = `170,580`、`320×240 round` 空行 `0`、`240×320 round` 空行 `80`）；`2×2` 对齐仅用于脏矩形与 `Present`。
   * 三路比对统一比对最终可见像素集合，另跑圆外绘制哨兵断言；同时报告 `dirty_transfer_ratio` 与 `dirty_visible_ratio`。
2. **可复现 `320×240` Core2 预算表与分生命周期账本**：
   * 严格分离 Viewport 常驻、Scene 临时与 Host 校验副本三类账目；`320×240` 无 PSRAM Strip 路径总红线 **`≤ 184,320 B (180 KiB)`**（双 16 行 DMA 条带 `20,480 B` + 双 `DrawCmd` 表 `≤ 36,864 B` + 共享区与单页峰值 `≤ 126,976 B`）；Core2 真机最低余量：`min_free_ram ≥ 32 KiB`、`largest_free_block ≥ 16 KiB`、`stack_high_water_bytes ≥ 3 KiB`、`CONFIG_SPIRAM=n`。
   * 宿主机 `--mem-limit-bytes` 默认按 `184,320 B` 校验全部 3 页（不计 Host 校验副本）；`Enter` 第 N 次申请失败注入回到进入前 Viewport 水位，Viewport 销毁后总量归 0。
3. **平台 × 模式必测表、分离式 `samples` 与全入口零分配探针**：
   * `correctness` 模式逐帧 12 动画状态 + 1 稳态 `kIdle`（区分 `sample_index` 与 `logical_frame`，含 `must_change`/`must_stay_same` 与 `BeginFrame/Present/EndFrame` 增量 0）；`perf` 模式先执行不计时的 `correctness` 预检再在 `kPartialStrip` 主路径预热采样（单次转发 `TimingRasterizerProxy`）。
   * 全平台必填 `samples` 序列，可选 `pixel_hashes_status`（Headless 必为 `recorded`，重算小端聚合 `scene_pixel_hash_fnv64` 且核对 `idle` 与前一帧哈希相等；WASM/ESP32 允许 `not_run` 且省略或置空哈希字段）。
   * Host 热路径探针覆盖**首次 `RecordFrame` 前至末帧 `idle` 的 `RenderFrame` 返回后**，同时统计 `ShowcaseAllocator` 与 C/C++ 全局分配器（`malloc`/`calloc`/`realloc`/`operator new`/`new[]`，macOS 用 `malloc_logger` / ASan hooks，Linux 用 `--wrap`），核心库 `nm -u libmcui_render.a` 隐式分配符号为 0。
4. **`--compare` 与 `--self-test` 不可绕过门禁**：
   * `--compare` 校验跨平台/ABI 不可比、全套恰为 `{"minimal_clock", "pop_print_poster", "frosted_weather"}` 且无重复、双方独立 `samples` 完整序列（防同漏中间帧）、从原始 `idle_check` 与分配计数重算门禁、条件式哈希重算、零基线字节容差与 `--perf-regression-pct`。
   * `--self-test` 覆盖：限额自测、第 N 次失败注入、普通帧及**仅在末帧 `idle` 重录时调用 `std::malloc`** 的零分配红灯、TTF 少 1 槽 `kScratchExhausted`、受限 `EffectsScratch` 双向切块一致性、非法尺寸拒绝，以及完整 `--compare` 自测（含合法 ESP `not_run` 通过 vs Headless `not_run` 失败）。
5. **WASM & ESP-IDF 壳层契约**：
   * WASM 输出至 `l1_showcase/`，使用可失败预分配 `wasm_showcase_backend.h`，完整执行“暂停 → 销毁旧页/旧后端 → 申请新尺寸（失败安全回退原尺寸且 0 泄漏）→ 重取 `HEAPU8.buffer` → 更新两层 canvas 与精确内切圆裁切 → 首帧全刷 → 恢复”。
   * ESP-IDF 5.4 使用 `main/idf_component.yml`（M5Unified）、DMA-capable 内部双条带、物理居中 2 对齐偏移（`& ~1`），串口输出 `showcase_report.json` 后持续循环展示 3 页。

## 5. 可执行验收标准（Acceptance Criteria）

1. **ALL OFF 默认预设零影响**：`cmake --preset headless && cmake --build --preset headless && ctest --preset headless` 全绿（**12/12**），零警告，`l1_showcase` 不被构建。
2. **ALL ON Headless 多分辨率全套与 `--self-test`**：7 开关全开零警告构建 `l1_showcase`，依次跑通 `320×240 rect`、`240×240 round`、`466×466 round`、`320×240 round`、`240×320 round`（80 空行）、`--mode perf` 与完整 `--self-test`。
3. **ASan + UBSan**：跑通 `320×240 rect`、`466×466 round` 与 `--self-test`，零泄漏、零越界、零 UB。
4. **WASM 构建与实测**：`cmake --preset wasm`（7 开关全开）零警告构建 `l1_showcase_wasm` 至 `l1_showcase/`（不破坏 `l1_wasm_dial`），验证尺寸循环切换、同尺寸切换 mask、Pause/Step 与显示缓冲 OOM 回退原尺寸均 0 泄漏。
5. **ESP-IDF 5.4 `esp32`（无 PSRAM）**：`examples/l1_showcase_esp_idf` 零警告编译链接通过，确认最终 `sdkconfig` 无 L2/L3 且 `CONFIG_SPIRAM` 关闭，真机跑通并满足内存与任务栈余量红线。
6. **`$impeccable` 视觉验收**：覆盖全部 3 页 × 3 配置（`320×240 rect`、`240×240 round`、`466×466 round`）及 `frosted_weather` 光晕首末帧。
7. **代码规范与仓库整洁**：严禁反向包含 `core/` 或 `kit/`，库本体 `nm -u libmcui_render.a` 零隐式分配，`git diff --check` 通过。
