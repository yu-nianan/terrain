/*
 * stub_perlin.c —— 仅用于 bench.c 骨架期的"接口桩"，保证 bench 逻辑可编译、可先自测。
 *
 * 实现与 DELIVERY.md 第 4 节的骨架完全一致（临时 perm 表，不洗牌）。
 * 一旦 ..\..\src\perlin.c 就位，构建脚本会自动改用真实实现，不再编译本文件。
 * 本文件的数字不能进 BENCH.md 的最终表格。
 */
#include <math.h>
#include "perlin.h"

static int perm[512];

static void stub_fill_perm(void)
{
    for (int i = 0; i < 512; i++) perm[i] = i & 255;
}

void init_perlin(unsigned int seed)
{
    (void)seed;
    stub_fill_perm();
}

static float fade(float t) { return t*t*t*(t*(t*6.0f-15.0f)+10.0f); }

static float lerp(float a, float b, float t) { return a + t * (b - a); }

static float grad(int hash, float x, float y)
{
    int h = hash & 15;
    float u = (h < 8) ? x : y;
    float v = (h < 8) ? y : x;
    return ((h & 1) ? -u : u) + ((h & 2) ? -v : v);
}

float perlin2D(float x, float y)
{
    int xi = (int)floorf(x) & 255;
    int yi = (int)floorf(y) & 255;
    float xf = x - floorf(x);
    float yf = y - floorf(y);

    float u = fade(xf);
    float v = fade(yf);

    int aa = perm[perm[xi]     + yi];
    int ab = perm[perm[xi]     + yi + 1];
    int ba = perm[perm[xi + 1] + yi];
    int bb = perm[perm[xi + 1] + yi + 1];

    float x1 = lerp(grad(aa, xf, yf),       grad(ba, xf - 1.0f, yf),       u);
    float x2 = lerp(grad(ab, xf, yf - 1.0f), grad(bb, xf - 1.0f, yf - 1.0f), u);
    return lerp(x1, x2, v);
}

float fractal_noise(float x, float y, int octaves, float persistence)
{
    float sum = 0.0f, amp = 1.0f, freq = 1.0f, maxAmp = 0.0f;
    for (int i = 0; i < octaves; i++) {
        sum += perlin2D(x * freq, y * freq) * amp;
        maxAmp += amp;
        amp *= persistence;
        freq *= 2.0f;
    }
    return sum / maxAmp;
}
