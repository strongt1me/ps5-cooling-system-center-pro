// Host test (21.12.2026): messages of the browser interface that hide themselves after 5 s, the bar while the console reads a package in, the
// Kraken Mount page while it rests, is switched off and runs (28.12.2026), and what the page sends for a profile picture (30.12.2026).
// Needs Python 3, Node 22+ and Edge or Chromium (BROWSER=path):  node test/webcards/run.mjs [--shots <folder>]
import { spawn } from "node:child_process";
import { mkdtempSync, writeFileSync, existsSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, dirname } from "node:path";
import { fileURLToPath } from "node:url";
const repo = join(dirname(fileURLToPath(import.meta.url)), "..", "..");
const at = process.argv.indexOf("--shots"), shots = at > 0 ? process.argv[at + 1] : "";
const port = 9000 + Math.floor(Math.random() * 400), dbg = port + 500;
const browser = process.env.BROWSER || ["C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe", "/usr/bin/chromium", "/usr/bin/google-chrome"].find(existsSync);
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const srv = spawn(process.env.PYTHON || (process.platform === "win32" ? "python" : "python3"), ["-X", "utf8", join(repo, "tools/demo/demo_server.py"), "--port", String(port)], { stdio: "ignore" });
const br = spawn(browser, ["--headless=new", `--remote-debugging-port=${dbg}`, `--user-data-dir=${mkdtempSync(join(tmpdir(), "webcards-"))}`, "--no-first-run", ...(process.platform === "win32" ? [] : ["--no-sandbox"]), "--window-size=1540,900", "about:blank"], { stdio: "ignore" });
let bad = 0, good = 0;
const is = (name, ok, more = "") => { if (ok) good++; else { bad++; console.log(`FAIL ${name}: ${more}`); } };
/* the answers of the app that the test sets itself */
const STUB = () => {
  window.MOCK = {};
  const real = window.fetch;
  window.fetch = (u, o) => {
    const p = String(u && u.url ? u.url : u).replace(/^https?:\/\/[^/]+/, "").split("?")[0], m = window.MOCK[p];
    return m ? Promise.resolve(new Response(JSON.stringify(typeof m === "function" ? m(u, o) : m), { status: 200, headers: { "Content-Type": "application/json" } })) : real(u, o);
  };
};
try {
  let ws;
  for (let i = 0; i < 60 && !ws; i++) { await sleep(250); try { const l = await (await fetch(`http://127.0.0.1:${dbg}/json`)).json(); ws = l.find((t) => t.type === "page").webSocketDebuggerUrl; await fetch(`http://127.0.0.1:${port}/`); } catch { ws = null; } }
  const sock = new WebSocket(ws); await new Promise((r) => { sock.onopen = r; });
  let id = 0; const wait = new Map();
  sock.onmessage = (m) => { const d = JSON.parse(m.data); if (wait.has(d.id)) { wait.get(d.id)(d); wait.delete(d.id); } };
  const cdp = (method, params = {}) => new Promise((r) => { const n = ++id; wait.set(n, r); sock.send(JSON.stringify({ id: n, method, params })); });
  const ev = async (expression) => { const r = (await cdp("Runtime.evaluate", { expression, awaitPromise: true, returnByValue: true })).result; if (r.exceptionDetails) throw new Error(JSON.stringify(r.exceptionDetails).slice(0, 400)); return r.result.value; };
  const until = async (x, ms = 15000) => { for (let t = 0; t < ms; t += 100) { if (await ev(x).catch(() => false)) return t; await sleep(100); } return -1; };
  const shot = async (n) => { if (shots) writeFileSync(join(shots, `${n}.png`), Buffer.from((await cdp("Page.captureScreenshot", { format: "png" })).result.data, "base64")); };
  await cdp("Page.enable");
  let script = "";
  const open = async (clicks, mock) => {
    if (script) await cdp("Page.removeScriptToEvaluateOnNewDocument", { identifier: script });
    // the page in German whatever the browser speaks: the texts below are German, the browser on GitHub is English (23.12.2026)
    script = (await cdp("Page.addScriptToEvaluateOnNewDocument", { source: `try { localStorage.setItem("lang", "de"); } catch (e) {} (${STUB})(); Object.assign(window.MOCK, ${mock});` })).result.identifier;
    await cdp("Page.navigate", { url: "about:blank" }); await sleep(200);
    await cdp("Page.navigate", { url: `http://127.0.0.1:${port}/` });
    await until("document.readyState === 'complete' && !!document.querySelector('.tab[data-page=files]')"); await sleep(1500);
    for (const s of clicks) { await ev(`document.querySelector(${JSON.stringify(s)}).click(); 0`); await sleep(500); }
  };
  const TAB = (p) => `.tab[data-page="${p}"]`, PKG = "#gm-tab-pkg";
  const shown = (s) => `(() => { const e = document.querySelector(${JSON.stringify(s)}); return !!e && !e.hidden && e.offsetParent !== null; })()`;
  const text = (s) => ev(`(document.querySelector(${JSON.stringify(s)}) || {}).innerText || ""`);
  const FM = (more) => `{ "/api/v1/files/job": () => { window.born ??= Date.now(); return { ok: true, state: "done", active: false, kind: "delete", dest: "", from: "/data", current: "", error: "", note: "", percent: 100, bytes_total: 512000, bytes_done: 512000, files_total: 1, files_done: 1, folders_total: 0, folders_done: 0, items: 1, items_done: 1, skipped: 0, rate_bps: 0, eta_s: 0, elapsed_s: 1, finished_ago_s: Math.floor((Date.now() - born) / 1000), ...${more} }; } }`;

  /* a finished delete goes by itself, and stays away when the page is opened again */
  const files = async (more) => { await open([TAB("files")], FM(more)); return until(shown("#fm-job"), 20000); };
  is("the finished message is shown", (await files("{}")) >= 0);
  await shot("fertig");
  await sleep(3000); is("still there after 3 s", await ev(shown("#fm-job")));
  const gone = await until(`!${shown("#fm-job")}`, 6000); is("gone after 5 s", gone >= 0 && gone < 4500, String(gone));
  for (const p of ["cooling", "files"]) { await ev(`document.querySelector(${JSON.stringify(TAB(p))}).click(); 0`); await sleep(1300); }
  is("it does not come back with the page", !(await ev(shown("#fm-job"))));
  is("a failed one is shown", (await files('{ state: "failed", error: "Kein Platz." }')) >= 0);
  await sleep(7500); is("a failed one stays", await ev(shown("#fm-job")));
  await ev("document.querySelector('#fm-jobhide').click(); 0"); is("until it is hidden by hand", !(await ev(shown("#fm-job"))));

  /* the package installation */
  const JOB = (more) => `{ "/api/v1/packages/install/job": () => ({ ok: true, state: "starting", seq: 7, active: true, can_cancel: true, cancelling: false, direct: false, blind: false, started: false, verified: false, phase: "Die Konsole liest das Paket", name: "Testpaket", version: "01.00", bytes_total: 212315237113, bytes_done: 0, bytes_sent: 114512716, index_total: 381709049, index_read: 114512715, percent: 0, remain_s: 0, system_status: "", attempt: 1, error: "", error_code: "", note: "", elapsed_s: 100, finished_ago_s: -1, ...${more} }) }`;
  const pkg = async (more) => { await open([TAB("games"), PKG], JOB(more)); await until(shown("#pk-inst-card"), 20000); await sleep(300); return (await text("#pk-inst")).replace(/\s+/g, " "); };
  let t = await pkg("{}"); await shot("einlesen");
  is("the bar shows how much is read in", /· 30 %/.test(t) && /109 MB von 364 MB eingelesen/.test(t) && /noch etwa/.test(t), t);
  is("the width of the bar", (await ev("document.querySelector('#pk-inst .cp-bar div').style.width")) === "30%");
  t = await pkg("{ index_total: 0, index_read: 0 }");
  is("without a known size there is no 0 %", /Die Konsole liest das Paket/.test(t) && !/%/.test(t) && /seit/.test(t), t);
  t = await pkg('{ state: "installing", phase: "Die Konsole installiert", percent: 12, bytes_done: 25477828453, system_status: "transferring", remain_s: 600 }');
  is("the installation itself as before", /· 12 %/.test(t) && /24 GB von 198 GB/.test(t), t);
  t = await pkg('{ state: "cancelled", active: false, finished_ago_s: 1 }');
  is("a cancelled one is shown", await ev(shown("#pk-inst-card")), t);
  is("and goes by itself", (await until(`!${shown("#pk-inst-card")}`, 8000)) >= 0);
  t = await pkg('{ state: "failed", active: false, finished_ago_s: 1, error: "Fehler X" }');
  await sleep(6500); is("a failed one stays", await ev(shown("#pk-inst-card")), t);

  /* no game backed up: the page says what belongs there and where the saved data is */
  await open([TAB("games"), "#gm-tab-bk"], '{ "/api/v1/library/backups": { ok: true, backups: [] } }');
  is("no backups: says so", (await until("/Noch keine Spiele gesichert/.test(document.querySelector('#bk-sub').textContent)", 20000)) >= 0);
  t = await text("#bk-list"); await shot("sicherungen");
  is("no backups: names the tab of the saved data", /ganze Spiele/.test(t) && /Reiter „Spielstände“/.test(t), t);

  /* Kraken Mount: only the built-in one (no download, 27.12.2026), and a copy that rests is neither "off" nor "starting" (0.6.4, 28.12.2026) */
  const KR = (more) => `{ "/api/v1/kraken": { ok: true, embedded_version: "0.6.4", start_version: "0.6.4", autostart: true, running: false, stopping: false, ...${more} } }`;
  const kraken = async (mock) => { await open([TAB("games"), "#gm-tab-fpkg"], mock); return until(`/eingebaut|läuft/.test((document.querySelector("#fp-sub") || {}).textContent || "")`, 20000); };
  const pane = () => text("#gm-pane-fpkg");
  /* what the page says about the state now (the text above it names "ausgeschaltet" and "startet" for every state) */
  const said = async () => [await text("#fp-sub"), await text("#fp-note"), await text("#fp-roots")].join(" | ");
  const noLoad = async (name) => {
    is(`${name}: no button to load another version`, !(await ev(`!!document.querySelector("#fp-fetch, #fp-prog, #fp-fetch-res")`)));
    is(`${name}: nothing about GitHub`, !/GitHub|herunterladen|Neue Fassung/.test(await pane()), await pane());
  };
  is("resting: the page is there", (await kraken(KR("{ starting: true, resting: true }"))) >= 0);
  t = await text("#fp-sub"); await shot("kraken-ruht");
  is("resting: the line says so", /^ruht \(Ruhemodus\) · eingebaut: 0\.6\.4$/.test(t.trim()), t);
  t = await text("#fp-note");
  is("resting: the note says what it does and the way out", /Kraken Mount ruht/.test(t) && /zehn Sekunden nach dem Aufwachen/.test(t) && /Seite „Payloads“ beenden/.test(t), t);
  is("resting: neither off nor starting", !/ausgeschaltet|startet/.test(await said()), await said());
  is("resting: the list waits for its answer, it does not call it off", /Sobald Kraken Mount wieder antwortet/.test(await pane()) && !/Sobald Kraken Mount läuft/.test(await pane()));
  is("resting: the switch is on", await ev(`document.querySelector("#fp-on").checked`));
  is("resting: the buttons that need it look switched off, all three alike", (await ev(`["#fp-scan", "#fp-rebuild-all", "#fp-open"].map((s) => getComputedStyle(document.querySelector(s)).opacity).join()`)) === "0.45,0.45,0.45");
  is("resting: nothing about folders of a switched-off one", (await text("#fp-roots")).trim() === "", await text("#fp-roots"));
  await noLoad("resting");
  is("starting: the page is there", (await kraken(KR("{ starting: true, resting: false }"))) >= 0);
  t = await text("#fp-sub");
  is("starting: the line says so", /^startet gleich … · eingebaut: 0\.6\.4$/.test(t.trim()), t);
  is("starting: the note", /Kraken Mount startet\. Das dauert einige Sekunden\./.test(await text("#fp-note")));
  is("starting: not switched off", !/ausgeschaltet/.test(await said()), await said());
  is("off: the page is there", (await kraken(KR("{ autostart: false, starting: false, resting: false }"))) >= 0);
  t = await text("#fp-sub"); await shot("kraken-aus");
  is("off: the line says so", /^ausgeschaltet · eingebaut: 0\.6\.4$/.test(t.trim()), t);
  is("off: the switch is off", !(await ev(`document.querySelector("#fp-on").checked`)));
  is("off: the note and the folders", /Kraken Mount ist ausgeschaltet\. Einschalten/.test(await text("#fp-note")) && /trägt beim ersten Start den Ordner Kraken-Games ein/.test(await text("#fp-roots")));
  await noLoad("off");
  is("running: the page is there", (await kraken("{}")) >= 0);          /* the answer of the demo: it runs */
  t = await text("#fp-sub"); await shot("kraken-laeuft");
  is("running: the line says so", /^läuft · Version 0\.6\.4 · \d+ Spiele? auf den Laufwerken$/.test(t.trim()), t);
  is("running: the switch is on", await ev(`document.querySelector("#fp-on").checked`));
  is("running: the buttons can be pressed", (await ev(`["#fp-scan", "#fp-rebuild-all", "#fp-open"].map((s) => getComputedStyle(document.querySelector(s)).opacity).join()`)) === "1,1,1");
  await noLoad("running");

  /* a profile picture: the files the page really sends, and that none of them makes the profile look officially verified */
  await open([TAB("profile")], `{ "/api/v1/profile/avatar/file": (u, o) => { (window.sent ??= {})[new URL(u, location.href).searchParams.get("name")] = o.body; return { ok: true }; },
    "/api/v1/profile/avatar/apply": () => { window.applied = true; return { ok: true, copied: Object.keys(window.sent).length }; } }`);
  is("picture: the built-in ones are there", (await until(`!!document.querySelector("#av-gallery .av-thumb")`)) >= 0);
  await ev(`document.querySelector("#av-gallery .av-thumb").click(); 0`);
  is("picture: one is chosen", (await until(`!!document.querySelector('#av-gallery .av-thumb[aria-pressed="true"]')`)) >= 0);
  await ev(`document.querySelector("#av-apply").click(); 0`);
  is("picture: it is applied", (await until("window.applied === true", 20000)) >= 0, await text("#av-status"));
  const names = await ev(`Object.keys(window.sent || {}).sort().join()`);
  is("picture: eleven files", names.split(",").length === 11 && /online\.json/.test(names), names);
  const own = JSON.parse(await ev(`new TextDecoder().decode((window.sent || {})["online.json"] || new Uint8Array([123, 125]))`));
  is("picture: no tick of a verified profile", own.isOfficiallyVerified === "false", JSON.stringify(own.isOfficiallyVerified));
} catch (e) { bad++; console.log("FAIL", e.stack || e); }
finally { br.kill(); srv.kill(); }
console.log(`webcards: ${good} ok, ${bad} failed`);
process.exit(bad ? 1 : 0);
