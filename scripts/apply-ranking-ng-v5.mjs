// Run only after the complete startup/privacy/cold-host/install materialization.
import { edit } from './preview-edit.mjs';
const mode = process.argv[2] ?? '--combined';
if (!['--tests-only', '--fixes-only', '--combined'].includes(mode)) throw new Error('Expected --tests-only, --fixes-only, or --combined');
if (mode !== '--fixes-only') {
  edit('core/src/lib.rs', s => {
    s.replace('pub mod autospace;\n', '#[cfg(test)]\n#[path = "ranking_ng_v5_tests.rs"]\nmod ranking_ng_v5_tests;\n\npub mod autospace;\n');
  });
}
if (mode !== '--tests-only') throw new Error('Ranking fixes are not implemented yet; tests-only is intentionally red');
