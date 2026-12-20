# run_checks.ps1 —— 一条命令重跑全部数值自检 + headless 出图 + PNG 转换
#
# 用法（在任意目录都可以）：
#   powershell -ExecutionPolicy Bypass -File terrain\tools\run_checks.ps1
# 或者先 cd 到 terrain\tools 再：
#   .\run_checks.ps1
#
# 做的事（按顺序，任何一步失败都会打印 FAIL 并以非零退出）：
#   1) gcc 编译 out\checks.exe   （checks.c + ..\src\perlin.c + -lm）
#   2) gcc 编译 out\render.exe   （render.c + ..\src\perlin.c + ..\src\terrain.c + -lm）
#   3) 跑 out\checks.exe         （输出逐条 CHECK ... PASS|FAIL，同时存盘 out\checks_run.txt）
#   4) 跑 out\render.exe out      （生成 PGM/PPM 到 out\）
#   5) node ppm2png.js out        （PGM/PPM -> PNG，含 slider_scan.png 拼版）
#
# 退出码：
#   0 = 所有 CHECK PASS 且出图成功
#   1 = 有 CHECK FAIL（数值自检未通过）
#   2 = 编译失败
#   3 = 出图 / PNG 转换失败
#
# 注意：本脚本只读 ..\src，不修改源码。若 src 正被别人改而编译失败，
#       脚本会把 gcc 的错误原样打印出来，请稍后重跑。

$ErrorActionPreference = 'Stop'

$tools = Split-Path -Parent $MyInvocation.MyCommand.Definition
Set-Location -LiteralPath $tools

$GCC  = 'C:\mingw64\bin\gcc.exe'
$NODE = 'C:\Program Files\nodejs\node.exe'
$OUT  = Join-Path $tools 'out'

foreach ($exe in @($GCC, $NODE)) {
    if (-not (Test-Path -LiteralPath $exe)) {
        Write-Host "FATAL: 找不到 $exe" -ForegroundColor Red
        exit 2
    }
}
if (-not (Test-Path -LiteralPath $OUT)) {
    New-Item -ItemType Directory -Path $OUT | Out-Null
}

function Step([string]$name) {
    Write-Host ''
    Write-Host "===== $name =====" -ForegroundColor Cyan
}

# ---------------------------------------------------------------- #
Step '1/6 编译 checks.exe'
$checksExe = Join-Path $OUT 'checks.exe'
& $GCC -std=c99 -O2 -Wall -Wextra -I ..\src checks.c ..\src\perlin.c -o $checksExe -lm
if ($LASTEXITCODE -ne 0) {
    Write-Host 'FAIL: checks.c 编译失败（上面是 gcc 原始输出；若 src 正在被改，稍后重跑）' -ForegroundColor Red
    exit 2
}
Write-Host "OK: $checksExe" -ForegroundColor Green

# ---------------------------------------------------------------- #
Step '2/6 编译 render.exe'
$renderExe = Join-Path $OUT 'render.exe'
& $GCC -std=c99 -O2 -Wall -Wextra -I ..\src render.c ..\src\perlin.c ..\src\terrain.c -o $renderExe -lm
if ($LASTEXITCODE -ne 0) {
    Write-Host 'FAIL: render.c 编译失败（上面是 gcc 原始输出；若 src 正在被改，稍后重跑）' -ForegroundColor Red
    exit 2
}
Write-Host "OK: $renderExe" -ForegroundColor Green

# ---------------------------------------------------------------- #
Step '3/6 运行数值自检 checks.exe'
$checksLog = Join-Path $OUT 'checks_run.txt'
& $checksExe ..\src\perlin.c 2>&1 | Tee-Object -FilePath $checksLog
$checksRc = $LASTEXITCODE

# 汇总：直接从输出里数 PASS/FAIL，避免依赖退出码语义
$lines = Get-Content -LiteralPath $checksLog
$passLines = @($lines | Where-Object { $_ -match '^CHECK\s+\S+\s+PASS' })
$failLines = @($lines | Where-Object { $_ -match '^CHECK\s+\S+\s+FAIL' })

Write-Host ''
Write-Host ("--- CHECK 汇总: PASS={0}  FAIL={1} ---" -f $passLines.Count, $failLines.Count) -ForegroundColor Yellow
foreach ($l in $passLines) { Write-Host $l -ForegroundColor Green }
foreach ($l in $failLines) { Write-Host $l -ForegroundColor Red }

# ---------------------------------------------------------------- #
Step '4/6 阈值扫描探针 probe_thresholds.exe（给报告提供"阈值定多少才达标"的曲线）'
$probeExe = Join-Path $OUT 'probe_thresholds.exe'
$probeLog = Join-Path $OUT 'threshold_scan.txt'
& $GCC -std=c99 -O2 -Wall -Wextra -I ..\src probe_thresholds.c ..\src\perlin.c -o $probeExe -lm
if ($LASTEXITCODE -ne 0) {
    Write-Host 'FAIL: probe_thresholds.c 编译失败' -ForegroundColor Red
    exit 2
}
& $probeExe 2>&1 | Tee-Object -FilePath $probeLog | Out-Null
if ($LASTEXITCODE -ne 0) {
    Write-Host 'FAIL: probe_thresholds.exe 运行失败' -ForegroundColor Red
    exit 3
}
$comboPass = @((Get-Content -LiteralPath $probeLog) | Where-Object { $_ -match 'PASS \*\*\*' })
Write-Host ("OK: 阈值组合扫描完成，四条全过的组合有 {0} 个（详见 out\threshold_scan.txt）" -f $comboPass.Count) -ForegroundColor Green

# --- 4b) 种子稳健性探针：8 个种子 × 当前实配，看会不会被别的种子打穿 ---
Write-Host '     -> 4b) 种子稳健性扫描 probe_seed_scan.exe（8 个种子，看验收是不是靠运气）'
$seedExe = Join-Path $OUT 'probe_seed_scan.exe'
$seedLog = Join-Path $OUT 'seed_scan.txt'
& $GCC -std=c99 -O2 -Wall -Wextra -I ..\src probe_seed_scan.c ..\src\perlin.c -o $seedExe -lm
if ($LASTEXITCODE -ne 0) {
    Write-Host 'FAIL: probe_seed_scan.c 编译失败' -ForegroundColor Red
    exit 2
}
& $seedExe 2>&1 | Tee-Object -FilePath $seedLog | Out-Null
$seedFail = @((Get-Content -LiteralPath $seedLog) | Where-Object { $_ -match 'FAIL\s*$' })
Write-Host ("OK: 种子扫描完成，当前实配 8 个种子里有 {0} 个不达标（详见 out\seed_scan.txt）" -f $seedFail.Count) -ForegroundColor $(if ($seedFail.Count -eq 0) { 'Green' } else { 'Yellow' })

# --- 4c) grad 方向诊断（诊断用，不判定）：确认 grad 实际产生几个方向 ---
Write-Host '     -> 4c) grad 方向诊断 probe_grad.exe / probe_grad2.exe（确认方向数与值域影响）'
$gradExe = Join-Path $OUT 'probe_grad.exe'
$grad2Exe = Join-Path $OUT 'probe_grad2.exe'
& $GCC -std=c99 -O2 -Wall -Wextra -I ..\src probe_grad.c ..\src\perlin.c -o $gradExe -lm
if ($LASTEXITCODE -ne 0) {
    Write-Host 'FAIL: probe_grad.c 编译失败' -ForegroundColor Red
    exit 2
}
& $GCC -std=c99 -O2 -Wall -Wextra -I ..\src probe_grad2.c ..\src\perlin.c -o $grad2Exe -lm
if ($LASTEXITCODE -ne 0) {
    Write-Host 'FAIL: probe_grad2.c 编译失败' -ForegroundColor Red
    exit 2
}
& $gradExe  2>&1 | Out-File -FilePath (Join-Path $OUT 'grad_dirs.txt')   -Encoding UTF8
& $grad2Exe 2>&1 | Out-File -FilePath (Join-Path $OUT 'grad_impact.txt') -Encoding UTF8
$dirCount = @((Get-Content -LiteralPath (Join-Path $OUT 'grad_dirs.txt')) | Where-Object { $_ -match '唯一梯度向量个数' })
Write-Host ("OK: grad 方向诊断完成 -> {0}（详见 out\grad_dirs.txt / out\grad_impact.txt）" -f ($dirCount -join ' ')) -ForegroundColor Yellow

# ---------------------------------------------------------------- #
Step '5/6 headless 出图 render.exe'
& $renderExe $OUT
if ($LASTEXITCODE -ne 0) {
    Write-Host 'FAIL: render.exe 出图失败' -ForegroundColor Red
    exit 3
}

# ---------------------------------------------------------------- #
Step '6/6 PGM/PPM -> PNG'
& $NODE (Join-Path $tools 'ppm2png.js') $OUT
if ($LASTEXITCODE -ne 0) {
    Write-Host 'FAIL: ppm2png.js 转换失败' -ForegroundColor Red
    exit 3
}

# ---------------------------------------------------------------- #
Write-Host ''
Write-Host '===== 产出文件 =====' -ForegroundColor Cyan
Get-ChildItem -LiteralPath $OUT -File |
    Where-Object { $_.Extension -in '.png', '.pgm', '.ppm', '.txt' } |
    Sort-Object Name |
    ForEach-Object { Write-Host ("  {0,-24} {1,9} bytes" -f $_.Name, $_.Length) }

Write-Host ''
if ($checksRc -ne 0) {
    Write-Host ("结果: 有 CHECK 未通过（FAIL={0}），详见 out\checks_run.txt 与 RENDER_REPORT.md" -f $failLines.Count) -ForegroundColor Red
    exit 1
}
Write-Host '结果: 全部 CHECK PASS，出图完成' -ForegroundColor Green
exit 0

