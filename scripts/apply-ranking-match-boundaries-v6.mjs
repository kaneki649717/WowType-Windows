// Extra small strict edits, applied after compat-v6-extra in both phases.
import { edit } from './preview-edit.mjs';
const mode = process.argv[2] ?? '--combined';
if (!['--tests-only', '--fixes-only', '--combined'].includes(mode)) throw new Error('bad mode');
if (mode !== '--fixes-only') {
  edit('core/src/ranking_compat_v6_tests.rs', s => {
    s.replace('mod migration;\n', 'mod migration;\n#[path = "ranking_match_boundaries_v6_tests.rs"]\nmod boundaries;\n');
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
  });
}
