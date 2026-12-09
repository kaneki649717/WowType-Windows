// Cloud-only extractor. Strict baseline FIRST, instrumentation SECOND. Never
// weakens the separate lifecycle extractor's original first-draw anchor.
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { readFileSync, writeFileSync, mkdirSync, existsSync } from 'node:fs';
const args = process.argv.slice(2);
assert(args.length === 1 && ['--baseline', '--instrumented'].includes(args[0]));
const mode = args[0].slice(2);
const out = 'build/search-render-diagnostics';
const sourcePath = 'windows/src/tsf/candidate_window.cpp';
const source = readFileSync(sourcePath, 'utf8');
const servicePath = 'windows/src/tsf/text_service.cpp';
const service = readFileSync(servicePath, 'utf8');
const sha = bytes => createHash('sha256').update(bytes).digest('hex');
assert(!source.includes('\r') && source.endsWith('\n'));
assert(source.includes('bool CandidateWindow::ensureWindow(HWND owner)'));
if (mode === 'baseline') {
  assert(source.includes('if (revealing && !paint() && !paint()) { hide(); return; }'));
  assert(!source.includes('search_render_diagnostic_runtime_v7.h'));
  assert(!existsSync(out + '/baseline.inc'), 'never overwrite captured baseline');
} else {
  assert(existsSync(out + '/baseline.inc'), 'baseline capture must precede diagnostic overlay');
  assert(source.includes('if (revealing && !diagnosticPaint(1) && !diagnosticPaint(2))'));
  assert(source.includes('search_render_diagnostic_runtime_v7.h'));
}
// Lexical masking only locates braces: every extracted function byte remains
// verbatim production, with SHA and original #line. Comments/strings cannot
// create a false function/brace match. This is not a hand-copied paint model.
function mask(text) {
  const out = text.split('');
  const blank = (a,b) => { for (let n=a;n<b;++n) if(out[n] !== '\n') out[n]=' '; };
  for (let i=0;i<text.length;) {
    if(text.startsWith('//',i)) { let e=text.indexOf('\n',i+2); if(e<0)e=text.length; blank(i,e);i=e;continue; }
    if(text.startsWith('/*',i)) { const e=text.indexOf('*/',i+2);assert(e>=0);blank(i,e+2);i=e+2;continue; }
    if(text.startsWith('R"',i)) { const o=text.indexOf('(',i+2);assert(o>=0&&o-i<=18);const close=')'+text.slice(i+2,o)+'"';const e=text.indexOf(close,o+1);assert(e>=0);blank(i,e+close.length);i=e+close.length;continue; }
    if(text[i]==='"'||text[i]==="'") {
      if(text[i]==="'"&&/[0-9a-f]/i.test(text[i-1]??'')&&/[0-9a-f]/i.test(text[i+1]??'')){++i;continue;}
      const a=i,q=text[i++];let closed=false;
      while(i<text.length){if(text[i]==='\\')i+=2;else if(text[i++]===q){closed=true;break;}}
      assert(closed);blank(a,i);continue;
    }
    ++i;
  }
  return out.join('');
}
const masked = mask(source);
const functions = ['ensureResources', 'paint', 'hide', 'updateAnimation'];
if(mode === 'instrumented') functions.unshift('searchDiagnosticState');
const extracted = functions.map(name => {
  const re = new RegExp('^(?:bool|void|uint32_t) CandidateWindow::'+name+'\\(', 'gm');
  const matches = [...masked.matchAll(re)];assert.equal(matches.length,1,name);
  const start=matches[0].index;const open=masked.indexOf('{',start);assert(open>start);
  let depth=1,end=open+1;
  for(;end<masked.length&&depth;++end){if(masked[end]==='{')++depth;if(masked[end]==='}')--depth;}
  assert.equal(depth,0);const text=source.slice(start,end);
  return {name,text,line:source.slice(0,start).split('\n').length,sha256:sha(text)};
});
const ownerStart = mode === 'baseline' ? '    HWND viewWindow = nullptr;\n' : '    HWND viewWindow = nullptr;\n';
const start = service.indexOf(ownerStart);assert(start>=0&&service.indexOf(ownerStart,start+1)===-1);
const end = service.indexOf('    result.layoutUnavailable = !result.valid && layoutMayRecover;',start);assert(end>start);
const owner = service.slice(start,end);
assert(owner.includes('GetWnd(&viewWindow)') && owner.includes('GetFocus()') && owner.includes('GetAncestor(viewWindow, GA_ROOT)'));
mkdirSync(out,{recursive:true});
const inc = '// GENERATED VERBATIM PRODUCTION FUNCTIONS: '+mode+'\n'+extracted.map(f=>
 `// ${f.name} sha256=${f.sha256}\n#line ${f.line} "${sourcePath}"\n${f.text}\n`).join('\n');
const ownerInc = '// GENERATED VERBATIM OWNER SELECTION: '+mode+'\n#line '+service.slice(0,start).split('\n').length+' "'+servicePath+'"\n'+owner;
writeFileSync(out+'/'+mode+'.inc',inc);
writeFileSync(out+'/'+mode+'-owner.inc',ownerInc);
const evidence={mode,source:sourcePath,sourceSha256:sha(source),functions:extracted.map(({text,...v})=>v),
 service:servicePath,serviceSha256:sha(service),ownerSha256:sha(owner),generatedSha256:sha(inc),
 boundary:'REAL_PRODUCTION_FUNCTION_BYTES_REAL_SDK_SELF_OWNED_HWND_TYPED_COLLABORATOR_FACADES_CONTROLLED_CLOCK_AND_HRESULT_FAULT_SEAMS_NO_SEARCHHOST_NO_PIXEL_CLAIM'};
writeFileSync(out+'/'+mode+'-source-extraction.json',JSON.stringify(evidence,null,2)+'\n');
console.log(JSON.stringify(evidence));
