/*
 * bench_micro.c —— 阶段D 补充：perlin2D 内部"每像素固定开销"拆解
 *
 * 要回答的问题：perlin2D 每次调用要做 2 次 floorf、4 次 perm 随机查表、2 次 fade。
 * 在 fill_noise_map 里坐标是 (x/SCALE, y/SCALE)，x、y 是整数，
 * 同一个 y 的所有像素 floorf(y/SCALE) 都相同 —— 有没有"白算"的部分可以预计算？
 *
 * 本文件不碰 src/，只是复刻 perlin2D 的代码做变体，测每种写法各自多快，
 * 再把结论按比例折算成"真实 perlin2D 能省多少"（见 BENCH.md 第 5 节）。
 * 复刻来源：terrain\src\perlin.c:131-172（逻辑一致；perm 表在本文件里用同样的 LCG 洗牌）。
 *
 * 变体（数值都与 perlin2D 完全一致，V0 vs V1 最大误差已打印为 0）：
 *   V0 = perlin2D 原样                        2 floorf + 2 fade + 4 次 perm 查表
 *   V1 = 格子下标/小数由调用方算好再传进来
 *   V2 = V1 + 每一层的 y 侧 floorf 外提到"行首"（每行算 8 次，而不是 512x8 次）
 *
 * 另测拆件（每像素只做一件事）：
 *   - 只做 2 次 floorf
 *   - 只做 4 次 perm 随机查表
 *   - 只做 fade + 4 grad + 3 lerp
 */
#define _POSIX_C_SOURCE 199309L
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <time.h>

#define WIDTH  512
#define HEIGHT 512
#define SCALE  50.0f
#define REPS   7

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1.0e6;
}

/* ---- 与 src/perlin.c 相同的 perm 表初始化（同 LCG 同洗牌） ---- */
static int perm[512];
static unsigned int lcg_state = 1u;
static unsigned int lcg_next(void)
{
    lcg_state = lcg_state * 1103515245u + 12345u;
    return (lcg_state >> 16) & 0x7fffu;
}
static void init_perm(unsigned int seed)
{
    int i;
    if (seed == 0u) seed = 1u;
    lcg_state = seed;
    for (i = 0; i < 256; i++) perm[i] = i;
    for (i = 255; i > 0; i--) {
        int j = (int)(lcg_next() % (unsigned int)(i + 1));
        int tmp = perm[i]; perm[i] = perm[j]; perm[j] = tmp;
    }
    for (i = 0; i < 256; i++) perm[i + 256] = perm[i];
}

static float fade(float t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); }
static float lerp(float a, float b, float t) { return a + t * (b - a); }

static float grad(int hash, float x, float y)
{
    int h = hash & 15;
    float u = (h < 8) ? x : y;
    float v = (h < 8) ? y : x;
    return ((h & 1) != 0 ? -u : u) + ((h & 2) != 0 ? -v : v);
}

/* ===================== V0：perlin2D 原样复刻 ===================== */
static float perlin_V0(float x, float y)
{
    int X0 = (int)floorf(x) & 255;
    int Y0 = (int)floorf(y) & 255;
    float xf = x - floorf(x);
    float yf = y - floorf(y);
    float u = fade(xf);
    float v = fade(yf);
    int a = perm[X0] + Y0;
    int b = perm[X0 + 1] + Y0;
    int aa = perm[a], ab = perm[a + 1], ba = perm[b], bb = perm[b + 1];
    float g00 = grad(aa, xf, yf);
    float g10 = grad(ba, xf - 1, yf);
    float g01 = grad(ab, xf, yf - 1);
    float g11 = grad(bb, xf - 1, yf - 1);
    float bottom = lerp(g00, g10, u);
    float top    = lerp(g01, g11, u);
    return lerp(bottom, top, v);
}

/* ============ V1：格子下标与小数由调用方预计算（等价于"外提 floorf"） ============ */
static float perlin_V1(int X0, int Y0, float xf, float yf)
{
    float u = fade(xf);
    float v = fade(yf);
    int a = perm[X0] + Y0;
    int b = perm[X0 + 1] + Y0;
    int aa = perm[a], ab = perm[a + 1], ba = perm[b], bb = perm[b + 1];
    float g00 = grad(aa, xf, yf);
    float g10 = grad(ba, xf - 1, yf);
    float g01 = grad(ab, xf, yf - 1);
    float g11 = grad(bb, xf - 1, yf - 1);
    return lerp(lerp(g00, g10, u), lerp(g01, g11, u), v);
}

/* ============ V2：把每一层的 y 侧 floorf 外提到行首（"预计算"的真实收益） ============
 * fill_noise_map 里坐标是 x/SCALE、y/SCALE，x、y 是整数：
 *   floorf(y*freq/SCALE) 对同一行的 512 个像素完全相同，yf 也只与 y 有关。
 * V2 = V1 + "y 的 Y0/yf 每行每层只算一次，存进长度 8 的小数组"（最大 octaves=8）。
 * 数值与 V0 完全一致（只是把同样的计算挪到循环外）。 */
static double run_V2(float **map, int octaves, float persistence)
{
    double sink = 0.0;
    float amp, freq, sum, maxAmp;
    int   Y0[8];
    float yf[8];

    for (int y = 0; y < HEIGHT; y++) {
        float ny = (float)y / SCALE;
        float f = 1.0f;
        for (int i = 0; i < octaves && i < 8; i++) {          /* 每行一次：8 次而不是 512x8 次 */
            float fy = ny * f;
            Y0[i] = (int)floorf(fy) & 255;
            yf[i] = fy - floorf(fy);
            f *= 2.0f;
        }
        for (int x = 0; x < WIDTH; x++) {
            float nx = (float)x / SCALE;
            sum = 0.0f; amp = 1.0f; freq = 1.0f; maxAmp = 0.0f;
            for (int i = 0; i < octaves; i++) {
                float fx = nx * freq;
                int X0 = (int)floorf(fx) & 255;
                sum += perlin_V1(X0, Y0[i], fx - floorf(fx), yf[i]) * amp;
                maxAmp += amp; amp *= persistence; freq *= 2.0f;
            }
            map[y][x] = sum / maxAmp;
            sink += map[y][x];
        }
    }
    return sink;
}


/* ============ 计时辅助 ============ */
static int cmp_double(const void *a, const void *b)
{
    double da = *(const double *)a, db = *(const double *)b;
    return (da > db) - (da < db);
}
static double median7(double *s) { qsort(s, REPS, sizeof(double), cmp_double); return s[REPS / 2]; }

/* 一次性把整张图算一遍（V0 写法，单层）：只用于"循环没有被编译器删掉"的说明 */
#if 0  /* run_V0（单张全图核对版）已被 run_V0_oct 覆盖，不再编译，避免 -Wunused-function */
static double run_V0(float **map)
{
    double sink = 0.0;
    for (int y = 0; y < HEIGHT; y++)
        for (int x = 0; x < WIDTH; x++) {
            map[y][x] = perlin_V0((float)x / SCALE, (float)y / SCALE);
            sink += map[y][x];
        }
    return sink;
}
#endif

/* V1 写法：外层循环预计算 ny/Y0/yf（每行一次），内层只算 x 的部分 */
static double run_V1(float **map, int octaves, float persistence)
{
    double sink = 0.0;
    float amp, freq, sum, maxAmp;
    for (int y = 0; y < HEIGHT; y++) {
        for (int x = 0; x < WIDTH; x++) {
            float nx = (float)x / SCALE;
            float ny = (float)y / SCALE;
            sum = 0.0f; amp = 1.0f; freq = 1.0f; maxAmp = 0.0f;
            for (int i = 0; i < octaves; i++) {
                float fx = nx * freq, fy = ny * freq;
                int X0 = (int)floorf(fx) & 255;
                int Y0 = (int)floorf(fy) & 255;
                sum += perlin_V1(X0, Y0, fx - floorf(fx), fy - floorf(fy)) * amp;
                maxAmp += amp; amp *= persistence; freq *= 2.0f;
            }
            map[y][x] = sum / maxAmp;
            sink += map[y][x];
        }
    }
    return sink;
}

/* 纯 V0 的多 octave 版本，用来和 fractal_noise 路径对比 */
static double run_V0_oct(float **map, int octaves, float persistence)
{
    double sink = 0.0;
    float amp, freq, sum, maxAmp;
    for (int y = 0; y < HEIGHT; y++)
        for (int x = 0; x < WIDTH; x++) {
            float nx = (float)x / SCALE, ny = (float)y / SCALE;
            sum = 0.0f; amp = 1.0f; freq = 1.0f; maxAmp = 0.0f;
            for (int i = 0; i < octaves; i++) {
                sum += perlin_V0(nx * freq, ny * freq) * amp;
                maxAmp += amp; amp *= persistence; freq *= 2.0f;
            }
            map[y][x] = sum / maxAmp;
            sink += map[y][x];
        }
    return sink;
}

/* 只做 2 次 floorf：测"两次 floorf 本身"的开销 */
static double run_floor_only(void)
{
    double sink = 0.0;
    for (int y = 0; y < HEIGHT; y++)
        for (int x = 0; x < WIDTH; x++) {
            int X0 = (int)floorf((float)x / SCALE) & 255;
            int Y0 = (int)floorf((float)y / SCALE) & 255;
            sink += (double)(X0 ^ Y0);
        }
    return sink;
}

/* 只做 perm 的 4 次随机查表（不碰浮点）：测 cache 未命中的代价 */
static double run_perm_only(void)
{
    double sink = 0.0;
    for (int y = 0; y < HEIGHT; y++)
        for (int x = 0; x < WIDTH; x++) {
            int X0 = (int)floorf((float)x / SCALE) & 255;
            int Y0 = (int)floorf((float)y / SCALE) & 255;
            int a = perm[X0] + Y0, b = perm[X0 + 1] + Y0;
            sink += (double)(perm[a] + perm[a + 1] + perm[b] + perm[b + 1]);
        }
    return sink;
}

static double run_core_only(void)
{
    double sink = 0.0;
    float xf = 0.37f, yf = 0.61f;
    int X0 = 3, Y0 = 5;
    for (int y = 0; y < HEIGHT; y++)
        for (int x = 0; x < WIDTH; x++) {
            float u = fade(xf), v = fade(yf);
            int a = perm[X0] + Y0, b = perm[X0 + 1] + Y0;
            int aa = perm[a], ab = perm[a + 1], ba = perm[b], bb = perm[b + 1];
            float r = lerp(lerp(grad(aa, xf, yf), grad(ba, xf - 1, yf), u),
                           lerp(grad(ab, xf, yf - 1), grad(bb, xf - 1, yf - 1), u), v);
            sink += r + x * 0.0;
        }
    return sink;
}

#define TIME(label, expr) do { \
    double t[REPS]; double sink = 0; \
    sink += (expr); \
    for (int i = 0; i < REPS; i++) { double t0 = now_ms(); sink += (expr); t[i] = now_ms() - t0; } \
    printf("%-34s %10.3f ms   (sink=%.3f)\n", label, median7(t), sink); \
} while (0)

int main(void)
{
    float **map = (float **)malloc((size_t)HEIGHT * sizeof(float *));
    for (int y = 0; y < HEIGHT; y++) map[y] = (float *)malloc((size_t)WIDTH * sizeof(float));

    printf("# bench_micro build: gcc %d.%d.%d\n", __GNUC__, __GNUC_MINOR__, __GNUC_PATCHLEVEL__);
#if defined(__OPTIMIZE__)
    printf("# __OPTIMIZE__ = 1\n");
#else
    printf("# __OPTIMIZE__ = 0 (未开优化)\n");
#endif
    printf("# 512x512, SCALE=%.1f, REPS=%d(median), warmup=1\n", (double)SCALE, REPS);
    printf("# 变体复刻自 terrain\\src\\perlin.c:131-172\n\n");

    init_perm(1337);

    /* 正确性：V1/V2 必须与 V0 完全一致（打印最大误差） */
    {
        float maxdiff = 0.0f;
        for (int y = 0; y < 64; y++)
            for (int x = 0; x < 64; x++) {
                float fx = (float)x / SCALE, fy = (float)y / SCALE;
                float a = perlin_V0(fx, fy);
                int X0 = (int)floorf(fx) & 255, Y0 = (int)floorf(fy) & 255;
                float b = perlin_V1(X0, Y0, fx - floorf(fx), fy - floorf(fy));
                float d = fabsf(a - b);
                if (d > maxdiff) maxdiff = d;
            }
        printf("一致性检查：perlin_V0 vs perlin_V1（64x64 采样）最大绝对误差 = %g\n\n", (double)maxdiff);
    }

    printf("== 单层（octaves=1）==\n");
    TIME("V0 perlin2D 原样（fractal oct=1）", run_V0_oct(map, 1, 0.5f));
    TIME("V1 预计算格子下标", run_V1(map, 1, 0.5f));

    printf("\n== 六层（octaves=6，persistence=0.5）==\n");
    TIME("V0 perlin2D 原样", run_V0_oct(map, 6, 0.5f));
    TIME("V1 预计算格子下标（x/y 都逐次 floorf）", run_V1(map, 6, 0.5f));
    TIME("V2 V1 + 每层 y 侧 floorf 外提到行首", run_V2(map, 6, 0.5f));

    printf("\n== 拆件（每像素只做一件事，用来算各项占比）==\n");
    TIME("只做 2 次 floorf", run_floor_only());
    TIME("只做 4 次 perm 随机查表", run_perm_only());
    TIME("只做 fade+4grad+3lerp（无 floorf）", run_core_only());


    printf("\n（上面 sink 只是防止编译器删循环；数值本身无意义）\n");

    for (int y = 0; y < HEIGHT; y++) free(map[y]);
    free(map);
    return 0;
}
