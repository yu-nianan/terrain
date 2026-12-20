#include <stdio.h>
int main(void)
{
    printf("# probe build: gcc %d.%d.%d\n", __GNUC__, __GNUC_MINOR__, __GNUC_PATCHLEVEL__);
#if defined(__OPTIMIZE__)
    printf("# built with optimization: YES\n");
#else
    printf("# built with optimization: NO\n");
#endif
#if defined(__AVX2__)
    printf("# __AVX2__ = 1\n");
#else
    printf("# __AVX2__ = 0\n");
#endif
#if defined(__AVX__)
    printf("# __AVX__ = 1\n");
#else
    printf("# __AVX__ = 0\n");
#endif
#if defined(__FMA__)
    printf("# __FMA__ = 1\n");
#else
    printf("# __FMA__ = 0\n");
#endif
    return 0;
}
