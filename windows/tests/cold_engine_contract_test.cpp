// Real Composer -> public C ABI -> Rust Session regression. No policy replica.
// The original behavioral red assertions also compile before the new API exists.
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include "composer.h"
#include "keys.h"

using namespace wowtype;
namespace {
int failures = 0;
void check(bool ok, const char *name) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) ++failures;
}
struct Client final : TextClient {
    std::string committed, marked;
    void insertText(const std::string &text) override { committed += text; marked.clear(); }
    void setMarkedText(const std::string &text, int) override { marked = text; }
    void showCandidates(const CandidatePage *) override {}
    uint32_t previousCharacter() override { return 0; }
    uint32_t inputHints() override { return WOWTYPE_KEY_HINT_NO_LEARN | WOWTYPE_KEY_HINT_NO_TRANSLATE; }
    bool allowsTranslation() override { return false; }
};
void type(Composer &c, const char *text) {
    for (const unsigned char *p = reinterpret_cast<const unsigned char *>(text); *p; ++p)
        c.handle(KeyInput::character(*p));
}
}
int main() {
    const auto id = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto dir = std::filesystem::temp_directory_path() / ("wowtype-cold-contract-" + std::to_string(id));
    std::filesystem::create_directories(dir);
    const auto path = dir / "lexicon.tsv";
    { std::ofstream f(path, std::ios::binary); f << "nihao\t你好\t50000\nni\t你\t40000\nhao\t好\t40000\n"; }
    auto *engine = wowtype_engine_new(path.string().c_str(), nullptr);
    if (!engine) { std::puts("SETUP_FAILURE engine"); return 2; }
    {
        Client client;
        Composer c(nullptr, &client);
        type(c, "nihao");
        check(c.input() == "nihao" && client.committed.empty(), "COLD_LETTERS_RETAINED");
        check(c.handle(KeyInput::character(' ')), "COLD_SPACE_HANDLED");
        // This exact assertion is the original old-behavior red witness.
        check(client.committed.empty() && c.input() == "nihao" && c.isComposing(), "COLD_SPACE_RETAINS_PREEDIT");
        c.setEngine(engine);
        check(client.committed.empty(), "ATTACH_ENGINE_NEVER_COMMITS_BY_ITSELF");
#ifdef WOWTYPE_COLD_DEFERRED
        // Models only the host's explicit authorized action; setEngine is NOT it.
        c.resumeDeferredEngineInput();
#else
        c.handle(KeyInput::character(' '));
#endif
        check(client.committed == "你好" && !c.isComposing(), "LATE_ENGINE_NO_RAW_OR_DUPLICATE_COMMIT");
#ifdef WOWTYPE_COLD_DEFERRED
        c.resumeDeferredEngineInput();
        check(client.committed == "你好" && !c.hasDeferredEngineInput(), "AUTHORIZED_RESUME_IS_ONE_SHOT");
#endif
    }
    {
        Client client;
        Composer c(nullptr, &client);
        type(c, "nihao ");
        c.handle(KeyInput::key(keysym::escape));
        c.setEngine(engine);
#ifdef WOWTYPE_COLD_DEFERRED
        c.resumeDeferredEngineInput();
#endif
        check(client.committed.empty() && !c.isComposing(), "ESCAPE_CANCELS_COLD_CONFIRMATION");
    }
    {
        Client client;
        Composer c(nullptr, &client);
        type(c, "nihao");
        c.handle(KeyInput::key(keysym::returnKey));
        c.setEngine(engine);
#ifdef WOWTYPE_COLD_DEFERRED
        c.resumeDeferredEngineInput();
#endif
        check(client.committed == "nihao" && !c.isComposing(), "EXPLICIT_RETURN_REMAINS_RAW_ONCE");
    }
    {
        Client client;
        Composer c(nullptr, &client);
        c.switchMode(Composer::Mode::English);
        check(!c.handle(KeyInput::character('n')) && !c.isComposing() && client.committed.empty(), "EXPLICIT_ENGLISH_UNCHANGED");
    }
    {
        Client client;
        Composer c(engine, &client);
        type(c, "nihao ");
        check(client.committed == "你好" && !c.isComposing(), "READY_ENGINE_NORMAL_COMMIT_UNCHANGED");
    }
#ifdef WOWTYPE_COLD_DEFERRED
    {
        Client client;
        Composer c(nullptr, &client);
        type(c, "nihao a");
        check(client.committed.empty(), "LATER_LETTER_NOT_PREMATURELY_COMMITTED");
        c.setEngine(engine);
        c.resumeDeferredEngineInput();
        check(client.committed == "你好" && c.input() == "a", "SPACE_BOUNDARY_PRECEDES_LATER_LETTER");
    }
    {
        Client client;
        Composer c(nullptr, &client);
        type(c, "nihao  ");
        c.setEngine(engine);
        c.resumeDeferredEngineInput();
        check(client.committed == "你好 " && !c.isComposing(), "SECOND_ACCEPTED_SPACE_IS_NOT_LOST");
    }
#endif
    wowtype_engine_free(engine);
    std::error_code error;
    std::filesystem::remove_all(dir, error);
    std::printf("COLD_CONTRACT failures=%d\n", failures);
    return failures ? 1 : 0;
}
