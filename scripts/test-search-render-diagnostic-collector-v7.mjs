// Static source contract + actual PE layout/import gate. No target process access.
// node scripts/test-search-render-diagnostic-collector-v7.mjs
// node scripts/test-search-render-diagnostic-collector-v7.mjs --pe file.exe --kind collector|tip
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { readFileSync } from 'node:fs';
const headerPath = 'windows/src/tsf/search_render_diagnostic_v7.h';
const collectorPath = 'windows/tests/search_render_diagnostic_collector_v7.cpp';
const header = readFileSync(headerPath, 'utf8');
const source = readFileSync(collectorPath, 'utf8');
const sha = b => createHash('sha256').update(b).digest('hex');
for (const marker of ['sizeof(Header) == 128', 'sizeof(Record) == 40', 'sizeof(Block) == 3968', 'InterlockedExchange(&r.commit, slot + 1)', 'tries < kCapacity', '(stage >= 5 && attempt == 0)', 'if (stage == 14) return aux <= 2']) assert(header.includes(marker), marker);
assert(!header.includes('std::numeric_limits'), 'schema must be max-macro independent');
assert.equal((source.match(/\bReadProcessMemory\s*\(/g) || []).length, 2, 'only fixed header and fixed diagnostic block RPM calls allowed');
for (const marker of ['PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ | SYNCHRONIZE', 'sizeof(sd::Block)', 'DIAGNOSTIC_SCHEMA_OR_BUILDID_BLOCKED', 'TIP_HASH_MISMATCH', 'samePath(entry.szExePath, expected)', 'headerEquals(actual, disk.headers', 'std::memcmp(&x, &y, sizeof(x))']) assert(source.includes(marker), marker);
const forbiddenSource = /\b(?:WriteProcessMemory|VirtualAllocEx|CreateRemoteThread|SetWindowsHookEx\w*|AdjustTokenPrivileges|OpenDesktop\w*|SwitchDesktop|SetThreadDesktop|AttachThreadInput|SendInput|GetWindowText\w*|OpenClipboard|GetClipboardData|PrintWindow|BitBlt|CreateProcess\w*|ShellExecute\w*)\s*\(/;
assert(!forbiddenSource.test(source), 'collector must not expose mutation/input/content/privilege/desktop APIs');
const args = process.argv.slice(2);
if (!args.length) {
  console.log(JSON.stringify({ result: 'SOURCE_CONTRACT_PASS', headerSha256: sha(header), collectorSha256: sha(source), blockBytes: 3968, headerMaxBytes: 4096, target: 'NOT_OBSERVED' }));
} else {
  assert.equal(args.length, 4); assert.equal(args[0], '--pe'); assert.equal(args[2], '--kind');
  const kind = args[3]; assert(['collector', 'tip'].includes(kind));
  const b = readFileSync(args[1]);
  const take = (at, n) => { assert(Number.isSafeInteger(at) && at >= 0 && n >= 0 && at <= b.length && n <= b.length - at, 'PE bounds'); return b.subarray(at, at + n); };
  const u16 = at => take(at, 2).readUInt16LE(); const u32 = at => take(at, 4).readUInt32LE();
  assert.equal(take(0, 2).toString(), 'MZ'); const nt = u32(60); assert.equal(u32(nt), 0x4550); assert.equal(u16(nt + 4), 0x8664);
  const count = u16(nt + 6), optional = nt + 24, optionalBytes = u16(nt + 20);
  assert(count > 0 && count <= 32); assert.equal(optionalBytes, 240); assert.equal(u16(optional), 0x20b);
  const imageBytes = u32(optional + 56), headerBytes = u32(optional + 60);
  assert(headerBytes >= nt + 24 + optionalBytes + count * 40 && headerBytes <= 4096 && imageBytes <= 64 * 1024 * 1024);
  const sections = [];
  for (let i = 0; i < count; ++i) {
    const at = optional + optionalBytes + i * 40;
    const s = { name: take(at, 8).toString('ascii').replace(/\0.*$/, ''), virtual: u32(at + 8), rva: u32(at + 12), rawBytes: u32(at + 16), raw: u32(at + 20), flags: u32(at + 36) };
    assert(s.rva >= headerBytes && s.rva + Math.max(s.virtual, s.rawBytes) <= imageBytes);
    if (s.rawBytes) take(s.raw, s.rawBytes);
    for (const previous of sections) assert(!(s.rva < previous.rva + Math.max(previous.virtual, previous.rawBytes) && previous.rva < s.rva + Math.max(s.virtual, s.rawBytes)), 'overlapping sections');
    sections.push(s);
  }
  const diag = sections.filter(s => s.name === '.wtdiag'); assert.equal(diag.length, 1);
  assert.equal(diag[0].virtual, 3968); assert(diag[0].rawBytes <= 4096);
  assert.equal((diag[0].flags & 0xc0000000) >>> 0, 0xc0000000);
  assert.equal(diag[0].flags & (0x20000000 | 0x10000000 | 0x02000000), 0, 'diagnostic section must be RW nonexec nonshared nondiscard');
  const offset = (rva, size) => {
    if (rva < headerBytes && rva + size <= headerBytes) return rva;
    const s = sections.find(s => rva >= s.rva && rva - s.rva + size <= s.rawBytes); assert(s, 'unmapped import RVA'); return s.raw + rva - s.rva;
  };
  const text = rva => { let out = ''; for (let i = 0; i < 512; ++i) { const v = take(offset(rva + i, 1), 1)[0]; if (!v) return out; assert(v >= 32 && v <= 126); out += String.fromCharCode(v); } throw Error('unbounded import string'); };
  const imports = [];
  const importRva = u32(optional + 112 + 8), importSize = u32(optional + 112 + 12);
  if (importRva) {
    for (let i = 0; i < Math.min(Math.floor(importSize / 20), 1024); ++i) {
      const at = offset(importRva + i * 20, 20); const original = u32(at), name = u32(at + 12), first = u32(at + 16);
      if (!original && !name && !first) break;
      text(name);
      for (let n = 0; n < 4096; ++n) {
        const thunk = take(offset((original || first) + n * 8, 8), 8).readBigUInt64LE(); if (!thunk) break;
        if (thunk & (1n << 63n)) continue;
        assert(thunk <= 0xffffffffn); imports.push(text(Number(thunk) + 2));
      }
    }
  }
  if (kind === 'collector') {
    const forbidden = /^(?:WriteProcessMemory|VirtualAllocEx|CreateRemoteThread|SetWindowsHookEx\w*|AdjustTokenPrivileges|Impersonate\w*|OpenDesktop\w*|SwitchDesktop|SetThreadDesktop|AttachThreadInput|SendInput|keybd_event|mouse_event|GetWindowText\w*|OpenClipboard|GetClipboardData|PrintWindow|BitBlt|GetDC|GetWindowDC|CreateProcess\w*|ShellExecute\w*|GetWindowBand|SetWindowBand)$/;
    for (const api of imports) assert(!forbidden.test(api), `forbidden collector import ${api}`);
    for (const api of ['ReadProcessMemory', 'OpenProcess', 'QueryFullProcessImageNameW', 'GetProcessTimes', 'GetTokenInformation', 'CreateToolhelp32Snapshot', 'BCryptCreateHash']) assert(imports.includes(api), `missing ${api}`);
  }
  console.log(JSON.stringify({ result: 'PE_DIAGNOSTIC_SECTION_PASS', kind, imageBytes, headerBytes, diagnosticBytes: 3968, diagnosticRva: diag[0].rva, sha256: sha(b), imports, moduleTextMemory: 'NOT_READ' }));
}
