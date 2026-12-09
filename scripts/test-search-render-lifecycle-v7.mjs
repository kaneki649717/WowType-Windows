// Cloud only: run AFTER prepare-final-v6.sh. Extract, never replace, lifecycle.
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { readFileSync, writeFileSync, mkdirSync } from 'node:fs';
const path = 'windows/src/tsf/candidate_window.cpp';
const source = readFileSync(path, 'utf8');
const motionPath = 'windows/src/tsf/candidate_motion.h';
const motion = readFileSync(motionPath, 'utf8');
const sha = text => createHash('sha256').update(text, 'utf8').digest('hex');
assert(!source.includes('\r') && source.endsWith('\n'), 'materialized LF required');
assert(source.includes('bool CandidateWindow::ensureWindow(HWND owner)'), 'raw source rejected');
assert(source.includes('if (revealing && !paint() && !paint()) { hide(); return; }'), 'baseline drift');
assert(source.includes('SWP_NOOWNERZORDER') && source.includes('EVENT_OBJECT_IME_SHOW'));
assert(motion.includes('class PopupMotion') && motion.includes('float offset = 0.0f'));
function mask(text) {
  const result = text.split('');
  const blank = (a, b) => { for (let i = a; i < b; ++i) if (result[i] !== '\n') result[i] = ' '; };
  for (let i = 0; i < text.length;) {
    if (text.startsWith('//', i)) {
      let stop = text.indexOf('\n', i + 2); if (stop < 0) stop = text.length;
      blank(i, stop); i = stop; continue;
    }
    if (text.startsWith('/*', i)) {
      const stop = text.indexOf('*/', i + 2); assert(stop >= 0);
      blank(i, stop + 2); i = stop + 2; continue;
    }
    if (text.startsWith('R"', i)) {
      const open = text.indexOf('(', i + 2); assert(open >= 0 && open - i <= 18);
      const close = ')' + text.slice(i + 2, open) + '"';
      const stop = text.indexOf(close, open + 1); assert(stop >= 0);
      blank(i, stop + close.length); i = stop + close.length; continue;
    }
    if (text[i] === '"' || text[i] === "'") {
      if (text[i] === "'" && /[0-9a-fA-F]/.test(text[i - 1] ?? '') && /[0-9a-fA-F]/.test(text[i + 1] ?? '')) { ++i; continue; }
      const start = i, quote = text[i++]; let closed = false;
      while (i < text.length) { if (text[i] === '\\') i += 2; else if (text[i++] === quote) { closed = true; break; } }
      assert(closed); blank(start, i); continue;
    }
    ++i;
  }
  return result.join('');
}
const masked = mask(source);
const functions = [
  ['hide', 'void CandidateWindow::hide(bool animate)'],
  ['updateAnimation', 'void CandidateWindow::updateAnimation(bool showWindow)'],
].map(([name, signature]) => {
  const matches = [...masked.matchAll(new RegExp('^void CandidateWindow::' + name + '\\(', 'gm'))];
  assert.equal(matches.length, 1, `${name}: exactly one definition`);
  const start = matches[0].index;
  assert.equal(source.slice(start, start + signature.length), signature);
  let open = start + signature.length;
  while (/\s/.test(masked[open] ?? 'x')) ++open;
  assert.equal(masked[open], '{');
  let depth = 1, end = open + 1;
  for (; end < masked.length && depth; ++end) { if (masked[end] === '{') ++depth; if (masked[end] === '}') --depth; }
  assert.equal(depth, 0);
  const text = source.slice(start, end);
  return { name, text, line: source.slice(0, start).split('\n').length, sha256: sha(text) };
});
mkdirSync('build/search-render-lifecycle', { recursive: true });
const generated = '// GENERATED VERBATIM from final-v6 production; DO NOT EDIT.\n' +
  '// source-sha256=' + sha(source) + '\n' + functions.map(f =>
    `// ${f.name} sha256=${f.sha256}\n#line ${f.line} "${path}"\n${f.text}\n`).join('\n');
writeFileSync('build/search-render-lifecycle/production.inc', generated, 'utf8');
const evidence = { source: path, sourceSha256: sha(source), motion: motionPath, motionSha256: sha(motion),
  generatedSha256: sha(generated), functions: functions.map(({ text, ...rest }) => rest),
  boundary: 'REAL_SDK_OWN_HWND_CONTROLLED_CLOCK_AND_PAINT_BOOL_D2D_NOT_EXECUTED_SEARCHHOST_NOT_TESTED' };
writeFileSync('build/search-render-lifecycle/source-extraction.json', JSON.stringify(evidence, null, 2) + '\n', 'utf8');
console.log(JSON.stringify(evidence));
