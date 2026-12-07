//! Actual old-product process and legacy TSV migration evidence.
use super::*;
use std::io::{BufRead, Write};
fn sibling(dir: &std::path::Path) -> std::path::PathBuf { dir.with_file_name(format!("{}.tsv-import", dir.file_name().unwrap().to_string_lossy())) }
pub(super) fn export_legacy_tsv_v6(dir: &std::path::Path) {
    let imported = sibling(dir); std::fs::create_dir_all(&imported).unwrap();
    for file in ["user.tsv", "history.tsv"] { std::fs::copy(dir.join(file), imported.join(file)).unwrap(); }
    // The real old reader imports TSV user rows as automatic:false, with no
    // manual upsert version stamp. Force a real v2 canonical publication.
    let old = fixture(false); start(&old, &imported); old.record_selection("测试"); old.save_learning().unwrap(); drop(old);
    let value: serde_json::Value = serde_json::from_slice(&std::fs::read(imported.join("learning.v1.json")).unwrap()).unwrap();
    assert_eq!(value["version"], 2);
    assert!(value["snapshot"]["user"].as_array().unwrap().iter().any(|r| r[0] == "呢" && r[1] == "ni" && r[3] == false));
    println!("V6_REAL_TSV_IMPORT unknown-alias=ni automatic=false no-manual-confirmation=1");
}
#[test]
fn v6_ranking_legacy_tsv_import_does_not_invent_explicit_alias() {
    let Some(dir) = std::env::var_os("WOWTYPE_V6_LEGACY_STORE") else { return; };
    let e = fixture(false); start(&e, &sibling(std::path::Path::new(&dir)));
    assert_first(&e, "n", "呢", "V6_TSV_INITIAL_HISTORY_RETAINED");
    assert_first(&e, "ni", "你", "V6_TSV_UNKNOWN_ALIAS_IS_NOT_EXPLICIT");
    // The row is not deleted from the authoritative store or its export.
    e.save_learning().unwrap();
    let value: serde_json::Value = serde_json::from_slice(&std::fs::read(sibling(std::path::Path::new(&dir)).join("learning.v1.json")).unwrap()).unwrap();
    assert!(value["snapshot"]["user"].as_array().unwrap().iter().any(|r| r[0] == "呢" && r[1] == "ni"));
}
#[test]
#[ignore = "executed by new-product parent through a saved real old test binary"]
fn v6_ranking_old_writer_v3_probe() {
    let dir = std::path::PathBuf::from(std::env::var_os("WOWTYPE_V6_MIXED_STORE").unwrap());
    let e = fixture(false); start(&e, &dir);
    for _ in 0..8 { pick(&e, "n", "呢"); }
    e.save_learning().unwrap();
    let v: serde_json::Value = serde_json::from_slice(&std::fs::read(dir.join("learning.v1.json")).unwrap()).unwrap();
    assert_eq!(v["version"], 2, "this executable really is final-v5 v2, not raw v1 or new v3");
    println!("V6_OLD_WORKER_READY"); std::io::stdout().flush().unwrap();
    let mut line = String::new(); std::io::stdin().read_line(&mut line).unwrap(); assert_eq!(line.trim(), "v3-published");
    let before = std::fs::read(dir.join("learning.v1.json")).unwrap();
    let backup = std::fs::read(dir.join("learning.before-reading-frequency.json")).unwrap();
    e.record_selection("呢");
    let error = e.save_learning().expect_err("actual old writer must reject v3 inside its locked refresh");
    assert!(format!("{error:#}").contains("不支持的学习文件版本"));
    assert_eq!(std::fs::read(dir.join("learning.v1.json")).unwrap(), before);
    assert_eq!(std::fs::read(dir.join("learning.before-reading-frequency.json")).unwrap(), backup);
    println!("V6_OLD_WORKER_REJECTED_V3 canonical-byte-identical=1 backup-byte-identical=1 old-new-pick-not-acknowledged=1 restart-required=1");
}
#[test]
#[ignore = "cloud green phase needs the saved real v2 test executable"]
fn v6_ranking_actual_mixed_version_writer_cannot_overwrite_v3() {
    let binary = std::env::var_os("WOWTYPE_V6_OLD_TEST_BIN").unwrap(); let dir = Store::new();
    let mut old = std::process::Command::new(binary)
        .args(["--exact", "ranking_compat_v6_tests::migration::v6_ranking_old_writer_v3_probe", "--ignored", "--nocapture", "--test-threads=1"])
        .env("WOWTYPE_V6_MIXED_STORE", &dir.0)
        .stdin(std::process::Stdio::piped()).stdout(std::process::Stdio::piped()).stderr(std::process::Stdio::inherit()).spawn().unwrap();
    let mut output = std::io::BufReader::new(old.stdout.take().unwrap());
    let mut line = String::new();
    loop { line.clear(); assert!(output.read_line(&mut line).unwrap() > 0, "old process exited before ready"); print!("{line}"); if line.contains("V6_OLD_WORKER_READY") { break; } }
    let before = std::fs::read(dir.0.join("learning.v1.json")).unwrap();
    let new = fixture(false); start(&new, &dir.0);
    assert_first(&new, "ni", "你", "V6_MIXED_NEW_READER_RECOVERS_ALIAS");
    pick(&new, "n", "呢"); new.save_learning().unwrap();
    let published = std::fs::read(dir.0.join("learning.v1.json")).unwrap();
    let value: serde_json::Value = serde_json::from_slice(&published).unwrap(); assert_eq!(value["version"], 3);
    assert_eq!(std::fs::read(dir.0.join("learning.before-reading-frequency.json")).unwrap(), before);
    old.stdin.take().unwrap().write_all(b"v3-published\n").unwrap();
    let mut rest = String::new(); std::io::Read::read_to_string(&mut output, &mut rest).unwrap(); print!("{rest}");
    assert!(old.wait().unwrap().success()); assert!(rest.contains("V6_OLD_WORKER_REJECTED_V3"));
    assert_eq!(std::fs::read(dir.0.join("learning.v1.json")).unwrap(), published);
    assert_eq!(new.personal_pick_count("呢"), 9);
    println!("V6_MIXED_REAL_PROCESSES_PASS old-still-alive-during-v3-publication=1 no-hot-migration-claim=1");
}
#[test]
fn v6_ranking_one_pick_and_legacy_user_only_word_are_preserved() {
    let dir = Store::new(); let e = fixture(false); start(&e, &dir.0);
    pick(&e, "n", "呢"); assert_first(&e, "n", "呢", "V6_ONE_N_PICK_FIRST"); assert_first(&e, "ni", "你", "V6_ONE_N_PICK_NOT_NI");
    e.add_user_word("bei fen", "贝芬", 1.0).unwrap(); e.record_selection("贝芬"); e.save_learning().unwrap();
    for q in ["beifen", "beif", "bf", "bfen"] { assert_first(&e, q, "贝芬", "V6_LEGACY_USER_ONLY_SINGLE_READING"); }
    e.add_user_word("ni", "呢", 9000000.0).unwrap(); e.save_learning().unwrap();
    assert_first(&e, "ni", "呢", "V6_EXPLICIT_MANUAL_UPSERT_PRESERVED");
}
