/*
 * main.c —— 程序的入口：两种跑法，一个文件里。
 *
 *   1) 图形界面（默认）：  terrain.exe
 *   2) headless 自检：     terrain.exe --dump  ...   导出 PGM / PPM
 *                          terrain.exe --bench       打印重算耗时
 *
 * 关键纪律：先解析 argv，如果是要 headless 的命令，算完就 return，
 * 永远不调用 InitWindow。所以 --dump / --bench 在无显卡的机器上也能跑，且不弹窗。
 *
 * 脏标记（dirty flag）在这里：
 *   滑块值变了         -> dirty = 1
 *   按 G 切灰度/彩色   -> view_dirty = 1（图没变，只重建当前视图的像素）
 *   每帧开头看 dirty   -> 重算整张 noise_map -> view_dirty = 1 -> dirty = 0
 *   view_dirty         -> 按当前视图（四色/灰度）重建像素 -> UpdateTexture -> view_dirty = 0
 * 也就是说：只有"参数真的变了"的那一帧才重算，其它帧只是把已经算好的纹理画出来。
 */
#include <errno.h>   /* errno / ERANGE：命令行数字校验 */
#include <limits.h>  /* INT_MIN / INT_MAX */
#include <stdio.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>   /* clock()：--bench 计时用，见下面 time_now_seconds */
#if defined(_WIN32)
#include <direct.h>   /* _mkdir：--dump 自动建目录 */
#else
#include <sys/stat.h> /* mkdir */
#include <sys/types.h>
#endif

#include "raylib.h"

#include "perlin.h"
#include "terrain.h"

/* ===================================================================== */
/* 一、命令行参数                                                        */
/* ===================================================================== */

/* 所有可调参数放一个结构体里，GUI 和 headless 共用同一组默认值，
 * 避免两边默认值写得不一样。 */
typedef struct {
    int   octaves;        /* 层数 */
    float persistence;    /* 每层幅度衰减 */
    int   seed;           /* 随机种子 */
    const char *dump_dir; /* --dump 的输出目录 */
    int   spec_thresholds;/* 1 = 题面字面阈值 0.5/0.6/0.9，0 = 实配 0.40/0.44/0.66 */
    int   want_dump;      /* 命令行给了 --dump（要不要导出由它决定，不靠返回码） */
    int   want_bench;     /* 命令行给了 --bench */
} Options;

static void set_default_options(Options *opt)
{
    opt->octaves = 4;
    opt->persistence = 0.5f;
    opt->seed = 1337;
    opt->dump_dir = "out";
    opt->spec_thresholds = 0;
    opt->want_dump = 0;
    opt->want_bench = 0;
}

/* octaves 的合法范围：命令行钳位和 GUI 滑块共用这一组，避免两边不一致
 * （原来 GUI 上限是 8、命令行钳到 12）。8 层单次重算约 60ms，再高就明显不像"实时"了。 */
#define OCTAVES_MIN 1
#define OCTAVES_MAX 8

/* 把整个字符串转成整数，成功返回 1。
 * 空串、带尾随垃圾（"abc" / "4x"）、long long 都装不下时算失败 ——
 * 以前用 atoi，"--persistence abc" 会静默变成 0，参数写错还照常跑。 */
static int parse_int_arg(const char *text, int *out)
{
    char *end = NULL;
    long long value;

    if (text == NULL || text[0] == '\0') {
        return 0;
    }
    errno = 0;
    value = strtoll(text, &end, 10);
    if (end == text || *end != '\0' || errno == ERANGE) {
        return 0;
    }
    if (value < (long long)INT_MIN || value > (long long)INT_MAX) {
        return 0;
    }
    *out = (int)value;
    return 1;
}

/* 把整个字符串转成浮点数，成功返回 1。 */
static int parse_float_arg(const char *text, float *out)
{
    char *end = NULL;
    double value;

    if (text == NULL || text[0] == '\0') {
        return 0;
    }
    errno = 0;
    value = strtod(text, &end);
    if (end == text || *end != '\0' || errno == ERANGE) {
        return 0;
    }
    *out = (float)value;
    return 1;
}

/* 解析 argv，开关和值都写进 opt。返回：
 *   0 = 成功（要做的事看 opt->want_dump / opt->want_bench，都为 0 就是 GUI）
 *   1 = 参数写错或 --help（说明已经打印过）
 *
 * 写法很笨但最直白：一个个字符串比较，遇到 --xxx 就吃掉下一个参数。
 * 不用 getopt 是因为 Windows + MinGW 上它不是标准库，学生换机器可能编不过。 */
static int parse_args(int argc, char **argv, Options *opt)
{
    int i;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--dump") == 0) {
            opt->want_dump = 1;
            /* 允许两种写法：  --dump out   或  --dump --octaves 4
             * 前一种取 out 当目录，后一种仍用默认目录。
             * 参数名字本身是工具间的约定（构建脚本 / tools\ 里的检查脚本
             * 都按 --dump <dir> 调用），不能改。 */
            if (i + 1 < argc && argv[i + 1][0] != '-') {
                opt->dump_dir = argv[i + 1];
                i++;
            }
        } else if (strcmp(argv[i], "--bench") == 0) {
            opt->want_bench = 1;
        } else if (strcmp(argv[i], "--octaves") == 0) {
            if (i + 1 >= argc || !parse_int_arg(argv[i + 1], &opt->octaves)) {
                printf("--octaves 需要一个整数参数（用 --help 看用法）\n");
                return 1;
            }
            i++;
        } else if (strcmp(argv[i], "--persistence") == 0) {
            if (i + 1 >= argc || !parse_float_arg(argv[i + 1], &opt->persistence)) {
                printf("--persistence 需要一个数字参数（用 --help 看用法）\n");
                return 1;
            }
            i++;
        } else if (strcmp(argv[i], "--seed") == 0) {
            if (i + 1 >= argc || !parse_int_arg(argv[i + 1], &opt->seed)) {
                printf("--seed 需要一个整数参数（用 --help 看用法）\n");
                return 1;
            }
            i++;
        } else if (strcmp(argv[i], "--out") == 0) {
            if (i + 1 >= argc) {
                printf("--out 需要一个目录参数（用 --help 看用法）\n");
                return 1;
            }
            opt->dump_dir = argv[++i];
        } else if (strcmp(argv[i], "--spec-thresholds") == 0) {
            /* 改用题面字面阈值（0.5/0.60/0.90，映射后）—— 答辩对照用，
             * 会得到"半个屏幕是海、没有山"的画面，默认不开。 */
            opt->spec_thresholds = 1;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            printf("用法:\n");
            printf("  terrain.exe                     打开图形界面（默认）\n");
            printf("  terrain.exe --dump [目录]       不开窗口，导出 gray_oct1.pgm / gray_oct4.pgm / terrain_default.ppm\n");
            printf("  terrain.exe --bench             不开窗口，打印 512x512 全图重算耗时\n");
            printf("  可选: --octaves N  --persistence P  --seed S  --out 目录\n");
            printf("        --spec-thresholds         用题面字面阈值 0.5/0.6/0.9（默认用实配 0.40/0.44/0.66）\n");
            return 1;
        } else {
            printf("未知参数: %s（用 --help 看用法）\n", argv[i]);
            return 1;
        }
    }

    /* 参数范围兜底：数值来自命令行，写错了不能让程序算到天荒地老。
     * octaves=0 会让 fractal_noise 返回 0（全灰），负数更是无意义；
     * persistence 没限 [0,1] 的话，>1 时每层幅度越来越大，结果会超出 [-1,1]，
     * 后面的配色映射就得靠夹紧来兜，还是直接拦住更清楚。 */
    if (opt->octaves < OCTAVES_MIN) opt->octaves = OCTAVES_MIN;
    if (opt->octaves > OCTAVES_MAX) opt->octaves = OCTAVES_MAX;
    if (opt->persistence < 0.0f) opt->persistence = 0.0f;
    if (opt->persistence > 1.0f) opt->persistence = 1.0f;

    return 0;
}

/* ===================================================================== */
/* 二、一张图 -> 两张像素缓冲（GUI 用）                                   */
/* ===================================================================== */

/* 把 noise_map 变成 RGBA 像素缓冲（raylib 的纹理要连续内存）。
 * 拆成两个函数是故意的：窗口默认只显示四色图，灰度图只在按 G 切过去时才需要 ——
 * 以前每次重算都顺手把两张都算一遍（262144 次 terrain_gray + 1MB 纹理上传），
 * 可 gray_texture 从来没被 DrawTexture 过，纯属白算。 */
static void build_color_pixels(const float *const *noise_map,
                               unsigned char *color_pixels,
                               int w, int h)
{
    int x, y;

    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            int index = (y * w + x) * 4;
            const unsigned char *rgb = terrain_palette[terrain_classify(noise_map[y][x])];

            /* PIXELFORMAT_UNCOMPRESSED_R8G8B8A8：每个像素 4 字节，顺序 R G B A */
            color_pixels[index + 0] = rgb[0];
            color_pixels[index + 1] = rgb[1];
            color_pixels[index + 2] = rgb[2];
            color_pixels[index + 3] = 255;
        }
    }
}

static void build_gray_pixels(const float *const *noise_map,
                              unsigned char *gray_pixels,
                              int w, int h)
{
    int x, y;

    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            int index = (y * w + x) * 4;
            unsigned char gray = terrain_gray(noise_map[y][x]);

            gray_pixels[index + 0] = gray;
            gray_pixels[index + 1] = gray;
            gray_pixels[index + 2] = gray;
            gray_pixels[index + 3] = 255;
        }
    }
}

/* ===================================================================== */
/* 三、headless：--dump                                                  */
/* ===================================================================== */

/* 拼文件路径。因为 --out 可能是 out / out\ / .\out，统一处理末尾分隔符。
 * Windows 也认 '/'，所以不区分平台。 */
static void join_path(char *buf, size_t size, const char *dir, const char *name)
{
    size_t len = strlen(dir);
    if (len > 0 && (dir[len - 1] == '/' || dir[len - 1] == '\\')) {
        snprintf(buf, size, "%s%s", dir, name);
    } else {
        snprintf(buf, size, "%s/%s", dir, name);
    }
}

/* 确保 --dump 的输出目录存在（只建一层，够用）。
 * Windows 用 <direct.h> 的 _mkdir（只有一个参数），POSIX 用 mkdir(path, 0755)。
 * 目录本来就存在时忽略返回值 —— 反正后面 fopen 才是最终的成败判定。 */
static void ensure_dir(const char *dir)
{
    if (dir == NULL || dir[0] == '\0') {
        return;
    }
#if defined(_WIN32)
    _mkdir(dir);
#else
    mkdir(dir, 0755);
#endif
}

/* 建一张图并导出。octaves / persistence 可以覆盖默认值，
 * 这样一次 --dump 就能生成"1 层 / 4 层 / 四色"三张对照图。 */
static int dump_one(const Options *opt, const char *file_name,
                    int octaves, float persistence, int mode)
{
    float **noise_map;
    char path[1024];
    int result;

    noise_map = alloc_noise_map(MAP_WIDTH, MAP_HEIGHT);
    if (noise_map == NULL) {
        printf("[dump] 内存分配失败\n");
        return -1;
    }

    fill_noise_map(noise_map, MAP_WIDTH, MAP_HEIGHT, SCALE,
                   octaves, persistence, opt->seed);

    join_path(path, sizeof(path), opt->dump_dir, file_name);
    result = export_image((const float *const *)noise_map, MAP_WIDTH, MAP_HEIGHT, path, mode);
    if (result != 0) {
        printf("[dump] 写不了文件: %s\n", path);
    } else {
        printf("[dump] %s  (octaves=%d, persistence=%.2f, seed=%d)\n",
               path, octaves, persistence, opt->seed);
    }

    /* 逐层释放，和分配成对出现 */
    free_noise_map(noise_map, MAP_HEIGHT);
    return result;
}

static int run_dump(const Options *opt)
{
    int failures = 0;

    /* 输出目录不存在就建一层（以前只打印"请先建好目录"）。 */
    ensure_dir(opt->dump_dir);

    /* 三张对照图：
     *   gray_oct1       只有 1 层：看单层 Perlin 有没有方格 / 十字纹
     *   gray_oct4       默认 4 层：看分形叠加后的细节
     *   terrain_default 四色：看阈值分层是否自然 */
    if (dump_one(opt, "gray_oct1.pgm", 1, opt->persistence, IMAGE_GRAY) != 0) failures++;
    if (dump_one(opt, "gray_oct4.pgm", 4, opt->persistence, IMAGE_GRAY) != 0) failures++;
    if (dump_one(opt, "terrain_default.ppm", opt->octaves, opt->persistence, IMAGE_COLOR) != 0) failures++;

    if (failures > 0) {
        printf("[dump] 失败 %d 个文件（输出目录: %s）\n", failures, opt->dump_dir);
        return 1;
    }
    return 0;
}

/* ===================================================================== */
/* 四、headless：--bench                                                 */
/* ===================================================================== */

/* 计时用 C 标准库的 clock()。
 *
 * 为什么不用 raylib 的 GetTime()？（这是真踩到的坑，详见 bugs/BUGS.md 第 3 条）
 * 第一版就是用 GetTime() 的，结果 --bench 每一行都打印 0.00 ms。
 * 原因：GetTime() 的数在窗口起来之前根本没在走。
 *    实测：InitWindow 之前 GetTime() 恒为 0.000000，轮询 2000 万次一次都没变；
 *          同样的计算量用 clock() 量出来是 oct4 ≈ 11 ms、oct8 ≈ 59 ms。
 * 所以 0.00 不是"快得测不出来"，是根本没测到。
 * 而 --bench 按纪律**不能**调用 InitWindow，所以 clock() 是这条路：
 * 它直接问进程自己用掉了多少 CPU 时间，不依赖窗口，headless 下也能用。
 * 代价：它量的是 CPU 时间而不是墙钟时间 —— bench 是纯计算循环，正好合适。
 * 刻度：CLOCKS_PER_SEC = 1000，也就是 1 ms 一格，所以单次测不准时要多跑几圈。 */
static double time_now_seconds(void)
{
    return (double)clock() / (double)CLOCKS_PER_SEC;
}

/* 画面上显示的那一行 "rebuild=%.1f ms" 就来自这个函数：
 * 和 GUI 里 dirty 分支调的是同一个 fill_noise_map，量到的就是拖滑块时卡不卡。 */
static double time_one_build(float **noise_map, int octaves, float persistence, int seed)
{
    double t0 = time_now_seconds();
    fill_noise_map(noise_map, MAP_WIDTH, MAP_HEIGHT, SCALE, octaves, persistence, seed);
    return (time_now_seconds() - t0) * 1000.0;   /* 秒 -> 毫秒 */
}

/* 单次重算只有几毫秒，只测一次误差太大（clock() 的刻度通常 1ms）。
 * 所以用"倍增圈数"的办法：先跑 1 圈，不够长就 5 圈、25 圈……
 * 一直加到累计时间 >= BENCH_MIN_TOTAL_MS，再除以圈数 -> 平均每圈。
 * 好处是不用猜机器多快，圈数自动适配；总耗时最多几十毫秒，bench 不会卡。 */
#define BENCH_MIN_TOTAL_MS  80.0   /* 累计至少测 80ms */
#define BENCH_MAX_LAPS      2000   /* 最多跑 2000 圈，防止死循环 */

/* 上一次测量实际跑了几圈（打印出来，让读者知道数字的精度来源）。
 * 程序是单线程，静态变量够用。 */
static int bench_last_laps = 1;

static double measure_build_ms(float **noise_map, int octaves, float persistence, int seed)
{
    int laps = 1;
    int round;
    double per_build_ms = -1.0;

    for (round = 0; round < 16; round++) {
        double t0 = time_now_seconds();
        double total_ms;
        int i;

        for (i = 0; i < laps; i++) {
            fill_noise_map(noise_map, MAP_WIDTH, MAP_HEIGHT, SCALE, octaves, persistence, seed);
        }
        total_ms = (time_now_seconds() - t0) * 1000.0;

        /* 累计时间够长了（或者已经加到上限），就结束 */
        if (total_ms >= BENCH_MIN_TOTAL_MS || laps >= BENCH_MAX_LAPS) {
            per_build_ms = total_ms / (double)laps;   /* 平均每圈 */
            bench_last_laps = laps;
            break;
        }
        laps *= 5;
    }
    return per_build_ms;
}

static int run_bench(const Options *opt)
{
    static const int octave_list[] = {1, 2, 4, 6, 8};
    const int count = (int)(sizeof(octave_list) / sizeof(octave_list[0]));
    float **noise_map;
    int i;

    printf("[bench] 512x512 全图重算（和 GUI 的 dirty 分支同一个函数 fill_noise_map）\n");
    printf("[bench] persistence=%.2f  seed=%d  scale=%.1f\n",
           opt->persistence, opt->seed, (double)SCALE);
    printf("[bench] 每个配置测 5 组取最小值；单组内自动加跑圈数，"
           "让累计时间 >= %.0f ms 再平均\n", BENCH_MIN_TOTAL_MS);
    printf("%-9s %13s %13s %15s %10s\n", "octaves", "ms/次", "ns/perlin2D", "perlin2D 调用数", "测量圈数");

    /* 图只分配一次，每轮复用 —— 计时只算 fill_noise_map 本身 */
    noise_map = alloc_noise_map(MAP_WIDTH, MAP_HEIGHT);
    if (noise_map == NULL) {
        printf("[bench] 内存分配失败\n");
        return 1;
    }

    for (i = 0; i < count; i++) {
        int octaves = octave_list[i];
        double best_ms = -1.0;
        int calls = MAP_WIDTH * MAP_HEIGHT * octaves;   /* 最多 209 万，int 够用 */
        int repeat;

        /* 每个配置测 5 组取最小值：第一组可能带缓存预热 / CPU 调频，
         * 最小值最接近稳态。 */
        for (repeat = 0; repeat < 5; repeat++) {
            double ms = measure_build_ms(noise_map, octaves, opt->persistence, opt->seed);
            if (best_ms < 0.0 || ms < best_ms) {
                best_ms = ms;
            }
        }

        /* 注意：这里故意不用 "%lld"。MinGW 默认的 printf 是 msvcrt 的，
         * 它不认识 "%lld"，会给出 -Wformat 警告（运行时还会打印乱码）。
         * 只用 int / double 就不会有这个问题。 */
        printf("%-9d %13.4f %13.2f %15d %10d\n",
               octaves, best_ms,
               best_ms * 1000000.0 / (double)calls,
               calls,
               bench_last_laps);
    }

    free_noise_map(noise_map, MAP_HEIGHT);
    printf("[bench] 完成\n");
    return 0;
}

/* ===================================================================== */
/* 五、GUI                                                               */
/* ===================================================================== */

/* 画面本身是硬性 512x512：MAP_WIDTH x MAP_HEIGHT，一个像素对一个 cell。
 * 设计坐标里窗口比画面高一点，多出来的空间上下各放一排控件，所以设计尺寸是 512x622。
 * 为什么不把画面缩小塞进 512x512？因为那样在 1 倍缩放下每个像素就不再是 1:1，
 * 会被插值成模糊的图，"一格一像素"这个说法就站不住了。
 * 要放大界面不靠改这些坐标，而是让窗口可缩放 + Camera2D 整体放大（见 run_gui）。
 *
 * 布局（设计坐标，512 宽 / 622 高）：
 *   y   6.. 28   标题 + 右上角阈值来源
 *   y  30.. 46   状态行 1：octaves / persistence / seed
 *   y  46.. 62   状态行 2：上次重算耗时
 *   y  66.. 84   Octaves 滑块（左侧标签 + 当前值）
 *   y  86..104   Persistence 滑块（左侧标签 + 当前值）
 *   y 108..620   512x512 地形画面（x 从 0 开始）
 *
 * 注意：以上全部是"设计坐标"。窗口可以任意拖大（FLAG_WINDOW_RESIZABLE），
 * run_gui 每帧算一个 zoom 把 512x622 等比放大并居中，用 Camera2D 统一缩放，
 * 所以这里的布局常量不用跟着窗口尺寸改。 */
#define SCREEN_WIDTH      512
#define SCREEN_HEIGHT     622
#define MAP_ORIGIN_X      0
#define MAP_ORIGIN_Y      108
#define SLIDER_LABEL_X    10
#define SLIDER_TRACK_X    160
#define SLIDER_TRACK_W    340
#define SLIDER_HEIGHT     18
#define OCTAVES_SLIDER_Y  66
#define PERSIST_SLIDER_Y  86

/* 两个 float 取小。自己写一个，省得为了 fminf 再引入 <math.h>（构建参数里没有 -lm）。 */
static float min_f(float a, float b)
{
    return (a < b) ? a : b;
}

/* 当前被抓住的那个滑块（id）。0 表示没有在拖。
 * 为什么需要它：最早的条件是"左键按下 && 鼠标在轨道上"，而轨道只有 18px 高，
 * 拖动时鼠标一滑出这条窄带就停止更新，移回来又会突然跳到鼠标所在位置。
 * 现在改成"按下那一刻命中轨道就抓住不放"（鼠标捕获）：
 *   按下那一帧鼠标在轨道内 -> active_slider = 本滑块 id；
 *   之后只要左键还按着，不管鼠标在哪都按鼠标 x 更新（超界由比例夹紧兜住）；
 *   松开左键 -> active_slider 归零。 */
static int active_slider = 0;

/* 滑块的轨道矩形。输入判定和绘制共用同一个函数，保证两边永远对得上。 */
static Rectangle slider_track(int pos_x, int pos_y)
{
    Rectangle track = { (float)pos_x, (float)pos_y, (float)SLIDER_TRACK_W, (float)SLIDER_HEIGHT };
    return track;
}

/* 处理滑块输入（命中 / 捕获 / 换算 / 量化），返回 true 表示这一帧值变了。
 * 只改值、不画东西 —— 绘制交给 draw_slider，放进 BeginDrawing + BeginMode2D 里。
 * 之前这里顺手把滑块也画了，但那时还没 BeginMode2D，画出来的是未缩放的屏幕坐标，
 * 而点击判定用的是缩放后的设计坐标：窗口一放大，看到的位置和判定位置就对不上，
 * 表现为"滑块点不动、拖不动"。 */
static bool update_slider(int id, Vector2 mouse, float *value,
                          float min_value, float max_value, float step,
                          int pos_x, int pos_y)
{
    Rectangle track = slider_track(pos_x, pos_y);
    bool hover = CheckCollisionPointRec(mouse, track);
    float old_value = *value;
    float ratio;

    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && hover) {
        active_slider = id;          /* 按下时抓住这个滑块 */
    }
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
        active_slider = 0;           /* 松开就放掉 */
    }
    if (active_slider != id) {
        return false;
    }

    /* 鼠标 x 在轨道里的比例 0..1 -> 区间 [min, max] 里的值。
     * 鼠标拖到轨道外面时比例会 <0 或 >1，夹到端点 —— 拖到底就停在最值。 */
    ratio = (mouse.x - track.x) / track.width;
    if (ratio < 0.0f) {
        ratio = 0.0f;
    }
    if (ratio > 1.0f) {
        ratio = 1.0f;
    }
    *value = min_value + ratio * (max_value - min_value);
    if (step > 0.0f) {
        *value = min_value + step * (float)((int)((*value - min_value) / step + 0.5f));
        if (*value > max_value) {
            *value = max_value;
        }
    }

    return (*value != old_value);
}

/* 画滑块：标签 / 当前值（右对齐在轨道左侧）/ 轨道 / 已选部分 / 圆形滑块头。
 * 必须在 BeginDrawing() + BeginMode2D(cam) 里调用；mouse 是换算后的设计坐标。 */
static void draw_slider(int id, Vector2 mouse, const char *label, const char *value_text,
                        float value, float min_value, float max_value,
                        int pos_x, int pos_y)
{
    Rectangle track = slider_track(pos_x, pos_y);
    bool hover = CheckCollisionPointRec(mouse, track);
    bool dragging = (active_slider == id);
    float fill = (value - min_value) / (max_value - min_value);

    if (fill < 0.0f) {
        fill = 0.0f;
    }
    if (fill > 1.0f) {
        fill = 1.0f;
    }

    DrawText(label, SLIDER_LABEL_X, pos_y + 1, 16, DARKGRAY);
    DrawText(value_text, pos_x - 8 - MeasureText(value_text, 16), pos_y + 1, 16, MAROON);
    DrawRectangleRec(track, LIGHTGRAY);
    DrawRectangle(pos_x, pos_y, (int)(SLIDER_TRACK_W * fill), SLIDER_HEIGHT,
                  (dragging || hover) ? GRAY : DARKGRAY);
    DrawCircle((int)(track.x + track.width * fill), (int)(track.y + SLIDER_HEIGHT / 2),
               8.0f, MAROON);
}

/* 标题行右侧显示的阈值来源文字。纯 ASCII —— raylib 默认字体只有 ASCII 字形，
 * 写中文会变成 '?'。 */
static const char *threshold_label(void)
{
    return (terrain_threshold_mode() == TERRAIN_THRESHOLD_SPEC)
           ? "thr=spec 0.50/0.60/0.90"
           : "thr=tuned 0.40/0.44/0.66";
}

static void run_gui(const Options *opt)
{
    /* 滑块直接改这几个数：
     *   octaves_slider 是滑块的原始 float 值（圆点跟着鼠标走，不会被取整"吸"回去），
     *   octaves 是它四舍五入后真正拿去算图的整数。 */
    int   octaves = opt->octaves;
    float octaves_slider = (float)opt->octaves;
    float persistence = opt->persistence;

    float **noise_map;          /* 地形数据：二级指针 */
    unsigned char *gray_pixels; /* 灰度图 RGBA 缓冲 */
    unsigned char *color_pixels;/* 四色图 RGBA 缓冲 */
    Texture2D gray_texture;
    Texture2D color_texture;
    Image gray_image;
    Image color_image;

    /* ------- 脏标记：1 表示"参数变了，需要整图重算" ------- */
    int dirty = 1;              /* 启动时置 1：第一帧先算一张图 */
    int gray_view = 0;          /* 0 = 四色图（默认），1 = 灰度图；按 G 切换 */
    int view_dirty = 0;         /* 只切了视图：图没变，只需重建当前视图的像素 */
    double last_build_ms = 0.0; /* 上一次重算耗时，显示出来方便讲性能 */

    /* 允许拖边框 / 最大化缩放窗口。SetConfigFlags 必须在 InitWindow 之前调。 */
    SetConfigFlags(FLAG_WINDOW_RESIZABLE);
    InitWindow(SCREEN_WIDTH, SCREEN_HEIGHT, "Procedural Terrain - Perlin Noise");
    SetWindowMinSize(SCREEN_WIDTH, SCREEN_HEIGHT);   /* 别缩得比设计尺寸还小 */

    /* 启动时按当前显示器开一个"尽量大但不超屏"的窗口：
     * 1080p 屏算出来约 1.5 倍（768x933）；4K 屏最多 3 倍封顶。
     * 取到 0.5 的整数倍（四舍五入，不向下取整 —— 否则 1.45 会变成 1.0，等于没放大）。 */
    {
        int monitor = GetCurrentMonitor();
        int monitor_w = GetMonitorWidth(monitor);
        int monitor_h = GetMonitorHeight(monitor);
        float fit_w = (float)monitor_w * 0.90f / (float)SCREEN_WIDTH;
        float fit_h = (float)monitor_h * 0.85f / (float)SCREEN_HEIGHT;
        float start_zoom = min_f(fit_w, fit_h);
        if (start_zoom > 3.0f) start_zoom = 3.0f;
        if (start_zoom < 1.0f) start_zoom = 1.0f;
        start_zoom = (float)((int)(start_zoom * 2.0f + 0.5f)) / 2.0f;
        /* 四舍五入可能往上跨一档，跨了之后放不下就退半档 */
        while (start_zoom > 1.0f &&
               ((float)SCREEN_WIDTH * start_zoom > (float)monitor_w * 0.95f ||
                (float)SCREEN_HEIGHT * start_zoom > (float)monitor_h * 0.90f)) {
            start_zoom -= 0.5f;
        }
        if (start_zoom > 1.0f) {
            SetWindowSize((int)(SCREEN_WIDTH * start_zoom + 0.5f),
                          (int)(SCREEN_HEIGHT * start_zoom + 0.5f));
        }
    }
    SetTargetFPS(60);

    noise_map = alloc_noise_map(MAP_WIDTH, MAP_HEIGHT);
    gray_pixels = (unsigned char *)malloc((size_t)MAP_WIDTH * (size_t)MAP_HEIGHT * 4);
    color_pixels = (unsigned char *)malloc((size_t)MAP_WIDTH * (size_t)MAP_HEIGHT * 4);
    if (noise_map == NULL || gray_pixels == NULL || color_pixels == NULL) {
        /* 分配失败就直接收尾退出，不留半截状态 */
        if (noise_map != NULL) {
            free_noise_map(noise_map, MAP_HEIGHT);
        }
        free(gray_pixels);
        free(color_pixels);
        CloseWindow();
        return;
    }

    /* 先用黑色图占位创建纹理，后面 UpdateTexture 换像素。
     * 纹理只创建一次，之后每帧只更新像素 —— 这是实时刷新的关键。 */
    gray_image = GenImageColor(MAP_WIDTH, MAP_HEIGHT, BLACK);
    color_image = GenImageColor(MAP_WIDTH, MAP_HEIGHT, BLACK);
    gray_texture = LoadTextureFromImage(gray_image);
    color_texture = LoadTextureFromImage(color_image);
    UnloadImage(gray_image);
    UnloadImage(color_image);

    /* 最近邻采样：窗口放大后地形保持"一格一个色块"的硬边，不会被插值糊成渐变。 */
    SetTextureFilter(gray_texture, TEXTURE_FILTER_POINT);
    SetTextureFilter(color_texture, TEXTURE_FILTER_POINT);

    while (!WindowShouldClose()) {
        /* 这一帧用户有没有改参数；改了就把 dirty 置 1 */
        int octaves_changed;
        int persistence_changed;
        /* 用"渲染尺寸"而不是"屏幕尺寸"：Windows 开了 DPI 缩放（比如 150%）时
         * raylib 会给内容做 HiDPI 缩放，GetMousePosition() 返回的是渲染坐标，
         * GetRenderWidth/Height 也是——三者必须放在同一套坐标里算，否则点击会偏。 */
        int screen_w = GetRenderWidth();
        int screen_h = GetRenderHeight();
        float zoom;
        Vector2 offset;
        Vector2 raw_mouse;
        Vector2 mouse;      /* 换算成设计坐标的鼠标位置 */
        Camera2D cam;
        char octaves_value[16];
        char persistence_value[16];

        /* ---------- 0) 缩放：窗口多大，512x622 的设计坐标就等比放大多少 ---------- */
        /* 注意这里全部用渲染坐标：zoom/offset/鼠标反算/绘制都由 Camera2D 统一。 */
        zoom = min_f((float)screen_w / (float)SCREEN_WIDTH,
                     (float)screen_h / (float)SCREEN_HEIGHT);
        if (zoom < 0.25f) {
            zoom = 0.25f;   /* 窗口最小化时宽高可能是 0，别除出 NaN */
        }
        offset.x = ((float)screen_w - (float)SCREEN_WIDTH * zoom) * 0.5f;
        offset.y = ((float)screen_h - (float)SCREEN_HEIGHT * zoom) * 0.5f;

        cam.offset = offset;
        cam.target.x = 0.0f;
        cam.target.y = 0.0f;
        cam.rotation = 0.0f;
        cam.zoom = zoom;

        raw_mouse = GetMousePosition();
        mouse.x = (raw_mouse.x - offset.x) / zoom;
        mouse.y = (raw_mouse.y - offset.y) / zoom;

        /* ---------- 1) 处理输入 ---------- */
        /* T 键：在"实配阈值"和"题面字面阈值"之间切换（用来现场演示题面阈值不能照抄）。 */
        if (IsKeyPressed(KEY_T)) {
            terrain_set_threshold_mode(terrain_threshold_mode() == TERRAIN_THRESHOLD_SPEC
                                       ? TERRAIN_THRESHOLD_TUNED
                                       : TERRAIN_THRESHOLD_SPEC);
            dirty = 1;        /* <<< 脏标记位置之三：阈值来源变了 */
        }

        /* G 键：四色图 <-> 灰度图（看灰度图最容易发现方格纹/十字纹，见报告 4.2 节）。
         * 只换视图不动噪声数据，所以只置 view_dirty，不重算 noise_map。 */
        if (IsKeyPressed(KEY_G)) {
            gray_view = !gray_view;
            view_dirty = 1;
        }

        /* 输入阶段只做判定和改值（不画）；绘制统一放到下面的 BeginMode2D 里 */
        octaves_changed = update_slider(1, mouse, &octaves_slider,
                                        (float)OCTAVES_MIN, (float)OCTAVES_MAX, 0.0f,
                                        SLIDER_TRACK_X, OCTAVES_SLIDER_Y);
        if (octaves_changed) {
            /* 滑块是连续的，octaves 要取整；取整后没变就不用重算 */
            int rounded = (int)(octaves_slider + 0.5f);
            if (rounded < OCTAVES_MIN) rounded = OCTAVES_MIN;
            if (rounded > OCTAVES_MAX) rounded = OCTAVES_MAX;
            if (rounded != octaves) {
                octaves = rounded;
                dirty = 1;    /* <<< 脏标记位置之一：octaves 变了 */
            }
        }

        /* persistence 量化到 0.01：状态栏本来就是按 %.2f 显示的，量化后
         * 显示的数和实际算图用的数一致；同时 390px 轨道每走 1px 约 0.0026，
         * 量化后拖动时的全图重算次数少约 4 倍（8 层算一次约 60ms）。 */
        persistence_changed = update_slider(2, mouse, &persistence,
                                            0.0f, 1.0f, 0.01f,
                                            SLIDER_TRACK_X, PERSIST_SLIDER_Y);
        if (persistence_changed) {
            dirty = 1;        /* <<< 脏标记位置之二：persistence 变了 */
        }

        /* 滑块左侧显示的当前值（Octaves 4 / Persistence 0.50）；取更新后的值来格式化 */
        snprintf(octaves_value, sizeof octaves_value, "%d", octaves);
        snprintf(persistence_value, sizeof persistence_value, "%.2f", persistence);

        /* ---------- 2) 只有脏了才重算整张 float** ---------- */
        if (dirty) {
            /* 计时直接用 --bench 量过的那个函数，保证画面上的 ms 和 bench 里的
             * 数字是同一把尺子量的。 */
            last_build_ms = time_one_build(noise_map, octaves, persistence, opt->seed);
            view_dirty = 1;   /* 图变了，当前视图的像素也要重建 */
            dirty = 0;
        }

        /* 只建"当前看的那一种"像素（四色或灰度），另一种不白算 */
        if (view_dirty) {
            if (gray_view) {
                build_gray_pixels((const float *const *)noise_map, gray_pixels,
                                  MAP_WIDTH, MAP_HEIGHT);
                UpdateTexture(gray_texture, gray_pixels);
            } else {
                build_color_pixels((const float *const *)noise_map, color_pixels,
                                   MAP_WIDTH, MAP_HEIGHT);
                UpdateTexture(color_texture, color_pixels);
            }
            view_dirty = 0;
        }

        /* ---------- 3) 画 ---------- */
        BeginDrawing();
        ClearBackground(RAYWHITE);

        /* 整段都画在 512x622 的设计坐标里，由 Camera2D 统一缩放并居中 */
        BeginMode2D(cam);

        DrawText("Procedural Terrain", 10, 6, 22, DARKGRAY);
        DrawText(threshold_label(),
                 SCREEN_WIDTH - 10 - MeasureText(threshold_label(), 16), 12, 16, GRAY);
        DrawText(TextFormat("octaves=%d  persistence=%.2f  seed=%d",
                            octaves, persistence, opt->seed),
                 10, 30, 16, GRAY);
        DrawText(TextFormat("rebuild=%.1f ms", last_build_ms), 10, 47, 16, GRAY);

        /* 滑块也必须画在 Camera2D 里 —— 和点击判定用同一套设计坐标，放大后才点得准。
         * （之前滑块是在输入阶段画的，那时候还没 BeginMode2D，画在未缩放的屏幕坐标上，
         *   窗口一放大，看到的位置和判定位置就对不上了。） */
        draw_slider(1, mouse, "Octaves", octaves_value, octaves_slider,
                    (float)OCTAVES_MIN, (float)OCTAVES_MAX,
                    SLIDER_TRACK_X, OCTAVES_SLIDER_Y);
        draw_slider(2, mouse, "Persistence", persistence_value, persistence,
                    0.0f, 1.0f,
                    SLIDER_TRACK_X, PERSIST_SLIDER_Y);

        if (gray_view) {
            DrawTexture(gray_texture, MAP_ORIGIN_X, MAP_ORIGIN_Y, WHITE);
        } else {
            DrawTexture(color_texture, MAP_ORIGIN_X, MAP_ORIGIN_Y, WHITE);
        }

        /* 画一下画面边框，方便看清楚 512x512 的范围。
         * 提示文字用纯 ASCII：raylib 默认字体只有 ASCII 字形，中文会显示成 '?'。 */
        DrawRectangleLines(MAP_ORIGIN_X, MAP_ORIGIN_Y, MAP_WIDTH, MAP_HEIGHT, DARKGRAY);
        DrawText("G gray  T thresholds  ESC quit",
                 MAP_ORIGIN_X + 6, MAP_ORIGIN_Y + MAP_HEIGHT - 22, 16, WHITE);

        EndMode2D();
        EndDrawing();
    }

    /* 收尾：和分配成对 */
    UnloadTexture(gray_texture);
    UnloadTexture(color_texture);
    free_noise_map(noise_map, MAP_HEIGHT);
    free(gray_pixels);
    free(color_pixels);
    CloseWindow();
}

/* ===================================================================== */
/* 六、main                                                              */
/* ===================================================================== */

int main(int argc, char **argv)
{
    Options opt;
    int parse_rc;
    int dump_result = 0;
    int bench_result = 0;

    set_default_options(&opt);

    /* 先解析命令行。headless 分支在 InitWindow 之前就 return 了，
     * 所以 --dump / --bench 永远不开窗口。 */
    parse_rc = parse_args(argc, argv, &opt);
    if (parse_rc != 0) {
        return 1;   /* 用法错误 / --help，parse_args 里已经打印过说明 */
    }

    /* 阈值来源只在这里设一次，GUI / --dump / --bench 共用（export_image 里也走 terrain_classify）。 */
    terrain_set_threshold_mode(opt.spec_thresholds
                               ? TERRAIN_THRESHOLD_SPEC
                               : TERRAIN_THRESHOLD_TUNED);

    /* 两个开关可以一起给：先 dump 再 bench，一行命令看全。 */
    if (opt.want_dump) {
        dump_result = run_dump(&opt);
    }
    if (opt.want_bench) {
        bench_result = run_bench(&opt);
    }
    if (opt.want_dump || opt.want_bench) {
        return (dump_result != 0 || bench_result != 0) ? 1 : 0;
    }

    run_gui(&opt);
    return 0;
}
