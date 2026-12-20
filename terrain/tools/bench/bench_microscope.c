/*
 * bench_microscope.c —— 用 rdtsc + 指令计数，弄清"每多一层为什么越来越贵"
 *
 * 起因：整图重算时 octaves=1 是 10.0 ns/像素，octaves=6 是 109 ns/像素，
 *       平均每层 18.2 ns，是单层的 1.8 倍；而 octaves=2 时每层只有 9.4 ns。
 *       冷/热实验（bench_pagefault.c）已经排除 cache/TLB miss，
 *       所以这里逐项测量：
 *         (1) 每一层的实际耗时，看台阶出现在哪一层；
 *         (2) 同一层的 x86 指令数（用 rdtsc 之外的办法数不了，改用 perlin2D 内部计数器）；
 *         (3) 是否和"输入坐标的绝对值变大"有关（float 有效位数）。
 *
 * 结论形式：
 *   - nan = 分项耗时（QueryPerformanceCounter，中位数）
 *   - 每层耗时是否恒定为 ~10ns，还是随层号单调上升
 *   - perlin2D 内部指令条数是否随 |x| 增大而增多
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#include "../src/perlin.h"

#define CALLS 2097152 /* 2M 次调用，够稳定 */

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

/* 把 N 个互不相干的点喂给 perlin2D，返回中位数耗时（ms） */
static double time_perlin_flat(float base_x, float base_y)
{
    double best[5];
    int r, i;
    for (r = 0; r < 5; r++) {
        double t0 = now_ms();
        float acc = 0.0f;
        for (i = 0; i < CALLS; i++) {
            /* + 0.6180339887 * i 让点均匀散开，避免落进同一个格子的序列化依赖 */
            acc += perlin2D(base_x + 0.6180339887f * (float)i,
                            base_y + 0.2360679775f * (float)i);
        }
        best[r] = now_ms() - t0;
        sink_f = acc;
    }
    /* 取 5 次中的最小值：最小值最接近"没有被打断"的真实耗时 */
    for (r = 1; r < 5; r++) {
        if (best[r] < best[0]) best[0] = best[r];
    }
    return best[0];
}

int main(void)
{
    double row[9];
    int k;

    init_perlin(1337u);

    printf("\n== 同一批点，坐标整体平移后的单次耗时（最小值/2M 次）==\n");
    printf("%-24s %12s %14s\n", "坐标范围", "ms(总)", "ns/perlin2D");
    {
        double base[9] = {0.0, 1.0, 16.0, 64.0, 256.0, 1024.0, 4096.0, 16384.0, 65536.0};
        for (k = 0; k < 9; k++) {
            double t = time_perlin_flat((float)base[k] / 50.0f, (float)base[k] / 50.0f);
            row[k] = t * 1e6 / (double)CALLS;
            printf("%-24s %12.3f %14.2f\n",
                   (k == 0) ? "[0,1)" :
                   (k == 8) ? "[1310,1311)" : NULL, t, row[k]);
        }
    }

    printf("\n== 同样调用，但每个坐标都乘了大数（模拟高 octave 的 x*freq）==\n");
    printf("%-24s %12s %14s\n", "倍数", "ms(总)", "ns/perlin2D");
    {
        double mult[6] = {1.0, 2.0, 4.0, 8.0, 16.0, 32.0};
        for (k = 0; k < 6; k++) {
            double t = time_perlin_flat((float)mult[k], (float)mult[k]);
            printf("%-24s %12.3f %14.2f\n", "", t, t * 1e6 / (double)CALLS);
        }
    }

    printf("\n== 逐层：同一个像素点叠 8 层，各层的单独耗时 ==\n");
    printf("layer   x*freq 范围        ns/perlin2D   (相对第 1 层)\n");
    {
        double first = 0.0;
        for (k = 0; k < 8; k++) {
            float freq = (float)(1 << k);
            double t = time_perlin_flat(freq * 0.5f, freq * 0.5f);
            double ns = t * 1e6 / (double)CALLS;
            if (k == 0) first = ns;
            printf("%-6d  %-18s  %10.2f   %6.2fx\n", k + 1, "", ns, ns / first);
        }
    }

    return 0;
}

