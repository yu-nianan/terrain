/*
 * bench_perm.c —— 最后一组微实验：perm 查表延迟、SSE 状态保存、结构体复制
 *
 * 结论导向：整图重算里 perlin2D 的单次耗时在 -O2 下约 10 ns（oct=1/2 实测），
 *   但 oct>=5 时能涨到 18~28 ns。前面已经排除：
 *     floorf 写法、grad 分支、cache/TLB、内存布局、内存顺序。
 *   本文件测剩下三个候选：
 *     a) perm 表连续两次查表（perm[perm[i]]) 的依赖链延迟
 *     b) perlin2D 函数序言/尾声保存 %xmm6-9 的开销（汇编里 measurably 有）
 *     c) AoS vs SoA：地形上色时逐像素读 map[y][x] 的代价（float** 行指针跳转）
 *
 * 编译：
 *   gcc -std=c99 -Wall -Wextra -O2 bench_perm.c -o out\bench_perm.exe
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#define CALLS 4194304
#define REPS  5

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

static int perm[512];

int main(void)
{
    int i, r;
    int *idx = (int *)malloc(sizeof(int) * CALLS);

    /* 造一张和 src 一样的置换表 */
    for (i = 0; i < 256; i++) perm[i] = i;
    {
        unsigned s = 1337u;
        for (i = 255; i > 0; i--) {
            int j, tmp;
            s = s * 1103515245u + 12345u;
            j = (int)((s >> 16) & 0x7fffu) % (i + 1);
            tmp = perm[i]; perm[i] = perm[j]; perm[j] = tmp;
        }
        for (i = 0; i < 256; i++) perm[i + 256] = perm[i];
    }
    for (i = 0; i < CALLS; i++) idx[i] = i & 255;

    printf("\n== 依赖链延迟：连续 k 次 perm 查表（每条 %d 次，ns/次）==\n", CALLS);
    {
        int ks[] = {1, 2, 3, 4, 6, 8};
        int nk = (int)(sizeof(ks) / sizeof(ks[0]));
        int k;
        printf("%-8s %12s\n", "链长 k", "ns/次");
        for (k = 0; k < nk; k++) {
            double t[REPS];
            for (r = 0; r < REPS; r++) {
                double t0 = now_ms();
                int acc = 0;
                for (i = 0; i < CALLS; i++) {
                    int v = idx[i], j;
                    for (j = 0; j < ks[k]; j++) v = perm[v & 511];
                    acc += v;
                }
                t[r] = now_ms() - t0;
                sink_i = sink_i + acc;
            }
            printf("%-8d %12.3f\n", ks[k], median(t, REPS) * 1e6 / CALLS);
        }
    }

    /* sqrt / cvtsi2ss 的吞吐（对照项，确认计时器本身可靠） */
    printf("\n== 对照：单条 SSE 指令吞吐（ns/次）==\n");
    {
        const char *nm[2] = {"sqrtss", "cvtsi2ss"};
        int kk;
        for (kk = 0; kk < 2; kk++) {
            double t[REPS];
            for (r = 0; r < REPS; r++) {
                double t0 = now_ms();
                float acc = 1.0f;
                if (kk == 0) {
                    for (i = 0; i < CALLS; i++) acc = sqrtf(acc + 1.0f);
                } else {
                    for (i = 0; i < CALLS; i++) acc = (float)(i & 1023);
                }
                t[r] = now_ms() - t0;
                sink_f = acc;
            }
            printf("%-8s %12.3f\n", nm[kk], median(t, REPS) * 1e6 / CALLS);
        }
    }

    /* 地形上色时的读访问：AoS(float**) vs 连续数组 */
    printf("\n== 上色读取：float** 逐行 vs 连续数组（512x512，ns/像素）==\n");
    {
        float **rows = (float **)malloc(sizeof(float *) * 512);
        float *flat = (float *)malloc(sizeof(float) * 512 * 512);
        int x, y;
        double tA[REPS], tB[REPS];
        for (x = 0; x < 512; x++) rows[x] = (float *)malloc(sizeof(float) * 512);
        for (y = 0; y < 512; y++)
            for (x = 0; x < 512; x++) {
                float v = (float)((x * 7 + y * 13) & 255) / 255.0f;
                rows[x][y] = v; flat[(size_t)y * 512 + x] = v;
            }
        for (r = 0; r < REPS; r++) {
            double t0;
            float acc = 0.0f;
            t0 = now_ms();
            for (y = 0; y < 512; y++)
                for (x = 0; x < 512; x++) acc += rows[x][y];
            tA[r] = now_ms() - t0;
            sink_f = acc;
            t0 = now_ms();
            acc = 0.0f;
            for (y = 0; y < 512; y++)
                for (x = 0; x < 512; x++) acc += flat[(size_t)y * 512 + x];
            tB[r] = now_ms() - t0;
            sink_f = acc;
        }
        printf("float**  %8.3f   连续  %8.3f\n",
               median(tA, REPS) * 1e6 / (512.0 * 512.0),
               median(tB, REPS) * 1e6 / (512.0 * 512.0));
    }

    free(idx);
    return 0;
}
