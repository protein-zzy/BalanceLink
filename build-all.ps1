param([Parameter(Mandatory)][string]$IdfPath, [string]$Stm32ToolchainRoot)
$ErrorActionPreference = 'Stop'
& (Join-Path $PSScriptRoot 'desktop/build.ps1')
& (Join-Path $PSScriptRoot 'firmware/esp32/build.ps1') -IdfPath $IdfPath
$stm = Join-Path $PSScriptRoot 'firmware/stm32'
if($Stm32ToolchainRoot){
    & (Join-Path $stm 'build-gcc.ps1') -Mpu6500 -Bluetooth -ToolchainRoot $Stm32ToolchainRoot
} else{
    & (Join-Path $stm 'build-gcc.ps1') -Mpu6500 -Bluetooth
}
$target=(New-Item -ItemType Directory -Force -Path (Join-Path $PSScriptRoot 'release/firmware/stm32')).FullName
foreach($ext in 'bin','hex'){
    Copy-Item -LiteralPath (Join-Path $stm "build-gcc/balance-uart-mpu6500-bluetooth-ai.$ext") -Destination (Join-Path $target "BalanceLink-STM32F103.$ext") -Force
}
