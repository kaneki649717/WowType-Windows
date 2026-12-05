//! Real metadata and ranking boundary tests; no copied rank/store algorithm.
use super::*;
fn choose(e: &Engine, input: &str, word: &str) {
    let mut s = crate::session::Session::with_engine(e);
    for c in input.chars() { s.key(&crate::session::Key::char(c)); }
    let i = s.candidates().iter().position(|c| c.text == word).unwrap();
    assert_eq!(s.choose(i).commit.as_deref(), Some(word));
}
fn store(name: &str) -> std::path::PathBuf {
    let dir = std::env::temp_dir().join(format!("wowtype-v5-{name}-{}-{}", std::process::id(), now_ms()));
    std::fs::create_dir_all(&dir).unwrap(); dir
}
#[test]
fn v5_ranking_fuzzy_long_tail_never_becomes_a_fake_exact_personal_pick() {
    let dir = store("fuzzy-tail");
    let lexicon = MemoryLexicon::from_tsv_str("si lin\t思林\t1000000000\nshi lin\t石林\t1\n").unwrap();
    let mut e = Engine::new(Arc::new(lexicon), Arc::new(BigramLm::default())).with_config(EngineConfig {
        beam: BeamConfig { beam_size: 1, max_expansions_per_state: 1, ..BeamConfig::default() },
        max_candidates: 100, prefix_candidates: 0, more_candidates: true,
        english_candidate: false, typo_correction: false, fuzzy_fallback: false, ..EngineConfig::default()
    });
    e.start_learning_store(&dir).unwrap(); e.save_learning().unwrap();
    for _ in 0..12 { choose(&e, "shilin", "石林"); }
    assert_eq!(e.personal_pick_count("石林"), 12); e.set_fuzzy(true);
    let at = now_ms(); let from_beam = e.query_plain("silin", true, at).unwrap();
    assert!(from_beam.iter().any(|c| c.text == "思林"));
    assert!(!from_beam.iter().any(|c| c.text == "石林"), "fixture must force the appended path: {from_beam:?}");
    let mut from_beam = e.pinyin_candidates("silin", None, true, Some(from_beam), at).unwrap();
    let fuzzy = from_beam.iter().find(|c| c.text == "石林").expect("real fuzzy tail recalled");
    assert!(fuzzy.features.fuzzy, "FuzzyLexicon tail must not be relabeled exact: {fuzzy:?}"); assert_eq!(fuzzy.features.coverage_score, 1.0);
    assert!(!from_beam.iter().find(|c| c.text == "思林").unwrap().features.fuzzy);
    e.promote_personal_frequency(&mut from_beam); assert_eq!(from_beam[0].text, "思林", "12 fuzzy picks cannot override 0 exact picks");
    choose(&e, "silin", "思林"); assert_eq!(e.personal_pick_count("思林"), 1);
    assert_eq!(e.input("silin")[0].text, "思林", "12 fuzzy picks cannot override 1 exact pick");
    e.set_typo_correction(true); let with_typos = e.input("silin"); assert_eq!(with_typos[0].text, "思林");
    for c in with_typos.iter().filter(|c| c.text == "石林") { assert!(c.features.fuzzy || c.features.typo_count > 0.0, "corrected reading is never fake exact: {c:?}"); }
    e.save_learning().unwrap(); drop(e); std::fs::remove_dir_all(&dir).unwrap();
}
#[test]
fn v5_ranking_custom_zero_cannot_clip_positive_before_final_cap() {
    let dir = store("custom-cap");
    let lex = MemoryLexicon::from_tsv_str("bei fen\t备份\t1\nbei fen\t辈分\t1000000\nbei fang\t北方\t1000000000\n").unwrap();
    let mut e = Engine::new(Arc::new(lex), Arc::new(BigramLm::default())).with_config(EngineConfig { max_candidates: 100, prefix_candidates: 0, english_candidate: false, ..EngineConfig::default() });
    e.start_learning_store(&dir).unwrap(); e.save_learning().unwrap(); choose(&e, "beifen", "备份"); assert_eq!(e.personal_pick_count("备份"), 1);
    e.lexicon().set_custom_tsv("bei fen\t辈分\nmail\t显式快捷命令\n"); e.set_max_candidates(1);
    assert_eq!(e.input("beifen")[0].text, "备份", "CUSTOM_ZERO_CAP must not drop genuine pick1");
    assert_eq!(e.input("mail")[0].text, "显式快捷命令", "explicit opaque shortcut stays separately prepended");
    e.save_learning().unwrap(); drop(e); std::fs::remove_dir_all(&dir).unwrap();
}
#[test]
fn v5_ranking_positive_prefix_tail_preserves_completion_and_non_fuzzy_metadata() {
    let dir = store("prefix-tail");
    let lex = MemoryLexicon::from_tsv_str("bei fen\t备份\t1\nbei fang\t北方\t1000000000\n").unwrap();
    let mut e = Engine::new(Arc::new(lex), Arc::new(BigramLm::default())).with_config(EngineConfig { max_candidates: 100, prefix_candidates: 0, more_candidates: true, english_candidate: false, typo_correction: false, ..EngineConfig::default() });
    e.start_learning_store(&dir).unwrap(); e.save_learning().unwrap(); choose(&e, "beifen", "备份"); e.set_fuzzy(true);
    assert_eq!(e.personal_pick_count("备份"), 1);
    let mut tail = Vec::new(); e.append_more_candidates("beif", "beif", "beif", true, &mut tail).unwrap();
    let chosen = tail.iter().find(|c| c.text == "备份").expect("real appended prefix word");
    assert_eq!(chosen.features.coverage_score, 1.0); assert!(chosen.features.prefix_completion > 0.0); assert!(!chosen.features.fuzzy, "completion isn't fuzzy: {chosen:?}");
    assert_eq!(e.input("beif")[0].text, "备份");
    e.save_learning().unwrap(); drop(e); std::fs::remove_dir_all(&dir).unwrap();
}
#[test]
fn v5_ranking_exact_syllable_reserve_does_not_clip_compatible_positive_prefix() {
    let dir = store("exact-syllable-cap");
    let lex = MemoryLexicon::from_tsv_str("li\t里\t1000000000\nlia\t俩\t1\n").unwrap();
    let mut e = Engine::new(Arc::new(lex), Arc::new(BigramLm::default())).with_config(EngineConfig {
        beam: BeamConfig { beam_size: 1, max_expansions_per_state: 1, ..BeamConfig::default() },
        max_candidates: 100, prefix_candidates: 0, more_candidates: false, english_candidate: false, typo_correction: false, ..EngineConfig::default()
    });
    e.start_learning_store(&dir).unwrap(); e.save_learning().unwrap();
    assert_eq!(e.input("li")[0].text, "里"); assert_eq!(e.input("lia")[0].text, "俩");
    choose(&e, "lia", "俩"); assert_eq!(e.personal_pick_count("俩"), 1); e.set_max_candidates(1);
    let cs = e.input("li"); assert_eq!(cs[0].text, "俩", "EXACT_SYLLABLE_CAP must keep compatible confirmed prefix1 over full0");
    assert!(cs[0].features.prefix_completion > 0.0); assert_eq!(cs[0].features.typo_count, 0.0);
    e.save_learning().unwrap(); drop(e); std::fs::remove_dir_all(&dir).unwrap();
}
#[test]
fn v5_ranking_ng_long_tail_survives_eighty_high_frequency_abbreviation_distractors() {
    let mut tsv = String::from("ng\t嗯\t1000000000\nna ge\t那个\t900000000\nnan guo\t难过\t800000000\nnian gao\t年糕\t1\n");
    for i in 0..80 {
        let ch = char::from_u32(0x4e10 + i).unwrap();
        tsv.push_str(&format!("nan guo\t南{ch}\t10000000\n"));
    }
    let lex = MemoryLexicon::from_tsv_str(&tsv).unwrap();
    let e = Engine::new(Arc::new(lex), Arc::new(BigramLm::default())).with_config(EngineConfig {
        beam: BeamConfig { beam_size: 64, max_expansions_per_state: 32, ..BeamConfig::default() },
        max_candidates: 1000, prefix_candidates: 0, more_candidates: true, english_candidate: false, ..EngineConfig::default()
    });
    assert_eq!(e.input("niangao")[0].text, "年糕", "full reading proves the low-frequency fixture is valid");
    let pool = e.query_plain("ng", true, now_ms()).unwrap();
    assert!(!pool.iter().any(|c| c.text == "年糕"), "fixture must force recall outside the ordinary 32-entry expansion pool");
    let candidates = e.input("ng");
    let low = candidates.iter().find(|c| c.text == "年糕").expect("NG_ABBREV_LONG_TAIL must recall a compatible low-frequency word beyond the beam pool");
    assert!(candidates.len() > 80, "actual total, not a five-item display page");
    assert_eq!(low.consumed, 2); assert_eq!(low.features.coverage_score, 1.0);
    assert!(low.features.full_jianpin > 0.0); assert_eq!(low.features.prefix_completion, 0.0);
    assert_eq!(low.features.typo_count, 0.0); assert!(!low.features.fuzzy);
    let single = candidates.iter().position(|c| c.text == "嗯").expect("legal ng syllable is retained");
    assert!(candidates.iter().position(|c| c.text == "年糕").unwrap() < single, "unpicked compatible multi-character tail precedes unpicked single");
    assert_eq!(e.personal_pick_count("年糕"), 0, "recall never fabricates learning");
}
