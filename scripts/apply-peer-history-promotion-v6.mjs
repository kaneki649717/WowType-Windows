name: WowType v6 legacy peer-history compatibility
'on':
  workflow_dispatch:
  push:
    branches: [fix/windows-tsf-root-cause-v5]
    paths:
      - scripts/apply-peer-history-promotion-v6.mjs
      - .github/workflows/wowtype-v6-peer-history-compat.yml
permissions:
  contents: read
concurrency:
  group: wowtype-v6-peer-history-compat
  cancel-in-progress: false
jobs:
  peer-compatibility:
    name: Peer-history compatibility (${{ matrix.os }})
    strategy:
      fail-fast: false
      matrix:
        os: [ubuntu-24.04, windows-2025]
    runs-on: ${{ matrix.os }}
    timeout-minutes: 90
    env:
      RUSTUP_TOOLCHAIN: 1.100.1
      CARGO_BUILD_JOBS: 2
    steps:
      - name: Keep exact-stage source LF on Windows
        if: runner.os == 'Windows'
        shell: bash
        run: git config --global core.autocrlf false
      - uses: actions/checkout@de0fac2e4500dabe0009e67214ff5f5447ce83dd
        with:
          persist-credentials: false
      - name: Assemble complete v6 base
        shell: bash
        run: |
          set -euo pipefail
          mkdir -p build/peer-history-evidence
          printf '%s\n' "$GITHUB_SHA" | tee build/peer-history-evidence/source-sha.txt
          printf 'XDG_DATA_HOME=%s\nXDG_CACHE_HOME=%s\nWOWTYPE_DATA_DIR=%s\n' "$RUNNER_TEMP/peer-history-data" "$RUNNER_TEMP/peer-history-cache" "$RUNNER_TEMP/peer-history-data" >> "$GITHUB_ENV"
          unset WOWTYPE_USER_DICT WOWTYPE_LEXICON WOWTYPE_LM WOWTYPE_ARPA WOWTYPE_S2T WOWTYPE_V6_LEGACY_STORE
          bash scripts/prepare-final-v6.sh
          node --check scripts/apply-peer-history-promotion-v6.mjs
          node scripts/apply-peer-history-promotion-v6.mjs --base-check
          grep -Fq 'assert_ne!(learned, first);' core/src/lib.rs
          grep -Fq 'assert_eq!(top(&b), learned);' core/src/lib.rs
          git diff --cached --check
          git hash-object core/src/lib.rs core/src/ranking_reading_helpers_v6.rs | tee build/peer-history-evidence/base-source-hashes.txt
      - name: Install pinned native Rust toolchain
        shell: bash
        run: rustup toolchain install 1.100.1 --profile minimal
      - uses: Swatinem/rust-cache@v2
      - name: Compile unchanged peer test
        shell: bash
        run: cargo test --locked -p wowtype-core --no-default-features --lib --no-run peer_learning::another_engine_learning_merged_from_disk_ranks_first 2>&1 | tee build/peer-history-evidence/compile-peer.log
      - name: Reset owned peer fixtures
        shell: bash
        run: |
          set -euo pipefail
          python - <<'PY'
          import pathlib, shutil, tempfile
          for p in pathlib.Path(tempfile.gettempdir()).glob('wowtype-peer-*'):
              if p.is_symlink() or not p.is_dir(): raise SystemExit(f'refusing non-directory peer fixture: {p}')
              shutil.rmtree(p)
              print(f'PEER_FIXTURE_RESET={p}')
          PY
      - name: Reproduce full-suite base behavior
        shell: bash
        run: |
          set -euo pipefail
          log=build/peer-history-evidence/full-before.log
          set +e
          cargo test --locked -p wowtype-core --no-default-features --lib -- --nocapture 2>&1 | tee "$log"
          status=${PIPESTATUS[0]}
          set -e
          python - "$status" "$log" <<'PY'
          import os, pathlib, re, sys
          status=int(sys.argv[1]); log=pathlib.Path(sys.argv[2]).read_text(encoding='utf-8', errors='replace').replace('\\','/')
          source=pathlib.Path('core/src/lib.rs').read_text(encoding='utf-8')
          target='peer_learning::another_engine_learning_merged_from_disk_ranks_first'
          lines=[i for i,line in enumerate(source.splitlines(),1) if line.strip()=='assert_ne!(learned, first);']
          assert len(lines)==1, lines
          failures=re.findall(r'^test (.+?) \.\.\. FAILED$', log, re.M)
          if status==101:
              required=[target+' ... FAILED','assertion `left != right` failed','left: "是"','right: "是"',f'core/src/lib.rs:{lines[0]}:']
              missing=[x for x in required if x not in log]
              assert failures==[target] and not missing, f'unexpected base red: {failures} {missing}'
              print('PEER_HISTORY_BASE_RED=PASS')
          elif status==0:
              assert not failures, failures
              print('PEER_HISTORY_BASE_NO_RED=PASS')
          else:
              raise SystemExit(f'unexpected base status={status}')
          PY
      - name: Apply authority-gated promotion fallback
        shell: bash
        run: |
          set -euo pipefail
          node scripts/apply-peer-history-promotion-v6.mjs --fallback-only
          git diff --cached --check
          git hash-object core/src/lib.rs core/src/ranking_reading_helpers_v6.rs | tee build/peer-history-evidence/fallback-source-hashes.txt
      - name: Reset owned peer fixtures before green
        shell: bash
        run: |
          set -euo pipefail
          python - <<'PY'
          import pathlib, shutil, tempfile
          for p in pathlib.Path(tempfile.gettempdir()).glob('wowtype-peer-*'):
              if p.is_symlink() or not p.is_dir(): raise SystemExit(f'refusing non-directory peer fixture: {p}')
              shutil.rmtree(p)
              print(f'PEER_FIXTURE_RESET={p}')
          PY
      - name: Verify unchanged peer test and B TSV reload
        shell: bash
        run: |
          set -euo pipefail
          cargo test --locked -p wowtype-core --no-default-features --lib peer_learning::another_engine_learning_merged_from_disk_ranks_first -- --exact --nocapture --test-threads=1 2>&1 | tee build/peer-history-evidence/peer-after.log
          grep -Fq 'peer_learning::another_engine_learning_merged_from_disk_ranks_first ... ok' build/peer-history-evidence/peer-after.log
          grep -Fq 'test result: ok. 1 passed; 0 failed; 0 ignored' build/peer-history-evidence/peer-after.log
          grep -Fq 'assert_eq!(top(&b), learned);' core/src/lib.rs
          echo 'PEER_HISTORY_SAME_ASSERTIONS_GREEN_AND_B_TSV_RELOAD=PASS'
      - name: Preserve full core and release builds
        shell: bash
        run: |
          set -euo pipefail
          unset WOWTYPE_USER_DICT WOWTYPE_LEXICON WOWTYPE_LM WOWTYPE_ARPA WOWTYPE_S2T WOWTYPE_V6_LEGACY_STORE
          cargo test --locked -p wowtype-core --no-default-features --lib -- --nocapture 2>&1 | tee build/peer-history-evidence/full-native-core.log
          cargo build --locked -p wowtype-core --no-default-features 2>&1 | tee build/peer-history-evidence/native-build.log
          cargo build --locked --release -p wowtype-core --no-default-features 2>&1 | tee build/peer-history-evidence/native-release-build.log
      - name: Preserve Composer C ABI contract
        if: runner.os == 'Linux'
        shell: bash
        run: |
          set -euo pipefail
          c++ -std=c++17 -O0 -Wall -Wextra -Icore/include -Iwindows/src/common windows/src/common/*.cpp windows/tests/personal_rank_cabi_test.cpp target/debug/libwowtype_core.a -lpthread -ldl -lm -o build/personal-rank-v6
          build/personal-rank-v6 2>&1 | tee build/peer-history-evidence/composer-cabi.log
      - uses: actions/upload-artifact@b7c566a772e6b6bfb58ed0dc250532a479d7789f
        if: always()
        with:
          name: peer-history-evidence-${{ matrix.os }}
          path: build/peer-history-evidence/
          if-no-files-found: warn
          retention-days: 7
