[CmdletBinding()]
param([switch]$Uninstall, [string]$Target = (Join-Path $env:ProgramFiles 'WowType'))
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 2.0
function Invoke-Checked([string]$File, [string[]]$Arguments) {
    $p = Start-Process -FilePath $File -ArgumentList $Arguments -Wait -PassThru
    if ($p.ExitCode -ne 0) { throw "$File failed: exit $($p.ExitCode)" }
}
function Assert-SafeTarget([string]$Path) {
    $full = [IO.Path]::GetFullPath($Path).TrimEnd('\')
    if ($full -match '[ .]($|[\\/])') { throw "Windows path aliases are not allowed: $full" }
    if ($env:OS -eq 'Windows_NT' -and $full -notmatch '^[A-Za-z]:\\') { throw 'Use a local Windows volume.' }
    if ($env:SystemRoot -and $full.StartsWith($env:SystemRoot.TrimEnd('\') + '\', [StringComparison]::OrdinalIgnoreCase)) { throw 'The Windows system directory cannot be used.' }
    foreach ($reserved in @([IO.Path]::GetPathRoot($full), $env:SystemRoot, $env:ProgramFiles, ${env:ProgramFiles(x86)}, $env:USERPROFILE)) {
        if ($reserved -and $full -eq $reserved.TrimEnd('\')) { throw "Unsafe target: $full" }
    }
    $parent = $full
    while ($parent) {
        if ((Test-Path -LiteralPath $parent) -and ((Get-Item -LiteralPath $parent -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw "Reparse point is not allowed: $parent" }
        $parent = Split-Path -Parent $parent
    }
    return $full
}
function Get-Payload([string]$Directory) {
    [void](Assert-SafeTarget $Directory)
    $manifest = Join-Path $Directory 'SHA256SUMS'
    [void](Assert-SafeTarget $manifest)
    if (-not (Test-Path -LiteralPath $manifest -PathType Leaf)) { throw 'Package SHA256SUMS is missing.' }
    $seen = @{}
    $payload = @()
    foreach ($line in Get-Content -LiteralPath $manifest -Encoding UTF8) {
        if ($line -notmatch '^([a-fA-F0-9]{64})  (.+)$') { throw 'Malformed SHA256SUMS entry.' }
        $hash = $Matches[1]
        $relative = $Matches[2].Replace('/', '\')
        if ($relative -match '(^[\\/]|:|(^|\\)\.\.?($|\\))' -or $relative -match '[<>"|?*\x00-\x1f]|[ .]($|\\)' -or $seen.ContainsKey($relative)) { throw "Unsafe or duplicate package path: $relative" }
        $seen[$relative] = $true
        $file = Join-Path $Directory $relative
        [void](Assert-SafeTarget $file)
        if (-not (Test-Path -LiteralPath $file -PathType Leaf)) { throw "Package file is missing: $relative" }
        if ((Get-Item -LiteralPath $file -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Linked payload: $relative" }
        if ((Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -ne $hash) { throw "Checksum mismatch: $relative" }
        $payload += $relative
    }
    foreach ($required in @('wowtype.dll', 'wowtype-settings.exe', 'install.ps1', 'install_and_verify.ps1', 'uninstall.ps1', 'data\lexicon.tsv', 'data\english.txt', 'data\s2t.tsv', 'data\wubi86.tsv')) {
        if (-not $seen.ContainsKey($required)) { throw "Required payload missing: $required" }
    }
    return $payload
}
function Assert-NativePE([string]$File, [int]$ExpectedMachine) {
    $stream = [IO.File]::OpenRead($File)
    $reader = New-Object IO.BinaryReader($stream)
    try {
        if ($stream.Length -lt 64 -or $reader.ReadUInt16() -ne 0x5A4D) { throw "Not a Windows PE: $File" }
        $stream.Position = 60
        $offset = $reader.ReadInt32()
        if ($offset -lt 64 -or $offset -gt $stream.Length - 26) { throw "Invalid PE header: $File" }
        $stream.Position = $offset
        if ($reader.ReadUInt32() -ne 0x4550 -or $reader.ReadUInt16() -ne $ExpectedMachine) { throw "Wrong binary architecture: $File" }
        $stream.Position = $offset + 24
        if ($reader.ReadUInt16() -ne 0x20B) { throw "Expected a native 64-bit PE: $File" }
    } finally { $reader.Dispose() }
}
function Invoke-Regsvr32([string[]]$Arguments) { Invoke-Checked (Join-Path $env:SystemRoot 'System32\regsvr32.exe') $Arguments }

try {
    if ($env:OS -ne 'Windows_NT' -or [IntPtr]::Size -ne 8 -or $env:PROCESSOR_ARCHITECTURE -notin @('AMD64', 'ARM64')) { throw 'Use 64-bit Windows PowerShell on Windows 10/11 x64.' }
    $principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
    if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) { throw 'Run Windows PowerShell as administrator.' }
    $build = [int](Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion').CurrentBuildNumber
    if ($build -lt 17134) { throw 'Windows 10 version 1803 or newer is required.' }
    $Target = Assert-SafeTarget $Target
    if ($Uninstall) {
        $script = Join-Path $Target 'uninstall.ps1'
        if (-not (Test-Path -LiteralPath $script)) { $script = Join-Path $PSScriptRoot 'uninstall.ps1' }
        & $script -Target $Target
        exit $LASTEXITCODE
    }
    $source = [IO.Path]::GetFullPath($PSScriptRoot).TrimEnd('\')
    if ($source -eq $Target) { throw 'Extract the new package into a different folder before installing.' }
    $payload = @(Get-Payload $source)
    $machine = if ($env:PROCESSOR_ARCHITECTURE -eq 'ARM64') { 0xAA64 } else { 0x8664 }
    Assert-NativePE (Join-Path $source 'wowtype.dll') $machine
    Assert-NativePE (Join-Path $source 'wowtype-settings.exe') $machine
    $stamp = (Get-Date -Format 'yyyyMMddHHmmssfff') + '-' + [Guid]::NewGuid().ToString('N').Substring(0, 8)
    $stage = $Target + '.staging-' + $stamp
    New-Item -ItemType Directory -Path $stage | Out-Null
    try {
        foreach ($relative in $payload + @('SHA256SUMS')) {
            $to = Join-Path $stage $relative
            New-Item -ItemType Directory -Force -Path (Split-Path -Parent $to) | Out-Null
            Copy-Item -LiteralPath (Join-Path $source $relative) -Destination $to
        }
        [void](Get-Payload $stage)
        $conf = Join-Path $env:LOCALAPPDATA 'WowType\wowtype.conf'
        if (Test-Path -LiteralPath $conf -PathType Leaf) {
            $backups = Join-Path $env:LOCALAPPDATA 'WowType\backups'
            New-Item -ItemType Directory -Force -Path $backups | Out-Null
            $backupConfig = Join-Path $backups ('wowtype.conf.' + $stamp)
            Copy-Item -LiteralPath $conf -Destination $backupConfig
            Write-Host "Configuration backup: $backupConfig"
        }
        $clsid = 'Registry::HKEY_LOCAL_MACHINE\SOFTWARE\Classes\CLSID\{A895B83F-8F60-4990-A48F-17821E3BC14A}\InprocServer32'
        $oldServer = $null
        if (Test-Path -LiteralPath $clsid) { $oldServer = (Get-Item -LiteralPath $clsid).GetValue('') }
        $files = New-Object 'System.Collections.Generic.List[object]'
        $registrationAttempted = $false
        $shortcutPath = Join-Path $env:ProgramData 'Microsoft\Windows\Start Menu\Programs\WowType 设置.lnk'
        $shortcutBefore = $null
        $shortcutChanged = $false
        $shortcutTemp = $null
        if (Test-Path -LiteralPath $shortcutPath -PathType Leaf) { $shortcutBefore = [IO.File]::ReadAllBytes($shortcutPath) }
        New-Item -ItemType Directory -Force -Path $Target | Out-Null
        try {
            foreach ($relative in $payload + @('SHA256SUMS')) {
                $to = Join-Path $Target $relative
                New-Item -ItemType Directory -Force -Path (Split-Path -Parent $to) | Out-Null
                [void](Assert-SafeTarget (Split-Path -Parent $to))
                if (Test-Path -LiteralPath $to) {
                    $item = Get-Item -LiteralPath $to -Force
                    if ($item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw "Unsafe existing payload: $to" }
                }
                $entry = [pscustomobject]@{ Path = $to; Old = $null; Installed = $false }
                $files.Add($entry)
                if (Test-Path -LiteralPath $to) {
                    $entry.Old = $to + '.old-' + $stamp
                    Move-Item -LiteralPath $to -Destination $entry.Old
                }
                Move-Item -LiteralPath (Join-Path $stage $relative) -Destination $to
                $entry.Installed = $true
            }
            $dll = Join-Path $Target 'wowtype.dll'
            $settings = Join-Path $Target 'wowtype-settings.exe'
            $registrationAttempted = $true
            Invoke-Regsvr32 @('/s', "`"$dll`"")
            Invoke-Checked $settings @('--enable-input')
            if (-not (Test-Path -LiteralPath $clsid) -or (Get-Item -LiteralPath $clsid).GetValue('') -ne $dll) { throw 'COM registration does not point to the installed DLL.' }
            $tip = 'Registry::HKEY_LOCAL_MACHINE\SOFTWARE\Microsoft\CTF\TIP\{A895B83F-8F60-4990-A48F-17821E3BC14A}\LanguageProfile\0x00000804\{8106DB80-2DC6-4558-B368-86D26F78EC68}'
            if (-not (Test-Path -LiteralPath $tip)) { throw 'TSF profile registration is missing.' }
            $folder = Join-Path $env:ProgramData 'Microsoft\Windows\Start Menu\Programs'
            New-Item -ItemType Directory -Force -Path $folder | Out-Null
            $shell = New-Object -ComObject WScript.Shell
            $shortcutTemp = Join-Path $folder ('WowType-settings-' + $stamp + '.lnk')
            $shortcut = $shell.CreateShortcut($shortcutTemp)
            $shortcut.TargetPath = $settings
            $shortcut.WorkingDirectory = $Target
            $shortcut.Save()
            Move-Item -LiteralPath $shortcutTemp -Destination $shortcutPath -Force
            $shortcutChanged = $true
            [void][Runtime.InteropServices.Marshal]::ReleaseComObject($shortcut)
            [void][Runtime.InteropServices.Marshal]::ReleaseComObject($shell)
            $verify = Join-Path $source 'install_and_verify.ps1'
            Invoke-Checked (Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe') @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$verify`"", '-VerifyOnly', '-NoLaunch', '-Target', "`"$Target`"")
        } catch {
            $failure = $_
            Write-Warning 'Installation failed; restoring previous files and registration.'
            if ($registrationAttempted) {
                if (-not $oldServer) {
                    try { Invoke-Checked (Join-Path $Target 'wowtype-settings.exe') @('--disable-input') }
                    catch { Write-Warning "Input-list rollback: $($_.Exception.Message)" }
                }
                try { Invoke-Regsvr32 @('/u', '/s', "`"$(Join-Path $Target 'wowtype.dll')`"") }
                catch { Write-Warning "Registration rollback: $($_.Exception.Message)" }
            }
            for ($i = $files.Count - 1; $i -ge 0; $i--) {
                $entry = $files[$i]
                try {
                    if ($entry.Installed -and (Test-Path -LiteralPath $entry.Path)) { [IO.File]::Delete($entry.Path) }
                    if ($entry.Old -and (Test-Path -LiteralPath $entry.Old)) { Move-Item -LiteralPath $entry.Old -Destination $entry.Path }
                } catch { Write-Warning "Manual file recovery required: $($entry.Path): $($_.Exception.Message)" }
            }
            if ($oldServer -and (Test-Path -LiteralPath $oldServer)) {
                try { Invoke-Regsvr32 @('/s', "`"$oldServer`"") } catch { Write-Warning "Previous registration restore failed: $($_.Exception.Message)" }
            }
            try {
                if ($shortcutChanged) {
                    if ($null -ne $shortcutBefore) { [IO.File]::WriteAllBytes($shortcutPath, $shortcutBefore) }
                    elseif (Test-Path -LiteralPath $shortcutPath -PathType Leaf) { [IO.File]::Delete($shortcutPath) }
                }
                if ($shortcutTemp -and (Test-Path -LiteralPath $shortcutTemp -PathType Leaf)) { [IO.File]::Delete($shortcutTemp) }
            } catch { Write-Warning "Shortcut rollback: $($_.Exception.Message)" }
            throw $failure
        }
        foreach ($entry in $files) {
            if ($entry.Old -and (Test-Path -LiteralPath $entry.Old)) {
                try { [IO.File]::Delete($entry.Old) } catch { Write-Warning "In-use previous file retained: $($entry.Old). Restart its application before removing it." }
            }
        }
        Write-Host "Installed and registered: $Target"
        Write-Host 'Use Win+Space to select WowType. Restart applications using the previous DLL.'
        Write-Host 'Configuration: %LOCALAPPDATA%\WowType\wowtype.conf. User data was preserved.'
    } finally {
        try {
            foreach ($relative in $payload + @('SHA256SUMS')) {
                $path = Join-Path $stage $relative
                if (Test-Path -LiteralPath $path -PathType Leaf) { [IO.File]::Delete($path) }
            }
            if (Test-Path -LiteralPath $stage) {
                Get-ChildItem -LiteralPath $stage -Directory -Recurse | Sort-Object { $_.FullName.Length } -Descending | ForEach-Object {
                    if (@(Get-ChildItem -LiteralPath $_.FullName -Force).Count -eq 0) { [IO.Directory]::Delete($_.FullName, $false) }
                }
                if (@(Get-ChildItem -LiteralPath $stage -Force).Count -eq 0) { [IO.Directory]::Delete($stage, $false) }
            }
        } catch { Write-Warning "Staging cleanup: $stage. $($_.Exception.Message)" }
    }

    exit 0
} catch {
    Write-Error -ErrorAction Continue $_
    exit 1
}
