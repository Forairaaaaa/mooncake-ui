# Spec 20: 通用 `Alpha8` 蒙版下沉 Core、多行排版 `TextLayout` 与离屏投影 `FilterDropShadow`

* **Spec 编号**：20
* **状态**：`Accepted`
* **所属 Phase**：L1 v1.x Phase 4（v1.4，L1 v1.x 收官）
* **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/DESIGN_SYSTEM.md`、`docs/L1_ENHANCEMENT_PROPOSAL.md`（Rev 4）、`docs/ARCHITECTURE.md`（v1.3）
* **依赖的已验收 Spec**：`docs/specs/archive/15-l1-effects-blend.md`、`docs/specs/archive/16-l1-ttf-codecs.md`、`docs/specs/archive/17-l1-ergonomics-nineslice.md`、`docs/specs/archive/19-l1-vector-expressiveness.md`（commit `297d8c2`）；Core 通用蒙版与位图多行排版不依赖任何可选模块开关，`TextTtfN`/TTF 排版受 `MCUI_RENDER_TTF` 保护，`FilterDropShadow` 受 `MCUI_RENDER_EFFECTS` 保护

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 本期范围
落实 `docs/L1_ENHANCEMENT_PROPOSAL.md`（Rev 4）第四期（L1 v1.x 收官）目标，打通“不依赖 Vector 的通用 `Alpha8` 蒙版”、“零堆多行文本排版与省略号”及“显式离屏零扩边投影”三项核心能力，并彻底消除描述符换址引起的 Diff 假阳性重绘：

1. **修订版方案 A：通用 `Alpha8` 蒙版下沉 Core + 修正 `EqualPaint` 指针比较假阳性**：
   * 在 Core 中定义 `AlphaMaskDesc`（`SurfaceView mask`、`Point origin`、`uint32_t version`），归属调用方或 `FrameArena`。
   * 在 `DrawCmd` 顶层新增 `const AlphaMaskDesc* alpha_mask = nullptr` 与 `uint64_t alpha_mask_hash = 0`，并**移除 `DrawCmd::payload.vector_path` 中的重复 `alpha_mask` / `alpha_mask_origin` / `alpha_mask_version` 字段**。
   * 将 `Canvas::SetAlphaMask` / `ClearAlphaMask` 与 `ClipGuard` 蒙版保存恢复从 `#if MCUI_RENDER_VECTOR` 下沉至 Core，使所有常规图元（`FillRect`/`RoundRect`/`Line`/`Arc`/`Text`/`Blit`/`AlphaMask`/`BlitSurface`/`BlitSubSurface`/`BlitNineSlice`/`BlitTransform`）、`TextTtf`/`TextTtfN` 及矢量路径均支持通用 `Alpha8` 蒙版。
   * 蒙版激活时严格关闭 `Compositor` 的 `Covers()` 遮挡剔除与 `DrawTranslatedSurface` 的 RGB565 直拷快路径，并将蒙版像素区与描述符地址纳入 `RenderToSurface` / `Effects` 读写别名校验。
   * 冻结 `Clear` 与 `kSrcOver`/`kSrc`/`kDstIn`/`kSrcIn` 在蒙版界外、0 覆盖与部分覆盖下的精确像素及包围盒裁剪语义。
   * **修正 `EqualPaint` 假阳性**：`EqualPaint` 与 `DrawCmdContentEquals` 均基于值哈希（`paint_hash` / `alpha_mask_hash`）与存在性比对，**绝不比较描述符裸指针地址**，确保 `AlphaMaskDesc`、`LinearGradient`、`RadialGradient`、`ConicGradient`、`SurfacePattern`、`StrokePattern` 换地址但内容不变时仍返回 `RenderStatus::kIdle` 且释放上一帧描述符在 ASan 下零 UAF。
2. **零堆多行排版 `TextLayout` 与显式长度 `Canvas::TextTtfN`**：
   * 新增 `include/mooncake_ui/render/text_layout.h` 与 `src/render/text_layout.cc`（Core 常驻，零隐式堆分配），支持水平对齐（`kLeft`/`kCenter`/`kRight`）、显式 `\n` 与按词/超宽码点自动折行、`max_lines`、行间距 `line_spacing` 与末尾省略号 `"..."`。
   * **`BitmapFont` 排版**：按 UTF-8 码点安全分段输出至多条 `Canvas::Text`（突破单条 24 字节上限且绝不在多字节 UTF-8 字符中间截断），通过 `DrawIdGen` 生成稳定命令 ID。
   * **`TtfFont` 排版（`#if MCUI_RENDER_TTF`）**：新增显式字节长度接口 `Canvas::TextTtfN`（支持 `trailing_ellipsis_dots`），无需临时堆拼接即可零拷贝渲染多行子串与末尾 `"..."`；**最终省略号字符 `.` 必须进入 `PrepareTtfText` Pin 校验**（正文占满 `TtfGlyphCache` 时补 `.` 溢出必须在首个 `BeginFrame`/`Present` 前返回 `RenderStatus::kScratchExhausted`）。
3. **显式离屏零扩边投影 `FilterDropShadow`（`#if MCUI_RENDER_EFFECTS`）**：
   * 在 `effects.h` / `effects.cc` 中新增 `DropShadowParams`、`DropShadowScratchBytes` 与 `FilterDropShadow`。
   * 支持 `kArgb8888` / `kAlpha8` 源画布输出至同尺寸预乘 `kArgb8888` 目标画布；完整支持正/负/超界 `(offset_x, offset_y)`、可配置 `blur_radius`（复用零堆 `FilterStackBlur`）、`shadow_color`、`include_source` 开关与严格的源/目标/scratch 内存不重叠校验。
4. **视觉示例升级与 `$impeccable` 视觉验收**：
   * 升级 `examples/l1_effects_showcase/main.cc`，融合展示 Core 通用 `Alpha8` 移动蒙版、多行 `TextLayout` 省略号排版与负偏移 `FilterDropShadow` 卡片，验证 4 帧直写/`320×16` 双条带/独立全帧参考逐字节一致，并**强制使用 `$impeccable` 对照 `docs/DESIGN_SYSTEM.md` 审查渲染截图并打磨细节**。

### 1.2 明确非目标
* **不实现** BiDi 双向文字、HarfBuzz 复杂脚本整形、CJK 标点避头尾禁则（专注 ASCII 空白断词 + 通用 UTF-8 码点折行）。
* **不实现**内阴影（Inner Shadow）或隐式扩边阴影指令（阴影必须走显式离屏 `FilterDropShadow` + `OwnedSurface` / `BlitSurface`）。
* **不引入**任何第三方库与隐式堆分配。

## 2. 目录与文件清单

### 2.1 新增文件
* `include/mooncake_ui/render/text_layout.h` — `TextAlign`、`TextLayoutOptions`、`TextLayoutLine`、`TextLayoutResult`、`LayoutBitmapText`、`DrawBitmapTextLayout` 及 `#if MCUI_RENDER_TTF` 下的 `LayoutTtfText`、`DrawTtfTextLayout`
* `src/render/text_layout.cc` — Core 零堆多行排版与码点安全分段实现（条件包含 TTF 排版实现）

### 2.2 修改文件
* `CMakeLists.txt` — 将 `src/render/text_layout.cc` 加入 `mcui_render`（及 ESP-IDF `mcui_srcs`）
* `include/mooncake_ui/render/surface.h`（或 `types.h`）— 新增 `AlphaMaskDesc`
* `include/mooncake_ui/render/draw_cmd.h` — `DrawCmd` 顶层新增 `const AlphaMaskDesc* alpha_mask = nullptr` 与 `uint64_t alpha_mask_hash = 0`；移除 `payload.vector_path` 中的 `alpha_mask` / `alpha_mask_origin` / `alpha_mask_version`；`payload.ttf_text` 新增 `uint8_t ellipsis_dots = 0`
* `include/mooncake_ui/render/canvas.h` & `src/render/canvas.cc` — `SetAlphaMask(const AlphaMaskDesc*)` / `ClearAlphaMask()` / `ClipGuard::saved_alpha_mask` 下沉至 Core；所有非 `Clear`/非 `CustomPixelPass` 命令录制通用 `Alpha8` 蒙版及哈希；`#if MCUI_RENDER_TTF` 新增 `Canvas::TextTtfN`
* `src/render/display_list.cc` — `DrawCmdContentEquals` 比较顶层 `alpha_mask` 存在性与 `alpha_mask_hash`（绝不解引用指针）；`kTtfText` 纳入 `ellipsis_dots`；**修正 `EqualPaint` 移除裸指针地址比较**，改为仅比对 `type`、`color`、shader 存在性与 `paint_hash`
* `src/render/compositor.cc` — `Covers()` 当 `cmd.alpha_mask != nullptr` 返回 `false`；`SourceOverlaps` 与 `ScratchOverlapsSources` 纳入顶层 `cmd.alpha_mask`（含像素区与描述符本身）
* `src/render/software_rasterizer.cc` — 通用 `Alpha8` 蒙版接入全图元/贴图/TTF/矢量光栅路径；蒙版激活时强制走 `RasterArea<false>` 且禁用 `DrawTranslatedSurface` 的 `copy_rgb565` 直拷快路径；冻结 `kSrc`/`kSrcOver`/`kDstIn`/`kSrcIn` 界外与 0 覆盖语义；`DrawTtfText` 支持 `ellipsis_dots`
* `src/render/ttf_internal.h` & `src/render/ttf_font.cc` — `TtfGlyphRun` 与 `PrepareTtfText` 支持 `ellipsis_dots`（将末尾 `.` 纳入测量、Pin 槽与光栅）
* `include/mooncake_ui/render/effects.h` & `src/render/effects.cc` — 新增 `DropShadowParams`、`DropShadowScratchBytes`、`FilterDropShadow`
* `tests/unit/test_compositor.cc`、`tests/unit/test_ttf.cc`、`tests/unit/test_vector.cc`、`tests/unit/test_effects.cc` — 迁移旧 `SetAlphaMask` 调用并补齐 Spec 20 全部专项单测
* `examples/l1_vector_diagnostics/main.cc` — 迁移至新版 `AlphaMaskDesc` 版 `SetAlphaMask`
* `examples/l1_effects_showcase/main.cc` — 补充展示 Core `Alpha8` 蒙版、多行 `TextLayout` 与负偏移 `FilterDropShadow` 并执行 `$impeccable` 视觉验收

## 3. 公开 API、数据结构与核心不变量

### 3.1 通用 `Alpha8` 蒙版（Core，`surface.h`、`draw_cmd.h`、`canvas.h`）

```cpp
// include/mooncake_ui/render/surface.h
struct AlphaMaskDesc {
  SurfaceView mask{};
  Point origin{};
  uint32_t version = 0;

  constexpr bool Valid() const {
    return mask.Valid() && mask.format == PixelFormat::kAlpha8;
  }
};

// include/mooncake_ui/render/canvas.h (Core, 无开关依赖)
bool SetAlphaMask(const AlphaMaskDesc* desc);
void ClearAlphaMask();
```

#### 通用 `Alpha8` 蒙版核心不变量
1. **生命周期与 `SetAlphaMask` 契约**：
   * `SetAlphaMask(nullptr)` 等价于 `ClearAlphaMask()` 并返回 `true`。
   * `SetAlphaMask(desc)`（`desc != nullptr`）校验 `desc->Valid()`（即 `mask.Valid() && mask.format == PixelFormat::kAlpha8`），非法返回 `false` 且保留原蒙版状态不变。
   * `desc` 与 `desc->mask.data` 由调用方或 `FrameArena` 持有并保证存活至本帧所有消费者回放完毕；`DrawCmd` 录制期计算 64 位 FNV-1a `alpha_mask_hash`（覆盖 `mask.data`、`mask.width`、`mask.height`、`mask.stride_bytes`、`mask.format`、`origin.x`、`origin.y`、`version`）。
   * **`DrawCmdContentEquals` 零解引用与换址 `kIdle`**：仅比对 `(a.alpha_mask != nullptr) == (b.alpha_mask != nullptr) && a.alpha_mask_hash == b.alpha_mask_hash`，绝不解引用 `alpha_mask` 指针；描述符换地址但内容不变返回 `RenderStatus::kIdle`。
   * **`ClipGuard` 联动**：`EnterClipScope` 保存当前 `const AlphaMaskDesc*`，`ExitClipScope` 无条件恢复。
2. **`Clear`、遮挡剔除与快路径红线**：
   * **`Canvas::Clear` 始终忽略活动蒙版**（`cmd.alpha_mask = nullptr`），保持全屏清屏语义不变。
   * `Canvas::CustomPixelPass` 不绑定像素蒙版（`cmd.alpha_mask = nullptr`）。
   * `Compositor` 的 `Covers(cmd, area)`：只要 `cmd.alpha_mask != nullptr` 一律返回 `false`。
   * `SoftwareRasterizer`：`cmd.alpha_mask != nullptr` 时禁用 `RasterArea<true>` 与 `DrawTranslatedSurface` 的 `copy_rgb565` 直拷快路径。
3. **混合模式与界外/0 覆盖/部分覆盖精确语义**：
   * 设像素 `(x, y)` 处蒙版覆盖度 `m`：在 `[origin.x, origin.x + mask.width) × [origin.y, origin.y + mask.height)` 内为 `mask.RowBytes(y - origin.y)[x - origin.x]`，界外为 `0`。
   * 有效预乘源 `S = Scale(S_raw, m)`（界外或 `m == 0` 时 `S = {0, 0, 0, 0}`）：
     * **`kSrcOver`（及 `kAdd`/`kMultiply`/`kScreen`）**：界外或 `m == 0` 时保持 `dst` 不变；录制期允许将 `cmd.bounds` 与蒙版矩形求交优化脏区；`0 < m < 255` 时以 `S` 执行标准合成。
     * **`kSrc`**：界外或 `m == 0` 时在 `cmd.bounds ∩ cmd.clip` 内写入 `{0, 0, 0, 0}`；`0 < m < 255` 时直接写入 `S` 替换 `dst`；**录制期绝不将 `cmd.bounds` 与蒙版矩形求交**。
     * **`kDstIn` / `kSrcIn`（`MCUI_RENDER_EFFECTS=ON`）**：界外或 `m == 0` 时在 `cmd.bounds ∩ cmd.clip` 内按 `S = {0, 0, 0, 0}` 执行 Porter-Duff 混合（结果清零 `dst`）；`0 < m < 255` 时按 `S` 执行 `PutEffectsPixel`；**录制期绝不将 `cmd.bounds` 与蒙版矩形求交**。
4. **修正 `EqualPaint` 指针比较假阳性（`src/render/display_list.cc`）**：
   * `EqualPaint(a, b)` 仅比较 `a.type == b.type && Equal(a.color, b.color)`，并按 `a.type` 分派检查对应活动联合体成员的非空存在性（`kLinearGradient` 检查 `shader.linear != nullptr`，`kRadialGradient` 检查 `shader.radial != nullptr`，`kConicGradient` 检查 `shader.conic != nullptr`，`kPattern` 检查 `shader.pattern != nullptr`，`kSolid` 直接返回 `true`，严禁访问非活动联合体成员或比较裸指针地址），再由已覆盖全部字段的 `lhs.paint_hash == rhs.paint_hash` 决定内容相等；确保渐变/贴图/虚线描述符换地址且内容不变时返回 `RenderStatus::kIdle`。

### 3.2 多行排版 `TextLayout` 与 `Canvas::TextTtfN`（`text_layout.h`、`canvas.h`）

```cpp
// include/mooncake_ui/render/canvas.h (#if MCUI_RENDER_TTF)
bool TextTtfN(uint32_t id, Point origin, const char* utf8, std::size_t length, const TtfFont& font,
              float size_px, Color color, uint32_t content_version = 0,
              BlendMode blend = BlendMode::kSrcOver, bool dither = false,
              const Rect& dirty_hint = {}, uint8_t trailing_ellipsis_dots = 0);

// include/mooncake_ui/render/text_layout.h
enum class TextAlign : uint8_t {
  kLeft = 0,
  kCenter = 1,
  kRight = 2,
};

struct TextLayoutOptions {
  int16_t max_width = 0;
  int16_t max_lines = 0;
  int16_t line_spacing = 0;
  TextAlign align = TextAlign::kLeft;
  bool ellipsis = true;
};

struct TextLayoutLine {
  std::size_t byte_offset = 0;
  std::size_t byte_length = 0;
  int16_t width = 0;
  int16_t y_offset = 0;
  bool truncated_ellipsis = false;
};

struct TextLayoutResult {
  std::size_t line_count = 0;
  Size bounds{};
  bool truncated = false;
  bool overflowed = false;
};

TextLayoutResult LayoutBitmapText(const char* utf8, std::size_t length, const BitmapFont& font,
                                  const TextLayoutOptions& options, TextLayoutLine* out_lines,
                                  std::size_t line_capacity);
bool DrawBitmapTextLayout(Canvas& canvas, DrawIdGen& id_gen, uint32_t item_key, const Rect& box,
                          const char* utf8, std::size_t length, const BitmapFont& font, Color color,
                          const TextLayoutOptions& options, TextLayoutResult* out_result = nullptr);

#if MCUI_RENDER_TTF
TextLayoutResult LayoutTtfText(const char* utf8, std::size_t length, const TtfFont& font,
                               float size_px, const TextLayoutOptions& options,
                               TextLayoutLine* out_lines, std::size_t line_capacity);
bool DrawTtfTextLayout(Canvas& canvas, DrawIdGen& id_gen, uint32_t item_key, const Rect& box,
                       const char* utf8, std::size_t length, const TtfFont& font, float size_px,
                       Color color, const TextLayoutOptions& options, uint32_t content_version = 0,
                       BlendMode blend = BlendMode::kSrcOver, bool dither = false,
                       TextLayoutResult* out_result = nullptr);
#endif
```

#### `TextLayout` 与 `TextTtfN` 核心不变量
1. **`Canvas::TextTtfN` 与 `trailing_ellipsis_dots`**：
   * `trailing_ellipsis_dots` 允许 `0..3`（超过 `3` 返回 `false`）；当 `length > 0 && utf8 == nullptr` 返回 `false`；当 `length == 0 && trailing_ellipsis_dots == 0` 返回 `true` 且不写入命令；允许 `length == 0 && trailing_ellipsis_dots > 0`（仅绘制末尾点号）。
   * 既有 `Canvas::TextTtf(id, origin, utf8, ...)` 保持 100% 兼容，内部转发至 `TextTtfN(..., std::strlen(utf8), ..., 0)`。
   * `TtfGlyphRun` 在消费完 `utf8[0..length)` 后顺序续接 `trailing_ellipsis_dots` 个 `'.'`（U+002E），保证包围盒测量、`text_hash`（混入 `trailing_ellipsis_dots`）、**`PrepareTtfText` 字形收集与 Pin 锁定**及 `DrawTtfText` 四处逻辑完全统一。
2. **折行与省略号规则（`LayoutBitmapText` & `LayoutTtfText`）**：
   * 显式 `'\n'`（兼容 `"\r\n"`）强制换行；`max_width > 0` 时按空格/制表符断词换行，单个词超宽时按 UTF-8 码点边界强制拆行（保证每行至少消耗 1 个码点，绝不死循环）。
   * `max_lines > 0` 且文本超过 `max_lines` 行时：`result.truncated = true`；若 `options.ellipsis == true`，在末行末尾裁剪尾随码点与尾随空白直至 `line_width + width("...") <= max_width`（或无 `max_width` 限制时直接追加），置 `truncated_ellipsis = true`；若 `max_width > 0 && width("...") > max_width`，末行置空且 `truncated_ellipsis = false`（仍保持 `result.truncated = true`）。
   * 若 `out_lines != nullptr` 且行数超过 `line_capacity`：仅写入前 `line_capacity` 行并置 `result.overflowed = true`（`out_lines == nullptr && line_capacity == 0` 时作为纯测量模式，计算完整 `line_count` 与 `bounds`，不置 `overflowed`）。
3. **位图字体 UTF-8 码点安全分段（`DrawBitmapTextLayout`）**：
   * `DrawBitmapTextLayout` 逐行计算对齐后的 `x`（`kLeft`: `box.x`，`kCenter`: `box.x + (box.width - line.width) / 2`，`kRight`: `box.x + box.width - line.width`）与 `y = box.y + line.y_offset`。
   * 每行按 UTF-8 完整码点切分不超过 24 字节的片段（末片必要时续接 `"..."`），通过 `id_gen.Id(item_key, part_key++)` 连续调用 `Canvas::Text`，绝不在多字节 UTF-8 序列中间截断。
   * `DrawTtfTextLayout` 每行使用 `id_gen.Id(item_key, line_idx)` 单次调用 `Canvas::TextTtfN(..., line.truncated_ellipsis ? 3 : 0)`。

### 3.3 显式离屏零扩边投影 `FilterDropShadow`（`#if MCUI_RENDER_EFFECTS`，`effects.h`）

```cpp
// include/mooncake_ui/render/effects.h
struct DropShadowParams {
  int16_t offset_x = 0;
  int16_t offset_y = 0;
  uint16_t blur_radius = 0;
  Color shadow_color = Color::FromHex(0x000000, 128);
  bool include_source = true;
};

std::size_t DropShadowScratchBytes(int16_t width, int16_t height, uint16_t blur_radius);
RenderStatus FilterDropShadow(const SurfaceView& src, const Surface& dst,
                              const DropShadowParams& params, EffectsScratch scratch);
```

#### `FilterDropShadow` 核心不变量
1. **容量查询与防溢出**：`DropShadowScratchBytes(width, height, blur_radius)` 校验 `width > 0 && height > 0`，采用宽整数算术（`CheckedMulSize`/`CheckedAddSize`）返回 `Alpha8` 阴影平面字节数 + `StackBlurScratchBytes(width, height, blur_radius, PixelFormat::kAlpha8)` + 对齐余量；非法或溢出返回 `0`。
2. **输入输出与别名校验**：
   * `src.Valid()` 且 `src.format` 为 `kArgb8888` 或 `kAlpha8`；`dst.Valid()` 且 `dst.format == PixelFormat::kArgb8888`；`src.width == dst.width && src.height == dst.height`；`src`、`dst`、`scratch` 三者 `ByteRange` 两两互不重叠；任一不满足返回 `RenderStatus::kInvalidConfig` 且不修改 `dst`。
   * `scratch.size_bytes < DropShadowScratchBytes(src.width, src.height, params.blur_radius)` 返回 `RenderStatus::kScratchExhausted` 且不修改 `dst`。
3. **像素语义（正/负/超界偏移）**：
   * 生成 `Alpha8` 阴影平面：对目标像素 `(x, y)`，采样 `sx = x - params.offset_x`、`sy = y - params.offset_y`；若 `(sx, sy)` 越出 `[0, width) × [0, height)` 则写 `0`，否则取 `src` 对应像素的 Alpha 通道（`kArgb8888` 取 `alpha`，`kAlpha8` 直接取字节值）。
   * 若 `params.blur_radius > 0`，对阴影 `Alpha8` 平面调用 `FilterStackBlur`。
   * 按 `shadow_color` 将阴影 `Alpha8` 平面着色为预乘 `kArgb8888` 写入 `dst`（像素 `(x, y)` 的有效阴影透明通道为 `ScaleChannel(shadow_color.a, shadow_alpha)`，RGB 按该透明通道预乘）。
   * 若 `params.include_source == true`，再将 `src` 原位置 `(x, y)` 以标准预乘 `kSrcOver` 合成到 `dst` 之上（`kAlpha8` 源按纯白 `{255, 255, 255, alpha}` 预乘合成）。

## 4. 边界条件与错误处理

* **无异常与零隐式堆**：核心静态库（`libmcui_render.a`、`libmcui_core.a`、`libmcui_kit.a`）在 OFF / 单开 / 交互组合 / ALL ON 及 128 组合下维持 **0 隐式堆分配符号**。
* **`sizeof(DrawCmd)` 实测**：因 `DrawCmd` 顶层新增蒙版字段并移除 `vector_path` 重复字段，须在 `[HANDOFF]` 中实测报告 64 位（arm64）与 32 位（wasm32 / ESP32）下 `ALL OFF` 与 `VECTOR ON` / `ALL ON` 的 `sizeof(DrawCmd)` 精确字节数。
* **移动蒙版与独立全帧参考图**：在 `MCUI_RENDER_VECTOR=OFF` 下使用移动的 `Alpha8` 蒙版裁剪贴图/圆角矩形，以及在独立 `MCUI_RENDER_TTF=ON`（`VECTOR=OFF`）下使用移动蒙版裁剪 TTF 文本，均在**独立整帧全量参考图**、`kDirectBuffer` 与 `320×16` `kPartialStrip` 三者间逐字节一致。
* **正文满 Atlas 补 `.` 溢出**：构造 `TtfGlyphCache` 槽位数恰好等于正文唯一字形数（且正文不含 `.`）的多行截断场景，断言 `Compositor::RenderFrame` 与 `RenderToSurface` 因末尾 `"..."` 需要额外 `.` 槽位而在首个 `BeginFrame`/`Present` 前返回 `RenderStatus::kScratchExhausted`（`BeginFrame`/`Present` 调用为 **0**）。
* **描述符换地址 `kIdle`**：帧间在栈上或 `FrameArena` 不同地址构造内容完全相同的 `AlphaMaskDesc`、`LinearGradient`/`ConicGradient`/`SurfacePattern` 与 `StrokePattern`，断言 `Compositor::RenderFrame` 返回 `RenderStatus::kIdle`（0 脏像素），并在 ASan 下释放上一帧描述符零 UAF。

## 5. 可执行验收标准（Acceptance Criteria）

### 5.1 构建、单测、零堆与 128 组合矩阵
1. **ALL OFF（默认预设）**：`cmake --preset headless` 零警告构建，`ctest --preset headless` 全绿（**12/12**），既有默认示例的所有 PNG（含脏区图）及非 `arena_peak_bytes` JSON 字段与 v1.3 `297d8c2` 逐字节一致（`l1_nineslice_demo` JSON 的 `arena_peak_bytes` 因顶层 `DrawCmd` 新增蒙版字段而按 `槽位数 × Δsizeof(DrawCmd)` 精确增长，仅豁免该字段并断言增量精确吻合）；核心归档 0 堆符号、0 可选模块符号。
2. **7 项逐一单开 + 交互组合（`VECTOR+TTF`、`VECTOR+EFFECTS`、`TTF+EFFECTS`）+ ALL ON**：全部零警告构建、对应 `ctest` 全绿（ALL ON 为 **16/16**），核心归档 0 堆符号。
3. **128 组合轻量校验**：因修改了公共 `DrawCmd` 布局与 `CMakeLists.txt`，执行全部 $2^7 = 128$ 种开关组合的轻量编译/归档/禁用符号与零堆检查（不提交临时脚本或产物），并在 `[HANDOFF]` 汇报结果（128/128）。
4. **ASan + UBSan（ALL ON）**：全套 **16/16** 单测零错误通过。
5. **WASM（ALL OFF 与 ALL ON）与 ESP-IDF 5.4 `esp32` 无 PSRAM**：零警告构建，并在 `[HANDOFF]` 报告 `ALL OFF` / `ALL ON` 的 Flash、静态 RAM 增量与 64 位/32 位 `sizeof(DrawCmd)`。

### 5.2 必测单测项
1. **`test_compositor`（Core，无需任何开关）**：
   * `MCUI_RENDER_VECTOR=OFF` 下通用 `Alpha8` 移动蒙版裁剪 `BlitSurface` / `RoundRect` / `FillRect` / `Text`；验证 `Covers()` 关闭与 RGB565 直拷快路径关闭；
   * `Canvas::Clear` 忽略蒙版验证；
   * `kSrc` 与 `kSrcOver` 在蒙版界外、0 覆盖与部分覆盖的精确像素断言；
   * `AlphaMaskDesc` 换地址内容不变返回 `kIdle`，改 `version` 或 `origin` 触发精准脏区；
   * `LayoutBitmapText` & `DrawBitmapTextLayout`：左/中/右对齐、显式 `\n`、自动折行、超宽多字节 UTF-8 码点安全分段（>24 字节单行无乱码截断）、`max_lines` + `"..."` 省略号与 `overflowed` 边界；
   * 独立整帧全量参考图 vs `kDirectBuffer` vs `320×16` `kPartialStrip` 逐字节一致。
2. **`test_ttf`（独立 `MCUI_RENDER_TTF=ON`，`VECTOR=OFF`）**：
   * 移动 `Alpha8` 蒙版裁剪 `TextTtf` / `TextTtfN`（独立全帧参考 vs 直写 vs 条带逐字节一致）；
   * `LayoutTtfText` & `DrawTtfTextLayout` 对齐、折行、`max_lines` + `"..."`；
   * **正文满 Atlas 补 `.` 溢出**：槽容量恰好装下正文唯一字形（不含 `.`），因截断追加 `"..."` 导致 `PrepareFrame` 返回 `RenderStatus::kScratchExhausted` 且 `BeginFrame`/`Present` 均为 **0**。
3. **`test_vector`（`MCUI_RENDER_VECTOR=ON`）**：
   * 渐变（Linear/Radial/Conic）、`SurfacePattern` 与 `StrokePattern` 描述符换地址但内容不变返回 `RenderStatus::kIdle`（验证 `EqualPaint` 假阳性修复），ASan 下释放上一帧描述符零 UAF；
   * 通用 `Alpha8` 蒙版与矢量路径统一执行 §3.1 的预乘后按蒙版缩放规则 `S = Scale(S_raw, m)`（允许部分覆盖处与 Spec 20 前旧矢量纯色蒙版存在 1-LSB 整数舍入差异，并补充回归断言：纯色 `RGBA(29, 0, 0, 128)` 全覆盖路径叠加 `m = 128` 以 `kSrcOver` 绘制至透明 `kArgb8888` 输出 `0x40080000`）；`kSrc`（以及 `MCUI_RENDER_EFFECTS=ON` 时的 `kDstIn`/`kSrcIn`）在路径覆盖范围内且位于蒙版矩形外/0 覆盖处清零目标像素（补充矢量路径界外清零断言）。
4. **`test_effects`（`MCUI_RENDER_EFFECTS=ON`）**：
   * `kDstIn` 与 `kSrcIn` 在通用 `Alpha8` 蒙版界外/0 覆盖/部分覆盖下精确像素断言；
   * `FilterDropShadow`：正偏移、**负偏移**、超界偏移、`blur_radius == 0` 与 `> 0`、`include_source = true/false`、`kAlpha8` 与 `kArgb8888` 源、`DropShadowScratchBytes` 精确容量与少 1 B 返回 `kScratchExhausted`（不改 `dst`）、源/目标/scratch 重叠返回 `kInvalidConfig`；将带负偏移阴影的离屏 `Surface` 接入 `Compositor`，校验独立全帧参考 vs 直写 vs `320×16` 双条带逐字节一致。

### 5.3 示例与 `$impeccable` 视觉验收（强制）
* 运行升级后的 `l1_effects_showcase` 输出 4 帧 PNG、脏区图与 JSON 诊断，断言 4 帧直写、`320×16` 双条带与独立全帧参考图逐字节一致且第 4 帧返回 `RenderStatus::kIdle`。
* **必须实际调用 `$impeccable`** 对照 `docs/DESIGN_SYSTEM.md` 审查 `l1_effects_showcase` 渲染截图（重点核查负偏移投影层次感、移动 `Alpha8` 蒙版边缘过渡、多行 `TextLayout` 省略号对齐与信息层级），根据审查意见打磨细节并在 `[HANDOFF]` 中附 `$impeccable` 审查结果、调整项与最终截图路径。

### 5.4 代码与规范红线
* 遵守 `AGENTS.md` §3.1（非 `examples/` 严禁废话注释、TODO、废弃代码；仅允许极少量可验证不变量说明）与单向依赖 `kit -> core -> render -> HAL`。
* `git diff --check` 通过且不提交 `build/`、`.tools/` 或临时产物。

## 6. 变更日志（Changelog）

* **2026-11-23 (Accepted)**：通过 Architect 独立验收（Headless ALL OFF 12/12、7 项单开 13/13、三组交互 14/14、ALL ON 16/16、128 组合归档零残留零堆、ASan/UBSan、WASM、ESP-IDF 5.4 esp32 无 PSRAM 与 `$impeccable` 深浅双主题视觉复核全绿，归档至 `docs/specs/archive/`）。
* **2026-11-23 (Rev 4)**：裁决 `[SPEC_BLOCKER]` 采纳方案 1：在 §5.1 第 1 项明确仅豁免 `l1_nineslice_demo` JSON 中 `arena_peak_bytes` 与 `297d8c2` 的逐字节比对，并要求断言其增量精确等于 `命令槽数 × Δsizeof(DrawCmd)`；其余所有 PNG（含脏区图）与 JSON 字段继续保持逐字节一致。
* **2026-11-23 (Rev 3)**：裁决 `[SPEC_BLOCKER]` 采纳方案 1：明确全图元（含矢量路径）统一采用 §3.1 的预乘后按蒙版缩放顺序 `S = Scale(S_raw, m)`，修订 §5.2 允许部分覆盖处与旧矢量纯色蒙版存在 1-LSB 整数舍入差异，并补充 `RGBA(29, 0, 0, 128)` + `m = 128` → `0x40080000` 回归断言。
* **2026-11-23 (Rev 2)**：裁决两项 `[SPEC_BLOCKER]`：① 采纳方案 1，所有图元（含矢量路径）统一执行 §3.1 蒙版混合语义，修订 §5.2 明确矢量路径在 `kSrc`/`kDstIn`/`kSrcIn` 下于蒙版界外清零目标并补充断言（`kSrcOver` 保持与旧行为逐字节一致）；② 采纳方案 1，在 §3.1 第 4 项明确 `EqualPaint` 按 `PaintType` 检查对应活动联合体成员的非空存在性，杜绝访问非活动联合体成员 UB。
* **2026-11-23 (Rev 1)**：初版冻结为 `Ready`，落实 `docs/L1_ENHANCEMENT_PROPOSAL.md`（Rev 4）Spec 20 全部架构契约、修正 `EqualPaint` 假阳性与 `$impeccable` 视觉验收要求。
