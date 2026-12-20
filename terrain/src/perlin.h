/*
 * perlin.h —— 两个核心噪声函数的声明（签名是作业硬性要求，不要改）
 *
 * 第 6 步：fractal_noise。它把好几层 perlin2D 叠起来。
 *   第 1 步 init_perlin 在 perlin.c 里，不属于这两个函数。
 */
#ifndef PERLIN_H
#define PERLIN_H

/* 第 1 步：用种子洗牌置换表，生成梯度"方向号码本"。
 * 不调用它也能跑（默认表），但调了才能换种子出不同的图。 */
void init_perlin(unsigned int seed);

/* 第 5 步：单层 Perlin 噪声，返回约 [-1, 1]。
 * 同一个坐标永远返回同一个值 —— 这就是地形"固定不变"的原因。 */
float perlin2D(float x, float y);

/* 第 6 步：分形噪声（fBm），把 octaves 层 perlin2D 按幅度递减叠起来。
 * 注意：没有 lacunarity 参数，频率倍率在函数内部固定为 2.0f（题目规定）。 */
float fractal_noise(float x, float y, int octaves, float persistence);

#endif /* PERLIN_H */
