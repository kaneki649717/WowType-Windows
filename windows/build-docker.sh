#!/usr/bin/env bash
set -euo pipefail

# Run inside the pinned WowType development image with /workspace mounted.
# Linux tests execute native binaries; Windows outputs are inspected, not run.
ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
cd "$ROOT"
: "${RUSTUP_HOME:=/opt/wowtype/rustup}"
: "${CARGO_HOME:=/opt/wowtype/cargo}"
: "${CARGO_BUILD_JOBS:=2}"
export RUSTUP_HOME CARGO_HOME CARGO_BUILD_JOBS
export RUSTUP_TOOLCHAIN=1.100.1
export PATH=/opt/wowtype/cargo/bin:/usr/lib/llvm-19/bin:/opt/wowtype/node-v24.22.3-linux-x64/bin:$PATH
export CARGO_TARGET_DIR="$ROOT/target"
unset RUSTFLAGS CARGO_ENCODED_RUSTFLAGS CARGO_BUILD_TARGET
export XWIN_CACHE_DIR=/opt/wowtype/xwin-cache
export XWIN_ARCH=x86_64 XWIN_VARIANT=desktop XWIN_VERSION=17
export XWIN_CRT_VERSION=14.44.17.14 XWIN_SDK_VERSION=10.0.26100
export XWIN_CROSS_COMPILER=clang-cl
VERSION=0.7.14
[[ "$(sed -n 's/^version = "\(.*\)"/\1/p' core/Cargo.toml | head -1)" == "$VERSION" ]] \
  || { echo "This delivery requires core version $VERSION" >&2; exit 2; }
export WOWTYPE_VERSION=$VERSION WOWTYPE_WINDOWS_ARCH=x64
DATA="$ROOT/dist/data"
OUT=/workspace/dist/windows
LOG=/workspace/build-logs
for f in lexicon.tsv english.txt wubi86.tsv words.lm nnlm.bin; do
  [[ -s "$DATA/$f" && ! -L "$DATA/$f" ]] || { echo "Required data missing/linked: $DATA/$f" >&2; exit 2; }
done
[[ -s core/data/s2t.tsv ]] || { echo 'Required conversion table missing' >&2; exit 2; }
for command in cargo c++ python3 cmake ninja zip unzip makensis; do
  command -v "$command" >/dev/null || { echo "Required build command missing: $command" >&2; exit 2; }
done
mkdir -p "$LOG"
{
  rustc --version --verbose
  cargo --version
  cargo xwin --version
  c++ --version
  cmake --version
  ninja --version
} 2>&1 | tee "$LOG/repro-toolchain.log"
WOWTYPE_WUBI="$DATA/wubi86.tsv" cargo test --workspace --all-features --locked -- --nocapture 2>&1 | tee "$LOG/repro-linux-tests.log"
cargo build --release --locked --all-features -p wowtype-core --bins 2>&1 | tee "$LOG/repro-linux-cli-build.log"
"$CARGO_TARGET_DIR/release/wowtype-check" --lexicon "$DATA/lexicon.tsv" --lm "$DATA/words.lm" --s2t "$ROOT/core/data/s2t.tsv" 2>&1 | tee "$LOG/repro-linux-cli-check.log"
"$CARGO_TARGET_DIR/release/wowtype-show" --data "$DATA" --show 3 nihao 2>&1 | tee "$LOG/repro-linux-cli-show.log"
WOWTYPE_WINDOWS_TARGET_DIR="$ROOT/target/windows-portable" bash windows/test.sh "$DATA/lexicon.tsv" 2>&1 | tee "$LOG/repro-windows-portable.log"
RUSTFLAGS='-C target-feature=+crt-static' cargo xwin build --release --locked --all-features --target x86_64-pc-windows-msvc --target-dir target/windows -p wowtype-core 2>&1 | tee "$LOG/repro-windows-rust.log"
SDK=/opt/wowtype/xwin-cache/xwin
RC_INCLUDES="$SDK/crt/include;$SDK/sdk/include/ucrt;$SDK/sdk/include/um;$SDK/sdk/include/shared;$SDK/sdk/include/winrt"
cmake --fresh -S windows -B build/windows-msvc -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=/opt/wowtype/xwin-cache/cmake/clang-cl/x86_64-pc-windows-msvc-toolchain.cmake \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded \
  -DCMAKE_CXX_COMPILER=/opt/wowtype/xwin-cache/clang-cl -DCMAKE_AR=/usr/lib/llvm-19/bin/llvm-lib \
  -DCMAKE_LINKER=/usr/lib/llvm-19/bin/lld-link -DCMAKE_RC_COMPILER=/usr/lib/llvm-19/bin/llvm-rc \
  -DCMAKE_RC_COMPILER_ARG1:STRING= -DCMAKE_MT=/usr/lib/llvm-19/bin/llvm-mt \
  "-DCMAKE_RC_STANDARD_INCLUDE_DIRECTORIES:STRING=$RC_INCLUDES" \
  -DWOWTYPE_CORE_LIB="$ROOT/target/windows/x86_64-pc-windows-msvc/release/wowtype_core.lib" \
  -DWOWTYPE_WINDOWS_TESTS=ON 2>&1 | tee "$LOG/repro-cmake-config.log"
cmake --build build/windows-msvc --parallel "$CARGO_BUILD_JOBS" 2>&1 | tee "$LOG/repro-cmake-build.log"
python3 windows/verify_pe.py build/windows-msvc/*.dll build/windows-msvc/*.exe target/windows/x86_64-pc-windows-msvc/release/*.dll target/windows/x86_64-pc-windows-msvc/release/*.exe 2>&1 | tee "$LOG/repro-pe-gate.log"
WOWTYPE_WINDOWS_TOOLS_DIR="$ROOT/target/windows/x86_64-pc-windows-msvc/release" bash windows/package.sh "$DATA" build/windows-msvc/wowtype.dll "$OUT"
bash windows/installer/build-installer.sh "$OUT/WowType-$VERSION-windows-x64" "$OUT"
