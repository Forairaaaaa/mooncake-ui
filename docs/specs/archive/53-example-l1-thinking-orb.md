# Spec 53: L1 点阵思考球示例（`l1_thinking_orb`）

## 1. 元信息

- **Spec 编号**：Spec 53
- **状态**：`Accepted`
- **所属阶段**：Examples — L1 Animated Indicator Showcase
- **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `docs/L3_DEFAULT_THEME.md`（字体来源与烘焙规范）
  4. `examples/common/example_app.h`
  5. `examples/apps/l3_settings/CMakeLists.txt`、`examples/apps/l3_settings/prepare_assets.py`（构建期字体拉取与烘焙参考模式）
  6. `include/mooncake_ui/render/canvas.h`、`include/mooncake_ui/render/surface.h`、`include/mooncake_ui/render/font.h`
  7. 参考项目（MIT © Jakub Antalik）：`https://github.com/Jakubantalik/thinking-orbs`
- **依赖已验收基线**：Spec 37（`examples/` 解耦架构）、Spec 48（`ExampleFrameReport`）、Spec 49（`headless` 宿主与 `--verify-pixels` 门禁）、Spec 52（构建期 `Inter Tight` 烘焙模式）。

---

## 2. 范围与非目标（Scope & Non-Goals）

### 2.1 范围（In Scope）

1. **新增纯 L1 示例 `examples/apps/l1_thinking_orb/`**：
   - 基于 `mcui::render`（仅链接 `mcui::render`，不依赖 `mcui::core` / `mcui::kit`）还原 [Jakubantalik/thinking-orbs](https://github.com/Jakubantalik/thinking-orbs)（MIT）的全部 **9 个官方点阵球体动画状态**，按顺序自动循环播放，无需用户输入：
     1. `Working` — 倾斜轨道上绕行的粒子
     2. `Searching` — 扫描经线扫过点阵球体
     3. `Solving` — 球面条带 90° 错位打乱再咔哒复原
     4. `Listening` — 声波穿过纬线环
     5. `Connecting` — 星座连线并有数据包沿边流动
     6. `Weaving` — 三条粒子带绕球编织
     7. `Composing` — 多条带波浪起伏
     8. `Breathing` — 正面圆环缓慢呼吸变形
     9. `Shaping` — 点阵轮廓在圆 → 三角 → 方之间变形
   - **视觉与居中构图**：
     - 严格单色高质感风格：深色画布背景（如 `#101010`）配合由深度（z-depth）调制的单色浅灰/白色抗锯齿圆点（近大亮、远小暗，z-sorted 画家算法绘制），以及 `Connecting` 状态下的细连线。
     - **整体居中布局**：主体 orb 位于画面视觉中心偏上，正下方紧跟对应状态的简洁小字标签（`Working`、`Searching`、`Solving`、`Listening`、`Connecting`、`Weaving`、`Composing`、`Breathing`、`Shaping`），`orb + 间距 + 标签` 组成的整体在视口内水平和垂直居中；同时兼容方屏（`320×240`）、圆屏（`468×466 --round` / C152）与竖屏大屏（`720×1280` / Tab5）。
     - **循环节奏与切换**：每个状态持续展示约 `3.5s ~ 4.0s`（具体时长固定且确定性推进），状态切换时带短促平滑淡出/淡入过渡，确保无限循环观感流畅。
   - **高性能离屏光栅 + 极简 DisplayList**：
     - 每帧在紧凑的离屏 RGB565 `Surface`（根据 `viewport` 尺寸按比例确定正方形边长，受静态缓冲上限约束，严禁大栈数组、严禁热路径堆分配）上直接完成背景清屏与抗锯齿圆点/连线光栅化，再通过单条 `Canvas::BlitSurface`（携带单调递增 `content_version`）提交到 `DisplayList`，配合背景 `Canvas::FillRect` 与底部 `Canvas::Text`。
     - 每帧 `DisplayList` 命令数极少（`<= 8` 条），无需扩容任何硬件平台的 `StaticDisplayList<128>`，且脏矩形自然收敛于 orb 区域（状态切换时附带标签区域）。
   - **构建期动态拉取并烘焙 `Inter Tight` 字体（仓库零资源存储）**：
     - 参照 `examples/apps/l3_settings/` 的构建期机制，提供 `examples/apps/l1_thinking_orb/prepare_assets.py`：构建时从 Google Fonts 官方仓库（SIL OFL 1.1）下载 `Inter Tight` Regular TTF 至 `${CMAKE_CURRENT_BINARY_DIR}/downloads/`，调用仓库既有 `tools/asset_baker/bake_font.py`（`--format ttf --bpp 4 --charset 32-126`）烘焙 14px（及适配大屏如 Tab5 时可选 18px 或按需单档 14px/16px）4-bit `BitmapFont` 到 `${CMAKE_CURRENT_BINARY_DIR}/generated/l1_thinking_orb_assets.h`（内附 OFL 协议头注释）。
     - 提供 `option(MCUI_EXAMPLE_FETCH_ASSETS ... ON)`，自动探测 `python3 + PIL` 或回退 `uv run --with pillow`；当 `MCUI_EXAMPLE_FETCH_ASSETS=OFF`、无 Pillow/uv 或离线时，生成合规 fallback 头文件（字体返回 `nullptr`），App 自动回退至内置 5×7 字体（`Canvas::Text(..., scale, color)`），不中断编译。
     - **源码树严禁存放任何 `.ttf` 或生成的 `.h` 资源文件**。
   - **参考来源说明**：
     - 在 `examples/apps/l1_thinking_orb/app.cc` 顶部注释及 `examples/README.md` 的 Apps 表格中明确标注灵感与动画数学参考来源：[Jakubantalik/thinking-orbs](https://github.com/Jakubantalik/thinking-orbs)（MIT License）。
2. **接入全部 5 个平台宿主**：
   - `examples/platforms/headless/`（`CMakeLists.txt`、`README.md`）
   - `examples/platforms/sdl/`（`CMakeLists.txt`、`README.md`）
   - `examples/platforms/wasm/`（`CMakeLists.txt`、`README.md`）
   - `examples/platforms/m5stack_stopwatch_c152/`（`CMakeLists.txt`、`main/CMakeLists.txt`、`README.md`）
   - `examples/platforms/m5stack_tab5_esp32p4/`（`CMakeLists.txt`、`main/CMakeLists.txt`、`README.md`）
   - 全部 5 个平台的默认 `MCUI_EXAMPLE_APP` 保持 `l1_benchmark` 不变。
3. **更新 `examples/README.md`**：
   - Apps 表格新增 `l1_thinking_orb` 行，注明参考 [thinking-orbs](https://github.com/Jakubantalik/thinking-orbs)（MIT）及 `MCUI_EXAMPLE_FETCH_ASSETS=OFF` 说明。

### 2.2 非目标（Non-Goals）

- **不修改核心库与烘焙工具**：禁止修改 `include/`、`src/`、`backends/`、`tests/`、根 `CMakeLists.txt`、`tools/asset_baker/`。
- **不开启可选 L1 扩展**：7 个 `MCUI_RENDER_*` 扩展保持默认 `OFF`（不使用 `MCUI_RENDER_VECTOR` / `MCUI_RENDER_TTF` / `MCUI_RENDER_EFFECTS`）。
- **不引入输入交互逻辑**：纯自动循环展示，无需触摸或按键控制。
- **不修改 `l1_benchmark`、`l1_confetti`、`l3_settings` 行为**。

---

## 3. 目录与文件清单

### 3.1 新增文件

- `examples/apps/l1_thinking_orb/CMakeLists.txt` — 定义 `mcui_example_l1_thinking_orb` 静态库（桌面/WASM 链接 `mcui::render`，`ESP_PLATFORM` 链接 `${mcui_component}`；触发构建期字体烘焙脚本，私有包含 `${CMAKE_CURRENT_BINARY_DIR}/generated`）。
- `examples/apps/l1_thinking_orb/prepare_assets.py` — 构建期下载并烘焙 `Inter Tight` 字体到构建目录（支持 `python3` / `uv run --with pillow` / 离线 `--fallback`，幂等缓存）。
- `examples/apps/l1_thinking_orb/app.cc` — `l1_thinking_orb` 主实现（实现 `IExampleApp`，导出 `GetExampleApp()`，`Name()` 返回 `"l1_thinking_orb"`）。如需拆分 9 个状态几何逻辑，可在同目录拆分内部 `.h`/`.cc`。

### 3.2 修改文件

- `examples/README.md`
- `examples/platforms/headless/CMakeLists.txt`、`examples/platforms/headless/README.md`
- `examples/platforms/sdl/CMakeLists.txt`、`examples/platforms/sdl/README.md`
- `examples/platforms/wasm/CMakeLists.txt`、`examples/platforms/wasm/README.md`
- `examples/platforms/m5stack_stopwatch_c152/CMakeLists.txt`、`examples/platforms/m5stack_stopwatch_c152/main/CMakeLists.txt`、`examples/platforms/m5stack_stopwatch_c152/README.md`
- `examples/platforms/m5stack_tab5_esp32p4/CMakeLists.txt`、`examples/platforms/m5stack_tab5_esp32p4/main/CMakeLists.txt`、`examples/platforms/m5stack_tab5_esp32p4/README.md`

---

## 4. 公开 API、数据结构与核心不变量

### 4.1 示例应用契约

- 实现 `mcui::examples::IExampleApp`（`examples/common/example_app.h`），导出 `mcui::examples::GetExampleApp()`，`Name()` 返回 `"l1_thinking_orb"`。
- 动画推进严格基于 `Update(dt_ms, now_ms)` 的 `dt_ms` 累计时间（避免依赖真实挂钟，确保 `headless` 每帧步进 16ms 具备完全确定性）。

### 4.2 离屏像素缓冲与内存不变量

- 离屏缓冲采用应用对象内静态上限存储（通过 `static` 单例位于 BSS 段，**严禁在函数栈上分配大数组**，**严禁热路径隐式堆分配**）：
  - 上限边长 `kMaxOrbSize` 取 `192` 或 `160`（`192×192×2B = 72 KiB` 或 `160×160×2B = 50 KiB`，对 ESP32-S3/P4 友好且不依赖 `host.allocator`）；
  - 实际绘制边长 `orb_size` 在常规视口下按比例计算并钳位在 `[64, kMaxOrbSize]`；在极小视口（如 `64×64`）下允许按 §5 降级规则缩至 `64px` 以下，确保整体完整落在视口/圆形安全区内；
  - 像素格式严格匹配 `host.caps.format`（支持 `kRgb565` 与 `kRgb565Swapped`，使用 `Color::ToRgb565()` / `Color::ToRgb565Swapped()` 写入，确保 C152 字节序正确！）。
- 每帧重绘离屏缓冲后单调递增 `surface_version_`（跳过 0），在 `Canvas::BlitSurface` 中传入该 `surface_version_`，保证 `Compositor` 脏矩形检测准确、无残影且与全量重绘逐像素一致。

### 4.3 9 状态动画数学与视觉保真不变量

- 对照参考仓库 `https://github.com/Jakubantalik/thinking-orbs`（MIT）引擎实现全部 9 个状态的核心几何与节奏特征（3D 点云投影、z-depth 亮度/半径衰减、z-sort 画家顺序绘制、抗锯齿圆点混合，以及 `Connecting` 的边连线与数据包脉冲）：
  - `Working`、`Searching`、`Solving`、`Listening`、`Connecting`、`Weaving`、`Composing`、`Breathing`、`Shaping`。
- 整体布局：
  - `orb_rect` 水平居中；
  - 状态小字通过 `MeasureText` 精确测量宽高后水平居中于 `orb_rect` 正下方（间距约 `12~18px`）；
  - `total_height = orb_size + gap + label_height`，`top = (viewport.height - total_height) / 2`，实现 orb + 小字整体严格居中。

### 4.4 构建期字体资源契约

- CMake 选项 `MCUI_EXAMPLE_FETCH_ASSETS`（默认 `ON`），Python 环境解析顺序与 `l3_settings` 一致：`python3`（含 PIL） -> `uv run --with pillow` -> `--fallback`（打印单行警告，不中断构建）。
- 生成头文件 `${CMAKE_CURRENT_BINARY_DIR}/generated/l1_thinking_orb_assets.h` 暴露：
  - `namespace mcui::examples::l1_thinking_orb::assets`
  - `inline constexpr bool kHasBakedFont`
  - `const render::BitmapFont* LabelFont()`（及如需要大屏可选字号，未烘焙时返回 `nullptr`）。
- 增量构建幂等不重复下载；源码树零下载/生成文件。

### 4.5 编码与编译红线

- C++20，`-Wall -Wextra -fno-exceptions -fno-rtti` 零警告。
- 仅链接 `mcui::render`（桌面/WASM）或 `${mcui_component}`（ESP-IDF），不引入额外第三方库。

---

## 5. 边界条件与错误处理

- **极小视口**（如 `64×64`、`128×128` 或 `240×240 --round`）：不得在 `Init()` 拒绝。若可用安全高度不足以容纳 `64px orb + 12px gap + label`，优先将 `gap` 压缩（最低 `4px`）并将 `orb_size` 缩至 `64px` 以下（最低 `24px`）以保持 `orb + gap + label` 整组居中且不越界；若连 `24px orb + 4px gap + label` 也放不下或标签宽度超出安全宽度，则省略底部标签，仅居中绘制自适应尺寸的 orb（下限 `16px`，或视口更小时取可用安全边长）。
- **字节序兼容**：支持 `PixelFormat::kRgb565`（headless/sdl/wasm/Tab5）和 `PixelFormat::kRgb565Swapped`（C152），离屏缓冲像素编码必须按 `host.caps.format` 写入。
- **离线 / 无 Pillow 降级**：`LabelFont() == nullptr` 时回退到内置 5×7 字体并正确居中测量，不得解引用空指针。
- **长时运行溢出防护**：时间累计与状态索引循环使用模运算或周期归约，避免长时间运行后浮点精度漂移。

---

## 6. 可执行验收标准（Acceptance Criteria）

交付前必须全部实测通过，并在 `[HANDOFF]` 中如实报告命令与关键输出：

1. **核心库回归零破坏**：
   ```bash
   cmake --preset headless && cmake --build --preset headless && ctest --preset headless --output-on-failure
   ```
   13/13 通过，核心库零改动。

2. **Headless 双形态 + 多状态像素验证与截图**：
   - 使用 `-DMCUI_EXAMPLE_APP=l1_thinking_orb` 零警告构建 `examples/platforms/headless`，确认成功烘焙 `Inter Tight` 字体（非 fallback）。
   - 方屏像素验证 + 截图：
     ```bash
     ./mcui_example_headless --width 320 --height 240 --frames 90 --verify-pixels --save-png /tmp/l1_thinking_orb_rect.png
     ```
     必须输出 `pixel_mismatches=0 | PIXEL_VERIFY: PASS | RESULT: PASS`。
   - 圆屏像素验证 + 截图（至少覆盖多个不同状态帧，如 `--frames 45`、`--frames 280`、`--frames 520` 确认状态切换正常且均 0 像素误差）：
     ```bash
     ./mcui_example_headless --width 468 --height 466 --round --frames 300 --verify-pixels --save-png /tmp/l1_thinking_orb_round.png
     ```
     必须输出 `pixel_mismatches=0 | PIXEL_VERIFY: PASS | RESULT: PASS`，且截图视觉上呈现清晰抗锯齿点阵球体 + 底部居中 `Inter Tight` 状态小字。
   - 离线降级验证：`-DMCUI_EXAMPLE_APP=l1_thinking_orb -DMCUI_EXAMPLE_FETCH_ASSETS=OFF` 零警告编过并通过 `--verify-pixels`。

3. **SDL 与 WASM 宿主验证**：
   - `examples/platforms/sdl` 以 `-DMCUI_EXAMPLE_APP=l1_thinking_orb` 零警告构建通过。
   - `examples/platforms/wasm` 以 `-DMCUI_EXAMPLE_APP=l1_thinking_orb` 零警告构建并运行 `mcui_wasm_smoke`，输出 `WASM smoke passed`。

4. **硬件宿主配置检查**：
   - 核对 `m5stack_stopwatch_c152` 和 `m5stack_tab5_esp32p4` 的 `CMakeLists.txt`、`main/CMakeLists.txt`、`README.md` 均正确注册 `l1_thinking_orb`（默认保持 `l1_benchmark`），且 `app.cc` 正确处理 `PixelFormat::kRgb565Swapped`。

5. **仓库纯净与红线检查**：
   - `git diff --check` 通过；
   - `git status --short --untracked-files=all` 确认源码树零下载/生成资源文件；
   - `include/`、`src/`、`backends/`、`tests/`、根 `CMakeLists.txt`、`tools/asset_baker/` 零改动；7 个 `MCUI_RENDER_*` 默认值保持 `OFF`。

---

## 7. 变更日志（Changelog）

- **2026-11-29**：初版起草并冻结为 `Ready`。
- **2026-11-29**：裁决 `[SPEC_BLOCKER]`，采纳方案 1 并在 `AGENTS.md` §4 明确豁免 `examples/` 通过 `GetExampleApp()` 返回单个静态（BSS）应用实例，保留既有 5 个宿主无参入口契约。
- **2026-11-29**：裁决 `[SPEC_BLOCKER]`，采纳方案 1，修订 §4.2 与 §5 明确极小视口（如 `64×64`）允许压缩 `gap`（最低 `4px`）并将 `orb_size` 缩至 `64px` 以下（最低 `24px`），极端放不下标签时省略标签仅居中绘制自适应 orb，不拒绝 `Init()`。
