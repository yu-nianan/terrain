<#
 * run_all.ps1 —— 一键复现阶段D 全部测量
 *   用法（在 terrain\tools\bench\ 下）：
 *     powershell -NoProfile -ExecutionPolicy Bypass -File .\run_all.ps1 -Rounds 3
#>
param([int]$Rounds = 3)

$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
Push-Location $here
try {
    powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $here 'build_and_run.ps1')  -Rounds $Rounds
    powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $here 'build_gui_path.ps1') -Rounds $Rounds
} finally {
    Pop-Location
}
