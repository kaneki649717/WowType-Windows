#include "../src/common/lexicon_pack.h"
#include "../src/common/app_update.h"
#include "../src/common/json.h"
#include <chrono>
#include <iostream>
#include <stdexcept>

int main(int argc, char **argv) {
    using namespace wowtype;
    try {
        const auto spec = std::filesystem::path(argc > 1 ? argv[1] : "spec/lexicon-pack.json");
        std::ifstream in(spec);
        if (!in) throw std::runtime_error("cannot read lexicon-pack specification");
        const std::string text((std::istreambuf_iterator<char>(in)), {});
        Json json;
        if (!parseJson(text, json)) throw std::runtime_error("cannot parse lexicon-pack specification");
        const auto &cases = json.fields.at("cases");
        std::size_t checks = 0;
        auto require = [&checks](bool valid, const std::string &name) {
            if (!valid) throw std::runtime_error(name);
            ++checks;
        };
        for (const auto &v : cases.fields.at("assetVersion").items) {
            const auto actual = lexicon::assetVersion(v.fields.at("name").str());
            const auto &expected = v.fields.at("version");
            require(expected.kind == Json::Kind::Null ? !actual : actual && *actual == expected.str(), "assetVersion");
        }
        for (const auto &v : cases.fields.at("pickAsset").items) {
            std::vector<std::string> names;
            for (const auto &name : v.fields.at("names").items) names.push_back(name.str());
            const auto actual = lexicon::pickAsset(names);
            const auto &expected = v.fields.at("pick");
            require(expected.kind == Json::Kind::Null ? !actual : actual && *actual == expected.str(), "pickAsset");
        }
        for (const auto &v : cases.fields.at("entryName").items) {
            const auto actual = lexicon::entryName(v.fields.at("raw").str());
            const auto &expected = v.fields.at("name");
            require(expected.kind == Json::Kind::Null ? !actual : actual && *actual == expected.str(), "entryName");
        }
        const auto &checksumCases = cases.fields.at("checksums");
        for (const auto &v : checksumCases.fields.at("cases").items) {
            const auto actual = update::checksum(v.fields.at("text").str(), checksumCases.fields.at("wanted").str());
            const auto &expected = v.fields.at("digest");
            require(expected.kind == Json::Kind::Null ? !actual : actual && *actual == expected.str(), "checksums");
        }
        for (const auto &v : cases.fields.at("lexicon").fields.at("cases").items) {
            std::istringstream data(v.fields.at("text").str());
            const auto actual = lexicon::countEntries(data);
            const auto &expected = v.fields.at("count");
            require(expected.kind == Json::Kind::Null ? !actual : actual && *actual == static_cast<std::size_t>(expected.number), "lexicon entries");
        }
        const auto temp = std::filesystem::temp_directory_path() /
            ("wowtype-pack-contract-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        if (!std::filesystem::create_directory(temp)) throw std::runtime_error("temporary directory collision");
        struct Cleanup {
            std::filesystem::path path;
            ~Cleanup() { std::error_code ec; std::filesystem::remove_all(path, ec); }
        } cleanup{temp};
        std::size_t i = 0;
        for (const auto &v : cases.fields.at("installedVersion").items) {
            const auto dir = temp / std::to_string(i++);
            std::filesystem::create_directory(dir);
            for (const auto &file : v.fields.at("files").fields) std::ofstream(dir / file.first) << file.second.str();
            const auto actual = lexicon::installedVersion(dir);
            const auto &expected = v.fields.at("version");
            require(expected.kind == Json::Kind::Null ? !actual : actual && *actual == expected.str(), "installedVersion");
        }
        std::string error;
        const std::string names = "./\n./lexicon.tsv\nLICENSE\nSOURCE.txt\nVERSION\n";
        const std::string types = "drwx root\n-rw root\n-rw root\n-rw root\n-rw root\n";
        require(lexicon::validateListing(names, types, error), "regular archive");
        require(!lexicon::validateListing(names + "../escape\n", types + "-rw root\n", error), "reject traversal");
        require(!lexicon::validateListing(names, "drwx root\nlrwx root\n-rw root\n-rw root\n-rw root\n", error), "reject symlink");
        require(!lexicon::validateListing(names, "drwx root\nhrwx root\n-rw root\n-rw root\n-rw root\n", error), "reject hard link");
        require(!lexicon::validateListing(names + "./VERSION\n", types + "-rw root\n", error), "reject duplicate");
        require(!lexicon::validateListing("lexicon.tsv\n", "-rw root\n", error), "reject missing files");
        require(!lexicon::validateListing(names, types + "extra\n", error), "reject inconsistent listing");
        require(lexicon::compareVersions(std::string(100, '9'), std::string(99, '9')) > 0, "unbounded numeric version");
        require(lexicon::compareVersions("2026.11.12", "2026.11.12.0") < 0, "extra numeric component");
        require(lexicon::minimumEntries == static_cast<std::size_t>(json.fields.at("minEntries").number), "minimum entries");
        require(lexicon::folder == json.fields.at("folder").str(), "installation folder");
        require(lexicon::files.size() == json.fields.at("files").items.size(), "four file whitelist");
        for (std::size_t k = 0; k < lexicon::files.size(); ++k)
            require(lexicon::files[k] == json.fields.at("files").items[k].str(), "file whitelist name");
        std::cout << "Lexicon pack contract: " << checks << " passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAIL " << e.what() << '\n';
        return 1;
    }
}
