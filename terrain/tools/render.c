/*
 * render.c —— headless 出图工具（不需要窗口、不需要 raylib）
 *
 * 用 src 的 fill_noise_map / terrain_gray / terrain_classify / export_image
 * 直接算图、直接写 PGM/PPM，然后由 node 的 ppm2png.js 转成 PNG。
 *
 * 用法：
 *   render.exe <基础输出目录>
 * 例如：
 *   render.exe out
 *
 * 产出（相对 <基础输出目录>）：
 *   gray_octaves1.pgm      octaves=1 灰度图（512x512）
 *   gray_octaves4.pgm      octaves=4 灰度图（512x512）
 *   terrain_default.ppm    默认四色地形图（512x512）
 *   scan_p03_o1.pgm ...    persistence {0.3,0.5,0.7} × octaves {1,2,4,6} 共 12 张
 *   slider_scan.txt        12 格的数值摘要（均值/标准差/四类占比），给滑块扫描说明用
 *
 * PNG 转换与缩略图拼版由 node 脚本完成（见 ppm2png.js）。
 *
 * 为什么这里不直接画 512x512 的 RGB PNG：
 *   本机没有 zlib 的 C 头（没装 libpng），所以把"压 PNG"这一步交给 node
 *   （node 内置 zlib）。C 端只负责"算",node 只负责"编码/拼版",两边都好读。
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "terrain.h"

/* ---------------------------------------------------------------- */
/* 拼路径：<dir>/<name>                                             */
/* ---------------------------------------------------------------- */
static void join_path(char *dst, size_t cap, const char *dir, const char *name)
{
    size_t n = strlen(dir);
    int need_slash = (n > 0 && dir[n - 1] != '/');

    snprintf(dst, cap, "%s%s%s", dir, need_slash ? "/" : "", name);
}

/* ---------------------------------------------------------------- */
/* 统计：一张图的均值、标准差、四类占比                             */
/* ---------------------------------------------------------------- */
typedef struct {
    double mean;
    double sd;
    double water, sand, grass, rock;   /* 百分比 0..100 */
    double minv, maxv;
} Stats;

static void compute_stats(Stats *st, float **map, int w, int h)
{
    long i, j;
    double s = 0.0, s2 = 0.0;
    long cnt[TERRAIN_COLOR_COUNT] = {0, 0, 0, 0};
    double mn = 1e30, mx = -1e30;

    for (j = 0; j < h; j++) {
        for (i = 0; i < w; i++) {
            double v = map[j][i];
            s += v;
            s2 += v * v;
            if (v < mn) mn = v;
            if (v > mx) mx = v;
            cnt[terrain_classify((float)v)]++;
        }
    }
    {
        double n = (double)w * (double)h;
        st->mean = s / n;
        st->sd = sqrt(s2 / n - st->mean * st->mean);
        st->minv = mn;
        st->maxv = mx;
        st->water = (double)cnt[TERRAIN_WATER] / n * 100.0;
        st->sand  = (double)cnt[TERRAIN_SAND]  / n * 100.0;
        st->grass = (double)cnt[TERRAIN_GRASS] / n * 100.0;
        st->rock  = (double)cnt[TERRAIN_ROCK]  / n * 100.0;
    }
}

/* 一份去噪强度（"碎不碎"）的量化指标：
 *   沿 x 方向相邻像素的平均绝对差 + 沿 y 方向，再取平均（平均梯度的 L1）。
 * 数值越大 = 相邻像素跳得越厉害 = 图越"碎"。 */
static double roughness(const float **map, int w, int h)
{
    long j, i;
    double acc = 0.0;
    long n = 0;

    for (j = 0; j < h; j++) {
        for (i = 0; i + 1 < w; i++) {
            acc += fabs((double)map[j][i + 1] - (double)map[j][i]);
            n++;
        }
    }
    for (j = 0; j + 1 < h; j++) {
        for (i = 0; i < w; i++) {
            acc += fabs((double)map[j + 1][i] - (double)map[j][i]);
            n++;
        }
    }
    return n > 0 ? acc / (double)n : 0.0;
}

/* ---------------------------------------------------------------- */
/* 渲染一张：alloc -> fill -> export                                */
/* ---------------------------------------------------------------- */
static int render_one(const char *outdir, const char *name,
                      int octaves, float persistence, int seed, int mode)
{
    const int W = MAP_WIDTH, H = MAP_HEIGHT;
    char path[1024];
    float **map;
    int rc;

    map = alloc_noise_map(W, H);
    if (map == NULL) {
        fprintf(stderr, "render: alloc_noise_map failed for %s\n", name);
        return -1;
    }
    fill_noise_map(map, W, H, SCALE, octaves, persistence, seed);

    join_path(path, sizeof path, outdir, name);
    rc = export_image((const float *const *)map, W, H, path, mode);
    if (rc != 0) {
        fprintf(stderr, "render: export_image failed -> %s\n", path);
        free_noise_map(map, H);
        return -1;
    }
    printf("WROTE %s  (octaves=%d persistence=%.2f mode=%s)\n",
           path, octaves, (double)persistence, mode == IMAGE_GRAY ? "P5-PGM" : "P6-PPM");

    free_noise_map(map, H);
    return 0;
}

int main(int argc, char **argv)
{
    const char *outdir = (argc > 1) ? argv[1] : "out";
    const int SEED = 1337;
    const float p_axis[3] = {0.3f, 0.5f, 0.7f};
    const int o_axis[4] = {1, 2, 4, 6};
    char txtpath[1024];
    FILE *txt;
    int pi, oi;
    int failures = 0;

    printf("=== render.exe: headless 出图（SCALE=%.1f, seed=%d, %dx%d）===\n",
           (double)SCALE, SEED, MAP_WIDTH, MAP_HEIGHT);

    /* 1) 两张灰度图：octaves=1 与 octaves=4（对比"只有一层"和"叠了四层"） */
    failures += (render_one(outdir, "gray_octaves1.pgm", 1, 0.5f, SEED, IMAGE_GRAY) != 0);
    failures += (render_one(outdir, "gray_octaves4.pgm", 4, 0.5f, SEED, IMAGE_GRAY) != 0);

    /* 2) 默认参数的四色地形图（默认 = octaves 4 / persistence 0.5） */
    failures += (render_one(outdir, "terrain_default.ppm", 4, 0.5f, SEED, IMAGE_COLOR) != 0);

    /* 3) 滑块扫描：persistence × octaves 12 张 */
    join_path(txtpath, sizeof txtpath, outdir, "slider_scan.txt");
    txt = fopen(txtpath, "wb");
    if (txt == NULL) {
        fprintf(stderr, "render: cannot write %s\n", txtpath);
        return 2;
    }
    fprintf(txt, "# 滑块扫描数值摘要：persistence x octaves（SCALE=%.1f, seed=%d, %dx%d）\n",
            (double)SCALE, SEED, MAP_WIDTH, MAP_HEIGHT);
    fprintf(txt, "# rough = 相邻像素平均绝对差（越大越碎）；下面是 12 格数值\n");
    fprintf(txt, "# p\toct\tmean\tsd\trough\tmin\tmax\twater%%\tsand%%\tgrass%%\trock%%\n");

    for (pi = 0; pi < 3; pi++) {
        for (oi = 0; oi < 4; oi++) {
            char name[128];
            char path[1024];
            float **map;
            Stats st;

            snprintf(name, sizeof name, "scan_p%02d_o%d.pgm",
                     (int)(p_axis[pi] * 100.0f + 0.5f), o_axis[oi]);
            map = alloc_noise_map(MAP_WIDTH, MAP_HEIGHT);
            if (map == NULL) { failures++; continue; }
            fill_noise_map(map, MAP_WIDTH, MAP_HEIGHT, SCALE, o_axis[oi], p_axis[pi], SEED);

            join_path(path, sizeof path, outdir, name);
            if (export_image((const float *const *)map, MAP_WIDTH, MAP_HEIGHT, path, IMAGE_GRAY) != 0) {
                fprintf(stderr, "render: export failed -> %s\n", path);
                failures++;
            }

            compute_stats(&st, map, MAP_WIDTH, MAP_HEIGHT);
            fprintf(txt, "%.1f\t%d\t%+.5f\t%.5f\t%.6f\t%+.5f\t%+.5f\t%.2f\t%.2f\t%.2f\t%.2f\n",
                    (double)p_axis[pi], o_axis[oi],
                    st.mean, st.sd, roughness((const float **)map, MAP_WIDTH, MAP_HEIGHT),
                    st.minv, st.maxv,
                    st.water, st.sand, st.grass, st.rock);
            printf("SCAN  p=%.1f octaves=%d  mean=%+.4f sd=%.4f rough=%.5f  w/s/g/r=%.1f/%.1f/%.1f/%.1f%%\n",
                   (double)p_axis[pi], o_axis[oi], st.mean, st.sd,
                   roughness((const float **)map, MAP_WIDTH, MAP_HEIGHT),
                   st.water, st.sand, st.grass, st.rock);

            free_noise_map(map, MAP_HEIGHT);
        }
    }
    fclose(txt);
    printf("WROTE %s\n", txtpath);

    if (failures) {
        fprintf(stderr, "render: %d failure(s)\n", failures);
        return 1;
    }
    printf("render: OK\n");
    return 0;
}
