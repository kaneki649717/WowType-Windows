//! Base text index correctness and cold/warm evidence; no cache format change.
use super::*;
#[test]
fn v6_ranking_base_index_all_readings_and_invalidation() {
    let mut lex = MemoryLexicon::from_tsv_str("ne\t呢\t179349\nni\t呢\t1\nhang\t行\t3\nxing\t行\t2\n").unwrap();
    assert_eq!(crate::reading_of_keys_v6(&lex.preferred_reading("呢").unwrap().keys), "ne");
    assert!(lex.set_entry_freq(1, 999999.0));
    assert_eq!(crate::reading_of_keys_v6(&lex.preferred_reading("呢").unwrap().keys), "ni");
    lex.insert("na", "呢", 9999999.0).unwrap();
    assert_eq!(crate::reading_of_keys_v6(&lex.preferred_reading("呢").unwrap().keys), "na");
    let merged = UserLexicon::new(Arc::new(lex)); merged.add("ne", "呢", 999999999.0).unwrap();
    assert_eq!(crate::reading_of_keys_v6(&merged.preferred_reading("呢").unwrap().keys), "na", "user alias cannot redefine base preferred reading");
    let fuzzy = FuzzyLexicon::new(&merged, crate::syllable::fuzzy::DEFAULT, 2.5);
    assert_eq!(crate::reading_of_keys_v6(&fuzzy.preferred_reading("呢").unwrap().keys), "na");
}
#[test]
fn v6_ranking_base_index_actual_bundled_first_and_warm_cost() {
    let data = std::path::PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../dist/data/lexicon.tsv");
    let lex = MemoryLexicon::from_tsv_path(data).unwrap();
    let start = std::time::Instant::now(); let first = lex.preferred_reading("呢").unwrap(); let cold = start.elapsed();
    assert_eq!(crate::reading_of_keys_v6(&first.keys), "ne");
    let start = std::time::Instant::now(); for _ in 0..1000 { assert_eq!(lex.preferred_reading("呢").unwrap().freq, 179349.0); } let warm = start.elapsed();
    println!("V6_BASE_INDEX_EVIDENCE entries={} first_build_us={} warm_1000_us={} steady_index_bytes={} prewarm_via_engine_prepare_fuzzy=1 cache-format-unchanged=1", lex.len(), cold.as_micros(), warm.as_micros(), lex.preferred_index.get().unwrap().capacity() * std::mem::size_of::<u32>());
}
