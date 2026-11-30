/* ui02_reload_load.mjs - page reload and Save/Load against the real host. */
const list = await (await fetch("http://127.0.0.1:9333/json")).json();
const page = list.find(p => p.type === "page");
const ws = new WebSocket(page.webSocketDebuggerUrl);
await new Promise(r => ws.onopen = r);
let id = 1; const pend = new Map();
ws.onmessage = e => { const m = JSON.parse(e.data); if (m.id && pend.has(m.id)) { pend.get(m.id)(m); pend.delete(m.id); } };
const send = (method, params={}) => { const i=id++; ws.send(JSON.stringify({id:i,method,params})); return new Promise(r=>pend.set(i,r)); };
const js = async expression => {
  const m = await send("Runtime.evaluate", {expression, returnByValue:true, awaitPromise:true});
  return m.result?.exceptionDetails ? {exception:m.result.exceptionDetails.text} : m.result?.result?.value;
};
const sleep = ms => new Promise(r=>setTimeout(r,ms));
const out = {};
const box = () => js(`document.querySelector('#players input[data-key="show_box"]')?.checked`);

/* Save the known state first. */
await js(`chrome.webview.postMessage("set:show_box:1:90001")`);
await sleep(600);
await js(`document.getElementById("save").click()`);
await sleep(900);
out.saved = await box();

/* Load must restore the persisted value after an unsaved flip. */
await js(`document.querySelector('#players input[data-key="show_box"]').click()`);
await sleep(700);
out.afterFlip = await box();
await js(`document.getElementById("load").click()`);
await sleep(1200);
out.afterLoad = await box();

/* Reload the page: hello must re-send state and the control must match cfg. */
await send("Page.enable");
await js(`location.reload()`);
await sleep(3000);
out.afterReload = await js(`({
  href: location.href,
  bridge: typeof chrome?.webview === "object",
  v2: !!document.getElementById("nx-v2"),
  box: document.querySelector('#players input[data-key="show_box"]')?.checked,
  tabs: document.querySelectorAll("#rail [data-tab]").length,
  keyed: document.querySelectorAll("[data-key]").length
})`);
ws.close();
console.log(JSON.stringify(out, null, 1));
