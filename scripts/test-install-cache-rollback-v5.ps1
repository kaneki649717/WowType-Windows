# Disposable-runner regression: execute the real product installer/rollback,
# changing only the single registration call in a test-only package clone.
[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$PayloadRoot,
    [Parameter(Mandatory=$true)][string]$MaterializedInstaller,
    [Parameter(Mandatory=$true)][string]$BaselineInstallerSha256,
    [Parameter(Mandatory=$true)][string]$ArtifactZipDigest,
    [string]$EvidencePath=(Join-Path $env:RUNNER_TEMP 'install-cache-rollback-evidence')
)
$ErrorActionPreference='Stop'
Set-StrictMode -Version 2.0
if (Get-Variable PSNativeCommandUseErrorActionPreference -ErrorAction SilentlyContinue) { $PSNativeCommandUseErrorActionPreference=$false }
$script:assertions=0
$tipSha='5109bf3fa1c56685895c61e2f00ad55019afb3974d558b49c72f99d185258ac0'
$faultMarker='V5_EXPECTED_AFTER_CACHE_BEFORE_REGISTRATION'
function Check([bool]$ok,[string]$name) {
    ++$script:assertions
    if (-not $ok) { throw "ASSERTION FAILED: $name" }
    Write-Host "PASS $name"
}
function Hash([string]$path) { (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant() }
function ReadUtf8([string]$path) {
    $b=[IO.File]::ReadAllBytes($path)
    $bom=$b.Length -ge 3 -and $b[0] -eq 239 -and $b[1] -eq 187 -and $b[2] -eq 191
    $offset=if($bom){3}else{0}
    $utf8=New-Object Text.UTF8Encoding($false,$true)
    [pscustomobject]@{Text=$utf8.GetString($b,$offset,$b.Length-$offset);Bom=$bom}
}
function WriteUtf8([string]$path,[string]$text,[bool]$bom=$false) {
    $encoding=New-Object Text.UTF8Encoding($bom,$true)
    [IO.File]::WriteAllText($path,$text,$encoding)
}
function UpdateChecksum([string]$root) {
    $path=Join-Path $root 'SHA256SUMS'
    $state=ReadUtf8 $path
    $parts=[regex]::Split($state.Text,'(\r\n|\n|\r)')
    $rows=0
    for($i=0;$i -lt $parts.Length;$i+=2) {
        if($parts[$i] -match '^[a-fA-F0-9]{64}  install\.ps1$') {
            $parts[$i]=(Hash (Join-Path $root 'install.ps1'))+'  install.ps1'
            ++$rows
        }
    }
    if($rows -ne 1){throw "Installer checksum row count=$rows"}
    WriteUtf8 $path ($parts -join '') $state.Bom
}
function Payload([string]$root) {
    $base=[IO.Path]::GetFullPath($root).TrimEnd('\')
    $map=@{}
    foreach($line in Get-Content -LiteralPath (Join-Path $base 'SHA256SUMS') -Encoding UTF8) {
        if($line -notmatch '^([a-fA-F0-9]{64})  (.+)$'){throw 'Malformed manifest row'}
        $digest=$Matches[1].ToLowerInvariant();$name=$Matches[2].Replace('/','\')
        if($name -match '(^[\\/]|:|(^|\\)\.\.?($|\\)|[<>"|?*\x00-\x1f]|[ .]($|\\))' -or $map.ContainsKey($name)){throw "Unsafe/duplicate manifest path: $name"}
        $file=[IO.Path]::GetFullPath((Join-Path $base $name))
        if(-not $file.StartsWith($base+'\',[StringComparison]::OrdinalIgnoreCase)){throw 'Escaping manifest path'}
        if(-not(Test-Path -LiteralPath $file -PathType Leaf)){throw "Missing package file: $name"}
        if((Get-Item -LiteralPath $file -Force).Attributes -band [IO.FileAttributes]::ReparsePoint){throw "Linked payload: $name"}
        if((Hash $file) -ne $digest){throw "Manifest digest mismatch: $name"}
        $map[$name]=$digest
    }
    foreach($required in @('wowtype.dll','install.ps1','install_and_verify.ps1','uninstall.ps1','data\lexicon.tsv','data\s2t.tsv','tools\wowtype-check.exe','tools\wowtype_core.dll')) {
        if(-not $map.ContainsKey($required)){throw "Missing required payload: $required"}
    }
    return $map
}
function Tree([string]$root) {
    $base=[IO.Path]::GetFullPath($root).TrimEnd('\');$map=@{}
    foreach($item in Get-ChildItem -LiteralPath $base -File -Force -Recurse) {
        if($item.Attributes -band [IO.FileAttributes]::ReparsePoint){throw 'Linked test clone file'}
        $map[$item.FullName.Substring($base.Length+1)]=Hash $item.FullName
    }
    return $map
}
function Clone([string]$source,[string]$dest) {
    if(Test-Path -LiteralPath $dest){throw 'Test clone already exists'}
    New-Item -ItemType Directory -Path $dest | Out-Null
    foreach($item in Get-ChildItem -LiteralPath $source -Force){Copy-Item -LiteralPath $item.FullName -Destination $dest -Recurse -Force}
}
function OnlyInstallerChanged([string]$source,[string]$clone) {
    $a=Tree $source;$b=Tree $clone
    Check ($a.Count -eq $b.Count) 'test clone preserves file set'
    foreach($name in $a.Keys) {
        if(-not $b.ContainsKey($name)){throw "Clone missing $name"}
        if($name -in @('install.ps1','SHA256SUMS')) {
            Check ($a[$name] -ne $b[$name]) "test clone deliberately changes $name"
        } elseif($a[$name] -ne $b[$name]){throw "Unexpected clone mutation: $name"}
    }
    Check $true 'all other packaged file bytes remain unchanged'
}
function Install([string]$script,[string]$target,[string]$log) {
    $exe=Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
    $old=$ErrorActionPreference;$ErrorActionPreference='Continue'
    try{$lines=@(& $exe -NoProfile -File $script -Target $target 2>&1);$code=$LASTEXITCODE}finally{$ErrorActionPreference=$old}
    $text=($lines | ForEach-Object{$_.ToString()}) -join [Environment]::NewLine
    WriteUtf8 $log $text
    [pscustomobject]@{Code=$code;Text=$text}
}
function Server([string]$key){if(Test-Path -LiteralPath $key){[string](Get-Item -LiteralPath $key).GetValue('')}else{$null}}

if($env:OS -ne 'Windows_NT' -or [IntPtr]::Size -ne 8){throw 'Requires disposable 64-bit Windows runner'}
$baseline=Payload $PayloadRoot
Check ($baseline['install.ps1'] -eq $BaselineInstallerSha256.ToLowerInvariant()) 'original artifact installer matches source baseline'
Check ($baseline['wowtype.dll'] -eq $tipSha) 'original artifact TIP binary is pinned'
Check ((Hash $MaterializedInstaller) -ne $BaselineInstallerSha256.ToLowerInvariant()) 'only materialized installer differs from baseline'
Check ($ArtifactZipDigest -eq 'sha256:61631c88ba6f07a41aec28ab94f5de7934e09c90c430db2a4a9d8f4b016d333b') 'workflow supplied pinned artifact ZIP digest'
Check (-not(Test-Path -LiteralPath (Join-Path $PayloadRoot 'data\lexicon.tsv.wcache'))) 'original package has no derived cache'
New-Item -ItemType Directory -Path $EvidencePath -Force | Out-Null
$work=Join-Path $env:RUNNER_TEMP ('cache-rollback-'+[Guid]::NewGuid().ToString('N'))
$prepared=Join-Path $work 'prepared';$faultRoot=Join-Path $work 'fault-clone'
New-Item -ItemType Directory -Path $work | Out-Null
Clone $PayloadRoot $prepared
Copy-Item -LiteralPath $MaterializedInstaller -Destination (Join-Path $prepared 'install.ps1') -Force
UpdateChecksum $prepared
$preparedMap=Payload $prepared
OnlyInstallerChanged $PayloadRoot $prepared
Check ($preparedMap['wowtype.dll'] -eq $tipSha) 'corrected installer package uses unchanged production TIP'

# All runtime paths are fresh fixture-owned directories. No user profile data.
$targetName='WowType-Install-Cache-Rollback-'+[Guid]::NewGuid().ToString('N')
$target=Join-Path $env:ProgramFiles $targetName
if(Test-Path -LiteralPath $target){throw 'Refuse to overwrite existing target'}
$local=Join-Path $work 'localappdata';$data=Join-Path $work 'data'
New-Item -ItemType Directory -Path $local,$data | Out-Null
$env:LOCALAPPDATA=$local;$env:WOWTYPE_DATA_DIR=$data
WriteUtf8 (Join-Path $data 'wowtype.conf') "InitialMode=Chinese`nWindowMode=Same`nCheckUpdate=False`nTypingStats=False`nDeveloperMode=False`nTranslate=False`nVoice=False`n"
$key='Registry::HKEY_LOCAL_MACHINE\SOFTWARE\Classes\CLSID\{A895B83F-8F60-4990-A48F-17821E3BC14A}\InprocServer32'
if(Test-Path -LiteralPath $key){throw 'Fresh runner has prior WowType registration; refusing to alter it'}
$normal=Install (Join-Path $prepared 'install.ps1') $target (Join-Path $EvidencePath 'normal-install.log')
Check ($normal.Code -eq 0) 'official installer completed real normal install'
Check ($normal.Text.Contains('BUNDLED_LEXICON_CACHE_PREPARED')) 'official install generated cache before registration'
$cache=Join-Path $target 'data\lexicon.tsv.wcache'
Check (Test-Path -LiteralPath $cache -PathType Leaf) 'normal installed derived cache exists'
Check (-not((Get-Item -LiteralPath $cache -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) 'normal installed cache is regular file'
$generatedCacheSha=Hash $cache
$before=Payload $target;$manifestSha=Hash (Join-Path $target 'SHA256SUMS')
$oldServer=Server $key
Check ($oldServer -eq (Join-Path $target 'wowtype.dll')) 'baseline COM server points to fixture target'
# Unique invalid ASCII bytes are intentional: restoration cannot accidentally
# pass because a freshly rebuilt cache happened to equal the previous cache.
WriteUtf8 $cache ('fixture-owned-old-cache:'+ [Guid]::NewGuid().ToString('N'))
$oldCacheSha=Hash $cache
$marker=Join-Path $target 'rollback-unknown.marker'
WriteUtf8 $marker ('fixture-owned-unknown:'+ [Guid]::NewGuid().ToString('N'))
$unknownSha=Hash $marker

Clone $prepared $faultRoot
$faultInstaller=Join-Path $faultRoot 'install.ps1';$state=ReadUtf8 $faultInstaller
$anchor='Invoke-Regsvr32 @(''/s'', "`"$dll`"")'
$at=$state.Text.IndexOf($anchor,[StringComparison]::Ordinal)
if($at -lt 0 -or $state.Text.IndexOf($anchor,$at+$anchor.Length,[StringComparison]::Ordinal) -ge 0){throw 'Registration fault anchor must be unique'}
# Observe only this test target at the real post-file-moves boundary. All
# rollback code, calls, catch blocks and restoration semantics stay untouched.
$replacement=@'
$testCache = Join-Path $Target 'data\lexicon.tsv.wcache'
            if (-not (Test-Path -LiteralPath $testCache -PathType Leaf)) { throw 'V5_BOUNDARY_MISSING_CACHE' }
            $testCacheHash = (Get-FileHash -LiteralPath $testCache -Algorithm SHA256).Hash.ToLowerInvariant()
            if ($testCacheHash -eq '__OLD_CACHE_SHA__') { throw 'V5_BOUNDARY_CACHE_NOT_REPLACED' }
            $testBackup = @(Get-ChildItem -LiteralPath (Split-Path -Parent $testCache) -File | Where-Object { $_.Name -like 'lexicon.tsv.wcache.old-*' })
            if ($testBackup.Count -ne 1 -or (Get-FileHash -LiteralPath $testBackup[0].FullName -Algorithm SHA256).Hash.ToLowerInvariant() -ne '__OLD_CACHE_SHA__') { throw 'V5_BOUNDARY_OLD_CACHE_NOT_BACKED_UP' }
            if ((Get-FileHash -LiteralPath (Join-Path $Target 'install.ps1') -Algorithm SHA256).Hash -ne (Get-FileHash -LiteralPath (Join-Path $PSScriptRoot 'install.ps1') -Algorithm SHA256).Hash) { throw 'V5_BOUNDARY_INSTALLER_NOT_REPLACED' }
            Write-Host 'V5_TARGET_CACHE_REPLACED_AND_OLD_BACKUP_WITNESSED'
            throw 'V5_EXPECTED_AFTER_CACHE_BEFORE_REGISTRATION'
'@
$replacement=$replacement.Replace('__OLD_CACHE_SHA__',$oldCacheSha)
$faultText=$state.Text.Substring(0,$at)+$replacement+$state.Text.Substring($at+$anchor.Length)
WriteUtf8 $faultInstaller $faultText $state.Bom
UpdateChecksum $faultRoot
$faultMap=Payload $faultRoot
OnlyInstallerChanged $prepared $faultRoot
Check ($faultMap['wowtype.dll'] -eq $tipSha) 'fault clone keeps original production DLL unchanged'
$validate=$faultText.IndexOf('[void](Get-Payload $stage)',[StringComparison]::Ordinal)
$create=$faultText.IndexOf('Initialize-BundledLexiconCache $stage $payload',[StringComparison]::Ordinal)
$append=$faultText.IndexOf('$payload += ''data\lexicon.tsv.wcache''',[StringComparison]::Ordinal)
$move=$faultText.LastIndexOf('Move-Item -LiteralPath (Join-Path $stage $relative) -Destination $to',[StringComparison]::Ordinal)
$flag=$faultText.IndexOf('$registrationAttempted = $true',[StringComparison]::Ordinal)
Check ($validate -ge 0 -and $validate -lt $create -and $create -lt $append -and $append -lt $move) 'staging validates then builds cache and adds local transaction entry before target moves'
Check ($move -ge 0 -and $move -lt $flag -and $flag -lt $at) 'fault boundary follows all target moves and original registration-attempt flag'

$failure=Install $faultInstaller $target (Join-Path $EvidencePath 'faulted-upgrade.log')
Check ($failure.Code -eq 1) 'faulted official installer exits exactly 1'
Check ($failure.Text.Contains($faultMarker)) 'requested fault marker reached rather than setup or permission error'
Check ($failure.Text.Contains('BUNDLED_LEXICON_CACHE_PREPARED')) 'fault run completed real cache generation'
Check ($failure.Text.Contains('V5_TARGET_CACHE_REPLACED_AND_OLD_BACKUP_WITNESSED')) 'new cache and installer installed with old cache backed up before fault'
Check ($failure.Text.Contains('Installation failed; restoring previous files and registration.')) 'unaltered production rollback catch ran'
$after=Payload $target
Check ($before.Count -eq $after.Count) 'rollback restores manifest file count'
foreach($name in $before.Keys){Check ($after.ContainsKey($name) -and $before[$name] -eq $after[$name]) "rollback restores exact SHA256 $name"}
Check ((Hash (Join-Path $target 'SHA256SUMS')) -eq $manifestSha) 'rollback restores target manifest bytes'
Check ((Hash $cache) -eq $oldCacheSha) 'rollback restores exact old sentinel-cache bytes, not generated new cache'
Check ((Hash $marker) -eq $unknownSha) 'unknown marker remains untouched'
Check ((Server $key) -eq $oldServer) 'COM InprocServer32 restores baseline target path'
$stages=@(Get-ChildItem -LiteralPath (Split-Path -Parent $target) -Directory -Force | Where-Object{$_.Name.StartsWith($targetName+'.staging-',[StringComparison]::OrdinalIgnoreCase)})
Check ($stages.Count -eq 0) 'rollback cleaned its staging directory'
$backups=@(Get-ChildItem -LiteralPath $target -File -Force -Recurse | Where-Object{$_.Name -like '*.old-*'})
Check ($backups.Count -eq 0) 'rollback consumed per-file backups cleanly'
$report=[pscustomobject]@{
    result='PASS';assertions=$script:assertions;artifactRun=47507259852;artifactId=15927543917
    artifactZipDigest=$ArtifactZipDigest;tipSha256=$tipSha;baselineInstallerSha256=$BaselineInstallerSha256
    correctedInstallerSha256=(Hash (Join-Path $prepared 'install.ps1'));trackedFileCount=$before.Count
    normalCacheSha256=$generatedCacheSha;restoredSentinelCacheSha256=$oldCacheSha;unknownMarkerSha256=$unknownSha
    restoredComServer=$oldServer;normalInstallExit=$normal.Code;faultExit=$failure.Code;faultMarker=$faultMarker
    timeoutChildHangInjected=$false;newDllOrRustBuildPerformed=$false
    boundary='Real normal install and post-cache/post-file-move fault via one test-only call replacement; original production rollback executed. Fault clone not deliverable.'
}
WriteUtf8 (Join-Path $EvidencePath 'rollback-evidence.json') ($report | ConvertTo-Json -Depth 4)
Write-Host "INSTALL_CACHE_ROLLBACK_RESULT=PASS assertions=$script:assertions failures=0 expected-fault-exit=$($failure.Code)"
exit 0
