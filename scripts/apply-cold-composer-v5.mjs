// Exact-context Composer-only materializer for the cold-engine deferred input FIFO.
// Run after the existing preview and privacy materializers, from the repository root:
//   node scripts/apply-cold-composer-v5.mjs             (patch + fixture checks)
//   node scripts/apply-cold-composer-v5.mjs --fixes-only (patch only)
//   node scripts/apply-cold-composer-v5.mjs --tests-only (fixture checks only; no build)
// This script does not edit the TSF host, an existing materializer, or a workflow.
import { existsSync, readFileSync } from 'node:fs';
import { execFileSync } from 'node:child_process';
import { edit } from './preview-edit.mjs';

const fixture = 'windows/tests/cold_composer_fifo_test.cpp';
const args = process.argv.slice(2);
if (args.length > 1 || (args.length === 1 && !['--all', '--fixes-only', '--tests-only', '--help'].includes(args[0]))) {
  throw new Error('Usage: node scripts/apply-cold-composer-v5.mjs [--all|--fixes-only|--tests-only]');
}
if (args[0] === '--help') {
  console.log('No args/--all: materialize Composer changes and validate the standalone fixture. --fixes-only: patch only. --tests-only: validate fixture only; does not build/run tests.');
  process.exit(0);
}
const mode = args[0] || '--all';

function validateFixture() {
  if (!existsSync(fixture)) throw new Error(`Missing standalone regression fixture: ${fixture}`);
  const text = readFileSync(fixture, 'utf8');
  for (const marker of ['AUTHORIZED_RESUME_IS_ONE_SHOT', 'SECOND_ACCEPTED_SPACE_IS_PRESERVED_AS_LITERAL_WHEN_IDLE', 'FIFO_OVERFLOW_PRESERVES_ALL_KEYS', 'ENTER_FALLBACK_PRESERVES_BOUNDARY', 'BUILTIN_NO_ENGINE_CANDIDATE_NOT_DEFERRED']) {
    if (!text.includes(marker)) throw new Error(`Missing regression case ${marker} in ${fixture}`);
  }
  console.log(`${fixture}: required Composer/Session regression cases present (not executed)`);
}

function materializeComposer() {
  edit('windows/src/common/composer.h', s => {
    s.replace('#include <cstdint>\n#include <functional>\n',
              '#include <cstdint>\n#include <deque>\n#include <functional>\n#include <string>\n');
    s.replace('    void setEngine(WowtypeEngineHandle *engine);\n    void apply(const Config &config);',
              '    void setEngine(WowtypeEngineHandle *engine);\n    /// Cold Space/FIFO state for the host. setEngine never consumes this work.\n    bool hasDeferredEngineInput() const;\n    /// Replay only after the host has validated its current context and ownership.\n    bool resumeDeferredEngineInput();\n    void apply(const Config &config);');
    s.replace('    void configure();\n    bool handleIdle(const KeyInput &key);',
              '    static constexpr std::size_t deferredEngineInputLimit_ = 64;\n    bool isDeferredBufferKey(const KeyInput &key) const;\n    bool isDeferredCommand(const KeyInput &key) const;\n    bool shouldDeferEngineSpace(const KeyInput &key) const;\n    void clearDeferredEngineInput();\n    void fallbackDeferredEngineInput();\n    void replayDeferredEngineKeys(std::deque<KeyInput> keys, bool literalOnly);\n    void preserveDeferredKey(const KeyInput &key);\n    void configure();\n    bool handleIdle(const KeyInput &key);');
    // Apply after the privacy materializer, which already adds effectiveHints_.
    s.replace('    bool pairing_ = false;\n    uint32_t effectiveHints_ = 0;\n};',
              '    bool pairing_ = false;\n    uint32_t effectiveHints_ = 0;\n    // The first Space and following plain ASCII letters/Spaces stay ordered.\n    // 64 one-byte events align with the core pending-input bound.\n    std::deque<KeyInput> deferredEngineInput_;\n    std::string deferredEngineSnapshot_;\n    Mode deferredEngineMode_ = Mode::Chinese;\n    bool replayingDeferredEngineInput_ = false;\n};');
  });

  edit('windows/src/common/composer.cpp', s => {
    s.replace('#include <chrono>\n', '#include <chrono>\n#include <utility>\n');
    s.replace('    if (engine_ && isComposing()) {',
              '    if (engine_ && isComposing() && !hasDeferredEngineInput()) {');
    s.replace('void Composer::apply(const Config &config) {', String.raw`bool Composer::hasDeferredEngineInput() const { return !deferredEngineInput_.empty(); }

bool Composer::isDeferredBufferKey(const KeyInput &key) const {
    constexpr uint32_t disallowed = mod::shift | mod::caps | mod::control | mod::alt | mod::super;
    if (key.release || (key.modifiers & disallowed) != 0 || key.hasShortcutModifier()) return false;
    return key.isLetter() || key.keysym == static_cast<uint32_t>(' ');
}

bool Composer::isDeferredCommand(const KeyInput &key) const {
    if (modeKeyAction(key)) return true;
    const auto emoji = config_.emojiKey();
    return emoji && emoji->matches(key);
}

bool Composer::shouldDeferEngineSpace(const KeyInput &key) const {
    constexpr uint32_t disallowed = mod::shift | mod::caps | mod::control | mod::alt | mod::super;
    return !replayingDeferredEngineInput_ && !engine_ && mode() == Mode::Chinese && isComposing() &&
           key.keysym == static_cast<uint32_t>(' ') && (key.modifiers & disallowed) == 0 &&
           !key.hasShortcutModifier() && !isDeferredCommand(key) && openPanel() == Panel::None &&
           input() != "v" && allCandidates().empty();
}

void Composer::clearDeferredEngineInput() {
    deferredEngineInput_.clear();
    deferredEngineSnapshot_.clear();
    deferredEngineMode_ = Mode::Chinese;
}

void Composer::preserveDeferredKey(const KeyInput &key) {
    if (const auto ascii = key.ascii()) {
        // The Session did not claim an already-swallowed key (notably idle Space).
        // Use Composer::insert so the real Session remains coherent.
        insert(std::string(1, static_cast<char>(*ascii)));
    }
}

void Composer::replayDeferredEngineKeys(std::deque<KeyInput> keys, bool literalOnly) {
    const bool wasReplaying = replayingDeferredEngineInput_;
    replayingDeferredEngineInput_ = true;
    if (literalOnly) {
        // The captured Session snapshot no longer matches. Finish the current
        // preedit, then preserve every accepted event literally rather than
        // applying an old Space to unrelated input.
        commitComposition();
        if (client_) {
            for (const auto &key : keys) {
                if (const auto ascii = key.ascii()) client_->insertText(std::string(1, static_cast<char>(*ascii)));
            }
        }
    } else {
        // Re-enter the actual Composer/Session path; do not duplicate pinyin rules here.
        for (const auto &key : keys) {
            if (!handle(key)) preserveDeferredKey(key);
        }
    }
    replayingDeferredEngineInput_ = wasReplaying;
}

void Composer::fallbackDeferredEngineInput() {
    if (deferredEngineInput_.empty()) return;
    auto keys = std::move(deferredEngineInput_);
    const std::string snapshot = std::move(deferredEngineSnapshot_);
    const Mode expectedMode = deferredEngineMode_;
    clearDeferredEngineInput();
    const bool sameComposition = mode() == expectedMode && isComposing() && input() == snapshot;
    replayDeferredEngineKeys(std::move(keys), !sameComposition);
}

bool Composer::resumeDeferredEngineInput() {
    if (!engine_ || deferredEngineInput_.empty()) return false;
    auto keys = std::move(deferredEngineInput_);
    const std::string snapshot = std::move(deferredEngineSnapshot_);
    const Mode expectedMode = deferredEngineMode_;
    clearDeferredEngineInput(); // Clear before Session/Client callbacks can reenter.
    const bool sameComposition = mode() == expectedMode && isComposing() && input() == snapshot;
    replayDeferredEngineKeys(std::move(keys), !sameComposition);
    return true;
}

void Composer::apply(const Config &config) {`);
    s.replace(`bool Composer::handle(const KeyInput &key) {
    if (key.release) {
        return false;
    }
    // 先报给会话：按住 Shift 时按了别的键，这一下就不算单按（下面有的键不交给会话）
    observe(key);`, `bool Composer::handle(const KeyInput &key) {
    if (key.release) {
        return false;
    }
    if (!replayingDeferredEngineInput_ && hasDeferredEngineInput()) {
        if (key.keysym == keysym::escape && !key.hasShortcutModifier()) {
            // Explicit cancellation intentionally discards the Space intent and its queued suffix.
            clearDeferredEngineInput();
        } else if (isDeferredBufferKey(key) && !isDeferredCommand(key)) {
            if (deferredEngineInput_.size() < deferredEngineInputLimit_) {
                deferredEngineInput_.push_back(key);
                return true;
            }
            // Bounded overflow: drain the accepted sequence before this new key.
            fallbackDeferredEngineInput();
        } else {
            // Enter, modifiers, mode changes, resets, and non-replayable edits
            // resolve accepted input through the real Session before this key.
            fallbackDeferredEngineInput();
        }
    }
    // 先报给会话：按住 Shift 时按了别的键，这一下就不算单按（下面有的键不交给会话）
    observe(key);`);
    // The preview materializer has already enabled cold preedit without an engine.
    s.replace(`    if (!engine_ && !composing) {
        // The core supports preedit without an engine and keeps it when the engine attaches.
        // Start only with a normal letter; keep the old passthrough for other idle keys.
        if (!key.isLetter() || key.hasShortcutModifier() || (key.modifiers & mod::caps)) return false;
    }`, `    if (!engine_ && !composing) {
        // Cold Chinese preedit is local and editable; only ordinary letters start it.
        // Preserve the old passthrough for shortcuts, CapsLock text, and non-letters.
        if (!key.isLetter() || key.hasShortcutModifier() || (key.modifiers & mod::caps)) return false;
    }`);
    s.replace(`    if (!composing) {
        return handleIdle(key);
    }
    return handleComposing(key);`, `    if (!composing) {
        return handleIdle(key);
    }
    if (shouldDeferEngineSpace(key)) {
        deferredEngineSnapshot_ = input();
        deferredEngineMode_ = mode();
        deferredEngineInput_.push_back(key);
        return true;
    }
    return handleComposing(key);`);
    s.replace('bool Composer::shiftChanged(bool down, bool otherModifiers, uint64_t nowMs, bool right, uint32_t code, bool repeat) {\n    configure();',
              'bool Composer::shiftChanged(bool down, bool otherModifiers, uint64_t nowMs, bool right, uint32_t code, bool repeat) {\n    fallbackDeferredEngineInput();\n    configure();');
    // Privacy materialization refreshes hints before this observe operation.
    s.replace('    raw.hints = updateInputHints();\n    followObserved(wowtype_session_key(session_, &raw));',
              '    raw.hints = updateInputHints();\n    fallbackDeferredEngineInput();\n    followObserved(wowtype_session_key(session_, &raw));');
    s.replace('    if (target == mode()) {\n        return;\n    }\n    const int raw =',
              '    if (target == mode()) {\n        return;\n    }\n    fallbackDeferredEngineInput();\n    const int raw =');
    s.replace('void Composer::commitComposition() {\n    updateInputHints();\n    closeTool();',
              'void Composer::commitComposition() {\n    updateInputHints();\n    fallbackDeferredEngineInput();\n    closeTool();');
    s.replace('void Composer::cancel() {\n    updateInputHints();\n    closeTool();',
              'void Composer::cancel() {\n    updateInputHints();\n    clearDeferredEngineInput();\n    closeTool();');
    s.replace('    if (index < 0) {\n        return;\n    }\n    const WowtypeFrame *frame = wowtype_session_select',
              '    if (index < 0) {\n        return;\n    }\n    fallbackDeferredEngineInput();\n    const WowtypeFrame *frame = wowtype_session_select');
    s.replace('    updateInputHints();\n    applyFrame(wowtype_session_commit_text',
              '    fallbackDeferredEngineInput();\n    updateInputHints();\n    applyFrame(wowtype_session_commit_text');
    s.replace('void Composer::toggleEmojiPanel() {\n    updateInputHints();',
              'void Composer::toggleEmojiPanel() {\n    fallbackDeferredEngineInput();\n    updateInputHints();');
    s.replace('void Composer::openTool(Panel panel) {\n    updateInputHints();',
              'void Composer::openTool(Panel panel) {\n    fallbackDeferredEngineInput();\n    updateInputHints();');
    s.replace('void Composer::closeTool() {\n    updateInputHints();',
              'void Composer::closeTool() {\n    fallbackDeferredEngineInput();\n    updateInputHints();');
  });

  // Keep the existing privacy regression aligned with the deferred local Space.
  edit('windows/tests/composer_test.cpp', s => {
    s.replace(`        FakeClient cold;
        cold.fieldHints = privateHints;
        cold.translationAllowed = false;
        Composer coldComposer(nullptr, &cold);
        int coldStats = 0;
        coldComposer.onCommitStats = [&](const std::string &, const std::string &, const std::string &, int) { ++coldStats; };
        type(coldComposer, "nihao ");
        check(cold.committed == "nihao" && !coldComposer.isComposing() && coldStats == 0,
              "v5 privacy: unknown scope can commit cold local input without statistics");
        cold.fieldHints = 0;
        cold.translationAllowed = true;
        coldComposer.setEngine(engine);
        type(coldComposer, "nihao ");
        check(cold.committed == "nihao你好" && coldStats == 1,
              "v5 privacy: cold unknown commit does not poison later known input");`, `        FakeClient cold;
        cold.fieldHints = privateHints;
        cold.translationAllowed = false;
        Composer coldComposer(nullptr, &cold);
        int coldStats = 0, coldLearned = 0;
        coldComposer.onCommitStats = [&](const std::string &, const std::string &, const std::string &, int) { ++coldStats; };
        coldComposer.onCommit = [&](const std::string &) { ++coldLearned; };
        type(coldComposer, "nihao ");
        check(cold.committed.empty() && coldComposer.input() == "nihao" && coldComposer.isComposing() &&
                  coldComposer.hasDeferredEngineInput() && coldStats == 0,
              "v5 privacy: unknown scope retains cold local confirmation without statistics");
        coldComposer.setEngine(engine);
        check(cold.committed.empty() && coldComposer.hasDeferredEngineInput(),
              "v5 privacy: engine attach does not consume the unknown-scope confirmation");
        check(coldComposer.resumeDeferredEngineInput() && cold.committed == "你好" &&
                  !coldComposer.isComposing() && coldStats == 0 && coldLearned == 0,
              "v5 privacy: unknown-scope local confirmation stays NO_LEARN and uncounted");
        cold.fieldHints = 0;
        cold.translationAllowed = true;
        type(coldComposer, "kaixin ");
        check(cold.committed == "你好开心" && coldStats == 1 && coldLearned == 1,
              "v5 privacy: a fresh known-scope composition recovers learning and statistics");`);
  });
}

if (mode !== '--tests-only') materializeComposer();
if (mode !== '--fixes-only') validateFixture();
if (mode !== '--tests-only') execFileSync('git', ['diff', '--cached', '--check'], { stdio: 'inherit' });
console.log(`Cold Composer materializer complete (${mode}); tests are not built or run here.`);
