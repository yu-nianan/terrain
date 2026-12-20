/*
 * bench_isa.c —— 找出 SSE 代码慢在哪一步：逐个开关组合
 *
 * 目的：octaves>=5 时 perlin2D 会从 ~8 ns 涨到 21~28 ns（bench_diag2.c 可复现）。
 *   逐层切片已排除 floorf / fade / perm 查表；连 grad 的分支都换掉也没用。
 *   剩下的可能性是"编译器生成的整体指令序列"在特定输入上变慢。
 *   本文件用不同编译选项组合编同一份 bench.c，看哪个组合能把这个退化压掉。
 *
 * 用法：编译脚本会把同一份源代码用不同选项编成多个 exe，本文件只打印机器信息。
 *   gcc -std=c99 -O2 <选项> bench_isa.c ..\..\src\perlin.c -I ..\..\src -o out\isa_<名字>.exe
 */
#include <stdio.h>
#include <string.h>

#include "../src/perlin.h"

#define W 512
#define MAPH 512
#define SCALE 50.0f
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

int main(int argc, char **argv)
{
    const char *tag = (argc > 1) ? argv[1] : "?";
    static float map[MAPH][W];
    int octs[] = {1, 2, 3, 4, 5, 6, 7, 8};
    int no = 8;
    int o, r, x, y;

    init_perlin(1337u);

    printf("# [%s] ISA: __SSE2__=%d __AVX__=%d __AVX2__=%d __FMA__=%d\n", tag,
#ifdef __SSE2__
           1,
#else
           0,
#endif
#ifdef __AVX__
           1,
#else
           0,
#endif
#ifdef __AVX2__
           1,
#else
           0,
#endif
#ifdef __FMA__
           1
#else
           0
#endif
           );
    printf("%-6s %10s %10s\n", "oct", "ms(med)", "ns/perlin");
    for (o = 0; o < no; o++) {
        double v[REPS];
        for (r = 0; r < REPS; r++) {
            double t0 = now_ms();
            for (y = 0; y < MAPH; y++)
                for (x = 0; x < W; x++)
                    map[y][x] = fractal_noise((float)x / SCALE, (float)y / SCALE, octs[o], 0.5f);
            v[r] = now_ms() - t0;
        }
        {
            double m = median(v, REPS);
            printf("%-6d %10.3f %10.2f\n", octs[o], m, m * 1e6 / ((double)W * MAPH) / octs[o]);
        }
    }
    {
        double acc = 0.0;
        for (y = 0; y < MAPH; y += 7)
            for (x = 0; x < W; x += 7) acc += map[y][x];
        printf("# checksum %.6f\n", acc);
    }
    return 0;
}
