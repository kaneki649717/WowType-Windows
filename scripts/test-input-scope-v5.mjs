// Run AFTER v4 + v5 startup + v5 InputScope materialization. This is a source
// integration fixture, not a replacement implementation of the scope readers.
// node scripts/test-input-scope-v5.mjs
// Then compile/run windows/tests/input_scope_com_test.cpp on the Windows runner.
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { readFileSync, mkdirSync, writeFileSync } from 'node:fs';
import { resolve, dirname } from 'node:path';
import { fileURLToPath } from 'node:url';

const root = resolve(dirname(fileURLToPath(import.meta.url)), '..');
const relative = 'windows/src/tsf/text_service.cpp';
const source = readFileSync(resolve(root, relative), 'utf8');
const sha256 = text => createHash('sha256').update(text, 'utf8').digest('hex');

// Mask comments and C++ literals without changing UTF-16 offsets or newlines.
// Function signatures and balancing braces must be real code, not examples in
// comments, quoted strings, character literals, or C++ raw string literals.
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
      // Apostrophes between numeric digits are C++ digit separators, not chars.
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
  ['readInputScope', 'void TextService::readInputScope(TfEditCookie ec, ITfContext *context, ITfRange *range, Surroundings &found)'],
  ['readSurroundings', 'void TextService::readSurroundings(ITfContext *context)'],
];
const extracted = signatures.map(([name, signature]) => {
  const definition = new RegExp('^void\\s+TextService::' + name + '\\s*\\(', 'gm');
  const matches = [...masked.matchAll(definition)];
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
  const text = source.slice(start, end); // NO rewriting or reconstruction.
  const line = source.slice(0, start).split('\n').length;
  return { name, text, line, sha256: sha256(text) };
});
assert(extracted[0].text.includes('GetAppProperty('), 'v5 scope patch was not materialized');
assert(!extracted[0].text.includes('->GetProperty('), 'old property channel remains');
assert(extracted[1].text.includes('bool entered = false;'), 'v5 surroundings patch was not materialized');

const header = readFileSync(resolve(root, 'windows/src/tsf/text_service.h'), 'utf8');
const fields = header.match(/struct Surroundings\s*\{([^}]+)\}/g);
assert.equal(fields?.length, 1, 'Surroundings must have a unique declaration');
const expectedFields = 'bool known = false; uint32_t prev = 0; std::optional<uint32_t> next; bool editable = false; bool scopeKnown = false; bool password = false; bool noAutoSpace = false;';
const actualFields = fields[0].slice(fields[0].indexOf('{') + 1, -1).replace(/\s+/g, ' ').trim();
assert.equal(actualFields, expectedFields, 'fixture Surroundings shell has drifted from production');

const output = resolve(root, 'build/input-scope-generated.inc');
mkdirSync(dirname(output), { recursive: true });
const generated = '// Generated from materialized production source; DO NOT EDIT.\n' +
  '// source-sha256=' + sha256(source) + '\n' +
  extracted.map(item => `// ${item.name} sha256=${item.sha256}\n#line ${item.line} "${relative}"\n${item.text}\n`).join('\n');
writeFileSync(output, generated, 'utf8');
console.log(JSON.stringify({ source: relative, sourceSha256: sha256(source), output: 'build/input-scope-generated.inc',
  generatedSha256: sha256(generated), functions: extracted.map(({ text, ...entry }) => entry) }, null, 2));
console.log('Generated exact production functions; this is NOT a test pass until the compiled COM fixture runs.');
console.log('cl /nologo /std:c++17 /EHsc /MT /utf-8 /DNOMINMAX /DUNICODE /D_UNICODE /Icore/include windows/tests/input_scope_com_test.cpp /Fe:build/input_scope_com_test.exe /Fo:build/input_scope_com_test.obj /link ole32.lib oleaut32.lib uuid.lib');
console.log('build\\input_scope_com_test.exe');
