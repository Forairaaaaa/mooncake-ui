# mooncake-ui 架构设计文档

> 面向单片机（MCU）的**三层渐进式 C++20 图形与 UI 库**（Progressive Layered Graphics & UI Library）。

## 1. 核心理念：MCU 优先、做“分层库”不做“全家桶框架”

传统嵌入式 GUI（如 LVGL）往往试图接管从底层刷新到应用状态管理的整套框架，在 MCU 场景下既带来沉重的对象树与内存开销，也让开发者和 AI Coding Agent 难以掌控和扩展。

`mooncake-ui` 坚持**做减法**——不为假想的“桌面/移动端多平台”引入 GPU 管线、多窗口或 CSS 级联等重型冗余，也不把特定硬件（如某款屏幕或表盘）写死进核心，而是把应用架构（裸状态机、Mooncake、MVVM 等）留给用户，UI 库本身按三层拆解：

* **每层独立可用**：高频仪表、简单界面只链接 L1 渲染器即可交付；需要交互、焦点与数据绑定时引入 L2 骨架；需要快速拼装多页通用 UI 时叠加 L3 控件库。
* **复用底层 GFX 生态，而非重复造轮子**：`mooncake-ui` 不替代 [LovyanGFX](https://github.com/lovyan03/LovyanGFX) / M5GFX 等底层 GFX 库的板级驱动生态位，而是作为它们之上的统一上层渲染器——默认借力底层 GFX 库的板级识别与屏幕驱动开箱即用，同时允许应用工程按需覆写高速 `Present` 通路（如异步 DMA + TE 同步）。
* **AI Coding 友好**：严格遵守 `AGENTS.md` 的 Spec-Driven 流程、Google C++20 风格与源码零注释规范（`examples/` 除外），每层职责单一、无隐式魔法，配合无头仿真闭环让 AI 改码可测、可看、可断言。
* **全链路宽松协议**：`mooncake-ui` 采用 **MIT License**，所有可选外部依赖限定在 MIT / Zlib / BSD / Apache-2.0，严禁引入 GPL / LGPL / AGPL。

## 2. 生态借鉴与三层架构总览

* **L1 借鉴**：[Slint MCU 软件渲染器](https://slint.dev/blog/porting-slint-to-microcontrollers)的双条带流水线、[LVGL v9](https://docs.espressif.com/projects/esp-iot-solution/en/latest/display/tools/esp_lvgl_adapter.html) 的 `Direct / Partial` 双模式与像素对齐（[LVGL Color Format](https://lvgl.io/docs/open/main-modules/display/color_format)）、[Clay](https://github.com/nicbarker/clay) 的静态 Arena 扁平指令流与帧间 Diff。
* **L2 借鉴**：[Headless Component](https://martinfowler.com/articles/headless-component.html) / [Radix Primitives](https://vercel.com/academy/shadcn-ui/what-are-radix-primitives) 的行为与外观分离、Dear ImGui 的作用域 ID 栈（`PushId`/`PopId`）、侵入式零堆分配响应式绑定。
* **L3 借鉴**：SwiftUI 的声明式组合与 shadcn/ui 的透明可换肤（`Theme` Token + 可替换 `StyleFn`）。

核心约束：**严格单向依赖（`mcui::kit` → `mcui::core` → `mcui::render` → `HAL / Backend`），下层绝不反向依赖上层，每层可独立编译与链接。**

```text
+-----------------------------------------------------------------------+
|  User Application Architecture (由用户决定: 裸状态机 / Mooncake / MVVM) |
+-------------------+---------------------------+-----------------------+
                    | 极致性能/自定义画面         | 定制交互/绑定          | 声明式拼页
                    v                           v                       v
+-----------------------------------------------------------------------+
|  L3  mcui::kit : 可组合 UI 库与声明式页面层 (SwiftUI 风格 / 可换肤)    |
|      - L2 Headless 行为 + L1 可替换 StyleFn + Theme Token             |
|      - 精简 MCU 控件集 + 原生降层逃生舱 CustomCanvas(...)             |
+-----------------------------------------------------------------------+
                                    | 依赖
                                    v
+-----------------------------------------------------------------------+
|  L2  mcui::core : Headless 控件骨架与响应式基础层 (零视觉样式)         |
|      - 编译期 WidgetId + PushId/PopId / HitTest & FocusManager        |
|      - 触摸 + 实体键 + 旋钮统一输入与 GestureRecognizer               |
|      - 侵入式零堆分配 Observable<T> & Binding<T>                      |
|      - StateStore (Spring/Tween/Scroll) + NeedsFrame 空闲休眠         |
|      - Headless Behaviors + 可选 Clay 布局 + 3 层语义栈与快照转场     |
+-----------------------------------------------------------------------+
                                    | 依赖
                                    v
+-----------------------------------------------------------------------+
|  L1  mcui::render : 统一上层 2D 合成渲染器 (无 UI 概念)                |
|      - 固定 Arena DisplayList + 帧间 Diff 自动脏区 / 手动 Invalidate  |
|      - 双模式调度: kDirectBuffer (整帧脏区) / kPartialStrip (双条带)  |
|      - 通用 IMaskSpanProvider (异形/圆屏裁剪) / 对齐 / 不透明遮挡剔除 |
|      - IRasterizer (内置/LovyanGFX) + 矢量缓存 (PlutoSVG) + 烘焙字体  |
+-----------------------------------------------------------------------+
                                    | BeginFrame / Present / EndFrame
                                    v
+-----------------------------------------------------------------------+
|  HAL / Backend : 可插拔显示、输入与双轨仿真后端                        |
|      - 通用生态后端: 复用 M5GFX / LovyanGFX 的板级与屏幕支持           |
|      - 特化高速后端: 由应用工程按需覆写 (如异步 QSPI DMA + TE 同步)   |
|      - 双轨仿真后端: Headless CLI (AI 闭环) + 可扩展 WASM 网页工作台   |
+-----------------------------------------------------------------------+
```

| 层级 | CMake Target | 独立可用场景 | 可选第三方依赖 | 协议 |
| :--- | :--- | :--- | :--- | :--- |
| **L1 渲染层** | `mcui::render` | 仪表盘、示波器、高频动效、极简页面 | [LovyanGFX](https://github.com/lovyan03/LovyanGFX)、[PlutoVG](https://github.com/sammycage/plutovg) / [PlutoSVG](https://github.com/sammycage/plutosvg)、可选 [ThorVG](https://github.com/thorvg/thorvg) | MIT / BSD-2-Clause |
| **L2 骨架层** | `mcui::core` | 自定义交互控件、对接用户自己的 MVVM / 状态机 | 可选 [Clay](https://github.com/nicbarker/clay)（静态 Arena Flexbox 布局） | Zlib / MIT |
| **L3 UI 层** | `mcui::kit` | 设置页、列表、弹窗、多页通用应用 | 无额外依赖（基于 L1 + L2 组合） | MIT |

## 3. 分层详细设计

### 3.1 L1：`mcui::render`（统一上层 2D 合成渲染器）

**硬约束：L1 彻底无 UI 概念**，不引用任何 `Widget`、事件或响应式类型，由 6 个正交模块构成：

1. **`types.h`（值类型与通用屏幕描述）**：
   * `Point`、`Size`、`Rect`、`Color`、`PixelFormat`（`kRgb565`、`kRgb565Swapped`、`kMono1` 等）。
   * `DisplayCaps`：`width`、`height`、`align_x`、`align_y`（兼容 2px 对齐 QSPI 屏与 8px 对齐单色屏），以及可选的通用行跨度掩码 **`IMaskSpanProvider`**（给定 `y` 返回可见 `[x_min, x_max]`，统一支持方屏、圆屏、胶囊屏与异形屏，方屏传 `nullptr` 零开销）。
2. **`draw_cmd.h` & `display_list.h`（静态 Arena 指令流）**：
   * 固定大小的值语义 `DrawCmd`（`id`、`z_layer`、`bounds`、`clip`、`opaque`、可选 `dirty_hint` + 图元载荷：`FillRect`、`RoundRect`、`Line`、`Arc`、`Text`、`Image`、`Vector`、`CustomBlit`）。
   * `DisplayList` 使用调用方提供的缓冲区或固定容量 Arena，热路径零 `malloc`。
3. **`dirty_tracker.h`（帧间 Diff + 手动旁路）**：
   * 自动模式按 `id` 对比前后两帧指令（`memcmp`）收集旧框 + 新框；支持 `dirty_hint` 避免大圆弧/长指针把整屏标脏；同时保留 `Invalidate(rect)` 手动局刷旁路。
   * 合并重叠/邻近脏区（上限如 8 个，面积超阈值自动退化单次全屏），按 `DisplayCaps` 对齐并用 `IMaskSpanProvider` 裁掉不可见死区。
4. **`surface.h` & `rasterizer.h`（非拥有像素视图 + 可替换光栅原语）**：
   * `Surface` 为外部像素缓冲的轻量视图（不拥有内存）。
   * `IRasterizer` 抽象 2D 光栅接口：默认可接入内置轻量软件光栅器（用于无依赖测试/仿真）或 [LovyanGFX](https://github.com/lovyan03/LovyanGFX)；静态 SVG/矢量图标通过 [PlutoVG](https://github.com/sammycage/plutovg) / [PlutoSVG](https://github.com/sammycage/plutosvg) 离屏光栅化进缓存 Sprite，帧循环仅做 `blit`；字体优先离线子集烘焙为强类型枚举（`FontId`）。
5. **`display_backend.h`（批量帧边界与像素推送契约）**：
   ```cpp
   namespace mcui::render {

   class IDisplayBackend {
    public:
     virtual ~IDisplayBackend() = default;
     virtual DisplayCaps Caps() const = 0;
     virtual void BeginFrame(const Rect& union_dirty) {}
     virtual void Present(const Rect& area, const Surface& src) = 0;
     virtual void EndFrame() {}
   };

   }  // namespace mcui::render
   ```
   * 将 `BeginFrame` / `EndFrame` 与多次 `Present` 分离，使特化后端只需每帧同步一次 TE 信号再连续 DMA 提交所有脏区，避免多脏区反复等 TE 掉帧。
   * 通用场景通过 `backends/m5gfx/` 直接复用 M5GFX / LovyanGFX 的全系列板级驱动；特化场景由应用工程覆写该接口。
6. **`compositor.h`（双渲染模式统一调度）**：
   * `RenderMode::kDirectBuffer`：整帧缓冲（如 PSRAM）+ 脏区局刷。
   * `RenderMode::kPartialStrip`：小内部 SRAM 双条带乒乓缓冲（无 PSRAM MCU 或高频全屏混合场景），渲染条带 N+1 与 DMA 发送条带 N 流水线并行。
   * Z-order 相交重画 + `opaque` 遮挡剔除。

### 3.2 L2：`mcui::core`（Headless 控件骨架与响应式基础层）

**硬约束：零固定视觉外观、不强制特定应用架构**，由 6 个正交模块构成：

1. **`id.h`（编译期 ID + 作用域栈）**：编译期 FNV-1a `WidgetId` + `PushId` / `PopId`，避免列表与复用组件 ID 冲突。
2. **`observable.h`（侵入式零堆分配响应式与通用绑定）**：`Observable<T>` 维护侵入式双向链表 `ObserverNode`（析构自动摘链、零 `malloc`）；配套 `Binding<T>` 统一桥接 `Observable<T>` 或普通指针/回调，兼容 MVVM、Mooncake 与裸结构体。
3. **`input.h` & `gesture.h`（全硬件输入统一抽象）**：原生覆盖 `PointerEvent`（触摸）、`KeyEvent`（实体键/组合键）、`EncoderEvent`（旋钮）；`GestureRecognizer` 输出 `Tap`、`LongPress(progress)`、`Drag`、`Swipe`、`EdgeSwipe`。
4. **`focus.h` & `hit_test.h`（触摸命中 + 无触屏焦点导航）**：扁平 `HitRect` 表支持指针命中，`FocusManager` 支持按键/旋钮焦点环导航，一套控件通吃触屏与无触屏 MCU。
5. **`state_store.h` & `animator.h`（瞬态 UI 状态槽与空闲休眠）**：固定容量 `StateStore` 按 `WidgetId` 托管 `Spring`、`Tween`、`ScrollPhysics`；提供 `NeedsFrame()` 判定，无输入/动画/数据变更时宿主直接休眠省电。
6. **`behaviors/` + `layout_clay.h` + `layer_stack.h`**：
   * Headless 行为原语：`Clickable`、`Toggleable`、`RangeControl`、`ScrollContainer`、`SelectableList`。
   * 可选 [Clay](https://github.com/nicbarker/clay) 静态 Arena Flexbox 适配器（支持布局缓存）。
   * 3 层语义栈（`kBase` / `kOverlay` / `kToast`）与可选帧快照转场辅助。

### 3.3 L3：`mcui::kit`（可组合 UI 库与声明式页面层）

1. **Theme Token + 可替换 `StyleFn`**：`Theme` 为纯值结构体（色板、字号、圆角、间距）；每个控件由 L2 Behavior + 默认 L1 `DrawFn` 组合而成，支持换 `Theme`、局部覆写 `DrawFn` 或派生独立风格 Kit（AMOLED 暗黑、工业仪表、1-bit 单色等）。
2. **无宏、强类型 C++20 声明式 API + 降层逃生舱**：
   ```cpp
   ui.VStack({.gap = 10, .padding = 16}, [&] {
     ui.Label({.text = "Volume", .role = TextRole::kTitle});
     ui.Slider({.id = Id("vol"), .value = Bind(vm.volume), .min = 0, .max = 100});
     ui.CustomCanvas({.id = Id("wave"), .height = 40}, [&](mcui::render::Canvas& c) {
       DrawWaveform(c, vm.samples);
     });
     ui.Button({.id = Id("ok"), .label = "Confirm", .hold_ms = 0})
       .OnClick([&] { vm.Apply(); });
   });
   ```
3. **精简 MCU 控件集**：布局（`VStack`、`HStack`、`ZStack`、`Spacer`、`ScrollView`、`Pager`）、展示（`Label`、`Icon`、`Image`、`ProgressBar`、`ProgressArc`、`Divider`）、交互（`Button`、`Switch`、`Slider`、`ListItem`、`Modal`）与逃生舱（`CustomCanvas`）。

## 4. 双轨仿真体系（Headless CLI + 可扩展 WASM 网页工作台）

放弃依赖重、对 AI 不透明的 SDL2 独立窗口；仿真层共用同一个极薄 `MemoryDisplayBackend`：

* **`backends/headless/`（零外部依赖，服务终端 AI 与 CI）**：本机编译器 0.5s 编译，支持交互脚本注入，输出真实像素 PNG（`stb_image_write`）、脏区标注 PNG 以及结构化 JSON 诊断报告（帧耗时、脏区占比、命中区/控件坐标），供 AI 直接程序化断言与视觉核对。
* **`backends/wasm/`（项目内隔离 Emscripten，服务人类交互调试与浏览器 Agent）**：通过 `tools/setup_emsdk.sh` 与 `CMakePresets.json` 将 `emsdk` 局部安装于 `.tools/emsdk/`（零全局污染）；前端提供零打包依赖的原生 Web Component（`<mcui-screen>` + `<mcui-devtools>`）和 `window.__mcui` 自动化接口。
* **应用工程自由派生外壳与调试控件**：仿真桥接层暴露通用双向外设 RPC 通道（`mcui_sim_send` / `mcui_sim_on`），下游应用工程用几十行 HTML/JS 即可自定义 SVG/CSS 硬件外壳、虚拟按键/LED 与专属调试滑块，无需改动库源码。

## 5. 仓库目录结构与 CMake 目标

同时支持 **ESP-IDF Component** 与 **PC 独立 CMake 工程**，遵循 Google C++ 文件命名（`snake_case.h` / `snake_case.cc`）：

```text
mooncake-ui/
├── CMakeLists.txt                # 导出 mcui::render / mcui::core / mcui::kit
├── CMakePresets.json             # headless / wasm (项目内 .tools/emsdk/) 预设
├── idf_component.yml             # ESP-IDF 组件清单
├── LICENSE                       # MIT License
├── AGENTS.md                     # 面向编码 Agent 的硬约束与验收规范
├── docs/
│   ├── ARCHITECTURE.md           # 本文档
│   └── specs/                    # Spec-Driven 模块规格文档
├── tools/
│   ├── asset_baker/              # 离线字体子集与图标烘焙脚本
│   └── setup_emsdk.sh            # 局部安装 Emscripten 到 .tools/emsdk/
├── include/mooncake_ui/
│   ├── render/                   # L1 公共头文件 (无 UI 概念)
│   │   ├── types.h
│   │   ├── surface.h
│   │   ├── draw_cmd.h
│   │   ├── display_list.h
│   │   ├── dirty_tracker.h
│   │   ├── rasterizer.h
│   │   ├── display_backend.h
│   │   ├── canvas.h
│   │   └── compositor.h
│   ├── core/                     # L2 公共头文件 (Headless 骨架与响应式)
│   │   ├── id.h
│   │   ├── observable.h
│   │   ├── input.h
│   │   ├── gesture.h
│   │   ├── focus.h
│   │   ├── state_store.h
│   │   ├── animator.h
│   │   ├── layer_stack.h
│   │   ├── layout_clay.h
│   │   └── behaviors/
│   └── kit/                      # L3 公共头文件 (可组合 UI Kit)
│       ├── theme.h
│       ├── builder.h
│       └── widgets/
├── src/
│   ├── render/
│   ├── core/
│   └── kit/
├── backends/
│   ├── m5gfx/                    # 通用生态后端: 复用 M5GFX / LovyanGFX 板级支持
│   ├── headless/                 # 零依赖命令行仿真: PNG + 脏区图 + JSON 诊断
│   └── wasm/                     # 可扩展 WASM 底座 + 零打包 Web Component
├── examples/                     # 允许简洁引导注释
└── tests/
    ├── unit/
    └── snapshots/
```

## 6. 分阶段 Spec-Driven 路线图

| 阶段 | 对应 Spec | 核心产出与验收标准 |
| :--- | :--- | :--- |
| **Phase 1：L1 渲染内核与无头闭环** | `docs/specs/01-l1-render-core.md` | `mcui::render` 核心（`DisplayList`、`DirtyTracker`、`IMaskSpanProvider`、`kDirectBuffer` / `kPartialStrip`、内置软件光栅器）+ `backends/headless/`（PNG/脏区图/JSON）+ 完整单元测试 |
| **Phase 2：GFX 生态对接与 WASM 工作台** | `docs/specs/02-gfx-and-wasm.md` | `backends/m5gfx/` 通用后端、`LovyanGFX` / `PlutoSVG` 适配器、离线字体烘焙脚本、项目内 Emscripten `backends/wasm/` 可扩展工作台与实机性能基准 |
| **Phase 3：L2 Headless 骨架与响应式** | `docs/specs/03-l2-core.md` | `WidgetId`、侵入式 `Observable<T>`、`GestureRecognizer`、`FocusManager`、`StateStore`（Spring/Scroll/Idle Sleep）、Headless `behaviors/` 与可选 Clay 布局 |
| **Phase 4：L3 声明式 UI Kit** | `docs/specs/04-l3-kit.md` | `Theme` + `StyleFn` + SwiftUI 风格 `PageBuilder` + 精简 MCU 控件集 + `CustomCanvas` 逃生舱与完整示例 |
