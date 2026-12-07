// Real process evidence is added to both old and fixed behavior fixture builds.
import { edit } from './preview-edit.mjs';
const mode = process.argv[2] ?? '--combined';
if (!['--tests-only', '--fixes-only', '--combined'].includes(mode)) throw new Error('bad mode');
if (mode !== '--fixes-only') {
  edit('core/src/ranking_compat_v6_tests.rs', s => {
    s.replace('mod counters;\n', 'mod counters;\n#[path = "ranking_process_v6_tests.rs"]\nmod processes;\n');
  });
}
