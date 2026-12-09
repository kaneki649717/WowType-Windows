// Diagnostic-only translation unit. NOT in the ordinary CMake source list.
#include "search_render_diagnostic_runtime_v7.h"
#include "search_render_diagnostic_build_v7.h"
#include <cstring>

#pragma section(".wtdiag", read, write)
#pragma comment(linker, "/SECTION:.wtdiag,RW")
namespace wowtype::tsf::searchdiag::runtime {
// Fully constant-initialized, including while disabled/in a non-Search host.
// No pointers, strings, constructors, relocations, or executable section bytes.
__declspec(allocate(".wtdiag")) Block g_block = {
    {kMagic0, kMagic1, kVersion, sizeof(Header), sizeof(Record), kCapacity,
     0, 0, 0, 0, 0, 0, 0, 0, kAttemptLimit, 0,
     {WOWTYPE_SEARCH_DIAG_BUILD_WORDS}, {}}, {}};
namespace {
volatile LONG identityOnce = 0;
constexpr uint32_t kBuild[8] = {WOWTYPE_SEARCH_DIAG_BUILD_WORDS};
constexpr wchar_t kSearchSuffix[] = L"\\SystemApps\\MicrosoftWindows.Client.CBS_cw5n1h2txyewy\\SearchHost.exe";
}
void initializeSearchIdentity() noexcept {
    PreserveLastError preserve;
    // Never wait on initialization or reset across TIP activation/threads.
    if (InterlockedCompareExchange(&identityOnce, 1, 0) != 0) return;
    wchar_t actual[MAX_PATH]{}, expected[MAX_PATH]{};
    const DWORD actualLength = GetModuleFileNameW(nullptr, actual, MAX_PATH);
    if (!actualLength || actualLength >= MAX_PATH) return;
    const UINT windowsLength = GetSystemWindowsDirectoryW(expected, MAX_PATH);
    if (!windowsLength || windowsLength >= MAX_PATH ||
        windowsLength + _countof(kSearchSuffix) > MAX_PATH) return;
    std::memcpy(expected + windowsLength, kSearchSuffix, sizeof(kSearchSuffix));
    // Exact system path, case-insensitive as Windows path semantics require.
    // No basename-only enable, environment switch, config, file or COM read.
    if (CompareStringOrdinal(actual, -1, expected, -1, TRUE) != CSTR_EQUAL) return;
    FILETIME creation{}, exit{}, kernel{}, user{};
    if (!GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user)) return;
    const uint64_t created = (static_cast<uint64_t>(creation.dwHighDateTime) << 32) | creation.dwLowDateTime;
    if (initialize(g_block, kBuild, GetCurrentProcessId(), created))
        record(g_block, Stage::Identity, S_OK, 0, 0, 0);
}
uint32_t beginShowAttempt() noexcept { return beginAttempt(g_block); }
void render(Stage stage, HRESULT hr, DWORD error, uint32_t attempt, uint32_t bits, uint32_t aux) noexcept {
    PreserveLastError preserve;
    if (!attempt) return;
    record(g_block, stage, hr, error, attempt, bits, aux);
}
void owner(Stage stage, HRESULT hr, uint32_t bits, uint32_t source) noexcept {
    PreserveLastError preserve;
    // Owner reads precede show and may never publish: attempt 0 is deliberately
    // unassociated. Stop even those records at the twelve-show boundary.
    if (readCounter(g_block.header.enabled) != 1 ||
        readCounter(g_block.header.attempts) >= static_cast<LONG>(kAttemptLimit) ||
        readCounter(g_block.header.reserved) >= static_cast<LONG>(kCapacity)) return;
    record(g_block, stage, hr, 0, 0, bits, source);
}
} // namespace wowtype::tsf::searchdiag::runtime
