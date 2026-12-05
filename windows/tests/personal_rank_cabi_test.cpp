// Black-box Composer -> public C ABI -> real Rust Session/Engine regressions.
// Synthetic lexicon and owned temporary stores only; no user data is accessed.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include "composer.h"
#include "keys.h"
using namespace wowtype;
namespace {
int assertions = 0, failures = 0;
void check(bool okay, const char *name) {
    ++assertions;
    if (!okay) ++failures;
    std::printf("%s %s\n", okay ? "PASS" : "FAIL", name);
}
struct Client final : TextClient {
    bool privateInput = false;
    std::string committed, marked;
    void insertText(const std::string &text) override { committed += text; marked.clear(); }
    void setMarkedText(const std::string &text, int) override { marked = text; }
    void showCandidates(const CandidatePage *) override {}
    uint32_t previousCharacter() override { return 0; }
    uint32_t inputHints() override {
        return WOWTYPE_KEY_HINT_NO_TRANSLATE | (privateInput ? WOWTYPE_KEY_HINT_NO_LEARN : 0u);
    }
    bool allowsTranslation() override { return false; }
};
using EnginePtr = std::unique_ptr<WowtypeEngineHandle, decltype(&wowtype_engine_free)>;
EnginePtr createEngine(const std::filesystem::path &lexicon) {
    EnginePtr engine(wowtype_engine_new(lexicon.string().c_str(), nullptr), &wowtype_engine_free);
    if (engine) wowtype_engine_set_max_candidates(engine.get(), 1000);
    return engine;
}
bool startStore(WowtypeEngineHandle *engine, const std::filesystem::path &directory) {
    std::filesystem::create_directories(directory);
    if (wowtype_engine_start_learning(engine, directory.string().c_str()) != 0) return false;
    for (unsigned i = 0; i < 800; ++i) {
        const int state = wowtype_engine_poll_learning(engine);
        if (state != 0) return state == 1;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}
void type(Composer &composer, const std::string &input) {
    for (const unsigned char character : input) composer.handle(KeyInput::character(character));
}
std::vector<std::string> candidates(WowtypeEngineHandle *engine, const std::string &input) {
    Client client;
    Composer composer(engine, &client);
    type(composer, input);
    return composer.allCandidates();
}
bool firstIs(WowtypeEngineHandle *engine, const char *input, const char *word) {
    const auto all = candidates(engine, input);
    return !all.empty() && all.front() == word;
}
bool choosePageRelative(Composer &composer, const std::string &word) {
    const auto all = composer.allCandidates();
    const auto found = std::find(all.begin(), all.end(), word);
    if (found == all.end()) return false;
    const auto index = static_cast<size_t>(found - all.begin());
    const auto pageSize = static_cast<size_t>(std::max(1, composer.config().pageSize()));
    for (size_t page = 0; page < index / pageSize; ++page) composer.turnPage(true);
    composer.select(static_cast<int>(index % pageSize)); // Never pass a global index to Composer.
    return true;
}
bool pick(WowtypeEngineHandle *engine, const char *input, const char *word) {
    Client client;
    Composer composer(engine, &client);
    type(composer, input);
    return choosePageRelative(composer, word) && client.committed == word && !composer.isComposing();
}
}
int main() {
    wowtype_devlog_configure(nullptr, 0);
    const auto root = std::filesystem::temp_directory_path() /
        ("wowtype-personal-rank-cabi-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(root);
    const auto lexicon = root / "lexicon.tsv";
    {
        std::ofstream out(lexicon, std::ios::binary);
        out << "bei fang\t北方\t900000\nbei fa\t北伐\t800000\nbei fen\t辈分\t700000\nbei fen\t备份\t100\n"
               "ng\t嗯\t999999\nnv\t女\t900000\nna ge\t那个\t500000\nnan guo\t难过\t490000\n"
               "nian gao\t年糕\t480000\nnan gua\t南瓜\t470000\nneng gou\t能够\t460000\nnei ge\t内阁\t450000\n"
               "nv gong\t女工\t440000\nnan gong\t南宫\t430000\nna gei\t拿给\t420000\nnong geng\t农耕\t410000\n"
               "nong gong\t农工\t400000\nni ge\t你哥\t390000\nshi\t是\t800000\nma\t吗\t700000\n";
    }
    auto engine = createEngine(lexicon);
    if (!engine || !startStore(engine.get(), root / "ordinary-store")) {
        std::puts("SETUP_FAILURE engine-or-real-learning-store"); return 2;
    }
    check(firstIs(engine.get(), "beifen", "辈分"), "BASELINE_ZERO_COUNT_HAS_HIGH_FREQUENCY_DISTRACTOR");
    {
        Client client;
        Composer composer(engine.get(), &client);
        int learnedCallbacks = 0;
        composer.onCommit = [&](const std::string &) { ++learnedCallbacks; };
        type(composer, "beifen");
        const bool chosen = choosePageRelative(composer, "备份");
        check(chosen && client.committed == "备份" && learnedCallbacks == 1 && !composer.isComposing(),
              "ACTUAL_PAGE_RELATIVE_SELECTION_COMMITS_ONCE");
    }
    check(firstIs(engine.get(), "beifen", "备份"), "ONE_PICK_FULL_FIRST");
    check(firstIs(engine.get(), "beif", "备份"), "ONE_PICK_BEIF_FIRST");
    check(firstIs(engine.get(), "bf", "备份"), "ONE_PICK_BF_FIRST");
    check(firstIs(engine.get(), "bfen", "备份"), "ONE_PICK_BFEN_FIRST");
    for (unsigned i = 0; i < 20; ++i) {
        (void)candidates(engine.get(), "beif");
        (void)candidates(engine.get(), "bf");
    }
    check(pick(engine.get(), "beifen", "辈分") && pick(engine.get(), "beifen", "辈分"),
          "SECOND_WORD_IS_ACTUALLY_CONFIRMED_TWICE");
    check(firstIs(engine.get(), "beifen", "辈分") && firstIs(engine.get(), "beif", "辈分") &&
          firstIs(engine.get(), "bf", "辈分") && firstIs(engine.get(), "bfen", "辈分"),
          "TWO_PICKS_BEAT_ONE_ACROSS_ALL_COMPATIBLE_READINGS");
    const auto stable = candidates(engine.get(), "beif");
    bool stableQueries = true;
    for (unsigned i = 0; i < 10; ++i) stableQueries = candidates(engine.get(), "beif") == stable && stableQueries;
    check(stableQueries, "READ_ONLY_QUERIES_DO_NOT_CHANGE_PERSONAL_ORDER");
    const auto ng = candidates(engine.get(), "ng");
    check(ng.size() > 5, "NG_RECALL_IS_NOT_TRUNCATED_TO_FIVE_SINGLE_SYLLABLE_WORDS");
    check(std::find(ng.begin(), ng.end(), "那个") != ng.end() && std::find(ng.begin(), ng.end(), "难过") != ng.end() &&
          std::find(ng.begin(), ng.end(), "年糕") != ng.end(), "NG_RECALLS_MULTIPLE_COMPATIBLE_TWO_CHARACTER_WORDS");
    check(std::find(ng.begin(), ng.end(), "嗯") != ng.end(), "NG_RETAINS_ITS_LEGITIMATE_FULL_SYLLABLE_WORD");
    check(!ng.empty() && ng.front().size() > 3, "NG_UNLEARNED_MULTI_CHARACTER_WORD_PRECEDES_SINGLE_CHARACTER");
    check(std::find(ng.begin(), ng.end(), "备份") == ng.end() && std::find(ng.begin(), ng.end(), "辈分") == ng.end(),
          "PERSONAL_COUNTS_NEVER_INJECT_INCOMPATIBLE_WORDS");
    check(wowtype_engine_save_learning(engine.get()) == 0, "DURABLE_CUMULATIVE_STORE_SAVES");
    engine.reset();
    engine = createEngine(lexicon);
    if (!engine || !startStore(engine.get(), root / "ordinary-store")) {
        std::puts("SETUP_FAILURE durable-reload"); return 2;
    }
    check(firstIs(engine.get(), "beif", "辈分") && firstIs(engine.get(), "bf", "辈分"),
          "CROSS_READING_CUMULATIVE_ORDER_SURVIVES_RESTART");
    {
        auto privateEngine = createEngine(lexicon);
        if (!privateEngine || !startStore(privateEngine.get(), root / "private-store")) {
            std::puts("SETUP_FAILURE private-learning-store"); return 2;
        }
        Client client;
        client.privateInput = true; // Host policy for Unknown/password: unchanged NO_LEARN.
        Composer composer(privateEngine.get(), &client);
        int learnedCallbacks = 0;
        composer.onCommit = [&](const std::string &) { ++learnedCallbacks; };
        type(composer, "beifen");
        client.privateInput = false; // Scope becomes ordinary at the selection, but this composition stays private.
        check(choosePageRelative(composer, "备份") && client.committed == "备份" && learnedCallbacks == 0,
              "NO_LEARN_COMPOSITION_STAYS_PRIVATE_WHEN_SCOPE_CHANGES_AT_SELECTION");
        check(firstIs(privateEngine.get(), "beifen", "辈分"), "PRIVATE_CONFIRMATION_DOES_NOT_CREATE_A_PERSONAL_PICK");
        check(pick(privateEngine.get(), "beifen", "备份") && firstIs(privateEngine.get(), "beif", "备份"),
              "FRESH_ALLOWED_COMPOSITION_CAN_LEARN_AFTER_PRIVATE_ONE_FINISHES");
    }
    engine.reset();
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::printf("PERSONAL_RANK_CABI_RESULT assertions=%d failures=%d real-composer=1 real-core=1 user-data=NOT_ACCESSED\n",
                assertions, failures);
    return failures ? 1 : 0;
}
