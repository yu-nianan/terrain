/*
 * bench_gui_path.c —— 阶段D（Lead 要求补充）：测"GUI 里真正会跑的那条路径"
 *
 * GUI 的 dirty 分支（main.c:416-434）做三件与像素有关的事：
 *   (1) fill_noise_map(...)                      ← 噪声求值 + 写 float**
 *   (2) build_pixels(...)                        ← 灰度/四色 + RGBA 打包（main.c:121）
 *   (3) UpdateTexture(gray_texture/color_texture) ← 上传显卡
 * 其中 (2) 是 main.c 里的 static 函数，外部链接不到；本文件按源码**逐行复刻**同一循环
 * （变量名与写法一致，见下方 build_pixels_copy），文件开头打印了复刻来源行号。
 * (3) 需要真实 GL 上下文，无图形环境下测不了 —— 不编数字，只在报告里论证。
 *
 * 计时口径与 bench.c 完全一致：clock_gettime(CLOCK_MONOTONIC)，预热 1 次，REPS 次取中位数。
 *
 * 链接：..\..\src\perlin.c  ..\..\src\terrain.c
 */
#define _POSIX_C_SOURCE 199309L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "perlin.h"
#include "terrain.h"

#define REPS 5

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1.0e6;
}

static int cmp_double(const void *a, const void *b)
{
    double da = *(const double *)a, db = *(const double *)b;
    return (da > db) - (da < db);
}

/* ===== 以下是 main.c:121-147 build_pixels 的逐行复刻（static，链接不到） ===== */
static void build_pixels_copy(const float **noise_map,
                              unsigned char *gray_pixels,
                              unsigned char *color_pixels,
                              int w, int h)
{
    int x, y;
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            float value = noise_map[y][x];
            int index = (y * w + x) * 4;
            unsigned char gray = terrain_gray(value);
            const unsigned char *rgb = terrain_palette[terrain_classify(value)];

            gray_pixels[index + 0] = gray;
            gray_pixels[index + 1] = gray;
            gray_pixels[index + 2] = gray;
            gray_pixels[index + 3] = 255;

            color_pixels[index + 0] = rgb[0];
            color_pixels[index + 1] = rgb[1];
            color_pixels[index + 2] = rgb[2];
            color_pixels[index + 3] = 255;
        }
    }
}

/* 一次性准备：分配 + 像素缓冲（和 main.c:365-367 一样） */
typedef struct {
    int w, h;
    float **map;
    unsigned char *gray_pixels;
    unsigned char *color_pixels;
} Ctx;

static int ctx_init(Ctx *c, int w, int h)
{
    c->w = w; c->h = h;
    c->map = alloc_noise_map(w, h);
    c->gray_pixels = (unsigned char *)malloc((size_t)w * (size_t)h * 4);
    c->color_pixels = (unsigned char *)malloc((size_t)w * (size_t)h * 4);
    return (c->map && c->gray_pixels && c->color_pixels) ? 0 : -1;
}

static void ctx_free(Ctx *c)
{
    free_noise_map(c->map, c->h);
    free(c->gray_pixels);
    free(c->color_pixels);
}

/* 两条路径分别测：
 *   PATH_NOISE = fill_noise_map 单独（同 bench.c 的口径，但走的是 src/terrain.c 的真实函数）
 *   PATH_GUI   = fill_noise_map + build_pixels_copy（= GUI 的 CPU 侧总耗时，缺 UpdateTexture）
 */
#define PATH_NOISE 0
#define PATH_GUI   1

static double time_one_path(Ctx *c, int path, int octaves, float persistence, int seed)
{
    double t0, t1;
    t0 = now_ms();
    fill_noise_map(c->map, c->w, c->h, SCALE, octaves, persistence, seed);
    if (path == PATH_GUI) {
        build_pixels_copy((const float **)c->map, c->gray_pixels, c->color_pixels, c->w, c->h);
    }
    t1 = now_ms();
    return t1 - t0;
}

static double measure_median(Ctx *c, int path, int octaves, float persistence, int seed)
{
    double s[REPS];
    time_one_path(c, path, octaves, persistence, seed);          /* 预热 1 次，不计 */
    for (int i = 0; i < REPS; i++) s[i] = time_one_path(c, path, octaves, persistence, seed);
    qsort(s, REPS, sizeof(double), cmp_double);
    return s[REPS / 2];
}

int main(void)
{
    const int octs[] = {1, 2, 4, 6, 8};
    const int no = 5;
    const int res[] = {128, 256, 512};

    printf("# bench_gui_path build: gcc %d.%d.%d\n", __GNUC__, __GNUC_MINOR__, __GNUC_PATCHLEVEL__);
#if defined(__OPTIMIZE__)
    printf("# __OPTIMIZE__ = 1\n");
#else
    printf("# __OPTIMIZE__ = 0 (未开优化)\n");
#endif
    printf("# 复刻的 GUI 路径：main.c:416-434 dirty 分支 = fill_noise_map + build_pixels(main.c:121)\n");
    printf("# UpdateTexture 需要 GL 上下文，本无图形环境测不了，不计入（见 BENCH.md 说明）\n");
    printf("# SCALE=%.1f seed=%d REPS=%d(median) warmup=1\n\n", (double)SCALE, 1337, REPS);

    printf("== GUI 路径：512x512，噪声(pt,ms) vs 噪声+上色+RGBA(px,ms)，persistence=0.5 ==\n");
    printf("%-9s %10s %10s %10s %10s %10s\n",
           "octaves", "noise_ms", "pixels_ms", "gui_ms", "pixels占%", "总帧数@60fps");
    {
        Ctx full; ctx_init(&full, 512, 512);
        for (int i = 0; i < no; i++) {
            double n  = measure_median(&full, PATH_NOISE, octs[i], 0.5f, 1337);
            double g  = measure_median(&full, PATH_GUI,   octs[i], 0.5f, 1337);
            double px = g - n;
            printf("%-9d %10.3f %10.3f %10.3f %10.1f %10.2f\n",
                   octs[i], n, px, g, 100.0 * px / g, g / 16.667);
        }
        ctx_free(&full);
    }

    printf("\n== GUI 路径 x 分辨率：降分辨率方案（persistence=0.5，总耗时 gui_ms） ==\n");
    printf("%-8s", "res");
    for (int i = 0; i < no; i++) printf("%10d", octs[i]);
    printf("   <- octaves\n");
    for (int r = 0; r < 3; r++) {
        Ctx c; ctx_init(&c, res[r], res[r]);
        printf("%-8d", res[r]);
        for (int i = 0; i < no; i++) {
            double g = measure_median(&c, PATH_GUI, octs[i], 0.5f, 1337);
            printf("%10.3f", g);
        }
        printf("\n");
        ctx_free(&c);
    }

    printf("\n== 降分辨率收益：gui_ms(512) / gui_ms(res)，理论值 = (512/128)^2 = 16.00 ==\n");
    printf("%-8s", "res");
    for (int i = 0; i < no; i++) printf("%10d", octs[i]);
    printf("   <- octaves\n");
    for (int r = 0; r < 2; r++) {   /* 128, 256 */
        Ctx big, small;
        ctx_init(&big, 512, 512);
        ctx_init(&small, res[r], res[r]);
        printf("%-8d", res[r]);
        for (int i = 0; i < no; i++) {
            double gb = measure_median(&big,   PATH_GUI, octs[i], 0.5f, 1337);
            double gs = measure_median(&small, PATH_GUI, octs[i], 0.5f, 1337);
            printf("%10.2f", gb / gs);
        }
        printf("\n");
        ctx_free(&big);
        ctx_free(&small);
    }

    printf("\n说明：fill_noise_map 内部每次调用都会 init_perlin(seed) 重新洗牌 512 项表（terrain.c:84），\n");
    printf("      这是固定开销，分辨率越小占比越大，所以小图的加速比会略小于理论 16x。\n");

    return 0;
}
