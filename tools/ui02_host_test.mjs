/* ui02_host_test.mjs - drive the real WebView2 menu through CDP.
 *
 * The host exposes 127.0.0.1:9333 only when <home>\Nexus.ini has
 * [ui] webview_debug=1. Every step below talks to the shipping page running
 * inside RobRunPort.exe, not to a browser copy.
 */
const base = "http://127.0.0.1:9333";
const list = await (await fetch(base + "/json")).json();
const page = list.find(p => p.type === "page");
if (!page) { console.log(JSON.stringify({ error: "no page" })); process.exit(1); }

const ws = new WebSocket(page.webSocketDebuggerUrl);
await new Promise(r => ws.onopen = r);
let nextId = 1;
const pending = new Map();
ws.onmessage = e => {
  const m = JSON.parse(e.data);
  if (m.id && pending.has(m.id)) { pending.get(m.id)(m); pending.delete(m.id); }
};
function send(method, params = {}) {
  const id = nextId++;
  ws.send(JSON.stringify({ id, method, params }));
  return new Promise(r => pending.set(id, r));
}
async function js(expression) {
  const m = await send("Runtime.evaluate", { expression, returnByValue: true, awaitPromise: true });
  if (m.result?.exceptionDetails) return { exception: m.result.exceptionDetails.text };
  return m.result?.result?.value;
}
const sleep = ms => new Promise(r => setTimeout(r, ms));
const out = {};

out.identity = await js(`({
  href: location.href,
  ready: document.readyState,
  bridge: typeof chrome?.webview === "object",
  v2: !!document.getElementById("nx-v2"),
  title: document.title,
  tabs: document.querySelectorAll("#rail [data-tab]").length,
  keyed: document.querySelectorAll("[data-key]").length,
  unique: new Set([...document.querySelectorAll("[data-key]")].map(e=>e.dataset.key)).size,
  colors: document.querySelectorAll("[data-color]").length,
  binds: document.querySelectorAll("[data-bind]").length
})`);

out.playersKeys = await js(`[...document.querySelectorAll("#players [data-key]")].map(e=>e.dataset.key)`);

/* A: one checkbox through the real host, then Save to persist. */
out.toggleStart = await js(`(()=>{const e=document.querySelector('#players input[data-key="show_box"]');return e.checked})()`);
await js(`document.querySelector('#players input[data-key="show_box"]').click()`);
await sleep(600);
out.toggleAfterClick = await js(`document.querySelector('#players input[data-key="show_box"]').checked`);
await js(`document.getElementById("save").click()`);
await sleep(900);
out.toastsAfterSave = await js(`[...document.querySelectorAll("#toasts .toast__t")].map(e=>e.textContent)`);

/* B: rapid alternating toggles (9 clicks -> final state must equal parity). */
out.rapidBefore = await js(`document.querySelector('#players input[data-key="show_head"]').checked`);
await js(`(()=>{const e=document.querySelector('#players input[data-key="show_head"]');
  for(let i=0;i<9;i++){e.checked=!e.checked;e.dispatchEvent(new Event("change",{bubbles:true}))}})()`);
await sleep(900);
out.rapidAfter = await js(`document.querySelector('#players input[data-key="show_head"]').checked`);
await js(`document.getElementById("save").click()`);
await sleep(900);

/* C: range in display units (metres -> host centimetres). */
out.rangeBefore = await js(`document.querySelector('#players input[data-key="max_distance"]').value`);
await js(`(()=>{const e=document.querySelector('#players input[data-key="max_distance"]');
  e.value="150"; e.dispatchEvent(new Event("input",{bubbles:true}));
  e.dispatchEvent(new Event("change",{bubbles:true}))})()`);
await sleep(600);
out.rangeAfter = await js(`document.querySelector('#players input[data-key="max_distance"]').value`);
await js(`document.getElementById("save").click()`);
await sleep(900);

/* D: cycle selector (vehicle_shape 0..2). */
out.cycleBefore = await js(`document.querySelector('#players button[data-key="vehicle_shape"]').textContent.trim()`);
await js(`document.querySelector('#players button[data-key="vehicle_shape"]').click()`);
await sleep(600);
out.cycleAfter = await js(`document.querySelector('#players button[data-key="vehicle_shape"]').textContent.trim()`);
await js(`document.getElementById("save").click()`);
await sleep(900);

/* E: rejected write must toast and leave UI on the stored value. */
await js(`chrome.webview.postMessage("set:no_such_key:1:424242")`);
await sleep(700);
out.toastAfterBadKey = await js(`[...document.querySelectorAll("#toasts .toast__t")].map(e=>e.textContent)`);

/* F: page screenshot for the evidence folder. */
const shot = await send("Page.captureScreenshot", { format: "png" });
out.screenshotBytes = shot.result?.data?.length || 0;
if (shot.result?.data) {
  const fs = await import("node:fs");
  fs.writeFileSync("C:/Users/hgjk/Downloads/podkladka/podkladka/docs/ui/evidence/ui-02/host-players-after-save.png",
    Buffer.from(shot.result.data, "base64"));
}

ws.close();
console.log(JSON.stringify(out, null, 1));
