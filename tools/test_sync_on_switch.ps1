# test_sync_on_switch.ps1 - 验证"往 U 盘写完立刻切模式"数据不丢
#
# 背景：固件对 Flash 用 4KB 扇区读改写缓存，数据先落内存，Flush 之前掉电/
#       重启就丢。mode_mgr_restart() 已加入 storage_raw_sync()，本脚本做端到端
#       验证：写 256 KB 随机数据 -> 立刻切模式 -> 切回 -> 读回比 MD5。
#
# 为什么是分阶段的：
#   原来是一口气跑完的交互脚本，后台运行时用户看不到提示，而且
#   Wait-Drive -Present $false 成功时返回 $null，被 `-not (...)` 判成失败
#   （U 盘明明已经切走却报"长按没生效"）。改成三个可重入阶段，谁跑都能
#   在任意时刻插进来，每步输出都很短。
#
# 用法：
#   # 看当前是什么模式
#   powershell -ExecutionPolicy Bypass -File tools\test_sync_on_switch.ps1 -Phase status
#   # 阶段 1：写文件（要求此刻在 U 盘模式）
#   powershell -ExecutionPolicy Bypass -File tools\test_sync_on_switch.ps1 -Phase write
#   # 手动长按 BOOT 切到麦克风模式，再切回 U 盘模式
#   # 阶段 2：读回比对
#   powershell -ExecutionPolicy Bypass -File tools\test_sync_on_switch.ps1 -Phase verify
#
# 退出码：0 = 通过 / 1 = 失败 / 3 = 当前模式不对（先去长按切一下）

param(
    [ValidateSet('status', 'write', 'verify', 'all')]
    [string]$Phase = 'all',
    [int]$SizeKB = 256,
    [int]$WaitSec = 120
)

$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot -Parent
$stateFile = Join-Path $root "rec\sync_state.json"

function Find-EspDrive {
    # 优先按型号精确匹配，避免误碰别的 U 盘
    $disks = Get-CimInstance Win32_DiskDrive -ErrorAction SilentlyContinue |
        Where-Object { $_.InterfaceType -eq 'USB' -and $_.Model -match 'Audio Disk' }
    foreach ($p in $disks) {
        $letters = Get-CimAssociatedInstance -InputObject $p -ResultClassName Win32_DiskPartition -ErrorAction SilentlyContinue |
            ForEach-Object { Get-CimAssociatedInstance -InputObject $_ -ResultClassName Win32_LogicalDisk }
        foreach ($l in $letters) {
            if ($l.DeviceID) { return $l.DeviceID }
        }
    }
    return $null
}

function Show-Mode {
    $d = Find-EspDrive
    if ($d) { return "U 盘模式（$d）" }
    $pnp = Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue |
        Where-Object { $_.InstanceId -match 'VID_303A&PID_8001' }
    if ($pnp) { return "U 盘模式（设备在，但盘符还没挂上）" }
    return "麦克风模式"
}

function Wait-Drive([bool]$Present, [int]$TimeoutSec) {
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    while ($sw.Elapsed.TotalSeconds -lt $TimeoutSec) {
        $d = Find-EspDrive
        if ($Present -and $d) { return $d }
        if (-not $Present -and -not $d) { return $null }
        Start-Sleep -Milliseconds 300
    }
    if ($Present) { return (Find-EspDrive) }
    return (Find-EspDrive)   # 超时：盘还在就返回盘符，由调用方判断
}

function New-Payload([int]$kb) {
    $buf = New-Object byte[] ($kb * 1024)
    $rng = [System.Random]::new(20261207)
    $rng.NextBytes($buf)
    return $buf
}

function Get-Md5([byte[]]$bytes) {
    $md5 = [System.Security.Cryptography.MD5]::Create()
    try { return (($md5.ComputeHash($bytes) | ForEach-Object { $_.ToString('x2') }) -join '') }
    finally { $md5.Dispose() }
}

# ---------------- status ----------------
if ($Phase -eq 'status') {
    Write-Host ("当前: " + (Show-Mode))
    if (Test-Path $stateFile) {
        $st = Get-Content $stateFile -Raw -Encoding UTF8 | ConvertFrom-Json
        Write-Host ("待校验文件: {0}{1}\{2}  {3} 字节" -f $st.drive, '', $st.name, $st.size)
        Write-Host ("源 MD5: {0}" -f $st.md5)
    } else {
        Write-Host "无待校验文件"
    }
    exit 0
}

# ---------------- write ----------------
if ($Phase -eq 'write' -or $Phase -eq 'all') {
    $drive = Find-EspDrive
    if (-not $drive) {
        Write-Host "现在不是 U 盘模式，先长按 BOOT 3 秒切过去（灯变红），再重跑 -Phase write" -ForegroundColor Yellow
        exit 3
    }

    $free = (Get-CimInstance Win32_LogicalDisk -Filter "DeviceID='$drive'").FreeSpace
    Write-Host ("[write] 盘符 {0}，可用 {1} MB" -f $drive, [math]::Round($free / 1MB, 1))
    if ($free -lt ($SizeKB * 1KB * 3)) {
        Write-Host "[write] 空间不够，至少需要 $([math]::Round($SizeKB*3/1024,1)) MB" -ForegroundColor Red
        exit 1
    }

    $payload = New-Payload $SizeKB
    $name = "synctest.bin"
    $target = Join-Path $drive $name

    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    [System.IO.File]::WriteAllBytes($target, $payload)
    # 关键：把 Windows 自己的写缓存也刷下去，否则我们测的是主机缓存而不是板的缓存
    $fs = [System.IO.File]::Open($target, 'Open', 'ReadWrite')
    try { $fs.Flush($true) } finally { $fs.Dispose() }
    $sw.Stop()

    $srcMd5 = Get-Md5 $payload
    $state = [pscustomobject]@{
        drive    = $drive
        name     = $name
        size     = $payload.Length
        md5      = $srcMd5
        writeMs  = [int]$sw.Elapsed.TotalMilliseconds
        stamp    = (Get-Date).ToString('s')
    }
    $state | ConvertTo-Json | Set-Content -Path $stateFile -Encoding UTF8

    Write-Host ("[write] 完成 {0} 字节，用时 {1} ms（{2:N0} KB/s）" -f `
        $payload.Length, $sw.Elapsed.TotalMilliseconds, ($payload.Length / 1KB / ($sw.Elapsed.TotalMilliseconds / 1000))) -ForegroundColor Green
    Write-Host ("[write] 源 MD5 = {0}" -f $srcMd5) -ForegroundColor Green
    Write-Host ""
    Write-Host ">>> 现在立刻长按 BOOT 3 秒切到麦克风模式（灯变绿），再长按切回 U 盘模式" -ForegroundColor Yellow

    if ($Phase -eq 'write') { exit 0 }
}

# ---------------- verify ----------------
if ($Phase -eq 'verify' -or $Phase -eq 'all') {
    if (-not (Test-Path $stateFile)) {
        Write-Host "[verify] 没有 state 文件，先跑 -Phase write" -ForegroundColor Red
        exit 1
    }
    $st = Get-Content $stateFile -Raw -Encoding UTF8 | ConvertFrom-Json

    $drive = Find-EspDrive
    if (-not $drive) {
        Write-Host "现在不是 U 盘模式，先长按切回来（灯变红），再重跑 -Phase verify" -ForegroundColor Yellow
        exit 3
    }

    $target = Join-Path $drive $st.name
    Write-Host ("[verify] 盘符 {0}，读取 {1}" -f $drive, $target)

    # Windows 刚挂载时可能短暂不可读，重试
    $read = $null
    for ($i = 0; $i -lt 12; $i++) {
        try { $read = [System.IO.File]::ReadAllBytes($target); break }
        catch { Start-Sleep -Milliseconds 400 }
    }

    Write-Host ""
    Write-Host "================ 结果 ================" -ForegroundColor Cyan
    if (-not $read) {
        Write-Host "读取失败：文件不存在或无法访问" -ForegroundColor Red
        Write-Host "  说明切模式时数据还在缓存里、没落到 Flash，目录项丢了。" -ForegroundColor Red
        exit 1
    }

    $gotMd5 = Get-Md5 $read
    Write-Host ("文件大小 : {0:N0} 字节（期望 {1:N0}）" -f $read.Length, $st.size)
    Write-Host ("源 MD5   : {0}" -f $st.md5)
    Write-Host ("读回 MD5 : {0}" -f $gotMd5)
    Write-Host ""

    $ok = ($read.Length -eq $st.size) -and ($gotMd5 -eq $st.md5)
    if ($ok) {
        Write-Host "PASS  数据完整，切模式前的缓存已正确写回" -ForegroundColor Green
    } else {
        Write-Host "FAIL  数据不一致 —— 缓存没有写回 Flash" -ForegroundColor Red
        if ($read.Length -ne $st.size) {
            Write-Host ("  长度差 {0} 字节" -f ($st.size - $read.Length)) -ForegroundColor Red
        }
        # 找到第一个不同字节，用来判断是"文件尾被截断"还是"中间某段写坏"
        $ref = New-Payload ([int]($st.size / 1024))
        $n = [Math]::Min($read.Length, $st.size)
        for ($i = 0; $i -lt $n; $i++) {
            if ($read[$i] -ne $ref[$i]) {
                Write-Host ("  首个差异字节: 偏移 {0:N0}（{1:N1}%），期望 0x{2:x2} 实际 0x{3:x2}" -f `
                    $i, (100.0 * $i / $st.size), $ref[$i], $read[$i]) -ForegroundColor Red
                break
            }
        }
    }

    if ($ok) {
        try { Remove-Item $target -Force -ErrorAction SilentlyContinue } catch { }
        Remove-Item $stateFile -Force -ErrorAction SilentlyContinue
        Write-Host "（已删除测试文件与 state）" -ForegroundColor DarkGray
        exit 0
    }
    exit 1
}
