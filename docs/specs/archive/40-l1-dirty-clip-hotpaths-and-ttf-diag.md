# Spec 40: L1 可见脏区裁剪、RGB565 光栅热路径、TTF 诊断与 GCC 13 兼容修复

* **Spec 编号**：`40-l1-dirty-clip-hotpaths-and-ttf-diag`
* **状态**：`Accepted`
* **所属阶段**：v1.11 — L1 Rendering & Diagnostics Hardening
* **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `docs/ARCHITECTURE.md`
  4. `docs/L1_ARCHITECTURE.md`
  5. 本 Spec（`docs/specs/40-l1-dirty-clip-hotpaths-and-ttf-diag.md`）
* **依赖的已验收 Spec**：Spec 36（TTF 懒校验与溢出降级策略）、Spec 37（线性 `DirtyTracker` 与 `DisplayList` 索引）、Spec 39（`IBlitFillAccelerator` 细粒度 2D 加速钩子）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 本阶段范围
1. **GCC 13 编译错误与告警修复**：
   * 修复 `tests/unit/test_compositor.cc` 中 `AcceleratorReplaysNonzeroStripOrigins()` 的 lambda 未捕获局部 `constexpr` `kCaps` 导致的 GCC 13 编译失败。
   * 将 `backends/headless/headless_backend.cc` 中 `WritePng()` 的 `std::unique_ptr<std::FILE, decltype(&std::fclose)>` 替换为零开销自定义函数对象删除器，消除 GCC 13 `-Wignored-attributes` 告警。
2. **`DirtyTracker` 自动损伤限定于可见裁剪交集**：
   * 将 `src/render/dirty_tracker.cc` 的 `DirtyBounds(const DrawCmd& cmd)` 统一为 `cmd.bounds.Intersect(cmd.clip)`，使所有命令（无论是否挂载 `alpha_mask`）的自动损伤与绘制顺序变化交集均仅覆盖可见区域。
   * 完整保留显式 `dirty_hint` 与 `MCUI_RENDER_EFFECTS` 的 `PassOutputAffectedBy` / `PropagatePassChanges` 契约。
3. **RGB565 软件光栅热路径补齐（像素比特级无损）**：
   * `DrawRoundRect`：在 `Legacy`（RGB565 / RGB565Swapped、无 `alpha_mask`、`kSrcOver`、无抖动）路径下，对**不透明填充 + 不透明正描边 + 有内部区域 + `border <= radius`**的圆角矩形，在顶/底圆角行中将左右圆角之间的直边区间交由 `area.PaintRow` 批量填充，仅左右圆角列执行 SDF 覆盖率计算（与 Spec 39 `IBlitFillAccelerator` 中间矩形拆分正交互补）。
   * `DrawTtfText`：在无 `alpha_mask`、2 字节 RGB565 目标、`kSrcOver`、无抖动条件下分派至 `RasterArea<true>`（与位图文本 `kText` 保持一致）。
4. **TTF 准备失败精细诊断与 `em` 字号换算辅助**：
   * 新增 `TtfFailureReason` 与 `TtfPrepareDiag`，在 `SoftwareRasterizer` 暴露 `const TtfPrepareDiag& LastTtfDiag() const`，清晰区分「缺少缓存或 scratch」「无效命令」「字形尺寸超图集单元」「当帧槽位耗尽」「scratch 耗尽」并记录出错字形与单元尺寸。
   * 在 `TtfFont` 新增只读辅助方法 `float PixelHeightForEm(float em_px) const`，将外部框架（如 LVGL TinyTTF / CSS）的 `em` 字号换算为 MooncakeUI 的 `size_px`（`ascent - descent` 标尺）。

### 明确非目标（Non-Goals）
* **不修改** `TtfGlyphCache` 的固定单元内存模型，**不引入**变长单元、动态图集打包或 `TtfGlyphCache` 内置查找提示表（`lookup_hints_`）。
* **不修改** `TtfFont::Metrics(size_px)`、`Canvas::TextTtf` 等既有 API 的 `size_px` 语义与默认行为。
* **不修改** `RenderStatus` 枚举值与 `Compositor` / `DrawCmd` ABI。
* **不修改** L2（`mcui::core`）、L3（`mcui::kit`）、`docs/ARCHITECTURE.md`、`docs/api/`、`skills/` 或 `AGENTS.md`（文档与 Skill 同步由 Architect 在验收后处理）。

---

## 2. 目录与文件清单（精确白名单）

仅允许修改以下文件（严禁新增或修改白名单外文件）：

| 路径 | 操作 | 变更摘要 |
| :--- | :--- | :--- |
| `include/mooncake_ui/render/ttf.h` | 修改 | 新增 `TtfFailureReason`、`TtfPrepareDiag`、`TtfFont::PixelHeightForEm(float em_px) const` |
| `include/mooncake_ui/render/software_rasterizer.h` | 修改 | 新增 `SoftwareRasterizer::LastTtfDiag() const` 及私有成员 `last_ttf_diag_` |
| `src/render/dirty_tracker.cc` | 修改 | `DirtyBounds(cmd)` 统一返回 `cmd.bounds.Intersect(cmd.clip)` |
| `src/render/software_rasterizer.cc` | 修改 | `DrawRoundRect` 不透明描边直边批填、`DrawTtfText` 补齐 `RasterArea<true>` 分支、`PrepareFrame` 重置并记录 `last_ttf_diag_` |
| `src/render/ttf_font.cc` | 修改 | 实现 `TtfFont::PixelHeightForEm`、`SoftwareRasterizer::LastTtfDiag`，并在 `SetTtfCache` / `PrepareTtfText` 中重置与填充 `last_ttf_diag_` |
| `backends/headless/headless_backend.cc` | 修改 | 替换 `WritePng` 的 `std::FILE` 自定义删除器消除 GCC 13 `-Wignored-attributes` |
| `tests/unit/test_compositor.cc` | 修改 | 补齐 `AcceleratorReplaysNonzeroStripOrigins` 中 lambda 对 `kCaps` 的捕获 |
| `tests/unit/test_dirty_tracker.cc` | 修改 | 更新暴力参考模型可见交集逻辑并新增裁剪区滚动/移动/完全不可见回归用例 |
| `tests/unit/test_raster_quality.cc` | 修改 | 新增不透明圆角描边（含 `border == radius`、裁剪与两种 RGB565 字节序）标量参考对照用例 |
| `tests/unit/test_ttf.cc` | 修改 | 新增 RGB565 `DrawTtfText` 标量混合对照、`TtfPrepareDiag` 五类原因验证（含 `kSkipGlyph` 与 `kStrictFail`）及 `PixelHeightForEm` 单测 |

---

## 3. 公开 API、数据结构与核心不变量

### 3.1 `include/mooncake_ui/render/ttf.h`（位于 `#if MCUI_RENDER_TTF` 内）

```cpp
enum class TtfFailureReason : uint8_t {
  kNone = 0,
  kMissingCacheOrScratch = 1,
  kInvalidCommand = 2,
  kGlyphExceedsCell = 3,
  kCacheSlotsExhausted = 4,
  kScratchExhausted = 5,
};

struct TtfPrepareDiag {
  TtfFailureReason last_failure = TtfFailureReason::kNone;
  uint32_t glyph_index = 0;
  uint16_t glyph_width = 0;
  uint16_t glyph_height = 0;
  uint16_t cell_width = 0;
  uint16_t cell_height = 0;
  uint16_t size_px_x4 = 0;
};
```

在 `TtfFont` 公开成员中新增：

```cpp
float PixelHeightForEm(float em_px) const;
```

* **换算公式与边界**：
  * 若 `!Valid() || !std::isfinite(em_px) || em_px <= 0.0f`，返回 `0.0f`。
  * 从已校验的 `head` 表偏移 `18` 读取大端无符号 `uint16_t units_per_em`；若 `units_per_em == 0`，返回 `0.0f`。
  * 从已校验的 `hhea` 表读取 `ascent = I16(hhea + 4)`、`descent = I16(hhea + 6)`（`Init` 已确保 `ascent > descent`）。
  * 以 `double` 计算 `double{em_px} * (ascent - descent) / units_per_em` 后转为 `float` 返回。

### 3.2 `include/mooncake_ui/render/software_rasterizer.h`（位于 `#if MCUI_RENDER_TTF` 内）

```cpp
const TtfPrepareDiag& LastTtfDiag() const;
```

私有成员新增：

```cpp
TtfPrepareDiag last_ttf_diag_{};
```

* **生命周期与重置不变量**：
  * `SetTtfCache(...)` 调用时将 `last_ttf_diag_` 重置为 `{}`。
  * `PrepareFrame(...)` 入口将 `last_ttf_diag_` 重置为 `{}`（与 `last_ttf_scratch_peak_bytes_`、`last_ttf_dropped_glyphs_` 同步重置）。
  * 无论 `TtfOverflowPolicy` 为 `kSkipGlyph` 还是 `kStrictFail`，每次触发丢字或准备失败均更新 `last_ttf_diag_` 为最近一次失败详情：
    1. `PrepareFrame` 或 `PrepareTtfText` 检测到 `ttf_cache_ == nullptr || !ttf_cache_->Valid() || !ttf_scratch_.Valid()`：`last_failure = kMissingCacheOrScratch`，若 `ttf_cache_ != nullptr && ttf_cache_->Valid()` 则填入 `cell_width` / `cell_height`，填入 `size_px_x4 = cmd.payload.ttf_text.size_px_x4`，`glyph_index/width/height = 0`。
    2. `PrepareTtfText` 检测到非法命令字段（`text.font == nullptr || !text.font->Valid() || text.size_px_x4 == 0 || (text.utf8 == nullptr && text.text_len != 0) || text.ellipsis_dots > 3`）：`last_failure = kInvalidCommand`，填入 `cell_width` / `cell_height` / `size_px_x4`，返回 `false`。
    3. 字形超图集单元或偏移/步长越界：`last_failure = kGlyphExceedsCell`，填入 `glyph_index`、裁剪至 `[0, UINT16_MAX]` 的 `glyph_width` / `glyph_height`、`cell_width` / `cell_height`、`size_px_x4`，随后走既有 `drop_glyph()` 逻辑。
    4. 当帧所有图集槽均已固定（`choice == cache.slot_capacity_`）：`last_failure = kCacheSlotsExhausted`，填入同上字段，随后走既有 `drop_glyph()` 逻辑。
    5. `detail::RasterizeTtf(...)` 返回 `false`：`last_failure = kScratchExhausted`，填入同上字段，随后走既有 `drop_glyph()` 逻辑。
  * **兼容性约束**：`PrepareFrame` 的 `RenderStatus` 返回值与 `LastTtfDroppedGlyphs()` 计数逻辑保持完全不变。

### 3.3 `DirtyBounds` 可见裁剪不变量（`src/render/dirty_tracker.cc`）

* `DirtyBounds(const DrawCmd& cmd)` 统一返回 `cmd.bounds.Intersect(cmd.clip)`。
* 当命令内容或 `clip` 变化且不走 `dirty_hint` 时，`AddChanges` 同时提交 `DirtyBounds(old)` 与 `DirtyBounds(cmd)`；新增/移除命令提交其可见交集；`AddOrderChanges` 计算两命令可见交集的重叠区（以及 `MCUI_RENDER_EFFECTS` 下的 `PassOutputAffectedBy`）。
* 显式 `dirty_hint` 与 `PropagatePassChanges` 行为保持不变。

### 3.4 RGB565 软件光栅热路径不变量（`src/render/software_rasterizer.cc`）

1. **`DrawRoundRect` 不透明描边直边行填充**：
   * 仅在 `if constexpr (Legacy)` 且 `border > 0 && border <= radius && has_interior && cmd.color.a == 255 && shape.border_color.a == 255` 时启用。
   * `straight_first = std::clamp(cmd.bounds.x + radius, first, last)`，`straight_last = std::clamp(cmd.bounds.x + width - radius, first, last)`。
   * `color = (row < border || row >= height - border) ? shape.border_color : cmd.color`。
   * 左圆角列 `[first, straight_first)` 与右圆角列 `[straight_last, last)` 走逐像素 SDF 计算，中间直边 `[straight_first, straight_last)` 若非空调用 `area.PaintRow(...)`。
   * **数学不变量**：必须与通用逐像素 SDF 路径在所有像素上比特级完全一致（0 像素偏差）。
2. **`DrawTtfText` `RasterArea<true>` 分支**：
   * 当 `cmd.alpha_mask == nullptr && BytesPerPixel(target.format) == 2 && cmd.blend_mode == BlendMode::kSrcOver && !cmd.dither` 时，使用 `RasterArea<true>{target, origin, visible, mask}`；否则沿用 `RasterArea<false>`。
   * 像素结果必须与既有标量混合公式 `(src * a + dst * (255 - a) + 127) / 255` 在 `kRgb565` 和 `kRgb565Swapped` 下比特级一致。

---

## 4. 边界条件与错误处理

* 严禁使用 C++ 异常与 RTTI（`-fno-exceptions -fno-rtti`），严禁在 L1 热路径引入任何隐式堆分配。
* `TtfPrepareDiag` 中 `glyph_width` / `glyph_height` 从 `int` 写入 `uint16_t` 时必须做 `[0, UINT16_MAX]` 饱和裁剪，防止负数或溢出截断。
* `DrawRoundRect` 中 `straight_first < straight_last` 为假时跳过 `area.PaintRow`（避免窄裁剪窗口下的空调用）。
* `TtfFont::PixelHeightForEm` 对 `NaN`、`Inf`、`<= 0`、未初始化字体或 `unitsPerEm == 0` 一律返回 `0.0f`。

---

## 5. 可执行验收标准（Acceptance Criteria）

1. **默认 Headless 构建与测试（无扩展开关）**：
   * `cmake --preset headless && cmake --build --preset headless --clean-first && ctest --preset headless --output-on-failure` 零警告编译通过，全部单测绿灯。
2. **全扩展构建与测试（含 `TTF` / `EFFECTS` / `VECTOR` / `CODEC_*`）**：
   * 使用独立临时构建目录（交付前删除，严禁留脏工作区）以 `-DMCUI_BUILD_HEADLESS=ON -DBUILD_TESTING=ON -DMCUI_RENDER_VECTOR=ON -DMCUI_RENDER_EFFECTS=ON -DMCUI_RENDER_TTF=ON -DMCUI_RENDER_CODEC_QOI=ON -DMCUI_RENDER_CODEC_PNG=ON -DMCUI_RENDER_CODEC_JPEG=ON -DMCUI_RENDER_CODEC_GIF=ON` 配置、零警告编译并跑通全部 `ctest` 用例（包含 `test_dirty_tracker`、`test_compositor`、`test_raster_quality`、`test_ttf`、`test_effects`、`test_vector`、`test_codecs`）。
3. **新增单测覆盖要求**：
   * `test_dirty_tracker`：覆盖滚动裁剪仅提交可见交集、裁剪框移动擦除旧区、命令完全退出视口仅擦旧区且再次无变化提交 0 脏区，以及 `LargeEditsMatchBruteOrderDiff` 同步可见交集参考。
   * `test_raster_quality`：覆盖不透明圆角描边（普通、`border == radius`、局部裁剪、两种 RGB565 字节序）与标量参考逐像素一致。
   * `test_ttf`：
     * 覆盖 `DrawTtfText` 在 `kRgb565` / `kRgb565Swapped` 下 `alpha = 0 / 121 / 255`、非零 `origin`、带 `stride` 与裁剪的标量混合逐像素一致。
     * 覆盖 `LastTtfDiag()` 全部 5 种失败原因（`kMissingCacheOrScratch`、`kInvalidCommand`、`kGlyphExceedsCell` 含精确字形/单元宽高、`kCacheSlotsExhausted`、`kScratchExhausted`），并验证 `kSkipGlyph` 下丢字也会记录 `LastTtfDiag()` 且下一正常帧重置为 `kNone`。
     * 覆盖 `TtfFont::PixelHeightForEm` 正常换算与非法输入（`0`、负数、`NaN`、未初始化字体）返回 `0.0f`。
4. **代码与协议红线自检**：
   * `git diff --name-only` 严格落在 §2 白名单内。
   * 所有改动文件遵守 `AGENTS.md` §3.1 极简不变量注释规则（禁止废话注释、TODO/FIXME 或注释掉的废弃代码）。
   * 未破坏 `L3 -> L2 -> L1 -> HAL` 单向依赖，无新增隐式堆分配符号。

---

## 6. 变更日志（Changelog）

* **2026-11-28**：初稿冻结为 `Ready`（吸收 Tab5 v1.10 真实有效反馈，剔除混合大小图集与无量化收益的静态查找提示表膨胀）。
