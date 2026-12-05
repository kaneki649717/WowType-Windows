// Diagnostic TEST-source change only. Never used by product acceptance.
// Keep the original cold sequence, observation instant, saved result and exit.
import { edit } from './preview-edit.mjs';
edit('windows/tests/tsf_cold_start_probe.cpp', s => {
  s.replace('    // Original explicit, separately labelled recovery action. Never overwrites cold.', `    // Additional AFTER-failure observation only: never add time before cold.after,
    // never send a key, clear text, change focus/profile, or overwrite const cold.
    if (!cold && inherited) {
        constexpr ULONGLONG budget = 8000;
        const ULONGLONG start = GetTickCount64();
        unsigned last = 99;
        bool observed = false, blocked = false;
        std::printf("pid=%lu SETTLEMENT_BEGIN original-cold=FAIL max-extra-ms=%llu input-sent=0 profile-switch=0 no-clear=1\\n",
                    GetCurrentProcessId(), budget);
        for (;;) {
            if (!window.isSafeForeground("settlement.observe")) { blocked = true; break; }
            const auto value = window.text(); // The same test-owned initially empty fixed-input edit only.
            const unsigned state = value.empty() ? 0u : value == L"\\u4F60\\u597D" ? 2u : value == L"nihao" ? 1u : 3u;
            const ULONGLONG elapsed = GetTickCount64() - start;
            if (state != last) {
                std::printf("pid=%lu SETTLEMENT_STATE=%u elapsed-ms=%llu length=%zu content=NOT_LOGGED\\n",
                            GetCurrentProcessId(), state, elapsed, value.size());
                last = state;
            }
            if (elapsed >= budget) break; // A result beyond the bound is not counted.
            if (state == 2u) { observed = true; break; }
            pump(static_cast<DWORD>((std::min)(budget - elapsed, static_cast<ULONGLONG>(50))));
        }
        std::printf("pid=%lu SETTLEMENT_RESULT=%s elapsed-ms=%llu ORIGINAL_COLD_RESULT=FAIL original-exit-retained=1 input-sent=0 recovery-switch=0\\n",
                    GetCurrentProcessId(), blocked ? "BLOCKED" : observed ? "EXPECTED_TEXT_OBSERVED_LATE" : "EXPECTED_TEXT_NOT_OBSERVED",
                    GetTickCount64() - start);
    }
    // Original explicit, separately labelled recovery action. Never overwrites cold.`);
});
console.log('POST_FAILURE_OBSERVATION_ONLY=1 ORIGINAL_COLD_RESULT_AND_EXIT_UNCHANGED=1');
