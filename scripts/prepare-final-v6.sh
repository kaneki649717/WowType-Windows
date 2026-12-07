#!/usr/bin/env bash
# Complete verified-v5 foundation plus reading-scoped v6. Cloud runners only.
# Keep v5 unchanged: it is the installed-v2 baseline used by red/green tests.
set -euo pipefail
export LC_ALL=C
cd "$(dirname "$0")/.."
bash scripts/prepare-final-v5.sh
node --check scripts/prepare-ranking-compat-v6.mjs
node scripts/prepare-ranking-compat-v6.mjs
git diff --cached --check
grep -q 'mod personal_readings;' core/src/lib.rs
if grep -q 'TSF5 cold seq=' windows/src/tsf/text_service.cpp; then
  echo 'Refusing investigation instrumentation in final product' >&2
  exit 1
fi
mkdir -p build/final-evidence
git rev-parse HEAD > build/final-evidence/base-source-commit.txt
git diff --cached --binary > build/final-evidence/materialized-source.patch
# Binary mode fixes both the bytes and manifest marker across GNU/MSYS runners.
sha256sum --binary build/final-evidence/materialized-source.patch > build/final-evidence/materialized-source.sha256
git ls-files -z core/src core/include core/tests windows/src windows/tests windows/install.ps1 windows/install_and_verify.ps1 scripts \
  | sort -z | xargs -0 sha256sum --binary > build/final-evidence/source-files.sha256
printf '%s\n' 'FINAL_V6_SOURCE_ASSEMBLED=1 PACKAGE_AND_NATIVE_ACCEPTANCE_NOT_YET_RUN=1'
