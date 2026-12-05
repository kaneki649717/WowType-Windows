// Run AFTER startup/scope, input-privacy, candidate-retry fixes, and cold-host materialization.
// This source-integration test extracts real method bodies; it never copies or
// rewrites production logic into the COM fixture.
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { dirname, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const root = resolve(dirname(fileURLToPath(import.meta.url)), '..');
const paths = {
  cpp: 'windows/src/tsf/text_service.cpp',
  preview: 'windows/src/tsf/text_service_preview.inc',
};
const sources = Object.fromEntries(Object.entries(paths).map(([key, relative]) => [key, readFileSync(resolve(root, relative), 'utf8')]));
const sha256 = text => createHash('sha256').update(text, 'utf8').digest('hex');

// Mask comments, ordinary literals, and raw literals without changing offsets
// or newlines, so anchors cannot be satisfied by examples or quoted text.
function codeMask(text) {
  const chars = text.split('');
  const blank = (start, end) => {
    for (let i = start; i < end; ++i) if (chars[i] !== '\r' && chars[i] !== '\n') chars[i] = ' ';
  };
  for (let i = 0; i < text.length;) {
    if (text.startsWith('//', i)) {
      const end = text.indexOf('\n', i + 2), stop = end < 0 ? text.length : end;
      blank(i, stop); i = stop; continue;
    }
    if (text.startsWith('/*', i)) {
      const end = text.indexOf('*/', i + 2);
      assert.notEqual(end, -1, 'unterminated C++ comment');
      blank(i, end + 2); i = end + 2; continue;
    }
    if (text.startsWith('R"', i)) {
      const open = text.indexOf('(', i + 2);
      assert(open >= 0 && open - (i + 2) <= 16, 'invalid C++ raw-string delimiter');
      const close = ')' + text.slice(i + 2, open) + '"';
      const end = text.indexOf(close, open + 1);
      assert.notEqual(end, -1, 'unterminated C++ raw string');
      blank(i, end + close.length); i = end + close.length; continue;
    }
    if (text[i] === '"' || text[i] === "'") {
      if (text[i] === "'" && /[0-9a-fA-F]/.test(text[i - 1] ?? '') && /[0-9a-fA-F]/.test(text[i + 1] ?? '')) { ++i; continue; }
      const start = i, quote = text[i++]; let closed = false;
      while (i < text.length) {
        if (text[i] === '\\') { i += 2; continue; }
        if (text[i++] === quote) { closed = true; break; }
      }
      assert(closed, 'unterminated C++ literal'); blank(start, i); continue;
    }
    ++i;
  }
  return chars.join('');
}
const masks = Object.fromEntries(Object.entries(sources).map(([key, text]) => [key, codeMask(text)]));
function extract(sourceKey, relative, name, signature, returnType) {
  const source = sources[sourceKey], masked = masks[sourceKey];
  const regex = new RegExp('^' + returnType + '\\s+TextService::' + name + '\\s*\\(', 'gm');
  const matches = [...masked.matchAll(regex)];
  assert.equal(matches.length, 1, `${name}: expected one real definition, got ${matches.length}`);
  const start = matches[0].index;
  assert.equal(source.slice(start, start + signature.length), signature, `${name}: exact signature drift`);
  let open = start + signature.length;
  while (/\s/.test(masked[open] ?? 'x')) ++open;
  assert.equal(masked[open], '{', `${name}: missing body`);
  let depth = 1, end = open + 1;
  for (; end < masked.length && depth; ++end) {
    if (masked[end] === '{') ++depth;
    if (masked[end] === '}') --depth;
  }
  assert.equal(depth, 0, `${name}: unterminated body`);
  return { name, relative, line: source.slice(0, start).split('\n').length, text: source.slice(start, end), fileSha256: sha256(source) };
}
const records = [
  extract('cpp', paths.cpp, 'inputReadCurrent', 'bool TextService::inputReadCurrent(const FocusReadIdentity &read, ITfContext *context) const', 'bool'),
  extract('cpp', paths.cpp, 'readInputScope', 'void TextService::readInputScope(TfEditCookie ec, ITfContext *context, ITfRange *range, Surroundings &found)', 'void'),
  extract('preview', paths.preview, 'coldEngineInputCurrent', 'bool TextService::coldEngineInputCurrent(const FocusReadIdentity &read, uint64_t keyboardFocus,\n                                         ITfContext *context)', 'bool'),
  extract('preview', paths.preview, 'deferredEngineIdentityCurrent', 'bool TextService::deferredEngineIdentityCurrent(ITfContext *context) const', 'bool'),
  extract('preview', paths.preview, 'deferredEngineWriteCurrent', 'bool TextService::deferredEngineWriteCurrent(TfEditCookie ec, ITfContext *context)', 'bool'),
  extract('preview', paths.preview, 'stopWatchingEngine', 'void TextService::stopWatchingEngine()', 'void'),
  extract('preview', paths.preview, 'pollColdEngine', 'void TextService::pollColdEngine()', 'void'),
];

// Bind the end-of-write fence to actual SetText sites in the materialized native
// methods. This is source placement evidence only; those large methods are not
// compiled into the focused fixture.
for (const [name, signature] of [
  ['commitText', 'HRESULT TextService::commitText(TfEditCookie ec, ITfContext *context, const std::wstring &text)'],
  ['setComposition', 'HRESULT TextService::setComposition(TfEditCookie ec, ITfContext *context, const std::wstring &text, int cursor)'],
]) {
  const method = extract('cpp', paths.cpp, name, signature, 'HRESULT');
  const sites = [...method.text.matchAll(/\b(?:range|caret)->SetText\s*\(/g)];
  assert(sites.length > 0, `${name}: expected a real SetText site`);
  const guards = [...method.text.matchAll(/if\s*\(!deferredEngineWriteCurrent\(ec,\s*context\)(?:\s*\|\|\s*!deferredEngineIdentityCurrent\(context\))?\)\s*return E_ABORT;/g)];
  for (const site of sites) {
    const guard = guards.filter(candidate => candidate.index < site.index).at(-1);
    assert(guard, `${name}: SetText has no materialized cold-write fence`);
    assert.equal(method.text.slice(guard.index + guard[0].length, site.index).trim(), '', `${name}: cold-write fence is not immediately before SetText`);
  }
}

const output = resolve(root, 'build/cold-host-generated.inc');
mkdirSync(dirname(output), { recursive: true });
const generated = '// Exact extracted production functions; generated by test-cold-host-v5.mjs.\n' +
  records.map(item => `// function=${item.name} file-sha256=${item.fileSha256} function-sha256=${sha256(item.text)}\n#line ${item.line} "${item.relative}"\n${item.text}\n`).join('\n');
writeFileSync(output, generated, 'utf8');
console.log(JSON.stringify({
  generated: 'build/cold-host-generated.inc', generatedSha256: sha256(generated),
  sourceHashes: Object.fromEntries(Object.entries(sources).map(([key, text]) => [paths[key], sha256(text)])),
  functions: records.map(({ text, ...record }) => ({ ...record, sha256: sha256(text) })),
  staticWriteFenceChecks: ['commitText::SetText', 'setComposition::SetText'],
}, null, 2));
console.log('COLD_HOST_MATERIALIZED=PASS; exact methods only; not a product DLL, Rust-core, Windows Search, or host acceptance test.');
