# Cloud acceptance only. Installs this run's diagnostic EXE on a fresh authorized
# GitHub Windows runner. Never launched on the user's machine by the agent.
[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$Payload,
    [Parameter(Mandatory=$true)][string]$Distribution,
    [Parameter(Mandatory=$true)][string]$EvidenceRoot
)
$ErrorActionPreference = 'Stop'
$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) { throw 'BLOCKED: runner lacks installation permission; no elevation bypass' }
$target = Join-Path $env:ProgramFiles 'WowType'
$key = 'Registry::HKEY_LOCAL_MACHINE\SOFTWARE\Classes\CLSID\{A895B83F-8F60-4990-A48F-17821E3BC14A}\InprocServer32'
if ((Test-Path $target) -or (Test-Path $key)) { throw 'Expected fresh runner without WowType' }
$expected = @('wowtype.dll','wowtype-settings.exe','install.ps1','install_and_verify.ps1','uninstall.ps1','README.txt','SOURCE-LICENSE-NOTICE.txt')
$expected += @('lexicon.tsv','english.txt','wubi86.tsv','words.lm','nnlm.bin','s2t.tsv','OPENCC-LICENSE','DATA-LICENSE','DATA-SOURCE.txt','DATA-VERSION','DATA-MANIFEST','DATA-WUBI-LICENSE','DATA-WUBI-AUTHORS','DATA-WUBI-SOURCE.txt') | ForEach-Object { 'data/' + $_ }
$expected += @('wowtype-bench.exe','wowtype-check.exe','wowtype-demo.exe','wowtype-eval.exe','wowtype-lmbuild.exe','wowtype-probe.exe','wowtype-show.exe','wowtype-sync.exe','wowtype-train.exe','wowtype_core.dll','wowtype-windows-harness.exe','wowtype-windows-config-dump.exe','wowtype-windows-typing-test.exe','wowtype-windows-download-test.exe','wowtype-windows-lexicon-pack-test.exe','wowtype-windows-tsf-contract-test.exe') | ForEach-Object { 'tools/' + $_ }
if ($expected.Count -ne 37) { throw 'Acceptance allowlist changed unexpectedly' }
function Get-ContainedRegularFile([string]$Root, [string]$Name) {
    if ([IO.Path]::IsPathRooted($Name) -or $Name.Contains('\') -or $Name.Contains('..') -or $Name.Contains(':')) { throw 'Forbidden manifest path' }
    $base = [IO.Path]::GetFullPath($Root).TrimEnd('\','/') + [IO.Path]::DirectorySeparatorChar
    $full = [IO.Path]::GetFullPath((Join-Path $Root $Name))
    if (-not $full.StartsWith($base,[StringComparison]::OrdinalIgnoreCase)) { throw 'Manifest escaped its fixed root' }
    $item = Get-Item -LiteralPath $full
    if ($item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw 'Expected non-linked regular file' }
    return $full
}
foreach ($root in @($Payload,$Distribution)) {
    $dir = Get-Item -LiteralPath $root
    if (-not $dir.PSIsContainer -or ($dir.Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw 'Artifact root is not a regular directory' }
    if (@(Get-ChildItem -LiteralPath $root -Recurse -Force | Where-Object { $_.Attributes -band [IO.FileAttributes]::ReparsePoint }).Count -ne 0) { throw 'Linked artifact entry rejected' }
}
$files = [Collections.Generic.Dictionary[string,string]]::new([StringComparer]::Ordinal)
foreach ($line in Get-Content -LiteralPath (Join-Path $Payload 'SHA256SUMS')) {
    if ($line -cnotmatch '^([0-9a-f]{64})  ([A-Za-z0-9_./-]+)$') { throw 'Malformed payload checksum row' }
    $digest = $Matches[1]; $name = $Matches[2]
    if ($expected -cnotcontains $name -or $files.ContainsKey($name)) { throw 'Unexpected or duplicate payload entry' }
    $file = Get-ContainedRegularFile $Payload $name
    if ((Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -ine $digest) { throw 'Payload checksum mismatch' }
    $files.Add($name,$digest)
}
if ($files.Count -ne 37 -or @($expected | Where-Object { -not $files.ContainsKey($_) }).Count -ne 0) { throw 'Incomplete exact payload manifest' }
$distributionNames = @('WowType-search-render-DIAGNOSTIC-v7-setup.exe','WowType-search-render-DIAGNOSTIC-v7.zip','DIAGNOSTIC-TIP-METADATA.json')
$dist = [Collections.Generic.Dictionary[string,string]]::new([StringComparer]::Ordinal)
foreach ($line in Get-Content -LiteralPath (Join-Path $Distribution 'DIAGNOSTIC-BINARY-SHA256SUMS')) {
    if ($line -cnotmatch '^([0-9a-f]{64})  ([A-Za-z0-9_.-]+)$') { throw 'Malformed distribution checksum row' }
    $digest = $Matches[1]; $name = $Matches[2]
    if ($distributionNames -cnotcontains $name -or $dist.ContainsKey($name)) { throw 'Unexpected or duplicate distribution entry' }
    if ((Get-FileHash (Get-ContainedRegularFile $Distribution $name) -Algorithm SHA256).Hash -ine $digest) { throw 'Distribution mismatch' }
    $dist.Add($name,$digest)
}
if ($dist.Count -ne 3) { throw 'Incomplete diagnostic distribution' }
$data = Join-Path $EvidenceRoot 'diagnostic-v7-test-data'
New-Item -ItemType Directory -Force -Path $data | Out-Null
$env:WOWTYPE_DATA_DIR = $data
[IO.File]::AppendAllText($env:GITHUB_ENV, "WOWTYPE_DATA_DIR=$data`n", [Text.UTF8Encoding]::new($false))
@('InitialMode=Chinese','WindowMode=Same','CheckUpdate=False','TypingStats=False','DeveloperMode=False','Translate=False','Voice=False') | Set-Content (Join-Path $data 'wowtype.conf') -Encoding utf8
$before = $env:PSModulePath
$info = New-Object Diagnostics.ProcessStartInfo
$info.FileName = Join-Path $Distribution 'WowType-search-render-DIAGNOSTIC-v7-setup.exe'
$info.Arguments = '/S'
$info.UseShellExecute = $false
$p = [Diagnostics.Process]::Start($info)
if (-not $p -or -not $p.WaitForExit(180000)) { throw 'Exact diagnostic setup timed out; no fallback' }
"DIAGNOSTIC_SETUP_EXIT=$($p.ExitCode) PARENT_MODULE_PATH_UNCHANGED=$($before -ceq $env:PSModulePath)" | Tee-Object (Join-Path $EvidenceRoot 'diag-install.txt')
if ($p.ExitCode -ne 0) { throw 'Actual diagnostic EXE failed' }
foreach ($entry in $files.GetEnumerator()) {
    if ((Get-FileHash (Get-ContainedRegularFile $target $entry.Key) -Algorithm SHA256).Hash -ine $entry.Value) { throw 'EXE-installed payload differs' }
}
$hash = (Get-FileHash (Join-Path $target 'wowtype.dll') -Algorithm SHA256).Hash.ToLowerInvariant()
$meta = Get-Content (Join-Path $Distribution 'DIAGNOSTIC-TIP-METADATA.json') -Raw | ConvertFrom-Json
if ($meta.result -ne 'DIAGNOSTIC_PE_SECTION_PASS' -or $hash -cne $meta.tipSha256 -or $meta.buildId -cnotmatch '^[0-9a-f]{64}$' -or $meta.diagnosticExecutable -ne $false -or $meta.diagnosticVirtualBytes -ne 3968) { throw 'Exact diagnostic identity/section rejected' }
if ((Get-Item $key).GetValue('') -ine (Join-Path $target 'wowtype.dll')) { throw 'Wrong COM registration' }
if (-not (Test-Path (Join-Path $target 'data\lexicon.tsv.wcache') -PathType Leaf) -or -not (Test-Path (Join-Path $target 'uninstall.exe') -PathType Leaf)) { throw 'Cache or uninstaller missing' }
"DIAGNOSTIC_INSTALLED_HASHES=PASS count=$($files.Count) TIP_SHA256=$hash BUILD_ID=$($meta.buildId)" | Tee-Object -Append (Join-Path $EvidenceRoot 'diag-install.txt')
