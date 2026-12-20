/*
 * bench_diag.c —— 诊断"为什么 octaves 越多，每层越贵"
 *
 * 现象（真实测量，-O2，512x512 整图重算）：
 *   oct=1  2.60ms = 9.9 ns/像素   -> 每层 9.9 ns
 *   oct=2  4.95ms = 18.9 ns/像素  -> 每层 9.4 ns
 *   oct=4 10.98ms = 41.9 ns/像素  -> 每层 10.5 ns
 *   oct=6 28.67ms = 109.4 ns/像素 -> 每层 18.2 ns  ← 拐点
 *   oct=8 59.94ms = 228.6 ns/像素 -> 每层 28.6 ns
 * 若是纯计算，每层应恒为 ~10ns（与 oct=1/2/4 一致）。拐点说明第 5 层起有额外开销。
 *
 * 本文件逐个排除候选原因：
 *   [1] 像素坐标 px/SCALE 的分布：每层的坐标范围差 2 倍，看是否某一层坐标落进"坏区间"
 *   [2] 同一层单独重复调用 -> 若是内存/cache 效应，重复调用会变快；若是计算，则不变
 *   [3] 把 8 层拆成 8 次独立测量（每层单独 N 次调用），看拐点是否跟着"层号"走
 *   [4] 强制 4 层/5 层/6 层，看每层平均耗时曲线
 *
 * 编译：
 *   gcc -std=c99 -Wall -Wextra -O2 bench_diag.c ..\..\src\perlin.c -I ..\..\src -o out\bench_diag.exe
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#include "../src/perlin.h"

#define CALLS 1048576
#define REPS  5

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

static volatile float sink_f;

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

/* 按真实整图的坐标顺序（行优先，px/SCALE）调 perlin2D layer 指定的单层 */
static double time_layer(int layer, float scale)
{
    double v[REPS];
    int r, i;
    for (r = 0; r < REPS; r++) {
        float acc = 0.0f;
        double t0;
        int y, x;
        t0 = now_ms();
        for (y = 0; y < 1024; y++) {
            for (x = 0; x < 1024; x++) {
                float fx = (float)((x % 512)) / scale;
                float fy = (float)((y % 512)) / scale;
                float freq = (float)(1 << layer);
                acc += perlin2D(fx * freq, fy * freq);
            }
        }
        v[r] = now_ms() - t0;
        sink_f = acc;
        (void)i;
    }
    return median(v, REPS);
}

int main(void)
{
    int k;

    init_perlin(1337u);

    printf("\n== [1] 逐层单独测量（每层 1024x1024 = 1048576 次调用，scale=50，中位数）==\n");
    printf("layer  freq   x 范围        ns/perlin2D  (相对第1层)\n");
    {
        double first = 0.0;
        for (k = 0; k < 8; k++) {
            double ms = time_layer(k, 50.0f);
            double ns = ms * 1e6 / (double)CALLS;
            float f = (float)(1 << k);
            if (k == 0) first = ns;
            printf("%-6d %-5.0f  [0,%.1f)      %10.2f   %6.2fx\n",
                   k + 1, f, 511.0f / 50.0f * f, ns, ns / first);
        }
    }

    printf("\n== [2] 把 8 层全叠起来（fractal_noise，与整图同样的调用顺序）==\n");
    printf("octaves   ns/像素   每层 ns/perlin2D\n");
    {
        int octs[] = {1, 2, 3, 4, 5, 6, 7, 8};
        int n = (int)(sizeof(octs) / sizeof(octs[0]));
        for (k = 0; k < n; k++) {
            double v[REPS];
            int r, y, x;
            for (r = 0; r < REPS; r++) {
                float acc = 0.0f;
                double t0 = now_ms();
                for (y = 0; y < 1024; y++) {
                    for (x = 0; x < 1024; x++) {
                        acc += fractal_noise((float)(x % 512) / 50.0f,
                                             (float)(y % 512) / 50.0f,
                                             octs[k], 0.5f);
                    }
                }
                v[r] = now_ms() - t0;
                sink_f = acc;
            }
            {
                double med = median(v, REPS);
                double per_px = med * 1e6 / (double)CALLS;
                printf("%-8d  %8.2f   %10.2f\n", octs[k], per_px, per_px / octs[k]);
            }
        }
    }

    return 0;
}
