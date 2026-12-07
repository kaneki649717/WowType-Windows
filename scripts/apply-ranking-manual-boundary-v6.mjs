// Manual upserts remain explicit metadata, never converted into reading counts.
import { edit } from './preview-edit.mjs';
const mode = process.argv[2] ?? '--combined';
if (!['--tests-only', '--fixes-only', '--combined'].includes(mode)) throw new Error('bad mode');
if (mode !== '--fixes-only') {
  edit('core/src/ranking_migration_v6_tests.rs', s => {
    s.replace('    assert_first(&e, "ni", "呢", "V6_EXPLICIT_MANUAL_UPSERT_PRESERVED");', '    assert_first(&e, "ni", "呢", "V6_EXPLICIT_MANUAL_UPSERT_PRESERVED");\n    for _ in 0..3 { pick(&e, "ne", "呢"); }\n    assert_eq!(e.lexicon().entry("呢").unwrap(), ("ni".to_string(), 9000000.0), "V6_MANUAL_ROW_NOT_TEMPORARILY_OVERWRITTEN_BY_AUTO_OTHER_READING");\n    e.save_learning().unwrap();\n    assert_eq!(e.lexicon().entry("呢").unwrap(), ("ni".to_string(), 9000000.0), "V6_MANUAL_ROW_PRESERVED_AFTER_REFRESH");\n    assert!(e.remove_user_word("呢"));\n    for _ in 0..3 { pick(&e, "ne", "呢"); }\n    assert_eq!(e.lexicon().entry("呢").unwrap().0, "ne", "V6_REMOVING_MANUAL_METADATA_ALLOWS_FUTURE_AUTO_READINGS");');
  });
}
if (mode !== '--tests-only') {
  edit('core/src/lib.rs', s => {
    s.replace('    reading_picks: RwLock<personal_readings::Readings>,\n', '    reading_picks: RwLock<personal_readings::Readings>,\n    manual_reading_words_v6: RwLock<std::collections::BTreeSet<String>>,\n');
    s.replace('            reading_picks: RwLock::new(personal_readings::Readings::new()),\n', '            reading_picks: RwLock::new(personal_readings::Readings::new()),\n            manual_reading_words_v6: RwLock::new(std::collections::BTreeSet::new()),\n');
    s.replace('    fn add_learned_word(&self, word: &str, pinyin: &str, heat: f64) {\n', '    fn add_learned_word(&self, word: &str, pinyin: &str, heat: f64) {\n        if self.manual_reading_words_v6.read().is_ok_and(|words| words.contains(word)) { return; }\n');
    s.replace('        self.learning.put_user(pinyin, word, freq);\n', '        self.learning.put_user(pinyin, word, freq);\n        if let Ok(mut words) = self.manual_reading_words_v6.write() { words.insert(word.to_string()); }\n');
    s.replace('        self.learning.remove_user(word);\n', '        self.learning.remove_user(word);\n        if let Ok(mut words) = self.manual_reading_words_v6.write() { words.remove(word); }\n');
    s.replace('        *self.reading_picks.write().map_err(|_| anyhow::anyhow!("reading picks lock poisoned"))? = snapshot.reading_picks;\n', '        *self.reading_picks.write().map_err(|_| anyhow::anyhow!("reading picks lock poisoned"))? = snapshot.reading_picks;\n        *self.manual_reading_words_v6.write().map_err(|_| anyhow::anyhow!("manual reading words lock poisoned"))? = snapshot.manual_words;\n');
    s.replace('        if let Ok(mut picks) = self.reading_picks.write() { forgot |= picks.remove(word).is_some(); }\n', '        if let Ok(mut picks) = self.reading_picks.write() { forgot |= picks.remove(word).is_some(); }\n        if let Ok(mut words) = self.manual_reading_words_v6.write() { words.remove(word); }\n');
  });
}
