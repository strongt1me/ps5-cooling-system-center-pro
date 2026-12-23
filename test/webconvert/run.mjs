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
  for (let i = 0; i < 80 && !ws; i++) { await sleep(250); try { ws = (await (await fetch(`http://127.0.0.1:${dbg}/json`)).json()).find((t) => t.type === "page").webSocketDebuggerUrl; } catch { ws = null; } }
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
    ops: ["ffpfsc", "ffpkg", "exfat", "ps4pkg"], ps4pkg_levels: true, pack_ok: false, pack_error: "PS4-Spiele haben keine AMPR-Packs: Packen geht nur bei PS5-Spielen.",
    dumpforge: { ok: true, installed: true, version: "0.7.2", running: false, folder: "/data/PS5-Cooling-Center/dumpforge" }, running: false, busy: false, other_busy: false,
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
  is("no Dump Forge download beside a PS4 game", await ev(`!document.querySelector('[data-cp=dfetch]')`));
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

  /* a PS5 game after it: its FPKG does not carry the PS4 level along */
  const PS5 = { ...PLAN, name: "PS5-Beispiel", source: "/mnt/usb0/homebrew/PS5-Beispiel", ps4: false, ops: ["ffpfsc", "ffpkg", "exfat", "fpkg"], ps4pkg_levels: true, pack_ok: false, pack_error: "" };
  await ev(`window.__ov["/api/v1/library/convert/plan"] = ${JSON.stringify(PS5)}; 0`);
  is("the window opens for a PS5 game", await open());
  is("no PS4-PKG for it", await ev(`!document.querySelector('input[name=cv-op][value=ps4pkg]')`));
  await click("input[name=cv-op][value=fpkg]", 900);
  l = await levels();
  is("the FPKG's own four levels", l.length === 4 && l.map((x) => x[0]).join() === "fpkg,fpkg-bal,fpkg-min,fpkg-raw" && l[0][1], l);
  is("a compressed FPKG may go to FAT32 (it gets smaller)", !(await ev(`document.querySelector('input[name=cv-drive][value="/mnt/usb1"]').disabled`)));
  await click('input[name=cv-fl][value="fpkg-raw"]', 900);
  is("a stored one may not", await ev(`document.querySelector('input[name=cv-drive][value="/mnt/usb1"]').disabled`));
  await click('input[name=cv-fl][value="fpkg"]', 900);
  await click(`input[name=cv-drive][value="/data"]`, 900);
  await start();
  is("the start sends the FPKG's level", (await startedOp()) === "fpkg", await startedOp());
  is("no script errors", errors.length === 0, errors);
} catch (e) { bad++; console.log("FAIL", e.stack || e); }
finally { br.kill(); srv.kill(); }
console.log(`webconvert: ${good} ok, ${bad} failed`);
process.exit(bad ? 1 : 0);
