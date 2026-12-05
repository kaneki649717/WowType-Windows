// Standalone timing of public C ABI loading phases from an exact packaged DLL.
// No TSF activation, input, profile switching, user learning data, or text logging.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <filesystem>
#include <string>
#include "wowtype_core.h"
namespace {
std::string utf8(const std::wstring &value) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<size_t>(n), '\0');
    if (n) WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), result.data(), n, nullptr, nullptr);
    return result;
}
template<class T> T api(HMODULE module, const char *name) { return reinterpret_cast<T>(GetProcAddress(module, name)); }
void phase(unsigned round, const char *name, ULONGLONG start, bool okay) {
    std::printf("LOAD_PHASE round=%u phase=%s elapsed-ms=%llu okay=%u\n", round, name, GetTickCount64() - start, okay ? 1u : 0u);
    std::fflush(stdout);
}
}
int wmain(int argc, wchar_t **argv) {
    if (argc != 3) { std::puts("SETUP_FAILURE expected-payload-and-isolated-root"); return 2; }
    const std::filesystem::path root(argv[1]), isolated(argv[2]);
    std::filesystem::create_directories(isolated);
    SetEnvironmentVariableW(L"LOCALAPPDATA", isolated.c_str()); // This dedicated child only.
    // Probe documented exports in at most these three verified packaged modules.
    // Never resolve private addresses or search a host/system module directory.
    HMODULE module = nullptr;
    for (const wchar_t *name : {L"wowtype.dll", L"wowtype_core.dll", L"libwowtype_core.dll"}) {
        const auto dll = root / name;
        if (!std::filesystem::is_regular_file(dll)) continue;
        HMODULE candidate = LoadLibraryExW(dll.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        if (candidate && GetProcAddress(candidate, "wowtype_engine_new")) {
            module = candidate;
            std::printf("LOAD_MODULE basename=%s public-exports-only=1\n", utf8(name).c_str());
            break;
        }
    }
    if (!module) { std::puts("SETUP_FAILURE no-packaged-public-engine-ABI"); return 2; }
    const auto create = api<decltype(&wowtype_engine_new)>(module, "wowtype_engine_new");
    const auto destroy = api<decltype(&wowtype_engine_free)>(module, "wowtype_engine_free");
    const auto english = api<decltype(&wowtype_engine_load_english)>(module, "wowtype_engine_load_english");
    const auto nnlm = api<decltype(&wowtype_engine_load_nnlm)>(module, "wowtype_engine_load_nnlm");
    const auto learning = api<decltype(&wowtype_engine_start_learning)>(module, "wowtype_engine_start_learning");
    if (!create || !destroy || !english || !nnlm || !learning) { std::puts("SETUP_FAILURE required-public-ABI-missing"); return 2; }
    const auto lexicon = root / L"data" / L"lexicon.tsv";
    const auto lm = root / L"data" / L"words.lm";
    const auto en = root / L"data" / L"english.txt";
    const auto neural = root / L"data" / L"nnlm.bin";
    const auto sidecar = std::filesystem::path(lexicon.wstring() + L".wcache");
    std::printf("LOAD_EXPERIMENT no-TSF=1 no-input=1 user-data=NOT_ACCESSED own-isolated-cache=1 initial-adjacent-cache=%u\n", std::filesystem::exists(sidecar) ? 1u : 0u);
    for (unsigned round = 0; round < 2; ++round) {
        const auto total = GetTickCount64();
        auto at = GetTickCount64();
        auto *engine = create(utf8(lexicon.wstring()).c_str(), utf8(lm.wstring()).c_str());
        phase(round, "engine-new-including-lexicon-LM-fuzzy-cache", at, engine != nullptr);
        if (!engine) return 3;
        at = GetTickCount64();
        const int englishResult = english(engine, utf8(en.wstring()).c_str());
        phase(round, "english", at, englishResult >= 0);
        std::printf("LOAD_PHASE round=%u phase=domain skipped=1 absent-in-isolated-data=1\n", round);
        at = GetTickCount64();
        const int neuralResult = nnlm(engine, utf8(neural.wstring()).c_str());
        phase(round, "nnlm", at, neuralResult >= 0);
        const auto store = isolated / (L"learning-" + std::to_wstring(round));
        std::filesystem::create_directories(store);
        at = GetTickCount64();
        const int learningResult = learning(engine, utf8(store.wstring()).c_str());
        phase(round, "learning-thread-start-not-full-load", at, learningResult == 0);
        phase(round, "total-before-original-publication", total, englishResult >= 0 && neuralResult >= 0 && learningResult == 0);
        at = GetTickCount64();
        destroy(engine);
        phase(round, "owned-engine-destruction", at, true);
        std::printf("LOAD_CACHE round=%u adjacent-cache=%u\n", round, std::filesystem::exists(sidecar) ? 1u : 0u);
        if (englishResult < 0 || neuralResult < 0 || learningResult != 0) return 3;
    }
    std::puts("LOAD_TIMING_COMPLETE diagnostic-only=1 runtime-acceptance=NOT_RUN parent-TIP=NOT_ACTIVATED");
    return 0; // Do not explicitly unload a runtime that may own worker threads.
}
