// Adapt only the old storage-format assertion after the v3 product upgrade.
// All old behavioral ordering/count/restart/privacy assertions remain unchanged.
import { edit } from './preview-edit.mjs';
const mode = process.argv[2] ?? '--combined';
if (!['--tests-only', '--fixes-only', '--combined'].includes(mode)) throw new Error('bad mode');
if (mode !== '--tests-only') {
  edit('core/src/ranking_ng_v5_tests.rs', s => {
    s.replace('assert!(value["snapshot"]["personal_picks"].as_array().unwrap().iter().any(|r| r[0] == "备份" && r[1] == 2));', 'assert!(value["snapshot"]["reading_picks"].as_array().unwrap().iter().any(|r| r[0] == "备份" && r[1] == "bei fen" && r[2] == 2));\n    assert!(!value["snapshot"]["personal_picks"].as_array().unwrap().iter().any(|r| r[0] == "备份"), "new attributed confirmations are not duplicated into legacy totals");');
  });
}
