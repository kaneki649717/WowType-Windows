//! Reading matcher boundaries: real parser, lexicon and Session behavior.
use super::*;
#[test]
fn v6_ranking_erhua_spelled_out_and_flagged_share_the_real_reading() {
    let dir = Store::new();
    let make = || Engine::new(Arc::new(MemoryLexicon::from_tsv_str("wan er\t弯儿\t1000000\nwan er\t玩儿\t1\n").unwrap()), Arc::new(BigramLm::default())).with_config(EngineConfig { max_candidates: 1000, prefix_candidates: 0, english_candidate: false, ..EngineConfig::default() });
    let e = make(); start(&e, &dir.0);
    pick(&e, "wanr", "玩儿");
    for q in ["wanr", "waner", "wan'er"] { assert_first(&e, q, "玩儿", "V6_ERHUA_EQUIVALENT_READING"); }
    e.save_learning().unwrap(); drop(e);
    let e = make(); start(&e, &dir.0); for q in ["wanr", "waner", "wan'er"] { assert_first(&e, q, "玩儿", "V6_ERHUA_RESTART"); }
}
#[test]
fn v6_ranking_segmentation_and_unknown_lexicon_are_not_guessed() {
    struct UnknownIndex(MemoryLexicon);
    impl Lexicon for UnknownIndex {
        fn lookup(&self, q: &[SyllableQuery]) -> Vec<LexEntry> { self.0.lookup(q) }
        fn total_freq(&self) -> f64 { self.0.total_freq() }
        fn len(&self) -> usize { self.0.len() }
    }
    let dir = Store::new(); let e = Engine::new(Arc::new(UnknownIndex(MemoryLexicon::from_tsv_str("ni\t你\t1000000\nni\t呢\t1\n").unwrap())), Arc::new(BigramLm::default())).with_config(EngineConfig { max_candidates: 1000, english_candidate: false, prefix_candidates: 0, ..EngineConfig::default() });
    start(&e, &dir.0); e.record_selection("呢");
    assert_first(&e, "ni", "你", "V6_UNKNOWN_INDEX_DOES_NOT_FABRICATE_DEFAULT");
    pick(&e, "ni", "呢"); assert_first(&e, "ni", "呢", "V6_UNKNOWN_INDEX_REAL_CONFIRMATION_STILL_WORKS");
}
