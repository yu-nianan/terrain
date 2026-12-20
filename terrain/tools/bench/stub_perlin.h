/*
 * stub_perlin.h —— 骨架期桩头文件。内容与 ..\..\src\perlin.h 的公开签名必须一致；
 * 真实的 perlin.h 一出现，构建脚本就切过去。
 */
#ifndef PERLIN_H
#define PERLIN_H

/* 初始化置换表（种子决定地形"长相"） */
void  init_perlin(unsigned int seed);

/* 经典 Perlin 噪声，返回约 [-1, 1] */
float perlin2D(float x, float y);

/* 分形叠加：octaves 层，每层频率 x2.0，幅度 x persistence，结果归一化到约 [-1, 1] */
float fractal_noise(float x, float y, int octaves, float persistence);

#endif /* PERLIN_H */
