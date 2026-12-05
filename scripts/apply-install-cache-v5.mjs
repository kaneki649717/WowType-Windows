// Product installer correction, not an acceptance-probe warmup.
// Prepare only verified bundled data in staging, BEFORE touching the target.
// Then include the derived cache in the existing per-file rollback transaction.
import { edit } from './preview-edit.mjs';
edit('windows/install.ps1', s => {
  s.replace("function Invoke-Regsvr32([string[]]$Arguments) { Invoke-Checked (Join-Path $env:SystemRoot 'System32\\regsvr32.exe') $Arguments }", `function Initialize-BundledLexiconCache([string]$Directory, [string[]]$Payload) {
    # Only execute files already verified by Get-Payload in our own staging tree.
    if ($Payload -notcontains 'tools\\wowtype-check.exe' -or $Payload -notcontains 'tools\\wowtype_core.dll') {
        Write-Warning 'Bundled cache preparation unavailable: packaged core/check tool missing.'
        return $false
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
    $info.Arguments = '--lexicon "' + $lexicon + '" --lm "' + $lm + '" --s2t "' + $conversion + '" --arpa "" --user-dict ""'
    $info.WorkingDirectory = $directory
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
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
            # Only our own child. Target files/registration are still untouched.
            try {
                $process.Kill()
                if (-not $process.WaitForExit(5000)) { Write-Warning 'Cache child still running; preserve staging for manual cleanup.' }
            } catch { Write-Warning 'Cache child termination failed; target was not changed. Staging may need manual cleanup.' }
            throw 'Bundled cache preparation exceeded 30 seconds.'
        }
        $process.WaitForExit()
        [void]$stdout.GetAwaiter().GetResult()
        [void]$stderr.GetAwaiter().GetResult()
        if ($process.ExitCode -ne 0) { throw ('Bundled cache process failed: exit ' + $process.ExitCode) }
        if (-not (Test-Path -LiteralPath $cache -PathType Leaf)) { throw 'Shared bundled cache was not created.' }
        [void](Assert-SafeTarget $cache)
        Write-Host ('BUNDLED_LEXICON_CACHE_PREPARED elapsed-ms=' + $elapsed.ElapsedMilliseconds + ' user-dictionary=NOT_READ tsf-activation=NONE target-not-yet-changed=1')
        return $true
    } finally {
        $elapsed.Stop()
        $process.Dispose()
    }
}
function Invoke-Regsvr32([string[]]$Arguments) { Invoke-Checked (Join-Path $env:SystemRoot 'System32\\regsvr32.exe') $Arguments }`);
  s.replace(`        [void](Get-Payload $stage)
        $conf = Join-Path $env:LOCALAPPDATA 'WowType\\wowtype.conf'`, `        [void](Get-Payload $stage)
        # A generated index is not a distributed manifest input. Track its move,
        # previous version and rollback with the existing file transaction.
        if (Initialize-BundledLexiconCache $stage $payload) {
            $payload += 'data\\lexicon.tsv.wcache'
        }
        $conf = Join-Path $env:LOCALAPPDATA 'WowType\\wowtype.conf'`);
});
console.log('Installer cache materialized: verified staging only; transactional target move; no input/profile prewarming.');
