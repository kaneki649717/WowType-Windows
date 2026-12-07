// Cloud only: prepare-final-v5.sh, then this exact-stage ranking follow-up.
import { edit } from './preview-edit.mjs';
import { execFileSync } from 'node:child_process';
const mode = process.argv[2] ?? '--combined';
if (!['--tests-only', '--fixes-only', '--combined'].includes(mode)) throw new Error('Expected --tests-only, --fixes-only, or --combined');
if (mode !== '--fixes-only') {
  edit('core/src/lib.rs', s => {
    s.replace('pub mod autospace;\n', '#[cfg(test)]\n#[path = "ranking_compat_v6_tests.rs"]\nmod ranking_compat_v6_tests;\n\npub mod autospace;\n');
  });
}
if (mode !== '--tests-only') {
  execFileSync(process.execPath, ['scripts/apply-ranking-reading-store-v6.mjs'], { stdio: 'inherit' });
  edit('core/src/lexicon.rs', s => {
    s.replace('    fn total_freq(&self) -> f64;\n', `    /// Stable base-only default across every reading, not this query's hits.
    fn preferred_reading(&self, _word: &str) -> Option<LexEntry> { None }
    fn prepare_reading_index(&self) {}

    fn total_freq(&self) -> f64;
`);
    s.replace('    fuzzy_index: OnceLock<FuzzyIndex>,\n', '    fuzzy_index: OnceLock<FuzzyIndex>,\n    preferred_index: OnceLock<Vec<u32>>,\n');
    s.replace('            fuzzy_index: OnceLock::new(),\n            full_prefixes,', '            fuzzy_index: OnceLock::new(),\n            preferred_index: OnceLock::new(),\n            full_prefixes,');
    s.replace('            fuzzy_index: OnceLock::from(fuzzy),\n            full_prefixes,', '            fuzzy_index: OnceLock::from(fuzzy),\n            preferred_index: OnceLock::new(),\n            full_prefixes,');
    s.replace('        self.fuzzy_index.take();\n    }\n\n    /// 解析好的词条一次建好全部索引', '        self.fuzzy_index.take();\n        self.preferred_index.take();\n    }\n\n    /// 解析好的词条一次建好全部索引');
    s.replace('    fn fuzzy(&self) -> &FuzzyIndex {', `    fn preferred_order_v6(&self) -> &[u32] {
        self.preferred_index.get_or_init(|| {
            let mut order: Vec<u32> = (0..self.freqs.len() as u32).collect();
            order.sort_unstable_by(|&a, &b| self.word(a).cmp(self.word(b))
                .then_with(|| self.freq(b).total_cmp(&self.freq(a)))
                .then_with(|| self.keys_at(a).cmp(self.keys_at(b))).then(a.cmp(&b)));
            order
        })
    }

    fn fuzzy(&self) -> &FuzzyIndex {`);
    s.replace('            + self.initial_prefixes.heap_bytes()\n            + fz.map_or', '            + self.initial_prefixes.heap_bytes()\n            + self.preferred_index.get().map_or(0, |p| p.capacity() * std::mem::size_of::<u32>())\n            + fz.map_or');
    s.replace('impl Lexicon for MemoryLexicon {\n', `impl Lexicon for MemoryLexicon {
    fn preferred_reading(&self, word: &str) -> Option<LexEntry> {
        let order = self.preferred_order_v6();
        let at = order.partition_point(|&i| self.word(i) < word);
        let &index = order.get(at)?;
        (self.word(index) == word).then(|| self.entry(index))
    }
    fn prepare_reading_index(&self) { self.preferred_order_v6(); }
`);
    s.replace("impl Lexicon for FuzzyLexicon<'_> {\n", "impl Lexicon for FuzzyLexicon<'_> {\n    fn preferred_reading(&self, word: &str) -> Option<LexEntry> { self.inner.preferred_reading(word) }\n    fn prepare_reading_index(&self) { self.inner.prepare_reading_index(); }\n");
    s.replace('impl Lexicon for UserLexicon {\n', 'impl Lexicon for UserLexicon {\n    fn preferred_reading(&self, word: &str) -> Option<LexEntry> { self.base.preferred_reading(word) }\n    fn prepare_reading_index(&self) { self.base.prepare_reading_index(); }\n');
  });
  edit('core/src/lib.rs', s => {
    s.replace('mod personal_picks;\n', 'mod personal_picks;\nmod personal_readings;\ninclude!("ranking_reading_helpers_v6.rs");\n');
    s.replace('    personal_picks: RwLock<personal_picks::Picks>,\n', '    personal_picks: RwLock<personal_picks::Picks>,\n    reading_picks: RwLock<personal_readings::Readings>,\n');
    s.replace('            personal_picks: RwLock::new(personal_picks::Picks::new()),\n', '            personal_picks: RwLock::new(personal_picks::Picks::new()),\n            reading_picks: RwLock::new(personal_readings::Readings::new()),\n');
    s.replace('        self.personal_picks.read().ok().and_then(|picks| picks.get(word).copied()).unwrap_or(0)', '        let legacy = self.personal_picks.read().ok().and_then(|p| p.get(word).copied()).unwrap_or(0);\n        legacy.saturating_add(self.reading_picks.read().map_or(0, |p| personal_readings::total(&p, word)))');
    s.replace('        let Ok(picks) = self.personal_picks.read() else { return; };\n        let count = |c: &Candidate| exact_pick_count(&picks, c);', '        let count = |c: &Candidate| self.candidate_pick_count_v6(c);');
    s.replace(`        let word = &self.lexicon_form(word);
        let mark = self.learn_mark();
        let heat = self.record_selection_at(word, at_ms);
        if !self.config.auto_learn || word.is_empty() {
            return;
        }
        let Some(pinyin) = pinyin.filter(|p| !p.trim().is_empty()) else {
            return;
        };
        let threshold = f64::from(self.config.auto_learn_threshold.max(1));
        let stored_pinyin = if self.config.shuangpin && !pinyin.trim().contains(' ') {
            crate::shuangpin::to_full_pinyin(self.config.shuangpin_scheme, pinyin.trim())
        } else { pinyin.to_string() };
        self.learning.pinyin(mark, word, &stored_pinyin, threshold, false, at_ms);
        if reached(heat, threshold) {
            self.add_learned_word(word, pinyin, heat);
        } else if self.take_new_word(word, at_ms) {
            self.add_learned_word(word, pinyin, heat.max(threshold));
        }`, `        let word = &self.lexicon_form(word);
        let supplied = pinyin.map(|p| if self.config.shuangpin && !p.trim().contains(' ') {
            crate::shuangpin::to_full_pinyin(self.config.shuangpin_scheme, p.trim())
        } else { p.to_string() });
        let reading = supplied.as_deref().and_then(|p| self.confirmed_reading_v6(word, p));
        let mark = self.learn_mark();
        let heat = self.record_selection_reading_at_v6(word, reading.as_deref(), at_ms);
        if !self.config.auto_learn || word.is_empty() { return; }
        let Some(reading) = reading else { return; };
        let threshold = f64::from(self.config.auto_learn_threshold.max(1));
        let selected = self.reading_picks.read().map_or(heat, |p| personal_readings::count(&p, word, &reading) as f64);
        self.learning.pinyin(mark, word, &reading, threshold, false, at_ms);
        if reached(selected, threshold) { self.add_learned_word(word, &reading, selected); }
        else if self.take_new_word(word, at_ms) { self.add_learned_word(word, &reading, selected.max(threshold)); }`);
    s.replace('    pub fn record_selection_at(&self, word: &str, at_ms: u64) -> f64 {\n', `    pub fn record_selection_at(&self, word: &str, at_ms: u64) -> f64 {
        self.record_selection_reading_at_v6(word, None, at_ms)
    }

    fn record_selection_reading_at_v6(&self, word: &str, pinyin: Option<&str>, at_ms: u64) -> f64 {
`);
    s.replace(`            if allowed && self.personal_picks.write().is_ok_and(|mut picks| personal_picks::add(&mut picks, word)) {
                changes.push(learn::Change::PersonalPick { word: word.clone(), at_ms, undo: false });
            }`, `            if allowed {
                if let Some(pinyin) = pinyin {
                    if self.reading_picks.write().is_ok_and(|mut picks| personal_readings::add(&mut picks, word, pinyin)) {
                        changes.push(learn::Change::ReadingPick { word: word.clone(), pinyin: pinyin.to_string(), at_ms, undo: false });
                    }
                } else if self.personal_picks.write().is_ok_and(|mut picks| personal_picks::add(&mut picks, word)) {
                    changes.push(learn::Change::PersonalPick { word: word.clone(), at_ms, undo: false });
                }
            }`);
    s.replace('            learn::Change::PersonalPick { word, at_ms, undo } => {', `            learn::Change::ReadingPick { word, pinyin, at_ms, undo } => {
                if undo || !self.forgotten.read().is_ok_and(|words| words.get(&word).is_none_or(|cutoff| at_ms > *cutoff)) { return false; }
                return self.reading_picks.write().is_ok_and(|mut picks| personal_readings::subtract(&mut picks, &word, &pinyin));
            }
            learn::Change::PersonalPick { word, at_ms, undo } => {`);
    s.replace('        if let Ok(mut picks) = self.personal_picks.write() { forgot |= picks.remove(word).is_some(); }\n', '        if let Ok(mut picks) = self.personal_picks.write() { forgot |= picks.remove(word).is_some(); }\n        if let Ok(mut picks) = self.reading_picks.write() { forgot |= picks.remove(word).is_some(); }\n');
    s.replace(`        let words = snapshot.user.iter().map(|(word, entry)|
            (entry.pinyin.clone(), word.clone(), entry.frequency)).collect::<Vec<_>>();`, `        let words = snapshot.user.iter().map(|(word, entry)|
            (entry.pinyin.clone(), word.clone(), self.snapshot_user_frequency_v6(&snapshot, word, entry))).collect::<Vec<_>>();`);
    s.replace('        *self.personal_picks.write().map_err(|_| anyhow::anyhow!("personal picks lock poisoned"))? = snapshot.personal_picks;\n', '        *self.personal_picks.write().map_err(|_| anyhow::anyhow!("personal picks lock poisoned"))? = snapshot.personal_picks;\n        *self.reading_picks.write().map_err(|_| anyhow::anyhow!("reading picks lock poisoned"))? = snapshot.reading_picks;\n');
    s.replace('        self.base_lexicon.prepare_fuzzy();\n    }\n\n    /// 模糊音关着时的兜底', '        self.base_lexicon.prepare_fuzzy();\n        self.base_lexicon.prepare_reading_index();\n    }\n\n    /// 模糊音关着时的兜底');
    s.replace('        let picks = match self.personal_picks.read() { Ok(p) => p.clone(), Err(_) => return Vec::new() };', '        let picks = self.personal_total_snapshot_v6();');
    s.replace(`                let exact = existing.typos == 0
                    && existing.completion == 0
                    && !existing.jianpin
                    && existing.coverage >= 1.0;
                if !exact || personal.score > existing.score
                    || (fuzzy && personal.pinyin != existing.pinyin && self.personal_pick_count(&personal.text) > 0)
                {`, `                if self.prefer_personal_path_v6(&personal, existing, fuzzy) {`);
    s.replace('                || (self.personal_pick_count(word) == 0 && self.history_heat(word, at_ms) < learn::MIN_PICK_HEAT\n', '                || (self.personal_reading_count_v6(word, &query.iter().map(|q| q.display()).collect::<Vec<_>>().join(" ")) == 0\n                    && (!self.reading_history_allowed_v6(word, &query.iter().map(|q| q.display()).collect::<Vec<_>>().join(" ")) || self.history_heat(word, at_ms) < learn::MIN_PICK_HEAT)\n');
    s.replace('        let mut merged = dedupe_by_text(merged, &self.personal_picks);', '        let mut merged = dedupe_by_text(merged, self);');
    s.replace('        let mut result = dedupe_by_text(merged, &self.personal_picks);', '        let mut result = dedupe_by_text(merged, self);');
    s.replace('        let mut deduped = dedupe_by_text(candidates, &self.personal_picks);', '        let mut deduped = dedupe_by_text(candidates, self);');
    s.replace('fn dedupe_by_text(candidates: Vec<Candidate>, counts: &RwLock<personal_picks::Picks>) -> Vec<Candidate> {\n    let counts = counts.read().ok();\n    let count = |c: &Candidate| counts.as_ref().map_or(0, |picks| exact_pick_count(picks, c));', 'fn dedupe_by_text(candidates: Vec<Candidate>, engine: &Engine) -> Vec<Candidate> {\n    let count = |c: &Candidate| engine.candidate_pick_count_v6(c);');
    s.replace('        // 上下文：用候选首词去查二元分。\n', `        let (history_hot_val, picked, history_count, history_time_diff) = if self.reading_history_allowed_v6(&path.text, &path.pinyin) {
            (history_hot_val, picked, history_count, history_time_diff)
        } else { (0.0, 0.0, 0.0, 0.0) };

        // 上下文：用候选首词去查二元分。
`);
  });
}
