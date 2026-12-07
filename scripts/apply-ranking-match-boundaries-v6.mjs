// Extra small strict edits, applied after compat-v6-extra in both phases.
import { edit } from './preview-edit.mjs';
const mode = process.argv[2] ?? '--combined';
if (!['--tests-only', '--fixes-only', '--combined'].includes(mode)) throw new Error('bad mode');
if (mode !== '--fixes-only') {
  edit('core/src/ranking_compat_v6_tests.rs', s => {
    s.replace('mod migration;\n', 'mod migration;\n#[path = "ranking_match_boundaries_v6_tests.rs"]\nmod boundaries;\n#[path = "ranking_counter_v6_tests.rs"]\nmod counters;\n');
    s.replace('    e.prepare_fuzzy(); e.load_nnlm(actual_data().join("nnlm.bin")).unwrap(); e', '    e.prepare_fuzzy(); e.load_english(actual_data().join("english.txt")).unwrap(); e.load_nnlm(actual_data().join("nnlm.bin")).unwrap(); e');
  });
  edit('core/src/ranking_migration_v6_tests.rs', s => {
    s.replace('pub(super) fn export_legacy_tsv_v6(dir: &std::path::Path) {\n', 'pub(super) fn export_legacy_tsv_v6(dir: &std::path::Path) {\n    let balances = fixture(false); start(&balances, dir); for _ in 0..10 { balances.record_selection("了"); } balances.save_learning().unwrap(); drop(balances);\n');
  });
}
if (mode !== '--tests-only') {
  edit('core/src/ranking_reading_helpers_v6.rs', s => {
    s.replace('    query.len() == keys.len() && query.iter().zip(keys).all(|(q, key)| match q {', `    // The lexicon deliberately accepts wanr as wan er for words containing
    // 儿. Candidates have already passed that indexed match; use the same
    // syllable equivalence when accounting their confirmed reading.
    let er = Syllable::from_text("er").expect("standard er syllable").id;
    let query: Vec<SyllableQuery> = query.into_iter().flat_map(|q| match q {
        SyllableQuery::Full { id, erhua: true } => vec![SyllableQuery::Full { id, erhua: false }, SyllableQuery::Full { id: er, erhua: false }],
        q => vec![q],
    }).collect();
    let keys: Vec<SyllableKey> = keys.into_iter().flat_map(|k| if k.erhua { vec![SyllableKey::new(k.id, false), SyllableKey::new(er, false)] } else { vec![k] }).collect();
    query.len() == keys.len() && query.iter().zip(keys).all(|(q, key)| match q {`);
    s.replace(`        let confirmed = readings.get(word).map_or(0, |variants| variants.iter()
            .filter(|(py, _)| reading_matches_v6(pinyin, py)).map(|(_, n)| *n).max().unwrap_or(0));
        let old = legacy.get(word).copied().unwrap_or(0);
        let inferred = if old > 0 && self.legacy_reading_v6(word).is_some_and(|py| reading_matches_v6(pinyin, &py)) { old } else { 0 };
        confirmed.saturating_add(inferred)`, `        let old = legacy.get(word).copied().unwrap_or(0);
        let inferred_reading = if old > 0 { self.legacy_reading_v6(word) } else { None };
        let mut best = if inferred_reading.as_deref().is_some_and(|py| reading_matches_v6(pinyin, py)) { old } else { 0 };
        if let Some(variants) = readings.get(word) {
            for (reading, confirmed) in variants {
                if !reading_matches_v6(pinyin, reading) { continue; }
                let same_default = inferred_reading.as_deref().is_some_and(|py| reading_matches_v6(reading, py));
                let count = confirmed.saturating_add(if same_default { old } else { 0 });
                best = best.max(count);
            }
        }
        best`);
    s.replace('        if !self.learning.enabled() { return true; }\n        if self.personal_reading_count_v6(word, pinyin) > 0', '        if !self.learning.enabled() { return true; }\n        if self.personal_pick_count(word) == 0 && !self.history.read().is_ok_and(|h| h.contains_key(word)) { return false; }\n        if self.personal_reading_count_v6(word, pinyin) > 0');
    s.replace('        if snapshot.manual_words.contains(word) || personal_readings::count(&snapshot.reading_picks, word, &entry.pinyin) > 0 { return entry.frequency; }', '        if snapshot.manual_words.contains(word) { return entry.frequency; }\n        let confirmed = personal_readings::count(&snapshot.reading_picks, word, &entry.pinyin);\n        if confirmed > 0 { return (confirmed as f64 * 1000.0).clamp(1000.0, 50_000.0); }');
  });
  edit('core/src/lib.rs', s => {
    s.replace('        let selected = self.reading_picks.read().map_or(heat, |p| personal_readings::count(&p, word, &reading) as f64);', '        let selected = if self.learning.enabled() { self.reading_picks.read().map_or(heat, |p| personal_readings::count(&p, word, &reading) as f64) } else { heat };');
    s.replace(`        let mark = self.learn_mark();
        let heat = self.record_selection_at(word, at_ms);
        if !self.config.auto_learn || word.is_empty() || pinyin.trim().is_empty() {`, `        let resolved = self.confirmed_reading_v6(word, pinyin);
        let mark = self.learn_mark();
        let global_heat = self.record_selection_reading_at_v6(word, resolved.as_deref(), at_ms);
        let heat = if self.learning.enabled() { resolved.as_deref().map_or(global_heat, |py| self.reading_picks.read().map_or(global_heat, |p| personal_readings::count(&p, word, py) as f64)) } else { global_heat };
        let pinyin = resolved.as_deref().unwrap_or(pinyin);
        if !self.config.auto_learn || word.is_empty() || pinyin.trim().is_empty() {`);
    s.replace(`        let (history_hot_val, picked, history_count, history_time_diff) = if self.reading_history_allowed_v6(&path.text, &path.pinyin) {
            (history_hot_val, picked, history_count, history_time_diff)
        } else { (0.0, 0.0, 0.0, 0.0) };`, `        let (history_hot_val, picked, history_count, history_time_diff) = if !self.learning.enabled() {
            (history_hot_val, picked, history_count, history_time_diff)
        } else {
            let heat_for = |text: &str, py: &str| -> f64 {
                if !self.reading_history_allowed_v6(text, py) { return 0.0; }
                let heat = self.history_heat(text, at_ms);
                let count = self.personal_reading_count_v6(text, py);
                if count > 0 { heat.min(count as f64) } else { heat }
            };
            let exact = heat_for(&path.text, &path.pinyin);
            let tail = path.words.last().filter(|w| path.words.len() >= 2 && w.text.chars().count() >= 2).map_or(0.0, |w| heat_for(&w.text, &w.pinyin));
            (((1.0 + exact + 0.5 * tail).ln()) as f32, exact as f32, history_count.min(exact.max(tail) as f32), if exact.max(tail) > 0.0 { history_time_diff } else { 0.0 })
        };`);
  });
}
