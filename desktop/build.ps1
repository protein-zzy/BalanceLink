param([string]$Output)
$ErrorActionPreference='Stop'
if(!$Output){$Output=Join-Path $PSScriptRoot '../release/desktop'}
$folder=(New-Item -ItemType Directory -Force -Path $Output).FullName
$framework=Join-Path $env:windir 'Microsoft.NET/Framework64/v4.0.30319'
if(!(Test-Path (Join-Path $framework 'csc.exe'))){throw '.NET Framework 4.8 compiler unavailable.'}
$references=@(
    'System.dll','System.Core.dll','System.Xaml.dll','System.Net.Http.dll','System.Web.Extensions.dll',
    'System.IO.Compression.dll','System.IO.Compression.FileSystem.dll','System.Drawing.dll','System.Windows.Forms.dll',
    'WPF/PresentationFramework.dll','WPF/PresentationCore.dll','WPF/WindowsBase.dll'
) | ForEach-Object {'/reference:'+(Join-Path $framework $_)}
$sources=Get-ChildItem -LiteralPath $PSScriptRoot -File -Filter '*.cs' | ForEach-Object FullName
$exe=Join-Path $folder 'BalanceLink.exe'
$view=Join-Path $PSScriptRoot 'MainWindow.xaml'
& (Join-Path $framework 'csc.exe') /nologo /codepage:65001 /optimize+ /target:winexe /platform:anycpu "/out:$exe" "/resource:$view,MainWindow.xaml" @references @sources
if($LASTEXITCODE){throw 'Desktop compile failed.'}
if($PSVersionTable.PSVersion.Major -ge 7) {
    $report=Join-Path $folder 'self-test.log'
    $process=Start-Process -FilePath $exe -ArgumentList '--self-test',('"' + $report + '"') -WindowStyle Hidden -Wait -PassThru
    if(Test-Path $report){Get-Content $report -Encoding utf8}
    if($process.ExitCode){throw 'Desktop verification failed.'}
}
$example=Join-Path $folder 'Coast.cltheme'
$makeTheme=Start-Process -FilePath $exe -ArgumentList '--build-theme-example',('"' + $example + '"') -WindowStyle Hidden -Wait -PassThru
if($makeTheme.ExitCode -or !(Test-Path -LiteralPath $example)){throw 'Example theme build failed.'}
