#!/usr/bin/env bash
# Opt-in diagnostic build only. Standard v6 preparation remains untouched.
set -euo pipefail
export LC_ALL=C
cd "$(dirname "$0")/.."
bash scripts/prepare-final-v6.sh
# Diagnostic acceptance must use the same authority-gated peer fallback as the
# verified v6 peer workflow; otherwise Linux full-core tests use an older lineage.
node --check scripts/apply-peer-history-promotion-v6.mjs
node scripts/apply-peer-history-promotion-v6.mjs --fallback-only
# The legacy peer test fixture is keyed by process id and shared by peer tests.
# Serialize the diagnostic full-core suite to avoid concurrent fixture races.
if [[ -n "${GITHUB_ENV:-}" ]]; then
  printf '%s\n' 'RUST_TEST_THREADS=1' >> "$GITHUB_ENV"
  printf '%s\n' 'DIAGNOSTIC_CORE_TEST_THREADS=1'
fi
# Remove only synthetic peer fixtures under the runner temp root, matching the
# peer compatibility gate. Refuse symlinks and non-directory matches.
python - <<'PY'
import pathlib, shutil, tempfile
for path in pathlib.Path(tempfile.gettempdir()).glob('wowtype-peer-*'):
    if path.is_symlink() or not path.is_dir():
        raise SystemExit(f'refusing non-directory peer fixture: {path}')
    shutil.rmtree(path)
    print(f'PEER_FIXTURE_RESET={path}')
PY
# Capture the unmodified production functions BEFORE the diagnostic overlay.
node scripts/test-search-render-lifecycle-v7.mjs
node scripts/test-search-render-diagnostics-v7.mjs --baseline
mkdir -p build/search-render-diagnostic-v7 build/final-evidence
node --check scripts/apply-search-render-diagnostics-v7.mjs
node --input-type=module <<'BUILD_ID'
import { createHash } from 'node:crypto';
import { readFileSync, writeFileSync } from 'node:fs';
const digest = data => createHash('sha256').update(data).digest('hex');
const schema = readFileSync('windows/src/tsf/search_render_diagnostic_v7.h');
const materializer = readFileSync('scripts/apply-search-render-diagnostics-v7.mjs');
for (const data of [schema, materializer]) {
  if (data.includes(13) || data.at(-1) !== 10) throw new Error('Exact diagnostic sources must use LF');
}
const text = 'WowType search render diagnostic v7\n' +
  'base=cb534aaf2171b8e8139dea13dc09ac7c33fbeb16\n' +
  'schema_sha256=' + digest(schema) + '\n' +
  'materializer_sha256=' + digest(materializer) + '\n';
const buildId = digest(Buffer.from(text, 'utf8'));
writeFileSync('build/search-render-diagnostic-v7/build-id-input.txt', text);
writeFileSync('build/search-render-diagnostic-v7/build-id.txt', buildId + '\n');
writeFileSync('build/final-evidence/diagnostic-build-id.txt', buildId + '\n');
console.log('DIAGNOSTIC_BUILD_ID=' + buildId);
BUILD_ID
build_id=$(cat build/search-render-diagnostic-v7/build-id.txt)
[[ "$build_id" =~ ^[0-9a-f]{64}$ ]]
node scripts/apply-search-render-diagnostics-v7.mjs --build-id "$build_id"
node scripts/test-search-render-diagnostics-v7.mjs --instrumented
git diff --cached --check
# Same source evidence is regenerated AFTER diagnostic materialization.
git rev-parse HEAD > build/final-evidence/base-source-commit.txt
git diff --cached --binary > build/final-evidence/materialized-source.patch
sha256sum --binary build/final-evidence/materialized-source.patch > build/final-evidence/materialized-source.sha256
git ls-files -z core/src core/include core/tests windows/src windows/tests windows/CMakeLists.txt windows/install.ps1 windows/install_and_verify.ps1 scripts \
  | sort -z | xargs -0 sha256sum --binary > build/final-evidence/source-files.sha256
printf '%s\n' 'SEARCH_RENDER_DIAGNOSTIC_SOURCE_ASSEMBLED=1 NO_DISPLAY_REPAIR_CLAIM=1 NOT_INSTALLED_ON_USER_MACHINE=1'
