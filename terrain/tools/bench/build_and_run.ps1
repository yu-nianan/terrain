<#
 * build_and_run.ps1 —— 阶段D 性能实测：构建 + 跑全部实验，原样留档
 *
 * 用法（在 terrain\tools\bench\ 下；本机执行策略限制，必须带 -ExecutionPolicy Bypass）：
 *   powershell -NoProfile -ExecutionPolicy Bypass -File .\build_and_run.ps1 [-Rounds 3]
 *
 * 产物：
 *   out\bench_O0.exe / bench_O2.exe / bench_O3.exe
 *   out\run_<O>_r<k>.log   第 k 轮的真实输出（原样，不润色）
 *
 * 自动探测 ..\..\src\perlin.h + perlin.c：
 *   存在   -> 编译真实实现（gcc ... bench.c ..\..\src\perlin.c -I ..\..\src）
 *   不存在 -> 回落到 stub_perlin.*（只验证 bench 逻辑，数字不能进正式表格）
#>
param([int]$Rounds = 3, [string]$Tag = '')

$ErrorActionPreference = 'Stop'

$gcc    = 'C:\mingw64\bin\gcc.exe'
$here   = Split-Path -Parent $MyInvocation.MyCommand.Path
$srcDir = Join-Path $here '..\..\src'
$hdr    = Join-Path $srcDir 'perlin.h'
$impl   = Join-Path $srcDir 'perlin.c'
$outDir = Join-Path $here 'out'

New-Item -ItemType Directory -Force -Path $outDir | Out-Null

if ((Test-Path $hdr) -and (Test-Path $impl)) {
    $incArgs  = @('-I', (Resolve-Path $srcDir).Path)
    $srcFiles = @((Resolve-Path $impl).Path)
    $mode     = 'REAL  src/perlin.c'
} else {
    $incArgs  = @('-I', $here)
    $srcFiles = @((Join-Path $here 'stub_perlin.c'))
    $mode     = 'STUB  tools/bench/stub_perlin.c (src/ 尚未就位)'
}
Write-Host "== bench 模式: $mode"
$mode | Set-Content -Path (Join-Path $outDir 'mode.txt') -Encoding UTF8

foreach ($opt in @('O0', 'O2', 'O3')) {
    $exe = Join-Path $outDir "bench_$opt.exe"
    $flag = "-O$($opt.Substring(1))"
    # -finline-functions：-O0 下也开内联，让三个档位的差异只来自"优化程度"，不来自"有没有内联"。故意不加 -march=native（见 BENCH.md 第 6 节）
    $extra = @('-finline-functions')
    $cmd = @($gcc, '-std=c99', '-Wall', '-Wextra', $flag) + $extra +
           @((Join-Path $here 'bench.c')) + $srcFiles + $incArgs + @('-o', $exe)
    Write-Host ''
    Write-Host ('>> ' + ($cmd -join ' '))

    & $gcc '-std=c99' '-Wall' '-Wextra' $flag @extra (Join-Path $here 'bench.c') @srcFiles @incArgs '-o' $exe
    if ($LASTEXITCODE -ne 0) { throw "gcc 编译失败：$flag" }

    for ($k = 1; $k -le $Rounds; $k++) {
        $roundTag = if ($Tag) { "${Tag}_r$k" } else { "r$k" }
        $log = Join-Path $outDir "run_${opt}_$roundTag.log"
        Write-Host ("   运行第 $k 轮 -> " + (Split-Path $log -Leaf))
        Push-Location $here
        try {
            & $exe --all *> $log
        } finally {
            Pop-Location
        }
    }
}

Write-Host ''
Write-Host ("完成。日志目录：$outDir")
