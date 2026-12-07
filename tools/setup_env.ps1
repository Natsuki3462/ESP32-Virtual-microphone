# setup_env.ps1 - 从零重建 ESP-IDF 环境
#
# 默认装到仓库旁边的 esp-env/（整目录可删，不污染系统）：
#   pwsh -ExecutionPolicy Bypass -File tools\setup_env.ps1
#   pwsh -ExecutionPolicy Bypass -File tools\setup_env.ps1 -EnvRoot D:\esp-env -PyTools D:\esp-env\pytools
#
# 做了什么（每一步都对应一个踩过的坑，见 docs\05-环境重建.md）：
#   1. clone esp-idf v5.4.1（默认走 gitee 镜像，GitHub 慢/不通时能救命）
#   2. 用 api.github.com + codeload 补齐子模块（等价 git submodule update，但能断点重试）
#   3. 用 dl.espressif.cn 镜像装 xtensa 工具链（S3 是 Xtensa，不是 RISC-V）
#   4. 建 python venv（pypi 走清华镜像）
#   5. 装 zig 作为主机端 C 编译器（跑 host_test 用）
param(
    [string]$EnvRoot = "",
    [string]$PyTools = "",
    [string]$IdfTag = "v5.4.1"
)

$repoRoot = Split-Path $PSScriptRoot -Parent
if (-not $EnvRoot) { $EnvRoot = Join-Path (Split-Path $repoRoot -Parent) "esp-env" }
if (-not $PyTools) {
    $sibling = Join-Path (Split-Path $repoRoot -Parent) "pytools"
    if (Test-Path $sibling) { $PyTools = $sibling } else { $PyTools = Join-Path $EnvRoot "pytools" }
}

$ErrorActionPreference = "Stop"
$toolsDir = Split-Path $PSScriptRoot -Parent
$idf = Join-Path $EnvRoot "esp-idf"
$idfTools = Join-Path $EnvRoot "esp-tools"

function Step($n, $msg) { Write-Host "`n=== [$n] $msg ===" -ForegroundColor Cyan }

New-Item -ItemType Directory -Force -Path $EnvRoot | Out-Null

# ---------------------------------------------------------------- 1. esp-idf
Step 1 "esp-idf $IdfTag（gitee 镜像）"
if (Test-Path (Join-Path $idf "tools\idf.py")) {
    Write-Host "  已存在，跳过"
} else {
    git clone --depth 1 -b $IdfTag https://gitee.com/EspressifSystems/esp-idf.git $idf
    if ($LASTEXITCODE -ne 0) { throw "clone 失败" }
}

# ---------------------------------------------------------------- 2. 子模块
Step 2 "子模块（api.github.com + codeload）"
python (Join-Path $toolsDir "tools\fetch_idf_submodules.py") --idf-path $idf --tag $IdfTag
if ($LASTEXITCODE -ne 0) { throw "子模块下载失败" }

# ---------------------------------------------------------------- 3. 工具链
Step 3 "工具链（dl.espressif.cn 镜像）"
$env:IDF_TOOLS_PATH = $idfTools
$env:IDF_GITHUB_ASSETS = "dl.espressif.cn/github_assets"
$env:PIP_INDEX_URL = "https://pypi.tuna.tsinghua.edu.cn/simple"
Push-Location $idf
try {
    # ESP32-S3 = Xtensa。riscv32-esp-elf 是给 C3/C6/H2 的，装错了 cmake 会找不到编译器
    python tools\idf_tools.py install xtensa-esp-elf cmake ninja idf-exe ccache
    python tools\idf_tools.py install esp-rom-elfs xtensa-esp-elf-gdb openocd-esp32
    python tools\idf_tools.py install-python-env
} finally {
    Pop-Location
}

# ---------------------------------------------------------------- 4. zig
Step 4 "主机端 C 编译器（zig）"
if (Test-Path (Join-Path $PyTools "ziglang")) {
    Write-Host "  已存在，跳过"
} else {
    python -m pip install --quiet --target $PyTools --index-url https://pypi.tuna.tsinghua.edu.cn/simple ziglang
    if ($LASTEXITCODE -ne 0) {
        Write-Host "  清华源没有，改走官方源..." -ForegroundColor Yellow
        python -m pip install --quiet --target $PyTools ziglang
    }
}

# ---------------------------------------------------------------- 5. 自检
Step 5 "自检"
$gcc = Get-ChildItem (Join-Path $idfTools "tools\xtensa-esp-elf") -Directory |
    ForEach-Object { Join-Path $_.FullName "xtensa-esp-elf\bin\xtensa-esp32s3-elf-gcc.exe" } |
    Where-Object { Test-Path $_ } | Select-Object -First 1
if ($gcc) { & $gcc --version | Select-Object -First 1 } else { Write-Host "  [FAIL] 找不到 xtensa-esp32s3-elf-gcc" -ForegroundColor Red }

Write-Host "`n环境就绪：$EnvRoot" -ForegroundColor Green
Write-Host "接下来：" -ForegroundColor Green
Write-Host "  pwsh -File tools\build.ps1        # 编译固件"
Write-Host "  pwsh -File tools\selftest.ps1     # 主机端自测"
Write-Host "（tools\env.ps1 顶部的路径如果和这里不同，记得同步修改）"
