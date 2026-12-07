// Tests-only old executable includes the real v2 IPC worker. The v3-only
// failed-publication harness is registered after fixes (it needs a test gate).
import { edit } from './preview-edit.mjs';
const mode = process.argv[2] ?? '--combined';
if (!['--tests-only', '--fixes-only', '--combined'].includes(mode)) throw new Error('bad mode');
if (mode !== '--fixes-only') {
  edit('core/src/ranking_compat_v6_tests.rs', s => {
    s.replace('mod migration;\n', 'mod migration;\n#[path = "ranking_old_backup_worker_v6_tests.rs"]\nmod old_backup;\n');
  });
}
if (mode !== '--tests-only') {
  edit('core/src/ranking_compat_v6_tests.rs', s => {
    s.replace('mod old_backup;\n', 'mod old_backup;\n#[path = "ranking_backup_window_v6_tests.rs"]\nmod backup_window;\n');
  });
}
