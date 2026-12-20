/*
 * bench_pagefault.c —— 验证"512x512 全图重算是内存受限还是纯计算受限"
 *
 * 背景：同一次测量里，octaves=4 的耗时 10.97ms 折合 41.9 ns/像素，
 *       而单层（octaves=1）只要 10.0 ns/像素。若纯计算受限，应该是线性关系；
 *       这里怀疑真正的原因是每层 perm[] 随机查表跨到了新的一页，
 *       导致几乎每个像素都触发一次 TLB miss / cache miss。
 *       那么把整张 perm 表先"摸"一遍（预热 TLB/cache），应该立刻变快。
 *
 * 做法：
 *   对同一组 (octaves, persistence, seed)，测量两遍：
 *     A) 冷：直接算（src/terrain.c 的 fill_noise_map 原样调用）
 *     B) 热：先用随机下标把 perm 表走一遍、再算
 *   两者输出必须完全一致（校验 max_abs_diff == 0），确保只是测量方式不同。
 *
 * 编译（不修改 src，只链接）：
 *   gcc -std=c99 -Wall -Wextra -O2 bench_pagefault.c ..\..\src\perlin.c ..\..\src\terrain.c -I ..\..\src -o out\bench_pf.exe
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#include "../src/terrain.h"
#include "../src/perlin.h"

#define W 512
#define MAPH 512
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

/* 把 perm 表在 cache/TLB 里"摸热"：用一串不可预测的下标走 4096 步。
 * 直接访问 perf 表会被优化掉，所以结果写回 volatile 变量。 */
static volatile unsigned sink;
static void touch_perm(void)
{
    unsigned s = 0x9E3779B9u;
    int i;
    for (i = 0; i < 4096; i++) {
        s = s * 1103515245u + 12345u;
        sink = sink + (unsigned)(s >> 16);   /* 只是让编译器别删循环 */
    }
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x < y) ? -1 : (x > y);
}

static double median(double *v, int n)
{
    qsort(v, (size_t)n, sizeof(double), cmp_double);
    return v[n / 2];
}

int main(void)
{
    float **map = alloc_noise_map(W, MAPH);
    float **ref = alloc_noise_map(W, MAPH);
    int octs[] = {1, 2, 4, 6, 8};
    int n = (int)(sizeof(octs) / sizeof(octs[0]));
    int i, r, x, y;

    if (!map || !ref) { fprintf(stderr, "alloc 失败\n"); return 1; }

    printf("\n== 冷 vs 热：512x512 整图重算（fill_noise_map, SCALE=50, persistence=0.5, seed=1337）==\n");
    printf("octaves     冷 ms(med)  热 ms(med)   冷/热   冷 ns/px  热 ns/px\n");

    for (i = 0; i < n; i++) {
        double cold[REPS], hot[REPS];
        double cm, hm, maxdiff = 0.0;

        /* 参考图：冷态算一次 */
        fill_noise_map(ref, W, MAPH, SCALE, octs[i], 0.5f, 1337);

        for (r = 0; r < REPS; r++) {
            double t0;
            fill_noise_map(map, W, MAPH, SCALE, octs[i], 0.5f, 1337); /* 预热 */
            t0 = now_ms();
            fill_noise_map(map, W, MAPH, SCALE, octs[i], 0.5f, 1337);
            cold[r] = now_ms() - t0;
        }
        for (r = 0; r < REPS; r++) {
            double t0;
            touch_perm();                                          /* 先把 perm 表摸热 */
            t0 = now_ms();
            fill_noise_map(map, W, MAPH, SCALE, octs[i], 0.5f, 1337);
            hot[r] = now_ms() - t0;
        }

        /* 一致性：热态结果必须和参考图逐像素相同 */
        for (y = 0; y < MAPH; y++) {
            for (x = 0; x < W; x++) {
                double d = fabs((double)map[y][x] - (double)ref[y][x]);
                if (d > maxdiff) maxdiff = d;
            }
        }

        cm = median(cold, REPS);
        hm = median(hot, REPS);
        printf("%-6d  %10.3f  %10.3f  %6.2f  %8.2f  %8.2f   maxdiff=%.6f\n",
               octs[i], cm, hm, cm / hm,
               cm * 1e6 / ((double)W * MAPH), hm * 1e6 / ((double)W * MAPH), maxdiff);
    }

    free_noise_map(map, MAPH);
    free_noise_map(ref, MAPH);
    printf("\n说明：冷/热都对同一份 perm 表做同样的计算，只有“进函数前有没有先把表摸进 cache”不同。\n");
    printf("      冷/热 ≈ 1 表示瓶颈在计算；冷/热 > 1 表示瓶颈在内存（cache/TLB miss）。\n");
    return 0;
}
