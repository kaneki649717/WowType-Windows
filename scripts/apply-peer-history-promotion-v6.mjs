// Apply only after complete v6 reading materialization.
// Legacy history is promotion-only; shared reading-ledger and dedupe counts stay unchanged.
import { readFileSync } from 'node:fs';
import { edit } from './preview-edit.mjs';

const mode = process.argv[2];
if (!['--base-check', '--fallback-only'].includes(mode)) throw new Error('Expected --base-check or --fallback-only');
const helperPath = 'core/src/ranking_reading_helpers_v6.rs';
const helperAnchor = '    fn path_pick_count_v6(&self, path: &BeamPath) -> u64 {';
const promotionAnchor = `        let count = |c: &Candidate| self.candidate_pick_count_v6(c);
        if candidates.iter().any(|c| count(c) > 0) {
            candidates.sort_by_cached_key(|c| std::cmp::Reverse(count(c)));
            make_scores_monotonic(candidates);
        }`;
const engineFieldAnchor = '    history: RwLock<HashMap<String, HistoryEntry>>,\n';
const engineCtorAnchor = '            history: RwLock::new(HashMap::new()),\n';
const loaderDropAnchor = '        drop((history, pairs, new_words, forgotten, english));\n';
const occurrences = (text, needle) => text.split(needle).length - 1;

if (mode === '--base-check') {
  const helper = readFileSync(helperPath, 'utf8');
  const lib = readFileSync('core/src/lib.rs', 'utf8');
  if (helper.includes('legacy_promotion_pick_count_v6')) throw new Error('Legacy promotion fallback already present');
  if (lib.includes('legacy_history_loaded')) throw new Error('Legacy authority flag already present');
  if (occurrences(helper, helperAnchor) !== 1) throw new Error('Expected one v6 helper anchor');
  if (occurrences(lib, promotionAnchor) !== 1) throw new Error('Expected one v6 promotion anchor');
  if (occurrences(lib, loaderDropAnchor) !== 1) throw new Error('Expected one history loader drop anchor');
  console.log('PEER_HISTORY_BASE_ONLY=1; legacy authority and promotion fallback absent');
} else {
  edit(helperPath, s => {
    s.replace(helperAnchor, `    fn legacy_promotion_pick_count_v6(&self, candidate: &Candidate) -> f64 {
        if !compatible_pick_candidate(candidate) { return 0.0; }
        let legacy_loaded = self.legacy_history_loaded.read().is_ok_and(|loaded| *loaded);
        if legacy_loaded && !self.learning.enabled() {
            let heat = candidate.features.history_use_count;
            if heat.is_finite() && f64::from(heat) >= learn::MIN_PICK_HEAT {
                return f64::from(heat.max(0.0));
            }
            return 0.0;
        }
        self.candidate_pick_count_v6(candidate) as f64
    }

${helperAnchor}`);
  });
  edit('core/src/lib.rs', s => {
    s.replace(engineFieldAnchor, `${engineFieldAnchor}    legacy_history_loaded: RwLock<bool>,\n`);
    s.replace(engineCtorAnchor, `${engineCtorAnchor}            legacy_history_loaded: RwLock::new(false),\n`);
    s.replace(loaderDropAnchor, `${loaderDropAnchor}        if let Ok(mut loaded) = self.legacy_history_loaded.write() { *loaded = true; }\n`);
    s.replace(promotionAnchor, `        let count = |c: &Candidate| self.legacy_promotion_pick_count_v6(c);
        if candidates.iter().any(|c| count(c) > 0.0) {
            candidates.sort_by(|a, b| count(b).total_cmp(&count(a)));
            make_scores_monotonic(candidates);
        }`);
    s.replace('        let learned = top(&a);', `        println!("AUTH_DEBUG loaded={:?} history_事={:?} candidates={:?}", self.legacy_history_loaded.read().map(|v| *v), self.history.read().ok().and_then(|h| h.get("事").copied()), a.input("shi").iter().map(|c| (c.text.clone(), c.features.history_use_count, c.features.coverage_score)).collect::<Vec<_>>());
        let learned = top(&a);`);
  });
  console.log('PEER_HISTORY_FALLBACK_ONLY=1; authority-gated promotion with debug telemetry');
}
