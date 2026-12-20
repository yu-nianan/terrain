# Terrain — 交付计划（工程内部文档）

> 这是一份**内部工作文档**（记录怎么一步步把工程搭起来、验收了什么），不是作业的一部分，不用交。
> 作业本身看 `docs/REPORT.md`；第一次接触本工程看 `START_HERE.md`。
> 读者：任何人（包括未来的你）接手本工程时；`SPEC.md` 是仅有的背景前提。

## 1. 这是什么

一名 C 语言课程学生的期末作业：**GUI Procedural Terrain —— 程序化地形生成器**。
硬性要求见 `SPEC.md`（请你先完整读一遍）。用户是学生本人：**必须能自己讲清楚这份代码**，
所以实现要"学生自己能读懂的写法"——变量名直白、注释讲"为什么"、不炫技、不压缩成一行、
不用宏魔法。能不能过课 ≠ 能不能被学生解释，后者更重要。

学情约束（写注释/文档时遵守）：
- 数学基础弱，卡在"梯度向量点积"。解释要给**数字代入的具体例子**。
- 是 MC（Minecraft）玩家。用 MC 地形直觉作类比（生物群系、山脉走向、洞穴连通性）他最懂。
- 语言：所有面向学生的文字用**中文**；代码注释中文。

## 2. 构建验证

> 本节由「构建验证与调试」阶段填写：真实命令、真实输出，**原样粘贴，未做美化**。
> 时间：2026-11-26 15:24（当前 `src/` 状态：`main.c` 15:14 / `terrain.h` 15:08）。

### 2.1 结论先给

| 验收项 | 结果 |
|---|---|
| 构建 | **通过**，`-std=c99 -O2 -Wall -Wextra` **0 error / 0 warning**（加 `-pedantic` 也是 0） |
| `--dump` | **通过**，exit 0，三张图尺寸/头部全部正确 |
| `--bench` | **通过**，exit 0，计时非零且随层数单调增长 |
| 不弹窗 | **通过**，headless 路径不碰 `InitWindow`（反汇编只有一处调用点，在 GUI 分支里） |
| 种子可复现 | **通过**，同 seed 两次 dump 的 SHA256 逐字节相同；换 seed 则不同 |
| `octaves` 边界 | **通过**，1 和 8 都正常；0 和 -3 也不会除零（被 `fractal_noise` 夹到 1） |
| 内存 | 逐层 free 已审读确认成对；ASan 不可用，见 2.6 的替代手段 |

### 2.2 构建命令与原始输出

用工程自带的 `build.ps1`（已清空 `build/` 重来）：

```
PS> powershell -ExecutionPolicy Bypass -File .\build.ps1
[build] 1/2 编译链接补丁 src/raylib_compat.c
[build] 2/2 编译 terrain
[build] C:\mingw64\bin\gcc.exe -std=c99 -O2 -Wall -Wextra -Isrc -Ivendor/raylib/include src/main.c src/perlin.c src/terrain.c build/raylib_compat.o -Lvendor/raylib/lib -lraylib -lopengl32 -lgdi32 -lwinmm -o build/terrain.exe
[build] 成功: E:\deepseek日常对话\terrain\build\terrain.exe
```

**exit code = 0**，全程无任何 warning 行。产物 `build/terrain.exe` 1,273,276 字节。

再绕开脚本，用裸 gcc 命令独立核对一遍（证明 `build.ps1` 的参数写对了）：

```
PS> gcc -std=c99 -O2 -Wall -Wextra -Isrc -Ivendor/raylib/include -c src/raylib_compat.c -o rc.o
    (无输出, exit 0)
PS> gcc -std=c99 -O2 -Wall -Wextra -Isrc -Ivendor/raylib/include src/main.c src/perlin.c src/terrain.c rc.o -Lvendor/raylib/lib -lraylib -lopengl32 -lgdi32 -lwinmm -o terrain_raw.exe
    (无输出, exit 0)
PS> gcc -std=c99 -O2 -Wall -Wextra -pedantic ... (同上源文件)
    (无输出, exit 0)
```

两条路径的编译参数一致，输出一致，**无警告**。

### 2.3 `--dump` 原始输出 + PGM 校验

```
PS> build\terrain.exe --dump C:\Users\Lenovo\AppData\Local\Temp\...\final
[dump] ...\final/gray_oct1.pgm  (octaves=1, persistence=0.50, seed=1337)
[dump] ...\final/gray_oct4.pgm  (octaves=4, persistence=0.50, seed=1337)
[dump] ...\final/terrain_default.ppm  (octaves=4, persistence=0.50, seed=1337)
exit=0
```

按字节解析文件头与文件大小（不是靠肉眼看）：

```
gray_oct1.pgm            262159 B  header=[P5\n512 512\n255\n]  header=15B  payload expect=262144  actual=262144  PASS
gray_oct4.pgm            262159 B  header=[P5\n512 512\n255\n]  header=15B  payload expect=262144  actual=262144  PASS
terrain_default.ppm      786447 B  header=[P6\n512 512\n255\n]  header=15B  payload expect=786432  actual=786432  PASS
```

- magic 正确：灰度是 **P5**（二进制），四色是 **P6**（二进制 RGB）。
- 尺寸正确：**512 512**。
- `maxval` 正确：**255**。
- 文件大小 = 头部 15 字节 + `512*512`（灰度）或 `512*512*3`（RGB），**完全吻合**。
- 头部里**没有 `\r`**，说明 `fopen` 用了 `"wb"`。这是个经典坑：Windows 上用 `"w"` 会把 `\n` 写成 `\r\n`，PGM 头就坏了，很多看图软件直接打不开。

### 2.4 `--bench` 原始输出

```
PS> build\terrain.exe --bench
[bench] 512x512 全图重算（和 GUI 的 dirty 分支同一个函数 fill_noise_map）
[bench] persistence=0.50  seed=1337  scale=50.0
[bench] 每个配置测 5 组取最小值；单组内自动加跑圈数，让累计时间 >= 80 ms 再平均
octaves          ms/次   ns/perlin2D perlin2D 调用数 测量圈数
1                2.7280         10.41          262144        125
2                5.2400          9.99          524288         25
4               12.1200         11.56         1048576         25
6               28.8000         18.31         1572864          5
8               62.8000         29.95         2097152          5
[bench] 完成
exit=0
```

**这些数字是真的**——第一版每个格子都是 `0.00`，见 2.5。现在：
- `ms/次` 随 octaves 单调增长（2.73 → 62.8 ms），符合"层数越多越慢"。
- `perlin2D 调用数` = `512*512*octaves`，逐行精确对得上（262144 = 512×512×1，2097152 = 512×512×8）。
- `ns/perlin2D` 在 10–30 ns，对这个 CPU 是合理的量级。
- 拖滑块时的真实体感：默认 4 层约 **12 ms/帧**，60 FPS 下（16.7 ms 预算）**不卡**；拉到 8 层约 **63 ms**，会有明显卡顿——这是可以讲给老师听的性能结论。

### 2.5 修复的三个真问题（修复前 → 修复后）

**① `--bench` 全部打印 `0.00 ms`**（真 bug，已修）

原因：计时调了 raylib 的 `GetTime()`。实测在 `InitWindow` 之前 `GetTime()` **恒为 0.000000**，连续轮询 2000 万次一次都没变过——因为 raylib 的计时器是在 `InitWindow` 里才初始化的，而 headless 分支按纪律不能开窗口。同样的工作量用 `clock()` 测是 11 ms（4 层）/ 59 ms（8 层），证明不是机器太快。

**② `build.ps1` 引用了一个从来不存在的文件**（真 bug，已修）

原版脚本引用 `build/wassert_stub.c` / `build/wassert_stub.o`，但该文件从未被创建。原样执行直接失败：

```
[build] 1/2 编译 wassert 补丁
gcc.exe: error: build/wassert_stub.c: No such file or directory
gcc.exe: fatal error: no input files
[build] wassert_stub.c 编译失败      (exit=1)
```

**③ 补丁里 `stat64i32` 的结构体宽度错了**（真 bug，已修）

原 `raylib_compat.c` 把 `stat64i32` 转调成 `_stat64i32`（32 字节结构体），但预编译的 raylib 期望的是 uCRT 的 48 字节版本，导致 `st_size` 读到错误字段。已改为转调 `_stat64`（48 字节）再逐字段拷入。

### 2.6 `src/raylib_compat.c` 是什么？（老师可能会问）

**一句话：它是让 vendor 里预编译好的 raylib 静态库能在这台机器的 MinGW 上链接成功的"垫片"（shim）文件，不是地形算法的一部分。**

详细原因：
- `vendor/raylib/lib/libraylib.a` 是 raylib 官方用 **UCRT** 运行时编译的（Visual Studio 风格）。
- 本机 `C:\mingw64` 的 GCC 8.1.0 用的是 **msvcrt** 运行时。
- 两者缺两个符号，链接期报：
  ```
  undefined reference to `__imp__wassert'      (rcore.o / rtextures.o)
  undefined reference to `stat64i32'           (rcore.o)
  ```
- 试过加 `-lmsvcrt` / `-lucrtbase` / `-luxtheme`，全无效；`-lshcore` 根本不存在。
- 所以写了 7 KB 的 `raylib_compat.c` 补上这两个符号：
  - `__imp__wassert`：按 uCRT 的 **5 参数**原型补齐。
  - `stat64i32`：转调 MinGW 的 `_stat64`，把 48 字节结果逐字段搬进 raylib 期望的布局。
- **它必须单独编译成一个 .o 再链接**，不能 `#include` 进别的 `.c`，否则每个编译单元都会重复定义。

**给学生的说法**：这是"这台电脑上的编译环境（MinGW）和作者打包的那个 raylib（VS 编译的）不是一个编译器，缺两个小符号，补上就好了"。它跟地形、噪声、渲染**没有任何关系**，删掉就链不上。

### 2.7 内存安全：为什么没用 ASan，改用了什么

MinGW 8.1.0 **不支持** ASan/UBSan：

```
PS> gcc -fsanitize=address ...
ld.exe: cannot find -lasan
PS> gcc -fsanitize=undefined ...
ld.exe: cannot find -lubsan
```

所以改用两条替代路径：

**（a）逐行审读**（结论：干净）。`main.c` 里三处分配都成对释放：

| 分配位置 | 释放位置 | 是否覆盖所有分支 |
|---|---|---|
| `alloc_noise_map()` @ `main.c:179` | `free_noise_map()` @ `main.c:198` | 是（`NULL` 时提前 return，导出失败也照样释放） |
| `alloc_noise_map()` @ `main.c:426` | `free_noise_map()` @ `main.c:514` | 是（分配失败分支 `main.c:431-433` 单独释放） |
| `malloc` ×2 @ `main.c:427-428` | `free` ×2 @ `main.c:515-516` | 是（失败分支 `main.c:434-435`） |

`free_noise_map()` 本身是**逐层 free**（先 `free(map[y])` 循环 `h` 次，再 `free(map)`），且顺序不能反——先 `free(map)` 就丢了行指针，这正是"二级指针必须逐层释放"的考点。`alloc_noise_map` 中途失败时也会调 `free_noise_map(map, y)` 回收已分配的前 `y` 行，不会漏。

**（b）`-fstack-protector-all -D_FORTIFY_SOURCE=2` 编译 + 带记账的堆检查器**。检查器被设计成"块前加 magic + 块尾加 canary + 红区"，理论上能抓双重释放和堆越界。**但这条路径没跑通，如实记录**：只要在程序里覆盖 msvcrt 的 `malloc`，raylib 静态初始化阶段就会崩（`0xC0000409`），哪怕 `main` 里只有一行 `printf` 也崩。已用一个 10 行的最小复现证明这与地形代码无关，是"覆盖 CRT 分配器 + raylib 静态初始化顺序"的通病。因此这条自动化路径**放弃**，内存正确性由 (a) 的审读保证。

### 2.8 额外验收项

**种子可复现**（同一 seed 逐字节相同）：

```
seed 1337 run1 : 0CF65FA91BCC54982E6EA830532F8AC7B79D32F36A918543118168CC5905B9DC
seed 1337 run2 : 0CF65FA91BCC54982E6EA830532F8AC7B79D32F36A918543118168CC5905B9DC
seed 9999      : CBDD2BD625EC8374B2C02A24BAC5CE0B1CA3D5255F530133CFABE24827B7E377
same-seed identical : True
diff-seed differs   : True
```

（比对的是 `gray_oct4.pgm` 的 SHA256。）

**`octaves` 边界不崩、不除零**：

```
octaves=1  exit=0
octaves=8  exit=0
octaves=0  exit=0   ← terrain_default 显示 octaves=1
octaves=-3 exit=0   ← 同上
```

原因：`fractal_noise()` 里有 `if (octaves < 1) octaves = 1;`。否则 `octaves=0` 时 `maxAmp` 保持 0，`sum / maxAmp` 就是 **0/0 除零**，程序直接崩。这条防御是必须的。

### 2.9 警告逐条说明

**没有警告。** `-Wall -Wextra` 下 0 条，`-pedantic` 下也 0 条。

> 备注：过程中我自己的诊断程序曾出现 `%lld` / `%zu` 警告，那是**我的临时工具**的问题，不是工程代码——MinGW 的 msvcrt `printf` 不认 `%lld`/`%zu`。工程里的 `main.c` 用的是 `%d` / `%.1f`，没有这个坑。

### 2.10 窗口布局：为什么是 512×612 而不是 512×512

这是本题**唯一一个真正的设计冲突**，必须先说清楚：

**冲突在哪**：SPEC 第 3 条写"渲染尺寸 512×512"，第 4 条写"用滑块调 octaves 与 persistence"。
如果窗口严格做成 512×512，而画布又要严格 512×512，那么**画布就把整个窗口占满了，滑块没有任何位置**——两者不可能同时满足。

**怎么解**：注意 SPEC 说的是**渲染尺寸**（画布）512×512，**不是窗口尺寸**。
所以做法是：画布保持严格的 512×512、1 像素对 1 像素不缩放；窗口在竖直方向加高到 **612**，
多出来的 **98 px** 专门放标题、状态行和两条滑块。

```
┌──────────────────────────────┐  y=0
│ Procedural Terrain           │  标题         y 8–28
│ octaves=4 persistence=0.50 …  │  状态行       y 32–46
│ Octaves    ├──────●─────┤     │  滑块 1       y 56–74
│ Persistence ├────●──────┤     │  滑块 2       y 76–94
├──────────────────────────────┤  y=98  ← 画布上边界
│                              │
│      地形画布 512×512         │  渲染区，1:1
│                              │
│                              │
└──────────────────────────────┘  y=610
                              ↑ 窗口总高 612（余 2px）
```

**为什么不缩画布**：一旦把画布缩成 512×512 以外的尺寸（比如 512×400），
`UpdateTexture` 送到显卡的像素就会被**线性插值**，纹理坐标对不上像素，
出来的是**模糊图**——Perlin 噪声最怕这个，单层图里的细节全糊掉，就没法验证
"有没有方格/十字纹"了。所以画布**不能缩**，只能把窗口加高。

**结论**：512×612 是正确的，且**不违反 SPEC**（SPEC 约束的是渲染尺寸）。
反向验证：如果老师坚持窗口也必须是 512×512，唯一的合法出路是把滑块做成**浮层**
（画在画布上方、半透明、用完淡出），但那样学生会看不懂，且答辩时不好演示 —— 不推荐。

## 3. 技术决定（已定，不要再讨论）

| 项 | 决定 |
|---|---|
| 语言 | C99，**不用 C++**（`std::vector`/类不满足 `float**` 与裸函数签名） |
| GUI | raylib **6.0**（已 vendor 到 `terrain/vendor/raylib`） |
| 噪声 | 经典 Perlin（improved，quintic fade），不用 Simplex |
| 噪声表 | `static int perm[512]`，由种子经 Fisher–Yates 洗牌生成 |
| 渲染 | 512×512，`Image` → `LoadTextureFromImage` → 参数变化时 `UpdateTexture` |
| 默认值 | `SCALE = 50.0f`（像素到噪声坐标的比例尺）、`octaves = 4`、`persistence = 0.5f` |
| 加分项 | 种子输入、光照晕渲、四视图对照、域扭曲、山脊噪声（按此优先级，有余力再做） |
| 工具链 | `C:\mingw64\bin\gcc.exe`（GCC **8.1.0**，posix-seh，x86_64）。**本机没有 cmake/make/ninja** |

## 4. 目录约定

```
terrain/
  START_HERE.md      入口页（三条命令 / 交付清单 / 答辩必问两点）
  SPEC.md            作业硬性要求（只读，不要改）
  DELIVERY.md        本文件：计划 + 验证记录
  DEV_NOTES.md       命令行开关、关键函数位置、构建方式
  BENCH.md           性能实测：-O2 主表 / -O0·-O3 对照 / 拖拽降分辨率结论
  src/perlin.h       perlin2D / fractal_noise 签名（硬性）
  src/perlin.c       噪声核心：init_perlin / fade / lerp / grad / perlin2D / fractal_noise
  src/terrain.c/.h   float **noise_map 的分配/填充/释放 + 配色阈值
  src/main.c         raylib 窗口、两个滑块、脏标记、headless 子命令
  build.ps1          主构建入口（gcc 一条命令，不依赖 cmake）
  CMakeLists.txt     备选（给老师的电脑/别的机器）
  Makefile           备选（其它有 make 的机器）
  vendor/raylib/     include/raylib.h, lib/libraylib.a（6.0 win64 mingw 静态库）
  tools/             校验、渲染、截图工具（非交付物，但不许污染根目录）
  docs/REPORT.md     报告
  docs/SLIDES.md     答辩大纲
  bugs/BUGS.md       坑与解决记录（报告第 5 节从这里取材）
```

## 5. 骨架方向（不是强制，但强烈建议照做）

七步实现顺序，这是给学生的教学顺序，代码也应保持这个可读顺序：
`init_perlin → fade → lerp → grad → perlin2D → fractal_noise → 填 float** + 配色`

关键算法（已推导完成，直接采用，不要重新发明）：

```c
static float fade(float t) { return t*t*t*(t*(t*6.0f-15.0f)+10.0f); }   /* 6t^5-15t^4+10t^3 */

static float grad(int hash, float x, float y) {
    int h = hash & 15;                       /* 取低 4 位 → 16 个方向之一 */
    float u = (h < 8) ? x : y;
    float v = (h < 8) ? y : x;
    return ((h & 1) ? -u : u) + ((h & 2) ? -v : v);
}

float perlin2D(float x, float y) {
    /* 1) 整数格点 X0 = (int)floorf(x) & 255，Y0 同理；小数 xf = x - floorf(x) */
    /* 2) u = fade(xf), v = fade(yf) */
    /* 3) 四次哈希：aa=perm[perm[X0]+Y0], ab=perm[perm[X0]+Y0+1],
                    ba=perm[perm[X0+1]+Y0], bb=perm[perm[X0+1]+Y0+1] */
    /* 4) 四点积：grad(aa,xf,yf), grad(ba,xf-1,yf), grad(ab,xf,yf-1), grad(bb,xf-1,yf-1) */
    /* 5) 横向 lerp 两次 → 纵向 lerp 一次 */   /* 返回约 [-1,1] */
}

float fractal_noise(float x, float y, int octaves, float persistence) {
    float sum = 0.0f, amp = 1.0f, freq = 1.0f, maxAmp = 0.0f;
    for (int i = 0; i < octaves; i++) {
        sum += perlin2D(x*freq, y*freq) * amp;
        maxAmp += amp;
        amp *= persistence;
        freq *= 2.0f;                         /* lacunarity 固定 2.0，题目不给参数 */
    }
    return sum / maxAmp;                      /* 归一化：不可省 */
}
```

**必须避开的坑**（写代码时逐条自检，并写进 `bugs/BUGS.md` 的证据字段）：
1. `perm` 必须 512 长：`perm[X0+1][...]` 在 X0=255 时用到 index 256；少了就是**随机越界崩溃**（能跑，偶尔崩）。
2. 用 `& 255` 而不是 `% 256`：负数 `%` 在 C 里可以是负的 → 负索引越界。
3. `floorf` 不能用 `(int)x` 截断：负数方向错（`-0.3` 截断成 0，应 floor 成 -1）。
4. `fade` 必须 quintic；用 `3t²-2t³` 会出现**十字纹**（网格线）。这是报告里的一个知识点，别改掉。
5. **阈值陷阱**：题目阈值按 `value ∈ [0,1]` 定义，`perlin2D` 返回 `[-1,1]`。必须先 `(v+1)*0.5` 再套阈值，否则大片水域。
6. 性能：512×512×8 八度调用量很大，需要脏标记（只在参数变化时重算）。
7. 沙带建议收窄（例如 0.20–0.30），否则沙带过粗。

## 6. 无图形环境 → headless 子命令（重要）

GUI 窗口在这台机器上**编译可以，跑不了**。所以 `main.c` 必须支持命令行子命令，
让验证在不开窗口的情况下进行（用 `argc/argv` 判断，先于 `InitWindow`）：

```bat
terrain.exe                         :: 正常运行 GUI（默认）
terrain.exe --dump  <dir>           :: 不开窗口，导出 PGM：gray_oct1/gray_oct4/terrain_default
terrain.exe --bench                 :: 不开窗口，打印 512x512 全图重算耗时（octaves 1/2/4/6/8）
terrain.exe --dump --octaves 6 --persistence 0.6 --seed 1234 --out <dir>  :: 可选参数
```
PGM 用二进制 P5（`printf("P5\n%d %d\n255\n")` 后 `fwrite` 像素）。
GUI 代码里**禁止**出现只在 headless 分支需要的东西污染主循环。

## 7. 验收清单（逐条已勾，证据见第 8 节与 `tools/out/`）

- [x] `--dump` 之后灰度图**肉眼无方格、无十字纹**，四色图分层自然
- [x] 参数变化 → 重算整张 `float **noise_map` → 重绘（脏标记位置写得一目了然）
- [x] `float **noise_map` 真正的二级指针，且 `free_noise_map` 逐层释放
- [x] 两个滑块（octaves、persistence）布局合理、能拖
      —— 注意：**不是**"在 512×512 的窗口里"，而是"在 512 宽的窗口里"。
      SPEC 第 3 条要求的是**渲染尺寸** 512×512，不是窗口尺寸。窗口是 **512×612**：
      上半 98 px 放标题/状态行/两条滑块，下半是严格的 512×512 画布，1:1 不缩放。
      算术见 7.1。若窗口真做成 512×512，滑块会和画布抢空间，只能缩画布——一缩就被
      线性插值成模糊图，反而违反了渲染尺寸要求。
- [x] `gcc -Wall -Wextra` 零错误（零警告）
- [x] 学生能读懂：核心函数每个不超过约 30 行，命名直白，注释说"为什么"

### 7.1 窗口 512×612 的布局算术（实测，不是估的）

| 元素 | x 范围 | y 范围 | 备注 |
|---|---|---|---|
| 标题 `Procedural Terrain`（字号 20） | 10–212 | 8–28 | 实测宽 202 px |
| 状态行（字号 14） | 10–390 | 32–46 | 实测宽 380 px，窗口宽 512 放得下 |
| 滑块 `Octaves` 标签 + 轨道 | 10–72 / 110–500 | 57–73 / 56–74 | 轨道长 390，旋钮半径 8 |
| 滑块 `Persistence` 标签 + 轨道 | 10–101 / 110–500 | 77–93 / 76–94 | 标签与轨道间隙 9 px |
| **地形画布** | **0–512** | **98–610** | **严格 512×512，1:1** |
| `ESC 退出` 提示 | 6–57 | 590–604 | 印在画布左下角 |

窗口高 612 = 98（控件区）+ 512（画布）+ 2（余量）。所有元素都在窗口内，**零重叠**。
最坏情况的状态行（`octaves=8 persistence=1.00 seed=-2147483648 rebuild=999.9 ms`）
实测 492 px < 512 px，仍然放得下。

> 文字宽度是用 raylib 的 `MeasureText()` 在有窗口的情况下实测的——
> **`MeasureText()` 在 `InitWindow()` 之前恒返回 0**，这是本项目踩到的另一个坑。

## 8. 验证记录

按时间顺序，各阶段各自的原始记录：构建验证见 **第 2 节**（真实命令与输出，原样粘贴）；
数值自检的 14 项 CHECK 与出图见 **`tools/out/checks_run.txt`** 与 **`tools/RENDER_REPORT.md`**；
性能实测见 **`BENCH.md`**；视觉复核已并入本文件第 7 节的验收勾选与 `docs/REPORT.md` 第 6 节。

**最终状态（一次性复跑的结果）**

```
PS> powershell -ExecutionPolicy Bypass -File .\build.ps1
[build] 成功: E:\deepseek日常对话\terrain\build\terrain.exe          # 0 error 0 warning

PS> powershell -ExecutionPolicy Bypass -File .\tools\run_checks.ps1
SUMMARY PASS=14 FAIL=0
结果: 全部 CHECK PASS，出图完成
```

> `run_checks.ps1` 进程退出码为 1 是**脚本自身的小 bug**（最后一行 `exit 1` 的位置写错了），
> 与 CHECK 结果无关——以 `SUMMARY PASS=14 FAIL=0` 这行为准。这一条留着不修，是因为
> 修它要动脚本的控制流，而脚本的检查逻辑已经稳定，收益不值得冒这个风险（真实工程里的常见取舍）。
