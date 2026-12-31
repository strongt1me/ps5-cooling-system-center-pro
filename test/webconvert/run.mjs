// Host test (22.12.2026): the window "Konvertieren" of the browser interface for a PS4 game - the four levels of a PS4 package, what FAT32 means for
// them, and what the start really sends. The demo server gives the page; the plan of a PS4 game and the answers to check and start are put in here.
// Needs Python 3, Node 22+ and Edge or Chromium (BROWSER=path):  node test/webconvert/run.mjs [--shots <folder>]
import { spawn } from "node:child_process";
import { mkdtempSync, writeFileSync, existsSync, mkdirSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, dirname } from "node:path";
import { fileURLToPath } from "node:url";
const repo = join(dirname(fileURLToPath(import.meta.url)), "..", "..");
const at = process.argv.indexOf("--shots"), shots = at > 0 ? process.argv[at + 1] : "";
if (shots) mkdirSync(shots, { recursive: true });
const port = 9000 + Math.floor(Math.random() * 400), dbg = port + 500;
const browser = process.env.BROWSER || ["C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe", "/usr/bin/chromium", "/usr/bin/google-chrome"].find(existsSync);
if (!browser) { console.log("webconvert: no browser found (set BROWSER to Edge or Chromium)"); process.exit(2); }   // before anything is started that would run on
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const srv = spawn(process.env.PYTHON || (process.platform === "win32" ? "python" : "python3"), ["-X", "utf8", join(repo, "tools/demo/demo_server.py"), "--port", String(port)], { stdio: "ignore" });
const br = spawn(browser, ["--headless=new", `--remote-debugging-port=${dbg}`, `--user-data-dir=${mkdtempSync(join(tmpdir(), "webconvert-"))}`, "--no-first-run", ...(process.platform === "win32" ? [] : ["--no-sandbox"]), "about:blank"], { stdio: "ignore" });
let bad = 0, good = 0;
const errors = [];
const is = (name, ok, more = "") => { if (ok) good++; else { bad++; console.log(`FAIL ${name}: ${JSON.stringify(more)?.slice(0, 500)}`); } };
try {
  for (let i = 0; i < 80; i++) { try { await fetch(`http://127.0.0.1:${port}/api/v1/status`); break; } catch { await sleep(250); } }
  let ws;
  // up to a minute: the first browser start on a cold machine took over 15 s (31.12.2026)
  for (let i = 0; i < 240 && !ws; i++) { await sleep(250); try { ws = (await (await fetch(`http://127.0.0.1:${dbg}/json`)).json()).find((t) => t.type === "page").webSocketDebuggerUrl; } catch { ws = null; } }
  if (!ws) throw new Error("the browser did not start within a minute");
  if (!ws) throw new Error("the browser did not open its debugging port");
  const sock = new WebSocket(ws);
  await new Promise((r, no) => { sock.onopen = r; sock.onerror = () => no(new Error("no connection to the browser")); setTimeout(() => no(new Error("the browser did not answer in 20 s")), 20000); });
  let id = 0;
  const wait = new Map();
  sock.onmessage = (m) => {
    const d = JSON.parse(m.data);
    if (d.method === "Runtime.exceptionThrown") errors.push(d.params.exceptionDetails.exception?.description || d.params.exceptionDetails.text);
    if (wait.has(d.id)) { wait.get(d.id)(d); wait.delete(d.id); }
  };
  const cdp = (method, params = {}) => new Promise((r) => { const n = ++id; wait.set(n, r); sock.send(JSON.stringify({ id: n, method, params })); });
  const ev = async (expression) => {
    const r = (await cdp("Runtime.evaluate", { expression, awaitPromise: true, returnByValue: true })).result;
    if (r.exceptionDetails) { bad++; console.log("FAIL ev", expression.slice(0, 160), r.exceptionDetails.exception?.description); return undefined; }
    return r.result.value;
  };
  const until = async (expression, ms = 15000) => { for (let t = 0; t < ms; t += 200) { if (await ev(expression)) return true; await sleep(200); } return false; };
  const shot = async (name) => { if (shots) writeFileSync(join(shots, name + ".png"), Buffer.from((await cdp("Page.captureScreenshot", { format: "png" })).result.data, "base64")); };
  await cdp("Page.enable");
  await cdp("Runtime.enable");
  await cdp("Browser.setDownloadBehavior", { behavior: "deny" });
  await cdp("Emulation.setDeviceMetricsOverride", { width: 1500, height: 1000, deviceScaleFactor: 1, mobile: false });
  /* answers the demo does not have, and every body the page sends */
  await cdp("Page.addScriptToEvaluateOnNewDocument", { source: `
    try { localStorage.setItem("lang", "de"); localStorage.setItem("theme", "standard"); } catch (e) {}
    window.__ov = {}; window.__posts = [];
    const f0 = window.fetch;
    window.fetch = async (u, o = {}) => {
      const p = String(u && u.url || u), m = (o.method || "GET").toUpperCase(), k = p.split("?")[0].replace(location.origin, "");
      if (m !== "GET") window.__posts.push({ k, body: o.body });
      const v = window.__ov[m + " " + k] !== undefined ? window.__ov[m + " " + k] : m === "GET" ? window.__ov[k] : undefined;
      if (v !== undefined) { const r = typeof v === "function" ? v(p, o) : v; return new Response(JSON.stringify(r), { status: r.__status || 200, headers: { "Content-Type": "application/json" } }); }
      return f0(u, o);
    };` });
  await cdp("Page.navigate", { url: `http://127.0.0.1:${port}/index.html` });
  is("the page is there", await until(`!!document.querySelector('button.tab[data-page="games"]')`, 20000));
  const click = async (sel, ms = 700) => { await ev(`(() => { const e = document.querySelector(${JSON.stringify(sel)}); if (!e) throw new Error("no " + ${JSON.stringify(sel)}); e.click(); return 0; })()`); await sleep(ms); };
  /* the page binds its buttons a moment after they are there: the tab is pressed until the list of games answers */
  let listed = false;
  for (let i = 0; i < 10 && !listed; i++) { await click('button.tab[data-page="games"]', 300); listed = await until(`!!document.querySelector("[data-convert]:not([disabled])")`, 3000); }
  is("a game that can be converted", listed);
  const gid = await ev(`document.querySelector("[data-convert]:not([disabled])").dataset.convert`);

  const D = (mount, label, fs, free, f32) => {
    const o = { mount, label, fs, free_bytes: free, source_here: mount === "/mnt/usb0", fat32_too_big: f32, fat32_too_big_ffpkg: f32, enough_space: true };
    for (const [m, dir] of [["homebrew", "/homebrew"], ["kraken", "/Kraken-Games"], ["backup", "/PS5-Sicherung/Spiele"]]) {
      o[m] = { dir: mount + dir };
      for (const k of ["ffpfsc", "ffpkg", "exfat", "fpkg"]) o[m][k] = { path: `${mount}${dir}/Beispiel.${k === "fpkg" ? "pkg" : k}`, exists: false };
    }
    return o;
  };
  const PLAN = { ok: true, title_id: gid, name: "PS4-Beispiel", source: "/mnt/usb0/homebrew/PS4-Beispiel", kind: "folder", ps4: true, raw_bytes: 12600000000, ffpkg_bytes: 12700000000, files: 2312,
    ops: ["exfat", "ffpkg", "ffpfsc", "ps4pkg"], ps4pkg_levels: true, pack_ok: false, pack_error: "PS4-Spiele haben keine AMPR-Packs: Packen geht nur bei PS5-Spielen.",
    dumpforge: { ok: true, installed: true, version: "0.7.3", source: "built_in", built_in_version: "0.7.3", running: false }, running: false, busy: false, other_busy: false,
    targets: [D("/data", "Interne SSD", "ufs", 640e9, false), D("/mnt/usb0", "usb0", "exfatfs", 900e9, false), D("/mnt/usb1", "usb1", "msdosfs", 59e9, true)] };
  const JOB = (o) => ({ ok: true, state: "writing", active: true, title_id: gid, name: "PS4-Beispiel", op: "ps4pkg", mode: "kraken", target: "/data/Kraken-Games/PS4-Beispiel.pkg", done_bytes: 4.1e9, total_bytes: 12.6e9, bytes_per_s: 9.1e7, eta_s: 93, stages: [], ...o });
  const IDLE = { ok: true, state: "idle", active: false };
  await ev(`(() => { window.__chk = []; window.__job = ${JSON.stringify(IDLE)};
    window.__ov["/api/v1/library/convert/plan"] = ${JSON.stringify(PLAN)};
    window.__ov["POST /api/v1/library/convert/check"] = (u, o) => { window.__chk.push(JSON.parse(o.body)); return { ok: true, checks: [{ id: "source", level: "ok", text: "Quelle lesbar: 2312 Dateien" }], can_start: true, can_queue: true, target: "/data/Kraken-Games/PS4-Beispiel.pkg" }; };
    window.__ov["/api/v1/library/convert"] = () => window.__job;
    window.__ov["POST /api/v1/library/convert"] = (u, o) => { window.__job = ${JSON.stringify(JOB({}))}; return window.__job; };
    window.__ov["/api/v1/library/orig/plan"] = { ok: false }; return 0; })()`);
  const open = async () => { await ev(`document.querySelector('[data-convert="${gid}"]').click(); 0`); return until(`!!document.querySelector("input[name=cv-op]")`); };
  const levels = () => ev(`[...document.querySelectorAll("input[name=cv-fl]")].map((x) => [x.value, x.checked])`);
  const startedOp = () => ev(`(() => { const p = window.__posts.filter((x) => x.k === "/api/v1/library/convert").at(-1); return p ? JSON.parse(p.body).op : ""; })()`);
  /* the job ends, its window is closed: ready for the next one. Waited for by what the page shows, not by the clock: the page asks for the job once a
     second, and the next window opens the plan only once it has seen the job end (a fixed wait missed that on a slow machine). */
  const finish = async () => {
    await ev(`window.__job = ${JSON.stringify(JOB({ state: "done", active: false, output_bytes: 8.2e9, done_bytes: 12.6e9 }))}; 0`);
    is("the page sees the job end", await until(`!!document.querySelector('#cp-body [data-cp="close"].primary')`, 15000));
    await ev(`(() => { window.__job = ${JSON.stringify(IDLE)}; const c = document.querySelector('#cp-body [data-cp="close"]'); if (c) c.click(); return 0; })()`);
    is("its window closes", await until(`(() => { const o = document.querySelector("#cp-overlay"); return !o || o.hidden || getComputedStyle(o).display === "none"; })()`, 8000));
  };
  const start = async () => {
    is("the start button can be pressed", await until(`(() => { const b = document.querySelector('#cp-body [data-cp="start"]'); return !!b && !b.disabled; })()`, 8000));
    const before = await ev(`window.__posts.filter((x) => x.k === "/api/v1/library/convert").length`);
    await click('#cp-body [data-cp="start"]', 100);
    is("the start is sent", await until(`window.__posts.filter((x) => x.k === "/api/v1/library/convert").length > ${before}`, 10000));
  };

  is("the window opens", await open());
  is("PS4-PKG is offered, no levels before it is chosen", await ev(`!!document.querySelector('input[name=cv-op][value=ps4pkg]') && !document.querySelector('input[name=cv-fl]')`));
  await click("input[name=cv-op][value=ps4pkg]", 900);
  let l = await levels();
  is("four levels, the fast one chosen", l.length === 4 && l[0][1] && l.map((x) => x[0]).join() === "ps4pkg,ps4pkg-bal,ps4pkg-min,ps4pkg-raw", l);
  /* only the built-in Dump Forge (27.12.2026): nothing offers another one */
  const engine = () => ev(`[...document.querySelectorAll("#cp-body .cv-engine")].map((e) => e.innerText).join(" | ")`);
  const noOther = () => ev(`!document.querySelector('#cp-body [data-cp=dfetch], #cp-body [data-cp=guide], #cp-body a[href*="github.com"]')`);
  is("no download and no guide for another Dump Forge beside a PS4 game", await noOther());
  is("Kraken Mount's folder is chosen", await ev(`document.querySelector('input[name=cv-mode]:checked')?.value`) === "kraken");
  is("nothing runs over the side", (await ev("document.documentElement.scrollWidth - document.documentElement.clientWidth")) <= 0);
  await shot("ps4-stufen");
  await click(`input[name=cv-drive][value="/data"]`, 900);
  for (const v of ["ps4pkg-bal", "ps4pkg-min", "ps4pkg-raw", "ps4pkg"]) {
    await click(`input[name=cv-fl][value="${v}"]`, 1200);
    is("chosen " + v, await ev(`document.querySelector("input[name=cv-op]:checked").value`) === "ps4pkg" && await ev(`document.querySelector("input[name=cv-fl]:checked").value`) === v);
    is("the check is asked with " + v, await ev(`(window.__chk.at(-1) || {}).op`) === v, await ev("window.__chk.at(-1)"));
    /* compressed or not: Dump Forge lays the package out in full size first */
    is("the FAT32 drive is off at " + v, await ev(`document.querySelector('input[name=cv-drive][value="/mnt/usb1"]').disabled`));
    is("... with the reason", /FAT32 nimmt keine Datei über 4 GB auf/.test(await ev(`document.querySelector('input[name=cv-drive][value="/mnt/usb1"]').closest("label").innerText`)));
  }
  await click('input[name=cv-fl][value="ps4pkg-min"]', 600);
  await click("input[name=cv-op][value=exfat]", 600);
  is("an image of 12 GB: the FAT32 drive is off as well", await ev(`document.querySelector('input[name=cv-drive][value="/mnt/usb1"]').disabled`));
  await click("input[name=cv-op][value=ps4pkg]", 900);
  is("the level is kept over a change of the format", await ev(`document.querySelector("input[name=cv-fl]:checked").value`) === "ps4pkg-min");
  await start();
  is("the start sends the chosen level", (await startedOp()) === "ps4pkg-min", await startedOp());
  await finish();

  /* an app from before the levels: its plan does not name them, and the one package it knows is asked for */
  await ev(`window.__ov["/api/v1/library/convert/plan"] = { ...${JSON.stringify(PLAN)}, ps4pkg_levels: undefined }; 0`);
  is("the window opens again", await open());
  await click("input[name=cv-op][value=ps4pkg]", 900);
  is("no levels without the plan's word", (await levels()).length === 0);
  await click(`input[name=cv-drive][value="/data"]`, 900);
  await start();
  is("... and the start asks for the one package", (await startedOp()) === "ps4pkg", await startedOp());
  await finish();

  /* A PS4 game dumped with its update installed: the plan calls it an update (ps4_update) and greys the package out. The switch "Das ist das ganze Spiel"
     lifts that, and the check, the start and the queue then carry "whole_game" (Dump Forge 0.7.3, 28.12.2026). */
  const WHY = "Das ist ein PS4-Update. Ein PS4-Paket entsteht nur aus dem Spiel selbst. Liegt hier das ganze Spiel mit installiertem Update, schalte „Das ist das ganze Spiel“ ein.";
  await ev(`window.__ov["/api/v1/library/convert/plan"] = ${JSON.stringify({ ...PLAN, ps4_update: true, fpkg_error: WHY })}; 0`);
  is("the window opens for a game marked as an update", await open());
  const p4 = () => ev(`(() => { const r = document.querySelector('input[name=cv-op][value=ps4pkg]'); return [!!r && r.disabled, !!r && r.checked, r ? r.closest("label").textContent : ""]; })()`);
  const sw = () => ev(`(() => { const s = document.querySelector("input[name=cv-whole]"); return s ? [s.checked, s.closest("label").textContent] : null; })()`);
  const lastChk = () => ev("window.__chk.at(-1) || {}");
  const isP4 = `String((window.__chk.at(-1) || {}).op).indexOf("ps4pkg") === 0`;
  let a4 = await p4(), s4 = await sw();
  is("the package is greyed out with the reason", a4[0] && !a4[1] && a4[2].includes("Das ist ein PS4-Update"), a4);
  is("the switch is there, off, with its warning", !!s4 && !s4[0] && s4[1].includes("Das ist das ganze Spiel") && s4[1].includes("Nur einschalten, wenn es stimmt"), s4);
  is("another format is chosen first", await ev(`document.querySelector("input[name=cv-op]:checked")?.value`) === "exfat");
  await click("input[name=cv-whole]", 900);
  a4 = await p4(); s4 = await sw();
  is("switched on: the package can be chosen and its reason is gone", !a4[0] && !a4[2].includes("Bei diesem Spiel nicht möglich") && !!s4 && s4[0], [a4, s4]);
  await click("input[name=cv-op][value=ps4pkg]", 900);
  await click(`input[name=cv-drive][value="/data"]`, 900);          /* a check is asked once format, kind and target are chosen */
  is("the check carries the word", await until(`${isP4} && (window.__chk.at(-1) || {}).whole_game === true`, 6000), await lastChk());
  is("nothing runs over the side with the switch", (await ev("document.documentElement.scrollWidth - document.documentElement.clientWidth")) <= 0);
  await shot("ps4-ganzes-spiel");
  /* switched off again with the package chosen: the choice does not stay on a format that is greyed out */
  await click("input[name=cv-whole]", 900);
  a4 = await p4();
  is("switched off: the package is greyed out and no longer chosen", a4[0] && !a4[1], a4);
  is("... and no check carries the word for it", await until(`!(${isP4}) && (window.__chk.at(-1) || {}).whole_game === undefined`, 6000), await lastChk());
  await click("input[name=cv-whole]", 900);
  await click("input[name=cv-op][value=ps4pkg]", 900);
  /* the queue gets the word too (the answer is the list, as the app gives it) */
  await ev(`window.__ov["POST /api/v1/library/convert/queue"] = () => ({ ok: true, running: true, running_id: 0, items: [] }); 0`);
  is("the queue button can be pressed", await until(`(() => { const b = document.querySelector('#cp-body [data-cp="queue"]'); return !!b && !b.disabled; })()`, 8000));
  await click('#cp-body [data-cp="queue"]', 900);
  const queued = await ev(`(() => { const p = window.__posts.filter((x) => x.k === "/api/v1/library/convert/queue").at(-1); return p ? JSON.parse(p.body) : null; })()`);
  is("the queue gets the word with the package", !!queued && queued.action === "add" && queued.whole_game === true && String(queued.op).indexOf("ps4pkg") === 0, queued);
  await ev(`document.dispatchEvent(new KeyboardEvent("keydown", { key: "Escape" }))`);
  is("the window opens once more for it", await open());
  is("a fresh window starts with the switch off", (await sw())?.[0] === false, await sw());
  await click("input[name=cv-whole]", 900);
  await click("input[name=cv-op][value=ps4pkg]", 900);
  await click(`input[name=cv-drive][value="/data"]`, 900);
  await start();
  const sent = await ev(`(() => { const p = window.__posts.filter((x) => x.k === "/api/v1/library/convert").at(-1); return p ? JSON.parse(p.body) : null; })()`);
  is("the start sends the word with the package", !!sent && sent.whole_game === true && String(sent.op).indexOf("ps4pkg") === 0, sent);
  await finish();
  /* the package as the only format (the image of a PS4 game): nothing can be chosen at first, and the switch takes the package by itself */
  await ev(`window.__ov["/api/v1/library/convert/plan"] = ${JSON.stringify({ ...PLAN, ops: ["ps4pkg"], ps4_update: true, fpkg_error: WHY })}; 0`);
  is("the window opens for a source with the package alone", await open());
  is("nothing is chosen while it is greyed out", await ev(`!document.querySelector("input[name=cv-op]:checked")`));
  await click("input[name=cv-whole]", 900);
  a4 = await p4();
  is("switched on: the package is chosen by itself", !a4[0] && a4[1], a4);
  await click(`input[name=cv-drive][value="/data"]`, 900);
  is("... and its check carries the word", await until(`${isP4} && (window.__chk.at(-1) || {}).whole_game === true`, 6000), await lastChk());
  await ev(`document.dispatchEvent(new KeyboardEvent("keydown", { key: "Escape" }))`);
  /* a plain game after it: no switch, and nothing of the word is left over */
  await ev(`window.__ov["/api/v1/library/convert/plan"] = ${JSON.stringify(PLAN)}; 0`);
  is("the window opens for a plain game again", await open());
  is("no switch for a game that is not marked as an update", await ev(`!document.querySelector("input[name=cv-whole]")`));
  await click("input[name=cv-op][value=ps4pkg]", 900);
  await click(`input[name=cv-drive][value="/data"]`, 900);
  is("its check carries no word", await until(`${isP4} && (window.__chk.at(-1) || {}).whole_game === undefined`, 6000), await lastChk());
  await start();
  const plain = await ev(`(() => { const p = window.__posts.filter((x) => x.k === "/api/v1/library/convert").at(-1); return p ? JSON.parse(p.body) : null; })()`);
  is("... and its start neither", !!plain && plain.whole_game === undefined, plain);
  await finish();

  /* a PS5 game after it: its FPKG does not carry the PS4 level along */
  const PS5 = { ...PLAN, name: "PS5-Beispiel", source: "/mnt/usb0/homebrew/PS5-Beispiel", ps4: false, ops: ["exfat", "ffpkg", "ffpfsc", "fpkg"], ps4pkg_levels: true, pack_ok: false, pack_error: "" };
  await ev(`window.__ov["/api/v1/library/convert/plan"] = ${JSON.stringify(PS5)}; 0`);
  is("the window opens for a PS5 game", await open());
  is("no PS4-PKG for it", await ev(`!document.querySelector('input[name=cv-op][value=ps4pkg]')`));
  /* 28.12.2026: the exFAT image is the first format, the one chosen when the window opens and the one marked as recommended (a game plays from it without
     unpacking); the compressed image was that until then, and now says what it gives and costs */
  const fmts = await ev(`[...document.querySelectorAll("input[name=cv-op]")].map((x) => [x.value, x.checked, x.closest("label").querySelector("b").textContent])`);
  is("the exFAT image is first and chosen", fmts[0][0] === "exfat" && fmts[0][1] && fmts.filter((x) => x[1]).length === 1, fmts);
  is("it alone is marked as recommended", fmts.filter((x) => /\(empfohlen\)$/.test(x[2])).map((x) => x[0]).join() === "exfat", fmts);
  is("the compressed image says what it gives and costs", /Spart Platz, wird beim Spielen aber laufend entpackt\./.test(await ev(`document.querySelector('input[name=cv-op][value=ffpfsc]').closest("label").textContent`)));
  await shot("ps5-formate");
  await click("input[name=cv-op][value=fpkg]", 900);
  l = await levels();
  is("the built-in Dump Forge is named", /Dump Forge 0\.7\.3 ist da\. Die App startet es für den Auftrag und beendet es danach wieder\./.test(await engine()), await engine());
  is("no download and no guide for another Dump Forge", await noOther() && !/GitHub|laden/.test(await engine()), await engine());
  is("the FPKG's own four levels", l.length === 4 && l.map((x) => x[0]).join() === "fpkg,fpkg-bal,fpkg-min,fpkg-raw" && l[0][1], l);
  is("a compressed FPKG may go to FAT32 (it gets smaller)", !(await ev(`document.querySelector('input[name=cv-drive][value="/mnt/usb1"]').disabled`)));
  await click('input[name=cv-fl][value="fpkg-raw"]', 900);
  is("a stored one may not", await ev(`document.querySelector('input[name=cv-drive][value="/mnt/usb1"]').disabled`));
  await click('input[name=cv-fl][value="fpkg"]', 900);
  await click(`input[name=cv-drive][value="/data"]`, 900);
  await start();
  is("the start sends the FPKG's level", (await startedOp()) === "fpkg", await startedOp());
  await finish();

  /* a Dump Forge that runs already (a person's own, another version): the job goes to that one, and the line names it and promises no end (28.12.2026) */
  await ev(`window.__ov["/api/v1/library/convert/plan"] = ${JSON.stringify({ ...PS5, dumpforge: { ok: true, installed: true, version: "0.7.3", source: "built_in", built_in_version: "0.7.3", running: true, running_version: "0.6.0" } })}; 0`);
  is("the window opens with a Dump Forge that runs", await open());
  await click("input[name=cv-op][value=fpkg]", 900);
  is("the running version is named, not the built-in one", /Dump Forge 0\.6\.0 läuft schon\. Die App nutzt es für den Auftrag\./.test(await engine()) && !/0\.7\.3|beendet es/.test(await engine()), await engine());

  /* ... and one that takes the connection and does not answer: neither "it runs" nor "the app starts it" */
  await ev(`document.dispatchEvent(new KeyboardEvent("keydown", { key: "Escape" }))`);
  await ev(`window.__ov["/api/v1/library/convert/plan"] = ${JSON.stringify({ ...PS5, dumpforge: { ok: true, installed: true, version: "0.7.3", source: "built_in", built_in_version: "0.7.3", running: false, silent: true } })}`);
  is("the window opens with a silent Dump Forge", await open());
  await click("input[name=cv-op][value=fpkg]", 900);
  is("a silent Dump Forge: the line asks to try again", /Dump Forge antwortet gerade nicht/.test(await engine()) && !/startet es|läuft schon/.test(await engine()), await engine());

  /* what Dump Forge said about a job (dfhints.h, 28.12.2026): the job's window names it while the job runs and after it, the queue's entry keeps it,
     and its words (they can come from the names of a game's files) are shown as text, never as markup */
  const SAID = ["Die PlayGo-Aufteilung des Spiels wurde nicht übernommen, das Paket bekommt eine neu erzeugte. Grund laut Dump Forge: playgo-hash-table.dat is damaged.",
    "sce_sys/pic2.png ist kein 8-Bit-RGBA-PNG, wie es die Konsole erwartet.", 'Dump Forge warnt: <b id="xss">x</b> & mehr.'];
  const said = () => ev(`[...document.querySelectorAll("#cp-body .cv-hints .cp-warn")].map((e) => e.textContent.trim())`);
  const saidHead = () => ev(`(document.querySelector("#cp-body .cv-hints .cp-step")?.textContent || "").trim()`);
  const FJOB = (o) => JOB({ op: "fpkg", name: "PS5-Beispiel", target: "/data/Kraken-Games/PS5-Beispiel.pkg", queue_id: 0, ...o });
  const QUEUE = (h) => ({ ok: true, running: false, running_id: 0, open: 0, done: 2, failed: 0, items: [
    { qid: 7, id: "PPSA00007", name: "Fertiges Beispiel", op: "fpkg", mode: "kraken", mount: "/data", target: "/data/Kraken-Games/Fertiges Beispiel.pkg", state: "done", output_bytes: 8.2e9, elapsed_s: 600, hints: h },
    { qid: 8, id: "PPSA00008", name: "Ohne Hinweis", op: "ffpkg", mode: "homebrew", mount: "/data", target: "/data/homebrew/Ohne Hinweis.ffpkg", state: "done", output_bytes: 9.1e9, elapsed_s: 300 }] });
  await ev(`document.dispatchEvent(new KeyboardEvent("keydown", { key: "Escape" }))`);
  await ev(`(() => { window.__job = ${JSON.stringify(IDLE)}; window.__ov["/api/v1/library/convert/plan"] = ${JSON.stringify(PS5)};
    window.__ov["POST /api/v1/library/convert"] = () => { window.__job = ${JSON.stringify(FJOB({ hints: SAID.slice(0, 2) }))}; return window.__job; };
    window.__ov["/api/v1/library/convert/queue"] = ${JSON.stringify(QUEUE([SAID[0]]))}; return 0; })()`);
  is("the window opens for a job that gets hints", await open());
  is("no hints before a job", (await said()).length === 0);
  await click("input[name=cv-op][value=fpkg]", 900);
  await click(`input[name=cv-drive][value="/data"]`, 900);
  await start();
  is("the running job names what Dump Forge said", await until(`document.querySelectorAll("#cp-body .cv-hints .cp-warn").length === 2`, 10000), await said());
  is("each hint in its own words", JSON.stringify(await said()) === JSON.stringify(SAID.slice(0, 2)), await said());
  is("several hints: the plural", (await saidHead()) === "Hinweise von Dump Forge", await saidHead());
  is("the job is said to go on", /Der Auftrag bricht deswegen nicht ab\. Ob das Ergebnis läuft, zeigt ein Test\./.test(await ev(`document.querySelector("#cp-body .cv-hints")?.textContent || ""`)));
  is("the hints do not run over the side", (await ev("document.documentElement.scrollWidth - document.documentElement.clientWidth")) <= 0);
  await shot("hinweise-auftrag");
  /* one more while it runs, with markup in it */
  await ev(`window.__job = ${JSON.stringify(FJOB({ hints: SAID }))}; 0`);
  is("a later hint joins the others", await until(`document.querySelectorAll("#cp-body .cv-hints .cp-warn").length === 3`, 10000), await said());
  is("a hint is text, not markup", (await said())[2] === SAID[2] && await ev(`!document.querySelector("#xss") && !document.querySelector("#cp-body .cv-hints .cp-warn b")`), await said());
  await ev(`window.__job = ${JSON.stringify(FJOB({ state: "done", active: false, output_bytes: 8.2e9, done_bytes: 12.6e9, hints: [SAID[1]] }))}; 0`);
  is("the finished job keeps its hint", await until(`!!document.querySelector('#cp-body [data-cp="close"].primary') && document.querySelectorAll("#cp-body .cv-hints .cp-warn").length === 1`, 15000), await said());
  is("one hint: the singular", (await saidHead()) === "Hinweis von Dump Forge", await saidHead());
  await shot("hinweise-fertig");
  /* the queue: the finished entry carries its hints, the one without has no such line */
  is("the queue can be opened from the job", await until(`!!document.querySelector('[data-cp="queueview"]')`, 8000));
  await click('[data-cp="queueview"]', 300);
  is("the queue shows its entries", await until(`document.querySelectorAll("#cp-body .cv-qrow").length === 2`, 10000));
  const qsaid = () => ev(`[...document.querySelectorAll("#cp-body .cv-qrow")].map((r) => [...r.querySelectorAll(".cv-qsaid")].map((e) => e.textContent.trim()))`);
  let rows = await qsaid();
  is("the entry keeps what Dump Forge said, the other has nothing", !!rows && rows.length === 2 && JSON.stringify(rows[0]) === JSON.stringify([SAID[0]]) && rows[1].length === 0, rows);
  is("the queue does not run over the side", (await ev("document.documentElement.scrollWidth - document.documentElement.clientWidth")) <= 0);
  await shot("hinweise-warteschlange");
  await ev(`window.__ov["/api/v1/library/convert/queue"] = ${JSON.stringify(QUEUE([SAID[0], SAID[2]]))}; 0`);
  is("a new hint of an entry is drawn", await until(`document.querySelectorAll("#cp-body .cv-qsaid").length === 2`, 10000));
  rows = await qsaid();
  is("a hint in the queue is text, not markup", !!rows && rows[0][1] === SAID[2] && await ev(`!document.querySelector("#xss") && !document.querySelector("#cp-body .cv-qsaid b")`), rows);
  await ev(`(() => { window.__job = ${JSON.stringify(IDLE)}; delete window.__ov["/api/v1/library/convert/queue"]; return 0; })()`);
  is("no script errors", errors.length === 0, errors);
} catch (e) { bad++; console.log("FAIL", e.stack || e); }
finally { br.kill(); srv.kill(); }
console.log(`webconvert: ${good} ok, ${bad} failed`);
process.exit(bad ? 1 : 0);
