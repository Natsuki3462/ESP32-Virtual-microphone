# test_replay.ps1 - 验证"播放中再短按 -> 从头重播"
#
# 用法:
#   powershell -ExecutionPolicy Bypass -File tools\test_replay.ps1
#
# 脚本会倒计时 3 秒后开始录音 20 秒，随后自动分析并打印播放位置轨迹。
# 你要做的只有一件事：
#   ★ 录音开始后，立刻短按一次 BOOT；大约 1 秒后再短按一次。
#     （第二次必须落在第一次的 3 秒播放期内，这样才会触发"从头重播"）

param(
    [int]$Seconds = 20,
    [string]$Ref = "firmware\storage_files\demo_01_48k_mono.wav"
)

$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot -Parent
. "$PSScriptRoot\env.ps1"
Initialize-IdfEnv | Out-Null

$ffmpegDir = "D:\ffmpeg-2026-08-09-git-6bbc22dc09-essentials_build\bin"
if (Test-Path $ffmpegDir) { $env:Path = "$ffmpegDir;$env:Path" }

# --- 找设备（不用 2>&1 抓 stderr，PS5.1 会破坏中文与行结构）---
$tmp = Join-Path $root "rec"
if (-not (Test-Path $tmp)) { New-Item -ItemType Directory -Path $tmp -Force | Out-Null }
$devTxt = Join-Path $tmp ".dshow.txt"
$ffmpegExe = (Get-Command ffmpeg).Source
cmd /c "`"$ffmpegExe`" -hide_banner -list_devices true -f dshow -i dummy 2> `"$devTxt`"" | Out-Null
$lines = [System.IO.File]::ReadAllLines($devTxt, [System.Text.Encoding]::UTF8)

$devAlt = $null
for ($i = 0; $i -lt $lines.Count; $i++) {
    if ($lines[$i] -match '"(.+\(usb uac\))"\s*\(audio\)') {
        if ($i + 1 -lt $lines.Count -and $lines[$i + 1] -match 'Alternative name "(.+)"') {
            $devAlt = $Matches[1]
        }
        break
    }
}
if (-not $devAlt) {
    Write-Host "[test] 没找到 '麦克风 (usb uac)'。先跑 tools\check_usb.ps1 确认板子在麦克风模式。" -ForegroundColor Red
    exit 1
}

$out = Join-Path $root "rec\replay.wav"
$log = Join-Path $root "rec\replay.report.txt"

Write-Host ""
Write-Host "===============================================" -ForegroundColor Cyan
Write-Host " 测试: 播放中再短按 -> 从头重播" -ForegroundColor Cyan
Write-Host "===============================================" -ForegroundColor Cyan
Write-Host ""
Write-Host "  录音开始后请做两件事:" -ForegroundColor Yellow
Write-Host "    1. 短按一次 BOOT      （开始播放）"
Write-Host "    2. 约 1 秒后再短按一次（此时应在播放中 -> 触发重播）"
Write-Host ""
Write-Host "  提示: 短按 = 按住不到 0.6 秒就松开；长按 3 秒是切模式，别按太久"
Write-Host ""

for ($i = 3; $i -ge 1; $i--) {
    Write-Host "  $i..." -ForegroundColor Yellow
    Start-Sleep -Seconds 1
}
Write-Host ""
Write-Host ">>> 开始录音，现在按键！ <<<" -ForegroundColor Green
Write-Host ""

$prevEap = $ErrorActionPreference
$ErrorActionPreference = "Continue"
& ffmpeg -hide_banner -loglevel error -y -f dshow -i "audio=$devAlt" `
    -t $Seconds -ac 1 -ar 48000 -c:a pcm_s16le $out 2>&1 | Out-Null
$ErrorActionPreference = $prevEap

Write-Host "[test] 录音结束" -ForegroundColor Green
Write-Host ""

# --- 分析 ---
$verify = Join-Path $root "tools\verify_audio.py"
$trace = Join-Path $root "tools\trace_playback.py"
$refPath = Join-Path $root $Ref

& $global:IDF_PY $verify $out --ref $refPath --log $log | Out-Null
Write-Host "--- 检测结果 ---" -ForegroundColor Cyan
Get-Content $log -Encoding UTF8 | ForEach-Object { Write-Host $_ }
Write-Host ""

$traceLog = Join-Path $root "rec\replay.trace.txt"
# 不要用 "| Out-File" 转存 python 的 stdout：PS5.1 会按本地代码页解码 UTF-8，
# 中文字符全部乱码。改成让 cmd 直接重定向，并显式给 python 指定 UTF-8 输出。
$prevEnc = $env:PYTHONIOENCODING
$env:PYTHONIOENCODING = "utf-8"
$pyExe = $global:IDF_PY
cmd /c "`"$pyExe`" `"$trace`" `"$out`" `"$refPath`" > `"$traceLog`" 2>&1"
$env:PYTHONIOENCODING = $prevEnc
Write-Host "--- 播放位置轨迹 ---" -ForegroundColor Cyan
Get-Content $traceLog -Encoding UTF8 | ForEach-Object { Write-Host $_ }
Write-Host ""
Write-Host "[test] 轨迹已存: $traceLog" -ForegroundColor DarkGray
