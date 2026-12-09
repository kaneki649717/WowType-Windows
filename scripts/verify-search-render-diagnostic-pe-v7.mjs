// Cloud artifact gate: exact non-executable numeric diagnostic section only.
// This parses the produced FILE, never opens a process or reads a live address.
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { readFileSync, writeFileSync } from 'node:fs';
const BLOCK = 3968, HEADER = 128, CAPACITY = 96, RECORD = 40;
function inspect(data, buildId) {
  if (!Buffer.isBuffer(data) || data.length < 512 || data.length > 80 * 1024 * 1024) throw new Error('Invalid bounded PE file');
  if (!/^[0-9a-f]{64}$/.test(buildId) || !/[1-9a-f]/.test(buildId)) throw new Error('Invalid build id');
  const take = (at, n) => {
    if (!Number.isSafeInteger(at) || !Number.isSafeInteger(n) || at < 0 || n < 0 || at > data.length || n > data.length - at) throw new Error('PE bounds rejected');
    return data.subarray(at, at + n);
  };
  const u16 = at => take(at, 2).readUInt16LE();
  const u32 = at => take(at, 4).readUInt32LE();
  if (take(0, 2).toString('ascii') !== 'MZ') throw new Error('Missing MZ');
  const pe = u32(0x3c);
  if (pe > 2048 || !take(pe, 4).equals(Buffer.from([80, 69, 0, 0]))) throw new Error('Invalid PE signature');
  if (u16(pe + 4) !== 0x8664 || !(u16(pe + 22) & 0x2000)) throw new Error('Expected native AMD64 DLL');
  const count = u16(pe + 6), optionalSize = u16(pe + 20), optional = pe + 24;
  if (count < 1 || count > 96 || optionalSize < 240 || u16(optional) !== 0x20b) throw new Error('Invalid native optional header');
  const imageSize = u32(optional + 56), headers = u32(optional + 60), table = optional + optionalSize;
  if (headers < table + count * 40 || headers > 4096 || headers > data.length) throw new Error('Headers exceed collector bound');
  const characteristics = u16(optional + 70);
  if ((characteristics & 0x160) !== 0x160) throw new Error('NX/ASLR/high-entropy prerequisites missing');
  const sections = [];
  for (let i = 0; i < count; ++i) {
    const at = table + i * 40;
    const name = take(at, 8), virtual = u32(at + 8), rva = u32(at + 12), size = u32(at + 16), raw = u32(at + 20), flags = u32(at + 36);
    take(raw, size);
    const span = Math.max(virtual, size);
    if (!span || rva < headers || rva > imageSize || span > imageSize - rva || (size && raw < headers)) throw new Error('Section outside image or headers overlap');
    if (sections.some(s => rva < s.rva + Math.max(s.virtual, s.size) && s.rva < rva + span)) throw new Error('Overlapping virtual sections');
    if (size && sections.some(s => s.size && raw < s.raw + s.size && s.raw < raw + size)) throw new Error('Overlapping raw sections');
    sections.push({ name, virtual, rva, size, raw, flags });
  }
  const matches = sections.filter(s => s.name.equals(Buffer.from('.wtdiag\0', 'ascii')));
  if (matches.length !== 1) throw new Error('Expected exactly one diagnostic section');
  const s = matches[0];
  if (s.virtual !== BLOCK || s.size < BLOCK || s.size > 4096 || (s.rva & 7) || (s.flags & 0x32000000) || ((s.flags & 0xc0000000) >>> 0) !== 0xc0000000) {
    throw new Error('Diagnostic section size/permissions rejected');
  }
  const b = take(s.raw, BLOCK), value = at => b.readUInt32LE(at);
  const wanted = [0x44525457, 0x37474149, 1, HEADER, RECORD, CAPACITY];
  for (let i = 0; i < wanted.length; ++i) if (value(i * 4) !== wanted[i]) throw new Error('Diagnostic static protocol mismatch');
  for (let at = 24; at < 56; at += 4) if (value(at) !== 0) throw new Error('Preinitialized counters or process identity rejected');
  if (value(56) !== 12 || value(60) !== 0) throw new Error('Diagnostic flags/attempt limit mismatch');
  for (let i = 0; i < 8; ++i) if (value(64 + i * 4) !== Number.parseInt(buildId.slice(i * 8, i * 8 + 8), 16)) throw new Error('Diagnostic build identity differs');
  if (b.subarray(96).some(x => x !== 0) || take(s.raw + BLOCK, s.size - BLOCK).some(x => x !== 0)) throw new Error('Diagnostic initial records/padding must be zero');
  const directories = u32(optional + 108);
  if (directories > 16 || 112 + directories * 8 > optionalSize) throw new Error('Invalid directory count');
  const fileOffset = (rva, n) => {
    const targets = sections.filter(t => rva >= t.rva && rva - t.rva <= t.size && n <= t.size - (rva - t.rva));
    if (targets.length !== 1) throw new Error('Unmapped or ambiguous directory');
    return targets[0].raw + rva - targets[0].rva;
  };
  if (directories > 5) {
    const relocRva = u32(optional + 112 + 40), relocSize = u32(optional + 112 + 44);
    if (!!relocRva !== !!relocSize) throw new Error('Inconsistent relocation directory');
    if (relocRva) {
      let pos = fileOffset(relocRva, relocSize), end = pos + relocSize;
      while (pos < end) {
        if (end - pos < 8) throw new Error('Short relocation block');
        const page = u32(pos), bytes = u32(pos + 4);
        if (bytes < 8 || bytes % 2 || bytes > end - pos) throw new Error('Invalid relocation block');
        for (let at = pos + 8; at < pos + bytes; at += 2) {
          const item = u16(at), kind = item >>> 12, target = page + (item & 4095);
          if (kind && target >= s.rva && target < s.rva + BLOCK) throw new Error('Pointers/relocations prohibited in numeric section');
        }
        pos += bytes;
      }
    }
  }
  return { result: 'DIAGNOSTIC_PE_SECTION_PASS', machine: 'AMD64', headerBytes: headers, imageBytes: imageSize,
    diagnosticVirtualBytes: s.virtual, diagnosticRawBytes: s.size, diagnosticExecutable: false, diagnosticShared: false,
    protocol: 1, records: CAPACITY, recordBytes: RECORD, buildId,
    tipSha256: createHash('sha256').update(data).digest('hex'), runtimeOrSearchHostTested: false };
}
function fixture(buildId) {
  const b = Buffer.alloc(4608), pe = 128, opt = pe + 24, table = opt + 240;
  b.write('MZ'); b.writeUInt32LE(pe, 60); b.write('PE\0\0', pe, 'ascii');
  b.writeUInt16LE(0x8664, pe + 4); b.writeUInt16LE(1, pe + 6); b.writeUInt16LE(240, pe + 20); b.writeUInt16LE(0x2000, pe + 22);
  b.writeUInt16LE(0x20b, opt); b.writeUInt32LE(8192, opt + 56); b.writeUInt32LE(512, opt + 60); b.writeUInt16LE(0x160, opt + 70); b.writeUInt32LE(16, opt + 108);
  b.write('.wtdiag\0', table, 'ascii'); b.writeUInt32LE(BLOCK, table + 8); b.writeUInt32LE(4096, table + 12); b.writeUInt32LE(4096, table + 16); b.writeUInt32LE(512, table + 20); b.writeUInt32LE(0xc0000040, table + 36);
  [0x44525457, 0x37474149, 1, HEADER, RECORD, CAPACITY].forEach((v, i) => b.writeUInt32LE(v, 512 + i * 4));
  b.writeUInt32LE(12, 512 + 56);
  for (let i = 0; i < 8; ++i) b.writeUInt32LE(Number.parseInt(buildId.slice(i * 8, i * 8 + 8), 16), 512 + 64 + i * 4);
  return b;
}
const args = process.argv.slice(2);
if (args.length === 1 && args[0] === '--self-test') {
  const id = '0123456789abcdef'.repeat(4), good = fixture(id);
  assert.equal(inspect(good, id).diagnosticVirtualBytes, BLOCK);
  const table = 128 + 24 + 240;
  let rejected = 0;
  const bad = change => { const b = Buffer.from(good); change(b); assert.throws(() => inspect(b, id)); ++rejected; };
  bad(b => b.write('ordinary', table, 'ascii'));
  bad(b => b.writeUInt32LE(0xe0000040, table + 36));
  bad(b => b.writeUInt32LE(0xd0000040, table + 36));
  bad(b => b.writeUInt32LE(0xc2000040, table + 36));
  bad(b => b.writeUInt32LE(4097, table + 8));
  bad(b => b.writeUInt32LE(4192, table + 16));
  bad(b => b.writeUInt32LE(0xffffffff, table + 20));
  bad(b => b.writeUInt32LE(8192, 128 + 24 + 60));
  bad(b => b.writeUInt32LE(0, 512));
  bad(b => b.writeUInt32LE(99, 512 + 64));
  bad(b => b.writeUInt32LE(1, 512 + 24));
  bad(b => b.writeUInt32LE(1, 512 + HEADER));
  bad(b => b.writeUInt16LE(0, 128 + 24 + 70));
  bad(b => b.writeUInt16LE(2, 128 + 6));
  assert.throws(() => inspect(good, 'g'.repeat(64))); ++rejected;
  console.log(JSON.stringify({ result: 'DIAGNOSTIC_FILE_GATE_SELF_TEST_PASS', positive: 1, rejected, processReads: 0 }));
} else {
  assert(args.length === 4 || args.length === 6, 'Use --dll PATH --build-id HEX [--out PATH]');
  assert(args[0] === '--dll' && args[2] === '--build-id' && (args.length === 4 || args[4] === '--out'));
  const result = inspect(readFileSync(args[1]), args[3]);
  const json = JSON.stringify(result, null, 2) + '\n';
  if (args.length === 6) writeFileSync(args[5], json, 'utf8');
  console.log(json);
}
