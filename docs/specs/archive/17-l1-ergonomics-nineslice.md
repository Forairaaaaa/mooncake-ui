# Spec 17: L1 分层内存便利层、作用域稳定 ID 与原子九宫格

* **Spec 编号**：17
* **状态**：`Accepted`
* **所属 Phase**：L1 v1.x Phase 1（v1.1）
* **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/L1_ENHANCEMENT_PROPOSAL.md`（Rev 4）、`docs/ARCHITECTURE.md`（v1.0）
* **依赖的已验收 Spec**：`docs/specs/archive/13-l1-v2-foundation.md`（Core 基线，commit `68749a0`）；所有新增 Core 能力均不依赖可选模块开关

---

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 本期范围
落实 `docs/L1_ENHANCEMENT_PROPOSAL.md`（Rev 4）第一期目标，在不破坏核心渲染热路径零隐式堆与现有 API 兼容的前提下，大幅降低应用与 AI 编写 L1 界面的内存样板与 ID 管理出错率，并补齐高频贴图原语：

1. **分域显式分配器接口（`IAllocator`）与独立默认堆适配（`StdHeapAllocator`）**：
   * 在 Core 中定义纯抽象 `IAllocator` 与 `MemoryDomain`（`kDefault`、`kPsramPreferred`、`kPsramRequired`、`kDmaSram`）、`AllocRequest` 及防溢出尺寸算术辅助函数（`CheckedMulSize`、`CheckedAddSize`）。
   * 默认标准堆实现 `StdHeapAllocator` 以**独立头文件（header-only，应用按需包含）**提供，绝不编入 `libmcui_render.a`，保证核心静态库在所有配置下保持**零堆分配符号**。
2. **单块有界固定 `FrameArena`**：
   * 支持两种初始化模式：① 绑定调用方提供的外部静态缓冲；② 初始化期经 `IAllocator` 一次性预留固定块（录制与回放热路径绝不扩容或向分配器借新块）。
   * 仅接受可平凡析构类型（`std::is_trivially_destructible_v<T>`），提供 `Alloc<T>(count)`、`CopyBytes`、`CopyString`、`Checkpoint()` / `Rollback(mark)`、高水位 `PeakBytes()` 与显式 `Reset()`（由调用方在**最后一次消费者回放结束后**显式复位，支持同一 `DisplayList` 多次回放如直写+条带对比）。
3. **托管离屏画布（`OwnedSurface`）**：
   * 封装 `Surface` 生命周期、内存域分配与自动版本号（`Version()`）：只读 `View()` 与失败操作绝不递增版本；`RenderTo(...)` 成功返回 `kOk` 时自动递增版本，裸指针外部写入提供显式 `MarkDirty()`；重新 `Create(...)` 失败时保持旧画布完好不变；禁止拷贝、支持安全移动。
4. **L1 作用域稳定 ID 生成器（`DrawIdGen` / `DrawIdScopeGuard`）与 `DisplayList` 精准错误诊断**：
   * 纯整数 FNV-1a 哈希实现（严禁向上依赖 `mcui::core::WidgetId`），支持作用域栈 + 业务项键 + 部件键生成稳定非零 `uint32_t` ID，列表插入/删除条目不影响其他项 ID。
   * 为 `DisplayList` 增加 `PushStatus`（`kOk`、`kFull`、`kDuplicateId`）与 `TryPush(const DrawCmd&)`，保留 `Push(const DrawCmd&)` 100% 向后兼容。
5. **`Compositor` 历史表容量帧前预检修复**：
   * 当 `config_.prev_cmd_storage != nullptr && curr.Count() > config_.prev_cmd_capacity` 时，在**首次 `backend_.BeginFrame()` / `Present()` 之前**即返回 `RenderStatus::kScratchExhausted`（不再在 `EndFrame` 之后才发现历史表溢出导致半状态提交）。
6. **`Canvas::BlitSubSurface` 与原子化 `Canvas::BlitNineSlice`（含格内边缘夹紧 `EdgeMode::kClamp`）**：
   * 在 `DrawCmd::payload.blit_surface` 增加 `EdgeMode`（默认 `kTransparent` 保持旧行为 100% 逐字节不变；新增 `kClamp` 将双线性采样坐标严格夹紧在源子图 `[0, w-1] × [0, h-1]` 内，消除九宫格相邻单元接缝暗线与半像素外扩）。
   * `Canvas::BlitSubSurface` 宽整数边界校验并保留父 `stride_bytes`，零拷贝复用 `kBlitSurface`。
   * `Canvas::BlitNineSlice` 录制期原子校验（整组槽位、稳定 `id_base + 0..8`、无 `uint32_t` 回绕、无重复 ID、合法 `src_rect`/`insets`/`dst_rect`），目标小于两侧 inset 之和时按比例折算角部尺寸并置零中心，全过再一次性追加（失败零残留）。
7. **示例与样板缩减验证**：
   * 新增精简验收示例 `examples/l1_nineslice_demo/main.cc`（演示 `StdHeapAllocator` + `OwnedSurface` + `FrameArena` + `DrawIdGen` + 半透明九宫格动态缩放，验证独立全帧参考图、局部直写与 `320×16` 双条带逐字节一致）。

### 1.2 明确非目标
* 本期**不实现** GIF 解码与 `ReadStream`（留待 Spec 18）。
* 本期**不实现** SVG `d` 解析、`Dash`/`TrimPath`、`ConicGradient`（留待 Spec 19）。
* 本期**不实现**通用 `Alpha8` 蒙版下沉 Core、`TextLayout`、`FilterDropShadow`（留待 Spec 20）。
* 本期**不引入** `RenderSession`（按 Astra 评审建议，待两个以上真实应用场景定型后再设计）。

---

## 2. 目录与文件清单

### 2.1 新增文件
* `include/mooncake_ui/render/allocator.h` — `MemoryDomain`、`AllocRequest`、`IAllocator`、`CheckedMulSize`、`CheckedAddSize`
* `include/mooncake_ui/render/std_allocator.h` — 独立 header-only `StdHeapAllocator`（不编入 `libmcui_render.a`）
* `include/mooncake_ui/render/frame_arena.h` — 有界单块 `FrameArena`
* `include/mooncake_ui/render/owned_surface.h` — 托管离屏画布 `OwnedSurface`
* `include/mooncake_ui/render/draw_id.h` — L1 作用域稳定 ID 生成器 `DrawIdGen` 与 RAII `DrawIdScopeGuard`
* `src/render/frame_arena.cc` — `FrameArena` 实现
* `src/render/owned_surface.cc` — `OwnedSurface` 实现
* `tests/unit/test_ergonomics.cc` — `IAllocator`（含 `CountingAllocator` 与第 N 次分配失败注入）、`FrameArena`、`OwnedSurface`、`DrawIdGen`、`DisplayList::TryPush`、`BlitSubSurface`、`BlitNineSlice` 专项单测
* `examples/l1_nineslice_demo/main.cc` — 分层内存便利层 + 半透明九宫格 Headless 验收示例

### 2.2 修改文件
* `CMakeLists.txt` — 将 `src/render/frame_arena.cc`、`src/render/owned_surface.cc` 加入 `mcui_render`（及 ESP-IDF `mcui_srcs`）；注册 `test_ergonomics` 与 `l1_nineslice_demo`
* `include/mooncake_ui/render/types.h` — 新增 `EdgeMode`（`kTransparent = 0`、`kClamp = 1`）与 `NineSliceInsets`
* `include/mooncake_ui/render/draw_cmd.h` — `DrawCmd::payload.blit_surface` 增加 `EdgeMode edge_mode`
* `include/mooncake_ui/render/display_list.h` & `src/render/display_list.cc` — 新增 `PushStatus`、`TryPush`，`DrawCmdContentEquals` 比较 `edge_mode`
* `include/mooncake_ui/render/canvas.h` & `src/render/canvas.cc` — 新增 `BlitSubSurface`、`BlitNineSlice` 及 `BlitTransform` 可选 `EdgeMode` 参数（默认 `kTransparent` 保持完全兼容）
* `src/render/compositor.cc` — 修复 `prev_cmd_storage != nullptr && curr.Count() > config_.prev_cmd_capacity` 时在 `BeginFrame`/`Present` 前返回 `RenderStatus::kScratchExhausted`
* `src/render/software_rasterizer.cc` — 双线性贴图采样支持 `EdgeMode::kClamp`（格内边缘夹紧、无透明外扩足迹）
* `tests/unit/test_compositor.cc` — 同步更新历史表溢出单测断言：`BeginFrame` / `Present` 调用次数均为 **0** 且屏幕缓冲未被修改

---

## 3. 公开 API、数据结构与核心不变量

### 3.1 `allocator.h` 与 `std_allocator.h`

```cpp
// include/mooncake_ui/render/allocator.h
#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>

namespace mcui::render {

enum class MemoryDomain : uint8_t {
  kDefault = 0,
  kPsramPreferred = 1,
  kPsramRequired = 2,
  kDmaSram = 3,
};

struct AllocRequest {
  std::size_t bytes = 0;
  std::size_t alignment = alignof(std::max_align_t);
  MemoryDomain domain = MemoryDomain::kDefault;

  constexpr bool Valid() const {
    return bytes > 0 && alignment > 0 && (alignment & (alignment - 1)) == 0;
  }
};

constexpr bool CheckedAddSize(std::size_t a, std::size_t b, std::size_t& out) {
  if (a > std::numeric_limits<std::size_t>::max() - b) {
    return false;
  }
  out = a + b;
  return true;
}

constexpr bool CheckedMulSize(std::size_t a, std::size_t b, std::size_t& out) {
  if (a != 0 && b > std::numeric_limits<std::size_t>::max() / a) {
    return false;
  }
  out = a * b;
  return true;
}

class IAllocator {
 public:
  virtual ~IAllocator() = default;
  virtual void* Allocate(const AllocRequest& request) = 0;
  virtual void Deallocate(void* ptr, const AllocRequest& request) = 0;
};

}
```

* **`StdHeapAllocator`（`include/mooncake_ui/render/std_allocator.h`）**：
  * 仅支持 `MemoryDomain::kDefault` 与 `MemoryDomain::kPsramPreferred`（请求 `kPsramRequired` 或 `kDmaSram` 时返回 `nullptr`，因为普通 `std::malloc` 无法兑现硬件域保证！）。
  * 按 `request.alignment` 返回严格对齐指针（内部带防溢出 header 保存原始基址，`Deallocate` 精确还原释放），不编入 `libmcui_render.a`。

### 3.2 `FrameArena`（`include/mooncake_ui/render/frame_arena.h`）

```cpp
class FrameArena {
 public:
  FrameArena() = default;
  FrameArena(void* buffer, std::size_t capacity_bytes);
  ~FrameArena();

  FrameArena(const FrameArena&) = delete;
  FrameArena& operator=(const FrameArena&) = delete;
  FrameArena(FrameArena&& other) noexcept;
  FrameArena& operator=(FrameArena&& other) noexcept;

  RenderStatus Init(IAllocator& allocator, std::size_t capacity_bytes,
                    std::size_t alignment = alignof(std::max_align_t),
                    MemoryDomain domain = MemoryDomain::kDefault);
  void Release();

  bool Valid() const;
  std::size_t CapacityBytes() const;
  std::size_t UsedBytes() const;
  std::size_t RemainingBytes() const;
  std::size_t PeakBytes() const;

  std::size_t Checkpoint() const;
  void Rollback(std::size_t checkpoint);
  void Reset();

  void* AllocRaw(std::size_t bytes, std::size_t alignment = alignof(std::max_align_t));

  template <typename T>
  T* Alloc(std::size_t count = 1) {
    static_assert(std::is_trivially_destructible_v<T>);
    std::size_t bytes = 0;
    if (count == 0 || !CheckedMulSize(count, sizeof(T), bytes)) {
      return nullptr;
    }
    void* raw = AllocRaw(bytes, alignof(T));
    return raw == nullptr ? nullptr : ::new (raw) T[count]();
  }

  void* CopyBytes(const void* src, std::size_t bytes, std::size_t alignment = alignof(std::max_align_t));
  const char* CopyString(const char* str, std::size_t len);
};
```

* **不变量**：
  * `AllocRaw` 永不调用 `IAllocator::Allocate`（仅在单块固定缓冲内线性前进）；
  * `CopyBytes(src, bytes, alignment)`：`src == nullptr || bytes == 0` 或 `AllocRaw(bytes, alignment)` 失败（非法对齐或空间不足）时返回 `nullptr` 且游标 `used_` 保持原位不变；成功时拷贝 `bytes` 字节并返回对齐指针。
  * `CopyString(str, len)`：`len > 0 && str == nullptr` 或空间不足（需 `len + 1` 字节存放空终止符）时返回 `nullptr` 且游标 `used_` 保持原位不变；`len == 0` 时分配 1 字节空串并返回指向该空串的指针。
  * `Reset()` 仅重置游标 `used_ = 0`（保留 `peak_` 统计），必须由调用方在最后一次屏幕或离屏回放完成后显式调用；
  * `Rollback(mark)` 仅当 `mark <= used_` 时回退游标，用于原子录制失败回滚；
  * `Init(...)` 对已拥有缓冲的 `FrameArena` 重新初始化时，先申请新块成功后再释放旧块（失败保持旧块有效不变）。

### 3.3 `OwnedSurface`（`include/mooncake_ui/render/owned_surface.h`）

```cpp
class OwnedSurface {
 public:
  OwnedSurface() = default;
  ~OwnedSurface();

  OwnedSurface(const OwnedSurface&) = delete;
  OwnedSurface& operator=(const OwnedSurface&) = delete;
  OwnedSurface(OwnedSurface&& other) noexcept;
  OwnedSurface& operator=(OwnedSurface&& other) noexcept;

  RenderStatus Create(IAllocator& allocator, int16_t width, int16_t height, PixelFormat format,
                      MemoryDomain domain = MemoryDomain::kPsramPreferred,
                      int32_t row_align_bytes = 0);
  void Destroy();

  bool Valid() const;
  Surface MutableSurface();
  SurfaceView View() const;
  uint32_t Version() const;
  void MarkDirty();

  RenderStatus RenderTo(IRasterizer& rasterizer, const DisplayList& list,
                        Color clear_color = Color::FromHex(0, 0), bool clear = true,
                        const IMaskSpanProvider* mask = nullptr);
};
```

* **不变量**：
  * `Create` 校验 `width > 0 && height > 0 && BytesPerPixel(format) > 0`，宽整数防溢出计算对齐行步长 `stride_bytes` 与总字节数；先申请新块，成功后替换并释放旧块，失败则旧画布与版本号保持原样返回 `RenderStatus::kScratchExhausted`（参数非法返回 `kInvalidConfig`）。
  * 新建成功初始 `version_ = 1`；`MarkDirty()` 递增 `version_`（回绕到 0 时跳至 1，确保有效版本始终非 0）；`RenderTo` 仅在 `RenderToSurface` 返回 `kOk` 时调用 `MarkDirty()`。

### 3.4 `DrawIdGen` / `DrawIdScopeGuard`（`include/mooncake_ui/render/draw_id.h`）

```cpp
class DrawIdGen {
 public:
  static constexpr std::size_t kMaxScopeDepth = 8;

  void Reset();
  bool PushScope(uint32_t scope_key);
  bool PushScope(const char* scope_name);
  bool PopScope();
  std::size_t Depth() const;

  uint32_t Id(uint32_t item_key, uint32_t part_key = 0) const;
  uint32_t Id(const char* item_name, uint32_t part_key = 0) const;
};

class DrawIdScopeGuard {
 public:
  DrawIdScopeGuard(DrawIdGen& gen, uint32_t scope_key);
  DrawIdScopeGuard(DrawIdGen& gen, const char* scope_name);
  ~DrawIdScopeGuard();

  DrawIdScopeGuard(const DrawIdScopeGuard&) = delete;
  DrawIdScopeGuard& operator=(const DrawIdScopeGuard&) = delete;
  bool Active() const;
};
```

* 使用纯 32-bit FNV-1a 哈希链组合当前作用域栈哈希、`item_key` 与 `part_key`（若计算结果为 `0` 则映射为 `1`），与插入顺序无关、不依赖 L2。

### 3.5 `BlitSubSurface`、`BlitNineSlice` 与 `EdgeMode::kClamp`

```cpp
// types.h
enum class EdgeMode : uint8_t {
  kTransparent = 0,
  kClamp = 1,
};

struct NineSliceInsets {
  int16_t left = 0;
  int16_t top = 0;
  int16_t right = 0;
  int16_t bottom = 0;
};

// canvas.h
bool BlitSubSurface(uint32_t id, const SurfaceView& src, const Rect& src_rect, Point dst,
                    uint32_t content_version = 0, BlendMode blend = BlendMode::kSrcOver,
                    bool dither = false, const Rect& dirty_hint = {});

bool BlitNineSlice(uint32_t id_base, const SurfaceView& src, const Rect& src_rect,
                   const NineSliceInsets& insets, const Rect& dst_rect,
                   SampleMode sample = SampleMode::kBilinear, uint32_t content_version = 0,
                   BlendMode blend = BlendMode::kSrcOver, uint8_t opacity = 255,
                   bool dither = false);
```

* **`BlitTransform` 扩展**：在末尾增加默认参数 `EdgeMode edge_mode = EdgeMode::kTransparent`（不影响任何旧调用）。
* **`EdgeMode::kClamp` 采样语义**：
  * 设备像素中心 `(dx + 0.5, dy + 0.5)` 经逆矩阵映射到源坐标 `(sx, sy)` 后，计算 `u = std::clamp(sx - 0.5f, 0.0f, float(src.width - 1))`、`v = std::clamp(sy - 0.5f, 0.0f, float(src.height - 1))`，在 `[0, src.width - 1] × [0, src.height - 1]` 内做双线性插值（绝不采样界外透明像素），且包围盒不外扩半像素足迹。
* **`BlitNineSlice` 精确规则**：
  * **校验**：`src.Valid()`、`!src_rect.Empty()`、`Rect{0, 0, src.width, src.height}.Contains(src_rect)`、`insets.{left,top,right,bottom} >= 0`、`insets.left + insets.right <= src_rect.width`、`insets.top + insets.bottom <= src_rect.height`、`!dst_rect.Empty()`、`id_base <= std::numeric_limits<uint32_t>::max() - 8`。
  * **目标小于两侧 insets 之和的唯一折算规则**：
    * 若 `dst_rect.width < insets.left + insets.right`：`dl = (int32_t{dst_rect.width} * insets.left) / (insets.left + insets.right)`，`dr = dst_rect.width - dl`，`dc_w = 0`；否则 `dl = insets.left`，`dr = insets.right`，`dc_w = dst_rect.width - dl - dr`。
    * 垂直方向 `dt`、`db`、`dc_h` 同理。
  * **3×3 网格、变换语义、可见性与零透明度**：沿用当前 `Canvas::Transform()` 变换栈语义。按行主序 `cell = row * 3 + col`（`0..8`），对所有几何非空格（`cell_src` 与 `cell_dst` 均非空）**先执行原子预检**：① 全部几何非空格的合成矩阵 `Matrix2D::Multiply(transform_, cell_local)` 均有限且可逆（任一不可逆则整组返回 `false`、零写入）；② 若 `opacity == 0`（`BlitNineSlice` 自身契约，不改变 `BlitTransform` 既有行为），在通过参数与矩阵校验后直接返回 `true` 且不写入命令；③ 仅当某格设备空间 `bounds.Intersect(Clip())` 非空时视为**可见格**（与回放期 `CommandClip` 使用完全一致的 `SetClip()` 后有效裁剪区），仅可见格参与后续追加、槽位计数（`visible_count <= list_.Capacity() - list_.Count()`）及重复 ID 检查（各格 ID 始终保持稳定 `id_base + cell`）。全部预检通过后再一次性追加全部可见格。

---

## 4. 边界条件与错误处理

* **`Compositor` 历史表溢出**：`prev_cmd_storage != nullptr && curr.Count() > config_.prev_cmd_capacity` 时在 `BeginFrame`/`Present` 前返回 `RenderStatus::kScratchExhausted` 且保留待刷新脏区（`prev_cmd_storage == nullptr` 仍允许无历史全帧模式）。
* **`IAllocator` 非法对齐与溢出**：非 2 的幂对齐、`bytes == 0`、`CheckedMulSize`/`CheckedAddSize` 溢出均直接返回失败，不触发未定义行为。
* **`StdHeapAllocator` 硬件域拒绝**：请求 `kDmaSram` 或 `kPsramRequired` 返回 `nullptr`，防止普通堆伪装 DMA/PSRAM 内存。
* **多消费者回放**：同一 `DisplayList` + `FrameArena` 连续传给两个 `Compositor`（如直写 + `320×16` 双条带）回放，两者结果逐字节一致，直至调用方显式 `arena.Reset()`。
* **九宫格与半透明接缝**：半透明 `kArgb8888` 九宫格在 `kBilinear` 拉伸与缩小至小于 insets 之和时，相邻格像素归属唯一，零暗线、零重叠双混。

---

## 5. 可执行验收标准（Acceptance Criteria）

### 5.1 构建、单测与零堆验证
1. Headless 默认配置（ALL OFF）：零警告构建，`ctest --preset headless` 全绿（**12/12**，含新增 `test_ergonomics` 与更新后的 `test_compositor`），既有 3 个示例输出与 v1.0 `68749a0` 逐字节一致。
2. Headless ALL ON（全部 6 个可选模块开启）：零警告构建，`ctest` 全绿（**16/16**），ASan/UBSan 全绿（**16/16**），WASM（OFF 与 ON）零警告构建。
3. **核心归档零隐式堆**：`nm -u` 检查 `libmcui_render.a`、`libmcui_core.a`、`libmcui_kit.a`（OFF 与 ALL ON），确认**零 `malloc`/`calloc`/`realloc`/`free`/`operator new` 符号**（`StdHeapAllocator` 仅在显式包含 `std_allocator.h` 的目标中出现）。
4. ESP-IDF 5.4 `esp32` 无 PSRAM（ALL OFF 与 ALL ON）零警告构建，并在 `[HANDOFF]` 报告增量。

### 5.2 `test_ergonomics` 必测项
1. **`CountingAllocator` 与故障注入**：验证 `OwnedSurface` / `FrameArena` 创建与销毁分配/释放精确配对（0 泄漏）；逐个注入第 N 次分配失败，验证旧对象完好、无泄漏且可重试；验证整帧录制 + `PrepareFrame` + `RenderFrame` 期间分配次数严格为 **0**。
2. **`StdHeapAllocator`**：验证多种对齐（16 / 32 / 64 B）指针满足对齐要求、正确释放，且 `kDmaSram` / `kPsramRequired` 返回 `nullptr`。
3. **`FrameArena`**：验证外部静态缓冲与 `IAllocator` 两种模式、`Alloc<T>` 对齐、`CopyString` 终止符、`Checkpoint`/`Rollback`、`PeakBytes`、溢出返回 `nullptr` 及多消费者连续回放。
4. **`OwnedSurface`**：验证 `Create`/`Destroy`/移动语义、只读 `View()` 不递增版本、`RenderTo` 成功递增版本、失败（别名或 scratch 耗尽）不递增版本、`MarkDirty()` 显式递增及重建失败保留旧画布。
5. **`DrawIdGen` & `DisplayList::TryPush`**：验证同项稳定 ID、插入无关项不影响既有 ID、`PushStatus::kFull` 与 `kDuplicateId` 精确区分。
6. **`BlitSubSurface` & `BlitNineSlice`**：验证越界拒绝、ID 回绕拒绝、奇异变换拒绝、`SetClip()` 将部分格完全裁掉时不占槽位且不参与重复 ID 检查、槽位不足与重复 ID 时原子零写入、目标小于 insets 之和的比例折算、半透明 `kArgb8888` 九宫格 `kBilinear` 拉伸无暗线/无重叠双混，以及**独立整帧全量参考图 vs 局部直写 vs `320×16` 双条带**逐字节一致。
7. **`l1_nineslice_demo`**：运行并输出 4 帧（含动态缩放九宫格与第 4 帧 `kIdle`），校验直写与双条带及全帧参考一致，并用 `$impeccable` 复核截图。

### 5.3 代码规范红线
* 遵守新版 `AGENTS.md` §3.1（无废话注释、TODO、废弃代码；仅允许极少量可验证不变量说明）与单向依赖 `kit -> core -> render -> HAL`。
* `git diff --check` 通过。

---

## 6. 变更日志（Changelog）

* **2026-11-22 (Accepted)**：通过 Architect 独立验收（Headless OFF 12/12、ALL ON 16/16、ASan/UBSan 16/16、WASM、ESP-IDF esp32 无 PSRAM 与核心静态库零堆复核全绿，归档至 `docs/specs/archive/`）。
* **2026-11-22 (Rev 4)**：采纳 `[SPEC_BLOCKER]` 方案 1：将 §3.5 九宫格可见格判定式由 `bounds.Intersect(ClipBounds())` 修正为 `bounds.Intersect(Clip())`（与回放裁剪区完全一致），并在 §5.2 补齐 `SetClip()` 完全裁掉单格的验收用例。
* **2026-11-22 (Rev 3)**：采纳两项 `[SPEC_BLOCKER]` 方案 1：在 §3.5 明确 `opacity == 0` 跳过录制为 `BlitNineSlice` 自身契约（保持 `BlitTransform` 既有行为不变），并明确仅设备空间 `bounds ∩ clip` 非空的可见格参与追加、槽位计数与重复 ID 检查（全部几何非空格仍先做矩阵可逆性预检）。
* **2026-11-22 (Rev 2)**：采纳两项 `[SPEC_BLOCKER]` 方案 1：在 §3.2 补齐 `FrameArena::CopyBytes` 精确签名与失败游标不变契约（同步明确 `CopyString` 空串与失败边界）；在 §3.5 明确 `BlitNineSlice` 沿用 `Canvas::Transform()` 并将全部非空格合成矩阵可逆性纳入原子预检。
* **2026-11-22 (Rev 1)**：初版冻结为 `Ready`，落实 `docs/L1_ENHANCEMENT_PROPOSAL.md`（Rev 4）Spec 17 全部契约与 Astra 评审 P0/P1 要求。
