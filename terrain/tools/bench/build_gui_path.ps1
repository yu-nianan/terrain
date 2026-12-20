<#
 * build_gui_path.ps1 —— 构建并运行 bench_gui_path.c（GUI 真实路径计时）
 *
 * 用法（在 terrain\tools\bench\ 下）：
 *   powershell -NoProfile -ExecutionPolicy Bypass -File .\build_gui_path.ps1 [-Rounds 3]
#
 * 链接：..\..\src\perlin.c  ..\..\src\terrain.c（不依赖 terrain.exe）
#>
param([int]$Rounds = 3)

$ErrorActionPreference = 'Stop'
$gcc     = 'C:\mingw64\bin\gcc.exe'
$here    = Split-Path -Parent $MyInvocation.MyCommand.Path
$srcDir  = (Resolve-Path (Join-Path $here '..\..\src')).Path
$outDir  = Join-Path $here 'out'
New-Item -ItemType Directory -Force -Path $outDir | Out-Null

foreach ($opt in @('O0', 'O2', 'O3')) {
    $exe   = Join-Path $outDir "bench_gui_$opt.exe"
    $flag  = "-O$($opt.Substring(1))"
    $files = @((Join-Path $here 'bench_gui_path.c'),
               (Join-Path $srcDir 'perlin.c'),
               (Join-Path $srcDir 'terrain.c'))
    $extra = @('-finline-functions')
    $cmd   = @($gcc, '-std=c99', '-Wall', '-Wextra', $flag) + $extra + $files + @('-I', $srcDir, '-o', $exe)
    Write-Host ''
    Write-Host ('>> ' + ($cmd -join ' '))

    & $gcc '-std=c99' '-Wall' '-Wextra' $flag @extra @files '-I' $srcDir '-o' $exe
    if ($LASTEXITCODE -ne 0) { throw "gcc 编译失败：$flag" }

    for ($k = 1; $k -le $Rounds; $k++) {
        $log = Join-Path $outDir "gui_${opt}_r$k.log"
        Write-Host ("   运行第 $k 轮 -> " + (Split-Path $log -Leaf))
        Push-Location $here
        try { & $exe *> $log } finally { Pop-Location }
    }
}
Write-Host ''
Write-Host ("完成。日志目录：$outDir")
