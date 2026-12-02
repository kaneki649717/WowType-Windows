#pragma once

#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <string>

#ifdef _WIN32
#include <windows.h>
#endif

namespace wowtype::voice_model {
namespace fs = std::filesystem;
using Validate = std::function<bool(const fs::path &, std::string &)>;
inline bool plain(const fs::path &path, bool directory) {
    std::error_code ec;
    const auto status = fs::symlink_status(path, ec);
    if (ec || fs::is_symlink(status) || (directory ? !fs::is_directory(status) : !fs::is_regular_file(status))) return false;
#ifdef _WIN32
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
#endif
    return true;
}
struct Stage {
    fs::path path;
    ~Stage() { if (!path.empty()) { std::error_code ec; fs::remove_all(path, ec); } }
};
inline bool install(const fs::path &source, const fs::path &target, const Validate &validate,
                    std::string &error, std::size_t &copied) {
    copied = 0;
    error.clear();
    try {
        if (!plain(source, true)) { error = "模型来源不是普通目录"; return false; }
        for (auto ancestor = fs::weakly_canonical(target); !ancestor.empty();) {
            std::error_code ec;
            if (fs::equivalent(source, ancestor, ec) && !ec) {
                error = "模型来源不能是目标目录或其祖先，避免递归复制暂存目录";
                return false;
            }
            const auto parent = ancestor.parent_path();
            if (parent == ancestor) break;
            ancestor = parent;
        }
        fs::create_directories(target.parent_path());
        if (!plain(target.parent_path(), true) || (fs::exists(target) && !plain(target, true))) {
            error = "模型目标目录不是普通目录"; return false;
        }
        static std::atomic<unsigned long long> counter{0};
        const auto suffix = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" + std::to_string(++counter);
        const auto stagePath = target.parent_path() / (".wtlocal-stage-" + suffix);
        if (!fs::create_directory(stagePath)) { error = "模型暂存目录已存在"; return false; }
        Stage stage{stagePath};
        bool dictionary = false;
        std::size_t models = 0;
        for (const auto &entry : fs::recursive_directory_iterator(source)) {
            const auto &path = entry.path();
            if (!plain(path, entry.is_directory())) { error = "模型目录含链接或非普通文件"; return false; }
            if (entry.is_directory()) continue;
            const bool dict = path.filename() == "dict.decoder.utf8.txt";
            const bool model = path.extension() == ".xnet";
            if (!dict && !model) continue;
            if (fs::file_size(path) == 0) { error = "模型或词表为空"; return false; }
            std::error_code copyError;
            if (!fs::copy_file(path, stage.path / path.filename(), fs::copy_options::none, copyError)) {
                error = "模型复制失败或存在重复文件名：" + copyError.message(); return false;
            }
            dictionary = dictionary || dict;
            models += model ? 1 : 0;
            ++copied;
        }
        if (!dictionary || models == 0 || copied < 2) { error = "缺少非空 .xnet 模型或 dict.decoder.utf8.txt，未改动旧模型"; return false; }
        if (!validate || !validate(stage.path, error)) {
            if (error.empty()) error = "模型试加载失败，未改动旧模型";
            return false;
        }
        const auto backup = target.parent_path() / (".wtlocal-backup-" + suffix);
        if (fs::exists(backup)) { error = "模型备份目录已存在"; return false; }
        const bool previous = fs::exists(target);
        if (previous) fs::rename(target, backup);
        std::error_code switchError;
        fs::rename(stage.path, target, switchError);
        if (switchError) {
            if (previous) {
                std::error_code rollback;
                fs::rename(backup, target, rollback);
                if (rollback) { error = "模型切换失败，旧模型保留在：" + backup.u8string(); return false; }
            }
            error = "模型切换失败，已恢复旧模型：" + switchError.message(); return false;
        }
        stage.path.clear();
        if (previous) { std::error_code ec; fs::remove_all(backup, ec); }
        return true;
    } catch (const std::exception &e) { error = std::string("模型安装失败，旧目录未被覆盖：") + e.what(); return false; }
}
} // namespace wowtype::voice_model
