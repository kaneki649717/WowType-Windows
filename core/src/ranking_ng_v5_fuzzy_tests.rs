//! A real append_more regression: the learned fuzzy word is absent from the
//! ordinary beam and must retain fuzzy=true when the tail recalls it.
use super::*;
#[test]
fn v5_ranking_fuzzy_long_tail_never_becomes_a_fake_exact_personal_pick() {
    let dir = std::env::temp_dir().join(format!("wowtype-v5-fuzzy-tail-{}-{}", std::process::id(), now_ms()));
    std::fs::create_dir_all(&dir).unwrap();
    let lexicon = MemoryLexicon::from_tsv_str("si lin\t思林\t1000000000\nshi lin\t石林\t1\n").unwrap();
    let mut e = Engine::new(Arc::new(lexicon), Arc::new(BigramLm::default())).with_config(EngineConfig {
        beam: BeamConfig { beam_size: 1, max_expansions_per_state: 1, ..BeamConfig::default() },
        max_candidates: 100, prefix_candidates: 0, more_candidates: true,
        english_candidate: false, typo_correction: false, fuzzy_fallback: false, ..EngineConfig::default()
    });
    e.start_learning_store(&dir).unwrap(); e.save_learning().unwrap();
    for _ in 0..12 {
        let mut s = crate::session::Session::with_engine(&e);
        for c in "shilin".chars() { s.key(&crate::session::Key::char(c)); }
        let i = s.candidates().iter().position(|c| c.text == "石林").unwrap();
        assert_eq!(s.choose(i).commit.as_deref(), Some("石林"));
    }
    assert_eq!(e.personal_pick_count("石林"), 12);
    e.set_fuzzy(true);
    let at = now_ms();
    let from_beam = e.query_plain("silin", true, at).unwrap();
    assert!(from_beam.iter().any(|c| c.text == "思林"));
    assert!(!from_beam.iter().any(|c| c.text == "石林"), "fixture must force the appended path: {from_beam:?}");
    // Use the real pipeline to set consumed bytes and call append_more, rather
    // than inventing candidate metadata in the fixture.
    let mut from_beam = e.pinyin_candidates("silin", None, true, Some(from_beam), at).unwrap();
    let fuzzy = from_beam.iter().find(|c| c.text == "石林").expect("real fuzzy tail recalled");
    assert!(fuzzy.features.fuzzy, "FuzzyLexicon tail must not be relabeled exact: {fuzzy:?}");
    assert_eq!(fuzzy.features.coverage_score, 1.0);
    assert!(!from_beam.iter().find(|c| c.text == "思林").unwrap().features.fuzzy);
    e.promote_personal_frequency(&mut from_beam); assert_eq!(from_beam[0].text, "思林", "12 fuzzy picks cannot override 0 exact picks");
    {
        let mut s = crate::session::Session::with_engine(&e);
        for c in "silin".chars() { s.key(&crate::session::Key::char(c)); }
        let i = s.candidates().iter().position(|c| c.text == "思林").unwrap();
        assert_eq!(s.choose(i).commit.as_deref(), Some("思林"));
    }
    assert_eq!(e.personal_pick_count("思林"), 1);
    assert_eq!(e.input("silin")[0].text, "思林", "12 fuzzy picks cannot override 1 exact pick");
    e.set_typo_correction(true);
    let with_typos = e.input("silin"); assert_eq!(with_typos[0].text, "思林");
    for c in with_typos.iter().filter(|c| c.text == "石林") {
        assert!(c.features.fuzzy || c.features.typo_count > 0.0, "a corrected reading is never fake exact: {c:?}");
    }
    e.save_learning().unwrap(); drop(e); std::fs::remove_dir_all(&dir).unwrap();
}
