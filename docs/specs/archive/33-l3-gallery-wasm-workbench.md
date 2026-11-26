# Spec 33: L3 Component Gallery Example 重构与 WASM 可拖拽画布工作台

* **Spec 编号**：`33-l3-gallery-wasm-workbench`
* **状态**：`Accepted`
* **所属阶段**：v1.9 Example Clean-Room Refactor — Phase 1（Gallery App + WASM Platform）
* **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `docs/ARCHITECTURE.md`
  4. `docs/L3_DEFAULT_THEME.md`
  5. 本 Spec（`docs/specs/33-l3-gallery-wasm-workbench.md`）
  6. `backends/wasm/wasm_backend.h`、`backends/wasm/wasm_backend.cc`、`tests/unit/test_wasm_backend.cc`、`CMakeLists.txt`、`CMakePresets.json`
* **依赖的已验收基线**：`main` 分支提交 `75ebac2`（v1.8 + Spec 32 已归档）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 目标范围（In Scope）

1. **测试夹具解耦与旧 `examples/` 彻底清零（洁净室防污染）**：
   * 先将 `examples/shared/media_ttf.h` 迁移至 `tests/unit/fixtures/media_ttf.h`，并更新 `tests/unit/test_ergonomics.cc`、`tests/unit/test_ttf.cc`、`tests/unit/test_kit.cc` 的 `#include` 路径，彻底切断 `tests/` 对 `examples/` 的依赖。
   * **删除 `examples/` 下全部 15 个历史遗留目录**，并在 `CMakeLists.txt` 中移除全部旧示例 Target。
   * **洁净室铁律**：严禁读取旧 `examples/` 下任何 UI、布局、样式或旧 WASM HTML/JS 代码作为参考；必须先删干净，再从零构建 `examples/gallery/`。
2. **`WasmBackend::Resize` 动态分辨率与圆角掩码支持**：
   * 在 `backends/wasm/wasm_backend.h` / `.cc` 中新增 `bool Resize(render::DisplayCaps caps);`，支持运行时无重启切换分辨率与 `IMaskSpanProvider` 掩码，并补齐 `tests/unit/test_wasm_backend.cc` 单元测试。
3. **全新平台无关组件文档式应用（`examples/gallery/app/`）**：
   * 严格遵循 `docs/L3_DEFAULT_THEME.md`（Studio Graphite / Studio Paper 中性克制美学），定位为类似 Web UI Component Docs 的极简交互画廊：共 **6 个简洁页面**，每页 1–2 个居中可把玩的 L3 核心控件，左右滑动切换页面（附带 `SnapshotTransition` 弹簧滑页动效与底部页码指示点）。
   * **不修改 `mcui::kit` 公开 API**：在 `examples/gallery/app/` 内部实现轻量的**百分比缩放 + 弹簧插值布局辅助层**（`spring_layout.h`）以及支持任意圆角半径 `0 .. min(w, h)/2` 的 `RoundedRectMask`（`IMaskSpanProvider`），确保控件在任意宽高比与圆角/圆屏下按空间百分比自然缩放、居中且不被圆角裁切。
4. **插件式平台层（`examples/gallery/platform/wasm/`）与可拖拽画布工作台**：
   * 将平台胶水隔离在 `examples/gallery/platform/<platform>/` 下，首期仅实现 `platform/wasm/`，为后续新增 M5Unified / Raspberry Pi (SDL2/DRM) / Desktop 等标志性平台对接参考留出干净边界。
   * 提供类似画布工具的极简网页工作台：支持**直接拖拽画布右边、底边、右下角手柄实时调整分辨率**，并支持**拖拽圆角手柄（或滑条）实时调整屏幕圆角半径（从直角到正圆）**，实时模拟不同屏幕比例与异形屏预览。
5. **构建预设与无头冒烟回归**：
   * 更新 `CMakeLists.txt` 与 `CMakePresets.json`：保留 `headless` 预设构建 `mcui_headless`、`mcui_wasm` 与全部 `tests/unit/`，新增轻量无头冒烟单测 `test_gallery_app` 验证 `GalleryApp` 6 页渲染、动态 `Resize` 与零丢弃命令；`wasm` 预设编出 `gallery_wasm` 到 `build/wasm/`（直接 `python3 -m http.server 8080 -d build/wasm` 打开根目录即可预览）。

### 1.2 明确非目标（Non-Goals）

* **严禁修改 `mcui::render`、`mcui::core`、`mcui::kit` 的公开头文件与库实现**（`include/mooncake_ui/**`、`src/**` 全部只读）。
* **本阶段不实现非 WASM 平台适配器**：不编写 ESP-IDF、PlatformIO、M5Unified、Raspberry Pi SDL2/DRM 或独立 Headless CLI 示例，留待画廊效果调优后在后续 Spec 逐步接入。
* **不改写 `docs/ARCHITECTURE.md` / `docs/DEVELOPMENT.md` / `README.md`**：待 Spec 33 验收通过后再在收口阶段同步文档路径。
* **不堆砌复杂视觉皮肤或假仪表盘**：严禁在 Gallery 页面塞入密集多卡片网格、假监控图表或花哨渐变；每页聚焦 1–2 个干净组件，保持充足留白与比例弹性。

---

## 2. 目录与文件清单

### 2.1 删除的遗留目录
* 删除 `examples/` 下现有全部 15 个子目录（`esp_idf_m5unified`、`l1_basic_dial`、`l1_effects_showcase`、`l1_media_showcase`、`l1_nineslice_demo`、`l1_showcase`、`l1_showcase_esp_idf`、`l1_vector_diagnostics`、`l1_wasm_dial`、`l2_headless_panel`、`l3_settings_demo`、`l3_widgets_showcase`、`pio_m5unified`、`shared`、`tab5_ppa_benchmark`）。
* 完成后 `examples/` 下仅存在 `examples/gallery/`。

### 2.2 新增与修改的文件清单

| 文件路径 | 操作 | 职责说明 |
| :--- | :--- | :--- |
| `tests/unit/fixtures/media_ttf.h` | 迁移自 `examples/shared/media_ttf.h` | 单测专用 TTF 字体夹具，解除 `tests/` 对 `examples/` 依赖 |
| `tests/unit/test_ergonomics.cc` | 修改 `#include` | 改为 `#include "fixtures/media_ttf.h"` |
| `tests/unit/test_ttf.cc` | 修改 `#include` | 改为 `#include "fixtures/media_ttf.h"` |
| `tests/unit/test_kit.cc` | 修改 `#include` | 改为 `#include "fixtures/media_ttf.h"` |
| `backends/wasm/wasm_backend.h` | 修改 | 新增 `bool Resize(render::DisplayCaps caps);` |
| `backends/wasm/wasm_backend.cc` | 修改 | 实现 `WasmBackend::Resize` |
| `tests/unit/test_wasm_backend.cc` | 修改 | 新增 `Resize` 正常/掩码/非法尺寸用例 |
| `examples/gallery/app/inter_tight_ttf.h` | 新增（删旧目录前复制自 `examples/shared/media_ttf.h`） | Gallery 自带内嵌 `Inter Tight Regular` TTF 子集字节数组（`mcui::gallery::kInterTightTtf`），与 `tests/` 完全解耦 |
| `examples/gallery/app/gallery_icons.h` | 新增 | Gallery 自带 4-bit 抗锯齿 `AlphaMaskAsset` 图标集合（16x16 / 20x20 极简轮廓图标，随主题前景色着色） |
| `examples/gallery/app/rounded_rect_mask.h` | 新增 | `IMaskSpanProvider` 圆角矩形/圆屏行掩码实现 |
| `examples/gallery/app/spring_layout.h` | 新增 | Gallery 内部百分比 + 弹簧插值布局与安全区计算 |
| `examples/gallery/app/gallery_app.h` | 新增 | 平台无关 `GalleryApp` 接口与配置契约 |
| `examples/gallery/app/gallery_app.cc` | 新增 | 6 页 L3 极简组件画廊、滑页仲裁、主题切换与动效驱动 |
| `examples/gallery/platform/wasm/main.cc` | 新增 | Emscripten 入口：连接 `WasmBackend`、`GalleryApp` 与 JS C API |
| `examples/gallery/platform/wasm/index.html` | 新增 | 极简画布工作台页面 |
| `examples/gallery/platform/wasm/workbench.js` | 新增 | 拖拽缩放分辨率/圆角手柄、快捷预设、脏区叠加与指针/键盘桥接 |
| `tests/unit/test_gallery_app.cc` | 新增 | 无头冒烟单测：覆盖 6 页、多分辨率/圆角 Resize、零 `dropped_cmds` |
| `CMakeLists.txt` | 修改 | 移除旧示例，注册 `gallery_app`（静态/对象库）、`gallery_wasm`、`test_gallery_app` |
| `CMakePresets.json` | 修改 | `wasm` 预设启用 `MCUI_RENDER_TTF=ON`（可选缩放字体）并指向干净输出 |

---

## 3. 公开 API、数据结构与核心不变量

### 3.1 `WasmBackend::Resize` 契约（`backends/wasm/wasm_backend.h`）

```cpp
class WasmBackend : public render::IDisplayBackend {
 public:
  explicit WasmBackend(render::DisplayCaps caps);
  bool Resize(render::DisplayCaps caps);
  // 其余既有方法保持签名与语义完全不变
};
```

* **不变量**：
  * 保持后端的通用尺寸范围，不将 Gallery 的 `800×600` 上限硬编码进 `WasmBackend`。
  * 在 `-fno-exceptions` 下，帧缓冲须采用无异常分配（如 `std::unique_ptr<uint8_t[]>` + `new (std::nothrow) uint8_t[bytes]()` 或 `std::calloc`），并先检查字节数计算 `static_cast<std::size_t>(caps.width) * caps.height * 4` 无溢出。
  * 当 `caps.width <= 0 || caps.height <= 0`、字节数溢出或新缓冲分配失败时，返回 `false`，且**完整保留**原有 `caps_`、帧缓冲像素、`dirty_rects_` 与 `ChannelBus` 状态（零破坏、零崩溃）。
  * 分配成功时更新 `caps_`，将帧缓冲切换为清零后的新缓冲、清空 `dirty_rects_`，保留既有 `ChannelBus` 注册处理器与未消费消息队列，返回 `true`。

### 3.2 `RoundedRectMask` 契约（`examples/gallery/app/rounded_rect_mask.h`）

```cpp
class RoundedRectMask : public mcui::render::IMaskSpanProvider {
 public:
  void Configure(int16_t width, int16_t height, int16_t corner_radius);
  int16_t CornerRadius() const;
  mcui::render::Span RowSpan(int16_t y) const override;
};
```

* **不变量**：
  * `corner_radius` 自动钳制至 `[0, std::min(width, height) / 2]`。
  * 当 `corner_radius == 0` 时，`RowSpan(y)` 对 `[0, height)` 恒返回 `{0, width}`；越界 `y` 返回空 `Span{}`。
  * 当 `corner_radius > 0` 时，上下圆角行按圆方程精确计算左右内缩跨度；当 `width == height && corner_radius == width / 2` 时退化为完整圆形屏掩码。

### 3.3 平台无关 `GalleryApp` 契约（`examples/gallery/app/gallery_app.h`）

`examples/gallery/app/` **严禁包含任何 `<emscripten.h>`、WASM、SDL 或硬件头文件**，只依赖 `mcui::render`、`mcui::core`、`mcui::kit` 及 C++20 标准库：

```cpp
namespace mcui::gallery {

struct FrameReport {
  render::RenderStatus status = render::RenderStatus::kIdle;
  render::FrameStats stats{};
  kit::PageDiagnostics diagnostics{};
  int page_index = 0;
  int page_count = 8;
  bool dark_theme = false;
  bool animating = false;
};

class GalleryApp {
 public:
  static constexpr int kPageCount = 8;
  static constexpr int16_t kMinWidth = 160;
  static constexpr int16_t kMinHeight = 160;
  static constexpr int16_t kMaxWidth = 1200;
  static constexpr int16_t kMaxHeight = 900;

  bool Init(render::IDisplayBackend& backend, int16_t width, int16_t height, int16_t corner_radius);
  bool Resize(render::IDisplayBackend& backend, int16_t width, int16_t height, int16_t corner_radius);

  void HandleInput(const core::InputEvent& event);
  void SetPage(int index, bool animate = true);
  void SetDarkTheme(bool dark);
  int PageIndex() const;
  bool DarkTheme() const;
  const RoundedRectMask& Mask() const;

  FrameReport TickAndRender(render::IDisplayBackend& backend, uint32_t dt_ms);
};

}
```

* **调用顺序与 `Compositor` 重建不变量**：
  * 平台层在调用 `Init` / `Resize` 前，须先确保 `backend.Caps()` 已配置为目标 `(width, height)` 并绑定 `mask = &app.Mask()`（例如 `WasmBackend::Resize({w, h, 1, 1, PixelFormat::kRgb565, &app.Mask()})`）；`GalleryApp::Init` / `Resize` 校验 `width` / `height` 处于 `[kMinWidth..kMaxWidth]` × `[kMinHeight..kMaxHeight]` 且与 `backend.Caps()` 一致后，更新 `mask_.Configure(width, height, corner_radius)`、按新尺寸重建主渲染表面与 `std::optional<render::Compositor>`（自动触发整帧刷新），并取消进行中的 `SnapshotTransition`、清空 `HitRegistry`。
  * 非法尺寸或与 `backend.Caps()` 不匹配时返回 `false`，保持既有状态不被破坏。

### 3.4 轻量百分比 + 弹簧布局契约（`examples/gallery/app/spring_layout.h`）

* **圆角安全区（Safe Area）**：
  * 根据当前 `(width, height, corner_radius)` 计算内接安全边距：基础边距 `pad = clamp(min(w, h) * 0.06, 8, 24)`；若 `corner_radius > 0`，四边安全内缩至少覆盖圆角内切弦高（如 `corner_inset = round(corner_radius * 0.293f)`，即 `(1 - sqrt(2)/2) * r`，确保四角内容在正圆屏下依然完全落在屏内且不贴边）。
* **百分比尺寸辅助**：
  * 所有控件宽高均通过安全区宽高的百分比 + 合理上下界钳制推导（例如居中内容柱宽 `content_w = clamp(safe_w * 0.82, 120, 720)`，内容区高 `content_h = clamp(available_h * 0.86, 76, 540)`，控件高与控件内边距/圆角/线宽同步按可用空间比例缩放，避免 HiDPI 大屏下控件偏小），**严禁写死仅适配单一分辨率的绝对像素坐标**。
* **弹簧过渡**：
  * 对内容区域中心/宽高等关键布局维度提供轻量 `SpringScalar`（内部复用 `mcui::core::SpringState`，如 `stiffness = 260, damping = 26`）：首次 `Init` 调用 `SnapTo` 直接到位；运行时 `Resize` 更新目标值并在 `TickAndRender` 中平滑收敛（当用户停止拖拽后自动回落至 `RenderStatus::kIdle` 零重绘）。
* **字体缩放策略**：
  * 若启用 `MCUI_RENDER_TTF`，加载 `examples/gallery/app/inter_tight_ttf.h` 中的内嵌 `Inter Tight` 字体（`mcui::gallery::kInterTightTtf`），按安全区短边 `short_side = min(safe_w, safe_h)` 成比例量化（按 2px 步进防字形缓存抖动）动态推导字号：`title_ttf_size` 约 `short_side * 0.085`（钳制 `16..58`）、`body_ttf_size` 约 `short_side * 0.056`（钳制 `12..40`）、`caption_ttf_size` 约 `short_side * 0.042`（钳制 `10..28`），同步匹配足够大的 `TtfGlyphCache` 单元格（如 `kGlyphCell >= 72`）与 scratch 缓冲，确保控件内文字在任意尺寸与 HiDPI 下饱满清晰、不显小、不触发 `kScratchExhausted`。
  * 若 `MCUI_RENDER_TTF` 未启用，自动回退 `Theme` 默认内置 5×7 字体，确保 `MCUI_RENDER_TTF=OFF` 下同样零警告编译与运行；所有页面文案统一使用可打印 ASCII，保证 TTF 与内置字体双模式均无缺字。

### 3.5 8 页极简组件画廊内容契约

每页保持统一、克制的组件文档版式：**顶部极简页标题（`TextRole::kTitle` 或 `kCaption` 居中）+ 中央居中可把玩组件区 + 底部超紧凑页码指示点**（`footer` 高度克制在 `8..14px`、圆点直径 `3..5px`、点距 `8..12px`，当前页高亮为 `accent`，不侵占中央控件纵向空间）。

| 页序 | 页面名称 | 核心可玩组件（1–2 个） | 交互反馈 |
| :--- | :--- | :--- | :--- |
| 0 | **Overview** | 主题切换 `SegmentedControl`（`Dark` / `Light`）+ 极简主题副标题（`Studio Graphite` / `Studio Paper`，不显示像素分辨率） | 即时切换 `DefaultDarkTheme` / `DefaultLightTheme` |
| 1 | **Buttons** | `Button`（`kPrimary` + `kSecondary`）+ 长按确认 `Button`（`hold_confirm_ms = 600`） | 实时更新点击/确认计数文案 |
| 2 | **Toggles** | `Switch` 开关 + 3 项 `SegmentedControl`（`Auto` / `Eco` / `Boost`） | 同步切换状态提示文本，展示弹簧指示条 |
| 3 | **Range** | 水平 `Slider`（`0..100`）+ 同步联动的 `ProgressBar` 与 `ProgressArc` | 拖动滑条实时驱动进度条与环形进度 |
| 4 | **NumberFlow** | 居中 `NumberFlow` 动态数字 + `-10` / `Random` / `+10` 三按钮（窄屏 `< 180px` 缩写为 `-` / `Rnd` / `+`） | 数字平滑滚动与宽度弹簧过渡，`Random` 使用轻量确定性 PRNG 生成随机新值 |
| 5 | **Roller** | 居中 `Roller` 滚轮选择器（如 `15 Hz` / `30 Hz` / `60 Hz` / `120 Hz` / `Auto`） | 惯性拖动与吸附，实时显示当前选中项 |
| 6 | **List** | `ScrollView` + `Card` + 混合控件条目（`Switch` 开关行、`Slider` 调节行、带 `>` 箭头的 `ListItem` 选项行、`Button` 操作行）与 `Divider`，小图标收进主标题左侧同行，元素间距宽松透气 | 纵向惯性滚动/越界回弹/滚轮驱动；开关/滑条/按钮/列表项各自即时响应交互 |
| 7 | **Canvas** | `Card` 内嵌 `CustomCanvas` / `CustomInteractive`（L3 降层 L1 逃生舱）+ `Icon` 徽章 | 直接使用 `mcui::render::Canvas` 绘制极简可拖拽 2D 触控板/指针仪表，拖动实时反馈坐标/角度 |

* **滑动切页与手势仲裁红线**：
  * 在非水平拖拽控件区域（或 `Slider` / Page 6 内嵌 `Slider` / Page 7 `Canvas` 交互板未激活拖动时），水平滑动（`GestureType::kSwipe` 的左右方向，或水平拖动超过 `max(24, viewport.width * 0.12)` 且横向位移明显大于纵向位移）切换上一页/下一页，并触发 `SnapshotTransition`（`kSlideLeft` / `kSlideRight`）平滑过渡；同时支持键盘 `KeyCode::kLeft` / `kRight` 与点击底部圆点切页。
  * **严禁手势冲突**：指针落在任意 `Slider`（含 Page 6 列表内滑条）或 Page 7 `Canvas` 交互区并开始拖拽时，拖动归控件独占，绝不误触发切页；`Roller` 与 Page 6 `ScrollView` 纵向拖动时同样不误触发切页。

### 3.6 WASM 平台与画布工作台契约（`examples/gallery/platform/wasm/`）

* **C++ 导出函数（`extern "C" EMSCRIPTEN_KEEPALIVE`）**：
  * `int mcui_init(int width, int height, int corner_radius)`
  * `int mcui_resize(int width, int height, int corner_radius)`
  * `void mcui_pointer(int type, int x, int y, uint32_t timestamp_ms)`（`0=down, 1=move, 2=up`）
  * `void mcui_key(int key_code, int down, uint32_t timestamp_ms)`
  * `void mcui_wheel(int delta, uint32_t timestamp_ms)`
  * `int mcui_tick(uint32_t dt_ms)`（返回 `1` 表示本帧有新像素提交，`0` 表示 `kIdle`）
  * `const uint8_t* mcui_fb_ptr()` / `size_t mcui_fb_bytes()`
  * `const char* mcui_stats_json()`
  * `void mcui_set_page(int index)` / `void mcui_set_theme(int dark)`
* **网页悬浮屏工作台交互（`index.html` + `workbench.js`）**：
  * **默认亮色与同色白底融合**：`GalleryApp` 与网页默认启动为**亮色主题（Studio Paper，`DefaultLightTheme()`）**；亮色模式下网页背景与屏幕底色采用**完全一致的 `#F0F0F0`**（不人为拉灰区分，仅以极轻的 1px 细边与柔和阴影勾勒屏幕轮廓）；切换至暗色主题（Studio Graphite）时同步过渡至 `#101010` 暗色基调。**彻底移除顶栏分辨率读数、预设下拉框、圆角滑条、Dirty Rects 开关、外围点阵画布框、虚线边框与底部提示栏**，页面中仅保留一块轻盈居中悬浮的屏幕本体。
  * **默认现代 iPad 比例**：初始屏幕比例采用现代 iPad 横屏比例（约 `1.43:1`，如 `520×364` CSS px、圆角 `22px`，窄视口自动等比缩放适配），默认不再使用正圆屏。
  * **Hover 才显隐的边缘与圆角把手（缩放时始终居中）**：静止状态下所有调节把手完全隐藏（`opacity: 0`）；鼠标悬停到屏幕某条边（左/右/上/下边或四角）时，仅渐显对应的极简中性调节把手；鼠标悬停内侧圆角区时渐显 Figma 风格圆角圆点把手。拖拽任意边/角调整屏幕比例时，屏幕**始终保持视口正中对称缩放**（不偏移、不跳动）。
  * **无分辨率概念的 HiDPI 清晰渲染**：网页端不向用户暴露像素分辨率，只表达屏幕比例与视觉大小；`workbench.js` 自动按 `scale = min(devicePixelRatio || 1, 2)` 将当前屏幕 CSS 显示尺寸映射为高清晰度后端缓冲分辨率（必要时按 `kMaxWidth × kMaxHeight` 等比收敛，确保大屏与 Retina 屏下清晰锐利不发糊）。
  * **脏区增量上屏与中性灰阶滤镜**：`workbench.js` 每帧提交仅按 `dirty_rects` 增量拷贝与 `putImageData(..., x, y, w, h)` 局部上传脏区像素；`<canvas>` 保留 `filter: grayscale(1)` 以消除 RGB565 抗锯齿边缘的微弱偏色；滑页 `SnapshotTransition` 采用 `SampleMode::kNearest` 降低大尺寸软件双线性插值开销。
  * **自动化测试钩子**：保留轻量 `window.__mcui`（`resize(w, h, r)`、`setPage(i)`、`setTheme(dark)`、`stats()`）便于浏览器回归校验。

---

## 4. 边界条件与错误处理

1. **极端尺寸与圆角**：
   * 当画布缩至 `160×160` 且 `corner_radius = 80`（正圆）时，所有 6 页控件仍须严格约束在安全区内，零越界、零 `PageDiagnostics.dropped_cmds`、零崩溃。
   * 当快速连续拖拽改变尺寸时，`Resize` 内部须安全取消进行中的 `SnapshotTransition`（避免旧尺寸快照与新尺寸视口不匹配）、重置 `HitRegistry` 防止旧命中框残留、并对 `Compositor` 执行整帧刷新（`InvalidateAll()`）。
2. **动态内存边界**：
   * 库本体 `mcui::render` / `mcui::core` 热路径零隐式堆红线不变；`examples/gallery/` 允许使用自有成员缓冲（含 `OwnedSurface` / `StdHeapAllocator` 用于 `SnapshotTransition` 离屏快照与可选 TTF 缓存），但在 `Resize` 失败或分配失败时必须安全降级（跳过快照转场直接硬切页），严禁空指针解引用或未定义行为（`-fno-exceptions -fno-rtti`）。
3. **注释与代码规范**：
   * `backends/wasm/`、`tests/` 严格遵守 `AGENTS.md` §3.1（默认零注释，仅允许极简可验证不变量说明）。
   * `examples/gallery/` 允许编写简洁、准确的引导注释，帮助开发者理解如何将平台层对接到 `GalleryApp`。

---

## 5. 可执行验收标准（Acceptance Criteria）

Implementer 交付 `[HANDOFF]` 前必须实测以下全部检查并贴出真实输出：

1. **目录洁净检查**：
   * `examples/` 下仅存在 `examples/gallery/`，所有 15 个遗留示例目录已删净；`tests/` 中不再存在对 `examples/` 的任何 `#include` 引用。
2. **Headless 原生构建与全部单测（含新增 `WasmBackend::Resize` 与 `test_gallery_app`）**：
   ```sh
   cmake --preset headless
   cmake --build --preset headless --clean-first
   ctest --preset headless --output-on-failure
   ```
   * 必须零编译警告、全部单测 100% 通过。
   * `test_gallery_app` 直接链接 `gallery_app` 与 `mcui_wasm`（利用 `WasmBackend::Resize` 驱动多分辨率无头实测，不修改 `backends/headless/`），必须实测覆盖：全部 6 页渲染、至少 4 种视口/圆角组合（`240×240 r=120`、`320×240 r=0`、`240×320 r=24`、`640×360 r=16`）及最小尺寸边界（`160×160 r=80`）、运行时动态 `Resize`、主题切换、滑页与滑条拖拽，且每帧 `diagnostics.dropped_cmds == 0`、`diagnostics.dropped_hits == 0`、`diagnostics.dropped_slots == 0`。
3. **WASM 预设构建验收**：
   * 若本机尚未安装 `.tools/emsdk/`，先执行 `./tools/setup_emsdk.sh`，随后运行：
   ```sh
   source .tools/emsdk/emsdk_env.sh
   cmake --preset wasm
   cmake --build --preset wasm --clean-first
   ```
   * 必须零警告编出 `build/wasm/index.html`、`build/wasm/gallery_wasm.js`、`build/wasm/gallery_wasm.wasm` 与 `build/wasm/workbench.js`。
4. **注释与依赖红线检查**：
   * `backends/wasm/` 与 `tests/` 改动文件无废话注释/TODO/废弃代码；`include/mooncake_ui/` 与 `src/` 零改动（`git diff --name-only include/ src/` 为空）。
   * `examples/gallery/app/` 无任何 `emscripten` / `wasm_backend` / 硬件平台头文件引用。

---

## 6. 变更日志（Changelog）

* **2026-11-26（Accepted / Architect）**：完成阶段性终审（Headless 零警告 + 14/14 单测绿灯、WASM 预设零警告编出 4 产物、洁净室与红线核查通过），标记 `Accepted` 并归档至 `docs/specs/archive/`。
* **2026-11-26（List 页排版与混合控件条目打磨 / Sub-Architect）**：按 Owner 反馈修订 §3.5 Page 6 `List`：加大行间距与内边距，将小图标收进主标题左侧同行排布；将纯文字 `On/Off` 替换为真实的 `Switch` 开关行，并混合编排 `Slider` 调节行、带 `>` 箭头的 `ListItem` 选项行与 `Button` 操作行，同时确保列表内 `Slider` 拖动独占手势不误触发切页。
* **2026-11-26（扩展至 8 页组件画廊 / Sub-Architect）**：应 Owner 要求扩展 §2.2、§3.3、§3.5：新增 `examples/gallery/app/gallery_icons.h`（4-bit 抗锯齿 `AlphaMaskAsset` 图标）与 Page 6 `List`（`ScrollView` + `Card` + `ListItem` + `Divider` + `Icon`）、Page 7 `Canvas`（`CustomCanvas`/`CustomInteractive` + `Icon` 降层 L1 逃生舱演示），`kPageCount` 同步更新为 `8`，补充 `ScrollView` 滚轮/纵向手势与 `Canvas` 交互区手势仲裁约束。
* **2026-11-26（滤镜恢复与滑页采样优化 / Sub-Architect）**：按 Owner 反馈修订 §3.6：恢复 `<canvas>` 的 `filter: grayscale(1)` 以保证中性灰阶观感；保留脏区增量上屏并将 `SnapshotTransition` 设为 `SampleMode::kNearest` 减少大屏滑页软光栅开销。
* **2026-11-26（帧率与动效流畅度优化 / Sub-Architect）**：定位并修订 §3.6 高帧率上屏约束：消除 `workbench.js` 每帧全屏 3MB 拷贝 + 75 万像素 JS 逐像素改色循环 + 整屏 `putImageData` + `<canvas>` CSS `filter: grayscale(1)` 叠加开销，改为仅按 `dirty_rects` 局部增量拷贝/上屏；修复静止唤醒首帧 `dt=0` 丢帧问题并优化 `NumberFlow` 弹簧阻尼，消除窗口低帧率与数字滚动顿挫感。
* **2026-11-26（Blocker #3 裁决 / Sub-Architect）**：采纳方案 1 同步 §3.3 `FrameReport::dark_theme` 默认值为 `false`，与亮色默认启动主题（Studio Paper）保持一致。
* **2026-11-26（视觉细节微调 / Sub-Architect）**：根据 Owner 复测反馈微调 §3.4 与 §3.6：
  1. 默认主题改为亮色（Studio Paper），亮色下网页背景与屏幕底色统一为 `#F0F0F0`（不再区分灰白底）。
  2. 默认屏幕形态改为现代 iPad 横屏比例（约 `520×364` CSS px、圆角 `22px`），不再默认正圆屏。
  3. `MakeTheme()` 字体与 `SpringLayout` / `DrawControls` 控件尺寸改为按实际安全区空间成比例缩放（TTF 字号按 `short_side` 比例 2px 量化至 `title 16..58` / `body 12..40` / `caption 10..28`，`kGlyphCell >= 72`），解决大屏/HiDPI 下控件内字体偏小问题。
* **2026-11-26（Blocker #2 裁决 / Sub-Architect）**：采纳方案 2 修订 §3.4 与 §3.5：移除 Page 0 `Overview` 的 `WxH / R<r>` 像素分辨率副标题，改为简洁的主题名称副标题（`Studio Graphite` / `Studio Paper`），确保全页面彻底去除分辨率概念；内部尺寸与圆角数据继续由 `window.__mcui.stats()` 提供。
* **2026-11-26（UI/UX 体验打磨修订 / Sub-Architect）**：根据 Owner 实机试用反馈修订 §3.3、§3.5、§3.6：
  1. WASM 网页全面对齐 `docs/L3_DEFAULT_THEME.md` 中性配色与字体；删除顶栏分辨率/预设/圆角/Dirty 控件、外围画布框与虚线框，仅保留居中悬浮屏幕本体；改为鼠标 hover 边缘/圆角时才显示对应把手，且拖拽缩放全程保持居中。
  2. WASM 端去除“分辨率”概念，仅表达屏幕比例，内部自动按 HiDPI（`dpr <= 2`）映射清晰缓冲分辨率并将 `GalleryApp::kMaxWidth/kMaxHeight` 提升至 `1200×900`，彻底消除大屏/Retina 发糊问题。
  3. `examples/gallery/app/` 压缩底部页码指示点占比（`footer` 8–14px、圆点 3–5px），并为 Page 4 `NumberFlow` 全尺寸常驻 `Random` 随机按钮。
* **2026-11-26（Blocker #1 裁决 / Sub-Architect）**：采纳方案 1 修订 §3.1：保持 `WasmBackend` 通用尺寸范围，明确 `-fno-exceptions` 下采用 `std::nothrow` 无异常分配与溢出检查；当尺寸非法、字节数溢出或分配失败时 `WasmBackend::Resize` 返回 `false` 并完整保留原 `caps_`、帧缓冲、`dirty_rects_` 与 `ChannelBus`，为 §4.2 失败降级提供完整契约。
* **2026-11-26（前置预审修订 / Sub-Architect）**：
  1. 补齐 `examples/gallery/app/inter_tight_ttf.h`（删旧 `examples/` 前复制自 `examples/shared/media_ttf.h`，命名为 `mcui::gallery::kInterTightTtf`），彻底消除 `examples/gallery/` 的 TTF 字体来源缺失与跨目录引用隐患。
  2. 核对 `Inter Tight` 内嵌子集 `cmap` 未包含 `×`（`U+00D7`），裁决 Page 0 尺寸副标题及全画廊文案统一使用可打印 ASCII（如 `240x240 / R120`），保证 `MCUI_RENDER_TTF=ON/OFF` 双模式零缺字。
  3. 明确 `Init`/`Resize` 调用顺序与 `std::optional<render::Compositor>` 重建不变量，并明确 `test_gallery_app` 直接链接 `gallery_app` + `mcui_wasm`（不改动 `backends/headless/`）。
* **2026-11-26**：初版冻结为 `Ready`（Architect）。明确先迁移测试字体夹具并彻底清空旧 `examples/`，在不修改 `mcui::kit` 公开 API 的前提下落地 `examples/gallery/app/`（6 页极简组件画廊 + 百分比/弹簧布局 + 圆角掩码）与 `examples/gallery/platform/wasm/`（可拖拽缩放分辨率与圆角的画布工作台）。
