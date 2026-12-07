// Canonical ranking-only follow-up. Call AFTER prepare-final-v5.sh.
// --tests-only compiles all behavior targets on the real installed-v2 source;
// --fixes-only then upgrades that identical fixture; default does both.
import { execFileSync } from 'node:child_process';
const mode = process.argv[2] ?? '--combined';
if (!['--tests-only', '--fixes-only', '--combined'].includes(mode)) throw new Error('bad mode');
for (const script of ['apply-ranking-compat-v6.mjs', 'apply-ranking-compat-v6-extra.mjs', 'apply-ranking-match-boundaries-v6.mjs', 'apply-ranking-bundled-evidence-v6.mjs', 'apply-ranking-process-evidence-v6.mjs', 'apply-ranking-format-assertions-v6.mjs', 'apply-ranking-manual-boundary-v6.mjs', 'apply-ranking-backup-evidence-v6.mjs']) {
  execFileSync(process.execPath, ['--check', `scripts/${script}`], { stdio: 'inherit' });
  execFileSync(process.execPath, [`scripts/${script}`, mode], { stdio: 'inherit' });
}
