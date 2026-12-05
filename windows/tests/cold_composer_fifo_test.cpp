// Real Composer -> public C ABI -> Rust Session FIFO regression.
// Standalone fixture; compile/run from the cloud test workflow with wowtype_common and wowtype_core.
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "composer.h"
#include "keys.h"

using namespace wowtype;
namespace {
int failures = 0;
void check(bool passed, const char *name) {
    std::printf("%s %s\n", passed ? "PASS" : "FAIL", name);
    if (!passed) ++failures;
}
struct Client final : TextClient {
    std::string committed;
    std::string marked;
    std::vector<std::string> commits;
    void insertText(const std::string &text) override {
        commits.push_back(text);
        committed += text;
        marked.clear();
    }
    void setMarkedText(const std::string &text, int) override { marked = text; }
    void showCandidates(const CandidatePage *) override {}
    uint32_t previousCharacter() override { return 0; }
    // A default EDIT/RichEdit without an InputScope permits local composition,
    // while preserving the conservative learning/translation hints per key.
    uint32_t inputHints() override { return WOWTYPE_KEY_HINT_NO_LEARN | WOWTYPE_KEY_HINT_NO_TRANSLATE; }
    bool allowsTranslation() override { return false; }
};
bool type(Composer &composer, const std::string &text) {
    bool handled = true;
    for (const unsigned char key : text) handled = composer.handle(KeyInput::character(key)) && handled;
    return handled;
}
}

int main() {
    const auto id = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto dir = std::filesystem::temp_directory_path() / ("wowtype-cold-composer-fifo-" + std::to_string(id));
    std::filesystem::create_directories(dir);
    const auto path = dir / "lexicon.tsv";
    { std::ofstream out(path, std::ios::binary); out << "nihao\t你好\t50000\nni\t你\t40000\nhao\t好\t40000\nkaixin\t开心\t30000\n"; }
    auto *engine = wowtype_engine_new(path.string().c_str(), nullptr);
    if (!engine) { std::puts("SETUP_FAILURE engine"); return 2; }

    {
        Client client;
        Composer composer(nullptr, &client);
        int learned = 0;
        composer.onCommit = [&](const std::string &) { ++learned; };
        check(type(composer, "nihao"), "COLD_LETTERS_ENTER_REAL_SESSION");
        check(composer.handle(KeyInput::character(' ')) && composer.hasDeferredEngineInput() &&
                  composer.input() == "nihao" && client.committed.empty(),
              "FIRST_COLD_SPACE_RETAINS_PREEDIT_AND_INTENT");
        check(composer.handle(KeyInput::character('a')) && composer.hasDeferredEngineInput() &&
                  composer.input() == "nihao" && client.committed.empty(),
              "FOLLOWING_LETTER_IS_BUFFERED_WITHOUT_MERGING_INTO_PREEDIT");
        check(!composer.resumeDeferredEngineInput() && composer.hasDeferredEngineInput(),
              "RESUME_WITHOUT_ENGINE_LEAVES_FIFO_INTACT");
        composer.setEngine(engine);
        check(client.committed.empty() && composer.hasDeferredEngineInput(),
              "ATTACH_ENGINE_REFRESHES_BUT_NEVER_COMMITS");
        check(composer.resumeDeferredEngineInput() && !composer.hasDeferredEngineInput() &&
                  client.committed == "你好" && composer.isComposing() && composer.input() == "a",
              "EXPLICIT_RESUME_COMMITS_SPACE_BEFORE_REPLAYING_LATER_LETTER");
        check(!composer.resumeDeferredEngineInput() && client.committed == "你好" && learned == 0,
              "AUTHORIZED_RESUME_IS_ONE_SHOT_AND_NO_LEARN_HINT_STAYS_EFFECTIVE");
    }

    {
        Client client;
        Composer composer(nullptr, &client);
        type(composer, "nihao");
        composer.handle(KeyInput::character(' '));
        composer.handle(KeyInput::character(' '));
        composer.setEngine(engine);
        check(composer.resumeDeferredEngineInput() && client.committed == "你好 " && !composer.isComposing(),
              "SECOND_ACCEPTED_SPACE_IS_PRESERVED_AS_LITERAL_WHEN_IDLE");
        check(type(composer, "n") && composer.isComposing() && composer.input() == "n",
              "LITERAL_SPACE_INSERT_DOES_NOT_POISON_OR_RESET_THE_SESSION");
    }

    {
        Client client;
        Composer composer(nullptr, &client);
        type(composer, "nihao");
        composer.handle(KeyInput::character(' '));
        composer.handle(KeyInput::character('a'));
        check(composer.handle(KeyInput::key(keysym::returnKey)) && !composer.hasDeferredEngineInput() &&
                  !composer.isComposing() && client.commits == std::vector<std::string>{"nihao", "a"},
              "ENTER_FALLBACK_PRESERVES_BOUNDARY_AND_ACCEPTED_LETTER");
    }

    {
        Client client;
        Composer composer(nullptr, &client);
        type(composer, "nihao");
        composer.handle(KeyInput::character(' '));
        composer.handle(KeyInput::character('a'));
        composer.handle(KeyInput::key(keysym::escape));
        check(!composer.hasDeferredEngineInput() && !composer.isComposing() && client.committed.empty(),
              "ESCAPE_DISCARDS_FIFO_AND_CANCELS_PREEDIT");
    }

    {
        Client client;
        Composer composer(nullptr, &client);
        type(composer, "nihao");
        composer.handle(KeyInput::character(' '));
        composer.handle(KeyInput::character('a'));
        composer.switchMode(Composer::Mode::English);
        check(!composer.hasDeferredEngineInput() && composer.mode() == Composer::Mode::English &&
                  client.commits == std::vector<std::string>{"nihao", "a"},
              "MODE_CHANGE_FALLBACK_DRAINS_FIFO_BEFORE_SWITCH");
    }

    {
        Client client;
        Composer composer(nullptr, &client);
        type(composer, "nihao");
        composer.handle(KeyInput::character(' '));
        for (int i = 0; i < 63; ++i) composer.handle(KeyInput::character('a'));
        check(composer.hasDeferredEngineInput() && client.committed.empty(),
              "FIFO_ACCEPTS_BOUNDED_SEQUENCE_WITHOUT_EARLY_COMMIT");
        composer.handle(KeyInput::character('z')); // 65th queued event forces ordered fallback.
        check(!composer.hasDeferredEngineInput() && client.committed == "nihao" && composer.input().size() == 64,
              "FIFO_OVERFLOW_PRESERVES_ALL_KEYS_WITHIN_CORE_INPUT_BOUND");
        composer.commitComposition();
        const std::string expected = "nihao" + std::string(63, 'a') + "z";
        check(client.committed == expected && !composer.isComposing(),
              "FIFO_OVERFLOW_FALLBACK_REPLAYS_EXACT_ACCEPTED_SEQUENCE");
    }

    {
        Client client;
        Composer composer(nullptr, &client);
        type(composer, "v");
        check(composer.handle(KeyInput::character(' ')) && composer.openPanel() == Composer::Panel::Menu &&
                  !composer.hasDeferredEngineInput() && client.committed.empty(),
              "COLD_V_SPACE_TOOLBAR_REMAINS_A_BUILTIN_ACTION");
    }

    {
        Client client;
        Composer composer(nullptr, &client);
        type(composer, "v1+1");
        const auto candidates = composer.allCandidates();
        check(!candidates.empty(), "BUILTIN_NO_ENGINE_CALCULATOR_CANDIDATE_EXISTS");
        check(!candidates.empty() && composer.handle(KeyInput::character(' ')) &&
                  !composer.hasDeferredEngineInput() && client.committed == candidates.front(),
              "BUILTIN_NO_ENGINE_CANDIDATE_NOT_DEFERRED");
    }

    {
        Client client;
        Composer composer(nullptr, &client);
        type(composer, "nihao");
        composer.handle(KeyInput::character(' '));
        composer.handle(KeyInput::character('a'));
        composer.commitComposition();
        check(!composer.hasDeferredEngineInput() && !composer.isComposing() &&
                  client.commits == std::vector<std::string>{"nihao", "a"},
              "END_COMPOSITION_FALLBACK_PRESERVES_ACCEPTED_SEQUENCE");
    }

    wowtype_engine_free(engine);
    std::error_code error;
    std::filesystem::remove_all(dir, error);
    std::printf("COLD_COMPOSER_FIFO failures=%d\n", failures);
    return failures ? 1 : 0;
}
