# flash.ps1 - 烧录固件（可选同时打开串口监视器）
# 用法:
#   powershell -ExecutionPolicy Bypass -File tools\flash.ps1 -Port COM5
#   powershell -ExecutionPolicy Bypass -File tools\flash.ps1 -Port COM5 -Monitor
param(
    [string]$Port = "",
    [switch]$Monitor,
    [int]$Baud = 115200
)
. "$PSScriptRoot\env.ps1"

$idfArgs = @("flash")
if ($Port) { $idfArgs += @("-p", $Port) }
if ($Baud) { $idfArgs += @("-b", "$Baud") }

$rc = Invoke-IdfPy @idfArgs
if ($rc -ne 0) { Write-Host "[flash] 失败 (rc=$rc)" -ForegroundColor Red; exit $rc }

if ($Monitor) {
    $m = @("monitor")
    if ($Port) { $m += @("-p", $Port) }
    Invoke-IdfPy @m | Out-Null
}
Write-Host "[flash] 完成" -ForegroundColor Green
