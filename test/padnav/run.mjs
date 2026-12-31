// Host test (21.12.2026): the D-pad in the browser interface. Needs Python 3, Node 22+ and Edge or Chromium (BROWSER=path).
//   node test/padnav/run.mjs [--web <another demo_server.py>] [--shots <folder>]
// The browser of the console is imitated (read in its WebKit library, firmware 12.00): an arrow key the page does not stop looks, from the point under
// the pointer, for the nearest element that can take the focus, inside the nearest scrollable box first, and puts the pointer on its middle.
import { spawn } from "node:child_process";
import { mkdtempSync, writeFileSync, existsSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, dirname } from "node:path";
import { fileURLToPath } from "node:url";
const here = dirname(fileURLToPath(import.meta.url)), repo = join(here, "..", "..");
const arg = (n) => { const i = process.argv.indexOf(n); return i > 0 ? process.argv[i + 1] : ""; };
const web = arg("--web"), shots = arg("--shots");
const port = 8400 + Math.floor(Math.random() * 400), dbg = port + 500;
const browser = process.env.BROWSER || ["C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe", "/usr/bin/chromium", "/usr/bin/google-chrome"].find(existsSync);
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const srv = spawn(process.env.PYTHON || (process.platform === "win32" ? "python" : "python3"), ["-X", "utf8", web ? web : join(repo, "tools/demo/demo_server.py"), "--port", String(port)], { stdio: "ignore" });
const br = spawn(browser, ["--headless=new", `--remote-debugging-port=${dbg}`, `--user-data-dir=${mkdtempSync(join(tmpdir(), "padnav-"))}`, "--no-first-run", ...(process.platform === "win32" ? [] : ["--no-sandbox"]), "--window-size=1540,720",
  "--user-agent=Mozilla/5.0 (PlayStation; PlayStation 5/12.00) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/17.0 Safari/605.1.15", "about:blank"], { stdio: "ignore" });
let bad = 0, good = 0;
const is = (name, ok, more = "") => { if (ok) good++; else { bad++; console.log(`FAIL ${name}${more ? `: ${more}` : ""}`); } };
const NATIVE = () => {
  const T = window.T = { x: 700, y: 400 };
  const can = (e) => e.hasAttribute("tabindex") || (/^(BUTTON|INPUT|SELECT|TEXTAREA)$/.test(e.tagName) && !e.disabled && e.type !== "hidden") || (e.tagName === "A" && e.hasAttribute("href")) || e.tagName === "SUMMARY";
  const rolls = (e) => e.scrollHeight > e.clientHeight + 1 && /(auto|scroll)/.test(getComputedStyle(e).overflowY);
  T.move = (x, y) => { T.x = x; T.y = y; const h = document.elementFromPoint(x, y) || document.body; h.dispatchEvent(new MouseEvent("mousemove", { bubbles: true, clientX: x, clientY: y })); };
  T.key = (k) => {
    const ev = new KeyboardEvent("keydown", { key: k, bubbles: true, cancelable: true });
    const on = document.activeElement || document.body;
    on.dispatchEvent(ev);
    if (ev.defaultPrevented) return "stopped";
    if (/^(SELECT|TEXTAREA)$/.test(on.tagName)) return "field";
    const under = document.elementFromPoint(T.x, T.y) || document.body;
    let s = under; while (s && !can(s)) s = s.parentElement;
    const r = s ? s.getBoundingClientRect() : { left: T.x, right: T.x + 1, top: T.y, bottom: T.y + 1 };
    const d = k.slice(5);
    const dist = (c) => (d === "Down" ? c.top - r.bottom : d === "Up" ? r.top - c.bottom : d === "Right" ? c.left - r.right : r.left - c.right);
    const side = (c) => (/Up|Down/.test(d) ? Math.max(0, c.left - r.right, r.left - c.right) : Math.max(0, c.top - r.bottom, r.top - c.bottom));
    for (let box = under; box; box = box.parentElement) {
      if (box !== document.documentElement && !rolls(box)) continue;
      const l = [...box.querySelectorAll("*")].filter((e) => e !== s && can(e)).map((e) => ({ e, c: e.getBoundingClientRect() }))
        .filter((o) => o.c.width > 0 && o.c.height > 0 && o.c.bottom > 0 && o.c.top < innerHeight && o.c.right > 0 && o.c.left < innerWidth && dist(o.c) >= 0);
      if (!l.length) continue;
      const b = l.reduce((a, o) => (dist(o.c) + 2 * side(o.c) < dist(a.c) + 2 * side(a.c) ? o : a));
      T.next = { x: (b.c.left + b.c.right) / 2, y: (b.c.top + b.c.bottom) / 2 };
      return "moved";
    }
    return "none";
  };
  T.press = async (k) => { T.next = null; const how = T.key(k); await new Promise((r) => setTimeout(r, 1)); if (T.next) T.move(T.next.x, T.next.y); return how; };
  const shut = (e) => { for (let p = e.parentElement; p; p = p.parentElement) if (p !== document.documentElement && p.clientHeight < 2 && getComputedStyle(p).overflowY !== "visible") return true; return false; };
  T.items = (scope) => [...scope.querySelectorAll("a[href], button, input, select, textarea, summary, [role=button], [tabindex]:not([tabindex='-1'])")].filter((e) => {
    const r = e.getBoundingClientRect(); return !e.disabled && e.type !== "hidden" && r.width >= 6 && r.height >= 6 && getComputedStyle(e).visibility !== "hidden" && !e.closest(".pad-stage") && !shut(e); });
  T.at = () => { const h = document.elementFromPoint(T.x, T.y); if (!h) return null; const l = T.items(document).filter((e) => e.contains(h)); if (l.length) return l.pop(); const lb = h.closest("label"); return lb && lb.control ? lb.control : null; };
  T.name = (e) => (e ? `${e.tagName.toLowerCase()}${e.id ? `#${e.id}` : ""}${e.className && typeof e.className === "string" ? `.${e.className.split(" ").slice(0, 2).join(".")}` : ""} "${(e.getAttribute("aria-label") || e.textContent || "").trim().slice(0, 24)}"` : "nothing");
  T.put = (e) => { e.scrollIntoView({ block: "center" }); const r = e.getBoundingClientRect(); T.move((r.left + r.right) / 2, (Math.max(0, r.top) + Math.min(innerHeight, r.bottom)) / 2); };
  /* from every element in all four directions: what can be reached from the first, and does the pointer leave the scope */
  T.walk = async (scope, stay) => {
    const all = T.items(scope), to = new Map(), out = [];
    for (const e of all) {
      const l = [];
      for (const k of ["ArrowDown", "ArrowUp", "ArrowLeft", "ArrowRight"]) {
        T.put(e); if (document.activeElement) document.activeElement.blur();
        if (T.at() !== e) break;
        let n = null;
        for (let i = 0; i < 25; i++) { const y = scrollY + scope.scrollTop; await T.press(k); n = T.at(); if (stay && !scope.contains(document.elementFromPoint(T.x, T.y))) { out.push(`${T.name(e)} ${k} -> ${T.name(n)}`); break; } if ((n && n !== e) || y === scrollY + scope.scrollTop) break; }
        if (n) l.push(n);
      }
      to.set(e, l);
    }
    const seen = new Set(), todo = all.length ? [all[0]] : [];
    while (todo.length) { const e = todo.pop(); if (seen.has(e)) continue; seen.add(e); (to.get(e) || []).forEach((n) => { if (!seen.has(n)) todo.push(n); }); }
    return { n: all.length, lost: all.filter((e) => !seen.has(e)).map((e) => `${T.name(e)}${e.isConnected ? "" : " (gone)"} in ${e.parentElement ? T.name(e.parentElement).slice(0, 60) : "-"} from ${[...to].filter(([, l]) => l.includes(e)).length} first ${T.name(all[0])}`), out };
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
  const send = (method, params = {}) => new Promise((r) => { wait.set(++id, r); sock.send(JSON.stringify({ id, method, params })); });
  const run = async (f, ...a) => { const d = await send("Runtime.evaluate", { expression: typeof f === "string" ? f : `(${f})(${a.map((x) => JSON.stringify(x)).join(",")})`, awaitPromise: true, returnByValue: true });
    /* no result at all: the page went away while it was asked (load() below waits that out) */
    if (d.error) throw Object.assign(new Error(`no answer from the page: ${d.error.message}`), { swapped: true });
    if (d.result.exceptionDetails) throw new Error(JSON.stringify(d.result.exceptionDetails.exception || d.result.exceptionDetails).slice(0, 600)); return d.result.result.value; };
  const shot = async (n) => { if (shots) writeFileSync(join(shots, `${n}.png`), Buffer.from((await send("Page.captureScreenshot")).result.data, "base64")); };
  /* a busy machine takes longer than any fixed time: wait for what the next step needs */
  const until = async (sel) => { for (let i = 0; i < 80; i++) { if (await run((q) => { const e = document.querySelector(q); return !!e && e.getClientRects().length > 0; }, sel)) return; await sleep(250); } throw new Error(`not on the page: ${sel}`); };
  /* the old page still answers, or breaks off in mid-answer, until the new one has taken its place: on a slow machine well after any fixed wait (two red runs
     on GitHub, 23.12.2026). So the old page is marked, and the new one counts once the mark is gone and the app has its first answer. Even then the
     page can still be pushed aside (a third red run, 24.12.2026; most likely by the browser's own empty first page coming late): then the app is asked for
     again, and the page counts only if it is still the same one after the pause. */
  const asked = async (f, ...a) => { try { return await run(f, ...a); } catch (e) { if (!e.swapped) throw e; return undefined; } };   /* undefined: the page went away meanwhile */
  const load = async (h = 720) => {
    await send("Emulation.setDeviceMetricsOverride", { width: 1540, height: h, deviceScaleFactor: 1, mobile: false });
    const state = (own) => {
      if (window.OLD_PAGE) return "old";
      if (location.port !== own) return "other";
      const c = document.querySelector("#conn-text"), tab = document.querySelector('.tab[data-page="files"]');
      return document.readyState === "complete" && !!c && !/Verbinde/.test(c.textContent) && !!tab && tab.getClientRects().length > 0 ? "there" : "loading";
    };
    const go = async () => {
      for (let i = 0; i < 40 && !(await asked("window.OLD_PAGE = 1")); i++) await sleep(250);
      await send("Page.navigate", { url: `http://127.0.0.1:${port}/` });
    };
    await go();
    for (let i = 0, again = 0; i < 240; i++) {
      await sleep(250);
      const s = await asked(state, String(port));
      if (s === "other" && again++ < 5) { console.log("the browser's first page came late: asked for the app again"); await go(); }
      if (s !== "there" || !(await asked("window.NEW_PAGE = 1"))) continue;
      await sleep(2000);
      if (await asked("window.NEW_PAGE === 1")) return run(NATIVE);
    }
    throw new Error("the page did not load");
  };
  await load();
  if (arg("--eval")) { const { readFileSync } = await import("node:fs"); console.log(JSON.stringify(await run(readFileSync(arg("--eval"), "utf8")), null, 1)); throw new Error("eval only"); }
  const only = arg("--only");
  for (const p of ["cooling", "games", "emulators", "files", "payloads", "system", "profile", "log", "credits"]) {
    if (only && !only.split(",").includes(p)) continue;
    await run((q) => document.querySelector(`.tab[data-page="${q}"]`).click(), p); await sleep(900);
    const subs = p === "games" ? await run(() => [...document.querySelectorAll("#page-games [role=tab]")].map((e) => e.id)) : p === "log" ? ["log-tab-app", "log-tab-klog"] : [""];
    for (const s of subs) {
      if (s) { await run((q) => document.getElementById(q).click(), s); await sleep(700); }
      await run(async () => { let n = -1; for (let i = 0; i < 12; i++) { const l = document.querySelectorAll(".page.active button").length; if (l === n) break; n = l; await new Promise((r) => setTimeout(r, 400)); } });
      const w = await run(() => T.walk(document.querySelector(".page.active") || document.body, false));
      console.log(`${p} ${s}: ${w.n} elements, ${w.lost.length} not reached`);
      is(`${p} ${s} reachable`, !w.lost.length, w.lost.slice(0, 12).join(" | "));
      /* the four parts behind the tiles of the saves: the way back stands in the row of the tabs, left of "Aktualisieren" */
      for (const v of s === "gm-tab-saves" ? ["backup", "restore", "auto", "other"] : []) {
        await run((q) => document.querySelector(`#gm-pane-saves .sv-tile[data-sv-go="${q}"]`).click(), v); await sleep(500);
        const row = await run(() => { const [h, k, r] = ["#gm-tab-hist", "#sv-back", "#sv-reload"].map((q) => document.querySelector(q).getBoundingClientRect()); return Math.abs(h.top - k.top) < 2 && Math.abs(k.top - r.top) < 2 && k.width > 0 && k.right <= r.left && k.top >= 0; });
        is(`saves ${v}: the way back in the row of the tabs`, row);
        const u = await run(() => T.walk(document.querySelector(".page.active"), false));
        console.log(`${p} ${s} ${v}: ${u.n} elements, ${u.lost.length} not reached`);
        is(`${p} ${s} ${v} reachable`, !u.lost.length, u.lost.slice(0, 12).join(" | "));
        await run(() => document.querySelector("#sv-back").click()); await sleep(200);
        is(`saves ${v}: back to the start`, await run((q) => document.querySelector("#gm-pane-saves").dataset.view === "home" && document.querySelector("#sv-back").hidden && document.activeElement.dataset.svGo === q, v));
      }
    }
  }
  if (!only || only === "layers") {
    await run(() => document.querySelector('.tab[data-page="files"]').click()); await until("[data-fm-menu]"); await sleep(900);
    /* the menu of a file: the pointer stands in it at once and stays in it */
    for (const which of ["first", "last"]) {
      await run((w) => { const l = [...document.querySelectorAll("[data-fm-menu]")]; const b = w === "first" ? l[0] : l[l.length - 1]; T.put(b); b.click(); }, which); await sleep(80);
      is(`menu (${which}): pointer inside`, await run(() => !!document.elementFromPoint(T.x, T.y).closest(".fm-menu")), await run(() => T.name(document.elementFromPoint(T.x, T.y))));
      await shot(`menu-${which}`);
      const w = await run(() => T.walk(document.querySelector(".fm-menu"), true));
      is(`menu (${which}) stays`, !w.out.length && !w.lost.length, [...w.out, ...w.lost].slice(0, 5).join(" | "));
      await run(async () => { for (let i = 0; i < 20; i++) await T.press("ArrowDown"); }); is(`menu (${which}) 20 x down`, await run(() => !!document.elementFromPoint(T.x, T.y).closest(".fm-menu")));
      await run(() => document.querySelector("#page-files").click());
    }
    /* windows of all kinds, opened with the pointer far away */
    const open = { "new folder": () => [...document.querySelectorAll("#page-files button")].find((b) => /Neuer Ordner/.test(b.textContent)), network: () => [...document.querySelectorAll("#page-files button")].find((b) => /Netzwerk/.test(b.textContent)),
      delete: () => { const m = document.querySelectorAll("[data-fm-menu]"); m[m.length - 1].click(); return document.querySelector(".fm-menu-danger"); }, "copy to": () => { document.querySelector("[data-fm-menu]").click(); return [...document.querySelectorAll(".fm-menu button")].find((b) => /Kopieren nach/.test(b.textContent)); } };
    const places = {};
    for (const [n, f] of Object.entries(open)) for (const at of [[40, 400], [1500, 700], [700, 20]]) {
      const there = await run(`(()=>{const b=(${f})(); if(!b) return false; T.move(${at[0]},${at[1]}); b.click(); return true;})()`); await sleep(500);
      if (!there) { is(`${n}: button there`, false); break; }
      const r = await run(() => { const o = [...document.querySelectorAll(".gm-overlay")].find((e) => !e.hidden), d = o && o.querySelector(".cp-dialog"); if (!d) return null; const b = d.getBoundingClientRect(); return { inside: d.contains(document.elementFromPoint(T.x, T.y)), fits: b.left >= 0 && b.top >= 0 && b.right <= innerWidth && b.bottom <= innerHeight,
        mid: Math.max(Math.abs(b.left + b.right - document.documentElement.clientWidth), Math.abs(b.top + b.bottom - innerHeight)) / 2, where: `${Math.round(b.left)},${Math.round(b.top)}` }; });
      is(`${n} from ${at}: open`, !!r); if (!r) break;
      is(`${n} from ${at}: window on the screen`, r.fits); is(`${n} from ${at}: window in the middle`, r.mid <= 12, `${Math.round(r.mid)} px beside it`);
      is(`${n} from ${at}: always the same place`, (places[n] ??= r.where) === r.where, `${places[n]} and ${r.where}`);
      await run(() => T.press("ArrowDown")); if (!(await run(() => document.querySelector(".gm-overlay:not([hidden]) .cp-dialog").contains(document.elementFromPoint(T.x, T.y))))) await run(() => T.press("ArrowDown"));
      is(`${n} from ${at}: the pointer comes in`, await run(() => document.querySelector(".gm-overlay:not([hidden]) .cp-dialog").contains(document.elementFromPoint(T.x, T.y))));
      await shot(`${n.replace(" ", "-")}-${at[0]}`);
      await run(() => { const a = document.activeElement; if (a) a.blur(); });
      for (const k of ["ArrowRight", "ArrowDown", "ArrowLeft", "ArrowUp"]) { await run(async (q) => { for (let i = 0; i < 6; i++) await T.press(q); }, k); is(`${n}: 6 x ${k} stays`, await run(() => !!document.elementFromPoint(T.x, T.y).closest(".cp-dialog"))); }
      const w = await run(() => T.walk([...document.querySelectorAll(".gm-overlay")].find((e) => !e.hidden).querySelector(".cp-dialog"), true));
      is(`${n}: all reached, none outside`, !w.out.length && !w.lost.length, [...w.out, ...w.lost].slice(0, 5).join(" | "));
      await run(() => { const x = [...document.querySelectorAll(".gm-overlay")].find((e) => !e.hidden).querySelector(".cp-x"); x.click(); }); await sleep(120);
    }
  }
  if (!only || only === "layers") {
    /* the question of the Circle button, wherever the pointer stands */
    await run(() => document.querySelector('.tab[data-page="cooling"]').click()); await sleep(700);
    let first = "";
    for (const at of [[1460, 200], [60, 215], [1320, 280], [700, 700]]) {
      await run((a) => { T.move(a[0], a[1]); history.back(); }, at); await sleep(400);
      const r = await run(() => { const o = document.querySelector(".gm-overlay:not([hidden])"), d = o && o.querySelector(".cp-dialog"); if (!d) return null; const b = d.getBoundingClientRect(); return { t: d.textContent, x: Math.abs(b.left + b.right - document.documentElement.clientWidth) / 2, y: Math.abs(b.top + b.bottom - innerHeight) / 2, where: `${Math.round(b.left)},${Math.round(b.top)}` }; });
      is(`close the browser, from ${at}: asked`, !!r && /Browser schließen/.test(r.t), r && r.t); if (!r) break;
      is(`close the browser, from ${at}: in the middle`, r.x <= 12 && r.y <= 12 && (first ||= r.where) === r.where, `${r.where}, first ${first}`);
      if (at[0] === 60) await shot("schliessen");
      await run(() => history.back()); await sleep(300);
      is(`close the browser, from ${at}: a short press closes it`, await run(() => !document.querySelector(".gm-overlay:not([hidden])")));
    }
  }
  if (!only || only === "empty") {
    /* the pointer on an empty spot (brought there with the stick): each direction goes to the next target that lies that way */
    for (const p of ["cooling", "games", "files", "system"]) {
      await run((q) => document.querySelector(`.tab[data-page="${q}"]`).click(), p); await sleep(900);
      const spots = await run(() => { const out = []; for (let y = 60; y < innerHeight - 40; y += 70) for (let x = 30; x < innerWidth - 30; x += 90) { T.move(x, y); if (!T.at() && !document.elementFromPoint(x, y).closest("input, select, textarea, label, .gm-overlay")) out.push([x, y]); } return out.filter((_, i) => i % 7 === 0).slice(0, 10); });
      is(`${p}: empty spots found`, spots.length >= 3, String(spots.length));
      const bad = [];
      for (const s of spots) for (const k of ["ArrowLeft", "ArrowRight", "ArrowUp", "ArrowDown"]) {
        const r = await run(async (a) => {
          scrollTo(0, 0); T.move(a.s[0], a.s[1]);
          const d = { ArrowLeft: [-1, 0], ArrowRight: [1, 0], ArrowUp: [0, -1], ArrowDown: [0, 1] }[a.k];
          const any = T.items(document).some((e) => { const c = e.getBoundingClientRect(); return c.bottom > 0 && c.top < innerHeight && c.right > 0 && c.left < innerWidth && ((c.left + c.right) / 2 - a.s[0]) * d[0] + ((c.top + c.bottom) / 2 - a.s[1]) * d[1] > 0; });
          const y0 = scrollY; await T.press(a.k);
          return { any, ok: !!T.at() || scrollY !== y0 };
        }, { s, k });
        if (r.any && !r.ok) bad.push(`${s} ${k}`);
      }
      is(`${p}: from an empty spot the pad goes on`, !bad.length, bad.slice(0, 6).join(" | "));
    }
  }
  if (!only || only === "fields") {
    /* fields give the keys back, sliders keep left and right, the info box of a game holds the pointer */
    await run(() => document.querySelector('.tab[data-page="cooling"]').click()); await sleep(900);
    const sl = await run(async () => {
      const r = T.items(document.querySelector(".page.active")).find((e) => e.type === "range"); if (!r) return null;
      const out = []; r.addEventListener("input", () => out.push("input"));
      T.put(r); const a = Number(r.value); await T.press("ArrowRight"); const b = Number(r.value); await T.press("ArrowLeft"); const c = Number(r.value); const here = T.at() === r;
      r.focus(); await T.press("ArrowDown"); const kept = Number(r.value) === c; await T.press("ArrowDown");
      return { step: b !== a && c === a, events: out.length === 2, here, kept, left: T.at() !== r };
    });
    is("slider there", !!sl); if (sl) for (const [k, v] of Object.entries(sl)) is(`slider ${k}`, v);
    for (const [page, sel] of [["files", "#fm-sort"], ["files", ".fm-q input"], ["profile", "#user-name"], ["emulators", "#em-place"]]) {
      await run((q) => document.querySelector(`.tab[data-page="${q}"]`).click(), page); await until(sel); await sleep(900);
      const f = await run(async (q) => { const e = document.querySelector(q); if (!e) return null; T.put(e); e.focus(); const v = e.value; await T.press("ArrowDown"); await T.press("ArrowDown"); return { same: e.value === v, left: T.at() !== e && document.activeElement !== e }; }, sel);
      is(`${sel}: value kept and left after two presses`, !!f && f.same && f.left, JSON.stringify(f));
    }
    // the games page keeps the sub-tab seen last (the loop above ends on "Verlauf"): the cards are in the library
    await run(() => { document.querySelector('.tab[data-page="games"]').click(); document.querySelector("#gm-tab-lib").click(); });
    await until(".gm-info"); await sleep(1800);
    const g = await run(async () => {
      const b = [...document.querySelectorAll(".gm-info")].find((x) => x.offsetParent); if (!b) return null; T.put(b); b.click(); await new Promise((r) => setTimeout(r, 100));
      const res = []; for (const k of ["ArrowDown", "ArrowRight", "ArrowUp", "ArrowLeft"]) { for (let i = 0; i < 3; i++) await T.press(k); res.push(!!document.elementFromPoint(T.x, T.y).closest(".gm-pop")); }
      document.querySelector(".gm-pop-x").click(); await T.press("ArrowDown"); return { in: res.every(Boolean), out: !!T.at() };
    });
    is("info box holds the pointer", !!g && g.in && g.out, JSON.stringify(g));
  }
  sock.close();
} catch (e) { console.log("ERROR", e.message); bad++; } finally { br.kill(); srv.kill(); }
console.log(`padnav: ${good} ok, ${bad} failed`);
process.exit(bad ? 1 : 0);
