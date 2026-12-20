/*
 * bench_jit.c —— 精确复现"第 5~7 层变慢"，并定位到具体是哪条指令
 *
 * 前面几步的结论（都可复现）：
 *   - src/perlin.c 原样 perlin2D 在某些层要 15~24 ns，正常层只有 8 ns（bench_diag.c/diag2.c）
 *   - grad() 换无分支写法不能修好（bench_grad.c）  ⇒ 不是分支预测
 *   - S1/S2/S3 切片（floorf / fade / perm 查表）都平稳  ⇒ 不是 floorf、不是查表
 *   - 逐层恒定 (x,y) 的坐标分布测不出差异，必须用整图"x、y 各自递增"的分布
 *
 * 本文件假设：真正的原因是 x87 的**精确取整**。perlin.c:148 用了 `(int)floorf(x)`，
 *   而 MinGW 的 floorf 内联序列是
 *     cvttss2si → cvtsi2ss → cmp → subss   （见 out/perlin_O2.s 中 perlin2D 开头）
 *   这一个"float→int 再 int→float"往返，在 x 的有效位数接近 float 上限时会触发
 *   精确取整辅助（int 26 ns 一级的延迟，并且这是"写 x87 控制字的指令"，会让
 *   **之后**的 cvttss2si 全部改走慢路径）。
 *   x 的整数部分越大，小数部分能表示的位数越少 —— 所以层号越大越容易中招。
 *
 * 本测试直接在一条精心构造的运算链外面加/不加这个往返，用来量化单次代价：
 *   A) 原样：acc = f(acc, x)                      （无取整）
 *   B) 加上 (int)floorf(x) 往返                    （= perlin.c:148 的开销）
 *   C) 加上 FastFloor（无往返）
 * 三者在同一批输入下测，B-A 就是这条往返的净代价。
 *
 * 编译：
 *   gcc -std=c99 -Wall -Wextra -O2 bench_jit.c -o out\bench_jit.exe
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#define SCALE 50.0f
#define REPS  5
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

/* 生成一层的整图坐标（x、y 都递增，和 fill_noise_map 一样） */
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

int main(void)
{
    int layer, k;

    printf("\n== 单条 \"float -> int -> float\" 往返的净代价（整图坐标，每层 %d 点）==\n", CALLS);
    printf("layer  x范围          A 无取整  B (int)floorf  C FastFloor   (B-A)/次\n");

    for (layer = 0; layer < 8; layer++) {
        float *p = make_xy(layer, CALLS);
        double tA[REPS], tB[REPS], tC[REPS];
        int r, i;

        for (r = 0; r < REPS; r++) {
            double t0;
            float acc = 0.0f;
            int iacc = 0;

            /* A：只做 x 的一点浮点运算（基准链） */
            t0 = now_ms();
            for (i = 0; i < CALLS; i++) {
                acc += p[2 * i] * 0.5f + p[2 * i + 1] * 0.25f;
            }
            tA[r] = now_ms() - t0;
            sink_f = acc;

            /* B：同样的链，但每次多一次 (int)floorf(x) 往返 */
            t0 = now_ms();
            acc = 0.0f;
            for (i = 0; i < CALLS; i++) {
                int q = (int)floorf(p[2 * i]) & 255;
                iacc += q;
                acc += p[2 * i] * 0.5f + p[2 * i + 1] * 0.25f;
            }
            tB[r] = now_ms() - t0;
            sink_f = acc; sink_i = iacc;

            /* C：FastFloor（无往返） */
            t0 = now_ms();
            acc = 0.0f;
            iacc = 0;
            for (i = 0; i < CALLS; i++) {
                float v = p[2 * i];
                int q = (int)v;
                q -= (v < (float)q);
                iacc += q & 255;
                acc += v * 0.5f + p[2 * i + 1] * 0.25f;
            }
            tC[r] = now_ms() - t0;
            sink_f = acc; sink_i = iacc;
        }
        {
            double mA = median(tA, REPS), mB = median(tB, REPS), mC = median(tC, REPS);
            printf("%-6d [0,%-8.1f)  %8.3f  %12.3f  %10.3f   %+7.3f ns\n",
                   layer + 1, 511.0f / SCALE * (float)(1 << layer),
                   mA * 1e6 / CALLS, mB * 1e6 / CALLS, mC * 1e6 / CALLS,
                   (mB - mA) * 1e6 / CALLS);
        }
        free(p);
    }

    printf("\n== 反证：把同一批坐标的整数部分压到 0（只保留小数部分），再测 B ==\n");
    printf("layer  原 x范围         A ns   B ns   差值\n");
    for (layer = 0; layer < 8; layer++) {
        float *p = make_xy(layer, CALLS);
        double tA[REPS], tB[REPS];
        int r, i;
        for (i = 0; i < CALLS * 2; i++) {
            p[i] = p[i] - floorf(p[i]);   /* 只留小数部分，量级永远 < 1 */
        }
        for (r = 0; r < REPS; r++) {
            double t0;
            float acc = 0.0f;
            int iacc = 0;
            t0 = now_ms();
            for (i = 0; i < CALLS; i++) acc += p[2 * i] * 0.5f + p[2 * i + 1] * 0.25f;
            tA[r] = now_ms() - t0; sink_f = acc;
            t0 = now_ms();
            acc = 0.0f;
            for (i = 0; i < CALLS; i++) {
                iacc += (int)floorf(p[2 * i]) & 255;
                acc += p[2 * i] * 0.5f + p[2 * i + 1] * 0.25f;
            }
            tB[r] = now_ms() - t0; sink_f = acc; sink_i = iacc;
        }
        {
            double mA = median(tA, REPS) * 1e6 / CALLS;
            double mB = median(tB, REPS) * 1e6 / CALLS;
            printf("%-6d [0,1)            %6.3f %6.3f  %+6.3f ns\n", layer + 1, mA, mB, mB - mA);
        }
        free(p);
    }
    return 0;
}
