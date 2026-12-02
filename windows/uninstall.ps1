[CmdletBinding()]
param([string]$Target = (Join-Path $env:ProgramFiles 'WowType'))
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 2.0
try {
    if ($env:OS -ne 'Windows_NT' -or [IntPtr]::Size -ne 8) { throw 'Use 64-bit Windows PowerShell.' }
    $principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
    if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) { throw 'Run as administrator.' }
    $Target = [IO.Path]::GetFullPath($Target).TrimEnd('\')
    if ($Target -match '[ .]($|[\\/])' -or $Target -notmatch '^[A-Za-z]:\\') { throw 'Use an unambiguous local Windows installation directory.' }
    if ($env:SystemRoot -and $Target.StartsWith($env:SystemRoot.TrimEnd('\') + '\', [StringComparison]::OrdinalIgnoreCase)) { throw 'The Windows system directory cannot be used.' }
    foreach ($reserved in @([IO.Path]::GetPathRoot($Target), $env:SystemRoot, $env:ProgramFiles, ${env:ProgramFiles(x86)}, $env:USERPROFILE)) {
        if ($reserved -and $Target -eq $reserved.TrimEnd('\')) { throw "Unsafe target: $Target" }
    }
    $parent = $Target
    while ($parent) {
        if ((Test-Path -LiteralPath $parent) -and ((Get-Item -LiteralPath $parent -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw "Reparse point is not allowed: $parent" }
        $parent = Split-Path -Parent $parent
    }
    $manifest = Join-Path $Target 'SHA256SUMS'
    if (-not (Test-Path -LiteralPath $manifest -PathType Leaf)) { throw 'Installed SHA256SUMS is missing; refusing an unbounded cleanup.' }
    if ((Get-Item -LiteralPath $manifest -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Linked installed manifest is not allowed.' }
    $paths = @()
    $seen = @{}
    foreach ($line in Get-Content -LiteralPath $manifest -Encoding UTF8) {
        if ($line -notmatch '^([a-fA-F0-9]{64})  (.+)$') { throw 'Malformed installed SHA256SUMS.' }
        $hash = $Matches[1]
        $relative = $Matches[2].Replace('/', '\')
        if ($relative -match '(^[\\/]|:|(^|\\)\.\.?($|\\))' -or $relative -match '[<>"|?*\x00-\x1f]|[ .]($|\\)') { throw "Unsafe manifest path: $relative" }
        if ($seen.ContainsKey($relative)) { throw "Duplicate installed manifest path: $relative" }
        $seen[$relative] = $true
        $path = Join-Path $Target $relative
        $ancestor = Split-Path -Parent $path
        while ($ancestor -and $ancestor -ne $Target) {
            if ((Test-Path -LiteralPath $ancestor) -and ((Get-Item -LiteralPath $ancestor -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw "Reparse point is not allowed: $ancestor" }
            $ancestor = Split-Path -Parent $ancestor
        }
        if (Test-Path -LiteralPath $path) {
            $item = Get-Item -LiteralPath $path -Force
            if ($item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw "Unsafe installed file: $path" }
            if ($relative -in @('wowtype.dll', 'wowtype-settings.exe') -and (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -ne $hash) { throw "Installed binary checksum mismatch: $relative. No changes were made." }
        }
        $paths += $path
    }
    foreach ($required in @('wowtype.dll', 'wowtype-settings.exe', 'uninstall.ps1')) {
        if (-not $seen.ContainsKey($required)) { throw "Incomplete installed manifest: $required" }
    }
    $serverKey = 'Registry::HKEY_LOCAL_MACHINE\SOFTWARE\Classes\CLSID\{A895B83F-8F60-4990-A48F-17821E3BC14A}\InprocServer32'
    if ((Test-Path -LiteralPath $serverKey) -and (Get-Item -LiteralPath $serverKey).GetValue('') -ne (Join-Path $Target 'wowtype.dll')) {
        throw 'A different WowType installation owns the COM registration. No changes were made.'
    }
    $settings = Join-Path $Target 'wowtype-settings.exe'
    if (Test-Path -LiteralPath $settings) {
        $p = Start-Process -FilePath $settings -ArgumentList '--disable-input' -Wait -PassThru
        if ($p.ExitCode -ne 0) { throw "Disabling input failed: $($p.ExitCode). No files were removed." }
    }
    $dll = Join-Path $Target 'wowtype.dll'
    if (Test-Path -LiteralPath $dll) {
        $p = Start-Process -FilePath (Join-Path $env:SystemRoot 'System32\regsvr32.exe') -ArgumentList @('/u', '/s', "`"$dll`"") -Wait -PassThru
        if ($p.ExitCode -ne 0) { throw "Unregistering input failed: $($p.ExitCode). No files were removed." }
    }
    $clsid = 'Registry::HKEY_LOCAL_MACHINE\SOFTWARE\Classes\CLSID\{A895B83F-8F60-4990-A48F-17821E3BC14A}'
    if (Test-Path -LiteralPath $clsid) { throw 'COM registration still exists. No files were removed.' }
    $shortcut = Join-Path $env:ProgramData 'Microsoft\Windows\Start Menu\Programs\WowType 设置.lnk'
    if (Test-Path -LiteralPath $shortcut) { [IO.File]::Delete($shortcut) }
    Add-Type -TypeDefinition 'using System; using System.Runtime.InteropServices; public static class WowTypeDeleteOnReboot { [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)] public static extern bool MoveFileEx(string source, string destination, int flags); }'
    $reboot = $false
    foreach ($path in $paths + @($manifest)) {
        if (-not (Test-Path -LiteralPath $path)) { continue }
        $item = Get-Item -LiteralPath $path -Force
        if ($item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw "Unsafe installed file: $path" }
        try { [IO.File]::Delete($path) } catch {
            if (-not [WowTypeDeleteOnReboot]::MoveFileEx($path, $null, 4)) { throw "Cannot remove or schedule removal: $path" }
            $reboot = $true
            Write-Warning "Scheduled removal after restart: $path"
        }
    }
    if (Test-Path -LiteralPath $Target) {
        $directories = @{}
        foreach ($path in $paths) {
            $directory = Split-Path -Parent $path
            while ($directory -and $directory -ne $Target) {
                $directories[$directory] = $true
                $directory = Split-Path -Parent $directory
            }
        }
        $directories.Keys | Sort-Object Length -Descending | ForEach-Object {
            if ((Test-Path -LiteralPath $_ -PathType Container) -and @(Get-ChildItem -LiteralPath $_ -Force).Count -eq 0) { [IO.Directory]::Delete($_, $false) }
        }
        if (@(Get-ChildItem -LiteralPath $Target -Force).Count -eq 0) { [IO.Directory]::Delete($Target, $false) }
    }
    Write-Host 'WowType was unregistered. User configuration and learned words in %LOCALAPPDATA%\WowType were preserved.'
    Write-Host 'Rollback: reinstall the extracted package using install_and_verify.ps1.'
    if ($reboot) { exit 3010 }
    exit 0
} catch {
    Write-Error -ErrorAction Continue $_
    exit 1
}
