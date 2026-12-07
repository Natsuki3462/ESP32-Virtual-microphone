# selftest.ps1 - 主机端单元测试 + 端到端仿真（不需要开发板）
#
# 用法:
#   pwsh -ExecutionPolicy Bypass -File tools\selftest.ps1
#   pwsh -ExecutionPolicy Bypass -File tools\selftest.ps1 -OutDir D:\tmp\selftest
#
# 需要一个 C 编译器，按 zig -> gcc -> clang 顺序自动找：
#   pip install --target <目录> ziglang      然后把该目录设为 PY_TOOLS 环境变量
#
# 注意：某些机器/目录策略不允许就地执行 exe（会返回 exit 5），
#       这时用 -OutDir 把产物指到允许执行的目录即可，源码不用动。
param(
    [string]$OutDir = ""
)

$ErrorActionPreference = "Stop"

$root = Split-Path $PSScriptRoot -Parent
$pyTools = $env:PY_TOOLS
if (-not $pyTools) {
    $sibling = Join-Path (Split-Path $root -Parent) "pytools"
    if (Test-Path $sibling) { $pyTools = $sibling }
}
if (-not $OutDir) { $OutDir = Join-Path $root "host_test\build" }
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

$srcs = @(
    (Join-Path $root "host_test\main.c"),
    (Join-Path $root "firmware\main\wav.c"),
    (Join-Path $root "firmware\main\wav_select.c"),
    (Join-Path $root "firmware\main\pcm_conv.c"),
    (Join-Path $root "firmware\main\pcm_ring.c"),
    (Join-Path $root "firmware\main\fatdir.c")
)
$exe = Join-Path $OutDir "selftest.exe"

$cc = $null
if ($pyTools -and (Test-Path (Join-Path $pyTools "ziglang"))) {
    $env:PYTHONPATH = $pyTools
    $cc = "zig"
} elseif (Get-Command zig -ErrorAction SilentlyContinue) {
    $cc = "zig"
} elseif (Get-Command gcc -ErrorAction SilentlyContinue) {
    $cc = "gcc"
} elseif (Get-Command clang -ErrorAction SilentlyContinue) {
    $cc = "clang"
}

if (-not $cc) {
    Write-Host "[selftest] 找不到 C 编译器（zig/gcc/clang）" -ForegroundColor Red
    Write-Host "          可执行: python -m pip install --target <目录> ziglang" -ForegroundColor Yellow
    Write-Host "          然后:   `$env:PY_TOOLS = '<目录>'" -ForegroundColor Yellow
    exit 2
}

Write-Host "[selftest] 编译器: $cc"
Write-Host "[selftest] 产物目录: $OutDir"
Push-Location (Join-Path $root "host_test")
try {
    if ($cc -eq "zig") {
        if ($pyTools) {
            & python -m ziglang cc -std=c11 -O2 -I..\firmware\main @srcs -lm -o $exe
        } else {
            & zig cc -std=c11 -O2 -I..\firmware\main @srcs -lm -o $exe
        }
    } else {
        & $cc -std=c11 -O2 -I..\firmware\main @srcs -lm -o $exe
    }
    if ($LASTEXITCODE -ne 0) { throw "编译失败" }
} finally {
    Pop-Location
}

$wavs = Get-ChildItem (Join-Path $root "firmware\storage_files\*.wav") | ForEach-Object { $_.FullName }
& $exe @wavs
$rc = $LASTEXITCODE
Write-Host "[selftest] 退出码 $rc"
exit $rc
