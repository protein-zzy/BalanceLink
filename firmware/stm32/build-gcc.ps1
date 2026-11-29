param([string]$ToolchainRoot, [switch]$Mpu6500, [switch]$Bluetooth)
$ErrorActionPreference = 'Stop'
if (!$ToolchainRoot) {
    $ToolchainRoot = Join-Path ([Environment]::GetFolderPath('UserProfile')) 'AppData/Local/stm32cube/bundles/gnu-tools-for-stm32'
}
$gcc = Get-ChildItem -Path "$ToolchainRoot/*/bin/arm-none-eabi-gcc.exe" |
    Sort-Object FullName | Select-Object -Last 1 -ExpandProperty FullName
if (!$gcc) { throw 'STM32 GCC not found' }
$bin = Split-Path $gcc

Push-Location $PSScriptRoot
try {
    New-Item -ItemType Directory -Force 'build-gcc' | Out-Null
    [xml]$project = Get-Content -LiteralPath 'Project.uvprojx' -Raw
    $target = $project.Project.Targets.Target
    $controls = $target.TargetOption.TargetArmAds.Cads.VariousControls
    $includes = $controls.IncludePath -split ';' | ForEach-Object { "-I$_" }
    $defines = $controls.Define -split ',' | ForEach-Object { "-D$_" }
    $output = 'build-gcc/balance-uart'
    if ($Mpu6500) {
        $defines += '-DIMU_MPU6500'
        $output = 'build-gcc/balance-uart-mpu6500'
    }
    if ($Bluetooth) {
        $defines += '-DMOTION_BLUETOOTH'
        $output += '-bluetooth-ai'
    }
    $sources = @($target.Groups.Group | ForEach-Object { $_.Files.File } |
        Where-Object FilePath -Match '\.c$' | ForEach-Object { $_.FilePath })
    $flags = @(
        '-mcpu=cortex-m3', '-mthumb', '-std=gnu11', '-Os', '-g3',
        '-ffunction-sections', '-fdata-sections', '-Werror=implicit-function-declaration'
    )
    $link = @(
        'Start/startup_stm32f103_gcc.s', '-nostartfiles', '--specs=nano.specs', '--specs=nosys.specs',
        '-T', 'Start/stm32f103c8_gcc.ld', "-Wl,--gc-sections,-Map=$output.map",
        '-o', "$output.elf", '-lm'
    )
    & $gcc @flags @defines @includes @sources @link
    if ($LASTEXITCODE) { throw 'Balance firmware compile or link failed' }

    & (Join-Path $bin 'arm-none-eabi-objcopy.exe') -O ihex "$output.elf" "$output.hex"
    if ($LASTEXITCODE) { throw 'HEX conversion failed' }
    & (Join-Path $bin 'arm-none-eabi-objcopy.exe') -O binary "$output.elf" "$output.bin"
    if ($LASTEXITCODE) { throw 'BIN conversion failed' }
    & (Join-Path $bin 'arm-none-eabi-size.exe') "$output.elf"
} finally { Pop-Location }
