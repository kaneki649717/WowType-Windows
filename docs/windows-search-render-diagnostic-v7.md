# Search render diagnostic v7: numeric collector boundary

This is temporary diagnostic tooling, **not a fix or a normal release**. The user has to explicitly approve and install a separately identified diagnostic TIP, then manually reproduce the nonprivate `nihao` case once. Do not install or start it automatically, use it across desktops, or replace an access denial with elevation, new ACLs, debug privileges, injection, or policy changes.

## Collector invocation

The final verified diagnostic delivery supplies a user-run wrapper binding the exact DLL SHA-256 and build ID from the same delivery. The standalone native x64 collector also accepts these values explicitly:

```powershell
.\SearchRenderDiagnosticCollector.exe --pid (Get-Process SearchHost).Id --seconds 15 --ack-read-only --expect-tip-sha256 <64-hex-from-this-diagnostic-package> --expect-build-id <64-hex-from-this-diagnostic-package>
```

Use a normal, non-administrator PowerShell on the user's existing interactive desktop. More than one PID, missing acknowledgement, missing/nonhex expectations, arbitrary paths/RVAs/addresses, or combining `--self-test` with target options is rejected. Default and maximum duration are 15 seconds; the accepted range is 1–15. Ctrl+C cancels; there are at most 72 sample pairs. Output is one stdout JSON object, not an automatic file write. Only the user wrapper or explicit redirection chooses an output file. The collector sends no keys, changes no target window and performs no UI automation.

## Exact identity and permitted reads

1. A query-limited handle first pins the selected Search PID, creation FILETIME and same session. The image path must exactly match the system Windows directory plus `SystemApps\MicrosoftWindows.Client.CBS_cw5n1h2txyewy\SearchHost.exe` (case-insensitive). The current and target user SID must match, and neither token may be elevated. Unknown identity or denied token metadata stops the collection.
2. Only after that check does the collector request ordinary `PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ | SYNCHRONIZE`. There is no `PROCESS_ALL_ACCESS`, `SeDebugPrivilege`, process write, remote thread, DLL injection, impersonation, protected-process workaround, or alternate desktop. If normal VM_READ is denied, stop and report the numeric block; do not retry as administrator.
3. The disk image is only the exact installed native Program Files `WowType\wowtype.dll`. It is opened read-only without write/delete sharing, required to be a regular disk file at the exact normalized path and at most 64 MiB, hashed with SHA-256, and matched to the supplied diagnostic DLL hash. Nothing is read from input stores, logs, package private directories or configuration. No arbitrary path can be supplied on the command line.
4. A bounded Toolhelp module enumeration matches only `wowtype.dll` at that exact path; other module metadata is neither retained nor output. The matched base/SizeOfImage and target identity are rechecked. Module addresses do not come from JSON or command-line data.
5. The **only two remote-read sites** read (a) the already parsed and disk-validated PE header range, no more than 4096 bytes, and (b) exactly the 3968-byte `.wtdiag` block inside that same image. No `.text`, heap, stack, strings, private files or surrounding memory is read. Sections must have bounded nonoverlapping ranges, exactly one `.wtdiag`, its fixed VirtualSize 3968, raw size at most 4096, read/write and non-executable/nonshared/nondiscardable artifact flags. Normal loader ImageBase relocation is the only mapped-header normalization.
6. This binding proves **disk SHA + mapped headers + SizeOfImage + numeric schema/build ID**, not byte-for-byte equality of loaded `.text`, not a current-page `VirtualQueryEx` protection/MEM_IMAGE proof, and not pixel rendering. It does not claim to defeat a maliciously self-modifying target or to eliminate every possible unload/reload race. Header/module/creation checks before and after collection, immutable slots, two equal snapshots and fail-closed mismatch reporting narrow ordinary stale-read risks without expanding read authority.

A standard old DLL lacks the diagnostic section/magic/build identity and is rejected, never searched for hidden fields. A mismatch does not cause scanning of other modules, processes or memory.

## Fixed protocol and numeric validation

The shared header is `windows/src/tsf/search_render_diagnostic_v7.h`. Layout is `Header=128`, `Record=40`, `Block=128+96*40=3968`, align 8, standard-layout, trivially copyable and integer-only. Magic words are `0x44525457,0x37474149` (little-endian bytes `WTRDIAG7`), version 1. The fixed section is `.wtdiag`.

A block is initialized only once per loaded diagnostic module. `enabled=0` means not initialized; `-1` means initialization in progress; only a final interlocked `1` publishes the complete header. It is not reset across TIP activation. A show gets attempt 1–12; `0` is reserved for identity/unassociated owner records, never a render attempt. There are 96 append-only slots. Bounded CAS reserves a unique slot; the owning writer fills the ten integer fields and uses `InterlockedExchange(commit,slot+1)` to publish. Slots are never reused or covered by a ring. Off/full/invalid/contended paths preserve Win32 LastError. Saturating `dropped` has at most 96 CAS retries and is only a lower bound under contention, never proof of completeness.

The collector checks all fixed magic/version/size/capacity/build words, target PID and creation time, individual counter bounds, stage-specific aux values and state-mask/phase/attempt bounds. Counters are not treated as an atomic transaction or a completeness proof: a remote copy can see publication in progress. A record is accepted only when both copies have the same physical slot commit and the entire fixed record is byte-for-byte identical. An incomplete record is skipped; a previously accepted immutable slot that changes or disappears is a lifetime mismatch, not silently reused. Once a ready block was observed, readiness or immutable-identity reset is blocked rather than merging stale records. No numeric values bypass range validation into addresses or allocation sizes.

Build ID is SHA-256 of this exact UTF-8 string, lowercase hashes, final newline required:

```text
WowType search render diagnostic v7
base=cb534aaf2171b8e8139dea13dc09ac7c33fbeb16
schema_sha256=<SHA256 of exact shared header bytes>
materializer_sha256=<SHA256 of exact diagnostic materializer bytes>
```

Each consecutive 8 hex digits becomes one numeric `uint32_t` word; this is not a host-endian reinterpret cast. No compile date or source commit hash creates a circular dependency. A final manifest contains build ID/hash/size/section only, never an arbitrary address/RVA read instruction.

## Stage and field meaning

| Stage | Meaning |
|---|---|
| 1 | Identity enabled |
| 2, 3, 4 | Original owner GetWnd, original GetFocus fallback, root resolution |
| 5, 6, 7, 8 | Show entry, ensure-window result, timer result, SetWindowPos result |
| 9, 10, 11, 12 | GetClientRect, CreateHwndRenderTarget, CreateSolidColorBrush, EndDraw |
| 13, 14, 15 | Resource setup, paint terminal, both-first-draw failure |
| 16, 17, 18 | Hide reason, alpha call, IME announcement |

Records contain only slot commit, stage, monotonic tick split into two words, thread ID, attempt, original 32-bit HRESULT, original numeric Win32 error, fixed state bits and fixed aux enum. No key codes, text, candidate values, titles, filenames/paths, configuration, addresses, clipboard data, user history, screenshot or pixels are recorded.

- State bits are values derived from existing product fields **at the diagnostic call site**, not an atomic pre-callback state snapshot. Bit 7 (`Visible`) is **not sampled** by current TIP instrumentation; zero does not prove hidden. No new User32 visibility query is made for that bit.
- Owner `hasFocus` is known only when the original code actually executed `GetFocus`; the view-based route does not make an extra focus call to populate it. Owner records use attempt 0 and are deliberately not falsely associated with a later show across COM reentry.
- PaintTerminal aux is 0 ordinary/WM_PAINT/nested, 1 first reveal pass, 2 second reveal pass. A recorded HRESULT is from its named call; a controlled test error is not evidence of the user's real error.
- Fixed policy is diagnostic-only: no hardware/software/GDI fallback is added, no alpha is forced, no host `BeginUIElement(FALSE)` is bypassed, and no timer/owner/scope strategy is changed by this protocol.

## Cloud verification and nonclaims

The collector preflight compiles the actual native x64 EXE with `/W4 /WX`, including a header-only translation unit without predefined NOMINMAX. It runs own-process-only fixed-section RPM, concurrency/quota/LastError/partial-header/invalid-numeric/immutability/cancellation tests, runtime foreign non-Search rejection and actual PE import/section checks. The separate TIP artifact gate self-tests are also run. The tests do not inspect real SearchHost, execute real D2D, prove an AppContainer permission grant, or observe pixels. They do not make a diagnostic package safe to deliver before the final producer's complete same-source build, ordinary strict ABI/PE and actual installer/cold-input/candidate acceptance gates have passed.

The ordinary installed product remains the baseline until the user explicitly runs the final diagnostic installer. Diagnostic files are temporary and prominently identified; no automatic installation or replacement of the user's running input method is performed by these tools.
