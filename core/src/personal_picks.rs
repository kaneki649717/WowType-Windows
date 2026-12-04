//! Durable cumulative preference for words already confirmed in the input method.

use std::collections::BTreeMap;

pub(crate) type Picks = BTreeMap<String, u64>;
pub(crate) const MAX_PICKS: usize = 20_000;

pub(crate) fn eligible(word: &str) -> bool {
    !word.is_empty() && word.len() <= 64 && word.chars().count() <= 16 && word.chars().all(|c| {
        matches!(c as u32, 0x3007 | 0x3400..=0x4dbf | 0x4e00..=0x9fff |
            0xf900..=0xfaff | 0x20000..=0x323af)
    })
}

pub(crate) fn add(picks: &mut Picks, word: &str) -> bool {
    let count = picks.entry(word.to_owned()).or_default();
    let Some(next) = count.checked_add(1) else { return false; };
    *count = next;
    true
}

pub(crate) fn subtract(picks: &mut Picks, word: &str) -> bool {
    let Some(count) = picks.get_mut(word) else { return false; };
    if *count > 1 { *count -= 1; } else { picks.remove(word); }
    true
}

pub(crate) fn prune(picks: &mut Picks) {
    let excess = picks.len().saturating_sub(MAX_PICKS);
    if excess == 0 { return; }
    let mut weakest: Vec<_> = picks.iter().map(|(word, count)| (*count, word.clone())).collect();
    weakest.sort_unstable();
    for (_, word) in weakest.into_iter().take(excess) { picks.remove(&word); }
}
