//! Real OS-process v3 merge and local undo; no copied store algorithm.
use super::*;
use std::io::{BufRead, Write};
#[test]
#[ignore = "launched only by v3 parent test through current native test executable"]
fn v6_ranking_v3_process_worker() {
    let dir = std::path::PathBuf::from(std::env::var_os("WOWTYPE_V6_PROCESS_STORE").unwrap());
    let role = std::env::var("WOWTYPE_V6_PROCESS_ROLE").unwrap();
    let e = fixture(false); start(&e, &dir);
    println!("V6_PROCESS_READY {role}"); std::io::stdout().flush().unwrap();
    let mut undo = None;
    for line in std::io::stdin().lock().lines() {
        match line.unwrap().as_str() {
            "work" => {
                if role == "a" { pick(&e, "ne", "呢"); }
                let mark = e.learn_mark(); pick(&e, "ni", "呢"); undo = Some((mark, e.learn_mark()));
                e.save_learning().unwrap(); println!("V6_PROCESS_SAVED {role}");
            }
            "undo" => { let (start, end) = undo.take().unwrap(); assert!(e.undo_learning(start, end)); e.save_learning().unwrap(); println!("V6_PROCESS_UNDONE {role}"); }
            "quit" => { println!("V6_PROCESS_EXIT {role}"); std::io::stdout().flush().unwrap(); break; }
            unknown => panic!("unexpected parent command: {unknown}"),
        }
        std::io::stdout().flush().unwrap();
    }
}
#[test]
#[ignore = "cloud green phase launches two real native v3 processes"]
fn v6_ranking_two_native_v3_processes_merge_and_undo_without_loss() {
    struct Worker { child: std::process::Child, reader: std::io::BufReader<std::process::ChildStdout> }
    impl Worker {
        fn spawn(role: &str, dir: &std::path::Path) -> Self {
            let mut child = std::process::Command::new(std::env::current_exe().unwrap())
                .args(["--exact", "ranking_compat_v6_tests::processes::v6_ranking_v3_process_worker", "--ignored", "--nocapture", "--test-threads=1"])
                .env("WOWTYPE_V6_PROCESS_STORE", dir).env("WOWTYPE_V6_PROCESS_ROLE", role)
                .stdin(std::process::Stdio::piped()).stdout(std::process::Stdio::piped()).stderr(std::process::Stdio::inherit()).spawn().unwrap();
            let reader = std::io::BufReader::new(child.stdout.take().unwrap()); Self { child, reader }
        }
        fn send(&mut self, command: &str) { writeln!(self.child.stdin.as_mut().unwrap(), "{command}").unwrap(); self.child.stdin.as_mut().unwrap().flush().unwrap(); }
        fn expect(&mut self, marker: &str) { let mut line = String::new(); loop { line.clear(); assert!(self.reader.read_line(&mut line).unwrap() > 0, "worker exited before {marker}"); print!("{line}"); if line.contains(marker) { return; } } }
        fn stop(mut self) { self.send("quit"); self.expect("V6_PROCESS_EXIT"); self.child.stdin.take(); let mut remaining = String::new(); std::io::Read::read_to_string(&mut self.reader, &mut remaining).unwrap(); print!("{remaining}"); assert!(self.child.wait().unwrap().success()); }
    }
    let dir = Store::new(); let mut a = Worker::spawn("a", &dir.0); let mut b = Worker::spawn("b", &dir.0);
    a.expect("V6_PROCESS_READY"); b.expect("V6_PROCESS_READY"); a.send("work"); b.send("work");
    a.expect("V6_PROCESS_SAVED"); b.expect("V6_PROCESS_SAVED");
    let make = || { let e = fixture(false); start(&e, &dir.0); e };
    let e = make(); assert_eq!(e.personal_pick_count("呢"), 3); assert_eq!(e.personal_reading_count_v6("呢", "ni"), 2); assert_eq!(e.personal_reading_count_v6("呢", "ne"), 1); drop(e);
    a.send("undo"); a.expect("V6_PROCESS_UNDONE"); a.stop(); b.stop();
    let restored = fixture(true); start(&restored, &dir.0);
    assert_eq!(restored.personal_pick_count("呢"), 2); assert_eq!(restored.personal_reading_count_v6("呢", "ni"), 1); assert_eq!(restored.personal_reading_count_v6("呢", "ne"), 1);
    assert_first(&restored, "ni", "呢", "V6_OS_PROCESS_PEER_READING_SURVIVES_UNDO");
    println!("V6_TWO_ACTUAL_V3_PROCESSES_PASS same-reading=2 different-reading=1 local-undo-only=1 restart-tiny=1 user-data=NOT_ACCESSED");
}
