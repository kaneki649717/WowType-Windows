//! Real Engine + Session regressions, included only by the v5 materializer.
use super::*;
use crate::session::{Config, Key, Session};
use std::sync::atomic::{AtomicU64, Ordering};
static NEXT: AtomicU64 = AtomicU64::new(0);
struct Store(std::path::PathBuf);
impl Store {
    fn new() -> Self {
        let p = std::env::temp_dir().join(format!("wowtype-ranking-ng-v5-{}-{}", std::process::id(), NEXT.fetch_add(1, Ordering::Relaxed)));
        std::fs::create_dir_all(&p).unwrap(); Self(p)
    }
}
impl Drop for Store { fn drop(&mut self) { let _ = std::fs::remove_dir_all(&self.0); } }
fn fixture(tiny: bool) -> Engine {
    let mut tsv = String::from("bei fang\t北方\t1000000000\nbei fen\t备份\t1\nbei fen\t辈分\t1000000\nma\t吗\t1000\nshi\t是\t1000\nlia\t俩\t1000\ndia\t嗲\t1000\nng\t嗯\t1000000\nhm\t噷\t1000000\nhng\t哼\t1000000\nhou mian\t后面\t10000\nhao ma\t好吗\t10000\nhao nan guo\t好难过\t10000\n");
    for (py, word) in [("na ge", "那个"), ("nan guo", "难过"), ("nian gao", "年糕"), ("nan gua", "南瓜"), ("neng gou", "能够"), ("nei ge", "内阁"), ("nv gong", "女工"), ("nan gong", "南宫"), ("niu gu", "牛股"), ("nei gu", "内顾"), ("nian gu", "年谷")] { tsv.push_str(&format!("{py}\t{word}\t10000\n")); }
    for i in 0..40 { let a = char::from_u32(0x4e10 + i).unwrap(); tsv.push_str(&format!("bei fang\t北{a}\t10000000\n")); }
    let lex = MemoryLexicon::from_tsv_str(&tsv).unwrap();
    Engine::new(Arc::new(lex), Arc::new(BigramLm::default())).with_config(EngineConfig {
        beam: BeamConfig { beam_size: if tiny { 1 } else { 64 }, max_expansions_per_state: if tiny { 1 } else { 128 }, ..BeamConfig::default() },
        max_candidates: if tiny { 1 } else { 128 }, prefix_candidates: 0, more_candidates: !tiny, english_candidate: false,
        ..EngineConfig::default()
    })
}
fn pick(engine: &Engine, input: &str, text: &str) {
    let mut s = Session::with_engine(engine);
    s.configure(Config { page_size: 5, emoji_suggest: false, date_time: false, ..Config::default() });
    for c in input.chars() { s.key(&Key::char(c)); }
    let i = s.candidates().iter().position(|c| c.text == text).unwrap_or_else(|| panic!("missing selectable {text} for {input}: {:?}", s.candidates()));
    let frame = s.choose(i);
    assert_eq!(frame.commit.as_deref(), Some(text));
}
#[test]
fn v5_ranking_one_real_pick_shared_across_full_prefix_abbrev_mixed() {
    let dir = Store::new(); let e = fixture(false); e.start_learning_store(&dir.0).unwrap();
    pick(&e, "beifen", "备份");
    assert_eq!(e.personal_pick_count("备份"), 1);
    for q in ["beifen", "beif", "bf", "bfen"] {
        let cs = e.input(q); assert_eq!(cs[0].text, "备份", "ONE_PICK query={q}: {cs:?}");
        assert_eq!(e.personal_pick_count("备份"), 1, "query must not learn");
    }
    pick(&e, "beifen", "辈分"); pick(&e, "beifen", "辈分");
    for q in ["beifen", "beif", "bf", "bfen"] { let cs = e.input(q); assert_eq!(cs[0].text, "辈分", "2>1>0 {q}: {cs:?}"); }
    let first: Vec<_> = e.input("beif").iter().map(|c| c.text.clone()).collect();
    assert_eq!(first, e.input("beif").iter().map(|c| c.text.clone()).collect::<Vec<_>>());
    assert!(!e.input("ma").iter().any(|c| c.text == "备份" || c.text == "辈分"));
}
#[test]
fn v5_ranking_tiny_beam_rescues_compatible_personal_without_fake_metadata() {
    let dir = Store::new(); let wide = fixture(false); wide.start_learning_store(&dir.0).unwrap(); pick(&wide, "beifen", "备份"); wide.save_learning().unwrap();
    let e = fixture(true); e.start_learning_store(&dir.0).unwrap();
    for q in ["beifen", "beif", "bf", "bfen"] {
        let cs = e.input(q); assert_eq!(cs[0].text, "备份", "tiny rescue {q}: {cs:?}");
        assert_eq!(cs[0].pinyin, "bei fen"); assert_eq!(cs[0].features.coverage_score, 1.0); assert_eq!(cs[0].features.typo_count, 0.0);
        if q == "beif" { assert!(cs[0].features.prefix_completion > 0.0); }
        if q == "bf" || q == "bfen" { assert!(cs[0].features.full_jianpin > 0.0); }
    }
}
#[test]
fn v5_ranking_ng_legal_single_and_abbrev_words_coexist() {
    let dir = Store::new(); let e = fixture(false); e.start_learning_store(&dir.0).unwrap();
    let cs = e.input("ng"); assert!(cs.len() > 5, "ng total: {cs:?}");
    for text in ["那个", "难过", "年糕", "嗯"] { assert!(cs.iter().any(|c| c.text == text), "ng missing {text}: {cs:?}"); }
    let single = cs.iter().position(|c| c.text == "嗯").unwrap();
    for text in ["那个", "难过", "年糕"] { assert!(cs.iter().position(|c| c.text == text).unwrap() < single, "zero multi before single"); }
    pick(&e, "ng", "嗯"); assert_eq!(e.personal_pick_count("嗯"), 1); assert_eq!(e.input("ng")[0].text, "嗯");
    for (q, single, multi) in [("hm", "噷", "后面"), ("hng", "哼", "好难过")] {
        let cs = e.input(q); assert!(cs.iter().any(|c| c.text == single), "legal {q}"); assert!(cs.iter().any(|c| c.text == multi), "abbrev {q}: {cs:?}");
    }
}
#[test]
fn v5_ranking_durable_peer_undo_and_forget() {
    let dir = Store::new(); let a = fixture(false); let b = fixture(false); a.start_learning_store(&dir.0).unwrap(); b.start_learning_store(&dir.0).unwrap();
    pick(&a, "beifen", "备份"); pick(&b, "beifen", "备份"); a.save_learning().unwrap(); b.save_learning().unwrap(); a.save_learning().unwrap();
    assert_eq!(a.personal_pick_count("备份"), 2);
    let mark = a.learn_mark(); pick(&a, "beifen", "备份"); assert!(a.undo_learning(mark, a.learn_mark())); a.save_learning().unwrap();
    let restored = fixture(false); restored.start_learning_store(&dir.0).unwrap(); assert_eq!(restored.personal_pick_count("备份"), 2); assert_eq!(restored.input("beif")[0].text, "备份");
    assert!(restored.forget_word("备份")); restored.save_learning().unwrap(); b.save_learning().unwrap();
    let fresh = fixture(false); fresh.start_learning_store(&dir.0).unwrap(); assert_eq!(fresh.personal_pick_count("备份"), 0);
}
