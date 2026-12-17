#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
bash scripts/prepare-final-v5.sh
node --check scripts/prepare-ranking-compat-v6.mjs
node scripts/prepare-ranking-compat-v6.mjs
node --check scripts/apply-ranking-focused-tests-v6.mjs
node scripts/apply-ranking-focused-tests-v6.mjs
node scripts/apply-peer-history-promotion-v6.mjs --fallback-only
