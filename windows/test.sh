#!/usr/bin/env bash
# Windows 外壳里不依赖 windows.h 的业务与契约测试，可在 Linux 上真实执行。
#
#   windows/test.sh [lexicon.tsv]
#
# portable Composer harness 单独构建不带默认 voice/sync feature 的核心静态库；
# 这只是隔离业务逻辑的测试配置，正式 Windows 包保留核心的默认 feature。
# 同时执行设置规格、词库安装包、TSF Unicode/按键/队列与候选位置/动画契约。
set -euo pipefail
cd "$(dirname "$0")/.."

TARGET_DIR=${WOWTYPE_WINDOWS_TARGET_DIR:-target/windows-novoice}
OUT=$TARGET_DIR/harness
mkdir -p "$OUT"

cargo build --release --locked -q -p wowtype-core --no-default-features --target-dir "$TARGET_DIR"
LIB=$TARGET_DIR/release/libwowtype_core.a
CXX=${CXX:-c++}
FLAGS=(-std=c++17 -O1 -Wall -Wextra -Icore/include -Iwindows/src/common)

"$CXX" "${FLAGS[@]}" windows/src/common/*.cpp windows/tests/composer_test.cpp "$LIB" -lpthread -ldl -lm \
  -o "$OUT/wowtype-windows-harness"
"$CXX" "${FLAGS[@]}" windows/src/common/config.cpp windows/src/common/keys.cpp windows/src/common/look.cpp \
  windows/src/common/translate_engine.cpp windows/tests/config_dump.cpp \
  -o "$OUT/wowtype-windows-config-dump"
"$CXX" "${FLAGS[@]}" windows/tests/tsf_contract_test.cpp \
  -o "$OUT/wowtype-windows-tsf-contract-test"
"$CXX" "${FLAGS[@]}" windows/src/common/app_update.cpp windows/tests/lexicon_pack_test.cpp \
  -o "$OUT/wowtype-windows-lexicon-pack-test"

# 设置窗口下载的语音包（地址、大小、MD5）和核心的 voice/src/wtlocal/pack.rs 一样
for c in URL SIZE MD5; do
  rust=$(sed -n "s/^pub const $c: [^=]*= \(.*\);/\1/p" voice/src/wtlocal/pack.rs | tr -d '"')
  if [[ $c == SIZE ]]; then rust=${rust//_/}; fi
  [[ -n "$rust" ]] || { echo "FAIL 无法读取 voice/src/wtlocal/pack.rs 的 $c" >&2; exit 1; }
  grep -q -- "$rust" <(tr -d "'" < windows/src/settings/settings_app.cpp) \
    || { echo "FAIL 语音包的 $c 和 voice/src/wtlocal/pack.rs 对不上（${rust}）"; exit 1; }
done

# 本地翻译模型、llama.cpp 构建号和 Linux 设置界面的一样
for c in LOCAL_MODEL_SHA256 LLAMA_BUILD; do
  py=$(grep -A1 "^$c = " settings/wowtype-config | grep -o '"[0-9a-fb]\{6,\}"' | head -1 | tr -d '"')
  [[ -n "$py" ]] || { echo "FAIL 无法读取 settings/wowtype-config 的 $c" >&2; exit 1; }
  grep -q -- "$py" windows/src/settings/settings_app.cpp \
    || { echo "FAIL 设置窗口的 $c 和 settings/wowtype-config 对不上（${py}）"; exit 1; }
done

"$OUT/wowtype-windows-harness" "$@"
python3 scripts/test-config-contract.py --windows "$OUT/wowtype-windows-config-dump"
"$OUT/wowtype-windows-tsf-contract-test"
"$OUT/wowtype-windows-lexicon-pack-test" spec/lexicon-pack.json
