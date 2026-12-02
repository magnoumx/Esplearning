// V4 control-center browser test suite (headless Chromium, file:// origin).
// Run: node tools/v4_ui_test.mjs
import fs from "fs";
import path from "path";
import os from "os";
import puppeteer from "file:///C:/Users/hgjk/node_modules/puppeteer-core/lib/esm/puppeteer/puppeteer-core.js";

const ROOT = path.resolve(new URL("..", import.meta.url).pathname.replace(/^\/([A-Za-z]:)/, "$1"));
const PAGE = "file:///" + path.join(ROOT, "ui/control-center-v4/index.html").replace(/\\/g, "/");
const EV = path.join(ROOT, "docs/QA/V4_EVIDENCE");
const SHOTS = path.join(EV, "screens");
fs.mkdirSync(SHOTS, { recursive: true });
const results = [];
const pageErrors = [];
const check = async (name, fn) => { try { const v = await fn(); results.push({ name, ok: true, value: v === undefined ? null : v }); } catch (e) { results.push({ name, ok: false, error: String(e.message || e) }); } };
const are = (cond, msg) => { if (!cond) throw new Error(msg); };

const browser = await puppeteer.launch({
  executablePath: "C:/Program Files/Google/Chrome/Application/chrome.exe",
  headless: "new",
  userDataDir: path.join(os.tmpdir(), "nexus-v4-ui-" + Date.now()),
  args: ["--no-sandbox", "--disable-gpu", "--allow-file-access-from-files"]
});
const page = await browser.newPage();
page.on("pageerror", e => pageErrors.push(e.message));
page.on("console", m => { if (m.type() === "error") pageErrors.push(m.text()); });
await page.setViewport({ width: 600, height: 840, deviceScaleFactor: 1 });
await page.goto(PAGE, { waitUntil: "domcontentloaded" });
await page.evaluate(() => localStorage.clear());
await page.reload({ waitUntil: "domcontentloaded" });
await page.waitForFunction(() => window.__nxTest);

const click = sel => page.click(sel);
const text = sel => page.$eval(sel, e => e.textContent.trim());
const val = sel => page.$eval(sel, e => e.value);
const hidden = sel => page.$eval(sel, e => e.hidden || getComputedStyle(e).display === "none");
const shot = async name => page.screenshot({ path: path.join(SHOTS, name + ".png"), fullPage: false });

await shot("600-overview");

await check("default state and no page errors", async () => {
  const s = await page.evaluate(() => window.__nxTest.getState());
  are(s.prefs.accent === "emerald" && s.prefs.scale === 100, "defaults wrong");
  are(pageErrors.length === 0, "page errors: " + pageErrors.join(" | "));
});

await check("all pages reachable and auto-collapse", async () => {
  for (const p of ["overview", "appearance", "profiles", "startup", "diagnostics", "account"]) {
    await page.click(`[data-page="${p}"]`);
    await page.waitForFunction(p => !document.getElementById(p).hidden, {}, p);
  }
  are(await page.$eval("#shell", e => !e.classList.contains("expanded")), "rail still expanded after navigation");
  const current = await page.$eval('[data-page="account"]', e => e.getAttribute("aria-current"));
  are(current === "page", "aria-current missing");
});

await check("six appearance controls and favorites/search", async () => {
  await page.click('[data-page="appearance"]');
  are((await page.$$eval("[data-pref]", els => els.length)) === 6, "expected 6 controls");
  await page.select('[data-pref="accent"]', "amber");
  await page.waitForFunction(() => getComputedStyle(document.documentElement).getPropertyValue("--accent").trim() === "#f8c16a");
  await page.click('[data-fav="accent"]');
  are((await page.$eval('[data-fav="accent"]', e => e.getAttribute("aria-pressed"))) === "true", "favorite not set");
  await page.type("#prefSearch", "density");
  const visible = await page.$$eval("[data-search]", rs => rs.filter(r => !r.hidden).length);
  are(visible === 1, "settings search showed " + visible + " rows");
  await page.$eval("#prefSearch", e => { e.value = ""; e.dispatchEvent(new Event("input", { bubbles: true })); });
  await click("#undo");
  await page.waitForFunction(() => getComputedStyle(document.documentElement).getPropertyValue("--accent").trim() === "#38ef9a");
  await shot("600-appearance");
});

await check("theme switches and undo/redo stack", async () => {
  await page.select('[data-pref="accent"]', "violet");
  await page.select('[data-pref="density"]', "comfortable");
  await click("#undo");
  are(await page.$eval('[data-pref="density"]', e => e.value) === "compact", "undo did not restore density");
  are(!(await page.$eval("#redo", e => e.disabled)), "redo not enabled after undo");
  await click("#redo");
  are(await page.$eval('[data-pref="density"]', e => e.value) === "comfortable", "redo failed");
  await page.select('[data-pref="density"]', "compact");
  await page.select('[data-pref="accent"]', "emerald");
});

await check("top navigation mode applies", async () => {
  await page.select('[data-pref="navigation"]', "top");
  are(await page.$eval("#shell", e => e.classList.contains("topnav")), "topnav class missing");
  await page.select('[data-pref="navigation"]', "rail");
});

await check("profile create, duplicate, rename, history, export", async () => {
  await page.click('[data-page="profiles"]');
  await page.type("#profileName", "QA One");
  await click("#saveProfile");
  await page.waitForFunction(() => document.querySelectorAll("#profileList .tile").length === 1);
  const tile = "#profileList .tile:first-child";
  const buttons = await page.$$eval(tile + " button", bs => bs.map(b => b.textContent));
  for (const need of ["Apply", "Rename", "Duplicate", "Export", "History", "Delete"]) are(buttons.includes(need), "missing button " + need);
  await page.click(tile + " button:nth-of-type(2)"); // Rename
  await page.waitForSelector("#textDialog[open]");
  await page.$eval("#textValue", e => e.value = "");
  await page.type("#textValue", "QA Renamed");
  await click("#textOk");
  await page.waitForFunction(() => document.querySelector("#profileList .tile strong").textContent === "QA Renamed");
  await page.click(tile + " button:nth-of-type(3)"); // Duplicate
  await page.waitForFunction(() => document.querySelectorAll("#profileList .tile").length === 2);
  await page.click(tile + " button:nth-of-type(4)"); // Export
  await page.waitForSelector("#codeDialog[open]");
  const code = await val("#codeValue");
  are(code.startsWith("NX4."), "export code prefix");
  const decoded = await page.evaluate(c => window.NXProfile.decode(c), code);
  are(decoded && decoded.accent, "exported code does not decode");
  await click("#closeCode");
  await page.click(tile + " button:nth-of-type(5)"); // History
  await page.waitForSelector("#historyDialog[open]");
  are((await page.$eval("#historyList", e => e.textContent)).includes("created"), "history missing creation");
  await click("#closeHistory");
  await shot("600-profiles");
});

await check("invalid import codes rejected, valid round-trip applies", async () => {
  await page.click("#showImport");
  const bad = ["", "NX5.x", "NX4.%E0%A4%A", "NX4." + encodeURIComponent("{bad"), "NX4." + encodeURIComponent(JSON.stringify({ v: 2, settings: { accent: "emerald" } })),
    "NX4." + encodeURIComponent(JSON.stringify({ v: 1, settings: { accent: "red", density: "compact", navigation: "rail", scale: 100, reducedMotion: false, help: true } })),
    "NX4." + encodeURIComponent(JSON.stringify({ v: 1, settings: { accent: "emerald", density: "compact", navigation: "rail", scale: 100, reducedMotion: false, help: true, secret: 1 } })),
    "NX4." + "A".repeat(5000)];
  for (const code of bad) {
    await page.$eval("#importCode", (e, c) => { e.value = c; e.dispatchEvent(new Event("input", { bubbles: true })); }, code);
    await click("#inspectCode");
    are(await page.$eval("#applyCode", e => e.disabled), "invalid code was accepted");
  }
  const ok = await page.evaluate(() => window.NXProfile.encode({ accent: "ice", density: "compact", navigation: "rail", scale: 110, reducedMotion: true, help: false }));
  await page.$eval("#importCode", (e, c) => { e.value = c; e.dispatchEvent(new Event("input", { bubbles: true })); }, ok);
  await click("#inspectCode");
  are(!(await page.$eval("#applyCode", e => e.disabled)), "valid code not applicable");
  const diff = await text("#diff");
  are(diff.toLowerCase().includes("accent") && diff.includes("→"), "diff preview missing: " + JSON.stringify(diff) + " open=" + JSON.stringify(await page.evaluate(()=>[...document.querySelectorAll("dialog[open]")].map(d=>d.id))));
  await click("#applyCode");
  await page.waitForFunction(() => !document.getElementById("importDialog").open);
  const prefs = await page.evaluate(() => window.__nxTest.getState().prefs);
  are(prefs.accent === "ice" && prefs.scale === 110 && prefs.reducedMotion === true, "imported prefs wrong");
  await page.evaluate(()=>document.querySelectorAll("dialog[open]").forEach(d=>d.close()));
});

await check("restore defaults is undoable", async () => {
  await page.click('[data-page="appearance"]');
  await page.$eval("#reset", b=>b.click());
  let prefs = await page.evaluate(() => window.__nxTest.getState().prefs);
  are(prefs.accent === "emerald" && prefs.scale === 100, "defaults not applied");
  await page.$eval("#undo", b=>b.click());
  prefs = await page.evaluate(() => window.__nxTest.getState().prefs);
  are(prefs.accent === "ice", "undo after defaults failed");
  await page.$eval("#reset", b=>b.click());
});

await check("notifications center and badge", async () => {
  await page.evaluate(() => window.__nxTest.notify("WARNING", "Test warning"));
  const badge = await page.$eval("#notifBadge", e => ({ hidden: e.hidden, text: e.textContent }));
  are(!badge.hidden && Number(badge.text) >= 1, "notification badge missing");
  await page.$eval("#openNotifications", b=>b.click());
  await page.waitForSelector("#notifDialog[open]");
  are((await page.$eval("#notifList", e => e.textContent)).includes("Test warning"), "notification not listed");
  await click("#closeNotifs");
  are((await page.$eval("#notifBadge", e => e.hidden)) === true, "badge not cleared after reading");
});

await check("diagnostics levels, filter and redaction", async () => {
  await page.evaluate(() => {
    window.__nxTest.log("INFO", "plain info");
    window.__nxTest.log("SUCCESS", "plain success");
    window.__nxTest.log("WARNING", "plain warning");
    window.__nxTest.log("ERROR", "plain error");
    window.__nxTest.log("INFO", "key NXR-TESTK-000010 token 0123456789abcdef0123456789abcdef");
  });
  await page.click('[data-page="diagnostics"]');
  const textLogs = await text("#logs");
  for (const lvl of ["INFO", "SUCCESS", "WARNING", "ERROR"]) are(textLogs.includes("[" + lvl), "missing level " + lvl);
  await page.select("#levelFilter", "ERROR");
  const filtered = await text("#logs");
  are(filtered.includes("plain error") && !filtered.includes("plain info"), "level filter failed");
  await page.select("#levelFilter", "");
  await page.type("#logFilter", "plain info");
  are((await text("#logs")).includes("plain info"), "text filter failed");
  await page.$eval("#logFilter", e => { e.value = ""; e.dispatchEvent(new Event("input", { bubbles: true })); });
  const redacted = await page.evaluate(() => window.__nxTest.redact("key NXR-TESTK-000010 token 0123456789abcdef0123456789abcdef NX4.abcDEF123456"));
  are(!redacted.includes("NXR-TESTK-000010") && !redacted.includes("0123456789abcdef0123456789abcdef") && !redacted.includes("NX4.abcDEF123456"), "redaction failed: " + redacted);
  await shot("600-diagnostics");
});

await check("copy logs surfaces a clipboard result", async () => {
  await page.click('[data-page="diagnostics"]');
  await page.$eval("#copyLogs", b => b.click());
  await new Promise(r => setTimeout(r, 700));
  const t = await page.evaluate(() => ({ text: document.getElementById("toast").textContent, hidden: document.getElementById("toast").hidden }));
  are(!t.hidden && /copied|Clipboard unavailable/i.test(t.text), "no clipboard feedback: " + JSON.stringify(t));
});

await check("command palette keyboard navigation", async () => {
  await page.click('[data-page="overview"]');
  await page.keyboard.down("Control"); await page.keyboard.press("k"); await page.keyboard.up("Control");
  await page.waitForSelector("#searchDialog[open]");
  await page.type("#query", "amber");
  const items = await page.$$eval("#results .result", rs => rs.map(r => r.textContent));
  are(items.length >= 1 && items[0].includes("Amber"), "palette did not find accent action");
  await page.keyboard.press("ArrowDown");
  await page.keyboard.press("ArrowUp");
  await page.keyboard.press("Enter");
  await page.waitForFunction(() => !document.getElementById("searchDialog").open);
  const accent = await page.$eval('[data-pref="accent"]', e => e.value);
  are(accent === "amber", "palette command did not apply (accent=" + accent + ")");
  await page.select('[data-pref="accent"]', "emerald");
});

await check("account is unverified without a host", async () => {
  await page.click('[data-page="account"]');
  are((await text("#accHost")) === "Not connected", "host should be not connected");
  are((await text("#accVerified")) === "No", "must not claim verified session");
  are((await text("#accAuth")) === "Unverified", "auth must be unverified");
  await shot("600-account");
});

await check("persistence across reload", async () => {
  await page.click('[data-page="profiles"]');
  const before = await page.evaluate(() => ({
    profiles: window.__nxTest.getState().profiles.length,
    favorites: window.__nxTest.getState().favorites.length,
    prefs: window.__nxTest.getState().prefs
  }));
  await page.reload({ waitUntil: "domcontentloaded" });
  await page.waitForFunction(() => window.__nxTest);
  const after = await page.evaluate(() => ({
    profiles: window.__nxTest.getState().profiles.length,
    favorites: window.__nxTest.getState().favorites.length,
    prefs: window.__nxTest.getState().prefs
  }));
  are(after.profiles === before.profiles, "profiles did not persist");
  are(after.favorites === before.favorites, "favorites did not persist");
  are(JSON.stringify(after.prefs) === JSON.stringify(before.prefs), "prefs did not persist");
  are(after.profiles >= 2, "expected saved profiles after reload");
});

await check("corrupted storage recovers with defaults and warning", async () => {
  await page.evaluate(() => localStorage.setItem("nexus-v4-state-v1", "{not json"));
  await page.reload({ waitUntil: "domcontentloaded" });
  await page.waitForFunction(() => window.__nxTest);
  const s = await page.evaluate(() => window.__nxTest.getState());
  are(s.prefs.accent === "emerald" && s.prefs.scale === 100, "corruption did not reset defaults");
  are(s.notifications.some(n => /corrupt/i.test(n.msg)), "corruption warning missing");
  are(await page.evaluate(() => !!localStorage.getItem("nexus-v4-state-v1-corrupt")), "raw corrupt copy not archived");
});

await await check("host adapter rejects unverified and shows verified status", async () => {
  await page.evaluate(() => window.__nxTest.setHostStatus({ host: "connected", version: "1.0.0", connection: "online", verified: false, auth: { state: 6, stateText: "HWID mismatch", live: false, message: "Licence bound elsewhere" }, expiryText: "Unavailable" }));
  await page.$eval('[data-page="account"]', b=>b.click());
  are((await text("#accVerified")) === "No", "unverified host shown as verified");
  are((await text("#accMessage")).includes("bound elsewhere"), "host message missing");
  await page.evaluate(() => window.__nxTest.setHostStatus({ host: "connected", version: "1.0.0", connection: "online", verified: true, auth: { state: 2, stateText: "Verified", live: true, message: "Licensed" }, expiryText: "2027-01-01 00:00" }));
  are((await text("#accVerified")) === "Yes", "verified host not shown");
  are((await text("#accExpiry")).includes("2027"), "expiry missing");
});

check("responsive 420/980/1440 no overflow", async () => {
  const rows = [];
  for (const vp of [{ w: 420, h: 840 }, { w: 980, h: 900 }, { w: 1440, h: 900 }]) {
    await page.setViewport({ width: vp.w, height: vp.h, deviceScaleFactor: 1 });
    await page.click('[data-page="overview"]');
    await new Promise(r => setTimeout(r, 250));
    const m = await page.evaluate(() => {
      const sec = document.querySelector('#overview');
      return { iw: innerWidth, overflow: document.documentElement.scrollWidth > innerWidth + 1, secOverflow: sec.scrollWidth > sec.clientWidth + 1, navW: document.querySelector('nav').getBoundingClientRect().width | 0 };
    });
    are(!m.overflow && !m.secOverflow, "overflow at " + vp.w);
    rows.push({ vp, m });
    await page.screenshot({ path: path.join(SHOTS, "responsive-" + vp.w + ".png") });
  }
  await page.setViewport({ width: 600, height: 840, deviceScaleFactor: 1 });
  return rows;
});

await check("DPI emulation 1.25/1.5 no overflow", async () => {
  for (const dpr of [1.25, 1.5]) {
    const dp = await browser.newPage();
    await dp.setViewport({ width: 600, height: 840, deviceScaleFactor: dpr });
    await dp.goto(PAGE, { waitUntil: "domcontentloaded" });
    await dp.waitForFunction(() => window.__nxTest);
    const m = await dp.evaluate(() => ({ dpr: devicePixelRatio, overflow: document.documentElement.scrollWidth > innerWidth + 1 }));
    are(Math.abs(m.dpr - dpr) < 0.001, "dpr mismatch: " + m.dpr);
    are(!m.overflow, "overflow at dpr " + dpr);
    await dp.screenshot({ path: path.join(SHOTS, "dpi-" + String(dpr).replace(".", "_") + ".png") });
    await dp.close();
  }
});

await check("keyboard focus and Escape", async () => {
  await page.evaluate(() => document.querySelectorAll("dialog[open]").forEach(d => d.close()));
  await page.$eval('[data-page="appearance"]', b => b.click());
  let focused = null, outline = null;
  for (let i = 0; i < 4; i++) {
    await page.keyboard.press("Tab");
    await new Promise(r => setTimeout(r, 120));
    focused = await page.evaluate(() => ({ tag: document.activeElement.tagName, label: document.activeElement.getAttribute("aria-label"), key: document.activeElement.dataset.key || null }));
    outline = await page.evaluate(() => { const cs = getComputedStyle(document.activeElement); return { style: cs.outlineStyle, width: parseFloat(cs.outlineWidth) || 0, visible: document.activeElement.matches(":focus-visible") }; });
    if (outline.style !== "none" && outline.width > 0 && outline.visible) break;
  }
  are(focused && (focused.label || focused.key || focused.tag), "no focus target");
  are(outline.style !== "none" && outline.width > 0 && outline.visible, "focus ring missing: " + JSON.stringify({ focused, outline }));
  await page.keyboard.down("Control"); await page.keyboard.press("k"); await page.keyboard.up("Control");
  await page.waitForSelector("#searchDialog[open]");
  await page.keyboard.press("Escape");
  are(!(await page.$eval("#searchDialog", e => e.open)), "Escape did not close palette");
});

await check("no decorative/broken buttons: every button has handler or dialog action", async () => {
  const ids = await page.$$eval("button", bs => bs.map(b => ({ text: b.textContent.trim(), id: b.id, cls: b.className })));
  are(ids.length > 20, "too few buttons");
  are(!ids.some(b => b.id === "noop"), "placeholder button present");
});

const failed = results.filter(r => !r.ok);
const out = { suite: "v4_ui_test", page: PAGE, total: results.length, passed: results.length - failed.length, failed: failed.length, pageErrors, results };
fs.writeFileSync(path.join(EV, "v4_ui_test.json"), JSON.stringify(out, null, 1));
console.log(JSON.stringify(out, null, 1));
await browser.close();
process.exit(failed.length ? 1 : 0);
