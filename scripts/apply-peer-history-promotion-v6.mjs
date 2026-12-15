// Apply only after the complete v6 reading-compatibility materialization.
// Restores legacy TSV candidate heat for promotion only; dedupe remains ledger-only.
import { readFileSync } from 'node:fs';
import { edit } from './preview-edit.mjs';

const mode = process.argv[2];
if (!['--base-check', '--fallback-only'].includes(mode)) {
  throw new Error('Expected --base-check or --fallback-only');
}
const helperPath = 'core/src/ranking_reading_helpers_v6.rs';
const helperAnchor = '    fn path_pick_count_v6(&self, path: &BeamPath) -> u64 {';
const promotionAnchor = `        let count = |c: &Candidate| self.candidate_pick_count_v6(c);
        if candidates.iter().any(|c| count(c) > 0) {
            candidates.sort_by_cached_key(|c| std::cmp::Reverse(count(c)));
            make_scores_monotonic(candidates);
        }`;
const occurrences = (text, needle) => text.split(needle).length - 1;

if (mode === '--base-check') {
  const helper = readFileSync(helperPath, 'utf8');
  const lib = readFileSync('core/src/lib.rs', 'utf8');
  if (helper.includes('candidate_promotion_evidence_v6')) throw new Error('Promotion fallback already present in base');
  if (occurrences(helper, helperAnchor) !== 1) throw new Error('Expected one untouched v6 helper anchor');
  if (occurrences(lib, promotionAnchor) !== 1) throw new Error('Expected one untouched v6 promotion closure');
  console.log('PEER_HISTORY_BASE_ONLY=1; fallback absent; promotion anchor unique');
} else {
  edit(helperPath, s => {
    s.replace(helperAnchor, `    fn candidate_promotion_evidence_v6(&self, candidate: &Candidate) -> f64 {
        if !compatible_pick_candidate(candidate) { return 0.0; }
        if !self.learning.enabled() {
            let heat = candidate.features.history_use_count;
            if heat.is_finite() { f64::from(heat.max(0.0)) } else { 0.0 }
        } else {
            self.personal_reading_count_v6(&self.lexicon_form(&candidate.text), &candidate.pinyin) as f64
        }
    }

${helperAnchor}`);
  });
  edit('core/src/lib.rs', s => {
    s.replace(promotionAnchor, `        let evidence = |c: &Candidate| self.candidate_promotion_evidence_v6(c);
        if candidates.iter().any(|c| evidence(c) > 0.0) {
            candidates.sort_by(|a, b| evidence(b).total_cmp(&evidence(a)));
            make_scores_monotonic(candidates);
        }`);
  });
  console.log('PEER_HISTORY_FALLBACK_ONLY=1; promotion-only legacy heat; store-enabled path remains reading-ledger-only');
}
