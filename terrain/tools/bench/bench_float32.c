/*
 * bench_float32.c —— 候选优化 #2 的量化：坐标落在 [0.5, 1) 的 float 转 int 很慢
 *
 * 起因：bench_diag.c 逐层测量显示，layer 5-7（x 范围 [0,163)~[0,654)）的
 *       ns/perlin2D 是 layer 1 的 2.0~2.7 倍，而 layer 1-3 恒定。
 *       floorf(x) 的实现是 cvttss2si + cvtsi2ss + cmpnless + andps +
 *       subss + orps（见 out/perlin_O2.s），其中 cvtsi2ss 的延迟/吞吐
 *       在某些数值范围内会变慢；而 x 的小数部分落在 [0.5,1) 时最慢。
 *       整图里越往后的层，坐标范围越大，命中"坏小数部分"的概率不同。
 *
 * 本测试不依赖噪声，直接测"float -> int 取整"这条指令序列在不同输入下的耗时，
 * 用真实整图坐标生成输入（与本项目完全同样的数值分布）。
 *
 * 编译：
 *   gcc -std=c99 -Wall -Wextra -O2 bench_float32.c -o out\bench_f32.exe
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#define CALLS 4194304     /* 4M 次 */
#define REPS  5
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

static volatile int   sink_i;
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

#define MAXV ((size_t)CALLS)

int main(void)
{
    float *buf = (float *)malloc(sizeof(float) * MAXV);
    size_t i;
    int r;

    if (!buf) { fprintf(stderr, "alloc 失败\n"); return 1; }

    /* 用真实整图坐标填 buf：x = (px/SCALE) * 2^layer */
    {
        size_t k = 0;
        int layer;
        for (layer = 0; layer < 8 && k < MAXV; layer++) {
            float freq = (float)(1 << layer);
            int y, x;
            for (y = 0; y < 512 && k < MAXV; y++)
                for (x = 0; x < 512 && k < MAXV; x++)
                    buf[k++] = ((float)x / SCALE) * freq;
        }
    }

    printf("\n== 纯取整开销：每层坐标单独测（%d 次/项，min of %d）==\n", CALLS, REPS);
    printf("layer  x范围          floorf 内联版 ns/次   (int)x 截断 ns/次   FastFloor ns/次\n");
    {
        int layer;
        for (layer = 0; layer < 8; layer++) {
            float freq = (float)(1 << layer);
            size_t base = (size_t)layer * 512 * 512;
            double tI[REPS], tT[REPS], tF[REPS];
            double mi, mt, mf;

            for (r = 0; r < REPS; r++) {
                /* floorf 版：完全复刻 perlin.c:148 的写法 */
                double t0 = now_ms();
                int acc = 0;
                for (i = base; i < base + 262144; i++) {
                    acc += (int)floorf(buf[i]) & 255;
                }
                tI[r] = now_ms() - t0;
                sink_i = sink_i + acc;

                /* (int) 截断版 */
                t0 = now_ms();
                acc = 0;
                for (i = base; i < base + 262144; i++) {
                    acc += (int)buf[i] & 255;
                }
                tT[r] = now_ms() - t0;
                sink_i = sink_i + acc;

                /* FastFloor 版 */
                t0 = now_ms();
                acc = 0;
                for (i = base; i < base + 262144; i++) {
                    float v = buf[i];
                    int q = (int)v;
                    q = q - (v < (float)q);
                    acc += q & 255;
                }
                tF[r] = now_ms() - t0;
                sink_i = sink_i + acc;
            }
            mi = median(tI, REPS) * 1e6 / 262144.0;
            mt = median(tT, REPS) * 1e6 / 262144.0;
            mf = median(tF, REPS) * 1e6 / 262144.0;
            printf("%-6d [0,%-10.1f)  %18.3f  %19.3f  %14.3f\n",
                   layer + 1, 511.0f / SCALE * freq, mi, mt, mf);
        }
    }

    /* 附加：小数部分落在不同区间时的 floorf 耗时（定位"哪段数值慢"） */
    printf("\n== 小数部分（x - floorf(x)）落在不同区间时，同一段 floorf 的耗时 ==\n");
    printf("%-16s %14s\n", "小数部分区间", "ns/次");
    {
        int b;
        for (b = 0; b < 8; b++) {
            double t[REPS];
            double lo = (double)b / 8.0, hi = (double)(b + 1) / 8.0;
            size_t n = 0;
            float *tmp = (float *)malloc(sizeof(float) * 262144);
            for (i = 0; i < 262144; i++) {
                /* 整数部分固定 1000，小数部分均匀落在 [lo, hi) */
                tmp[i] = 1000.0f + (float)(lo + (hi - lo) * ((double)(i % 1024) / 1024.0));
            }
            for (r = 0; r < REPS; r++) {
                double t0 = now_ms();
                int acc = 0;
                for (n = 0; n < 262144; n++) acc += (int)floorf(tmp[n]) & 255;
                t[r] = now_ms() - t0;
                sink_i = sink_i + acc;
            }
            printf("[%.3f, %.3f) %14.3f\n", lo, hi, median(t, REPS) * 1e6 / 262144.0);
            free(tmp);
        }
    }

    free(buf);
    return 0;
}
