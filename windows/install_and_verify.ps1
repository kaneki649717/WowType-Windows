[CmdletBinding()]
param([string]$Target = (Join-Path $env:ProgramFiles 'WowType'), [switch]$NoLaunch, [switch]$VerifyOnly)
$ErrorActionPreference = 'Stop'
try {
    if ($env:OS -ne 'Windows_NT' -or [IntPtr]::Size -ne 8) { throw 'Use 64-bit Windows PowerShell on Windows 10/11 x64.' }
    if (-not $VerifyOnly) {
        $p = Start-Process -FilePath (Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe') -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$(Join-Path $PSScriptRoot 'install.ps1')`"", '-Target', "`"$Target`"") -Wait -PassThru
        if ($p.ExitCode -ne 0) { throw "Installation failed: $($p.ExitCode). See the previous diagnostics." }
        Write-Host 'Installation and native COM/TSF verification completed successfully.'
        if (-not $NoLaunch) {
            try { Start-Process -FilePath (Join-Path $Target 'wowtype-settings.exe') | Out-Null }
            catch { throw "Installation succeeded, but settings could not be opened. Registration was kept. $($_.Exception.Message)" }
        }
        exit 0
    }
    $Target = [IO.Path]::GetFullPath($Target).TrimEnd('\')
    $dll = Join-Path $Target 'wowtype.dll'
    $settings = Join-Path $Target 'wowtype-settings.exe'
    foreach ($file in @($dll, $settings, (Join-Path $Target 'data\lexicon.tsv'), (Join-Path $Target 'data\s2t.tsv'))) {
        if (-not (Test-Path -LiteralPath $file -PathType Leaf)) { throw "Missing installed file: $file" }
    }
    $clsid = 'Registry::HKEY_LOCAL_MACHINE\SOFTWARE\Classes\CLSID\{A895B83F-8F60-4990-A48F-17821E3BC14A}\InprocServer32'
    if ((Get-Item -LiteralPath $clsid).GetValue('') -ne $dll) { throw 'COM registration points to a different DLL.' }
    $tip = 'Registry::HKEY_LOCAL_MACHINE\SOFTWARE\Microsoft\CTF\TIP\{A895B83F-8F60-4990-A48F-17821E3BC14A}\LanguageProfile\0x00000804\{8106DB80-2DC6-4558-B368-86D26F78EC68}'
    if (-not (Test-Path -LiteralPath $tip)) { throw 'TSF language profile is missing.' }
    $service = [Activator]::CreateInstance([type]::GetTypeFromCLSID([guid]'A895B83F-8F60-4990-A48F-17821E3BC14A'))
    if ($null -eq $service) { throw 'The native TSF COM class could not be instantiated.' }
    [void][Runtime.InteropServices.Marshal]::ReleaseComObject($service)
    Write-Host 'PASS: installed files, COM server path, TSF profile, and COM class creation.'
    Write-Host 'Manual acceptance: Win+Space -> WowType; nihao + Space -> 你好; test emoji, Shift, browser/terminal, mixed-DPI monitors, microphone and translation.'
    Write-Host 'Configuration: %LOCALAPPDATA%\WowType\wowtype.conf. Offline voice/translation models are separate optional downloads.'
    if (-not $NoLaunch) { Start-Process -FilePath $settings | Out-Null }
    exit 0
} catch {
    Write-Error -ErrorAction Continue $_
    exit 1
}
