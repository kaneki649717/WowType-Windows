#!/usr/bin/env bash
# Only the first-input/scope changes, for fast SDK preflight. This is NOT a
# complete release preparation: privacy and native acceptance gates are separate.
set -euo pipefail
cd "$(dirname "$0")/.."
[[ "$GITHUB_REF" == 'refs/heads/fix/windows-tsf-root-cause-v5' ]]
[[ "$(git rev-parse HEAD)" == "$GITHUB_SHA" ]]
test -z "$(git status --porcelain --untracked-files=no)"
for patch in docs/patches/wowtype-0714-tsf-focus-reentry.patch docs/patches/wowtype-0714-search-candidate-layout.patch; do
  git apply --index --whitespace=error-all "$patch"
done
test "$(git hash-object windows/src/tsf/text_service.cpp)" = 17fba8da22e01a635d322fd6efaceb44e70a4c39
node scripts/apply-tsf-preview.mjs
node scripts/apply-personal-frequency.mjs
node scripts/apply-search-candidates.mjs
node scripts/apply-activation-search-v4.mjs
node scripts/apply-startup-routing-v5.mjs
node scripts/apply-input-scope-v5.mjs
node scripts/apply-startup-tests-v5.mjs
git diff --cached --check
