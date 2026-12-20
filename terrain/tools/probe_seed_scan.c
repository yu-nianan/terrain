/*
 * probe_seed_scan.c —— 多阈值组合 × 多种子 的边界扫描
 * 目的：找出"八个种子全部通过、且离每条验收边界都有余量"的最稳组合。
 */
#include <stdio.h>
#include <math.h>
#include "perlin.h"

#define W 512
#define H 512
#define SCALE 50.0f
#define NOCT 4
#define PERS 0.5f

/* 当前 terrain.c 实配，改 src 就同步改这里（同 checks.c 的 THR_* 教训） */
#define CUR_W 0.40
#define CUR_S 0.44
#define CUR_R 0.66

static const int SEEDS[] = {1337, 1, 42, 7, 12345, 20241126, 999983, 3141592};
#define NSEED ((int)(sizeof(SEEDS) / sizeof(SEEDS[0])))

/* 验收区间：water<30, 5<=sand<=20, 40<=grass<=80, 2<=rock<=20 */
static int share_pass(double w, double s, double g, double r)
{
    return (w < 30.0) && (s >= 5.0) && (s <= 20.0)
        && (g >= 40.0) && (g <= 80.0) && (r >= 2.0) && (r <= 20.0);
}

/* 到最近边界的距离（越大越安全） */
static double margin(double w, double s, double g, double r)
{
    double m = 1e9;
    double d;
    d = 30.0 - w;              if (d < m) m = d;      /* water < 30 */
    d = s - 5.0;               if (d < m) m = d;      /* sand >= 5 */
    d = 20.0 - s;              if (d < m) m = d;      /* sand <= 20 */
    d = g - 40.0;              if (d < m) m = d;      /* grass >= 40 */
    d = 80.0 - g;              if (d < m) m = d;      /* grass <= 80 */
    d = r - 2.0;               if (d < m) m = d;      /* rock >= 2  <- 最紧 */
    d = 20.0 - r;              if (d < m) m = d;      /* rock <= 20 */
    return m;
}

int main(void)
{
    static float buf[NSEED][W * H];
    int si, x, y;
    double wl, sl, rl;

    /* 预先算好 8 个种子的整张图，避免反复重算 */
    for (si = 0; si < NSEED; si++) {
        init_perlin((unsigned int)SEEDS[si]);
        for (y = 0; y < H; y++)
            for (x = 0; x < W; x++)
                buf[si][y * W + x] = fractal_noise((float)x / SCALE, (float)y / SCALE, NOCT, PERS);
    }

    printf("=== 组合扫描：8 个种子全部通过 且 最差余量最大的组合 ===\n");
    printf("（余量 = 四类占比里离最近验收边界还有几个百分点；越大越不容易被别的种子打穿）\n\n");
    printf("water  sand   rock |  w_min  w_max | s_min  s_max | g_min  g_max | r_min  r_max | 过  最差余量\n");
    {
        double best_m = -1e9, bw = 0, bs = 0, br = 0;
        int shown = 0;
        for (wl = 0.36; wl <= 0.461; wl += 0.01) {
            for (sl = wl + 0.02; sl <= wl + 0.061; sl += 0.02) {
                for (rl = 0.62; rl <= 0.701; rl += 0.01) {
                    double wmin = 1e9, wmax = -1e9, smin = 1e9, smax = -1e9;
                    double gmin = 1e9, gmax = -1e9, rmin = 1e9, rmax = -1e9;
                    double worst = 1e9;
                    int pass_all = 1;
                    for (si = 0; si < NSEED; si++) {
                        long cw = 0, cs = 0, cg = 0, cr = 0, i, n = (long)W * H;
                        double w, s, g, r, mg;
                        for (i = 0; i < n; i++) {
                            double m = ((double)buf[si][i] + 1.0) * 0.5;
                            if (m < wl)      cw++;
                            else if (m < sl) cs++;
                            else if (m < rl) cg++;
                            else             cr++;
                        }
                        w = cw / (double)n * 100.0; s = cs / (double)n * 100.0;
                        g = cg / (double)n * 100.0; r = cr / (double)n * 100.0;
                        if (w < wmin) wmin = w; if (w > wmax) wmax = w;
                        if (s < smin) smin = s; if (s > smax) smax = s;
                        if (g < gmin) gmin = g; if (g > gmax) gmax = g;
                        if (r < rmin) rmin = r; if (r > rmax) rmax = r;
                        mg = margin(w, s, g, r);
                        if (mg < worst) worst = mg;
                        if (!share_pass(w, s, g, r)) pass_all = 0;
                    }
                    if (!pass_all) continue;
                    if (worst > best_m) { best_m = worst; bw = wl; bs = sl; br = rl; }
                    if (worst >= 0.55) {
                        printf("%.2f   %.2f   %.2f | %6.2f %6.2f | %6.2f %6.2f | %6.2f %6.2f | %6.2f %6.2f | 8/8  %+.2f\n",
                               wl, sl, rl, wmin, wmax, smin, smax, gmin, gmax, rmin, rmax, worst);
                        shown++;
                    }
                }
            }
        }
        printf("\n共 %d 个组合通过 8/8 且最差余量 >= 0.55pp\n", shown);
        printf(">>> 最稳组合: WATER_LINE=%.2f SAND_END=%.2f ROCK_START=%.2f  (最差余量 %+.2fpp)\n",
               bw, bs, br, best_m);
    }

    printf("\n=== 当前实配 0.40/0.44/0.66 的逐种子明细 ===\n");
    {
        printf("seed        water    sand   grass    rock   到最近边界\n");
        for (si = 0; si < NSEED; si++) {
            long cw = 0, cs = 0, cg = 0, cr = 0, i, n = (long)W * H;
            double w, s, g, r;
            for (i = 0; i < n; i++) {
                double m = ((double)buf[si][i] + 1.0) * 0.5;
                if (m < CUR_W)     cw++;
                else if (m < CUR_S) cs++;
                else if (m < CUR_R) cg++;
                else               cr++;
            }
            w = cw / (double)n * 100.0; s = cs / (double)n * 100.0;
            g = cg / (double)n * 100.0; r = cr / (double)n * 100.0;
            printf("%-10d %6.2f%% %6.2f%% %6.2f%% %6.2f%%   %+.3f  %s\n",
                   SEEDS[si], w, s, g, r, margin(w, s, g, r),
                   share_pass(w, s, g, r) ? "PASS" : "FAIL");
        }
    }
    return 0;
}
