# test_mode.ps1 - 验证"长按 BOOT 3 秒切换模式"
#
# 用法:
#   powershell -ExecutionPolicy Bypass -File tools\test_mode.ps1
#
# 脚本会盯着 USB 设备列表最多 40 秒，一旦发现 PID 变化就立刻报出来。
# 你要做的：看到提示后长按 BOOT 3 秒以上再松手（长按在松手时才生效，然后板子会重启重枚举）。

param([int]$TimeoutSec = 40)

$ErrorActionPreference = "Continue"

function Get-EspDevice {
    $d = @(Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue |
        Where-Object { $_.InstanceId -match 'VID_303A' })
    $mic = $false
    $msc = $false
    foreach ($x in $d) {
        if ($x.InstanceId -match 'PID_8000') { $mic = $true }
        if ($x.InstanceId -match 'PID_8001') { $msc = $true }
    }
    return [pscustomobject]@{ Mic = $mic; Msc = $msc; Count = $d.Count }
}

$before = Get-EspDevice
$beforeName = if ($before.Mic) { "麦克风模式 (PID_8000)" }
              elseif ($before.Msc) { "U盘模式 (PID_8001)" }
              else { "未识别" }

Write-Host ""
Write-Host "===============================================" -ForegroundColor Cyan
Write-Host " 测试: 长按 BOOT 3 秒切换模式" -ForegroundColor Cyan
Write-Host "===============================================" -ForegroundColor Cyan
Write-Host ""
Write-Host "  当前状态: $beforeName" -ForegroundColor Yellow
Write-Host ""
Write-Host "  请长按 BOOT 3 秒以上再松手（按住不放数到 4）" -ForegroundColor Yellow
Write-Host "  注意: 是松手的瞬间才切换，按的过程中灯不变"
Write-Host ""

$sw = [System.Diagnostics.Stopwatch]::StartNew()
$changed = $false
$last = $beforeName

while ($sw.Elapsed.TotalSeconds -lt $TimeoutSec) {
    Start-Sleep -Milliseconds 400
    $now = Get-EspDevice
    $nowName = if ($now.Mic) { "麦克风模式 (PID_8000)" }
               elseif ($now.Msc) { "U盘模式 (PID_8001)" }
               elseif ($now.Count -eq 0) { "(设备暂时消失 - 可能在重启重枚举)" }
               else { "未识别" }

    if ($nowName -ne $last) {
        $t = [int]$sw.Elapsed.TotalSeconds
        Write-Host ("  t+{0,2}s  {1}" -f $t, $nowName) -ForegroundColor Green
        $last = $nowName
        if (($before.Mic -and $now.Msc) -or ($before.Msc -and $now.Mic)) {
            $changed = $true
        }
    }
}
$sw.Stop()

$after = Get-EspDevice
Write-Host ""
if ($changed) {
    if ($after.Msc) {
        Write-Host "结果: 已切到 U 盘模式（PID_8001，灯应为红色）" -ForegroundColor Green
        $vols = @(Get-CimInstance Win32_LogicalDisk -ErrorAction SilentlyContinue |
            Where-Object { $_.DriveType -eq 2 })
        if ($vols.Count -gt 0) {
            foreach ($v in $vols) {
                Write-Host ("  可移动盘: {0}  可用 {1:N0} MB / 共 {2:N0} MB" -f `
                    $v.DeviceID, ($v.FreeSpace / 1MB), ($v.Size / 1MB)) -ForegroundColor Green
                $wavs = @(Get-ChildItem "$($v.DeviceID)\*.wav" -ErrorAction SilentlyContinue)
                if ($wavs.Count -gt 0) {
                    Write-Host "  盘上的 WAV（按时间从新到旧）:"
                    $wavs | Sort-Object LastWriteTime -Descending | ForEach-Object {
                        Write-Host ("    {0}  {1:yyyy-MM-dd HH:mm:ss}  {2:N0} KB" -f `
                            $_.Name, $_.LastWriteTime, ($_.Length / 1KB))
                    }
                } else {
                    Write-Host "  盘上没有 .wav" -ForegroundColor Yellow
                }
            }
        } else {
            Write-Host "  可移动盘还没出现（等几秒再看，或盘符被占用）" -ForegroundColor Yellow
        }
    } else {
        Write-Host "结果: 已切回麦克风模式（PID_8000，灯应为绿色）" -ForegroundColor Green
    }
} else {
    Write-Host "结果: 模式没有变化（还是 $beforeName）" -ForegroundColor Yellow
    Write-Host ""
    Write-Host "可能原因:" 
    Write-Host "  - 按的时间不够长（必须 >=3 秒，建议数到 4）"
    Write-Host "  - 按键接触不良 / 板子上的 BOOT 丝印对应的是别的键"
    Write-Host "  - 看串口日志有没有 '长按 -> 切换模式' 这行："
    Write-Host "      & `$global:IDF_PY tools\read_serial.py COM7 10"
}
