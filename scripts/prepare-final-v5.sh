#!/usr/bin/env bash
# Canonical final v5 source assembly. Cloud runners only; no release/merge action.
set -euo pipefail
cd "$(dirname "$0")/.."
bash scripts/prepare-startup-scope-v5.sh
for materializer in \
  apply-input-privacy-v5.mjs \
  apply-candidate-retry-v5.mjs \
  apply-cold-composer-v5.mjs \
  apply-cold-host-v5.mjs \
  apply-install-cache-v5.mjs \
  apply-installer-runtime-v5.mjs \
  apply-ranking-ng-v5.mjs; do
  node --check "scripts/$materializer"
  node "scripts/$materializer"
done
git diff --cached --check
if grep -q 'TSF5 cold seq=' windows/src/tsf/text_service.cpp; then
  echo 'Refusing an investigation-instrumented product source' >&2
  exit 1
fi
mkdir -p build/final-evidence
git rev-parse HEAD > build/final-evidence/base-source-commit.txt
git diff --cached --binary > build/final-evidence/materialized-source.patch
sha256sum build/final-evidence/materialized-source.patch > build/final-evidence/materialized-source.sha256
git ls-files -z core/src core/include windows/src windows/install.ps1 scripts/*.mjs \
  | sort -z | xargs -0 sha256sum > build/final-evidence/source-files.sha256
printf '%s\n' 'FINAL_SOURCE_ASSEMBLED=1 BUILD_AND_RUNTIME_ACCEPTANCE_NOT_YET_RUN=1'
