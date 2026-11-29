param([string]$Output)
$ErrorActionPreference='Stop'
if(!$Output){$Output=Join-Path $PSScriptRoot 'release/packages'}
$destination=(New-Item -ItemType Directory -Path $Output -Force).FullName
$source=(Resolve-Path -LiteralPath $PSScriptRoot).Path
$release=Join-Path $source 'release'
$stage=Join-Path ([IO.Path]::GetTempPath()) ('carlink-pack-'+[guid]::NewGuid().ToString('N').Substring(0,8))
$app=(New-Item -ItemType Directory -Path (Join-Path $stage 'BalanceLink-Windows') -Force).FullName
$git=(New-Item -ItemType Directory -Path (Join-Path $stage 'BalanceLink') -Force).FullName
Copy-Item -LiteralPath (Join-Path $release 'desktop/BalanceLink.exe') -Destination $app
Copy-Item -LiteralPath (Join-Path $release 'desktop/Coast.cltheme') -Destination $app
Copy-Item -LiteralPath (Join-Path $release 'firmware') -Destination $app -Recurse
foreach($name in 'LICENSE','README.md','README.en.md','THIRD_PARTY.md','THIRD_PARTY.en.md','docs'){
    Copy-Item -LiteralPath (Join-Path $source $name) -Destination $app -Recurse
}
$tools=(New-Item -ItemType Directory -Path (Join-Path $app 'tools') -Force).FullName
Copy-Item -LiteralPath (Join-Path $source 'tools/prepare_expressions.py') -Destination $tools
$needed=@(
    'BalanceLink.exe','Coast.cltheme','firmware/esp32/screen_player.bin','firmware/esp32/bootloader.bin',
    'firmware/esp32/partition-table.bin','firmware/stm32/BalanceLink-STM32F103.bin','firmware/stm32/BalanceLink-STM32F103.hex'
)
foreach($name in $needed){if(!(Test-Path -LiteralPath (Join-Path $app $name))){throw "Missing release artifact: $name"}}
$docs=@('LICENSE','README.md','README.en.md','THIRD_PARTY.md','THIRD_PARTY.en.md',
    'docs/firmware.md','docs/firmware.en.md','docs/protocol.md','docs/protocol.en.md','docs/themes.md','docs/themes.en.md',
    'docs/expressions.md','docs/expressions.en.md','tools/prepare_expressions.py')
$needed | ForEach-Object {
    $hash=(Get-FileHash -LiteralPath (Join-Path $app $_) -Algorithm SHA256).Hash.ToLowerInvariant()
    "$hash  $_"
} | Set-Content -LiteralPath (Join-Path $app 'SHA256SUMS.txt') -Encoding ascii

$noCopy='(^|[\\/])(release|build|build-gcc|\.git|\.vs|__pycache__|theme-library)([\\/]|$)|(^|[\\/])[^\\/]*\.local\.json(\.tmp)?$|\.(log|pdb|map|elf)$'
Get-ChildItem -LiteralPath $source -File -Recurse -Force | ForEach-Object {
    $relative=$_.FullName.Substring($source.Length+1)
    if($relative -notmatch $noCopy){
        $target=Join-Path $git $relative
        New-Item -ItemType Directory -Path (Split-Path $target -Parent) -Force | Out-Null
        Copy-Item -LiteralPath $_.FullName -Destination $target -Force
    }
}

Add-Type -AssemblyName System.IO.Compression.FileSystem
foreach($dir in $app,$git){
    $name=Split-Path $dir -Leaf
    if($name -eq 'BalanceLink'){$name='BalanceLink-GitHub'}
    $archive=Join-Path $destination ($name+'.zip')
    $temp=Join-Path $stage ($name+'.zip')
    [IO.Compression.ZipFile]::CreateFromDirectory($dir,$temp,[IO.Compression.CompressionLevel]::Optimal,$true)
    $zip=[IO.Compression.ZipFile]::OpenRead($temp)
    try {
        $entries=@($zip.Entries | ForEach-Object {$_.FullName.Replace('\','/')})
        if($entries -match '\.local\.json|(^|/)self-test\.log$'){throw "Private files found in $name"}
        if($name -eq 'BalanceLink-GitHub' -and ('BalanceLink/.github/workflows/desktop.yml' -notin $entries -or 'BalanceLink/.gitignore' -notin $entries)){
            throw 'GitHub metadata missing from archive.'
        }
        if($name -eq 'BalanceLink-Windows') {
            foreach($item in $needed){if("BalanceLink-Windows/$item" -notin $entries){throw "Archive missing $item"}}
        }
        foreach($item in $docs){
            if(("$(Split-Path $dir -Leaf)/$item") -notin $entries){throw "$name is missing $item"}
        }
    } finally {$zip.Dispose()}
    Copy-Item -LiteralPath $temp -Destination $archive -Force
    Get-Item -LiteralPath $archive | Select-Object Name,Length
}
$parent=(Get-Item -LiteralPath $stage).Parent.FullName
$tmpRoot=(Get-Item -LiteralPath ([IO.Path]::GetTempPath())).FullName
if($parent -eq $tmpRoot -and (Split-Path $stage -Leaf) -match '^carlink-pack-[a-f0-9]{8}$'){
    Remove-Item -LiteralPath $stage -Recurse -Force
}
