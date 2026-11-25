# L3 默认主题与控件样式规范（`mcui::kit`）

> **适用范围声明**：本文档**仅描述 `mcui::kit`（L3）内置默认皮肤**（`DefaultDarkTheme` 与 `DefaultLightTheme`）的色彩 Token、字体、图标与控件几何规范。L1（`mcui::render`）与 L2（`mcui::core`）不绑定任何视觉语言；使用 L3 时也可通过替换 `Theme` 或 `StyleHooks` 完全自定义外观。

## 1. 默认皮肤基调：中性、克制、百搭

`mcui::kit` 默认主题（暗色 **Studio Graphite** / 亮色 **Studio Paper**）追求克制的中性工具美学，方便宿主只改 `Theme::accent` 即可快速适配品牌色：

1. **大面克制，小点利落**：大面积容器与切换槽（`Card`、`ListItem`、`SegmentedControl`）采用柔和的中性灰阶抬升（Tonal Elevation），避免大片黑白强反转色块造成刺眼观感。
2. **状态反馈清晰直接**：主操作按钮（`ButtonVariant::kPrimary`）与小面积活动状态控件（`Switch` 开启态、`Slider` 已填充轨、`ProgressBar`、`ProgressArc`）直接使用 `accent`（配 `on_accent` 反色前景），确保明暗双模式下状态一目了然。
3. **对齐与留白优先于装饰**：依赖 **4px 栅格**、清晰字号对比与呼吸留白建立层次，不堆砌粗边框与多余分隔线。

## 2. 色彩 Token（RGB565 无色偏校准）

MCU 面板普遍采用 RGB565（5-6-5 位色深），绿色通道比红蓝多 1 bit。默认中性灰阶统一选取 `R5 == G6/2 == B5`（8-bit 8 的倍数），避免在真实 IPS/OLED 屏幕上泛绿或泛紫：

| Token | `DefaultDarkTheme`（Studio Graphite） | `DefaultLightTheme`（Studio Paper） | 语义用途 |
| :--- | :--- | :--- | :--- |
| `bg` | `#101010` | `#F0F0F0` | 画布底层 |
| `surface` | `#181818` | `#F8F8F8` | 卡片、列表项、按钮与输入表面 |
| `surface_pressed` | `#282828` | `#E8E8E8` | 按压态、亮色分段底槽 |
| `border` | `#282828` | `#E0E0E0` | 1px 轻描边与分割线 |
| `accent_muted` | `#303030` | `#E0E0E0` | 轨道底槽、暗色分段浮起胶囊 |
| `disabled` | `#505050` | `#B0B0B0` | 禁用态文字、图标与边框 |
| `text_secondary` | `#888888` | `#686868` | 副标题、次要数值、单位、chevron |
| `text_primary` | `#E8E8E8` | `#181818` | 主标题、正文、常规图标 |
| `accent` | `#E8E8E8` | `#202020` | 主按钮、开关开启、滑条/进度填充 |
| `on_accent` | `#101010` | `#F8F8F8` | `accent` 底上的反色前景与开关圆球 |
| `focus_ring` | `#787878` | `#888888` | 按键/旋钮焦点外环 |

* **语义色规矩**：绿/琥珀/红等语义色仅在具体业务控件需要表达状态时通过局部覆写使用，不污染默认底板。
* **对比度底线**：`text_primary` 与 `surface`/`bg` 对比度 `>= 7:1`（AAA）；`text_secondary` 与 `surface` 对比度 `>= 4.5:1`（AA）。

## 3. 字体与图标参考（默认示例配字）

* **字体（Google Fonts SIL OFL 1.1）**：经 `tools/asset_baker/bake_font.py` 烘焙为 4-bit 抗锯齿 `mcui::render::BitmapFont`（或开启 `MCUI_RENDER_TTF` 后绑定 `title_ttf`/`body_ttf`/`caption_ttf`）。
  * 推荐配字：**`Inter Tight`**（默认主字，适合紧凑小屏）、`Geist`（仪表/设置）、`Instrument Sans`（通用消费硬件）、`DM Sans`（亲和交互）。
  * 三档字号阶梯：`kTitle`（18px Medium）、`kBody`（13–14px Regular）、`kCaption`（11px Regular）；内置 5×7 点阵字仅作 `font == nullptr` 时的最小依赖兜底。
  * 排版底线：双行 `ListItem` 主副标题间距 `>= 3px`，文本严格约束在控件内边距内，避免溢出重叠。
* **图标（[Tabler Icons](https://github.com/tabler/tabler-icons)，MIT License）**：
  * 经 `tools/asset_baker/bake_icon.py` 烘焙为 `16×16` 或 `20×20` 4-bit `mcui::render::AlphaMaskAsset`；同一界面内保持 `outline`（2px 线宽）或 `filled` 视觉重量一致，颜色继承同级文字 Token。

## 4. 默认控件几何与形态约束

* **4px 栅格**：默认 `padding = 10`、`gap = 8`，可点击控件默认高度 `>= 34px`，双行 `ListItem` 默认高度 `>= 48px`。
* **圆角阶梯（操作控件全圆角，大块容器温和收敛）**：
  * **全圆角胶囊（`height / 2`）**：`Button`（含主/次按钮及焦点环）、`SegmentedControl`（外框与选中滑块）、`Switch`、`ProgressBar`、滚动条。
  * **收敛圆角**：`ListItem`（`radius = 8`）、`Card`（`radius = theme.radius + 2`，默认 `10`）。
* **核心控件形态**：
  * **`Button`**：全圆角胶囊，区分 `kSecondary`（`surface` + 1px `border` + `text_primary`）与 `kPrimary`（`accent` 填充 + `on_accent` 文字）；长按进度条水平内缩避开左右半圆弧。
  * **`SegmentedControl`**：灰槽浮起柔和胶囊——暗色为 `surface` 槽 + `accent_muted` 胶囊；亮色为 `surface_pressed` 槽 + `surface` 胶囊（配 1px `border`）。
  * **`Switch`**：`42×24` 胶囊，滑块直径 `height - 6`；开启态用 `accent` 轨道 + `on_accent` 圆球，关闭态用 `accent_muted` 轨道（亮色圆球配 1px `border`）。
  * **`Slider`**：`4px` 细轨道（`accent_muted` 底槽 + `accent` 已填充轨）+ `14px` 圆柄（拖拽态加深为 `accent` 描边）。
  * **`ListItem`**：温和圆角行容器，左图标 + 中间主/副标题（间距 `>= 3px`）+ 右侧次要文本与 `1px` 抗锯齿 chevron（`>`）。
  * **`Roller` / `NumberFlow`**：沿用主题文字/选中高亮与 `MotionMode` 动效约定，可通过 `StyleHooks` 独立覆写绘制。
