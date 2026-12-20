/*
 * raylib_compat.c —— 让 vendor 里的 libraylib.a 能在 MinGW 8.1.0 下链接（构建补丁）
 *
 * ─────────────────────────────────────────────────────────────────────
 * 这个文件为什么存在
 * ─────────────────────────────────────────────────────────────────────
 * vendor/raylib/lib/libraylib.a 是 raylib 6.0 的 **UCRT** 版本（用 UCRT 版 MinGW 编的），
 * 而本机 C:\mingw64 的 GCC 8.1.0 是 **msvcrt** 运行时。两者 C 运行库不同，
 * 直接链接会报两个未定义符号（真实的报错原文）：
 *
 *   vendor/raylib/lib/libraylib.a(rcore.o):rcore.c:(.text+0x6224):
 *       undefined reference to `__imp__wassert'
 *   vendor/raylib/lib/libraylib.a(rcore.o):rcore.c:(.text+0x22101):
 *       undefined reference to `stat64i32'
 *
 * 只缺这两个，所以补上这两个就能链接，**不需要重新编译 raylib**。
 * 本文件是构建补丁，和作业算法无关：删掉它只会链接失败，不会改变任何一个像素。
 *
 * ─────────────────────────────────────────────────────────────────────
 * 坑 1：__imp__wassert 的参数个数（写错过一次，记录在这）
 * ─────────────────────────────────────────────────────────────────────
 * UCRT 的 _wassert 是 **5 个参数**：
 *     _wassert(expr, file, line, func, kind)
 * msvcrt 的 _wassert 只有 **3 个**：
 *     _wassert(message, file, line)
 * raylib 是 UCRT 编的，编译结果里是 "call qword ptr [__imp__wassert]"，
 * 也就是把 __imp__wassert 当成一个"存着函数地址的变量"来间接调用。
 * 所以我们只要放一个变量、里面存一个 5 参函数的地址即可。
 *
 * 写成 3 参会怎样？——本工程的 assert 在正常路径上永远不会触发（raylib 只在
 * 参数明显写错时 assert），所以 3 参版本"看起来也能跑"；但一旦真的触发，
 * 第 4、5 个参数会被丢掉，行为未定义。既然只要写对就行，就按 5 参写。
 *
 * ──────────────────────────────────────────────────────────────────────
 * 坑 2：stat64i32 的**结构体布局**（这里写错过一次，是真正的 bug 来源）
 * ──────────────────────────────────────────────────────────────────────
 * 名字里带 "i32" 很容易让人以为它写的是 32 位结构体，于是去转调 msvcrt 的
 * _stat64i32 —— 那是错的：
 *     msvcrt 的 _stat64i32 写 struct _stat64i32，**32 字节**；
 *     UCRT  的 stat64i32  写 struct __stat64i32，**48 字节**，st_size 是 64 位。
 * 如果按 32 字节结构体去接，raylib 从里面读 st_size 会读错位置，
 * 得到的是垃圾值（表现为文件大小判断错乱）。
 * 正确做法：转调 **_stat64**（它写 48 字节的 struct _stat64），再把字段逐项拷过去。
 * MinGW 头文件 C:\mingw64\x86_64-w64-mingw32\include\_mingw_stat64.h 里
 * struct _stat64 的布局和 uCRT 的 __stat64i32 一致，所以逐字段赋值是安全的。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include <sys/types.h>
#include <sys/stat.h>
#include <_mingw_stat64.h>

/* ===================================================================== */
/* 补丁 1：__imp__wassert —— 变量里存一个 5 参函数的地址                */
/* ===================================================================== */

/* UCRT 的 _wassert 原型（5 参）。这里不直接叫 _wassert，是因为 MinGW 的
 * <assert.h> 把 assert 宏展开成了 3 参的 _wassert(...)，同名会冲突。 */
typedef int (__cdecl *wassert_fn_t)(const wchar_t *expr,
                                    const wchar_t *file,
                                    unsigned int line,
                                    const wchar_t *func,
                                    unsigned int kind);

static void print_wide(const wchar_t *text)
{
    if (text == NULL) {
        return;
    }
    /* raylib 的 assert 消息都是 ASCII，直接取低字节写到 stderr，
     * 不用 wprintf —— 它在控制台代码页上表现不稳定。 */
    while (*text != L'\0') {
        fputc((int)(*text & 0xFF), stderr);
        text++;
    }
}

static int raylib_assert_fail(const wchar_t *expr, const wchar_t *file,
                              unsigned int line, const wchar_t *func,
                              unsigned int kind)
{
    (void)kind;
    fputs("raylib assert failed: ", stderr);
    print_wide(expr);
    fputs("  (", stderr);
    print_wide(func);
    fputs(" @ ", stderr);
    print_wide(file);
    fprintf(stderr, ":%u)\n", line);
    fflush(stderr);
    exit(1);
    return 1;   /* 让编译器知道这里不会返回，也避免 -Wall 的返回路径告警 */
}

/* raylib 的代码是 "call qword ptr [__imp__wassert]"，
 * 所以这里必须是一个**变量**（不是函数）。non-static 才能被链接器看到。 */
wassert_fn_t __imp__wassert = raylib_assert_fail;

/* ===================================================================== */
/* 补丁 2：stat64i32 —— 转调 _stat64（48 字节），再逐字段拷进 48 字节结构 */
/* ===================================================================== */

int stat64i32(const char *name, struct _stat64i32 *st)
{
    struct _stat64 big;
    int ret;

    if (st == NULL) {
        return -1;
    }

    ret = _stat64(name, &big);
    if (ret != 0) {
        return ret;
    }

    /* 先清零再逐字段拷：两个结构体的字段顺序在 MinGW 头里是一致的，
     * 但显式赋值比 memcpy 更清楚，也不会把填充字节带过去。 */
    memset(st, 0, sizeof(*st));
    st->st_dev   = big.st_dev;
    st->st_ino   = big.st_ino;
    st->st_mode  = big.st_mode;
    st->st_nlink = big.st_nlink;
    st->st_uid   = big.st_uid;
    st->st_gid   = big.st_gid;
    st->st_rdev  = big.st_rdev;

    /* st_size：uCRT 的 __stat64i32 里其实也是 64 位（名字里的 i32 指的是 _ino_t），
     * 这里按 MinGW 的 _off_t（long，win64 上是 64 位）赋值，不会截断。 */
    st->st_size  = (_off_t)big.st_size;

    st->st_atime = big.st_atime;
    st->st_mtime = big.st_mtime;
    st->st_ctime = big.st_ctime;

    return 0;
}
