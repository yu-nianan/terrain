/*
 * bench_opt.c —— 候选优化（只用公开 API，不改 src/）：坐标字符串化
 *
 * 背景（见 BENCH.md 第 4 节的实测）：
 *   fractal_noise 内部对每层算 x*freq，于是层号越大坐标量级越大；
 *   而 perlin2D 里 grad() 的 ?: 分支在整图那种 x、y 各自递增的输入上
 *   分支预测失败率变高，实测 perlin2D 从 8 ns 涨到 21~28 ns。
 *
 * 本测试验证一个**不修改 src/** 的替代方案：
 *   把噪声求值点整体取模（x -= 256*floor(x/256)），
 *   perlin2D 对整数格点坐标是严格周期 256 的（perm 表长度 256，代码里 & 255），
 *   所以取模**不改变任何像素的值**，但坐标量级永远落在 [0,256)，分支行为可预测。
 *
 * 对照：
 *   A) 现在 GUI 的算法：直接 fractal_noise(px/SCALE, py/SCALE, oct, pers)
 *   B) 优化后：先对 px/SCALE、py/SCALE 取模 256，再调 fractal_noise
 * 用真实 512x512 整图、逐像素比较两者输出（必须完全一致）。
 *
 * 编译：
 *   gcc -std=c99 -Wall -Wextra -O2 bench_opt.c ..\..\src\perlin.c -I ..\..\src -o out\bench_opt.exe
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#include "../src/perlin.h"

#define W 512
#define MAPH 512
#define SCALE 50.0f
#define REPS 5

#ifdef _WIN32
#  include <windows.h>
static double now_ms(void)
{
    static LARGE_INTEGER freq;
    static int inited = 0;
    LARGE_INTEGER c;
    if (!inited) { QueryPerformanceFrequency(&freq); inited = 1; }
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)freq.QuadPart;
}
#else
#  include <time.h>
static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}
#endif

static int cmp_d(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x < y) ? -1 : (x > y);
}
static double median(double *v, int n)
{
    qsort(v, (size_t)n, sizeof(double), cmp_d);
    return v[n / 2];
}

/* 把坐标折回 [0, 256)：perlin2D 对整数格点坐标的周期恰好是 256 */
static float wrap256(float v)
{
    return v - 256.0f * floorf(v * (1.0f / 256.0f));
}

static void fill_a(float **m, int oct, float pers)
{
    int y, x;
    for (y = 0; y < MAPH; y++)
        for (x = 0; x < W; x++)
            m[y][x] = fractal_noise((float)x / SCALE, (float)y / SCALE, oct, pers);
}

static void fill_b(float **m, int oct, float pers)
{
    int y, x;
    for (y = 0; y < MAPH; y++)
        for (x = 0; x < W; x++)
            m[y][x] = fractal_noise(wrap256((float)x / SCALE), wrap256((float)y / SCALE), oct, pers);
}

int main(void)
{
    float **ma = (float **)malloc(sizeof(float *) * MAPH);
    float **mb = (float **)malloc(sizeof(float *) * MAPH);
    int octs[] = {1, 2, 4, 6, 8};
    int no = (int)(sizeof(octs) / sizeof(octs[0]));
    int o, r, y;

    for (y = 0; y < MAPH; y++) { ma[y] = (float *)malloc(sizeof(float) * W); mb[y] = (float *)malloc(sizeof(float) * W); }
    init_perlin(1337u);

    printf("\n== 优化前后：512x512 整图重算耗时（persistence=0.5, scale=50）==\n");
    printf("octaves   A 现算法 ms   B 坐标取模 ms   加速比   两图最大差异\n");
    for (o = 0; o < no; o++) {
        double ta[REPS], tb[REPS];
        double md = 0.0;
        int x;
        fill_a(ma, octs[o], 0.5f);
        fill_b(mb, octs[o], 0.5f);
        for (y = 0; y < MAPH; y++)
            for (x = 0; x < W; x++) {
                double d = fabs((double)ma[y][x] - (double)mb[y][x]);
                if (d > md) md = d;
            }
        for (r = 0; r < REPS; r++) {
            double t0 = now_ms();
            fill_a(ma, octs[o], 0.5f);
            ta[r] = now_ms() - t0;
            t0 = now_ms();
            fill_b(mb, octs[o], 0.5f);
            tb[r] = now_ms() - t0;
        }
        {
            double mA = median(ta, REPS), mB = median(tb, REPS);
            printf("%-8d  %12.3f  %14.3f  %7.2fx   %.9f\n", octs[o], mA, mB, mA / mB, md);
        }
    }
    printf("\n说明：取模后的坐标范围永远是 [0,256)，但 perlin2D 的 perm 表以 256 为周期，\n");
    printf("      所以两图**逐像素相同**（最大差异应为 0）。收益来自分支行为可预测。\n");
    return 0;
}
