//! Real old v2 writer commits B between a failed and successful new v3 publication.
//! The test-only writer gate pauses transactions, never replaces the store algorithm.
use super::*;
use std::io::{BufRead, Write};
#[test]
fn v6_ranking_actual_old_writer_between_failed_and_successful_migration() {
    let Some(binary) = std::env::var_os("WOWTYPE_V6_OLD_TEST_BIN") else { println!("cloud saved v2 executable not requested"); return; };
    let dir = Store::new();
    let mut old = std::process::Command::new(binary)
        .args(["--exact", "ranking_compat_v6_tests::old_backup::v6_ranking_actual_v2_backup_window_worker", "--ignored", "--nocapture", "--test-threads=1"])
        .env("WOWTYPE_V6_BACKUP_WINDOW_STORE", &dir.0)
        .stdin(std::process::Stdio::piped()).stdout(std::process::Stdio::piped()).stderr(std::process::Stdio::inherit()).spawn().unwrap();
    let mut reader = std::io::BufReader::new(old.stdout.take().unwrap());
    let expect = |reader: &mut std::io::BufReader<std::process::ChildStdout>, marker: &str| {
        let mut line = String::new(); loop { line.clear(); assert!(reader.read_line(&mut line).unwrap() > 0, "old worker exited before {marker}"); print!("{line}"); if line.contains(marker) { break; } }
    };
    expect(&mut reader, "V6_BACKUP_OLD_A_READY");
    let canonical = dir.0.join("learning.v1.json"); let first = dir.0.join("learning.before-reading-frequency.json"); let latest = dir.0.join("learning.before-reading-frequency.latest.json");
    let a = std::fs::read(&canonical).unwrap();
    let obstruction = dir.0.join(".learning.v1.json.learning.tmp"); std::fs::create_dir(&obstruction).unwrap();
    let new = fixture(false); start(&new, &dir.0); pick(&new, "n", "呢");
    assert!(new.save_learning().is_err(), "canonical publication must really fail after writing both preimages");
    assert_eq!(std::fs::read(&canonical).unwrap(), a); assert_eq!(std::fs::read(&first).unwrap(), a); assert_eq!(std::fs::read(&latest).unwrap(), a);
    let b = new.learning.with_v6_test_writer_paused(|| {
        std::fs::remove_dir(&obstruction).unwrap();
        writeln!(old.stdin.as_mut().unwrap(), "commit-v2-B").unwrap(); old.stdin.as_mut().unwrap().flush().unwrap();
        expect(&mut reader, "V6_BACKUP_OLD_B_COMMITTED");
        let b = std::fs::read(&canonical).unwrap(); assert_ne!(a, b);
        let value: serde_json::Value = serde_json::from_slice(&b).unwrap(); assert_eq!(value["version"], 2);
        assert!(value["snapshot"]["personal_picks"].as_array().unwrap().iter().any(|r| r[0] == "呢" && r[1] == 9)); b
    });
    let mut retried = false;
    for _ in 0..16 { if new.save_learning().is_ok() { retried = true; break; } }
    assert!(retried, "repair must acknowledge the same pending reading event exactly once");
    let published = std::fs::read(&canonical).unwrap(); let value: serde_json::Value = serde_json::from_slice(&published).unwrap();
    assert_eq!(value["version"], 3); assert_eq!(new.personal_pick_count("呢"), 10);
    assert!(value["snapshot"]["personal_picks"].as_array().unwrap().iter().any(|r| r[0] == "呢" && r[1] == 9));
    assert!(value["snapshot"]["reading_picks"].as_array().unwrap().iter().any(|r| r[0] == "呢" && r[1] == "ne" && r[2] == 1));
    assert_eq!(std::fs::read(&first).unwrap(), a); assert_eq!(std::fs::read(&latest).unwrap(), b);
    writeln!(old.stdin.as_mut().unwrap(), "v3-published").unwrap(); old.stdin.take().unwrap().flush().unwrap();
    let mut rest = String::new(); std::io::Read::read_to_string(&mut reader, &mut rest).unwrap(); print!("{rest}");
    assert!(old.wait().unwrap().success()); assert!(rest.contains("V6_BACKUP_OLD_WORKER_V3_REJECTED"));
    assert_eq!(std::fs::read(&canonical).unwrap(), published); assert_eq!(std::fs::read(&first).unwrap(), a); assert_eq!(std::fs::read(&latest).unwrap(), b);
    let restored = fixture(true); start(&restored, &dir.0); assert_eq!(restored.personal_pick_count("呢"), 10);
    assert_first(&restored, "n", "呢", "V6_LATEST_BACKUP_RETRY_INITIAL"); assert_first(&restored, "ni", "你", "V6_LATEST_BACKUP_RETRY_FULL_NI");
    println!("V6_REAL_OLD_WRITER_FAILED_PUBLISH_WINDOW_PASS first-attempt=A old-writer-committed=B latest-success-preimage=B old-unattributed=9 new-confirmed=1 total=10 exactly-once=1");
}
