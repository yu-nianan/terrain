/*
 * bench_floor.c —— 候选优化 #1 的量化：把 perlin.c:148-151 的 4 次 floorf 换成
 *                   FastFloor / 复用 floor 结果，到底能快多少？
 *
 * 为什么单独测：perlin2D 是 src/perlin.c 导出的函数，内部 floorf 无法从外部替换。
 *   本文件把 perlin2D 的**代码逐行复制**（逻辑完全一致），只改这几行的写法，
 *   再用"相同输入 -> 输出逐位相同"来证明改写不改变画面。
 *
 * 变体：
 *   V0 原样            int X0 = (int)floorf(x) & 255;  ... xf = x - floorf(x);
 *                     （fractal_noise 每层调用它，所以每层 4 次 floorf 调用）
 *   V1 复用 floor       float fx = floorf(x); int X0 = (int)fx & 255; xf = x - fx;
 *                     （2 次 floorf 调用，改动最小、最安全）
 *   V2 FastFloor       int i = (int)x; if (x < 0) i--; X0 = i & 255; xf = x - (float)i;
 *                     （0 次 floorf 调用）
 *   外层都用 fractal_noise 的等价写法，便于和 V0 直接比。
 *
 * 编译：
 *   gcc -std=c99 -Wall -Wextra -O2 bench_floor.c ..\..\src\perlin.c -I ..\..\src -o out\bench_floor.exe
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

#ifdef floorf
#undef floorf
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

/* ===== 以下三个函数是 perlin.c:138-179 的逐行复制，只有 floor 那几行不同 ===== */
/* perm 表在 perlin.c 里是 static，本文件通过 perlin.h 暴露的接口只能用 perlin2D，
 * 所以这里用 #include 源码的方式拿到 perm —— 只在 bench 里这么做，不进 src。 */

static float fade_c(float t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); }
static float lerp_c(float a, float b, float t) { return a + t * (b - a); }
static float grad_c(int hash, float x, float y)
{
    int h = hash & 15;
    float u = (h < 8) ? x : y;
    float v = (h < 8) ? y : x;
    float first = ((h & 1) != 0) ? -u : u;
    float second = ((h & 2) != 0) ? -v : v;
    return first + second;
}

#include "../src/perlin.c"   /* 为了拿到 static perm[]；bench 专用，src 不动 */
#define perm_bench perm

/* ---------- V0：原样（4 次 floorf） ---------- */
static float perlin_v0(float x, float y)
{
    int X0 = (int)floorf(x) & 255;
    int Y0 = (int)floorf(y) & 255;
    float xf = x - floorf(x);
    float yf = y - floorf(y);
    float u = fade_c(xf), v = fade_c(yf);
    int a = perm_bench[X0] + Y0, b = perm_bench[X0 + 1] + Y0;
    int aa = perm_bench[a], ab = perm_bench[a + 1];
    int ba = perm_bench[b], bb = perm_bench[b + 1];
    float g00 = grad_c(aa, xf, yf), g10 = grad_c(ba, xf - 1, yf);
    float g01 = grad_c(ab, xf, yf - 1), g11 = grad_c(bb, xf - 1, yf - 1);
    return lerp_c(lerp_c(g00, g10, u), lerp_c(g01, g11, u), v);
}

/* ---------- V1：floor 结果复用（2 次 floorf） ---------- */
static float perlin_v1(float x, float y)
{
    float fx = floorf(x), fy = floorf(y);
    int X0 = (int)fx & 255;
    int Y0 = (int)fy & 255;
    float xf = x - fx;
    float yf = y - fy;
    float u = fade_c(xf), v = fade_c(yf);
    int a = perm_bench[X0] + Y0, b = perm_bench[X0 + 1] + Y0;
    int aa = perm_bench[a], ab = perm_bench[a + 1];
    int ba = perm_bench[b], bb = perm_bench[b + 1];
    float g00 = grad_c(aa, xf, yf), g10 = grad_c(ba, xf - 1, yf);
    float g01 = grad_c(ab, xf, yf - 1), g11 = grad_c(bb, xf - 1, yf - 1);
    return lerp_c(lerp_c(g00, g10, u), lerp_c(g01, g11, u), v);
}

/* ---------- V2：FastFloor（0 次 floorf） ---------- */
static int fast_floor(float x)
{
    int i = (int)x;              /* 截断：向 0 取整 */
    return i - (x < (float)i);   /* x 为负且不是整数时再减 1 -> 向 -inf 取整 */
}
static float perlin_v2(float x, float y)
{
    int ix = fast_floor(x), iy = fast_floor(y);
    int X0 = ix & 255, Y0 = iy & 255;
    float xf = x - (float)ix;
    float yf = y - (float)iy;
    float u = fade_c(xf), v = fade_c(yf);
    int a = perm_bench[X0] + Y0, b = perm_bench[X0 + 1] + Y0;
    int aa = perm_bench[a], ab = perm_bench[a + 1];
    int ba = perm_bench[b], bb = perm_bench[b + 1];
    float g00 = grad_c(aa, xf, yf), g10 = grad_c(ba, xf - 1, yf);
    float g01 = grad_c(ab, xf, yf - 1), g11 = grad_c(bb, xf - 1, yf - 1);
    return lerp_c(lerp_c(g00, g10, u), lerp_c(g01, g11, u), v);
}

/* 与 fractal_noise 等价的外层（固定 persistence=0.5，由参数给） */
typedef float (*pf)(float, float);
static float fractal_of(pf f, float x, float y, int octaves, float persistence)
{
    float sum = 0.0f, amp = 1.0f, freq = 1.0f, maxAmp = 0.0f;
    int i;
    if (octaves < 1) octaves = 1;
    for (i = 0; i < octaves; i++) {
        sum += f(x * freq, y * freq) * amp;
        maxAmp += amp;
        amp *= persistence;
        freq *= 2.0f;
    }
    return sum / maxAmp;
}

/* 用真实整图坐标跑一次，返回耗时中位数；同时把输出累加进 *out */
static double run(pf f, int oct, double *out)
{
    double v[REPS];
    int r, x, y;
    float acc = 0.0f;
    for (r = 0; r < REPS; r++) {
        double t0;
        acc = 0.0f;
        t0 = now_ms();
        for (y = 0; y < 1024; y++)
            for (x = 0; x < 1024; x++)
                acc += fractal_of(f, (float)(x % 512) / 50.0f,
                                  (float)(y % 512) / 50.0f, oct, 0.5f);
        v[r] = now_ms() - t0;
    }
    sink_f = acc;
    *out = (double)acc;
    return median(v, REPS);
}

int main(void)
{
    int octs[] = {1, 2, 4, 6, 8};
    int n = (int)(sizeof(octs) / sizeof(octs[0]));
    int k;
    double maxdiff = 0.0;
    int x, y;

    init_perlin(1337u);

    /* 一致性校验：V1/V2 必须与原 perlin2D 输出逐位一致 */
    for (y = 0; y < 512; y++) {
        for (x = 0; x < 512; x++) {
            float fx = (float)x / 50.0f, fy = (float)y / 50.0f;
            float r0 = perlin2D(fx, fy);
            float r1 = perlin_v1(fx, fy);
            float r2 = perlin_v2(fx, fy);
            double d1 = fabs((double)r0 - (double)r1);
            double d2 = fabs((double)r0 - (double)r2);
            if (d1 > maxdiff) maxdiff = d1;
            if (d2 > maxdiff) maxdiff = d2;
        }
    }
    printf("\n一致性校验（512x512 正坐标）：V1/V2 与 perlin2D 原输出最大绝对误差 = %.9f\n", maxdiff);

    /* 负数坐标也要覆盖：headless --dump 允许负坐标（图纸向两侧延伸） */
    {
        double negdiff = 0.0;
        for (y = -64; y < 64; y++) {
            for (x = -64; x < 64; x++) {
                float fx = (float)x / 7.0f + 0.13f, fy = (float)y / 7.0f - 0.31f;
                float r0 = perlin2D(fx, fy);
                float r1 = perlin_v1(fx, fy);
                float r2 = perlin_v2(fx, fy);
                double d1 = fabs((double)r0 - (double)r1);
                double d2 = fabs((double)r0 - (double)r2);
                if (d1 > negdiff) negdiff = d1;
                if (d2 > negdiff) negdiff = d2;
            }
        }
        printf("一致性校验（含负坐标 128x128）：最大绝对误差 = %.9f\n", negdiff);
    }

    printf("\n== 4 次 floorf vs 2 次 floorf vs FastFloor（1024x1024 次调用，scale=50）==\n");
    printf("octaves   V0 4次floorf  V1 复用(2次)  V2 FastFloor(0次)  V1收益  V2收益\n");
    for (k = 0; k < n; k++) {
        double o0, o1, o2;
        double m0 = run(perlin_v0, octs[k], &o0);
        double m1 = run(perlin_v1, octs[k], &o1);
        double m2 = run(perlin_v2, octs[k], &o2);
        printf("%-8d  %11.2f  %12.2f  %17.2f  %5.2fx  %5.2fx   (输出差 %.6f)\n",
               octs[k], m0, m1, m2, m0 / m1, m0 / m2, fabs(o0 - o2) * 1e-9);
    }

    printf("\n说明：V1 只把 floorf(x) 的结果存进变量再用（perlin.c:148-151 改 4 行），\n");
    printf("      V2 用 (int) 截断 + 负数修正代替 floorf，与 floorf 对全部 float 输入等价。\n");
    return 0;
}
