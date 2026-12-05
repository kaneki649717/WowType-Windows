[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$PayloadRoot,
    [Parameter(Mandatory = $true)][string]$MaterializedInstaller,
    [Parameter(Mandatory = $true)][string]$BaselineInstallerSha256,
    [Parameter(Mandatory = $true)][string]$ArtifactZipDigest,
    [string]$EvidencePath = (Join-Path $env:RUNNER_TEMP 'install-cache-rollback-evidence')
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 2.0
if (Get-Variable -Name PSNativeCommandUseErrorActionPreference -ErrorAction SilentlyContinue) {
    $PSNativeCommandUseErrorActionPreference = $false
}
$script:AssertionCount = 0
$script:TipSha256 = '5109bf3fa1c56685895c61e2f00ad55019afb3974d558b49c72f99d185258ac0'
$script:FaultMarker = 'V5_EXPECTED_AFTER_CACHE_BEFORE_REGISTRATION'

function Assert-Check([bool]$Condition, [string]$Name) {
    $script:AssertionCount++
    if (-not $Condition) { throw "ASSERTION FAILED: $Name" }
    Write-Host "PASS $Name"
}
function Get-Sha256([string]$Path) {
    return (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()
}
function Get-Utf8State([string]$Path) {
    $bytes = [IO.File]::ReadAllBytes($Path)
    $bom = ($bytes.Length -ge 3 -and $bytes[0] -eq 0xEF -and $bytes[1] -eq 0xBB -and $bytes[2] -eq 0xBF)
    $offset = if ($bom) { 3 } else { 0 }
    $encoding = New-Object System.Text.UTF8Encoding($false, $true)
    return [pscustomobject]@{ Text = $encoding.GetString($bytes, $offset, $bytes.Length - $offset); Bom = $bom }
}
function Set-Utf8State([string]$Path, [string]$Text, [bool]$Bom) {
    $encoding = New-Object System.Text.UTF8Encoding($false, $true)
    $body = $encoding.GetBytes($Text)
    if (-not $Bom) { [IO.File]::WriteAllBytes($Path, $body); return }
    $prefix = [byte[]](0xEF, 0xBB, 0xBF)
    $all = New-Object byte[] ($prefix.Length + $body.Length)
    [Array]::Copy($prefix, 0, $all, 0, $prefix.Length)
    [Array]::Copy($body, 0, $all, $prefix.Length, $body.Length)
    [IO.File]::WriteAllBytes($Path, $all)
}
function Set-InstallChecksum([string]$Root, [string]$Digest) {
    $manifest = Join-Path $Root 'SHA256SUMS'
    $state = Get-Utf8State $manifest
    $parts = [regex]::Split($state.Text, '(\r\n|\n|\r)')
    $rowCount = 0
    for ($i = 0; $i -lt $parts.Length; $i += 2) {
        if ($parts[$i] -match '^([a-fA-F0-9]{64})  install\.ps1$') {
            $parts[$i] = $Digest.ToLowerInvariant() + '  install.ps1'
            $rowCount++
        }
    }
    if ($rowCount -ne 1) { throw "Expected exactly one install.ps1 checksum row; found $rowCount." }
    Set-Utf8State $manifest ($parts -join '') $state.Bom
}
function Get-PayloadMap([string]$Root) {
    $fullRoot = [IO.Path]::GetFullPath($Root).TrimEnd('\')
    $manifest = Join-Path $fullRoot 'SHA256SUMS'
    if (-not (Test-Path -LiteralPath $manifest -PathType Leaf)) { throw "Missing SHA256SUMS: $fullRoot" }
    $map = @{}
    foreach ($line in Get-Content -LiteralPath $manifest -Encoding UTF8) {
        if ($line -notmatch '^([a-fA-F0-9]{64})  (.+)$') { throw 'Malformed SHA256SUMS row.' }
        $digest = $Matches[1].ToLowerInvariant()
        $relative = $Matches[2].Replace('/', '\')
        if ($relative -match '(^[\\/]|:|(^|\\)\.\.?($|\\))' -or $relative -match '[<>"|?*\x00-\x1f]|[ .]($|\\)' -or $map.ContainsKey($relative)) {
            throw "Unsafe or duplicate payload path: $relative"
        }
        $path = Join-Path $fullRoot $relative
        $fullPath = [IO.Path]::GetFullPath($path)
        if (-not $fullPath.StartsWith($fullRoot + '\', [StringComparison]::OrdinalIgnoreCase)) { throw "Payload escaped root: $relative" }
        if (-not (Test-Path -LiteralPath $fullPath -PathType Leaf)) { throw "Missing payload file: $relative" }
        $item = Get-Item -LiteralPath $fullPath -Force
        if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Linked payload file: $relative" }
        if ((Get-Sha256 $fullPath) -ne $digest) { throw "SHA256SUMS mismatch: $relative" }
        $map[$relative] = $digest
    }
    foreach ($required in @('wowtype.dll', 'install.ps1', 'install_and_verify.ps1', 'uninstall.ps1', 'data\lexicon.tsv', 'data\s2t.tsv', 'tools\wowtype-check.exe', 'tools\wowtype_core.dll')) {
        if (-not $map.ContainsKey($required)) { throw "Required payload entry missing: $required" }
    }
    return $map
}
function Get-TreeMap([string]$Root) {
    $fullRoot = [IO.Path]::GetFullPath($Root).TrimEnd('\')
    $map = @{}
    foreach ($item in @(Get-ChildItem -LiteralPath $fullRoot -Recurse -Force -File)) {
        if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Unexpected reparse-point file in test tree: $($item.FullName)" }
        $relative = $item.FullName.Substring($fullRoot.Length + 1).Replace('/', '\')
        $map[$relative] = Get-Sha256 $item.FullName
    }
    return $map
}
function Copy-Tree([string]$Source, [string]$Destination) {
    if (Test-Path -LiteralPath $Destination) { throw "Refusing to overwrite test clone: $Destination" }
    New-Item -ItemType Directory -Path $Destination | Out-Null
    foreach ($item in @(Get-ChildItem -LiteralPath $Source -Force)) {
        Copy-Item -LiteralPath $item.FullName -Destination $Destination -Recurse -Force
    }
}
function Assert-TreeOnlyExpectedChanges([string]$Before, [string]$After, [string[]]$Allowed) {
    $left = Get-TreeMap $Before
    $right = Get-TreeMap $After
    if ($left.Count -ne $right.Count) { throw "Clone file count changed: $Before -> $After" }
    foreach ($relative in $left.Keys) {
        if (-not $right.ContainsKey($relative)) { throw "Clone file missing: $relative" }
        if ($Allowed -contains $relative) { continue }
        if ($left[$relative] -ne $right[$relative]) { throw "Unexpected clone mutation: $relative" }
    }
    foreach ($relative in $Allowed) {
        if (-not $left.ContainsKey($relative) -or -not $right.ContainsKey($relative)) { throw "Expected mutable clone file missing: $relative" }
        if ($left[$relative] -eq $right[$relative]) { throw "Expected clone mutation did not occur: $relative" }
    }
}
function Invoke-Installer([string]$Installer, [string]$Target, [string]$LogPath) {
    $powershell = Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
    $oldPreference = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $lines = @(& $powershell -NoProfile -File $Installer -Target $Target 2>&1)
        $exitCode = $LASTEXITCODE
    } finally { $ErrorActionPreference = $oldPreference }
    $output = ($lines | ForEach-Object { $_.ToString() }) -join [Environment]::NewLine
    [IO.File]::WriteAllText($LogPath, $output, (New-Object System.Text.UTF8Encoding($false)))
    return [pscustomobject]@{ ExitCode = $exitCode; Output = $output; Log = $LogPath }
}
function Get-ComServer([string]$Key) {
    if (-not (Test-Path -LiteralPath $Key)) { return $null }
    return [string](Get-Item -LiteralPath $Key).GetValue('')
}
function Assert-MapEqual([hashtable]$Expected, [hashtable]$Actual, [string]$Label) {
    Assert-Check ($Expected.Count -eq $Actual.Count) "$Label tracked-file count preserved"
    foreach ($relative in $Expected.Keys) {
        Assert-Check ($Actual.ContainsKey($relative)) "$Label contains $relative"
        Assert-Check ($Expected[$relative] -eq $Actual[$relative]) "$Label exact SHA256 $relative"
    }
}

if (-not (Test-Path -LiteralPath $PayloadRoot -PathType Container)) { throw "Payload directory missing: $PayloadRoot" }
if (-not (Test-Path -LiteralPath $MaterializedInstaller -PathType Leaf)) { throw "Materialized installer missing: $MaterializedInstaller" }
if ($env:OS -ne 'Windows_NT' -or [IntPtr]::Size -ne 8) { throw 'This fault fixture requires 64-bit Windows.' }
if ((Get-FileHash -LiteralPath $MaterializedInstaller -Algorithm SHA256).Hash -ine $BaselineInstallerSha256) {
    throw 'Installer materializer baseline SHA does not match the build payload.'
}
$payloadBaseline = Get-PayloadMap $PayloadRoot
Assert-Check ($payloadBaseline['wowtype.dll'] -eq $script:TipSha256) 'original packaged TIP SHA256 is unchanged'
Assert-Check (-not (Test-Path -LiteralPath (Join-Path $PayloadRoot 'data\lexicon.tsv.wcache'))) 'build artifact has no pre-existing derived cache'
Assert-Check ($ArtifactZipDigest -eq 'sha256:61631c88ba6f07a41aec28ab94f5de7934e09c90c430db2a4a9d8f4b016d333b') 'pinned original build artifact digest supplied by workflow'

$evidenceRoot = [IO.Path]::GetFullPath($EvidencePath)
New-Item -ItemType Directory -Force -Path $evidenceRoot | Out-Null
$workRoot = Join-Path $env:RUNNER_TEMP ('install-cache-rollback-' + [Guid]::NewGuid().ToString('N'))
$preparedRoot = Join-Path $workRoot 'prepared-payload'
$faultRoot = Join-Path $workRoot 'fault-payload'
New-Item -ItemType Directory -Path $workRoot | Out-Null
Copy-Tree $PayloadRoot $preparedRoot
Copy-Item -LiteralPath $MaterializedInstaller -Destination (Join-Path $preparedRoot 'install.ps1') -Force
Set-InstallChecksum $preparedRoot (Get-Sha256 (Join-Path $preparedRoot 'install.ps1'))
$preparedMap = Get-PayloadMap $preparedRoot
Assert-TreeOnlyExpectedChanges $PayloadRoot $preparedRoot @('install.ps1', 'SHA256SUMS')
Assert-Check ($preparedMap['wowtype.dll'] -eq $script:TipSha256) 'product TIP binary unchanged in corrected package'
Assert-Check (-not (Test-Path -LiteralPath (Join-Path $preparedRoot 'data\lexicon.tsv.wcache'))) 'corrected source package contains no generated cache'

$targetName = 'WowType-Install-Cache-Rollback-' + [Guid]::NewGuid().ToString('N')
$target = Join-Path $env:ProgramFiles $targetName
if (Test-Path -LiteralPath $target) { throw 'Fresh-runner target unexpectedly exists; refusing to overwrite.' }
$localAppData = Join-Path $env:RUNNER_TEMP 'install-cache-rollback-localappdata'
$dataDirectory = Join-Path $env:RUNNER_TEMP 'install-cache-rollback-data'
New-Item -ItemType Directory -Force -Path $localAppData, $dataDirectory | Out-Null
$env:LOCALAPPDATA = $localAppData
$env:WOWTYPE_DATA_DIR = $dataDirectory
$disabledConfig = @(
    'InitialMode=Chinese', 'WindowMode=Same', 'CheckUpdate=False', 'TypingStats=False',
    'DeveloperMode=False', 'Translate=False', 'Voice=False'
)
[IO.File]::WriteAllText((Join-Path $dataDirectory 'wowtype.conf'), (($disabledConfig -join "`n") + "`n"), (New-Object System.Text.UTF8Encoding($false)))
$comKey = 'Registry::HKEY_LOCAL_MACHINE\SOFTWARE\Classes\CLSID\{A895B83F-8F60-4990-A48F-17821E3BC14A}\InprocServer32'
if (Test-Path -LiteralPath $comKey) { throw 'Fresh runner already has WowType COM registration; refusing to alter it.' }

$normalLog = Join-Path $evidenceRoot 'normal-install.log'
$normal = Invoke-Installer (Join-Path $preparedRoot 'install.ps1') $target $normalLog
Assert-Check ($normal.ExitCode -eq 0) 'official corrected installer succeeds once in disposable target'
Assert-Check ($normal.Output.Contains('BUNDLED_LEXICON_CACHE_PREPARED')) 'normal install prepared the bundled cache before registration'
$cachePath = Join-Path $target 'data\lexicon.tsv.wcache'
Assert-Check (Test-Path -LiteralPath $cachePath -PathType Leaf) 'normal target has a derived bundled cache'
$cacheItem = Get-Item -LiteralPath $cachePath -Force
Assert-Check (-not ($cacheItem.Attributes -band [IO.FileAttributes]::ReparsePoint)) 'baseline target cache is a regular file'
$targetManifestMap = Get-PayloadMap $target
$targetManifestSha = Get-Sha256 (Join-Path $target 'SHA256SUMS')
$targetCacheSha = Get-Sha256 $cachePath
$baselineServer = Get-ComServer $comKey
Assert-Check ($baselineServer -eq (Join-Path $target 'wowtype.dll')) 'baseline COM registration points to this isolated target'
$unknownMarker = Join-Path $target 'rollback-unknown.marker'
[IO.File]::WriteAllText($unknownMarker, 'untracked-sentinel:' + [Guid]::NewGuid().ToString('N') + "`n", (New-Object System.Text.UTF8Encoding($false)))
$unknownSha = Get-Sha256 $unknownMarker

Copy-Tree $preparedRoot $faultRoot
$faultInstaller = Join-Path $faultRoot 'install.ps1'
$state = Get-Utf8State $faultInstaller
$callAnchor = 'Invoke-Regsvr32 @(''/s'', "`"$dll`"")'
$callPosition = $state.Text.IndexOf($callAnchor, [StringComparison]::Ordinal)
if ($callPosition -lt 0 -or $state.Text.IndexOf($callAnchor, $callPosition + $callAnchor.Length, [StringComparison]::Ordinal) -ge 0) {
    throw 'Expected exactly one normal install registration call for fault injection.'
}
$faultReplacement = "throw '$script:FaultMarker'"
$faultText = $state.Text.Substring(0, $callPosition) + $faultReplacement + $state.Text.Substring($callPosition + $callAnchor.Length)
Set-Utf8State $faultInstaller $faultText $state.Bom
Set-InstallChecksum $faultRoot (Get-Sha256 $faultInstaller)
$faultMap = Get-PayloadMap $faultRoot
Assert-TreeOnlyExpectedChanges $preparedRoot $faultRoot @('install.ps1', 'SHA256SUMS')
Assert-Check ($faultMap['wowtype.dll'] -eq $script:TipSha256) 'fault clone retains original TIP binary'

$cacheCall = 'Initialize-BundledLexiconCache $stage $payload'
$payloadAppend = "$payload += 'data\lexicon.tsv.wcache'"
$stagePayloadValidation = '[void](Get-Payload $stage)'
$targetMove = 'Move-Item -LiteralPath (Join-Path $stage $relative) -Destination $to'
$registrationFlag = '$registrationAttempted = $true'
$cacheCallPosition = $faultText.IndexOf($cacheCall, [StringComparison]::Ordinal)
$appendPosition = $faultText.IndexOf($payloadAppend, [StringComparison]::Ordinal)
$validatePosition = $faultText.IndexOf($stagePayloadValidation, [StringComparison]::Ordinal)
$movePosition = $faultText.LastIndexOf($targetMove, [StringComparison]::Ordinal)
$registrationFlagPosition = $faultText.IndexOf($registrationFlag, [StringComparison]::Ordinal)
$faultPosition = $faultText.IndexOf($script:FaultMarker, [StringComparison]::Ordinal)
Assert-Check ($validatePosition -ge 0 -and $validatePosition -lt $cacheCallPosition) 'staging payload validates before cache generator'
Assert-Check ($cacheCallPosition -ge 0 -and $cacheCallPosition -lt $appendPosition -and $appendPosition -lt $movePosition) 'generated cache joins local transaction before any target move'
Assert-Check ($movePosition -ge 0 -and $movePosition -lt $registrationFlagPosition -and $registrationFlagPosition -lt $faultPosition) 'fault call executes after target file moves and registration-attempt flag'

$faultLog = Join-Path $evidenceRoot 'faulted-upgrade.log'
$fault = Invoke-Installer $faultInstaller $target $faultLog
Assert-Check ($fault.ExitCode -ne 0) 'faulted official installer exits nonzero'
Assert-Check ($fault.Output.Contains($script:FaultMarker)) 'fault was the requested post-cache/pre-registration injection, not setup or permission failure'
Assert-Check ($fault.Output.Contains('BUNDLED_LEXICON_CACHE_PREPARED')) 'fault run completed cache generation before injected failure'
Assert-Check ($fault.Output.Contains('Installation failed; restoring previous files and registration.')) 'production catch/rollback path ran'
$afterMap = Get-PayloadMap $target
Assert-MapEqual $targetManifestMap $afterMap 'rollback restores every pre-existing manifest-tracked file'
Assert-Check ((Get-Sha256 (Join-Path $target 'SHA256SUMS')) -eq $targetManifestSha) 'rollback restores original target SHA256SUMS bytes'
Assert-Check ((Get-Sha256 $cachePath) -eq $targetCacheSha) 'rollback restores original derived-cache bytes exactly'
Assert-Check ((Get-Sha256 $unknownMarker) -eq $unknownSha) 'rollback leaves unrelated unmanifested marker untouched'
Assert-Check ((Get-ComServer $comKey) -eq $baselineServer) 'rollback restores the baseline COM InprocServer32 path'
$stagingPrefix = $targetName + '.staging-'
$leftoverStage = @(Get-ChildItem -LiteralPath (Split-Path -Parent $target) -Directory -Force | Where-Object { $_.Name.StartsWith($stagingPrefix, [StringComparison]::OrdinalIgnoreCase) })
Assert-Check ($leftoverStage.Count -eq 0) 'completed fault rollback leaves no staging directory'
$oldFiles = @(Get-ChildItem -LiteralPath $target -Recurse -Force -File | Where-Object { $_.Name -like '*.old-*' })
Assert-Check ($oldFiles.Count -eq 0) 'completed rollback leaves no per-file backup debris'

$evidence = [pscustomobject]@{
    result = 'PASS'
    assertions = $script:AssertionCount
    artifactRun = 47507259852
    artifactId = 15927543917
    artifactZipDigest = $ArtifactZipDigest
    baselineTipSha256 = $script:TipSha256
    preparedInstallerSha256 = Get-Sha256 (Join-Path $preparedRoot 'install.ps1')
    baselineInstallerSha256 = $BaselineInstallerSha256.ToLowerInvariant()
    target = $target
    targetTrackedFileCount = $targetManifestMap.Count
    cacheSha256Restored = $targetCacheSha
    unknownMarkerSha256Restored = $unknownSha
    registeredComServerRestored = $baselineServer
    normalInstallExitCode = $normal.ExitCode
    injectedFailureExitCode = $fault.ExitCode
    injectedFaultMarker = $script:FaultMarker
    runtimeTipShaUnchanged = $true
    timeoutChildFailureInjected = $false
    userDataRead = $false
    userDictionaryRead = $false
    fullDllOrRustCoreBuiltHere = $false
    notes = 'Real official installer transaction on disposable Windows runner; fault clone changes only install.ps1 and its checksum row; original DLL unchanged.'
}
[IO.File]::WriteAllText((Join-Path $evidenceRoot 'rollback-evidence.json'), ($evidence | ConvertTo-Json -Depth 5), (New-Object System.Text.UTF8Encoding($false)))
Write-Host "INSTALL_CACHE_ROLLBACK_RESULT=PASS assertions=$script:AssertionCount failure-exit=$($fault.ExitCode)"