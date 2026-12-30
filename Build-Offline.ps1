[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $SourceBundle,
    [string] $DevkitPro = 'C:\devkitPro',
    [string] $Bash = 'C:\devkitPro\msys2\usr\bin\bash.exe',
    [string] $ClassicLibnx,
    [ValidateRange(1, 32)] [int] $Jobs = 4,
    [string] $OutputDirectory
)

$ErrorActionPreference = 'Stop'
if (!$OutputDirectory) { $OutputDirectory = Join-Path $PSScriptRoot 'build/release/payload' }
$SourceBundle = (Resolve-Path -LiteralPath $SourceBundle).Path
$DevkitPro = (Resolve-Path -LiteralPath $DevkitPro).Path
$Bash = (Resolve-Path -LiteralPath $Bash).Path
if (!$ClassicLibnx) { $ClassicLibnx = Join-Path $DevkitPro 'libnx' }
$ClassicLibnx = (Resolve-Path -LiteralPath $ClassicLibnx).Path
foreach ($required in @('devkitA64/bin/aarch64-none-elf-g++.exe', 'tools/bin/elf2nro.exe', 'tools/bin/elf2kip.exe', 'portlibs/switch/include/glm/glm.hpp', 'portlibs/switch/include/jpeglib.h')) {
    if (!(Test-Path -LiteralPath (Join-Path $DevkitPro $required))) { throw "Missing devkitPro dependency: $required" }
}
if (!(Test-Path -LiteralPath (Join-Path $ClassicLibnx 'lib/libnx.a'))) {
    throw 'Install libnx 4.12.0 or pass its local installation with -ClassicLibnx.'
}

$work = Join-Path $PSScriptRoot "build/offline/$([guid]::NewGuid().ToString('N').Substring(0,8))"
$sdk = Join-Path $work 'sdk'
$sources = Join-Path $work 'sources'
New-Item -ItemType Directory -Force -Path $work, $sdk, $OutputDirectory | Out-Null
foreach ($folder in @('tools', 'portlibs')) {
    Copy-Item -LiteralPath (Join-Path $DevkitPro $folder) -Destination $sdk -Recurse
}
$rules = New-Item -ItemType Directory -Path (Join-Path $sdk 'devkitA64')
Get-ChildItem -LiteralPath (Join-Path $DevkitPro 'devkitA64') -File |
    Copy-Item -Destination $rules.FullName
Expand-Archive -LiteralPath $SourceBundle -DestinationPath $sources
Expand-Archive -LiteralPath (Join-Path $sources 'Atmosphere-1.12.2.zip') -DestinationPath $work
Expand-Archive -LiteralPath (Join-Path $sources 'libnx.zip') -DestinationPath $work
$atmosphere = Join-Path $work 'Atmosphere-1.12.2'
$libnx = Join-Path $work 'libnx-b156b4774fb2df7b93402169509266da7547fc4c'
& (Join-Path $PSScriptRoot 'hci-trace/port.ps1') -AtmosphereSource $atmosphere -UpstreamUartSource (Join-Path $sources 'uart_mitm')

$env:KT_BUILD_SDK = $sdk
$env:KT_BUILD_A64 = Join-Path $DevkitPro 'devkitA64'
$env:KT_BUILD_ATMOSPHERE = $atmosphere
$env:KT_BUILD_LIBNX = $libnx
$env:KT_BUILD_CLASSIC_LIBNX = $ClassicLibnx
$env:KT_BUILD_PROBE = Join-Path $PSScriptRoot 'probe'
$env:KT_BUILD_PAYLOAD = (Resolve-Path -LiteralPath $OutputDirectory).Path
$env:KT_BUILD_JOBS = $Jobs
& $Bash --noprofile --norc -lc @'
set -e
unix_path() { /usr/bin/cygpath -u "$1"; }
export DEVKITPRO="$(unix_path "$KT_BUILD_SDK")"
export DEVKITA64="$(unix_path "$KT_BUILD_A64")"
export PATH="$DEVKITA64/bin:$DEVKITPRO/tools/bin:/usr/bin:/bin"
make -C "$(unix_path "$KT_BUILD_LIBNX")" -j "$KT_BUILD_JOBS" install
atmosphere="$(unix_path "$KT_BUILD_ATMOSPHERE")"
payload="$(unix_path "$KT_BUILD_PAYLOAD")"
make -C "$atmosphere/stratosphere/ams_mitm" -j "$KT_BUILD_JOBS" ATMOSPHERE_GIT_REVISION=k380-hci ATMOSPHERE_GIT_HASH=4e3f37038d9e82dd
cp "$atmosphere/stratosphere/ams_mitm/out/nintendo_nx_arm64_armv8a/release/ams_mitm.kip" "$payload/k380-hci.kip"
make -C "$(unix_path "$KT_BUILD_PROBE")" -B classic LIBNX="$(unix_path "$KT_BUILD_CLASSIC_LIBNX")" HCI_KIP="$payload/k380-hci.kip"
'@
if ($LASTEXITCODE) { throw "Offline build failed with exit code $LASTEXITCODE. Build files are in $work." }

Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'probe/KeyboardTacoClassic.nro') -Destination $OutputDirectory
Write-Host "Built KeyboardTaco Classic and the HCI module in $OutputDirectory"
