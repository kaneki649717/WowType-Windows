param(
    [string]$NativePE = (Join-Path $PSScriptRoot '../../build/windows-msvc/wowtype-settings.exe'),
    [string]$WorkRoot = '/workspace/build-tests'
)
$ErrorActionPreference = 'Stop'
[IO.Directory]::CreateDirectory($WorkRoot) | Out-Null
$installer = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../install.ps1'))
$tokens=$null; $errors=$null
$ast=[System.Management.Automation.Language.Parser]::ParseFile($installer,[ref]$tokens,[ref]$errors)
if($errors.Count){ throw 'Parse failed' }
$helpers=$ast.FindAll({param($n) $n -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $n.Name -eq 'Assert-SafeTarget'},$true)
Invoke-Expression $helpers[0].Extent.Text
$fn=$ast.FindAll({param($n) $n -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $n.Name -eq 'Get-Payload'},$true)
Invoke-Expression $fn[0].Extent.Text
$base=Join-Path $WorkRoot ('payload-'+[guid]::NewGuid().ToString('N'))
[IO.Directory]::CreateDirectory($base) | Out-Null
$files=@('wowtype.dll','wowtype-settings.exe','install.ps1','install_and_verify.ps1','uninstall.ps1','data/lexicon.tsv','data/english.txt','data/s2t.tsv','data/wubi86.tsv')
$lines=@()
foreach($f in $files) {
 $p=Join-Path $base $f
 [IO.Directory]::CreateDirectory((Split-Path -Parent $p)) | Out-Null
 [IO.File]::WriteAllText($p,'fixture-'+$f)
 $lines+=(Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash.ToLower()+'  '+$f
}
$manifest=Join-Path $base 'SHA256SUMS'
function Save-Manifest($entries){ [IO.File]::WriteAllLines($manifest,[string[]]$entries) }
function Expect-Fail($Name,$Entries) {
 Save-Manifest $Entries
 $failed=$false
 try { Get-Payload $base | Out-Null } catch { $failed=$true; Write-Host "PASS rejection: $Name -> $($_.Exception.Message)" }
 if(-not $failed){ throw "Expected rejection: $Name" }
}
Save-Manifest $lines
if(@(Get-Payload $base).Count -ne 9){ throw 'Valid payload count mismatch' }
Write-Host 'PASS: valid complete manifest'
Expect-Fail 'duplicate' ($lines + @($lines[0]))
Expect-Fail 'parent traversal' (@(('0'*64)+'  ../escape')+$lines)
Expect-Fail 'absolute path' (@(('0'*64)+'  /etc/passwd')+$lines)
Expect-Fail 'drive path' (@(('0'*64)+'  C:/escape')+$lines)
Expect-Fail 'missing mandatory data' $lines[0..7]
Expect-Fail 'trailing dot directory alias' (@(('0'*64)+'  data/.. /escape')+$lines)
Expect-Fail 'wildcard file path' (@(('0'*64)+'  data/*.tsv')+$lines)
Expect-Fail 'malformed entry'  (@('invalid')+$lines)
Expect-Fail 'damaged checksum' (@(('0'*64)+'  wowtype.dll')+$lines[1..8])
Expect-Fail 'missing file' (@(('0'*64)+'  absent')+$lines)
Save-Manifest $lines
[IO.File]::WriteAllText((Join-Path $base 'data/lexicon.tsv'),'corrupted')
Expect-Fail 'corrupted data content' $lines
[IO.File]::WriteAllText((Join-Path $base 'data/lexicon.tsv'),'fixture-data/lexicon.tsv')
$linkRoot=$base+'-linked'
New-Item -ItemType SymbolicLink -Path $linkRoot -Target $base | Out-Null
try { Get-Payload $linkRoot | Out-Null; throw 'Root symlink accepted' } catch { if($_.Exception.Message -eq 'Root symlink accepted'){throw}; Write-Host 'PASS rejection: source directory symlink' }
$realData=Join-Path $base 'real-data'
[IO.Directory]::Move((Join-Path $base 'data'),$realData)
New-Item -ItemType SymbolicLink -Path (Join-Path $base 'data') -Target $realData | Out-Null
Expect-Fail 'ancestor directory symlink' $lines
$pe=$ast.FindAll({param($n) $n -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $n.Name -eq 'Assert-NativePE'},$true)
Invoke-Expression $pe[0].Extent.Text
Assert-NativePE $NativePE 0x8664
Write-Host 'PASS: real AMD64 PE accepted'
$failed=$false
try { Assert-NativePE $NativePE 0xAA64 } catch { $failed=$true }
if(-not $failed){ throw 'Wrong architecture accepted' }
Write-Host 'PASS rejection: mismatched PE architecture'
$failed=$false
try { Assert-NativePE '/bin/ls' 0x8664 } catch { $failed=$true }
if(-not $failed){ throw 'ELF accepted as PE' }
Write-Host 'PASS rejection: Linux ELF as native Windows PE'
Write-Host 'PASS: 17 payload/PE validation assertions; no Windows registration or GUI executed.'

