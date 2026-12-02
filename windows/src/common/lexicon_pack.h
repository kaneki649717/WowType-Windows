#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace wowtype::lexicon {
inline constexpr std::array<const char *, 4> files = {"lexicon.tsv", "LICENSE", "SOURCE.txt", "VERSION"};
inline constexpr std::size_t minimumEntries = 100000;
inline constexpr char folder[] = "dicts/wanxiang";

inline std::string trim(std::string s) {
    const auto space = [](unsigned char c) { return std::isspace(c) != 0; };
    while (!s.empty() && space(s.back())) s.pop_back();
    const auto first = std::find_if_not(s.begin(), s.end(), space);
    s.erase(s.begin(), first);
    return s;
}
inline std::optional<std::string> assetVersion(const std::string &name) {
    const std::string prefix = "wowtype-data-wanxiang-", suffix = ".tar.gz";
    if (name.size() <= prefix.size() + suffix.size() || name.compare(0, prefix.size(), prefix) != 0 ||
        name.compare(name.size() - suffix.size(), suffix.size(), suffix) != 0) return std::nullopt;
    auto version = name.substr(prefix.size(), name.size() - prefix.size() - suffix.size());
    if (version[0] < '0' || version[0] > '9') return std::nullopt;
    for (char c : version) if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
                                (c >= 'a' && c <= 'z') || c == '.')) return std::nullopt;
    return version;
}
inline std::vector<std::string> numericParts(const std::string &v) {
    std::vector<std::string> out;
    for (std::size_t i = 0; i < v.size();) {
        if (v[i] < '0' || v[i] > '9') { ++i; continue; }
        const auto start = i;
        while (i < v.size() && v[i] >= '0' && v[i] <= '9') ++i;
        auto part = v.substr(start, i - start);
        const auto nonzero = part.find_first_not_of('0');
        out.push_back(nonzero == std::string::npos ? "0" : part.substr(nonzero));
    }
    return out;
}
inline int compareVersions(const std::string &a, const std::string &b) {
    const auto x = numericParts(a), y = numericParts(b);
    for (std::size_t i = 0; i < std::min(x.size(), y.size()); ++i) {
        if (x[i].size() != y[i].size()) return x[i].size() > y[i].size() ? 1 : -1;
        if (x[i] != y[i]) return x[i] > y[i] ? 1 : -1;
    }
    return x.size() == y.size() ? 0 : (x.size() > y.size() ? 1 : -1);
}
inline std::optional<std::string> pickAsset(const std::vector<std::string> &names) {
    std::optional<std::string> best, version;
    for (const auto &name : names) if (const auto v = assetVersion(name)) {
        if (!version || compareVersions(*v, *version) > 0) { best = name; version = v; }
    }
    return best;
}
inline std::optional<std::string> entryName(const std::string &raw) {
    if (raw == "." || raw == "./") return std::string();
    const auto name = raw.compare(0, 2, "./") == 0 ? raw.substr(2) : raw;
    for (const auto file : files) if (name == file) return name;
    return std::nullopt;
}
inline std::vector<std::string> lines(const std::string &text) {
    std::vector<std::string> out;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        out.push_back(std::move(line));
    }
    return out;
}
inline bool validateListing(const std::string &names, const std::string &verbose, std::string &error) {
    const auto n = lines(names), t = lines(verbose);
    if (n.size() != t.size()) { error = "词库包条目清单不一致"; return false; }
    std::set<std::string> seen;
    for (std::size_t i = 0; i < n.size(); ++i) {
        const auto name = entryName(n[i]);
        if (!name || t[i].empty() || (name->empty() ? t[i][0] != 'd' : t[i][0] != '-')) {
            error = "词库包含非法路径、目录或链接：" + n[i]; return false;
        }
        if (!name->empty() && !seen.insert(*name).second) { error = "词库包含重复文件：" + *name; return false; }
    }
    if (seen.size() != files.size()) { error = "词库包未包含全部四个文件"; return false; }
    return true;
}
inline std::optional<std::size_t> countEntries(std::istream &in) {
    std::size_t count = 0;
    std::string line;
    while (std::getline(in, line)) {
        const auto stripped = trim(line);
        if (stripped.empty() || stripped[0] == '#') continue;
        if (line.find('\t') == std::string::npos) return std::nullopt;
        ++count;
    }
    if (in.bad()) return std::nullopt;
    return count;
}
inline std::optional<std::string> installedVersion(const std::filesystem::path &dir) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(dir / "lexicon.tsv", ec)) return std::nullopt;
    std::ifstream in(dir / "VERSION", std::ios::binary);
    std::string version((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    version = trim(std::move(version));
    return version.empty() ? "?" : version;
}
} // namespace wowtype::lexicon
