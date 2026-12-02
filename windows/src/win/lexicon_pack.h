#pragma once

#include <windows.h>
#include <chrono>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>
#include "../common/lexicon_pack.h"
#include "../common/utf.h"
#include "updater.h"

namespace wowtype::win::lexicon_pack {
inline std::wstring wide(const std::string &text) {
    const auto u = utf8To16(text);
    return {u.begin(), u.end()};
}
inline bool plain(const std::filesystem::path &path, bool directory) {
    const DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_REPARSE_POINT) &&
           ((a & FILE_ATTRIBUTE_DIRECTORY) != 0) == directory;
}
inline std::wstring quoted(const std::wstring &arg) {
    std::wstring out = L"\"";
    std::size_t slashes = 0;
    for (const auto c : arg) {
        if (c == L'\\') { ++slashes; continue; }
        out.append(slashes * (c == L'"' ? 2 : 1), L'\\');
        if (c == L'"') out.push_back(L'\\');
        out.push_back(c);
        slashes = 0;
    }
    out.append(slashes * 2, L'\\');
    return out + L'"';
}
struct Handle {
    HANDLE value = nullptr;
    Handle() = default;
    Handle(const Handle &) = delete;
    Handle &operator=(const Handle &) = delete;
    ~Handle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};
inline bool tar(const std::vector<std::wstring> &args, std::string &out, std::string &error) {
    wchar_t system[MAX_PATH + 1]{};
    const auto n = GetSystemDirectoryW(system, MAX_PATH);
    if (!n || n >= MAX_PATH) { error = "找不到 Windows 系统目录"; return false; }
    const std::wstring exe = std::wstring(system) + L"\\tar.exe";
    if (!plain(exe, false)) { error = "需要 Windows 10 1803 或更新版本自带的 tar.exe"; return false; }
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    Handle read, write, input;
    if (!CreatePipe(&read.value, &write.value, &sa, 0) ||
        !SetHandleInformation(read.value, HANDLE_FLAG_INHERIT, 0)) {
        error = "无法创建词库解包管道"; return false;
    }
    input.value = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    if (input.value == INVALID_HANDLE_VALUE) { error = "无法打开解包输入"; return false; }
    std::wstring command = quoted(exe);
    for (const auto &arg : args) command += L" " + quoted(arg);
    STARTUPINFOW si{sizeof(si)};
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = input.value;
    si.hStdOutput = write.value;
    si.hStdError = write.value;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                        nullptr, nullptr, &si, &pi)) {
        error = "无法运行 Windows tar.exe，错误 " + std::to_string(GetLastError()); return false;
    }
    Handle process, thread;
    process.value = pi.hProcess; thread.value = pi.hThread;
    CloseHandle(write.value); write.value = nullptr;
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(90);
    for (;;) {
        DWORD available = 0;
        if (PeekNamedPipe(read.value, nullptr, 0, nullptr, &available, nullptr) && available) {
            char buffer[4096]; DWORD got = 0;
            if (!ReadFile(read.value, buffer, std::min<DWORD>(available, sizeof(buffer)), &got, nullptr)) break;
            out.append(buffer, got);
            if (out.size() > 1024 * 1024) { error = "词库解包输出异常过长"; break; }
            continue;
        }
        const auto state = WaitForSingleObject(process.value, 10);
        if (state == WAIT_OBJECT_0) {
            DWORD remaining = 0;
            if (PeekNamedPipe(read.value, nullptr, 0, nullptr, &remaining, nullptr) && remaining) continue;
            DWORD code = 1;
            if (!GetExitCodeProcess(process.value, &code) || code != 0) {
                error = "词库解包失败：" + out; return false;
            }
            return true;
        }
        if (state == WAIT_FAILED || std::chrono::steady_clock::now() >= until) {
            error = "词库解包超时或等待失败"; break;
        }
    }
    if (error.empty()) error = "读取词库解包结果失败";
    TerminateProcess(process.value, 1);
    WaitForSingleObject(process.value, 5000);
    return false;
}
struct Staging {
    std::filesystem::path path;
    ~Staging() { if (!path.empty()) { std::error_code ec; std::filesystem::remove_all(path, ec); } }
};
inline bool install(const update::Release &release, const std::wstring &dataDir,
                    const std::function<void(unsigned long long, unsigned long long)> &progress,
                    std::string &error, std::string &version) {
    namespace fs = std::filesystem;
    try {
        std::vector<std::string> names;
        for (const auto &asset : release.assets) names.push_back(asset.first);
        const auto name = lexicon::pickAsset(names);
        const auto sums = release.assets.find(update::kChecksumFile);
        if (!name || sums == release.assets.end()) { error = "发布页缺少万象词库或 SHA256SUMS"; return false; }
        const auto sumsText = httpGet(wide(sums->second), &error);
        if (!sumsText) return false;
        const auto digest = update::checksum(*sumsText, *name, &error);
        if (!digest) return false;
        const fs::path parent = fs::path(dataDir) / "dicts", target = parent / "wanxiang";
        fs::create_directories(parent);
        if (!plain(parent, true) || (fs::exists(target) && !plain(target, true))) {
            error = "词库目录不是普通目录，拒绝覆盖链接"; return false;
        }
        const auto suffix = std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
        Staging temp{parent / (L".wanxiang-download-" + suffix)};
        if (!fs::create_directory(temp.path)) { temp.path.clear(); error = "词库暂存目录已存在"; return false; }
        const auto archive = temp.path / "pack.tar.gz", unpack = temp.path / "content";
        if (!httpDownload(wide(release.assets.at(*name)), archive.wstring(), progress, &error)) return false;
        if (sha256File(archive.wstring()) != *digest) { error = "词库 SHA256 不匹配，原词库未改动"; return false; }
        std::string entries, types;
        if (!tar({L"-tzf", archive.wstring()}, entries, error) ||
            !tar({L"-tvzf", archive.wstring()}, types, error) ||
            !lexicon::validateListing(entries, types, error)) return false;
        fs::create_directory(unpack);
        std::string output;
        if (!tar({L"-xzf", archive.wstring(), L"-C", unpack.wstring()}, output, error)) return false;
        for (const auto file : lexicon::files) if (!plain(unpack / file, false)) {
            error = "解包后存在缺失文件或链接"; return false;
        }
        std::ifstream lex(unpack / "lexicon.tsv", std::ios::binary);
        const auto count = lexicon::countEntries(lex);
        if (!count || *count < lexicon::minimumEntries) { error = "词库格式错误或条目少于 100000，原词库未改动"; return false; }
        const auto installed = lexicon::installedVersion(unpack);
        const auto expected = lexicon::assetVersion(*name);
        if (!installed || !expected || *installed != *expected) { error = "词库 VERSION 与发布文件名不匹配"; return false; }
        const auto backup = parent / (L".wanxiang-backup-" + suffix);
        if (fs::exists(backup)) { error = "词库备份目录已存在"; return false; }
        const bool previous = fs::exists(target);
        if (previous) fs::rename(target, backup);
        std::error_code failure;
        fs::rename(unpack, target, failure);
        if (failure) {
            if (previous) {
                std::error_code rollback;
                fs::rename(backup, target, rollback);
                if (rollback) { error = "切换失败，旧词库保留在：" + backup.u8string(); return false; }
            }
            error = "词库切换失败：" + failure.message(); return false;
        }
        if (previous) { std::error_code ec; fs::remove_all(backup, ec); }
        version = *installed;
        return true;
    } catch (const std::exception &e) { error = std::string("词库安装失败：") + e.what(); return false; }
}
inline bool remove(const std::wstring &dataDir, std::string &error) {
    namespace fs = std::filesystem;
    try {
        const auto parent = fs::path(dataDir) / "dicts", target = parent / "wanxiang";
        if (!fs::exists(target)) return true;
        if (!plain(parent, true) || !plain(target, true)) { error = "词库目录不是普通目录"; return false; }
        const auto retired = parent / (L".wanxiang-removed-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
        fs::rename(target, retired);
        std::error_code ec;
        fs::remove_all(retired, ec);
        if (ec) { error = "词库已停用，残留文件位于：" + retired.u8string(); return false; }
        return true;
    } catch (const std::exception &e) { error = std::string("移除词库失败：") + e.what(); return false; }
}
} // namespace wowtype::win::lexicon_pack
