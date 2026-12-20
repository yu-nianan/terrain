/*
 * bench_diag2.c —— 追查"第 5 层起每层变贵"的真正原因
 *
 * bench_diag.c [1] 的结果（两种频率分布都测）：
 *   相邻坐标（fx=y=px/50 恒定）            随机坐标（hash(i)*10.24）
 *   layer1  x∈[0,10)    9.27 ns           x∈[0,10)    ~10 ns
 *   layer4  x∈[0,82)   11.44 ns           x∈[0,82)    ~10 ns
 *   layer5  x∈[0,163)  18.48 ns           x∈[0,163)   ~16 ns
 *   layer6  x∈[0,327)  24.67 ns           x∈[0,327)   ~24 ns
 *   layer7  x∈[0,654)  20.61 ns           x∈[0,654)   ~20 ns
 * 两种分布一起变慢 ⇒ 不是"相邻坐标落在同一格"的依赖链，而是**输入 x 的量级**本身。
 *
 * 但 bench_float32.c 的隔离测试显示 floorf 内联序列在 [0,1308) 内恒为 1.09~1.2 ns。
 * 所以差距一定来自 perlin2D 内部别处。本文件把 perlin2D 逐步"切片"：
 *   S1 只做 floorf+取模（原写法）
 *   S2 S1 + fade
 *   S3 S2 + 6 次 perm 查表
 *   S4 S3 + 4 次 grad + 3 次 lerp（≈ 完整 perlin2D）
 * 每一项都在同一批输入上测，看差距从哪一步开始出现。
 *
 * 编译：
 *   gcc -std=c99 -Wall -Wextra -O2 bench_diag2.c -I ..\..\src -o out\bench_diag2.exe
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#include "../src/perlin.c"     /* 拿 static perm[]；bench 专用，src 不动 */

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

/* 输入：一层坐标的 1024x1024 个点（x/y 相邻，和整图一致） */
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

/* S1: floorf + 取模 */
static float s1(float x, float y) { return (float)(((int)floorf(x) & 255) + ((int)floorf(y) & 255)) + (x - floorf(x)) + (y - floorf(y)); }
/* S2: + fade */
static float s2(float x, float y)
{
    int X0 = (int)floorf(x) & 255, Y0 = (int)floorf(y) & 255;
    float xf = x - floorf(x), yf = y - floorf(y);
    return (float)(X0 + Y0) + fade(xf) + fade(yf);
}
/* S3: + perm 查表（不取 grad） */
static float s3(float x, float y)
{
    int X0 = (int)floorf(x) & 255, Y0 = (int)floorf(y) & 255;
    float xf = x - floorf(x), yf = y - floorf(y);
    int a = perm[X0] + Y0, b = perm[X0 + 1] + Y0;
    int aa = perm[a], ab = perm[a + 1], ba = perm[b], bb = perm[b + 1];
    return (float)(aa + ab + ba + bb) + fade(xf) + fade(yf);
}
/* S4: 完整 perlin2D 逻辑（= perlin_v0） */
static float s4(float x, float y)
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
    fn fns[4] = {s1, s2, s3, s4};
    const char *nm[4] = {"S1 floorf", "S2 +fade", "S3 +perm查表", "S4 完整perlin2D"};

    init_perlin(1337u);

    printf("\n== perlin2D 逐步切片，同一批输入（1024x1024 点/层，ns/次）==\n");
    printf("layer  x范围        ");
    for (k = 0; k < 4; k++) printf("%16s", nm[k]);
    printf("\n");

    for (layer = 0; layer < 8; layer++) {
        int n = 0;
        float *p = make_xy(layer, &n);
        float freq = (float)(1 << layer);
        printf("%-6d [0,%-8.1f)", layer + 1, 511.0f / SCALE * freq);
        for (k = 0; k < 4; k++) {
            printf("%16.2f", run(fns[k], p, n));
        }
        printf("\n");
        free(p);
    }

    /* 对照：同样坐标范围，但 y 固定为 0（去掉 y 方向的独立性） */
    printf("\n== 对照：只变 x，y 恒为 0（同样 ns/次）==\n");
    printf("layer  x范围            S4 完整perlin2D\n");
    for (layer = 0; layer < 8; layer++) {
        int n = 0;
        float *p = make_xy(layer, &n);
        int i;
        for (i = 0; i < n; i++) p[2 * i + 1] = 0.0f;
        printf("%-6d [0,%-8.1f)   %16.2f\n", layer + 1, 511.0f / SCALE * (float)(1 << layer), run(s4, p, n));
        free(p);
    }

    (void)sink_i;
    return 0;
}
