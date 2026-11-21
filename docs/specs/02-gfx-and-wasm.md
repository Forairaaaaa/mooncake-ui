# Spec 02: GFX 生态后端、烘焙位图字体与可扩展 WASM 仿真工作台

* **Spec 编号**：`02-gfx-and-wasm`
* **状态**：`Accepted`
* **目标阶段**：Phase 2
* **依赖的已验收 Spec**：`01-l1-render-core`（`Accepted`）
* **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/ARCHITECTURE.md`、`docs/specs/01-l1-render-core.md`
* **编码约束提醒**：Google C++20（`-fno-exceptions -fno-rtti`）、`snake_case.h/.cc`、**非 `examples/` 严禁写任何注释**、L1 热路径零动态堆分配、严禁引入 GPL/LGPL/AGPL 依赖。

## 1. 范围与非目标

### 本阶段必须交付
1. **烘焙位图字体支持（`mcui::render` 扩展）**：
   * 新增 `include/mooncake_ui/render/font.h` 与 `src/render/font.cc`，支持 1-bit 与 4-bit 抗锯齿灰度烘焙字体（`BitmapFont` / `Glyph`），二分查找零堆分配。
   * 扩展 `DrawCmd::payload.text`、`Canvas::Text` 与 `SoftwareRasterizer`，在 100% 兼容 Phase 1 内置 5×7 字体的同时支持自定义 `BitmapFont`（4-bit 灰度抗锯齿混合 + UTF-8 码点解码）。
   * 提供无第三方依赖的演示/测试烘焙字体数据与最小 Python 烘焙脚本 `tools/asset_baker/bake_font.py`（仅依赖 Python 标准库，可从 BDF/简单位图描述生成 C++ 头文件）。
2. **通用 GFX 生态后端（`backends/m5gfx/`）**：
   * 新增头文件模板适配器 `backends/m5gfx/m5gfx_backend.h`，基于 C++20 Concepts 适配任意 `M5GFX` / `LovyanGFX`（`lgfx::LGFX_Device`）显示实例，无需在 `mooncake-ui` 仓库内硬依赖 ESP-IDF 或 M5GFX 源码。
   * 自动在 `BeginFrame`/`EndFrame` 中配对 `startWrite()`/`endWrite()`，按需走 `pushImageDMA()`/`waitDMA()` 或 `pushImage()`，并兼容带 `stride_px > width` 的子区域表面推送。
3. **可扩展 WASM 仿真工作台（`backends/wasm/` + 项目内 Emscripten）**：
   * 新增 `backends/wasm/wasm_backend.h/.cc`：实现 `WasmBackend`（将 RGB565 脏区实时同步至 RGBA8888 线性内存供 Canvas 零拷贝读取）与固定容量双向外设 RPC 总线 `ChannelBus`（零堆分配，供应用工程自由扩展虚拟按键、IMU、电量、LED 等外设）。
   * C++ 侧 `WasmBackend` 与 `ChannelBus` 必须在原生 `headless` 预设下可直接编译并跑单元测试；在 `__EMSCRIPTEN__` 下额外导出标准 C ABI 供前端调用。
   * 新增零打包依赖的原生 ESM Web Component：`backends/wasm/web/mcui-screen.js` 与 `backends/wasm/web/mcui-devtools.js`（支持脏区红框开关、FPS/脏像素占比面板、截图导出、`<slot name="controls">` 应用自定义调试控件插槽、以及 `window.__mcui` 自动化接口）。
   * 新增项目内 Emscripten 安装脚本 `tools/setup_emsdk.sh`（严格安装到 `.tools/emsdk/`，不污染全局环境）并在 `CMakePresets.json` 中补充 `wasm` 预设。
   * 新增交互式示例 `examples/l1_wasm_dial/`（`main.cc` + `index.html`，允许简洁引导注释），演示下游应用如何给 `<mcui-screen>` 套上自定义表壳、挂载实体按钮与滑块，并通过外设通道驱动 L1 渲染。
4. **单元测试扩展（`tests/unit/`）**：
   * 新增 `test_font.cc`、`test_m5gfx_backend.cc`、`test_wasm_backend.cc` 并接入 `ctest --preset headless`。

### 本阶段明确不做（Non-Goals）
* 不在本 Spec 引入 `PlutoSVG`、`ThorVG` 或 `Clay`（矢量缓存适配器与 L2 骨架留待后续独立 Spec，保持单次交付聚焦且零第三方构建耦合）。
* 不在仓库内添加任何具体芯片/板卡的 `esp_lcd` QSPI/SPI/TE 驱动代码（此类硬件特化后端归属下游应用工程）。
* 不引入 npm、Webpack、Vite 或任何前端构建工具链（`backends/wasm/web/` 必须为浏览器直接加载的纯原生 ESM）。

## 2. 目录与文件清单

```text
mooncake-ui/
├── CMakeLists.txt                       (更新: 新增 font.cc, wasm 目标与新增单测)
├── CMakePresets.json                    (更新: 增加 wasm 预设指向 .tools/emsdk/)
├── include/mooncake_ui/render/
│   ├── font.h                           (新增)
│   ├── draw_cmd.h                       (更新: text payload 增加 const BitmapFont* font)
│   └── canvas.h                         (更新: 增加 BitmapFont 版 Text 重载)
├── src/render/
│   ├── font.cc                          (新增)
│   ├── display_list.cc                  (更新: DrawCmdContentEquals 比较 font 指针)
│   ├── canvas.cc                        (更新: BitmapFont 文本测量与提交)
│   └── software_rasterizer.cc           (更新: 支持 1-bit / 4-bit BitmapFont 渲染)
├── backends/
│   ├── m5gfx/
│   │   └── m5gfx_backend.h              (新增: 头文件模板适配器)
│   └── wasm/
│       ├── wasm_backend.h               (新增)
│       ├── wasm_backend.cc              (新增)
│       └── web/
│           ├── mcui-screen.js           (新增)
│           └── mcui-devtools.js         (新增)
├── tools/
│   ├── setup_emsdk.sh                   (新增)
│   └── asset_baker/
│       └── bake_font.py                 (新增)
├── examples/
│   └── l1_wasm_dial/
│       ├── main.cc                      (新增)
│       └── index.html                   (新增)
└── tests/unit/
    ├── test_font.cc                     (新增)
    ├── test_m5gfx_backend.cc            (新增)
    └── test_wasm_backend.cc             (新增)
```

## 3. 冻结的公开 API 与核心不变量

### 3.1 `include/mooncake_ui/render/font.h`（命名空间 `mcui::render`）

```cpp
enum class FontBpp : uint8_t {
  k1Bit = 1,
  k4Bit = 4,
};

struct Glyph {
  uint32_t codepoint = 0;
  uint8_t width = 0;
  uint8_t height = 0;
  int8_t x_offset = 0;
  int8_t y_offset = 0;
  uint8_t x_advance = 0;
  uint32_t bitmap_offset = 0;
};

struct BitmapFont {
  uint8_t line_height = 0;
  uint8_t baseline = 0;
  FontBpp bpp = FontBpp::k4Bit;
  const Glyph* glyphs = nullptr;
  uint16_t glyph_count = 0;
  const uint8_t* bitmap_data = nullptr;
  std::size_t bitmap_size = 0;

  const Glyph* FindGlyph(uint32_t codepoint) const;
  Size MeasureText(const char* utf8, std::size_t max_bytes) const;
};

uint32_t DecodeUtf8Next(const char* str, std::size_t len, std::size_t& cursor);
```

* **不变量**：
  * `glyphs` 按 `codepoint` 严格升序排列，`FindGlyph` 使用二分查找（零堆分配），未找到返回 `nullptr`。
  * `bitmap_data` 行紧致存储：
    * `k1Bit`：每行 `ceil(width / 8)` 字节，高位（bit 7）对应最左像素。
    * `k4Bit`：每行 `ceil(width / 2)` 字节，高 4 位（`byte >> 4`）对应偶数 `x` 像素，低 4 位（`byte & 0x0f`）对应奇数 `x` 像素；覆盖度 `cov = (nibble * 255 + 7) / 15`，最终像素 Alpha 为 `(cov * color.a + 127) / 255`。
  * `DecodeUtf8Next` 遇到非法 UTF-8 字节时前移 1 字节并返回 `0x3F`（`'?'`），严禁死循环或越界读。
  * `DrawCmd::payload.text` 增加成员 `const BitmapFont* font;`（默认 `nullptr`）。`DrawCmd` 保持 `std::is_trivially_copyable_v<DrawCmd>`。
  * **坐标与基线公式（光栅化、`Canvas` 与烘焙脚本三处统一）**：
    * `origin = {x, y}` 为文本行框左上角，基线纵坐标为 `baseline_y = origin.y + font.baseline`。
    * 初始笔位置 `pen_x = origin.x`。每渲染一个字形 `g`，其位图左上角屏幕坐标为 `gx = pen_x + g.x_offset`、`gy = baseline_y + g.y_offset`（`y_offset` 为相对基线的有符号偏移，常见上伸字形为负值、下伸字形为正值），随后 `pen_x += g.x_advance`。
    * `MeasureText(utf8, max_bytes)` 返回排版逻辑尺寸 `{total_advance, font.line_height}`（空串或无效字体返回 `{0, 0}`）。
  * `Canvas` 保留 Phase 1 的 `Text(..., uint8_t scale, ...)` 重载不变，新增重载：
    ```cpp
    bool Text(uint32_t id,
              Point origin,
              const char* str,
              const BitmapFont& font,
              Color color,
              const Rect& dirty_hint = {});
    ```
    该重载将 `scale` 设为 `1`、`font` 设为 `&font`，并**使用上述同一套字形放置公式计算所有实际绘制字形 `[gx, gx + g.width) × [gy, gy + g.height)` 的紧致并集作为 `bounds`**（正确覆盖负 `x_offset`、超出 `x_advance` 或超出 `line_height` 的字形像素）。
  * 当 `cmd.payload.text.font != nullptr` 时，未命中的字形依次回退查找 `'?'`，仍未命中则跳过该字符。

### 3.2 `backends/m5gfx/m5gfx_backend.h`（命名空间 `mcui::backend`）

```cpp
struct M5GfxBackendConfig {
  uint8_t align_x = 1;
  uint8_t align_y = 1;
  bool use_dma = true;
  bool byte_swap_565 = true;
  const mcui::render::IMaskSpanProvider* mask = nullptr;
};

template <typename Device>
concept LgfxDisplayLike = requires(Device& d,
                                   int32_t x,
                                   int32_t y,
                                   int32_t w,
                                   int32_t h,
                                   const uint16_t* data) {
  { d.width() } -> std::convertible_to<int32_t>;
  { d.height() } -> std::convertible_to<int32_t>;
  d.startWrite();
  d.endWrite();
  d.pushImage(x, y, w, h, data);
};

template <typename Device>
concept LgfxDmaCapable = requires(Device& d,
                                  int32_t x,
                                  int32_t y,
                                  int32_t w,
                                  int32_t h,
                                  const uint16_t* data) {
  d.pushImageDMA(x, y, w, h, data);
  d.waitDMA();
};

template <LgfxDisplayLike Device>
class M5GfxBackend : public mcui::render::IDisplayBackend {
 public:
  M5GfxBackend(Device& device, M5GfxBackendConfig config = {});

  mcui::render::DisplayCaps Caps() const override;
  void BeginFrame(const mcui::render::Rect& union_dirty) override;
  void Present(const mcui::render::Rect& area,
               const mcui::render::Surface& src) override;
  void EndFrame() override;
};
```

* **不变量**：
  * `Caps()` 返回 `{device.width(), device.height(), align_x, align_y, byte_swap_565 ? kRgb565Swapped : kRgb565, mask}`。
  * `BeginFrame` 调用 `device_.startWrite()` 并复位 `dma_in_flight_ = false`。
  * `Present(area, src)`：
    * 若 `!src.Valid() || area.Empty()` 直接返回。
    * 先裁剪有效区域 `w = min(area.width, src.width)`、`h = min(area.height, src.height)`，若 `w <= 0 || h <= 0` 直接返回（按裁剪后的 `w` 判断步幅，与 `HeadlessBackend` 行为一致）。
    * 若此前 `dma_in_flight_` 已为 `true` 且 `LgfxDmaCapable<Device>`，在发起下一次传输前先调用 `device_.waitDMA()` 并复位 `dma_in_flight_ = false`，防止连续传输冲突。
    * 当 `src.stride_px == w` 且 `config_.use_dma` 且 `LgfxDmaCapable<Device>` 满足时，调用 `device_.pushImageDMA(area.x, area.y, w, h, src.pixels)` 并置 `dma_in_flight_ = true`。
    * 当 `src.stride_px == w` 但无 DMA 时，调用 `device_.pushImage(area.x, area.y, w, h, src.pixels)`。
    * 当 `src.stride_px > w`（如 `kDirectBuffer` 传入的整帧子视图）时，逐行调用 `device_.pushImage(area.x, area.y + row, w, 1, src.RowPtr(row))`（严禁把带 stride 间隙的指针整块传给 `pushImage` 导致画面错位）。
  * **DMA 源缓冲生命周期约束**：启用 `use_dma = true` 时，调用方必须保证传给 `Present` 的源像素缓冲在 `EndFrame()` 返回前不被覆写（适用于 `kDirectBuffer` 整帧缓冲或单条带帧）；**在会于帧内复用同一条带缓冲的多块 `kPartialStrip` 模式下，调用方必须将 `use_dma` 设为 `false`**。
  * `EndFrame`：若 `dma_in_flight_` 且 `LgfxDmaCapable<Device>`，先调用 `device_.waitDMA()` 并复位 `dma_in_flight_ = false`，再调用 `device_.endWrite()`。

### 3.3 `backends/wasm/wasm_backend.h`（命名空间 `mcui::backend`）

```cpp
struct ChannelMessage {
  static constexpr std::size_t kMaxNameLen = 32;
  static constexpr std::size_t kMaxPayloadLen = 128;
  char name[kMaxNameLen]{};
  char payload[kMaxPayloadLen]{};
};

using ChannelHandler = void (*)(const char* payload, void* user_data);

class ChannelBus {
 public:
  static constexpr std::size_t kMaxHandlers = 16;
  static constexpr std::size_t kMaxOutboundQueue = 32;

  bool RegisterHandler(const char* name, ChannelHandler handler, void* user_data);
  bool DispatchInbound(const char* name, const char* payload) const;
  bool EmitOutbound(const char* name, const char* payload);
  bool PopOutbound(ChannelMessage& out);
  std::size_t OutboundCount() const;
};

class WasmBackend : public mcui::render::IDisplayBackend {
 public:
  explicit WasmBackend(mcui::render::DisplayCaps caps);

  mcui::render::DisplayCaps Caps() const override;
  void BeginFrame(const mcui::render::Rect& union_dirty) override;
  void Present(const mcui::render::Rect& area,
               const mcui::render::Surface& src) override;
  void EndFrame() override;

  const uint8_t* RgbaFramebuffer() const;
  std::size_t RgbaByteCount() const;
  std::size_t LastFrameDirtyRectCount() const;
  const mcui::render::Rect* LastFrameDirtyRects() const;
  std::string ExportStatsJson(const mcui::render::FrameStats& stats) const;

  ChannelBus& Channels();
  const ChannelBus& Channels() const;
};
```

* **不变量**：
  * `WasmBackend` 在 `Present` 时将 `src` 的 RGB565 / RGB565Swapped 像素按 `caps_.mask` 裁剪并实时转换为 RGBA8888（R, G, B, 255）写入内部连续数组，供浏览器 `Uint8ClampedArray` 零拷贝读取。
  * `ChannelBus` 全程零动态堆分配（固定数组实现）；`RegisterHandler` 拒绝空名/空回调/重复名/满容量返回 `false`；`EmitOutbound` 队列满返回 `false`；字符串超长安全截断并保证 `\0` 结尾。
  * `WasmBackend::ExportStatsJson` 的 JSON 字段与 `HeadlessBackend::ExportStatsJson` 完全一致（`width`、`height`、`cmd_count`、`dirty_rect_count`、`dirty_pixels`、`dirty_pixel_ratio`、`culled_cmds`、`full_frame`、`dirty_rects: [{x, y, width, height}]`）。
  * 在 `examples/l1_wasm_dial/main.cc` 中（仅 `#ifdef __EMSCRIPTEN__`），冻结导出以下标准 C ABI 供 JS 驱动：
    ```cpp
    extern "C" {
    int32_t mcui_sim_init(void);
    int32_t mcui_sim_step(uint32_t dt_ms);
    int32_t mcui_sim_width(void);
    int32_t mcui_sim_height(void);
    const uint8_t* mcui_sim_rgba_ptr(void);
    int32_t mcui_sim_rgba_len(void);
    const char* mcui_sim_stats_json(void);
    int32_t mcui_sim_send(const char* name, const char* payload);
    int32_t mcui_sim_poll_event(char* out_name,
                                int32_t name_cap,
                                char* out_payload,
                                int32_t payload_cap);
    }
    ```
    * **返回值与指针有效期**：
      * `mcui_sim_init()` 成功返回 `1`，失败返回 `0`；`mcui_sim_rgba_ptr()` 自 `init` 成功起有效至下次 `init` 或进程结束，内容随 `mcui_sim_step()` 原地更新。
      * `mcui_sim_step(dt_ms)` 返回本帧是否发生实际刷新（`dirty_rect_count > 0` 返回 `1`，无变化返回 `0`）；`mcui_sim_stats_json()` 返回以 `\0` 结尾的静态/实例内 UTF-8 缓冲指针，有效期持续到下一次 `mcui_sim_step()` 或 `mcui_sim_init()`。
      * `mcui_sim_send(name, payload)` 派发成功返回 `1`，失败返回 `0`。
      * `mcui_sim_poll_event(...)`：成功出队并写入以 `\0` 结尾的 `out_name`/`out_payload` 返回 `1`；队列为空返回 `0`；指针为空或任一容量不足（`< len + 1`）返回 `-1` 且**保留队首事件不出队**，以便调用方扩容重试。

### 3.4 `backends/wasm/web/` 前端契约（纯原生 ESM）

* **`mcui-screen.js`（`<mcui-screen>`）**：
  * 属性：`width`、`height`、`mask="rect|circle"`、`show-dirty`（布尔属性）。
  * 方法：`updateFrame(rgbaUint8ClampedArray, dirtyRects)`。
  * 事件：派发 `mcui-pointer`（`{ type: 'down'|'move'|'up', x, y }`，坐标已换算为逻辑屏幕像素）。
* **`mcui-devtools.js`（`<mcui-devtools>`）**：
  * 内置脏区红框切换、FPS / 脏像素占比 / 脏矩形数实时显示、一键 PNG 导出。
  * 提供 `<slot name="controls">` 供下游应用插入任意自定义硬件调试控件。
  * 在 `window.__mcui` 挂载 `{ getStats(), send(channel, payload), toggleDirty(bool), captureDataUrl() }`，便于浏览器 AI Agent 自动化交互与校验。

### 3.5 项目内 Emscripten 配置（`tools/setup_emsdk.sh` & `CMakePresets.json`）

* `tools/setup_emsdk.sh` 将 `emsdk` 克隆并激活至 `${REPO_ROOT}/.tools/emsdk`（不加 `--permanent`，不修改任何用户 shell 配置文件）。
* `CMakePresets.json` 新增 `wasm` 预设：
  * `toolchainFile`: `"${sourceDir}/.tools/emsdk/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake"`
  * `binaryDir`: `"${sourceDir}/build/wasm"`
  * `MCUI_BUILD_WASM=ON`、`MCUI_BUILD_HEADLESS=OFF`、`BUILD_TESTING=OFF`。

## 4. 边界条件与错误处理

* **无异常与 RTTI**：`mcui::render`、`backends/m5gfx` 与 `backends/wasm` 核心均在 `-Wall -Wextra -fno-exceptions -fno-rtti` 下编译。
* **`BitmapFont` 防御**：`glyphs == nullptr`、`glyph_count == 0`、`bitmap_data == nullptr` 或 `bitmap_offset` 越过 `bitmap_size` 时，光栅器必须安全跳过该字形，严禁越界读内存。
* **`M5GfxBackend` 防御**：`!src.Valid()` 或 `area.Empty()` 时安全忽略；裁剪 `w = min(area.width, src.width)`、`h = min(area.height, src.height)` 后按 `src.stride_px == w` 与 `src.stride_px > w` 分支推送，不因 `src.width < area.width` 误丢合法像素。
* **`WasmBackend` / `ChannelBus` 防御**：空指针 `name`/`payload` 返回 `false`；`caps.width <= 0 || caps.height <= 0` 时安全返回空缓冲，不崩溃。

## 5. 验收标准（Acceptance Criteria）

1. **编译与风格**：
   * `cmake --preset headless && cmake --build --preset headless --clean-first` 零警告通过。
   * 除 `examples/` 外，全部 C++/头文件（含 `backends/m5gfx/`、`backends/wasm/*.h/.cc`、`tests/unit/`）**0 条注释**。
   * `include/mooncake_ui/render/` 与 `src/render/` 依然 **0 动态堆分配**、**0 L2/L3 符号引用**、**0 外部库硬依赖**。
2. **单元测试全绿（`ctest --preset headless --output-on-failure`）**：
   * 原有 `test_dirty_tracker`、`test_compositor` 全部保持通过。
   * `test_font`：验证 `DecodeUtf8Next`（含非法字节兜底）、`FindGlyph` 二分查找、1-bit 与 4-bit 抗锯齿渲染像素精度、**带负 `x_offset` 及超出 `x_advance` / 基线字形的 `Canvas::Text` 精确包围盒覆盖**、越界 `bitmap_offset` 安全防御、以及与 Phase 1 默认 5×7 字体完全向后兼容。
   * `test_m5gfx_backend`：使用两个 Mock 设备（支持 DMA 与不支持 DMA）验证 `BeginFrame`/`EndFrame` 严格配对 `startWrite`/`endWrite`、`waitDMA` 仅在发起 DMA 后调用且连续传输前正确等待、连续缓冲走 DMA、**源面窄于目标区域（如 `area.width=8, src.width=src.stride_px=4`）安全裁剪推送**、带 stride 间隙的子视图自动按行 `pushImage` 且像素完全正确。
   * `test_wasm_backend`：验证 RGB565/RGB565Swapped → RGBA8888 转换与 `IMaskSpanProvider` 掩码裁剪、`ExportStatsJson` 格式与字段完整性、以及 `ChannelBus` 注册/派发/出站队列满/重复名拒绝/超长截断。
3. **脚本与示例核验**：
   * `python3 tools/asset_baker/bake_font.py --help` 正常退出（0 外部依赖）。
   * `examples/l1_wasm_dial/index.html` 与 `backends/wasm/web/*.js` 语法完整、无构建工具依赖；若本地已安装 `.tools/emsdk/`，则同时实测 `cmake --preset wasm && cmake --build --preset wasm` 生成 `.wasm`/`.js` 零警告通过。

## 6. 变更日志（Changelog）

* **2026-11-21（Accepted）**：架构侧完成 Phase 2 全项实测验收（`headless` 与项目内 `emsdk` `wasm` 预设双零警告编译、5/5 单元测试全绿、91 KB `l1_wasm_dial.wasm` 生成、非 `examples/` C++ 0 注释、L1 渲染层 0 堆分配），状态更新为 `Accepted`。
* **2026-11-21（Rev 2 — 裁决 4 项 `[SPEC_BLOCKER]`）**：
  1. 冻结 `BitmapFont` 坐标与基线公式（`gx = pen_x + x_offset`，`gy = origin.y + baseline + y_offset`）；明确 `MeasureText` 返回排版尺寸，`Canvas::Text` 使用同一字形放置公式计算实际绘制像素的紧致 `bounds`，并补充负偏移字形单测。
  2. 对齐 §3.2 与 §4：`M5GfxBackend::Present` 先裁剪 `w = min(area.width, src.width)` 再判定步幅，补充窄源面裁剪单测。
  3. 明确 `M5GfxBackend` 启用 `use_dma = true` 时的源缓冲生命周期约束（多块复用条带的 `kPartialStrip` 模式必须设 `use_dma = false`），并规定连续 DMA 传输前自动 `waitDMA()`。
  4. 冻结 WASM 导出 C ABI 完整签名、指针有效期、`mcui_sim_poll_event` 独立双缓冲参数及返回值规则（容量不足返回 `-1` 并保留队首事件），以及与 `HeadlessBackend` 一致的统计 JSON 字段。
* **2026-11-21（Rev 1）**：初版冻结 `BitmapFont`（1-bit/4-bit）、`M5GfxBackend`（C++20 Concepts）、`WasmBackend` + `ChannelBus`、纯原生 ESM Web Components 与项目内 `.tools/emsdk/` 预设，状态设为 `Ready`。
