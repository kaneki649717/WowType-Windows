// Supplementary strict anchors kept separate so installed v2 can compile all
// target behavior tests before any product replacement is applied.
import { edit } from './preview-edit.mjs';
const mode = process.argv[2] ?? '--combined';
if (!['--tests-only', '--fixes-only', '--combined'].includes(mode)) throw new Error('bad mode');
if (mode !== '--fixes-only') {
  edit('core/src/ranking_compat_v6_tests.rs', s => {
    s.replace('use super::*;\n', '#[path = "ranking_migration_v6_tests.rs"]\nmod migration;\nuse super::*;\n');
    s.replace('    println!("V6_LEGACY_EXPORT version=2 real-session-picks=8 actual-persisted-alias=ni frequency=8000 global-count=8");', '    migration::export_legacy_tsv_v6(&dir);\n    println!("V6_LEGACY_EXPORT version=2 real-session-picks=8 actual-persisted-alias=ni frequency=8000 global-count=8");');
  });
}
if (mode !== '--tests-only') {
  edit('core/src/ranking_reading_helpers_v6.rs', s => {
    s.replace('fn reading_query_v6(pinyin: &str) -> Option<Vec<SyllableQuery>> {\n', 'fn reading_query_v6(pinyin: &str) -> Option<Vec<SyllableQuery>> {\n    if let Ok(keys) = crate::lexicon::parse_pinyin_keys(pinyin) {\n        return Some(keys.iter().map(|k| SyllableQuery::Full { id: k.id, erhua: k.erhua }).collect());\n    }\n');
    s.replace('        self.lexicon.entry(word).and_then(|(py, _)| personal_readings::canonical(&py))', '        if !self.base_lexicon.supports_reading_index() { return None; }\n        self.lexicon.entry(word).and_then(|(py, _)| personal_readings::canonical(&py))');
    s.replace('        (resolved && opaque) || personal.score >= existing.score\n            || (fuzzy && personal.pinyin != existing.pinyin && self.path_pick_count_v6(personal) > 0)', '        let _ = fuzzy;\n        (resolved && opaque) || personal.score >= existing.score');
  });
  edit('core/src/lexicon.rs', s => {
    s.replace('    fn preferred_reading(&self, _word: &str) -> Option<LexEntry> { None }\n', '    fn preferred_reading(&self, _word: &str) -> Option<LexEntry> { None }\n    fn supports_reading_index(&self) -> bool { false }\n');
    s.replace('impl Lexicon for MemoryLexicon {\n', 'impl Lexicon for MemoryLexicon {\n    fn supports_reading_index(&self) -> bool { true }\n');
    s.replace('impl Lexicon for UserLexicon {\n', 'impl Lexicon for UserLexicon {\n    fn supports_reading_index(&self) -> bool { self.base.supports_reading_index() }\n');
    s.replace("impl Lexicon for FuzzyLexicon<'_> {\n", "impl Lexicon for FuzzyLexicon<'_> {\n    fn supports_reading_index(&self) -> bool { self.inner.supports_reading_index() }\n");
    s.replace('        self.total_freq = self.freqs.iter().fold(0.0, |sum, f| sum + f);\n        true', '        self.total_freq = self.freqs.iter().fold(0.0, |sum, f| sum + f);\n        self.preferred_index.take();\n        true');
    s.replace('//! 词典抽象与内存实现。\n', '//! 词典抽象与内存实现。\n');
    s.replace('use std::collections::HashMap;\n', '#[cfg(test)]\n#[path = "ranking_lexicon_v6_tests.rs"]\nmod ranking_lexicon_v6_tests;\n\nuse std::collections::HashMap;\n');
  });
  edit('core/src/ranking_ng_v5_tests.rs', s => {
    s.replace('assert_eq!(value["version"], 2);', 'assert_eq!(value["version"], 3);');
  });
}
