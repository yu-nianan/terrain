<#
 * build_matrix.ps1 —— 附加实验：不同"构建方式"对 512x512 整图重算耗时的影响
 *
 * 目的（Lead 追问"是不是编译成 debug 版了"）：
 *   同一份 src/perlin.c，只改编译开关，看 512x512x六层 的耗时怎么变，
 *   把"慢"归因到具体开关上，而不是凭猜测。
 *
 * 跑 5 份构建 × 3 轮：
 *   A  -O0                                  对照基线（未开优化）
 *   B  -O2                                  真实工程 build.ps1 用的档位
 *   C  -O2 -march=native                    开 CPU 原生指令集（AVX2/FMA）
 *   D  -O2 -flto                            跨文件内联（消掉跨 TU 调用开销）
 *   E  -O3
 *
 * 用法（在 terrain\tools\bench\ 下）：
 *   powershell -NoProfile -ExecutionPolicy Bypass -File .\build_matrix.ps1 [-Rounds 3]
#>
param([int]$Rounds = 3)

$ErrorActionPreference = 'Stop'
$gcc    = 'C:\mingw64\bin\gcc.exe'
$here   = Split-Path -Parent $MyInvocation.MyCommand.Path
$srcDir = (Resolve-Path (Join-Path $here '..\..\src')).Path
$outDir = Join-Path $here 'out'
New-Item -ItemType Directory -Force -Path $outDir | Out-Null

# 名称 -> 额外开关
$builds = [ordered]@{
    'A_O0'          = @('-O0')
    'B_O2'          = @('-O2')
    'C_O2_native'   = @('-O2', '-march=native')
    'D_O2_lto'      = @('-O2', '-flto')
    'E_O3'          = @('-O3')
}

$files = @((Join-Path $here 'bench.c'),
           (Join-Path $srcDir 'perlin.c'))

foreach ($name in $builds.Keys) {
    $flags = $builds[$name]
    $exe   = Join-Path $outDir "benchmx_$name.exe"
    $cmd   = @($gcc, '-std=c99', '-Wall', '-Wextra') + $flags + $files + @('-I', $srcDir, '-o', $exe)
    Write-Host ''
    Write-Host ('>> ' + ($cmd -join ' '))
    & $gcc '-std=c99' '-Wall' '-Wextra' @flags @files '-I' $srcDir '-o' $exe
    if ($LASTEXITCODE -ne 0) { throw "gcc 编译失败：$name" }

    for ($k = 1; $k -le $Rounds; $k++) {
        $log = Join-Path $outDir "mx_${name}_r$k.log"
        Write-Host ("   运行第 $k 轮 -> " + (Split-Path $log -Leaf))
        Push-Location $here
        try { & $exe --all *> $log } finally { Pop-Location }
    }
}
Write-Host ''
Write-Host "完成：$outDir\mx_*_r*.log"
