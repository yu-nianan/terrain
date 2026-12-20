/*
 * probe_grad2.c —— 交叉验证 grad 方向数 + 量化"只有 4 个对角方向"的实际影响
 *
 * 方法 A（数值）：随机取格内点 (xf,yf)，算 grad(h,xf,yf)，
 *                 把 16 个 h 的结果去重 —— 这是"点积值"层面的方向数。
 * 方法 B（拟合）：对 16 个 h 各采样大量 (xf,yf)，用最小二乘拟合出 (gx,gy)。
 * 方法 C（真实影响）：用 src 的 perlin2D 实际测量：
 *                 - 沿 x 轴 / 沿 y 轴 / 沿对角线 的 1D 剖面峰值（对角方向意味着轴向剖面必然很弱）
 *                 - 与 Hastings 8 方向梯度版本的峰值/均值对比
 */
#include <stdio.h>
#include <math.h>

#include "perlin.h"

static float grad_src(int hash, float x, float y)
{
    int h = hash & 15;
    float u = (h < 8) ? x : y;
    float v = (h < 8) ? y : x;
    float first  = ((h & 1) != 0) ? -u : u;
    float second = ((h & 2) != 0) ? -v : v;
    return first + second;
}

/* Hastings 版 2D 标准梯度：8 个方向，对角已归一化到 1/sqrt(2) */
static const float HAST_G[8][2] = {
    { 0.70710677f,  0.70710677f}, {-0.70710677f,  0.70710677f},
    { 0.70710677f, -0.70710677f}, {-0.70710677f, -0.70710677f},
    { 1.0f,         0.0f},        {-1.0f,         0.0f},
    { 0.0f,         1.0f},        { 0.0f,        -1.0f}
};
static float grad_hast(int hash, float x, float y)
{
    const float *g = HAST_G[hash & 7];
    return g[0] * x + g[1] * y;
}

static float fade_q(float t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); }
static float lerp_q(float a, float b, float t) { return a + t * (b - a); }

/* 用指定 grad 重写一份 perlin2D，用来做 A/B 对比（不改 src） */
static int perm_copy[512];
static void grab_perm(void)
{
    /* src 没有暴露 perm，这里用 perlin2D 在格点的可观测性重建不现实，
       改用独立 LCG 生成一份排列，只用于"两种 grad 的对比" */
    int i, tmp;
    unsigned int st = 1337u;
    for (i = 0; i < 256; i++) perm_copy[i] = i;
    for (i = 255; i > 0; i--) {
        st = st * 1664525u + 1013904223u;
        tmp = (int)((st >> 16) & 0x7fff) % (i + 1);
        { int s = perm_copy[i]; perm_copy[i] = perm_copy[tmp]; perm_copy[tmp] = s; }
    }
    for (i = 0; i < 256; i++) perm_copy[i + 256] = perm_copy[i];
}

static float perlin_with(float (*g)(int, float, float), float x, float y)
{
    int X0 = (int)floorf(x) & 255, Y0 = (int)floorf(y) & 255;
    float xf = x - floorf(x), yf = y - floorf(y);
    int a = perm_copy[X0] + Y0, b = perm_copy[X0 + 1] + Y0;
    int aa = perm_copy[a], ab = perm_copy[a + 1];
    int ba = perm_copy[b], bb = perm_copy[b + 1];
    float u = fade_q(xf), v = fade_q(yf);
    float x1 = lerp_q(g(aa, xf, yf), g(ba, xf - 1, yf), u);
    float x2 = lerp_q(g(ab, xf, yf - 1), g(bb, xf - 1, yf - 1), u);
    return lerp_q(x1, x2, v);
}

int main(void)
{
    int h, i;
    printf("=== A) 数值去重：grad(h, 0.37, 0.61) 的 16 个结果 ===\n");
    {
        float vals[16];
        int uniq = 0;
        for (h = 0; h < 16; h++) vals[h] = grad_src(h, 0.37f, 0.61f);
        for (h = 0; h < 16; h++) {
            int dup = 0;
            for (i = 0; i < h; i++) if (vals[i] == vals[h]) { dup = 1; break; }
            if (!dup) uniq++;
            printf("  h=%2d grad=%+.4f %s\n", h, (double)vals[h], dup ? "(重复)" : "(新)");
        }
        printf("  => 唯一取值个数 = %d\n", uniq);
    }

    printf("\n=== B) 最小二乘拟合每个 h 的 (gx,gy) ===\n");
    /* 在 8x8 网格上采样 (xf,yf)，拟合 grad = gx*xf + gy*yf */
    {
        int uniq_dirs = 0;
        float dirs[16][2];
        for (h = 0; h < 16; h++) {
            double sxx = 0, sxy = 0, syy = 0, sxg = 0, syg = 0;
            int a, b;
            for (a = 1; a <= 8; a++) {
                for (b = 1; b <= 8; b++) {
                    double xf = a / 9.0, yf = b / 9.0;
                    double gv = grad_src(h, (float)xf, (float)yf);
                    sxx += xf * xf; sxy += xf * yf; syy += yf * yf;
                    sxg += xf * gv; syg += yf * gv;
                }
            }
            {   /* 解 2x2 方程组 */
                double det = sxx * syy - sxy * sxy;
                double gx = (sxg * syy - syg * sxy) / det;
                double gy = (syy * sxg - sxy * syg) / det * 0.0 + (sxx * syg - sxy * sxg) / det;
                int dup = 0, k;
                for (k = 0; k < uniq_dirs; k++)
                    if (fabs(dirs[k][0] - gx) < 1e-4 && fabs(dirs[k][1] - gy) < 1e-4) { dup = 1; break; }
                if (!dup) { dirs[uniq_dirs][0] = (float)gx; dirs[uniq_dirs][1] = (float)gy; uniq_dirs++; }
            }
        }
        printf("  拟合出的唯一方向数 = %d\n", uniq_dirs);
        for (i = 0; i < uniq_dirs; i++)
            printf("   (%+.4f, %+.4f)  |g|=%.4f  角度=%.1f\n",
                   (double)dirs[i][0], (double)dirs[i][1],
                   sqrt((double)dirs[i][0] * dirs[i][0] + (double)dirs[i][1] * dirs[i][1]),
                   atan2((double)dirs[i][1], (double)dirs[i][0]) * 180.0 / 3.14159265);
    }

    printf("\n=== C) 真实影响：src 的 perlin2D 沿三个方向的峰值 ===\n");
    {
        double max_x = 0, max_y = 0, max_d = 0;
        int k;
        for (k = 0; k < 200000; k++) {
            double t = k * 0.00037;
            double vx = fabs((double)perlin2D(0.5f, (float)t));      /* 沿 y 走 */
            double vy = fabs((double)perlin2D((float)t, 0.5f));      /* 沿 x 走 */
            double vd = fabs((double)perlin2D((float)t, (float)t));  /* 沿对角走 */
            if (vx > max_x) max_x = vx;
            if (vy > max_y) max_y = vy;
            if (vd > max_d) max_d = vd;
        }
        printf("  沿 y 轴（x=0.5 固定）峰值 |v| = %.6f\n", max_x);
        printf("  沿 x 轴（y=0.5 固定）峰值 |v| = %.6f\n", max_y);
        printf("  沿对角线（x=y）    峰值 |v| = %.6f\n", max_d);
        printf("  若梯度含轴向分量，轴向剖面峰值应接近 0.5；纯对角则显著偏小\n");
    }

    printf("\n=== D) A/B 对比：src 的 grad vs Hastings 8 方向（同一套 perm） ===\n");
    grab_perm();
    {
        double sx = 0, sxs = 0, mx = -9, sxn = 0;
        double sh = 0, shs = 0, mh = -9, shn = 0;
        long n = 0;
        int a, b;
        for (a = 0; a < 400; a++) {
            for (b = 0; b < 400; b++) {
                float x = (float)(a * 0.0137), y = (float)(b * 0.0211);
                double vx = perlin_with(grad_src, x, y);
                double vh = perlin_with(grad_hast, x, y);
                sx += vx; sxs += vx * vx; if (fabs(vx) > mx) mx = fabs(vx);
                sh += vh; shs += vh * vh; if (fabs(vh) > mh) mh = fabs(vh);
                n++;
            }
        }
        sx /= n; sh /= n;
        sxn = sqrt(sxs / n - sx * sx);
        shn = sqrt(shs / n - sh * sh);
        printf("  src grad     : mean=%+.6f sd=%.6f max|v|=%.6f\n", sx, sxn, mx);
        printf("  Hastings grad: mean=%+.6f sd=%.6f max|v|=%.6f\n", sh, shn, mh);
        printf("  sd 比 = %.3f ；max 比 = %.3f\n", sxn / shn, mx / mh);
    }
    return 0;
}
