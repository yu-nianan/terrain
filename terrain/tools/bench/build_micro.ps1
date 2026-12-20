<#
 * build_micro.ps1 —— 构建并运行 bench_micro.c（perlin2D 内部开销拆解）
 * 用法（在 terrain\tools\bench\ 下）：
 *   powershell -NoProfile -ExecutionPolicy Bypass -File .\build_micro.ps1
#>
$ErrorActionPreference = 'Stop'
$gcc    = 'C:\mingw64\bin\gcc.exe'
$here   = Split-Path -Parent $MyInvocation.MyCommand.Path
$outDir = Join-Path $here 'out'
New-Item -ItemType Directory -Force -Path $outDir | Out-Null

foreach ($opt in @('O0', 'O2', 'O3')) {
    $exe  = Join-Path $outDir "bench_micro_$opt.exe"
    $flag = "-O$($opt.Substring(1))"
    Write-Host ">> $gcc -std=c99 -Wall -Wextra $flag bench_micro.c -o out\bench_micro_$opt.exe"
    & $gcc '-std=c99' '-Wall' '-Wextra' $flag '-finline-functions' (Join-Path $here 'bench_micro.c') '-o' $exe
    if ($LASTEXITCODE -ne 0) { throw "gcc 编译失败：$flag" }
    Push-Location $here
    try { & $exe *> (Join-Path $outDir "micro_$opt.log") } finally { Pop-Location }
}
Write-Host ''
Write-Host '完成：out\micro_O0.log / micro_O2.log / micro_O3.log'
