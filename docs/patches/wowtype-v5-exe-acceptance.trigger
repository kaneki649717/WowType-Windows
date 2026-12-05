Exact final setup executable acceptance request — 2026-12-05

Producer source: 435e480149f0c7b3a1a67de1fca7fb74c267cf5b
Producer run: 47515498902
Confirmed completed build job: 145660829165 (success)
Confirmed completed original Windows input job: 145664052055 (success)

The exact producer artifacts now exist and are unexpired:
- internal-final-v5-installer-and-archive / 15930987656
  artifact ZIP SHA256 4259fa4e895c57a0a0c2de896454c5a498b3d306cb47743f83aaea1b08654cbc
- internal-final-v5-native-payload / 15931676445

Execute only the unchanged, checksummed setup EXE on a fresh disposable runner.
No fallback installation through an extracted script may stand in for EXE success.
Verify installed file hashes, bundled index, COM path, and original cold/UI tests.
Do not change product source, publish a Release, merge main, or install on the
user machine. Windows 11 Start/Search pixels remain NOT_TESTED.
