# Spec 31D：流式图片轻量头部探测（ProbePngHeader / ProbeJpegHeader）

- **Spec 编号**：Spec 31D（`docs/specs/31-c152-field-hardening-roadmap.md` 第四切片）
- **状态**：`Accepted`（已验收归档至 `docs/specs/archive/`）
- **所属 Phase**：v1.8 Field Hardening（Slice 31D）
- **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/ARCHITECTURE.md`、`docs/L1_ARCHITECTURE.md`
- **依赖的已验收 Spec**：v1.7 基线（Spec 01–30，尤其是 Spec 16/18 静态图解码与 `ReadStream` 单遍顺序流）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 范围
现有 `ProbePng` 与 `ProbeJpeg` 执行全流校验（包含 `IDAT` 解压 / 熵解码），调用前需要按已知最大宽度预分配完整 `CodecScratch`，导致“未知图片宽度时无法先读头再按实际宽度分配 `CodecScratch` 与目标 `Surface`”。本切片：
1. **保留现有 `ProbePng` 与 `ProbeJpeg` 的签名与全流严格校验语义 100% 不变**；
2. 在 `#if MCUI_RENDER_CODEC_PNG` 下新增无 `CodecScratch` 的轻量读头接口 `ProbePngHeader`（内存与 `ReadStream` 双重载）；
3. 在 `#if MCUI_RENDER_CODEC_JPEG` 下新增无 `CodecScratch` 的轻量读头接口 `ProbeJpegHeader`（内存与 `ReadStream` 双重载，支持 `JpegScale`）；
4. 明确 `ReadStream` 前缀消费游标契约与“头部合法 ≠ 整图可解”的语义边界，并补齐双编译开关独立裁剪与单元测试。

### 1.2 非目标
* 不修改现有 `ProbePng`、`ProbeJpeg`、`DecodePng*`、`DecodeJpeg*` 的签名或既有严格行为。
* 不引入 Adam7 隔行 PNG 或 16-bit PNG 支持。
* 不自动调用 `ReadStream::seek` 回退流游标（保持单遍零 `seek` 契约）。
* 不触碰 L2（`mcui::core`）与 L3（`mcui::kit`）任何文件。

---

## 2. 目录与文件清单

仅允许修改以下文件：
* `include/mooncake_ui/render/codecs.h`
* `src/render/codec_png.cc`
* `src/render/codec_jpeg.cc`
* `tests/unit/test_codecs.cc`

> 严格遵守 `AGENTS.md` §3.1，非 `examples/` 代码禁止废话注释、API 说明注释、TODO/FIXME 或注释掉的废弃代码（跨模块契约与游标说明由本 Spec 与架构文档承载）。

---

## 3. 公开 API、数据结构与核心不变量

### 3.1 新增公开签名（`include/mooncake_ui/render/codecs.h`）

在 `#if MCUI_RENDER_CODEC_PNG` 块内新增（与现有 `ProbePng` 严格隔离在同一编译开关下）：
```cpp
CodecStatus ProbePngHeader(const uint8_t* data, std::size_t size, ImageInfo& out_info);
CodecStatus ProbePngHeader(ReadStream stream, ImageInfo& out_info);
```

在 `#if MCUI_RENDER_CODEC_JPEG` 块内新增（与现有 `ProbeJpeg` 严格隔离在同一编译开关下）：
```cpp
CodecStatus ProbeJpegHeader(const uint8_t* data, std::size_t size, ImageInfo& out_info,
                            JpegScale scale = JpegScale::kFull);
CodecStatus ProbeJpegHeader(ReadStream stream, ImageInfo& out_info,
                            JpegScale scale = JpegScale::kFull);
```

### 3.2 `ProbePngHeader` 核心行为与不变量（`src/render/codec_png.cc`）
1. **零堆分配、零 `CodecScratch`、极小固定栈开销**：
   - 不构造 `PngState` 或 `PngStreamState`（不分配 32 KiB inflate 窗口与 768 B 调色板缓冲），仅在栈上使用 `detail::BufferedStreamReader` 与少量状态字段。
2. **输入合法性**：
   - 内存重载：若 `detail::BufferRange(data, size).Empty()`（含 `data == nullptr || size == 0`），返回 `CodecStatus::kInvalidData`；否则通过 `MemoryReadStream` 复用同一单遍读头逻辑。
   - 流重载：若 `!stream.Valid()`，返回 `CodecStatus::kInvalidConfig`。
3. **头部与 `IDAT` 前元数据校验**：
   - 校验 8 字节 PNG 签名、首个 `IHDR` 块（长度 `13`、类型 `IHDR`、CRC32 校验）并复用 `ParseIhdr`（`width/height == 0`、`interlace > 1` 或非法位深/颜色类型返回 `kInvalidData`；`width > INT16_MAX || height > INT16_MAX || interlace == 1 || depth == 16` 返回 `kUnsupportedFormat`）；
   - 顺序扫描 `IHDR` 之后的 chunk 直到遇到**首个 `IDAT` 块的 8 字节块头（length + type）**：
     - 校验块长度 `<= 0x7fffffff`；
     - 遇到 `kIdat`：若为调色板图（`info.type == 3`）且尚未出现合法 `PLTE`，返回 `kInvalidData`；否则立即停止（**不读取也不解压 `IDAT` 载荷及后续块**），写入 `out_info = info.image` 并返回 `CodecStatus::kOk`；
     - 遇到 `kIhdr` 或未见 `IDAT` 即遇到 `kIend`：返回 `kInvalidData`；
     - 遇到 `kPlte`：按既有 `ReadPalette` 规则校验唯一性、位置（须在 `tRNS` 与 `IDAT` 之前）、字节长度（`1..768` 且为 3 的倍数）、颜色类型（非 0/4），且仅当索引色（`info.type == 3`）时要求调色板条目数 `length / 3 <= (1u << info.bit_depth)`；流式跳过载荷并校验 CRC32，记录 `has_plte` 与 `palette_count = length / 3`；
     - 遇到 `kTrns`：按既有 `ReadPalette` 规则校验唯一性、颜色类型与长度（type 3 须 `1..palette_count`；type 0 须 `2`；type 2 须 `6`），流式跳过载荷并校验 CRC32，置 `has_trns` 并将 `++info.image.channels`、`info.image.native_format = PixelFormat::kArgb8888`；
     - 遇到其他非上述 chunk：流式消费载荷并校验 CRC32；若为未知关键块（`(type & 0x20000000) == 0`），返回 `CodecStatus::kUnsupportedFormat`；若为辅助块则跳过继续。
   - 任何流读错返回 `reader.Error()`（底层 `read < 0` 或返回值越界返回 `kIoError`，截断/EOF 或 CRC 错误返回 `kInvalidData`）。
4. **失败不污染 `out_info`**：仅在返回 `CodecStatus::kOk` 时写入 `out_info`。

### 3.3 `ProbeJpegHeader` 核心行为与不变量（`src/render/codec_jpeg.cc`）
1. **零堆分配、零 `CodecScratch`、极小固定栈开销**：
   - 不构造 `JpegState` 或 `JpegStreamState`（不分配 DCT/Huffman/量化表工作区），仅在栈上使用 `detail::BufferedStreamReader`、`StreamEntropy` 与轻量 SOF 载荷缓冲（`<= 771 B`）。
2. **输入合法性**：
   - 若 `scale > JpegScale::kEighth`，两重载均返回 `CodecStatus::kInvalidConfig`；
   - 内存重载：若 `detail::BufferRange(data, size).Empty()`，返回 `CodecStatus::kInvalidData`；否则通过 `MemoryReadStream` 复用同一单遍读头逻辑；
   - 流重载：若 `!stream.Valid()`，返回 `CodecStatus::kInvalidConfig`。
3. **SOI 与 marker 顺序扫描至 `SOF0` / `SOF2`**：
   - 校验 2 字节 SOI（`0xffd8`）；
   - 按与 `ReadStreamJpeg` 一致的 marker 读取逻辑（跳过连续 `0xff` 填充字节、读取 2 字节段长 `length = big16 - 2`）顺序扫描：
     - `0xc0`（Baseline SOF0）或 `0xc2`（Progressive SOF2）：
       - 对 `0xc2`：若 `scale != JpegScale::kEighth`，返回 `CodecStatus::kUnsupportedFormat`；
       - 校验 `length >= 6`、不超栈缓冲上限、完整读取载荷并执行与 `ReadFrame` 完全一致的合法性校验（`length == 6 + component_count * 3`、`width > 0 && height > 0`、`precision == 8`、`component_count ∈ {1, 3}`、采样因子与量化表 ID 合法且分量 ID 不重复、不支持的采样比例或精度返回 `kUnsupportedFormat`）；
       - 按 `scale` 折算输出尺寸（`(dim + divisor - 1) / divisor`，超 `INT16_MAX` 返回 `kUnsupportedFormat`）；
       - 立即写入 `out_info = {scaled_w, scaled_h, component_count, PixelFormat::kRgb565}` 并返回 `CodecStatus::kOk`（**不进入后续 `DHT`/`DQT`/`SOS` 或熵解码**）；
     - `0xda`（未见 SOF 即遇 SOS）或 `0xd9`（未见 SOF 即遇 EOI）：返回 `CodecStatus::kInvalidData`；
     - `0xdd`（DRI）：`length != 2` 返回 `kInvalidData`，否则跳过；
     - `0xc4`（DHT）、`0xdb`（DQT）、`0xe0..0xef`（APPn）、`0xfe`（COM）：跳过 `length` 字节；
     - 其他 `marker < 0xd0 || marker == 0xcc`（非支持 SOF / 算术编码）：返回 `CodecStatus::kUnsupportedFormat`；
     - 其余 `< 0xe0 && marker != 0xfe` 未知 marker：返回 `CodecStatus::kInvalidData`。
   - 任何流读错返回 `reader.Error()`（底层 I/O 错误返回 `kIoError`，截断/EOF 返回 `kInvalidData`）。
4. **失败不污染 `out_info`**：仅在返回 `CodecStatus::kOk` 时写入 `out_info`。

### 3.4 `ReadStream` 游标与语义契约（PNG / JPEG 共用）
* `ProbePngHeader(ReadStream, ...)` 与 `ProbeJpegHeader(ReadStream, ...)` **会消费流前缀**（分别为截至首个 `IDAT` 块头、或截至 `SOF0`/`SOF2` 段尾，外加 `BufferedStreamReader` 至多 256 字节预读缓冲），且**绝不调用 `stream.seek`**；
* 调用方在完成读头并按 `out_info.width` 分配 `CodecScratch` / `Surface` 后，必须自行重置（如 `seek(0)`）或重新打开 `ReadStream`，再调用 `DecodePng*` / `DecodeJpeg*`；
* `Probe*Header == kOk` 仅证明文件头部与解码前元数据（尺寸、通道数、`native_format`）合法，不保证后续 `IDAT` 压缩流或 JPEG 熵流完整无损（完整校验请继续使用 `ProbePng` / `ProbeJpeg`）。

---

## 4. 边界条件与错误处理

* 全程 `-fno-exceptions -fno-rtti`，零隐式堆分配。
* `MCUI_RENDER_CODEC_PNG` 与 `MCUI_RENDER_CODEC_JPEG` 彼此完全独立：仅开 PNG 时无 JPEG 符号，仅开 JPEG 时无 PNG 符号，双关时零新增符号。
* PNG：含 `tRNS` 的 RGB/Gray/Indexed 图必须返回递增后的 `channels` 与 `PixelFormat::kArgb8888`；缺失 `PLTE` 的 Indexed 图返回 `kInvalidData`；`IHDR` 或 `PLTE`/`tRNS` CRC 损坏返回 `kInvalidData`；`IDAT` 载荷损坏但头部完好时，`ProbePngHeader` 返回 `kOk`（与严格 `ProbePng` 返回 `kInvalidData` 形成明确区分）。
* JPEG：SOF 前存在 APPn/COM/DQT/DHT 等长段且通过短读分片流（如每次 1–7 字节）输入时仍准确解析；SOF 之后熵流截断或损坏时，`ProbeJpegHeader` 返回 `kOk`（与严格 `ProbeJpeg` 返回 `kInvalidData` 形成明确区分）；Progressive JPEG 在 `kFull` 返回 `kUnsupportedFormat`、在 `kEighth` 返回 `kOk` 与缩放后尺寸。

---

## 5. 可执行验收标准（Acceptance Criteria）

1. **四组编译配置均零警告编译并通过全部单测**（临时构建目录放在 `build/` 下，不提交入库）：
   - **默认配置（ALL OFF）**：
     `cmake --preset headless && cmake --build --preset headless && ctest --preset headless --output-on-failure`
   - **仅 PNG 开启**：
     `cmake -S . -B build/headless-png -DCMAKE_BUILD_TYPE=Release -DMCUI_BUILD_HEADLESS=ON -DBUILD_TESTING=ON -DMCUI_RENDER_CODEC_PNG=ON && cmake --build build/headless-png && ctest --test-dir build/headless-png --output-on-failure`
   - **仅 JPEG 开启**：
     `cmake -S . -B build/headless-jpeg -DCMAKE_BUILD_TYPE=Release -DMCUI_BUILD_HEADLESS=ON -DBUILD_TESTING=ON -DMCUI_RENDER_CODEC_JPEG=ON && cmake --build build/headless-jpeg && ctest --test-dir build/headless-jpeg --output-on-failure`
   - **PNG + JPEG 同开**：
     `cmake -S . -B build/headless-codecs -DCMAKE_BUILD_TYPE=Release -DMCUI_BUILD_HEADLESS=ON -DBUILD_TESTING=ON -DMCUI_RENDER_CODEC_PNG=ON -DMCUI_RENDER_CODEC_JPEG=ON && cmake --build build/headless-codecs && ctest --test-dir build/headless-codecs --output-on-failure`
2. **新增必填单元测试用例（`tests/unit/test_codecs.cc`）**：
   - **`#if MCUI_RENDER_CODEC_PNG` 专项用例**：
     1) 内存与 `ReadStream`（含短读分片与 `seek == nullptr`）重载对 RGB、RGBA、Gray、Palette、Palette+`tRNS`（以及 RGB/Gray+`tRNS`）返回与 `ProbePng` 完全一致的 `ImageInfo`（`width`、`height`、`channels`、`native_format`）；
     2) 仅凭 `ProbePngHeader` 得到 `info.width` 后，按 `PngStreamDecoderScratchBytes(info.width)` 精准分配 `CodecScratch` 并重置/重开流完成 `DecodePngToSurface` 端到端闭环；
     3) 损坏 `IDAT` 载荷或截断 `IDAT` 后部时：`ProbePngHeader` 返回 `kOk`，而严格 `ProbePng` 仍返回 `kInvalidData`；
     4) 坏签名、坏 `IHDR` CRC、坏 `PLTE`/`tRNS` CRC、Indexed 缺 `PLTE`、隔行 PNG、`null`/空输入、无效 `ReadStream`、I/O 错误（`kIoError`）均返回精确错误码且不篡改 `out_info`；验证 `ReadStream` 读头未调用 `seek` 且仅消费前缀。
   - **`#if MCUI_RENDER_CODEC_JPEG` 专项用例**：
     1) 内存与 `ReadStream`（含短读分片与 `seek == nullptr`）重载对 Baseline RGB、Grayscale 及全部 4 档 `JpegScale` 返回与 `ProbeJpeg` 完全一致的 `ImageInfo`；
     2) Progressive JPEG 在 `kFull`/`kHalf`/`kQuarter` 返回 `kUnsupportedFormat`，在 `kEighth` 返回 `kOk` 与 1/8 尺寸；
     3) 仅凭 `ProbeJpegHeader` 得到 `info.width` 后，按 `JpegStreamDecoderScratchBytes(info.width)` 精准分配 `CodecScratch` 并重置/重开流完成 `DecodeJpegToSurface` 端到端闭环；
     4) `SOF` 之后截断或破坏熵流数据时：`ProbeJpegHeader` 返回 `kOk`，而严格 `ProbeJpeg` 仍返回 `kInvalidData`；
     5) 坏 SOI、非法 `scale`、无效 `ReadStream`、缺失 SOF（直接遇到 `SOS`/`EOI`）、I/O 错误（`kIoError`）均返回精确错误码且不篡改 `out_info`；验证 `ReadStream` 读头未调用 `seek`。
3. **合规自检**：
   - 确认 4 个改动文件符合 `AGENTS.md` §3.1 极简不变量注释规范；
   - 确认未破坏三层单向依赖、热路径零隐式堆分配、PNG/JPEG 开关独立零符号残留；
   - 确认本轮仅修改第 2 节清单内 4 个文件（不回退或触碰工作区中已有的 31A/31B/31C 改动与 Spec/架构文档）。

---

## 6. 变更日志（Changelog）

* **2026-11-25（v1.2）**：裁决 `[SPEC_BLOCKER]`（采纳方案 1）：对齐现有 `ReadPalette` 语义，明确 `PLTE` 字节长度为 `1..768` 且为 3 的倍数，仅对索引色（`info.type == 3`）限制条目数 `length / 3 <= (1u << info.bit_depth)`。
* **2026-11-25（v1.1）**：裁决 `[SPEC_BLOCKER]`（采纳方案 1）：对齐现有 `ParseIhdr` 语义，明确 `interlace > 1` 返回 `kInvalidData`、`interlace == 1`（Adam7 隔行）返回 `kUnsupportedFormat`。
* **2026-11-25**：冻结 Spec 31D 为 `Ready`。
