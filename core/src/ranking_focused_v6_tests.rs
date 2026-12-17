//! Focused full-input regressions for exact personal selection and legacy aliases.
use super::*;
use crate::session::{Config, Key, Session};
use std::sync::{atomic::{AtomicU64, Ordering}, Arc};
static NEXT: AtomicU64 = AtomicU64::new(0);

struct Store(std::path::PathBuf);
impl Store {
    fn new() -> Self {
        let path = std::env::temp_dir().join(format!("wowtype-focused-v6-{}-{}", std::process::id(), NEXT.fetch_add(1, Ordering::Relaxed)));
        std::fs::create_dir_all(&path).unwrap();
        Self(path)
    }
}
impl Drop for Store { fn drop(&mut self) { let _ = std::fs::remove_dir_all(&self.0); } }

fn start(engine: &Engine, dir: &std::path::Path) {
    engine.start_learning_store(dir).unwrap();
    engine.save_learning().unwrap();
}

fn exact_pick(engine: &Engine, input: &str, word: &str) -> (String, f32, f32, f32, bool, u64) {
    let core_candidate = engine.input(input).into_iter().find(|c| c.text == word)
        .unwrap_or_else(|| panic!("missing core candidate {word}/{input}"));
    assert_eq!(core_candidate.pinyin, input, "core candidate is not the exact requested full reading");
    assert_eq!(core_candidate.features.coverage_score, 1.0);
    assert_eq!(core_candidate.features.typo_count, 0.0);
    assert_eq!(core_candidate.features.prefix_completion, 0.0);
    assert_eq!(core_candidate.features.full_jianpin, 0.0);
    assert!(!core_candidate.features.fuzzy);

    // Use the actual session selection path so this exercises the same learning callback as the UI.
    let mut session = Session::with_engine(engine);
    session.configure(Config { page_size: 5, emoji_suggest: false, date_time: false, ..Config::default() });
    for ch in input.chars() { session.key(&Key::char(ch)); }
    let candidates = session.candidates();
    let i = candidates.iter().position(|c| c.text == word)
        .unwrap_or_else(|| panic!("missing session candidate {word}/{input}: {candidates:?}"));
    let selected = candidates[i].clone();
    assert_eq!(selected.pinyin, input, "session selection is not the exact requested full reading");
    assert_eq!(session.choose(i).commit.as_deref(), Some(word));
    engine.set_context("");
    let count = engine.personal_reading_count_v6(word, input);
    (selected.text, core_candidate.features.history_use_count, core_candidate.features.coverage_score,
        core_candidate.features.prefix_completion, core_candidate.features.fuzzy, count)
}

#[test]
fn v6_focused_exact_jin_picks_promote_low_frequency_jin_candidate_and_survive_restart() {
    let dir = Store::new();
    let make = || Engine::new(
        Arc::new(MemoryLexicon::from_tsv_str("jin\t今\t9000000\njin\t锦\t1\n").unwrap()),
        Arc::new(BigramLm::default()),
    ).with_config(EngineConfig { max_candidates: 100, ..EngineConfig::default() });
    let engine = make();
    start(&engine, &dir.0);
    assert_eq!(engine.input("jin")[0].text, "今", "fixture needs a strong initial frequency distractor");
    for expected in 1..=3 {
        let (word, pre_heat, coverage, completion, fuzzy, count) = exact_pick(&engine, "jin", "锦");
        assert_eq!(word, "锦");
        assert_eq!(coverage, 1.0);
        assert_eq!(completion, 0.0);
        assert!(!fuzzy);
        assert_eq!(count, expected, "the selected canonical jin reading must persist each time");
        let candidates = engine.input("jin");
        println!("V6_JIN_PICK count={count} pre_history_heat={pre_heat} top={} chosen={:?}", candidates[0].text, candidates.iter().find(|c| c.text == "锦"));
        assert_eq!(candidates[0].text, "锦", "EXACT_JIN_PICK_MUST_PROMOTE_AFTER_EACH_SELECTION");
    }
    engine.save_learning().unwrap();
    let restored = make();
    start(&restored, &dir.0);
    assert_eq!(restored.personal_reading_count_v6("锦", "jin"), 3);
    assert_eq!(restored.input("jin")[0].text, "锦", "jin preference survives restart");
}

#[test]
fn v6_focused_stale_user_ni_alias_does_not_override_real_ni_after_store_start() {
    let dir = Store::new();
    let lex = MemoryLexicon::from_tsv_str("ne\t呢\t179349\nni\t你\t1422192\nni\t呢\t1\n").unwrap();
    let engine = Engine::new(Arc::new(lex), Arc::new(BigramLm::default()));
    let user = dir.0.join("user.tsv");
    std::fs::write(&user, "ni\t呢\t8000000\n").unwrap();
    engine.load_user_dict(&user).unwrap();
    let before = engine.input("ni");
    println!("V6_OLD_NI_ALIAS_BEFORE top={:?} ni_呢={:?}", before.first(), before.iter().find(|c| c.text == "呢"));
    start(&engine, &dir.0);
    let after = engine.input("ni");
    println!("V6_OLD_NI_ALIAS_AFTER top={:?} ni_呢={:?}", after.first(), after.iter().find(|c| c.text == "呢"));
    assert_eq!(after[0].text, "你", "Unconfirmed legacy imported ni alias must not outrank the actual ni reading after v6 store snapshot");
    assert_eq!(engine.personal_reading_count_v6("呢", "ni"), 0);
    assert_eq!(engine.personal_reading_count_v6("呢", "ne"), 0, "TSV frequency is not a confirmed ne pick either");
}
