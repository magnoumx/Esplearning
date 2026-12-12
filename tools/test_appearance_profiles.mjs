// Exercise the actual standalone profile validator/codec without a browser.
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import vm from 'node:vm';
const source = readFileSync(new URL('../design-preview/appearance.js', import.meta.url), 'utf8');
const start = source.indexOf('const defaults =');
const end = source.indexOf('let profile =');
const codecStart = source.indexOf('function encode(');
const codecEnd = source.indexOf('let dialogMode =');
assert.ok(start >= 0 && end > start && codecStart >= 0 && codecEnd > codecStart, 'Profile test seam changed');
const context = vm.createContext({TextEncoder,TextDecoder,atob,btoa});
vm.runInContext(source.slice(start,end) + source.slice(codecStart,codecEnd), context);
const run = (code) => vm.runInContext(code, context);
let checks = 0;
for (const name of ['classic','minimal','contrast']) {
  assert.equal(run(`JSON.stringify(decode(encode(presets.${name}))) === JSON.stringify(presets.${name})`), true);
  ++checks;
}
assert.equal(run(`JSON.stringify(validate(Object.fromEntries(Object.entries(defaults).reverse()))) === JSON.stringify(defaults)`), true);
++checks;
for (const patch of [
  {sessionToken:'test-only'}, {deviceId:'test-only'}, {password:'test-only'}, {enabled:true},
  {version:2}, {size:11}, {size:19}, {size:'14'}, {stroke:1.2}, {opacity:39}, {opacity:96},
  {font:'url(invalid)'}, {accent:'red'}, {accent:'#000000;display:none'}, {name:'true'},
  {density:'unknown'}, {label:{x:65,y:0}}, {label:{x:0,y:-8}}, {label:{x:3,y:0}},
  {label:{x:0,y:0,extra:true}}, {label:null}
]) {
  context.patch = patch;
  assert.throws(() => run('validate({...defaults,...patch})'));
  ++checks;
}
for (const value of ['not-a-code','NXA2.aaa','NXA1.!!!!','NXA1.' + 'A'.repeat(8200)]) {
  context.code = value;
  assert.throws(() => run('decode(code)'));
  ++checks;
}
context.code = 'NXA1.' + btoa(String.fromCharCode(0xff,0xff));
assert.throws(() => run('decode(code)'));
++checks;
context.code = 'NXA1.' + btoa(JSON.stringify({...JSON.parse(run('JSON.stringify(defaults)')),sessionToken:'test-only'}));
assert.throws(() => run('decode(code)'));
++checks;
assert.equal(run('decode(encode(defaults)).accent'), '#22c55e'); ++checks;
console.log(`PASS ${checks} appearance validation/codec checks; unsupported private fields rejected`);
const html = readFileSync(new URL('../design-preview/nexus-appearance.html',import.meta.url),'utf8');
const ids = [...html.matchAll(/\bid="([^"]+)"/g)].map(match=>match[1]);
assert.equal(ids.length,new Set(ids).size,'Duplicate DOM IDs disconnect controls from their handlers');
for (const target of [...html.matchAll(/\b(?:for|aria-controls|aria-labelledby)="([^"]+)"/g)].map(match=>match[1])) {
  for (const id of target.split(/\s+/)) assert.ok(ids.includes(id),`Missing referenced control: ${id}`);
}
console.log(`PASS ${ids.length} unique DOM IDs and associated controls`);
