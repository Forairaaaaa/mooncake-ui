# Spec 35: M5GfxBackend 窄脏区 DMA 暂存打包与 Canvas/L3 文本安全（P0 止血 #1）

* **Spec 编号**：`35-m5gfx-dma-staging-and-text-safety`
* **状态**：`Accepted`
* **所属阶段**：v1.10 Field Hardening — Phase 1 (P0 #1: AUD-01 / AUD-04 / AUD-05)
* **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `docs/ARCHITECTURE.md`
  4. `docs/L1_ARCHITECTURE.md`
  5. 本 Spec（`docs/specs/35-m5gfx-dma-staging-and-text-safety.md`）
  6. `backends/m5gfx/m5gfx_backend.h`、`include/mooncake_ui/render/draw_cmd.h`、`include/mooncake_ui/render/canvas.h`、`include/mooncake_ui/render/frame_arena.h`、`src/render/canvas.cc`、`src/render/display_list.cc`、`src/render/compositor.cc`、`src/render/software_rasterizer.cc`、`include/mooncake_ui/kit/builder.h`、`src/kit/builder.cc`
* **依赖的已验收基线**：`main` 分支提交 `d9445ec`（Spec 01–34 全部归档）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 目标范围（In Scope）

本 Spec 解决审计报告中的三项 P0 缺陷，并打通 L3 文本安全托管链路：

1. **`M5GfxBackend` 窄脏区 DMA 分块暂存打包（AUD-01）**：
   * 在 `M5GfxBackendConfig` 末尾新增可选单/双 DMA 暂存区字段（默认 `nullptr` / `0`，100% 向后兼容）。
   * 当 `src.stride_px != width` 且设备满足 `LgfxDmaCapable<Device>`、`config_.use_dma == true` 且暂存区可容纳至少 1 行（`dma_staging_capacity_px >= width`）时，将非连续行分块 `std::memcpy` 打包至紧致暂存区并通过 `pushImageDMA` 异步推送；配置双暂存区时交替打包，实现 CPU 打包与 SPI/QSPI DMA 传输重叠。
   * 暂存区未提供或容量不足 1 行时安全回退至既有逐行 `pushImage` 路径。
2. **`Canvas::Text` UTF-8 码点边界安全截断与 `FrameArena` 长文本托管（AUD-04）**：
   * 在 `DrawCmd::payload.text` 内通过匿名 `union` 复用既有 24 字节内联槽位承载外置文本描述符（`ptr` / `len` / `hash_lo` / `hash_hi`），**保证 `sizeof(DrawCmd)` 零字节增长**且保持 `sizeof(DrawCmd{}.payload.text.text) == 24` 与 `std::is_trivially_copyable_v<DrawCmd>`。
   * 未绑定 `FrameArena` 时，超 24 字节字符串按 UTF-8 码点边界截断（严禁劈断多字节字符），并递增 `Canvas::TruncatedTextCount()`。
   * 绑定 `FrameArena` 时，超 24 字节的 `BitmapFont` 与内置 5x7 文本自动深拷贝到 `FrameArena`，突破 24 字节截断上限；Arena 无效或空间不足时返回 `false`。
   * `DrawCmdContentEquals()` 对外置文本严格按逻辑长度与 FNV-1a 64-bit 哈希比对，**严禁解引用上一帧的 `external.ptr`**；`Compositor` 的 `SourceOverlaps()` 同步校验外置文本内存区间；`SoftwareRasterizer` 同步支持渲染外置文本。
3. **`Canvas` 可选 `FrameArena*` 绑定与 `TextTtf` 生命周期安全（AUD-05）**：
   * 为 `Canvas` 构造函数新增默认参数 `FrameArena* arena = nullptr`，并新增 `SetFrameArena(FrameArena*)`、`GetFrameArena() const`、`TruncatedTextCount() const`。
   * 绑定 `FrameArena` 后，`Canvas::TextTtf` 与 `Canvas::TextTtfN`（当 `length > 0`）自动调用 `arena_->CopyString(utf8, length)` 深拷贝字符串，彻底消除局部栈缓冲（如 `snprintf`）在光栅化阶段悬垂指针 UB；若 Arena 无效或空间耗尽导致 `CopyString` 返回 `nullptr`，立即返回 `false`，严禁静默回退保存调用方裸指针。
   * 未绑定 `FrameArena` 时保持既有零拷贝借用行为，确保全部既有调用方与单测 100% 兼容。
4. **L3 `PageContext::frame_arena` 自动透传**：
   * `PageContext` 末尾新增 `render::FrameArena* frame_arena = nullptr;`。
   * `PageBuilder` 构造时若 `context_.canvas != nullptr && context_.frame_arena != nullptr`，保存 `canvas` 原有 `FrameArena*` 并临时绑定 `context_.frame_arena`，在 `~PageBuilder()` 中自动恢复；若 `context_.frame_arena == nullptr`，不改动 `canvas` 既有绑定。
5. **单元测试与 API / Skill 文档同步**：
   * 补齐 `test_m5gfx_backend.cc`、`test_font.cc`、`test_ttf.cc`、`test_kit.cc` 专项回归用例。
   * 更新 `docs/api/backends.md`、`docs/api/render-core.md`、`docs/api/kit.md`，并运行 `python3 tools/sync_skill_refs.py` 同步 `skills/mooncake-ui/references/api/`。

### 1.2 明确非目标（Non-Goals）

* 本 Spec **不修改** `TtfFont::Init()` 校验逻辑与 `PrepareTtfText()` 溢出行为（归属 Spec 36）。
* 本 Spec **不修改** `DisplayList` 哈希索引、`DirtyTracker` 复杂度、`Compositor` Ping-Pong 交换或 `Canvas::PushTransform` 语义（归属 Spec 37）。
* 本 Spec **不修改** `examples/`、`AGENTS.md`、`docs/ARCHITECTURE.md` 或 `docs/L1_ARCHITECTURE.md`。
* **严禁增大 `sizeof(DrawCmd)`**（ALL OFF 基线下 64 位 `arm64` 须维持 `120 B`，32 位 `wasm32` 须维持 `104 B`）。
* **严禁破坏 `L3 -> L2 -> L1 -> HAL` 单向依赖与 `libmcui_render.a` / `libmcui_core.a` 零隐式堆分配红线**。

---

## 2. 目录与文件清单

| 文件路径 | 操作 | 职责说明 |
| :--- | :--- | :--- |
| `backends/m5gfx/m5gfx_backend.h` | 修改 | 扩展 `M5GfxBackendConfig` 与 `M5GfxBackend::Present()` 窄脏区单/双暂存区 DMA 打包 |
| `include/mooncake_ui/render/draw_cmd.h` | 修改 | `DrawCmd::payload.text` 内部匿名 `union` 支持外置文本描述符（零体积膨胀） |
| `include/mooncake_ui/render/canvas.h` | 修改 | `Canvas` 构造可选 `FrameArena*`、`SetFrameArena` / `GetFrameArena` / `TruncatedTextCount` |
| `src/render/canvas.cc` | 修改 | UTF-8 码点边界安全截断、`Canvas::Text` 与 `Canvas::TextTtfN` 的 `FrameArena` 深拷贝托管 |
| `src/render/display_list.cc` | 修改 | `DrawCmdContentEquals()` 支持内联/外置 `kText` 的无解引用内容与哈希比对 |
| `src/render/compositor.cc` | 修改 | `SourceOverlaps()` 增加 `kText` 外置文本内存重叠校验 |
| `src/render/software_rasterizer.cc` | 修改 | Built-in 5x7 与 `BitmapFont` 光栅路径支持读取 `kText` 外置文本 |
| `include/mooncake_ui/kit/builder.h` | 修改 | `PageContext` 新增 `frame_arena` 字段；`PageBuilder` 新增析构函数并禁用拷贝/移动 |
| `src/kit/builder.cc` | 修改 | `PageBuilder` 构造/析构 RAII 绑定与恢复 `Canvas` 的 `FrameArena*` |
| `tests/unit/test_m5gfx_backend.cc` | 修改 | 新增 `kDirectBuffer` 窄脏区单/双暂存区 DMA 打包、重叠时序与容量不足回退测试 |
| `tests/unit/test_font.cc` | 修改 | 新增 UTF-8 多字节截断不劈字、`TruncatedTextCount`、`FrameArena` 长文本与脏区等价测试 |
| `tests/unit/test_ttf.cc` | 修改 | 新增 `Canvas` 绑定 `FrameArena` 时局部栈缓冲 `TextTtf` / `TextTtfN` 生命周期与 Arena 耗尽失败测试 |
| `tests/unit/test_kit.cc` | 修改 | 新增 `PageContext::frame_arena` 透传（栈缓冲 `Label` + 析构恢复原 Arena）测试 |
| `docs/api/backends.md` | 修改 | 补充 `M5GfxBackendConfig` DMA 暂存区字段与使用建议 |
| `docs/api/render-core.md` | 修改 | 补充 `Canvas` `FrameArena` 绑定、`TruncatedTextCount()` 及 UTF-8 截断/长文本契约 |
| `docs/api/kit.md` | 修改 | 补充 `PageContext::frame_arena` 字段说明 |
| `skills/mooncake-ui/references/api/*.md` | 同步生成 | 执行 `python3 tools/sync_skill_refs.py` 自动同步 |

---

## 3. 公开 API、数据结构与核心不变量

### 3.1 `M5GfxBackend` 窄脏区 DMA 暂存契约（`backends/m5gfx/m5gfx_backend.h`）

```cpp
struct M5GfxBackendConfig {
  uint8_t align_x = 1;
  uint8_t align_y = 1;
  bool use_dma = true;
  bool byte_swap_565 = true;
  const render::IMaskSpanProvider* mask = nullptr;
  uint16_t* dma_staging_pixels = nullptr;
  std::size_t dma_staging_capacity_px = 0;
  uint16_t* dma_staging_pixels_alt = nullptr;
};
```

* **同步与重叠不变量**：
  * `dma_staging_pixels_alt` 与 `dma_staging_pixels` 共享容量 `dma_staging_capacity_px`；若 `dma_staging_pixels == nullptr` 或 `dma_staging_pixels_alt == dma_staging_pixels`，则视为未启用双暂存区。
  * 当 `src.stride_px == width` 时，完全保持既有快路径行为不变。
  * 当 `src.stride_px != width` 且满足 `LgfxDmaCapable<Device> && config_.use_dma && config_.dma_staging_pixels != nullptr && config_.dma_staging_capacity_px >= static_cast<std::size_t>(width)` 时：
    * `max_rows = static_cast<int32_t>(std::min<std::size_t>(static_cast<std::size_t>(height), config_.dma_staging_capacity_px / static_cast<std::size_t>(width)))`（先在 `std::size_t` 域截断至 `[1, height]` 再转 `int32_t`，防 64 位大容量窄转换溢出，恒 `>= 1`）。
    * 按 `chunk_rows = std::min<int32_t>(max_rows, height - row)` 分块循环：
      1. 选择目标暂存区 `staging`：单暂存区固定为 `dma_staging_pixels`；双暂存区在 `dma_staging_pixels` 与 `dma_staging_pixels_alt` 间交替（优先避开当前 `dma_pixels_`，或在 `BeginFrame()` 重置 `staging_slot_ = 0` 后每次派发翻转）。
      2. **写前同步**：若 `dma_in_flight_ && dma_pixels_ == staging`，必须在 `std::memcpy` 写入 `staging` 之前调用 `WaitForDma()`，严禁覆盖正在 DMA 传输的缓冲。
      3. 将 `chunk_rows` 行像素从 `src.RowPtr(row + r)` 连续 `std::memcpy` 到 `staging + r * width`。
      4. **派发前同步**：调用 `WaitForDma()` 确保总线空闲后，调用 `device_.pushImageDMA(area.x, area.y + row, width, chunk_rows, staging)`，更新 `dma_in_flight_ = true`、`dma_pixels_ = staging`。
    * 循环结束后，最后一块保持异步在途（不提前 `WaitForDma()`），直到下一次 `Present()`、`WaitSurfaceReady()` 或 `EndFrame()` 等待完成。
  * 不满足上述暂存区条件时，先 `WaitForDma()`，再回退为既有逐行 `device_.pushImage(area.x, area.y + row, width, 1, src.RowPtr(row))`。
  * 严禁任何堆分配；`m5gfx_backend.h` 须显式 `#include <cstddef>` 与 `#include <cstring>`。

### 3.2 `DrawCmd::payload.text` 零膨胀布局（`include/mooncake_ui/render/draw_cmd.h`）

```cpp
    struct {
      Point origin;
      uint8_t scale;
      uint8_t text_len;
      bool is_external;
      const BitmapFont* font = nullptr;
      union {
        char text[24];
        struct {
          const char* ptr;
          uint32_t len;
          uint32_t hash_lo;
          uint32_t hash_hi;
        } external;
      };
    } text;
```

* **内存与等价不变量**：
  * `is_external == false` 时，有效文本为 `{text, std::min<std::size_t>(text_len, sizeof(text))}`。
  * `is_external == true` 时，有效文本为 `{external.ptr, external.len}`，且 `{external.hash_lo, external.hash_hi}` 分别保存 `{external.ptr, external.len}` 的 FNV-1a 64-bit 哈希（基数 `14695981039346656037ull`，素数 `1099511628211ull`）的低 32 位与高 32 位（保持 32 位目标 4 字节对齐且不改动 `DrawCmd` 外层成员声明顺序）。
  * `DrawCmdContentEquals(a, b)` 对 `CmdType::kText` 必须先比较 `origin`、`scale`、`font` 与 `is_external`：
    * 若双方均为内联（`!is_external`）：比较 `text_len` 与 `std::memcmp(left.text, right.text, len) == 0`。
    * 若双方均为外置（`is_external`）：**仅比较 `external.len == right.external.len && external.hash_lo == right.external.hash_lo && external.hash_hi == right.external.hash_hi`，严禁解引用 `external.ptr`**（因上一帧 `FrameArena` 可能已 `Reset()` 并被新帧覆盖）。
    * 若一方内联、一方外置：因 `Canvas::Text` 仅在 `len > 24` 时使用外置，逻辑长度必然不同，直接返回 `false`。
  * `Compositor` 的 `SourceOverlaps()` 在 `cmd.type == CmdType::kText && cmd.payload.text.is_external` 时，必须同时检查 `bytes.Overlaps(RawBytes(cmd.payload.text.external.ptr, cmd.payload.text.external.len))` 与 `SourceBytes(cmd)`（字库位图）。
  * `std::is_trivially_copyable_v<DrawCmd>` 保持 `true`，`sizeof(DrawCmd)` 在 ALL OFF 基线下维持不变（arm64 `120 B`、wasm32 `104 B`）。

### 3.3 `Canvas` `FrameArena` 托管与 UTF-8 截断契约（`include/mooncake_ui/render/canvas.h`、`src/render/canvas.cc`）

```cpp
class FrameArena;

class Canvas {
 public:
  Canvas(DisplayList& list, const Rect& viewport, FrameArena* arena = nullptr);

  void SetFrameArena(FrameArena* arena);
  FrameArena* GetFrameArena() const;
  uint32_t TruncatedTextCount() const;
  // ... 其余公开方法签名完全不变
};
```

* **`Canvas::Text`（两个重载：内置 5x7 与 `BitmapFont`）不变量**：
  * 计算 `len = std::strlen(str)`。
  * 若 `len <= sizeof(DrawCmd{}.payload.text.text)`（`<= 24`）：直接内联拷贝到 `text[24]`，`is_external = false`，不消耗 `FrameArena`。
  * 若 `len > 24` 且 `arena_ != nullptr`：
    * 若 `len > std::numeric_limits<uint32_t>::max()`，返回 `false`。
    * 调用 `const char* copied = arena_->CopyString(str, len);`，若 `copied == nullptr`（Arena 无效或容量耗尽），返回 `false`。
    * 计算 `const uint64_t h = Fnv1a64(copied, len);`，写入 `is_external = true`、`text_len = 0`、`external = {copied, static_cast<uint32_t>(len), static_cast<uint32_t>(h), static_cast<uint32_t>(h >> 32)}`，并按完整字符串计算 `bounds`（内置 5x7 与 `BitmapFont` 均须按完整 `len` 计算边界）。
  * 若 `len > 24` 且 `arena_ == nullptr`：
    * 按 UTF-8 码点边界安全截断至 `<= 24` 字节写入内联 `text[24]`，递增 `truncated_text_count_`。
    * UTF-8 截断规则：识别合法 UTF-8 起始字节（`0x00..0x7F` 为 1 字节，`0xC2..0xDF` 为 2 字节，`0xE0..0xEF` 为 3 字节，`0xF0..0xF4` 为 4 字节）并校验后续 continuation 字节（`(b & 0xC0) == 0x80`）；遇到合法多字节字符且 `copied + seq_len > 24` 时立即停止，绝不写入半个多字节序列；非法孤立字节按 1 字节步进（与 `DecodeUtf8Next` 一致）。
    * 若截断后长度为 0（极端情况不可能在 24 字节发生，但保持防御），返回 `false`。
* **`Canvas::TextTtf` / `Canvas::TextTtfN` 不变量**：
  * 当 `length > 0 && arena_ != nullptr` 时，在构造 `DrawCmd` 前调用 `const char* copied = arena_->CopyString(utf8, length);`；若 `copied == nullptr`，立即返回 `false`（**严禁静默回退为保存 `utf8` 裸指针**）。
  * 成功时将 `copied` 存入 `cmd.payload.ttf_text.utf8`；后续光栅化读取 `FrameArena` 内副本，彻底脱离调用方栈缓冲生命周期。
  * 当 `arena_ == nullptr` 时保持既有零拷贝借用行为。

### 3.4 L3 `PageContext::frame_arena` 透传契约（`include/mooncake_ui/kit/builder.h`、`src/kit/builder.cc`）

```cpp
struct PageContext {
  // ... 既有 14 个字段保持顺序与默认值完全不变
  render::FrameArena* frame_arena = nullptr;
};
```

* `PageBuilder` 构造时：若 `context_.canvas != nullptr && context_.frame_arena != nullptr`，记录 `previous_arena_ = context_.canvas->GetFrameArena()`、`restore_arena_ = true`，并调用 `context_.canvas->SetFrameArena(context_.frame_arena)`。
* `~PageBuilder()`：若 `restore_arena_` 为 `true`，调用 `context_.canvas->SetFrameArena(previous_arena_)` 恢复原绑定。
* `PageBuilder` 显式声明 `~PageBuilder();` 并删除拷贝构造与拷贝赋值（`PageBuilder(const PageBuilder&) = delete; PageBuilder& operator=(const PageBuilder&) = delete;`），防止析构重复恢复。

---

## 4. 边界条件与错误处理

1. **`M5GfxBackend` 边界**：
   * `dma_staging_capacity_px == 0`、`dma_staging_capacity_px < width`、`dma_staging_pixels == nullptr`、`use_dma == false` 或设备不满足 `LgfxDmaCapable`：均安全回退至既有逐行 `pushImage`，不发生除零或越界。
   * `dma_staging_pixels_alt == dma_staging_pixels`：退化为单暂存区同步策略（写前必等 `WaitForDma()`），严禁并发覆写同一缓冲。
   * 同一帧内连续多次 `Present()`（例如多个局部脏区）：第二次 `Present()` 若复用前一次仍在途的暂存区，写前必须等待 `WaitForDma()`；`EndFrame()` 必须等待最后一次在途 DMA 完成。
2. **`FrameArena` 与文本边界**：
   * `FrameArena` 未初始化（`!arena->Valid()`）或剩余字节 `< len + 1`：`Canvas::Text`（超 24 字节）与 `Canvas::TextTtfN`（`length > 0`）均返回 `false`，不提交命令、不修改 `DisplayList`。
   * `Canvas::TextTtfN(..., length == 0, ..., trailing_ellipsis_dots > 0)`：不调用 `CopyString`，正常渲染省略号。
   * 跨帧流程：`frame_arena.Reset()` → 录新帧同文本 → `Compositor::RenderFrame(curr)`：由于 `DrawCmdContentEquals` 仅比对 `len` 与 `hash`，**必须返回 `RenderStatus::kIdle`（零脏区重绘）且在 ASan/UBSan 下无悬垂读**。
   * 栈缓冲销毁测试：在局部作用域 `char buf[64]; std::snprintf(buf, ...); canvas.TextTtf(...); std::memset(buf, 'X', sizeof(buf));` 后调用 `RenderFrame()`，必须渲染出原始文本而非 `'X'`。
3. **注释与依赖红线**：
   * `include/`、`src/`、`backends/`、`tests/` 严守 `AGENTS.md` §3.1 极简不变量注释规则（仅允许极少量可验证的同步/生命周期不变量说明，严禁废话注释与 TODO）。

---

## 5. 可执行验收标准（Acceptance Criteria）

Implementer 交付 `[HANDOFF]` 前必须实测以下全部检查并贴出真实输出：

1. **默认 Headless 全量构建与单测（ALL OFF 扩展）**：
   ```sh
   cmake --preset headless
   cmake --build --preset headless --clean-first
   ctest --preset headless --output-on-failure
   ```
   必须零编译警告，全部单测绿灯。
2. **开启 Vector + Effects + TTF 组合回归**：
   ```sh
   cmake -S . -B build/headless-ext -DCMAKE_BUILD_TYPE=Release -DMCUI_BUILD_HEADLESS=ON -DBUILD_TESTING=ON \
     -DMCUI_RENDER_VECTOR=ON -DMCUI_RENDER_EFFECTS=ON -DMCUI_RENDER_TTF=ON
   cmake --build build/headless-ext --clean-first
   ctest --test-dir build/headless-ext --output-on-failure
   rm -rf build/headless-ext
   ```
   必须零编译警告，全部测试通过（包含 `test_m5gfx_backend`、`test_font`、`test_ttf`、`test_kit` 新增用例）。
3. **WASM 预设零回归构建**：
   ```sh
   source .tools/emsdk/emsdk_env.sh
   cmake --preset wasm
   cmake --build --preset wasm --clean-first
   ```
   必须零警告编出 `build/wasm/` 全部产物。
4. **专项检查项**：
   * **`sizeof(DrawCmd)` 零膨胀校验**：在 `[HANDOFF]` 中报告 `ALL OFF` 下本机 64 位 `sizeof(DrawCmd)`（须为 `120 B`），并校验 `wasm32` `ALL OFF` 下 `sizeof(DrawCmd) == 104` 且 `sizeof(DrawCmd{}.payload.text.text) == 24`：
     ```sh
     source .tools/emsdk/emsdk_env.sh
     em++ -std=c++20 -fno-exceptions -fno-rtti -Iinclude -x c++ -fsyntax-only - <<'EOF'
     #include "mooncake_ui/render/draw_cmd.h"
     static_assert(sizeof(mcui::render::DrawCmd) == 104);
     static_assert(sizeof(mcui::render::DrawCmd{}.payload.text.text) == 24);
     EOF
     ```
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

---

## 6. 变更日志（Changelog）

* **2026-11-27**：初版冻结为 `Ready`（Architect）。覆盖审计项 AUD-01（`M5GfxBackend` 窄脏区单/双暂存区 DMA 打包）、AUD-04（`Canvas::Text` UTF-8 安全截断与零 `sizeof(DrawCmd)` 膨胀的 `FrameArena` 长文本外置）、AUD-05（`Canvas` 可选 `FrameArena*` 托管 `TextTtf` 消除栈缓冲悬垂 UB）及 L3 `PageContext::frame_arena` 透传。
* **2026-11-27**：裁决 `[SPEC_BLOCKER]`（Sub-Architect）。修订 §3.1 `max_rows` 计算公式为 `static_cast<int32_t>(std::min<std::size_t>(static_cast<std::size_t>(height), config_.dma_staging_capacity_px / static_cast<std::size_t>(width)))`，消除 64 位大容量窄转换溢出风险，保持 DMA 启用与回退契约不变。
* **2026-11-27**：裁决 `[SPEC_BLOCKER]`（Sub-Architect）。修订 §1.1 / §3.2 / §3.3，将 `DrawCmd::payload.text.external` 的 FNV-1a 64-bit 哈希拆分为 `uint32_t hash_lo` 与 `uint32_t hash_hi`（保持 `DrawCmd` 既有外层成员声明顺序与 32 位目标 4 字节对齐，确保 ALL OFF 下 arm64 为 `120 B`、wasm32 为 `104 B`），并在 §5.4 补充 `wasm32` ALL OFF `sizeof(DrawCmd) == 104` 静态断言校验。
* **2026-11-27**：预检全部通过，状态更新为 `In Review`（Sub-Architect）。实测 `headless`（14/14 零警告）、`headless-ext`（Vector+Effects+TTF 17/17 零警告）、`wasm`（零警告）、ALL OFF `sizeof(DrawCmd)`（arm64 `120 B` / wasm32 `104 B`）、`sync_skill_refs.py --check`、`nm -u` 零堆符号、19 文件白名单与零废话注释全部绿灯，移交主 Architect 终审与归档。
* **2026-11-27（Accepted / Architect）**：完成终审源码走查与全套实测验证（`headless` 14/14 零警告、`headless-ext` 17/17 零警告、`wasm` 零警告、`sizeof(DrawCmd)` arm64 `120 B` / wasm32 `104 B`、`sync_skill_refs.py --check` 7/7 同步、`nm -u` 零隐式堆符号、零废话注释与白名单全部合规），标记 `Accepted` 并归档至 `docs/specs/archive/`。
