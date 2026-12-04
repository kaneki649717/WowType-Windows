// Replay these exact preview drafts against the staged baseline on the cloud runner.
// Reject changed input, ambiguous context, line-ending changes, and unexpected files.
import { createHash } from 'node:crypto';
import { readFileSync, writeFileSync } from 'node:fs';
import { execFileSync } from 'node:child_process';

const inputs = [
  ['docs/patches/wowtype-tsf-host-and-first-key.patch', 'dba27e81afc0e70f1389e2d212407ed1d8c9ffba'],
  ['docs/patches/wowtype-tsf-owned-popup-motion.patch', 'b579a39d3646ab47637bd08f38846f91976d2d9c'],
  ['docs/patches/wowtype-tsf-preview-regression.patch', '1eae9b2f48cbf04f453ffd8b092a3575c3511886'],
  ['docs/patches/wowtype-tsf-cold-composition-contract.patch', '2472a8bb49e10a45fec10e94ebf6b143ddfd96a7'],
];
const allowed = new Set([
  'windows/src/common/composer.cpp', 'windows/src/tsf/register.cpp',
  'windows/src/tsf/text_service.h', 'windows/src/tsf/text_service.cpp',
  'windows/src/tsf/text_service_preview.inc', 'windows/src/tsf/candidate_window.h',
  'windows/src/tsf/candidate_window.cpp', 'windows/src/tsf/candidate_motion.h',
  'windows/tests/tsf_contract_test.cpp', 'windows/tests/composer_test.cpp',
]);
const sources = new Map();
const blob = (bytes) => createHash('sha1').update(`blob ${bytes.length}\0`).update(bytes).digest('hex');

function loadSource(path) {
  if (!allowed.has(path)) throw new Error(`Unexpected patch target: ${path}`);
  if (sources.has(path)) return sources.get(path);
  const staged = execFileSync('git', ['show', `:${path}`]);
  const local = readFileSync(path);
  if (!staged.equals(local)) throw new Error(`Working file differs from staged input: ${path}`);
  const content = local.toString('utf8');
  if (!content.endsWith('\n') || content.includes('\r')) throw new Error(`Unexpected source line endings: ${path}`);
  return content;
}

for (const [patch, expected] of inputs) {
  const raw = readFileSync(patch);
  if (blob(raw) !== expected) throw new Error(`Unexpected patch blob: ${patch}`);
  let text = raw.toString('utf8');
  if (patch.includes('host-and-first-key')) text = text.replace(/^ diff --git /m, 'diff --git ');
  if (patch.includes('owned-popup-motion')) {
    text = text.replace(/^( {5}return SystemParametersInfoW\(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0\) && enabled) != FALSE;$/m, '$1;');
    text = text.replace(/^ ( {55}work\.bottom - position\.height\) - position\.y\);)$/m, '$1');
  }
  if (!text.startsWith('diff --git ')) throw new Error(`Invalid patch header: ${patch}`);
  let applied = 0;
  for (const section of text.split(/^diff --git /m).slice(1)) {
    const [header, ...hunks] = section.split(/^(?=@@ )/m);
    const m = /^a\/([^ \n]+) b\/([^ \n]+)\n--- a\/([^\n]+)\n\+\+\+ b\/([^\n]+)\n$/.exec(header);
    if (!m || !m.slice(2).every((path) => path === m[1]) || !hunks.length) throw new Error(`Invalid diff section in ${patch}`);
    const path = m[1];
    let source = loadSource(path);
    let cursor = 0;
    for (const hunk of hunks) {
      const [first, ...lines] = hunk.replace(/\n$/, '').split('\n');
      if (!/^@@ -\d+,\d+ \+\d+,\d+ @@$/.test(first) || !lines.length) throw new Error(`Invalid hunk: ${path} ${first}`);
      const old = [], next = [];
      for (const line of lines) {
        if (!line || !' +-'.includes(line[0])) throw new Error(`Bad hunk line: ${path} ${first}`);
        if (line[0] !== '+') old.push(line.slice(1));
        if (line[0] !== '-') next.push(line.slice(1));
      }
      if (!old.length) throw new Error(`Context-free patch rejected: ${path} ${first}`);
      const before = old.join('\n') + '\n';
      const after = next.join('\n') + '\n';
      const findAtLine = (start) => {
        let pos = source.indexOf(before, start);
        while (pos > 0 && source[pos - 1] !== '\n') pos = source.indexOf(before, pos + 1);
        return pos;
      };
      const position = findAtLine(cursor);
      if (position < 0 || findAtLine(position + 1) !== -1) throw new Error(`Missing or ambiguous context: ${path} ${first}`);
      source = source.slice(0, position) + after + source.slice(position + before.length);
      cursor = position + after.length;
      ++applied;
    }
    sources.set(path, source);
  }
  console.log(`${patch}: ${applied} exact hunks`);
}
if (sources.size !== allowed.size) throw new Error('Unexpected patch scope');
for (const [path, source] of sources) writeFileSync(path, source, 'utf8');
execFileSync('git', ['add', '--', ...sources.keys()]);
execFileSync('git', ['diff', '--cached', '--check'], { stdio: 'inherit' });
