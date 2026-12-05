// Generate a native SDK fixture from the MATERIALIZED production implementation.
// Run after prepare-startup-scope-v5.sh, either before or after the candidate-retry
// correction. The SAME fixture runs red/green; generation itself is not a pass.
// node scripts/test-candidate-retry-v5.mjs
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { readFileSync, mkdirSync, writeFileSync } from 'node:fs';
import { resolve, dirname } from 'node:path';
import { fileURLToPath } from 'node:url';

const root = resolve(dirname(fileURLToPath(import.meta.url)), '..');
const relative = 'windows/src/tsf/text_service_preview.inc';
const source = readFileSync(resolve(root, relative), 'utf8');
const sha256 = text => createHash('sha256').update(text, 'utf8').digest('hex');

// Preserve offsets/newlines while excluding literals/comments from definition
// and brace discovery. This is extraction, never a copied replacement algorithm.
function codeMask(text) {
  const chars = text.split('');
  const blank = (start, end) => {
    for (let k = start; k < end; ++k) if (chars[k] !== '\r' && chars[k] !== '\n') chars[k] = ' ';
  };
  for (let i = 0; i < text.length;) {
    if (text.startsWith('//', i)) {
      const end = text.indexOf('\n', i + 2);
      const stop = end < 0 ? text.length : end;
      blank(i, stop); i = stop; continue;
    }
    if (text.startsWith('/*', i)) {
      const end = text.indexOf('*/', i + 2);
      assert.notEqual(end, -1, 'unterminated C++ comment');
      blank(i, end + 2); i = end + 2; continue;
    }
    if (text.startsWith('R"', i)) {
      const open = text.indexOf('(', i + 2);
      assert(open >= 0 && open - (i + 2) <= 16, 'invalid raw string delimiter');
      const close = ')' + text.slice(i + 2, open) + '"';
      const end = text.indexOf(close, open + 1);
      assert.notEqual(end, -1, 'unterminated C++ raw string');
      blank(i, end + close.length); i = end + close.length; continue;
    }
    if (text[i] === '"' || text[i] === "'") {
      if (text[i] === "'" && /[0-9a-fA-F]/.test(text[i - 1] ?? '') && /[0-9a-fA-F]/.test(text[i + 1] ?? '')) { ++i; continue; }
      const start = i, quote = text[i++];
      let closed = false;
      while (i < text.length) {
        if (text[i] === '\\') { i += 2; continue; }
        if (text[i++] === quote) { closed = true; break; }
      }
      assert(closed, 'unterminated C++ literal');
      blank(start, i); continue;
    }
    ++i;
  }
  return chars.join('');
}

const masked = codeMask(source);
const signatures = [
  ['endHostCandidates', 'void TextService::endHostCandidates()'],
  ['nativeCandidatesAllowed', 'bool TextService::nativeCandidatesAllowed() const'],
  ['syncHostCandidates', 'void TextService::syncHostCandidates()'],
];
const extracted = signatures.map(([name, signature]) => {
  const matches = [...masked.matchAll(new RegExp('^(?:void|bool)\\s+TextService::' + name + '\\s*\\(', 'gm'))];
  assert.equal(matches.length, 1, `${name}: expected exactly one real definition`);
  const start = matches[0].index;
  assert.equal(source.slice(start, start + signature.length), signature, `${name}: signature drift`);
  let open = start + signature.length;
  while (/\s/.test(masked[open] ?? 'x')) ++open;
  assert.equal(masked[open], '{', `${name}: missing function body`);
  let depth = 1, end = open + 1;
  for (; end < masked.length && depth; ++end) {
    if (masked[end] === '{') ++depth;
    if (masked[end] === '}') --depth;
  }
  assert.equal(depth, 0, `${name}: unterminated function`);
  const text = source.slice(start, end);
  return { name, text, line: source.slice(0, start).split('\n').length, sha256: sha256(text) };
});

// Reject RAW/unmaterialized v3 inputs, but deliberately accept both old and fixed
// notification algorithms. A red witness must fail assertions, not generation.
const sync = extracted.find(item => item.name === 'syncHostCandidates').text;
for (const marker of ['hostConversionPage_', 'HostCandidateAction', 'TsfStatus::CandidateBegin', 'BeginUIElement(', 'UpdateUIElement(']) {
  assert(sync.includes(marker), `missing materialized production marker: ${marker}`);
}
const header = readFileSync(resolve(root, 'windows/src/tsf/host_candidate_list.h'), 'utf8');
assert(header.includes('return connected_ && !beginDenied_ && nativeAllowed_;'),
  'materialize v4 authoritative visibility negotiation first');
const serviceHeader = readFileSync(resolve(root, 'windows/src/tsf/text_service.h'), 'utf8');
for (const field of ['hostCandidateManager_', 'hostCandidateContext_', 'hostCandidateRevision_', 'hostAction_']) {
  assert(serviceHeader.includes(field), `service shell field missing: ${field}`);
}
const output = resolve(root, 'build/candidate-retry-generated.inc');
mkdirSync(dirname(output), { recursive: true });
const generated = '// Generated VERBATIM from materialized production source; DO NOT EDIT.\n' +
  '// source-sha256=' + sha256(source) + '\n' +
  extracted.map(item => `// ${item.name} sha256=${item.sha256}\n#line ${item.line} "${relative}"\n${item.text}\n`).join('\n');
writeFileSync(output, generated, 'utf8');
console.log(JSON.stringify({ source: relative, sourceSha256: sha256(source),
  hostCandidateHeaderSha256: sha256(header), serviceHeaderSha256: sha256(serviceHeader),
  output: 'build/candidate-retry-generated.inc', generatedSha256: sha256(generated),
  functions: extracted.map(({ text, ...item }) => item) }, null, 2));
console.log('Generated exact production functions; NOT a pass until the compiled SDK fixture runs.');
console.log('cl /nologo /std:c++17 /EHsc /MT /utf-8 /W4 /DNOMINMAX /DUNICODE /D_UNICODE /Icore/include windows/tests/candidate_retry_com_test.cpp /Fe:build/candidate_retry_com_test.exe /Fo:build/candidate_retry_com_test.obj /link ole32.lib oleaut32.lib uuid.lib');
console.log('build\\candidate_retry_com_test.exe');
