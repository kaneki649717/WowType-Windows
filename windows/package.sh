#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
DATA=$(realpath "${1:?Usage: windows/package.sh DATA wowtype.dll [OUT]}")
DLL=$(realpath "${2:?Usage: windows/package.sh DATA wowtype.dll [OUT]}")
SETTINGS=$(dirname "$DLL")/wowtype-settings.exe
OUT=$(realpath -m "${3:-dist/windows}")
VERSION=${WOWTYPE_VERSION:-$(sed -n 's/^version = "\(.*\)"/\1/p' core/Cargo.toml | head -1)}
ARCH=${WOWTYPE_WINDOWS_ARCH:-x64}
[[ "$VERSION" =~ ^[0-9]+\.[0-9]+\.[0-9]+([.-][A-Za-z0-9.-]+)?$ ]] || { echo 'Invalid package version' >&2; exit 1; }
[[ "$ARCH" == x64 || "$ARCH" == arm64 ]] || { echo 'Unsupported Windows architecture' >&2; exit 1; }
[[ "$OUT" != / && "$OUT" != /workspace && "$OUT" != "$PWD" ]] || { echo 'Unsafe output directory' >&2; exit 1; }
for f in "$DLL" "$SETTINGS" windows/install.ps1 windows/install_and_verify.ps1 windows/uninstall.ps1 core/data/s2t.tsv core/data/OPENCC-LICENSE; do
  [[ -s "$f" && ! -L "$f" ]] || { echo "Required package file missing/linked: $f" >&2; exit 1; }
done
for f in lexicon.tsv english.txt wubi86.tsv LICENSE SOURCE.txt VERSION DATA-MANIFEST WUBI-LICENSE WUBI-AUTHORS WUBI-SOURCE.txt; do
  [[ -s "$DATA/$f" && ! -L "$DATA/$f" ]] || { echo "Required data/license missing/linked: $f" >&2; exit 1; }
done
for command in zip unzip; do
  command -v "$command" >/dev/null || { echo "Required packaging command missing: $command" >&2; exit 1; }
done
mkdir -p "$OUT"
name=WowType-$VERSION-windows-$ARCH
target="$OUT/$name"
stage=$(mktemp -d "$OUT/.$name.stage.XXXXXXXX")
pkg="$stage/$name"
cleanup() {
  if [[ -d "$stage" && ! -L "$stage" && "$(realpath -m -- "$stage")" == "$stage" && "$stage" == "$OUT/.$name.stage."* ]]; then
    rm -rf --one-file-system -- "$stage"
  fi
}
trap cleanup EXIT
mkdir -p "$pkg/data"
cp "$DLL" "$pkg/wowtype.dll"
cp "$SETTINGS" "$pkg/wowtype-settings.exe"
cp windows/install.ps1 windows/install_and_verify.ps1 windows/uninstall.ps1 "$pkg/"
cp "$DATA/lexicon.tsv" "$DATA/english.txt" "$DATA/wubi86.tsv" "$pkg/data/"
for f in words.lm nnlm.bin; do
  if [[ -f "$DATA/$f" && ! -L "$DATA/$f" ]]; then cp "$DATA/$f" "$pkg/data/"; fi
done
cp core/data/s2t.tsv core/data/OPENCC-LICENSE "$pkg/data/"
for f in LICENSE SOURCE.txt VERSION; do cp "$DATA/$f" "$pkg/data/DATA-$f"; done
cp "$DATA/DATA-MANIFEST" "$pkg/data/"
for f in LICENSE AUTHORS SOURCE.txt; do cp "$DATA/WUBI-$f" "$pkg/data/DATA-WUBI-$f"; done
if [[ -n "${WOWTYPE_WINDOWS_TOOLS_DIR:-}" ]]; then
  mkdir -p "$pkg/tools"
  for f in wowtype-bench.exe wowtype-check.exe wowtype-demo.exe wowtype-eval.exe wowtype-lmbuild.exe wowtype-probe.exe wowtype-show.exe wowtype-sync.exe wowtype-train.exe wowtype_core.dll; do
    [[ -s "$WOWTYPE_WINDOWS_TOOLS_DIR/$f" ]] || { echo "Required diagnostic binary missing: $f" >&2; exit 1; }
    cp "$WOWTYPE_WINDOWS_TOOLS_DIR/$f" "$pkg/tools/"
  done
  for f in wowtype-windows-harness.exe wowtype-windows-config-dump.exe wowtype-windows-typing-test.exe wowtype-windows-download-test.exe wowtype-windows-lexicon-pack-test.exe wowtype-windows-tsf-contract-test.exe; do
    [[ -s "$(dirname "$DLL")/$f" ]] || { echo "Required Windows test binary missing: $f" >&2; exit 1; }
    cp "$(dirname "$DLL")/$f" "$pkg/tools/"
  done
fi
{ printf '\xef\xbb\xbf'; sed 's/$/\r/'; } > "$pkg/README.txt" <<EOF
WowType $VERSION（Windows $ARCH 原生预览版）

系统要求：Windows 10 1803 或更新版本 / Windows 11，x64 包只供 x64 使用。
以管理员身份打开 64 位 Windows PowerShell，进入这个解压目录后运行：
  powershell -NoProfile -ExecutionPolicy Bypass -File .\install_and_verify.ps1
脚本校验 SHA256SUMS，备份已有 wowtype.conf，安装到 %ProgramFiles%\WowType，
注册 TSF DLL、启用输入法，在独立子进程中验证 COM/TSF，然后打开设置。
用 Win + 空格切到 WowType；nihao + 空格应上屏“你好”。
旧版本文件在注册与 COM 验收通过前保留，失败会尝试恢复；文件锁或权限错误
可能需要按诊断手动恢复。验证成功后的设置窗口启动失败不会撤销已经成功的安装。

卸载（保留配置、学习词和自定义词）：
  powershell -NoProfile -ExecutionPolicy Bypass -File .\uninstall.ps1
退出码 3010 表示锁定文件已安排在 Windows 重启后删除。脚本不会清理未知文件。
回退：重新安装上一版本包。配置从不被安装脚本覆盖；配置备份位于
%LOCALAPPDATA%\WowType\backups，只有需要撤销后续配置变更时才手动恢复。
若 UAC 使用另一个管理员账户，配置备份和键盘启用针对该管理员账户；
实际桌面用户请运行安装目录的 wowtype-settings.exe --enable-input 启用自己的键盘列表。

配置路径固定为 %LOCALAPPDATA%\WowType\wowtype.conf，键名与其他平台一致。
本包不依赖 WSL，不要求另装 Visual C++ 运行库。离线语音与本地翻译模型是
可选资源，不随包分发；请在设置中依法导入/下载。联网翻译需要所选服务可用。
SHA256SUMS 只能发现损坏，不是发布者签名；本次 DLL、EXE、安装器均未签名。

若带 tools 目录，可额外运行原生 CLI：
  .\tools\wowtype-check.exe --lexicon .\data\lexicon.tsv --lm .\data\words.lm --s2t .\data\s2t.tsv
  .\tools\wowtype-show.exe --data .\data --show 3 nihao
首次没有用户词库时会有未配置提示，不代表内置词库缺件。

Docker 构建不能证明真实 Windows GUI、DPI、麦克风或注册行为通过。
宿主验收：拼音与数字选词、Shift 中英切换、生僻字/Emoji、浏览器/终端/UWP、
混合 DPI 多屏候选位置与不抢焦点，以及可选语音/互译。退出老应用后再验证升级。
源码与已知边界：https://github.com/Gloridust/WowType
EOF
cat > "$pkg/SOURCE-LICENSE-NOTICE.txt" <<EOF
WowType source: https://github.com/Gloridust/WowType
Source commit: $(git rev-parse HEAD)
Local changes accompany this delivery in the modified source checkout/build report.
WowType code: MIT OR Apache-2.0 (core/Cargo.toml and upstream README.md).
Lexicon/English: rime-ice GPL-3.0; DATA-LICENSE and DATA-SOURCE.txt.
Word frequency attribution includes Tatoeba contributors, CC BY 2.0 FR.
Wubi: LGPL-3.0; DATA-WUBI-LICENSE/AUTHORS/SOURCE.txt.
OpenCC: Apache-2.0; OPENCC-LICENSE.
words.lm and nnlm.bin: CC BY-SA 4.0, LCCC and Chinese Wikipedia training data.
Compiled emoji keyword data: Unicode CLDR, Unicode License v3.
Proprietary WeType models, wtlocal, nlrgpt2_nnlm.bin, and translation GGUF files
are excluded; acquire optional resources under their respective licenses.
EOF
allowed='^(SHA256SUMS|wowtype\.dll|wowtype-settings\.exe|install\.ps1|install_and_verify\.ps1|uninstall\.ps1|README\.txt|SOURCE-LICENSE-NOTICE\.txt|data|tools|tools/(wowtype-(bench|check|demo|eval|lmbuild|probe|show|sync|train|windows-harness|windows-config-dump|windows-typing-test|windows-download-test|windows-lexicon-pack-test|windows-tsf-contract-test)\.exe|wowtype_core\.dll)|data/(lexicon\.tsv|english\.txt|words\.lm|nnlm\.bin|s2t\.tsv|wubi86\.tsv|OPENCC-LICENSE|DATA-LICENSE|DATA-SOURCE\.txt|DATA-VERSION|DATA-MANIFEST|DATA-WUBI-LICENSE|DATA-WUBI-AUTHORS|DATA-WUBI-SOURCE\.txt))$'
validate_payload() {
  local directory=$1 entry relative
  find "$directory" -mindepth 1 -print0 > "$stage/payload.entries"
  while IFS= read -r -d '' entry; do
    relative=${entry#"$directory/"}
    [[ "$relative" =~ $allowed && ! -L "$entry" ]] || { echo "Forbidden or linked payload: $entry" >&2; exit 1; }
    if [[ "$relative" == data || "$relative" == tools ]]; then
      [[ -d "$entry" ]] || { echo "Expected payload directory: $entry" >&2; exit 1; }
    else
      [[ -f "$entry" ]] || { echo "Expected regular payload file: $entry" >&2; exit 1; }
    fi
  done < "$stage/payload.entries"
}
write_manifest() (
  cd "$1"
  find . -type f ! -name SHA256SUMS -printf '%P\0' | LC_ALL=C sort -z | xargs -0 sha256sum
)
validate_target() {
  [[ "$target" == /* && "$(realpath -e -- "$OUT")" == "$OUT" && "$(realpath -m -- "$target")" == "$OUT/$name" && ! -L "$target" ]] \
    || { echo "Unsafe package replacement target: $target" >&2; exit 1; }
}
validate_payload "$pkg"
write_manifest "$pkg" > "$pkg/SHA256SUMS"
(cd "$pkg" && sha256sum --strict -c SHA256SUMS >/dev/null)
tmpzip="$stage/$name.zip"
(cd "$stage" && zip -qr "$tmpzip" "$name")
unzip -tq "$tmpzip"
validate_target
for entry in "$OUT/$name.zip" "$OUT/install_and_verify.ps1" "$OUT/uninstall.ps1"; do
  [[ ! -L "$entry" && ( ! -e "$entry" || -f "$entry" ) ]] \
    || { echo "Unsafe output artifact; preserving: $entry" >&2; exit 1; }
done
if [[ -e "$target" ]]; then
  [[ -d "$target" && -s "$target/SHA256SUMS" && ! -L "$target/SHA256SUMS" ]] \
    || { echo "Existing output is not a checksummed package: $target" >&2; exit 1; }
  validate_payload "$target"
  write_manifest "$target" > "$stage/existing-SHA256SUMS"
  cmp -s "$target/SHA256SUMS" "$stage/existing-SHA256SUMS" \
    || { echo "Existing package contains changed or unlisted files; preserving: $target" >&2; exit 1; }
  validate_target
  rm -rf --one-file-system -- "$target"
fi
mv -T -- "$pkg" "$target"
mv -fT -- "$tmpzip" "$OUT/$name.zip"
cat > "$OUT/install_and_verify.ps1" <<EOF
[CmdletBinding()]
param([string]\$Target = (Join-Path \$env:ProgramFiles 'WowType'), [switch]\$NoLaunch, [switch]\$VerifyOnly)
\$ErrorActionPreference = 'Stop'
try {
    & (Join-Path \$PSScriptRoot '$name\install_and_verify.ps1') @PSBoundParameters
    exit \$LASTEXITCODE
} catch { Write-Error -ErrorAction Continue \$_; exit 1 }
EOF
cat > "$OUT/uninstall.ps1" <<EOF
[CmdletBinding()]
param([string]\$Target = (Join-Path \$env:ProgramFiles 'WowType'))
\$ErrorActionPreference = 'Stop'
try {
    & (Join-Path \$Target 'uninstall.ps1') -Target \$Target
    exit \$LASTEXITCODE
} catch { Write-Error -ErrorAction Continue \$_; exit 1 }
EOF
printf '%s\n' "$OUT/$name.zip"
