/*
 * probe_thresholds.c —— 阈值扫描探针（支撑 RENDER_REPORT.md §4.2/§4.2b）
 *
 * 这个程序不是 PASS/FAIL 检查，而是给报告提供"阈值定多少才达标"的实测曲线。
 * 编译运行：
 *   gcc -std=c99 -O2 -I ..\src probe_thresholds.c ..\src\perlin.c -o out\probe_thresholds.exe -lm
 *   out\probe_thresholds.exe > out\threshold_scan.txt
 *
 * 输出三部分：
 *   1) TRAP  —— 把阈值抄错"域"（v 域 vs u 域）时水/山会变成多少
 *   2) u 域水线扫描 WATER_LINE 0.30..0.50，看水占比怎么变
 *   3) u 域山线扫描 ROCK_START 0.70..0.90，看山占比怎么变
 */

#include <stdio.h>
#include <math.h>

#include "perlin.h"

#define W 512
#define H 512
#define SCALE 50.0f

/* 在给定水线/山线下的四类占比（沙线固定 0.55，沿用 terrain.c 当前实配） */
static void classify_scan(double water_u, double rock_u,
                          double *pw, double *ps, double *pg, double *pr)
{
    static float buf[W * H];
    long i, j, n = (long)W * H;
    long cw = 0, cs = 0, cg = 0, cr = 0;
    float wv = (float)(water_u * 2.0 - 1.0);
    float rv = (float)(rock_u * 2.0 - 1.0);
    const float SAND_END = 0.55f;

    init_perlin(1337u);
    for (j = 0; j < H; j++) {
        for (i = 0; i < W; i++) {
            buf[j * W + i] = fractal_noise((float)i / SCALE, (float)j / SCALE, 4, 0.5f);
        }
    }
    for (i = 0; i < n; i++) {
        float v = buf[i];
        float u = (v + 1.0f) * 0.5f;
        if (v < wv)            cw++;
        else if (u < SAND_END) cs++;
        else if (v < rv)       cg++;
        else                   cr++;
    }
    *pw = cw / (double)n * 100.0;
    *ps = cs / (double)n * 100.0;
    *pg = cg / (double)n * 100.0;
    *pr = cr / (double)n * 100.0;
}

int main(void)
{
    long i, j, n = (long)W * H;
    long water_v0 = 0, water_v05 = 0, water_vm = 0, rock_v08 = 0;
    float vmax = -1e9f, vmin = 1e9f;

    init_perlin(1337u);
    for (j = 0; j < H; j++) {
        for (i = 0; i < W; i++) {
            float v = fractal_noise((float)i / SCALE, (float)j / SCALE, 4, 0.5f);
            if (v < vmin) vmin = v;
            if (v > vmax) vmax = v;
            if (v < 0.0f)  water_v0++;
            if (v < 0.5f)  water_v05++;
            if (v < -0.5f) water_vm++;
            if (v >= 0.8f) rock_v08++;
        }
    }
    printf("=== 512x512, SCALE=%.0f, octaves=4, persistence=0.5, seed=1337 ===\n", (double)SCALE);
    printf("N=%ld  vmin=%.6f  vmax=%.6f\n\n", n, (double)vmin, (double)vmax);

    printf("--- 1) 阈值抄错域时会怎样 ---\n");
    printf("TRAP v<0     (SPEC 正确)        water=%6.2f%%\n", water_v0  / (double)n * 100.0);
    printf("TRAP v<0.5   (把 u 域阈值用在 v)  water=%6.2f%%\n", water_v05 / (double)n * 100.0);
    printf("TRAP v<-0.5  (反方向抄错)        water=%6.2f%%\n", water_vm  / (double)n * 100.0);
    printf("TRAP v>=0.8  (SPEC 山线，正确)    rock =%6.2f%%\n", rock_v08  / (double)n * 100.0);

    printf("\n--- 2) u 域水线扫描（沙线固定 0.55，山线固定 0.90） ---\n");
    {
        double c;
        for (c = 0.30; c <= 0.501; c += 0.02) {
            double w, s, g, r;
            classify_scan(c, 0.90, &w, &s, &g, &r);
            printf("WATER_LINE u=%.2f (v=%+.3f) -> water=%6.2f%% sand=%5.2f%% grass=%5.2f%% rock=%5.2f%%\n",
                   c, c * 2.0 - 1.0, w, s, g, r);
        }
    }

    printf("\n--- 3) u 域山线扫描（水线固定 0.50，沙线固定 0.55） ---\n");
    {
        double c;
        for (c = 0.66; c <= 0.901; c += 0.02) {
            double w, s, g, r;
            classify_scan(0.50, c, &w, &s, &g, &r);
            printf("ROCK_START u=%.2f (v=%+.3f) -> water=%6.2f%% sand=%5.2f%% grass=%5.2f%% rock=%5.2f%%\n",
                   c, c * 2.0 - 1.0, w, s, g, r);
        }
    }
    printf("\n--- 4) 三阈值组合扫描：沙线 = 水线 + 0.04（保持窄海岸），找四条全过的组合 ---\n");
    {
        double wl, rk;
        int found = 0;
        for (wl = 0.26; wl <= 0.461; wl += 0.02) {
            for (rk = 0.62; rk <= 0.701; rk += 0.02) {
                double se = wl + 0.04;   /* 沙线 */
                double w, s, g, r;
                long i2, j2, nn = (long)W * H;
                long cw = 0, cs = 0, cg = 0, cr = 0;
                float wv = (float)(wl * 2.0 - 1.0);
                float rv = (float)(rk * 2.0 - 1.0);
                float sv = (float)(se * 2.0 - 1.0);
                int ok;

                init_perlin(1337u);
                for (j2 = 0; j2 < H; j2++) {
                    for (i2 = 0; i2 < W; i2++) {
                        float v = fractal_noise((float)i2 / SCALE, (float)j2 / SCALE, 4, 0.5f);
                        if (v < wv)       cw++;
                        else if (v < sv)  cs++;
                        else if (v < rv)  cg++;
                        else              cr++;
                    }
                }
                w = cw / (double)nn * 100.0;
                s = cs / (double)nn * 100.0;
                g = cg / (double)nn * 100.0;
                r = cr / (double)nn * 100.0;
                ok = (w < 30.0) && (s >= 5.0 && s <= 20.0)
                  && (g >= 40.0 && g <= 80.0) && (r >= 2.0 && r <= 20.0);
                if (ok) found++;
                printf("COMBO water_u=%.2f sand_u=%.2f rock_u=%.2f -> water=%5.2f%% sand=%5.2f%% grass=%5.2f%% rock=%5.2f%%  %s\n",
                       wl, se, rk, w, s, g, r, ok ? "*** PASS ***" : "");
            }
        }
        printf("COMBO 总计通过组合数 = %d\n", found);
    }

    return 0;
}

