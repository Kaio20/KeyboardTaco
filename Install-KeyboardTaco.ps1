[CmdletBinding(SupportsShouldProcess)]
param(
    [Parameter(Mandatory)] [string] $SdRoot,
    [string] $KeyboardAddress,
    [string] $Profile = 'Atmosphere emuMMC',
    [string] $MissionControlArchive,
    [string] $PayloadDirectory
)

$ErrorActionPreference = 'Stop'
if (!$PayloadDirectory) { $PayloadDirectory = Join-Path $PSScriptRoot 'payload' }
$root = (Resolve-Path -LiteralPath $SdRoot).Path
$bootPath = 'bootloader/hekate_ipl.ini'
$appDir = 'switch/KeyboardTaco'
$addressPath = "$appDir/address.txt"
$kipPath = "$appDir/k380-hci.kip"
$missionDir = 'atmosphere/contents/010000000000bd00'
$missionHash = 'A367351D9A963D78F2455D349BF984A82E9DF88F0189BD35F6A85BD57A057B0E'
$archiveHash = 'B36FE8478BD498A69915ED293F5F3A008B6EE3397E1F365867E6153A8E8D41A9'

function Get-InstallerFileHash([string] $Path) {
    $stream = [IO.File]::OpenRead($Path)
    $sha256 = [Security.Cryptography.SHA256]::Create()
    try {
        return [BitConverter]::ToString($sha256.ComputeHash($stream)).Replace('-', '')
    } finally {
        $sha256.Dispose()
        $stream.Dispose()
    }
}

$package = [IO.File]::OpenRead((Join-Path $root 'atmosphere/package3'))
try {
    $header = New-Object byte[] 64
    if ($package.Read($header, 0, $header.Length) -ne $header.Length -or
        [Text.Encoding]::ASCII.GetString($header, 0, 4) -ne 'PK31' -or
        $header[0x3b] -ne 1 -or $header[0x3a] -ne 12 -or $header[0x39] -ne 2 -or
        [BitConverter]::ToUInt32($header, 0x3c) -ne 0x4e3f3703) {
        throw 'This HCI module requires official Atmosphere 1.12.2 (4e3f3703) and emuMMC firmware 21.1.0.'
    }
} finally {
    $package.Dispose()
}

# Read the INI byte for byte so other profiles keep their original encoding and line endings.
$iniEncoding = [Text.Encoding]::GetEncoding(28591)
$iniFile = Join-Path $root $bootPath
$ini = $iniEncoding.GetString([IO.File]::ReadAllBytes($iniFile))
$sections = [regex]::Matches($ini, '(?m)^[ \t]*\[(?<name>[^\]\r\n]+)\][ \t]*\r?$')
$profiles = @($sections | Where-Object { $_.Groups['name'].Value -eq $Profile })
if ($profiles.Count -ne 1 -or $Profile -eq 'config') {
    throw "Expected one [$Profile] entry in $bootPath. Pass its exact label with -Profile."
}
$start = $profiles[0].Index + $profiles[0].Length
$next = $sections | Where-Object { $_.Index -gt $start } | Select-Object -First 1
$end = $ini.Length
if ($null -ne $next) { $end = $next.Index }
$entry = $ini.Substring($start, $end - $start)
$pkg3 = [regex]::Matches($entry, '(?im)^[ \t]*pkg3[ \t]*=.*$')
$force = [regex]::Matches($entry, '(?im)^[ \t]*emummcforce[ \t]*=.*$')
if ($pkg3.Count -ne 1 -or $pkg3[0].Value -notmatch '^\s*pkg3\s*=\s*atmosphere/package3\s*$' -or
    $force.Count -ne 1 -or $force[0].Value -notmatch '^\s*emummcforce\s*=\s*1\s*$' -or
    $entry -match '(?im)^\s*(stock|payload|fss0|emummc_force_disable)\s*=') {
    throw "[$Profile] must load atmosphere/package3 and explicitly enforce emuMMC with emummcforce=1."
}
$kipEntries = [regex]::Matches($entry, '(?im)^[ \t]*kip1[ \t]*=.*$')
$ours = 'kip1=' + $kipPath
if ($kipEntries.Count -gt 1 -or ($kipEntries.Count -eq 1 -and
    ($kipEntries[0].Value.Trim() -ine $ours -or $kipEntries[0].Index -lt $pkg3[0].Index))) {
    throw "[$Profile] already has a conflicting kip1 entry. It needs a compatible profile for KeyboardTaco."
}
$newIni = $ini
if (!$kipEntries.Count) {
    $newline = "`n"
    if ($pkg3[0].Value.EndsWith("`r")) { $newline = "`r`n" }
    $insertion = $start + $pkg3[0].Index + $pkg3[0].Length
    if ($newline.Length -eq 2) { --$insertion }
    $newIni = $ini.Insert($insertion, $newline + $ours)
}

if (!$KeyboardAddress -and (Test-Path -LiteralPath (Join-Path $root $addressPath) -PathType Leaf)) {
    $KeyboardAddress = [IO.File]::ReadAllText((Join-Path $root $addressPath))
}
$KeyboardAddress = ([string]$KeyboardAddress).Trim()
if ($KeyboardAddress -notmatch '^(?:[0-9A-Fa-f]{12}|[0-9A-Fa-f]{2}([:-])(?:[0-9A-Fa-f]{2}\1){4}[0-9A-Fa-f]{2})$') {
    throw 'Set -KeyboardAddress to the Bluetooth address of your K380. See the Windows 11 instructions in README.md.'
}
$hexAddress = ($KeyboardAddress -replace '[:-]', '').ToUpperInvariant()
if ($hexAddress -eq '000000000000' -or $hexAddress -eq 'FFFFFFFFFFFF') { throw 'Enter a valid K380 Bluetooth address.' }
$addressBytes = [Text.Encoding]::ASCII.GetBytes(($hexAddress -replace '(..)(?=.)', '$1:') + "`r`n")

$files = [ordered]@{}
foreach ($name in @('KeyboardTacoClassic.nro', 'k380-hci.kip')) {
    $payload = Join-Path $PayloadDirectory $name
    $bytes = [IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $payload).Path)
    if (($name.EndsWith('.nro') -and ($bytes.Length -lt 128 -or [Text.Encoding]::ASCII.GetString($bytes, 16, 4) -ne 'NRO0')) -or
        ($name.EndsWith('.kip') -and ($bytes.Length -lt 256 -or [Text.Encoding]::ASCII.GetString($bytes, 0, 4) -ne 'KIP1'))) {
        throw "Invalid release binary: $name"
    }
    $files["$appDir/$name"] = $bytes
}
$files[$addressPath] = $addressBytes

if ($MissionControlArchive) {
    $archive = (Resolve-Path -LiteralPath $MissionControlArchive).Path
    if ((Get-InstallerFileHash $archive) -ne $archiveHash) {
        throw 'Use the official MissionControl 0.16.2 archive linked in README.md.'
    }
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $zip = [IO.Compression.ZipFile]::OpenRead($archive)
    try {
        foreach ($file in $zip.Entries) {
            if ($file.FullName -notmatch '^(atmosphere/(contents/010000000000bd00/[^/]+|contents/010000000000bd00/flags/boot2\.flag|exefs_patches/(bluetooth|btm|hid)_patches/[0-9A-F]+\.ips)|config/MissionControl/missioncontrol\.ini\.template)$') { continue }
            if ($file.FullName -like 'config/*' -and (Test-Path -LiteralPath (Join-Path $root $file.FullName))) { continue }
            $stream = $file.Open()
            $memory = New-Object IO.MemoryStream
            try {
                $stream.CopyTo($memory)
                $files[$file.FullName] = $memory.ToArray()
            } finally {
                $memory.Dispose()
                $stream.Dispose()
            }
        }
    } finally {
        $zip.Dispose()
    }
} else {
    $missionNsp = Join-Path $root "$missionDir/exefs.nsp"
    if (!(Test-Path -LiteralPath $missionNsp -PathType Leaf) -or
        (Get-InstallerFileHash $missionNsp) -ne $missionHash -or
        !(Test-Path -LiteralPath (Join-Path $root "$missionDir/flags/boot2.flag") -PathType Leaf) -or
        !(Test-Path -LiteralPath (Join-Path $root "$missionDir/mitm.lst") -PathType Leaf)) {
        throw 'MissionControl 0.16.2 is required. Pass its official ZIP with -MissionControlArchive.'
    }
    foreach ($patch in @('bluetooth_patches', 'btm_patches', 'hid_patches')) {
        $directory = Join-Path $root "atmosphere/exefs_patches/$patch"
        if (!(Get-ChildItem -LiteralPath $directory -Filter '*.ips' -File -ErrorAction SilentlyContinue | Select-Object -First 1)) {
            throw 'MissionControl patches are missing. Pass its official ZIP with -MissionControlArchive.'
        }
    }
}
$files[$bootPath] = $iniEncoding.GetBytes($newIni)

$changed = [ordered]@{}
foreach ($relative in $files.Keys) {
    $path = Join-Path $root $relative
    if ((Test-Path -LiteralPath $path -PathType Leaf) -and
        [Convert]::ToBase64String([IO.File]::ReadAllBytes($path)) -ceq [Convert]::ToBase64String($files[$relative])) { continue }
    $changed[$relative] = $files[$relative]
}
if (!$changed.Count) {
    Write-Host "KeyboardTaco is already installed in [$Profile]."
    return
}
if (!$PSCmdlet.ShouldProcess($root, "Install KeyboardTaco in [$Profile] ($($changed.Count) files)")) { return }

$backup = Join-Path $root "KeyboardTaco-backups/$(Get-Date -Format 'yyyyMMdd-HHmmss-fff')-install"
New-Item -ItemType Directory -Path $backup | Out-Null
$originals = @{}
$newFiles = @()
foreach ($relative in $changed.Keys) {
    $path = Join-Path $root $relative
    if (Test-Path -LiteralPath $path -PathType Leaf) {
        $copy = Join-Path $backup $relative
        [IO.Directory]::CreateDirectory((Split-Path -Parent $copy)) | Out-Null
        Copy-Item -LiteralPath $path -Destination $copy
        $originals[$relative] = $copy
    } else {
        $newFiles += $relative
    }
}
[IO.File]::WriteAllLines((Join-Path $backup 'new-files.txt'), [string[]]$newFiles)

$written = @()
try {
    foreach ($relative in $changed.Keys) {
        $path = Join-Path $root $relative
        [IO.Directory]::CreateDirectory((Split-Path -Parent $path)) | Out-Null
        $written += $relative
        [IO.File]::WriteAllBytes($path, $changed[$relative])
    }
} catch {
    foreach ($relative in $written) {
        $path = Join-Path $root $relative
        try {
            if ($originals.ContainsKey($relative)) { Copy-Item -LiteralPath $originals[$relative] -Destination $path -Force }
            else { [IO.File]::Delete($path) }
        } catch {
            Write-Warning "Could not roll back $relative. See $backup."
        }
    }
    throw
}
Write-Host "Installed KeyboardTaco in [$Profile]."
Write-Host "Backup: $backup"
Write-Host 'Safely eject the SD card, then start the selected emuMMC profile in Hekate.'
