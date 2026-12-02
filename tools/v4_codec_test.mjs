// Unit tests for the pure NX4 appearance-profile codec.
// Run: node tools/v4_codec_test.mjs
import fs from "fs";
import vm from "vm";
import assert from "assert";

const src = fs.readFileSync(new URL("../ui/control-center-v4/profile-codec.js", import.meta.url), "utf8");
const sandbox = { window: {}, globalThis: {} };
sandbox.window = sandbox;
vm.createContext(sandbox);
vm.runInContext(src, sandbox, { filename: "profile-codec.js" });
const C = sandbox.NXProfile;
assert(C, "codec did not expose NXProfile");

const results = [];
function test(name, fn) {
  try { fn(); results.push({ name, ok: true }); }
  catch (e) { results.push({ name, ok: false, error: String(e.message || e) }); }
}
function rejects(code, label) {
  const fn = typeof code === "function" ? code : () => C.decode(code);
  assert.throws(fn, undefined, label);
}

test("defaults are complete and frozen", () => {
  assert.deepStrictEqual(Object.keys(C.defaults).sort(), ["accent", "density", "help", "navigation", "reducedMotion", "scale"]);
  assert(Object.isFrozen(C.defaults));
});
test("round-trip keeps every supported value", () => {
  const variants = [
    { accent: "emerald", density: "compact", navigation: "rail", scale: 100, reducedMotion: false, help: true },
    { accent: "ice", density: "comfortable", navigation: "top", scale: 90, reducedMotion: true, help: false },
    { accent: "violet", density: "compact", navigation: "top", scale: 120, reducedMotion: false, help: false },
    { accent: "amber", density: "comfortable", navigation: "rail", scale: 110, reducedMotion: true, help: true }
  ];
  for (const v of variants) assert.strictEqual(JSON.stringify(C.decode(C.encode(v))), JSON.stringify(v));
});
test("code has NX4 prefix and only the six keys", () => {
  const code = C.encode({ ...C.defaults, accent: "violet" });
  assert(code.startsWith("NX4."));
  const payload = JSON.parse(decodeURIComponent(code.slice(4)));
  assert.deepStrictEqual(Object.keys(payload).sort(), ["settings", "v"]);
  assert.deepStrictEqual(Object.keys(payload.settings).sort(), Object.keys(C.defaults).sort());
});
test("unknown version rejected", () => rejects("NX4." + encodeURIComponent(JSON.stringify({ v: 2, settings: C.defaults })), "v2"));
test("extra top-level key rejected", () => rejects("NX4." + encodeURIComponent(JSON.stringify({ v: 1, settings: C.defaults, secret: "x" })), "extra"));
test("extra setting key rejected", () => rejects("NX4." + encodeURIComponent(JSON.stringify({ v: 1, settings: { ...C.defaults, game_speed: 2 } })), "setting"));
test("missing setting key rejected", () => { const s = { ...C.defaults }; delete s.help; rejects("NX4." + encodeURIComponent(JSON.stringify({ v: 1, settings: s })), "missing"); });
test("invalid accent rejected", () => rejects(() => C.encode({ ...C.defaults, accent: "red" }), "accent"));
test("invalid scale rejected", () => rejects(() => C.encode({ ...C.defaults, scale: 125 }), "scale"));
test("non-boolean rejected", () => rejects(() => C.encode({ ...C.defaults, help: 1 }), "bool"));
test("malformed URI/JSON rejected", () => { rejects("NX4.%E0%A4%A", "uri"); rejects("NX4." + encodeURIComponent("{oops"), "json"); });
test("oversized code rejected", () => rejects("NX4." + "A".repeat(5000), "size"));
test("non-NX4 and empty rejected", () => { rejects("", "empty"); rejects("NX5.x", "prefix"); });
test("prototype keys are not accepted as settings", () => { const s = Object.create(null); Object.assign(s, C.defaults); Object.defineProperty(s, "extra", { value: 1, enumerable: true }); assert.throws(() => C.validate(s), undefined, "proto"); });
test("validate does not mutate input", () => { const input = { ...C.defaults, accent: "ice" }; const copy = { ...input }; C.validate(input); assert.deepStrictEqual(input, copy); });

const failed = results.filter(r => !r.ok);
const out = { suite: "v4_codec_test", total: results.length, passed: results.length - failed.length, failed: failed.length, results };
fs.mkdirSync("docs/QA/V4_EVIDENCE", { recursive: true });
fs.writeFileSync("docs/QA/V4_EVIDENCE/v4_codec_test.json", JSON.stringify(out, null, 1));
console.log(JSON.stringify(out, null, 1));
process.exit(failed.length ? 1 : 0);
