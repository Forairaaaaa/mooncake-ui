# Spec 10: Studio 中性设计系统、`SegmentedControl`、抗锯齿字体/图标烘焙管线与视觉升级

* **Spec 编号**：`10-studio-design-system`
* **状态**：`Accepted`
* **目标阶段**：v0.4（落地 `docs/DESIGN_SYSTEM.md` 的 Soft Tonal Studio 审美体系与开源字体/图标管线）
* **依赖的已验收 Spec**：`docs/specs/archive/01`–`09`（均已 `Accepted`）
* **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/ARCHITECTURE.md`、`docs/DESIGN_SYSTEM.md`
* **编码约束提醒**：Google C++20（`-fno-exceptions -fno-rtti`）、`snake_case.h/.cc`、**非 `examples/` 严禁写任何注释**、核心层零动态堆分配、严禁引入 GPL 依赖。**本 Spec 涉及核心视觉升级，交付前须使用 `$impeccable` 对 Headless 截图执行 `critique` / `audit` / `polish` 审查。**

## 1. 范围与非目标

### 本阶段必须交付
1. **Soft Tonal Studio 双主题与 `Theme` Token 升级（`mcui::kit`）**：
   * 升级 `DefaultDarkTheme()` 为 **Studio Graphite**（柔和 RGB565 无色偏中性灰阶，单主锚点 `accent`/`on_accent`），新增 `DefaultLightTheme()`（**Studio Paper**）。
   * `Theme` 结构体末尾追加 `on_accent` 与 `caption_font`，更新默认圆角与尺寸 Token 对齐 `docs/DESIGN_SYSTEM.md`（`radius = 8`、`padding = 10`、`gap = 8`、`button_height = 34`、`switch_width = 42`、`switch_height = 24`、`progress_height = 6`）。
2. **`Button` 双变体、`SegmentedControl` 控件与 Soft Tonal 样式精修（`mcui::kit`）**：
   * `ButtonProps` 末尾追加 `ButtonVariant variant = ButtonVariant::kSecondary;`（支持 `kSecondary` 表面态与 `kPrimary` 全页唯一主锚点）。
   * 新增 `SegmentedControl`（分段胶囊切换控件，Premotio 风格核心控件）：支持触摸点选任意段、实体键/旋钮左右切换、焦点环与零堆分配 `Binding<int>` 绑定；`StyleHooks` 末尾追加 `draw_segmented`（默认 `nullptr`）。
   * 精修 `default_styles.cc`：
     * **胶囊优先**：`DrawButton`（含主/次按钮与焦点外环）和 `DrawSegmented`（外框、内部选中滑块与焦点外环）均为全圆角胶囊（`min(w, h) / 2`），按钮长按进度条水平内缩避让左右半圆弧；`Card`（`radius + 2`）与 `ListItem`（`radius`）保留温和收敛圆角。
     * **大面克制、小点利落（Balanced Studio）**：`SegmentedControl` 保持灰槽浮起柔和胶囊（暗色深槽中灰胶囊、亮色浅灰槽纯白胶囊），避免大片黑白反转夹击；同时放开小面积功能状态件——`Switch` 开启态、`Slider` 已填充轨道、`ProgressBar` 及实时信号波形使用 `accent`，保证明暗双模式下状态通透有精神且支持一键换色；`DrawListItem` 主副标题保持 `>= 3px` 垂直间距；`FaceFor(TextRole::kCaption)` 优先使用 `theme.caption_font`。
3. **Google Fonts（TTF/OTF）与 Tabler Icons 离线烘焙增强（`tools/asset_baker/`）**：
   * 扩展 `tools/asset_baker/bake_font.py`：保留既有零依赖 `bdf` / `json` 模式，新增 `--format ttf`（使用 Pillow `PIL.ImageFont` 光栅化 TTF/OTF 为 1/4-bit `BitmapFont`，支持 `--size` 与 `--charset` 默认 ASCII `32-126`；宿主机未装 Pillow 时给出清晰提示并返回非零退出码）。
   * 离线烘焙真实 Google Fonts **Inter Tight**（OFL-1.1，11px Caption / 14px Body / 18px Title，4-bit AA）与 **Tabler Icons**（MIT License，16×16 4-bit 抗锯齿，4–6 个音频/设置图标，按低分辨率观感与整体一致度选用 `outline` 或 `filled`）至 `examples/shared/studio_fonts.h` 与 `examples/shared/studio_icons.h`，并在 `examples/shared/THIRD_PARTY_LICENSES.md` 完整记录 Inter Tight（OFL-1.1）与 Tabler Icons（MIT）的来源与版权声明。
4. **示例升级与 `$impeccable` 视觉验收**：
   * 升级 `examples/l3_settings_demo/main.cc`：接入 `studio_fonts.h` + `studio_icons.h` + `SegmentedControl` + `Primary` 按钮，辅助波形使用柔和 `text_secondary`（静音基线 `border`），同时渲染导出 **Studio Dark** 与 **Studio Light** 两套完整状态快照（含初始、聚焦、滚动、按压）。
   * 升级 `examples/shared/m5unified_demo_page.h`：接入 Studio Graphite 主题、抗锯齿字体、Tabler Icons 图标与 `SegmentedControl`，确保 M5Stack Core2 实机观感与 320×240 排版达到温润克制的 Studio 级精致度。
   * 导出快照后使用 **`$impeccable`** 审查并打磨视觉细节，确保柔和灰阶层次、单主锚点聚焦感、对比度、间距、对齐、无截断与 RGB565 灰阶纯净度全部达标。

### 本阶段明确不做（Non-Goals）
* 不引入运行时 TTF/FreeType 矢量渲染引擎或动态堆分配。
* 不烘焙完整 CJK 汉字库（本阶段仅烘焙 ASCII `32–126` + 常用符号，控制 Flash 增量在轻量级范围内）。
* 不破坏既有 `StyleHooks` 位置式初始化兼容或三层单向依赖方向。

## 2. 目录与文件清单

```text
mooncake-ui/
├── include/mooncake_ui/kit/
│   ├── theme.h                             (更新: Soft Tonal Studio 默认值、on_accent、caption_font、DefaultLightTheme())
│   ├── style.h                             (更新: ButtonVariant、SegmentedControlProps/Result、StyleHooks::draw_segmented)
│   └── builder.h                           (更新: 新增 SegmentedControl 方法)
├── src/kit/
│   ├── theme.cc                            (更新: 实现 DefaultDarkTheme() 与 DefaultLightTheme())
│   ├── default_styles.cc                   (更新: Soft Tonal 精修、全圆角胶囊按钮/分段、温和开关/滑条、ListItem 行距 >= 3px、caption_font)
│   └── builder.cc                          (更新: 实现 SegmentedControl 交互、命中与绘制)
├── tools/asset_baker/
│   └── bake_font.py                        (更新: 新增 --format ttf、--size、--charset，保持 bdf/json 零依赖)
├── examples/
│   ├── shared/
│   │   ├── THIRD_PARTY_LICENSES.md         (新增: Inter Tight OFL-1.1 与 Tabler Icons MIT 声明)
│   │   ├── studio_fonts.h                  (新增: bake_font.py 生成的 Inter Tight 11/14/18px 4-bit 字库，0 注释)
│   │   ├── studio_icons.h                  (新增: bake_icon.py 生成的 Tabler Icons 16x16 4-bit 图标，0 注释)
│   │   └── m5unified_demo_page.h           (更新: 接入 Studio 主题、抗锯齿字体、Tabler 图标与 SegmentedControl)
│   └── l3_settings_demo/main.cc            (更新: 输出 Dark/Light 双主题 Studio 演示与滚动/聚焦快照)
└── tests/unit/
    ├── test_kit.cc                         (更新: DefaultDarkTheme/DefaultLightTheme、ButtonVariant、SegmentedControl、Soft Tonal 渲染、caption_font、ListItem 行距回归测试)
    └── test_bake_font.py                   (新增: 验证 bake_font.py CLI 与生成头文件)
```

## 3. 冻结的公开 API 与核心不变量

### 3.1 `Theme` 与双预设（`include/mooncake_ui/kit/theme.h`）

`Theme` 保留全部既有字段顺序，更新默认值为 Studio Graphite（精确 RGB565 无色偏柔和灰阶），并在末尾追加 `on_accent` 与 `caption_font`：

```cpp
struct Theme {
  render::Color bg = render::Color::FromHex(0x101010);
  render::Color surface = render::Color::FromHex(0x181818);
  render::Color surface_pressed = render::Color::FromHex(0x282828);
  render::Color accent = render::Color::FromHex(0xe8e8e8);
  render::Color accent_muted = render::Color::FromHex(0x303030);
  render::Color border = render::Color::FromHex(0x282828);
  render::Color focus_ring = render::Color::FromHex(0x787878);
  render::Color text_primary = render::Color::FromHex(0xe8e8e8);
  render::Color text_secondary = render::Color::FromHex(0x888888);
  render::Color disabled = render::Color::FromHex(0x505050);

  const render::BitmapFont* title_font = nullptr;
  const render::BitmapFont* body_font = nullptr;
  uint8_t title_scale = 2;
  uint8_t body_scale = 1;
  uint8_t caption_scale = 1;

  int16_t radius = 8;
  int16_t padding = 10;
  int16_t gap = 8;
  int16_t button_height = 34;
  int16_t slider_height = 28;
  int16_t switch_width = 42;
  int16_t switch_height = 24;
  int16_t progress_height = 6;
  int16_t divider_thickness = 1;

  render::Color on_accent = render::Color::FromHex(0x101010);
  const render::BitmapFont* caption_font = nullptr;
};

Theme DefaultDarkTheme();
Theme DefaultLightTheme();
```

* `DefaultLightTheme()` 对应 `docs/DESIGN_SYSTEM.md` §2 的 **Studio Paper** 精确 RGB565 无色偏柔和色板（`bg = 0xf0f0f0`、`surface = 0xf8f8f8`、`surface_pressed = 0xe8e8e8`、`accent = 0x202020`、`on_accent = 0xf8f8f8`、`accent_muted = 0xe0e0e0`、`border = 0xe0e0e0`、`focus_ring = 0x888888`、`text_primary = 0x181818`、`text_secondary = 0x686868`、`disabled = 0xb0b0b0`）。

### 3.2 `ButtonVariant` 与 `SegmentedControl`（`include/mooncake_ui/kit/style.h`、`builder.h`）

```cpp
enum class ButtonVariant : uint8_t {
  kSecondary = 0,
  kPrimary = 1,
};
```

在 `ButtonProps` 末尾追加：
```cpp
  ButtonVariant variant = ButtonVariant::kSecondary;
```

新增分段控件结构体：
```cpp
struct SegmentedControlProps {
  core::WidgetId id = core::kInvalidWidgetId;
  const char* const* options = nullptr;
  std::size_t option_count = 0;
  core::Binding<int> selected{};
  bool enabled = true;
  int16_t width = 0;
  int16_t height = 0;
};

struct SegmentedControlResult {
  int selected = 0;
  bool changed = false;
  bool focused = false;
};
```

在 `StyleHooks` 最末尾追加（位于 `draw_scrollbar` 之后，默认 `= nullptr`）：
```cpp
  void (*draw_segmented)(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                         const SegmentedControlProps& props, const SegmentedControlResult& state,
                         const Theme& theme, void* user_data) = nullptr;
```

在 `PageBuilder` 新增：
```cpp
  SegmentedControlResult SegmentedControl(const SegmentedControlProps& props);
```

* **`SegmentedControl` 交互与 Soft Tonal 绘制不变量**：
  * 当 `option_count == 0 || options == nullptr` 时返回 `{0, false, false}` 且不产生绘制指令。
  * 当前值从 `props.selected.Get()` 读取并钳位至 `[0, option_count - 1]`。
  * `enabled == true` 时：
    * **触摸点按**：收到 `kTap` 且点位于 `route.hit_rect` 内时，按水平等分段宽度计算目标索引 `idx = clamp((pos.x - rect.x) * option_count / rect.width, 0, option_count - 1)`；若 `idx != current`，写入 `props.selected.Set(idx)` 并置 `changed = true`。
    * **焦点按键与旋钮**：当 `route.focused == true` 时，收到 `kKeyDown`（`kLeft`/`kRight`）或 `kEncoderDelta` 时按步长移动索引并钳位至 `[0, option_count - 1]`，变化时写入 `props.selected.Set(next)` 并置 `changed = true`。
  * **Soft Tonal 胶囊绘制**：默认高度取 `DefaultSize(props.height, theme_.button_height)`；外框与内部选中块均采用**全圆角胶囊**（外框 `radius = std::min(rect.width, rect.height) / 2`，内部留 `2px` 间隙，选中段 `radius = std::min(active.width, active.height) / 2`）。判定 `dark = theme.bg.r < theme.text_primary.r`：
    * 暗色模式：槽底 `theme.surface` + 1px `theme.border`，选中胶囊 `theme.accent_muted` 填充；
    * 亮色模式：槽底 `theme.surface_pressed` + 1px `theme.border`，选中胶囊 `theme.surface` 填充 + 1px `theme.border`。
    * 选中段文字使用 `props.enabled ? theme.text_primary : theme.disabled`，未选中段使用 `props.enabled ? theme.text_secondary : theme.disabled`，聚焦时绘制同圆角 `focus_ring`，全部调用计入 `dropped_cmds`。

### 3.3 默认样式精修不变量（`src/kit/default_styles.cc`）

* `FaceFor(TextRole::kCaption)`：当 `theme.caption_font != nullptr` 时返回 `{theme.caption_font, 1}`，否则回退 `{theme.body_font, theme.caption_scale}`。
* `DrawButton`：
  * 统一采用**全圆角胶囊**（外轮廓 `radius = std::min(rect.width, rect.height) / 2`，`kPrimary` 聚焦内缩后的 `face` 取 `std::min(face.width, face.height) / 2`）；长按进度条水平内缩取 `std::min<int>(radius, (rect.width - 1) / 2)`，确保不顶出胶囊底角圆弧。
  * `kPrimary`（全页唯一高对比锚点）：`fill = props.enabled ? (state.pressed ? theme.text_secondary : theme.accent) : theme.disabled`，文字颜色 `theme.on_accent`，不画多余外边框。
  * `kSecondary`：保持表面底 `state.pressed ? theme.surface_pressed : theme.surface` + 1px 边框 + `text_primary` 文字。
* `DrawSwitch`（放开开启态 `accent`，兼顾关闭态清晰度）：
  * 开启且启用态：轨道使用 `theme.accent`，圆球使用 `theme.on_accent`（明暗双模式下均干脆利落）。
  * 关闭且启用态：轨道 `state.pressed ? theme.surface_pressed : theme.accent_muted`；暗色圆球 `theme.text_secondary`；亮色圆球 `theme.surface` 并加 1px `theme.border` 细腻描边（解决亮色关闭态圆球发虚问题）。
  * 禁用态：轨道 `theme.disabled`，圆球（暗色 `theme.surface_pressed`，亮色 `theme.surface`）。
* `DrawSlider`（细轨道放开 `accent`，圆柄清晰有手感）：
  * 轨道粗细收敛为 `std::min(4, cross_size)`，底槽 `theme.accent_muted`，已填充轨道使用 `props.enabled ? theme.accent : theme.disabled`。
  * 圆柄直径 `std::min({14, main_size, cross_size})`，启用态：暗色填充 `theme.text_primary`（拖拽态 1px `theme.border` 描边）；亮色填充 `theme.surface` 并带 1px `theme.text_secondary` 描边（拖拽态加深为 `theme.accent` 描边，立体清晰不发闷），禁用态 `theme.disabled`。
* `DrawListItem`：有副标题时主标题与副标题之间强制留 **`3px`** 垂直间距（`const int line_gap = has_subtitle ? 3 : 0;`），整体在 `rect.height` 内垂直居中，避免字形上下粘连。
* **示例实时信号波形**：`examples/l3_settings_demo/main.cc` 与 `examples/shared/m5unified_demo_page.h` 中的活动信号波形/指示条使用 `theme.accent`（静音底线保持 `theme.border`），让实时反馈干脆利落。

## 4. 边界条件与错误处理

* `SegmentedControl` 的 `option_count == 1`、`rect.width < option_count` 或 `options[i] == nullptr` 时均不得除零或空指针解引用。
* `bake_font.py` 的 `--format ttf` 若缺少 Pillow，必须以清晰错误消息退出（提示安装 `pillow`），不得影响既有 `bdf`/`json` 零依赖工作流。
* 生成的 `studio_fonts.h`、`studio_icons.h` 以及所有非 `examples/` 源码严格保持 **0 注释**；核心库保持 **0 动态堆分配**；`-Wall -Wextra -fno-exceptions -fno-rtti` 零警告。

## 5. 验收标准（Acceptance Criteria）

1. **编译与红线**：
   * `headless` 与 `wasm` 干净重编零警告；`ctest --preset headless` 全绿（含 ASan/UBSan）；Python 烘焙单测全绿。
   * 非 `examples/` 全部 C/C++ 文件及 `studio_fonts.h` / `studio_icons.h` 均 **0 条注释**；核心三层 **0 动态堆分配**。
   * `examples/shared/THIRD_PARTY_LICENSES.md` 完整记录所用开源字体与图标的协议与来源。
2. **功能与单测**：
   * `test_kit` 覆盖 `DefaultDarkTheme` / `DefaultLightTheme` 关键 Token、`ButtonVariant::kPrimary` 渲染、`SegmentedControl` 触屏分段点击 / 焦点左右键与旋钮切换 / 边界钳位 / 禁用态、`caption_font` 优先解析，以及 `ListItem` 双行垂直间距 `>= 3px`。
3. **视觉与 `$impeccable` 验收**：
   * 运行 `l3_settings_demo` 导出 **Studio Dark** 与 **Studio Light** 双主题 PNG 快照。
   * 调用 **`$impeccable`** 对照 `docs/DESIGN_SYSTEM.md` 审查导出截图，重点确认已消除“高对比度主题”观感、单主锚点层次清晰、亮色分段“灰槽白胶囊”与暗色分段“深槽灰胶囊”质感自然。
   * 若 OrbStack 容器可用，验证 `idf.py build`（`esp32`）与 `pio run -e m5stack-core2` 零警告通过。

## 6. 变更日志（Changelog）

* **2026-11-21（Accepted）**：架构与视觉复核通过（`headless` / `wasm` 零警告、`ctest` 11/11 全绿、Python 烘焙测试全绿、0 注释、核心层 0 堆分配、板端双工具链零警告、目视核对 Rev 4 双主题总览图确认大面柔和 Tonal 层次与小点利落 Accent 状态反馈平衡到位）。
* **2026-11-21（Rev 4 — Balanced Studio 收放平衡）**：在保留 Rev 3 柔和底色、克制 `focus_ring` 及灰槽浮起 `SegmentedControl` 的前提下，解决亮色模式下开关、滑条与实时波形被压得过灰发闷的问题：放开小面积强状态控件（`Switch` 开启态、`Slider` 已填充轨、实时波形）回归 `theme.accent` / `on_accent`，同时为亮色关闭态开关圆球与滑条圆柄补足清晰细腻的 1px 描边。
* **2026-11-21（Rev 3 — Soft Tonal Studio 去高对比化）**：解决 Rev 2 画面像“高对比度无障碍主题”的问题，全面收紧强调色使用：（1）柔化 `DefaultDarkTheme`（`bg #101010`、`surface_pressed #282828`、`text_primary/accent #E8E8E8`、`focus_ring #787878`）与 `DefaultLightTheme`（`border #E0E0E0`、`text_primary #181818`、`accent #202020`、`focus_ring #888888`）；（2）落实单主锚点原则——仅 `ButtonVariant::kPrimary` 使用高对比 `accent`/`on_accent`，`SegmentedControl` 改为灰槽浮起柔和胶囊（暗色中灰、亮色纯白），`Switch` 改为克制中性灰轨道 + 亮圆球，`Slider` 填充轨与示例波形退回 `text_secondary` 柔和中灰。
* **2026-11-21（Rev 2 — 视觉打磨迭代）**：根据实拍快照复核与 Premotio 风格对齐，同步修订 `docs/DESIGN_SYSTEM.md` 与本 Spec：（1）`DrawButton`（主/次按钮与焦点环）及 `DrawSegmented`（外框、选中滑块与焦点环）升级为**全圆角胶囊**（`min(w, h) / 2`），按钮长按进度条内缩避让左右圆弧，`Card`/`ListItem` 保留温和收敛圆角；（2）`studio_icons.h` 与 `THIRD_PARTY_LICENSES.md` 图标源由 Material Symbols 切换为 **Tabler Icons（MIT License）**，按 16×16 低分辨率观感与整体视觉一致性选用合适变体。
* **2026-11-21（Rev 1）**：基于 `docs/DESIGN_SYSTEM.md` 冻结 Spec 10（Studio 双主题、RGB565 无色偏灰阶、`ButtonVariant`、`SegmentedControl`、默认样式精修、TTF 烘焙管线与 `$impeccable` 视觉验收），状态设为 `Ready`。
