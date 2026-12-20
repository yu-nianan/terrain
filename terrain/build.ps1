# build.ps1 -- terrain 工程的唯一构建入口（只用 gcc 两条命令，不依赖 cmake / make）
#
# 用法（可以在任意目录下调用）：
#   powershell -ExecutionPolicy Bypass -File .\build.ps1          编译 -> build\terrain.exe
#   powershell -ExecutionPolicy Bypass -File .\build.ps1 -Run     编译并跑一次 --dump + --bench
#   powershell -ExecutionPolicy Bypass -File .\build.ps1 -Clean   只删 build 目录
#
# 为什么不做 -mwindows（GUI 子系统）而用控制台子系统：
#   -mwindows 会让程序完全没有控制台，--dump / --bench 的 printf 就看不见了。
#   本机要求 headless 自检能直接把结果打在屏幕上，所以控制台优先。
#   代价：双击 exe 时会同时弹一个黑色控制台窗口；作业演示可以接受。
#   如果以后想要干净的 GUI，另外加一个 -mwindows 的构建目标即可，源码不用改。
#
# 为什么需要先编译 src/raylib_compat.c：
#   vendor 里的 libraylib.a 是 raylib 6.0 的 UCRT 版本，它引用了 UCRT 的
#   __imp__wassert 和 stat64i32，而本机 MinGW 8.1.0 是 msvcrt 运行时，没有这两个符号，
#   链接会报：
#       undefined reference to `__imp__wassert'
#       undefined reference to `stat64i32'
#   src/raylib_compat.c 补上这两个符号，链接就能过。详见该文件顶部注释和 bugs/BUGS.md。

param(
    [switch]$Run,
    [switch]$Clean,
    [string]$Gcc = "C:\mingw64\bin\gcc.exe"
)

$ErrorActionPreference = "Stop"

# 脚本所在目录 = 工程根目录；每次运行都在根目录下执行，保证相对路径永远正确
$root = $PSScriptRoot
Push-Location $root
try {
    $buildDir = Join-Path $root "build"
    $outDir   = Join-Path $root "out"
    $exe      = Join-Path $buildDir "terrain.exe"
    $compat   = Join-Path $buildDir "raylib_compat.o"

    if ($Clean) {
        if (Test-Path $buildDir) { Remove-Item -Recurse -Force $buildDir }
        Write-Host "[build] 已删除 $buildDir"
        exit 0
    }

    if (-not (Test-Path $Gcc)) {
        Write-Host "[build] 找不到编译器: $Gcc" -ForegroundColor Red
        exit 1
    }
    if (-not (Test-Path $buildDir)) { New-Item -ItemType Directory -Path $buildDir | Out-Null }

    # 编译 + 链接。参数写成数组，避免 PowerShell 把 -Wall / -lraylib 之类当成自己的参数。
    $linkArgs = @(
        "-std=c99",
        "-O2",
        "-Wall", "-Wextra",
        "-Isrc",
        "-Ivendor/raylib/include",
        "src/main.c", "src/perlin.c", "src/terrain.c",
        "build/raylib_compat.o",
        "-Lvendor/raylib/lib",
        "-lraylib",
        "-lopengl32", "-lgdi32", "-lwinmm",
        "-o", "build/terrain.exe"
    )

    Write-Host "[build] 1/2 编译链接补丁 src/raylib_compat.c"
    & $Gcc -std=c99 -O2 -Wall -Wextra -c src/raylib_compat.c -o build/raylib_compat.o
    if ($LASTEXITCODE -ne 0) {
        Write-Host "[build] src/raylib_compat.c 编译失败" -ForegroundColor Red
        exit $LASTEXITCODE
    }

    Write-Host "[build] 2/2 编译 terrain"
    Write-Host "[build] $Gcc $($linkArgs -join ' ')"
    & $Gcc @linkArgs
    if ($LASTEXITCODE -ne 0) {
        Write-Host "[build] 编译失败（exit $LASTEXITCODE）" -ForegroundColor Red
        exit $LASTEXITCODE
    }
    Write-Host "[build] 成功: $exe" -ForegroundColor Green

    if ($Run) {
        if (-not (Test-Path $outDir)) { New-Item -ItemType Directory -Path $outDir | Out-Null }
        & $exe --dump $outDir
        if ($LASTEXITCODE -ne 0) { Write-Host "[build] --dump 失败" -ForegroundColor Red; exit $LASTEXITCODE }
        & $exe --bench
        if ($LASTEXITCODE -ne 0) { Write-Host "[build] --bench 失败" -ForegroundColor Red; exit $LASTEXITCODE }
    }
}
finally {
    Pop-Location
}
