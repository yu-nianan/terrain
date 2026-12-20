/*
 * bench_jit2.c —— 夹逼"某一条指令"为什么会让整段代码慢 2~3 倍
 *
 * 已知（均可复现，见 bench_jit.c / bench_diag2.c / bench_grad.c）：
 *   - 在同一批整图坐标上，perlin2D 原样的耗时随"层号"跳：层1-3 ≈ 8 ns，层5 ≈ 16 ns
 *   - 把 grad 的三条 ?: 换成无分支写法**没有**帮助
 *   - S1(floorf)/S2(+fade)/S3(+perm) 三个切片都稳定在 3.0/4.6/5.3 ns
 *   - 单独一条 (int)floorf(x) 在任何层都是 +0.85 ns，与层号无关
 *   ⇒ 慢的不是某一条指令本身，而是"当整段代码处于某个状态时，某类指令变慢"。
 *
 * 本文件用"加料/减料"的办法夹逼：
 *   以 S3（floorf + fade + 6 次 perm 查表，实测所有层都 5.3 ns）为底，
 *   逐步加入 perlin2D 的其余成分（4 次 grad + 3 次 lerp、以及 seq 依赖），
 *   看哪一步开始出现"层 5 变慢"。
 *
 * 编译：
 *   gcc -std=c99 -Wall -Wextra -O2 bench_jit2.c -I ..\..\src -o out\bench_jit2.exe
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#include "../src/perlin.c"   /* perm[] / fade / lerp / grad；bench 专用，src 不动 */

#define REPS 5
#define SCALE 50.0f
#define CALLS 1048576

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
static volatile int   sink_i;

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

static float *make_xy(int layer, int n)
{
    float freq = (float)(1 << layer);
    float *p = (float *)malloc(sizeof(float) * (size_t)n * 2);
    int i, k = 0;
    for (i = 0; i < n; i++) {
        int x = i % 512, y = (i / 512) % 512;
        p[k++] = ((float)x / SCALE) * freq;
        p[k++] = ((float)y / SCALE) * freq;
    }
    return p;
}

/* T1：floorf + fade + 6 次查表（= 旧 S3，已知平稳） */
static float t1(float x, float y)
{
    int X0 = (int)floorf(x) & 255, Y0 = (int)floorf(y) & 255;
    float xf = x - floorf(x), yf = y - floorf(y);
    int a = perm[X0] + Y0, b = perm[X0 + 1] + Y0;
    int aa = perm[a], ab = perm[a + 1], ba = perm[b], bb = perm[b + 1];
    return (float)(aa + ab + ba + bb) + fade(xf) + fade(yf);
}
/* T2：= T1 + 4 次 grad + 3 次 lerp（= 完整 perlin2D） */
static float t2(float x, float y)
{
    int X0 = (int)floorf(x) & 255, Y0 = (int)floorf(y) & 255;
    float xf = x - floorf(x), yf = y - floorf(y);
    float u = fade(xf), v = fade(yf);
    int a = perm[X0] + Y0, b = perm[X0 + 1] + Y0;
    int aa = perm[a], ab = perm[a + 1], ba = perm[b], bb = perm[b + 1];
    float g00 = grad(aa, xf, yf), g10 = grad(ba, xf - 1, yf);
    float g01 = grad(ab, xf, yf - 1), g11 = grad(bb, xf - 1, yf - 1);
    return lerp(lerp(g00, g10, u), lerp(g01, g11, u), v);
}
/* T3：= T1 + grad，但 grad 的结果只做加法（无 lerp） */
static float t3(float x, float y)
{
    int X0 = (int)floorf(x) & 255, Y0 = (int)floorf(y) & 255;
    float xf = x - floorf(x), yf = y - floorf(y);
    int a = perm[X0] + Y0, b = perm[X0 + 1] + Y0;
    int aa = perm[a], ab = perm[a + 1], ba = perm[b], bb = perm[b + 1];
    return grad(aa, xf, yf) + grad(ba, xf - 1, yf) + grad(ab, xf, yf - 1) + grad(bb, xf - 1, yf - 1);
}
/* T4：= T1 + 4 次不带分支的点积（直接算 4 个角的梯度点积，不经过 grad 的 ?:） */
static float t4(float x, float y)
{
    int X0 = (int)floorf(x) & 255, Y0 = (int)floorf(y) & 255;
    float xf = x - floorf(x), yf = y - floorf(y);
    int a = perm[X0] + Y0, b = perm[X0 + 1] + Y0;
    int aa = perm[a], ab = perm[a + 1], ba = perm[b], bb = perm[b + 1];
    /* 用 h&15 查一张 16 项常量表，避免 ?: */
    static const float DX[16] = {1,0,-1,0, 1,0,-1,0, 1,0,-1,0, 1,0,-1,0};
    static const float DY[16] = {0,1,0,-1, 0,1,0,-1, 0,1,0,-1, 0,1,0,-1};
    int h;
    float s = 0.0f;
    h = aa & 15; s += xf*DX[h] + yf*DY[h];
    h = ba & 15; s += (xf-1)*DX[h] + yf*DY[h];
    h = ab & 15; s += xf*DX[h] + (yf-1)*DY[h];
    h = bb & 15; s += (xf-1)*DX[h] + (yf-1)*DY[h];
    return s + fade(xf) + fade(yf);
}

typedef float (*fn)(float, float);
static double run(fn f, const float *p, int n)
{
    double v[REPS];
    int r, i;
    for (r = 0; r < REPS; r++) {
        float acc = 0.0f;
        double t0 = now_ms();
        for (i = 0; i < n; i++) acc += f(p[2 * i], p[2 * i + 1]);
        v[r] = now_ms() - t0;
        sink_f = acc;
    }
    return median(v, REPS) * 1e6 / (double)n;
}

int main(void)
{
    int layer, k;
    fn fns[4] = {t1, t2, t3, t4};
    const char *nm[4] = {"T1 fade+perm", "T2 完整perlin2D", "T3 +grad(无lerp)", "T4 点积查表无分支"};

    init_perlin(1337u);
    (void)sink_i;

    printf("\n== 加料法夹逼（整图坐标，ns/次）==\n");
    printf("layer  x范围        ");
    for (k = 0; k < 4; k++) printf("%18s", nm[k]);
    printf("\n");
    for (layer = 0; layer < 8; layer++) {
        int n = CALLS;
        float *p = make_xy(layer, n);
        printf("%-6d [0,%-9.1f)", layer + 1, 511.0f / SCALE * (float)(1 << layer));
        for (k = 0; k < 4; k++) printf("%18.2f", run(fns[k], p, n));
        printf("\n");
        free(p);
    }
    return 0;
}
