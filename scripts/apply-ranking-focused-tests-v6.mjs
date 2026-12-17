// Apply after the existing ranking compatibility materializer has registered
// ranking_compat_v6_tests. Only adds a separate test module: no product changes.
import { edit } from './preview-edit.mjs';
const mode = process.argv[2] ?? '--combined';
if (!['--tests-only', '--fixes-only', '--combined'].includes(mode)) throw new Error('Expected --tests-only, --fixes-only, or --combined');
if (mode !== '--fixes-only') {
  edit('core/src/lib.rs', s => {
    s.replace('mod ranking_compat_v6_tests;\n', 'mod ranking_compat_v6_tests;\n#[cfg(test)]\n#[path = "ranking_focused_v6_tests.rs"]\nmod ranking_focused_v6_tests;\n');
  });
}
