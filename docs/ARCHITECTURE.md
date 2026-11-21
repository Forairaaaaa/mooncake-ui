# mooncake-ui 架构设计文档

> 面向嵌入式 C++（ESP32 / MCU + PC 仿真）的**三层渐进式图形与 UI 库**（Progressive Layered Graphics & UI Library）。

## 1. 核心理念：做“分层库”，不做“全家桶框架”

传统嵌入式 GUI（如 LVGL）往往试图接管从底层刷新到应用状态管理的整套框架，结果在单片机场景下既带来了沉重的对象树与内存开销，又让开发者和 AI Coding Agent 难以掌控和定制。

`mooncake-ui` 的设计哲学恰恰相反——**把应用架构（裸状态机、Mooncake、MVVM 等）完全留给用户，UI 库本身按三层拆解，做到“每层独立可用、边界清晰、随时可降层扩展”**：

* **每层独立可用**：高频表盘或简单页面只用 L1 渲染器就能直接交付；需要交互、焦点与数据绑定时引入 L2 骨架；需要快速拼装多页面与通用控件时再叠加 L3 UI Kit。
* **AI Coding 友好**：每一层职责单一、无隐式全局魔法。AI 拿到需求后能清晰判断应该从哪一层切入，遇到现成控件满足不了的需求时，也能直接降一层组合扩展，而不是去魔改黑盒内部结构。
* **复用底层 GFX 生态，而非重复造轮子**：`mooncake-ui` 不替代 M5GFX / LovyanGFX 等底层 GFX 库的板级驱动生态位，而是作为它们之上的统一上层渲染器——默认直接借力底层 GFX 库的自动板级识别与海量屏幕支持开箱即用；同时保留针对单款硬件做底层特化优化（TE 同步、80 MHz QSPI 双缓冲异步 DMA、低功耗休眠）的自由度。
* **全链路宽松开源协议**：`mooncake-ui` 采用 **MIT License**，所有可选第三方依赖严格限定在 MIT / Zlib / BSD 类宽松协议，彻底规避 GPL 传染风险。

## 2. 三层渐进式架构总览

核心约束：**严格单向依赖（`L3 → L2 → L1 → HAL`），下层绝不反向依赖上层，每一层都可作为独立 CMake Target 单独编译与链接。**

```text
+-----------------------------------------------------------------------+
|  User Application Architecture (由用户决定: 裸状态机 / Mooncake / MVVM) |
+-------------------+---------------------------+-----------------------+
                    | 直接手绘/极致性能          | 定制交互/绑定          | 声明式拼页
                    v                           v                       v
+-----------------------------------------------------------------------+
|  L3  mcui-kit : 可组合 UI 库与声明式页面层 (SwiftUI 风格 / 可派生皮肤)  |
|      - Headless 行为 (L2) + 可插拔主题绘制 (L1)                        |
|      - Button / Slider / Switch / List / Carousel / Dialog / Arc      |
|      - 原生降层逃生舱: CustomCanvas(...) 随时回落 L1 直绘              |
+-----------------------------------------------------------------------+
                                    | 依赖
                                    v
+-----------------------------------------------------------------------+
|  L2  mcui-core : 控件骨架与响应式基础层 (无固定视觉外观)               |
|      - WidgetId / 轻量节点树 / 可选 Clay Flexbox 布局适配              |
|      - 统一输入与手势路由 (Tap / LongPress / Swipe / EdgeSwipe / Key)  |
|      - 零堆分配 Observable<T> 绑定 / Spring & 滚动状态槽 / 按需休眠     |
|      - 语义图层栈 (Base / Overlay / Toast) + 切页帧快照转场            |
+-----------------------------------------------------------------------+
                                    | 依赖
                                    v
+-----------------------------------------------------------------------+
|  L1  mcui-render : 统一上层 2D 合成渲染器 (驾驭底层 GFX + 脏区管线)    |
|      - DisplayList + 帧间 Diff 自动脏区 / 手动 invalidate 旁路         |
|      - 双渲染模式: PSRAM 整帧脏区 + 内部 SRAM 双缓冲条带流水线         |
|      - 圆屏有效跨度裁剪 (CircularSpan) / 硬件对齐 / Z-order 遮挡剔除   |
|      - 2D 原语 (LovyanGFX) + 矢量缓存 (PlutoSVG) + 离线烘焙字体/贴图   |
+-----------------------------------------------------------------------+
                                    | present(rect, rgb565, stride)
                                    v
+-----------------------------------------------------------------------+
|  HAL / Backend : 可插拔显示、输入与仿真后端                            |
|      - 通用生态后端: 直接复用 M5GFX / LovyanGFX 的 Board & Panel 驱动  |
|      - 特化高速后端: 按需覆写 present (由应用工程自行实现)             |
|      - 双轨仿真后端: Headless CLI (AI 闭环) + 可扩展 WASM 网页工作台   |
+-----------------------------------------------------------------------+
```

### 各层定位与依赖边界

| 层级 | CMake Target | 独立可用场景 | 可选第三方依赖 | 开源协议 |
| :--- | :--- | :--- | :--- | :--- |
| **L1 底层渲染器** | `mcui::render` | 表盘、秒表、示波器、物理动效、极简自定义页面 | [LovyanGFX](https://github.com/lovyan03/LovyanGFX)（2D 原语/贴图）、[PlutoVG](https://github.com/sammycage/plutovg) / [PlutoSVG](https://github.com/sammycage/plutosvg)（矢量与 SVG）、可选 [ThorVG](https://github.com/thorvg/thorvg) | MIT / BSD-2-Clause |
| **L2 控件骨架层** | `mcui::core` | 自定义交互控件、接用户自己的 MVVM/状态机 | 可选 [Clay](https://github.com/nicbarker/clay)（微秒级零堆分配 Flexbox 布局） | Zlib / MIT |
| **L3 组合 UI 层** | `mcui::kit` | 设置页、Launcher、弹窗、多页通用应用 | 无额外依赖（仅基于 L1 + L2 组合，可派生多套风格 Kit） | MIT |

## 3. 分层详细设计

### 3.1 L1：统一上层渲染器（`mcui-render`）

**铁律：L1 彻底无 UI 概念。** 头文件只暴露几何、颜色、画布、渲染指令、脏区、字体、图片与矢量缓存，绝不引入 `Widget`、事件或响应式类型。

1. **扁平指令流（DisplayList）与双模式脏区**：
   * 应用向当前帧提交值语义的 `DrawCmd`（`Rect`、`RoundRect`、`Line`、`Arc`、`Text`、`Image`、`Vector`），每条指令携带稳定 `id`、外接框 `bounds`、裁剪区 `clip` 和 `opaque` 不透明标记。
   * **自动脏区 Diff**：按 `id` 对比前后两帧指令（`memcmp`），自动收集变化项的旧框 + 新框，合并为紧凑脏区集合（超过屏幕面积阈值如 65% 时自动退化为单次全屏刷新），并按 `DisplayCaps` 做面板对齐（如 CO5300 偶数坐标对齐）。
   * **局部脏区提示与手动旁路**：针对大圆弧/旋转指针等外接框极大但实际改动极小的图元，支持 `dirty_override` 上报增量局部包围盒；同时保留手动 `invalidate(rect)` 直绘模式。
   * **Z-order 相交重画**：对每个最终脏矩形从底到顶重绘所有相交指令，遇到覆盖整个脏区的 `opaque` 图层自动截断下层绘制，正确处理半透明浮层叠加。
2. **双缓冲渲染模式（按场景切换）**：
   * **PSRAM 整帧缓冲 + 脏区 SRAM Bounce DMA**：适合秒表、时钟、设置等局部变化页，平时仅重绘脏区，总线开销最低。
   * **内部 SRAM 双缓冲条带模式（Strip Buffer，如 `466×40 ≈ 37 KB × 2`）**：适合全屏滚动或高频多图层 Alpha 混合动画页；所有像素读写与混合全在高速内部 SRAM 完成，画完一条立刻触发异步 QSPI DMA 发送，渲染与传输流水线并行，避开 PSRAM 读-改-写带宽瓶颈。
3. **圆屏有效跨度裁剪（Circular Span Table）**：
   * 针对圆形 AMOLED（如 466×466），预计算每行可见区间 `[x_min, x_max]`；脏区裁剪和条带渲染自动跳过圆外约 **21.5%** 的无效像素。
4. **动静分离的资源管线（字体 / 图片 / 矢量）**：
   * **离线资源烘焙（Asset Baker）**：构建期将字体子集（如超大号等宽数字 `0-9:.` + 常用 UI 字符）和静态图标烘焙为紧凑二进制表与强类型枚举（`FontId` / `IconId`），杜绝运行时 TTF 解析卡顿与路径出错。
   * **矢量离屏缓存**：静态 SVG 图标与渐变底盘通过 [PlutoVG](https://github.com/sammycage/plutovg) / [PlutoSVG](https://github.com/sammycage/plutosvg) 在加载或尺寸变更时离屏光栅化进 PSRAM Sprite 缓存，帧循环中只做 `blit`；动态圆弧与指针走 [LovyanGFX](https://github.com/lovyan03/LovyanGFX) 抗锯齿原语直绘。
5. **极薄显示后端契约（`IDisplayBackend`）**：
   ```cpp
   namespace mcui::render {

   struct DisplayCaps {
       uint16_t width;
       uint16_t height;
       uint8_t  align_x       = 1;     // 例如 CO5300 = 2
       uint8_t  align_y       = 1;     // 例如 CO5300 = 2
       bool     is_circular   = false; // 启用圆屏跨度裁剪
       bool     byte_swap_565 = true;
   };

   class IDisplayBackend {
   public:
       virtual ~IDisplayBackend() = default;
       virtual DisplayCaps caps() const = 0;
       virtual void wait_vsync() {}
       virtual void present(const Rect& area, const uint16_t* rgb565, int stride_px) = 0;
   };

   } // namespace mcui::render
   ```
   * **通用生态接入（默认）**：直接包装 M5GFX / LovyanGFX 的显示实例作为后端，零成本继承其全系列板级识别、屏幕初始化与总线驱动。
   * **针对性高速特化（按需）**：对帧率或无撕裂有极致要求的单款设备，只需覆写该板子的 `present()` / `wait_vsync()`（例如直调 `esp_lcd` QSPI 80 MHz 异步 DMA + 硬件 TE 中断同步），上层渲染与 UI 代码零改动。

### 3.2 L2：控件骨架与响应式基础层（`mcui-core`）

类似 HTML 的原生元素语义 + 绑定机制，**只管结构、交互、动画与状态通知，不强加任何视觉风格**。

1. **轻量节点、ID 与可选布局**：
   * 提供稳定的 `WidgetId`（编译期哈希）、命中测试（Hit-Testing）与焦点管理。
   * 布局系统支持按需接入 [Clay](https://github.com/nicbarker/clay)（Flexbox、换行、滚动容器），并缓存布局结果，仅在结构/滚动变化时重算；不需要自动布局的控件可直接用显式坐标。
2. **统一输入与手势识别（`GestureRecognizer`）**：
   * 抽象触摸、物理按键（含组合长按）与旋钮输入，统一输出结构化事件：`Tap`、`LongPress(progress 0..1)`、`Swipe(vx, vy)`、`EdgeSwipe(edge)`、`Key`、`Encoder`。
3. **零堆分配的 `Observable<T>` 响应式绑定（可选挂载）**：
   * 采用**侵入式订阅链表（`ObserverNode`）或固定小容量静态槽**实现，避免 `std::function` + `std::vector` 带来的隐式堆分配与内存碎片。
   * 核心职责仅为“数据变更 → 通知绑定节点局部标脏”，**不强制业务采用 MVVM**：简单页面直接传值结构体；复杂应用可将 ViewModel 字段包装为 `Observable<T>` 实现精细化局部更新。
4. **瞬态 UI 状态槽与按需休眠**：
   * 提供按 `WidgetId` 托管的轻量弹簧动画与惯性滚动器（`spring(id, target)`、`scroll(id)`），让纯函数或无状态视图也能写出丝滑交互。
   * **事件/动画驱动休眠**：当无输入事件、无活跃动画且业务未请求重绘时，渲染循环直接休眠（0% CPU 空转），适配电池供电设备。
5. **语义图层栈与快照转场**：
   * 固定 3 层语义栈：`BaseLayer`（主页面）→ `OverlayLayer`（下拉状态栏、长按确认框）→ `ToastLayer`（瞬态提示）。
   * **Snapshot Transition**：多 App / 多页面切换时冻结当前帧缓冲作为静态快照，转场期间仅合成“旧快照 + 新页面实时渲染”，天然适配 Mooncake 等单活跃 App 架构。

### 3.3 L3：可组合 UI 库与声明式页面层（`mcui-kit`）

建立在 L1 + L2 之上的现成控件与页面拼装层，目标是**既能像 SwiftUI 一样高效写页面，又能像 Web 的 Headless UI 一样自由换肤和派生子库**。

1. **行为与外观彻底分离**：
   * 每个控件由 **L2 交互骨架**（如 `ButtonBehavior` 处理按下/长按/禁用状态）+ **L1 渲染样式函数**（读取 `Theme` Token 执行绘制）组成。
   * 业务项目可直接替换 `Theme` 或重写单个控件的渲染函数，甚至基于 L1 + L2 派生出不同定位的 UI Kit（如 `kit-round-watch`、`kit-industrial`、`kit-minimal`）。
2. **SwiftUI 风格的声明式拼装与降层逃生舱**：
   ```cpp
   // 示例：L3 声明式组合 + L2 响应式绑定 + L1 CustomCanvas 降层逃生舱
   void build_settings_page(SettingsViewModel& vm, mcui::kit::PageBuilder& ui) {
       ui.vstack({.gap = 12, .padding = 24}, [&] {
           ui.label({.text = "Brightness", .style = Theme::Title});
           ui.slider({.id = id("bright"), .bind = vm.brightness});

           // 现成控件满足不了的高频自定义区域，直接降层到 L1 手绘
           ui.custom_canvas({.id = id("audio_meter"), .height = 48}, [&](mcui::render::Canvas& c) {
               draw_realtime_level_bars(c, vm.mic_level.get());
           });

           ui.button({.id = id("reset"), .label = "Hold to Reset", .hold_ms = 2000})
             .on_confirm([&] { vm.reset_all(); });
       });
   }
   ```

## 4. 面向 AI Coding 的选层与协作规范

为了让 AI 稳定产出高质量、可维护的 C++ UI 代码，仓库配合 `AGENTS.md` 约定清晰的选层决策路径：

1. **什么时候只用 L1（`mcui-render`）**：表盘、秒表、传感器仪表、物理粒子/动效、单屏极简界面 → 直接写 `render(const State&, Canvas&)`，零控件开销。
2. **什么时候用 L2 + L1（`mcui-core` + `mcui-render`）**：需要自定义交互手势、焦点、弹簧动画或对接宿主自己的 MVVM `Observable<T>`，但视觉完全定制 → 组合 L2 骨架并自己写 L1 绘制。
3. **什么时候用 L3（`mcui-kit`）**：设置页、列表、弹窗、Launcher、多页常规应用 → 直接声明式拼装 L3 控件，局部特殊图形用 `custom_canvas` 降回 L1。
4. **双轨仿真闭环（Headless CLI + 可扩展 WASM 网页工作台）**：
   * 彻底弃用依赖重、对 AI 不透明的 SDL2 独立窗口；仿真后端共用同一个极薄 `MemoryDisplayBackend`，同时派生两种形态：
     * **`backends/headless/`（零外部依赖，服务终端 AI 与 CI）**：纯本机编译器 0.5s 编译，支持脚本注入交互序列（如 `tap` / `hold` / `swipe`），直接输出三件套——真实像素 PNG（`stb_image_write`）、脏区标注 PNG、以及结构化 JSON 诊断（帧耗时、脏区占比、控件坐标与文本），AI 可直接程序化断言与看图自检。
     * **`backends/wasm/`（项目内隔离 Emscripten，服务人类交互调试与浏览器 Agent）**：通过脚本与 `CMakePresets.json` 将 `emsdk` 局部安装于项目内 `.tools/emsdk/`（零全局环境污染）；前端提供零打包依赖的原生 Web Component（`<mcui-screen>` + `<mcui-devtools>`）与 `window.__mcui` 自动化接口。
   * **应用工程自由派生仿真外壳与调试控件**：`mooncake-ui` 的仿真桥接层额外暴露通用双向外设 RPC 通道（`mcui_sim_send` / `mcui_sim_on`）。下游应用工程只需写几十行 HTML/JS，就能给 `<mcui-screen>` 套上自己的 SVG/CSS 硬件外壳（圆屏表壳、实体侧键、虚拟 LED），并在 `<mcui-devtools>` 插槽里扩展专属调试控件（如 IMU 倾角滑块、电量模拟、批量测试数据注入），无需修改库源码。

## 5. 推荐仓库目录结构与 CMake 目标

同时支持 **ESP-IDF Component** 与 **PC 独立 CMake 工程**，支持按需链接单个或多个子层：

```text
mooncake-ui/
├── CMakeLists.txt                # 导出 mcui::render / mcui::core / mcui::kit 三个独立 Target
├── CMakePresets.json             # native / headless / wasm (指向项目内 .tools/emsdk/) 构建预设
├── idf_component.yml             # ESP-IDF 组件清单
├── LICENSE                       # MIT License
├── AGENTS.md                     # 面向 AI Coding Agent 的选层、编码与快照校验指南
├── docs/
│   └── ARCHITECTURE.md           # 本文档
├── tools/
│   ├── asset_baker/              # 离线字体子集与图标烘焙脚本
│   └── setup_emsdk.sh            # 可选: 局部安装 Emscripten 到 .tools/emsdk/ (零全局污染)
├── include/mooncake_ui/
│   ├── render/                   # L1 公共头文件 (无 UI 概念)
│   │   ├── types.hpp             # Rect, Color, CircularSpan, DisplayCaps
│   │   ├── display_list.hpp      # DrawCmd, DisplayList
│   │   ├── dirty_tracker.hpp     # 帧间 Diff, 脏区合并, 硬件对齐
│   │   ├── canvas.hpp            # 面向应用的 L1 绘制接口
│   │   ├── compositor.hpp        # 双模式渲染调度 (整帧脏区 / SRAM 双条带)
│   │   └── backend.hpp           # IDisplayBackend 契约
│   ├── core/                     # L2 公共头文件 (骨架与响应式)
│   │   ├── widget_id.hpp         # 编译期 ID 与节点基础类型
│   │   ├── observable.hpp        # 零堆分配 Observable<T> 与绑定
│   │   ├── input.hpp             # IInputBackend 与 GestureRecognizer
│   │   ├── animation.hpp         # Spring / 缓动 / 惯性滚动状态槽
│   │   ├── layer_stack.hpp       # Base / Overlay / Toast 图层栈与快照转场
│   │   └── layout_clay.hpp       # 可选 Clay 布局适配器
│   └── kit/                      # L3 公共头文件 (UI Kit 与声明式拼装)
│       ├── theme.hpp             # Theme Token 与样式钩子
│       ├── builder.hpp           # SwiftUI 风格声明式 PageBuilder + CustomCanvas
│       └── widgets/              # Button, Slider, Switch, List, Carousel, Dialog ...
├── src/
│   ├── render/                   # L1 实现 (核心调度 + LovyanGFX / PlutoSVG 适配)
│   ├── core/                     # L2 实现
│   └── kit/                      # L3 实现
├── backends/
│   ├── m5gfx/                    # 通用生态后端: 复用 M5GFX / LovyanGFX 的板级与屏幕支持
│   ├── headless/                 # 零依赖命令行仿真: 交互脚本回放 + PNG/脏区图/JSON 诊断
│   └── wasm/                     # 可扩展 WASM 仿真底座 + 零打包 Web Component (外壳/控件可派生)
├── examples/
│   ├── l1_stopwatch_dial/        # 纯 L1 示例: 高频秒表表盘
│   ├── l2_custom_rotary/         # L2 + L1 示例: 自定义交互控件 + Observable 绑定
│   └── l3_settings_app/          # L3 示例: 声明式设置页 + CustomCanvas 混合
└── tests/
    ├── unit/                     # DirtyTracker / CircularSpan / Observable 单元测试
    └── snapshots/                # PC 无头 PNG 视觉回归用例
```

## 6. 分阶段落地路线图

以 **M5Stack StopWatch（ESP32-S3 + 466×466 圆形 CO5300 AMOLED）** 作为首发真实硬件验证靶场：

| 阶段 | 聚焦层级 | 核心产出与验收标准 |
| :--- | :--- | :--- |
| **Phase 1：L1 最小闭环** | `mcui::render` + Headless/WASM | 完成 `DisplayList`、`DirtyTracker`（Diff / 合并 / 对齐）、`CircularSpan`、LovyanGFX 离屏光栅、`headless` CLI（PNG/脏区图/JSON）与项目内 Emscripten `wasm` 可交互工作台；跑通纯 L1 秒表表盘示例 |
| **Phase 2：板端生态与特化验证** | `mcui::render` + MCU 后端 | 提供开箱即用的 `m5gfx` 通用后端，并在 StopWatch（466×466 CO5300）上验证 `esp_lcd` 80 MHz QSPI + TE 同步特化后端与双渲染模式（稳 60 FPS、无撕裂），补齐 PlutoSVG 离屏缓存与字体烘焙脚本 |
| **Phase 3：L2 骨架与绑定** | `mcui::core` | 实现 `GestureRecognizer`、零堆分配 `Observable<T>`、`Spring/Scroll` 状态槽、空闲休眠、3 层语义栈与切页快照转场，按需接入 [Clay](https://github.com/nicbarker/clay) 布局 |
| **Phase 4：L3 控件与生态** | `mcui::kit` + `AGENTS.md` | 实现首批 Headless + 可换肤控件（`Button`、`Slider`、`Switch`、`List`、`Carousel`、`Dialog`、`CustomCanvas`），完整用 `mooncake-ui` 复刻 StopWatch 典型页面并定稿 AI 协作规范 |

## 7. 开源协议与合规基线

* `mooncake-ui` 采用 **MIT License**。
* 允许集成的外部依赖限定为商用友好的宽松协议：[LovyanGFX](https://github.com/lovyan03/LovyanGFX)（MIT / BSD-2-Clause）、[Clay](https://github.com/nicbarker/clay)（Zlib）、[PlutoVG](https://github.com/sammycage/plutovg) / [PlutoSVG](https://github.com/sammycage/plutosvg)（MIT）、[ThorVG](https://github.com/thorvg/thorvg)（MIT）。
* 仓库严禁引入任何 GPL / AGPL 协议代码，确保下游闭源商业固件可直接静态链接而无合规障碍。
