# Procedural Terrain · Perlin 噪声程序化地形生成器

> C99 + raylib 6.0 · 512×512 实时地形 · 《程序设计基础》课程设计

![默认主界面：octaves=4, persistence=0.50, seed=1337](image.png)

从零实现 Perlin 噪声与 fBm 多倍频叠加，在 512×512 的高度场上用阈值分出**水 / 沙 / 草 / 山**四色地貌；界面上两个滑块可实时调节 `octaves` 与 `persistence`，参数一变就整图重算并重绘。

## 功能特性

- `perlin2D` / `fractal_noise` 两个核心函数按题目要求的签名自行实现，**不引入任何第三方噪声库**
- 高度场用真正的二级指针 `float **noise_map`（512 行独立 `malloc`），不是一维数组模拟
- 两个滑块：`octaves`（1~8）、`persistence`（0~1，步长 0.01）；变动即触发整张高度场的重算与重绘（脏标记保证静止时不重复计算）
- 四色地貌配色；`G` 切灰度、`T` 切换实配 / 题面阈值，窗口可自由缩放（Camera2D 等比放大）
- 无显卡也能跑：`--dump` 导出 PGM/PPM，`--bench` 打印各层耗时
- 14 条数值自检（`tools/run_checks.ps1`），一条命令复跑全部验证

## 快速开始

环境要求：**Windows + MinGW-w64 GCC（支持 C99）+ PowerShell**；raylib 6.0 已内置在 `terrain/vendor/raylib/`，不需要另外安装。Node.js 仅 `tools/ppm2png.js` 转 PNG 时可选。

```powershell
cd terrain

# 1) 编译 -> build\terrain.exe（约 1 秒，要求 -Wall -Wextra 零警告）
powershell -ExecutionPolicy Bypass -File .\build.ps1

# 2) 打开 GUI
.\build\terrain.exe

# 3) 14 项数值自检 + 出图（约 10 秒）
powershell -ExecutionPolicy Bypass -File .\tools\run_checks.ps1
```

`run_checks.ps1` 最后一行应为 `结果: 全部 CHECK PASS，出图完成`。

> `build.ps1` 默认使用 `C:\mingw64\bin\gcc.exe`，可用 `-Gcc <路径>` 覆盖。`Makefile` / `CMakeLists.txt` 是备选构建入口（需要 make / cmake，本机未实测）。

## 操作与命令行

| 操作 / 参数 | 说明 |
| --- | --- |
| 拖动 **Octaves** 滑块（1~8） | 层数越多，海岸线越曲折、细节越碎 |
| 拖动 **Persistence** 滑块（0~1，步长 0.01） | 高频细节的权重，越大越"毛糙" |
| `G` | 四色图 ↔ 灰度图（不重算噪声） |
| `T` 或 `--spec-thresholds` | 实配阈值 ↔ 题面字面阈值对照 |
| `ESC` / 关闭窗口 | 逐层释放内存后退出 |
| `--dump [目录]` | 不开窗口，导出 `gray_oct1.pgm`、`gray_oct4.pgm`、`terrain_default.ppm` |
| `--bench` | 不开窗口，打印 512×512 全图重算耗时 |
| `--octaves N --persistence P --seed S --out 目录` | 可选参数 |
| `--help` | 打印用法 |

## 运行截图

左：默认参数（`octaves=4, persistence=0.50, seed=1337`）；中：`octaves=8`；右：`persistence=0.2` 与 `0.9` 对照。

<p>
  <img src="image.png" width="240" alt="默认主界面">
  <img src="image-1.png" width="240" alt="octaves=8">
  <img src="image-2.png" width="240" alt="persistence=0.2">
  <img src="image-3.png" width="240" alt="persistence=0.9">
</p>

编译与 14 项自检的完整终端实拍见 [`终端运行结果.png`](终端运行结果.png)，逐图说明见 `项目报告.md` 6.5 节。

## 核心算法与阈值

- `float perlin2D(float x, float y)`：perm 洗牌生成 512 长度排列表，整数格点撒伪随机梯度，五次 fade 平滑后做双线性插值（输出约 [-1, 1]）。
- `float fractal_noise(float x, float y, int octaves, float persistence)`：频率逐层 ×2、振幅逐层 ×persistence 叠加，最后按 `sum / max_amp` 归一化，保证层数变化时整体亮度基本一致。
- 配色阈值默认用**实配** `0.40 / 0.44 / 0.66`（`seed=1337` 实测占比：水 15.27% / 沙 10.92% / 草 69.02% / 山 4.78%）。题目字面阈值 `0.50 / 0.60 / 0.90` 会得到 50.45% 的海和 0% 的山，因此只保留给 `--spec-thresholds` / `T` 键做对照。完整理由与数据见 [`项目报告.md`](项目报告.md) 4.3 节。

## 目录结构

```text
.
├── terrain/                 # 工程主体：src/ 源码、build.ps1、vendor/raylib、tools/、bugs/、BENCH.md
├── 03_Diagrams_Raw/         # 报告用 Mermaid 源文件（函数调用层次图、perlin2D 流程图）
├── 项目报告.md              # 课程设计报告（设计、实现、调试、AI 协作）
├── AGENTS.md                # 给 AI 助手的工程约定与验证方式
├── 人工日志.md              # 学习过程日志
├── image*.png               # GUI 运行截图
└── 终端运行结果.png         # 编译 + 14 项自检的终端实拍
```

更细的目录树（含 `terrain/tools/bench/` 等）见 `项目报告.md` 2.1 / 8.1 节。

## 自检与性能

- `tools/run_checks.ps1`：14 项数值 CHECK（值域、格点、连续性、分形、阈值、排列表等），全部 PASS 时输出 `SUMMARY PASS=14 FAIL=0`；脚本可重复运行，`Thresholds-in-sync` 还会校验检查脚本里的阈值常量与源码一致。
- 实测（i7-13645HX、`-O2`、三轮中位，详见 [`terrain/BENCH.md`](terrain/BENCH.md)）：默认参数整图重算约 10.7 ms，加上上色的 GUI 路径约 11.9 ms；`octaves=8` 约 59 ms。因此 `octaves ≥ 6` 会超出 60 fps 的单帧预算，主循环靠脏标记只在参数变化时重算。

## 已知限制

- **拖拽期间降分辨率预览没有实现**：当前是"参数变了就整图重算"，`BENCH.md` 第 6 节给了方案和实测收益（512→128 约 15.7~17.3 倍），但代码里只保留为提升方向。
- `src/raylib_compat.c` 只是让 MinGW 8.1（msvcrt）链接 UCRT 版 raylib 的兼容补丁，与噪声算法无关；换 UCRT 工具链可以整个删掉。
- 光照晕渲、域扭曲、山脊噪声只写在报告"提升方向"里，未实现。
- `terrain/docs/REPORT.md` 与 `terrain/废弃文件/` 是旧版文档，未同步最新改动；以根目录 `项目报告.md` 为准。

## 文档导航

| 文档 | 内容 |
| --- | --- |
| [`项目报告.md`](项目报告.md) | 完整课程设计报告（项目概述、系统设计、算法拆解、调试记录、AI 协作、用户手册） |
| [`AGENTS.md`](AGENTS.md) | 给 AI 助手的工程约定：命令、硬约束、代码约定、按改动范围选验证 |
| [`terrain/BENCH.md`](terrain/BENCH.md) | 性能实测：三轮中位、优化开关对比、降分辨率收益 |
| [`terrain/bugs/BUGS.md`](terrain/bugs/BUGS.md) | 16 条调试记录（区分"真踩到"与"预判并规避"） |
| [`terrain/入口文件.md`](terrain/入口文件.md) | 旧版快速入口（部分内容已过期，`docs/SLIDES.md`、`DEV_NOTES.md` 等说法不再适用） |
| [`03_Diagrams_Raw/`](03_Diagrams_Raw/) | 函数调用层次图与 `perlin2D` 流程图的 Mermaid 源文件 |

## 说明

课程设计作品，仅供学习参考。raylib 6.0 按其 zlib 许可证随仓库提供，见 `terrain/vendor/raylib/LICENSE`。报告 6.5 节的截图与终端记录均为本机真实运行结果。
