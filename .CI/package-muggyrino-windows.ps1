[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [ValidateSet('x64', 'arm64')]
    [string] $Architecture
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$repo = Split-Path $PSScriptRoot -Parent
$build = Join-Path $repo 'build'
$staged = Join-Path $build 'MuggyRino'

function Get-MuggyRinoIdentity([string] $appDir) {
    $exe = Join-Path $appDir 'MuggyRino.exe'
    $identityFile = Join-Path $appDir '.moltorino-release-identity-probe.json'
    $process = Start-Process -FilePath $exe -ArgumentList '--moltorino-release-identity' `
        -Environment @{ PATH = "$Env:SystemRoot\System32;$Env:SystemRoot"; QT_PLUGIN_PATH = $null } `
        -PassThru -Wait
    if ($process.ExitCode -ne 0 -or !(Test-Path -LiteralPath $identityFile -PathType Leaf)) {
        throw "The staged MuggyRino executable did not start correctly."
    }
    $identity = Get-Content -LiteralPath $identityFile -Raw | ConvertFrom-Json
    Remove-Item -LiteralPath $identityFile
    $expectedArchitecture = if ($Architecture -eq 'x64') { 'win-x64' } else { 'arm64' }
    if ($identity.platform -cne 'windows' -or $identity.architecture -cne $expectedArchitecture -or
        $identity.appUserModelId -cne 'app.muggyrino.chat' -or $identity.sourceDirty -ne $false -or
        $identity.publicVersion -notmatch '^\d+\.\d+\.\d+$') {
        throw "The staged MuggyRino executable has an unexpected release identity."
    }
    return $identity
}

New-Item -ItemType Directory -Path $staged | Out-Null
windeployqt (Join-Path $build 'bin/MuggyRino.exe') --release --no-compiler-runtime `
    --no-translations --no-opengl-sw --dir $staged --force-openssl
Copy-Item (Join-Path $build 'bin/MuggyRino.exe') $staged
# Conan stages dependencies here, including the OpenSSL DLLs that Qt's
# dynamically loaded TLS backend cannot discover from MuggyRino.exe.
Copy-Item (Join-Path $build 'bin/*.dll') $staged
Copy-Item -Recurse (Join-Path $build 'bin/sqldrivers') $staged -Force
Get-ChildItem -LiteralPath (Join-Path $staged 'sqldrivers') -Filter '*.dll' |
    Where-Object Name -ne 'qsqlite.dll' | Remove-Item
Copy-Item -Recurse (Join-Path $build 'bin/licenses') $staged
Copy-Item -Recurse (Join-Path $build 'bin/support') $staged
Copy-Item (Join-Path $repo 'LICENSE') (Join-Path $staged 'licenses/Upstream-LICENSE.txt')
& (Join-Path $PSScriptRoot 'deploy-crt.ps1') $staged -Architecture $Architecture
foreach ($file in @('platforms/qwindows.dll', 'sqldrivers/qsqlite.dll', 'tls/qopensslbackend.dll',
                   'support/media/ffmpeg.exe', 'support/media/ffprobe.exe')) {
    if (!(Test-Path -LiteralPath (Join-Path $staged $file) -PathType Leaf)) {
        throw "Packaged MuggyRino is missing $file."
    }
}
if (!(Get-ChildItem -LiteralPath $staged -Filter 'libssl-3*.dll') -or
    !(Get-ChildItem -LiteralPath $staged -Filter 'libcrypto-3*.dll')) {
    throw "Packaged MuggyRino is missing its OpenSSL runtime."
}
& (Join-Path $staged 'support/media/ffprobe.exe') -version | Select-Object -First 1
$identity = Get-MuggyRinoIdentity $staged

$innoUrl = 'https://github.com/jrsoftware/issrc/releases/download/is-6_7_4/innosetup-6.7.4.exe'
$innoHash = 'a549929319f9120716677c685535ca4671e4b937b5fdc87e2585f32d8eb30e8c'
$innoInstaller = Join-Path $Env:RUNNER_TEMP 'innosetup-6.7.4.exe'
$compilerDir = Join-Path $Env:RUNNER_TEMP 'MuggyRino-Inno-Setup'
Invoke-WebRequest -Uri $innoUrl -TimeoutSec 90 -OutFile $innoInstaller
if ((Get-FileHash -LiteralPath $innoInstaller -Algorithm SHA256).Hash -ne $innoHash) {
    throw "Could not verify the Inno Setup compiler download."
}
$process = Start-Process -FilePath $innoInstaller -ArgumentList @(
    '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/SP-', "/DIR=`"$compilerDir`""
) -PassThru -Wait
if ($process.ExitCode -ne 0) {
    throw "Inno Setup compiler installation failed with code $($process.ExitCode)."
}
& (Join-Path $compilerDir 'ISCC.exe') "/DAppVersion=$($identity.publicVersion)" "/DAppArch=$Architecture" `
    (Join-Path $PSScriptRoot 'muggyrino-windows.iss')

$setup = Join-Path $build "MuggyRino-windows-$Architecture-setup.exe"
$smoke = Join-Path $Env:RUNNER_TEMP 'MuggyRino installer smoke'
$process = Start-Process -FilePath $setup -ArgumentList @(
    '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/SP-', "/DIR=`"$smoke`""
) -PassThru -Wait
if ($process.ExitCode -ne 0) {
    throw "MuggyRino installer smoke test failed with code $($process.ExitCode)."
}
$installedIdentity = Get-MuggyRinoIdentity $smoke
if ($installedIdentity.publicVersion -cne $identity.publicVersion) {
    throw "The installer did not install the staged version."
}
$uninstall = Start-Process -FilePath (Join-Path $smoke 'unins000.exe') `
    -ArgumentList '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART' -PassThru -Wait
if ($uninstall.ExitCode -ne 0 -or (Test-Path -LiteralPath (Join-Path $smoke 'MuggyRino.exe'))) {
    throw "MuggyRino uninstall smoke test failed."
}

# Only the ZIP carries its profile beside the executable.
Set-Content -LiteralPath (Join-Path $staged 'modes') -Value 'portable' -Encoding ascii
Compress-Archive -LiteralPath $staged -DestinationPath (Join-Path $build "MuggyRino-windows-$Architecture-portable.zip")
Compress-Archive -LiteralPath (Join-Path $build 'bin/MuggyRino.pdb') `
    -DestinationPath (Join-Path $build "MuggyRino-windows-$Architecture-symbols.zip")
