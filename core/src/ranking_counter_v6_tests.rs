//! Counter provenance, not merely the visible final top candidate.
use super::*;
#[test]
fn v6_ranking_legacy_and_secondary_counts_do_not_sum_into_opaque_initial() {
    let Some(source) = std::env::var_os("WOWTYPE_V6_LEGACY_STORE") else { return; };
    let dir = Store::new();
    for name in ["learning.v1.json", "user.tsv", "history.tsv"] { std::fs::copy(std::path::Path::new(&source).join(name), dir.0.join(name)).unwrap(); }
    let e = fixture(false); start(&e, &dir.0); assert_eq!(e.personal_pick_count("了"), 10);
    for _ in 0..20 { pick(&e, "liao", "了"); }
    let cs = e.input("l"); assert_eq!(cs[0].text, "了"); assert_eq!(cs[0].pinyin, "liao", "V6_OPAQUE_MAX_IS_20_NOT_30");
    pick(&e, "l", "了"); e.save_learning().unwrap();
    let value: serde_json::Value = serde_json::from_slice(&std::fs::read(dir.0.join("learning.v1.json")).unwrap()).unwrap();
    let rows = value["snapshot"]["reading_picks"].as_array().expect("new real attribution ledger");
    assert!(rows.iter().any(|r| r[0] == "了" && r[1] == "liao" && r[2] == 21));
    assert!(!rows.iter().any(|r| r[0] == "了" && r[1] == "le"), "legacy inference must not become a newly confirmed le pick");
    assert_eq!(e.personal_pick_count("了"), 31);
    println!("V6_OPAQUE_MAX_PROVENANCE_PASS legacy-le=10 confirmed-liao=21 global=31 selected-reading=liao no-fabricated-le-confirmation=1");
}
#[test]
fn v6_ranking_confirmed_alias_cannot_borrow_other_reading_heat_or_frequency() {
    let dir = Store::new(); let e = fixture(false); start(&e, &dir.0);
    for _ in 0..8 { pick(&e, "n", "呢"); }
    pick(&e, "ni", "呢");
    let cs = e.input("ni"); let alias = cs.iter().find(|c| c.text == "呢").unwrap();
    assert!(alias.features.history_use_count <= 1.001, "V6_ALIAS_ONE_HEAT_IS_NOT_NINE: {alias:?}");
    assert!(alias.features.history_count <= 1.001);
    pick(&e, "ni", "你"); pick(&e, "ni", "你"); assert_first(&e, "ni", "你", "V6_READ_SPECIFIC_TWO_BEATS_ONE");
    e.save_learning().unwrap(); let restored = fixture(false); start(&restored, &dir.0);
    assert_first(&restored, "ni", "你", "V6_READ_SPECIFIC_TWO_BEATS_ONE_RESTART");
}
