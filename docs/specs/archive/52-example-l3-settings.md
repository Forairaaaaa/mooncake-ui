# Spec 52: L2 + L3 触屏设置示例（`l3_settings`）与圆屏弧形滚动条

## 1. 元信息

- **Spec 编号**：Spec 52
- **状态**：`Accepted`
- **所属阶段**：Examples — L2/L3 Touch Showcase
- **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `docs/L3_DEFAULT_THEME.md`
  4. `examples/common/example_app.h`
  5. `include/mooncake_ui/kit/builder.h`、`include/mooncake_ui/kit/theme.h`
  6. `include/mooncake_ui/core/transition.h`、`include/mooncake_ui/core/state_store.h`
  7. `tools/asset_baker/bake_font.py`、`tools/asset_baker/bake_icon.py`
  8. 参考界面结构（仅参考页面层级与复合组件编排，不抄按键交互）：`https://github.com/m5stack/M5Chain-Captain-UserDemo/tree/main/main/apps/app_settings`
- **依赖已验收基线**：Spec 37（`examples/` 解耦架构）、Spec 48（`ExampleFrameReport`）、Spec 49（`headless` 宿主与 `--verify-pixels` 门禁）、L2/L3 既有基线（`mcui::core`、`mcui::kit`）。

---

## 2. 范围与非目标（Scope & Non-Goals）

### 2.1 范围（In Scope）

1. **新增 `examples/apps/l3_settings/` 触屏设置示例**：
   - 基于 `mcui::core`（L2）与 `mcui::kit`（L3）实现多页面触屏设置应用，展示复合组件、惯性滚动、页面层级切换、主题切换与模态确认弹窗。
   - **页面结构与触控交互**（完全触屏驱动：点击、惯性拖拽滚动、滑块拖动、弹窗遮罩外部点击关闭）：
     - **主页（Settings）**：可滚动设置分类列表，含页面标题栏与多组卡片化 `ListItem`（带前置图标、主/副标题与右侧状态值/箭头指示），点击进入子页面或直接操作快捷开关（如 Dark/Light 主题切换）。
     - **至少 4 个子页面**：例如 `Display`（亮度 `Slider`、主题 `SegmentedControl` 或 `Switch`、自动休眠选项）、`Sound`（音量 `Slider`、按键音/触感 `Switch`、静音开关）、`System`（网络/蓝牙等状态项、`SegmentedControl` 选项、触发 `Factory Reset` 确认弹窗的 `Button`）、`About`（设备/分辨率/帧模式信息卡片与只读键值列表）。每个子页面顶部提供可点击返回栏回到主页。
     - **模态确认弹窗**：通过 `Backdrop` + 居中 `Card` + 双 `Button`（Cancel / Confirm）实现高危操作（如 Reset Settings）二次确认；点击 `Backdrop` 空白区域或 Cancel 关闭弹窗，点击 Confirm 恢复全部设置项为默认值并关闭弹窗。
     - **页面切换动画**：当 `host.allocator != nullptr` 时，使用 `mcui::core::SnapshotTransition` 实现进入子页 `kSlideLeft`、返回主页 `kSlideRight` 的弹簧切页过渡；当 `host.allocator == nullptr` 或离屏快照分配失败时，平滑退化为无动画瞬切。
   - **圆屏 Wear OS 风格弧形滚动条与安全区适配**：
     - 运行时通过 `host.caps.mask != nullptr` 自动识别圆形屏幕（不硬编码分辨率）。
     - 圆屏模式下：
       - 关闭 `ScrollView` 自带直线滚动条（`show_scrollbar = false`）；
       - 为列表内容应用顶部/底部圆形安全留白及适当左右内边距，保证首项与尾项都能滚入可视圆内且不被圆周裁切；
       - 当页面可滚动（`content_extent > viewport_extent`）时，读取 `UiStateStore` 中当前 `ScrollView` 的 `core::ScrollState`，在屏幕右侧圆弧边缘通过 `Canvas::Arc` 绘制 Wear OS 风格弧形轨道（低对比度）与弧形滑块（高对比度，弧长随 `viewport_extent / content_extent` 比例缩放并设最小可见弧长，起止角度随 `offset / max_offset` 平滑映射）。
     - 方屏模式下（`host.caps.mask == nullptr`）：使用常规边距与 `ScrollView` 标准直线滚动条。
   - **构建期动态拉取并烘焙字体与图标（仓库零资源存储）**：
     - 严格遵循 `docs/L3_DEFAULT_THEME.md`：
       - **字体**：构建期从 Google Fonts 官方源下载 SIL OFL 1.1 协议的 `Inter Tight`（Regular 与 Medium TTF），调用 `tools/asset_baker/bake_font.py`（`--format ttf --bpp 4 --charset 32-126`）烘焙三阶字号（`title` 18px Medium、`body` 14px Regular、`caption` 11px Regular），并注入 `Theme::{title_font, body_font, caption_font}`。
       - **图标**：构建期从 Tabler Icons 官方源（MIT 协议）下载所需 24×24 outline SVG 图标，由示例自带脚本抗锯齿光栅化为 `16×16` 或 `20×20` 灰度图/覆盖网格，再调用 `tools/asset_baker/bake_icon.py`（`--bpp 4`）烘焙为 `mcui::render::AlphaMaskAsset`。
     - 所有下载文件必须落在 `${CMAKE_CURRENT_BINARY_DIR}/downloads/`，所有生成的头文件必须落在 `${CMAKE_CURRENT_BINARY_DIR}/generated/`；**仓库源码树内严禁提交任何字体、图标原文件或生成的头文件**。
2. **宿主更新（`headless`、`sdl`、`wasm`）**：
   - 将 `l3_settings` 加入三者 `CMakeLists.txt` 的 `SUPPORTED_APPS`（三者默认 `MCUI_EXAMPLE_APP` 维持 `l1_benchmark` 不变）。
   - 将 `headless/main.cc`、`sdl/main.cc`、`wasm/main.cc` 中的 `StaticDisplayList<128>` 扩容为 `StaticDisplayList<256>`，为复杂 L3 页面（卡片 + 列表项 + 图标 + 弹窗 + 弧形滚动条）提供充足命令容量。
   - 在 `headless/main.cc` 与 `sdl/main.cc` 中新增 `--round` 命令行参数：开启时挂载通用 `RoundScreenMask`（实现 `render::IMaskSpanProvider`，按当前 `width`×`height` 计算内切圆/椭圆行 `Span`），使 `caps.mask` 非空，便于在桌面与无头像素门禁下验证圆屏布局与弧形滚动条。
3. **文档更新**：
   - 更新 `examples/README.md`、`examples/platforms/headless/README.md`、`examples/platforms/sdl/README.md`、`examples/platforms/wasm/README.md`，说明 `l3_settings` 与 `--round` 用法（保持简洁面向用户，禁止泄露 Spec 编号或开发期内部术语）。

### 2.2 非目标（Non-Goals）

- **不修改核心库与烘焙工具**：禁止修改 `include/`、`src/`、`backends/`、`tests/`、根 `CMakeLists.txt` 及 `tools/asset_baker/`。
- **不开启可选 L1 扩展**：7 个 `MCUI_RENDER_*` 扩展保持默认 `OFF`（不使用 `MCUI_RENDER_TTF` 或 `MCUI_RENDER_VECTOR` 运行时解析）。
- **不接入硬件板宿主**：本阶段不修改 `m5stack_stopwatch_c152` 与 `m5stack_tab5_esp32p4`（两者尚无触屏输入驱动）。
- **不引入按键驱动菜单范式**：不复制参考项目基于物理按键状态机的导航逻辑。

---

## 3. 目录与文件清单

### 3.1 新增文件

- `examples/apps/l3_settings/CMakeLists.txt` — 定义 `mcui_example_l3_settings` 静态库（链接 `mcui::kit`，触发构建期资源准备脚本，将 `${CMAKE_CURRENT_BINARY_DIR}/generated` 加入私有头文件搜索路径）。
- `examples/apps/l3_settings/prepare_assets.py` — 构建期资源拉取与烘焙脚本（下载 `Inter Tight` TTF 与 Tabler Icons SVG 至构建目录，调用 `tools/asset_baker/{bake_font.py,bake_icon.py}` 生成 `${out_dir}/l3_settings_assets.h`；支持离线/无依赖降级）。
- `examples/apps/l3_settings/app.cc` — `l3_settings` 主实现（遵循 `examples/common/example_app.h` 契约，暴露 `GetExampleApp()`）。可根据整洁度在同目录拆分内部 `.h`/`.cc`，但所有资源仍严禁落入源码树。

### 3.2 修改文件

- `examples/platforms/headless/CMakeLists.txt` — `MCUI_HEADLESS_SUPPORTED_APPS` 新增 `l3_settings`。
- `examples/platforms/headless/main.cc` — `StaticDisplayList<128>` -> `StaticDisplayList<256>`；新增 `--round` CLI 参数与通用 `RoundScreenMask`。
- `examples/platforms/headless/README.md` — 补充 `l3_settings` 与 `--round` 说明。
- `examples/platforms/sdl/CMakeLists.txt` — `MCUI_SDL_SUPPORTED_APPS` 新增 `l3_settings`。
- `examples/platforms/sdl/main.cc` — `StaticDisplayList<128>` -> `StaticDisplayList<256>`；新增 `--round` CLI 参数与通用 `RoundScreenMask`。
- `examples/platforms/sdl/README.md` — 补充 `l3_settings` 与 `--round` 说明。
- `examples/platforms/wasm/CMakeLists.txt` — `MCUI_WASM_SUPPORTED_APPS` 新增 `l3_settings`。
- `examples/platforms/wasm/main.cc` — `StaticDisplayList<128>` -> `StaticDisplayList<256>`。
- `examples/platforms/wasm/README.md` — 补充 `l3_settings` 说明。
- `examples/README.md` — Apps 表格新增 `l3_settings` 行。

---

## 4. 公开 API、数据结构与核心不变量

### 4.1 示例应用入口契约

`examples/apps/l3_settings` 严格实现 `mcui::examples::IExampleApp`（`examples/common/example_app.h`），导出 `mcui::examples::GetExampleApp()`，`Name()` 返回 `"l3_settings"`。

### 4.2 构建期资源契约（`CMakeLists.txt` + `prepare_assets.py`）

- 提供 CMake 选项：
  ```cmake
  option(MCUI_EXAMPLE_FETCH_ASSETS "Download and bake Inter Tight fonts and Tabler Icons at build time" ON)
  ```
- Python 执行环境解析顺序：
  1. 若 `python3` 可直接 `import PIL`，直接使用该 `python3`；
  2. 否则若系统存在 `uv`（`find_program(UV_EXECUTABLE uv)`），使用 `uv run --with pillow python3` 执行 `prepare_assets.py`；
  3. 若上述均不可用，或 `MCUI_EXAMPLE_FETCH_ASSETS=OFF`，或下载因网络不可达失败，则调用 `prepare_assets.py --fallback`（或由脚本自动优雅降级并打印单行警告，不以非零退出码中断编译）。
- 生成头文件 `${CMAKE_CURRENT_BINARY_DIR}/generated/l3_settings_assets.h` 暴露统一命名空间 `mcui::examples::l3_settings::assets`：
  - `inline constexpr bool kHasBakedFonts`、`inline constexpr bool kHasBakedIcons`；
  - `const render::BitmapFont* TitleFont()`、`BodyFont()`、`CaptionFont()`（未烘焙时返回 `nullptr`）；
  - 各图标访问器 `const render::AlphaMaskAsset* Icon<Name>()`（未烘焙时返回 `nullptr`）。
- **幂等缓存**：已下载到 `${CMAKE_CURRENT_BINARY_DIR}/downloads/` 的资源与已生成的 `${CMAKE_CURRENT_BINARY_DIR}/generated/l3_settings_assets.h` 在增量构建时不重复下载，避免每次 `cmake --build` 访问网络。
- **SVG 光栅化约束**：Tabler Icons 24×24 outline SVG 的路径/基本图元须在 `prepare_assets.py` 中直接完成 4× 超采样抗锯齿光栅化（基于 `Pillow` 或纯 Python 几何采样），再交由 `tools/asset_baker/bake_icon.py` 生成 4-bit `AlphaMaskAsset`，不得依赖 `cairosvg`、`librsvg` 或 `ImageMagick` 等未安装的外部二进制。
- **零仓库污染不变量**：构建前后执行 `git status --short`，源码树中不得出现任何下载或生成的资源文件。

### 4.3 通用圆形遮罩（`headless` 与 `sdl` 宿主）

- 当 CLI 传入 `--round` 时，`headless/main.cc` 与 `sdl/main.cc` 构造 `RoundScreenMask`（实现 `render::IMaskSpanProvider`），针对任意 `width × height`（支持 `468×466`、`240×240`、`320×240` 等尺寸）按中心椭圆/内切圆公式计算每行 `[x_min, x_max)`（超出范围返回空 `Span{}`），并通过 `caps.mask = &round_mask` 注入 `DisplayCaps`。
- `headless --verify-pixels --round` 下，参考光栅器 `RenderToSurface(..., caps.mask)` 与 `Compositor` 均自动接收同一 `caps.mask`，必须保持 `pixel_mismatches == 0`。

### 4.4 Wear OS 弧形滚动条不变量

- 触发条件：仅当 `host.caps.mask != nullptr` 且当前页面 `ScrollState` 满足 `content_extent > viewport_extent && max_offset > 0` 时绘制。
- 绘制几何（全部基于当前 `viewport` 尺寸动态计算，不写死 468×466）：
  - 圆心 `center = {width / 2, height / 2}`；
  - 弧半径 `arc_radius = min(width, height) / 2 - margin`（`margin` 取 `8~12px`，确保弧线完整落在圆形有效区域内且不与卡片文字重叠）；
  - 轨道角度范围位于屏幕右侧边缘对称弧段（例如 `[-35°, +35°]`，即 `Canvas::Arc` 的 `start_deg_10 = -350`, `end_deg_10 = 350`，或按 `Canvas::Arc` 角度坐标系核对后的右侧对称区间，须确保位于右侧边缘）；
  - 滑块弧长与 `viewport_extent / content_extent` 成正比并设最小弧长（例如 `>= 14°`），滑块起点随 `clamp(offset / max_offset, 0, 1)` 在轨道范围内平滑滑动；
  - 轨道使用低对比度颜色（如 `theme.border` 或半透明 `text_secondary`），滑块使用高对比度前景色（如 `theme.accent` 或 `theme.text_primary`），线宽 `3~5px`；
  - 使用稳定控件/绘制 ID，确保静止帧零脏矩形、滚动帧仅局部重绘弧线区域。

### 4.5 内存、帧状态与依赖不变量

- 严禁大栈数组；`FrameArena`、命中测试缓冲、`UiStateStore`、`kit::KitStateStore`、`SnapshotTransition` 及离屏快照 `OwnedSurface` 均作为应用成员管理（或在 `Init`/`Shutdown` 生命周期内通过 `host.allocator` 管理）。
- `NeedsRedraw()` 在静止且无动画/过渡/输入时必须返回 `false`（允许 `headless` 与 `sdl` 在静态帧进入 idle，不空转重绘）；有输入、弹簧动画、惯性滚动或 `SnapshotTransition` 活跃时返回 `true`。
- 遵守 C++20、`-Wall -Wextra -fno-exceptions -fno-rtti` 零警告；`examples/` 仅写必要注释，绝不触碰核心库单向依赖。

---

## 5. 边界条件与错误处理

- **`host.allocator == nullptr` 或离屏快照分配失败**：`Init()` 不得失败，自动禁用 `SnapshotTransition` 切页动画并退化为瞬切。
- **小屏与窄屏尺寸**（如 `240×240 --round`、`320×240`、`468×466 --round`）：所有布局尺寸与安全区留白按 `viewport` 动态计算，不得越界绘制、不得出现负宽高、不得发生 `DisplayList` 溢出导致 `Compositor` 失败。
- **无头模式（无输入帧循环）**：在 `headless` 连续运行多帧（如 60 帧）时，首帧完整渲染，后续静态帧平滑进入 idle（或完成入场稳定后进入 idle），无崩溃、无 `kScratchExhausted`、无命令列表溢出。
- **字体/图标降级**：`TitleFont()`/`BodyFont()`/`CaptionFont()` 为 `nullptr` 时，L3 `Theme` 自动回退到内置 5×7 字体；图标为 `nullptr` 时，`ListItem` 跳过图标槽位正常排布文字，不得解引用空指针。
- **无效 CLI 参数**：`headless` 与 `sdl` 遇到非法参数时打印含 `[--round]` 的正确 `Usage` 并返回非零退出码。

---

## 6. 可执行验收标准（Acceptance Criteria）

交付前必须全部实测通过，并在 `[HANDOFF]` 中如实报告命令与关键输出：

1. **核心库回归零破坏**：
   ```bash
   cmake --preset headless && cmake --build --preset headless && ctest --preset headless --output-on-failure
   ```
   全部单元测试通过（13/13），核心库零改动。

2. **Headless 宿主构建与双形态像素验证（方屏 + 圆屏）**：
   - 使用 `-DMCUI_EXAMPLE_APP=l3_settings` 构建 `examples/platforms/headless`，**零编译警告**，并确认构建期实际成功拉取并烘焙了 `Inter Tight` 字体与 Tabler Icons（输出日志可见烘焙成功，非 fallback）。
   - 方屏像素门禁 + 截图：
     ```bash
     ./mcui_example_headless --width 320 --height 240 --frames 30 --verify-pixels --save-png /tmp/l3_settings_rect.png
     ```
     必须输出 `pixel_mismatches=0 | PIXEL_VERIFY: PASS | RESULT: PASS`。
   - 圆屏像素门禁 + 截图：
     ```bash
     ./mcui_example_headless --width 468 --height 466 --round --frames 30 --verify-pixels --save-png /tmp/l3_settings_round.png
     ```
     必须输出 `pixel_mismatches=0 | PIXEL_VERIFY: PASS | RESULT: PASS`，且 `/tmp/l3_settings_round.png` 视觉上清晰呈现圆形裁剪、安全区留白与右侧 Wear OS 弧形滚动条。
   - 同时确认默认 `l1_benchmark` 仍可正常编译通过。

3. **SDL 宿主构建与离线降级验证**：
   - 使用 `-DMCUI_EXAMPLE_APP=l3_settings` 构建 `examples/platforms/sdl`，**零编译警告**。
   - 使用 `-DMCUI_EXAMPLE_APP=l3_settings -DMCUI_EXAMPLE_FETCH_ASSETS=OFF` 在独立构建目录验证离线降级编译与运行同样零警告通过、`PIXEL_VERIFY: PASS`。

4. **WASM 宿主 native smoke 验证**：
   - 使用 `-DMCUI_EXAMPLE_APP=l3_settings` 构建并运行 `examples/platforms/wasm` 的 `mcui_wasm_smoke`，**零编译警告**，输出 `WASM smoke passed`。

5. **仓库纯净与红线检查**：
   - `git status --short` 确认源码树中**零**下载的字体/图标原文件、**零**生成的头文件、**零**构建临时目录。
   - 确认 `include/`、`src/`、`backends/`、`tests/`、根 `CMakeLists.txt`、`tools/asset_baker/` 均无修改。
   - 确认 7 个 `MCUI_RENDER_*` 默认值未被改动。

---

## 7. 变更日志（Changelog）

- **2026-11-29**：初版起草并冻结为 `Ready`。
- **2026-11-29**：裁决 `[SPEC_BLOCKER]`，将 §4.5 中的 `kit::KitState` 更正为现有公开类型 `kit::KitStateStore`。
