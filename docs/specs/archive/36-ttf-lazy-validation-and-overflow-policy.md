# Spec 36: TTF 按需懒校验与单字形溢出降级策略（P0 止血 #2）

* **Spec 编号**：`36-ttf-lazy-validation-and-overflow-policy`
* **状态**：`Accepted`
* **所属阶段**：v1.10 Field Hardening — Phase 1 (P0 #2: AUD-02 / AUD-03)
* **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `docs/ARCHITECTURE.md`
  4. `docs/L1_ARCHITECTURE.md`
  5. 本 Spec（`docs/specs/36-ttf-lazy-validation-and-overflow-policy.md`）
  6. `include/mooncake_ui/render/ttf.h`、`include/mooncake_ui/render/software_rasterizer.h`、`src/render/ttf_font.cc`、`src/render/software_rasterizer.cc`、`tests/unit/test_ttf.cc`
* **依赖的已验收基线**：`main` 分支提交 `f15e04a`（Spec 01–35 全部归档）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 目标范围（In Scope）

本 Spec 解决审计报告中剩余两项 P0 缺陷，确保大字库（如 CJK TTF）在 MCU 上零 WDT 启动，且超大字形或临时缓存耗尽不会熔断整帧渲染：

1. **`TtfFont::Init()` 取消全字库轮廓预扫，改为表结构校验 + 按字形懒校验（AUD-02）**：
   * `TtfFont::Init()` 保留 SFNT/TTC 头表目录校验、`head`/`hhea`/`hmtx`/`maxp`/`cmap`/`loca`/`glyf` 结构校验，以及 `loca[0..glyph_count]` 偏移单调递增与 `<= glyf.size()` 的 O(N) 整型边界校验（不解析任何字形轮廓点）。
   * 将 `Outlines::ValidGlyph(glyph, 0, budget)` 下沉到运行时按需执行，**覆盖所有调用 `stb_truetype` 或 `EmitOutline()` 的入口**（包括 `TtfGlyphRun::Next()` 在调用 `stbtt_GetGlyphBitmapBox` / `stbtt_IsGlyphEmpty` 之前，以及 `MCUI_RENDER_VECTOR=ON` 时的 `TtfFont::BuildGlyphPath()`），确保损坏的 `glyf` 轮廓或恶意循环复合字形绝不会触发 `stb_truetype` 越界读或死循环。
   * 运行时遇到损坏字形时：`TtfGlyphRun::Next()` 将其视为空字形（`width = 0, height = 0, x_off = 0, y_off = 0`，保留 `advance`）安全跳过；`TtfFont::BuildGlyphPath()` 直接返回 `false` 且不破坏 `out`。
2. **`TtfOverflowPolicy` 与 `PrepareTtfText()` 防整帧熔断 + 丢字诊断计数（AUD-03）**：
   * 在 `include/mooncake_ui/render/ttf.h`（`#if MCUI_RENDER_TTF` 内）新增 `enum class TtfOverflowPolicy : uint8_t { kSkipGlyph = 0, kStrictFail = 1 };`。
   * 在 `SoftwareRasterizer`（`#if MCUI_RENDER_TTF` 内）新增：
     * `void SetTtfOverflowPolicy(TtfOverflowPolicy policy);`
     * `TtfOverflowPolicy GetTtfOverflowPolicy() const;`
     * `uint32_t LastTtfDroppedGlyphs() const;`
   * 默认策略为 `TtfOverflowPolicy::kSkipGlyph`：在 `PrepareTtfText()` 遇到超大字形（超出 `TtfGlyphCache` 单元格或坐标/面积检查失败）、缓存槽位被本帧全部 pin 满、或单字形光栅化 scratch 耗尽时，递增 `last_ttf_dropped_glyphs_` 并跳过该字形继续处理其余字形与命令，**不再中止整帧渲染**；`DrawTtfText()` 跳过未命中/未 pin 的字形，正常绘制其余内容。
   * 显式设置为 `TtfOverflowPolicy::kStrictFail` 时，保持既有严格契约，任一字形溢出/槽位满/scratch 耗尽即中止 `PrepareFrame()` 并返回 `RenderStatus::kScratchExhausted`。
   * 配置级无效（如 `ttf_cache_ == nullptr`、`!ttf_cache_->Valid()`、`!ttf_scratch_.Valid()`、非法 `DrawCmd::payload.ttf_text` 参数）在两种策略下均返回 `RenderStatus::kScratchExhausted`。
3. **单元测试、既有严格用例迁移与 API / Skill 文档同步**：
   * 在 `tests/unit/test_ttf.cc` 中将既有依赖严格报错的两处测试（`PreflightFailureAndRetry`、`LayoutUsesSizedRunsAndPinsEllipsis`）显式配置为 `TtfOverflowPolicy::kStrictFail`，保持严格模式全覆盖。
   * 在 `tests/unit/test_ttf.cc` 新增专项测试：损坏单字形 `glyf` 轮廓懒校验（`Init()` 成功、渲染与 `BuildGlyphPath()` 安全跳过且其余正常字形完整绘制）、默认 `kSkipGlyph` 下超大字形 / 槽位满 / scratch 不足不黑屏且 `LastTtfDroppedGlyphs()` 准确计数并在下一帧 `PrepareFrame()` 清零。
   * 更新 `docs/api/render-extensions.md`，运行 `python3 tools/sync_skill_refs.py` 同步 `skills/mooncake-ui/references/api/`。

### 1.2 明确非目标（Non-Goals）

* 本 Spec **不实现** 超大字形的无缓存分条带直出光栅化回退（`stb_truetype` 不支持原生子带裁剪且在 `kPartialStrip` 下会重复光栅化，成本高于收益）。
* 本 Spec **不改动** `TtfGlyphCache::Find()` 底层数据结构（不新增外部哈希表字段或改动 `TtfGlyphCache` 构造签名）。
* 本 Spec **不修改** `DrawCmd`、`Canvas`、`DisplayList`、`DirtyTracker`、`Compositor`、`FrameStats` ABI、`examples/`、`backends/`、`AGENTS.md` 或 `docs/ARCHITECTURE.md`。
* 当 `MCUI_RENDER_TTF=OFF` 时，本 Spec 改动必须被 `#if MCUI_RENDER_TTF` 完全物理裁剪，ALL OFF 产物与 `sizeof(DrawCmd)` 零变化。

---

## 2. 目录与文件清单

| 文件路径 | 操作 | 职责说明 |
| :--- | :--- | :--- |
| `include/mooncake_ui/render/ttf.h` | 修改 | 新增 `enum class TtfOverflowPolicy : uint8_t` |
| `include/mooncake_ui/render/software_rasterizer.h` | 修改 | `SoftwareRasterizer`（`#if MCUI_RENDER_TTF`）新增溢出策略与丢字诊断计数接口 |
| `src/render/ttf_internal.h` | 修改 | 为 `detail::TtfGlyphRun` 增加内部步进/按需测量辅助接口，使 `PrepareTtfText()` 缓存命中与 `DrawTtfText()` 条带重绘免于重复解析轮廓 |
| `src/render/ttf_font.cc` | 修改 | `Outlines` 拆分为表校验 `ValidTable()` + 懒校验 `ValidGlyph()`（累计检查全组件 `WE_HAVE_INSTRUCTIONS`）；`TtfGlyphRun` 懒校验与缓存命中快速路径；`BuildGlyphPath()` 懒校验；`PrepareTtfText()` 实现 `kSkipGlyph` / `kStrictFail` 策略与 `last_ttf_dropped_glyphs_` |
| `src/render/software_rasterizer.cc` | 修改 | `PrepareFrame()` 开头清零 `last_ttf_dropped_glyphs_`；`DrawTtfText()` 改用步进 + 缓存槽位偏移绘制，免于条带重复解析轮廓 |
| `tests/unit/test_ttf.cc` | 修改 | 既有严格用例切至 `kStrictFail`；新增单字形损坏懒校验与默认 `kSkipGlyph` 降级全套单测 |
| `third_party/stb/stb_truetype.h` | 修改 | 仅在 `stbtt__rasterize_sorted_edges`（v2/v1）扫描线 `STBTT_malloc` 失败时补充判空提前返回与 `/* mooncake-ui: ... */` 适配标注，防止单字形宽度超限且 scratch 耗尽时解引用空指针 |
| `docs/api/render-extensions.md` | 修改 | 补充 `TtfFont::Init` 懒校验说明、`TtfOverflowPolicy` 与 `SoftwareRasterizer` 新方法 |
| `skills/mooncake-ui/references/api/render-extensions.md` | 同步生成 | 执行 `python3 tools/sync_skill_refs.py` 自动同步 |

---

## 3. 公开 API、数据结构与核心不变量

### 3.1 `TtfOverflowPolicy` 与 `SoftwareRasterizer` 扩展接口

在 `include/mooncake_ui/render/ttf.h`（`#if MCUI_RENDER_TTF` 内）：

```cpp
enum class TtfOverflowPolicy : uint8_t {
  kSkipGlyph = 0,
  kStrictFail = 1,
};
```

在 `include/mooncake_ui/render/software_rasterizer.h`（`#if MCUI_RENDER_TTF` 内）：

```cpp
class SoftwareRasterizer : public IRasterizer {
 public:
  // ... 既有接口不变
#if MCUI_RENDER_TTF
  void SetTtfCache(TtfGlyphCache* cache, TtfScratch scratch);
  std::size_t LastTtfScratchPeakBytes() const;
  void SetTtfOverflowPolicy(TtfOverflowPolicy policy);
  TtfOverflowPolicy GetTtfOverflowPolicy() const;
  uint32_t LastTtfDroppedGlyphs() const;
#endif
  // ...
#if MCUI_RENDER_TTF
 private:
  // ... 既有私有成员不变
  TtfOverflowPolicy ttf_overflow_policy_ = TtfOverflowPolicy::kSkipGlyph;
  uint32_t last_ttf_dropped_glyphs_ = 0;
#endif
};
```

* **状态清零不变量**：
  * `SetTtfCache()` 同步清零 `last_ttf_scratch_peak_bytes_ = 0` 与 `last_ttf_dropped_glyphs_ = 0`（不重置 `ttf_overflow_policy_`）。
  * `PrepareFrame()` 入口在 `#if MCUI_RENDER_TTF` 分支中清零 `last_ttf_scratch_peak_bytes_ = 0` 与 `last_ttf_dropped_glyphs_ = 0`。

### 3.2 `TtfFont` 懒校验安全不变量（`src/render/ttf_font.cc`）

* **`Outlines::ValidTable()`**：
  * 校验 `count > 0`、`format == 0 || format == 1`、`loca.size() >= static_cast<std::size_t>(count + 1) * (format == 0 ? 2 : 4)`。
  * 单遍顺序扫描 `loca[0..count]`，校验 `offset >= previous && offset <= glyf.size()`。
  * **严禁**在 `TtfFont::Init()` 中循环调用 `ValidGlyph()`。
* **运行时按字形懒校验（零越界安全底线）**：
  * `TtfGlyphRun::Next(TtfPlacement& out)` 在推进 `previous_` 后、调用 `stbtt_GetGlyphBitmapBox` / `stbtt_IsGlyphEmpty` 之前：
    * 构造 `Outlines` 并校验 `int budget = kMaxOutlinePoints; const bool valid = outlines.ValidGlyph(previous_, 0, budget);`。
    * 若 `!valid`：**不得调用任何 `stbtt_*` 轮廓/边界函数**；直接输出空字形 `out = {previous_, x, y, 0, 0, 0, 0, NarrowMetric(advance * double{scale_})}` 并返回 `true`（保持水平步进与后续字形正常排版）。
  * `TtfFont::BuildGlyphPath()`（`#if MCUI_RENDER_VECTOR`）：在调用 `EmitOutline()` 之前先校验 `int budget = kMaxOutlinePoints; if (!outlines.ValidGlyph(glyph, 0, budget)) return false;`。
  * 合法字形行为与之前 **bit-exact 一致**。

### 3.3 `PrepareTtfText()` 溢出降级契约（`src/render/ttf_font.cc`）

在 `SoftwareRasterizer::PrepareTtfText(const DrawCmd& cmd)` 中：

1. 命令参数校验（`text.font == nullptr || !text.font->Valid() || text.size_px_x4 == 0 || (text.utf8 == nullptr && text.text_len != 0) || text.ellipsis_dots > 3`）失败时，**无条件返回 `false`**。
2. 遍历 `run.Next(glyph)` 的每个非空字形（`glyph.width > 0 && glyph.height > 0`）：
   * 命中 `cache.Find(...)`：标记 `pinned = true`、更新 `last_used_frame`，继续。
   * 未命中时，以下三种情况属于**单字形溢出/资源不足**：
     1. 尺寸或偏移超限：`glyph.width > cache.CellWidth() || glyph.height > cache.CellHeight() || glyph.x_off < INT16_MIN || glyph.x_off > INT16_MAX || glyph.y_off < INT16_MIN || glyph.y_off > INT16_MAX || int64_t{glyph.height - 1} * cache.CellWidth() + glyph.width > INT_MAX`；
     2. 缓存槽位耗尽：`choice == cache.slot_capacity_`（所有槽位均已被本帧 pin）；
     3. 单字形光栅化 scratch 耗尽：`!detail::RasterizeTtf(...)`（注意：若 `slot` 原已清空，保持未占用状态，不写入半成品槽位）。
   * 命中上述任一情况时：
     * 递增 `last_ttf_dropped_glyphs_`（饱和计数或普通 `uint32_t` 自增）。
     * 若 `ttf_overflow_policy_ == TtfOverflowPolicy::kStrictFail`，立即返回 `false`。
     * 若 `ttf_overflow_policy_ == TtfOverflowPolicy::kSkipGlyph`，`continue` 跳过当前字形，继续处理后续字形；整条命令处理完毕返回 `true`。
3. **跨帧脏区与恢复契约（`Compositor` / `DirtyTracker` 零改动边界）**：
   * `Compositor::RenderFrame()` 与 `DirtyTracker` 保持严格的 `DisplayList` 差异驱动，**不追踪**单命令的跨帧丢字历史，也不为内容未变的 `DrawCmd` 追溯标脏。
   * 在 `kSkipGlyph` 下若某帧发生丢字（`LastTtfDroppedGlyphs() > 0`），后续帧即使缓存槽位释放或重配 cache/scratch，内容未变化的既有 `DrawCmd` 区域不会自动重绘；调用方在观测到 `LastTtfDroppedGlyphs() > 0` 后，如需在缓存压力缓解后补绘未变命令，须显式调用 `Compositor::Invalidate(rect)` 或 `Compositor::InvalidateAll()`（若需要原子级整帧失败重试契约，须使用 `TtfOverflowPolicy::kStrictFail`）。此契约须同步写入 `docs/api/render-extensions.md`。

---

## 4. 边界条件与错误处理

1. **复合字形自引用/深度超限/坏轮廓**：构造一个 `loca` 合法但目标字形轮廓数据损坏（如负轮廓数 `-2`、截断坐标字节、或复合字形循环引用自身）的 TTF 副本：
   * `TtfFont::Init()` 必须返回 `true`（证明 `Init()` 未做全量轮廓扫描）；
   * `Canvas::TextTtf()`、`Compositor::RenderFrame()`、`RenderToSurface()` 与 `TtfFont::BuildGlyphPath()` 均不得崩溃或越界读；损坏字形安全跳过，同行其余合法字形完整渲染。
2. **混合字号与同帧保底渲染**：同一帧内包含 `FillRect` + 正常字号 TTF 文本 + 超大字号（超出 `cell_width`/`cell_height`）TTF 文本：
   * 在默认 `kSkipGlyph` 下，`RenderFrame()` 返回 `RenderStatus::kOk`，`LastTtfDroppedGlyphs() > 0`，`FillRect` 与正常字号文本像素完整输出；
   * 切到下一帧无溢出文本时，`LastTtfDroppedGlyphs()` 必须归零为 `0`。
3. **无缓存/无效 scratch 仍为配置错误**：当 `ttf_cache_ == nullptr`、`!ttf_cache_->Valid()` 或 `!ttf_scratch_.Valid()` 时，即使处于 `kSkipGlyph`，`PrepareFrame()` 仍返回 `RenderStatus::kScratchExhausted`（不掩盖未配置错误）。
4. **注释与零堆红线**：
   * `include/`、`src/`、`tests/` 严守 `AGENTS.md` §3.1 极简不变量注释红线；
   * `libmcui_render.a`（ALL OFF 与 TTF=ON）及 `libmcui_core.a` 不引入任何默认堆分配未定义符号。

---

## 5. 可执行验收标准（Acceptance Criteria）

Implementer 交付 `[HANDOFF]` 前必须实测以下全部检查并贴出真实输出：

1. **默认 Headless 全量构建与单测（ALL OFF 扩展）**：
   ```sh
   cmake --preset headless
   cmake --build --preset headless --clean-first
   ctest --preset headless --output-on-failure
   ```
   必须零编译警告，14/14 全部通过。
2. **开启 Vector + Effects + TTF 组合回归**：
   ```sh
   cmake -S . -B build/headless-ext -DCMAKE_BUILD_TYPE=Release -DMCUI_BUILD_HEADLESS=ON -DBUILD_TESTING=ON \
     -DMCUI_RENDER_VECTOR=ON -DMCUI_RENDER_EFFECTS=ON -DMCUI_RENDER_TTF=ON
   cmake --build build/headless-ext --clean-first
   ctest --test-dir build/headless-ext --output-on-failure
   rm -rf build/headless-ext
   ```
   必须零编译警告，17/17 全部通过（含 `test_ttf` 全部新增与迁移用例）。
3. **WASM 预设零回归构建**：
   ```sh
   source .tools/emsdk/emsdk_env.sh
   cmake --preset wasm
   cmake --build --preset wasm --clean-first
   ```
   必须零警告编出 `build/wasm/` 全部产物。
4. **专项检查项**：
   * **API 与 Skill 同步校验**：
     ```sh
     python3 tools/sync_skill_refs.py --check
     ```
     必须输出 `OK: 7 API reference files in sync.`。
   * **零隐式堆分配符号校验**：
     ```sh
     nm -u build/headless/libmcui_render.a | grep -E '\b(malloc|calloc|realloc|free|_Znwm|_Znam|_ZdlPv|_ZdaPv)\b' || true
     nm -u build/headless/libmcui_core.a | grep -E '\b(malloc|calloc|realloc|free|_Znwm|_Znam|_ZdlPv|_ZdaPv)\b' || true
     ```
     必须无新增默认堆分配未定义符号。
   * **白名单与注释核查**：确认 `git diff --name-only` 仅包含 §2 白名单文件，且非 `examples/` 改动文件符合 `AGENTS.md` §3.1 注释红线。
   * **横向安全审查（`codex 6.2 astra`）**：在 `codex 6.2 sol` 交付 `[HANDOFF]` 后、提交主 Architect 终审前，由 `codex 6.2 astra` 执行一次只读横向安全与回归审查（重点核查 `stb_truetype` 所有入口是否存在未校验 `glyf` 绕过路径、复合字形递归/预算边界、缓存槽位驱逐与失败状态一致性）。

---

## 6. 变更日志（Changelog）

* **2026-11-27**：初版冻结为 `Ready`（Architect）。覆盖审计项 AUD-02（`TtfFont::Init()` 取消全字库轮廓预扫改为 `loca` 表校验 + `TtfGlyphRun::Next()` / `BuildGlyphPath()` 按字形懒校验防 `stb_truetype` 越界）与 AUD-03（`TtfOverflowPolicy` 默认 `kSkipGlyph` 防整帧熔断 + `LastTtfDroppedGlyphs()` 诊断计数 + 既有严格用例切至 `kStrictFail`）。
* **2026-11-27**：裁决 `[SPEC_BLOCKER]`（Sub-Architect）。采纳方案 1，严守 §1.2 不修改 `Compositor` / `DirtyTracker` 白名单边界：在 §3.3 明确 `kSkipGlyph` 跨帧恢复契约——`Compositor` 不追踪跨帧丢字历史，调用方观测到 `LastTtfDroppedGlyphs() > 0` 后如需补绘未变命令区域，须显式调用 `Compositor::Invalidate(rect)` / `Compositor::InvalidateAll()`（或切换 `kStrictFail`），并同步写入 `docs/api/render-extensions.md`。
* **2026-11-27**：裁决 `[SPEC_BLOCKER]` #2（Sub-Architect）。采纳方案 1，将 `third_party/stb/stb_truetype.h` 纳入 §2 白名单（严格限定在 `stbtt__rasterize_sorted_edges` v2/v1 扫描线 `STBTT_malloc` 失败时增加 `if (scanline == NULL) return;` 及 `/* mooncake-ui: ... */` 适配标注，复用第 2890 行既有适配惯例与 `AGENTS.md` §3.1 规定），并要求在 `tests/unit/test_ttf.cc` 补充宽度 `> 64` 像素字形在扫描线分配点耗尽 scratch 的回归单测。
* **2026-11-27**：裁决 `codex 6.2 astra` 横向审查意见（Sub-Architect）。将 `src/render/ttf_internal.h` 纳入 §2 白名单（仅内部 `#if MCUI_RENDER_TTF` 步进/按需测量辅助），要求修复 P0 #1（复合字形所有组件累计检查 `WE_HAVE_INSTRUCTIONS` 尾部指令长度）、P1 #2（`PrepareTtfText()` 缓存命中与 `DrawTtfText()` 条带重绘免重复轮廓校验）与 P1 #3（精确锁定深度 32/33 与预算耗尽边界单测）；P0 #2 系 Spec 36 本身未跟踪文件，属正常推进状态；P1 #1（轮廓点与 `glyf` 声明包围盒严格一致校验）延后不纳入本 Spec，避免误拒真实字库中 off-curve 控制点略超声明包围盒的合法字形。
* **2026-11-27**：状态更新为 `In Review`（Sub-Architect）。`codex 6.2 sol` 完成全部修复，`codex 6.2 astra` 二轮只读复检 `PASS`；Sub-Architect 亲自实测 §5 全部命令（Headless ALL OFF 14/14、Vector+Effects+TTF 17/17、WASM 零警告、`sync_skill_refs.py --check`、`nm -u` 零隐式堆符号、9 文件白名单与零废话注释检查）全部通过，移交主 Architect 执行最终验收与归档。
* **2026-11-27（Accepted / Architect）**：完成终审源码走查与全套实测验证（`headless` ALL OFF 14/14 零警告、`headless-ext` VECTOR+EFFECTS+TTF 17/17 零警告、`wasm` 零警告、`sync_skill_refs.py --check` 7/7 同步、`nm -u` ALL OFF 与 TTF=ON 均零隐式堆符号、零废话注释与 9 文件白名单全部合规），标记 `Accepted` 并归档至 `docs/specs/archive/`。
