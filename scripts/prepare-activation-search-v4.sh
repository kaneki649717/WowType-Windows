#!/usr/bin/env bash
# Materialize the exact same source on Ubuntu and Windows hosted runners.
set -euo pipefail
cd "$(dirname "$0")/.."
[[ "$GITHUB_REF" == 'refs/heads/fix/windows-tsf-activation-search-v4' ]]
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
git diff --cached --check
git diff --cached --stat
printf 'Prepared commit: %s\n' "$GITHUB_SHA"
git diff --cached --binary | sha256sum
