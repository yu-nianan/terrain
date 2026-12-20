/*
 * bench.c —— 阶段D 性能实测（私有工具，不是交付物）
 *
 * 目的：测量"每次滑块变动 -> 整张 512x512 float** noise_map 重算"到底要多少毫秒。
 *
 * 依赖：..\..\src\perlin.h  （声明 init_perlin / perlin2D / fractal_noise）
 * 链接：..\..\src\perlin.c
 *
 * 计时：clock_gettime(CLOCK_MONOTONIC)（MinGW 8.1 支持）；每个配置 5 次计时取中位数，
 *       正式计时前先跑一次预热。
 *
 * 用法：bench.exe              （默认：octaves 扫描，-O 版本由构建脚本决定）
 *        bench.exe --all      （全部实验：oct 扫描 + persistence + 分辨率 + 编译期优化对照占位）
 *
 * 输出：人读表格 + 机器可读 CSV（stats.csv / raw.csv），便于报告直接引用。
 */

#define _POSIX_C_SOURCE 199309L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "perlin.h"

/* ---------------- 参数（与 DELIVERY.md 的默认值一致） ---------------- */
#define WIDTH       512
#define HEIGHT      512
#define SCALE       50.0f          /* 像素坐标 -> 噪声坐标 的比例尺 */
#define PERSIST     0.5f
#define SEED        1337
#define REPS        5              /* 每个配置计时次数（取中位数） */

/* ---------------- 高精度时钟 ---------------- */
static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1.0e6;
}

/* ---------------- 被测负载 ----------------
 * 忠实复刻"填一整张 float** noise_map"的工作量：
 *   真正 malloc 出 w 个行指针 + 每行 h 个 float（二级指针，和作业要求一样），
 *   然后逐像素调用 fractal_noise。
 * 分配/释放不进入计时窗口（GUI 里噪声图的二次使用会复用同一块内存）。
 */
typedef struct {
    int w, h;
    float **map;
} NoiseMap;

static NoiseMap map_create(int w, int h)
{
    NoiseMap m;
    m.w = w;
    m.h = h;
    m.map = (float **)malloc((size_t)w * sizeof(float *));
    if (!m.map) { fprintf(stderr, "malloc 行指针失败\n"); exit(1); }
    for (int x = 0; x < w; x++) {
        m.map[x] = (float *)malloc((size_t)h * sizeof(float));
        if (!m.map[x]) { fprintf(stderr, "malloc 行失败\n"); exit(1); }
    }
    return m;
}

static void map_free(NoiseMap m)
{
    for (int x = 0; x < m.w; x++) free(m.map[x]);
    free(m.map);
}

/* 填满整张图：这是 GUI 里"参数变了 -> 重算"的核心循环 */
static void fill_map(float **map, int w, int h, int octaves, float persistence, float scale)
{
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            map[x][y] = fractal_noise((float)x / scale, (float)y / scale, octaves, persistence);
        }
    }
}

/* 校验和：防止编译器把整段循环当死代码删掉（结果会被打印，所以无法消除） */
static double checksum(float **map, int w, int h)
{
    double s = 0.0;
    for (int x = 0; x < w; x++)
        for (int y = 0; y < h; y++)
            s += (double)map[x][y];
    return s / (double)(w * h);
}

/* ---------------- 中位数工具 ---------------- */
static int cmp_double(const void *a, const void *b)
{
    double da = *(const double *)a, db = *(const double *)b;
    return (da > db) - (da < db);
}

typedef struct {
    double ms;        /* 中位数 */
    double ms_min;
    double ms_max;
    double mean;      /* 原图平均噪声值，用来确认循环真的跑了 */
    int    w, h, octaves;
    float  persistence;
} Row;

/* 对 (w,h,octaves,persistence) 一个配置做 1 次预热 + REPS 次计时 */
static Row measure(int w, int h, int octaves, float persistence)
{
    Row r;
    memset(&r, 0, sizeof(r));
    r.w = w; r.h = h; r.octaves = octaves; r.persistence = persistence;

    NoiseMap m = map_create(w, h);

    /* 预热：让 perm 表、cache、分支预测器都热起来（不计入） */
    fill_map(m.map, w, h, octaves, persistence, SCALE);

    double samples[REPS];
    for (int i = 0; i < REPS; i++) {
        double t0 = now_ms();
        fill_map(m.map, w, h, octaves, persistence, SCALE);
        double t1 = now_ms();
        samples[i] = t1 - t0;
    }
    r.mean = checksum(m.map, w, h);      /* 最后一次结果的平均值，用于确认循环真跑过 */

    qsort(samples, REPS, sizeof(double), cmp_double);
    r.ms_min = samples[0];
    r.ms_max = samples[REPS - 1];
    r.ms     = samples[REPS / 2];        /* 中位数 */

    map_free(m);
    return r;
}

/* 便于打印的辅助 */
static double row_ns_per_fractal(const Row *r) { return r->ms * 1.0e6 / ((double)r->w * r->h); }
static double row_ns_per_perlin(const Row *r)  { return row_ns_per_fractal(r) / (double)r->octaves; }
static double row_mpix_per_s(const Row *r)     { return ((double)r->w * r->h / 1.0e6) / (r->ms / 1000.0); }

int main(int argc, char **argv)
{
    int all = (argc > 1 && strcmp(argv[1], "--all") == 0);

    /* ---- 机器与版本信息（写进 BENCH.md，避免"换台机器数字就变了"的疑惑） ---- */
    printf("# bench build: gcc %d.%d.%d, %s\n",
           __GNUC__, __GNUC_MINOR__, __GNUC_PATCHLEVEL__, __VERSION__);
    /* 这行是"本 exe 到底开没开优化"的旁证：-O0 时 __OPTIMIZE__ 未定义。 */
    printf("# built with optimization: %s\n",
#if defined(__OPTIMIZE__)
           "YES (__OPTIMIZE__ defined)"
#else
           "NO (__OPTIMIZE__ not defined -> -O0)"
#endif
           );
    printf("# WIDTH x HEIGHT = %d x %d, SCALE = %.1f, REPS(median) = %d, warmup = 1\n\n",
           WIDTH, HEIGHT, SCALE, REPS);

    init_perlin(SEED);

    /* ================== 实验 1：octaves 扫描（主表） ================== */
    static const int octs[] = {1, 2, 4, 6, 8};
    const int no = (int)(sizeof(octs) / sizeof(octs[0]));
    Row rows[16];

    printf("== 实验1：%.0fx%.0f 整图重算，persistence=%.1f，scale=%.0f，每配置 %d 次取中位数 ==\n",
           (double)WIDTH, (double)HEIGHT, PERSIST, SCALE, REPS);
    printf("%-9s %10s %10s %10s %12s %12s %10s %10s\n",
           "octaves", "ms(med)", "ms(min)", "ms(max)", "Mpix/s", "ns/fractal", "ns/perlin", "mean");
    for (int i = 0; i < no; i++) {
        rows[i] = measure(WIDTH, HEIGHT, octs[i], PERSIST);
        printf("%-9d %10.3f %10.3f %10.3f %12.2f %12.1f %10.2f %10.4f\n",
               octs[i], rows[i].ms, rows[i].ms_min, rows[i].ms_max,
               row_mpix_per_s(&rows[i]), row_ns_per_fractal(&rows[i]),
               row_ns_per_perlin(&rows[i]), rows[i].mean);
    }

    /* 调用次数核对：512*512*6 = 1,572,864（交接文档说"≈157 万次"） */
    printf("\n调用次数核对：512*512*6 = %d 次 fractal->perlin 调用\n", WIDTH * HEIGHT * 6);

    /* 线性性检查：ms(8) / ms(1) 应接近 8，否则说明有固定开销或缓存效应 */
    {
        double ratio = rows[no - 1].ms / rows[0].ms;
        printf("线性性：ms(oct=8)/ms(oct=1) = %.3f（理想值 8*persistence 归一化前应为 ~8）\n", ratio);
    }

    /* ================== 实验 2：persistence 影响 ================== */
    static const float pers[] = {0.3f, 0.5f, 0.7f, 0.9f};
    printf("\n== 实验2：persistence 对耗时的影响（octaves=6） ==\n");
    printf("%-12s %10s %10s\n", "persistence", "ms(med)", "ns/fractal");
    for (int i = 0; i < 4; i++) {
        Row r = measure(WIDTH, HEIGHT, 6, pers[i]);
        printf("%-12.1f %10.3f %10.1f\n", (double)pers[i], r.ms, row_ns_per_fractal(&r));
    }

    /* ================== 实验 3：分辨率（降分辨率方案的可行性） ================== */
    static const int res[] = {128, 256, 384, 512};
    printf("\n== 实验3：分辨率 x octaves 耗时矩阵（persistence=0.5） ==\n");
    printf("%-8s", "res");
    for (int i = 0; i < no; i++) printf("%10d", octs[i]);
    printf("   <- octaves\n");
    for (int r = 0; r < 4; r++) {
        printf("%-8d", res[r]);
        for (int i = 0; i < no; i++) {
            Row rr = measure(res[r], res[r], octs[i], PERSIST);
            printf("%10.3f", rr.ms);
        }
        printf("\n");
    }

    if (all) {
        printf("\n(--all 额外实验：见 BENCH.md 中 -O0/-O2/-O3 对照表，由构建脚本重复执行本程序产生)\n");
    }

    /* ================== CSV 便于报告引用 ================== */
    FILE *csv = fopen("stats.csv", "w");
    if (csv) {
        fprintf(csv, "kind,width,height,octaves,persistence,ms_median,ms_min,ms_max,Mpix_s,ns_per_fractal,ns_per_perlin,mean\n");
        for (int i = 0; i < no; i++)
            fprintf(csv, "oct,512,512,%d,%.1f,%.3f,%.3f,%.3f,%.2f,%.1f,%.2f,%.4f\n",
                    octs[i], (double)PERSIST, rows[i].ms, rows[i].ms_min, rows[i].ms_max,
                    row_mpix_per_s(&rows[i]), row_ns_per_fractal(&rows[i]),
                    row_ns_per_perlin(&rows[i]), rows[i].mean);
        fclose(csv);
    } else {
        printf("\n(stats.csv 未生成：加 --all 生成完整 CSV)\n");
    }

    return 0;
}
