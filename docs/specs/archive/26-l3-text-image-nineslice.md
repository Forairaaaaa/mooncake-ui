# Spec 26：L3 文本排版、可选 TTF 主题与 Image / NineSlice 皮肤接入

- **Spec 编号**：26
- **状态**：`Accepted`（已验收并归档）
- **所属 Phase**：v1.6 垂直升级（L1 v1.5 → L3 `mcui::kit`）
- **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/L1_ARCHITECTURE.md`、`include/mooncake_ui/kit/theme.h`、`include/mooncake_ui/kit/style.h`、`include/mooncake_ui/kit/builder.h`、`include/mooncake_ui/render/text_layout.h`、`include/mooncake_ui/render/ttf.h`、`include/mooncake_ui/render/matrix.h`
- **依赖的已验收 Spec**：Spec 01–25（`docs/specs/archive/`），基线提交 `c9b8e85`

## 1. 范围与非目标（Scope & Non-Goals）

### 本阶段目标（In Scope）
1. **L3 文本排版升级（Core L1 `TextLayout` → `mcui::kit`）**：
   - 扩展 `LabelProps` 支持水平对齐（`align`）、最大行数（`max_lines`）、行距（`line_spacing`）、自动折行（`wrap`）与省略号截断（`ellipsis`），在 `BitmapFont`、内置 5×7 字体和可选 `TtfFont` 三条路径上统一支持长文本、`\n`/`\r\n` 换行、多行折行、省略号与自动高度测量。
   - `Button`、`ListItem`、`SegmentedControl` 保持既有单行对齐与默认高度规则，统一切换至新文本解析与绘制管线，解除 24 字节截断并自动支持 `Theme` 的可选 TTF 字体。
2. **可选 TTF 主题接入（`#if MCUI_RENDER_TTF` → `Theme`）**：
   - 在 `Theme` 末尾以 `#if MCUI_RENDER_TTF` 条件编译增加 `title_ttf`、`body_ttf`、`caption_ttf` 及对应字号字段，默认 `nullptr`（回退至 `BitmapFont` 或内置 5×7）。
   - 关闭 `MCUI_RENDER_TTF` 时，`libmcui_kit.a` 完整符号表零 TTF 符号残留；除本次有意解除的 24 字节截断与显式多行/对齐/省略特性外，既有短单行行为保持一致。
3. **L3 `Image` 控件（`SurfaceView` → `mcui::kit`）**：
   - 新增 `ImageFit`、`ImageProps`、`PageBuilder::Image` 与 `StyleHooks::draw_image`，直接承接任意 `render::SurfaceView`（含 QOI/PNG/JPEG 解码图、`GifPlayer` 帧、离屏 `OwnedSurface`）。
   - 支持 `kContain` / `kCover` / `kFill` / `kCenter` 四种适应模式、`src_rect` 子区域裁剪、`opacity`、`sample`、`blend`、`dither` 与 `content_version` 脏区联动；合成变换为整数平移且局部 1:1 不透明、原点可表示时走 `BlitSurface` 快路径，其余情况走 `BlitTransform`（`EdgeMode::kClamp`）。
4. **L3 九宫格皮肤支持（`BlitNineSlice` → `Card` / `Theme`）**：
   - 新增 `NineSliceSurface` 描述结构，扩展 `Theme::card_background` 与 `CardProps::background`，支持通过 `Canvas::BlitNineSlice` 为全局或单个 `Card` 提供零失真九宫格皮肤。
5. **单元测试与回归覆盖**：
   - 在 `tests/unit/test_kit.cc` 补齐多行文本、长文本（含 `Button`/`ListItem`/`SegmentedControl`）、可选 TTF 主题、`Image` 四种适应模式/快慢路径/自动 ID 稳定与 `Card` 九宫格皮肤单测。

### 非目标（Non-Goals）
- 不修改 L1（`include/mooncake_ui/render/`、`src/render/`）或 L2（`include/mooncake_ui/core/`、`src/core/`）任何源码。
- 本阶段不引入 L2 图层栈（`LayerStack`）、Modal 输入拦截、页面快照转场（归入 Spec 27）。
- 本阶段不引入 `#if MCUI_RENDER_EFFECTS` 毛玻璃/阴影或 `AlphaMaskDesc` 圆角裁剪（归入 Spec 28）。
- 不修改 `docs/` 下的既有文档，不新增示例程序或改写 `CMakeLists.txt`（现有 `test_kit` 在 ALL OFF 与 ALL ON 下已自动构建与执行）。

## 2. 目录与文件清单（允许修改白名单）

仅允许修改以下 6 个文件：
1. `include/mooncake_ui/kit/theme.h`
2. `include/mooncake_ui/kit/style.h`
3. `include/mooncake_ui/kit/builder.h`
4. `src/kit/default_styles.cc`
5. `src/kit/builder.cc`
6. `tests/unit/test_kit.cc`

## 3. 公开 API、数据结构与核心不变量

所有新增字段均追加在对应结构体**真实末尾**并附带默认成员初始化器，保持仓库既有源码调用（含 `test_kit.cc` 的位置聚合初始化）重新编译后的源码兼容。结构体尺寸会随新增字段增长，库与调用方必须使用一致的 `MCUI_RENDER_TTF` 宏定义。

### 3.1 `include/mooncake_ui/kit/theme.h`

新增 `NineSliceSurface` 并扩展 `Theme`（紧接 `motion_spring` 之后）：

```cpp
#include "mooncake_ui/render/surface.h"
#if MCUI_RENDER_TTF
#include "mooncake_ui/render/ttf.h"
#endif

namespace mcui::kit {

struct NineSliceSurface {
  render::SurfaceView surface{};
  render::Rect src_rect{};
  render::NineSliceInsets insets{};
  render::SampleMode sample = render::SampleMode::kBilinear;
  render::BlendMode blend = render::BlendMode::kSrcOver;
  uint8_t opacity = 255;
  uint32_t content_version = 0;
  bool dither = false;
};

struct Theme {
  // ... 既有字段保持原顺序与默认值不变，至 motion_spring 结束 ...

  const NineSliceSurface* card_background = nullptr;
#if MCUI_RENDER_TTF
  const render::TtfFont* title_ttf = nullptr;
  const render::TtfFont* body_ttf = nullptr;
  const render::TtfFont* caption_ttf = nullptr;
  float title_ttf_size = 20.0f;
  float body_ttf_size = 14.0f;
  float caption_ttf_size = 12.0f;
#endif
};

}
```

#### 字体解析优先级与有效性不变量（测量与绘制共享同一解析器）
- **有效 TTF 条件**：`font != nullptr && font->Valid() && std::isfinite(size_px) && size_px > 0.0f`（字号量化沿用 L1 `LayoutTtfText` / `DrawTtfTextLayout` 的 ¼ px 量化口径）。
- **有效 `BitmapFont` 条件**：与 L1 `text_layout.cc` 一致，须满足 `font != nullptr && font->line_height > 0 && font->glyphs != nullptr && font->glyph_count > 0 && font->bitmap_data != nullptr && (font->bpp == render::FontBpp::k1Bit || font->bpp == render::FontBpp::k4Bit)`；非空但无效的 `BitmapFont` 视同未配置并安全回退至下一优先级。
- **解析顺序**：
  - `TextRole::kTitle`：有效 `title_ttf`（配 `title_ttf_size`）→ 有效 `title_font` → 内置 5×7（`title_scale`）。
  - `TextRole::kBody`：有效 `body_ttf`（配 `body_ttf_size`）→ 有效 `body_font` → 内置 5×7（`body_scale`）。
  - `TextRole::kCaption`：有效 `caption_ttf`（配 `caption_ttf_size`）→ 有效 `caption_font` → 有效 `body_ttf`（配 `caption_ttf_size`）→ 有效 `body_font` → 内置 5×7（`caption_scale`）。

### 3.2 `include/mooncake_ui/kit/style.h`

包含 `mooncake_ui/render/text_layout.h`，扩展 `LabelProps`（追加在 `height` 之后），新增 `ImageFit`、`ImageProps`，并在 `StyleHooks` 真实末尾（`draw_segmented` **之后**）追加 `draw_image`：

```cpp
struct LabelProps {
  // ... 既有字段保持原顺序与默认值不变，至 height 结束 ...
  render::TextAlign align = render::TextAlign::kLeft;
  int16_t max_lines = 1;
  int16_t line_spacing = 0;
  bool wrap = false;
  bool ellipsis = false;
};

enum class ImageFit : uint8_t {
  kContain = 0,
  kCover = 1,
  kFill = 2,
  kCenter = 3,
};

struct ImageProps {
  core::WidgetId id = core::kInvalidWidgetId;
  render::SurfaceView surface{};
  render::Rect src_rect{};
  ImageFit fit = ImageFit::kContain;
  render::SampleMode sample = render::SampleMode::kBilinear;
  render::BlendMode blend = render::BlendMode::kSrcOver;
  uint8_t opacity = 255;
  uint32_t content_version = 0;
  bool dither = false;
  int16_t width = 0;
  int16_t height = 0;
};

struct StyleHooks {
  // ... 既有字段保持原顺序不变，至 draw_segmented 结束 ...
  void (*draw_image)(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                     const ImageProps& props, const Theme& theme, void* user_data) = nullptr;
};
```

### 3.3 `include/mooncake_ui/kit/builder.h`

1. `CardProps` 真实末尾（`height` 之后）追加：
   ```cpp
   const NineSliceSurface* background = nullptr;
   ```
2. `PageBuilder` 新增公开方法：
   ```cpp
   render::Rect Image(const ImageProps& props);
   ```

### 3.4 文本排版、测量、控件范围与 DrawCmd ID 不变量

1. **`LabelProps` 到 `render::TextLayoutOptions` 的精确映射**：
   - `wrap == false && ellipsis == false`：`max_width = 0`，`max_lines = props.max_lines`（`<= 0` 表示不限行数），`ellipsis = false`（仅响应显式 `\n`/`\r\n`，不按宽度折行）。
   - `wrap == false && ellipsis == true`：**单行省略模式**——`max_width = box_width`（`> 0`），`max_lines = 1`，`ellipsis = true`（确保 `wrap == false` 绝不会把无换行长文折成多行）。当**实际触发省略截断**（存在未显示后续文本且需追加 `"..."`）且 `box_width` 不足以容纳 `"..."` 时，沿用 L1 `Ellipsize` 行为输出空行且不溢出；若完整文本本身未超宽（如 5×7 `scale=1` 的 `"A"` 在 8 px 盒内），不触发省略、完整显示。
   - `wrap == true`：`max_width = box_width`（`> 0`），`max_lines = props.max_lines`，`ellipsis = props.ellipsis`（`max_lines > 0` 且超行时在末行截断并按 `ellipsis` 决定是否追加 `"..."`；`max_lines <= 0` 时不限行数且不加省略号）。
   - `line_spacing = props.line_spacing`，`align = props.align` 始终透传。
2. **`PageBuilder::Label` 逻辑测量宽度、分配宽与自动算高（滚动偏移无关）**：
   - 令规范化请求宽 `requested_w = std::max<int>(0, props.width)`（负值视同 `0`，与既有 `AllocateRect` 一致）。
   - **横排 `Label` 固有宽定义**（`requested_w == 0 && !props.wrap`，`HStack` 与横向 `ScrollView` 统一）：以 `TextLayoutOptions{.max_width = 0, .max_lines = props.ellipsis ? 1 : props.max_lines, .line_spacing = props.line_spacing, .align = props.align, .ellipsis = false}` 测量允许显示的显式行中的最大行宽 `intrinsic_w = bounds.width`（例如 5×7 `scale=1` 的 `"A\nAAAA"`，`max_lines=0` 时为 `23 px`，`max_lines=1` 或 `ellipsis=true` 时为首行 `5 px`）。
   - 按当前布局帧计算与滚动偏移无关的 `intrinsic_width`、`layout_width` 与传给 `AllocateRect` 的 `alloc_w`：
     - **竖向 / 叠加容器（`kVertical` / `kOverlay`，含竖向 `ScrollView`）**：
       - `intrinsic_width = false`；
       - `layout_width = requested_w > 0 ? std::min<int>(requested_w, inner.width) : inner.width`；
       - `alloc_w = requested_w`（传 `0` 或正 `requested_w`，`AllocateRect` 均会钳位至 `inner.width`）。
     - **横向可滚动容器（`kHorizontal && scrollable`）**：
       - 若 `requested_w > 0`：`intrinsic_width = false`，`layout_width = requested_w`，`alloc_w = requested_w`；
       - 若 `requested_w == 0 && props.wrap`：`intrinsic_width = false`，`layout_width = inner.width`（取视口内宽，**严禁使用已叠加滚动偏移的 `cursor`**），`alloc_w = layout_width`；
       - 若 `requested_w == 0 && !props.wrap`：`intrinsic_width = true`，`layout_width = intrinsic_w`，**`alloc_w = layout_width`**（确保传固有宽给 `AllocateRect`，避免横向滚动分支分配 0 宽）。
     - **横向非滚动容器（`kHorizontal && !scrollable`）**：
       - 剩余可用宽 `rem = static_cast<int>(std::clamp<int64_t>(inner.x + inner.width - cursor, 0, inner.width))`；
       - 若 `requested_w > 0`：`intrinsic_width = false`，`layout_width = std::min<int>(requested_w, rem)`，`alloc_w = requested_w`；
       - 若 `requested_w == 0 && props.wrap`：`intrinsic_width = false`，`layout_width = rem`，`alloc_w = 0`（由 `AllocateRect` 分配剩余宽度 `rem`）；
       - 若 `requested_w == 0 && !props.wrap`：`intrinsic_width = true`，`layout_width = intrinsic_w`，`alloc_w = layout_width`。
   - `measure_width = static_cast<int16_t>(std::clamp(layout_width, 0, INT16_MAX))`。
   - 当 `props.height == 0`：
     - 若 `props.wrap` 或 `props.max_lines != 1`：
       - 若 `(props.wrap || props.ellipsis) && measure_width <= 0`：禁止将 `max_width = 0` 误传给 L1 当作“不限宽”，直接跳过排版测高并回退为 `TextHeight(props.role, theme_) + 4`；
       - 否则按 §3.4.1 映射（以 `measure_width` 作为 `box_width`）测量文字块高度 `measured_h`，最终高度为 `std::max(TextHeight(props.role, theme_), measured_h) + 4`。
     - 否则（单行）：最终高度为 `TextHeight(props.role, theme_) + 4`。
   - 调用 `AllocateRect(alloc_w, height, intrinsic_width)`。绘制时若 `rect.Empty()` 直接跳过不调用 L1。
3. **垂直对齐**：
   - 绘制 `Label` 时计算文字块总高度 `content_h`（空文本为 `0`）；若 `content_h < rect.height`，向下偏移 `y_offset = (rect.height - content_h) / 2` 后在 `{rect.x, Coordinate(rect.y + y_offset), rect.width, Coordinate(rect.height - y_offset)}` 内绘制；否则从 `rect.y` 顶部开始绘制并受 `rect` 裁剪。
4. **`Button`、`ListItem`、`SegmentedControl` 文本行为**：
   - 保持各自既有高度公式、内边距与布局规则（`ListItem` 标题/副标题/尾文字左对齐并保留 3 px 间距）。
   - `Button` 与 `SegmentedControl` 的水平居中保留既有超宽起点公式 `x_offset = std::max(0, (text_rect.width - text_width) / 2)`（文字宽大于 `text_rect.width` 时固定从 `text_rect.x` 左缘起绘并向右侧裁剪，不采用负偏移裁掉首字符）；无论短串（≤24B）、长串（>24B）或 TTF 均按此起点以左对齐绘制首行。
   - 统一经由新文本管线按单行模式（`max_lines = 1`、`wrap = false`、`ellipsis = false`、`max_width = 0`）测量与绘制——`TextWidth` 仅测量首个显式行（遇 `\n`/`\r\n` 截止），解除 24 字节截断并自动使用 `Theme` 的有效 TTF 字体；显式 `\n`/`\r\n` 仅绘制首行并由文本盒裁剪，不改变控件高度。
5. **内置 5×7 字体排版一致性（按字节单位）**：
   - 与 `SoftwareRasterizer` 内置 5×7 光栅器一致，测量、折行、对齐、省略号与 ≤24 字节分片统一**按字节（byte）计字位**：行高 `7 * scale`，行步进 `std::max(0, 7 * scale + line_spacing)`，单字步进 `6 * scale`，单行宽 `bytes == 0 ? 0 : (bytes * 6 - 1) * scale`（`scale == 0` 时宽高为 `0`，绘制为空操作且不计 `dropped_cmds`）。
   - 完整支持 `\n`/`\r\n`（与 L1 `ScanLine` 语义一致）、按 `' '`/`'\t'` 优先折行并在超宽单字处强断、`max_lines`、`align`、`"..."` 省略与 ≤`sizeof(render::DrawCmd{}.payload.text.text)` 字节分片（相邻分片 `x` 步进 `chunk_bytes * 6 * scale` 保留完整字距）。
6. **确定性 DrawCmd ID、无墨迹预检与丢弃计数口径**：
   - **短单行兼容快路径（唯一判定）**：仅当同时满足以下全部条件时，直接调用单条 `Canvas::Text` / `Canvas::TextTtf` 并使用精确 `base_id`（如 `Label` 的 `SubDrawId(id, 0)`、`Button` 的 `SubDrawId(id, 2)`、`ListItem` 的 `SubDrawId(id, 2/3/4)`）：
     1. 文本非空且不含 `\n`/`\r\n`；
     2. 排版后完整保留原输入（单行、未折行、未截断、无省略号）；
     3. Built-in 5×7（`scale > 0`）或有效 `BitmapFont` 时原串字节数严格满足 `bytes <= sizeof(render::DrawCmd{}.payload.text.text)`（24 字节）；有效 `TtfFont` 时任意长度单行完整串均可走 `Canvas::TextTtf(base_id, ...)`。
   - **有效 `BitmapFont` 无墨迹预检**：在进入 `BitmapFont` 快路径调用 `Canvas::Text` 之前，L3 按与 L1 `text_layout.cc::HasInk` 一致的条件检查该短串是否存在至少 1 个可绘制墨迹字形（`glyph->width != 0 && glyph->height != 0` 且位图字节范围在 `bitmap_size` 内）；若全串无墨迹（例如纯空格字形），直接跳过绘制并返回成功（0 命令、0 `dropped_cmds`）。Built-in `scale == 0` 与纯空格 TTF 同样返回成功（0 命令、0 `dropped_cmds`）。
   - **多行 / 长文本 / 省略 / 截断慢路径**：凡不满足上述快路径条件的文本，均使用栈上局部 `render::DrawIdGen`（零堆）并以 `item_key = base_id` 生成确定性子 ID（`BitmapFont` 调 `render::DrawBitmapTextLayout`，`TtfFont` 调 `render::DrawTtfTextLayout`，内置 5×7 调 `id_gen.Id(base_id, part++)`）。
   - **`dropped_cmds` 计数单位**：每次失败的 L1 顶层绘制调用计 **1 次** `dropped_cmds`（包含 `DisplayList` 满、重复 ID 冲突或裁剪栈达 8 层导致 `PushClip` 失败；多片/多行路径首次失败即停止后续发射并计 1 次；合法无操作计 0 次）。

### 3.5 `Image` 控件布局、几何与绘制不变量

1. **自动 ID 稳定性**：与 `Icon` 一致，`PageBuilder::Image` 在几何无效提前返回之前即调用 `ResolveId(props.id)`，避免图片延迟就绪导致同页后续自动编号控件的 ID 发生帧间漂移。
2. **源区域解析**：
   - 先校验 `props.surface.Valid()`；若有效，令 `full = Rect{0, 0, surface.width, surface.height}`，`src = props.src_rect.Empty() ? full : full.Intersect(props.src_rect)`；否则 `src = {}`。
3. **布局分配**：
   - `intrinsic_width = (props.width == 0 && layouts_[depth_ - 1].layout == Layout::kHorizontal)`。
   - `width = DefaultSize(props.width, src.width)`，`height = DefaultSize(props.height, src.height)`。
   - 若 `width <= 0 || height <= 0`，返回 `{}` 且不绘制；否则调用 `AllocateRect(width, height, intrinsic_width)` 分配 `rect`。
   - 若 `!props.surface.Valid() || src.Empty() || props.opacity == 0`，保留已分配的 `rect` 并跳过绘制（0 命令、0 `dropped_cmds`）。
4. **默认绘制 `DrawImage`（经 `DrawStyled` 复用 `clip` 与 `z_layer`）**：
   - 构造零拷贝子 `SurfaceView`：`sub_view{surface.RowBytes(src.y) + src.x * render::BytesPerPixel(surface.format), src.width, src.height, surface.stride_bytes, surface.format}`。
   - 几何计算：
     - `kCenter`：`sx = 1.0f, sy = 1.0f`，整数居中偏移 `int_dx = static_cast<int>(rect.x) + (rect.width - src.width) / 2`，`int_dy = static_cast<int>(rect.y) + (rect.height - src.height) / 2`，`dx = static_cast<float>(int_dx)`，`dy = static_cast<float>(int_dy)`。
     - `kFill`：`sx = static_cast<float>(rect.width) / src.width`，`sy = static_cast<float>(rect.height) / src.height`，`int_dx = rect.x`，`int_dy = rect.y`，`dx = static_cast<float>(rect.x)`，`dy = static_cast<float>(rect.y)`。
     - `kContain`：`s = std::min(static_cast<float>(rect.width) / src.width, static_cast<float>(rect.height) / src.height)`，`sx = sy = s`。
     - `kCover`：`s = std::max(static_cast<float>(rect.width) / src.width, static_cast<float>(rect.height) / src.height)`，`sx = sy = s`。
     - 对 `kContain` 与 `kCover`：当 `sx == 1.0f && sy == 1.0f` 时使用与 `kCenter` 相同的整数除法居中 `int_dx` / `int_dy`（保证 `opacity = 255` 与 `opacity = 254` 位置完全一致）；否则 `dx = rect.x + (rect.width - src.width * s) * 0.5f`，`dy = rect.y + (rect.height - src.height * s) * 0.5f`。
   - **快慢路径分流**：
     - 令当前父变换 `t = canvas.Transform()`，判定父变换为纯整数平移：`parent_int_translate = (t.a == 1.0f && t.b == 0.0f && t.c == 0.0f && t.d == 1.0f && std::isfinite(t.tx) && std::isfinite(t.ty) && t.tx == std::trunc(t.tx) && t.ty == std::trunc(t.ty))`。
     - 当 `parent_int_translate && sx == 1.0f && sy == 1.0f && props.opacity == 255` 且 `int_dx`、`int_dy` 均在 `[INT16_MIN, INT16_MAX]` 内时，调用 `canvas.BlitSurface(SubDrawId(id, 0), sub_view, {static_cast<int16_t>(int_dx), static_cast<int16_t>(int_dy)}, props.content_version, props.blend, props.dither)`。
     - 否则调用 `render::Matrix2D::Multiply(render::Matrix2D::Translate(dx, dy), render::Matrix2D::Scale(sx, sy))` 构造局部变换矩阵，并调用 `canvas.BlitTransform(SubDrawId(id, 0), sub_view, matrix, props.sample, props.content_version, props.blend, props.opacity, props.dither, {}, render::EdgeMode::kClamp)`（确保父 Canvas 存在缩放/旋转/亚像素平移时始终尊重 `props.sample` 与 `EdgeMode::kClamp`）。

### 3.6 `Card` 九宫格皮肤优先级、防回绕与失败策略

1. **NineSlice 防回绕基址规则**：
   - `uint32_t id_base = std::min<uint32_t>(SubDrawId(id, 0), std::numeric_limits<uint32_t>::max() - 8u);`
   - 保证任意合法 `WidgetId`（含 `SubDrawId(id, 0) > UINT32_MAX - 8` 的边界 ID）都不会触发 L1 `BlitNineSlice` 的 `id_base + 8` 溢出拒绝。
2. **源区域与绘制规则（实例皮肤与主题皮肤统一）**：
   - 仅当 `skin != nullptr && skin->surface.Valid()` 时视为选中九宫格皮肤。
   - 若选中皮肤且 `IsVisible(draw_rect)`：
     - 实例皮肤直绘复用 `src/kit/builder.cc` 匿名命名空间自由函数 `Draw`（自动设置并恢复 `clip` 与 `z_layer`）。
     - 令 `full = Rect{0, 0, skin->surface.width, skin->surface.height}`，`src = skin->src_rect.Empty() ? full : full.Intersect(skin->src_rect)`。
     - 若 `skin->opacity == 0 || src.Empty()`：跳过绘制，**不回退、不计 `dropped_cmds`**。
     - 否则调用 `canvas.BlitNineSlice(id_base, skin->surface, src, skin->insets, draw_rect, skin->sample, skin->content_version, skin->blend, skin->opacity, skin->dither)`；返回 `false` 时**不回退、计 1 次 `dropped_cmds`**。
   - 无论背景皮肤跳过或失败，`Card` 内部子控件布局均正常执行。
3. **解析优先级**：
   1. `props.background != nullptr && props.background->surface.Valid()` → 直绘实例皮肤（压过 `styles_.draw_card` 与 `theme.card_background`）；
   2. 否则走 `DrawStyled(draw_rect, &StyleHooks::draw_card, id, draw_rect)`：
      - 若用户提供了自定义 `styles_.draw_card`，优先执行用户钩子；
      - 否则在默认 `DrawCard` 中：若 `theme.card_background != nullptr && theme.card_background->surface.Valid()`，绘制主题皮肤；否则回退为既有 `Canvas::RoundRect`。

### 3.7 零拷贝借用生命周期与全局硬红线
- **零拷贝借用契约**：
  - TTF 路径录制的 `TtfFont` 对象、字体原始字节、UTF-8 文本指针（含 `Label`/`Button`/`ListItem`/`SegmentedControl`）以及 `ImageProps::surface` / `NineSliceSurface::surface` 指向的像素存储，必须在录制后直至该帧 `DisplayList` 最后一次回放（`Compositor::RenderFrame` / `RenderToSurface`）完成前保持有效且内容稳定。
  - `NineSliceSurface` 描述符结构体本身仅在 `Card` / `DrawCard` 调用期间被读取；Built-in 5×7 与 `BitmapFont` 仍通过 `Canvas::Text` 拷贝文本载荷，不改变原有生命周期。
- **架构红线**：
  - 严格遵循 `L3 → L2 → L1` 单向依赖。
  - 严格满足 `-fno-exceptions -fno-rtti`、`-Wall -Wextra` 零警告。
  - `libmcui_kit.a` 零隐式堆分配（`nm -u -C` 零 `malloc`/`calloc`/`realloc`/`free`/`operator new`/`operator delete`）。
  - 6 个白名单文件全部位于非 `examples/` 目录，严格遵守**零注释**规范（除 `AGENTS.md` 规定的极简不可推导不变量说明外不留注释）。

## 4. 边界条件与错误处理

- `text == nullptr` 或 `""`：测量宽高按空串处理（横排固有宽为 `0`），绘制发射 0 条命令且不计 `dropped_cmds`。
- `TtfFont` 未初始化（`!Valid()`）或 `size_px <= 0` / `NaN` / `Inf`，或非空但无效的 `BitmapFont`：安全回退至下一优先级字体，不崩溃、不发无效命令。
- `LabelProps::width < 0`：按 `0` 处理；当 `(wrap || ellipsis)` 且逻辑宽度 `measure_width == 0` 时不向 L1 传入 `max_width = 0`。
- `LabelProps::max_lines <= 0`：当 `wrap == true` 或 `ellipsis == false` 时表示不限行数；当 `wrap == false && ellipsis == true` 时按 §3.4.1 强制为单行省略模式（`effective_max_lines = 1`）。
- 实际触发省略且盒宽不足以容纳 `"..."` 时：沿用 L1 `Ellipsize` 行为输出空行，不溢出绘制；未超宽短串正常完整显示。
- 有效 `BitmapFont` 的无墨迹短串（如纯空格）：预检跳过，计 0 `dropped_cmds`。
- `ImageProps` / `NineSliceSurface` 的 `surface` 无效、`src_rect` 与 `surface` 无交集或 `opacity == 0`：安全无操作，不触发空指针解引用或非法步长访问。
- `DisplayList` 满、ID 冲突或裁剪栈满（8 层）导致 L1 调用失败：安全返回并按 §3.4.6 / §3.6 计 1 次 `dropped_cmds`。

## 5. 可执行验收标准（Acceptance Criteria）

1. **ALL OFF 干净构建与全量单测**（默认 7 个 L1 可选开关全关）：
   - `cmake --preset headless` 与 `cmake --build` 零警告通过。
   - `ctest --test-dir build/headless --output-on-failure` 全部通过（**12/12**），且 `test_kit` 覆盖：
     - `Label` 多行折行、`\n`/`\r\n`、`align`（左/中/右）、`max_lines`（含 `0` / `-1` / `1` / `2`）、`wrap=false+ellipsis=true` 单行省略、极窄盒宽（触发省略输出空行 vs 未超宽 `"A"` 完整显示）、`wrap=true, max_lines=1, ellipsis=false` 截断走慢路径、Built-in 5×7 >24B 字节字位与分片字距连续、`BitmapFont` >24B 分片不切开多字节 UTF-8 码点、窄父容器/负 `props.width`/`measure_width==0` 防护、`HStack` 与横向 `ScrollView` 固有宽（`gap=0, scale=1, Label("AB")` 返回宽 `11`；`Label("A\nAAAA")` 在 `max_lines=0` 返回宽 `23`、`max_lines=1` 或 `ellipsis=true` 返回宽 `5`，且与下一项逻辑间距不随 `offset` 改变；`width=0, wrap=true` 取视口内宽且行数/高度/内容范围不随 `offset` 改变），以及无效 `BitmapFont` 回退、有效 `BitmapFont` 纯空格（`dropped_cmds == 0`）对比列表满（`dropped_cmds == 1`）与 `scale == 0` 合法无操作；
     - `Button`、`ListItem`、`SegmentedControl` 的 >24B 长文本完整发射、短单行保持既有精确 `SubDrawId`，以及窄盒下 `Button`/`SegmentedControl` 24B 与 25B 文本均保留可见首字符且左缘起点一致；
     - `Image` 四种 `ImageFit` 模式、快慢路径分流（核对 `opacity=255` 与 `254` 居中坐标一致、`kFill` 1:1 坐标、父 `Canvas` 存在 2× 缩放时局部 1:1 依然尊重 `props.sample=kNearest` 与 `EdgeMode::kClamp`、`kCover`/超大 `kCenter` 裁剪不污染邻居）、`src_rect`、`opacity=0`、`content_version`、无效 `SurfaceView` 占位、自动 ID 稳定性回归与 `StyleHooks::draw_image` 覆盖；
     - `Card` 的 `CardProps::background` / `StyleHooks::draw_card` / `Theme::card_background` / `RoundRect` 优先级、部分越界 `src_rect` 求交、`opacity=0` 不回退不计数、非法 `insets` / `DisplayList` 满时整组失败计 1 次且子控件布局正常，以及 `WidgetId = 313030514`（`SubDrawId == UINT32_MAX`）九宫格防回绕回归；
     - 文本慢路径 `DisplayList` 满时部分提交 + 计 1 次 `dropped_cmds` 验收。
2. **ALL ON 干净构建与全量单测**（7 个 L1 可选开关全开，含 `MCUI_RENDER_TTF=ON`）：
   - 7 开关全开配置与构建零警告通过，运行 `ctest --output-on-failure` 全部通过（**16/16**）。
   - `test_kit` 在 `#if MCUI_RENDER_TTF` 下引入 `../../examples/shared/media_ttf.h`（`kMediaFont`）并配置显式 `TtfGlyphCache` / atlas / scratch，验证：`Theme` 的 `title_ttf`/`body_ttf`/`caption_ttf` 优先级与回退、非法字号（`0` / 负 / `NaN` / `Inf`）与未初始化字体回退、多行 TTF `Label` 自动高度与省略号绘制、`Button`/`ListItem`/`SegmentedControl` TTF 渲染，以及文字区域像素相对背景发生真实变化。
3. **Sanitizer 检查**：
   - ASan + UBSan 下运行 `test_kit`（ALL OFF 与 ALL ON）全部通过，零报告。
4. **零堆与零符号残留检查**：
   - `nm -u -C` 检查 ALL OFF 与 ALL ON 构建出的 `libmcui_kit.a`，零隐式堆分配/释放符号。
   - `nm -C`（完整符号表）检查 ALL OFF 构建出的 `libmcui_kit.a`，零 `TtfFont` / `TtfText` / `TtfGlyph` 相关符号。
5. **零注释、白名单与格式检查**：
   - 仅修改 §2 所列 6 个文件，无新增注释，三层单向依赖无破坏，`git diff --check` 通过。

## 6. 变更日志（Changelog）

- **2026-11-23**：初稿起草（`Draft`）。
- **2026-11-23**：按 `astra` 第 1 轮只读审查意见完成全部 P0/P1/P2 修订（确定性 ID 与 NineSlice 防回绕、零拷贝借用生命周期、`wrap=false+ellipsis=true`、滚动无关逻辑宽、三控件单行范围、Built-in 按字节度量、`dropped_cmds` 口径、`Image`/`Card` 边界与符号检查）。
- **2026-11-24**：按 `astra` 第 2 轮复核意见完成剩余 1 条 P0 与 4 条 P1 修订：明确传给 `AllocateRect` 的 `alloc_w`（修复横向 `ScrollView` 零宽固有宽 Label）及负宽/`measure_width==0` 防护；收紧文本短单行快路径唯一判定与有效 `BitmapFont` 无墨迹预检；限定 `Image` 快路径仅在父 `Canvas` 为纯整数平移时触发并补齐 `kFill` 1:1 整数起点；锁定 `Button`/`SegmentedControl` 超宽居中左缘起点兼容；修正 `Draw` 自由函数引用并拆分 Built-in/Bitmap 长文本验收断言。
- **2026-11-24**：`astra` 第 3 轮复核给出 `READY_TO_FREEZE`，正式冻结为 `Ready`。
- **2026-11-24**：裁决 `sol` 上报的 `[SPEC_BLOCKER]`（§3.4.2 / §3.4.4）：采用方案 1，明确横排 `Label`（`HStack` 与横向 `ScrollView`）在 `width=0, wrap=false` 时取允许显示的显式行中的最大行宽（`ellipsis=true` 按单行取首行宽），而 `Button`/`ListItem`/`SegmentedControl` 的 `TextWidth` 固定按首行测宽，并补入 §5 验收。
- **2026-11-24**：验收通过（ALL OFF 12/12、ALL ON 16/16、ASan+UBSan、零堆与零 TTF 符号残留），归档至 `docs/specs/archive/`。
