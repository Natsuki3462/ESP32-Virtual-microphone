# check_usb.ps1 - 检查板子当前以什么身份连着电脑
#
# 用法:
#   powershell -ExecutionPolicy Bypass -File tools\check_usb.ps1
#
# 依据 VID/PID 判断模式（见 firmware/main/usb_app.c）:
#   VID_303A&PID_8000 -> 麦克风模式（UAC）
#   VID_303A&PID_8001 -> U 盘模式（MSC）
#
# 顺便列出存储类磁盘，U 盘模式下会多出一个可移动盘。

$ErrorActionPreference = "Continue"

$VID = "303A"
$PID_MIC = "8000"
$PID_MSC = "8001"

Write-Host "=== ESP32-S3 USB 状态 ===" -ForegroundColor Cyan

$devs = @(Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue |
    Where-Object { $_.InstanceId -match "VID_$VID" })

if ($devs.Count -eq 0) {
    Write-Host "未发现 VID_$VID 设备" -ForegroundColor Red
    Write-Host ""
    Write-Host "排查顺序:"
    Write-Host "  1. 原生 USB 口是否插好（不是只有 CH343 串口那根线）"
    Write-Host "  2. 设备管理器 -> 通用串行总线设备，看有没有未知设备/黄色感叹号"
    Write-Host "  3. 换一根确定能传数据的线（有些线只供电）"
    Write-Host "  4. 换一个 USB 口；避免接在 USB Hub 上"
    exit 1
}

$hasMic = $false
$hasMsc = $false
foreach ($d in $devs) {
    $kind = "?"
    if ($d.InstanceId -match "PID_$PID_MIC") { $kind = "麦克风(UAC)"; $hasMic = $true }
    elseif ($d.InstanceId -match "PID_$PID_MSC") { $kind = "U盘(MSC)"; $hasMsc = $true }
    Write-Host ("  {0,-12} {1,-22} {2}" -f $d.Status, $kind, $d.FriendlyName)
}

Write-Host ""
if ($hasMic -and -not $hasMsc) {
    Write-Host "当前模式: 麦克风模式（绿灯）" -ForegroundColor Green
    # AudioEndpoint 的 InstanceId 是 SWD\MMDEVAPI\...，不带 VID，只能按名字找
    $ep = @(Get-PnpDevice -PresentOnly -Class AudioEndpoint -ErrorAction SilentlyContinue |
        Where-Object { $_.FriendlyName -match 'usb uac' })
    if ($ep.Count -gt 0) {
        Write-Host "音频端点: $($ep[0].FriendlyName)" -ForegroundColor Green
    } else {
        Write-Host "音频端点: 未就绪（可能驱动还在装，等几秒再看）" -ForegroundColor Yellow
    }
} elseif ($hasMsc -and -not $hasMic) {
    Write-Host "当前模式: U 盘模式（红灯）" -ForegroundColor Yellow
    $vols = @(Get-CimInstance Win32_LogicalDisk -ErrorAction SilentlyContinue |
        Where-Object { $_.DriveType -eq 2 })
    if ($vols.Count -eq 0) {
        Write-Host "可移动盘: 未出现（等几秒；或盘符被系统占用）" -ForegroundColor Yellow
    } else {
        foreach ($v in $vols) {
            $free = if ($v.Size) { "{0:N0} MB 可用 / {1:N0} MB" -f (($v.Size - $v.FreeSpace) / 1MB * 0 + $v.FreeSpace / 1MB), ($v.Size / 1MB) } else { "?" }
            Write-Host ("可移动盘: {0}  {1}  {2}" -f $v.DeviceID, $v.VolumeName, $free) -ForegroundColor Green
            $wavs = @(Get-ChildItem "$($v.DeviceID)\*.wav" -ErrorAction SilentlyContinue)
            if ($wavs.Count -gt 0) {
                Write-Host "  盘上的 WAV:"
                $wavs | Sort-Object LastWriteTime -Descending | ForEach-Object {
                    Write-Host ("    {0}  {1:yyyy-MM-dd HH:mm:ss}  {2:N0} KB" -f $_.Name, $_.LastWriteTime, ($_.Length / 1KB))
                }
            }
        }
    }
} else {
    Write-Host "检测到两种模式同时存在，可能有一个是残留的幽灵设备。" -ForegroundColor Yellow
    Write-Host "在设备管理器里卸载不用的那个即可。" -ForegroundColor Yellow
}
