// Included by the ranking-only materializer after final v5 source assembly.
// Word totals remain durable statistics; only a matching reading can rank.
fn reading_query_v6(pinyin: &str) -> Option<Vec<SyllableQuery>> {
    pinyin.split_whitespace().map(|part| {
        if let Ok(keys) = crate::lexicon::parse_pinyin_keys(part) {
            if keys.len() == 1 { return Some(SyllableQuery::Full { id: keys[0].id, erhua: keys[0].erhua }); }
        }
        let bytes = part.as_bytes();
        if !crate::syllable::is_abbrev_syllable(part) || bytes.is_empty() { return None; }
        let letter = if bytes.len() == 2 { crate::syllable::jianpin_digraph(bytes[0], bytes[1])? } else { bytes[0] };
        Some(SyllableQuery::Jianpin { letter })
    }).collect::<Option<Vec<_>>>().filter(|q| !q.is_empty())
}
fn reading_of_keys_v6(keys: &[SyllableKey]) -> String {
    keys.iter().map(|k| SyllableQuery::Full { id: k.id, erhua: k.erhua }.display()).collect::<Vec<_>>().join(" ")
}
fn reading_matches_v6(query: &str, full: &str) -> bool {
    let Some(query) = reading_query_v6(query) else { return false; };
    let Ok(keys) = crate::lexicon::parse_pinyin_keys(full) else { return false; };
    query.len() == keys.len() && query.iter().zip(keys).all(|(q, key)| match q {
        SyllableQuery::Full { id, erhua } => *id == key.id && *erhua == key.erhua,
        SyllableQuery::Jianpin { letter } => Syllable::from_id(key.id).is_some_and(|s| {
            match crate::syllable::jianpin_required_initial(*letter) {
                Some(required) => s.initial == required,
                None => s.initial_letter() == crate::syllable::jianpin_first_letter(*letter),
            }
        }),
    })
}
impl Engine {
    fn personal_total_snapshot_v6(&self) -> personal_picks::Picks {
        let mut totals = self.personal_picks.read().map(|p| p.clone()).unwrap_or_default();
        if let Ok(readings) = self.reading_picks.read() {
            for (word, variants) in readings.iter() {
                let count = variants.values().fold(0u64, |sum, n| sum.saturating_add(*n));
                let total = totals.entry(word.clone()).or_default(); *total = total.saturating_add(count);
            }
        }
        totals
    }
    // No global dictionary scan per key. This is a binary lookup in the base
    // lexicon's text index, independent of the current input and user aliases.
    fn legacy_reading_v6(&self, word: &str) -> Option<String> {
        if let Some(entry) = self.base_lexicon.preferred_reading(word) { return Some(reading_of_keys_v6(&entry.keys)); }
        // A genuine legacy user-only word has one stored complete reading, not a
        // competing base alias. Preserve that contract without inventing a pick.
        self.lexicon.entry(word).and_then(|(py, _)| personal_readings::canonical(&py))
    }
    fn count_for_reading_v6(&self, legacy: &personal_picks::Picks, readings: &personal_readings::Readings, word: &str, pinyin: &str) -> u64 {
        let confirmed = readings.get(word).map_or(0, |variants| variants.iter()
            .filter(|(py, _)| reading_matches_v6(pinyin, py)).map(|(_, n)| *n).max().unwrap_or(0));
        let old = legacy.get(word).copied().unwrap_or(0);
        let inferred = if old > 0 && self.legacy_reading_v6(word).is_some_and(|py| reading_matches_v6(pinyin, &py)) { old } else { 0 };
        confirmed.saturating_add(inferred)
    }
    fn personal_reading_count_v6(&self, word: &str, pinyin: &str) -> u64 {
        let (Ok(legacy), Ok(readings)) = (self.personal_picks.read(), self.reading_picks.read()) else { return 0; };
        self.count_for_reading_v6(&legacy, &readings, word, pinyin)
    }
    fn candidate_pick_count_v6(&self, candidate: &Candidate) -> u64 {
        if !compatible_pick_candidate(candidate) { return 0; }
        self.personal_reading_count_v6(&self.lexicon_form(&candidate.text), &candidate.pinyin)
    }
    fn path_pick_count_v6(&self, path: &BeamPath) -> u64 {
        if path.coverage < 1.0 || path.typos > 0 || path.words.is_empty() || path.words.iter().any(|w| !w.known) { return 0; }
        self.personal_reading_count_v6(&path.text, &path.pinyin)
    }
    fn reading_history_allowed_v6(&self, word: &str, pinyin: &str) -> bool {
        if !self.learning.enabled() { return true; }
        if self.personal_reading_count_v6(word, pinyin) > 0 { return true; }
        let (Ok(legacy), Ok(readings)) = (self.personal_picks.read(), self.reading_picks.read()) else { return false; };
        // Confirmed readings are not reinterpreted as old text-only heat.
        if readings.get(word).is_some_and(|v| !v.is_empty()) && legacy.get(word).copied().unwrap_or(0) == 0 { return false; }
        self.legacy_reading_v6(word).is_some_and(|py| reading_matches_v6(pinyin, &py))
    }
    fn confirmed_reading_v6(&self, word: &str, supplied: &str) -> Option<String> {
        let query = reading_query_v6(supplied)?;
        let best = |entries: Vec<LexEntry>| entries.into_iter().filter(|e| e.word == word).max_by(|a, b| {
            a.freq.total_cmp(&b.freq).then_with(|| reading_of_keys_v6(&b.keys).cmp(&reading_of_keys_v6(&a.keys)))
        }).map(|e| reading_of_keys_v6(&e.keys));
        // Resolve an incomplete candidate with the real base reading, not the
        // last enumerated polyphonic entry or an old inflated automatic alias.
        best(self.base_lexicon.lookup(&query))
            .or_else(|| best(self.lexicon.lookup(&query)))
            .or_else(|| best(self.lexicon.lookup_fuzzy(&query, self.config.fuzzy_groups)))
            .or_else(|| personal_readings::canonical(supplied))
    }
    fn prefer_personal_path_v6(&self, personal: &BeamPath, existing: &BeamPath, fuzzy: bool) -> bool {
        let preference = self.path_pick_count_v6(personal).cmp(&self.path_pick_count_v6(existing));
        if !preference.is_eq() { return preference.is_gt(); }
        let exact = |p: &BeamPath| p.typos == 0 && p.completion == 0 && !p.jianpin && p.coverage >= 1.0;
        if exact(personal) != exact(existing) { return exact(personal); }
        // A fully resolved, equally strong explanation replaces an opaque
        // abbreviation. A later weaker alias never replaces a stronger one.
        let resolved = personal_readings::canonical(&personal.pinyin).is_some();
        let opaque = personal_readings::canonical(&existing.pinyin).is_none();
        (resolved && opaque) || personal.score >= existing.score
            || (fuzzy && personal.pinyin != existing.pinyin && self.path_pick_count_v6(personal) > 0)
    }
    fn snapshot_user_frequency_v6(&self, snapshot: &learning_store::Snapshot, word: &str, entry: &learning_store::UserWord) -> f64 {
        if snapshot.manual_words.contains(word) || personal_readings::count(&snapshot.reading_picks, word, &entry.pinyin) > 0 { return entry.frequency; }
        let Some(preferred) = self.base_lexicon.preferred_reading(word) else { return entry.frequency; };
        if reading_matches_v6(&entry.pinyin, &reading_of_keys_v6(&preferred.keys)) { return entry.frequency; }
        let Some(query) = reading_query_v6(&entry.pinyin) else { return entry.frequency; };
        // Keep the legacy user row and its legal candidate; only remove its
        // unsupported frequency amplification in the in-memory merged view.
        self.base_lexicon.lookup(&query).into_iter().filter(|e| e.word == word).map(|e| e.freq).reduce(f64::max).unwrap_or(entry.frequency)
    }
}
