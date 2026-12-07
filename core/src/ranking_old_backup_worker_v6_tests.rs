//! Saved real final-v5 test executable; no v3 API is referenced by this worker.
use super::*;
use std::io::Write;
#[test]
#[ignore = "launched by v3 failed-publication migration test using saved v2 executable"]
fn v6_ranking_actual_v2_backup_window_worker() {
    let dir = std::path::PathBuf::from(std::env::var_os("WOWTYPE_V6_BACKUP_WINDOW_STORE").unwrap());
    let e = fixture(false); start(&e, &dir);
    for _ in 0..8 { pick(&e, "n", "呢"); }
    e.save_learning().unwrap();
    let read = || std::fs::read(dir.join("learning.v1.json")).unwrap();
    let a = read(); let value: serde_json::Value = serde_json::from_slice(&a).unwrap();
    assert_eq!(value["version"], 2, "worker really is installed final-v5 materialized v2");
    assert_eq!(e.personal_pick_count("呢"), 8);
    println!("V6_BACKUP_OLD_A_READY v2-count=8"); std::io::stdout().flush().unwrap();
    let mut line = String::new(); std::io::stdin().read_line(&mut line).unwrap(); assert_eq!(line.trim(), "commit-v2-B");
    pick(&e, "n", "呢"); e.save_learning().unwrap();
    let b = read(); let value: serde_json::Value = serde_json::from_slice(&b).unwrap();
    assert_eq!(value["version"], 2); assert_eq!(e.personal_pick_count("呢"), 9); assert_ne!(a, b);
    println!("V6_BACKUP_OLD_B_COMMITTED actual-session-pick=1 v2-count=9"); std::io::stdout().flush().unwrap();
    line.clear(); std::io::stdin().read_line(&mut line).unwrap(); assert_eq!(line.trim(), "v3-published");
    let published = read();
    let first = std::fs::read(dir.join("learning.before-reading-frequency.json")).unwrap();
    let latest = std::fs::read(dir.join("learning.before-reading-frequency.latest.json")).unwrap();
    e.record_selection("呢");
    let error = e.save_learning().expect_err("old real worker must reject v3 and retain its pending pick");
    assert!(format!("{error:#}").contains("不支持的学习文件版本"));
    assert_eq!(read(), published); assert_eq!(first, a); assert_eq!(latest, b);
    assert_eq!(std::fs::read(dir.join("learning.before-reading-frequency.json")).unwrap(), first);
    assert_eq!(std::fs::read(dir.join("learning.before-reading-frequency.latest.json")).unwrap(), latest);
    println!("V6_BACKUP_OLD_WORKER_V3_REJECTED canonical=unchanged immutable-first=A latest-preimage=B restart-required=1");
}
