// Apply after install-cache and the rest of the final v5 source assembly.
// Use this running Windows PowerShell's own signed system modules, not an
// inherited PowerShell 7 search result. Never remove a checksum/security gate.
import { edit } from './preview-edit.mjs';
for (const path of ['windows/install.ps1', 'windows/install_and_verify.ps1']) {
  edit(path, s => {
    s.replace("$ErrorActionPreference = 'Stop'\n", `$ErrorActionPreference = 'Stop'
# NSIS may have inherited PSModulePath from PowerShell 7. Import the modules
# matching THIS runtime by absolute system path; no global environment or
# execution-policy changes, no third-party modules, no skipped checks.
foreach ($runtimeModule in @('Microsoft.PowerShell.Management', 'Microsoft.PowerShell.Utility')) {
    $runtimeManifest = $PSHOME + '\\Modules\\' + $runtimeModule + '\\' + $runtimeModule + '.psd1'
    Import-Module -Name $runtimeManifest -Force -ErrorAction Stop
}
`);
  });
}
console.log('Installer runtime modules pinned to own PSHOME; all hash/permission/rollback checks preserved.');
