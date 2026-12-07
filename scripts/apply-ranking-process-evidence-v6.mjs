// Real process evidence is added to both old and fixed behavior fixture builds.
import { edit } from './preview-edit.mjs';
const mode = process.argv[2] ?? '--combined';
if (!['--tests-only', '--fixes-only', '--combined'].includes(mode)) throw new Error('bad mode');
if (mode !== '--fixes-only') {
  edit('core/src/ranking_compat_v6_tests.rs', s => {
    s.replace('mod counters;\n', 'mod counters;\n#[path = "ranking_process_v6_tests.rs"]\nmod processes;\n');
  });
  edit('core/src/ranking_process_v6_tests.rs', s => {
    s.replace('#[ignore = "cloud green phase launches two real native v3 processes"]\n', '');
    s.replace('fn v6_ranking_two_native_v3_processes_merge_and_undo_without_loss() {\n', 'fn v6_ranking_two_native_v3_processes_merge_and_undo_without_loss() {\n    if std::env::var_os("WOWTYPE_V6_OLD_TEST_BIN").is_none() { println!("cloud two-process fixture not requested"); return; }\n');
    s.replace('    let make = || { let e = fixture(false); start(&e, &dir.0); e };', `    let count = |pinyin: &str| -> u64 {
        let value: serde_json::Value = serde_json::from_slice(&std::fs::read(dir.0.join("learning.v1.json")).unwrap()).unwrap();
        value["snapshot"]["reading_picks"].as_array().unwrap().iter().find(|r| r[0] == "呢" && r[1] == pinyin).and_then(|r| r[2].as_u64()).unwrap_or(0)
    };
    let make = || { let e = fixture(false); start(&e, &dir.0); e };`);
    s.replace('e.personal_reading_count_v6("呢", "ni")', 'count("ni")');
    s.replace('e.personal_reading_count_v6("呢", "ne")', 'count("ne")');
    s.replace('restored.personal_reading_count_v6("呢", "ni")', 'count("ni")');
    s.replace('restored.personal_reading_count_v6("呢", "ne")', 'count("ne")');
  });
}
