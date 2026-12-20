/*
 * terrain.h —— 地形图的"数据 + 操作"接口
 *
 * 核心数据结构：float **noise_map
 *   它是一个"指针数组"，每一行是一条独立的 malloc。
 *   画到内存里大概是这样：
 *
 *      noise_map         ┌─────────┐
 *      (float **)  ─────>│ row[0]  │───> [v00][v01][v02] ... [v0,511]
 *                        │ row[1]  │───> [v10][v11] ...
 *                        │  ...    │
 *                        │ row[511]│───> [v511,0] ...
 *                        └─────────┘
 *
 *   和用一维数组 malloc(w*h) + idx = y*w+x "假装"二维相比：
 *     - 这里的 noise_map[y][x] 是真的两层解引用，题目要求的写法；
 *     - 每一列也可以独立 malloc（本作业用行），行列都能单独释放；
 *     - 代价是要 free 512+1 次，少 free 一层就泄漏（见 free_noise_map）。
 */
#ifndef TERRAIN_H
#define TERRAIN_H

/* 地形图尺寸（和窗口里的画面一样大，方便一个像素直接对应一个 cell）。 */
#define MAP_WIDTH  512
#define MAP_HEIGHT 512

/* 像素坐标 -> 噪声坐标的缩放。
 * 512 像素 / 50 = 10.24 格，画面上能放下约 10 个完整起伏，
 * 山脊宽度约 50 像素 —— 和 Minecraft 里一座小山在屏幕上的比例差不多。
 * 调小 -> 格子被放大 -> 地形变成"大块大陆"；
 * 调大 -> 格子被缩小 -> 地形变成"碎岛"。 */
#define SCALE 50.0f

/* 颜色编号。
 * 注意：题目原文的阈值是 0 / 0.2 / 0.8，说的是映射后的 u = (v+1)/2。
 * 实际判定在 terrain.c 的 terrain_classify()，默认生效的阈值常量是
 * 水线 0.40、沙线 0.44、山线 0.66（不是题面的 0.5 / 0.6 / 0.9）。
 * 为什么要挪：照抄题面阈值实测会得到"水 50.45% / 山 0.00%"——
 * 半个屏幕是海、山恒为空集。完整推导与 8 个种子的实测数据见那个函数的注释。
 * 需要现场对照题面字面阈值时，用 terrain_set_threshold_mode(TERRAIN_THRESHOLD_SPEC)。 */
enum {
    TERRAIN_WATER = 0,   /* u < 0.40          (题面 value < 0)      */
    TERRAIN_SAND  = 1,   /* 0.40 <= u < 0.44  (题面 < 0.2，有意收窄)  */
    TERRAIN_GRASS = 2,   /* 0.44 <= u < 0.66  (题面 < 0.8)          */
    TERRAIN_ROCK  = 3,   /* u >= 0.66         (题面 >= 0.8)         */
    TERRAIN_COLOR_COUNT = 4
};

/* 四类地形的颜色表（RGB），索引就是上面的 enum。
 * 放在 terrain.c 里定义，GUI 和 headless 导出共用同一套颜色。 */
extern const unsigned char terrain_palette[TERRAIN_COLOR_COUNT][3];

/* 阈值来源。
 *   题面字面的 0 / 0.2 / 0.8 是按 value ∈ [0,1] 写的，而 perlin2D 返回约 [-1,1]，
 *   所以先把 value 映射成 u = (v+1)/2，再在 u 上切阈值。
 *   TUNED = 按实际分布调过的 0.40 / 0.44 / 0.66（默认）；
 *   SPEC  = 题面字面换算过来的 0.50 / 0.60 / 0.90（给答辩现场做"为什么不能照抄"的对照）。 */
enum {
    TERRAIN_THRESHOLD_TUNED = 0,
    TERRAIN_THRESHOLD_SPEC  = 1
};

/* 切换阈值来源。不调用时默认是 TERRAIN_THRESHOLD_TUNED。
 * 改完立刻对后续 terrain_classify / export_image / GUI 重绘生效。 */
void terrain_set_threshold_mode(int mode);

/* 查询当前阈值来源（GUI 状态栏用来显示）。 */
int terrain_threshold_mode(void);

/* 导出图像的模式（headless 自检用，不需要开窗口）：
 *   IMAGE_GRAY  -> 写 *.pgm（P5 二进制灰度）
 *   IMAGE_COLOR -> 写 *.ppm（P6 二进制彩色，四色地形图）
 * 定义放在函数声明前面，是为了让"这个文件的对外接口"从头到尾按
 * 分配 -> 填充 -> 上色 -> 导出 的顺序读下来，不用看到一半再回头找枚举。 */
enum {
    IMAGE_GRAY  = 0,
    IMAGE_COLOR = 1
};

/* 分配一张 w*h 的 float** 地形图（每行一次 malloc）。失败返回 NULL。 */
float **alloc_noise_map(int w, int h);

/* 逐层释放：先 free 每一行，再 free 行指针数组本身。 */
void free_noise_map(float **map, int h);

/* 用 fractal_noise 填满整张图。凡是 --dump 和 --bench 需要"算一张图"的地方都调它，
 * 保证界面和命令行算的是同一个东西。 */
void fill_noise_map(float **map, int w, int h, float scale,
                    int octaves, float persistence, int seed);

/* 单个值 -> 0..255 的灰度（先 (v+1)*0.5 映射到 0..1，再乘 255）。 */
unsigned char terrain_gray(float value);

/* 单个值 -> 地形类别（water/sand/grass/rock）。 */
int terrain_classify(float value);

/* 导出图像（headless 自检用，不需要开窗口）。
 *   mode = IMAGE_GRAY     -> 写 *.pgm（P5 二进制灰度）
 *   mode = IMAGE_COLOR    -> 写 *.ppm（P6 二进制彩色，四色地形图）
 * 返回 0 表示成功，-1 表示打不开文件。
 * 形参写成 const float *const *（"只读的 float**"）：C 不允许 float** 隐式转成这个类型
 * （会绕过 const 保护），所以调用处要写一次 (const float *const *)map —— 显式说"我只读"。
 * 这比原来写的 const float ** 更严格：这里连"换掉某一行指针"都不允许。 */
int export_image(const float *const *map, int w, int h, const char *path, int mode);

#endif /* TERRAIN_H */
