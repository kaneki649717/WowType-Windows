//! Confirmed picks attributed to one complete, segmented pinyin reading.
//! Legacy text-only picks deliberately remain a separate, unattributed map.

use std::collections::{BTreeMap, BTreeSet};

pub(crate) type Readings = BTreeMap<String, BTreeMap<String, u64>>;
pub(crate) const MAX_READINGS: usize = 80_000;
pub(crate) const MAX_WORD_READINGS: usize = 32;

/// Parse full syllables only: no abbreviation expansion or guessed segmentation.
/// `huar` and `hua r` share a key; `hua er`, `xi an`, and `xian` stay distinct.
pub(crate) fn canonical(pinyin: &str) -> Option<String> {
    if pinyin.len() > 512 { return None; }
    let keys = crate::lexicon::parse_pinyin_keys(pinyin).ok()?;
    let mut parts = Vec::with_capacity(keys.len() * 2);
    for key in keys {
        parts.push(*crate::syllable::SYLLABLES.get(usize::from(key.id))?);
        if key.erhua { parts.push("r"); }
    }
    (!parts.is_empty()).then(|| parts.join(" "))
}

pub(crate) fn total(readings: &Readings, word: &str) -> u64 {
    readings.get(word).map_or(0, |rows| rows.values().fold(0u64, |sum, n| sum.saturating_add(*n)))
}

/// Exact parsed reading identity, allowing equivalent full-pinyin spellings.
pub(crate) fn count(readings: &Readings, word: &str, pinyin: &str) -> u64 {
    let Some(pinyin) = canonical(pinyin) else { return 0; };
    readings.get(word).and_then(|rows| rows.get(&pinyin)).copied().unwrap_or(0)
}

pub(crate) fn add(readings: &mut Readings, word: &str, pinyin: &str) -> bool {
    if !crate::personal_picks::eligible(word) { return false; }
    let Some(pinyin) = canonical(pinyin) else { return false; };
    let before = readings.get(word).and_then(|rows| rows.get(&pinyin)).copied().unwrap_or(0);
    let Some(after) = before.checked_add(1) else { return false; };
    readings.entry(word.to_owned()).or_default().insert(pinyin, after);
    true
}

pub(crate) fn subtract(readings: &mut Readings, word: &str, pinyin: &str) -> bool {
    let Some(pinyin) = canonical(pinyin) else { return false; };
    let Some(rows) = readings.get_mut(word) else { return false; };
    let Some(count) = rows.get_mut(&pinyin) else { return false; };
    if *count == 0 { return false; }
    if *count > 1 { *count -= 1; } else { rows.remove(&pinyin); }
    if rows.is_empty() { readings.remove(word); }
    true
}

/// Deterministic bounded retention. Removed attribution is discarded, never
/// transferred into legacy counts. The caller must discard its undo receipts.
pub(crate) fn prune(readings: &mut Readings) -> BTreeSet<(String, String)> {
    let mut removed = BTreeSet::new();
    for (word, rows) in readings.iter_mut() {
        let excess = rows.len().saturating_sub(MAX_WORD_READINGS);
        if excess == 0 { continue; }
        let mut weakest: Vec<_> = rows.iter().map(|(p, n)| (*n, p.clone())).collect();
        weakest.sort_unstable();
        for (_, pinyin) in weakest.into_iter().take(excess) {
            rows.remove(&pinyin);
            removed.insert((word.clone(), pinyin));
        }
    }
    let size: usize = readings.values().map(BTreeMap::len).sum();
    let excess = size.saturating_sub(MAX_READINGS);
    if excess > 0 {
        let mut weakest: Vec<_> = readings.iter().flat_map(|(word, rows)| {
            rows.iter().map(move |(pinyin, n)| (*n, word.clone(), pinyin.clone()))
        }).collect();
        weakest.sort_unstable();
        for (_, word, pinyin) in weakest.into_iter().take(excess) {
            if let Some(rows) = readings.get_mut(&word) { rows.remove(&pinyin); }
            removed.insert((word, pinyin));
        }
    }
    readings.retain(|_, rows| !rows.is_empty());
    removed
}
