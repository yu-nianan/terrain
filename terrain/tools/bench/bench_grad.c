/*
 * bench_grad.c —— 定位："第 5 层起慢 2~3 倍"是 grad() 的四条分支造成的吗？
 *
 * 现象（bench_diag2.c，两轮重复一致）：
 *   S1 floorf / S2 +fade / S3 +perm 查表   在 8 个层上全部持平（3.0 / 4.6 / 5.3 ns）
 *   S4 完整 perlin2D：layer1-3 ≈ 8.0 ns，layer5 15.9 ns，layer6 21.8 ns，layer7 18.5 ns
 *   ⇒ 拐点精确落在"加上 4 次 grad + 3 次 lerp"之后。
 *
 * grad() 是 perlin.c:121-133，内部有三条数据相关分支：
 *   float u = (h < 8) ? x : y;
 *   float v = (h < 8) ? y : x;
 *   float first  = ((h & 1) != 0) ? -u : u;
 *   float second = ((h & 2) != 0) ? -v : v;
 *   分支取决于 perm 查出来的随机值 h —— 分支预测器完全猜不中。
 *   若它真是原因：把它换成无分支写法，耗时应该回到 ~8 ns，而且各层持平。
 *
 * 本文件对照 perlin2D 的 4 个版本（都基于同一份 perm 表，输出必须逐位一致）：
 *   P0 原样（grad 带三条 ?: 分支）
 *   P1 grad 无分支（用位运算 + 符号翻转，不产生条件跳转）
 *   P2 P1 + 复用 floorf 结果
 *   P3 P2 + 无分支 fade/lerp 写法（lerp 用 a+t*(b-a)，本来就无分支）
 *
 * 编译：
 *   gcc -std=c99 -Wall -Wextra -O2 bench_grad.c -I ..\..\src -o out\bench_grad.exe
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#include "../src/perlin.c"     /* 拿 static perm[] / fade / lerp；bench 专用，src 不动 */

#define REPS 5
#define SCALE 50.0f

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

static float *make_xy(int layer, int *count)
{
    float freq = (float)(1 << layer);
    int n = 1024 * 1024;
    float *p = (float *)malloc(sizeof(float) * (size_t)n * 2);
    int y, x, k = 0;
    for (y = 0; y < 1024; y++)
        for (x = 0; x < 1024; x++) {
            p[k++] = ((float)(x % 512) / SCALE) * freq;
            p[k++] = ((float)(y % 512) / SCALE) * freq;
        }
    *count = n;
    return p;
}

/* ---------- P0：与 src/perlin.c:138-179 完全一致 ---------- */
static float p0(float x, float y)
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

/* ---------- P1：grad 改无分支 ----------
 * 原意：h<8 ? x : y  →  用掩码在 x/y 之间选；符号翻转用整数符号位。
 * 数学上与 grad() 完全等价（逐位相同的 float 结果）。 */
static float grad_nobranch(int hash, float x, float y)
{
    int h = hash & 15;
    /* u = (h<8)?x:y ; v = (h<8)?y:x
     * 掩码 m = (h<8) ? 0xFFFFFFFF : 0 */
    unsigned m = (unsigned)((h - 8) >> 31);         /* h<8 -> -1 (全 1)，否则 0 */
    float u = (m == 0xFFFFFFFFu) ? x : y;
    float v = (m == 0xFFFFFFFFu) ? y : x;
    /* first = (h&1) ? -u : u 、second = (h&2) ? -v : v —— 用符号位翻转，无跳转 */
    unsigned s1 = (unsigned)(-(h & 1)) ;            /* h&1 -> 0xFFFFFFFF(取负) */
    unsigned s2 = (unsigned)(-((h >> 1) & 1));
    float fu = u, fv = v;
    { unsigned b1 = (s1 & 0x80000000u); fu = (b1 ? -fu : fu); }
    { unsigned b2 = (s2 & 0x80000000u); fv = (b2 ? -fv : fv); }
    return fu + fv;
}
static float p1(float x, float y)
{
    int X0 = (int)floorf(x) & 255, Y0 = (int)floorf(y) & 255;
    float xf = x - floorf(x), yf = y - floorf(y);
    float u = fade(xf), v = fade(yf);
    int a = perm[X0] + Y0, b = perm[X0 + 1] + Y0;
    int aa = perm[a], ab = perm[a + 1], ba = perm[b], bb = perm[b + 1];
    float g00 = grad_nobranch(aa, xf, yf), g10 = grad_nobranch(ba, xf - 1, yf);
    float g01 = grad_nobranch(ab, xf, yf - 1), g11 = grad_nobranch(bb, xf - 1, yf - 1);
    return lerp(lerp(g00, g10, u), lerp(g01, g11, u), v);
}

/* ---------- P2：P1 + 复用 floorf ---------- */
static float p2(float x, float y)
{
    float fx = floorf(x), fy = floorf(y);
    int X0 = (int)fx & 255, Y0 = (int)fy & 255;
    float xf = x - fx, yf = y - fy;
    float u = fade(xf), v = fade(yf);
    int a = perm[X0] + Y0, b = perm[X0 + 1] + Y0;
    int aa = perm[a], ab = perm[a + 1], ba = perm[b], bb = perm[b + 1];
    float g00 = grad_nobranch(aa, xf, yf), g10 = grad_nobranch(ba, xf - 1, yf);
    float g01 = grad_nobranch(ab, xf, yf - 1), g11 = grad_nobranch(bb, xf - 1, yf - 1);
    return lerp(lerp(g00, g10, u), lerp(g01, g11, u), v);
}

/* ---------- P3：P2 + FastFloor ---------- */
static float p3(float x, float y)
{
    int ix = (int)x; ix -= (x < (float)ix);
    int iy = (int)y; iy -= (y < (float)iy);
    int X0 = ix & 255, Y0 = iy & 255;
    float xf = x - (float)ix, yf = y - (float)iy;
    float u = fade(xf), v = fade(yf);
    int a = perm[X0] + Y0, b = perm[X0 + 1] + Y0;
    int aa = perm[a], ab = perm[a + 1], ba = perm[b], bb = perm[b + 1];
    float g00 = grad_nobranch(aa, xf, yf), g10 = grad_nobranch(ba, xf - 1, yf);
    float g01 = grad_nobranch(ab, xf, yf - 1), g11 = grad_nobranch(bb, xf - 1, yf - 1);
    return lerp(lerp(g00, g10, u), lerp(g01, g11, u), v);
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
    fn fns[4] = {p0, p1, p2, p3};
    const char *nm[4] = {"P0 原样", "P1 grad无分支", "P2 +复用floorf", "P3 +FastFloor"};
    double base = 0.0;
    double maxdiff = 0.0;
    int x, y;

    init_perlin(1337u);

    /* 一致性：4 个版本在 512x512 正坐标 + 负坐标上必须逐位一致 */
    for (y = -32; y < 544; y++)
        for (x = -32; x < 544; x++) {
            float fx = (float)x / SCALE, fy = (float)y / SCALE;
            float r0 = p0(fx, fy);
            for (k = 1; k < 4; k++) {
                double d = fabs((double)r0 - (double)fns[k](fx, fy));
                if (d > maxdiff) maxdiff = d;
            }
        }
    printf("\n一致性校验（576x576 含负坐标）：P1/P2/P3 与 P0 最大绝对误差 = %.9f\n", maxdiff);

    printf("\n== perlin2D 四个版本，同一批输入（1024x1024 点/层，ns/次）==\n");
    printf("layer  x范围        ");
    for (k = 0; k < 4; k++) printf("%15s", nm[k]);
    printf("\n");
    for (layer = 0; layer < 8; layer++) {
        int n = 0;
        float *p = make_xy(layer, &n);
        printf("%-6d [0,%-8.1f)", layer + 1, 511.0f / SCALE * (float)(1 << layer));
        for (k = 0; k < 4; k++) printf("%15.2f", run(fns[k], p, n));
        printf("\n");
        free(p);
    }

    printf("\n== 整图口径：用 fractal 叠 1/2/4/6/8 层（1024x1024 点，ms）==\n");
    {
        int octs[] = {1, 2, 4, 6, 8};
        int no = (int)(sizeof(octs) / sizeof(octs[0]));
        int o;
        printf("%-8s %10s %14s %10s\n", "octaves", "P0", "P3", "P0/P3");
        for (o = 0; o < no; o++) {
            double v[2][REPS];
            int r, i2;
            for (r = 0; r < REPS; r++) {
                float acc;
                double t0;
                t0 = now_ms();
                acc = 0.0f;
                for (i2 = 0; i2 < 1024 * 1024; i2++) {
                    float fx = (float)(i2 % 512) / SCALE, fy = (float)(i2 / 512 % 512) / SCALE;
                    float sum = 0.0f, amp = 1.0f, freq = 1.0f, maxAmp = 0.0f;
                    int i;
                    for (i = 0; i < octs[o]; i++) {
                        sum += p0(fx * freq, fy * freq) * amp;
                        maxAmp += amp; amp *= 0.5f; freq *= 2.0f;
                    }
                    acc += sum / maxAmp;
                }
                v[0][r] = now_ms() - t0; sink_f = acc;

                t0 = now_ms();
                acc = 0.0f;
                for (i2 = 0; i2 < 1024 * 1024; i2++) {
                    float fx = (float)(i2 % 512) / SCALE, fy = (float)(i2 / 512 % 512) / SCALE;
                    float sum = 0.0f, amp = 1.0f, freq = 1.0f, maxAmp = 0.0f;
                    int i;
                    for (i = 0; i < octs[o]; i++) {
                        sum += p3(fx * freq, fy * freq) * amp;
                        maxAmp += amp; amp *= 0.5f; freq *= 2.0f;
                    }
                    acc += sum / maxAmp;
                }
                v[1][r] = now_ms() - t0; sink_f = acc;
            }
            {
                double m0 = median(v[0], REPS), m3 = median(v[1], REPS);
                if (o == 0) base = m3;
                printf("%-8d %10.3f %14.3f %10.2fx\n", octs[o], m0, m3, m0 / m3);
            }
        }
        (void)base;
    }
    return 0;
}
