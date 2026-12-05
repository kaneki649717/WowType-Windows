// Exact-context Composer-only materializer for the cold-engine deferred input FIFO.
// Does not edit the TSF host, existing materializers, workflows, or existing tests.
// Run from the repository root in the cloud workspace:
//   node scripts/apply-cold-composer-v5.mjs             (patch + fixture checks)
//   node scripts/apply-cold-composer-v5.mjs --fixes-only (patch only)
//   node scripts/apply-cold-composer-v5.mjs --tests-only (fixture checks only; no build)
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
  for (const marker of ['AUTHORIZED_RESUME_IS_ONE_SHOT', 'SECOND_ACCEPTED_SPACE_IS_NOT_LOST', 'FIFO_OVERFLOW_PRESERVES_ALL_KEYS', 'ENTER_FALLBACK_PRESERVES_BOUNDARY']) {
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
    s.replace('    bool pairing_ = false;\n};',
              '    bool pairing_ = false;\n    // The first Space and following plain ASCII letters/Spaces are kept in order.\n    // 64 events matches the core pending-input byte bound (all buffered keys are one-byte ASCII).\n    std::deque<KeyInput> deferredEngineInput_;\n    std::string deferredEngineSnapshot_;\n    Mode deferredEngineMode_ = Mode::Chinese;\n    bool replayingDeferredEngineInput_ = false;\n};');
  });

  edit('windows/src/common/composer.cpp', s => {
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
        // The Session did not claim an already-swallowed key (notably Space at
        // idle). Use the real Composer insert path so Session context stays coherent.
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
        } else if (engine_) {
            // Safety net for real input paths: preserve ordering if the host did
            // not already explicitly resume after its current-context gate.
            resumeDeferredEngineInput();
        } else if (isDeferredBufferKey(key) && !isDeferredCommand(key)) {
            if (deferredEngineInput_.size() < deferredEngineInputLimit_) {
                deferredEngineInput_.push_back(key);
                return true;
            }
            // Bounded overflow: drain the whole accepted sequence before this new key.
            fallbackDeferredEngineInput();
        } else {
            // Enter, modifiers, mode changes, resets, and non-replayable edits
            // first resolve the already accepted sequence through the real Session.
            fallbackDeferredEngineInput();
        }
    }
    // 先报给会话：按住 Shift 时按了别的键，这一下就不算单按（下面有的键不交给会话）
    observe(key);`);
    s.replace(`    if (!engine_ && !composing) {
        // 词库还在后台载入：先什么都不吃，字母原样给应用
        return false;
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
    s.replace('void Composer::otherModifierChanged() {\n    WowtypeKey raw{};',
              'void Composer::otherModifierChanged() {\n    fallbackDeferredEngineInput();\n    WowtypeKey raw{};');
    s.replace('    if (target == mode()) {\n        return;\n    }\n    const int raw =',
              '    if (target == mode()) {\n        return;\n    }\n    fallbackDeferredEngineInput();\n    const int raw =');
    s.replace('void Composer::commitComposition() {\n    closeTool();',
              'void Composer::commitComposition() {\n    fallbackDeferredEngineInput();\n    closeTool();');
    s.replace('void Composer::cancel() {\n    closeTool();',
              'void Composer::cancel() {\n    clearDeferredEngineInput();\n    closeTool();');
    s.replace('void Composer::select(int index) {\n    if (index < 0) {\n        return;\n    }\n    const WowtypeFrame *frame =',
              'void Composer::select(int index) {\n    if (index < 0) {\n        return;\n    }\n    fallbackDeferredEngineInput();\n    const WowtypeFrame *frame =');
    s.replace('void Composer::insert(const std::string &text) {\n    if (text.empty()) {\n        return;\n    }\n    applyFrame',
              'void Composer::insert(const std::string &text) {\n    if (text.empty()) {\n        return;\n    }\n    fallbackDeferredEngineInput();\n    applyFrame');
    s.replace('void Composer::toggleEmojiPanel() { applyFrame(wowtype_session_toggle_emoji_panel(session_)); }',
              'void Composer::toggleEmojiPanel() {\n    fallbackDeferredEngineInput();\n    applyFrame(wowtype_session_toggle_emoji_panel(session_));\n}');
    s.replace('void Composer::openTool(Panel panel) {\n    int raw =',
              'void Composer::openTool(Panel panel) {\n    fallbackDeferredEngineInput();\n    int raw =');
    s.replace('void Composer::closeTool() {\n    if (openPanel() == Panel::None) {',
              'void Composer::closeTool() {\n    fallbackDeferredEngineInput();\n    if (openPanel() == Panel::None) {');
  });
}

if (mode !== '--tests-only') materializeComposer();
if (mode !== '--fixes-only') validateFixture();
if (mode !== '--tests-only') execFileSync('git', ['diff', '--cached', '--check'], { stdio: 'inherit' });
console.log(`Cold Composer materializer complete (${mode}); tests are not built or run here.`);
