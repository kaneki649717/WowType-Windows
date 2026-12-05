// Product installer correction, not an acceptance-probe warmup.
// Run after ordinary v5 preparation, or alone against the unchanged installer.
// The existing CLI builds the immutable installed lexicon's shared index before
// registering/enabling the TIP. No TSF activation, key input, or user dictionary.
import { edit } from './preview-edit.mjs';
edit('windows/install.ps1', s => {
  s.replace("function Invoke-Regsvr32([string[]]$Arguments) { Invoke-Checked (Join-Path $env:SystemRoot 'System32\\regsvr32.exe') $Arguments }", `function Initialize-BundledLexiconCache([string]$Directory, [string[]]$Payload) {
    # Only execute files already verified and installed by Get-Payload.
    # Minimal packages without the diagnostic CLI retain ordinary runtime loading.
    if ($Payload -notcontains 'tools\\wowtype-check.exe' -or $Payload -notcontains 'tools\\wowtype_core.dll') {
        Write-Warning 'Bundled cache preparation unavailable: packaged core/check tool missing.'
        return
    }
    $directory = Assert-SafeTarget $Directory
    $check = Join-Path $directory 'tools\\wowtype-check.exe'
    $lexicon = Join-Path $directory 'data\\lexicon.tsv'
    $lm = Join-Path $directory 'data\\words.lm'
    $conversion = Join-Path $directory 'data\\s2t.tsv'
    $cache = $lexicon + '.wcache'
    foreach ($file in @($check, $lexicon, $conversion, $cache)) { [void](Assert-SafeTarget $file) }
    if (Test-Path -LiteralPath $cache) {
        $item = Get-Item -LiteralPath $cache -Force
        if ($item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw 'Unsafe existing bundled lexicon cache; refusing to follow or replace it.'
        }
    }
    $info = New-Object Diagnostics.ProcessStartInfo
    $info.FileName = $check
    # Quotes are explicit because PowerShell 5.1 joins Start-Process arguments.
    $info.Arguments = '--lexicon "' + $lexicon + '" --lm "' + $lm + '" --s2t "' + $conversion + '" --arpa "" --user-dict ""'
    $info.WorkingDirectory = $directory
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    # Do not let an environment variable select any user's private dictionaries.
    foreach ($key in @('WOWTYPE_USER_DICT', 'WOWTYPE_ARPA', 'WOWTYPE_LEXICON', 'WOWTYPE_LM', 'WOWTYPE_S2T')) {
        [void]$info.EnvironmentVariables.Remove($key)
    }
    $process = New-Object Diagnostics.Process
    $process.StartInfo = $info
    $elapsed = [Diagnostics.Stopwatch]::StartNew()
    try {
        if (-not $process.Start()) { throw 'Bundled cache process did not start.' }
        $stdout = $process.StandardOutput.ReadToEndAsync()
        $stderr = $process.StandardError.ReadToEndAsync()
        if (-not $process.WaitForExit(30000)) {
            # Only this function's own child, never another application/TIP.
            try { $process.Kill(); [void]$process.WaitForExit(5000) } catch {}
            throw 'Bundled cache preparation exceeded 30 seconds.'
        }
        $process.WaitForExit()
        [void]$stdout.GetAwaiter().GetResult()
        [void]$stderr.GetAwaiter().GetResult()
        if ($process.ExitCode -ne 0) { throw ('Bundled cache process failed: exit ' + $process.ExitCode) }
        if (-not (Test-Path -LiteralPath $cache -PathType Leaf)) { throw 'Shared bundled cache was not created.' }
        [void](Assert-SafeTarget $cache)
        Write-Host ('BUNDLED_LEXICON_CACHE_PREPARED elapsed-ms=' + $elapsed.ElapsedMilliseconds + ' user-dictionary=NOT_READ tsf-activation=NONE')
    } finally {
        $elapsed.Stop()
        $process.Dispose()
    }
}
function Invoke-Regsvr32([string[]]$Arguments) { Invoke-Checked (Join-Path $env:SystemRoot 'System32\\regsvr32.exe') $Arguments }`);
  s.replace(`            $dll = Join-Path $Target 'wowtype.dll'
            $settings = Join-Path $Target 'wowtype-settings.exe'
            $registrationAttempted = $true;`, 'NOT_USED');
});
