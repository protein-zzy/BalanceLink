param([Parameter(Mandatory)][string]$IdfPath, [string]$Output, [string]$Stage, [switch]$LogOnly)
$ErrorActionPreference = 'Stop'
if (!$Output) { $Output = Join-Path $PSScriptRoot '../../release/firmware/esp32' }
if (!$Stage) { $Stage = Join-Path ([IO.Path]::GetTempPath()) ('carlink-esp32-' + [guid]::NewGuid().ToString('N').Substring(0,8)) }
$IdfPath = (Resolve-Path -LiteralPath $IdfPath).Path
$Output = (New-Item -ItemType Directory -Path $Output -Force).FullName
$Stage = (New-Item -ItemType Directory -Path $Stage -Force).FullName
foreach ($name in 'CMakeLists.txt','sdkconfig','sdkconfig.defaults','partitions.csv') {
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot $name) -Destination $Stage -Force
}
$stageMain = (New-Item -ItemType Directory -Path (Join-Path $Stage 'main') -Force).FullName
Get-ChildItem -LiteralPath (Join-Path $PSScriptRoot 'main') -File | Copy-Item -Destination $stageMain -Force
$components = (New-Item -ItemType Directory -Path (Join-Path $Stage 'components') -Force).FullName
foreach ($component in 'usb','usb_host_uvc') {
    $source = Join-Path $PSScriptRoot "managed_components/espressif__${component}"
    $target = (New-Item -ItemType Directory -Path (Join-Path $components $component) -Force).FullName
    Get-ChildItem -LiteralPath $source -Force | Copy-Item -Destination $target -Recurse -Force
}
$uvc = Join-Path $components 'usb_host_uvc/CMakeLists.txt'
Add-Content -LiteralPath $uvc -Value 'target_link_libraries(${COMPONENT_LIB} PUBLIC idf::usb)'
$env:IDF_PATH = $IdfPath
$env:IDF_COMPONENT_MANAGER = '0'
$python = Get-Command python -ErrorAction Stop
$mode = if ($LogOnly) { 'ON' } else { 'OFF' }
Push-Location -LiteralPath $Stage
try {
    & $python.Source (Join-Path $IdfPath 'tools/idf.py') -D "CAR_PLAN_LOG_ONLY=$mode" build
    if ($LASTEXITCODE) { throw 'ESP-IDF build failed.' }
    Copy-Item -LiteralPath 'build/screen_player.bin','build/bootloader/bootloader.bin','build/partition_table/partition-table.bin' -Destination $Output -Force
} finally { Pop-Location }
