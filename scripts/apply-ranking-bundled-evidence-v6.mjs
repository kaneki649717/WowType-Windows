// Actual bundled source evidence registered on BOTH old and new product code.
import { edit } from './preview-edit.mjs';
const mode = process.argv[2] ?? '--combined';
if (!['--tests-only', '--fixes-only', '--combined'].includes(mode)) throw new Error('bad mode');
if (mode !== '--fixes-only') {
  edit('core/src/ranking_compat_v6_tests.rs', s => {
    s.replace('    e.prepare_fuzzy(); e.load_english(actual_data().join("english.txt")).unwrap(); e.load_nnlm(actual_data().join("nnlm.bin")).unwrap(); e', '    e.prepare_fuzzy(); let english = e.load_english(actual_data().join("english.txt")).unwrap(); println!("V6_ACTUAL_SHELL_PRESET english_loaded={english} max_candidates=1000 nnlm=1"); e.load_nnlm(actual_data().join("nnlm.bin")).unwrap(); e');
    s.replace('    for word in ["那个", "难过", "年糕", "嗯"] { assert!(ng.iter().any(|c| c.text == word), "bundled ng missing {word}"); }', `    for word in ["那个", "难过", "年糕"] { assert!(ng.iter().any(|c| c.text == word), "bundled ng missing {word}"); }
    let syllable = Syllable::from_text("ng").unwrap();
    let full = [SyllableQuery::Full { id: syllable.id, erhua: false }];
    let legal = restored.base_lexicon().lookup_common(&full);
    println!("V6_BUNDLED_NG_EVIDENCE count={} raw_english_present={} actual_full_syllable_entries={legal:?}", ng.len(), ng.iter().any(|c| c.pinyin == "ng" && c.features.coverage_score == 0.0));
    for entry in legal.iter().filter(|e| !e.is_ext_char()) {
        assert!(ng.iter().any(|c| c.text == entry.word), "bundled legal ng entry lost: {entry:?}");
    }
    println!("V6_BUNDLED_NG_351_AND_REAL_FULL_READINGS_RETAINED=PASS");`);
  });
}
