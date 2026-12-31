// Test of the web page in the console's browser: no way to a file chooser and none to save a file there (22.12.2026). The console asks a server of its maker first and shows
// CE-116960-3 when that one is blocked; pressing "Hochladen" on a Slim did it. On a PC nothing changes. The page is the real one, its data come
// from the demo server; Edge or Chrome runs headless, once with the name of the console's browser and once with its own.
//   node test/webps5/run.mjs [--shots <folder>]
import { spawn } from "node:child_process";
import { mkdtempSync, writeFileSync, existsSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, dirname } from "node:path";
import { fileURLToPath } from "node:url";
const repo = join(dirname(fileURLToPath(import.meta.url)), "..", "..");
const at = process.argv.indexOf("--shots"), shots = at > 0 ? process.argv[at + 1] : "";
const port = 8500 + Math.floor(Math.random() * 400), dbg = port + 500;
const browser = process.env.BROWSER || ["C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe", "/usr/bin/chromium", "/usr/bin/google-chrome"].find(existsSync);
const PS5 = "Mozilla/5.0 (PlayStation; PlayStation 5/12.00) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/17.0 Safari/605.1.15";
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const srv = spawn(process.env.PYTHON || (process.platform === "win32" ? "python" : "python3"), ["-X", "utf8", join(repo, "tools/demo/demo_server.py"), "--port", String(port), "--lang", "de"], { stdio: "ignore" });
const br = spawn(browser, ["--headless=new", `--remote-debugging-port=${dbg}`, `--user-data-dir=${mkdtempSync(join(tmpdir(), "webps5-"))}`, "--no-first-run", ...(process.platform === "win32" ? [] : ["--no-sandbox"]), "about:blank"], { stdio: "ignore" });
let good = 0, bad = 0;
const is = (name, ok, more = "") => { if (ok) good++; else { bad++; console.log("FAIL", name, more === "" ? "" : JSON.stringify(more).slice(0, 600)); } };
try {
  for (let i = 0; i < 50; i++) { try { await fetch(`http://127.0.0.1:${port}/api/v1/status`); break; } catch { await sleep(200); } }
  let ws;
  // up to a minute: the first browser start on a cold machine took over 15 s (31.12.2026)
  for (let i = 0; i < 240 && !ws; i++) { await sleep(250); try { ws = (await (await fetch(`http://127.0.0.1:${dbg}/json`)).json()).find((t) => t.type === "page").webSocketDebuggerUrl; } catch { ws = null; } }
  if (!ws) throw new Error("the browser did not start within a minute");
  const sock = new WebSocket(ws); await new Promise((r) => { sock.onopen = r; });
  let id = 0, choosers = 0, saves = 0; const wait = new Map(), errors = [];
  sock.onmessage = (m) => {
    const d = JSON.parse(m.data);
    if (d.method === "Page.fileChooserOpened") choosers++;
    if (d.method === "Browser.downloadWillBegin") saves++;
    if (d.method === "Runtime.exceptionThrown") errors.push(d.params.exceptionDetails.exception?.description?.slice(0, 200));
    if (wait.has(d.id)) { wait.get(d.id)(d); wait.delete(d.id); }
  };
  const cdp = (method, params = {}) => new Promise((r) => { const n = ++id; wait.set(n, r); sock.send(JSON.stringify({ id: n, method, params })); });
  const ev = async (expression, userGesture = false) => (await cdp("Runtime.evaluate", { expression, awaitPromise: true, returnByValue: true, userGesture })).result.result?.value;
  const shot = async (name) => { if (shots) writeFileSync(join(shots, name + ".png"), Buffer.from((await cdp("Page.captureScreenshot", { format: "png" })).result.data, "base64")); };
  await cdp("Page.enable"); await cdp("Runtime.enable");
  await cdp("Page.setInterceptFileChooserDialog", { enabled: true });                       // no window of the PC opens; each one that would is counted
  await cdp("Browser.setDownloadBehavior", { behavior: "deny", eventsEnabled: true });        // nothing is saved on the PC either, only counted
  await cdp("Emulation.setDeviceMetricsOverride", { width: 1500, height: 1000, deviceScaleFactor: 1, mobile: false });
  await cdp("Page.addScriptToEvaluateOnNewDocument", { source: "try{localStorage.setItem('lang','de');localStorage.setItem('expert','1')}catch(e){}" });
  const own = await ev("navigator.userAgent");
  const seen = `(e) => { const r = e.getBoundingClientRect(); return r.width > 0 && r.height > 0 && getComputedStyle(e).visibility !== "hidden"; }`;
  /* what leads to a file chooser and can be seen: the fields themselves, their labels, and the buttons that press one from the script */
  const SAVE = ["pl-prof-export", "pt-export", "webprofile-export", "rules-export", "snapshot-export", "config-export", "kl-dl", "export-log", "fm-download"];
  const ways = `[...document.querySelectorAll('input[type=file], label, .file-btn, a[download], #${SAVE.join(", #")}, [data-bd-up], [data-apr-lz4-add], [data-apr-emu-add]')]
    .filter((e) => (e.tagName !== "LABEL" || (e.control && e.control.type === "file")) && (${seen})(e)).map((e) => e.id || e.htmlFor || e.textContent.trim().slice(0, 40))`;
  const hint = `[...document.querySelectorAll(".ps5-only")].filter(${seen}).length`;
  /* a box that takes room although everything in it is hidden on the console: a row of buttons that are all gone, a card with nothing left */
  const empty = `[...document.querySelectorAll("div, section, article, p, label, li")].filter((e) => (${seen})(e) && e.querySelector(".pc-only, a[download]") && e.children.length
    && [...e.children].every((c) => getComputedStyle(c).display === "none") && ![...e.childNodes].some((n) => n.nodeType === 3 && n.nodeValue.trim()))
    .map((e) => (e.id ? "#" + e.id : e.className || e.tagName) + " " + Math.round(e.getBoundingClientRect().height) + "px")`;
  const PAGES = ["cooling", "games", "files", "payloads", "system", "profile", "log"], SUBS = ["#gm-tab-saves", "#gm-tab-pkg"];
  for (const con of [true, false]) {
    const who = con ? "console" : "PC";
    await cdp("Emulation.setUserAgentOverride", { userAgent: con ? PS5 : own });
    await cdp("Page.navigate", { url: `http://127.0.0.1:${port}/index.html?${who}` }); await sleep(4500);
    is(who + ": the mark of the page", (await ev(`document.documentElement.classList.contains("ps5")`)) === con);
    let found = [], hints = 0, hollow = [];
    const look = async (name) => { const w = await ev(ways); found.push(...w.map((x) => name + ": " + x)); hints += await ev(hint); hollow.push(...(await ev(empty)).map((x) => name + ": " + x)); };
    for (const p of PAGES) {
      if (!(await ev(`(() => { const b = document.querySelector('button.tab[data-page="${p}"]'); if (!b) return false; b.click(); return true; })()`))) continue;
      await sleep(900);
      if (p === "system") { await ev(`(() => { const x = document.querySelector("#expert-mode"); if (x && !x.checked) x.click(); })()`); await sleep(900); }
      await look(p); await shot(`${who}-${p}`);
      if (shots) for (let i = 0; i < 6; i++) {
        if (!(await ev(`(() => { const h = [...document.querySelectorAll(".ps5-only, .pc-only")].filter(${seen})[${i}]; if (h) h.scrollIntoView({ block: "center" }); return !!h; })()`))) break;
        await sleep(200); await shot(`${who}-${p}-${i}`);
      }
      if (p === "games") for (const s of SUBS) {
        if (!(await ev(`(() => { const b = document.querySelector("${s}"); if (!b) return false; b.click(); return true; })()`))) continue;
        await sleep(1200);
        if (s === "#gm-tab-saves") { await ev(`document.querySelector('[data-sv-go="other"]').click()`); await sleep(700); }
        await look(p + s); await ev(`(() => { const h = [...document.querySelectorAll(".ps5-only, .pc-only")].filter(${seen})[0]; if (h) h.scrollIntoView({ block: "center" }); })()`); await sleep(200); await shot(`${who}-${s.slice(1)}`);
      }
    }
    if (con) { is("console: nothing leads to a file chooser or saves a file", found.length === 0, found); is("console: a sentence says where it goes", hints >= 3, hints); is("console: no box is left empty", hollow.length === 0, hollow); }
    else { is("PC: the ways are there", found.length >= 6 && found.some((x) => x.includes("fm-upload")), found); is("PC: and no sentence of the console", hints === 0, hints); }
    /* each field pressed all the same, by script and by its label, as a new button without the class would */
    choosers = 0;
    const n = await ev(`document.querySelectorAll("input[type=file]").length`);
    for (let i = 0; i < n; i++) { await ev(`document.querySelectorAll("input[type=file]")[${i}].click(); 0`, true); await sleep(60); }
    await ev(`document.querySelectorAll(".file-btn").forEach((b) => b.click()); 0`, true); await sleep(200);
    await ev(`document.querySelector("#fm-upload-lbl").click(); 0`, true); await sleep(300);
    if (con) {
      is("console: no file chooser opens", choosers === 0, { choosers, n });
      is("console: and the page says why", /nur am PC oder Handy/.test(await ev("document.body.innerText")));
    } else is("PC: a file chooser opens", choosers >= 1, { choosers, n });
    /* the exports pressed all the same */
    saves = 0;
    let said = 0;                                                            // after each one: the message of the next takes its place
    for (const b of SAVE.filter((x) => x !== "fm-download")) {
      await ev(`document.querySelector("#${b}").click(); 0`, true);
      for (let i = 0; i < 4; i++) { await sleep(90); if (await ev(`/kann nichts speichern/.test([...document.querySelectorAll("[id*=toast], [class*=toast]")].map((e) => e.textContent).join(" "))`)) { said++; break; } }
    }
    await sleep(600);
    if (con) { is("console: nothing is saved", saves === 0, saves); is("console: and the page says why, too", said >= 1, said); }
    else is("PC: the exports save", saves >= 3, saves);
  }
  await sleep(200); is("no script error", errors.length === 0, errors);
} catch (e) { bad++; console.log("FAIL", e.stack || e); }
finally { br.kill(); srv.kill(); }
console.log(`webps5: ${good} ok, ${bad} failed`);
process.exit(bad ? 1 : 0);
