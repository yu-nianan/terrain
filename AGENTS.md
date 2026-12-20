# AGENTS.md —— 给在本仓库工作的 AI 助手

> 这份文件面向 AI 助手：项目是什么、命令怎么跑、哪些约束不能破、改完怎么验证。
> 面向人的入口页是 `terrain/入口文件.md`。两者冲突时，以源码注释和 `项目要求.md` 为准。

## 1. 项目是什么

- C99 + raylib 6.0 的 **Perlin 噪声程序化地形生成器**（《程序设计基础》课程设计作业）。
- `terrain/src/perlin.c`：噪声核心（`perlin2D` / `fractal_noise`），不依赖 raylib，可单独编译测试。
- `terrain/src/terrain.c`：`float **noise_map` 的分配/释放/填充、阈值配色、导出 PGM/PPM。
- `terrain/src/main.c`：命令行解析、GUI（滑块 / 缩放 / 灰度切换）、headless 分支。
- `terrain/src/raylib_compat.c`：MinGW 8.1 链接 raylib 的补丁，与算法无关。

## 2. 目录速查

| 位置 | 内容 |
|---|---|
| `项目要求.md` | 作业题面（权威） |
| `项目报告.md` | 提交的报告 |
| `人工日志.md` | 学习/过程日志 |
| `terrain/src/` | 源码：`perlin.{c,h}`、`terrain.{c,h}`、`main.c`、`raylib_compat.c` |
| `terrain/build.ps1` | **主构建入口**；`Makefile` / `CMakeLists.txt` 是备选（本机未实测） |
| `terrain/tools/` | 自检程序 `checks.c`、`render.c`、`probe_*.c`、`ppm2png.js`、`run_checks.ps1` |
| `terrain/vendor/raylib/` | 随仓库的 raylib 6.0 头文件与库（不要删，删了编译不过） |
| `terrain/bugs/BUGS.md` | 调试记录（区分真踩到 / 预判规避） |
| `terrain/BENCH.md` | 性能实测报告 |
| `terrain/废弃文件/` | 旧版 SPEC / DELIVERY / DEV_NOTES / 答辩稿，**已过期，仅供参考** |
| `terrain/docs/REPORT.md` | 旧版报告，未同步最新改动 |

`terrain/build/`、`terrain/out/`、`terrain/tools/out/`、`terrain/tools/bench/out/`、`*.o`、`*.exe`、`*.log` 已在 `.gitignore`，可随时重新生成。

## 3. 常用命令（都在 `terrain/` 目录下执行）

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1          # 编译 -> build\terrain.exe
powershell -ExecutionPolicy Bypass -File .\build.ps1 -Run     # 编译 + --dump + --bench
powershell -ExecutionPolicy Bypass -File .\build.ps1 -Clean   # 清 build 目录
.\build\terrain.exe                                           # 打开 GUI（可缩放窗口）
.\build\terrain.exe --dump out                                # headless：导出 PGM/PPM（目录自动创建）
.\build\terrain.exe --bench                                   # headless：各层耗时表
.\build\terrain.exe --seed 42                                 # 其他选项：--octaves N --persistence P
.\build\terrain.exe --spec-thresholds                         # 题面字面阈值（对照演示用）
powershell -ExecutionPolicy Bypass -File .\tools\run_checks.ps1  # 14 项 CHECK + 出图（约 10 秒）
```

- 编译器：`C:\mingw64\bin\gcc.exe`（`build.ps1 -Gcc <路径>` 可覆盖）。
- `run_checks.ps1` 成功时退出码为 0，最后一行是 `结果: 全部 CHECK PASS，出图完成`。
- GUI 快捷键：`G` 切四色/灰度，`T` 切实配/题面阈值，`ESC` 退出。

## 4. 作业硬性约束（不能改）

1. `float perlin2D(float x, float y)`、`float fractal_noise(float x, float y, int octaves, float persistence)` 签名固定、自己实现、不引入第三方噪声库。
2. `fractal_noise` 没有 lacunarity 参数，频率倍率内部固定 `2.0f`。
3. 数据结构必须是真正的二级指针 `float **noise_map`，不能用一维数组 `malloc(w*h)` 模拟。
4. 计算 512×512 的噪声图；滑块可实时调 `octaves` / `persistence`，**每次滑块变动必须重算整张 `noise_map` 并重绘**（不要用降分辨率预览替代，除非另做全量重算）。
5. 阈值配色：水 / 沙 / 草 / 山。默认用实配 `0.40 / 0.44 / 0.66`（理由见 `terrain_classify` 上方长注释）；题面字面值 `0.50 / 0.60 / 0.90` 只留给 `--spec-thresholds` 和 GUI `T` 键做对照。
6. 语言 C99，`-Wall -Wextra` 必须零警告。GUI 用 raylib。

## 5. 动态内存三条硬约束

1. 每个 `malloc` 必须在同一个文件里有配对的 `free`（`run_gui` 的分配与收尾写成首尾对称两段）。
2. 分配失败只回滚**已成功**的部分（`alloc_noise_map` 失败时调 `free_noise_map(map, y)`，不要 `free` 全部）。
3. 不许用 `exit()` 跳过释放；失败走 `return 1`，让资源沿调用栈逐层释放。

## 6. 代码约定与容易踩的坑

- **注释写"为什么"，不写"这行做什么"**；数学步骤保留中文教学式说明。
- **GUI 文本只用 ASCII**：raylib 默认字体没有中文字形，中文会显示成 `?`。
- `octaves` 统一 `OCTAVES_MIN 1` / `OCTAVES_MAX 8`（GUI 滑块与命令行共用宏）；`persistence` 滑块量化到 0.01；`octaves` 滑块用 float 状态、取整后不同才重算。
- **滑块必须在 `BeginDrawing` + `BeginMode2D(cam)` 里绘制**（`update_slider` 只判定改值，`draw_slider` 只画）；窗口缩放相关一律用 `GetRenderWidth()` / `GetRenderHeight()`（本机 DPI 150%，用屏幕尺寸会让点击偏移）。
- 只读形参用 `const float *const *`，调用处显式转一次 `(const float *const *)map`（C 不允许 `float **` 隐式转）。
- 噪声坐标 `nx = (float)x / SCALE`（`SCALE 50`），与图宽高无关。
- `grad` 只有 4 个对角方向（已记录、故意保留；改 8 方向会让整套阈值作废需重扫）。
- 取格点用 `floorf` + `& 255`，不要 `(int)x` / `% 256`（负数截断/负下标）。
- 改阈值常量必须同步 `terrain/tools/checks.c` 里的 `THR_WATER / THR_SAND / THR_ROCK`（有 `Thresholds-in-sync` CHECK 校验）。
- headless 分支（`--dump` / `--bench`）在 `InitWindow` 之前 `return`，**永远不要调用 `InitWindow`**。

## 7. 改完怎么验证（按改动范围选最小验证，不必每次跑全套）

| 改了什么 | 跑什么 |
|---|---|
| 只改文档 / 报告（`.md`） | 不用编译、不用自检；检查链接、表格是否正常即可 |
| 改了 GUI（滑块、绘制、缩放、按键、文字） | `build.ps1` 编译过 → **请用户手动开窗口确认**（AI 无法交互验证）；headless 的 CHECK 不用重复跑 |
| 改了命令行参数（`parse_args` / 选项 / 帮助） | `build.ps1` → 跑一下改动的那个参数（如 `--dump` / `--bench`）确认 |
| 改了 `perlin.c` / `terrain.c` 的算法或常量（阈值、配色、填充等） | `build.ps1` 零警告 + `tools/run_checks.ps1`（14 项 CHECK；`THRESHOLD_A` 的 FAIL 是预期标尺） |
| 改了配色或阈值常量 | 除上一条外，还要重跑 `--dump` 或 `run_checks.ps1` 重新出图；改阈值要同步 `tools/checks.c` 的 `THR_*` |
| 准备提交 / 交付前，或多模块改动 | 跑一次 `tools/run_checks.ps1` 全套，确认 `SUMMARY PASS=14 FAIL=0` |

**唯一硬门槛**：只要动了源码，提交前至少保证 `build.ps1` 零 warning / 零 error。其余按上表按需选，不要每次改动都跑全套。

## 8. 完成定义与终止校验

- **完成 = 验证通过**：不算"代码写完了"；看命令的退出码和输出，不由助手自评。
- 三层**按顺序**，前层没过不进下一层：
  1. **静态**：`build.ps1` 退出码 0、无 `warning:` / `error:`；
  2. **运行时**：`--dump` 退出码 0 且出 3 张图、`--bench` 退出码 0 且出表、`run_checks.ps1` 出现 `SUMMARY PASS=14 FAIL=0`（`THRESHOLD_A` 的 FAIL 为预期）；
  3. **端到端**：GUI 由用户手动确认（滑块、`G`/`T`/`ESC`、缩放对位），助手无法交互时只能写"GUI 待用户确认"，不得代宣布通过；同 seed 两次 `--dump` 结果一致。
- 小改动按 §7 选最小验证；但要声称"完成 / 已修复 / 可提交"，必须过上面三层。
- **报错要可操作**：写清哪里错、期望什么、怎么改，并附命令原文与真实输出；常量的同步关系、已知坑见 §6。
- **运行时信号**：退出码、`out\` 生成物、`run_checks` 汇总、`git status` 干净、测试临时目录已删。

## 9. 文档真相与已知过期点

- 权威顺序：源码注释 > `项目要求.md` > `项目报告.md` > `terrain/入口文件.md` > `terrain/废弃文件/`。
- `terrain/入口文件.md` 已过期：引用了不存在的 `docs/SLIDES.md`、`DEV_NOTES.md`，还写着旧的 `512×612`、「run_checks 退出码是 1」的旧说法。
- `项目报告.md` 仍有少量旧表述：3.2 表格里还写 `build_pixels`（现名 `build_color_pixels` / `build_gray_pixels`）；6.5 附近还写「尺寸 512×612」；6.5 截图是灰山旧配色（山已改近白色 `(240,240,238)`）。
- `terrain/docs/REPORT.md` 是旧版报告，未同步最新改动。

## 10. git 约定

- 每个独立改动一个中文 commit；只 `git add` 本次相关文件，不替用户提交他没让提交的文件。
- `terrain/debug.log`（输入法日志）和构建产物不入库（已在 `.gitignore`）。
