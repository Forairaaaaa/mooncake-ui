# Spec 32: 核心架构文档英文化与双语 README 改版

* **Spec 编号**：`32-docs-english-and-readme-refresh`
* **状态**：`Accepted`
* **所属阶段**：v1.8 Documentation & Onboarding Refresh
* **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. 本 Spec（`docs/specs/32-docs-english-and-readme-refresh.md`）
  4. `docs/api/index.md`、`tools/sync_skill_refs.py`
  5. 对应待改写的现有文档（`README.md`、`docs/ARCHITECTURE.md`、`docs/L1_ARCHITECTURE.md`、`docs/L3_DEFAULT_THEME.md`、`docs/DEVELOPMENT.md`、`skills/mooncake-ui/SKILL.md`）
* **依赖的已验收基线**：`main` 分支提交 `40261c6`（v1.8，Spec 01–31E 全部归档，`docs/api/` 与 `skills/mooncake-ui/` 已落地）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 目标范围（In Scope）

本次变更纯属文档与技能包元数据刷新，拆分为**互不冲突的两条执行轨道（可单窗口顺序执行，也可双窗口并行执行）**：

* **Track A — 核心架构与设计文档英文化 + 技能简介对齐**（加载 **`technical-writing`** Skill）
  1. 将以下 4 份核心文档整体重构为精准、克制的英文工程文档，**保持文件名 100% 不变**：
     * `docs/ARCHITECTURE.md`
     * `docs/L1_ARCHITECTURE.md`
     * `docs/L3_DEFAULT_THEME.md`
     * `docs/DEVELOPMENT.md`
  2. 去除“仅限/聚焦 MCU”的限制性定位描述，统一拓宽为 **embedded devices（MCUs, Embedded Linux / SBCs such as Raspberry Pi, and host/WASM simulation）**；同时完整保留所有已验证的硬件实测数据、内存模型与 RGB565 校准事实。
  3. 仅微调 `skills/mooncake-ui/SKILL.md` 头部 YAML frontmatter 中的 `description` 字段，将其设备适用范围与上述定位对齐（补充 Raspberry Pi / Embedded Linux / SBC 与 `fbdev` / `DRM` / `SDL` 后端场景），不改动其正文与 `references/`。

* **Track B — 双语 README 最小增量保真改版（EN 主文档 + CN 互跳）**（**不加载通用 README 重写 Skill**，直接基于现行 `README.md` 精确增量修改）
  1. **保留既有精炼结构与文案**：现行 `README.md` 的标题、首句定位、8 条核心特性、5 条文档链接与 `License` 已高度打磨，**禁止重写、扩写、拆节或套用通用 README 模板（不要加 Badges / Prerequisites / Build / Contributing / Architecture 等额外章节）**。
  2. **中文版（`README.zh-CN.md`）**：直接承接现行 `README.md` 原文，仅做 4 处最小改动：
     * 顶部加 `[English](README.md) | 中文`；
     * 删除 `## 效果展示` 整节；
     * 删除 `## 文档` 第一条 `在线文档与快速开始 — *即将上线*`；
     * 在 `## 核心特性` 与 `## 文档` 之间插入精炼的 `## AI Agent 快速上手`（控制在 15 行内，含 `npx skills add Forairaaaaa/mooncake-ui --skill mooncake-ui`、本地路径 `skills/mooncake-ui/SKILL.md` 与 1–2 条简短示例 Prompt）。
  3. **英文主文档（`README.md`）**：按 `README.zh-CN.md` 逐节逐条忠实翻译为自然简练的英文，顶部加 `English | [中文](README.zh-CN.md)`，确保中英文 1:1 对称、同等克制。

### 1.2 明确非目标（Non-Goals）

* **严禁修改任何代码、构建脚本或测试**：`include/`、`src/`、`backends/`、`examples/`、`tests/`、`tools/`、`third_party/`、`CMakeLists.txt`、`CMakePresets.json`、`Kconfig`、`idf_component.yml`、`library.json` 全部只读。
* **严禁修改内部协作规范与已冻结文档**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/specs/archive/*` 以及本 Spec 保持原样不翻译、不改写。
* **严禁修改 `docs/api/*.md` 与 `skills/mooncake-ui/references/**`**：这些文件已是英文且受 `tools/sync_skill_refs.py --check` 强校验。
* **严禁重命名 4 份核心文档**：`docs/api/*.md` 与 `tools/sync_skill_refs.py` 硬编码了 `ARCHITECTURE.md`、`L1_ARCHITECTURE.md`、`L3_DEFAULT_THEME.md`、`DEVELOPMENT.md`。
* **严禁编造尚未实现的后端或示例**：仓库目前内置后端仅为 `m5gfx/`、`headless/`、`wasm/`，尚未提供树莓派/Linux 的 `SDL2`/`fbdev`/`DRM` 示例代码；文档只能如实说明“核心库纯标准 C++20、零 OS 依赖、原生支持小端 `kArgb8888`/`kRgb565` 并可通过极薄 `IDisplayBackend` 与 `InputEvent` 适配 SDL2/fbdev/DRM/evdev”，不得暗示仓库已内置现成树莓派示例。

---

## 2. 目录与文件清单

| 轨道 | 文件路径 | 操作 | 对应 Skill |
| :--- | :--- | :--- | :--- |
| Track A | `docs/ARCHITECTURE.md` | 改写为英文 | `technical-writing` |
| Track A | `docs/L1_ARCHITECTURE.md` | 改写为英文 | `technical-writing` |
| Track A | `docs/L3_DEFAULT_THEME.md` | 改写为英文 | `technical-writing` |
| Track A | `docs/DEVELOPMENT.md` | 改写为英文 | `technical-writing` |
| Track A | `skills/mooncake-ui/SKILL.md` | 仅微调 frontmatter `description` | `technical-writing` |
| Track B | `README.md` | 基于现行结构忠实译为英文主文档 | 无（最小增量保真） |
| Track B | `README.zh-CN.md` | 承接现行中文版做 4 处最小增量改动 | 无（最小增量保真） |

> **并行隔离说明**：Track A 与 Track B 的修改文件集合 **100% 无交集**，可直接由两个窗口并行执行，无需合并冲突。

---

## 3. 文档契约与核心不变量

### 3.1 跨文档链接与工具链不变量
1. `python3 tools/sync_skill_refs.py --check` 必须保持退出码 `0`（`OK: 7 API reference files in sync.`）。
2. `README.md`、`README.zh-CN.md`、`docs/ARCHITECTURE.md`、`docs/L1_ARCHITECTURE.md`、`docs/L3_DEFAULT_THEME.md`、`docs/DEVELOPMENT.md` 中所有本地相对 Markdown 链接必须指向仓库中真实存在的文件或目录，零断链。
3. `README.md` 必须链接到 `README.zh-CN.md`，`README.zh-CN.md` 必须链接回 `README.md`；仓库安装命令统一使用真实远程路径 `Forairaaaaa/mooncake-ui`。

### 3.2 设备定位与事实边界不变量
1. **核心能力表述**：明确 `mooncake-ui` 是不绑定 MCU、无 OS 依赖的标准 C++20（`-fno-exceptions -fno-rtti`）嵌入式图形与 UI 库，适用于：
   * 彩色屏 MCU（ESP32 / ESP32-S3 / ESP32-P4 / RP2350 / STM32H7 等）；
   * Embedded Linux / SBC（如 Raspberry Pi 等，通过小端 `kArgb8888`/`kRgb565` 直通 `SDL2`、`fbdev` 或 `DRM/KMS` 并接入 `evdev` 输入）；
   * 宿主机桌面与浏览器仿真（Headless CLI 与 WASM Workbench）。
2. **实测事实保留**：
   * `docs/L1_ARCHITECTURE.md` 必须原样保留全部实测基准数据：
     * `sizeof(DrawCmd)` 平台表（`arm64`: 120/168/168 B；`wasm32` & `ESP32 Xtensa`: 104/144/144 B）；
     * ESP-IDF 5.4 `esp32` 体积（Flash ALL OFF `153,308 B` / ALL ON `269,868 B`，静态 RAM `10,820 B`，增量 `0 B`）；
     * M5Stack Core2 实测数据（48.3–50.4 FPS、1.3–2.8 ms；并发 `72×24` GIF 43.4–43.7 FPS、中位数 3.76 ms、剩余内部 RAM 214 KiB；160 MHz `96×96` `ConicGradient` +4.79 ms/frame）；
     * M5Stack Tab5 PPA 装饰器 5 组实测数据（`fill_heavy` 4.19×/4.12× 67.5 FPS；`srm_transform` 正交旋转 7.44×/9.10× 133.7 FPS；`blit_blend` 4.85×/7.70× 50.2 FPS；`srm_transform` 双线性缩放 78.68×/100.98× 54.3 FPS；`mixed_ui_effects` 338.9 FPS、剩余 PSRAM 19.5 MB、内部 SRAM 545 KB）。
   * `docs/L3_DEFAULT_THEME.md` 必须原样保留 11 个色彩 Token 的精确十六进制色值、RGB565 `R5 == G6/2 == B5` 无色偏说明（可改表述为“RGB565 panels commonly used on embedded displays”）、对比度要求（AAA `>= 7:1` / AA `>= 4.5:1`）、4px 栅格与各控件几何参数（如 `42×24` Switch、`4px` 轨 / `14px` 圆柄 Slider、`>= 34px` / `>= 48px` 高度等）。

### 3.3 技术契约零失真不变量
所有公开符号、宏开关、枚举值、协议与命令行必须 100% 忠实于当前代码库与原文档，禁止意译或改写标识符：
* 命名空间与 Target：`mcui::render`、`mcui::core`、`mcui::kit`、`libmcui_render.a`、`libmcui_core.a`。
* 7 个独立开关：`MCUI_RENDER_VECTOR`、`MCUI_RENDER_EFFECTS`、`MCUI_RENDER_TTF`、`MCUI_RENDER_CODEC_QOI`、`MCUI_RENDER_CODEC_PNG`、`MCUI_RENDER_CODEC_JPEG`、`MCUI_RENDER_CODEC_GIF`（及 `CONFIG_MCUI_RENDER_*`）。
* 关键契约必须完整保留，不得删减：
  * `docs/ARCHITECTURE.md`：三层单向依赖图、选层决策规则、L1/L2/L3 职责边界、务实分层内存模型、生态打包与目录树（目录树中补齐 `README.zh-CN.md`）。
  * `docs/L1_ARCHITECTURE.md`：五项工程原则、六维正交管线与数据流图、4 种像素格式、内存便利层与 `DrawIdGen`、`DisplayList`/`DirtyTracker`/`Compositor` 预检、通用 `Alpha8` 蒙版语义、`Canvas::PushTransform` 作用范围矩阵（受影响 vs 不受影响清单）、`TextLayout`、`ReadStream`、`IRasterizer::FinishSurface` 5 处精确同步边界与三方 Cache/所有权责任、7 大扩展模块表、三生态裁剪（128/128 组合）与真机实测参考。
  * `docs/DEVELOPMENT.md`：全部 5 节实操命令（Headless 预设、项目内 `.tools/emsdk/` WASM 工作台、OrbStack/Linux Docker ESP-IDF + PlatformIO 构建、双通道烧录 macOS 宿主机 `flash_host.sh` 与 RFC2217、真机示例操作说明），命令字符串与参数逐字一致。

### 3.4 写作质量原则
* **Track A（`technical-writing`）**：只陈述已验证的仓库现状；结论与契约前置；单点维护（如公开 API 细节引向 `docs/api/`，不重复抄写头文件签名）；短句直白、术语一致、零营销空话。
* **Track B（最小增量保真）**：严守现行 `README.md` 的极简骨架（`# MooncakeUI` → 1 句定位 → `## 核心特性` 8 条 → `## AI Agent 快速上手` ≤15 行 → `## 文档` 5 条 → `## License`）；中文版对既有 8 条核心特性与 5 条文档描述保持原字不动，英文版逐条忠实直译，禁止额外扩写或塞入模板章节。

---

## 4. 边界条件与异常处理

1. **文档与源码事实冲突**：若改写过程中发现旧中文文档里的某个符号名、路径、示例名或参数与当前仓库源码/脚本不一致，**禁止自行猜测或修改源码**，必须立即停止修改并输出标准 `[SPEC_BLOCKER]` 交回 Architect 裁决。
2. **Skill 规则与本 Spec 冲突**：以本 Spec 的文件边界、非目标与不变量为最高优先级；Skill 负责结构组织与语言表达风格，不得因套用 Skill 模板而新增未授权文件、添加占位符徽章/假在线文档链接或删减 §3.2/§3.3 要求保留的技术契约。
3. **跨轨写冲突防护**：Track B 严禁触碰 `docs/*.md` 与 `skills/mooncake-ui/SKILL.md`；Track A 严禁触碰 `README.md` 与 `README.zh-CN.md`。

---

## 5. 可执行验收标准（Acceptance Criteria）

执行 Agent 在交付 `[HANDOFF]` 前必须实测以下全部检查并贴出真实输出：

1. **变更范围检查**：
   ```sh
   git status -s
   ```
   仅允许出现对应轨道白名单内的文件，无任何源码、构建配置、`docs/api/`、`AGENTS.md` 或归档 Spec 变更。
2. **Skill API 引用同步检查**：
   ```sh
   python3 tools/sync_skill_refs.py --check
   ```
   必须输出 `OK: 7 API reference files in sync.` 且退出码为 `0`。
3. **全仓文档相对链接校验**：
   ```sh
   python3 -c '
   import pathlib, re, sys
   root = pathlib.Path(".")
   files = [root / "README.md", root / "README.zh-CN.md", *sorted((root / "docs").glob("*.md")), *sorted((root / "docs/api").glob("*.md"))]
   broken = []
   for f in files:
       if not f.exists(): continue
       text = f.read_text(encoding="utf-8")
       for m in re.finditer(r"\[[^\]]+\]\(([^)]+)\)", text):
           target = m.group(1).split("#", 1)[0].strip()
           if not target or target.startswith(("http://", "https://", "mailto:")): continue
           resolved = (f.parent / target).resolve()
           if not resolved.exists():
               broken.append(f"{f}: {target}")
   if broken:
       print("BROKEN_LINKS:\n" + "\n".join(broken), file=sys.stderr)
       sys.exit(1)
   print(f"OK: checked {len([f for f in files if f.exists()])} markdown files, 0 broken relative links.")
   '
   ```
   必须输出 `0 broken relative links` 且退出码为 `0`。
4. **内容红线自检**：
   * `docs/ARCHITECTURE.md`、`docs/L1_ARCHITECTURE.md`、`docs/L3_DEFAULT_THEME.md`、`docs/DEVELOPMENT.md` 全文为英文，无残留中文段落；均不含“仅限 MCU / MCU-only”限制描述；关键符号、`sizeof(DrawCmd)`、11 个色彩 Token、5 处 `FinishSurface` 边界与真机实测数据完整无遗漏。
   * `README.md` 为英文主文档、`README.zh-CN.md` 为中文版，顶部互跳正确；完整保留原有 8 条核心特性与 5 条文档导航（仅删去“效果展示”与“在线文档 — 即将上线”），新增 ≤15 行 AI Agent 上手章节（含 `npx skills add Forairaaaaa/mooncake-ui --skill mooncake-ui`），未新增任何未授权章节。
   * `skills/mooncake-ui/SKILL.md` 仅更新 frontmatter `description`，正文与 YAML 合法性未被破坏。

---

## 6. 变更日志（Changelog）

* **2026-11-26**：初版冻结为 `Ready`（Architect）。明确拆分为 Track A（`technical-writing` 负责 4 份核心文档英文化 + `SKILL.md` 简介对齐）与 Track B（`Write clear readme` 负责英文 `README.md` + 中文 `README.zh-CN.md` 改版），两轨文件零交集可并行推进。
* **2026-11-26（v1.1 修订）**：修正 Track B 策略——移除 `Write clear readme` 模板重写要求及多余的构建小节，改为基于现行 `README.md` 的“最小增量保真改版”，锁死 4 处精确改动（语言互跳、删效果展示、删在线文档占位、插入精简 AI Agent 上手），禁止改写既有已打磨的定位句、8 条核心特性与文档导航。
* **2026-11-26（Accepted）**：Track A（4 份核心文档英文化 + `SKILL.md` 简介对齐）与 Track B（双语 `README.md` / `README.zh-CN.md` 最小增量保真改版，AI Agent 上手精简为单命令入口）全部验收通过，归档至 `docs/specs/archive/`。
