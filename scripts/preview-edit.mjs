// Share the preview branch's exact-context edit pattern without changing the local machine.
import { readFileSync, writeFileSync } from 'node:fs';
import { execFileSync } from 'node:child_process';

export function edit(path, change) {
  const original = readFileSync(path);
  const staged = execFileSync('git', ['show', `:${path}`]);
  if (!original.equals(staged)) throw new Error(`Staged source mismatch: ${path}`);
  let text = original.toString('utf8');
  if (text.includes('\r') || !text.endsWith('\n')) throw new Error(`Unexpected line endings in ${path}`);
  let edits = 0;
  change({ replace(old, next) {
    const at = text.indexOf(old);
    if (!old || at < 0 || text.indexOf(old, at + 1) !== -1) {
      throw new Error(`Missing or ambiguous anchor in ${path}: ${old.slice(0, 160)}`);
    }
    text = text.slice(0, at) + next + text.slice(at + old.length);
    ++edits;
  } });
  if (!edits) throw new Error(`Empty preview edit in ${path}`);
  writeFileSync(path, text, 'utf8');
  execFileSync('git', ['add', '--', path]);
  console.log(`${path}: ${edits} exact edits`);
}
