/*
 * bench_rows.c —— 内存布局假说验证：整图重算是否被"逐行分配 512 个 2KB 小块"拖慢？
 *
 * 假说来源：fractal_noise 是"逐像素调 8 层"，每层都要随机读 perm[] 和写 map[y][x]。
 *   若 map 是 alloc_noise_map 逐行 malloc 出来的 512 个独立 2KB 块，
 *   每次写都要查一遍新地址（地址空间很碎），写带宽会明显下降。
 *   验证方法：算同样多的 perlin2D，只是把结果写到
 *     A) 连续 512x512 大数组（单次 malloc，行距 2048 字节）
 *     B) 逐行 malloc 的 float** （= src/terrain.c:alloc_noise_map 的布局）
 *   两者计算量完全相同，只有"写去哪"不同。
 *
 * 编译：
 *   gcc -std=c99 -Wall -Wextra -O2 bench_rows.c ..\..\src\perlin.c ..\..\src\terrain.c -I ..\..\src -o out\bench_rows.exe
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#include "../src/terrain.h"
#include "../src/perlin.h"

#define W 512
#define MAPH 512
#define REPS 5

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

int main(void)
{
    float **rows = alloc_noise_map(W, MAPH);          /* B：逐行 malloc（src 的做法） */
    float *flat = (float *)malloc((size_t)W * MAPH * sizeof(float)); /* A：连续大块 */
    double *tA = (double *)malloc(sizeof(double) * REPS);
    double *tB = (double *)malloc(sizeof(double) * REPS);
    int octs[] = {1, 2, 4, 6, 8};
    int n = (int)(sizeof(octs) / sizeof(octs[0]));
    int k, r, x, y;
    double acc;

    if (!rows || !flat || !tA || !tB) { fprintf(stderr, "alloc 失败\n"); return 1; }
    init_perlin(1337u);

    printf("\n== 同样的计算量，只改写入布局（512x512, SCALE=50, persistence=0.5）==\n");
    printf("octaves   连续大块 ms   逐行float** ms   比值(逐行/连续)\n");

    for (k = 0; k < n; k++) {
        int oct = octs[k];
        /* A：连续数组 */
        for (r = 0; r < REPS; r++) {
            double t0;
            fill_noise_map(rows, W, MAPH, SCALE, oct, 0.5f, 1337); /* 预热 */
            t0 = now_ms();
            for (y = 0; y < MAPH; y++)
                for (x = 0; x < W; x++)
                    flat[(size_t)y * W + x] = fractal_noise((float)x / SCALE, (float)y / SCALE,
                                                            oct, 0.5f);
            tA[r] = now_ms() - t0;
        }
        /* B：逐行 float** */
        for (r = 0; r < REPS; r++) {
            double t0;
            fill_noise_map(rows, W, MAPH, SCALE, oct, 0.5f, 1337);
            t0 = now_ms();
            fill_noise_map(rows, W, MAPH, SCALE, oct, 0.5f, 1337);
            tB[r] = now_ms() - t0;
        }
        {
            double mA = median(tA, REPS), mB = median(tB, REPS);
            printf("%-8d  %12.3f   %13.3f   %10.3f\n", oct, mA, mB, mB / mA);
        }
    }

    /* 一致性：两种布局算出来的 map 必须一样 */
    acc = 0.0;
    for (y = 0; y < MAPH; y++)
        for (x = 0; x < W; x++)
            if (rows[y][x] != flat[(size_t)y * W + x]) acc += 1.0;
    printf("\n一致性：两种布局不同像素数 = %.0f（0 表示完全一致）\n", acc);

    free_noise_map(rows, MAPH);
    free(flat);
    free(tA);
    free(tB);
    return 0;
}

