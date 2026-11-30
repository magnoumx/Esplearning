/* ui02_probe.mjs - deterministic single-step host checks. */
const list = await (await fetch("http://127.0.0.1:9333/json")).json();
const page = list.find(p => p.type === "page");
const ws = new WebSocket(page.webSocketDebuggerUrl);
await new Promise(r => ws.onopen = r);
let id = 1; const pend = new Map();
ws.onmessage = e => { const m = JSON.parse(e.data); if (m.id && pend.has(m.id)) { pend.get(m.id)(m); pend.delete(m.id); } };
const send = (method, params={}) => { const i=id++; ws.send(JSON.stringify({id:i,method,params})); return new Promise(r=>pend.set(i,r)); };
const js = async expression => (await send("Runtime.evaluate", {expression, returnByValue:true, awaitPromise:true})).result?.result?.value;
const sleep = ms => new Promise(r=>setTimeout(r,ms));
const out = {};

const val = (sel, prop="value") => js(`(()=>{const e=document.querySelector(${JSON.stringify(sel)});return e?e[${JSON.stringify(prop)}]:null})()`);

out.cycle0 = await js(`(()=>{const b=document.querySelector('#players button[data-key="vehicle_shape"]');return {label:b.textContent.trim(), value:b.dataset.value}})()`);
await js(`document.querySelector('#players button[data-key="vehicle_shape"]').click()`);
await sleep(800);
out.cycle1 = await js(`(()=>{const b=document.querySelector('#players button[data-key="vehicle_shape"]');return {label:b.textContent.trim(), value:b.dataset.value}})()`);
await js(`chrome.webview.postMessage("get:")`);
await sleep(500);
out.cycleAfterGet = await js(`(()=>{const b=document.querySelector('#players button[data-key="vehicle_shape"]');return {label:b.textContent.trim(), value:b.dataset.value}})()`);

out.box0 = await js(`document.querySelector('#players input[data-key="show_box"]').checked`);
await js(`document.querySelector('#players input[data-key="show_box"]').click()`);
await sleep(800);
out.box1 = await js(`document.querySelector('#players input[data-key="show_box"]').checked`);
await js(`chrome.webview.postMessage("get:")`);
await sleep(500);
out.boxAfterGet = await js(`document.querySelector('#players input[data-key="show_box"]').checked`);

/* Rapid: 9 toggles on show_head (players), then authoritative state must win. */
out.head0 = await js(`document.querySelector('#players input[data-key="show_head"]').checked`);
await js(`(()=>{const e=document.querySelector('#players input[data-key="show_head"]');
  for(let i=0;i<9;i++){e.checked=!e.checked;e.dispatchEvent(new Event("change",{bubbles:true}))}})()`);
await sleep(1200);
await js(`chrome.webview.postMessage("get:")`);
await sleep(500);
out.headAfter = await js(`document.querySelector('#players input[data-key="show_head"]').checked`);

await js(`document.getElementById("save").click()`);
await sleep(900);
out.toasts = await js(`[...document.querySelectorAll("#toasts .toast__t")].map(e=>e.textContent)`);
ws.close();
console.log(JSON.stringify(out, null, 1));
