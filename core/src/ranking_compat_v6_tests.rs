//! Real Engine/Session regressions. Bundled data and owned cloud stores only.
use super::*;
use crate::session::{Config, Key, Session};
use std::sync::{OnceLock, atomic::{AtomicU64, Ordering}};
static NEXT: AtomicU64 = AtomicU64::new(0);
struct Store(std::path::PathBuf);
impl Store {
    fn new() -> Self {
        let dir = std::env::temp_dir().join(format!("wowtype-reading-v6-{}-{}", std::process::id(), NEXT.fetch_add(1, Ordering::Relaxed)));
        std::fs::create_dir_all(&dir).unwrap(); Self(dir)
    }
}
impl Drop for Store { fn drop(&mut self) { let _ = std::fs::remove_dir_all(&self.0); } }
fn actual_data() -> std::path::PathBuf { std::path::PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../dist/data") }
fn actual_engine() -> Engine {
    static LEX: OnceLock<Arc<MemoryLexicon>> = OnceLock::new();
    static LM: OnceLock<Arc<dyn LanguageModel>> = OnceLock::new();
    let lex = LEX.get_or_init(|| Arc::new(MemoryLexicon::from_tsv_path(actual_data().join("lexicon.tsv")).unwrap())).clone();
    let lm = LM.get_or_init(|| crate::lm::load_lm(actual_data().join("words.lm")).unwrap()).clone();
    let e = Engine::new(lex, lm).with_config(EngineConfig { max_candidates: 1000, ..EngineConfig::default() });
    e.prepare_fuzzy(); e.load_nnlm(actual_data().join("nnlm.bin")).unwrap(); e
}
fn fixture(tiny: bool) -> Engine {
    let lex = MemoryLexicon::from_tsv_str(concat!(
        "ne\t呢\t179349\nni\t你\t1422192\nni\t呢\t1\n",
        "le\t了\t3481243\nli\t里\t7329328\nliao\t了\t999\n",
        "she\t社\t76704\nshi\t是\t10000000\n",
        "hang\t航\t1000000\nhang\t行\t1\nxing\t星\t1000000\nxing\t行\t1\n"
    )).unwrap();
    Engine::new(Arc::new(lex), Arc::new(BigramLm::default())).with_config(EngineConfig {
        beam: BeamConfig { beam_size: if tiny { 1 } else { 64 }, max_expansions_per_state: if tiny { 1 } else { 128 }, ..BeamConfig::default() },
        max_candidates: if tiny { 1 } else { 1000 }, prefix_candidates: 0, more_candidates: !tiny, english_candidate: false,
        ..EngineConfig::default()
    })
}
fn start(e: &Engine, dir: &std::path::Path) { e.start_learning_store(dir).unwrap(); e.save_learning().unwrap(); }
fn pick(e: &Engine, input: &str, word: &str) {
    e.set_context("");
    let mut s = Session::with_engine(e);
    s.configure(Config { page_size: 5, emoji_suggest: false, date_time: false, ..Config::default() });
    for c in input.chars() { s.key(&Key::char(c)); }
    let i = s.candidates().iter().position(|c| c.text == word).unwrap_or_else(|| panic!("not selectable {input}/{word}: {:?}", s.candidates()));
    assert_eq!(s.choose(i).commit.as_deref(), Some(word)); e.set_context("");
}
fn assert_first(e: &Engine, q: &str, word: &str, marker: &str) {
    let cs = e.input(q);
    println!("{marker} query={q} expected={word} observed={} count={} top={:?}", cs[0].text, cs.len(), cs[0]);
    assert_eq!(cs[0].text, word, "{marker}: query={q}");
}
#[test]
#[ignore = "cloud diagnostic; no product acceptance inferred"]
fn v6_ranking_inspect_bundled_reading_provenance() {
    let rows = std::fs::read_to_string(actual_data().join("lexicon.tsv")).unwrap();
    for row in rows.lines() { let f: Vec<_> = row.split('\t').collect(); if f.len() >= 3 && ["呢", "你", "了", "里", "社", "是", "行", "重", "俩"].contains(&f[1]) { println!("V6_BUNDLED_ROW {row}"); } }
    let dir = Store::new(); let e = actual_engine(); start(&e, &dir.0);
    for (initial, full, word) in [("n", "ni", "呢"), ("l", "li", "了"), ("sh", "shi", "社")] {
        for q in [initial, full] { let cs = e.input(q); println!("V6_BEFORE {q} selected={:?} first={:?}", cs.iter().find(|c| c.text == word), cs.first()); }
        for _ in 0..8 { pick(&e, initial, word); }
        for q in [initial, full] { let cs = e.input(q); println!("V6_AFTER {q} selected={:?} first={:?}", cs.iter().find(|c| c.text == word), cs.first()); }
    }
}
#[test]
fn v6_ranking_canonical_rescue_keeps_strongest_real_reading() {
    let dir = Store::new(); let e = fixture(false); start(&e, &dir.0);
    for (initial, full, chosen) in [("n", "ne", "呢"), ("l", "le", "了"), ("sh", "she", "社")] {
        pick(&e, initial, chosen);
        let cs = e.input(initial); println!("V6_CANONICAL_RESCUE initial={initial} expected={full} observed={:?}", cs[0]);
        assert_eq!(cs[0].text, chosen); assert_eq!(cs[0].pinyin, full, "V6_CANONICAL_RESCUE");
        assert_eq!(cs[0].features.typo_count, 0.0); assert!(!cs[0].features.fuzzy);
        assert!(cs[0].features.prefix_completion > 0.0 || cs[0].features.full_jianpin > 0.0);
    }
}
#[test]
fn v6_ranking_bundled_initial_picks_do_not_confirm_other_readings() {
    let dir = Store::new(); let mut e = actual_engine(); start(&e, &dir.0);
    for _ in 0..8 { pick(&e, "n", "呢"); }
    assert_first(&e, "n", "呢", "V6_N_PICK_STILL_FIRST");
    for (typo, fuzzy) in [(true, false), (false, false), (false, true), (true, true)] {
        e.set_typo_correction(typo); e.set_fuzzy(fuzzy);
        assert_first(&e, "ni", "你", "V6_FULL_NI_NOT_CONFIRMED_BY_N");
        let cs = e.input("ni"); let alias = cs.iter().find(|c| c.text == "呢").expect("real ni alias remains selectable");
        assert_eq!(alias.pinyin, "ni"); assert_eq!(alias.features.typo_count, 0.0); assert!(!alias.features.fuzzy);
    }
    e.set_typo_correction(true); e.set_fuzzy(false);
    pick(&e, "ni", "呢"); assert_first(&e, "ni", "呢", "V6_EXPLICIT_SECONDARY_READING_LEARNS");
    for _ in 0..8 { pick(&e, "l", "了"); }
    assert_first(&e, "l", "了", "V6_L_PICK_STILL_FIRST"); assert_first(&e, "li", "里", "V6_FULL_LI_NOT_CONFIRMED_BY_L");
    // li really is a prefix of the legal secondary reading liao: do not delete
    // it or invent a blanket 'full syllables cannot have completions' rule.
    pick(&e, "liao", "了"); assert_first(&e, "li", "了", "V6_CONFIRMED_COMPLETION_REMAINS_COMPATIBLE");
    let completed = e.input("li"); assert!(completed[0].features.prefix_completion > 0.0);
    for _ in 0..8 { pick(&e, "sh", "社"); }
    assert_first(&e, "sh", "社", "V6_SH_PICK_STILL_FIRST"); assert_first(&e, "shi", "是", "V6_FULL_SHI_NOT_CONFIRMED_BY_SH");
    e.save_learning().unwrap();
    let restored = actual_engine(); start(&restored, &dir.0);
    assert_first(&restored, "n", "呢", "V6_RESTART_INITIAL"); assert_first(&restored, "ni", "呢", "V6_RESTART_EXPLICIT_NI");
    let ng = restored.input("ng"); assert!(ng.len() >= 351, "real bundled ng long tail retained: {}", ng.len());
    for word in ["那个", "难过", "年糕", "嗯"] { assert!(ng.iter().any(|c| c.text == word), "bundled ng missing {word}"); }
}
#[test]
fn v6_ranking_legal_polyphonic_readings_both_can_learn() {
    let dir = Store::new(); let e = fixture(false); start(&e, &dir.0);
    pick(&e, "hang", "行"); assert_first(&e, "hang", "行", "V6_EXPLICIT_HANG");
    assert_first(&e, "xing", "星", "V6_UNCONFIRMED_XING"); assert!(e.input("xing").iter().any(|c| c.text == "行"));
    pick(&e, "xing", "行"); assert_first(&e, "xing", "行", "V6_EXPLICIT_XING"); assert_first(&e, "hang", "行", "V6_HANG_RETAINED");
    e.save_learning().unwrap(); let restored = fixture(true); start(&restored, &dir.0);
    assert_first(&restored, "xing", "行", "V6_POLYPHONIC_TINY_RESTART_XING"); assert_first(&restored, "hang", "行", "V6_POLYPHONIC_TINY_RESTART_HANG");
}
#[test]
fn v6_ranking_peer_undo_forget_and_private_confirmations() {
    let dir = Store::new(); let a = fixture(false); let b = fixture(false); start(&a, &dir.0); start(&b, &dir.0);
    pick(&a, "n", "呢"); pick(&b, "n", "呢"); pick(&a, "n", "呢");
    std::thread::scope(|s| { s.spawn(|| a.save_learning().unwrap()); s.spawn(|| b.save_learning().unwrap()); }); a.save_learning().unwrap();
    assert_eq!(a.personal_pick_count("呢"), 3); assert_first(&a, "ni", "你", "V6_PEER_NO_ALIAS_CONFIRMATION");
    let mark = a.learn_mark(); pick(&a, "ni", "呢"); assert_first(&a, "ni", "呢", "V6_BEFORE_UNDO_NI");
    assert!(a.undo_learning(mark, a.learn_mark())); a.save_learning().unwrap(); assert_first(&a, "ni", "你", "V6_UNDO_READING_ONLY");
    let restored = fixture(true); start(&restored, &dir.0); assert_first(&restored, "n", "呢", "V6_TINY_INITIAL_RESTART"); assert_first(&restored, "ni", "你", "V6_TINY_NO_ALIAS_RESTART");
    assert!(a.forget_word("呢")); a.save_learning().unwrap(); b.save_learning().unwrap();
    let forgotten = fixture(false); start(&forgotten, &dir.0); assert_eq!(forgotten.personal_pick_count("呢"), 0); assert_first(&forgotten, "ni", "你", "V6_FORGET_REMOVES_READING");
    let private = Store::new(); let e = fixture(false); start(&e, &private.0);
    let mut session = Session::with_engine(&e);
    session.configure(Config { emoji_suggest: false, date_time: false, ..Config::default() });
    for c in "ni".chars() { let mut key = Key::char(c); key.hints = crate::session::key_hints::NO_LEARN; session.key(&key); }
    let i = session.candidates().iter().position(|c| c.text == "呢").unwrap();
    let mut observed = Key::default(); observed.action = crate::session::KeyAction::Observe; session.key(&observed);
    assert_eq!(session.choose(i).commit.as_deref(), Some("呢")); assert_eq!(e.personal_pick_count("呢"), 0);
    assert_first(&e, "ni", "你", "V6_UNKNOWN_SCOPE_NO_READING_LEARN");
    pick(&e, "ni", "呢"); assert_first(&e, "ni", "呢", "V6_FRESH_ALLOWED_READING_LEARNS");
}
#[test]
#[ignore = "must run against pre-fix materialized product in cloud"]
fn v6_ranking_export_old_selection_store() {
    let dir = std::path::PathBuf::from(std::env::var_os("WOWTYPE_V6_LEGACY_STORE").expect("explicit owned cloud export path"));
    assert!(!dir.exists(), "fresh legacy store required"); std::fs::create_dir_all(&dir).unwrap();
    let e = fixture(false); start(&e, &dir);
    for _ in 0..8 { pick(&e, "n", "呢"); }
    assert_first(&e, "ni", "呢", "V6_LEGACY_REAL_POLLUTION_REPRODUCED"); e.save_learning().unwrap(); drop(e);
    let value: serde_json::Value = serde_json::from_slice(&std::fs::read(dir.join("learning.v1.json")).unwrap()).unwrap();
    assert_eq!(value["version"], 2);
    assert!(value["snapshot"]["user"].as_array().unwrap().iter().any(|r| r[0] == "呢" && r[1] == "ni" && r[2] == 8000.0));
    println!("V6_LEGACY_EXPORT version=2 real-session-picks=8 actual-persisted-alias=ni frequency=8000 global-count=8");
}
#[test]
fn v6_ranking_legacy_polluted_store_recovers_without_clearing() {
    let Some(dir) = std::env::var_os("WOWTYPE_V6_LEGACY_STORE") else { println!("cloud old-product export not requested"); return; };
    let e = fixture(false); start(&e, std::path::Path::new(&dir));
    assert_eq!(e.personal_pick_count("呢"), 8, "never clear the user's old total");
    assert_first(&e, "n", "呢", "V6_LEGACY_INITIAL_COUNT_RETAINED"); assert_first(&e, "ni", "你", "V6_LEGACY_ALIAS_RECOVERS_WITHOUT_CLEAR");
    pick(&e, "ni", "呢"); assert_first(&e, "ni", "呢", "V6_LEGACY_EXPLICIT_SECONDARY_CAN_LEARN");
    e.save_learning().unwrap(); drop(e);
    let restored = fixture(true); start(&restored, std::path::Path::new(&dir)); assert_first(&restored, "ni", "呢", "V6_LEGACY_EXPLICIT_RESTART");
}
