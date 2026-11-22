# mooncake-ui 设计系统与审美规范（Soft Tonal Studio）

本文件定义 `mooncake-ui` 默认 L3 UI Kit（`mcui::kit`）的视觉基调、Token 规矩、字体与图标选型及视觉验收标准。所有涉及 `mcui::kit` 默认样式与示例界面的 Spec 和实现必须遵循本规范。

## 1. 审美定位：柔和中性、克制、百搭（Soft Tonal Studio）

参考 [Premotio](https://app.premotio.com/) 工作室编辑器的界面语言，`mooncake-ui` 默认 UI Kit 追求**温润克制的中性工具美学**：

1. **大面克制，小点利落（Balanced Studio Hierarchy）**：大面积容器、面板与分段切换（`Card`、`ListItem`、`SegmentedControl`）采用柔和的中性灰阶抬升（Tonal Elevation），避免顶部与底部同时出现大片黑白反转色块造成“高对比度无障碍主题”观感。
2. **该亮就亮，不刻意打压状态反馈**：主操作按钮（`ButtonVariant::kPrimary`）以及小面积、强状态语义的活动控件（`Switch` 开启态、`Slider` 已填充轨、`ProgressBar`、实时信号波形）**直接放开使用 `accent`**，确保明暗双模式下状态干脆利落、通透有精神；用户想自定义风格时，只需替换 `Theme::accent`（与 `on_accent`）即可一键让整套交互控件联动换色。
3. **对齐与节奏优先于装饰**：不堆砌厚边框、杂色图标或多余装饰线，靠 **4px 栅格**、清晰字号对比、左名右值对齐与呼吸留白建立高级感。

## 2. 色彩系统（Soft Tonal Neutral，RGB565 无色偏校准）

MCU 面板普遍使用 RGB565（5-6-5 位色深），绿色通道比红蓝多 1 bit。默认中性灰阶**必须选取 `R5 == G6/2 == B5`（8-bit 8 的倍数）的精确灰阶**，避免在真实 IPS/OLED 屏幕上出现泛绿或泛紫偏色：

| Token | `DefaultDarkTheme`（Studio Graphite） | `DefaultLightTheme`（Studio Paper） | 语义用途 |
| :--- | :--- | :--- | :--- |
| `bg` | `#101010` | `#F0F0F0` | 柔和画布底层 |
| `surface` | `#181818` | `#F8F8F8` | 卡片、列表项、按钮与输入表面 |
| `surface_pressed` | `#282828` | `#E8E8E8` | 按压态、亮色分段底槽 |
| `border` | `#282828` | `#E0E0E0` | 极轻 1px 发丝描边与分割线 |
| `accent_muted` | `#303030` | `#E0E0E0` | 轨道底槽、暗色分段浮起胶囊 |
| `disabled` | `#505050` | `#B0B0B0` | 禁用态文字、图标与边框 |
| `text_secondary` | `#888888` | `#686868` | 副标题、次要数值、单位、chevron |
| `text_primary` | `#E8E8E8` | `#181818` | 主标题、正文、常规图标 |
| `accent` | `#E8E8E8` | `#202020` | 主按钮（`kPrimary`）、开关开启、滑条/进度填充、实时活动指示 |
| `on_accent` | `#101010` | `#F8F8F8` | `accent` 实体底上的反色文字与开关圆球 |
| `focus_ring` | `#787878` | `#888888` | 克制柔和的实体按键/旋钮焦点外环 |

* **语义色规矩**：成功（绿）、警告（琥珀）、危险（红）仅在具体业务控件需要表达状态时通过 `color_override` 局部使用，不得污染默认主题底板。
* **对比度底线**：`text_primary` 与 `surface`/`bg` 对比度 `>= 7:1`（AAA 级）；`text_secondary` 与 `surface` 对比度 `>= 4.5:1`（AA 级）。

## 3. 字体体系（Google Fonts OFL 1.1）

所有开源字体均选用 [Google Fonts](https://fonts.google.com/) **SIL Open Font License 1.1** 字体，经离线烘焙为 4-bit 抗锯齿 `mcui::render::BitmapFont` 使用：

| 字体 | 风格定位 | 推荐场景 |
| :--- | :--- | :--- |
| **`Inter Tight`**（默认主字） | 紧凑、干净、现代感强 | 默认 UI Kit、编辑器、工具栏、320×240 小屏高密度界面 |
| **`Geist`** | 理性、清晰、精密 | 设置面板、仪器仪表、数据控件 |
| **`Instrument Sans`** | 精致、现代、略带人文气质 | 按钮、列表、通用消费硬件界面 |
| **`DM Sans`** | 柔和、亲切、圆润 | AI 伴侣、友好型交互界面 |
| **`Newsreader`** / **`Instrument Serif`** | 温暖典雅 / 高对比设计感 | 仅限 `>= 20px` 欢迎语与展示大标题（禁止用于小号正文） |

### 排版硬规矩
* **三档字号阶梯**：`kTitle`（18px Medium）、`kBody`（13–14px Regular）、`kCaption`（11px Regular），对应 `Theme::title_font`、`body_font`、`caption_font`。
* **禁止默认回退点阵字**：内置 5×7 点阵字仅作 `font == nullptr` 的最小依赖降级兜底，默认示例与视觉验收必须启用 4-bit 抗锯齿烘焙字体。
* **行距与截断**：双行 `ListItem` 主副标题之间垂直间距 **`>= 3px`**；严禁正文全大写（ALL CAPS）；文本绘制必须约束在控件内边距矩形内，禁止溢出重叠。

## 4. 图标体系（Tabler Icons，MIT License）

* 统一选用 [Tabler Icons](https://github.com/tabler/tabler-icons)（MIT License，与本仓库协议完全一致），禁止手绘粗糙像素图标充当默认 UI 图标。
* **选型规矩**：按界面语境与低分辨率可读性选用 `outline`（统一 2px 线宽）或 `filled` 变体，确保同一界面内视觉重量一致，离线烘焙为 `16×16` 或 `20×20` 的 4-bit `mcui::render::AlphaMaskAsset`。
* **颜色规矩**：图标颜色必须继承同级文字 Token（主态 `text_primary`、次态 `text_secondary`、反色 `on_accent`、禁用 `disabled`），保持与文字视觉重量一致。

## 5. 控件与几何栅格规矩（胶囊优先 + Soft Tonal 层次）

* **4px 栅格**：所有默认内边距、控件间距与高度尽量对齐 4px/2px 节奏（默认 `padding = 10`、`gap = 8`）。
* **圆角阶梯（参考 Premotio：操作控件全圆角，大块容器温和收敛）**：
  * **全圆角胶囊（`height / 2`）**：`Button`（含主/次按钮及焦点外环）、`SegmentedControl`（外框与内部选中滑块均为全圆胶囊）、`Switch`、`ProgressBar`、滚动条。
  * **收敛圆角（容器与多行结构）**：`ListItem`（`radius = 8`）、`Card`（`radius = theme.radius + 2`，默认 `10`），在紧凑搭配时避免过大圆角吞噬内容空间。
* **最小触控尺寸**：可点击控件默认高度 `>= 34px`；双行 `ListItem` 默认高度 `>= 48px`（紧凑设备按屏高适配）。
* **控件形态约束（大面柔和 Tonal + 小点利落 Accent）**：
  * **`Button`**：默认全圆角胶囊（`min(width, height) / 2`），区分 `kSecondary`（`surface` + 1px `border` + `text_primary`）与 `kPrimary`（`accent` 实体填充 + `on_accent` 反色字）；长按进度条水平内缩避开左右半圆弧。
  * **`SegmentedControl`**：保持**灰槽浮起柔和胶囊**（避免与主按钮形成双黑/双白大块夹击）——暗色模式为 `surface` 槽 + `accent_muted` 浮起胶囊 + `text_primary` 文字；亮色模式为 `surface_pressed` 浅灰槽 + `surface` 纯白浮起胶囊（配 1px `border`）+ `text_primary` 文字；外框与选中胶囊均为全圆角。
  * **`Switch`**：紧凑胶囊 `42×24`，滑块直径 `height - 6`（3px 呼吸缝）；开启态放开使用 **`accent` 轨道 + `on_accent` 圆球**（干脆利落）；关闭态为 `accent_muted` 轨道 + 圆球（暗色 `text_secondary`，亮色 `surface` 配 1px `border` 保证轮廓清晰）。
  * **`Slider`**：细轨道 `4px`（底槽 `accent_muted`，已填充轨放开使用 **`accent`**）+ `14px` 利落圆柄（暗色 `text_primary`，亮色 `surface` 配清晰 `text_secondary` 1px 描边，拖拽态加深为 `accent` 描边）。
  * **`ListItem`**：温和圆角行容器 + 左侧图标 + 中间主/副标题（间距 `>= 3px`）+ 右侧次要文本与 `1px` 抗锯齿 chevron（`>`），选中/按下仅微调表面明度，不堆砌多余分隔线。

## 6. Codex + Impeccable 视觉验收规矩

凡涉及 `mcui::kit` 默认样式、主题或示例页面视觉变更的任务，编码 Agent 在提交 `[HANDOFF]` 前必须执行以下闭环：

1. **导出全状态无头截图**：通过 `backends/headless` 生成暗色与亮色模式（及聚焦、按压、滚动、禁用状态）的 PNG 截图。
2. **使用 `$impeccable` 审查打磨**：调用 `$impeccable`（`critique` / `audit` / `polish`）对照本规范逐项检查：
   * 对比度是否达标、RGB565 灰阶是否干净无色偏、是否避免了“高对比度无障碍主题”式的强调色滥用；
   * 字体层级、双行间距与右对齐数值是否整齐无贴边/截断；
   * 控件圆角、内边距、图标尺寸与视觉重心是否协调；
   * 焦点框、按下态与禁用态是否清晰且克制不刺眼。
3. **汇报审查结果**：在 `[HANDOFF]` 中附上核对后的 PNG 截图路径，并简述 `$impeccable` 发现并修正的视觉细节。
