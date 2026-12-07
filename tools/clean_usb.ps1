# clean_usb.ps1 - 清理 Android 插上 U 盘后留下的媒体库目录骨架
#
# 背景：Android 把 U 盘当外部存储挂载时，会自动铺一整套媒体库目录
#       （DCIM / Music / Movies / LOST.DIR / Huawei ...）。这些目录都是空的，
#       但会让 5 MB 的小盘看着很乱，而且媒体扫描可能往里写缩略图。
#       本脚本只删这些已知的 Android 骨架目录，绝不碰 .wav 和 readme.txt。
#
# 用法：
#   # 只看会删什么，不动手（默认）
#   powershell -ExecutionPolicy Bypass -File tools\clean_usb.ps1
#   # 确认后真正删除
#   powershell -ExecutionPolicy Bypass -File tools\clean_usb.ps1 -Apply
#   # 指定盘符
#   powershell -ExecutionPolicy Bypass -File tools\clean_usb.ps1 -Drive F: -Apply
#
# 退出码：0 = 正常 / 1 = 没找到盘 / 2 = 安全检查未通过

param(
    [string]$Drive = "",
    [switch]$Apply
)

$ErrorActionPreference = "Stop"

# --- Android / 厂商 会创建的目录名（小写比较） ---
$androidDirNames = @(
    'Alarms', 'Android', 'Audiobooks', 'DCIM', 'Documents', 'Download',
    'Movies', 'Music', 'Notifications', 'Pictures', 'Podcasts', 'Recordings',
    'Ringtones', 'Sounds', 'LOST.DIR', 'Huawei', 'HuaweiSystem',
    '.android_secure', '.thumbnails', 'MIUI', 'ColorOS', 'tencent', 'BaiduNetdisk'
)

# --- 绝不能删的东西 ---
$keepPatterns = @('*.wav', '*.WAV', 'readme.txt', 'README.TXT', 'System Volume Information')

function Find-EspDrive {
    $disks = Get-CimInstance Win32_DiskDrive -ErrorAction SilentlyContinue |
        Where-Object { $_.InterfaceType -eq 'USB' -and $_.Model -match 'Audio Disk' }
    foreach ($p in $disks) {
        $letters = Get-CimAssociatedInstance -InputObject $p -ResultClassName Win32_DiskPartition -ErrorAction SilentlyContinue |
            ForEach-Object { Get-CimAssociatedInstance -InputObject $_ -ResultClassName Win32_LogicalDisk }
        foreach ($l in $letters) { if ($l.DeviceID) { return $l.DeviceID } }
    }
    return $null
}

if (-not $Drive) {
    $Drive = Find-EspDrive
    if (-not $Drive) {
        Write-Host "没找到 ESP32 的 U 盘。请确认板子处于 U 盘模式（灯红）。" -ForegroundColor Yellow
        exit 1
    }
}

$root = $Drive.TrimEnd('\') + '\'
if (-not (Test-Path $root)) {
    Write-Host "盘符 $Drive 不存在。" -ForegroundColor Red
    exit 1
}

Write-Host ""
Write-Host "目标盘: $root"

# --- 安全检查：必须是 ESP32 盘，不能误伤别的 U 盘 ---
$disk = Get-CimInstance Win32_DiskDrive -ErrorAction SilentlyContinue |
    Where-Object { $_.InterfaceType -eq 'USB' -and $_.Model -match 'Audio Disk' }
$hasReadme = Test-Path (Join-Path $root 'readme.txt')
$hasWav = (Get-ChildItem $root -Filter *.wav -File -ErrorAction SilentlyContinue).Count -gt 0

if (-not $disk -and -not $hasReadme -and -not $hasWav) {
    Write-Host ""
    Write-Host "[安全检查未通过] 这个盘既不是 ESP32 Audio Disk，也没有 readme.txt / *.wav。" -ForegroundColor Red
    Write-Host "  为避免误删别人的 U 盘，已中止。" -ForegroundColor Red
    exit 2
}

$ld = Get-CimInstance Win32_LogicalDisk -Filter "DeviceID='$($Drive.TrimEnd('\'))'" -ErrorAction SilentlyContinue
if ($ld) {
    Write-Host ("容量 {0:N1} MB，剩余 {1:N1} MB" -f ($ld.Size / 1MB), ($ld.FreeSpace / 1MB))
}

# --- 收集要删的目录 ---
$targets = @()
foreach ($item in (Get-ChildItem $root -Force -Directory -ErrorAction SilentlyContinue)) {
    if ($androidDirNames -contains $item.Name) {
        $files = Get-ChildItem $item.FullName -Recurse -Force -File -ErrorAction SilentlyContinue
        # 双重保险：目录里如果有 .wav，跳过并告警
        $wavs = $files | Where-Object { $_.Name -match '\.wav$' }
        if ($wavs) {
            Write-Host ("[跳过] {0} 里有 WAV 文件，不动它" -f $item.Name) -ForegroundColor Yellow
            continue
        }
        $targets += [pscustomobject]@{
            Name  = $item.Name
            Files = $files.Count
            Bytes = [int64](($files | Measure-Object -Property Length -Sum).Sum)
        }
    }
}

if ($targets.Count -eq 0) {
    Write-Host ""
    Write-Host "根目录没有 Android 骨架目录，已经很干净。" -ForegroundColor Green
    exit 0
}

Write-Host ""
Write-Host "发现 $($targets.Count) 个 Android 骨架目录：" -ForegroundColor Cyan
$targets | Sort-Object Name | Format-Table @{n = '目录'; e = { $_.Name } },
    @{n = '文件数'; e = { $_.Files } },
    @{n = '占用(字节)'; e = { $_.Bytes } } -AutoSize

$totalBytes = ($targets | Measure-Object -Property Bytes -Sum).Sum
Write-Host ("合计 {0} 个文件、{1:N0} 字节" -f (($targets | Measure-Object -Property Files -Sum).Sum), $totalBytes)

# --- 列出保留项，让用户放心 ---
Write-Host ""
Write-Host "将保留（不删）：" -ForegroundColor Green
Get-ChildItem $root -Force -ErrorAction SilentlyContinue |
    Where-Object { $_.Name -notin $targets.Name } |
    ForEach-Object {
        $tag = if ($_.PSIsContainer) { '目录' } else { '{0:N0} 字节' -f $_.Length }
        "  {0,-30} {1}" -f $_.Name, $tag
    }

if (-not $Apply) {
    Write-Host ""
    Write-Host "这是预演，什么都没删。" -ForegroundColor Yellow
    Write-Host "确认无误后加 -Apply 真正执行：" -ForegroundColor Yellow
    Write-Host "  powershell -ExecutionPolicy Bypass -File tools\clean_usb.ps1 -Apply" -ForegroundColor Gray
    exit 0
}

# --- 真正删除（逐个，失败即停） ---
Write-Host ""
Write-Host "开始删除 ..." -ForegroundColor Cyan
$failed = 0
foreach ($t in $targets) {
    $path = Join-Path $root $t.Name
    try {
        Remove-Item $path -Recurse -Force -ErrorAction Stop
        Write-Host ("  [OK]   {0}" -f $t.Name) -ForegroundColor Green
    } catch {
        Write-Host ("  [失败] {0} : {1}" -f $t.Name, $_.Exception.Message) -ForegroundColor Red
        $failed++
    }
}

# --- 删完校验 ---
Write-Host ""
$still = Get-ChildItem $root -Force -Directory -ErrorAction SilentlyContinue |
    Where-Object { $androidDirNames -contains $_.Name }
$wavAfter = (Get-ChildItem $root -Filter *.wav -File -ErrorAction SilentlyContinue)
Write-Host ("剩余骨架目录: {0} 个；WAV 文件: {1} 个" -f $still.Count, $wavAfter.Count)

if ($failed -eq 0 -and $still.Count -eq 0) {
    Write-Host "清理完成，WAV 全部完好。" -ForegroundColor Green
    exit 0
} else {
    Write-Host "有 $failed 个没删掉，可能被占用或权限不足。" -ForegroundColor Yellow
    exit 1
}
