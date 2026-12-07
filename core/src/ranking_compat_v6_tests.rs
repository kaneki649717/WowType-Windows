//! Ranking-only evidence against the real bundled lexicon and Engine/Session.
use super::*;
use crate::session::{Config, Key, Session};
fn actual_data() -> std::path::PathBuf {
    std::path::PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../dist/data")
}
fn actual_engine() -> Engine {
    let data = actual_data();
    let lex = MemoryLexicon::from_tsv_path(data.join("lexicon.tsv")).unwrap();
    let lm = crate::lm::load_lm(data.join("words.lm")).unwrap();
    let e = Engine::new(Arc::new(lex), lm).with_config(EngineConfig { max_candidates: 1000, ..EngineConfig::default() });
    e.prepare_fuzzy(); e.load_nnlm(data.join("nnlm.bin")).unwrap(); e
}
fn pick(e: &Engine, input: &str, word: &str) {
    e.set_context("");
    let mut s = Session::with_engine(e);
    s.configure(Config { page_size: 5, emoji_suggest: false, date_time: false, ..Config::default() });
    for c in input.chars() { s.key(&Key::char(c)); }
    let i = s.candidates().iter().position(|c| c.text == word).unwrap_or_else(|| panic!("not selectable {input}/{word}: {:?}", s.candidates()));
    println!("V6_SELECTION input={input} candidate={:?}", s.candidates()[i]);
    assert_eq!(s.choose(i).commit.as_deref(), Some(word)); e.set_context("");
}
fn dump(e: &Engine, phase: &str, q: &str, selected: &str) {
    let cs = e.input(q);
    println!("V6_QUERY phase={phase} query={q} count={} selected={selected} pick_count={} top={:?}", cs.len(), e.personal_pick_count(selected), cs.iter().take(4).collect::<Vec<_>>());
    println!("V6_SELECTED_READING phase={phase} query={q} candidate={:?}", cs.iter().find(|c| c.text == selected));
}
#[test]
fn v6_ranking_inspect_bundled_reading_provenance() {
    let rows = std::fs::read_to_string(actual_data().join("lexicon.tsv")).unwrap();
    for row in rows.lines() {
        let f: Vec<_> = row.split('\t').collect();
        if f.len() >= 3 && ["呢", "你", "了", "里", "社", "是", "石", "得", "的", "地", "行", "重", "俩"].contains(&f[1]) { println!("V6_BUNDLED_ROW {row}"); }
    }
    let dir = std::env::temp_dir().join(format!("wowtype-ranking-compat-inspect-{}", std::process::id()));
    std::fs::create_dir_all(&dir).unwrap();
    let mut e = actual_engine(); e.start_learning_store(&dir).unwrap(); e.save_learning().unwrap();
    for (initial, full, word) in [("n", "ni", "呢"), ("l", "li", "了"), ("sh", "shi", "社")] {
        for q in [initial, full] { dump(&e, "before", q, word); }
        for _ in 0..8 { pick(&e, initial, word); }
        for q in [initial, full] { dump(&e, "learned", q, word); }
        e.set_typo_correction(false); e.set_fuzzy(false);
        dump(&e, "no-typo-no-fuzzy", full, word);
        e.set_fuzzy(true); dump(&e, "explicit-fuzzy", full, word);
        e.set_fuzzy(false); e.set_typo_correction(true);
    }
    e.save_learning().unwrap(); drop(e); std::fs::remove_dir_all(&dir).unwrap();
}
