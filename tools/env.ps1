# =============================================================================
# env.ps1 - ESP-IDF 环境变量（PowerShell）
#
# 默认假定工具链就放在仓库旁边：
#
#   <任意目录>/
#   |-- ESP32-Audio/          <- 本仓库
#   `-- esp-env/              <- ESP-IDF + 工具链（约 5.6 GB，整目录可删）
#       |-- esp-idf/
#       `-- esp-tools/
#
# 想放到别处：改下面的 $defaultEnvRoot，或设环境变量 ESP_ENV_ROOT。
#
# 从零重建工具链：
#   pwsh -ExecutionPolicy Bypass -File tools\setup_env.ps1
# =============================================================================

$repoRoot = Split-Path $PSScriptRoot -Parent

$defaultEnvRoot = Join-Path (Split-Path $repoRoot -Parent) "esp-env"
if ($env:ESP_ENV_ROOT) { $defaultEnvRoot = $env:ESP_ENV_ROOT }

$global:IDF_ENV_ROOT     = $defaultEnvRoot
$global:IDF_PATH         = Join-Path $global:IDF_ENV_ROOT "esp-idf"
$global:IDF_TOOLS_PATH   = Join-Path $global:IDF_ENV_ROOT "esp-tools"
$global:PROJECT_DIR      = Join-Path $repoRoot "firmware"

function Initialize-IdfEnv {
    if (-not (Test-Path (Join-Path $global:IDF_PATH "tools\idf.py"))) {
        Write-Host "[env] 找不到 ESP-IDF：$($global:IDF_PATH)" -ForegroundColor Red
        Write-Host "      先跑一次：pwsh -ExecutionPolicy Bypass -File tools\setup_env.ps1" -ForegroundColor Yellow
        Write-Host "      或设环境变量 ESP_ENV_ROOT 指向已有的 esp-env 目录。" -ForegroundColor Yellow
        throw "ESP-IDF 未就绪"
    }

    $env:IDF_PATH = $global:IDF_PATH
    $env:IDF_TOOLS_PATH = $global:IDF_TOOLS_PATH
    $env:IDF_COMPONENT_REGISTRY_URL = "https://components.espressif.com"
    # 子模块由 tools/fetch_idf_submodules.py 补齐，不让 cmake 再跑一遍 git submodule update
    # （网络不通时会挂十几分钟；IDF 的 clone 不是完整的 IDE 安装也没有这个自动补齐）
    $env:IDF_SKIP_CHECK_SUBMODULES = "1"

    $py = Join-Path $global:IDF_TOOLS_PATH "python_env\idf5.4_py3.12_env\Scripts\python.exe"
    $global:IDF_PY = $py
    $env:IDF_PYTHON_ENV_PATH = Split-Path (Split-Path $py)

    # gdbinit 生成需要 ROM ELF 目录（idf_tools.py export 要求全部工具就绪，这里直接指定）
    $romElfs = Join-Path $global:IDF_TOOLS_PATH "tools\esp-rom-elfs\20241011"
    if (Test-Path $romElfs) { $env:ESP_ROM_ELF_DIR = $romElfs }

    $candidates = @(
        (Join-Path $global:IDF_TOOLS_PATH "tools\xtensa-esp-elf"),
        (Join-Path $global:IDF_TOOLS_PATH "tools\riscv32-esp-elf"),
        (Join-Path $global:IDF_TOOLS_PATH "tools\cmake"),
        (Join-Path $global:IDF_TOOLS_PATH "tools\ninja"),
        (Join-Path $global:IDF_TOOLS_PATH "tools\ccache"),
        (Join-Path $global:IDF_TOOLS_PATH "tools\idf-exe")
    )
    foreach ($root in $candidates) {
        if (-not (Test-Path $root)) { continue }
        $ver = Get-ChildItem $root -Directory | Sort-Object Name -Descending | Select-Object -First 1
        if (-not $ver) { continue }
        $bin = Join-Path $ver.FullName "bin"
        if (-not (Test-Path $bin)) {
            # ccache 解压后多一层目录
            $inner = Get-ChildItem $ver.FullName -Directory -ErrorAction SilentlyContinue | Select-Object -First 1
            if ($inner -and (Test-Path (Join-Path $inner.FullName "bin"))) {
                $bin = Join-Path $inner.FullName "bin"
            } else {
                $bin = $ver.FullName
            }
        }
        if (Test-Path $bin) { $env:PATH = "$bin;$env:PATH" }
    }

    $env:PATH = "$env:IDF_PATH\tools;$(Split-Path $py);$env:PATH"
    Write-Host "[env] IDF_PATH = $env:IDF_PATH" -ForegroundColor DarkGray
}

function Invoke-IdfPy {
    param([Parameter(ValueFromRemainingArguments = $true)] $IdfArgs)
    Initialize-IdfEnv
    Push-Location $global:PROJECT_DIR
    try {
        # 用 Out-Host 让输出直接打到控制台，避免混进返回值
        & $global:IDF_PY "$env:IDF_PATH\tools\idf.py" @IdfArgs 2>&1 | Out-Host
        $code = $LASTEXITCODE
    } finally {
        Pop-Location
    }
    return $code
}
