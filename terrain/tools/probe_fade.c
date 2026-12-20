/*
 * probe_fade.c —— 诊断用小程序（不进交付清单，只给报告做证据）
 *
 * 要回答的问题：
 *   checks.c 的 Grid-fade-deriv 在 src/perlin.c 上量到 |d2|≈8，到底是：
 *     (A) src 的 fade 写错了？ 还是
 *     (B) 这个"格点处二阶差分"测法本身就会量到非零值？
 *
 * 做法：
 *   把 perlin.c 原样 #include 进来（不改 src），
 *   再在同一个进程里写一份"除 fade 外逐行相同"的对照实现，
 *   fade 分别用 quintic（同 src）、cubic（3t^2-2t^3）、linear（t）。
 *   用同一套测法量三者，数值对比就能分辨 A / B。
 *
 * 编译：gcc -std=c99 -O2 -I ..\src probe_fade.c -o out\probe_fade.exe -lm
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

/* ---------- 对照实现（和 perlin.c 逐行一致，只把 fade 做成参数） ---------- */
static int c_perm[512];
static unsigned int c_lcg = 1u;

static unsigned int c_lcg_next(void)
{
    c_lcg = c_lcg * 1103515245u + 12345u;
    return (c_lcg >> 16) & 0x7fffu;
}

static void c_init(unsigned int seed)
{
    int i;
    if (seed == 0u) seed = 1u;
    c_lcg = seed;
    for (i = 0; i < 256; i++) c_perm[i] = i;
    for (i = 255; i > 0; i--) {
        int j = (int)(c_lcg_next() % (unsigned int)(i + 1));
        int t = c_perm[i]; c_perm[i] = c_perm[j]; c_perm[j] = t;
    }
    for (i = 0; i < 256; i++) c_perm[i + 256] = c_perm[i];
}

static float c_fade_quintic(float t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); }
static float c_fade_cubic(float t)   { return t * t * (3.0f - 2.0f * t); }
static float c_lerp(float a, float b, float t) { return a + t * (b - a); }

static float c_grad(int hash, float x, float y)
{
    int h = hash & 15;
    float u = (h < 8) ? x : y;
    float v = (h < 8) ? y : x;
    return (((h & 1) != 0) ? -u : u) + (((h & 2) != 0) ? -v : v);
}

/* mode: 0 = quintic, 1 = cubic, 2 = linear */
static float c_perlin(float x, float y, int mode)
{
    int X0 = (int)floorf(x) & 255;
    int Y0 = (int)floorf(y) & 255;
    float xf = x - floorf(x);
    float yf = y - floorf(y);
    float u, v, g00, g10, g01, g11;
    int a, b, aa, ab, ba, bb;

    if (mode == 0)      { u = c_fade_quintic(xf); v = c_fade_quintic(yf); }
    else if (mode == 1) { u = c_fade_cubic(xf);   v = c_fade_cubic(yf); }
    else                { u = xf;                 v = yf; }

    a = c_perm[X0] + Y0;
    b = c_perm[X0 + 1] + Y0;
    aa = c_perm[a]; ab = c_perm[a + 1];
    ba = c_perm[b]; bb = c_perm[b + 1];

    g00 = c_grad(aa, xf, yf);
    g10 = c_grad(ba, xf - 1, yf);
    g01 = c_grad(ab, xf, yf - 1);
    g11 = c_grad(bb, xf - 1, yf - 1);

    return c_lerp(c_lerp(g00, g10, u), c_lerp(g01, g11, u), v);
}

/* ---------- src 版本（原样 include；src 里的 static 名会在这里可见） ---------- */
#include "perlin.c"

/* ---------- 测量 ---------- */

/* 单侧二阶差分（前向三点），x0 是格点。h 不能太小，否则 float 舍入吃掉差分。 */
static float src_side_d2(float x0, float y, float h)
{
    return (perlin2D(x0 + 2.0f * h, y) - 2.0f * perlin2D(x0 + h, y) + perlin2D(x0, y)) / (h * h);
}

static float ref_side_d2(float x0, float y, float h, int mode)
{
    return (c_perlin(x0 + 2.0f * h, y, mode) - 2.0f * c_perlin(x0 + h, y, mode) + c_perlin(x0, y, mode)) / (h * h);
}

/* 中心二阶差分，用于格内 / 格线两侧 */
static float src_center_d2(float x, float y, float h)
{
    return (perlin2D(x + h, y) - 2.0f * perlin2D(x, y) + perlin2D(x - h, y)) / (h * h);
}

static float ref_center_d2(float x, float y, float h, int mode)
{
    return (c_perlin(x + h, y, mode) - 2.0f * c_perlin(x, y, mode) + c_perlin(x - h, y, mode)) / (h * h);
}

int main(void)
{
    const char *names[3] = {"quintic (同 src)", "cubic 3t^2-2t^3", "linear t"};
    float hs[3] = {1e-3f, 1e-2f, 3e-2f};
    int hi, mode, i;

    init_perlin(1337u);
    c_init(1337u);

    printf("=== probe_fade: src 实现 vs 只换 fade 的对照实现 ===\n\n");

    /* (1) 格点处：单侧二阶差分。若 src 真是 quintic，应与对照 quintic 一致、与 cubic 不同。 */
    for (hi = 0; hi < 3; hi++) {
        float h = hs[hi];
        printf("--- (1) 格点处单侧二阶差分，h=%-6g  （max|x0| 范围 -250..249）---\n", (double)h);
        for (mode = 0; mode < 3; mode++) {
            float wsrc = 0.0f, wref = 0.0f;
            for (i = 0; i < 500; i++) {
                float x0 = (float)(-250 + i);
                float a = fabsf(src_side_d2(x0, 0.5f, h));
                float b = fabsf(ref_side_d2(x0, 0.5f, h, mode));
                if (a > wsrc) wsrc = a;
                if (b > wref) wref = b;
            }
            printf("  src=%.4f   对照[%s]=%.4f\n", (double)wsrc, names[mode], (double)wref);
        }
        printf("\n");
    }

    /* (2) 跨格线的曲率突变：f''(0-) 与 f''(0+) 的差。这是"十字纹"的直接来源。 */
    printf("--- (2) 跨格线二阶导数跳变 |f''(0+) - f''(0-)|，h=1e-2 ---\n");
    for (mode = 0; mode < 3; mode++) {
        float wsrc = 0.0f, wref = 0.0f;
        for (i = 0; i < 500; i++) {
            float x0 = (float)(-250 + i), y = 0.5f, h = 1e-2f;
            float right_s = fabsf(src_side_d2(x0, y, h));
            float left_s  = fabsf(src_side_d2(x0 - 3.0f * h, y, h));
            float right_r = fabsf(ref_side_d2(x0, y, h, mode));
            float left_r  = fabsf(ref_side_d2(x0 - 3.0f * h, y, h, mode));
            if (fabsf(right_s - left_s) > wsrc) wsrc = fabsf(right_s - left_s);
            if (fabsf(right_r - left_r) > wref) wref = fabsf(right_r - left_r);
        }
        printf("  src跳变=%.4f   对照[%s]跳变=%.4f\n", (double)wsrc, names[mode], (double)wref);
    }
    printf("\n");

    /* (3) 格内剖面：t∈[0.05,0.95] 上连续二阶导数的最大值（纯格内，不跨格线）。
     *     这一项三者都非 0 —— 说明"格点附近有曲率"是 Perlin 的正常现象，
     *     不能拿"格点处二阶差分 == 0"当判据。 */
    printf("--- (3) 格内 max|f''| (t∈[0.05,0.95], y=0.5, h=1e-3)，含格点邻域的过渡 ---\n");
    for (mode = 0; mode < 3; mode++) {
        float wsrc = 0.0f, wref = 0.0f;
        float t;
        for (t = 0.0f; t <= 1.0f; t += 0.002f) {
            float a = fabsf(src_center_d2(t, 0.5f, 1e-3f));
            float b = fabsf(ref_center_d2(t, 0.5f, 1e-3f, mode));
            if (a > wsrc) wsrc = a;
            if (b > wref) wref = b;
        }
        printf("  src=%.4f   对照[%s]=%.4f\n", (double)wsrc, names[mode], (double)wref);
    }
    printf("\n");

    /* (4) 直接对比 fade 函数本身的三阶/二阶行为：用 src 内部 static fade 不可见？——
     *     src 的 fade 是 static，但本文件 include 了 perlin.c，所以可以直接调用。 */
    printf("--- (4) fade 函数本身 (直接调用 src 里的 static fade) ---\n");
    {
        float t;
        printf("        t      src_fade     quintic_analytic  cubic        linear\n");
        for (t = 0.0f; t <= 1.0001f; t += 0.125f) {
            printf("   %6.3f   %.6f     %.6f         %.6f     %.6f\n",
                   (double)t, (double)fade(t),
                   (double)c_fade_quintic(t), (double)c_fade_cubic(t), (double)t);
        }
        {
            float h = 1e-3f;
            float d2_src_0 = (fade(h) - 2.0f * fade(0.0f) + fade(-h)) / (h * h);
            float d2_src_1 = (fade(1.0f + h) - 2.0f * fade(1.0f) + fade(1.0f - h)) / (h * h);
            printf("  fade 端点二阶导数: src fade''(0)=%.3f  fade''(1)=%.3f  (quintic 应为 0/0, cubic 为 +6/-6)\n",
                   (double)d2_src_0, (double)d2_src_1);
        }
    }
    return 0;
}
