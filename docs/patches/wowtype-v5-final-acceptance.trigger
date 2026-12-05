Final v5 verification revision 2 — 2026-12-05

Previous producer 435e480 / run47515498902 passed complete source/core/full-feature
build, ABI155, PE, data manifest, original three-round cold input and four UI routes.
Its real EXE revealed a separate module-discovery failure under a PS7 parent.

Confirmed without changing EXE c5cd69508b29d60e88ba6fa7c8f3d55d118ab96c14c73b7f230bd4f400aa4225:
run47519023877 inherited module path exits1 before installation; removing only
that child environment variable lets the same binary install (exit0).
Inner trace run47518482240 identifies Get-FileHash command discovery as the cause.

Product correction scripts/apply-installer-runtime-v5.mjs imports only the actual
running PowerShell's own system modules by absolute PSHOME paths. It does not
change global/user module paths, policy, identity, permissions or integrity gates.
The corrected EXE with original inherited PS7 environment passed run47519196671:
exit0, exact 37 installed payload hashes, unchanged TIP, original cold and all four UI.

Freeze this complete source and rerun all gates from one source. The final native
job must execute the actual new setup EXE, not an extracted-script fallback, and
check every installed file hash before three original fresh-input rounds and four
candidate routes. No diagnostic observation/transcripts belong in the product.

Ranking source remains 10c5031b: ng351/那个first/年糕56 confirmed by run47515257078;
real Rust/C ABI/learning/privacy/cold regressions retained. Unknown stays NO_LEARN.
Do not merge main, publish a Release, auto-install the user machine or claim live
Windows11 Start/Search pixels were verified.
