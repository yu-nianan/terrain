/*
 * probe_grad.c —— 穷举 hash & 15 的全部 16 个取值，直接打印 grad() 的返回值，
 * 用来确定 perlin.c:121-133 的 grad() 到底生成几个方向。
 *
 * 做法：grad(hash, x, y) 是 (x,y) 的线性函数，所以
 *        gx = grad(h, 1, 0)          -> 梯度向量的 x 分量
 *        gy = grad(h, 0, 1)          -> 梯度向量的 y 分量
 * 把 16 个 (gx,gy) 打印出来，重复项去重后就是实际方向数。
 *
 * 同时验证 stb_perlin 风格的 grad(x,y,z) 在 xy 平面的行为（对照）。
 */
#include <stdio.h>
#include <math.h>

#include "perlin.h"

/* 直接复制 perlin.c 的 grad 实现（不改 src，只复制过来观察） */
static float grad_variant(int hash, float x, float y)
{
    int h = hash & 15;
    float u = (h < 8) ? x : y;
    float v = (h < 8) ? y : x;
    float first  = ((h & 1) != 0) ? -u : u;
    float second = ((h & 2) != 0) ? -v : v;
    return first + second;
}

/* 2D 标准梯度集：8 个方向 45 度一格 + 对角的 sqrt(1/2) 归一化（Allen Hastings 版） */
static float grad_hastings(int hash, float x, float y)
{
    switch (hash & 7) {
    case 0: return  x + y;
    case 1: return -x + y;
    case 2: return  x - y;
    case 3: return -x - y;
    case 4: return  x;
    case 5: return -x;
    case 6: return  y;
    default: return -y;
    }
}

int main(void)
{
    int h;
    int seen[16];
    int seen_n = 0;
    int i, j, dup_groups = 0;

    printf("=== 1) 穷举 hash & 15 = 0..15，看 grad(hash, 1, 0) 与 grad(hash, 0, 1) ===\n");
    printf("h  h&15  h<8  (h&1)  (h&2)  gx=grad(h,1,0)  gy=grad(h,0,1)  |g|     角度(度)\n");
    for (h = 0; h < 16; h++) {
        float gx = grad_variant(h, 1.0f, 0.0f);
        float gy = grad_variant(h, 0.0f, 1.0f);
        double ang = atan2((double)gy, (double)gx) * 180.0 / 3.14159265358979;
        printf("%2d   %2d    %d     %d      %d       %+.1f           %+.1f         %.4f   %+.1f\n",
               h, h & 15, (h < 8), (h & 1), (h & 2), (double)gx, (double)gy,
               sqrt((double)gx * gx + (double)gy * gy), ang);
    }

    printf("\n=== 2) 去重：不同的 (gx,gy) 组合 ===\n");
    for (h = 0; h < 16; h++) {
        float gx = grad_variant(h, 1.0f, 0.0f);
        float gy = grad_variant(h, 0.0f, 1.0f);
        int dup = 0;
        for (i = 0; i < seen_n; i++) {
            int prev = seen[i];
            float px = grad_variant(prev, 1.0f, 0.0f);
            float py = grad_variant(prev, 0.0f, 1.0f);
            if (px == gx && py == gy) { dup = 1; printf("  h=%2d 与 h=%2d 重复 -> (%+.0f,%+.0f)\n", h, prev, (double)gx, (double)gy); break; }
        }
        if (!dup) seen[seen_n++] = h;
    }
    printf("\n唯一梯度向量个数 = %d\n", seen_n);
    printf("唯一梯度向量列表：\n");
    for (i = 0; i < seen_n; i++) {
        int prev = seen[i];
        printf("  h=%2d -> (%+.0f, %+.0f)\n", prev,
               (double)grad_variant(prev, 1.0f, 0.0f),
               (double)grad_variant(prev, 0.0f, 1.0f));
    }

    /* 每个唯一向量有几个 h 映射到它 */
    printf("\n每个唯一向量被几个 h 命中（多重度）：\n");
    for (i = 0; i < seen_n; i++) {
        int prev = seen[i];
        float px = grad_variant(prev, 1.0f, 0.0f);
        float py = grad_variant(prev, 0.0f, 1.0f);
        int cnt = 0;
        char which[64] = {0};
        int k = 0;
        for (j = 0; j < 16; j++) {
            float qx = grad_variant(j, 1.0f, 0.0f);
            float qy = grad_variant(j, 0.0f, 1.0f);
            if (qx == px && qy == py) { cnt++; if (k < 60) { which[k++] = '0' + (j % 10); which[k++] = ' '; } which[k] = 0; }
        }
        printf("  (%+.0f,%+.0f) <- %d 个 h : %s\n", (double)px, (double)py, cnt, which);
    }

    printf("\n=== 3) 每个方向的角度集合 ===\n");
    {
        int cnt45 = 0, cnt90 = 0;
        for (i = 0; i < seen_n; i++) {
            int prev = seen[i];
            float px = grad_variant(prev, 1.0f, 0.0f);
            float py = grad_variant(prev, 0.0f, 1.0f);
            double ang = atan2((double)py, (double)px) * 180.0 / 3.14159265358979;
            if (ang < 0) ang += 360.0;
            printf("  %6.1f 度\n", ang);
            if (fabs(fmod(ang, 90.0)) > 30.0) cnt45++; else cnt90++;
        }
        printf("  其中 45/135/225/315 度（对角）= %d 个；0/90/180/270 度（轴向）= %d 个\n", cnt45, cnt90);
    }

    printf("\n=== 4) 幅度：每个梯度向量的长度 |g| ===\n");
    {
        double sum = 0;
        for (i = 0; i < seen_n; i++) {
            int prev = seen[i];
            float px = grad_variant(prev, 1.0f, 0.0f);
            float py = grad_variant(prev, 0.0f, 1.0f);
            double len = sqrt((double)px * px + (double)py * py);
            sum += len;
            printf("  (%+.0f,%+.0f) |g| = %.6f\n", (double)px, (double)py, len);
        }
        printf("  平均 |g| = %.6f （若全部已归一化应恒为 1.000000）\n", sum / seen_n);
    }

    printf("\n=== 5) perlin.c 的 grad 对照 Hastings 标准 8 方向梯度 ===\n");
    for (h = 0; h < 16; h++) {
        float gx1 = grad_variant(h, 1.0f, 0.0f), gy1 = grad_variant(h, 0.0f, 1.0f);
        float gx2 = grad_hastings(h, 1.0f, 0.0f), gy2 = grad_hastings(h, 0.0f, 1.0f);
        if (h == 0) printf("h   perlin.c grad      hastings grad\n");
        printf("%2d  (%+.0f,%+.0f)           (%+.0f,%+.0f)\n", h,
               (double)gx1, (double)gy1, (double)gx2, (double)gy2);
    }
    (void)dup_groups;
    return 0;
}
