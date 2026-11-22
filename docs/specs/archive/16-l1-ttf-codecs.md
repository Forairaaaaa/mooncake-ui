# Spec 16: L1 运行时 TTF 字体与独立可裁剪图片解码（`MCUI_RENDER_TTF` / `MCUI_RENDER_CODEC_*`）

* **Spec 编号**：16
* **状态**：`Accepted`
* **所属 Phase**：L1 v2 Phase 4（v1.0 收官）
* **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/L1_ARCHITECTURE.md`（Rev 2）、`docs/ARCHITECTURE.md`（v0.9）
* **依赖的已验收 Spec**：`docs/specs/archive/13-l1-v2-foundation.md`（v0.7 基线）；四个模块开关彼此独立且均仅依赖 Core（`MCUI_RENDER_TTF` 的字形轮廓转 `PathBuilder` 辅助接口仅在同时开启 `MCUI_RENDER_VECTOR` 时激活）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 本期范围
在 Spec 13 冻结的多格式 `Surface`、`RenderToSurface`、`RenderStatus` 与 CMake/Kconfig 模块开关之上，交付 L1 v2 最后两类核心媒体能力，全部支持**按开关物理排除源文件、零热路径堆分配、纯宽松许可白名单（MIT / Apache-2.0 / BSD / Zlib / Public Domain，与 `AGENTS.md` §4 及 `docs/L1_ARCHITECTURE.md` §1.2 对齐）**：

1. **运行时 TrueType 字体引擎（`MCUI_RENDER_TTF`，基于 `stb_truetype.h` MIT/PD）**：
   * **两阶段收集 + 帧内 Pin LRU Glyph Atlas**：
     * 录制阶段（`Canvas::TextTtf`）记录 UTF-8 文本视图、预计算 `text_hash`、`font_id`/`font_version`、`size_px` 与精确测量包围盒 `bounds`（绝不在 `DrawCmd` 内记录 Atlas 槽号，杜绝字形淘汰重装触发误 Diff，且 `DrawCmdContentEquals` 绝不解引用上一帧文本指针）。
     * 帧前准备阶段（`SoftwareRasterizer::PrepareFrame`）统一收集去重本帧可见字形并填充至调用方固定 `TtfGlyphCache`，**Pin 锁定至本帧全部脏区/条带回放完成**；LRU 仅在未 Pin 槽间淘汰。
     * 单帧唯一字形数超过槽容量、字形尺寸超过单槽上限（超大字形）或 `TtfScratch` 不足时，在**首个 `BeginFrame`/`Present`/清屏前**返回 `RenderStatus::kScratchExhausted`（绝不驱逐已 Pin 槽或半页失败）。
   * **`STBTT_malloc`/`STBTT_free` 全接管**：全部路由至调用方提供的固定 `TtfScratch` 有界缓冲，核心库零 `malloc`/`free` 符号。
   * **可选矢量字形轮廓桥接（`MCUI_RENDER_TTF && MCUI_RENDER_VECTOR`）**：提供 `TtfFont::BuildGlyphPath` 将指定码点轮廓导出至 `PathBuilder`，供任意大字号旋转、描边与渐变填充使用。
2. **三大独立可裁剪图片解码器（`MCUI_RENDER_CODEC_QOI` / `PNG` / `JPEG`）**：
   * **`MCUI_RENDER_CODEC_QOI`（纯 MIT 原创零堆实现）**：支持 `ProbeQoi`、`DecodeQoiToSurface`（直解至 `kRgb565`/`kRgb565Swapped`/预乘 `kArgb8888`，支持绝对坐标 Bayer 抖动）与顺序逐行流式解码 `DecodeQoiStream`。
   * **`MCUI_RENDER_CODEC_PNG`（基于 [PNGdec](https://github.com/bitbank2/PNGdec)，Apache-2.0 + 随附 Zlib 解压源码）**：支持 `ProbePng`、`DecodePngToSurface` 与顺序逐行流式解码 `DecodePngStream`；隔行 PNG 显式返回 `CodecStatus::kUnsupportedFormat`；解码器状态全放入调用方 `CodecScratch`，零堆分配。
   * **`MCUI_RENDER_CODEC_JPEG`（基于 [JPEGDEC](https://github.com/bitbank2/JPEGDEC)，Apache-2.0）**：支持 `ProbeJpeg`、`DecodeJpegToSurface` 与顺序流式解码 `DecodeJpegStream`，支持 `1/1`、`1/2`、`1/4`、`1/8` 硬件/SIMD 友好缩解码，解码器状态全放入调用方 `CodecScratch`，零堆分配。
   * 明确消费语义：流式回调用于一次性顺序直绘；需要旋转/缩放/脏区/滤镜反复回放的图片统一解码至带 `content_version` 的离屏 `Surface`。
3. **独立验收单测与综合媒体示例（`examples/l1_media_showcase/main.cc`）**：
   * 分别验证四个开关单独开启时的独立编译、单测、链接零残留符号与 ESP32 无 PSRAM 体积增量；
   * 综合开启全部模块时运行 `l1_media_showcase`（同时展示多字号运行时 TTF 文本、TTF 轮廓转矢量渐变大字、QOI / PNG / JPEG 解码贴图与旋转合成、以及 4 帧直写/`320×16` 双条带逐字节一致性与 `$impeccable` 视觉验收）。

### 1.2 明确非目标
* **不引入任何 GPL / LGPL / AGPL / FTL 代码**（例如 FreeType）；所有随库分发的第三方源码必须放于 `third_party/` 并在 `third_party/THIRD_PARTY_LICENSES.md` 中逐文件审计许可与锁定版本/提交哈希。
* **不实现复杂文字排版引擎**（如 BiDi 双向排版、HarfBuzz 连字整形、自动换行引擎；`Canvas::TextTtf` 专注单行 UTF-8 渲染与字距 `kerning`）。
* **不隐式访问文件系统或网络**：所有字体与图片输入均为内存只读缓冲区（`const uint8_t* data, std::size_t size`）或受控顺序读取。
* **不改动全部开关为 `OFF` 时的 `DrawCmd` 体积、旧 API 签名及既有 L1/L2/L3 像素输出**。

---

## 2. 目录与文件清单

### 2.1 新增文件
* `third_party/THIRD_PARTY_LICENSES.md` — 第三方源码许可审计清单（锁定上游仓库、版本/Commit SHA、实际编入文件列表与协议类型）
* `third_party/stb/stb_truetype.h`（及 `LICENSE`）— 仅 `MCUI_RENDER_TTF=ON` 时由 `src/render/ttf_font.cc` 包含编译
* `third_party/pngdec/` — PNGdec 最小必要 C/C++ 源码（含随附 Zlib 解压源码）与许可声明（Apache-2.0 + Zlib，须在 `THIRD_PARTY_LICENSES.md` 逐文件登记），仅 `MCUI_RENDER_CODEC_PNG=ON` 时编入
* `third_party/jpegdec/` — JPEGDEC 最小必要 C/C++ 源码与 `LICENSE`（Apache-2.0），仅 `MCUI_RENDER_CODEC_JPEG=ON` 时编入
* `include/mooncake_ui/render/ttf.h` — `TtfScratch`、`TtfMetrics`、`TtfFont`、`TtfGlyphSlot`、`TtfGlyphCache` 公开接口（`#if defined(MCUI_RENDER_TTF)`）
* `include/mooncake_ui/render/codecs.h` — `ImageInfo`、`CodecScratch`、`CodecStatus`、`DecodeRowCallback`、`JpegScale` 与 QOI/PNG/JPEG 解码接口（各 Codec 段分别受对应开关保护）
* `src/render/ttf_font.cc` — `stb_truetype` 有界 scratch 接管、`TtfFont`、`TtfGlyphCache` 两阶段收集与 Pin LRU 实现（仅 `MCUI_RENDER_TTF` 开启时编入）
* `src/render/codec_qoi.cc` — 纯 MIT 零堆 QOI 解码实现（仅 `MCUI_RENDER_CODEC_QOI` 开启时编入）
* `src/render/codec_png.cc` — PNGdec 零堆适配实现（仅 `MCUI_RENDER_CODEC_PNG` 开启时编入）
* `src/render/codec_jpeg.cc` — JPEGDEC 零堆适配实现（仅 `MCUI_RENDER_CODEC_JPEG` 开启时编入）
* `tests/unit/test_ttf.cc` — TTF 专项单测（仅 `MCUI_RENDER_TTF=ON` 时注册至 CTest）
* `tests/unit/test_codecs.cc` — QOI / PNG / JPEG 解码专项单测（任一 `MCUI_RENDER_CODEC_*=ON` 时注册至 CTest，内部按开启的宏执行对应测试集）
* `examples/l1_media_showcase/main.cc` — TTF + QOI/PNG/JPEG 综合验收示例（`MCUI_BUILD_HEADLESS=ON` 且 `MCUI_RENDER_TTF` + 三个 Codec 均开启时构建；可选配合 `MCUI_RENDER_VECTOR` 展示矢量大字）

### 2.2 修改文件
* `CMakeLists.txt` — 按 `MCUI_RENDER_TTF`、`MCUI_RENDER_CODEC_QOI`、`MCUI_RENDER_CODEC_PNG`、`MCUI_RENDER_CODEC_JPEG`（含 ESP-IDF `CONFIG_*`）分别条件加入对应源码与 `third_party/` 目标，条件注册 `test_ttf`、`test_codecs` 与 `l1_media_showcase`（第三方 C/C++ 文件可单独抑制上游告警，项目自身代码维持 `-Wall -Wextra -fno-exceptions -fno-rtti` 零警告）
* `include/mooncake_ui/render/draw_cmd.h` — `#if defined(MCUI_RENDER_TTF)` 下增加 `CmdType::kTtfText` 与 `DrawCmd::payload.ttf_text`
* `include/mooncake_ui/render/canvas.h` — `#if defined(MCUI_RENDER_TTF)` 下增加 `Canvas::TextTtf`
* `include/mooncake_ui/render/software_rasterizer.h` — `#if defined(MCUI_RENDER_TTF)` 下增加 `SetTtfCache(TtfGlyphCache* cache, TtfScratch scratch)`、`LastTtfScratchPeakBytes()`，并确保 `PrepareFrame` 覆写同时兼容 `VECTOR` 与 `TTF` 单独或组合开启
* `src/render/display_list.cc` — `DrawCmdContentEquals` 支持 `kTtfText`（仅比较值与 `text_hash`，严禁解引用上一帧指针）
* `src/render/dirty_tracker.cc` — `kTtfText` 变更时使用完整 `old.bounds` / `curr.bounds`
* `src/render/canvas.cc` — 实现 `Canvas::TextTtf`（含 UTF-8 测量、精确包围盒计算与 FNV-1a `text_hash`）
* `src/render/compositor.cc` — `Covers()` 对 `kTtfText` 返回 `false`；`SourceBytes()` 纳入 `kTtfText`（字体数据与文本缓冲）防 `RenderToSurface` 读写别名
* `src/render/software_rasterizer.cc` — `PrepareFrame` 与 `Draw` 接入 `kTtfText` 的两阶段收集/Pin 校验与字形光栅混合（支持四类目标格式及 `MCUI_RENDER_EFFECTS=ON` 时的扩展 `BlendMode`）

---

## 3. 公开 API、数据结构与核心不变量

### 3.1 模块独立裁剪不变量
四个开关 `MCUI_RENDER_TTF`、`MCUI_RENDER_CODEC_QOI`、`MCUI_RENDER_CODEC_PNG`、`MCUI_RENDER_CODEC_JPEG` 默认全部为 `OFF`：
* 任意关闭的开关对应的 `.cc` 与 `third_party/` 源文件**不得编入** `mcui_render`，链接静态库（`libmcui_render.a`）中该模块公开与第三方符号数必须严格为 **0**。
* 任意单开或组合开启时，核心静态库（`mcui_render`、`mcui_core`、`mcui_kit`）均不得引入隐式堆分配符号（`malloc`/`calloc`/`realloc`/`free`/`operator new`）。
* `third_party/` 内的上游源码保持原版许可声明完整，不属于 `AGENTS.md` §3.1 零注释检查范围；所有项目自有源码（`include/`、`src/`、`backends/`、`tests/`、`tools/`）继续严格遵守**零注释**红线。

### 3.2 `ttf.h` 公开数据结构与两阶段 Pin 契约（`#if defined(MCUI_RENDER_TTF)`）

```cpp
#pragma once

#if defined(MCUI_RENDER_TTF)

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/render/types.h"
#if defined(MCUI_RENDER_VECTOR)
#include "mooncake_ui/render/vector.h"
#endif

namespace mcui::render {

struct TtfScratch {
  void* data = nullptr;
  std::size_t size_bytes = 0;

  constexpr bool Valid() const { return data != nullptr && size_bytes > 0; }
};

struct TtfMetrics {
  int16_t ascent = 0;
  int16_t descent = 0;
  int16_t line_gap = 0;
  int16_t line_height = 0;
};

struct TtfGlyphSlot {
  uint32_t font_id = 0;
  uint32_t font_version = 0;
  uint32_t glyph_index = 0;
  uint16_t size_px_x4 = 0;
  uint16_t width = 0;
  uint16_t height = 0;
  int16_t x_off = 0;
  int16_t y_off = 0;
  int16_t advance_px = 0;
  uint32_t last_used_frame = 0;
  bool occupied = false;
  bool pinned = false;
};

class TtfFont {
 public:
  TtfFont() = default;

  bool Init(const uint8_t* ttf_data, std::size_t ttf_size, uint32_t font_id,
            uint32_t font_version = 0);
  bool Valid() const;
  uint32_t FontId() const;
  uint32_t FontVersion() const;
  const uint8_t* Data() const;
  std::size_t DataSize() const;

  TtfMetrics Metrics(float size_px) const;
  int16_t MeasureTextWidth(const char* utf8, float size_px) const;

#if defined(MCUI_RENDER_VECTOR)
  bool BuildGlyphPath(uint32_t codepoint, float size_px, PathBuilder& out,
                      PointF origin = {}) const;
#endif

 private:
  friend class TtfGlyphCache;
  friend class SoftwareRasterizer;

  const uint8_t* data_ = nullptr;
  std::size_t size_ = 0;
  uint32_t font_id_ = 0;
  uint32_t font_version_ = 0;
  int32_t font_offset_ = 0;
  int32_t loca_ = 0;
  int32_t head_ = 0;
  int32_t glyf_ = 0;
  int32_t hhea_ = 0;
  int32_t hmtx_ = 0;
  int32_t kern_ = 0;
  int32_t gpos_ = 0;
  int32_t index_map_ = 0;
  int32_t index_to_loc_format_ = 0;
  int32_t num_glyphs_ = 0;
  bool valid_ = false;
};

class TtfGlyphCache {
 public:
  TtfGlyphCache() = default;
  TtfGlyphCache(TtfGlyphSlot* slots, std::size_t slot_capacity, uint8_t* atlas_bytes,
                std::size_t atlas_bytes_capacity, uint16_t cell_width, uint16_t cell_height);

  bool Valid() const;
  void Clear();
  void BeginFrame();

  std::size_t SlotCapacity() const;
  std::size_t UsedSlots() const;
  std::size_t PinnedSlots() const;
  uint32_t EvictionCount() const;
  uint16_t CellWidth() const;
  uint16_t CellHeight() const;

  const TtfGlyphSlot* Find(uint32_t font_id, uint32_t font_version, uint32_t glyph_index,
                           uint16_t size_px_x4) const;
  const uint8_t* SlotPixels(std::size_t slot_index) const;

 private:
  friend class SoftwareRasterizer;

  TtfGlyphSlot* slots_ = nullptr;
  std::size_t slot_capacity_ = 0;
  uint8_t* atlas_bytes_ = nullptr;
  std::size_t atlas_bytes_capacity_ = 0;
  uint16_t cell_width_ = 0;
  uint16_t cell_height_ = 0;
  uint32_t frame_counter_ = 0;
  uint32_t eviction_count_ = 0;
};

}

#endif
```

#### `TtfFont`、`TtfGlyphCache` 与 `Canvas::TextTtf` 不变量
1. **`TtfGlyphCache` 固定槽容量**：`Valid()` 要求 `slots != nullptr && slot_capacity > 0 && atlas_bytes != nullptr && cell_width > 0 && cell_height > 0 && atlas_bytes_capacity >= slot_capacity * std::size_t{cell_width} * cell_height`。
2. **`Canvas::TextTtf` 签名**：
   ```cpp
   #if defined(MCUI_RENDER_TTF)
   bool TextTtf(uint32_t id, Point origin, const char* utf8, const TtfFont& font, float size_px,
                Color color, uint32_t content_version = 0, BlendMode blend = BlendMode::kSrcOver,
                bool dither = false, const Rect& dirty_hint = {});
   #endif
   ```
   * 校验 `utf8 != nullptr && font.Valid() && std::isfinite(size_px) && size_px > 0.0f`；空字符串返回 `true` 不写入命令；参数非法返回 `false`。
   * `size_px` 量化为 `size_px_x4 = static_cast<uint16_t>(std::clamp(std::lround(size_px * 4.0f), 1L, 65535L))` 作为缓存键与 Diff 键（精度 `0.25 px`）。
   * 录制期计算 UTF-8 字节长度 `text_len`、64 位 FNV-1a `text_hash` 与精确设备空间包围盒 `bounds`（基于 `font.Metrics(size_px)` 与逐字形包围盒/步进计算，确保包含全部字形外延不裁切），存入 `DrawCmd::payload.ttf_text`。
   * **`DrawCmdContentEquals` 绝不解引用上一帧 `utf8` 或 `font` 指针**：仅比较 `font_id`、`font_version`、`size_px_x4`、`origin`、`text_len`、`text_hash`、`bounds`、`clip`、`color`、`blend_mode`、`dither`、`content_version`。
   * **槽号无关 Diff**：同一字形因 LRU 淘汰后被重装进不同槽号时，`DrawCmd` 不变，帧间 Diff 严格保持 `kIdle`（零误刷）。
3. **两阶段收集 + 帧内 Pin（`SoftwareRasterizer::PrepareFrame`）**：
   * 若 `list` 中在 `viewport` 内无可见 `kTtfText` 命令，不要求配置 `TtfGlyphCache` / `TtfScratch`。
   * 若存在可见 `kTtfText`：
     * 校验 `ttf_cache_ != nullptr && ttf_cache_->Valid() && ttf_scratch_.Valid()`，否则返回 `RenderStatus::kScratchExhausted`（在首个 `BeginFrame`/`Present`/清屏前）。
     * 调用 `ttf_cache_->BeginFrame()`（清除所有槽的 `pinned` 标志并递增 `frame_counter_`）。
     * 遍历每条可见 `kTtfText` 的全部 UTF-8 码点（跳过无可见位图的空白字形，如空格，仅保留其步进）：
       * 命中缓存：置 `pinned = true`、更新 `last_used_frame`；
       * 未命中：先查字形位图宽高 `(gw, gh)`；若 `gw > cell_width || gh > cell_height`（**超大字形**），立即返回 `RenderStatus::kScratchExhausted`；
       * 优先选空槽，否则在所有 `pinned == false` 的槽中选 `last_used_frame` 最小者淘汰（`eviction_count_++`）；若**全部槽均已 `pinned`**（单帧唯一字形数超容量），**绝不驱逐已 Pin 槽**，立即返回 `RenderStatus::kScratchExhausted`；
       * 复位 `ttf_scratch_`（每字形独立使用），调用 `stbtt_MakeGlyphBitmap` 光栅化至目标槽像素区（若 `STBTT_malloc` 超出 `ttf_scratch_.size_bytes` 则失败并返回 `RenderStatus::kScratchExhausted`），更新峰值 `last_ttf_scratch_peak_bytes_` 并置 `pinned = true`。
   * **多 `Draw` / 多条带一致性**：实际 `Draw` 阶段只读已 Pin 的 `TtfGlyphCache` 槽像素，绝不触发重光栅或淘汰，确保 `kDirectBuffer` 与 `kPartialStrip` 逐字节一致。

### 3.3 `codecs.h` 公开数据结构与三类解码器 API

```cpp
#pragma once

#if defined(MCUI_RENDER_CODEC_QOI) || defined(MCUI_RENDER_CODEC_PNG) || \
    defined(MCUI_RENDER_CODEC_JPEG)

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/render/surface.h"
#include "mooncake_ui/render/types.h"

namespace mcui::render {

struct ImageInfo {
  int16_t width = 0;
  int16_t height = 0;
  uint8_t channels = 0;
  PixelFormat native_format = PixelFormat::kRgb565;
};

struct CodecScratch {
  void* data = nullptr;
  std::size_t size_bytes = 0;

  constexpr bool Valid() const { return data != nullptr && size_bytes > 0; }
};

enum class CodecStatus : uint8_t {
  kOk = 0,
  kInvalidData = 1,
  kUnsupportedFormat = 2,
  kInvalidConfig = 3,
  kScratchExhausted = 4,
};

using DecodeRowCallback = bool (*)(int16_t y, const uint8_t* row_bytes, int16_t width,
                                   PixelFormat row_format, void* user_data);

#if defined(MCUI_RENDER_CODEC_QOI)
std::size_t QoiStreamScratchBytes(int16_t width, PixelFormat row_format);
CodecStatus ProbeQoi(const uint8_t* data, std::size_t size, ImageInfo& out_info);
CodecStatus DecodeQoiToSurface(const uint8_t* data, std::size_t size, const Surface& target,
                               bool dither = false);
CodecStatus DecodeQoiStream(const uint8_t* data, std::size_t size, PixelFormat row_format,
                            CodecScratch scratch, DecodeRowCallback cb, void* user_data = nullptr,
                            bool dither = false);
#endif

#if defined(MCUI_RENDER_CODEC_PNG)
std::size_t PngDecoderScratchBytes(int16_t max_width = 0);
CodecStatus ProbePng(const uint8_t* data, std::size_t size, ImageInfo& out_info,
                     CodecScratch scratch);
CodecStatus DecodePngToSurface(const uint8_t* data, std::size_t size, const Surface& target,
                               CodecScratch scratch, bool dither = false);
CodecStatus DecodePngStream(const uint8_t* data, std::size_t size, PixelFormat row_format,
                            CodecScratch scratch, DecodeRowCallback cb, void* user_data = nullptr,
                            bool dither = false);
#endif

#if defined(MCUI_RENDER_CODEC_JPEG)
enum class JpegScale : uint8_t {
  kFull = 0,
  kHalf = 1,
  kQuarter = 2,
  kEighth = 3,
};

std::size_t JpegDecoderScratchBytes(int16_t max_width = 0);
CodecStatus ProbeJpeg(const uint8_t* data, std::size_t size, ImageInfo& out_info,
                      CodecScratch scratch, JpegScale scale = JpegScale::kFull);
CodecStatus DecodeJpegToSurface(const uint8_t* data, std::size_t size, const Surface& target,
                                CodecScratch scratch, JpegScale scale = JpegScale::kFull);
CodecStatus DecodeJpegStream(const uint8_t* data, std::size_t size, PixelFormat row_format,
                             CodecScratch scratch, DecodeRowCallback cb, void* user_data = nullptr,
                             JpegScale scale = JpegScale::kFull);
#endif

}

#endif
```

#### 解码器统一契约
1. **目标格式支持**：
   * `Decode*ToSurface` 与 `Decode*Stream` 均支持 `kRgb565`、`kRgb565Swapped`、预乘 `kArgb8888`（传入 `kAlpha8` 返回 `CodecStatus::kInvalidConfig`）。
   * 输出至 `kArgb8888` 时**严格按预乘 Alpha 编码**（与 Spec 13 契约 100% 一致）；输出至 `kRgb565`/`kRgb565Swapped` 且 `dither == true` 时使用绝对像素坐标 `(x, y)` 4×4 Bayer 抖动量化（再按需字节交换）。
2. **尺寸与配置校验**：
   * `Decode*ToSurface` 要求 `target.Valid()` 且 `target.width >= decoded_width && target.height >= decoded_height`（或精确匹配 `==`，为清晰与防误用：**要求 `target.width == decoded_width && target.height == decoded_height`**，不匹配返回 `CodecStatus::kInvalidConfig` 且不修改 `target`）。
   * `Decode*Stream` 要求 `cb != nullptr`；若回调返回 `false`，立即安全中止解码并返回 `CodecStatus::kOk`（允许提前取消）或清晰约定：回调返回 `false` 中止解码并返回 `CodecStatus::kInvalidConfig`？更直观：**回调返回 `false` 立即中止解码并返回 `CodecStatus::kOk`**（标准流式提前停止语义，单测覆盖）。
3. **容错与不支持格式**：
   * 空指针、长度不足、魔数错误、截断流均安全返回 `CodecStatus::kInvalidData`，绝不越界读取。
   * **隔行 PNG（Adam7）** 显式返回 `CodecStatus::kUnsupportedFormat`；`CodecScratch` 小于所需字节数时立即返回 `CodecStatus::kScratchExhausted` 且绝不改写目标或越界写 scratch。
   * **JPEG 缩放**：`ProbeJpeg(..., scale)` 返回缩放后的目标宽高；`DecodeJpegToSurface` / `DecodeJpegStream` 按 `kFull`/`kHalf`/`kQuarter`/`kEighth`（1/1、1/2、1/4、1/8）输出对应尺寸。

---

## 4. 边界条件与错误处理

* **无异常（`-fno-exceptions`）**：所有接口通过 `bool`、`RenderStatus` 或 `CodecStatus` 显式报错。
* **损坏 / 截断字体与图片**：`TtfFont::Init`、`Probe*`、`Decode*` 面对空指针、0 字节、截断流、越界偏移或非法 UTF-8 字节序列（非法 UTF-8 替换为 U+FFFD 或安全跳过不越界）均不得崩溃或触发 ASan/UBSan。
* **TTF Atlas 容量耗尽与超大字形**：
  * 单帧唯一字形数 > `slot_capacity` → `PrepareFrame` 返回 `RenderStatus::kScratchExhausted`，`BeginFrame`/`Present` 调用为 `0`，离屏 `RenderToSurface` 目标逐字节不变。
  * 超大字号导致单字形超出 `cell_width × cell_height` → 返回 `RenderStatus::kScratchExhausted`。
  * `TtfScratch` 过小导致 `STBTT_malloc` 返回 `nullptr` → 返回 `RenderStatus::kScratchExhausted`，不崩溃。
* **字形 LRU 淘汰与重装**：跨帧切换不同文本触发 LRU 淘汰后，再回到原文本重装到不同槽号时，渲染结果逐字节一致且静止帧返回 `kIdle`。
* **多模块共存**：`SoftwareRasterizer::PrepareFrame` 在同时开启 `MCUI_RENDER_VECTOR` 与 `MCUI_RENDER_TTF` 时须依次完成两者的帧前校验，任一不足即在 `BeginFrame`/`Present` 前返回 `kScratchExhausted`。

---

## 5. 综合媒体验收示例（`examples/l1_media_showcase/main.cc`）

在 `320×240` Studio 暗色画布上构建 `l1_media_showcase`（仅在 `MCUI_BUILD_HEADLESS=ON` 且 `MCUI_RENDER_TTF` + `QOI` + `PNG` + `JPEG` 均开启时构建；测试字体与测试图片以内嵌静态常量数组形式自带，确保离线零外部文件依赖）：
1. **画面元素**：
   * **多字号运行时 TTF 排版区**：同一份内嵌开源 TTF 字体（如 Inter Tight 子集，须在 `examples/shared/THIRD_PARTY_LICENSES.md` 注明许可）以 2–3 种运行时字号（如 12px / 18px / 26px）渲染清晰标题与指标文字；若同时开启 `MCUI_RENDER_VECTOR`，额外展示一个经 `TtfFont::BuildGlyphPath` 转矢量路径并应用线性渐变填充的超大矢量字符。
   * **三格式解码图片画廊**：同屏展示分别由 `DecodeQoiToSurface`（含透明通道 RGBA 预乘）、`DecodePngToSurface`（含透明边缘）与 `DecodeJpegToSurface`（含 `JpegScale::kHalf` 缩解码）解码到离屏 `Surface` 的三张缩略图卡片，其中至少一张通过 `BlitTransform` 旋转合成展示与 L1 仿射管线的正交组合。
2. **4 帧状态与一致性验收**：
   * **Frame 1**：全帧首绘（`status = ok`、`full_frame = true`）。
   * **Frame 2**：更新一段动态 TTF 文本触发新字形加载/LRU 命中，验证局部脏区仅覆盖该文本区。
   * **Frame 3**：旋转一张解码后的离屏图片（`BlitTransform` 角度变化），验证仅该图片区域刷新。
   * **Frame 4**：与 Frame 3 完全一致，验证稳态返回 `RenderStatus::kIdle`（0 脏像素）。
   * 全部 4 帧须同时以 `kDirectBuffer` 与 `kPartialStrip`（`320×16` 双条带）渲染并断言**逐字节完全一致**；输出 Headless PNG、脏区图与 JSON 诊断（含 `ttf_scratch_peak_bytes`、`ttf_used_slots`、`direct_strip_equal`），并用 `$impeccable` 复核截图。

---

## 6. 可执行验收标准（Acceptance Criteria）

### 6.1 模块独立裁剪与组合构建矩阵
1. **全部关闭（默认 OFF）**：
   * `cmake --preset headless` 与 `ctest --preset headless` 全绿（**11/11**），既有 3 个示例输出与 v0.9 基线逐字节一致。
   * `nm -C build/headless/libmcui_render.a` 确认 **0 个** `TtfFont`/`stbtt_`/`Qoi`/`Png`/`Jpeg` 符号。
2. **四个开关逐项单独开启验证**：
   * 分别单独开启 `MCUI_RENDER_TTF=ON`、`MCUI_RENDER_CODEC_QOI=ON`、`MCUI_RENDER_CODEC_PNG=ON`、`MCUI_RENDER_CODEC_JPEG=ON`（其余全部 OFF）：
     * 每一项均零警告编译、对应单测全绿；
     * `nm` 验证关闭的另外三项模块在 `libmcui_render.a` 中**零符号残留**；
     * `nm` 验证核心归档（`libmcui_render.a`、`libmcui_core.a`、`libmcui_kit.a`）**零堆分配符号**（无 `malloc`/`calloc`/`realloc`/`free`/`operator new`）。
3. **全模块同时开启（`VECTOR` + `EFFECTS` + `TTF` + `QOI` + `PNG` + `JPEG` = ALL ON）**：
   * Headless 构建零警告，`ctest` 全绿（**15/15**，含 `test_vector`、`test_effects`、`test_ttf`、`test_codecs`），`l1_media_showcase` 4 帧直写与 `320×16` 双条带逐字节一致。
   * ASan + UBSan 全模块开启跑通全部 **15/15** 单测。
   * WASM 构建（ALL OFF 与 ALL ON）零警告。
   * ESP-IDF 5.4 `esp32` 无 PSRAM 工程分别测量 `ALL OFF` 以及逐项单开 `TTF`、`QOI`、`PNG`、`JPEG` 时的 **Flash（`.text + .rodata`）** 与 **静态 RAM（`.bss + .data`）** 增量，在 `[HANDOFF]` 中以表格报告。

### 6.2 单元测试必测项
#### `test_ttf`
1. `TtfFont::Init` 正常加载有效 TTF 及安全拒绝空/截断/损坏数据。
2. 多字号渲染、UTF-8 多字节字符、四类目标格式（`kRgb565`/`kRgb565Swapped`/预乘 `kArgb8888`/`kAlpha8`）与直写/`320×16` 双条带逐字节一致。
3. **Atlas 容量耗尽**：构造小 `slot_capacity`（如 4 槽），单帧绘制 6 个不同字形 → 断言 `Compositor::RenderFrame` 返回 `RenderStatus::kScratchExhausted` 且 `BeginFrame`/`Present` 调用次数为 **0**，`RenderToSurface` 返回 `kScratchExhausted` 且目标未改。
4. **LRU 淘汰与槽号无关 Diff**：跨帧切换文本触发 `EvictionCount() > 0`，再切回原文本重装到不同槽号后，再渲染相同帧断言返回 `RenderStatus::kIdle` 且像素逐字节一致。
5. **超大字形与 `TtfScratch` 不足**：大字号超出 `cell_width × cell_height` 返回 `kScratchExhausted`；极小 `TtfScratch` 返回 `kScratchExhausted`。
6. **历史指针安全**：释放上一帧文本缓冲后进行 Diff，在 ASan 下零 UAF。
7. **`#if defined(MCUI_RENDER_VECTOR)`**：`TtfFont::BuildGlyphPath` 导出有效矢量路径并成功 `FillPath` 渲染。

#### `test_codecs`
1. **QOI**（`#if defined(MCUI_RENDER_CODEC_QOI)`）：RGB/RGBA 图像 `ProbeQoi`、`DecodeQoiToSurface`（RGB565/Swapped/预乘 ARGB8888 + Bayer 抖动）、`DecodeQoiStream` 逐行流式与整图解码逐字节一致、提前停止回调、截断/坏魔数返回 `kInvalidData`、尺寸不匹配返回 `kInvalidConfig`。
2. **PNG**（`#if defined(MCUI_RENDER_CODEC_PNG)`）：真彩/带 Alpha PNG `ProbePng`、`DecodePngToSurface`（三格式预乘校验）、`DecodePngStream`、**隔行 PNG 返回 `kUnsupportedFormat`**、`CodecScratch` 不足返回 `kScratchExhausted`、损坏数据返回 `kInvalidData`。
3. **JPEG**（`#if defined(MCUI_RENDER_CODEC_JPEG)`）：基线 JPEG `ProbeJpeg`、`DecodeJpegToSurface`（`kFull` + `kHalf` 缩放）、`DecodeJpegStream`、`CodecScratch` 不足返回 `kScratchExhausted`、损坏数据返回 `kInvalidData`。

### 6.3 代码与许可红线
* 全部自有非 `examples/` C/C++ 文件（`include/`、`src/`、`backends/`、`tests/`）**零注释**。
* `third_party/THIRD_PARTY_LICENSES.md` 完整记录全部第三方文件、版本/提交与宽松协议（严禁 GPL/LGPL/AGPL/FTL）。
* 严格保持单向依赖：`mcui::kit -> mcui::core -> mcui::render -> HAL/Backend`。
* `git diff --check` 无尾随空白错误。

---

## 7. 变更日志（Changelog）

* **2026-11-22 (Accepted)**：通过 Architect 独立验收（64 种开关组合零泄漏零堆、Headless ALL OFF 11/11 与 ALL ON 15/15、ASan/UBSan、WASM、ESP-IDF esp32 无 PSRAM 分开关体积实测、第三方逐文件许可审计与视觉复核全绿，归档至 `docs/specs/archive/`）。
* **2026-11-22 (Rev 2)**：采纳 `[SPEC_BLOCKER]` 方案 1，在 §1.1 与 §2.1 显式对齐项目宽松许可白名单（MIT / Apache-2.0 / BSD / Zlib / Public Domain），允许保留 PNGdec 随附的 Zlib 解压源码并在 `third_party/THIRD_PARTY_LICENSES.md` 中逐文件登记许可与上游提交。
* **2026-11-22 (Rev 1)**：初版冻结为 `Ready`，落实 `docs/L1_ARCHITECTURE.md`（Rev 2）§3.6、§4 与 §5 的 Spec 16 全部契约。
