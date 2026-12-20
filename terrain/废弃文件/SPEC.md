# 作业硬性要求（不可改，须逐条对齐）

> 这是一份从"交接文档"里抄下来的规格，作为本工程的验收基准。任何实现如果和这里冲突，以这里为准。

1. **两个核心函数，签名固定，必须自己实现**（不得链接任何第三方噪声库）：
   - `float perlin2D(float x, float y);`
   - `float fractal_noise(float x, float y, int octaves, float persistence);`
   - `fractal_noise` **没有 lacunarity 参数**，频率倍率必须内部固定为 `2.0f`。
2. **数据结构**：必须使用 `float **noise_map` —— 真正的二级指针（`float*` 数组的数组），不是用一维数组 `malloc(w*h)` + `idx = y*w+x` 模拟。
3. **GUI**：必须用 raylib，渲染尺寸 512×512。
4. **交互**：滑块实时调 `octaves` 与 `persistence`；**每次参数变动必须重算整个 `noise_map` 并实时重绘**。
5. **阈值配色**：`value < 0` 水；`< 0.2` 沙；`< 0.8` 草；`> 0.8` 山。
   - ⚠️ 规格瑕疵（要在报告里主动指出）：这组阈值是按 `value ∈ [0,1]` 写的，而 `perlin2D` 返回约 `[-1,1]`。必须先 `(v+1)*0.5` 映射到 `[0,1]` 再套阈值，否则大片水域。
6. **另有一道"自主学习"题**：需提交"与 AI 讨论 Perlin Noise 是什么、C 实现步骤"的对话记录。
7. **语言**：C（C99 起）。C++ 的 `std::vector` / 类封装不满足 `float**` 与裸函数签名要求。
