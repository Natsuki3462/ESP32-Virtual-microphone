# storage-flash.ps1 - 把 firmware\storage_files\ 打包成 FAT 镜像并写入 storage 分区
# 只在「首次使用」或「想重置盘内文件」时执行；普通 flash 不会覆盖用户已拷入的 WAV。
param([string]$Port = "")
. "$PSScriptRoot\env.ps1"

$idfArgs = @("storage-flash")
if ($Port) { $idfArgs += @("-p", $Port) }

$rc = Invoke-IdfPy @idfArgs
if ($rc -ne 0) { Write-Host "[storage-flash] 失败 (rc=$rc)" -ForegroundColor Red; exit $rc }
Write-Host "[storage-flash] 完成：storage 分区已写入 demo WAV 与 README.TXT" -ForegroundColor Green
