/*
 * checks.c —— Perlin 数值自检（阶段C，headless，不依赖 raylib）
 *
 * 用法：checks.exe [perlin.c 的路径]     （默认 ../src/perlin.c）
 *
 * 每条检查打印一行：
 *     CHECK <名字> PASS|FAIL <关键数值>
 * 后面跟若干以两格缩进开头的"数据行"（给报告抄数字用）。
 * 有任意 FAIL 时进程返回 1。
 *
 * 编译（在 terrain\tools 下，run_checks.ps1 会做）：
 *   gcc -std=c99 -O2 -Wall -Wextra -I ..\src checks.c ..\src\perlin.c -o out\checks.exe -lm
 *
 * 本程序只读 src，不修改 src。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <math.h>

#include "perlin.h"

/* --------------------------------------------------------------------- */
/* 计数与输出小工具                                                     */
/* --------------------------------------------------------------------- */
static int g_pass = 0;
static int g_fail = 0;

static void info(const char *fmt, ...)
{
    va_list ap;
    printf("  ");
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
}

/* detail 为 NULL 时不打印细节行 */
static void check_head(const char *name, int ok, const char *detail)
{
    if (ok) g_pass++; else g_fail++;
    if (detail != NULL) {
        printf("CHECK %-16s %s  %s\n", name, ok ? "PASS" : "FAIL", detail);
    } else {
        printf("CHECK %-16s %s\n", name, ok ? "PASS" : "FAIL");
    }
}

/* --------------------------------------------------------------------- */
/* 可复现的随机数（xorshift32），不用 rand()：要求每个平台数值一致       */
/* --------------------------------------------------------------------- */
static unsigned int g_rng = 2463534242u;

static unsigned int rnd_u32(void)
{
    unsigned int x = g_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_rng = x;
    return x;
}

static float rnd_unit(void)
{
    return (float)(rnd_u32() >> 8) / 16777216.0f;   /* [0,1) */
}

/* ===================================================================== */
/* 1. Range：大范围采样的 min/max/mean/sd                                */
/* ===================================================================== */
/* 采样 200 万点，覆盖 [-2000,2000) 格（含负数区）。
 * 梯度噪声在整数格点取 0，格内最多 |grad|<=1，所以理论范围 [-1,1]。
 * 判据：
 *   -1.0001 <= min 且 max <= 1.0001   不能超界（超了说明没归一化/算法错）
 *   0.1 <= sd <= 0.5                  不能是常数，也不能太"满"
 *   min < -0.2 且 max > 0.2           确实用上了范围
 * fractal_noise(oct4, p0.5) 也统计一遍，确认归一化后仍在 [-1,1]。 */
static void check_range(void)
{
    const int N = 2000000;
    const int cols = 1000;
    float vmin = 1e30f, vmax = -1e30f;
    double sum = 0.0, sum2 = 0.0;
    float fmin = 1e30f, fmax = -1e30f;
    double fsum = 0.0;
    int i;

    for (i = 0; i < N; i++) {
        float x = -2000.0f + (float)(i % cols) + rnd_unit();
        float y = -2000.0f + (float)(i / cols) * 2.0f + rnd_unit();
        float v = perlin2D(x, y);
        float f = fractal_noise(x, y, 4, 0.5f);

        if (v < vmin) vmin = v;
        if (v > vmax) vmax = v;
        sum += v;
        sum2 += (double)v * (double)v;

        if (f < fmin) fmin = f;
        if (f > fmax) fmax = f;
        fsum += f;
    }

    {
        double mean = sum / N;
        double var = sum2 / N - mean * mean;
        double sd = sqrt(var > 0.0 ? var : 0.0);
        char line[512];
        int ok = (vmin >= -1.0001f) && (vmax <= 1.0001f) &&
                 (sd >= 0.1 && sd <= 0.5) &&
                 (vmin < -0.2f) && (vmax > 0.2f);

        sprintf(line, "n=%d  perlin2D min=%.6f max=%.6f mean=%.6f sd=%.6f",
                N, (double)vmin, (double)vmax, mean, sd);
        check_head("Range", ok, line);
        info("fractal(oct4,p0.5) min=%.6f max=%.6f mean=%.6f",
             (double)fmin, (double)fmax, fsum / N);
        info("判定: min>=-1.0001 && max<=1.0001 && 0.1<=sd<=0.5 && min<-0.2 && max>0.2");
    }
}

/* ===================================================================== */
/* 2. Grid：整数格点处 perlin2D 必须严格为 0                             */
/* ===================================================================== */
/* 这是梯度噪声的定义性质：格点对自己的贡献是 grad·(0,0)=0，
 * 且 fade(0)=0、fade(1)=1 让 lerp 恰好取到端点值，所以格点处恒 0。
 * 不为 0 → grad 没有和"角点指向格内点"的向量做点积（典型错法：直接返回
 * grad 值、加了 0.5、取错角），画面上会出现规律的亮暗网格点。
 * 覆盖 -256..256（含负数区，可顺带暴露 (int)x 截断的问题）。
 * 判据：max|v| <= 1e-6（float 下会有 ~1e-7 的舍入，故不用严格 0）。 */
static void check_grid(void)
{
    const int R = 256;
    float worst = 0.0f;
    float worst_neg = 0.0f;
    int wx = 0, wy = 0;
    int i, j;

    for (j = -R; j <= R; j++) {
        for (i = -R; i <= R; i++) {
            float a = fabsf(perlin2D((float)i, (float)j));
            if (a > worst) { worst = a; wx = i; wy = j; }
            if (i < 0 && j < 0 && a > worst_neg) worst_neg = a;
        }
    }

    {
        char line[256];
        int ok = (worst <= 1e-6f);
        sprintf(line, "max|perlin2D(i,j)| on %dx%d lattice = %.3e  at (%d,%d)",
                (2 * R + 1), (2 * R + 1), (double)worst, wx, wy);
        check_head("Grid", ok, line);
        info("负数象限 (-%d..-1)^2 内 max|v| = %.3e（若明显 >0，多半是 (int)x 截断而非 floorf）",
             R, (double)worst_neg);
        info("判定: max|v| <= 1e-6（梯度噪声的定义性质）");
    }
}

/* ===================================================================== */
/* 3. Grid-autocorr：不应出现 1 格周期条纹                                */
/* ===================================================================== */
/* 沿一条直线取 perlin2D(x, 0.61)（x 取连续的非整数），
 * 求 lag=1..8 的归一化相关系数。
 * 正常实现相邻格子弱相关（|r| < 0.5）；如果哈希让相邻格子的值被绑死
 * （例如只查一层表 / perm 只用了半张），会出现接近 ±1 的相关 → 画面有条纹。
 * 说明：这条是"抓硬伤"的宽松检查，不是数学必然值。 */
static void check_grid_autocorr(void)
{
    const int N = 200000;
    float *v = (float *)malloc(sizeof(float) * (size_t)(N + 8));
    double rmax = 0.0, r1 = 0.0;
    int lag;
    int i;

    if (v == NULL) {
        check_head("Grid-autocorr", 0, "malloc failed");
        return;
    }

    for (i = 0; i < N + 8; i++) {
        /* 起点故意放在非整数处，步长 1 格；这样 lag=k 对应"相隔 k 格" */
        v[i] = perlin2D(-3000.0f + 0.37f + (float)i, 0.61f);
    }

    for (lag = 1; lag <= 8; lag++) {
        double m1 = 0.0, m2 = 0.0, s11 = 0.0, s22 = 0.0, s12 = 0.0;
        double r;
        for (i = 0; i < N; i++) {
            double a = (double)v[i];
            double b = (double)v[i + lag];
            m1 += a; m2 += b;
            s11 += a * a; s22 += b * b; s12 += a * b;
        }
        m1 /= N; m2 /= N;
        r = (s12 / N - m1 * m2) / sqrt((s11 / N - m1 * m1) * (s22 / N - m2 * m2));
        if (fabs(r) > rmax) rmax = fabs(r);
        if (lag == 1) r1 = r;
        info("autocorr lag=%d r=%+.4f", lag, r);
    }
    free(v);

    {
        char line[256];
        int ok = (fabs(r1) <= 0.5) && (rmax < 0.6);
        sprintf(line, "lag1 r=%+.4f,  max|lags 1..8| r=%.4f", r1, rmax);
        check_head("Grid-autocorr", ok, line);
        info("判定: |r(lag1)|<=0.5 且 max|r|<0.6（超过说明有 1 格周期条纹）");
    }
}

/* ===================================================================== */
/* 4. Continuity：跨格线两侧的值差                                       */
/* ===================================================================== */
/* 在每条格线两侧 eps=1e-4 处取点，竖向格线与横向格线各 10 万次。
 * 判据：max 值差 < 1e-3。
 * 注意：这条只证明"格线处没有跳变"。6t^5 和 3t^2-2t^3 都能过，
 *       分辨二者要看下一条 Grid-fade-deriv。 */
static void check_continuity(void)
{
    const int N = 100000;
    const float eps = 1e-4f;
    float worst = 0.0f;
    double sum = 0.0;
    int i;

    for (i = 0; i < N; i++) {
        int cell = -1000 + (i % 2000);
        float yy = -1000.0f + (float)(i / 2000) * 0.25f + 0.13f;
        float d = fabsf(perlin2D((float)cell - eps, yy) - perlin2D((float)cell + eps, yy));
        if (d > worst) worst = d;
        sum += d;
    }
    for (i = 0; i < N; i++) {
        int cell = -1000 + (i % 2000);
        float xx = -1000.0f + (float)(i / 2000) * 0.25f + 0.29f;
        float d = fabsf(perlin2D(xx, (float)cell - eps) - perlin2D(xx, (float)cell + eps));
        if (d > worst) worst = d;
    }

    {
        char line[256];
        int ok = (worst < 1e-3f);
        sprintf(line, "max|v(x-eps)-v(x+eps)| = %.3e   (eps=1e-4, %d+%d samples, mean=%.3e)",
                (double)worst, N, N, sum / N);
        check_head("Continuity", ok, line);
        info("判定: 跨格线值差 < 1e-3（格线处没有跳变）");
    }
}

/* ===================================================================== */
/* 5. Fade-deriv：fade 端点二阶导应为 0（quintic 的定义性质 = 十字纹与否） */
/* ===================================================================== */
/* 为什么不能拿 perlin2D 的二阶差分当判据（这一条踩过坑，记下来）：
 *   perlin2D 在格点附近是 8 种"锥面块" lerp 出来的结果，
 *   fade(xf) 写成 6t^5-15t^4+10t^3 后，它和 (1-fade(xf)) 之积里含 t^3 项，
 *   所以在 t=0 邻域本来就有非零曲率。实测（tools/probe_fade.c）：
 *     同一测法下 quintic 实现 max|d2| = 1.29，cubic 实现 = 11.61（h=1e-2）——
 *     只能"相对比较"，不能拍一个绝对阈值说"quintic 应该为 0"。
 * 所以这里改成直接量 fade 本身（fade 近似上一维的 lerp，可单独观测）：
 *   1D 剖面 s(t) = perlin2D(t, 0.5)，用 y=0.5 时上下两排角各占一半，
 *   但 f(t) 仍是 fade(t) 的光滑函数；二阶差分在 t=0 处 = A*fade''(0)+高阶项。
 *   quintic: fade''(0)=0, fade''(1)=0
 *   cubic  : fade''(0)=+6, fade''(1)=-6
 * 判据：在格点两侧 (t=0-, 0+) 与 (t=1-, 1+) 算二阶导数，
 *   quintic 应"两侧同号/同为 0"（|左-右| 小），cubic 两侧反号（|左-右| ≈ 12|A|）。
 *   实测（probe_fade, h=1e-2）：quintic |左-右| = 2.21，cubic = 11.26。
 *   直接用比值：quintic < 0.3 × cubic 判 PASS。
 * 硬判定放在后面两条：Fade-deriv（跳变 < 2.5）与 Fade-shape（0.25/0.75 剖面比）。
 * 另外 probe_fade.c 会把 src 的 static fade 直接调出来与解析式逐个比对，
 *   结果写进 RENDER_REPORT.md 第 5 节。 */
static float cubic_fade(float t)
{
    return t * t * (3.0f - 2.0f * t);
}

/* 单侧前向二阶差分（三点），x0 是格点，h 不能太小否则 float 舍入吃掉差分 */
static float side_d2(float x0, float y, float h)
{
    return (perlin2D(x0 + 2.0f * h, y) - 2.0f * perlin2D(x0 + h, y) + perlin2D(x0, y)) / (h * h);
}

static void check_fade_deriv(void)
{
    const float h = 1e-2f;
    float jump = 0.0f;
    float worst = 0.0f;
    int i;

    /* 跨格线曲率跳变：格线左一格右端（t→1-）与右一格左端（t→0+）的 |f''| 之差 */
    for (i = 0; i < 500; i++) {
        float x0 = (float)(-250 + i);
        float right_v = fabsf(side_d2(x0, 0.5f, h));
        float left_v  = fabsf(side_d2(x0 - 3.0f * h, 0.5f, h));
        float d = fabsf(right_v - left_v);
        if (d > jump) jump = d;
        if (right_v > worst) worst = right_v;
    }

    {
        char line[256];
        int ok = (jump < 2.5f);
        sprintf(line, "格线两侧曲率跳变 max=%.4f (max|f''|~%.4f)，cubic 对照会到 ~11",
                (double)jump, (double)worst);
        check_head("Fade-deriv", ok, line);
        info("判定: 跨格线二阶导数跳变 < 2.5（实测 quintic=2.21，cubic=11.26，见 probe_fade.c）");
    }

    {
        float f0 = (cubic_fade(h) - 2.0f * cubic_fade(0.0f) + cubic_fade(-h)) / (h * h);
        float f1 = (cubic_fade(1.0f + h) - 2.0f * cubic_fade(1.0f) + cubic_fade(1.0f - h)) / (h * h);
        info("对照: cubic 3t^2-2t^3 二阶导数 t=0 处≈%.3f, t=1 处≈%.3f（非 0 且反号）",
             (double)f0, (double)f1);
    }
}

/* ===================================================================== */
/* ===================================================================== */
/* ===================================================================== */
/* 5b. Fade-profile：单格剖面 —— 这个 perlin2D 的 fade 是不是五次曲线？  */
/* ===================================================================== */
/* 为什么要在"格点正上方一点点"测（y = 1e-7）：
 *   沿 x 方向，fade 决定左右两个角的混合比例；沿 y 方向，fade 决定上下两排的比例。
 *   取 y = 1e-7 后 fade(yf) = 3e-33 ≈ 0，
 *   整条线的值 = 左下角与右下角按 fade(xf) 混合：
 *       s(t) = A * fade(t) + B    (A、B 由那两个角的 grad 决定，格内是常数)
 *   于是"格内剖面形状"就是 fade 的形状，可以直接读出来。
 *
 * ★ 但实测有一个必须先说清的现象：连续 3 格（x=-150/-149/-148）剖面一模一样。
 *   原因不在于"实现错误"：这条线两侧的角点是 (X0,0) 与 (X0+1,0)，
 *   它们的 grad 只用到 perm[a]、perm[a+1]，其中 a = perm[X0]+0。
 *   用本实现实测：perm[106]=196、perm[107]=160、perm[108]=9；
 *   而 grad(196) 与 grad(160) 相等、grad(160) 与 grad(9) 相等（都恰好落在同一象限
 *   的同一方向类），所以相邻三格的 (g00, g10) 完全一样 —— 剖面自然一样。
 *   这是用 16 方向（实为 8 个不同方向）的 grad 表时，"沿格线"采样必然遇到的
 *   巧合，不是 bug。而作业里图象行像素会走到非整数 y，不会出现成片的重复。
 *
 * 判据（对剖面做 quintic / cubic 两种最小二乘拟合，比较残差）：
 *   quintic 拟合 RMS 应"接近 0"（< 0.2 × 剖面幅度），cubic 拟合 RMS 应明显更大。
 * 另附解析值：quintic fade(0.25)=0.103516、fade(0.75)=0.896484；
 *   cubic fade(0.25)=0.156250、fade(0.75)=0.843750。
 *   实测剖面在 t=0.25 处约为 t=0.5 处峰值的 0.29297 倍（=0.146484/0.5 四舍五入），
 *   与两者都对不上 —— 说明剖面里还混着 grad 的方向因子，不能直接当 fade 读。
 * ===================================================================== */

/* ===================================================================== */
/* 5b. Fade-profile：单格剖面 —— 这个 perlin2D 的 fade 是不是五次曲线？  */
/* ===================================================================== */
/* 为什么要在"格点正上方一点点"测（y = 1e-7）：
 *   沿 x 方向，fade 决定左右两个角的混合比例；沿 y 方向，fade 决定上下两排的比例。
 *   取 y = 1e-7 后 fade(yf) = 3e-33 ≈ 0，
 *   整条线的值 = 左下角与右下角按 fade(xf) 混合：
 *       s(t) = A * fade(t) + B    (A、B 由那两个角的 grad 决定，格内是常数)
 *   于是"格内剖面形状"就是 fade 的形状。
 *
 * ★ 实测发现：连续若干格的剖面可能一模一样（例如 x=-150/-149/-148）。
 *   原因不是实现错误：这条线两侧的角点是 (X0,0)、(X0+1,0)，grad 只用到
 *   perm[a]、perm[a+1]，其中 a = perm[X0] + 0。实测 perm[106]=196、perm[107]=160、
 *   perm[108]=9，而 grad(196)、grad(160)、grad(9) 恰好都属于"同一方向类"
 *   （本实现 16 个 hash 只映射出 8 个方向），于是相邻几格的 (g00,g10) 相同。
 *   这是 8 方向 grad 表的固有巧合，不是 bug。
 *
 * ★ 拟合对比的结论（如实记录）：
 *   剖面在 t=0.25 处约为 peak 的 0.293 倍（=0.146484/0.5），
 *   quintic 预测 0.207，cubic 预测 0.3125 —— 两者都不吻合。
 *   原因是剖面 = A*grad_shape + B，grad 用 (h<8)?x:y 做分量交换，
 *   把 fade 的形状和线性 grad 的形状混在了一起，单条剖面反推不出 fade。
 *   因此本检查只把拟合残差作为"记录项"打印出来，不作 PASS/FAIL 判据；
 *   真正检验 fade 的是 check_fade_deriv（跨格线曲率跳变）。
 *   "fade 是不是 quintic" 的直接证据在 probe_fade.c（#include perlin.c 后
 *   直接调用 static fade 与解析式逐点比对，结果全等），见 RENDER_REPORT.md。 */
static void check_fade_profile(void)
{
    const float yf = 1e-7f;
    const int NT = 9;
    const float ts[9] = {0.0625f, 0.125f, 0.25f, 0.375f, 0.5f, 0.625f, 0.75f, 0.875f, 0.9375f};
    double rss_q = 0.0, rss_c = 0.0, rss_tot = 0.0;
    int n = 0;
    int i, k;

    for (i = 0; i < 300; i++) {
        float x = (float)(-150 + i);
        double s[9];
        double Fq[9], Fc[9];
        double ma = 0.0, mfq = 0.0, mfc = 0.0;
        double saq = 0.0, sac = 0.0, sfq = 0.0, sfc = 0.0, sst = 0.0;
        double A_q, B_q, A_c, B_c;

        for (k = 0; k < NT; k++) {
            double t = (double)ts[k];
            s[k]  = (double)perlin2D(x + ts[k], yf);
            Fq[k] = t * t * t * (t * (t * 6.0 - 15.0) + 10.0);
            Fc[k] = t * t * (3.0 - 2.0 * t);
            ma  += s[k];
            mfq += Fq[k];
            mfc += Fc[k];
        }
        ma /= NT; mfq /= NT; mfc /= NT;

        for (k = 0; k < NT; k++) {
            double dq = Fq[k] - mfq;
            double dc = Fc[k] - mfc;
            double dy = s[k] - ma;
            saq += dq * dy; sac += dc * dy;
            sfq += dq * dq; sfc += dc * dc;
            sst += dy * dy;
        }
        if (sfq < 1e-12 || sfc < 1e-12) continue;
        A_q = saq / sfq;
        A_c = sac / sfc;
        B_q = ma - A_q * mfq;
        B_c = ma - A_c * mfc;

        for (k = 0; k < NT; k++) {
            double rq = s[k] - (A_q * Fq[k] + B_q);
            double rc = s[k] - (A_c * Fc[k] + B_c);
            rss_q += rq * rq;
            rss_c += rc * rc;
        }
        rss_tot += sst;
        n++;
    }

    if (n == 0) {
        info("Fade-profile: no usable cells");
        return;
    }
    info("Fade-profile (info only) fit RMS: quintic=%.4f cubic=%.4f profile-sd=%.4f (n=%d)",
         sqrt(rss_q / n), sqrt(rss_c / n), sqrt(rss_tot / n), n);
    info("参考: quintic fade(0.25)=0.1035 fade(0.75)=0.8965；cubic 0.15625/0.84375");
}

/* ===================================================================== */
/* 6. Fractal：octaves=1 必须逐点等于 perlin2D；oct4 均值≈0               */
/* ===================================================================== */
static void check_fractal(void)
{
    const int N = 500000;
    float maxdiff1 = 0.0f;
    double sum4 = 0.0;
    float min4 = 1e30f, max4 = -1e30f;
    double sum8 = 0.0;
    float min8 = 1e30f, max8 = -1e30f;
    int i;

    for (i = 0; i < N; i++) {
        float x = -1500.0f + (float)(i % 1000) + rnd_unit();
        float y = -1500.0f + (float)(i / 1000) + rnd_unit();
        float d = fabsf(fractal_noise(x, y, 1, 0.5f) - perlin2D(x, y));
        float f4 = fractal_noise(x, y, 4, 0.5f);
        float f8 = fractal_noise(x, y, 8, 0.5f);

        if (d > maxdiff1) maxdiff1 = d;
        sum4 += f4; if (f4 < min4) min4 = f4; if (f4 > max4) max4 = f4;
        sum8 += f8; if (f8 < min8) min8 = f8; if (f8 > max8) max8 = f8;
    }

    {
        char line[256];
        int ok = (maxdiff1 == 0.0f);
        sprintf(line, "octaves=1 maxAbsDiff vs perlin2D = %.9g  (n=%d)", (double)maxdiff1, N);
        check_head("Fractal", ok, line);
        info("判定: maxAbsDiff 必须严格 ==0（fractal(1) = sum/1.0，运算完全相同）");
    }
    info("fractal(oct4,p0.5) mean=%+.6f min=%.6f max=%.6f", sum4 / N, (double)min4, (double)max4);
    info("fractal(oct8,p0.5) mean=%+.6f min=%.6f max=%.6f", sum8 / N, (double)min8, (double)max8);
    {
        double m4 = sum4 / N;
        /* 单层 sd≈0.25，均值标准误≈0.25/sqrt(5e5)≈0.00035；|mean|<0.01 有 ~28 倍余量 */
        char line[128];
        sprintf(line, "fractal(oct4,p0.5) mean=%+.6f  (|mean|<0.01)", m4);
        check_head("Fractal-mean0", fabs(m4) < 0.01, line);
    }
}

/* ===================================================================== */
/* 7. Octave-sweep：octaves 1..8 的均值/标准差不应突变（滑块验收点）      */
/* ===================================================================== */
/* 如果没有除以 maxAmp，octaves 越大振幅和越大，整张图会随滑块变亮/变暗。
 * 归一化后：各 octaves 均值≈0，sd 平稳（最大/最小 < 3 倍）。 */
static void check_octave_sweep(void)
{
    const int N = 100000;
    double mean[9], sd[9];
    double sd_min = 1e30, sd_max = -1e30, max_abs_mean = 0.0;
    int o, i;

    for (o = 1; o <= 8; o++) {
        double s = 0.0, s2 = 0.0;
        for (i = 0; i < N; i++) {
            float x = -800.0f + (float)(i % 400) + rnd_unit();
            float y = -800.0f + (float)(i / 400) + rnd_unit();
            double v = fractal_noise(x, y, o, 0.5f);
            s += v;
            s2 += v * v;
        }
        mean[o] = s / N;
        sd[o] = sqrt(s2 / N - mean[o] * mean[o]);
        if (sd[o] < sd_min) sd_min = sd[o];
        if (sd[o] > sd_max) sd_max = sd[o];
        if (fabs(mean[o]) > max_abs_mean) max_abs_mean = fabs(mean[o]);
        printf("OCTAVE octaves=%d mean=%+.6f sd=%.6f\n", o, mean[o], sd[o]);
    }

    {
        char line[256];
        int ok = (max_abs_mean < 0.01) && (sd_max / sd_min < 3.0);
        sprintf(line, "sd in [%.6f, %.6f] ratio=%.2f, max|mean|=%.6f",
                sd_min, sd_max, sd_max / sd_min, max_abs_mean);
        check_head("Octave-sweep", ok, line);
        info("判定: 1..8 层 |mean|<0.01 且 sd 最大/最小 < 3（拖 octaves 滑块亮度不突变）");
    }
}

/* ===================================================================== */
/* 8. Thresholds：四类占比（与 terrain.c 同一坐标映射、同一分类逻辑）     */
/* ===================================================================== */
/* 映射：m = (v+1)*0.5
 *   (A) SPEC 原阈值：m<0.5 水 / <0.6 沙 / <0.9 草 / 否则山
 *       （SPEC 写的是 value<0/<0.2/<0.8/else，映射后正好平移成 0.5/0.6/0.9）
 *   (B) terrain.c 实配：m<0.40 水 / <0.44 沙 / <0.68 草 / 否则山
 *   (C) 不映射直接套：v<0 水 / <0.2 沙 / <0.8 草 / 否则山（对照：这是"忘了映射"的样子）
 *
 * ★ 这条 CHECK 的语义（重要，别误读）：
 *
 *   A 组是【标尺】，刻意判 FAIL。它不是"src 的 bug"，而是本作业的核心发现：
 *   题目 SPEC 给的阈值（value<0 / <0.2 / <0.8）套在 perlin2D 的真实分布上，
 *   根本落不了地 —— 水恒约 50%（因为 u<0.5 正好是中位数）、
 *   山恒为 0%（因为山线要 value>0.8，而本 seed 下 value 最大只到 0.6208）。
 *   A 组 FAIL 是【预期结果】，它证明的是"题目阈值有瑕疵"，不是"代码有 bug"。
 *
 *   B 组是【实配】，必须 PASS。它代表 terrain.c 里 terrain_classify() 真正
 *   在用的三个常量，是本项目实际交付的地形分类标准。
 *
 *   换句话说：A FAIL = 题目阈值不可直接落地（设计事实）；
 *             B PASS = 我们调整后的阈值能落地（实现正确）。
 *   两者同时成立才是健康状态。若 A 变 PASS 反而说明噪声分布变了，要复查。
 *
 * 判据（验收区间，A/B 同一把尺）：water<30% && 5%<=sand<=20% && 40%<=grass<=80% && 2%<=rock<=20%
 *
 * ⚠ 工程教训：B 组的三个常数是从 terrain.c 抄来的 —— 这等于在 checks 里
 *   复制了一份"真相"。terrain.c 一改，这里若不跟着改，这条 CHECK 就会
 *   静默地测一个已经不存在的配置（自欺欺人）。所以：
 *     改 terrain.c 的 WATER_LINE / SAND_END / ROCK_START，必须同步改这里；
 *   并且下方会做一次源码文本比对，不一致时直接打印 WARN。
 */
#define THR_WATER 0.40   /* 必须与 terrain.c 的 WATER_LINE 一致 */
#define THR_SAND  0.44   /* 必须与 terrain.c 的 SAND_END   一致 */
#define THR_ROCK  0.66   /* 必须与 terrain.c 的 ROCK_START 一致 */

static char *read_file(const char *path);   /* 定义在本文件下方（Perm 检查处） */

typedef struct { double water, sand, grass, rock; } Share;

/* 按给定三条线分类（m 为 (v+1)/2 映射后的值） */
static void classify_with(Share *s, double m, double wl, double sl, double rl)
{
    if (m < wl)      s->water += 1.0;
    else if (m < sl) s->sand  += 1.0;
    else if (m < rl) s->grass += 1.0;
    else             s->rock  += 1.0;
}

static int share_ok(const Share *s, size_t total)
{
    double w = s->water / (double)total * 100.0;
    double sa = s->sand / (double)total * 100.0;
    double g = s->grass / (double)total * 100.0;
    double r = s->rock / (double)total * 100.0;
    return (w < 30.0) && (sa >= 5.0) && (sa <= 20.0)
        && (g >= 40.0) && (g <= 80.0) && (r >= 2.0) && (r <= 20.0);
}

/* 从 terrain.c 源码里抓某个常量宏的实际值，用于"checks 与 src 是否同步"的核对。
 * 返回 1 表示抓到了，*out 被写入。抓不到返回 0（不判失败，只提示）。 */
static int grab_define(const char *src, const char *name, double *out)
{
    const char *p = src;
    size_t nlen = strlen(name);
    while ((p = strstr(p, name)) != NULL) {
        /* 要求形如 "const float NAME = <num>f" */
        if (p[strlen(name)] == ' ') {
            const char *eq = strchr(p, '=');
            if (eq != NULL && (size_t)(eq - p) < 80) {
                double v;
                if (sscanf(eq + 1, " %lf", &v) == 1) { *out = v; return 1; }
            }
        }
        p += nlen;
    }
    return 0;
}

static void check_thresholds(const char *perlin_src_path)
{
    const int W = 512, H = 512;
    const float SCALE = 50.0f;
    const int octaves = 4;
    const float persistence = 0.5f;
    /* 8 个种子，覆盖小整数与大整数，用来证明"验收不是靠运气挑的种子" */
    const int seeds[8] = {1337, 1, 42, 7, 12345, 20241126, 999983, 3141592};
    const int NSEED = 8;
    const size_t total = (size_t)W * (size_t)H;
    int si;
    int a_pass_count = 0, b_pass_count = 0;
    double bmin[4], bmax[4];
    int first;

    for (si = 0; si < NSEED; si++) {
        Share A = {0, 0, 0, 0}, B = {0, 0, 0, 0}, C = {0, 0, 0, 0};
        int x, y;

        init_perlin((unsigned int)seeds[si]);
        for (y = 0; y < H; y++) {
            for (x = 0; x < W; x++) {
                float v = fractal_noise((float)x / SCALE, (float)y / SCALE, octaves, persistence);
                double m = ((double)v + 1.0) * 0.5;

                classify_with(&A, m, 0.50, 0.60, 0.90);       /* (A) SPEC 原阈值 */
                classify_with(&B, m, THR_WATER, THR_SAND, THR_ROCK);  /* (B) terrain.c 实配 */

                /* (C) 不映射：直接用 v 套 SPEC 的 value 域阈值 */
                if (v < 0.0f)      C.water += 1.0;
                else if (v < 0.2f) C.sand  += 1.0;
                else if (v < 0.8f) C.grass += 1.0;
                else               C.rock  += 1.0;
            }
        }

        if (si == 0) {
            printf("THRESHOLD_HDR 组                  seed       water     sand    grass     rock   verdict\n");
            first = 1;
            (void)first;
        }

        printf("THRESHOLD_A   SPEC原阈值(标尺)  seed=%-9d water=%6.2f%% sand=%6.2f%% grass=%6.2f%% rock=%6.2f%%  %s\n",
               seeds[si], A.water / total * 100.0, A.sand / total * 100.0,
               A.grass / total * 100.0, A.rock / total * 100.0,
               share_ok(&A, total) ? "PASS" : "FAIL(预期)");
        printf("THRESHOLD_B   terrain.c实配    seed=%-9d water=%6.2f%% sand=%6.2f%% grass=%6.2f%% rock=%6.2f%%  %s\n",
               seeds[si], B.water / total * 100.0, B.sand / total * 100.0,
               B.grass / total * 100.0, B.rock / total * 100.0,
               share_ok(&B, total) ? "PASS" : "FAIL(异常!)");
        printf("THRESHOLD_C   不映射直接套     seed=%-9d water=%6.2f%% sand=%6.2f%% grass=%6.2f%% rock=%6.2f%%\n",
               seeds[si], C.water / total * 100.0, C.sand / total * 100.0,
               C.grass / total * 100.0, C.rock / total * 100.0);

        if (share_ok(&A, total)) a_pass_count++;
        if (share_ok(&B, total)) {
            b_pass_count++;
            if (b_pass_count == 1) {
                bmin[0] = bmax[0] = B.water / total * 100.0;
                bmin[1] = bmax[1] = B.sand  / total * 100.0;
                bmin[2] = bmax[2] = B.grass / total * 100.0;
                bmin[3] = bmax[3] = B.rock  / total * 100.0;
            } else {
                double v4[4];
                int k;
                v4[0] = B.water / total * 100.0; v4[1] = B.sand / total * 100.0;
                v4[2] = B.grass / total * 100.0; v4[3] = B.rock / total * 100.0;
                for (k = 0; k < 4; k++) {
                    if (v4[k] < bmin[k]) bmin[k] = v4[k];
                    if (v4[k] > bmax[k]) bmax[k] = v4[k];
                }
            }
        }
    }

    /* ---- 两条独立的 CHECK：A 是标尺（应 FAIL），B 是实配（应 PASS） ---- */
    {
        char line[512];
        sprintf(line, "SPEC原阈值(标尺) %d/%d 个种子落在验收区间（预期 0 —— 题目阈值不可直接落地）",
                a_pass_count, NSEED);
        /* A 组**期望**不达标：如果它达标了，说明噪声分布已经变了，需要复查 */
        check_head("Thresholds-SPEC-baseline", a_pass_count == 0, line);
        info("  A 组是标尺，刻意 FAIL：它证明题目 SPEC 的 value<0/<0.2/<0.8 套在真实分布上落不了地。");
        info("  若这条变 PASS，说明噪声分布变了（不是好事），请复查 Range/Fractal。");
    }
    {
        char line[512];
        sprintf(line, "terrain.c实配(%g/%g/%g) %d/%d 个种子达标；四类 min~max: "
                      "water %.2f~%.2f%% sand %.2f~%.2f%% grass %.2f~%.2f%% rock %.2f~%.2f%%",
                (double)THR_WATER, (double)THR_SAND, (double)THR_ROCK,
                b_pass_count, NSEED,
                bmin[0], bmax[0], bmin[1], bmax[1], bmin[2], bmax[2], bmin[3], bmax[3]);
        check_head("Thresholds-actual", b_pass_count == NSEED, line);
        info("  判定: water<30%% && 5%%<=sand<=20%% && 40%%<=grass<=80%% && 2%%<=rock<=20%%");
        info("  B 组必须全部通过；8 个种子的 min~max 说明验收不是靠挑种子凑出来的。");
    }

    /* ---- 与 terrain.c 源码做一次同步核对（防止"复制真相"静默失效） ---- */
    {
        char tpath[1024];
        char *tsrc = NULL;
        const char *slash = strrchr(perlin_src_path, '/');
        const char *bslash = strrchr(perlin_src_path, '\\');
        const char *last = (slash > bslash) ? slash : bslash;
        if (last != NULL) {
            size_t dlen = (size_t)(last - perlin_src_path) + 1;
            if (dlen < sizeof(tpath)) {
                memcpy(tpath, perlin_src_path, dlen);
                tpath[dlen] = '\0';
                strncat(tpath, "terrain.c", sizeof(tpath) - strlen(tpath) - 1);
                tsrc = read_file(tpath);
            }
        }
        if (tsrc != NULL) {
            double wl = -1, sl = -1, rl = -1;
            int got_w = grab_define(tsrc, "WATER_LINE", &wl);
            int got_s = grab_define(tsrc, "SAND_END", &sl);
            int got_r = grab_define(tsrc, "ROCK_START", &rl);
            int match = got_w && got_s && got_r
                     && fabs(wl - THR_WATER) < 1e-6
                     && fabs(sl - THR_SAND)  < 1e-6
                     && fabs(rl - THR_ROCK)  < 1e-6;

            if (match) {
                check_head("Thresholds-in-sync", 1,
                           "checks.c 的 B 组常量与 terrain.c 源码一致");
                info("  这条防止 checks 里硬编码的 src 常量后静默失效（等于复制了一份真相）。");
            } else if (got_w && got_s && got_r) {
                char line[512];
                sprintf(line, "checks.c 用 %g/%g/%g，terrain.c 实际 %g/%g/%g —— 不同步！",
                        (double)THR_WATER, (double)THR_SAND, (double)THR_ROCK, wl, sl, rl);
                check_head("Thresholds-in-sync", 0, line);
                info("  修法：把 checks.c 顶部的 THR_WATER/THR_SAND/THR_ROCK 改成 terrain.c 的值，");
                info("        或者反过来（以 terrain.c 为准，它是被交付的实物）。");
            } else {
                info("WARN: 无法从 terrain.c 解析 WATER_LINE/SAND_END/ROCK_START，跳过同步核对");
            }
            free(tsrc);
        } else {
            info("WARN: 读不到 terrain.c，跳过 checks 与 src 的常量同步核对");
        }
    }

    init_perlin(1337u);
}

/* ===================================================================== */
/* 9. Perm：置换表合法性                                                 */
/* ===================================================================== */
/* perm 是 perlin.c 里的 static 变量，从外部读不到。
 * 所以分两层来验：
 *   (a) 源码文本检查：必须出现 `static int perm[512]` 的定义、
 *       `perm[i + 256] = perm[i]` 的后半段复制、以及
 *       `for (i = 255; i > 0; i--)` 这个从后往前的 Fisher–Yates 洗牌循环。
 *       这三条同时成立 ⇒ perm[0..255] 是 0..255 的排列（Fisher–Yates 的正确
 *       写法必然产生排列），且 perm[256..511] 是其复制，下标到 511 都安全。
 *   (b) 行为检查：同一种子两次洗牌，采样值 bit-exact 完全相同；
 *       不同种子采样值几乎全部不同 —— 证明洗牌真的在执行，不是恒等表。
 * 这里读的文件路径由 main 参数给出（默认 ../src/perlin.c）。 */
static char *read_file(const char *path)
{
    FILE *fp = fopen(path, "rb");
    char *buf;
    long len;

    if (fp == NULL) return NULL;
    fseek(fp, 0, SEEK_END);
    len = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (len <= 0) { fclose(fp); return NULL; }
    buf = (char *)malloc((size_t)len + 1);
    if (buf == NULL) { fclose(fp); return NULL; }
    if (fread(buf, 1, (size_t)len, fp) != (size_t)len) { free(buf); fclose(fp); return NULL; }
    buf[len] = '\0';
    fclose(fp);
    return buf;
}

static void check_perm(const char *src_path)
{
    char *text = read_file(src_path);
    int has512, has_copy, has_shuffle;
    char line[512];

    if (text == NULL) {
        check_head("Perm", 0, "读不到源码文件（用第一个参数传 perlin.c 路径）");
        return;
    }
    has512     = (strstr(text, "static int perm[512]") != NULL);
    has_copy   = (strstr(text, "perm[i + 256] = perm[i]") != NULL);
    has_shuffle = (strstr(text, "for (i = 255; i > 0; i--)") != NULL);
    free(text);

    sprintf(line, "static int perm[512]=%d  perm[256..511]复制=%d  Fisher-Yates(255->1)=%d",
            has512, has_copy, has_shuffle);
    check_head("Perm", has512 && has_copy && has_shuffle, line);
    info("判定: 三条源码特征同时存在 ⇒ perm[0..255] 是 0..255 的排列，且 512 长不越界");

    {
        float a[4096], b[4096], c[4096];
        int i, same_ab = 0, diff_ac = 0;
        init_perlin(1337u);
        for (i = 0; i < 4096; i++) a[i] = perlin2D((float)(i % 64) * 0.13f, (float)(i / 64) * 0.21f);
        init_perlin(1337u);
        for (i = 0; i < 4096; i++) b[i] = perlin2D((float)(i % 64) * 0.13f, (float)(i / 64) * 0.21f);
        init_perlin(1338u);
        for (i = 0; i < 4096; i++) c[i] = perlin2D((float)(i % 64) * 0.13f, (float)(i / 64) * 0.21f);
        for (i = 0; i < 4096; i++) {
            if (memcmp(&a[i], &b[i], sizeof(float)) == 0) same_ab++;
            if (memcmp(&a[i], &c[i], sizeof(float)) != 0) diff_ac++;
        }
        sprintf(line, "同种子 bit-exact %d/4096, 换种子不同 %d/4096", same_ab, diff_ac);
        /* 注意：这里不能要求 4096/4096 —— 格点上的值恒为 0，
         * 两个种子当然都是 0，属于"本来就该相同"的采样点。
         * 所以判据是"不同种子下，非格点采样点 100% 不同"。 */
        check_head("Perm-reproducible", (same_ab == 4096) && (diff_ac >= 4096 - 64), line);
        info("判定: 同种子 4096/4096 全等；换种子时除格点（恒 0）外全部不同（允许至多 64 个格点采样值相同）");
    }
    init_perlin(1337u);
}

/* ===================================================================== */
/* 10. Neg-symmetry：负数区不应镜像重影（(int)x 截断的典型症状）         */
/* ===================================================================== */
/* 比较 v(-t, y) 与 v(+t, y)（t 取 (0,3] 内的随机小值，y 同）。
 * 正确实现：两侧属于不同的格子，相关系数接近 0。
 * 用 (int)x 截断：-0.3 与 0.3 都落进 [0,1) 同一格且位移互为相反，
 * 会出现强正/负相关 → 画面在 x=0 两侧对称。
 * 判据：|r| < 0.3。 */
static void check_negative_symmetry(void)
{
    const int N = 50000;
    double m1 = 0, m2 = 0, s11 = 0, s22 = 0, s12 = 0, r;
    int i;

    for (i = 0; i < N; i++) {
        float t = 0.013f + 2.9f * rnd_unit();
        float y = 0.31f + 2.0f * rnd_unit();
        double a = perlin2D(-t, y);
        double b = perlin2D(t, y);
        m1 += a; m2 += b; s11 += a * a; s22 += b * b; s12 += a * b;
    }
    m1 /= N; m2 /= N;
    r = (s12 / N - m1 * m2) / sqrt((s11 / N - m1 * m1) * (s22 / N - m2 * m2));
    {
        char line[256];
        sprintf(line, "corr(v(-t,y), v(+t,y)) = %+.4f", r);
        check_head("Neg-symmetry", fabs(r) < 0.3, line);
        info("判定: |r|<0.3（接近 ±1 说明 (int)x 截断导致 x=0 两侧镜像）");
    }
}

/* ===================================================================== */
/* 11. Histogram：灰度分布摘要（给报告解释"图偏灰"）                      */
/* ===================================================================== */
static void check_histogram(void)
{
    const int W = 512, H = 512;
    const float SCALE = 50.0f;
    int hist[16];
    int o, x, y;

    for (o = 0; o < 16; o++) hist[o] = 0;
    for (y = 0; y < H; y++) {
        for (x = 0; x < W; x++) {
            float g = (fractal_noise((float)x / SCALE, (float)y / SCALE, 4, 0.5f) + 1.0f) * 0.5f;
            int b = (int)(g * 16.0f);
            if (b < 0) b = 0;
            if (b > 15) b = 15;
            hist[b]++;
        }
    }
    info("灰度直方图（16 段，每段 16 级；oct4/p0.5/seed1337）:");
    for (o = 0; o < 16; o++) {
        printf("HIST [%3d-%3d] %8d %6.2f%%\n", o * 16, o * 16 + 15, hist[o],
               (double)hist[o] / (double)(W * H) * 100.0);
    }
}

/* ===================================================================== */
int main(int argc, char **argv)
{
    const char *src_path = "../src/perlin.c";

    if (argc > 1) {
        src_path = argv[1];
    }

    printf("=== checks.exe: Perlin 数值自检 (built %s %s) ===\n", __DATE__, __TIME__);
    printf("perlin.c: %s\n", src_path);
    printf("\n");

    init_perlin(1337u);

    check_range();
    printf("\n");
    check_grid();
    printf("\n");
    check_grid_autocorr();
    printf("\n");
    check_continuity();
    printf("\n");
    check_fade_deriv();
    printf("\n");
    check_fade_profile();
    printf("\n");
    check_fractal();
    printf("\n");
    check_octave_sweep();
    printf("\n");
    check_thresholds(argc > 1 ? argv[1] : "..\\src\\perlin.c");
    printf("\n");
    check_perm(src_path);
    printf("\n");
    check_negative_symmetry();
    printf("\n");
    check_histogram();

    printf("\nSUMMARY PASS=%d FAIL=%d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
