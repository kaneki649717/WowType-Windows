// Apply after the two 0714 patches and all v4 materializers, on hosted runners only.
// --tests-only installs regressions that use ONLY the old public API: compile failures
// are never red evidence. Then --fixes-only adds production edits plus new-API tests.
import { edit } from './preview-edit.mjs';
import { readFileSync, writeFileSync } from 'node:fs';
import { execFileSync } from 'node:child_process';

const args = process.argv.slice(2);
if (args.some(a => !['--tests-only', '--fixes-only'].includes(a)) || args.length > 1) {
  throw new Error('Usage: node scripts/apply-input-privacy-v5.mjs [--tests-only|--fixes-only]');
}
const testsOnly = args.includes('--tests-only');
const fixesOnly = args.includes('--fixes-only');

if (!testsOnly) {
  edit('core/src/session.rs', s => {
    s.replace('    /// 处理一次按键。\n    pub fn key(&mut self, key: &Key) -> Frame {', `    /// Update field policy without synthesizing a key (especially not OBSERVE,
    /// which would prematurely flush the pending single-Shift/double-tap timer).
    /// Restrictions belong to all unfinished text, not merely the current key.
    /// Commit/cancel/Esc/delete-to-empty/reset release them on the next fresh input;
    /// clearing only pinyin does NOT release them while translation or a tool remains.
    pub fn update_input_hints(&mut self, hints: u32) -> u32 {
        let pending_text = self.composing() || !self.selections.is_empty()
            || !self.translation.source.is_empty() || self.pending.is_some() || self.tool.is_some();
        let private = key_hints::NO_LEARN | key_hints::NO_TRANSLATE;
        let retained = if pending_text { self.hints & private } else { 0 };
        if !pending_text && self.sensitive() {
            // A later ordinary composition must not learn/log the private commit as context.
            self.set_context("");
        }
        self.hints = hints | retained;
        self.hints
    }

    /// 处理一次按键。
    pub fn key(&mut self, key: &Key) -> Frame {`);
    s.replace(`        if matches!(key.keysym, keysym::SHIFT_L | keysym::SHIFT_R) || key.release {
            self.hints |= key.hints & (key_hints::NO_LEARN | key_hints::NO_TRANSLATE | key_hints::NO_AUTO_SPACE);
        } else {
            self.hints = key.hints;
        }
        if let Some(handled) = self.shift_key(key) {`, `        let hints = if matches!(key.keysym, keysym::SHIFT_L | keysym::SHIFT_R) || key.release {
            self.hints | (key.hints & (key_hints::NO_LEARN | key_hints::NO_TRANSLATE | key_hints::NO_AUTO_SPACE))
        } else {
            key.hints
        };
        let private = self.update_input_hints(hints) & (key_hints::NO_LEARN | key_hints::NO_TRANSLATE);
        if let Some(handled) = self.shift_key(key) {`);
    s.replace(`            // 外壳报 Shift 时不带提示：留着上一个键的（密码框里双击 Shift 进不了「译」，#191）
            self.hints = key.hints;`, `            // Keep composition privacy, including across the stale-surroundings adjustment.
            self.hints = key.hints | private;`);
    s.replace('        if state.tool == (Tool::Emoji { symbols: false }) {\n            crate::recent_emoji::remember(&text);', '        if state.tool == (Tool::Emoji { symbols: false }) && !self.sensitive() {\n            crate::recent_emoji::remember(&text);');
    s.replace('                crate::recent_emoji::remember(&chosen.emoji);', '                if !self.sensitive() {\n                    crate::recent_emoji::remember(&chosen.emoji);\n                }');
    s.replace('    fn request_translation(&mut self) {\n        if let Some(translator) = self.translator {', '    fn request_translation(&mut self) {\n        if !self.translating() { return; }\n        if let Some(translator) = self.translator {');
  });

  edit('core/src/session_ffi.rs', s => {
    s.replace('/// 处理一次按键。session 或 key 为 NULL 时返回 NULL。\n#[no_mangle]', `/// Refresh field policy without a key, frame publication, or Shift timer side effects.
/// Returns the effective (possibly sticky) hints; a null session fails closed.
#[no_mangle]
pub unsafe extern "C" fn wowtype_session_set_input_hints(session: *mut WowtypeSession, hints: u32) -> u32 {
    match unsafe { session.as_mut() } {
        Some(handle) => handle.session.update_input_hints(hints),
        None => hints | WOWTYPE_KEY_HINT_NO_LEARN | WOWTYPE_KEY_HINT_NO_TRANSLATE,
    }
}

/// 处理一次按键。session 或 key 为 NULL 时返回 NULL。
#[no_mangle]`);
  });
  edit('core/include/wowtype_core.h', s => {
    s.replace('const WowtypeFrame *wowtype_session_key(WowtypeSession *session, const WowtypeKey *key);', `const WowtypeFrame *wowtype_session_key(WowtypeSession *session, const WowtypeKey *key);
/* ABI 1.23: Refresh field policy before a non-key action/timer, without processing
 * a key or consuming a frame. Returns effective hints: NO_LEARN/NO_TRANSLATE
 * remain set until all current pinyin/translation/pending text/tool input has
 * ended. A new input after that boundary may restore normal policy. NULL fails
 * closed. The Windows shell ships with the matching statically linked core. */
uint32_t wowtype_session_set_input_hints(WowtypeSession *session, uint32_t hints);`);
  });
  edit('windows/src/common/composer.h', s => {
    s.replace('    bool translating() const;', '    bool translating() const;\n    /// Refresh privacy without a synthetic key; also used before TSF key statistics.\n    uint32_t updateInputHints();');
    s.replace('    bool pairing_ = false;', '    bool pairing_ = false;\n    uint32_t effectiveHints_ = 0;');
  });
  edit('windows/src/common/composer.cpp', s => {
    s.replace(`bool Composer::translating() const {
    return mode() == Mode::Translate && translator_ && client_ && client_->allowsTranslation();
}`, `bool Composer::translating() const {
    return mode() == Mode::Translate && translator_ && client_ && client_->allowsTranslation() &&
           (effectiveHints_ & WOWTYPE_KEY_HINT_NO_TRANSLATE) == 0;
}

uint32_t Composer::updateInputHints() {
    uint32_t hints = client_ ? client_->inputHints() : WOWTYPE_KEY_HINT_NO_LEARN | WOWTYPE_KEY_HINT_NO_TRANSLATE;
    if (!client_ || !client_->allowsTranslation()) hints |= WOWTYPE_KEY_HINT_NO_TRANSLATE;
    effectiveHints_ = wowtype_session_set_input_hints(session_, hints);
    return effectiveHints_;
}`);
    s.replace(`    raw.repeat = repeat ? 1 : 0;
    if (client_) {
        raw.hints |= client_->inputHints();
        if (!client_->allowsTranslation()) {
            raw.hints |= WOWTYPE_KEY_HINT_NO_TRANSLATE;
        }
    }
    const WowtypeFrame *frame = wowtype_session_key(session_, &raw);`, `    raw.repeat = repeat ? 1 : 0;
    raw.hints = updateInputHints();
    const WowtypeFrame *frame = wowtype_session_key(session_, &raw);`);
    s.replace(`void Composer::otherModifierChanged() {
    WowtypeKey raw{};
    raw.size = sizeof(WowtypeKey);
    raw.action = WOWTYPE_KEY_ACTION_OBSERVE;
    raw.time_ms = now();
    if (client_) {
        raw.hints |= client_->inputHints();
        if (!client_->allowsTranslation()) {
            raw.hints |= WOWTYPE_KEY_HINT_NO_TRANSLATE;
        }
    }
    followObserved(wowtype_session_key(session_, &raw));
}`, `void Composer::otherModifierChanged() {
    WowtypeKey raw{};
    raw.size = sizeof(WowtypeKey);
    raw.action = WOWTYPE_KEY_ACTION_OBSERVE;
    raw.time_ms = now();
    raw.hints = updateInputHints();
    followObserved(wowtype_session_key(session_, &raw));
}`);
    s.replace(`    raw.release = key.release ? 1 : 0;
    raw.action = WOWTYPE_KEY_ACTION_OBSERVE;
    raw.time_ms = now();
    if (client_) {
        raw.hints |= client_->inputHints();
        if (!client_->allowsTranslation()) {
            raw.hints |= WOWTYPE_KEY_HINT_NO_TRANSLATE;
        }
    }
    followObserved(wowtype_session_key(session_, &raw));`, `    raw.release = key.release ? 1 : 0;
    raw.action = WOWTYPE_KEY_ACTION_OBSERVE;
    raw.time_ms = now();
    raw.hints = updateInputHints();
    followObserved(wowtype_session_key(session_, &raw));`);
    s.replace(`    if (client_) {
        // 应用说了是密码框、网址框这些（TSF 的 InputScope）
        raw.hints |= client_->inputHints();
    }
    if (client_ && !client_->allowsTranslation()) {
        // 密码框：「译」里也照常上屏、不往外发，进出「译」的键进不去
        raw.hints |= WOWTYPE_KEY_HINT_NO_TRANSLATE;
    }`, '    raw.hints = updateInputHints();');
    for (const signature of [
      'void Composer::switchMode(Mode target) {',
      'void Composer::commitComposition() {',
      'void Composer::cancel() {',
      'void Composer::select(int index) {',
      'void Composer::openTool(Panel panel) {',
      'void Composer::closeTool() {',
    ]) s.replace(signature, signature + '\n    updateInputHints();');
    s.replace('    applyFrame(wowtype_session_commit_text(session_, text.c_str(), reliablePreviousCharacter()));', '    updateInputHints();\n    applyFrame(wowtype_session_commit_text(session_, text.c_str(), reliablePreviousCharacter()));');
    s.replace('void Composer::toggleEmojiPanel() { applyFrame(wowtype_session_toggle_emoji_panel(session_)); }', 'void Composer::toggleEmojiPanel() {\n    updateInputHints();\n    applyFrame(wowtype_session_toggle_emoji_panel(session_));\n}');
    s.replace(`        const std::string text = frame->commit;
        client_->insertText(text);
        if (onCommitStats) {`, `        const std::string text = frame->commit;
        const bool privateCommit = (effectiveHints_ & WOWTYPE_KEY_HINT_NO_LEARN) != 0;
        client_->insertText(text);
        if (!privateCommit && onCommitStats) {`);
    s.replace('        if (frame->learned && onCommit) {', '        if (!privateCommit && frame->learned && onCommit) {');
    s.replace(`uint32_t Composer::pollTranslation() {
    const WowtypeFrame *frame = wowtype_session_tick(session_, now());`, `uint32_t Composer::pollTranslation() {
    // Scope may change without a key. Cancel only translation, NOT the whole
    // session: its independent single-Shift/double-tap deadline must still run.
    const bool blocked = (updateInputHints() & WOWTYPE_KEY_HINT_NO_TRANSLATE) != 0;
    const bool refreshLocal = blocked && (!translateSource().empty() || !translateDrawn_.empty());
    if (blocked) {
        wowtype_session_translate_clear(session_);
        translateDrawn_.clear();
    }
    const WowtypeFrame *frame = wowtype_session_tick(session_, now());`);
    s.replace('    } else if (frame->translating && translateSignature(frame) != translateDrawn_) {', '    } else if (refreshLocal || (frame->translating && translateSignature(frame) != translateDrawn_)) {');
  });
  edit('windows/src/tsf/text_service.cpp', s => {
    s.replace('        host.recordKey(hardwareKeyCode(static_cast<uint32_t>(lParam)), !around_.scopeKnown || around_.password);', '        host.recordKey(hardwareKeyCode(static_cast<uint32_t>(lParam)),\n                       (composer_->updateInputHints() & WOWTYPE_KEY_HINT_NO_LEARN) != 0);');
    s.replace(`        readSurroundings(currentContext());
        const Composer::Mode modeBefore = composer_->mode();
        if (!allowsTranslation() && composer_->translating()) composer_->cancel();
        const uint32_t wake = composer_->pollTranslation();`, `        ComPtr<ITfContext> context = focusContext_;
        const FocusReadIdentity read{activationEpoch_, focusGeneration_, focusSession_};
        readSurroundings(context.Get());
        if (!composer_ || !context || !inputReadCurrent(read, context.Get())) {
            if (window_) window_->killTimer(kTranslateTimer);
            return;
        }
        const Composer::Mode modeBefore = composer_->mode();
        // Composer refreshes field policy before tick; translating() itself already
        // checks that policy and cannot be used to detect a forbidden pending job.
        const uint32_t wake = composer_->pollTranslation();`);
  });

  // New API coverage is added only with the implementation, never used as old-red evidence.
  edit('core/tests/session_keys.rs', s => {
    s.replace('#[test]\nfn password_fields_learn_nothing() {', `#[test]
fn v5_privacy_policy_update_does_not_flush_shift_or_start_translation() {
    use wowtype_core::session::{key_hints, Mode};
    let mut session = with(engine());
    session.configure(Config { shift_double_tap: true, ..Config::default() });
    session.key(&shift(keysym::SHIFT_L, false, 1000));
    session.key(&shift(keysym::SHIFT_L, true, 1080));
    session.update_input_hints(key_hints::NO_LEARN | key_hints::NO_TRANSLATE);
    assert_eq!(session.mode(), Mode::Chinese);
    assert_eq!(session.tick(1100).mode, Mode::Chinese);
    assert_eq!(session.tick(1500).mode, Mode::English);

    let t: &'static FakeTranslator = Box::leak(Box::default());
    let mut session = translating(t);
    type_keys(&mut session, "nihao<sp>");
    session.update_input_hints(key_hints::NO_LEARN | key_hints::NO_TRANSLATE);
    session.update_input_hints(0);
    session.tick(1000);
    assert!(t.started.borrow().is_empty());
    session.clear_translation();
    assert_eq!(session.update_input_hints(0), 0);
}

#[test]
fn password_fields_learn_nothing() {`);
  });
}

if (!fixesOnly) {
  edit('core/tests/session_keys.rs', s => {
    s.replace('#[test]\nfn password_fields_learn_nothing() {', `// These regression tests deliberately use the pre-v5 public API for valid old-red evidence.
#[test]
fn v5_privacy_unknown_to_known_composition_never_learns_or_traces() {
    use wowtype_core::session::key_hints;
    let e = engine();
    let mut session = with(e);
    session.set_trace(true);
    session.key(&Key { hints: key_hints::NO_LEARN | key_hints::NO_TRANSLATE, ..Key::char('n') });
    let frame = type_keys(&mut session, "ihao<sp>");
    assert_eq!(frame.commit.as_deref(), Some("你好"));
    assert!(!frame.learned, "scope recovery must not declassify an existing composition");
    assert_eq!(e.history_count("你好"), 0);
    assert!(session.take_trace().is_empty(), "private input must not enter developer logs");
    let frame = type_keys(&mut session, "kaixin<sp>");
    assert!(frame.learned, "a genuinely new ordinary composition still learns");
    assert_eq!(e.history_count("开心"), 1);
    let trace = session.take_trace();
    assert!(!trace.is_empty());
    assert!(trace.iter().all(|event| !event.to_string().contains("你好")), "private context must not leak later");
}

#[test]
fn v5_privacy_unknown_pinyin_never_becomes_network_source() {
    use wowtype_core::session::key_hints;
    let t: &'static FakeTranslator = Box::leak(Box::default());
    let mut session = translating(t);
    session.key(&Key { hints: key_hints::NO_LEARN | key_hints::NO_TRANSLATE, ..Key::char('n') });
    let frame = type_keys(&mut session, "ihao<sp>");
    session.tick(1000);
    assert!(t.started.borrow().is_empty(), "untrusted-scope pinyin must stay local after scope recovery");
    assert_eq!(frame.commit.as_deref(), Some("你好"));
    assert!(session.translate_source().is_empty());
    type_keys(&mut session, "kaixin<sp>");
    session.tick(2000);
    assert_eq!(*t.started.borrow(), ["开心"], "fresh known-scope translation remains usable");
}

#[test]
fn v5_privacy_pending_source_stays_restricted_across_observe() {
    use wowtype_core::session::{key_hints, KeyAction};
    let t: &'static FakeTranslator = Box::leak(Box::default());
    let mut session = translating(t);
    type_keys(&mut session, "nihao<sp>");
    session.key(&Key { hints: key_hints::NO_LEARN | key_hints::NO_TRANSLATE, ..Key::action(KeyAction::Observe) });
    session.key(&Key::action(KeyAction::Observe));
    session.tick(1000);
    assert!(t.started.borrow().is_empty(), "OBSERVE must not re-enable a restricted pending source");
}

#[test]
fn v5_privacy_all_text_end_boundaries_release_for_fresh_input() {
    use wowtype_core::session::{key_hints, Mode};
    for boundary in ["escape", "delete", "reset", "commit-reset", "enter", "mode", "candidate"] {
        let e = engine();
        let mut session = with(e);
        type_keys_with(&mut session, "nihao", |key| Key {
            hints: key_hints::NO_LEARN | key_hints::NO_TRANSLATE, ..key
        });
        match boundary {
            "escape" => { type_keys(&mut session, "<esc>"); }
            "delete" => { type_keys(&mut session, "<bs><bs><bs><bs><bs>"); }
            "reset" => { session.reset(false); }
            "commit-reset" => { session.reset(true); }
            "enter" => { type_keys(&mut session, "<cr>"); }
            "mode" => { session.set_mode(Mode::English); session.set_mode(Mode::Chinese); }
            _ => { choose_text(&mut session, "你好"); }
        }
        assert!(!session.composing(), "{boundary}");
        let frame = type_keys(&mut session, "kaixin<sp>");
        assert!(frame.learned, "normal input must recover after {boundary}");
        assert_eq!(e.history_count("开心"), 1, "{boundary}");
    }
}

#[test]
fn v5_privacy_partial_selection_keeps_the_whole_input_private() {
    use wowtype_core::session::{key_hints, KeyAction};
    let e = engine();
    let mut session = with(e);
    type_keys_with(&mut session, "nihaozhongguo", |key| Key {
        hints: key_hints::NO_LEARN | key_hints::NO_TRANSLATE, ..key
    });
    session.key(&Key::action(KeyAction::Observe));
    assert!(!choose_text(&mut session, "你好").learned);
    let frame = choose_text(&mut session, "中国");
    assert_eq!(frame.commit.as_deref(), Some("你好中国"));
    assert!(!frame.learned);
    for word in ["你好", "中国", "你好中国"] { assert_eq!(e.history_count(word), 0); }
}

#[test]
fn password_fields_learn_nothing() {`);
  });

  edit('windows/tests/composer_test.cpp', s => {
    s.replace('    bool translationAllowed = true;', '    bool translationAllowed = true;\n    uint32_t fieldHints = 0;\n    uint32_t inputHints() override { return fieldHints; }');
    s.replace('    wowtype_recent_emoji_path("");\n    check(wowtype_abi_version()', `    wowtype_recent_emoji_path("");
    if (ownLexicon) {
        constexpr uint32_t privateHints = WOWTYPE_KEY_HINT_NO_LEARN | WOWTYPE_KEY_HINT_NO_TRANSLATE;
        // Actual Composer -> C ABI -> Rust Session; no stand-alone policy model.
        FakeClient client;
        Composer c(engine, &client);
        int learned = 0, stats = 0;
        c.onCommit = [&](const std::string &) { ++learned; };
        c.onCommitStats = [&](const std::string &, const std::string &, const std::string &, int) { ++stats; };
        client.fieldHints = privateHints;
        client.translationAllowed = false;
        type(c, "ni");
        client.fieldHints = 0;
        client.translationAllowed = true;
        type(c, "hao");
        c.select(0);
        check(client.committed == "你好" && learned == 0 && stats == 0,
              "v5 privacy: recovered scope does not learn or count prior private pinyin");
        type(c, "nihao ");
        check(learned == 1 && stats == 1, "v5 privacy: new ordinary composition recovers learning and stats");

        FakeClient cold;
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
              "v5 privacy: cold unknown commit does not poison later known input");

        // Scope can become private without another key, including mouse selection.
        FakeClient clicked;
        Composer click(engine, &clicked);
        int clickLearned = 0;
        click.onCommit = [&](const std::string &) { ++clickLearned; };
        type(click, "nihao");
        clicked.fieldHints = privateHints;
        clicked.translationAllowed = false;
        click.select(0);
        check(clicked.committed == "你好" && clickLearned == 0,
              "v5 privacy: mouse selection refreshes input policy without a key");

        const auto emojiPath = dir / "privacy-emoji.txt";
        wowtype_recent_emoji_path(emojiPath.string().c_str());
        FakeClient emojiClient;
        Composer emoji(engine, &emojiClient);
        emojiClient.fieldHints = privateHints;
        type(emoji, "kaixin");
        const auto choices = emoji.allCandidates();
        const auto smile = std::find(choices.begin(), choices.end(), "😊");
        check(smile != choices.end(), "v5 privacy: emoji fixture has the real recommendation");
        if (smile != choices.end()) emoji.select(static_cast<int>(smile - choices.begin()));
        check(!std::filesystem::exists(emojiPath), "v5 privacy: private emoji recommendation is not persisted");
        emoji.openTool(Composer::Panel::Emoji);
        emojiClient.fieldHints = 0;
        emoji.select(0);
        check(!std::filesystem::exists(emojiPath), "v5 privacy: private emoji tool stays private until selection");
        emoji.openTool(Composer::Panel::Emoji);
        emoji.select(0);
        check(std::filesystem::exists(emojiPath), "v5 privacy: fresh ordinary emoji selection still persists");
        wowtype_recent_emoji_path("");

        WowtypeTranslator *translator = wowtype_translate_new();
        // Synthetic text and an intentionally unused endpoint; before-due poll must
        // clear the pending source, so the green test sends no network request.
        wowtype_translate_configure(translator, "http://127.0.0.1:9/v1", "mock", "en", 0, nullptr);
        FakeClient timed;
        Composer timer(engine, &timed);
        Config config;
        config.setValue("Translate", "True");
        timer.setTranslator(translator);
        timer.apply(config);
        uint64_t at = 1000;
        timer.clock = [&] { return at; };
        timer.switchMode(Composer::Mode::Translate);
        type(timer, "nihao ");
        check(timer.translateSource() == "你好" && timed.page && timed.page->translate,
              "v5 privacy: timer fixture has pending translation and its real candidate UI");
        timed.fieldHints = privateHints;
        timed.translationAllowed = false;
        at = 1100;
        timer.pollTranslation();
        check(timer.translateSource().empty() && timed.committed.empty() && !timed.page && timed.marked.empty() &&
                  wowtype_translate_poll(translator) == WOWTYPE_TRANSLATE_IDLE,
              "v5 privacy: timer cancels forbidden translation and removes its stale UI before its deadline");

        // Still composing after a translation source: policy cancellation must
        // redraw the actual local preedit/candidates rather than erase the pinyin.
        timer.cancel();
        timed.fieldHints = 0;
        timed.translationAllowed = true;
        type(timer, "nihao ni");
        check(timer.translateSource() == "你好" && timer.input() == "ni" && timed.page && timed.page->translate,
              "v5 privacy: mixed source/pinyin fixture is drawn in translation UI");
        timed.fieldHints = privateHints;
        timed.translationAllowed = false;
        at = 1200;
        timer.pollTranslation();
        check(timer.translateSource().empty() && timer.input() == "ni" && timed.marked == "ni" &&
                  timed.page && !timed.page->translate && !timed.texts().empty() && timed.committed.empty(),
              "v5 privacy: canceled translation redraws local pinyin without committing or dropping it");
        timer.cancel();
        timer.switchMode(Composer::Mode::Chinese);
        timer.shiftChanged(true, false, 2000, false);
        timer.shiftChanged(false, false, 2080, false);
        at = 2100;
        timer.pollTranslation();
        check(timer.mode() == Composer::Mode::Chinese, "v5 privacy: policy refresh does not prematurely flush Shift");
        at = 2500;
        timer.pollTranslation();
        check(timer.mode() == Composer::Mode::English, "v5 privacy: Shift deadline still runs while translation is forbidden");
        timer.setTranslator(nullptr);
        wowtype_translate_free(translator);
    }
    check(wowtype_abi_version()`);
  });
}

if (!testsOnly) {
  // Add one function without changing old layouts/signatures: ABI 1.22 -> 1.23.
  // Keep exact export-set equality and the old learning requirements in the PE gate.
  edit('core/include/wowtype_core.h', s => {
    s.replace('#define WOWTYPE_ABI_VERSION_MINOR 22', '#define WOWTYPE_ABI_VERSION_MINOR 23');
  });
  edit('core/src/ffi.rs', s => {
    s.replace('pub const ABI_VERSION_MINOR: c_int = 22;', 'pub const ABI_VERSION_MINOR: c_int = 23;');
    s.replace('        assert_eq!(wowtype_abi_version(), 1022);', '        assert_eq!(wowtype_abi_version(), 1023);');
  });
  edit('windows/verify_pe.py', s => {
    s.replace('        if len(required) != 154 or not learning <= required or set(exports) != required:', `        privacy = {"wowtype_session_set_input_hints"}
        if len(required) != 155 or not (learning | privacy) <= required or set(exports) != required:`);
    s.replace('            raise ValueError(f"ABI 1.22 core export contract is incomplete: missing={missing}; extra={extra}")', '            raise ValueError(f"ABI 1.23 core export contract is incomplete: declarations={len(required)} expected=155; missing={missing}; extra={extra}")');
  });
  edit('docs/ABI.md', s => {
    s.replace('## 所有权和生命周期', `### 1.23：会话隐私策略更新

新增 \`uint32_t wowtype_session_set_input_hints(WowtypeSession *session, uint32_t hints)\`。
这是 additive 接口；主版本、旧函数签名和所有已有结构体布局不变。头文件与库的次版本均为 23，
\`wowtype_abi_version()\` 返回 1023，完整 core 导出契约由 154 项增至 155 项。

- 外壳在鼠标选词、模式切换、外部文本提交、定时器等非按键动作之前更新输入框提示；函数不合成按键、
  不切换模式、不运行 Shift 定时器，也不发布或消费 frame，返回本次实际生效的 hints。
- 当前拼音、已选词、翻译原文、待提交文本或工具面板仍未完成时，\`NO_LEARN\` / \`NO_TRANSLATE\`
  只会增加，不会因下一次 scope 读取恢复而解除。结束或放弃全部待处理文本以后，下次策略更新才可恢复。
- NULL 会话返回传入 hints 并附加这两个禁止标志（fail closed）。调用仍遵守单会话单线程约定。
- 仅更新策略不丢弃原文或运行网络请求；Windows Composer 在翻译权限失效的定时回调中清除自己的
  pending translation、重画本地拼音，再正常运行独立 Shift 定时器。未知 scope 不因此被认定为普通输入框。
- 新外壳必须搭配支持 1.23 的核心；本 Windows 包将外壳与同一版本静态核心一起构建。旧客户端可继续使用
  新核心的既有接口。C ABI smoke 与 PE gate 继续验证完整导出集合、旧学习入口及这个新增入口。

## 所有权和生命周期`);
  });

  // This existing C fixture may lack its final newline. Normalize that one byte
  // only after the same staged-source check; all content edits remain exact.
  const smoke = 'tools/abi_smoke.c';
  const source = readFileSync(smoke);
  if (!source.equals(execFileSync('git', ['show', ':' + smoke]))) throw new Error('Staged source mismatch: ' + smoke);
  const text = source.toString('utf8');
  if (text.includes('\r')) throw new Error('Unexpected line endings: ' + smoke);
  if (!text.endsWith('\n')) {
    writeFileSync(smoke, text + '\n', 'utf8');
    execFileSync('git', ['add', '--', smoke]);
  }
  edit(smoke, s => {
    s.replace('    /* 输入会话带引擎（ABI 1.4）：候选列表和分音节 */', `    /* ABI 1.23: call the real exported setter through the public C header. */
    {
        const uint32_t private_hints = WOWTYPE_KEY_HINT_NO_LEARN | WOWTYPE_KEY_HINT_NO_TRANSLATE;
        check(wowtype_abi_version() == WOWTYPE_ABI_VERSION_MAJOR * 1000 + WOWTYPE_ABI_VERSION_MINOR &&
                  WOWTYPE_ABI_VERSION_MAJOR == 1 && WOWTYPE_ABI_VERSION_MINOR == 23,
              "ABI 1.23: runtime and header versions match exactly");
        check(wowtype_session_set_input_hints(NULL, 0) == private_hints,
              "ABI 1.23: null privacy update fails closed");
        WowtypeSession *s = wowtype_session_new(NULL, NULL);
        check(s != NULL, "ABI 1.23: privacy session created");
        WowtypeKey key;
        memset(&key, 0, sizeof key);
        key.size = sizeof key;
        key.keysym = 'n';
        key.hints = wowtype_session_set_input_hints(s, private_hints);
        const WowtypeFrame *f = wowtype_session_key(s, &key);
        check(wowtype_session_set_input_hints(s, 0) == private_hints,
              "ABI 1.23: active composition retains private policy");
        check(f && f->preedit && strcmp(f->preedit, "n") == 0 && !f->commit,
              "ABI 1.23: policy update does not publish or consume a frame");
        key.keysym = ' ';
        key.hints = 0;
        f = wowtype_session_key(s, &key);
        check(f && f->commit && strcmp(f->commit, "n") == 0 && !f->learned,
              "ABI 1.23: local private cold composition can commit");
        check(wowtype_session_set_input_hints(s, 0) == 0,
              "ABI 1.23: completed input releases policy for fresh input");
        wowtype_session_free(s);
    }

    /* 输入会话带引擎（ABI 1.4）：候选列表和分音节 */`);
  });
}
