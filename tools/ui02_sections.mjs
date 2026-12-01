/* ui02_sections.mjs - per-section inventory + functional smoke on the real host.
 * Runs inside the shipping WebView2 page via CDP. Writes nothing itself; the
 * caller redirects stdout to docs/ui/evidence/ui-02/sections-*.json.
 */
const list = await (await fetch("http://127.0.0.1:9333/json")).json();
const page = list.find(p => p.type === "page");
if (!page) { console.log(JSON.stringify({ error: "no page" })); process.exit(1); }
const ws = new WebSocket(page.webSocketDebuggerUrl);
await new Promise(r => ws.onopen = r);
let id = 1; const pend = new Map();
ws.onmessage = e => { const m = JSON.parse(e.data); if (m.id && pend.has(m.id)) { pend.get(m.id)(m); pend.delete(m.id); } };
const send = (method, params = {}) => { const i = id++; ws.send(JSON.stringify({ id: i, method, params })); return new Promise(r => pend.set(i, r)); };
const js = async expression => {
  const m = await send("Runtime.evaluate", { expression, returnByValue: true, awaitPromise: true });
  return m.result?.exceptionDetails ? { exception: m.result.exceptionDetails.text } : m.result?.result?.value;
};
const sleep = ms => new Promise(r => setTimeout(r, ms));
const tabs = ["players", "labels", "loot", "world", "aim", "radar", "colors", "environment", "rcs", "risky"];
const out = { tabs: {} };
for (const t of tabs) {
  await js(`document.querySelector('#rail [data-tab="${t}"]').click()`);
  const inv = await js(`(()=>{
    const sec=document.getElementById(${JSON.stringify(t)});
    const keys=[...sec.querySelectorAll('[data-key]')].map(e=>e.dataset.key);
    const ranges=[...sec.querySelectorAll('input[type=range]')].map(e=>e.dataset.key);
    const boxes=[...sec.querySelectorAll('input[type=checkbox]')].map(e=>e.dataset.key);
    const cycles=[...sec.querySelectorAll('button[data-key]')].map(e=>e.dataset.key);
    const colors=[...sec.querySelectorAll('input[data-color]')].map(e=>e.dataset.color);
    const binds=[...sec.querySelectorAll('[data-bind]')].map(e=>e.dataset.bind);
    return {keys, ranges, boxes, cycles, colors, binds};
  })()`);
  const smoke = {};
  if (inv.boxes?.length) {
    const k = inv.boxes[0];
    smoke.box = await js(`(()=>{const e=document.querySelector('#${t} input[data-key="${k}"]');
      const before=e.checked; e.click(); return {key:"${k}", before};})()`);
    await sleep(350);
    smoke.box.after = await js(`document.querySelector('#${t} input[data-key="${k}"]').checked`);
  }
  if (inv.ranges?.length) {
    const k = inv.ranges[0];
    smoke.range = await js(`(()=>{const e=document.querySelector('#${t} input[data-key="${k}"]');
      const before=e.value; const mid=String(Math.round((Number(e.min)+Number(e.max))/2));
      e.value=mid; e.dispatchEvent(new Event("input",{bubbles:true})); e.dispatchEvent(new Event("change",{bubbles:true}));
      return {key:"${k}", before, set:mid};})()`);
    await sleep(350);
    smoke.range.after = await js(`document.querySelector('#${t} input[data-key="${k}"]').value`);
  }
  if (inv.cycles?.length) {
    const k = inv.cycles[0];
    smoke.cycle = await js(`(()=>{const b=document.querySelector('#${t} button[data-key="${k}"]');
      const before=b.textContent.trim(); b.click(); return {key:"${k}", before};})()`);
    await sleep(350);
    smoke.cycle.after = await js(`document.querySelector('#${t} button[data-key="${k}"]').textContent.trim()`);
  }
  if (inv.colors?.length) {
    const c = inv.colors[0];
    smoke.color = await js(`(()=>{const e=document.querySelector('#${t} input[data-color="${c}"]');
      const before=e.value; e.value="#336699"; e.dispatchEvent(new Event("input",{bubbles:true}));
      e.dispatchEvent(new Event("change",{bubbles:true})); return {index:"${c}", before};})()`);
    await sleep(300);
    smoke.color.after = await js(`document.querySelector('#${t} input[data-color="${c}"]').value`);
  }
  out.tabs[t] = { inventory: inv, smoke };
}
await js(`chrome.webview.postMessage("get:")`);
await sleep(600);
await js(`document.getElementById("save").click()`);
await sleep(900);
out.toast = await js(`[...document.querySelectorAll("#toasts .toast__t")].map(e=>e.textContent)`);
ws.close();
console.log(JSON.stringify(out, null, 1));
