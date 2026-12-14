$ErrorActionPreference = 'Stop'

# C6v3 build: ESP32-P4 postv3 + 32MB + app5M_fat24M_32MB, stock C6 ESP-Hosted (no C5 patch).
# 与 C5 同一份源码，只靠 pin_config.h 的 HOSTED_SLAVE_IS_C5 0 区分机型。
$src     = 'D:\p4build\src329\P4-CAN-Universal-v3.29.3'
$pin     = Join-Path $src 'pin_config.h'
$arduino = 'D:\p4build\tools\arduino-cli.exe'
$cfg     = 'D:\p4build\arduino-cli.yaml'
$libdir  = 'D:\p4build\arduino-data\packages\esp32\tools\esp32p4-libs\3.3.12\lib'
$active  = Join-Path $libdir 'libespressif__esp_hosted.a'
$stock   = Join-Path $libdir 'libespressif__esp_hosted.a.stock'
$build   = 'D:\p4build\build-c6v3-329-32m'
$outdir  = 'D:\p4build\P4CAN-C6固件'
$log     = 'D:\p4build\log_c6v3_329_32m.txt'
$fqbn    = 'esp32:esp32:esp32p4:ChipVariant=postv3,FlashSize=32M,PartitionScheme=app5M_fat24M_32MB,PSRAM=enabled,USBMode=hwcdc,CDCOnBoot=cdc,FlashMode=qio'

New-Item -ItemType Directory -Force -Path $outdir | Out-Null
"START " + (Get-Date -Format s) | Set-Content -LiteralPath $log -Encoding UTF8
"SRC=$src" | Add-Content -LiteralPath $log
"FQBN=$fqbn" | Add-Content -LiteralPath $log

$exit = -1
try {
  # 必须是 C6 机型；库存归档与在用的 hosted 库必须一致（不许残留 C5 补丁库）
  $pt0 = [IO.File]::ReadAllText($pin)
  if ($pt0 -notmatch '#define HOSTED_SLAVE_IS_C5 0') { throw 'SOURCE_NOT_C6' }
  if (!(Test-Path -LiteralPath $stock)) { throw 'Missing stock C6 ESP-Hosted library' }
  Copy-Item -LiteralPath $stock -Destination $active -Force
  $hStock = (Get-FileHash -LiteralPath $stock -Algorithm SHA256).Hash
  $hActive = (Get-FileHash -LiteralPath $active -Algorithm SHA256).Hash
  if ($hStock -ne $hActive) { throw 'ACTIVE_LIB_NOT_STOCK_AFTER_RESTORE' }
  "LIB_STOCK=" + $hStock.Substring(0,16) | Add-Content -LiteralPath $log

  # 复用 build 目录做增量：core 库与未变目标文件直接命中缓存。FQBN 相同，安全。
  if (!(Test-Path -LiteralPath $build)) { New-Item -ItemType Directory -Force -Path $build | Out-Null }
  $env:PATH = 'C:\Windows\System32;C:\Windows;C:\Windows\System32\WindowsPowerShell\v1.0;' + $env:PATH
  & $arduino --config-file $cfg compile --fqbn $fqbn --build-path $build --jobs 20 --export-binaries $src *>> $log
  $exit = $LASTEXITCODE
}
finally {
  # 无论成败都把 hosted 库还原成库存原厂
  if (Test-Path -LiteralPath $stock) { Copy-Item -LiteralPath $stock -Destination $active -Force }
}

"END " + (Get-Date -Format s) | Add-Content -LiteralPath $log
"DONE_EXIT=$exit" | Add-Content -LiteralPath $log
if ($exit -ne 0) { exit $exit }

$app  = Join-Path $build 'P4-CAN-Universal-v3.29.3.ino.bin'
$full = Join-Path $build 'P4-CAN-Universal-v3.29.3.ino.merged.bin'
if (-not (Test-Path -LiteralPath $app))  { throw 'no app bin' }
if (-not (Test-Path -LiteralPath $full)) { throw 'no full bin' }
Copy-Item -LiteralPath $app  -Destination (Join-Path $outdir 'P4CAN-C6-OTA.bin')  -Force
Copy-Item -LiteralPath $full -Destination (Join-Path $outdir 'P4CAN-C6-FULL.bin') -Force
"APP="  + (Get-Item -LiteralPath (Join-Path $outdir 'P4CAN-C6-OTA.bin')).Length  | Add-Content -LiteralPath $log
"FULL=" + (Get-Item -LiteralPath (Join-Path $outdir 'P4CAN-C6-FULL.bin')).Length | Add-Content -LiteralPath $log
"HASH_APP="  + (Get-FileHash -LiteralPath (Join-Path $outdir 'P4CAN-C6-OTA.bin')  -Algorithm SHA256).Hash | Add-Content -LiteralPath $log
"HASH_FULL=" + (Get-FileHash -LiteralPath (Join-Path $outdir 'P4CAN-C6-FULL.bin') -Algorithm SHA256).Hash | Add-Content -LiteralPath $log
