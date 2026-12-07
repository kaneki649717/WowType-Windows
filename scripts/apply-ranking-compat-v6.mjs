// Ranking-only follow-up. Cloud runners: prepare-final-v5.sh, then this file.
// Never edit raw lib.rs directly: exact-context staged anchors are mandatory.
import { edit } from './preview-edit.mjs';
const mode = process.argv[2] ?? '--combined';
if (!['--tests-only', '--fixes-only', '--combined'].includes(mode)) throw new Error('Expected --tests-only, --fixes-only, or --combined');
if (mode !== '--fixes-only') {
  edit('core/src/lib.rs', s => {
    s.replace('pub mod autospace;\n', '#[cfg(test)]\n#[path = "ranking_compat_v6_tests.rs"]\nmod ranking_compat_v6_tests;\n\npub mod autospace;\n');
  });
}
