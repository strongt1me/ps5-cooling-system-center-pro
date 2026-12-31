// Host test (21.12.2026): messages of the browser interface that hide themselves after 5 s, the bar while the console reads a package in, the
// Kraken Mount page while it rests, is switched off and runs (28.12.2026), and what the page sends for a profile picture (30.12.2026).
// Then (30.12.2026): payload profiles, the text editor, the choice of a target and the dump settings, where typed or changed things got lost.
// Needs Python 3, Node 22+ and Edge or Chromium (BROWSER=path):  node test/webcards/run.mjs [--shots <folder>] [--part 1|2]
import { spawn } from "node:child_process";
import { mkdtempSync, writeFileSync, existsSync, readFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, dirname } from "node:path";
import { fileURLToPath } from "node:url";
const repo = join(dirname(fileURLToPath(import.meta.url)), "..", "..");
const at = process.argv.indexOf("--shots"), shots = at > 0 ? process.argv[at + 1] : "";
const pt = process.argv.indexOf("--part"), part = pt > 0 ? Number(process.argv[pt + 1]) : 0;       /* the two halves can run side by side */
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
  // up to a minute: the first browser start on a cold machine took over 15 s (31.12.2026)
  for (let i = 0; i < 240 && !ws; i++) { await sleep(250); try { const l = await (await fetch(`http://127.0.0.1:${dbg}/json`)).json(); ws = l.find((t) => t.type === "page").webSocketDebuggerUrl; await fetch(`http://127.0.0.1:${port}/`); } catch { ws = null; } }
  if (!ws) throw new Error("the browser did not start within a minute");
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

  if (part !== 2) {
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
  const KR = (more) => `{ "/api/v1/kraken": { ok: true, embedded_version: "0.6.5", start_version: "0.6.5", autostart: true, running: false, stopping: false, ...${more} } }`;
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
  is("resting: the line says so", /^ruht \(Ruhemodus\) · eingebaut: 0\.6\.5$/.test(t.trim()), t);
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
  is("starting: the line says so", /^startet gleich … · eingebaut: 0\.6\.5$/.test(t.trim()), t);
  is("starting: the note", /Kraken Mount startet\. Das dauert einige Sekunden\./.test(await text("#fp-note")));
  is("starting: not switched off", !/ausgeschaltet/.test(await said()), await said());
  is("off: the page is there", (await kraken(KR("{ autostart: false, starting: false, resting: false }"))) >= 0);
  t = await text("#fp-sub"); await shot("kraken-aus");
  is("off: the line says so", /^ausgeschaltet · eingebaut: 0\.6\.5$/.test(t.trim()), t);
  is("off: the switch is off", !(await ev(`document.querySelector("#fp-on").checked`)));
  is("off: the note and the folders", /Kraken Mount ist ausgeschaltet\. Einschalten/.test(await text("#fp-note")) && /trägt beim ersten Start den Ordner Kraken-Games ein/.test(await text("#fp-roots")));
  await noLoad("off");
  is("running: the page is there", (await kraken("{}")) >= 0);          /* the answer of the demo: it runs */
  t = await text("#fp-sub"); await shot("kraken-laeuft");
  is("running: the line says so", /^läuft · Version 0\.6\.5 · \d+ Spiele? auf den Laufwerken$/.test(t.trim()), t);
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
  }
  if (part !== 1) {

  /* payload profiles: the page could not read them, or another device changed them since: a save changes only its own entry (review 30.12.2026) */
  const PROF = `"/api/v1/payload-profiles/status": { ok: true, running: false, results: [] },
    "/api/v1/payload-profiles": (u, o) => {
      if (o && o.method === "POST") { window.store = JSON.parse(o.body); return { ok: true, ...window.store }; }
      if (window.broken) throw new Error("weg");
      return { ok: true, ...window.store };
    }`;
  await open([TAB("payloads")], `{ ${PROF} }); Object.assign(window, { broken: true, store: { startup: "a", profiles: [{ id: "a", name: "Alt", items: ["x.elf"] }] } }`);
  is("profiles: says that they could not be read", (await until(`/ließen sich nicht laden/.test((document.querySelector("#pl-prof-list") || {}).innerText || "")`, 20000)) >= 0, await text("#pl-prof-list"));
  const neu = async (name) => { await ev(`document.querySelector("#pl-prof-new").click(); document.querySelector("#pl-ed-name").value = ${JSON.stringify(name)}; document.querySelector("[data-pp-save]").click(); 0`); await sleep(700); };
  const kept = () => ev("window.store.startup + ':' + window.store.profiles.map((p) => p.name).join()");
  await neu("Neu");
  is("profiles: nothing is saved while they cannot be read", (await kept()) === "a:Alt", await kept());
  await ev(`window.broken = false; document.querySelector("[data-pp-save]").click(); 0`); await sleep(700);
  is("profiles: then the old one stays beside the new one", (await kept()) === "a:Alt,Neu", await kept());
  await ev(`window.store.profiles.push({ id: "b", name: "Handy", items: [] }); 0`);
  await neu("Drei");
  is("profiles: one that another device added stays", (await kept()) === "a:Alt,Neu,Handy,Drei", await kept());
  /* two saves right after each other: the second waits for the first, whose profile stays (second look 30.12.2026) */
  await ev(`{ const f = window.fetch; window.fetch = (u, o) => /payload-profiles$/.test(String(u)) ? new Promise((r) => setTimeout(r, 250)).then(() => f(u, o)) : f(u, o); }
    document.querySelector("#pl-prof-new").click(); document.querySelector("#pl-ed-name").value = "Vier"; document.querySelector("[data-pp-save]").click();
    setTimeout(() => document.querySelector('[data-pp-startup="b"]').click(), 50); 0`); await sleep(1800);
  is("profiles: two saves at once both stay", (await kept()) === "b:Alt,Neu,Handy,Drei,Vier", await kept());
  /* another device chose another start profile: taking this one away leaves that alone */
  await ev(`window.store.startup = "a"; document.querySelector('[data-pp-startup="b"]').click(); 0`); await sleep(1200);
  is("profiles: the start profile of another device stays", (await kept()).startsWith("a:"), await kept());

  /* the text editor: typed text is not lost by a click beside the window, and "close" asks */
  await open([TAB("files")], `{ "/api/v1/files/list": (u) => ({ ok: true, path: new URL(u, location.href).searchParams.get("path") || "/data", parent: "", writable: true, truncated: false, entries: [{ name: "notiz.txt", type: "file", size: 11, mtime: 1790000000, writable: true }, { name: "ordner", type: "dir", mtime: 1790000000, writable: true }] }),
    "/api/v1/files/view": { ok: true }, "/api/v1/files/write": (u, o) => { window.written = o.body; return { ok: true }; } }`);
  const edit = async () => { await until(`!!document.querySelector("[data-fm-menu]")`); await ev(`[...document.querySelectorAll("[data-fm-menu]")].find((b) => { b.click(); return document.querySelector('[data-fmma="edit"]'); }); document.querySelector('[data-fmma="edit"]').click(); 0`); return until(`!!document.querySelector("#fm-edit-ta")`); };
  const open2 = shown("#fm-edit-ta"), ask = `/verwerfen/.test((document.querySelector("#ad-title") || {}).innerText || "") && !!document.querySelector('#ad-body [data-ad="yes"]') && document.querySelector('#ad-body [data-ad="yes"]').offsetParent !== null`;
  is("editor: opens", (await edit()) >= 0);
  const CLOSE = `document.querySelector('#fm-dlg-body [data-fmd="close"]').click(); 0`;
  await ev(`document.querySelector("#fm-edit-ta").value += " neu"; document.querySelector("#fm-overlay").click(); 0`); await sleep(200);
  is("editor: a click beside it keeps it open", await ev(open2));
  await ev(CLOSE); await sleep(300); await shot("editor-frage");
  is("editor: close asks", await ev(ask), await text("#ad-title"));
  await ev(`document.querySelector('#ad-body [data-ad="no"]').click(); 0`); await sleep(200);
  is("editor: go on editing", await ev(`${open2} && / neu$/.test(document.querySelector("#fm-edit-ta").value)`));
  await ev(`document.querySelector("#fm-edit-save").click(); 0`); await sleep(500);
  is("editor: saved", / neu$/.test(await ev("window.written")));
  await ev(CLOSE); await sleep(300);
  is("editor: saved text closes without a question", !(await ev(open2)));
  is("editor: opens again", (await edit()) >= 0);
  await ev(`document.querySelector("#fm-overlay").click(); 0`); await sleep(200);
  is("editor: unchanged, a click beside it closes", !(await ev(open2)));
  await edit(); await ev(`document.querySelector("#fm-edit-ta").value = "x"; ${CLOSE}`); await sleep(300);
  await ev(`document.querySelector('#ad-body [data-ad="yes"]').click(); 0`); await sleep(200);
  is("editor: discarded", !(await ev(open2)));
  /* closed while the save is still on its way: no question, it waits for the answer (second look 30.12.2026) */
  await edit();
  await ev(`{ const f = window.fetch; window.fetch = (u, o) => /files\\/write/.test(String(u)) ? new Promise((r) => setTimeout(r, 700)).then(() => f(u, o)) : f(u, o); }
    window.written = ""; document.querySelector("#fm-edit-ta").value = "spaet"; document.querySelector("#fm-edit-save").click(); ${CLOSE}`); await sleep(250);
  is("editor: no question while it saves", !(await ev(ask)) && await ev(open2));
  await sleep(1000);
  is("editor: saved, then closed", !(await ev(open2)) && !(await ev(ask)), String(await ev("window.written")));

  /* the choice of a target: an answer that comes after the window was closed does not write into the next one */
  await ev(`window.slow = window.MOCK["/api/v1/files/list"]; { const f = window.fetch; window.fetch = (u, o) => /files\\/list/.test(String(u)) && window.late ? new Promise((r) => setTimeout(r, 900)).then(() => f(u, o)) : f(u, o); } window.late = true;
    [...document.querySelectorAll("[data-fm-menu]")][0].click(); document.querySelector('[data-fmma="copy"]').click(); 0`); await sleep(250);
  await ev(`document.querySelector("#fm-overlay .cp-x").click(); window.late = false; 0`);
  await edit(); await sleep(1200);
  is("target: a late answer leaves the editor alone", await ev(open2), await text("#fm-dlg-body"));

  /* the dump settings: two changes right after each other both arrive, the first answer does not put the second back */
  /* with a disc drive: the demo server says that there is none, and the page takes the tab away as soon as it reads that */
  const DISC = JSON.stringify({ ...JSON.parse(readFileSync(join(repo, "tools/demo/fixtures/disc.json"), "utf8")), has_drive: true });
  await open([TAB("games"), "#gm-tab-disc"], `{ "/api/v1/dump": null, "/api/v1/disc": ${DISC} }`);
  is("dump settings: there", (await until(shown("#dm-card"), 20000)) >= 0);
  await ev(`(async () => { const d = await (await window.fetch("/api/v1/dump")).json(); d.settings = { ...d.settings, folder_titles: false, dump_dlc: false, decrypt: false }; window.set = d.settings; window.sentAll = [];
    const f = window.fetch; window.fetch = (u, o) => !/api\\/v1\\/dump(\\?|$)/.test(String(u)) ? f(u, o) : new Promise((r) => setTimeout(r, 250)).then(() => {
      if (o && o.method === "POST") { const b = JSON.parse(o.body); window.sentAll.push(b); Object.assign(window.set, b); }
      return new Response(JSON.stringify(o && o.method === "POST" ? { ok: true } : { ...d, settings: { ...window.set } }), { headers: { "Content-Type": "application/json" } }); }); })()`);
  const tick = (s, on) => `{ const c = document.querySelector("${s}"); c.checked = ${on}; c.dispatchEvent(new Event("change", { bubbles: true })); }`;
  await ev(`${tick("#dm-titles", false)} 0`); await sleep(900);
  await ev(`window.sentAll = []; ${tick("#dm-titles", true)} setTimeout(() => { ${tick("#dm-dlc", true)} }, 300); 0`); await sleep(2200);
  const t = await ev(`JSON.stringify([window.sentAll.length, window.set.folder_titles, window.set.dump_dlc, document.querySelector("#dm-titles").checked, document.querySelector("#dm-dlc").checked])`);
  is("dump settings: both changes arrive and stay", t === "[2,true,true,true,true]", t);

  /* the user's id beside the name in "Jetzt sichern" and "Andere Konsole": in full, in its own letters, inside the card at every width; the emulator has none (31.12.2026) */
  await ev(`(async () => { const d = await (await window.fetch("/api/v1/saves")).json(), u = d.users[0]; d.game_running = false;
    d.users = [{ ...u, uid: "1a2b3c4d", name: "Mira", titles: u.titles.slice(0, 2) }, { ...u, uid: "1f00e2a7", name: "EinLangerName_16", titles: u.titles.slice(2, 3) },
      { ...u, uid: "00000000", name: "ProsperoEden", emulator: true, titles: [{ ...u.titles[3], emulator: true }] }];
    d.users.forEach((x) => x.titles.forEach((y) => { if (!x.emulator) y.slots = [{ slot: "SAVE0", bytes: 1, mtime: 1 }]; }));
    window.MOCK["/api/v1/saves"] = d; document.querySelector('[data-tab="games"]')?.click(); document.querySelector("#gm-tab-time")?.click(); document.querySelector("#gm-tab-saves").click(); })()`);
  await until(`[...document.querySelectorAll("#sv-users .sv-user-uid b")].some((b) => b.textContent === "1a2b3c4d")`);
  for (const w of [1500, 700, 360]) {
    await cdp("Emulation.setDeviceMetricsOverride", { width: w, height: 900, deviceScaleFactor: 1, mobile: false });
    await ev(`document.querySelector('[data-sv-go="backup"]')?.click()`); await sleep(500);
    const a = JSON.parse(await ev(`JSON.stringify([...document.querySelectorAll("#sv-users .sv-user-head")].map((h) => { const b = h.querySelector(".sv-user-uid b"), n = h.querySelector(".sv-user-name b"), q = (e) => e.getBoundingClientRect();
      return { id: b ? b.textContent : "", shown: !b || q(b).width > 40, inside: !b || (q(b).right <= q(h).right && q(b).left >= q(h).left && q(b).height < 30), under: !b || q(b).top >= q(n).bottom - 2, wide: h.scrollWidth - h.clientWidth,
        upper: b ? getComputedStyle(b).textTransform : "none" }; }))`));
    is(`saves: the id of both users at ${w} px, none at the emulator`, a.map((x) => x.id).join() === "1a2b3c4d,1f00e2a7,", JSON.stringify(a));
    is(`saves: it is on one line inside the card at ${w} px`, a.every((x) => x.shown && x.inside && x.wide <= 0 && x.upper === "none"), JSON.stringify(a));
    is(`saves: ${w > 720 ? "beside" : "under"} the name at ${w} px`, a.slice(0, 2).every((x) => x.under === (w <= 720)), JSON.stringify(a));
    await ev(`document.querySelector("#sv-users").scrollIntoView({ block: "center" })`); await shot(`saves-uid-${w}`);
  }
  await cdp("Emulation.clearDeviceMetricsOverride");
  await ev(`document.querySelector('[data-sv-go="other"]').click()`); await sleep(500);
  const g = await ev(`[...document.querySelectorAll("#sv-tr-titles .sv-user-head")].map((h) => [...h.querySelectorAll("b")].map((x) => x.textContent).join(" ") + (h.querySelector(".sv-avatar") ? "" : " ohne Bild")).join("|")`);
  is("saves: the id also where a save is read out for another console", g === "Mira 1a2b3c4d|EinLangerName_16 1f00e2a7", g);
  await shot("saves-uid-other");
  /* choosing the user for a ZIP file: the id with each of them (Wunsch des Users 31.12.2026) */
  await ev(`(() => { const M = window.MOCK, i = "/api/v1/saves/import/"; M[i + "inbox"] = { ok: true, path: "/data/x" }; M["/api/v1/files/upload/ready"] = { ok: true }; M["/api/v1/files/upload"] = { ok: true };
    M[i + "plan"] = { ok: true, importable: true, name: "a.zip", title_id: "PPSA90007", title_name: "Spiel 7", platform: "PS5", slot: "SAVE0", files: 3, bytes: 9000, image_bytes: 9000, free_bytes: 9e9,
      users: [{ uid: "1a2b3c4d", name: "Mira", has_slot: true, has_title: true }, { uid: "1f00e2a7", name: "EinLangerName_16" }] };
    const f = document.querySelector("#sv-im-file"), t = new DataTransfer(); t.items.add(new File(["x"], "a.zip")); f.files = t.files; f.dispatchEvent(new Event("change", { bubbles: true })); })()`);
  await until(`document.querySelectorAll('input[name="sv-im-user"]').length === 2`);
  const im = await ev(`[...document.querySelectorAll('input[name="sv-im-user"]')].map((x) => x.closest("label").querySelector(".cp-choice-text").children).map((c) => c[0].textContent + ":" + c[1].textContent.replace(/\\s+/g, " ").trim()).join("|")`);
  is("saves: the id where the user of a ZIP file is chosen", im === "Mira:Benutzer-ID 1a2b3c4d|EinLangerName_16:Benutzer-ID 1f00e2a7", im);
  await ev(`document.querySelector('input[name="sv-im-user"]').scrollIntoView({ block: "center" })`); await shot("saves-uid-import");
  /* "Zurückspielen": the games of a backup under their user, the emulator without an id, every box still there and ticked one by one */
  await ev(`(() => { const d = window.MOCK["/api/v1/saves"], T = (uid, id, platform = "PS5") => ({ uid, id, name: id, platform, bytes: 5e6 });
    d.backups = [{ ...d.backups[0], path: "/mnt/usb1/PS5-Sicherung/A", kind: "backup", this_console: true, users: [{ uid: "1a2b3c4d", name: "Mira" }, { uid: "1f00e2a7", name: "EinLangerName_16" }, { uid: "00000000", name: "ProsperoEden" }],
        titles: [T("1a2b3c4d", "Eins"), T("1f00e2a7", "Zwei"), T("1a2b3c4d", "Drei", "PS4"), T("00000000", "Emu", "ProsperoEden")] },
      { ...d.backups[0], path: "/mnt/usb1/PS5-Sicherung/B", kind: "backup", this_console: false, users: [{ uid: "0a0b0c0d", name: "Gast" }], titles: [T("0a0b0c0d", "Vier")] }];
    document.querySelector("#gm-tab-time").click(); document.querySelector("#gm-tab-saves").click(); })()`);
  await until(`document.querySelectorAll("#sv-backups .sv-bk").length === 2`);
  await ev(`document.querySelector('[data-sv-go="restore"]')?.click()`); await sleep(400);
  const rows = await ev(`[...document.querySelectorAll("#sv-backups .sv-bk")].map((b) => [...b.querySelector(".sv-bk-titles").children].map((x) => x.classList.contains("sv-user-head") ? "[" + [...x.querySelectorAll("b")].map((y) => y.textContent).join(" ") + "]" : x.querySelector("b").textContent).join(" ")).join(" / ")`);
  is("saves: the games of a backup under their user with the id", rows === "[Mira 1a2b3c4d] Eins Drei [EinLangerName_16 1f00e2a7] Zwei [ProsperoEden] Emu / [Gast 0a0b0c0d] Vier", rows);
  await ev(`document.querySelector('#sv-backups [data-key="1a2b3c4d/Drei"]').click()`);
  const some = await ev(`(() => { const a = document.querySelector("#sv-backups [data-sv-rall]"), g = document.querySelector("#sv-backups [data-sv-rgo]"); return [a.indeterminate, g.disabled].join(); })()`);
  const pics = await ev(`(async () => { const h = [...document.querySelectorAll("#sv-backups .sv-user-head")]; h[0].scrollIntoView(); for (let i = 0; i < 40 && !(h[0].querySelector("img") || {}).naturalWidth; i++) await new Promise((r) => setTimeout(r, 100));
    return h.map((x) => (x.querySelector(".sv-avatar img") ? "Bild" : x.querySelector(".sv-avatar").textContent)).join() + " " + !!h[0].querySelector("img").naturalWidth; })()`);
  is("saves: the user's picture as in Jetzt sichern, the initial for the emulator and for another console", pics === "Bild,Bild,P,G true", pics);
  is("saves: one tick is some, not all, and the button works", some === "true,false", some);
  await ev(`document.querySelector("#sv-backups").scrollIntoView()`); await shot("saves-uid-restore");
  await cdp("Emulation.setDeviceMetricsOverride", { width: 360, height: 900, deviceScaleFactor: 1, mobile: false }); await sleep(300);
  const wide = await ev(`Math.max(...[...document.querySelectorAll("#sv-backups .sv-bk")].map((b) => b.scrollWidth - b.clientWidth))`);
  is("saves: a backup is not wider than a phone", wide <= 0, wide);
  await ev(`document.querySelector("#sv-backups").scrollIntoView()`); await shot("saves-uid-restore-360");
  await cdp("Emulation.clearDeviceMetricsOverride");
  }
} catch (e) { bad++; console.log("FAIL", e.stack || e); }
finally { br.kill(); srv.kill(); }
console.log(`webcards: ${good} ok, ${bad} failed`);
process.exit(bad ? 1 : 0);
