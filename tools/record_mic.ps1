# record_mic.ps1 - 从 ESP32-S3 USB 麦克风录音并自动分析
#
# 用法:
#   powershell -ExecutionPolicy Bypass -File tools\record_mic.ps1 -Seconds 15
#   powershell -ExecutionPolicy Bypass -File tools\record_mic.ps1 -Seconds 15 -Out rec\replay.wav
#
# 会自动:
#   1. 从 ffmpeg 设备列表里找 "usb uac" 麦克风（不写死 GUID）
#   2. 录 N 秒 48k/mono/16bit
#   3. 调 verify_audio.py 判断录到了什么

param(
    [int]$Seconds = 15,
    [string]$Out = "",
    [string]$Ref = "firmware\storage_files\demo_01_48k_mono.wav",
    [switch]$NoAnalyze
)

$ErrorActionPreference = "Stop"

$root = Split-Path $PSScriptRoot -Parent
. "$PSScriptRoot\env.ps1"
Initialize-IdfEnv | Out-Null

$ffmpegDir = "D:\ffmpeg-2026-08-09-git-6bbc22dc09-essentials_build\bin"
if (Test-Path $ffmpegDir) { $env:Path = "$ffmpegDir;$env:Path" }

if (-not (Get-Command ffmpeg -ErrorAction SilentlyContinue)) {
    Write-Host "[record] 找不到 ffmpeg，请先装或改脚本里的 ffmpegDir" -ForegroundColor Red
    exit 1
}

# --- 1. 找设备 ---
# 不要用 "2>&1 | Out-String" 抓 ffmpeg 的 stderr：PS5.1 会把它变成 ErrorRecord
# 再格式化输出，中文字符和行结构都会被破坏。改成 cmd 重定向到文件 + 按 UTF-8 读。
$tmpDir = Join-Path $root "rec"
if (-not (Test-Path $tmpDir)) { New-Item -ItemType Directory -Path $tmpDir -Force | Out-Null }
$devTxt = Join-Path $tmpDir ".dshow_devices.txt"
$ffmpegExe = (Get-Command ffmpeg).Source
cmd /c "`"$ffmpegExe`" -hide_banner -list_devices true -f dshow -i dummy 2> `"$devTxt`"" | Out-Null
$listing = [System.IO.File]::ReadAllLines($devTxt, [System.Text.Encoding]::UTF8)
$devName = $null
$devAlt = $null
for ($i = 0; $i -lt $listing.Count; $i++) {
    if ($listing[$i] -match '"(.+\(usb uac\))"\s*\(audio\)') {
        $devName = $Matches[1]
        if ($i + 1 -lt $listing.Count -and $listing[$i + 1] -match 'Alternative name "(.+)"') {
            $devAlt = $Matches[1]
        }
        break
    }
}

if (-not $devAlt) {
    Write-Host "[record] 没找到 USB 麦克风（usb uac）。请确认:" -ForegroundColor Red
    Write-Host "         - 原生 USB 口已插到电脑（不是只有 CH343 那根线）"
    Write-Host "         - 板子在麦克风模式（绿灯）"
    Write-Host "         - 设备管理器里有 '麦克风 (usb uac)'"
    Write-Host ""
    Write-Host "当前系统里的音频输入设备:"
    $listing | Where-Object { $_ -notmatch 'Alternative name' -and $_ -match '\(audio\)' } |
        ForEach-Object { Write-Host "  $_" }
    exit 1
}

# --- 2. 输出路径 ---
if (-not $Out) {
    $stamp = Get-Date -Format "yyyyMMdd-HHmmss"
    $Out = "rec\rec-$stamp.wav"
}
$outPath = Join-Path $root $Out
$outDir = Split-Path $outPath -Parent
if (-not (Test-Path $outDir)) { New-Item -ItemType Directory -Path $outDir -Force | Out-Null }

Write-Host "[record] 设备: $devName"
Write-Host "[record] 时长: $Seconds s"
Write-Host "[record] 输出: $outPath"
Write-Host ""
Write-Host ">>> 现在开始录音，请在录音期间按 BOOT <<<" -ForegroundColor Yellow
Write-Host ""

$sw = [System.Diagnostics.Stopwatch]::StartNew()
$prevEap = $ErrorActionPreference
$ErrorActionPreference = "Continue"
& ffmpeg -hide_banner -loglevel error -y -f dshow -i "audio=$devAlt" `
    -t $Seconds -ac 1 -ar 48000 -c:a pcm_s16le $outPath 2>&1 | Out-String | Write-Host
$ErrorActionPreference = $prevEap
$sw.Stop()
if (-not (Test-Path $outPath)) {
    Write-Host "[record] 录音失败，没有生成文件" -ForegroundColor Red
    exit 1
}
$size = (Get-Item $outPath).Length
Write-Host ("[record] 完成: {0:N0} 字节, 用时 {1:N1}s" -f $size, $sw.Elapsed.TotalSeconds) -ForegroundColor Green
Write-Host ""

if ($NoAnalyze) { exit 0 }

# --- 3. 分析 ---
$verify = Join-Path $root "tools\verify_audio.py"
$refPath = Join-Path $root $Ref
$logPath = [System.IO.Path]::ChangeExtension($outPath, ".report.txt")
& $global:IDF_PY $verify $outPath --ref $refPath --log $logPath
Write-Host ""
Write-Host "[record] 报告已保存: $logPath" -ForegroundColor DarkGray
