// Standalone opt-in collector: exact Search identity, exact installed TIP hash,
// validated PE headers and the sole fixed .wtdiag block. NO other remote reads.
// --self-test can inspect/write ONLY this process's dedicated diagnostic block.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <tlhelp32.h>
#include <shlobj.h>
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <limits>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#include "../src/tsf/search_render_diagnostic_v7.h"
namespace sd = wowtype::tsf::searchdiag;
static_assert(sizeof(void*) == 8, "native x64 collector only");
#pragma section(".wtdiag", read, write)
__declspec(allocate(".wtdiag")) sd::Block gSelfDiagnosticBlock{};
namespace {
constexpr uint64_t kMaxImage = 64ull * 1024 * 1024;
constexpr size_t kMaxHeaders = 4096;
constexpr wchar_t kSearchSuffix[] = L"\\SystemApps\\MicrosoftWindows.Client.CBS_cw5n1h2txyewy\\SearchHost.exe";
volatile LONG gCancelled = 0;
struct Handle {
    HANDLE h = nullptr;
    Handle() = default;
    explicit Handle(HANDLE value) : h(value) {}
    ~Handle() { if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    void reset(HANDLE value = nullptr) { if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h); h = value; }
};
bool samePath(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}
bool allowedSearchPath(const std::wstring& actual, const std::wstring& systemWindows) {
    return !systemWindows.empty() && samePath(actual, systemWindows + kSearchSuffix);
}
uint64_t ft(const FILETIME& value) { return (static_cast<uint64_t>(value.dwHighDateTime) << 32) | value.dwLowDateTime; }
uint64_t combine(uint32_t lo, uint32_t hi) { return (static_cast<uint64_t>(hi) << 32) | lo; }
BOOL WINAPI cancelHandler(DWORD event) {
    if (event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT && event != CTRL_CLOSE_EVENT) return FALSE;
    InterlockedExchange(&gCancelled, 1); return TRUE;
}
bool cancelled() { return InterlockedCompareExchange(&gCancelled, 0, 0) != 0; }
int hexDigit(wchar_t c) {
    if (c >= L'0' && c <= L'9') return c - L'0';
    if (c >= L'a' && c <= L'f') return c - L'a' + 10;
    if (c >= L'A' && c <= L'F') return c - L'A' + 10;
    return -1;
}
bool hex64(const wchar_t* text, std::array<uint32_t, 8>& words, std::string& canonical) {
    if (!text || std::wcslen(text) != 64) return false;
    canonical.clear(); words.fill(0);
    for (size_t i = 0; i < 64; ++i) {
        const int digit = hexDigit(text[i]); if (digit < 0) return false;
        words[i / 8] = (words[i / 8] << 4) | static_cast<uint32_t>(digit);
        canonical.push_back("0123456789abcdef"[digit]);
    }
    return std::any_of(words.begin(), words.end(), [](uint32_t w) { return w != 0; });
}
bool decimal(const wchar_t* text, uint64_t max, uint64_t& result) {
    if (!text || !*text) return false;
    uint64_t value = 0;
    for (const wchar_t* p = text; *p; ++p) {
        if (*p < L'0' || *p > L'9') return false;
        const uint64_t digit = static_cast<uint64_t>(*p - L'0');
        if (digit > max || value > (max - digit) / 10) return false;
        value = value * 10 + digit;
    }
    result = value; return true;
}
struct Options {
    DWORD pid = 0;
    unsigned seconds = 15;
    bool selfTest = false;
    std::string tipHash, buildHex;
    std::array<uint32_t, 8> buildWords{};
};
bool parse(int argc, wchar_t** argv, Options& o) {
    if (argc == 2 && std::wcscmp(argv[1], L"--self-test") == 0) { o.selfTest = true; return true; }
    bool gotPid = false, gotHash = false, gotBuild = false, gotSeconds = false, gotAck = false;
    for (int i = 1; i < argc; ++i) {
        const wchar_t* option = argv[i];
        if (std::wcscmp(option, L"--ack-read-only") == 0 && !gotAck) { gotAck = true; continue; }
        if (i + 1 >= argc) return false;
        if (std::wcscmp(option, L"--pid") == 0 && !gotPid) {
            uint64_t n = 0; if (!decimal(argv[++i], MAXDWORD, n) || !n) return false;
            o.pid = static_cast<DWORD>(n); gotPid = true;
        } else if (std::wcscmp(option, L"--seconds") == 0 && !gotSeconds) {
            uint64_t n = 0; if (!decimal(argv[++i], 15, n) || n < 1) return false;
            o.seconds = static_cast<unsigned>(n); gotSeconds = true;
        } else if (std::wcscmp(option, L"--expect-tip-sha256") == 0 && !gotHash) {
            std::array<uint32_t, 8> ignored{};
            if (!hex64(argv[++i], ignored, o.tipHash)) return false; gotHash = true;
        } else if (std::wcscmp(option, L"--expect-build-id") == 0 && !gotBuild) {
            if (!hex64(argv[++i], o.buildWords, o.buildHex)) return false; gotBuild = true;
        } else return false;
    }
    return gotPid && gotHash && gotBuild && gotAck;
}
bool processTimes(HANDLE process, uint64_t& creation, DWORD& error) {
    FILETIME a{}, b{}, c{}, d{};
    if (!GetProcessTimes(process, &a, &b, &c, &d)) { error = GetLastError(); return false; }
    creation = ft(a); return creation != 0;
}
bool token(HANDLE process, std::vector<BYTE>& user, bool& elevated, DWORD& error) {
    Handle h;
    if (!OpenProcessToken(process, TOKEN_QUERY, &h.h)) { error = GetLastError(); return false; }
    TOKEN_ELEVATION elevation{}; DWORD needed = 0;
    if (!GetTokenInformation(h.h, TokenElevation, &elevation, sizeof(elevation), &needed)) { error = GetLastError(); return false; }
    elevated = elevation.TokenIsElevated != 0;
    GetTokenInformation(h.h, TokenUser, nullptr, 0, &needed);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || needed < sizeof(TOKEN_USER) || needed > 65536) { error = ERROR_INVALID_DATA; return false; }
    user.resize(needed);
    if (!GetTokenInformation(h.h, TokenUser, user.data(), needed, &needed)) { error = GetLastError(); return false; }
    return IsValidSid(reinterpret_cast<const TOKEN_USER*>(user.data())->User.Sid) != FALSE;
}
struct Identity {
    Handle query, memory;
    DWORD pid = 0, session = 0, error = 0;
    uint64_t creation = 0;
    bool open(DWORD target, bool selfOnly) {
        if (!target || (selfOnly && target != GetCurrentProcessId())) { error = ERROR_ACCESS_DENIED; return false; }
        pid = target;
        DWORD ownSession = 0;
        if (!ProcessIdToSessionId(GetCurrentProcessId(), &ownSession) || !ProcessIdToSessionId(pid, &session)) { error = GetLastError(); return false; }
        if (session != ownSession) { error = ERROR_ACCESS_DENIED; return false; }
        query.reset(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid));
        if (!query.h) { error = GetLastError(); return false; }
        if (!processTimes(query.h, creation, error)) return false;
        if (!selfOnly) {
            wchar_t image[32768]{}; DWORD count = static_cast<DWORD>(std::size(image));
            wchar_t windows[MAX_PATH + 1]{};
            if (!QueryFullProcessImageNameW(query.h, 0, image, &count)) { error = GetLastError(); return false; }
            const UINT length = GetSystemWindowsDirectoryW(windows, static_cast<UINT>(std::size(windows)));
            if (!length || length >= std::size(windows) || !allowedSearchPath(std::wstring(image, count), std::wstring(windows))) { error = ERROR_ACCESS_DENIED; return false; }
            std::vector<BYTE> a, b; bool ours = false, theirs = false;
            if (!token(GetCurrentProcess(), a, ours, error) || !token(query.h, b, theirs, error)) return false;
            if (ours || theirs || !EqualSid(reinterpret_cast<const TOKEN_USER*>(a.data())->User.Sid,
                reinterpret_cast<const TOKEN_USER*>(b.data())->User.Sid)) { error = ERROR_ACCESS_DENIED; return false; }
        }
        // No foreign non-Search process reaches the VM_READ handle request.
        memory.reset(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ | SYNCHRONIZE, FALSE, pid));
        if (!memory.h) { error = GetLastError(); return false; }
        uint64_t second = 0;
        return processTimes(memory.h, second, error) && second == creation && current();
    }
    bool current() const {
        if (!query.h || !memory.h || WaitForSingleObject(query.h, 0) != WAIT_TIMEOUT || WaitForSingleObject(memory.h, 0) != WAIT_TIMEOUT) return false;
        DWORD nowSession = 0, ignored = 0; uint64_t a = 0, b = 0;
        return GetProcessId(query.h) == pid && GetProcessId(memory.h) == pid && ProcessIdToSessionId(pid, &nowSession) && nowSession == session &&
            processTimes(query.h, a, ignored) && processTimes(memory.h, b, ignored) && a == creation && b == creation;
    }
};
struct Layout {
    uint32_t imageSize = 0, headerBytes = 0, diagnosticRva = 0, ntOffset = 0, sectionEntry = 0;
};
template<class T> bool load(const std::vector<BYTE>& data, size_t at, T& value) {
    if (at > data.size() || sizeof(T) > data.size() - at) return false;
    std::memcpy(&value, data.data() + at, sizeof(T)); return true;
}
bool peLayout(const std::vector<BYTE>& data, uint64_t fileBytes, Layout& layout) {
    IMAGE_DOS_HEADER dos{}; IMAGE_NT_HEADERS64 nt{};
    if (!load(data, 0, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < static_cast<LONG>(sizeof(dos))) return false;
    const size_t at = static_cast<size_t>(dos.e_lfanew);
    if (at > kMaxHeaders || !load(data, at, nt) || nt.Signature != IMAGE_NT_SIGNATURE || nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        nt.FileHeader.SizeOfOptionalHeader != sizeof(IMAGE_OPTIONAL_HEADER64) || nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
        !nt.FileHeader.NumberOfSections || nt.FileHeader.NumberOfSections > 32 || !nt.OptionalHeader.SizeOfImage || nt.OptionalHeader.SizeOfImage > kMaxImage ||
        nt.OptionalHeader.SizeOfHeaders > kMaxHeaders || nt.OptionalHeader.SizeOfHeaders > data.size() || nt.OptionalHeader.SizeOfHeaders > fileBytes) return false;
    const size_t sections = at + sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER) + nt.FileHeader.SizeOfOptionalHeader;
    if (sections > nt.OptionalHeader.SizeOfHeaders || static_cast<size_t>(nt.FileHeader.NumberOfSections) * sizeof(IMAGE_SECTION_HEADER) > nt.OptionalHeader.SizeOfHeaders - sections) return false;
    unsigned matches = 0;
    std::vector<std::pair<uint64_t, uint64_t>> ranges;
    for (unsigned i = 0; i < nt.FileHeader.NumberOfSections; ++i) {
        IMAGE_SECTION_HEADER s{}; const size_t entry = sections + static_cast<size_t>(i) * sizeof(s);
        if (!load(data, entry, s)) return false;
        const uint64_t span = std::max(s.Misc.VirtualSize, s.SizeOfRawData);
        if (s.VirtualAddress < nt.OptionalHeader.SizeOfHeaders || static_cast<uint64_t>(s.VirtualAddress) + span > nt.OptionalHeader.SizeOfImage ||
            (s.SizeOfRawData && (s.PointerToRawData < nt.OptionalHeader.SizeOfHeaders || static_cast<uint64_t>(s.PointerToRawData) + s.SizeOfRawData > fileBytes))) return false;
        for (const auto& r : ranges) if (span && r.second && s.VirtualAddress < r.first + r.second && r.first < static_cast<uint64_t>(s.VirtualAddress) + span) return false;
        ranges.emplace_back(s.VirtualAddress, span);
        if (std::memcmp(s.Name, sd::kSectionName, 8) != 0) continue;
        ++matches;
        if (s.Misc.VirtualSize != sizeof(sd::Block) || s.SizeOfRawData > 4096 ||
            (s.Characteristics & (IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE)) != (IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE) ||
            (s.Characteristics & (IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_SHARED | IMAGE_SCN_MEM_DISCARDABLE))) return false;
        layout.diagnosticRva = s.VirtualAddress; layout.sectionEntry = static_cast<uint32_t>(entry);
    }
    if (matches != 1) return false;
    layout.imageSize = nt.OptionalHeader.SizeOfImage; layout.headerBytes = nt.OptionalHeader.SizeOfHeaders; layout.ntOffset = static_cast<uint32_t>(at);
    return layout.headerBytes >= sizeof(IMAGE_DOS_HEADER) && layout.headerBytes <= 4096;
}
std::wstring expectedTipPath() {
    PWSTR path = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_ProgramFiles, 0, nullptr, &path)) || !path) return {};
    const std::wstring result = std::wstring(path) + L"\\WowType\\wowtype.dll"; CoTaskMemFree(path); return result;
}
struct DiskImage {
    Handle file;
    Layout layout;
    std::vector<BYTE> headers;
    std::string hash;
    DWORD error = 0;
    bool open(const std::wstring& path) {
        // No FILE_SHARE_WRITE/DELETE: keep this exact image stable while binding.
        file.reset(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
        if (file.h == INVALID_HANDLE_VALUE) { error = GetLastError(); return false; }
        LARGE_INTEGER length{};
        if (GetFileType(file.h) != FILE_TYPE_DISK || !GetFileSizeEx(file.h, &length) || length.QuadPart < 64 || static_cast<uint64_t>(length.QuadPart) > kMaxImage) { error = ERROR_INVALID_DATA; return false; }
        wchar_t final[32768]{};
        const DWORD n = GetFinalPathNameByHandleW(file.h, final, static_cast<DWORD>(std::size(final)), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (!n || n >= std::size(final)) { error = GetLastError(); return false; }
        std::wstring canonical(final, n); if (canonical.rfind(L"\\\\?\\", 0) == 0) canonical.erase(0, 4);
        if (!samePath(canonical, path)) { error = ERROR_ACCESS_DENIED; return false; }
        BCRYPT_ALG_HANDLE algorithm = nullptr; BCRYPT_HASH_HANDLE hasher = nullptr;
        struct CryptoCleanup { BCRYPT_ALG_HANDLE& a; BCRYPT_HASH_HANDLE& h; ~CryptoCleanup() { if (h) BCryptDestroyHash(h); if (a) BCryptCloseAlgorithmProvider(a, 0); } } cleanup{algorithm, hasher};
        DWORD objectBytes = 0, returned = 0;
        if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0 ||
            BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objectBytes), sizeof(objectBytes), &returned, 0) < 0 || !objectBytes || objectBytes > 65536) { error = ERROR_INVALID_DATA; return false; }
        std::vector<BYTE> object(objectBytes), chunk(65536);
        if (BCryptCreateHash(algorithm, &hasher, object.data(), objectBytes, nullptr, 0, 0) < 0) { error = ERROR_INVALID_DATA; return false; }
        uint64_t total = 0;
        for (;;) {
            DWORD got = 0;
            if (!ReadFile(file.h, chunk.data(), static_cast<DWORD>(chunk.size()), &got, nullptr)) { error = GetLastError(); return false; }
            if (!got) break;
            total += got;
            if (total > kMaxImage || BCryptHashData(hasher, chunk.data(), got, 0) < 0) { error = ERROR_INVALID_DATA; return false; }
        }
        std::array<BYTE, 32> digest{};
        if (total != static_cast<uint64_t>(length.QuadPart) || BCryptFinishHash(hasher, digest.data(), static_cast<ULONG>(digest.size()), 0) < 0) { error = ERROR_INVALID_DATA; return false; }
        hash.clear(); for (BYTE b : digest) { hash.push_back("0123456789abcdef"[b >> 4]); hash.push_back("0123456789abcdef"[b & 15]); }
        LARGE_INTEGER zero{};
        if (!SetFilePointerEx(file.h, zero, nullptr, FILE_BEGIN)) { error = GetLastError(); return false; }
        headers.resize(static_cast<size_t>(std::min<uint64_t>(kMaxHeaders, total)));
        DWORD got = 0;
        if (!ReadFile(file.h, headers.data(), static_cast<DWORD>(headers.size()), &got, nullptr) || got != headers.size()) { error = ERROR_INVALID_DATA; return false; }
        if (!peLayout(headers, total, layout)) { error = ERROR_BAD_EXE_FORMAT; return false; }
        headers.resize(layout.headerBytes); return true;
    }
};
struct Module { uintptr_t base = 0; uint32_t size = 0; };
enum class ModuleResult { Found, Missing, Blocked };
ModuleResult moduleFor(const Identity& id, const std::wstring& expected, Module& result, DWORD& error) {
    if (!id.current()) { error = ERROR_INVALID_HANDLE; return ModuleResult::Blocked; }
    Handle snapshot;
    for (unsigned tries = 0; tries < 2; ++tries) {
        snapshot.reset(CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, id.pid));
        if (snapshot.h != INVALID_HANDLE_VALUE) break;
        error = GetLastError(); if (error != ERROR_BAD_LENGTH) return ModuleResult::Blocked;
    }
    if (snapshot.h == INVALID_HANDLE_VALUE) return ModuleResult::Blocked;
    MODULEENTRY32W entry{}; entry.dwSize = sizeof(entry);
    if (!Module32FirstW(snapshot.h, &entry)) { error = GetLastError(); return ModuleResult::Blocked; }
    unsigned matches = 0, count = 0;
    do {
        if (++count > 1024) { error = ERROR_BUFFER_OVERFLOW; return ModuleResult::Blocked; }
        if (!samePath(entry.szModule, L"wowtype.dll")) continue;
        if (!samePath(entry.szExePath, expected) || ++matches != 1 || !entry.modBaseAddr || !entry.modBaseSize || entry.modBaseSize > kMaxImage) { error = ERROR_INVALID_DATA; return ModuleResult::Blocked; }
        result.base = reinterpret_cast<uintptr_t>(entry.modBaseAddr); result.size = entry.modBaseSize;
    } while (Module32NextW(snapshot.h, &entry));
    if (GetLastError() != ERROR_NO_MORE_FILES || !id.current()) { error = GetLastError(); return ModuleResult::Blocked; }
    return matches ? ModuleResult::Found : ModuleResult::Missing;
}
bool headerEquals(std::vector<BYTE> actual, std::vector<BYTE> expected, const Layout& layout) {
    const size_t imageBase = layout.ntOffset + sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER) + offsetof(IMAGE_OPTIONAL_HEADER64, ImageBase);
    if (actual.size() != expected.size() || imageBase > actual.size() || sizeof(uint64_t) > actual.size() - imageBase) return false;
    // The loader may replace ImageBase. No other mapped header byte is ignored.
    std::fill_n(actual.begin() + imageBase, sizeof(uint64_t), BYTE{0});
    std::fill_n(expected.begin() + imageBase, sizeof(uint64_t), BYTE{0});
    return actual == expected;
}
struct Reader {
    const Identity& identity;
    Module module;
    const DiskImage& disk;
    DWORD error = 0;
    uint64_t headerReads = 0, blockReads = 0;
    bool bounds() const {
        return module.base && module.size == disk.layout.imageSize && module.base <= std::numeric_limits<uintptr_t>::max() - module.size &&
            disk.layout.headerBytes <= 4096 && disk.layout.headerBytes == disk.headers.size() && disk.layout.diagnosticRva >= disk.layout.headerBytes &&
            static_cast<uint64_t>(disk.layout.diagnosticRva) + sizeof(sd::Block) <= module.size;
    }
    // The ONLY two remote-read call sites. Addresses never come from CLI/JSON.
    bool headers() {
        if (!bounds() || !identity.current()) { error = ERROR_INVALID_DATA; return false; }
        std::vector<BYTE> actual(disk.layout.headerBytes); SIZE_T read = 0;
        ++headerReads;
        if (!ReadProcessMemory(identity.memory.h, reinterpret_cast<const void*>(module.base), actual.data(), actual.size(), &read) || read != actual.size()) { error = GetLastError(); return false; }
        if (!headerEquals(actual, disk.headers, disk.layout) || !identity.current()) { error = ERROR_BAD_EXE_FORMAT; return false; }
        return true;
    }
    bool block(sd::Block& out) {
        if (!bounds() || !identity.current()) { error = ERROR_INVALID_DATA; return false; }
        SIZE_T read = 0; ++blockReads;
        if (!ReadProcessMemory(identity.memory.h, reinterpret_cast<const void*>(module.base + disk.layout.diagnosticRva), &out, sizeof(out), &read) || read != sizeof(out)) { error = GetLastError(); return false; }
        if (!identity.current()) { error = ERROR_INVALID_HANDLE; return false; }
        return true;
    }
};
enum class PairResult { Ready, NotReady, Unstable, InvalidHeader, InvalidRecord };
bool immutableHeaderEqual(const sd::Header& a, const sd::Header& b) {
    return a.magic0 == b.magic0 && a.magic1 == b.magic1 && a.version == b.version && a.headerBytes == b.headerBytes && a.recordBytes == b.recordBytes &&
        a.capacity == b.capacity && a.pid == b.pid && a.creationLo == b.creationLo && a.creationHi == b.creationHi && a.enabled == b.enabled &&
        a.attemptLimit == b.attemptLimit && a.flags == b.flags && std::memcmp(a.buildIdWords, b.buildIdWords, sizeof(a.buildIdWords)) == 0 &&
        std::memcmp(a.reservedZero, b.reservedZero, sizeof(a.reservedZero)) == 0;
}
bool validHeader(const sd::Header& h, DWORD pid, uint64_t creation, const std::array<uint32_t, 8>& build) {
    if (h.enabled != 1 || h.magic0 != sd::kMagic0 || h.magic1 != sd::kMagic1 || h.version != sd::kVersion || h.headerBytes != sizeof(sd::Header) ||
        h.recordBytes != sizeof(sd::Record) || h.capacity != sd::kCapacity || h.attemptLimit != sd::kAttemptLimit || h.flags || h.pid != pid ||
        combine(h.creationLo, h.creationHi) != creation || h.reserved < 0 || h.reserved > 96 || h.committed < 0 || h.committed > 96 ||
        h.dropped < 0 || h.attempts < 0 || h.attempts > 12 || std::memcmp(h.buildIdWords, build.data(), sizeof(h.buildIdWords))) return false;
    for (uint32_t zero : h.reservedZero) if (zero) return false;
    return true;
}
PairResult analyze(const sd::Block& a, const sd::Block& b, DWORD pid, uint64_t creation,
                   const std::array<uint32_t, 8>& build, std::array<bool, sd::kCapacity>& seen,
                   std::vector<sd::Record>& accepted, uint64_t& unstable, bool priorReady = false) {
    if (a.header.enabled == 0 || a.header.enabled == -1 || b.header.enabled == 0 || b.header.enabled == -1)
        return priorReady ? PairResult::InvalidHeader : PairResult::NotReady;
    if (!immutableHeaderEqual(a.header, b.header)) {
        if (priorReady) return PairResult::InvalidHeader;
        ++unstable; return PairResult::Unstable;
    }
    if (!validHeader(a.header, pid, creation, build) || !validHeader(b.header, pid, creation, build)) return PairResult::InvalidHeader;
    for (size_t i = 0; i < sd::kCapacity; ++i) {
        const auto& x = a.records[i]; const auto& y = b.records[i];
        if (seen[i]) {
            const auto prior = std::find_if(accepted.begin(), accepted.end(), [i](const sd::Record& record) {
                return record.commit == static_cast<LONG>(i + 1);
            });
            // A published slot has one lifetime owner: no disappearance, reuse or mutation.
            if (prior == accepted.end() || std::memcmp(&x, &*prior, sizeof(x)) || std::memcmp(&y, &*prior, sizeof(y)))
                return PairResult::InvalidRecord;
            continue;
        }
        if (x.commit == 0 || y.commit == 0) continue;
        if (x.commit != static_cast<LONG>(i + 1) || y.commit != static_cast<LONG>(i + 1)) return PairResult::InvalidRecord;
        if (std::memcmp(&x, &y, sizeof(x))) { ++unstable; continue; }
        if (!x.tid || !sd::validFields(x.stage, x.attempt, x.stateBits, x.aux)) return PairResult::InvalidRecord;
        // RPM does not atomically snapshot header and records. A writer can publish
        // after the header was copied; counter relationships cannot reject that race.
        if (i >= static_cast<size_t>(std::max(a.header.reserved, b.header.reserved))) { ++unstable; continue; }
        if (accepted.size() >= sd::kCapacity) return PairResult::InvalidRecord;
        accepted.push_back(y); seen[i] = true;
    }
    return PairResult::Ready;
}
void emitError(const char* result, DWORD error) {
    std::printf("{\"schema\":1,\"result\":\"%s\",\"win32_error\":%lu,\"route\":\"UNKNOWN\",\"pixels\":\"NOT_OBSERVED\",\"raw_input\":\"NOT_READ\"}\n", result, error);
}
struct Budget {
    uint64_t deadline = 0;
    bool allows(uint64_t now, bool stop, unsigned pairs) const { return !stop && now < deadline && pairs < 72; }
};
void output(const char* result, const Identity& id, const Options& options, uint64_t start, unsigned pairs,
            const Reader* reader, const std::vector<sd::Record>& rows, uint64_t unstable, LONG dropped, bool ready, DWORD error) {
    std::ostringstream s;
    s << "{\"schema\":1,\"result\":\"" << result << "\",\"target_pid\":" << id.pid << ",\"session\":" << id.session
      << ",\"creation_filetime\":" << id.creation << ",\"elapsed_ms\":" << GetTickCount64() - start
      << ",\"expected_build_id\":\"" << options.buildHex << "\",\"expected_tip_sha256\":\"" << options.tipHash
      << "\",\"module_binding\":\"DISK_SHA_HEADER_SIZE_BUILDID_ONLY_TEXT_NOT_READ\",\"diagnostic_ready\":" << ready
      << ",\"sample_pairs\":" << pairs << ",\"unstable_records_skipped\":" << unstable << ",\"writer_dropped\":" << dropped
      << ",\"header_range_max_bytes\":4096,\"diagnostic_range_bytes\":" << sizeof(sd::Block)
      << ",\"header_read_calls\":" << (reader ? reader->headerReads : 0) << ",\"diagnostic_read_calls\":" << (reader ? reader->blockReads : 0)
      << ",\"win32_error\":" << error << ",\"route\":\"UNKNOWN\",\"pixels\":\"NOT_OBSERVED\",\"raw_input\":\"NOT_READ\",\"records\":[";
    for (size_t i = 0; i < rows.size(); ++i) {
        const auto& r = rows[i]; if (i) s << ',';
        s << "{\"commit\":" << r.commit << ",\"stage\":" << r.stage << ",\"tick_ms\":" << combine(r.tickLo, r.tickHi)
          << ",\"tid\":" << r.tid << ",\"attempt\":" << r.attempt << ",\"hr\":" << r.hr << ",\"win32\":" << r.win32
          << ",\"state\":" << r.stateBits << ",\"aux\":" << r.aux << '}';
    }
    s << "]}"; std::puts(s.str().c_str());
}
int collect(const Options& options) {
    Identity id;
    if (!id.open(options.pid, false)) { emitError("IDENTITY_OR_READ_PERMISSION_BLOCKED", id.error); return 20; }
    const std::wstring tip = expectedTipPath();
    DiskImage disk;
    if (tip.empty() || !disk.open(tip)) { emitError("DIAGNOSTIC_IMAGE_BLOCKED", disk.error); return 20; }
    if (disk.hash != options.tipHash) { emitError("TIP_HASH_MISMATCH", ERROR_INVALID_DATA); return 20; }
    if (!SetConsoleCtrlHandler(cancelHandler, TRUE)) { emitError("CANCELLATION_SETUP_BLOCKED", GetLastError()); return 20; }
    struct Cleanup { ~Cleanup() { SetConsoleCtrlHandler(cancelHandler, FALSE); } } cleanup;
    const uint64_t start = GetTickCount64(); const Budget budget{start + options.seconds * 1000ull};
    std::vector<sd::Record> rows; rows.reserve(sd::kCapacity); std::array<bool, sd::kCapacity> seen{};
    uint64_t unstable = 0; unsigned pairs = 0; LONG dropped = 0; bool ready = false, bound = false;
    Module module; Reader reader{id, module, disk}; DWORD error = 0; const char* result = "DIAGNOSTIC_NOT_SEEN"; int code = 0;
    while (budget.allows(GetTickCount64(), cancelled(), pairs)) {
        if (!id.current()) { result = "TARGET_EXITED_OR_CHANGED"; code = 22; break; }
        Module now;
        const auto found = moduleFor(id, tip, now, error);
        if (found == ModuleResult::Blocked) { result = "MODULE_QUERY_BLOCKED"; code = 20; break; }
        if (found == ModuleResult::Missing) {
            if (bound) { result = "MODULE_EXITED_OR_CHANGED"; code = 22; break; }
        } else {
            if ((bound && (now.base != module.base || now.size != module.size)) || now.size != disk.layout.imageSize) { result = "MODULE_SIZE_OR_IDENTITY_MISMATCH"; code = 20; break; }
            if (!bound) { module = now; reader.module = now; bound = true; }
            if (!reader.headers()) { result = "MAPPED_HEADER_OR_PERMISSION_BLOCKED"; error = reader.error; code = 20; break; }
            sd::Block a{}, b{};
            if (!reader.block(a) || !reader.block(b) || !reader.headers()) { result = "BOUNDED_READ_BLOCKED"; error = reader.error; code = 20; break; }
            Module after;
            if (moduleFor(id, tip, after, error) != ModuleResult::Found || after.base != module.base || after.size != module.size) { result = "MODULE_EXITED_OR_CHANGED"; code = 22; break; }
            const auto status = analyze(a, b, id.pid, id.creation, options.buildWords, seen, rows, unstable, ready);
            if (status == PairResult::InvalidHeader || status == PairResult::InvalidRecord) { result = status == PairResult::InvalidHeader ? "DIAGNOSTIC_SCHEMA_OR_BUILDID_BLOCKED" : "INVALID_NUMERIC_RECORD_BLOCKED"; code = 20; break; }
            if (status == PairResult::Ready) { ready = true; dropped = b.header.dropped; result = "OBSERVATION_COMPLETE"; }
        }
        ++pairs;
        const uint64_t nowTick = GetTickCount64();
        if (nowTick >= budget.deadline) break;
        WaitForSingleObject(id.query.h, static_cast<DWORD>(std::min<uint64_t>(250, budget.deadline - nowTick)));
    }
    if (cancelled()) { result = "CANCELLED"; code = 21; }
    output(result, id, options, start, pairs, bound ? &reader : nullptr, rows, unstable, dropped, ready, error);
    return code;
}
struct Tests {
    unsigned count = 0, failed = 0;
    void check(bool value, const char* name) { ++count; if (!value) ++failed; std::printf("{\"test\":\"%s\",\"pass\":%u}\n", name, value ? 1u : 0u); }
};
void copyBlock(sd::Block& out, const sd::Block& in) { std::memcpy(&out, &in, sizeof(out)); }
int selfTests() {
    Tests t;
    t.check(sizeof(sd::Block) == 3968 && sizeof(sd::Record) == 40 && sizeof(sd::Header) == 128, "FIXED_INTEGER_LAYOUT");
    const std::wstring systemWindows = L"C:\\Windows", search = systemWindows + kSearchSuffix;
    t.check(allowedSearchPath(search, systemWindows), "EXACT_SYSTEM_SEARCH_PATH_ACCEPTED");
    t.check(!allowedSearchPath(std::wstring(L"C:\\Users\\diagnostic\\Windows") + kSearchSuffix, systemWindows), "PRIVATE_WINDOWS_PATH_SPOOF_REJECTED");
    t.check(!allowedSearchPath(search + L".bak", systemWindows) && !allowedSearchPath(search + L"\\", systemWindows), "SEARCH_SUFFIX_MUST_BE_EXACT");
    std::array<uint32_t, 8> words{}; std::string canonical;
    const wchar_t* hex = L"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    t.check(hex64(hex, words, canonical) && words[0] == 0x01234567 && words[1] == 0x89abcdef && canonical.size() == 64, "SHA_BUILD_WORD_MAPPING");
    t.check(!hex64(L"../arbitrary-path", words, canonical) && !hex64(L"0000000000000000000000000000000000000000000000000000000000000000", words, canonical), "CLI_HASH_REJECTS_PATH_AND_ZERO");
    hex64(hex, words, canonical);
    wchar_t arg0[] = L"collector", arg1[] = L"--self-test", arg2[] = L"--pid", arg3[] = L"1";
    wchar_t* bad[] = {arg0, arg1, arg2, arg3}; Options badOptions;
    t.check(!parse(4, bad, badOptions), "SELF_TEST_FOREIGN_TARGET_OVERRIDE_REJECTED");
    uint64_t n = 0;
    t.check(!decimal(L"4294967296", MAXDWORD, n) && !decimal(L"-1", MAXDWORD, n) && !decimal(L"16", 15, n), "INTEGER_OVERFLOW_AND_DURATION_LIMIT");
    const Budget budget{100};
    t.check(budget.allows(99, false, 0) && !budget.allows(100, false, 0) && !budget.allows(99, true, 0) && !budget.allows(99, false, 72), "TIME_CANCEL_SAMPLE_CAP");
    InterlockedExchange(&gCancelled, 0); cancelHandler(CTRL_C_EVENT); t.check(cancelled(), "CTRL_C_FLAG"); InterlockedExchange(&gCancelled, 0);
    Identity foreign;
    t.check(!foreign.open(GetCurrentProcessId() == 1 ? 2 : 1, true) && !foreign.memory.h && !foreign.query.h, "SELF_TEST_REJECTS_FOREIGN_BEFORE_OPEN");
    sd::Block local{}; uint32_t build[8]{}; std::copy(words.begin(), words.end(), build);
    SetLastError(12345);
    t.check(sd::beginAttempt(local) == 0 && !sd::record(local, sd::Stage::Identity, S_OK, 0, 0, 0) && GetLastError() == 12345, "OFF_WRITER_DOES_NOT_CHANGE_LASTERROR");
    SetLastError(12345);
    const bool initialized = sd::initialize(local, build, 7, 9) && GetLastError() == 12345;
    SetLastError(12345);
    t.check(initialized && !sd::initialize(local, build, 7, 9) && GetLastError() == 12345, "INITIALIZE_ONCE_ORDERED_ENABLE");
    bool attempts = true;
    for (unsigned i = 1; i <= 12; ++i) {
        SetLastError(12345); const auto attempt = sd::beginAttempt(local);
        attempts = attempts && attempt == i && GetLastError() == 12345;
    }
    SetLastError(12345);
    t.check(attempts && sd::beginAttempt(local) == 0 && local.header.attempts == 12 && GetLastError() == 12345, "ATTEMPT_LIMIT_NO_RESET_OR_WRAP");
    const auto rejectsWriter = [&](uint32_t attempt, uint32_t bits, uint32_t aux) {
        const LONG reserved = local.header.reserved;
        SetLastError(12345);
        const bool rejected = !sd::record(local, sd::Stage::EndDraw, S_OK, 0, attempt, bits, aux);
        return rejected && GetLastError() == 12345 && local.header.reserved == reserved;
    };
    t.check(rejectsWriter(0, 0, 0), "INVALID_RENDER_ATTEMPT_PRESERVES_LASTERROR");
    t.check(rejectsWriter(1, sd::state(0, 5, 0), 0), "INVALID_PHASE_PRESERVES_LASTERROR");
    t.check(rejectsWriter(1, 0, 1), "INVALID_AUX_PRESERVES_LASTERROR");
    std::array<bool, sd::kCapacity> seen{}; std::vector<sd::Record> accepted; uint64_t unstable = 0;
    SetLastError(12345);
    t.check(sd::record(local, sd::Stage::EndDraw, static_cast<HRESULT>(0x8899000cL), 0, 1, sd::state(sd::HasTarget, 1, 0)) && GetLastError() == 12345, "FIXED_NUMERIC_RECORD_WRITTEN");
    sd::Block a{}, b{}; copyBlock(a, local); copyBlock(b, local);
    t.check(analyze(a, b, 7, 9, words, seen, accepted, unstable) == PairResult::Ready && accepted.size() == 1 && accepted[0].hr == static_cast<int32_t>(0x8899000cL), "DOUBLE_COMMITTED_COPY_ACCEPTS_EXACT_HRESULT");
    t.check(analyze(a, b, 7, 9, words, seen, accepted, unstable) == PairResult::Ready && accepted.size() == 1, "APPEND_ONLY_SLOT_NOT_DUPLICATED");
    a.records[0].hr = b.records[0].hr = E_FAIL;
    t.check(analyze(a, b, 7, 9, words, seen, accepted, unstable, true) == PairResult::InvalidRecord, "STABLE_CROSS_PAIR_BODY_MUTATION_BLOCKED");
    copyBlock(a, local); copyBlock(b, local); b.records[0].commit = 0;
    t.check(analyze(a, b, 7, 9, words, seen, accepted, unstable, true) == PairResult::InvalidRecord, "SEEN_COMMIT_DISAPPEARS_IN_ONE_COPY_BLOCKED");
    a.records[0].commit = 0;
    t.check(analyze(a, b, 7, 9, words, seen, accepted, unstable, true) == PairResult::InvalidRecord, "SEEN_COMMIT_DISAPPEARS_IN_BOTH_COPIES_BLOCKED");
    copyBlock(a, local); copyBlock(b, local); accepted.clear();
    t.check(analyze(a, b, 7, 9, words, seen, accepted, unstable, true) == PairResult::InvalidRecord, "SEEN_SLOT_MISSING_ACCEPTED_RECORD_BLOCKED");
    seen.fill(false); b.records[0].hr = E_FAIL;
    t.check(analyze(a, b, 7, 9, words, seen, accepted, unstable) == PairResult::Ready && accepted.empty() && unstable == 1, "CHANGING_BODY_SKIPPED_NOT_OUTPUT");
    copyBlock(b, a); b.records[0].commit = 0;
    t.check(analyze(a, b, 7, 9, words, seen, accepted, unstable) == PairResult::Ready && accepted.empty(), "INCOMPLETE_SLOT_SKIPPED");
    copyBlock(a, local); copyBlock(b, local); a.header.committed = b.header.committed = 0;
    t.check(analyze(a, b, 7, 9, words, seen, accepted, unstable) == PairResult::Ready && accepted.size() == 1, "PUBLISHED_COMMIT_BEFORE_COUNTER_INCREMENT_ACCEPTED");
    seen.fill(false); accepted.clear(); copyBlock(a, local); copyBlock(b, local); a.header.reserved = 0;
    t.check(analyze(a, b, 7, 9, words, seen, accepted, unstable) == PairResult::Ready && accepted.size() == 1, "OLDER_RESERVED_SNAPSHOT_WITH_NEW_COMMIT_ACCEPTED");
    seen.fill(false); accepted.clear(); a.header.reserved = b.header.reserved = 0;
    const auto priorUnstable = unstable;
    t.check(analyze(a, b, 7, 9, words, seen, accepted, unstable) == PairResult::Ready && accepted.empty() && unstable == priorUnstable + 1, "UNOBSERVED_RESERVATION_SKIPPED_AS_UNSTABLE");
    copyBlock(a, local); copyBlock(b, local); a.header.reserved = b.header.reserved = 97;
    t.check(analyze(a, b, 7, 9, words, seen, accepted, unstable) == PairResult::InvalidHeader, "OUT_OF_RANGE_RESERVED_COUNTER_BLOCKED");
    copyBlock(a, local); copyBlock(b, local); a.header.committed = b.header.committed = -1;
    t.check(analyze(a, b, 7, 9, words, seen, accepted, unstable) == PairResult::InvalidHeader, "NEGATIVE_COMMITTED_COUNTER_BLOCKED");
    copyBlock(a, local); copyBlock(b, local);
    std::memcpy(&a.records[1], &local.records[0], sizeof(sd::Record)); std::memcpy(&b.records[1], &local.records[0], sizeof(sd::Record));
    a.records[1].commit = b.records[1].commit = 2; a.header.reserved = b.header.reserved = a.header.committed = b.header.committed = 2;
    t.check(analyze(a, b, 7, 9, words, seen, accepted, unstable) == PairResult::Ready && accepted.size() == 2, "SECOND_APPEND_ONLY_SLOT_ACCEPTED");
    a.records[1].commit = b.records[1].commit = 1;
    t.check(analyze(a, b, 7, 9, words, seen, accepted, unstable, true) == PairResult::InvalidRecord, "SEEN_COMMIT_MOVES_BACKWARDS_BLOCKED");
    seen.fill(false); accepted.clear(); copyBlock(a, local); copyBlock(b, local); a.records[0].commit = b.records[0].commit = 97;
    t.check(analyze(a, b, 7, 9, words, seen, accepted, unstable) == PairResult::InvalidRecord, "INVALID_COMMIT_INDEX_BLOCKED");
    copyBlock(a, local); copyBlock(b, local); a.records[0].stage = b.records[0].stage = 0x41424344;
    t.check(analyze(a, b, 7, 9, words, seen, accepted, unstable) == PairResult::InvalidRecord, "UNDEFINED_STAGE_BLOCKED");
    copyBlock(a, local); copyBlock(b, local); a.records[0].stateBits = b.records[0].stateBits = 0x80000000;
    t.check(analyze(a, b, 7, 9, words, seen, accepted, unstable) == PairResult::InvalidRecord, "UNDEFINED_STATE_BITS_BLOCKED");
    copyBlock(a, local); copyBlock(b, local); a.records[0].attempt = b.records[0].attempt = 0;
    t.check(analyze(a, b, 7, 9, words, seen, accepted, unstable) == PairResult::InvalidRecord, "RENDER_ATTEMPT_ZERO_BLOCKED");
    copyBlock(a, local); copyBlock(b, local); a.records[0].stateBits = b.records[0].stateBits = sd::state(0, 5, 0);
    t.check(analyze(a, b, 7, 9, words, seen, accepted, unstable) == PairResult::InvalidRecord, "INVALID_PHASE_BLOCKED");
    copyBlock(a, local); copyBlock(b, local); a.records[0].aux = b.records[0].aux = 1;
    t.check(analyze(a, b, 7, 9, words, seen, accepted, unstable) == PairResult::InvalidRecord, "INVALID_STAGE_AUX_BLOCKED");
    copyBlock(a, local); copyBlock(b, local); a.records[0].stage = b.records[0].stage = static_cast<uint32_t>(sd::Stage::PaintTerminal);
    t.check(analyze(a, b, 7, 9, words, seen, accepted, unstable) == PairResult::Ready && accepted.size() == 1, "ORDINARY_PAINT_TERMINAL_AUX_ZERO_ACCEPTED");
    seen.fill(false); accepted.clear(); copyBlock(a, local); copyBlock(b, local); a.header.capacity = b.header.capacity = 97;
    t.check(analyze(a, b, 7, 9, words, seen, accepted, unstable) == PairResult::InvalidHeader, "UNTRUSTED_CAPACITY_BLOCKED");
    copyBlock(a, local); copyBlock(b, local); a.header.buildIdWords[0] ^= 1; b.header.buildIdWords[0] ^= 1;
    t.check(analyze(a, b, 7, 9, words, seen, accepted, unstable) == PairResult::InvalidHeader, "WRONG_BUILDID_BLOCKED");
    copyBlock(a, local); copyBlock(b, local); a.header.enabled = b.header.enabled = -1;
    t.check(analyze(a, b, 7, 9, words, seen, accepted, unstable) == PairResult::NotReady, "PARTIAL_INITIALIZATION_NEVER_ACCEPTED");
    sd::Block empty{}; sd::initialize(empty, build, 7, 9); copyBlock(a, empty); copyBlock(b, empty);
    t.check(analyze(a, b, 7, 9, words, seen, accepted, unstable) == PairResult::Ready && accepted.empty(), "READY_EMPTY_BLOCK_ESTABLISHES_LIFETIME");
    b.header.enabled = 0;
    t.check(analyze(a, b, 7, 9, words, seen, accepted, unstable, true) == PairResult::InvalidHeader, "READY_LIFETIME_DISABLE_BLOCKED");
    a.header.enabled = b.header.enabled = -1;
    t.check(analyze(a, b, 7, 9, words, seen, accepted, unstable, true) == PairResult::InvalidHeader, "READY_LIFETIME_REINITIALIZATION_BLOCKED");
    copyBlock(a, empty); copyBlock(b, empty); b.header.pid ^= 1;
    t.check(analyze(a, b, 7, 9, words, seen, accepted, unstable, true) == PairResult::InvalidHeader, "READY_IMMUTABLE_HEADER_MUTATION_BLOCKED");
    sd::Block concurrent{}; sd::initialize(concurrent, build, 7, 9);
    std::array<std::thread, 4> writers;
    std::array<bool, 4> lastErrors{{true, true, true, true}};
    for (size_t index = 0; index < writers.size(); ++index) writers[index] = std::thread([&, index] {
        for (unsigned i = 0; i < 40; ++i) {
            SetLastError(12345); sd::record(concurrent, sd::Stage::EndDraw, E_FAIL, 0, 1, 0);
            if (GetLastError() != 12345) lastErrors[index] = false;
        }
    });
    for (auto& writer : writers) writer.join();
    t.check(std::all_of(lastErrors.begin(), lastErrors.end(), [](bool preserved) { return preserved; }), "CONTENDED_WRITERS_PRESERVE_LASTERROR");
    bool commits = true; for (unsigned i = 0; i < 96; ++i) commits = commits && concurrent.records[i].commit == static_cast<LONG>(i + 1);
    t.check(commits && concurrent.header.reserved == 96 && concurrent.header.committed == 96 && concurrent.header.dropped > 0, "CONCURRENT_APPEND_SLOT_COMMIT_CAP_NO_OVERWRITE");
    SetLastError(12345);
    t.check(!sd::record(concurrent, sd::Stage::EndDraw, E_FAIL, 0, 1, 0) && GetLastError() == 12345 && concurrent.header.reserved == 96 && concurrent.header.committed == 96, "FULL_QUOTA_REJECTION_PRESERVES_LASTERROR");
    concurrent.header.dropped = std::numeric_limits<LONG>::max() - 1;
    SetLastError(12345);
    const bool droppedOnce = !sd::record(concurrent, sd::Stage::EndDraw, E_FAIL, 0, 1, 0) && GetLastError() == 12345;
    SetLastError(12345);
    const bool droppedTwice = !sd::record(concurrent, sd::Stage::EndDraw, E_FAIL, 0, 1, 0) && GetLastError() == 12345;
    t.check(droppedOnce && droppedTwice && concurrent.header.dropped == std::numeric_limits<LONG>::max(), "DROPPED_SATURATES_NO_SIGNED_WRAP");
    Identity self;
    const bool identityOk = self.open(GetCurrentProcessId(), true);
    t.check(identityOk && self.current(), "NORMAL_QUERY_VMREAD_OWN_PROCESS_ONLY");
    wchar_t ownPath[32768]{};
    const DWORD ownLength = GetModuleFileNameW(nullptr, ownPath, static_cast<DWORD>(std::size(ownPath)));
    DiskImage disk;
    const bool diskOk = ownLength > 0 && ownLength < std::size(ownPath) && disk.open(std::wstring(ownPath, ownLength));
    t.check(diskOk && disk.hash.size() == 64 && disk.layout.headerBytes <= 4096, "OWN_PE_DISK_SHA_AND_BOUNDED_HEADERS");
    if (diskOk) {
        Layout ignored; auto damaged = disk.headers;
        std::memset(damaged.data() + disk.layout.sectionEntry, 0, 8);
        t.check(!peLayout(damaged, kMaxImage, ignored), "OLD_OR_MISSING_DIAGNOSTIC_SECTION_REJECTED");
        damaged = disk.headers;
        IMAGE_SECTION_HEADER section{}; load(damaged, disk.layout.sectionEntry, section); section.Misc.VirtualSize = 4097;
        std::memcpy(damaged.data() + disk.layout.sectionEntry, &section, sizeof(section));
        t.check(!peLayout(damaged, kMaxImage, ignored), "OVERSIZED_SECTION_REJECTED");
        damaged = disk.headers; load(damaged, disk.layout.sectionEntry, section); section.Characteristics |= IMAGE_SCN_MEM_EXECUTE;
        std::memcpy(damaged.data() + disk.layout.sectionEntry, &section, sizeof(section));
        t.check(!peLayout(damaged, kMaxImage, ignored), "EXECUTABLE_DIAGNOSTIC_SECTION_REJECTED");
        if (identityOk) {
            const Module ownModule{reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)), disk.layout.imageSize};
            Reader reader{self, ownModule, disk};
            t.check(reader.bounds() && reader.headers(), "OWN_MAPPED_HEADER_BINDING_ONLY_IMAGEBASE_NORMALIZED");
            t.check(sd::initialize(gSelfDiagnosticBlock, build, self.pid, self.creation), "OWN_SECTION_INITIALIZED_NO_FOREIGN_WRITE");
            sd::record(gSelfDiagnosticBlock, sd::Stage::Identity, S_OK, 0, 0, 0);
            const bool read = reader.block(a) && reader.block(b);
            seen.fill(false); accepted.clear(); unstable = 0;
            t.check(read && analyze(a, b, self.pid, self.creation, words, seen, accepted, unstable) == PairResult::Ready && accepted.size() == 1,
                "ACTUAL_VMREAD_ONLY_OWN_FIXED_SECTION_DOUBLE_COMMIT");
            t.check(reader.headerReads == 1 && reader.blockReads == 2, "READ_COUNT_ONLY_VALIDATED_HEADER_AND_3968_BYTE_SECTION");
            reader.module.size ^= 1;
            const auto prior = reader.blockReads;
            t.check(!reader.block(a) && reader.blockReads == prior, "INVALID_RANGE_STOPS_BEFORE_RPM");
        }
    }
    std::printf("{\"result\":\"%s\",\"tests\":%u,\"failed\":%u,\"scope\":\"CURRENT_PROCESS_DIAGNOSTIC_SECTION_ONLY\",\"SearchHost\":\"NOT_TESTED\",\"D2D\":\"NOT_EXECUTED\",\"pixels\":\"NOT_OBSERVED\"}\n", t.failed ? "SELF_TEST_FAIL" : "SELF_TEST_PASS", t.count, t.failed);
    return t.failed ? 1 : 0;
}
} // namespace
int wmain(int argc, wchar_t** argv) {
    try {
        Options options;
        if (!parse(argc, argv, options)) { emitError("INVALID_ARGUMENTS", ERROR_INVALID_PARAMETER); return 2; }
        return options.selfTest ? selfTests() : collect(options);
    } catch (...) { emitError("RESOURCE_BLOCKED", ERROR_NOT_ENOUGH_MEMORY); return 23; }
}
