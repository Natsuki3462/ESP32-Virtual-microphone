# build.ps1 - 编译固件
# 用法: powershell -ExecutionPolicy Bypass -File tools\build.ps1
. "$PSScriptRoot\env.ps1"

$rc = Invoke-IdfPy build
if ($rc -ne 0) {
    Write-Host "[build] 失败 (rc=$rc)" -ForegroundColor Red
    exit $rc
}
Write-Host "[build] 成功" -ForegroundColor Green
Get-ChildItem "$global:PROJECT_DIR\build\*.bin" -ErrorAction SilentlyContinue |
    Select-Object Name, @{n = 'Size'; e = { "{0:N0} KB" -f ($_.Length / 1KB) } } | Format-Table
