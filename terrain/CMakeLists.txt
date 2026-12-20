# terrain 工程 -> build/terrain.exe
# 在 terrain 目录下： gcc $(...)  这样手敲也行；这里用 CMake 便于在别的机器上构建。
#
# 注意：本机没有装 cmake，日常请用 build.ps1。
# 这个文件是给老师电脑 / 其它装了 cmake+MinGW 的机器用的。
cmake_minimum_required(VERSION 3.16)
project(terrain C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)

# 作业要求 -Wall -Wextra 零警告
add_compile_options(-Wall -Wextra)

# 判定一下能不能用 -g；不强制
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

add_executable(terrain
    src/main.c
    src/perlin.c
    src/terrain.c
    src/raylib_compat.c   # 链接补丁（__imp__wassert / stat64i32），不能少，见 bugs/BUGS.md 第 1 条
)

# 源码里的 #include "perlin.h" / "terrain.h" 都在 src/ 下
target_include_directories(terrain PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/vendor/raylib/include
)

# find_library 优先找 vendor 里的静态库（相对路径，不依赖安装）
find_library(RAYLIB_LIB
    NAMES raylib libraylib.a
    PATHS ${CMAKE_SOURCE_DIR}/vendor/raylib/lib
    NO_DEFAULT_PATH
)

if(RAYLIB_LIB)
    target_link_libraries(terrain
        ${RAYLIB_LIB}
        opengl32
        gdi32
        winmm
    )
else()
    # 没找到 vendor 里的库，就当系统里装过 raylib（比如 MSYS2 的 mingw-w64-x86_64-raylib）
    find_package(raylib 6.0 QUIET)
    if(raylib_FOUND)
        target_link_libraries(terrain raylib)
    else()
        message(FATAL_ERROR "找不到 raylib。请确认 vendor/raylib/lib/libraylib.a 存在，"
                            "或安装 mingw-w64 的 raylib 包。")
    endif()
endif()

# 控制台子系统（不设 -mwindows），原因见 build.ps1 顶部注释：
# headless 的 --dump / --bench 需要控制台输出。
