# Read-only Windows Search candidate observer

This is a **standalone diagnostic EXE, not a replacement input method or installer**. It does not load or register WowType. It is useful only when the user launches it explicitly on their normal interactive Windows 11 desktop. Do not launch it across desktops or with elevation.

## Scope and privacy

- Exact target: the user-specified PID must identify `%WINDIR%\SystemApps\MicrosoftWindows.Client.CBS_cw5n1h2txyewy\SearchHost.exe`, in the same session, under the same user SID. Both observer and target must be non-elevated. Unknown layouts or denied metadata queries are blocked, not bypassed.
- A query-limited process handle, creation time and session pin the identity. No process memory is read. The observer stops if that identity exits or changes.
- Candidate windows must have the exact final-v5 class `WowTypeCandidateWindow` and belong to that pinned PID. Window class names are checked, but never copied into output. Other processes are not inspected for content.
- Uses public APIs only: bounded `EnumWindows`, target-PID `SetWinEventHook` with **WINEVENT_OUTOFCONTEXT**, window ownership/geometry/style/visibility, layered alpha, DWM cloak metadata, target-thread `GetGUIThreadInfo`, and five `WindowFromPoint` classifications inside the candidate bounds.
- The observer sets **only its own current thread** to verified `PER_MONITOR_AWARE_V2` with a restoring RAII scope. Rectangles and hit-test coordinates are physical screen coordinates in that context. Failure reports `DPI_CONTEXT_BLOCKED`, not an off-screen or hit-test conclusion. Each snapshot includes `GetDpiForWindow` metadata. The cloud self-owned coordinate roundtrip records the actual tested DPI; it does not simulate or prove every high-DPI/multi-monitor layout.
- **Never reads titles, edit values, candidate strings, keyboard input, clipboard, configuration, learning data, files from the target, screenshots or pixels.** Never sends keys, activates windows, injects code, registers a TIP, changes target windows, switches desktops, elevates, or uses undocumented window-band APIs.
- Runtime has no file-writing path. It prints one JSON object to stdout. Redirecting stdout is the user's explicit choice.
- Default 12 seconds; `--seconds` accepts only 1–15. Ctrl+C cancels. Limits: 256 snapshots, 8 candidate HWNDs, 1024 received target events, and at most 4096 callbacks per initial/final desktop enumeration. Exhaustion and dropped counts are reported.
- `--self-test` is a separate current-process-only path. It creates/changes/destroys only its own specifically named test windows. It cannot be combined with `--pid` or any runtime option. Self-tests do not use or claim to test SearchHost.

## User-controlled run

1. Download the workflow artifact and extract it. Check `SHA256SUMS.txt` against the EXE if desired. No installation, Python, administrator rights, or product change is needed.
2. Open a **normal, non-administrator PowerShell** in the extracted directory and run this one-time command. It looks up the current SearchHost PID rather than reusing an old one:

   ```powershell
   .\SearchReadonlyObserver.exe --pid (Get-Process SearchHost).Id --seconds 15 --ack-read-only
   ```

   If multiple instances are returned, the parser rejects extra PID arguments; it does not broaden the target scope. If needed, choose the same-session **SearchHost.exe PID** in Task Manager's Details tab and pass that single number manually, for example `--pid 17120`. A PID can change after a restart; do not assume the example is current.
3. During those 15 seconds, **you** open Start/Search and manually type the fixed, nonprivate test string `nihao` with WowType selected. Do not press Enter or search for private information. Leave the search surface visible briefly so a sample can settle beyond the 140ms candidate animation. The helper does not perform these actions.
4. The helper finishes and prints JSON. You may share that JSON, or choose to redirect stdout yourself. Ctrl+C stops early and reports cancellation when the console remains open.

Do not retry as administrator if blocked. `IDENTITY_BLOCKED`, `DPI_CONTEXT_BLOCKED`, `DESKTOP_BLOCKED`, `EVENT_HOOK_BLOCKED`, `ENUMERATION_BLOCKED`, `TARGET_EXITED_OR_CHANGED` and their numeric errors mean the evidence was not obtained. They are not evidence that WowType emitted no candidate event.

## Reading the evidence correctly

- `candidate_ever_seen=0`: no permitted native candidate HWND was observed. **ROUTE_UNKNOWN** remains mandatory: this cannot distinguish host-owned candidate presentation from a missing anchor, a rejected/failed TSF negotiation, or a transient window missed by observation.
- Native HWND present: the records can distinguish hidden, off-monitor, alpha-zero, cloaked, invalidated, or short-lived window state. A `SETTLED` sample is at least 200ms after discovery; records are best-effort snapshots, not an atomic transaction.
- `WindowFromPoint` is **hit testing, not pixel proof**. It ignores hidden/disabled windows and skips static text controls; layered transparency or a transparent region may permit hits below the candidate. `OTHER` does not, on its own, prove occlusion or a window-band defect. `CANDIDATE` does not prove that candidate text was painted.
- `visible=1` is the Win32 style state and can be true when a window is fully obscured. Nonzero alpha and DWM-uncloaked state do not prove displayed pixels either.
- The observer always reports `route=ROUTE_UNKNOWN`, `pixels=NOT_OBSERVED`, `hit_test_meaning=NOT_PIXEL_OR_BAND_PROOF`. It cannot query a foreign live TSF context or report Search's actual `BeginUIElement(pbShow)` decision. Product-internal numeric lifecycle evidence or a separately authorized visible Win11 validation is needed to establish that branch.
- **Cloud self-test green is not Windows 11 Search acceptance.** Hosted Server 2025 tests verify only this observer's safety contracts, thread-DPI scope, coordinate mapping at the recorded DPI and self-owned HWND metadata.

Exit codes: 0 means the bounded metadata observation ended (also used for an explicitly reported capacity limit), 2 invalid arguments, 20 identity/DPI/desktop/cancellation setup blocked, 21 user cancellation, 22 pinned target exited/changed, 23 event/enumeration/resource blocked. Self-tests return 0/1 for pass/fail.

## Cloud verification

The dedicated `windows-search-readonly-observer.yml` workflow compiles the actual native x64 EXE with MSVC `/W4 /WX`, runs its safety, thread-DPI enter/restore, coordinate-mapping and self-owned visible/hidden/alpha tests, validates JSON, tests the runtime rejection of a non-SearchHost process, and inspects PE imports for prohibited input/capture/injection/desktop-switch APIs. It performs no product preparation, DLL build, registration, installation, or live SearchHost action. The artifact includes the EXE, source commit, self-test JSON, import/header evidence, this README and SHA-256 manifest.

Public API references:

- [IME requirements: ownership and light dismiss](https://learn.microsoft.com/en-us/windows/apps/develop/input/input-method-editor-requirements)
- [WindowFromPoint limitations](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-windowfrompoint)
- [IsWindowVisible is not an occlusion test](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-iswindowvisible)
- [SetWinEventHook out-of-context delivery](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwineventhook)
- [SetThreadDpiAwarenessContext](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setthreaddpiawarenesscontext)
