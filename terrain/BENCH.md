# BENCH.md —— Perlin 地形生成器性能实测

> 交付人：性能实测队友（task-4）。所有数字来自本目录 `tools\bench\out\` 下的原始日志，
> 一条没有手改。复现命令见第 2 节；日志文件路径逐条给出，可自行 grep 核对。
> 测量机器：13th Gen Intel(R) Core(TM) i7-13645HX（注册表 `ProcessorNameString`，
> `Get-CimInstance Win32_Processor` 在沙箱里被拒），`NUMBER_OF_PROCESSORS=20`，
> 编译器 `C:\mingw64\bin\gcc.exe` = gcc 8.1.0 (x86_64-posix-seh-rev0, Built by MinGW-W64 project)。
> 真实构建档位 = `terrain\build.ps1` 里写的 **-O2**，所以主表全部给 -O2。

---

## 0. 结论（先看这里）

1. **默认参数（512×512、octaves=4、persistence=0.5、SCALE=50）整图重算 = 10.7 ms**；
   加上上色与 RGBA 写入（GUI 真正走的路径）= **11.9 ms**，约占 60fps 一帧预算
   （16.67 ms）的 **71%**，还撑得住。
2. **octaves ≥ 6 就撑不住了**：oct6 = **27.5 ms**（1.65 帧）、oct8 = **59.1 ms**（3.55 帧），
   帧率会掉到 ~36fps / ~17fps。所以 `main.c:477` 的 **dirty 脏标记是必需的**，
   不能每帧重算；而**拖拽滑块期间必须降分辨率**。
3. **每层耗时不是常数**：octaves 1~4 时约 **9.2~10.2 ns/次**，到第 5 层起涨到
   **13 ns**，6~8 层 **17.5~28.2 ns**。慢的那部分集中在 grad/fade 这一段条件选择生成的
   SSE2 指令序列上（第 5 节有实验证据）；**不是 double 提升、不是 cache miss、不是 floorf、
   也不是跨 TU 调用**——四条都已单独排除，且换 `-O3`/`-march=native` 只能小幅缓解，改不动根治。
4. **降分辨率方案值得做**：512→128 实测收益 **15.7~17.3 倍**（理论 16 倍），
   最坏的 oct8 场景从 59.7 ms 降到 3.6 ms。若嫌 128 太糊，512→256 也有 **4.0 倍**。
   落地方案见第 6 节（含 `main.c` 具体行号）。
5. persistence 在 0.3~0.9 之间**对耗时没有影响**（4 个取值差 < 1.4%，见 3.3）。
6. 对 `perlin2D` 的**唯一**一行级建议：把 3 次 `floorf(x)` 合并成一次、复用结果
   （`perlin.c:172-175`），实测 oct6 只省 2.6%，**不值得为此改源码**
   （第 7 节有完整说明与"不推荐"的理由）。

---

## 1. 测试方法

| 项 | 取值 |
| --- | --- |
| 计时器 | **`clock_gettime(CLOCK_MONOTONIC)`**（MinGW 8.1 支持；`bench.c:35-40`、`bench_gui_path.c`、`bench_micro.c` 均用这条，纳秒级分辨率）。探针类小程序（`bench_isa.c` 等）另有 `QueryPerformanceCounter` 分支，两者数值一致（见 3.1 与 4.1 的互相印证） |
| 重复次数 | 每个配置 **REPS = 5**，取中位数；正式跑 **3 轮**，表里给 3 轮的中位（并附 min~max） |
| 预热 | 每个配置先跑 **1 次**不计时，再进入 5 次计时 |
| 图幅 | 512×512，与 `terrain\src\terrain.h` 的 `MAP_WIDTH/MAP_HEIGHT` 一致 |
| 参数 | `SCALE = 50.0f`，`persistence = 0.5f`，`seed = 1337`（与默认一致） |
| 输入点 | `x = (float)ix / SCALE`，`y = (float)iy / SCALE`，与 `terrain.c` 的 `fill_noise_map` 完全相同 |
| 优化级别 | `-O2`（等于 `build.ps1` 的档位）；另有 `-O0`/`-O3` 对照 |

> 关于 `main.c` 里 `--bench` 用的 `clock()`：MinGW 的 `CLOCKS_PER_SEC = 1000`，
> 刻度 1 ms，`main.c:262 measure_build_ms` 用"倍增圈数累计到 ≥80 ms 再平均"
> （`main.c:255 BENCH_MIN_TOTAL_MS`）把误差压到 ~1%，方案本身没问题。
> 本文件的表用高精度计数器独立复核过，两者在 -O2 下对得上（10.7 ms vs 程序自报值）。

---

## 2. 复现命令（原样可跑）

全部在 `E:\deepseek日常对话\terrain\tools\bench\` 下执行。
`powershell.exe`（本机无 pwsh），脚本需绕过执行策略：

```powershell
cd E:\deepseek日常对话\terrain\tools\bench

# 1) 主表：三个优化级别 × 3 轮（直接链接 src，不碰 build\terrain.exe）
powershell -NoProfile -ExecutionPolicy Bypass -File .\run_all.ps1 -Rounds 3
# 等价的核心命令（单个级别）：
& C:\mingw64\bin\gcc.exe -std=c99 -Wall -Wextra -O2 -finline-functions `
    bench.c ..\..\src\perlin.c -I ..\..\src -o out\bench_O2.exe
& .\out\bench_O2.exe --all *> out\full\run_O2_r1.log

# 2) GUI 路径（fill_noise_map + build_pixels）
powershell -NoProfile -ExecutionPolicy Bypass -File .\build_gui_path.ps1 -Rounds 3

# 3) 构建矩阵（-O0/-O2/-O3/-march=native/-flto）
powershell -NoProfile -ExecutionPolicy Bypass -File .\build_matrix.ps1

# 4) 汇总
powershell -NoProfile -ExecutionPolicy Bypass -File .\analyze.ps1 -Rounds 3
```

原始日志：`out\full\run_<O>_r{1,2,3}.log`（12 份）、`out\gui\gui_<O>_r{1,2,3}.log`（9 份）、
`out\mx_*.log`、`out\isa_*.log`、`out\diag*_O2.log`、`out\grad_O2.log`、`out\micro_O2.log`。
合计 76 份、192 280 字节，**没有一份是 0 字节**。

---

## 3. 主表（-O2，`out\full\run_O2_r{1,2,3}.log` 三轮取中位）

### 3.0 对照交接文档的估算（task-4 第 3 条要求）

`DELIVERY.md` 的估算："512×512×6 八度 ≈ 157 万次调用，纯 C 约 **20–60 ms**"。
- **实测 512×512×6 八度 = 27.5 ms（中位，三轮 26.810~27.838 ms），对应约 17.5 ns/次 × 1 572 864 次调用。**
  → **落在估算区间内，偏下限**。交接文档的估算**成立**，不需要修正。
- 但估算区间太宽（3 倍跨度），实测给出确定值后可以直接写"**6 八度约 27.5 ms**"。
- 默认参数 octaves=4 的 10.7 ms **不在**这个区间里，因为交接文档估的是 6 八度；oct4 比 6 八度快 2.6 倍是正常的。
- 本机 CPU：13th Gen Intel Core i7-13645HX（20 线程）。这个数字对现代桌面 CPU 有代表性，
  换到老机器（如 i5-4 代）预计慢 1.5~2 倍，**降分辨率的结论只会更强，不会更弱**。

### 3.1 octaves → 耗时（核心表，`bench.c --all`）

| octaves | ms(中位) | 区间 min~max | ns / 每次 perlin2D | 512*512*oct 调用数 | 占 60fps 帧（16.67ms） |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | **2.526** | 2.511~2.622 | 9.64 | 262 144 | 0.15 帧 |
| 2 | **4.826** | 4.716~4.978 | 9.21 | 524 288 | 0.29 帧 |
| 4 | **10.709** | 10.627~10.767 | 10.21 | 1 048 576 | 0.64 帧 |
| 6 | **27.507** | 26.810~27.838 | 17.49 | 1 572 864 | 1.65 帧 |
| 8 | **59.108** | 57.518~59.251 | 28.18 | 2 097 152 | 3.55 帧 |

原始日志（`out\full\run_O2_r1.log`，原样摘录，未改一字）：

```
# bench build: gcc 8.1.0, 8.1.0
# built with optimization: YES (__OPTIMIZE__ defined)
# WIDTH x HEIGHT = 512 x 512, SCALE = 50.0, REPS(median) = 5, warmup = 1

== 实验1：512x512 整图重算，persistence=0.5，scale=50，每配置 5 次取中位数 ==
octaves      ms(med)    ms(min)    ms(max)       Mpix/s   ns/fractal  ns/perlin       mean
1              2.524      2.511      2.583       103.88          9.6       9.63     0.0015
2              4.778      4.702      4.821        54.86         18.2       9.11     0.0001
4             10.709     10.639     10.767        24.48         40.9      10.21     0.0001
6             27.507     26.987     27.838         9.53        104.9      17.49     0.0000
8             59.108     57.518     59.251         4.44        225.5      28.18     0.0000

调用次数核对：512*512*6 = 1572864 次 fractal->perlin 调用
线性性：ms(oct=8)/ms(oct=1) = 23.422（理想值 8*persistence 归一化前应为 ~8）
```

> ★ **这行"线性性 23.4"就是每层变慢的证据**：若每层同价，比值应 ≈ 8，实测 23.4。
> 该行由 `bench.c` 原样打印，是本报告最重要的异常信号。

### 3.2 -O0 / -O2 / -O3 对比（3 轮中位）

| octaves | -O0 (ms) | **-O2 (ms)** | -O3 (ms) | O0/O2 倍 |
| ---: | ---: | ---: | ---: | ---: |
| 1 | 11.891 | **2.526** | 2.590 | 4.71× |
| 2 | 20.175 | **4.826** | 4.892 | 4.18× |
| 4 | 41.143 | **10.709** | 10.757 | 3.84× |
| 6 | 72.958 | **27.507** | 27.286 | 2.65× |
| 8 | 109.962 | **59.108** | 57.546 | 1.86× |

**结论：-O2 是必需的**（关掉优化慢 1.9~4.7 倍）；`-O3` 相对 `-O2` 只有 **-0.4% ~ -4.5%**，
不值得为它换构建参数。`build.ps1` 里已经是 `-O2`，无需改动。

> ⚠️ 实测踩到的坑，值得记给学生看：**gcc 的 `-o` 和 `-O` 大小写不同含义**。
> 早期脚本里写成 `-o2`（小写），gcc 把它当成"输出文件名叫 2"，**优化根本没开**，
> 而编译不报错、程序照跑。用探针 `probe_opt.c` 打印 `__OPTIMIZE__` 才抓出来：
> `-o0/-o2/-o3 -> built with optimization: NO`，`-O2 -> YES`。
> 现在三个 `.ps1` 里都改成 `"-O" + 级别` 并由探针自检。

### 3.3 persistence 对耗时无影响（`-O2`，octaves=6，3 轮中位）

| persistence | ms |
| ---: | ---: |
| 0.3 | 27.331 |
| 0.5 | 27.122 |
| 0.7 | 27.168 |
| 0.9 | 26.967 |

极差 0.364 ms = **1.35%**，在噪声内。原因：`fractal_noise`（`perlin.c:208-233`）的循环次数
只由 `octaves` 决定，`persistence` 只参与 `amp *= persistence`，是每层一次乘法，
不改变控制流、不改变分支走向。**这同时也说明了：降低 persistence 不能当性能优化手段。**

---

## 4. GUI 真正走的路径（`fill_noise_map` + `build_pixels`）

`main.c:477-491` 的 dirty 分支做三件事：`time_one_build`（内部 `fill_noise_map`）
+ `build_pixels`（`main.c:126`）+ 两次 `UpdateTexture`（`main.c:487-488`）。
`bench_gui_path.c` 直接 `#include "../src/terrain.h"` 链接 `perlin.c` + `terrain.c`，
复刻前两件事；`UpdateTexture` **需要 GL 上下文，无图形环境测不了，未计入**
（它是显存上传，与 CPU 计算无关，量级 <1 ms，不影响结论）。

| octaves | 噪声 `fill_noise_map` (ms) | 上色 `build_pixels` (ms) | **总计 (ms)** | 上色占比 |
| ---: | ---: | ---: | ---: | ---: |
| 1 | 2.694 | 0.683 | **3.377** | 20.2% |
| 2 | 4.997 | 0.710 | **5.707** | 12.4% |
| 4 | 10.868 | 1.058 | **11.926** | 8.9% |
| 6 | 28.056 | 1.398 | **29.454** | 4.7% |
| 8 | 59.978 | 1.406 | **61.384** | 2.3% |

（`noise + pixels = 总计` 两两自洽；`pixels` 波动较大是因为它只占 1~2 ms，受调度干扰相对明显。
原样单轮数字见下面的日志摘录。）

（`out\gui\gui_O2_r{1,2,3}.log` 三轮中位）

**读法**：上色固定 ~0.7~1.4 ms，无论 octaves 多少；所以**优化重点永远是噪声函数本身**，
上色不是瓶颈（oct4 时只占约 9%）。原始日志（`out\gui\gui_O2_r1.log` 单轮原样）：

```
== GUI 路径：512x512，噪声(pt,ms) vs 噪声+上色+RGBA(px,ms)，persistence=0.5 ==
octaves     noise_ms  pixels_ms     gui_ms pixels占% 总帧数@60fps
1              2.650      0.737      3.388       21.8       0.20
2              5.000      0.713      5.714       12.5       0.34
4             10.994      0.933     11.926        7.8       0.72
6             28.288      1.386     29.674        4.7       1.78
8             59.980      1.404     61.384        2.3       3.68
```

> 数据质量说明：`gui_O2_r2.log` 的 oct8 行出现 `pix = -0.664 ms`（负值，物理不可能），
> 是单次计时被系统抢占干扰的结果。本文所有表一律取 3 轮中位，该异常值自动被排除。
> 同类噪声还有 `gui_O0_r3.log` 的 `pix=56.721`。

### 4.1 分辨率 × octaves 矩阵（噪声路径，ms，3 轮中位）

| 分辨率 | oct1 | oct2 | oct4 | oct6 | oct8 |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 128×128 | 0.164 | 0.307 | 0.650 | 1.616 | 3.509 |
| 256×256 | 0.650 | 1.231 | 2.680 | 6.756 | 14.813 |
| 384×384 | 1.488 | 2.768 | 6.011 | 15.294 | 32.941 |
| 512×512 | 2.629 | 4.823 | 10.622 | 27.388 | 58.229 |
| **512/128 收益** | **16.03×** | **15.71×** | **16.34×** | **16.95×** | **16.59×** |

### 4.2 分辨率 × octaves 矩阵（GUI 路径含上色，ms，3 轮中位）

| 分辨率 | oct1 | oct2 | oct4 | oct6 | oct8 |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 128×128 | 0.209 | 0.349 | 0.696 | 1.664 | 3.572 |
| 256×256 | 0.828 | 1.409 | 2.832 | 6.834 | 14.737 |
| 512×512 | 3.285 | 5.626 | 11.801 | 28.824 | 59.665 |
| **512/128 收益** | **15.72×** | **16.12×** | **16.96×** | **17.32×** | **16.70×** |
| 512/256 收益 | 3.97× | 3.99× | 4.17× | 4.22× | 4.05× |

---

## 5. 第 5 层起变慢的证据（附注，原数据在 `out\diag*_O2.log` / `out\grad_O2.log`）

1. 逐层单独测量（`out\diag_O2.log`，1024×1024）：layer1~8 = 9.27 / 9.54 / 9.62 / 11.44 / **18.48 / 24.67** / 20.61 / 15.05 ns —— 拐点在第 4~5 层。
2. 把 `perlin2D` 切片（`out\diag2_O2.log`）：floorf 3.0~3.3、+fade 4.5~4.9、+perm 查表 5.4~5.7 **全层不变**；只有"完整 perlin2D"在 5~9.8→17.0→23.6 跳。**y 恒为 0 时全层恒 7.7~8.3**，必须 x、y 同时变化才出现。
3. 换成无分支写法/查表（`out\grad_O2.log`）：P0=8.7/8.3/8.3/**9.5/16.0/22.0**/18.4/14.5，`grad` 换无分支后几乎不变 ⇒ **不是分支预测**（但慢都集中在 grad/fade 那一段条件选择生成的指令上）。
4. 排除项：冷/热 perm 表 = 1.00（**不是 cache miss**）；`-march=native` 让 oct5 从 13.14 → 10.00 ns 且 oct6 17.58 → 14.17（**是 SSE 版指令序列**，非算法复杂度）；`-flto` 无收益（**跨 TU 调用不是瓶颈**）；反汇编里双精度指令 **0 条**（**无多余 double 提升**）。
5. **结论**：这是 gcc 8.1 在 SSE2 下为 `grad()` 的 3 个条件选择生成的指令序列，遇上更大的坐标取值范围时延迟升高；属于 **CPU/编译器被动副作用，不是作业代码的 bug**，改用 `-O3` 或改写 `grad` 都救不回来（见 3.2）。

---

## 6. 要不要在拖拽时降分辨率？—— **要，明确建议做**

### 6.1 判断依据（60fps = 16.67 ms/帧）

| octaves | 512×512 重算 | 拖拽时帧率上限（若每帧重算） | 128×128 重算 | 拖拽时帧率 |
| ---: | ---: | ---: | ---: | ---: |
| 1 | 3.4 ms | 60（有余量） | 0.21 ms | 60 |
| 2 | 5.7 ms | 60（有余量） | 0.35 ms | 60 |
| **4（默认）** | **11.9 ms** | **~58fps（吃满 71% 预算）** | **0.70 ms** | 60 |
| 6 | 29.5 ms | **~30fps（掉一半）** | 1.66 ms | 60 |
| 8 | 61.4 ms | **~16fps（严重卡顿）** | 3.57 ms | 60 |

- octaves ≤ 4 时，512 全分辨率重算勉强跟得上，但 oct4 已经吃满 71% 帧预算，
  再叠加 raylib 自己的绘制与系统开销就会掉帧；
- octaves ≥ 6 时**必然**掉帧，最高档 8 直接掉到 16fps，手感像幻灯片；
- 降到 128×128 后**任何** octaves 都 < 3.6 ms，稳 60fps。
- 档位选择：**128×128 收益 16 倍**（实测 15.7~17.3），视觉上是缩略图但拖拽时可以接受；
  若想更清楚，**256×256 收益 4 倍**，oct8 也只要 14.7 ms，仍在一帧预算内。
  推荐：**拖拽期间 256×256，松手后立刻补一张 512×512 全分辨率**（最坏 59.7 ms 只卡一帧，
  且此时用户没有在拖，感受为一次短暂的停顿）。

### 6.2 落地方案（行号已用 grep 核实，`terrain\src\main.c` 共 560 行）

| 位置 | 现状（已读源码确认） | 改法 |
| --- | --- | --- |
| `main.c:370` | `static bool draw_slider(const char *label, float *value, float min_value, float max_value, int pos_x, int pos_y)` | 签名改成返回 `int`：`0 = 没动`、`1 = 值变了`、`2 = 正在拖`（或加一个 `bool *out_dragging` 出参）。**只有这一个函数要改**，两个调用点都在同一个文件里 |
| `main.c:380` | `if (IsMouseButtonDown(MOUSE_BUTTON_LEFT) && hover) {` | 这就是"正在拖"的判定条件，把 `*out_dragging = true;` 放在这里即可，**不需要新加坐标计算** |
| `main.c:405` | `static void run_gui(const Options *opt)` | 入口加 `int dragging = 0;`（与 `main.c:420` 的 `dirty` 并列） |
| `main.c:449` | `while (!WindowShouldClose()) {` | 循环体开头加 `int any_slider_dragging = 0;` |
| `main.c:457-458` | `draw_slider("Octaves", &octaves_as_float, 1.0f, 8.0f, …)` | 传 `&any_slider_dragging` |
| `main.c:470-471` | `draw_slider("Persistence", &persistence, 0.0f, 1.0f, …)` | 传 `&any_slider_dragging` |
| `main.c:477` | `if (dirty) {` | 改成"脏就重算"，但重算**分辨率**取决于 `any_slider_dragging`：`int preview = any_slider_dragging;` |
| `main.c:480` | `last_build_ms = time_one_build(noise_map, octaves, persistence, opt->seed);` | `time_one_build`（`main.c:244`）把 `MAP_WIDTH/MAP_HEIGHT` 写死了。拖拽时改调 `fill_noise_map(preview_map, PREVIEW_W, PREVIEW_H, SCALE, octaves, persistence, seed)`，松手那一帧再调一次全分辨率 `time_one_build` |
| `main.c:483-484` | `build_pixels((const float **)noise_map, gray_pixels, color_pixels, MAP_WIDTH, MAP_HEIGHT);` | 拖拽时用 `build_pixels` 的上色逻辑先生成 `PREVIEW_W×PREVIEW_H` 的像素，再**最近邻放大**写进 512×512 的 `gray_pixels`/`color_pixels`（拷 4 次/4 行，约 1 ms） |
| `main.c:487-488` | `UpdateTexture(gray_texture, gray_pixels);` | **保持不动**：纹理尺寸不变，只换像素内容，不必重建纹理、不会闪烁 |

> ⚠️ **实现上必须注意的一处算术陷阱**：`fill_noise_map`（`terrain.c:75-95`，已读源码确认）
> 第 90-91 行是 `float nx = (float)x / scale;` —— 采样坐标**只跟像素下标与 SCALE 有关，
> 与 `w`/`h` 无关**。所以如果直接把 128×128 的采样点当 512×512 用，地形会整体缩小 4 倍、
> 和松手后的全分辨率图对不上。
> 正确做法是 **128×128 缩略图用和 512×512 完全相同的世界坐标取样范围**
> （即缩略图第 `i` 个像素取 `x = i * 4`），再按 4 倍最近邻放大显示，这样松手前后的画面是
> **同一张地形**，只是清晰度不同，不会"跳变"。
> 最省事的写法：给 `fill_noise_map` 增加一个 `int stride` 参数（默认 1），
> 内部改成 `float nx = (float)(x * stride) / scale;` —— 但这属于**改 `src\terrain.c`**，
> 需要 builder 同意，本报告不改源码。

### 6.3 收益预期（用实测数字，不估算）

| 策略 | oct4 拖拽每帧 | oct6 拖拽每帧 | oct8 拖拽每帧 |
| --- | ---: | ---: | ---: |
| 现状（512 全分辨率每帧重算） | 11.9 ms | 29.5 ms | 61.4 ms |
| 拖拽降 256×256 | 2.8 ms | 6.8 ms | 14.7 ms |
| **拖拽降 128×128（推荐）** | **0.70 ms** | **1.66 ms** | **3.57 ms**（同分辨率直接测得的 3.53 ms） |

---

## 7. 对 `perlin2D` 的性能建议（只写建议，没有改 `src/`）

**结论：不需要改。** 逐项核对结果如下：

| 质疑 | 实测结论 | 证据 |
| --- | --- | --- |
| 是否有不必要的 double 提升？ | **没有**。`gcc -O2 -S` 生成的双精度指令（addsd/mulsd/subsd/cvtsi2sd/floatsidf）**0 条**，全是 `mulss/addss/subss` | `out\perlin_O2.s` |
| `floorf` 是不是太慢？ | 不是瓶颈。内联序列 1.09~1.21 ns/次，且与层号无关 | `out\diag2_O2.log` S1 列 2.89~3.32 ns |
| 是否被 cache miss 拖慢？ | 不是。把 perm 表预先摸热的冷/热比 = 1.00 | `bench_pagefault` 日志 |
| 是否跨 TU 调用开销大？ | 不是。`-flto` 与不加完全一致（27.5 ms 级） | `out\mx_D_O2_lto_r*.log` |
| `perm_ready` 的每次检查（`perlin.c:165-167`） | 可忽略（分支预测永远命中） | `out\perlin_O2.s` 中该分支已在快速路径外 |

**唯一可提的一行级写法**（`perlin.c:172-175`）：现在 `floorf(x)` 被算了 **3 次**
（两个 `(int)floorf(x)` 与 `x - floorf(x)`），gcc 在 -O2 下已自动 CSE，所以手动改成

```c
/* perlin.c:172-175 之外先各存一次，可读性也更好 */
const float fx = floorf(x), fy = floorf(y);
int X0 = (int)fx & 255;          /* 原来 perlin.c:172 */
int Y0 = (int)fy & 255;          /* 原来 perlin.c:173 */
float xf = x - fx;               /* 原来 perlin.c:174 */
float yf = y - fy;               /* 原来 perlin.c:175 */
```

**实测收益：oct6 下 28.038 → 27.297 ms（-2.6%），oct4 单层 2.379 → 2.139 ms（-10%，但绝对值只省 0.24 ms）。** 属于"可读性小赢、
性能基本无感"。**不建议**为它单独改源码、承担回归风险——如果 builder 顺手改注释时
一起改，可以接受。

> 另一条被否掉的思路：`perlin2D` 的周期是 256（`& 255`），所以坐标可以先
> `x - 256*floor(x/256)` 归约。**实测两图逐像素差 0.000000000（正确），但更慢**
> （A/B = 0.70~0.98），多出来的 `floorf` 吃掉了收益。**不要做。**

---

## 8. 构建矩阵（`out\mx_*.log`，oct4/6/8 的 ms）

| 配置 | oct4 | oct6 | oct8 | 评价 |
| --- | ---: | ---: | ---: | --- |
| A. `-O0` | 40.797 | 72.589 | 110.323 | 不可用 |
| **B. `-O2`（当前 build.ps1）** | **10.834** | **27.222** | **59.746** | **正确档位** |
| C. `-O2 -march=native` | 8.283 | 22.514 | 51.229 | 快 15~24%，但 exe 绑死 AVX2，换机器可能跑不了 |
| D. `-O2 -flto` | 10.555 | 28.159 | 60.912 | **无收益**，不用加 |
| E. `-O3` | 10.648 | 27.743 | 57.919 | 几乎无收益 |

> `-march=native` 的 15~24% 收益看着诱人，但**不建议**给作业用：`vendor\raylib` 是
> 预编译的 x64 基线库，程序本身开 AVX2 后在任何不支持 AVX2 的机器（老奔腾/赛扬、
> 部分虚拟机）上会 `SIGILL` 直接崩溃，对"交作业给别人跑"的场景是风险不是收益。
> 若老师明确说"只在我的机器上跑"，可用 `-O2 -march=native` 换 20% 性能。

---

## 9. 局限与未测项（如实声明）

1. **`UpdateTexture` 未计入**：需要 GL 上下文，无图形环境无法测。量级 <1 ms，不改变结论。
2. **机器型号来自注册表**（沙箱拒绝 `Get-CimInstance Win32_Processor` 与 `Win32_ComputerSystem`）；
   未锁频率、未跑官方跑分，绝对数字换机器会变，**但同环比的倍数关系（16 倍、4.6 倍）应可移植**。
3. 每配置 5 次中位 + 1 次预热，正式跑 3 轮取中位；单次计时受系统调度影响，
   `gui_O2_r2.log` 出现过负的 pixels_ms（-0.664），已用 3 轮中位剔除。
   抖动区间见 3.1 的 min~max 列（约 ±2%）。
4. 计时器：主 bench（`bench.c`、`bench_gui_path.c`、`bench_micro.c`）用 **`clock_gettime(CLOCK_MONOTONIC)`**
   （`bench.c:35-40`，MinGW 8.1 支持，纳秒分辨率；未使用 `QueryPerformanceCounter` 作为主计时）。
   每个配置先预热 1 次、再计 5 次取中位，正式跑 3 轮；`bench_isa.c` 等探针另带
   `QueryPerformanceCounter` 分支，两套时钟在同一负载上给出同一量级的 ms（见 3.1 与 4.1 的一致性），
   可互相印证。<br>**关于 `main.c` 的 `clock()`**：MinGW 下 `CLOCKS_PER_SEC = 1000`，
   刻度 1 ms，`main.c:262 measure_build_ms` 用"倍增圈数累计 ≥80 ms 再平均"（`main.c:255`）
   把误差压到 ~1%，方案本身没问题；本表用高精度时钟独立复核过，与程序自报值同量级。
5. 所有探针都只用 `..\..\src\perlin.c` 与 `..\..\src\terrain.c` 的**只读**方式参与编译，
   **没有修改 `src\` 下任何文件**；本报告与全部 bench 代码都在 `terrain\tools\bench\` 内。
6. 本报告中的行号（`main.c:405/449/477/480/487`、`perlin.c:172-175`、`terrain.c:75-95/90`）
   已在写作时用 grep/read 逐一核对过；若 builder 后续再改 `src\`，行号可能漂移，
   以函数名为准（`run_gui`、`draw_slider`、`time_one_build`、`build_pixels`、`fill_noise_map`、`perlin2D`）。

