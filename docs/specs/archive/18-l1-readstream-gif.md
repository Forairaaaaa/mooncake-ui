# Spec 18: 顺序 `ReadStream` 与 GIF 动图解码（`MCUI_RENDER_CODEC_GIF`）

* **Spec 编号**：18
* **状态**：`Accepted`
* **所属 Phase**：L1 v1.x Phase 2（v1.2）
* **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/L1_ENHANCEMENT_PROPOSAL.md`（Rev 4）、`docs/ARCHITECTURE.md`（v1.1）
* **依赖的已验收 Spec**：`docs/specs/archive/16-l1-ttf-codecs.md`（Codec 基线）、`docs/specs/archive/17-l1-ergonomics-nineslice.md`（`IAllocator`/`OwnedSurface` 基线，commit `0b7e338`）；新增开关 `MCUI_RENDER_CODEC_GIF` 独立于其他 6 个 L1 可选模块

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 本期范围
落实 `docs/L1_ENHANCEMENT_PROPOSAL.md`（Rev 4）第二期目标，为 L1 媒体解码层补齐真正的单遍顺序流输入能力与零堆分配 GIF 动图解码器，并同步完成 7 开关三生态（CMake / ESP-IDF / PlatformIO）精准裁剪：

1. **单遍顺序流抽象（`include/mooncake_ui/render/stream.h`）**：
   * 定义零堆、无异常的顺序只读流接口 `ReadStream`（支持短读累计、真 EOF、显式 I/O 错误与可选 `seek == nullptr` 单遍顺序流）及配套内存流适配器 `MemoryReadStream`（支持 `allow_seek = false` 测试单遍路径）。
   * 扩展 `CodecStatus` 增加 `kIoError`（明确区分底层 I/O 错误与数据损坏 `kInvalidData`），保持既有 `DecodeRowCallback` 返回 `false` 时提前停止并返回 `CodecStatus::kOk` 的 Spec 16 契约 100% 向后兼容。
2. **`PNG` 与 `JPEG` 的单遍顺序流重载**：
   * 在 `MCUI_RENDER_CODEC_PNG` 与 `MCUI_RENDER_CODEC_JPEG` 下分别新增接收 `ReadStream` 的 `Probe*`、`Decode*ToSurface` 与 `Decode*Stream` 重载，以及对应的 `*StreamDecoderScratchBytes(int16_t max_width = 0)` 容量查询函数。
   * 全部顺序流解码路径采用固定有界预读缓冲与状态内嵌表拷贝，**全程不调用 `stream.seek`**，严格支持 `stream.seek == nullptr` 与任意短读（含每次 1 字节短读）。
3. **独立可裁剪 GIF 动图解码模块（`MCUI_RENDER_CODEC_GIF`）**：
   * 引入锁定上游提交 SHA `17a6a2e` 的 `bitbank2/AnimatedGIF`（Apache-2.0）最小必要解码内核放于 `third_party/animatedgif/`，逐文件登记至 `third_party/THIRD_PARTY_LICENSES.md`；**严禁引入 `GIFPlayer.h` 或任何含 `malloc`/`free`/Arduino/FS 依赖的上游代码**。
   * 采用 **RAW 行回调 + 自有 L1 合成器**架构：支持全局/局部调色板（LCT 仅作用于当前帧）、透明色索引跳写、4-pass 交错行（Interlaced）、Disposal Method 0/1/2/3、宽整数 `uint32_t delay_ms`（原样保留 `0` 延时不做隐式夹紧）、三类目标格式（`kRgb565`/`kRgb565Swapped`/预乘 `kArgb8888`）及绝对坐标 4×4 Bayer 抖动。
   * 提供**四段式内存查询**（`GifDecoderScratchBytes`、`GifCanvasBytes`、`GifDisposalBackupBytes`、`GifPlayerTotalBytes`）、底层零堆 `GifDecoder` 与基于 `IAllocator` + `OwnedSurface` 的托管便利层 `GifPlayer`（初始化期一次性分配、播放热路径 `Step`/`Rewind` 严格 0 分配）。
   * **严格 Disposal 3 与防半帧契约**：无备份缓冲时遇到 Disposal 3 在改写画布前返回 `kUnsupportedFormat`；提供了备份缓冲但容量不足返回 `kScratchExhausted`；解码中途截断或 I/O 错误时有备份则回滚画布至帧前状态并标失效，无备份则立即标失效禁止继续半帧播放。
   * 首版 GIF 接入 `Compositor` 时走标准 `BlitSurface(..., player.Version())` 完整旧/新 `bounds` 刷新。
4. **7 开关统一裁剪与 PlatformIO 裁剪修正**：
   * 将 `MCUI_RENDER_CODEC_GIF` 纳入 `codecs.h`、`CMakeLists.txt`、`Kconfig` 与 `library.json`。
   * 修正 `library.json`（配合轻量无外部依赖的 `tools/pio_build.py`），使 PlatformIO 默认关闭全部 7 个可选模块时物理排除对应 `.cc` 与 `third_party/`，仅在显式定义对应 `MCUI_RENDER_*` 宏时才编入对应模块源码、头路径与编译定义。

### 1.2 明确非目标
* **不改动**全部 7 个可选开关为 `OFF` 时的 `DrawCmd` 体积、旧 API 签名及既有示例像素输出。
* **不引入**任何文件系统（POSIX `FILE*` / LittleFS / SD）或网络依赖；所有流读取通过调用方注入的 `ReadStream` 回调完成。
* **不实现**帧间子矩形增量局部上屏优化（首版 GIF 复用 `OwnedSurface` 版本号走完整 `bounds` 脏区刷新，避免提前复杂化 `DisplayList` 契约）。
* **不实现** APNG / WebP / 动画矢量（留待后续规划）。

## 2. 目录与文件清单

### 2.1 新增文件
* `include/mooncake_ui/render/stream.h` — `ReadStream`、`MemoryReadStream`（Core 轻量无开关依赖头文件）
* `src/render/codec_stream.h` — 内部有界预读缓冲 `BufferedStreamReader`（处理短读累计、返回值越界校验、真 EOF 与 `kIoError`）
* `src/render/codec_gif.cc` — `GifDecoder`、`GifPlayer`、四段式容量查询与自有 L1 GIF 合成器（仅 `MCUI_RENDER_CODEC_GIF=ON` 时编入）
* `third_party/animatedgif/` — `bitbank2/AnimatedGIF`（锁定 SHA `17a6a2e`，Apache-2.0）最小必要解码内核源码与 `LICENSE`（严禁包含 `GIFPlayer.h` 与任何 `malloc`/Arduino/FS 代码）
* `tools/pio_build.py` — PlatformIO 条件裁剪脚本（由 `library.json` 挂载，按 `MCUI_RENDER_*` 宏条件追加可选模块源码与头路径）

### 2.2 修改文件
* `include/mooncake_ui/render/codecs.h` — 顶部守卫纳入 `MCUI_RENDER_CODEC_GIF`；包含 `stream.h`；`CodecStatus` 新增 `kIoError`；新增 PNG/JPEG 的 `ReadStream` 重载及 `*StreamDecoderScratchBytes`；新增 `#if defined(MCUI_RENDER_CODEC_GIF)` 公开 API
* `src/render/codec_png.cc` — 接入 `BufferedStreamReader` 实现 PNG `ReadStream` 单遍顺序流重载（不调用 `seek`）
* `src/render/codec_jpeg.cc` — 接入 `BufferedStreamReader` 实现 JPEG `ReadStream` 单遍顺序流重载（不调用 `seek`）
* `CMakeLists.txt` — `mcui_render_modules` 新增 `MCUI_RENDER_CODEC_GIF`；条件加入 `src/render/codec_gif.cc` 与 `third_party/animatedgif` SYSTEM include；`test_codecs` 条件纳入 `MCUI_RENDER_CODEC_GIF`
* `Kconfig` — 新增 `CONFIG_MCUI_RENDER_CODEC_GIF`（default `n`）
* `library.json` — 通过 `srcFilter` 排除 7 个可选模块默认编译，并挂载 `tools/pio_build.py` 实现按宏精准裁剪
* `third_party/THIRD_PARTY_LICENSES.md` — 逐文件登记 `third_party/animatedgif/` 的完整 40 位提交 SHA、文件清单、Apache-2.0 许可及本地裁剪说明
* `tests/unit/media_test_assets.h` & `tests/unit/test_codecs.cc` — 新增内嵌多特性 GIF 测试资产及 `ReadStream` / PNG 流 / JPEG 流 / GIF 全场景单测（含 `CountingAllocator`、故障注入与独立全帧参考图校验）
* `examples/l1_media_showcase/main.cc` — 在 `#if defined(MCUI_RENDER_CODEC_GIF)` 下补充展示多帧 GIF 动图播放（可选，不影响未开 GIF 时的构建）

## 3. 公开 API、数据结构与核心不变量

### 3.1 `stream.h` 公开接口（Core，无模块开关依赖）

```cpp
// include/mooncake_ui/render/stream.h
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace mcui::render {

struct ReadStream {
  using ReadFn = int32_t (*)(void* user_data, uint8_t* dst, std::size_t max_bytes);
  using SeekFn = bool (*)(void* user_data, std::size_t offset);

  ReadFn read = nullptr;
  SeekFn seek = nullptr;
  void* user_data = nullptr;

  constexpr bool Valid() const { return read != nullptr; }
  constexpr bool Seekable() const { return seek != nullptr; }
};

struct MemoryReadStream {
  const uint8_t* data = nullptr;
  std::size_t size = 0;
  std::size_t pos = 0;

  ReadStream AsStream(bool allow_seek = true) {
    return {
        .read = &ReadCallback,
        .seek = allow_seek ? &SeekCallback : nullptr,
        .user_data = this,
    };
  }

 private:
  static int32_t ReadCallback(void* user_data, uint8_t* dst, std::size_t max_bytes) {
    auto* self = static_cast<MemoryReadStream*>(user_data);
    if (self == nullptr || (self->data == nullptr && self->size > 0) ||
        (dst == nullptr && max_bytes > 0)) {
      return -1;
    }
    if (self->pos >= self->size || max_bytes == 0) {
      return 0;
    }
    const std::size_t available = self->size - self->pos;
    const std::size_t count =
        std::min<std::size_t>({available, max_bytes, static_cast<std::size_t>(INT32_MAX)});
    std::memcpy(dst, self->data + self->pos, count);
    self->pos += count;
    return static_cast<int32_t>(count);
  }

  static bool SeekCallback(void* user_data, std::size_t offset) {
    auto* self = static_cast<MemoryReadStream*>(user_data);
    if (self == nullptr || offset > self->size) {
      return false;
    }
    self->pos = offset;
    return true;
  }
};

}
```

#### `ReadStream` 核心不变量
1. **返回值契约**：`read(user_data, dst, max_bytes)` 返回 `> 0` 表示本次实际读入字节数（允许 `< max_bytes` 的短读）；返回 `0` 表示真 EOF；返回 `< 0` 表示底层 I/O 错误。
2. **越界返回值防护**：若底层 `read` 返回 `n > max_bytes`，内部 `BufferedStreamReader` 必须立即判定为 `CodecStatus::kIoError`，严禁推进游标或越界访问缓冲。
3. **短读累计**：请求读取 `N` 字节时，内部阅读器必须循环调用 `read` 累计填充，直到凑满 `N` 字节、收到 `0`（EOF）或收到 `< 0`（`kIoError`）。
4. **单遍流保证**：所有标明支持单遍顺序流的接口在 `stream.seek == nullptr` 时必须正常工作且绝不调用 `stream.seek`。
5. **取消语义不变**：`DecodeRowCallback` 返回 `false` 时，立即中止流式解码并返回 `CodecStatus::kOk`（不再读取后续字节，保持与 Spec 16 完全一致）。

### 3.2 `codecs.h` 扩展：`CodecStatus` 与 PNG/JPEG 顺序流重载

```cpp
enum class CodecStatus : uint8_t {
  kOk = 0,
  kInvalidData = 1,
  kUnsupportedFormat = 2,
  kInvalidConfig = 3,
  kScratchExhausted = 4,
  kIoError = 5,
};

#if defined(MCUI_RENDER_CODEC_PNG)
std::size_t PngStreamDecoderScratchBytes(int16_t max_width = 0);
CodecStatus ProbePng(ReadStream stream, ImageInfo& out_info, CodecScratch scratch);
CodecStatus DecodePngToSurface(ReadStream stream, const Surface& target, CodecScratch scratch,
                               bool dither = false);
CodecStatus DecodePngStream(ReadStream stream, PixelFormat row_format, CodecScratch scratch,
                            DecodeRowCallback cb, void* user_data = nullptr, bool dither = false);
#endif

#if defined(MCUI_RENDER_CODEC_JPEG)
std::size_t JpegStreamDecoderScratchBytes(int16_t max_width = 0);
CodecStatus ProbeJpeg(ReadStream stream, ImageInfo& out_info, CodecScratch scratch,
                      JpegScale scale = JpegScale::kFull);
CodecStatus DecodeJpegToSurface(ReadStream stream, const Surface& target, CodecScratch scratch,
                                JpegScale scale = JpegScale::kFull);
CodecStatus DecodeJpegStream(ReadStream stream, PixelFormat row_format, CodecScratch scratch,
                             DecodeRowCallback cb, void* user_data = nullptr,
                             JpegScale scale = JpegScale::kFull);
#endif
```

* **不变量**：
  * `PNG` 顺序流重载在 scratch 中内嵌固定 `PLTE`（768 B）与 `tRNS`（256 B）拷贝区及有界预读缓冲，逐 chunk 校验 CRC32 并流式送入 `inflate`，全程**零 `seek`**；遇到隔行 PNG 返回 `kUnsupportedFormat`，流提前 EOF 返回 `kInvalidData`，`read < 0` 返回 `kIoError`。
  * `JPEG` 顺序流重载在 scratch 中内嵌固定 4 张 Huffman 表的 `counts[16]`/`symbols[256]` 拷贝区及有界预读缓冲，熵解码器按流式预读逐字节读取并处理 `0xFF 0x00` 填充，全程**零 `seek`**；行为与内存版逐字节一致（含 `kFull`/`kHalf`/`kQuarter`/`kEighth` 与 Progressive `kEighth` 缩略图规则）。
  * 原有 `PngDecoderScratchBytes` / `JpegDecoderScratchBytes` 与内存指针版重载的语义及 scratch 需求保持不变。

### 3.3 `codecs.h` 新增：GIF 动图解码 API（`#if defined(MCUI_RENDER_CODEC_GIF)`）

```cpp
#if defined(MCUI_RENDER_CODEC_GIF)
#include "mooncake_ui/render/allocator.h"
#include "mooncake_ui/render/owned_surface.h"

struct GifInfo {
  int16_t width = 0;
  int16_t height = 0;
  Color background_color{};
  bool has_global_palette = false;
  bool has_background_color = false;
};

struct GifFrameInfo {
  uint32_t frame_index = 0;
  uint32_t delay_ms = 0;
  Rect frame_rect{};
  Rect dirty_rect{};
  uint8_t disposal_method = 0;
  bool has_transparency = false;
  bool interlaced = false;
};

enum class GifStepStatus : uint8_t {
  kFrameReady = 0,
  kEndOfStream = 1,
  kInvalidData = 2,
  kUnsupportedFormat = 3,
  kInvalidConfig = 4,
  kScratchExhausted = 5,
  kIoError = 6,
};

std::size_t GifDecoderScratchBytes(int16_t max_width = 0);
std::size_t GifCanvasBytes(int16_t width, int16_t height, PixelFormat format,
                           int32_t row_align_bytes = 0);
std::size_t GifDisposalBackupBytes(int16_t width, int16_t height, PixelFormat format,
                                   int32_t row_align_bytes = 0);
std::size_t GifPlayerTotalBytes(int16_t width, int16_t height, PixelFormat format,
                                bool enable_disposal_backup, int32_t row_align_bytes = 0);

class GifDecoder {
 public:
  GifDecoder() = default;
  ~GifDecoder() = default;

  GifDecoder(const GifDecoder&) = delete;
  GifDecoder& operator=(const GifDecoder&) = delete;

  CodecStatus Open(ReadStream stream, CodecScratch scratch, GifInfo& out_info);
  CodecStatus BindCanvas(const Surface& canvas, CodecScratch disposal_backup = {},
                         bool dither = false, Color clear_color = Color::FromHex(0, 0));
  GifStepStatus DecodeNextFrame(GifFrameInfo& out_frame);
  CodecStatus Rewind();
  void Close();

  bool IsOpen() const;
  bool IsFailed() const;
  const GifInfo& Info() const;
  uint32_t DecodedFrameCount() const;

 private:
  void* state_ = nullptr;
  std::size_t state_capacity_ = 0;
};

struct GifPlayerOptions {
  PixelFormat format = PixelFormat::kArgb8888;
  MemoryDomain canvas_domain = MemoryDomain::kPsramPreferred;
  MemoryDomain scratch_domain = MemoryDomain::kDefault;
  bool enable_disposal_backup = false;
  bool dither = false;
  Color clear_color = Color::FromHex(0, 0);
  int32_t row_align_bytes = 0;
};

class GifPlayer {
 public:
  GifPlayer() = default;
  ~GifPlayer();

  GifPlayer(const GifPlayer&) = delete;
  GifPlayer& operator=(const GifPlayer&) = delete;
  GifPlayer(GifPlayer&& other) noexcept;
  GifPlayer& operator=(GifPlayer&& other) noexcept;

  CodecStatus Open(IAllocator& allocator, ReadStream stream,
                   const GifPlayerOptions& options = {});
  void Close();

  bool Valid() const;
  const GifInfo& Info() const;
  SurfaceView View() const;
  uint32_t Version() const;
  const GifFrameInfo& LastFrame() const;

  GifStepStatus Step(GifFrameInfo* out_frame = nullptr);
  CodecStatus Rewind();

 private:
  IAllocator* allocator_ = nullptr;
  OwnedSurface canvas_{};
  void* scratch_ptr_ = nullptr;
  AllocRequest scratch_req_{};
  void* backup_ptr_ = nullptr;
  AllocRequest backup_req_{};
  GifDecoder decoder_{};
  GifFrameInfo last_frame_{};
  bool valid_ = false;
};
#endif
```

#### GIF 解码器与合成器核心不变量
1. **四段式容量查询**：
   * `GifDecoderScratchBytes(max_width)`：`max_width < 0` 返回 `0`；`max_width == 0` 采用默认 `320`；返回值覆盖对齐余量、`GifDecoder` 内部状态结构体（含 `AnimatedGIF` 精简 LZW 解码内核状态、预读缓冲、GCT/LCT 调色板、单行索引缓冲）。
   * `GifCanvasBytes(width, height, format, row_align_bytes)`：校验 `width > 0 && height > 0 && IsCodecFormat(format) && row_align_bytes >= 0` 且宽整数算术（`CheckedMulSize`/`CheckedAddSize`）无溢出，否则返回 `0`；与 `OwnedSurface::Create` 的对齐行步长计算规则完全一致。
   * `GifDisposalBackupBytes(width, height, format, row_align_bytes)`：精确公式为 `GifCanvasBytes(width, height, format, row_align_bytes) + std::size_t{width} * height`（均使用 `CheckedMulSize`/`CheckedAddSize` 防溢出，任一非法或溢出返回 `0`）；前段为目标格式 Disposal 3 快照区，紧随其后为 `width × height` 字节的 RAW 调色板索引暂存区（1 字节/像素，无额外对齐开销）。
   * `GifPlayerTotalBytes`：宽整数求和 `GifDecoderScratchBytes(width) + GifCanvasBytes(...) + (enable_disposal_backup ? GifDisposalBackupBytes(...) : 0)`，任一项为 `0` 或加法溢出则返回 `0`。
2. **两阶段单遍打开（无需 `seek`）**：
   * `GifDecoder::Open(stream, scratch, out_info)` 仅从流中读取 GIF 签名（`GIF87a`/`GIF89a`）、Logical Screen Descriptor 与可选 Global Color Table，绝不调用 `stream.seek`；逐项错误映射为：流读出错返回 `CodecStatus::kIoError`，非法签名、头部截断或宽/高为 `0` 返回 `CodecStatus::kInvalidData`，逻辑宽或高超过 `INT16_MAX` 返回 `CodecStatus::kUnsupportedFormat`（与既有 QOI/PNG/JPEG 契约一致），`scratch.size_bytes < GifDecoderScratchBytes(out_info.width)` 返回 `CodecStatus::kScratchExhausted`。
   * `GifDecoder::BindCanvas(canvas, disposal_backup, dither, clear_color)`：
     * 校验已 `Open` 且未失效、`canvas.Valid()`、`IsCodecFormat(canvas.format)`、尺寸严格等于 `Info().width × Info().height`、且 `canvas` / `scratch` / `disposal_backup` 互不重叠（否则返回 `kInvalidConfig`）。
     * `disposal_backup` 规则：
       * `data == nullptr && size_bytes == 0`：显式无备份（合法，保存 `has_backup = false`）；
       * `data == nullptr && size_bytes > 0`：返回 `kInvalidConfig`；
       * `data != nullptr && size_bytes < GifDisposalBackupBytes(canvas.width, canvas.height, canvas.format)`：返回 `kScratchExhausted`；
       * `data != nullptr && size_bytes >= required`：合法，保存 `has_backup = true`，前段 `GifCanvasBytes(canvas.width, canvas.height, canvas.format)` 建为紧密步长 Disposal 3 快照视图，后段 `width × height` 字节作为 RAW 索引暂存区。
     * 绑定成功时以 `clear_color`（按目标格式编码，支持 `kArgb8888` 预乘与 RGB565/Swapped）清零初始画布。
3. **自有 L1 合成器、严格 Disposal 3 与原子提交顺序**：
   * 仅通过 `AnimatedGIF` 精简 LZW 内核解出每行原始调色板索引（RAW 行），所有颜色映射、透明跳过、交错行重排、子帧裁剪、Disposal 0/1/2/3 与 Bayer 抖动编码均由 `src/render/codec_gif.cc` 自有代码完成。
   * **有备份路径（`has_backup == true`）的两阶段原子提交顺序**：
     1. **解析与暂存阶段（零改写 `canvas` 与 Disposal 3 快照）**：解析帧 `k` 的 GCE / Image Descriptor / 可选 LCT（校验 `disposal_method <= 3`、调色板存在性与 LZW 最小码长），完整解码所有 LZW 扫描行（含 4-pass 交错行重排，裁剪至逻辑画布边界并写入 `width × height` RAW 索引暂存区）并消费验证子块终止符 `0x00`；
     2. **失败零污染**：上述任一步发生非法数据（`kInvalidData`）、不支持格式（`kUnsupportedFormat`）或 I/O 错误（`kIoError`）时，直接置 `failed_ = true` 并返回对应错误码——`canvas` 与 Disposal 3 快照均未被触碰，与进入 `DecodeNextFrame()` 前逐字节一致；
     3. **提交阶段**：整帧验证通过后，按序执行：① 应用帧 `k - 1` 的挂起 Disposal（`0`/`1` 不清；`2` 将帧 `k - 1` 裁剪后 `frame_rect` 清为 `clear_color`；`3` 将该区域从 Disposal 3 快照还原至 `canvas`）；② 若帧 `k` 的 `disposal_method == 3`，将 `canvas` 中帧 `k` 裁剪后的 `frame_rect` 区域快照拷贝至 Disposal 3 快照区；③ 将 RAW 索引暂存区中帧 `k` 的可见像素合成至 `canvas`（应用 LCT/GCT、透明索引跳写与 Bayer 抖动编码）。
   * **无备份路径（`has_backup == false`）的直写与熔断**：
     * 若帧 `k` 的 `disposal_method > 3` 或 `disposal_method == 3`：在改写 `canvas` 前立即返回 `GifStepStatus::kUnsupportedFormat` 且置 `failed_ = true`（画布保持帧 `k - 1` 完好状态）；
     * 否则执行帧 `k - 1` 的挂起 Disposal（仅可能为 `0`/`1`/`2`）并逐行将帧 `k` 合成至 `canvas`；若中途发生 EOF（`kInvalidData`）或 I/O 错误（`kIoError`），立即置 `failed_ = true`。
   * **通用规则**：存在透明索引时跳过写入（保留 `canvas` 底层像素）；存在 LCT 时仅本帧使用 LCT，下一帧无 LCT 时恢复使用 GCT；既无 LCT 又无 GCT 时返回 `kInvalidData`；处于 `failed_ == true` 状态时，后续 `DecodeNextFrame` 一律返回 `kInvalidConfig`，直到调用方成功 `Rewind()` 或重新 `Open()`。
     * **宽整数 `delay_ms`**：直接按 `uint32_t{raw_delay_cs} * 10u` 计算，**原样保留 `0`**。
4. **`GifPlayer` 托管契约**：
   * `Open(allocator, stream, options)` 先申请基础探测 scratch 并调用 `GifDecoder::Open`（若实测 `width > 320` 需要更大 scratch，则在绑定画布前通过 `allocator` 扩容一次并拷贝已读头状态或要求先按需分配，全程不 `seek`），再创建 `OwnedSurface` 与可选 `disposal_backup`（当 `options.enable_disposal_backup == true` 时）；任意一步失败均全量释放已申请资源（0 泄漏）、保持旧 `GifPlayer` 状态不受破坏（采用局部临时对象成功后再移动替换），并返回对应错误码。
   * `Step(out_frame)` 与 `Rewind()` **严格 0 次分配**；仅当 `Step` 返回 `GifStepStatus::kFrameReady` 时调用 `canvas_.MarkDirty()` 递增 `Version()`。
   * 当底层 `stream` 不可 seek（`!stream.Seekable()`）时，`GifDecoder::Rewind()` 与 `GifPlayer::Rewind()` 均返回 `CodecStatus::kInvalidConfig` 且不破坏当前状态。

### 3.4 PlatformIO 裁剪修正（`library.json` + `tools/pio_build.py`）
* `library.json` 的 `build.srcFilter` 默认仅包含 Core、L2、L3 源码（显式排除 `vector_path.cc`、`vector_rasterizer.cc`、`effects.cc`、`ttf_font.cc`、`codec_qoi.cc`、`codec_png.cc`、`codec_jpeg.cc`、`codec_gif.cc`），并通过 `"extraScript": "tools/pio_build.py"` 挂载条件裁剪脚本。
* `tools/pio_build.py` 检查 PlatformIO 环境的 `CPPDEFINES`：
  * 针对 7 个开关 `MCUI_RENDER_VECTOR` / `MCUI_RENDER_EFFECTS` / `MCUI_RENDER_TTF` / `MCUI_RENDER_CODEC_QOI` / `MCUI_RENDER_CODEC_PNG` / `MCUI_RENDER_CODEC_JPEG` / `MCUI_RENDER_CODEC_GIF`，仅当对应宏存在（且非 `0`）时才向构建环境追加对应 `.cc` / `third_party/` 源文件、include 路径及（对 PNG）`Z_SOLO` / `Z_PREFIX` 编译定义。

## 4. 边界条件与错误处理

* **无异常与零隐式堆**：核心静态库 `libmcui_render.a`、`libmcui_core.a`、`libmcui_kit.a` 在任意开关组合下均不得包含未定义 `malloc`/`calloc`/`realloc`/`free`/`operator new` 符号。
* **恶意/异常 GIF 边界**：
  * 非法签名、0×0 画布、非法 LZW 最小码长（`< 2` 或 `> 8`）、越界色表索引、缺少子块终止符 `0x00`、截断子块均返回 `kInvalidData`；逻辑画布 `width > INT16_MAX || height > INT16_MAX` 返回 `kUnsupportedFormat`（与既有 QOI/PNG/JPEG 保持一致），ASan/UBSan 零越界。
  * 子帧偏移或尺寸超出逻辑画布边界时安全裁剪至 `[0, width) × [0, height)`，绝不越界写 `canvas` 或 `disposal_backup`。
  * 0 帧有效 GIF（头后直接遇到 Trailer `0x3B`）调用 `DecodeNextFrame` 返回 `GifStepStatus::kEndOfStream`。
* **任意短读与 I/O 错误注入**：对 PNG / JPEG / GIF 顺序流分别注入每次 1 字节短读、3 字节短读与中途 `read` 返回 `-1`（或非法返回 `max_bytes + 1`），验证短读结果与完整内存缓冲逐字节一致，I/O 错误精确返回 `kIoError`。
* **首帧及跨帧 `Compositor` 集成**：`GifPlayer` 多帧推进过程中，每帧通过 `Canvas::BlitSurface` 绘制，`kDirectBuffer`、`320×16` `kPartialStrip` 与独立全帧重绘参考图三者逐字节一致。

## 5. 可执行验收标准（Acceptance Criteria）

### 5.1 构建、单测、零堆与 7 开关裁剪矩阵
1. **ALL OFF（默认预设）**：`cmake --preset headless` 零警告构建，`ctest --preset headless` 全绿（**12/12**），既有示例输出与 v1.1 `0b7e338` 逐字节一致；`nm -C libmcui_render.a` 确认 **0 个** `Gif` / `AnimatedGIF` / 其他可选模块符号，**0 个**堆分配符号。
2. **7 项逐一单开 + 交互组合（`VECTOR+TTF`、`VECTOR+EFFECTS`）+ ALL ON**：
   * 全部零警告构建、对应 `ctest` 全绿（ALL ON 为 **16/16**）；
   * `nm` 验证任意关闭模块零符号残留、核心归档零堆分配符号。
3. **128 组合轻量校验**：因新增第 7 开关并修改 `CMakeLists.txt` / `codecs.h`，执行全部 $2^7 = 128$ 种开关组合的轻量编译/归档/禁用符号与零堆检查（不向仓库提交临时脚本或产物），并在 `[HANDOFF]` 汇报结果（128/128）。
4. **ASan/UBSan、WASM 与 ESP-IDF 5.4**：
   * ASan + UBSan 在 ALL ON 下跑通全部 **16/16** 单测；
   * WASM 预设在 ALL OFF 与 ALL ON 下零警告构建；
   * ESP-IDF 5.4 `esp32` 无 PSRAM 工程分别测量 `ALL OFF` 与单独开启 `CONFIG_MCUI_RENDER_CODEC_GIF=y`（以及 `ALL ON`）的 Flash 与静态 RAM 增量，在 `[HANDOFF]` 中以表格报告。
5. **PlatformIO 裁剪验证**：使用现有 Docker / PlatformIO 环境验证 `examples/pio_m5unified/` 默认（7 开关全关）零警告编译，且构建输出确认 7 个可选模块源文件均未被编入。

### 5.2 `test_codecs` 必测项
1. **`ReadStream` 基础设施**：`MemoryReadStream` 正常读、1 字节短读、3 字节短读、真 EOF、`seek == nullptr` 单遍验证、负返回值与超 `max_bytes` 返回值触发 `kIoError`。
2. **PNG & JPEG 顺序流重载**（分别在对应开关下）：
   * `seek == nullptr` + 1 字节/3 字节短读下，`Probe*`、`Decode*ToSurface`、`Decode*Stream` 输出与内存版逐字节完全一致（含 PNG 预乘 Alpha/Bayer 抖动、JPEG `kFull`/`kHalf`/`kQuarter`/`kEighth`）；
   * 流中途 I/O 错误返回 `kIoError`，截断流返回 `kInvalidData`，`DecodeRowCallback` 返回 `false` 提前取消返回 `kOk`。
3. **GIF 解码器与 `GifPlayer`（`#if defined(MCUI_RENDER_CODEC_GIF)`）**：
   * 四段式容量查询边界与溢出返回 `0`；
   * 全局调色板 + 局部调色板（LCT 不污染后续帧）；
   * 透明索引跳写（底图透出）；
   * 4-pass 交错行 GIF 逐像素精确校验；
   * Disposal 0 / 1 / 2 / 3 全部四种模式像素级验证；
   * 严格 Disposal 3 报错：无备份改写前报 `kUnsupportedFormat` 且画布逐字节未改；备份缓冲不足 `BindCanvas` 报 `kScratchExhausted`；
   * 中途截断流：使用恰好等于 `GifDisposalBackupBytes(...)` 的备份容量，构造连续两帧全画布 Disposal 3 且第二帧在末尾子块截断的用例，断言画布与第一帧结束时逐字节一致且 `IsFailed() == true`；无备份时中途截断置 `IsFailed() == true` 且后续 `DecodeNextFrame` 拒绝继续；
   * 宽整数 `delay_ms`（明确包含 `0 ms` 保留与非零值精确换算）；
   * 三目标格式（`kRgb565`/`kRgb565Swapped`/预乘 `kArgb8888`）+ 绝对坐标 Bayer 抖动；
   * `GifPlayer` + `CountingAllocator`：第 N 次分配失败故障注入 0 泄漏且保留旧状态；打开后连续多帧 `Step()` 与 `Rewind()` 分配次数严格为 **0**；非 seek 流 `Rewind()` 返回 `kInvalidConfig`；`Version()` 仅在 `kFrameReady` 时递增；
   * **独立全帧参考图校验**：`GifPlayer` 接入 `Compositor`，多帧动画在**独立整帧全量重绘参考图**、`kDirectBuffer` 与 `320×16` `kPartialStrip` 三者间逐字节完全一致。

### 5.3 代码与许可红线
* 遵守 `AGENTS.md` §3.1（非 `examples/` 严禁废话注释、TODO、废弃代码；仅允许极少量可验证不变量说明）与单向依赖 `kit -> core -> render -> HAL`。
* `third_party/THIRD_PARTY_LICENSES.md` 完整登记 `third_party/animatedgif/` 全部文件、40 位上游 SHA `17a6a2e...` 与 Apache-2.0 许可（严禁 GPL/LGPL/AGPL 及 `GIFPlayer.h`）。
* `git diff --check` 通过且不提交 `build/`、`.tools/` 或临时产物。

## 6. 变更日志（Changelog）

* **2026-11-23 (Accepted)**：通过 Architect 独立验收（Headless ALL OFF 12/12、7 项单开 13/13、ALL ON 16/16、128 组合归档零残留零堆、ASan/UBSan、WASM、ESP-IDF 5.4 esp32 无 PSRAM 与 PlatformIO 裁剪及 M5Stack Core2 真机验证全绿，归档至 `docs/specs/archive/`）。
* **2026-11-23 (Rev 3)**：裁决 `[SPEC_BLOCKER]` 采纳方案 1：在 §3.3 冻结 `GifDisposalBackupBytes = GifCanvasBytes + width × height`（目标格式 Disposal 3 快照 + RAW 索引暂存区）及有备份路径的“整帧验证暂存 → 应用上一帧 Disposal → 保存当前帧快照 → 合成当前帧”原子提交顺序，并在 §5.2 补充恰好查询容量下连续两帧全画布 Disposal 3 且第二帧末尾截断的验收用例。
* **2026-11-23 (Rev 2)**：裁决 `[SPEC_BLOCKER]` 采纳方案 2：在 §3.3 与 §4 统一明确 `GifDecoder::Open` 对 `width > INT16_MAX || height > INT16_MAX` 返回 `CodecStatus::kUnsupportedFormat`（与既有 QOI/PNG/JPEG 一致），非法签名、头部截断与宽/高为 `0` 返回 `CodecStatus::kInvalidData`。
* **2026-11-23 (Rev 1)**：初版冻结为 `Ready`，落实 `docs/L1_ENHANCEMENT_PROPOSAL.md`（Rev 4）Spec 18 全部架构契约与验收标准。
