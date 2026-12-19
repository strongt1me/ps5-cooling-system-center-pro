/* PS5 Temperature Manager — dashboard logic.
 *
 * Reads /api/v1/status once a second and /api/v1/system every ten. Anything
 * the console does not report is left blank rather than filled with a guess:
 * the PS5 has no separate GPU sensor and no GPU load counter, so those simply
 * do not appear.
 */
(() => {
  "use strict";

  const HISTORY = 120;                 /* 2 minutes at one sample per second */
  const W = 720, H = 210;
  const DIAG_WINDOW_KEY = "ps5tm.diagWindowMin";
  const EXPERT_MODE_KEY = "ps5tm.expertMode";
  const FULLSCREEN_KEY = "ps5tm.fullscreen";      /* "1" = beim ersten Druck Vollbild, "0" = nicht; ohne Eintrag: nur im Browser der PS5 */
  const CHANRAW_CONFIRMED_ONLY_KEY = "ps5tm.chanrawConfirmedOnly";
  const RISKY_AUTO_KEY = "ps5tm.riskyAuto";
  const RISKY_AUTO_INTERVAL_KEY = "ps5tm.riskyAutoIntervalSec";
  const MON_ALERT_ENABLED_KEY = "ps5tm.monitorAlert.enabled";
  const MON_ALERT_WARN_C_KEY = "ps5tm.monitorAlert.warnC";
  const MON_ALERT_HOT_C_KEY = "ps5tm.monitorAlert.hotC";
  const MON_ALERT_FAN_MIN_KEY = "ps5tm.monitorAlert.fanMinPct";
  const FAN_CURVE_TEMP_MIN = 45;
  const FAN_CURVE_TEMP_MAX = 91;      /* = PS5TM_THRESHOLD_MAX_C (the backend clamps to 45..91 since 07.10.2026; it was 80) */
  /* Die Soll-Drehzahl für die Anzeige: Die Konsole dreht im Leerlauf nie unter ihren eigenen Mindestwert (gelernt, fan.floor_pct); darunter
     gibt es keine „Abweichung“, die der Regelung anzulasten wäre. */
  const fanSoll = (F) => {
    const t = F.target_duty_pct, fl = F.floor_pct;
    return (F.automatic && Number.isFinite(fl) && fl > t) ? fl : t;
  };
  /* fanPctNum: measured fan duty as a number with one decimal place.
     Uses measured_duty_pct10 (tenths, 0-1024 scaled) when available so
     small PWM steps show as 19.5 % instead of rounding everything to 20 %.
     Falls back to the integer measured_duty_pct for older firmware builds. */
  const fanPctNum = (F) => {
    if (!F.measured_valid) return null;
    return (F.measured_duty_pct10 != null && Number.isFinite(F.measured_duty_pct10))
      ? F.measured_duty_pct10 / 10
      : F.measured_duty_pct;
  };
  /* fanPctStr: formatted string, one decimal place in the page language (e.g. "19,5") */
  const fanPctStr = (F) => {
    const v = fanPctNum(F);
    return v === null ? "--" : num(v, 1);
  };
  let lastFanPctStr = "--";
  const floorText = (F) => {
    const has = (v) => Number.isFinite(v) && v >= 0;
    if (has(F.floor_idle_pct) && has(F.floor_game_pct)) return `${F.floor_idle_pct} % im Leerlauf · ${F.floor_game_pct} % im Spiel`;
    if (has(F.floor_idle_pct)) return `${F.floor_idle_pct} % im Leerlauf`;
    if (has(F.floor_game_pct)) return `${F.floor_game_pct} % im Spiel`;
    return "wird gelernt …";
  };
  let probeDirty = false;             /* the "Zusatzabfragen" boxes were ticked but not saved: a reload of the settings must not undo that */
  const FAN_CURVE_MAX_POINTS = 8;
  const FAN_CURVE_DEFAULT = [
    { temperature_c: 45, duty_pct: 0 },
    { temperature_c: 68, duty_pct: 0 },
    { temperature_c: 72, duty_pct: 15 },
    { temperature_c: 76, duty_pct: 35 },
    { temperature_c: 80, duty_pct: 75 }
  ];
  const WEB_PROFILE_FORMAT = "ps5tm-web-profile-v1";
  const MON_ALERT_PRESETS = {
    quiet: { warn_c: 77, hot_c: 82, fan_min_pct: 24 },
    standard: { warn_c: 74, hot_c: 79, fan_min_pct: 28 },
    strict: { warn_c: 71, hot_c: 76, fan_min_pct: 32 }
  };

  const state = {
    page: "cooling",
    driveHoldUntil: 0,                 /* Date.now() until which /api/v1/drives is not asked: an eject is under way or just ended (03.12.2026) */
    cfg: null,
    status: null,
    hist: [],                          /* {cpu, soc, fan, t} */
    fanDiagHist: [],                   /* {target, measured} for 60s sparkline */
    diagEvents: [],                    /* {ts, tag, title, detail} */
    lastAmpelLevel: null,
    lastFanDiagLevel: null,
    diagWindowMin: 2,
    expertMode: false,
    chanrawConfirmedOnly: false,
    riskyAutoOn: false,
    riskyAutoIntervalSec: 15,
    riskyAutoTimer: null,
    riskyBusy: false,
    probeDiagSession: null,
    probeDiagTickTimer: null,
    probeDiagBusy: 0,                  /* writes of the page's own in flight */
    monitorAlertEnabled: false,
    monitorWarnC: 74,
    monitorHotC: 79,
    monitorFanMinPct: 28,
    monitorAlertLevel: null,
    monitorAlertEvents: [],
    powerHist: [],                    /* {ts, uptimeSec, idleSec, mode, socPowerW|null} */
    logTailOn: false,
    logTailTimer: null,
    logTailBusy: false,
    toastTimer: null,
    targetDirty: false
  };

  /* Zahlen und Zeiten richten sich nach der gewählten Sprache (i18n-boot.js setzt PS5_LOCALE, z. B. "en-GB"). */
  const LOCALE = window.PS5_LOCALE || "de-DE";

  const $  = (s) => document.querySelector(s);
  const $$ = (s) => [...document.querySelectorAll(s)];
  /* Schreibt nur, wenn sich etwas geändert hat (Durchsicht 19.10.2026): Die Statusabfrage setzt jede Sekunde Dutzende
     Texte, meist dieselben; jedes Schreiben löste Layout und in anderen Sprachen die Übersetzung erneut aus. __t ist der
     zuletzt gesetzte Wert, __tc der Text, der danach dastand (nach einer Übersetzung ein anderer) — so fällt auch auf,
     wenn jemand den Knoten zwischendurch anders beschrieben hat. */
  const txt = (sel, v) => {
    const n = $(sel);
    if (!n) return;
    if (n.__t === v) {
      if (n.__tc === undefined) { n.__tc = n.textContent; return; }
      if (n.__tc === n.textContent) return;
    }
    n.__t = v;
    n.__tc = undefined;
    n.textContent = v;
  };
  /* dasselbe für ganze Blöcke: neu gebaut wird nur bei geändertem HTML */
  const setHtml = (el, html) => {
    if (!el || el.__h === html) return;
    el.__h = html;
    el.innerHTML = html;
  };

  /* ── Hilfen ─────────────────────────────────────────────────────── */

  const num = (v, digits = 0) =>
    Number(v).toLocaleString(LOCALE, { minimumFractionDigits: digits,
                                        maximumFractionDigits: digits });

  /* Buchstaben, aus denen Initialen werden (Spielkarten, Pakete): lateinisch mit Akzenten, griechisch, kyrillisch,
     japanisch, chinesisch, koreanisch. Als Liste und ohne \p{L}: Ein Browser, der das nicht kennt, verwirft das ganze
     Skript, nicht nur diese Zeile. Vorher fielen kyrillische Namen ganz heraus (Prüfrunde 28.11.2026). */
  const LETTERS = "0-9A-Za-z\u00c0-\u00d6\u00d8-\u00f6\u00f8-\u024f\u0370-\u03ff\u0400-\u04ff" +
                  "\u3040-\u30ff\u3400-\u9fff\uac00-\ud7af";
  const NOT_LETTER_RE = new RegExp(`[^${LETTERS}]`, "g");
  const LETTER_RE = new RegExp(`[${LETTERS}]`, "g");

  const esc = (s) => String(s)
    .replace(/&/g, "&amp;")
    .replace(/</g, "&lt;")
    .replace(/>/g, "&gt;")
    .replace(/\"/g, "&quot;")
    .replace(/'/g, "&#39;");

  const bytes = (b) => {
    if (!b || b < 0) return "--";
    const u = ["B", "KB", "MB", "GB", "TB"];
    let i = 0, v = b;
    while (v >= 1024 && i < u.length - 1) { v /= 1024; i++; }
    return `${num(v, v < 10 && i > 2 ? 1 : 0)} ${u[i]}`;
  };

  const duration = (sec) => {
    if (!sec || sec < 0) return "--";
    const d = Math.floor(sec / 86400);
    const h = Math.floor((sec % 86400) / 3600);
    const m = Math.floor((sec % 3600) / 60);
    if (d) return d === 1 ? `${d} Tag, ${h} Std.` : `${d} Tage, ${h} Std.`;
    if (h) return `${h} Std. ${m} Min.`;
    return `${m} Min.`;
  };

  const offsetToHm = (mins) => {
    const m = Number(mins);
    if (!Number.isFinite(m)) return "--";
    const sign = m >= 0 ? "+" : "-";
    const a = Math.abs(Math.trunc(m));
    const h = Math.floor(a / 60);
    const mm = a % 60;
    return `UTC${sign}${String(h).padStart(2, "0")}:${String(mm).padStart(2, "0")}`;
  };

  /* Locale-Codes bleiben die Primärquelle. Diese Tabellen liefern nur
     vorsichtige UI-Hinweise, falls ein bekannter Wert auftaucht. */
  const LOCALE_LANGUAGE_HINTS = new Map([
    [0, "Japanisch"],
    [1, "Englisch (USA)"],
    [2, "Französisch"],
    [3, "Spanisch"],
    [4, "Deutsch"],
    [5, "Italienisch"],
    [6, "Niederländisch"],
    [7, "Portugiesisch"],
    [8, "Russisch"],
    [9, "Koreanisch"],
    [10, "Chinesisch (trad.)"],
    [11, "Chinesisch (vereinf.)"],
    [12, "Finnisch"],
    [13, "Schwedisch"],
    [14, "Dänisch"],
    [15, "Norwegisch"],
    [16, "Polnisch"],
    [17, "Portugiesisch (Brasilien)"],
    [18, "Englisch (UK)"],
    [19, "Türkisch"],
    [20, "Spanisch (Lateinamerika)"],
    [21, "Arabisch"],
    [22, "Französisch (Kanada)"],
    [23, "Tschechisch"],
    [24, "Ungarisch"],
    [25, "Griechisch"],
    [26, "Rumänisch"],
    [27, "Thai"],
    [28, "Vietnamesisch"],
    [29, "Indonesisch"]
  ]);

  /* Für die Region gibt es hier bewusst keine Deutungstabelle mehr.
   *
   * Es stand eine da, mit den Schlüsseln 0/1/2 für Japan/Nordamerika/Europa.
   * Sie konnte nie greifen: die Konsole liefert die Region als kurzen Text
   * aus der Registry, und `Number("...")` darauf ergibt NaN. Die Zeile
   * "Region (Best-Effort)" wurde deshalb seit ihrer Einführung kein einziges
   * Mal gezeichnet — der Fehler fiel nur niemandem auf, weil eine fehlende
   * Zeile aussieht wie ein fehlender Wert.
   *
   * Statt die Tabelle auf Text umzustellen und dabei zu raten, welcher Text
   * für welche Region steht, zeigt die Oberfläche jetzt den Rohwert. Was die
   * Konsole wirklich hineinschreibt, ist unbelegt; und ein falscher Name lädt
   * zu Entscheidungen ein, ein fehlender nicht. */

  const localeHint = (map, code) => {
    const n = Number(code);
    if (!Number.isFinite(n)) return "";
    return map.get(Math.trunc(n)) || "";
  };

  /* Long enough to be read (review 15.10.2026: warnings of two-click buttons and errors were gone after 3.8 s): about 60 ms a
     character, errors at least 8 s; a click on it closes it. Errors are announced at once (role alert). */
  const toast = (msg, kind) => {
    const el = $("#toast");
    const err = kind === "error";
    el.textContent = msg;
    el.classList.toggle("err", err);
    el.setAttribute("role", err ? "alert" : "status");
    el.classList.add("show");
    clearTimeout(state.toastTimer);
    const ms = Math.min(15000, Math.max(err ? 8000 : 3800, String(msg || "").length * 60));
    state.toastTimer = setTimeout(() => el.classList.remove("show"), ms);
  };
  $("#toast").addEventListener("click", () => { clearTimeout(state.toastTimer); $("#toast").classList.remove("show"); });

  /* A script error in the browser (the PS5's browser shows none) goes into the console's log, a few a minute at most, so that a
     dead button leaves a trace there (review 15.10.2026). */
  {
    let sent = 0, windowStart = 0;
    const report = (msg, where) => {
      const now = Date.now();
      if (now - windowStart > 60000) { windowStart = now; sent = 0; }
      if (++sent > 5) return;
      try {
        fetch("/api/v1/log/client", { method: "POST", headers: { "Content-Type": "application/json" },
          body: JSON.stringify({ msg: String(msg || "").slice(0, 300), where: String(where || "").slice(0, 120) }) }).catch(() => {});
      } catch (e) { /* nothing more to do */ }
    };
    window.addEventListener("error", (e) => report(e.message, `${(e.filename || "").split("/").pop()}:${e.lineno || 0}`));
    window.addEventListener("unhandledrejection", (e) => report(e.reason && e.reason.message ? e.reason.message : String(e.reason), "promise"));
  }

  /* Ein offenes Fenster (jedes .gm-overlay) hält die Seite dahinter fest (Wunsch vom 06.10.2026): Der rechte Stick
     scrollte im PS5-Browser die abgedunkelte Seite mit. html.modal-open sperrt ihr Scrollen; ein Rad- oder Stick-
     Ereignis außerhalb des Fensterinhalts wird verworfen, im Fenster scrollt nur das Fenster. */
  const modalOpen = () => !!document.querySelector(".gm-overlay:not([hidden])");
  const syncModal = () => document.documentElement.classList.toggle("modal-open", modalOpen());
  new MutationObserver(syncModal).observe(document.body, { childList: true, subtree: true, attributes: true, attributeFilter: ["hidden"] });
  document.addEventListener("wheel", (e) => {
    if (!modalOpen()) return;
    /* erlaubt, wenn unter dem Zeiger etwas im Fenster selbst scrollen kann (das Fenster oder ein Textfeld darin) */
    for (let el = e.target; el && el !== document.body; el = el.parentElement) {
      if (el.scrollHeight > el.clientHeight + 1 && /(auto|scroll)/.test(getComputedStyle(el).overflowY) && el.closest(".gm-overlay")) return;
    }
    e.preventDefault();
  }, { passive: false });

  /* Credits: Die Links zu GitHub sind nur anklickbar, wenn dieser Browser GitHub auch erreicht (Wunsch vom
     06.10.2026: auf der PS5 nur mit Internet, nicht schon mit Netzwerk). Bis das feststeht, sind sie Text. Geprüft
     wird beim Öffnen der Seite mit dem kleinen Symbolbild von github.com (die einzige fremde Adresse, die die
     Sicherheitsregeln der Seite erlauben, und nur für Bilder); die App selbst geht dafür nicht ins Internet. */
  const crLinks = () => $$("#page-credits a");
  crLinks().forEach((a) => {
    a.dataset.href = a.getAttribute("href");
    a.removeAttribute("href");
    a.classList.add("cr-off");
  });
  const crSet = (online) => {
    crLinks().forEach((a) => {
      if (online) { a.setAttribute("href", a.dataset.href); a.classList.remove("cr-off"); }
      else { a.removeAttribute("href"); a.classList.add("cr-off"); }
    });
    txt("#cr-net", online ? "Internet erreichbar: Die Links zu GitHub lassen sich anklicken."
      : "Keine Internetverbindung: Die Links zu GitHub sind deshalb nicht anklickbar.");
  };
  let crProbing = false;
  const crProbe = () => {
    if (crProbing) return;
    crProbing = true;
    txt("#cr-net", "Prüfe, ob GitHub erreichbar ist …");
    const img = new Image();
    let done = false;
    const end = (ok) => { if (done) return; done = true; crProbing = false; clearTimeout(t); crSet(ok); };
    const t = setTimeout(() => end(false), 6000);
    img.onload = () => end(true);
    img.onerror = () => end(false);
    img.src = `https://github.com/favicon.ico?t=${Date.now()}`;
  };

  const loadDiagWindowMin = () => {
    try {
      const raw = localStorage.getItem(DIAG_WINDOW_KEY);
      const v = Number(raw);
      return [2, 5, 10].includes(v) ? v : 2;
    } catch {
      return 2;
    }
  };

  const saveDiagWindowMin = (v) => {
    try { localStorage.setItem(DIAG_WINDOW_KEY, String(v)); } catch {}
  };

  /* Ab Werk aus (11.11.2026): Wer den Modus vorher eingeschaltet hatte, bekommt ihn einmal ausgeschaltet; danach gilt wieder seine Wahl. */
  const EXPERT_RESET_KEY = "ps5tm.expertReset";
  const expertResetOnce = () => {
    try {
      if (localStorage.getItem(EXPERT_RESET_KEY) !== "20261111") {
        localStorage.setItem(EXPERT_MODE_KEY, "0");
        localStorage.setItem(EXPERT_RESET_KEY, "20261111");
      }
    } catch {}
  };
  const loadExpertMode = () => {
    expertResetOnce();
    try {
      return localStorage.getItem(EXPERT_MODE_KEY) === "1";
    } catch {
      return false;
    }
  };

  const saveExpertMode = (on) => {
    try { localStorage.setItem(EXPERT_MODE_KEY, on ? "1" : "0"); } catch {}
  };

  const loadChanrawConfirmedOnly = () => {
    try {
      return localStorage.getItem(CHANRAW_CONFIRMED_ONLY_KEY) === "1";
    } catch {
      return false;
    }
  };

  const saveChanrawConfirmedOnly = (on) => {
    try { localStorage.setItem(CHANRAW_CONFIRMED_ONLY_KEY, on ? "1" : "0"); } catch {}
  };

  const loadRiskyAutoOn = () => {
    try {
      return localStorage.getItem(RISKY_AUTO_KEY) === "1";
    } catch {
      return false;
    }
  };

  const saveRiskyAutoOn = (on) => {
    try { localStorage.setItem(RISKY_AUTO_KEY, on ? "1" : "0"); } catch {}
  };

  const loadRiskyAutoIntervalSec = () => {
    try {
      const v = Number(localStorage.getItem(RISKY_AUTO_INTERVAL_KEY));
      return [10, 15, 30, 60].includes(v) ? v : 15;
    } catch {
      return 15;
    }
  };

  const saveRiskyAutoIntervalSec = (sec) => {
    try { localStorage.setItem(RISKY_AUTO_INTERVAL_KEY, String(sec)); } catch {}
  };

  const loadMonitorBool = (key, def = false) => {
    try {
      const raw = localStorage.getItem(key);
      if (raw === "1") return true;
      if (raw === "0") return false;
    } catch {}
    return def;
  };

  const saveMonitorBool = (key, val) => {
    try { localStorage.setItem(key, val ? "1" : "0"); } catch {}
  };

  const loadMonitorNum = (key, def, min, max) => {
    try {
      const raw = localStorage.getItem(key);
      /* nothing stored: Number(null) is 0, and that would pass for a value and give the minimum instead of the default */
      const v = raw === null || raw.trim() === "" ? NaN : Number(raw);
      if (Number.isFinite(v)) return Math.max(min, Math.min(max, Math.round(v)));
    } catch {}
    return def;
  };

  const saveMonitorNum = (key, val) => {
    try { localStorage.setItem(key, String(val)); } catch {}
  };

  const monitorLevelBadge = (lvl) => lvl === "hot"
    ? "<span class=\"badge hot\">KRITISCH</span>"
    : lvl === "warn"
      ? "<span class=\"badge warn\">WARNUNG</span>"
      : "<span class=\"badge ok\">OK</span>";

  const safeNum = (v) => {
    const n = Number(v);
    return Number.isFinite(n) ? n : null;
  };

  /* Unlike safeNum, an absent field stays absent: Number(null) would be 0. */
  const finiteOrNull = (v) => (typeof v === "number" && Number.isFinite(v) ? v : null);

  const clampInt = (v, min, max, fallback) => {
    const n = Number(v);
    if (!Number.isFinite(n)) return fallback;
    return Math.max(min, Math.min(max, Math.round(n)));
  };

  const normalizeCurvePoints = (points) => {
    const base = Array.isArray(points) ? points : [];
    const parsed = [];
    for (const p of base) {
      if (!p) continue;
      const t = clampInt(p.temperature_c, FAN_CURVE_TEMP_MIN, FAN_CURVE_TEMP_MAX, NaN);
      const d = clampInt(p.duty_pct, 0, 100, NaN);
      if (!Number.isFinite(t) || !Number.isFinite(d)) continue;
      parsed.push({ temperature_c: t, duty_pct: d });
    }

    const src = parsed.length >= 2 ? parsed : FAN_CURVE_DEFAULT.map((p) => ({ ...p }));
    src.sort((a, b) => a.temperature_c - b.temperature_c);

    const merged = [];
    for (const p of src) {
      const last = merged[merged.length - 1];
      if (last && last.temperature_c === p.temperature_c) {
        last.duty_pct = p.duty_pct;
      } else {
        merged.push({ ...p });
      }
    }

    if (merged.length < 2) return FAN_CURVE_DEFAULT.map((p) => ({ ...p }));
    return merged.slice(0, FAN_CURVE_MAX_POINTS);
  };

  const fmtDelta = (cur, ref, unit = "") => {
    const a = safeNum(cur);
    const b = safeNum(ref);
    if (a === null || b === null) return "--";
    const d = a - b;
    return `${d >= 0 ? "+" : ""}${num(d, 1)}${unit}`;
  };

  const capturePowerHistory = (sys, status) => {
    if (!sys) return;
    const now = Date.now();
    const pw = sys.power_state || {};
    const load = status && status.load ? status.load : {};
    const sample = {
      ts: now,
      uptimeSec: Number.isFinite(sys.uptime_sec) ? Number(sys.uptime_sec) : null,
      idleSec: Number.isFinite(pw.idle_s) ? Number(pw.idle_s) : null,
      mode: pw.mode || "--",
      /* Der Status liefert soc_power_w nur, wenn der Wert gültig ist — ein
         Feld soc_power_valid gibt es dort nicht, die alte Abfrage darauf blieb
         deshalb immer leer. Seit 1.45.0 zählt die Summe der Stromschienen. */
      socPowerW: status && status.power && status.power.valid && Number.isFinite(status.power.live_w)
        ? Number(status.power.live_w)
        : (Number.isFinite(load.soc_power_w) ? Number(load.soc_power_w) : null)
    };

    const last = state.powerHist[state.powerHist.length - 1];
    if (last && sample.uptimeSec !== null && last.uptimeSec === sample.uptimeSec)
      return;

    state.powerHist.push(sample);
    if (state.powerHist.length > 180) state.powerHist.shift();
  };

  const renderPowerHistory = () => {
    const list = $("#power-hist-list");
    if (!list) return;
    const data = state.powerHist;

    txt("#power-hist-count", String(data.length));
    const powers = data.map((s) => s.socPowerW).filter((v) => Number.isFinite(v));
    if (!powers.length) {
      txt("#power-hist-now", "--");
      txt("#power-hist-avg", "--");
      txt("#power-hist-max", "--");
    } else {
      const now = powers[powers.length - 1];
      const avg = powers.reduce((a, b) => a + b, 0) / powers.length;
      const max = Math.max(...powers);
      txt("#power-hist-now", `${num(now, 1)} W`);
      txt("#power-hist-avg", `${num(avg, 1)} W`);
      txt("#power-hist-max", `${num(max, 1)} W`);
    }

    if (!data.length) {
      list.innerHTML = `<p class="muted">noch keine Daten erfasst</p>`;
      return;
    }

    const rows = data.slice(-10).reverse().map((s) => {
      const stamp = new Date(s.ts).toLocaleTimeString(LOCALE);
      const up = s.uptimeSec === null ? "--" : duration(s.uptimeSec);
      const idle = s.idleSec === null ? "--" : (s.idleSec >= 60
        ? `${Math.round(s.idleSec / 60)} Min.`
        : `${s.idleSec} s`);
      const soc = s.socPowerW === null ? "--" : `${num(s.socPowerW, 1)} W`;
      return `<div><span>${esc(stamp)} · ${esc(s.mode)}</span><b>SoC ${esc(soc)} · Laufzeit ${esc(up)} · Idle ${esc(idle)}</b></div>`;
    });
    list.innerHTML = rows.join("");
  };

  const renderDiagMaster = (sys, drive, driveErr, driveOff) => {
    const card = $("#diag-master-card");
    const list = $("#diag-master-list");
    if (!card || !list) return;

    if (!state.expertMode) {
      card.classList.add("is-hidden");
      return;
    }
    card.classList.remove("is-hidden");

    const s = state.status || {};
    const t = s.temperatures || {};
    const f = s.fan || {};
    const c = s.control || {};
    const adapters = s.adapters || {};
    const findings = [];

    const addFinding = (level, title, detail, action) => {
      findings.push({ level, title, detail, action });
    };

    const hottest = Number(t.hottest_c);
    const target = Number.isFinite(c.effective_target_c)
      ? Number(c.effective_target_c)
      : Number(c.target_temp_c);
    const measuredFan = fanPctNum(f);
    const targetFan = (Number.isFinite(f.target_duty_pct) && (f.automatic || f.target_duty_pct > 0)) ? Number(fanSoll(f)) : null;
    const deltaFan = (measuredFan !== null && targetFan !== null)
      ? measuredFan - targetFan
      : null;

    if (c.safety_active) {
      addFinding(
        "hot",
        "Sicherheitsmodus aktiv",
        `Temperaturregelung ist im Schutzpfad (${Number.isFinite(hottest) ? `${num(hottest, 1)} °C` : "--"}).`,
        "Last reduzieren, Luftwege prüfen, danach Verlauf beobachten."
      );
    }

    if (Number.isFinite(hottest) && Number.isFinite(target) && hottest >= target + 6) {
      addFinding(
        "warn",
        "Wärmelage über Ziel",
        `Wärmster Sensor liegt ${num(hottest - target, 1)} °C über dem Ziel (${num(target, 1)} °C).`,
        "Kurven-/Zielwert prüfen oder Profil vorübergehend auf Ausgewogen/Kühl stellen."
      );
    }

    if (adapters.sensors !== "ready") {
      addFinding(
        "hot",
        "Sensoradapter nicht bereit",
        "Temperaturdaten sind unvollständig oder fehlen.",
        "Payload/Jailbreak-Umgebung prüfen und Sensorpfad erneut testen."
      );
    }

    if (!f.available || adapters.fan !== "ready") {
      addFinding(
        "hot",
        "Lüfteradapter nicht bereit",
        "Direkte Lüftersteuerung ist aktuell nicht verfügbar.",
        "ICC-Zugriff und Rechte prüfen, dann Direktwert testweise setzen."
      );
    }

    if (deltaFan !== null && Math.abs(deltaFan) >= 15) {
      addFinding(
        "warn",
        "Soll-/Ist-Abweichung Lüfter",
        `Abweichung aktuell ${num(deltaFan, 1)} % (Soll ${num(targetFan, 1)} %, Ist ${num(measuredFan, 1)} %).`,
        "Kurz weiter beobachten; bei Dauerabweichung Reapply-Intervall und Kurve prüfen."
      );
    }

    if (sys && Number.isFinite(sys.uptime_sec) && sys.uptime_sec < 180) {
      addFinding(
        "info",
        "Frisch gestartete Sitzung",
        `Uptime nur ${duration(sys.uptime_sec)}. Trends sind noch nicht stabil.`,
        "Diagnosen nach einigen Minuten Last erneut vergleichen."
      );
    }

    /* Switched off in the settings is a state, not a fault: it is the default,
       and a default must not colour the overall status. */
    if (driveOff) {
      addFinding(
        "info",
        "Laufwerkstelemetrie ausgeschaltet",
        "Die optionale Zusatzabfrage für Laufwerke ist aus.",
        "Bei Bedarf unter Zusatzabfragen einschalten."
      );
    } else if (driveErr) {
      addFinding(
        "warn",
        "Laufwerkstelemetrie eingeschränkt",
        driveErr,
        "Zusatzabfrage Laufwerke aktivieren oder Zugriffspfad prüfen."
      );
    }
    /* Der Hinweis „M.2 als Proxy-Sensor" ist mit 1.45.1 entfallen: SoC-Kanal
       2 misst den Hauptchip, nicht die SSD (Messung 27.09.2026). */

    /* Hints alone do not make the status worse, so they must not hide the
       "all clear" line either. */
    if (!findings.some((fnd) => fnd.level === "hot" || fnd.level === "warn")) {
      addFinding(
        "ok",
        "Keine akuten Auffälligkeiten",
        "Alle aktuell verfügbaren Kernindikatoren liegen im erwarteten Bereich.",
        "Regelbetrieb fortsetzen und Langzeittrend im Blick behalten."
      );
    }

    const order = { hot: 0, warn: 1, info: 2, ok: 3 };
    findings.sort((a, b) => order[a.level] - order[b.level]);

    const hot = findings.filter((fnd) => fnd.level === "hot").length;
    const warn = findings.filter((fnd) => fnd.level === "warn").length;
    const info = findings.filter((fnd) => fnd.level === "info").length;

    txt("#diag-master-hot", String(hot));
    txt("#diag-master-warn", String(warn));
    txt("#diag-master-info", String(info));
    txt("#diag-master-status", hot ? "KRITISCH" : warn ? "WARNUNG" : "OK");

    list.innerHTML = findings.map((fnd) => {
      const badge = fnd.level === "hot"
        ? "<span class=\"badge hot\">KRITISCH</span>"
        : fnd.level === "warn"
          ? "<span class=\"badge warn\">WARNUNG</span>"
          : fnd.level === "ok"
            ? "<span class=\"badge ok\">OK</span>"
            : "<span class=\"badge\">INFO</span>";
      return `<div><span>${badge} ${esc(fnd.title)}</span><b class=\"multiline\">${esc(fnd.detail)}\nMaßnahme: ${esc(fnd.action)}</b></div>`;
    }).join("");
  };

  const resolveSnapshotData = (section) => {
    if (!section) return null;
    if (section.ok && section.data) return section.data;
    return section;
  };

  const buildSnapshotObject = async () => {
    const includeRisky = isRiskyProbeEnabled();
    const [st, sys, ch, dg, dr, rs] = await Promise.all([
      apiSafe("/api/v1/status"),
      apiSafe("/api/v1/system"),
      apiSafe("/api/v1/channels"),
      apiSafe("/api/v1/controller/diag"),
      Date.now() < state.driveHoldUntil
        ? Promise.resolve({ ok: false, error: "Während ein USB-Laufwerk ausgeworfen wird und eine Minute danach, fragt die App kein Laufwerk ab." })
        : apiSafe("/api/v1/drives"),
      includeRisky ? apiSafe("/api/v1/sensors/risky")
                   : Promise.resolve({ ok: false, error: "Risikotelemetrie ist ausgeschaltet" })
    ]);
    return {
      ok: true,
      collected_at_iso: new Date().toISOString(),
      collected_at_local: new Date().toLocaleString(LOCALE),
      source: "PS5 Cooling & System Center - Pro WebUI",
      ui_state: {
        page: state.page,
        expert_mode: !!state.expertMode,
        chanraw_confirmed_only: !!state.chanrawConfirmedOnly,
        risky_auto_on: !!state.riskyAutoOn,
        risky_auto_interval_sec: Number(state.riskyAutoIntervalSec) || 15,
        monitor_alert: {
          enabled: !!state.monitorAlertEnabled,
          warn_c: state.monitorWarnC,
          hot_c: state.monitorHotC,
          fan_min_pct: state.monitorFanMinPct,
          level: state.monitorAlertLevel || "ok",
          events: state.monitorAlertEvents.slice(0, 16)
        },
        diag_events: state.diagEvents.slice(0, 16)
      },
      api: {
        status: st,
        system: sys,
        channels: ch,
        controller_diag: dg,
        drives: dr,
        risky: rs
      }
    };
  };

  const buildWebProfileObject = async () => {
    const c = state.cfg || await api("/api/v1/config");
    return {
      ok: true,
      format: WEB_PROFILE_FORMAT,
      exported_at_iso: new Date().toISOString(),
      profile: {
        backend: {
          mode: c.mode,
          profile: c.profile,
          target_temp_c: c.target_temp_c,
          fan_threshold_c: c.fan_threshold_c,
          fan_reapply_sec: c.fan_reapply_sec,
          warning_cpu_c: c.warning_cpu_c,
          warning_follows_target: c.warning_follows_target,
          fan_cap_pct: c.fan_cap_pct,
          overheat_shutdown: c.overheat_shutdown,
          overheat_fast_c: c.overheat_fast_c,
          overheat_fast_s: c.overheat_fast_s,
          overheat_slow_c: c.overheat_slow_c,
          overheat_slow_min: c.overheat_slow_min,
          safety_temp_c: c.safety_temp_c,
          /* The mask the console returns to, not a temporary diagnosis one. */
          probe_mask: (() => {                     /* ohne Bit 64 (USB-Laufwerkstemperatur): ein Profil trägt es nicht */
            const m = finiteOrNull(c.probe_revert_mask) ?? c.probe_mask;
            return Number.isFinite(m) ? (m & 63) : m;
          })(),
          curve: normalizeCurvePoints(c.curve)
        },
        browser: {
          expert_mode: !!state.expertMode,
          chanraw_confirmed_only: !!state.chanrawConfirmedOnly,
          risky_auto_on: !!state.riskyAutoOn,
          risky_auto_interval_sec: clampInt(state.riskyAutoIntervalSec, 10, 60, 15),
          diag_window_min: [2, 5, 10].includes(Number(state.diagWindowMin))
            ? Number(state.diagWindowMin)
            : 2,
          monitor_alert: {
            enabled: !!state.monitorAlertEnabled,
            warn_c: clampInt(state.monitorWarnC, 55, 95, 74),
            hot_c: clampInt(state.monitorHotC, 56, 98, 79),
            fan_min_pct: clampInt(state.monitorFanMinPct, 15, 95, 28)
          }
        }
      }
    };
  };

  const applyWebProfileBrowser = (browser) => {
    if (!browser || typeof browser !== "object") return;

    if (browser.expert_mode !== undefined) {
      state.expertMode = !!browser.expert_mode;
      saveExpertMode(state.expertMode);
      /* Beide Schalter und die Seitenklasse, wie applyExpertMode() weiter
         unten — hier von Hand, weil die Funktion erst später definiert ist. */
      ["#expert-mode"].forEach((sel) => {
        const el = $(sel);
        if (el) el.checked = state.expertMode;
      });
      document.body.classList.toggle("expert", state.expertMode);
    }

    if (browser.chanraw_confirmed_only !== undefined) {
      state.chanrawConfirmedOnly = !!browser.chanraw_confirmed_only;
      saveChanrawConfirmedOnly(state.chanrawConfirmedOnly);
      const el = $("#chanraw-confirmed-only");
      if (el) el.checked = state.chanrawConfirmedOnly;
    }

    if (browser.risky_auto_on !== undefined) {
      state.riskyAutoOn = !!browser.risky_auto_on;
      saveRiskyAutoOn(state.riskyAutoOn);
      const el = $("#risky-auto-toggle");
      if (el) el.checked = state.riskyAutoOn;
    }

    if (browser.risky_auto_interval_sec !== undefined) {
      const interval = [10, 15, 30, 60].includes(Number(browser.risky_auto_interval_sec))
        ? Number(browser.risky_auto_interval_sec)
        : 15;
      state.riskyAutoIntervalSec = interval;
      saveRiskyAutoIntervalSec(interval);
      const el = $("#risky-auto-interval");
      if (el) el.value = String(interval);
    }

    if (browser.diag_window_min !== undefined) {
      const mins = [2, 5, 10].includes(Number(browser.diag_window_min))
        ? Number(browser.diag_window_min)
        : 2;
      state.diagWindowMin = mins;
      saveDiagWindowMin(mins);
      const box = $("#diag-window");
      if (box) {
        box.querySelectorAll("button[data-minutes]")
          .forEach((b) => b.classList.toggle("active",
            Number(b.getAttribute("data-minutes")) === mins));
      }
    }

    if (browser.monitor_alert && typeof browser.monitor_alert === "object") {
      const m = browser.monitor_alert;
      state.monitorAlertEnabled = !!m.enabled;
      state.monitorWarnC = clampInt(m.warn_c, 55, 95, 74);
      state.monitorHotC = Math.max(state.monitorWarnC + 1,
        clampInt(m.hot_c, 56, 98, 79));
      state.monitorFanMinPct = clampInt(m.fan_min_pct, 15, 95, 28);

      saveMonitorBool(MON_ALERT_ENABLED_KEY, state.monitorAlertEnabled);
      saveMonitorNum(MON_ALERT_WARN_C_KEY, state.monitorWarnC);
      saveMonitorNum(MON_ALERT_HOT_C_KEY, state.monitorHotC);
      saveMonitorNum(MON_ALERT_FAN_MIN_KEY, state.monitorFanMinPct);

      const en = $("#mon-alert-enable");
      const warn = $("#mon-alert-warn");
      const hot = $("#mon-alert-hot");
      const fanMin = $("#mon-alert-fanmin");
      if (en) en.checked = state.monitorAlertEnabled;
      if (warn) warn.value = String(state.monitorWarnC);
      if (hot) hot.value = String(state.monitorHotC);
      if (fanMin) fanMin.value = String(state.monitorFanMinPct);
      state.monitorAlertLevel = null;
      renderMonitorAlert();
    }

    restartRiskyAutoTimer();
    renderDiagEvents(true);
  };

  const renderSnapshotCompare = (refSnap, curSnap) => {
    const host = $("#snapshot-compare-result");
    if (!host) return;

    const classifyHealthLevel = (status) => {
      if (!status) return "unknown";
      const t = status.temperatures || {};
      const f = status.fan || {};
      const c = status.control || {};
      const adapters = status.adapters || {};
      const hotNow = Number(t.hottest_c);
      const targetRef = Number.isFinite(c.effective_target_c)
        ? c.effective_target_c : c.target_temp_c;
      const hasWarn = !!(status.warnings && (status.warnings.cpu || status.warnings.soc));

      if (c.safety_active || hasWarn) return "hot";
      if (adapters.sensors !== "ready" || !f.available) return "warn";
      if (Number.isFinite(hotNow) && Number.isFinite(targetRef) && hotNow >= targetRef + 5)
        return "warn";
      return "ok";
    };

    const healthLabel = (lvl) => lvl === "hot" ? "ROT" : lvl === "warn" ? "GELB"
      : lvl === "ok" ? "GRÜN" : "unbekannt";
    const healthRank = (lvl) => lvl === "hot" ? 2 : lvl === "warn" ? 1 : lvl === "ok" ? 0 : -1;

    const rs = resolveSnapshotData(refSnap && refSnap.api && refSnap.api.status);
    const cs = resolveSnapshotData(curSnap && curSnap.api && curSnap.api.status);
    const ry = resolveSnapshotData(refSnap && refSnap.api && refSnap.api.risky);
    const cy = resolveSnapshotData(curSnap && curSnap.api && curSnap.api.risky);
    const rSys = resolveSnapshotData(refSnap && refSnap.api && refSnap.api.system);
    const cSys = resolveSnapshotData(curSnap && curSnap.api && curSnap.api.system);

    if (!rs || !cs) {
      host.innerHTML = `<p class="muted">Vergleich fehlgeschlagen: Snapshot enthält keine Statusdaten.</p>`;
      return;
    }

    const rt = rs.temperatures || {};
    const ct = cs.temperatures || {};
    const rf = rs.fan || {};
    const cf = cs.fan || {};
    const rr = ry && ry.load ? ry.load : {};
    const cr = cy && cy.load ? cy.load : {};

    const refLevel = classifyHealthLevel(rs);
    const curLevel = classifyHealthLevel(cs);
    const dir = healthRank(curLevel) > healthRank(refLevel)
      ? "verschlechtert"
      : healthRank(curLevel) < healthRank(refLevel)
        ? "verbessert"
        : "stabil";

    const rows = [
      ["Referenz", refSnap.collected_at_local || refSnap.collected_at_iso || "--"],
      ["Aktuell", curSnap.collected_at_local || curSnap.collected_at_iso || "--"],
      ["Ampel-Diff", `${healthLabel(refLevel)} -> ${healthLabel(curLevel)} (${dir})`],
      ["Wärmster Sensor", `${num(ct.hottest_c ?? -1, 1)} °C (Delta ${fmtDelta(ct.hottest_c, rt.hottest_c, " °C")})`],
      ["CPU", `${num(ct.cpu_c ?? -1, 1)} °C (Delta ${fmtDelta(ct.cpu_c, rt.cpu_c, " °C")})`],
      ["SoC", `${num(ct.soc_c ?? -1, 1)} °C (Delta ${fmtDelta(ct.soc_c, rt.soc_c, " °C")})`],
      /* Seit 1.45.1, nur auf der PS5 Pro. undefined statt null für „fehlt":
         safeNum(null) ergäbe 0, und ein Snapshot von 1.45.0 hätte dann ein
         Delta von +40 °C geliefert. */
      ...(ct.gpu_valid || rt.gpu_valid ? [[
        "Grafik",
        `${ct.gpu_valid ? `${num(ct.gpu_c, 1)} °C` : "--"} (Delta ${fmtDelta(
          ct.gpu_valid ? ct.gpu_c : undefined, rt.gpu_valid ? rt.gpu_c : undefined, " °C")})`
      ]] : []),
      ["Lüfter Ist", `${cf.measured_valid ? `${fanPctStr(cf)} %` : "--"} (Delta ${fmtDelta(fanPctNum(cf), fanPctNum(rf), " %")})`],
      ["Lüfter Soll", `${num(cf.target_duty_pct ?? -1, 1)} % (Delta ${fmtDelta(cf.target_duty_pct, rf.target_duty_pct, " %")})`],
      ["SoC-Leistung risky", `${Number.isFinite(cr.soc_power_w) ? `${num(cr.soc_power_w, 1)} W` : "--"} (Delta ${fmtDelta(cr.soc_power_w, rr.soc_power_w, " W")})`],
      ["CPU-Takt risky", `${cr.cpu_mhz_valid ? `${num(cr.cpu_mhz, 0)} MHz` : "--"} (Delta ${fmtDelta(cr.cpu_mhz, rr.cpu_mhz, " MHz")})`],
      ["Firmware", `${(cSys && (cSys.firmware_version || cSys.firmware_raw)) || "--"} / Ref ${(rSys && (rSys.firmware_version || rSys.firmware_raw)) || "--"}`],
      ["Adapter Sensor/Lüfter", `${(cs.adapters && cs.adapters.sensors) || "--"} / ${(cs.adapters && cs.adapters.fan) || "--"} (Ref ${((rs.adapters && rs.adapters.sensors) || "--")} / ${((rs.adapters && rs.adapters.fan) || "--")})`]
    ];

    host.innerHTML = rows.map(([k, v]) => `<div><span>${esc(k)}</span><b>${esc(String(v))}</b></div>`).join("");
  };

  const renderMonitorAlert = () => {
    const stateEl = $("#mon-alert-state");
    const countEl = $("#mon-alert-count");
    const reasonEl = $("#mon-alert-reason");
    const listEl = $("#mon-alert-list");

    if (stateEl) {
      if (!state.monitorAlertEnabled) {
        stateEl.textContent = "aus";
      } else {
        stateEl.innerHTML = monitorLevelBadge(state.monitorAlertLevel || "ok");
      }
    }
    if (countEl) countEl.textContent = String(state.monitorAlertEvents.length);

    if (reasonEl) {
      let txtReason = "Monitoring ist ausgeschaltet.";
      if (state.monitorAlertEnabled) {
        txtReason = state.monitorAlertEvents.length
          ? state.monitorAlertEvents[0].detail
          : "Keine Grenzwertverletzung im bisherigen Verlauf.";
      }
      reasonEl.innerHTML = `<div><span>Auslöser</span><b>${esc(txtReason)}</b></div>`;
    }

    if (listEl) {
      if (!state.monitorAlertEvents.length) {
        listEl.innerHTML = `<p class="muted">noch keine Alarmwechsel</p>`;
      } else {
        listEl.innerHTML = state.monitorAlertEvents.map((e) => {
          const label = e.level === "hot" ? "KRITISCH" : e.level === "warn" ? "WARNUNG" : "OK";
          const cls = e.level === "hot" ? "hot" : e.level === "warn" ? "warn" : "ok";
          return `<div class="row"><time>${new Date(e.ts).toLocaleTimeString(LOCALE)}</time>`
            + `<i class="reason-tag ${cls}">${label}</i>`
            + `<span>${esc(e.detail)}</span></div>`;
        }).join("");
      }
    }
  };

  const pushMonitorAlertEvent = (level, detail) => {
    state.monitorAlertEvents.unshift({ ts: Date.now(), level, detail });
    if (state.monitorAlertEvents.length > 16) state.monitorAlertEvents.length = 16;
  };

  const evaluateMonitorAlert = (s) => {
    if (!state.monitorAlertEnabled) {
      renderMonitorAlert();
      return;
    }

    const T = s.temperatures || {};
    const F = s.fan || {};
    const C = s.control || {};
    const hotNow = Number(T.hottest_c);
    const reasons = [];
    let level = "ok";

    if (C.safety_active) {
      level = "hot";
      reasons.push("Sicherheitsmodus aktiv");
    }
    if (Number.isFinite(hotNow) && hotNow >= state.monitorHotC) {
      level = "hot";
      reasons.push(`Wärmster Sensor ${num(hotNow, 1)} °C (>= ${state.monitorHotC} °C)`);
    } else if (Number.isFinite(hotNow) && hotNow >= state.monitorWarnC && level !== "hot") {
      level = "warn";
      reasons.push(`Wärmster Sensor ${num(hotNow, 1)} °C (>= ${state.monitorWarnC} °C)`);
    }

    if (!F.available && level === "ok") {
      level = "warn";
      reasons.push("Lüfteradapter nicht verfügbar");
    }
    if (!F.measured_valid && level === "ok") {
      level = "warn";
      reasons.push("Ist-Drehzahl nicht verfügbar");
    }
    if (F.measured_valid && Number.isFinite(hotNow)
        && (fanPctNum(F) ?? 0) <= state.monitorFanMinPct
        && hotNow >= (state.monitorWarnC - 2)
        && level === "ok") {
      level = "warn";
      reasons.push(`Lüfter niedrig (${fanPctStr(F)} %) bei hoher Temperatur`);
    }

    const detail = reasons.length ? reasons.join("; ") : "Keine Grenzwertverletzung";
    if (state.monitorAlertLevel !== level) {
      if (state.monitorAlertLevel !== null) {
        pushMonitorAlertEvent(level, detail);
      }
      state.monitorAlertLevel = level;
    }
    if (!state.monitorAlertEvents.length && level !== "ok") {
      pushMonitorAlertEvent(level, detail);
    }
    renderMonitorAlert();
  };

  const levelLabel = (lvl) => lvl === "hot" ? "ROT" : lvl === "warn" ? "GELB" : "OK";
  const levelRank = (lvl) => lvl === "hot" ? 2 : lvl === "warn" ? 1 : 0;

  const pushDiagEvent = (tag, source, title, detail, fromLevel, toLevel) => {
    const from = fromLevel || tag;
    const to = toLevel || tag;
    const dir = levelRank(to) > levelRank(from)
      ? "escalate"
      : levelRank(to) < levelRank(from)
        ? "recover"
        : "steady";
    state.diagEvents.unshift({
      ts: Date.now(),
      tag,
      source,
      title,
      detail,
      transition: `${levelLabel(from)}→${levelLabel(to)}`,
      transitionClass: dir
    });
    if (state.diagEvents.length > 8) state.diagEvents.length = 8;
  };

  const relAge = (ms) => {
    const s = Math.max(0, Math.floor((Date.now() - ms) / 1000));
    if (s < 60) return `vor ${s} Sek.`;
    const m = Math.floor(s / 60);
    if (m < 60) return `vor ${m} Min.`;
    return `vor ${Math.floor(m / 60)} Std.`;
  };

  const renderDiagEvents = (animate) => {
    const host = $("#diag-events-list");
    const cnt = $("#diag-events-count");
    const hotEl = $("#diag-count-hot");
    const warnEl = $("#diag-count-warn");
    const okEl = $("#diag-count-ok");
    const noteEl = $("#diag-summary-note");
    if (!host) return;
    if (animate) {
      host.classList.remove("diag-swap");
      requestAnimationFrame(() => {
        host.classList.add("diag-swap");
        setTimeout(() => host.classList.remove("diag-swap"), 240);
      });
    }
    const cutoff = Date.now() - (state.diagWindowMin * 60 * 1000);
    const windowed = state.diagEvents.filter((e) => e.ts >= cutoff);
    if (cnt)
      cnt.textContent = `${windowed.length}/${state.diagEvents.length} Einträge`;
    const agg = { hot: 0, warn: 0, ok: 0 };
    windowed.forEach((e) => {
      if (e.tag === "hot") agg.hot++;
      else if (e.tag === "warn") agg.warn++;
      else agg.ok++;
    });
    if (hotEl) hotEl.textContent = String(agg.hot);
    if (warnEl) warnEl.textContent = String(agg.warn);
    if (okEl) okEl.textContent = String(agg.ok);
    if (noteEl)
      noteEl.textContent = `Fenster: letzte ${state.diagWindowMin} Minuten (${windowed.length} gewertet)`;
    if (!state.diagEvents.length) {
      host.innerHTML = `<p class="muted">noch keine Wechsel erkannt</p>`;
      return;
    }
    if (!windowed.length) {
      host.innerHTML = `<p class="muted">Keine Wechsel im gewählten Zeitfenster.</p>`;
      return;
    }
    host.innerHTML = windowed.map((e) => {
      const srcLabel = e.source === "fan"
        ? "Lüfter"
        : e.source === "ampel"
          ? "Ampel"
          : "System";
      const srcIcon = e.source === "fan"
        ? "🌀"
        : e.source === "ampel"
          ? "🚦"
          : "•";
      return (
      `<div class="row"><time>${relAge(e.ts)}</time>`
      + `<span class="diag-src">${srcIcon} ${srcLabel}</span>`
      + `<i class="reason-tag ${e.tag === "hot" || e.tag === "warn" ? e.tag : "ok"}">${e.tag === "hot" ? "ROT" : e.tag === "warn" ? "GELB" : "OK"}</i>`
      + `<span class="diag-diff ${esc(e.transitionClass || "steady")}">${esc(e.transition || "OK→OK")}</span>`
      + `<b>${esc(e.title)}</b><span>${esc(e.detail)}</span></div>`
      );
    }).join("");
  };

  /* Jede Abfrage bekommt eine Frist.
   *
   * Ohne sie wartet `fetch` unbegrenzt. Antwortet die Konsole nicht mehr —
   * nach dem Ruhezustand, bei abgerissenem WLAN, oder weil der Payload weg
   * ist — landet der Aufruf niemals im Fehlerzweig. Die Anzeige stand dann
   * mit alten Zahlen da und die Ampel meldete weiter "Verbunden": der
   * schlimmste Fall für eine Temperaturanzeige, weil falsche Werte
   * überzeugender aussehen als gar keine.
   *
   * Acht Sekunden sind großzügig für eine Antwort aus dem eigenen Netz und
   * kurz genug, dass ein Ausfall innerhalb eines Wimpernschlags sichtbar
   * wird. Wer länger braucht — das Hochladen des Kachel-Pakets — reicht
   * `timeoutMs` durch. */
  const API_TIMEOUT_MS = 8000;

  const api = async (path, opts = {}) => {
    const { timeoutMs, ...rest } = opts;
    const headers = { ...(rest.headers || {}) };
    if (rest.body && !headers["Content-Type"]) headers["Content-Type"] = "application/json";

    const ctl = new AbortController();
    const timer = setTimeout(() => ctl.abort(), timeoutMs || API_TIMEOUT_MS);

    /* The timer must outlive the body. A console that sends the headers and
       then stalls would otherwise leave res.json() waiting for good, and with
       it every caller that holds a lock around this call (the one-second
       status loop). An abort mid-body rejects res.json() the same way. */
    try {
      const res = await fetch(path, { ...rest, headers, signal: ctl.signal });
      let data = null;
      try {
        data = await res.json();
      } catch (e) {
        if (e && e.name === "AbortError") throw e;
      }

      const body = data && typeof data === "object" ? data : null;
      if (!res.ok || (body && body.ok === false)) {
        const err = new Error((body && body.message) || `Die Konsole meldet einen Fehler (HTTP ${res.status}).`);
        err.status = res.status;
        err.code = body && body.code;
        err.data = body;
        throw err;
      }
      /* An unreadable answer is an error, not an empty object: the callers
         would render "undefined" from it. */
      if (!body) throw new Error("Die Antwort der Konsole war nicht lesbar.");
      return body;
    } catch (e) {
      if (e && e.name === "AbortError")
        throw new Error("Die Konsole antwortet nicht.");
      /* fetch itself failed: no connection at all ("Failed to fetch" said nothing to anyone) */
      if (e instanceof TypeError) {
        const ne = new Error("Keine Verbindung zur Konsole. Läuft die App noch, und ist dieses Gerät im selben Netz?");
        ne.network = true;                      /* callers that expect the connection to drop (the app restarts itself) test this */
        throw ne;
      }
      throw e;
    } finally {
      clearTimeout(timer);
    }
  };

  const apiSafe = async (path, opts = {}) => {
    try {
      return { ok: true, data: await api(path, opts) };
    } catch (e) {
      return { ok: false, error: e && e.message ? e.message : "unbekannter Fehler" };
    }
  };

  /* One click runs the action (wish of the user, 27.10.2026: nothing needs a second confirmation). While it runs the
     button is disabled, so a double click does not start it twice. */
  const oneClick = (btn, run) => {
    btn.addEventListener("click", async () => {
      if (btn.dataset.running) return;
      btn.dataset.running = "1";
      try { await run(); } finally { delete btn.dataset.running; }
    });
  };

  /* ── Rückfrage vor jedem Löschen (06.11.2026) ───────────────────────
     Vorher löschte jeder „Löschen“-Knopf sofort. Jetzt nennt ein kleines Fenster, was weggeht (Namen mit Art oder Größe,
     dazu Hinweise), und löscht erst nach „Löschen“. „Abbrechen“ hat den Fokus; ×, ein Klick daneben und Escape löschen
     nichts. askDelete() liefert true, wenn gelöscht werden soll. Der Dateimanager (fmAskDelete) und das Löschen von
     Spielen und Sicherungen (dlOpen) haben eigene Fenster, weil sie den Plan der Konsole zeigen.
       title  die Frage („Datei löschen?“)           lead   der Satz darunter (Standard: „Das wird endgültig gelöscht:“)
       items  [{name, info, mono}] – was weggeht      notes  Zeilen darunter (Ordner, Hinweise)
              mono: Datei- oder Ordnername in Festbreite; Spiel- und Profilnamen stehen fett in normaler Schrift (B-16),
              beide unübersetzt (ein Spiel namens „Spiele“ bleibt so)
       warn   Warnzeile oder mehrere als Liste (Standard: „Das lässt sich nicht rückgängig machen.“, "" = keine) */
  const PL_OWN_DIR = "/data/PS5-Cooling-Center/payloads";      /* der eigene Payload-Ordner der App */

  /* ── Was der User aufgeklappt hat (08.12.2026, Wunsch des Users) ──
     Menüs, Aufklapper und Detailfelder merken sich hier, wie sie zugehen. Die O-Taste am Browser der Konsole schließt zuerst das
     zuletzt geöffnete, das noch offen ist (Fenster und Infokästen schließt sie schon vorher), erst danach geht sie zurück.
       open   () => true, solange es offen ist        close  schließt es
       back   Element oder () => Element: bekommt danach den Fokus (der Knopf, der es geöffnet hat) */
  const oOpened = [];
  const oPush = (open, close, back) => {
    oOpened.push({ open, close, back, page: state.page });
    if (oOpened.length > 40) oOpened.shift();
  };
  const oCloseLast = () => {
    for (let i = oOpened.length - 1; i >= 0; i--) {
      const it = oOpened[i];
      let isOpen = false;
      try { isOpen = !!it.open(); } catch { isOpen = false; }
      if (!isOpen) { oOpened.splice(i, 1); continue; }
      /* auf einer anderen Seite offen geblieben: hier nicht zu sehen, es bleibt für die Rückkehr dorthin (Prüfrunde 08.12.2026) */
      if (it.page && it.page !== state.page) continue;
      oOpened.splice(i, 1);
      try { it.close(); } catch { /* weiter mit dem Fokus */ }
      let b = null;
      try { b = typeof it.back === "function" ? it.back() : it.back; } catch { b = null; }
      if (b && b.isConnected && b.offsetParent !== null) { try { b.focus({ preventScroll: true }); } catch { b.focus(); } }
      return true;
    }
    return false;
  };
  /* ein <details>, das der User mit seinem Kopf aufklappt (nicht die, die schon offen geladen werden) */
  let oSummaryAt = 0;
  document.addEventListener("click", (e) => { if (e.target && e.target.closest && e.target.closest("summary")) oSummaryAt = Date.now(); }, true);
  document.addEventListener("toggle", (e) => {
    const d = e.target;
    if (!d || d.tagName !== "DETAILS" || !d.open || Date.now() - oSummaryAt > 1500) return;
    oPush(() => d.open && d.isConnected, () => { d.open = false; }, () => d.querySelector("summary"));
  }, true);

  let adDone = null;
  const adShell = () => {
    let o = $("#ad-overlay");
    /* immer das letzte: ein Fenster, das später entstand, lag sonst ab der zweiten Frage davor, und sie war unsichtbar (Prüfrunde 16.12.2026) */
    if (o) { document.body.appendChild(o); return o; }
    o = document.createElement("div");
    o.id = "ad-overlay";
    o.className = "gm-overlay";
    o.hidden = true;
    o.innerHTML = `<div class="cp-dialog" role="dialog" aria-modal="true" aria-labelledby="ad-title">
        <div class="cp-head"><h3 id="ad-title"></h3>
          <button type="button" class="cp-x" data-ad="no" aria-label="Schließen">×</button></div>
        <div id="ad-body"></div>
      </div>`;
    document.body.appendChild(o);
    o.addEventListener("click", (e) => {
      if (e.target === o) { if (adDone) adDone(false); return; }
      const b = e.target.closest("[data-ad], [data-ad-pick]");
      if (b && !b.disabled && adDone) adDone(b.dataset.adPick !== undefined ? b.dataset.adPick : b.dataset.ad === "yes");
    });
    return o;
  };
  const askDelete = ({ title, lead = "Das wird endgültig gelöscht:", items = [], notes = [],
                       warn = "Das lässt sich nicht rückgängig machen." }) => new Promise((resolve) => {
    const o = adShell();
    if (adDone) adDone(false);                          /* eine noch offene Frage gilt als abgelehnt */
    txt("#ad-title", title);
    const rows = items.map((it) => `<li>${it.mono ? `<code>${esc(it.name)}</code>` : `<b data-no-i18n>${esc(it.name)}</b>`}${it.info ? ` <span class="muted">${esc(it.info)}</span>` : ""}</li>`).join("");
    $("#ad-body").innerHTML = `${lead ? `<p>${esc(lead)}</p>` : ""}
      ${rows ? `<ul class="fm-conflict-list fm-del-list">${rows}</ul>` : ""}
      ${notes.map((n) => `<p class="muted fm-del-in">${esc(n)}</p>`).join("")}
      ${(Array.isArray(warn) ? warn : [warn]).filter(Boolean).map((w) => `<p class="fm-del-warn">${esc(w)}</p>`).join("")}
      <div class="cp-actions">
        <button type="button" class="btn" data-ad="no">Abbrechen</button>
        <button type="button" class="btn danger" data-ad="yes">Löschen</button>
      </div>`;
    adDone = (yes) => { adDone = null; o.hidden = true; resolve(!!yes); };
    o.hidden = false;
    const no = o.querySelector('.btn[data-ad="no"]');
    if (no) no.focus();
  });

  /* Eine Frage mit „Ja“ und „Abbrechen“ (06.11.2026, AMPR EMU NG fragt, ob ShadowMountPlus umgestellt werden soll).
     Liefert true bei „Ja“, sonst false („Abbrechen“, ×, Klick daneben, Escape): dann geht nichts weiter.
       paras  Absätze (der Reihe nach)        yes / no  Beschriftung der beiden Knöpfe
       danger „Ja“ überschreibt etwas: der Knopf ist rot, und der Fokus liegt auf dem anderen (05.12.2026, Payload ersetzen) */
  const askYesNo = ({ title, paras = [], yes = "Ja", no = "Abbrechen", danger = false }) => new Promise((resolve) => {
    const o = adShell();
    if (adDone) adDone(false);
    txt("#ad-title", title);
    /* Ein Absatz als { data } ist Inhalt (Spielnamen), nicht Oberfläche: nicht übersetzt (Prüfung von 6df3ed1d, 14.12.2026). */
    $("#ad-body").innerHTML = `${paras.map((p) => (p && typeof p === "object" ? `<p data-no-i18n>${esc(p.data)}</p>` : `<p>${esc(p)}</p>`)).join("")}
      <div class="cp-actions">
        <button type="button" class="btn" data-ad="no">${esc(no)}</button>
        <button type="button" class="btn ${danger ? "danger" : "primary"}" data-ad="yes">${esc(yes)}</button>
      </div>`;
    adDone = (v) => { adDone = null; o.hidden = true; resolve(!!v); };
    o.hidden = false;
    const y = o.querySelector(danger ? '.btn[data-ad="no"]' : '.btn[data-ad="yes"]');
    if (y) y.focus();
  });

  /* Eine Frage mit mehreren Antworten (09.11.2026, die Version von ShadowMountPlus). Liefert den Wert des gewählten Knopfes,
     bei „Abbrechen“, ×, Klick daneben oder Escape "": dann geht nichts weiter.
       options  [{value, label}] in der Reihenfolge der Knöpfe; der erste hat den Fokus */
  const askChoice = ({ title, paras = [], options = [], no = "Abbrechen" }) => new Promise((resolve) => {
    const o = adShell();
    if (adDone) adDone(false);
    txt("#ad-title", title);
    $("#ad-body").innerHTML = `${paras.map((p) => `<p>${esc(p)}</p>`).join("")}
      <div class="cp-actions">
        <button type="button" class="btn" data-ad="no">${esc(no)}</button>
        ${options.map((x, i) => `<button type="button" class="btn${i === 0 ? " primary" : ""}" data-ad-pick="${esc(x.value)}">${esc(x.label)}</button>`).join("")}
      </div>`;
    adDone = (v) => { adDone = null; o.hidden = true; resolve(typeof v === "string" ? v : ""); };
    o.hidden = false;
    const f = o.querySelector(".btn[data-ad-pick]");
    if (f) f.focus();
  });

  const saveConfig = async (patch, note) => {
    const r = await api("/api/v1/config", { method: "PUT", body: JSON.stringify(patch) });
    /* the new bind address could not be taken over at once (03.12.2026): the setting is saved, it takes effect at the next start */
    if (r && r.restart_required && r.message) toast(r.message);
    else if (note) toast(note);
    await loadConfig();
  };

  /* Anything that reads the forms must wait for the first config load:
     saving from empty fields would write zeros over the real settings. */
  const needCfg = () => {
    if (state.cfg) return true;
    toast("Die Einstellungen sind noch nicht geladen. Bitte einen Moment warten.", "error");
    return false;
  };

  /* ── Klartext-Status ────────────────────────────────────────────── */

  const describe = (s) => {
    const hot = s.temperatures.hottest_c;
    /* Die Drehzahl wie in der Lüfterkachel daneben, mit einer Nachkommastelle (Prüfrunde 08.12.2026: dort „33,0 %“, hier „33 %“) */
    const fanN = fanPctNum(s.fan);
    const fan = fanN === null ? null : num(fanN, 1);       /* „33,0 %“ bricht nicht zwischen Zahl und Zeichen um (geschütztes Leerzeichen) */
    /* Das wirksame Ziel: eine Spielregel oder der Nachtmodus kann das Grundziel ersetzen. */
    const target = Number.isFinite(s.control.effective_target_c) ? s.control.effective_target_c : s.control.target_temp_c;

    if (!s.adapters || s.adapters.sensors !== "ready")
      return { cls: "warn", icon: "!", title: "Sensoren nicht lesbar",
               sub: s.messages.sensors };

    if (s.control.safety_active)
      return { cls: "hot", icon: "!", title: "Notfallmodus aktiv",
               sub: `Die Konsole ist ungewöhnlich warm (${hot} °C). Der Lüfter ` +
                    `läuft mit voller Kraft, bis die Temperatur wieder normal ist.` };

    if (s.warnings.cpu || s.warnings.soc)
      return { cls: "hot", icon: "!", title: "Warnschwelle überschritten",
               sub: `Der wärmste Sensor liegt bei ${hot} °C. Sorge für freie ` +
                    `Belüftung rund um die Konsole.` };

    if (!s.fan.available)
      return { cls: "warn", icon: "!", title: "Lüftersteuerung nicht verfügbar",
               sub: s.messages.fan };

    if (!s.fan.automatic)
      return { cls: "warn", icon: "•", title: "Die PS5 regelt selbst",
               sub: `Die Automatik ist aus, die Konsole steuert den Lüfter mit ` +
                    `ihrer eigenen Kennlinie. Aktuell ${hot} °C bei ` +
                    `${fan ?? "--"}\u00a0% Drehzahl.` };

    const quiet = fanN !== null && fanN <= 35;
    if (quiet)
      return { cls: "", icon: "✓", title: "Alles in Ordnung",
               sub: `Die Konsole läuft bei ${hot} °C und der Lüfter ist mit ` +
                    `${fan}\u00a0% im leisen Bereich. Ziel: ${target} °C.` };

    return { cls: "", icon: "✓", title: "Kühlung arbeitet",
             sub: `Bei ${hot} °C hält die Regelung mit ${fan ?? "--"}\u00a0% ` +
                  `Lüfterdrehzahl gegen. Ziel: ${target} °C.` };
  };

  /* ── Diagramme ──────────────────────────────────────────────────── */

  /* brk (optional): brk[i] wahr = vor Punkt i liegt eine Lücke (Konsole aus); die Linie setzt dort ab */
  const buildPath = (vals, lo, hi, brk) => {
    const pts = vals.map((v, i) => {
      if (v === null || v === undefined) return null;
      const x = vals.length === 1 ? W : (i / (vals.length - 1)) * W;
      const y = H - ((v - lo) / (hi - lo)) * (H - 12) - 6;
      return [x, Math.max(2, Math.min(H - 2, y))];
    });
    let d = "", pen = false;
    for (let i = 0; i < pts.length; i++) {
      const p = pts[i];
      if (brk && brk[i]) pen = false;
      if (!p) { pen = false; continue; }
      d += (pen ? "L" : "M") + p[0].toFixed(1) + " " + p[1].toFixed(1) + " ";
      pen = true;
    }
    return d.trim();
  };

  /* je Teilstück der Linie eine eigene Fläche bis zur Grundlinie (eine Linie mit Lücken hat mehrere; eine Fläche über alle zog Schrägen) */
  const areaFrom = (d) => d ? d.split("M").map((seg) => seg.trim()).filter(Boolean).map((seg) => {
    const pts = seg.split(/\s*L\s*/);
    const x0 = pts[0].split(" ")[0], xn = pts[pts.length - 1].split(" ")[0];
    return `M${seg} L${xn} ${H} L${x0} ${H} Z`;
  }).join(" ") : "";

  const miniPath = (vals, lo, hi, w = 280, h = 56) => {
    const pts = vals.map((v, i) => {
      if (v === null || v === undefined) return null;
      const x = vals.length === 1 ? w : (i / (vals.length - 1)) * w;
      const y = h - ((v - lo) / (hi - lo)) * (h - 8) - 4;
      return [x, Math.max(2, Math.min(h - 2, y))];
    });
    let d = "", pen = false;
    for (const p of pts) {
      if (!p) { pen = false; continue; }
      d += (pen ? "L" : "M") + p[0].toFixed(1) + " " + p[1].toFixed(1) + " ";
      pen = true;
    }
    return d.trim();
  };

  const firstLastDelta = (arr) => {
    const ok = (arr || []).filter((v) => v !== null && v !== undefined);
    if (ok.length < 2) return null;
    return ok[ok.length - 1] - ok[0];
  };

  const drawGrid = (id, lo, hi, axisId, unit) => {
    const g = $(id), ax = $(axisId);
    let paths = "", labels = "";
    for (let i = 0; i <= 3; i++) {
      const y = 6 + (i / 3) * (H - 12);
      paths += `<path d="M0 ${y.toFixed(1)}H${W}"/>`;
      labels += `<span>${Math.round(hi - (i / 3) * (hi - lo))}${unit}</span>`;
    }
    g.innerHTML = paths;
    ax.innerHTML = labels;
  };

  const niceRange = (vals, pad, min, max) => {
    const ok = vals.filter((v) => v !== null && v !== undefined);
    if (!ok.length) return [min, max];
    let lo = Math.floor((Math.min(...ok) - pad) / 5) * 5;
    let hi = Math.ceil((Math.max(...ok) + pad) / 5) * 5;
    if (hi - lo < 15) hi = lo + 15;
    return [Math.max(0, lo), hi];
  };

  const renderCharts = () => {
    const h = state.hist;
    if (!h.length) return;

    const cpu = h.map((r) => r.cpu), soc = h.map((r) => r.soc);
    /* Grafik (Kanal 7) seit 1.45.1 — nur auf der PS5 Pro, sonst durchweg
       null: dann bleiben Linie und Legende leer. */
    const gpu = h.map((r) => r.gpu ?? null);
    const target = state.status ? state.status.control.target_temp_c : null;
    const [lo, hi] = niceRange([...cpu, ...soc, ...gpu, target], 6, 40, 80);

    drawGrid("#grid-temp", lo, hi, "#axis-temp", "°");
    $("#line-cpu").setAttribute("d", buildPath(cpu, lo, hi));
    $("#line-soc").setAttribute("d", buildPath(soc, lo, hi));
    $("#line-gpu").setAttribute("d", buildPath(gpu, lo, hi));
    $("#legend-gpu").classList.toggle("is-hidden", !gpu.some((v) => v !== null));
    $("#area-cpu").setAttribute("d", areaFrom(buildPath(cpu, lo, hi)));
    $("#area-soc").setAttribute("d", areaFrom(buildPath(soc, lo, hi)));

    if (target !== null) {
      const y = H - ((target - lo) / (hi - lo)) * (H - 12) - 6;
      $("#line-target").setAttribute("d", `M0 ${y.toFixed(1)}H${W}`);
    }

    const fan = h.map((r) => r.fan);
    drawGrid("#grid-fan", 0, 100, "#axis-fan", "%");
    const fd = buildPath(fan, 0, 100);
    $("#line-fan").setAttribute("d", fd);
    $("#area-fan").setAttribute("d", areaFrom(fd));

    state.range = { lo, hi };
  };

  /* `countFn` lets a chart supply its own series length; without it the tooltip
     follows the live two-minute buffer. */
  const wireTooltip = (hostId, crossId, tipId, format, countFn) => {
    const host = $(hostId), cross = $(crossId), tip = $(tipId);
    if (!host) return;
    const move = (ev) => {
      const svg = host.querySelector("svg");
      const box = svg.getBoundingClientRect();
      const rel = Math.max(0, Math.min(1, (ev.clientX - box.left) / box.width));
      const n = countFn ? countFn() : state.hist.length;
      if (!n) return;
      const idx = Math.round(rel * (n - 1));
      const x = n === 1 ? W : (idx / (n - 1)) * W;
      cross.setAttribute("x1", x); cross.setAttribute("x2", x);
      tip.innerHTML = format(countFn ? null : state.hist[idx], idx);
      /* measured, not assumed: the chart sits inside the inner field of the host (padding, 15.10.2026) */
      const hb = host.getBoundingClientRect();
      tip.style.left = `${box.left - hb.left + rel * box.width}px`;
      tip.style.top = `${box.top - hb.top + 10}px`;
      host.classList.add("hover");
    };
    host.addEventListener("mousemove", move);
    host.addEventListener("mouseleave", () => host.classList.remove("hover"));
    host.addEventListener("touchmove", (e) => {
      if (e.touches[0]) move(e.touches[0]);
    }, { passive: true });
  };

  /* ── Statusdarstellung ──────────────────────────────────────────── */


  /* ── Übersicht (Reihe D, seit 19.09.2026) ───────────────────────────
   * Ring für den wärmsten Punkt (Skala 30–90 °C), Lüfterring in der Kachel
   * daneben, Voreinstellungen in der Lüftersteuerung. Vorher: Muster A mit
   * zwei Einzelringen um einen großen Lüfter. */
  const RG_CIRC = 402.12;                     /* Umfang bei r = 64 */
  const ringArc = (sel, temp, valid) => {
    const el = $(sel);
    if (!el) return;
    const f = valid ? Math.max(0, Math.min(1, (temp - 30) / 60)) : 0;
    el.style.strokeDasharray = `${(f * RG_CIRC).toFixed(1)} ${RG_CIRC}`;
  };

  /* Der Lüfter drehte sich ursprünglich (Muster A, 18.09.2026) — drei
   * verschiedene Techniken (JS-Schleife, CSS-Dauer, WAAPI-Tempo) zeigten auf
   * der PS5 alle denselben leichten Hänger bei jeder Drehzahländerung.
   * Vermutlich ein kurzer Haupt-Thread-Block beim sekündlichen
   * Status-Update, der bei einer Rotation mit sichtbaren Blättern sofort
   * auffällt. Jetzt zeigt ein Füllring die Drehzahl — dieselbe Technik wie
   * `ringArc` oben, bei den Temperatur-Ringen nie ein Problem gewesen, weil
   * ein Wert, der sanft nachzieht, keinen Rotationswinkel hat, der springen
   * könnte. Die Blätter drehen seit v1.35.1 wieder, aber mit fester
   * CSS-Geschwindigkeit, die JS nie anfasst. Details: [[ui-redesign]].
   * Es gibt einen Ring (Kühlungsseite; bis 1.45.x hatten Übersicht und Kühlung je einen).
   * Seit v1.38.0 liegt er auf der Leuchtröhre des Lüfterbilds (r = 110 von
   * 256): Füllung und ihr breiter Schein wachsen gemeinsam. */
  /* Der Lüfter (seit 1.52.0): <ps5-cooling-fan> (ps5-fan.js, vom User entworfen) in der Kachel der Kühlungsseite und klein
     neben dem Verbindungsstatus. Er bekommt nur den gemessenen Wert und ob er gültig ist; ohne Wert steht er still und ist
     grau. Die Farbe („r,g,b") steht in --fan-rgb und färbt auch die Kachel und den kleinen Chip. Der Chip ist auf der
     Kühlungsseite versteckt, weil dort der große Lüfter zu sehen ist. Die Animation lässt sich in der Kachel einstellen
     (voll, reduziert = keine Drehung, aus = auch ohne Lichteffekte); der Browser merkt sich die Wahl. */
  let fanKey = "";
  const fanMotionGet = () => {
    return "full";                                   /* die Auswahl in der Kachel gibt es nicht mehr (10.10.2026); ein früher gemerkter Wert zählt nicht */
  };
  const fanMotionApply = () => {
    const m = fanMotionGet();
    $$("ps5-cooling-fan").forEach((f) => {
      f.setAttribute("motion", m === "full" ? "full" : "reduced");
      f.setAttribute("lite", m === "off" ? "true" : "false");
    });
  };
  const fanVisual = (pct, ok) => {
    const valid = !!ok && Number.isFinite(pct);
    const p = valid ? Math.max(0, Math.min(100, Math.round(pct))) : 0;
    const key = valid ? String(p) : "off";
    if (key === fanKey) return;
    fanKey = key;
    const model = window.PS5FanModel;
    $$("ps5-cooling-fan").forEach((f) => {
      if (!f.setTelemetry) return;                      /* die Komponente ist (noch) nicht da: die Seite geht ohne sie */
      f.setTelemetry({ percent: p, connected: valid });
      f.setAttribute("aria-label", valid ? `Lüfter ${p} Prozent` : "Lüfter ohne Messwert");
    });
    const rgb = model ? (valid ? model.colorAt(p) : model.GREY) : [116, 130, 151];
    /* Auf der Kühlungsseite statt am Wurzelelement: Nur dort wird die Farbe gebraucht. Am Wurzelelement ließ jede Änderung der
       Drehzahl um einen Prozentpunkt (im Spiel alle paar Sekunden) die Stilberechnung des ganzen Dokuments von vorn beginnen, auf
       jeder Seite; am PS5-Browser war das ein Flackern der Spiele-Seite (Meldung des Users 17.10.2026). */
    const fanHost = $("#page-cooling") || document.documentElement;
    fanHost.style.setProperty("--fan-rgb", rgb.join(","));
    const card = $("#fan-card");
    if (card) card.classList.add("fan-glow");
  };
  /* Der Ring der Lüfterkachel (seit 19.11.2026): der Bogen ist die gemessene Drehzahl, 0–100 %; ohne Messwert bleibt er leer. */
  const fanRing = (F) => {
    const el = $("#ov-fan-ring");
    if (!el) return;
    const v = fanPctNum(F);
    const f = v === null ? 0 : Math.max(0, Math.min(1, v / 100));
    el.style.strokeDasharray = `${(f * RG_CIRC).toFixed(1)} ${RG_CIRC}`;
  };

  /* Die drei Voreinstellungen, genau wie presetApply() sie setzt: im Modus
     Automatik als Zieltemperatur, im Modus Beobachten als feste
     Lüfterschwelle. Eine Voreinstellung ist nur „aktiv", solange der Wert
     noch genau stimmt — danach ist es ein eigener Wert. */
  /* Die Zieltemperatur der Schnellwahl (Automatik). Bis 03.10.2026 reichte der Regler bis
     72 °C und die Werte waren 62 / 66 / 70; bis 07.10.2026 ging er bis 78 °C (62 / 70 / 78);
     seit er bis 91 °C geht, verteilen sich die Werte über den ganzen Bereich: „Leise" ist der
     leiseste Wert, den der Regler zulässt (91 °C, der Wert der Konsole selbst), „Kühl" bleibt
     bei 62 °C und „Ausgewogen" liegt in der Mitte zwischen den beiden (76,5, aufgerundet).
     Die Schwellen der Beobachtungsart (observe) sind etwas anderes — eine feste Schwelle der
     Konsole, kein Ziel — und gelten unverändert. */
  const PRESETS = {
    automatic: { cool: 62, balanced: 77, quiet: 91 },
    observe:   { cool: 58, balanced: 65, quiet: 74 }
  };
  const PRESET_NAMES = { cool: "Kühl", balanced: "Ausgewogen", quiet: "Leise" };

  const renderReactor = (s) => {
    const T = s.temperatures, F = s.fan, C = s.control;
    /* Ring: wärmster Punkt, gleiche Skala 30–90 °C wie früher die Einzelringe */
    ringArc("#ov-hot-ring", T.hottest_c, T.hottest_c >= 0);
    lastFanPctStr = fanPctStr(F);
    fanVisual(fanPctNum(F) ?? NaN, !!F.measured_valid);
    fanRing(F);

    const auto = !!F.automatic;
    /* Wirksames Ziel (eine Spielregel kann es überschreiben) wird gezeigt.
       Verglichen wird mit dem Grundwert, denn nur den setzt eine
       Voreinstellung. */
    const target = Number.isFinite(C.effective_target_c) ? C.effective_target_c : C.target_temp_c;
    /* Außerhalb der Automatik meldet das Backend 0, solange keine Schwelle gesetzt ist (nach „Automatik aus“): das ist kein Wert. */
    const shown = auto ? C.target_temp_c : (F.threshold_c > 0 ? F.threshold_c : NaN);
    const byRule = auto && Number.isFinite(C.effective_target_c) && C.effective_target_c !== C.target_temp_c;

    /* Unter dem Ring steht, wie weit der wärmste Punkt vom Ziel entfernt ist.
       Das Ziel selbst zeigt die Karte „Zieltemperatur" gleich darunter — hier
       noch einmal dieselbe Zahl zu nennen wäre eine Doppelung (seit 1.46.0
       liegen Übersicht und Kühlung auf einer Seite). */
    const hot = T.hottest_c >= 0 ? T.hottest_c : null;
    const ref = auto ? target : shown;
    const diff = hot !== null && Number.isFinite(ref) ? Math.round(hot - ref) : null;
    const goal = auto ? "dem Ziel" : "der Schwelle";
    const rule = byRule ? (C.night_active ? " (Nachtmodus)" : " (Spielregel)") : "";
    txt("#hero-diff", diff === null ? (!auto && !Number.isFinite(ref) ? "Noch kein Wert gesetzt." : "wird gelesen …")
      : diff > 0 ? `${diff} °C über ${goal}${rule}`
      : diff < 0 ? `${-diff} °C unter ${goal}${rule}`
      : `${auto ? "genau am Ziel" : "genau an der Schwelle"}${rule}`);

    /* Chip-Bild in „Sensoren": rot bei Warnschwelle oder Notfallmodus,
       orange, wenn die Konsole mehr als 5 °C über dem Ziel liegt. */
    const chip = $("#ov-chip");
    if (chip) {
      const warn = s.warnings || {};
      const heat = (warn.cpu || warn.soc || C.safety_active) ? "hot"
        : (diff !== null && diff > 5) ? "warm" : "ok";
      if (chip.dataset.heat !== heat) chip.dataset.heat = heat;
    }

    /* Die drei Voreinstellungen der Zieltemperatur-Karte */
    const set = PRESETS[auto ? "automatic" : "observe"];
    let active = null;
    Object.keys(set).forEach((kind) => {
      const on = Number.isFinite(shown) && shown === set[kind];
      if (on) active = kind;
      const btn = $(`#preset-${kind}`);
      if (btn) {
        btn.classList.toggle("on", on);
        btn.setAttribute("aria-pressed", on ? "true" : "false");
        btn.disabled = !F.available;
      }
      txt(`#co-preset-${kind}-v`, auto ? `Ziel ${set[kind]} °C` : `Schwelle ${set[kind]} °C`);
    });
    txt("#co-preset-note", !F.available
      ? "Lüftersteuerung nicht verfügbar — die App beobachtet nur."
      : active
        ? `Voreinstellung ${PRESET_NAMES[active]} aktiv.`
        : Number.isFinite(shown)
          ? `Eigener Wert: ${shown} °C. Eine Voreinstellung setzt ihn neu.`
          : "Noch kein Wert gesetzt.");
  };

  const renderStatus = (s) => {
    state.status = s;
    const T = s.temperatures, F = s.fan, C = s.control, L = s.load;

    /* Klartext */
    const d = describe(s);
    const hero = $("#hero");
    hero.classList.remove("warn", "hot");
    if (d.cls) hero.classList.add(d.cls);
    txt("#hero-icon", d.icon);
    txt("#hero-title", d.title);
    txt("#hero-sub", d.sub);
    txt("#hero-temp", T.hottest_c >= 0 ? T.hottest_c : "--");

    /* Kacheln */
    $("#t-cpu").innerHTML = `${T.cpu_valid ? T.cpu_c : "--"}<i>°C</i>`;
    $("#t-soc").innerHTML = `${T.soc_valid ? T.soc_c : "--"}<i>°C</i>`;
    /* Die Zahl steht in der Mitte des Rings der Lüfterkachel, die Einheit daneben; eine lange Zahl („100,0“) wird kleiner gesetzt. */
    lastFanPctStr = fanPctStr(F);
    txt("#t-fan", lastFanPctStr);
    $("#t-fan").classList.toggle("is-long", lastFanPctStr.length > 4);
    txt("#t-cpu-note", T.cpu_valid ? "Hauptprozessor" : "nicht lesbar");
    /* Zeigt seit 1.17.0 die heißeste chipnahe Messstelle statt Kanal 0 —
       der lag bis zu 17 °C zu niedrig. Siehe platform.c. */
    txt("#t-soc-note", T.soc_valid
      ? "heißeste Messstelle am Chip" : "nicht lesbar");
    /* Kanal 7, seit 1.45.1: der Sensor, der der Grafikeinheit am nächsten
       liegt. Die API liefert ihn nur auf der PS5 Pro, wo er vermessen ist;
       auf anderen Modellen bleibt die Zeile weg, statt eine fremde
       Zuordnung zu borgen. */
    $("#t-gpu-row").classList.toggle("is-hidden", !T.gpu_valid);
    if (T.gpu_valid) {
      $("#t-gpu").innerHTML = `${T.gpu_c}<i>°C</i>`;
      txt("#t-gpu-note", "Messstelle an der Grafikeinheit");
    }
    txt("#t-fan-note", F.available ? "gemessene Drehzahl"
                                   : "Lüfter nicht steuerbar");

    /* Laufendes Spiel — nur zeigen, wenn die Konsole eines meldet. */
    const g = s.game || {};
    /* Seit der Neugestaltung ist das eine feste Kachel der Kühlungsseite: Sie
       bleibt stehen und sagt ehrlich „kein Spiel", statt zu verschwinden und
       ein Loch im Raster zu hinterlassen. */
    const dot = $("#run-dot");
    const fps = s.fps && s.fps.valid ? s.fps.fps : null;
    if (g.title_name) {
      txt("#run-name", g.title_name);
      /* Bildwechsel pro Sekunde zählt die Bildausgabe; mit dem Spiel im
         Vordergrund ist das dessen Bildrate. */
      const fpsTxt = g.foreground && fps !== null ? ` · ${Math.round(fps)} Bilder/s` : "";
      /* The id is missing when only the focus is known (no title in the log). */
      txt("#run-state", g.foreground ? `im Vordergrund${fpsTxt}`
        : `${g.state}${g.title_id ? ` · ${g.title_id}` : ""}`);
      if (dot) dot.classList.toggle("live", !!g.foreground);
    } else {
      txt("#run-name", "Kein Spiel erkannt");
      txt("#run-state", "");
      if (dot) dot.classList.remove("live");
    }
    /* „Spiel beenden" nur, wenn ein Spiel mit Titel-ID läuft. */
    const runClose = $("#run-close");
    if (runClose) {
      const can = !!(g.title_id && g.title_name);
      runClose.hidden = !can;
      runClose.dataset.id = can ? String(g.title_id) : "";
      runClose.dataset.name = can ? String(g.title_name) : "";
    }
    /* Die Spieleseite markiert das laufende Spiel; neu gezeichnet wird sie
       nur, wenn es wechselt, nicht mit jeder Abfrage. */
    if (state.page === "games" && gm.loaded &&
        (gmRunningId() !== gm.running || gmLiveId() !== gm.live)) {
      renderGames();                              /* zeichnet auch die Liste des Reiters Disc neu (gm.discRender) */
      if (gm.liveChanged) gm.liveChanged();       /* und holt gleich die Bibliothek neu: Sie sagt, ob ein Disc-Spiel läuft */
    }

    /* Reaktor-Ringe + Lüfterrotor */
    renderReactor(s);

    /* Verlauf */
    if (T.cpu_valid || T.soc_valid) {
      state.hist.push({
        t: s.timestamp_ms,
        cpu: T.cpu_valid ? T.cpu_c : null,
        soc: T.soc_valid ? T.soc_c : null,
        gpu: T.gpu_valid ? T.gpu_c : null,
        fan: F.measured_valid ? F.measured_duty_pct : null
      });
      if (state.hist.length > HISTORY) state.hist.shift();
      if (state.page === "cooling") renderCharts();   /* the other pages only collect; switching to Kühlung draws */
    }

    /* Prozessor.
     *
     * Die acht Kerne sind EINE Messung über acht Plätze, nicht acht
     * verschiedene Dinge — deshalb eine Farbe und die Länge als Wert. Acht
     * Farben würden eine Bedeutung behaupten, die es nicht gibt. Vorher
     * standen hier zwölf gleich aussehende Zahlenkacheln, zwischen denen das
     * Auge nichts vergleichen konnte. */
    const RING = 351.86;                       /* Umfang bei r = 56 */
    const arc  = $("#cpu-arc");
    const tot  = $("#cpu-total");

    if (arc && tot) {
      const pct = L.cpu_valid ? Math.max(0, Math.min(100, L.cpu_pct)) : 0;
      arc.style.strokeDasharray = `${(pct / 100) * RING} ${RING}`;
      tot.textContent = L.cpu_valid ? `${Math.round(pct)}%` : "--";
    }

    /* Takt: bevorzugt aus der Energiezustands-Tabelle des Systems, weil die alle acht
       Kerne einzeln nennt. sceKernelGetCpuFrequency liefert nur eine Zahl —
       gemessen 800 MHz, während vier Kerne auf 3200 liefen. Diese eine Zahl
       war nicht falsch, aber irreführend.
       „Modus Boost" stand hier auch einmal, ungeprüft aus fremden Payloads
       übernommen und wieder entfernt. */
    const meta = [];
    const K = L.clocks;
    /* Seit 1.45.0 gibt es den Takt auch live (sceKernelGetSocClock). Die
       Energiezustands-Tabelle nennt dagegen, was der Modus erlaubt — auf der
       PS5 Pro 2350 MHz Grafik, egal was die GPU gerade tut. Live geht vor. */
    const LK = L.live_clocks;
    if (LK && (LK.core_mhz || LK.gfx_mhz)) {
      if (LK.core_mhz && LK.core_mhz.length) {
        const lo = Math.min(...LK.core_mhz), hi = Math.max(...LK.core_mhz);
        meta.push(lo === hi ? `Kerne ${num(hi)} MHz` : `Kerne ${num(lo)}–${num(hi)} MHz`);
      }
      if (LK.gfx_mhz) meta.push(`Grafik ${num(LK.gfx_mhz)} MHz`);
      meta.push("live");
    } else if (K && K.core_mhz && K.core_mhz.length) {
      const lo = Math.min(...K.core_mhz), hi = Math.max(...K.core_mhz);
      meta.push(lo === hi ? `Kerne ${num(hi)} MHz`
                          : `Kerne ${num(lo)}–${num(hi)} MHz`);
      if (K.gfx_mhz) meta.push(`Grafik ${num(K.gfx_mhz)} MHz`);
      if (K.age_s >= 0) {
        const a = K.age_s;
        meta.push(a < 90 ? "gerade gemessen"
                : a < 5400 ? `Stand vor ${Math.round(a / 60)} Min.`
                : `Stand vor ${Math.round(a / 3600)} Std.`);
      }
    } else if (L.cpu_mhz) {
      meta.push(`${num(L.cpu_mhz)} MHz Takt`);
    }
    /* Spiele bekommen elf der sechzehn logischen CPUs, das System fünf. Die
       Aufteilung sagt mehr als der Mittelwert über alle. */
    if (Number.isFinite(L.game_pct) && Number.isFinite(L.system_pct))
      meta.push(`Spiel-CPUs ${Math.round(L.game_pct)} % · System ${Math.round(L.system_pct)} %`);
    txt("#cpu-sub", meta.join(" · ") || "Die Konsole meldet keinen Takt.");

    const coreBox = $("#cores");
    if (coreBox && state.page === "cooling") {
      const cores = L.cores || [];
      setHtml(coreBox, cores.length
        ? cores.map((v, i) => {
            /* −1 heißt „nicht gemessen". Eine leere Spur mit Strich sagt das
               ehrlich; eine 0 wäre eine erfundene Zahl zwischen echten. */
            if (v < 0)
              return `<div class="core" title="Kern ${i + 1}: nicht messbar">
                <i>Kern ${i + 1}</i>
                <div class="track"></div>
                <u>–</u>
              </div>`;
            const w = Math.max(0, Math.min(100, v));
            return `<div class="core" title="Kern ${i + 1}: ${esc(v)} %">
              <i>Kern ${i + 1}</i>
              <div class="track"><span class="fill" style="width:${w}%"></span></div>
              <u>${esc(v)} %</u>
            </div>`;
          }).join("")
        : `<p class="muted">${!(state.cfg && Number.isFinite(state.cfg.probe_mask) && !(state.cfg.probe_mask & 8)) ? "Die Konsole meldet keine Werte je Kern." : "Die Kernlast wird nur mit der Zusatzabfrage „Risikotelemetrie“ gemessen; sie ist aus."}</p>`);
    }

    /* Was übrig bleibt: alles, was keine Prozessorauslastung ist. */
    const cells = [];
    (T.channels || []).forEach((c) => {
      /* Kanal 7 (Grafik) steht seit 1.45.1 in der Sensorkarte oben. */
      if (c.channel === 7) return;
      cells.push(`<div class="sensor"><span>${esc(c.label)}</span>
        <b>${esc(c.temp_c)}<em>°C</em></b></div>`);
    });
    /* Leistung aus den Stromschienen des Chips (1.45.0). Leistung, nicht
       Auslastung: Einen Zähler für die GPU-Auslastung gibt es auf der PS5
       nicht, die Watt der Grafikschiene sind der ehrliche Ersatz. */
    /* Nur was sich nachweislich bewegt. Die CPU-Schienen standen auf der
       PS5 Pro eine Spielstunde lang bei exakt 111,4 W — kein Messwert. Sie
       und die Summe erscheinen erst, wenn die App sie als live erkennt. */
    const PW = s.power;
    if (PW && PW.valid) {
      if (PW.cpu_live)
        cells.push(`<div class="sensor"><span>Leistung gesamt</span>
          <b>${num(PW.total_w, 0)}<em>W</em></b></div>`);
      if (typeof PW.gpu_w === "number")
        cells.push(`<div class="sensor"><span>Grafik (GPU)</span>
          <b>${num(PW.gpu_w, 0)}<em>W</em></b></div>`);
      if (PW.cpu_live)
        cells.push(`<div class="sensor"><span>Prozessor + SoC</span>
          <b>${num(PW.cpu_w, 0)}<em>W</em></b></div>`);
      if (typeof PW.mem_w === "number")                /* die Slim misst den Speicher nicht: dann keine Zelle statt „0 W“ */
        cells.push(`<div class="sensor"><span>Grafikspeicher</span>
          <b>${num(PW.mem_w, 0)}<em>W</em></b></div>`);
    } else if (L.soc_power_w) {
      cells.push(`<div class="sensor"><span>Stromverbrauch Hauptchip</span>
        <b>${num(L.soc_power_w, 1)}<em>W</em></b></div>`);
    }
    if (fps !== null)
      cells.push(`<div class="sensor"><span>Bilder pro Sekunde</span>
        <b>${Math.round(fps)}<em>fps</em></b></div>`);
    if (state.page === "cooling")
      setHtml($("#sensor-grid"), cells.join("") || `<p class="muted">Keine weiteren Sensoren verfügbar.</p>`);
    updateProbeLiveState();

    /* Regelzustand */
    txt("#c-avg", C.avg_temp_c10 >= 0 ? `${num(C.avg_temp_c10 / 10, 1)} °C` : "--");
    const tr = C.trend_c100;
    txt("#c-trend", Math.abs(tr) < 15 ? "stabil"
                  : tr > 0 ? `steigend (+${num(tr / 100, 2)} °C)`
                           : `fallend (${num(tr / 100, 2)} °C)`);
    txt("#c-tduty", `${F.target_duty_pct} %`);
    txt("#c-rduty", F.measured_valid ? `${fanPctStr(F)} %` : "--");
    txt("#c-thr", F.threshold_c ? `${F.threshold_c} °C`
                                : (F.automatic ? "--" : "nicht gesetzt"));
    txt("#c-safety", C.guard_state === 1 ? "Wächter: volle Kühlung"
                   : C.guard_state === 2 ? "Wächter: Regelung reagiert nicht"
                   : C.safety_active ? "aktiv" : "aus");

    state.fanDiagHist.push({
      target: Number.isFinite(F.target_duty_pct) ? F.target_duty_pct : null,
      measured: fanPctNum(F)
    });
    if (state.fanDiagHist.length > 60) state.fanDiagHist.shift();

    /* Erweiterte Lüfterdiagnose: Soll/Ist-Differenz, wirksames Ziel,
       Regelmodus und erkennbare Clamp-Lage. */
    const clampText = (() => {
      if (C.guard_state === 1) return "Wächter hält volle Kühlung (Übertemperatur)";
      if (C.guard_state === 2) return F.threshold_c > 0 && F.threshold_c < 91 ? "Wächter: Regelung reagiert nicht, volle Kühlung"
                                                                              : "Wächter: Regelung reagiert nicht, Lüfter bei der Konsole";
      if (C.safety_active) return "Notfallmodus aktiv (Sicherheitsgrenze)";
      if (!F.automatic) return F.threshold_c > 0
        ? `manueller Wert ${F.threshold_c} °C`
        : "manueller Wert ohne Rückmeldung";
      /* Die Schwelle der Konsole, nicht das Ziel: unten der Anschlag der App, oben die Ruhelage
         (Ziel + 10 °C, mindestens 80, höchstens 91), in der der Lüfter nichts zu tun hat. */
      const minT = state.cfg && Number(state.cfg.threshold_min_c);
      const maxT = state.cfg && Number(state.cfg.threshold_max_c);
      const goal = Number.isFinite(C.effective_target_c) ? C.effective_target_c : C.target_temp_c;
      if (Number.isFinite(F.threshold_c) && Number.isFinite(minT) && Number.isFinite(maxT) && Number.isFinite(goal)) {
        const restT = Math.min(maxT, Math.max(80, goal + 10));
        if (F.threshold_c <= minT) return `unterer Anschlag (${minT} °C)`;
        if (F.threshold_c >= restT) return `oberer Anschlag (${restT} °C)`;
        return `im Regelbereich (${minT}-${restT} °C)`;
      }
      return "Automatik aktiv";
    })();

    txt("#f-mode", F.automatic ? "Automatik" : "Beobachten");
    txt("#f-availability", F.available ? "bereit" : "nicht verfügbar");
    txt("#f-effective-target",
      Number.isFinite(C.effective_target_c)
        ? `${C.effective_target_c} °C`
        : `${C.target_temp_c} °C`);
    txt("#f-rule", (C.active_game_rule && C.active_game_rule !== "-")
      ? C.active_game_rule : "keine");
    txt("#f-delta", (F.measured_valid && (F.automatic || F.target_duty_pct > 0))     /* ohne gesetztes Soll gibt es keine Abweichung */
      ? `${(fanPctNum(F) - fanSoll(F)) >= 0 ? "+" : ""}`
        + `${num(fanPctNum(F) - fanSoll(F), 1)} %`
      : "--");
    txt("#f-raw", F.measured_valid
      ? `${F.measured_duty_raw} (0x${(F.measured_duty_raw >>> 0).toString(16).toUpperCase()})`
      : "--");
    txt("#f-clamp", clampText);
    txt("#f-floor", floorText(F));
    if (typeof nightRender === "function") nightRender(s);
    if (typeof ohRender === "function") ohRender(s);
    txt("#f-profile", `${C.profile || "--"} / ${C.samples || 0}`);

    const fanTarget = $("#fan-balance-target");
    if (fanTarget)
      fanTarget.style.width = `${Math.max(0, Math.min(100, F.target_duty_pct || 0))}%`;
    const fanMeasured = $("#fan-balance-measured");
    if (fanMeasured)
      fanMeasured.style.width = `${Math.max(0, Math.min(100,
        fanPctNum(F) ?? 0))}%`;

    const miniTarget = state.fanDiagHist.map((r) => r.target);
    const miniMeasured = state.fanDiagHist.map((r) => r.measured);
    const fLoHi = niceRange([...miniTarget, ...miniMeasured], 4, 0, 100);
    const elMiniTarget = $("#fan-mini-target");
    const elMiniMeasured = $("#fan-mini-measured");
    if (elMiniTarget) elMiniTarget.setAttribute("d", miniPath(miniTarget, fLoHi[0], fLoHi[1]));
    if (elMiniMeasured) elMiniMeasured.setAttribute("d", miniPath(miniMeasured, fLoHi[0], fLoHi[1]));
    const dt = firstLastDelta(miniTarget);
    const dm = firstLastDelta(miniMeasured);
    const fmtTrend = (v) => v === null ? "--" : `${v >= 0 ? "+" : ""}${num(v, 1)} %`;
    txt("#fan-mini-meta", `60s-Trend Soll ${fmtTrend(dt)} · Ist ${fmtTrend(dm)}`);

    const adviceEl = $("#fan-diag-advice");
    if (adviceEl) {
      const delta = (F.measured_valid && (F.automatic || F.target_duty_pct > 0)) ? ((fanPctNum(F) ?? 0) - fanSoll(F)) : null;
      let sev = "ok";
      let msg = "Regelung wirkt stabil. Keine auffällige Soll-Ist-Abweichung.";
      let primaryStep = "Keine Aktion nötig. Werte weiter normal beobachten.";
      const optionalSteps = [];

      if (!F.available) {
        sev = "hot";
        msg = "Lüfteradapter nicht verfügbar: Es wird nur beobachtet. Payload erneut laden und Adapterstatus prüfen.";
        primaryStep = "Payload neu starten und danach Adapterstatus erneut prüfen.";
        optionalSteps.push("Bis zur Freigabe keine Automatik erzwingen, nur beobachten.");
      } else if (!F.measured_valid) {
        sev = "warn";
        msg = "Keine gültige Ist-Drehzahl. Bitte 20-30 Sekunden laufen lassen und erneut prüfen.";
        primaryStep = "30 Sekunden warten und erneut auf Soll/Ist schauen.";
        optionalSteps.push("Wenn weiter kein Ist-Wert kommt, Payload neu laden.");
      } else if (C.safety_active) {
        sev = "hot";
        msg = "Sicherheitsmodus aktiv: Temperatur priorisiert, Soll/Ist-Abweichung ist in diesem Zustand erwartbar.";
        primaryStep = "Konsole freier belüften und Last kurz reduzieren.";
        optionalSteps.push("Bei Bedarf Zieltemperatur um 1-2 °C senken.");
      } else if (delta !== null && Math.abs(delta) >= 15) {
        sev = "warn";
        msg = delta > 0
          ? `Ist liegt deutlich über Soll (${num(delta, 1)} %): Die PS5 priorisiert vermutlich eigene Schutz-/Lastpfade.`
          : `Ist liegt deutlich unter Soll (${num(delta, 1)} %): Regelung oder Rückmeldung noch im Nachlauf, Verlauf weiter beobachten.`;
        if (delta > 0) {
          primaryStep = "60 Sekunden unter ähnlicher Last beobachten.";
          optionalSteps.push("Wenn gleichzeitig die Temperatur steigt, Zieltemperatur um 1 °C senken.");
        } else {
          primaryStep = "60 Sekunden warten, bis sich Soll und Ist angleichen.";
          optionalSteps.push("Wenn Abweichung bleibt, Payload neu laden und erneut prüfen.");
        }
      } else if (delta !== null && Math.abs(delta) >= 8) {
        sev = "warn";
        msg = `Mittlere Soll-Ist-Abweichung (${num(delta, 1)} %). Bei Lastwechsel meist normal, sollte sich binnen ~60 s beruhigen.`;
        primaryStep = "Verlauf eine Minute beobachten, ohne Profilwechsel.";
      }

      /* Der obere Anschlag ist die Ruhelage: bei einer Konsole, die klar unter dem Ziel liegt, ist das der Normalzustand
         und kein Grund, das Ziel zu senken. Der Rat gilt erst, wenn die Temperatur sich dem Ziel nähert. */
      const goalNow = Number.isFinite(C.effective_target_c) ? C.effective_target_c : C.target_temp_c;
      const nearGoal = Number.isFinite(C.avg_temp_c10) && Number.isFinite(goalNow) && C.avg_temp_c10 / 10 >= goalNow - 3;
      if (F.automatic && clampText.startsWith("oberer Anschlag") && nearGoal) {
        msg += " Automatik ist am oberen Anschlag; bei steigender Temperatur Zieltemperatur etwas senken.";
        optionalSteps.push("Bei dauerhaft oberem Anschlag Zieltemperatur schrittweise (-1 °C) anpassen.");
      }
      if (F.automatic && clampText.startsWith("unterer Anschlag")) {
        msg += " Automatik ist am unteren Anschlag; derzeit ist zusätzliche Entlastung kaum nötig.";
        optionalSteps.push("Wenn Lautstärke stört, Zieltemperatur testweise um +1 °C erhöhen.");
      }

      if (dm !== null && dt !== null && Math.abs(dm - dt) >= 10) {
        msg += " Trendhinweis: Soll und Ist driften im 60s-Fenster sichtbar auseinander.";
        optionalSteps.push("2-3 Minuten unter gleicher Last weiter beobachten, um Lastwechsel als Ursache auszuschließen.");
      }

      if (C.active_game_rule && C.active_game_rule !== "-")
        optionalSteps.push(`Aktive Spielregel prüfen: ${C.active_game_rule}.`);

      const uniqOptional = [...new Set(optionalSteps)];
      const numberedSteps = [`1. Erstmaßnahme: ${primaryStep}`];
      uniqOptional.forEach((step, idx) => {
        numberedSteps.push(`${idx + 2}. Optional: ${step}`);
      });

      adviceEl.classList.remove("ok", "warn", "hot");
      adviceEl.classList.add("diag-advice", sev);
      const headTag = sev === "hot"
        ? "<span class=\"reason-tag hot\">ROT</span>"
        : sev === "warn"
          ? "<span class=\"reason-tag warn\">GELB</span>"
          : "<span class=\"reason-tag ok\">OK</span>";
      const lines = [
        `${headTag} Diagnose: ${esc(msg)}`,
        `<span class=\"reason-tag ${sev === "hot" ? "hot" : "warn"}\">1</span> ${esc(numberedSteps[0].replace(/^1\.\s*/, ""))}`
      ];
      for (let i = 1; i < numberedSteps.length; i++) {
        lines.push(`<span class=\"reason-tag info\">${i + 1}</span> ${esc(numberedSteps[i].replace(/^\d+\.\s*/, ""))}`);
      }
      setHtml(adviceEl, lines.join("<br>"));

      if (state.lastFanDiagLevel !== sev) {
        if (state.lastFanDiagLevel !== null)
          pushDiagEvent(sev, "fan", "Lüfterdiagnose gewechselt", msg,
            state.lastFanDiagLevel, sev);
        state.lastFanDiagLevel = sev;
      }
    }

    const liveHealth = $("#health-live-list");
    if (liveHealth) {
      const warn = [];
      if (s.warnings && s.warnings.cpu) warn.push("CPU");
      if (s.warnings && s.warnings.soc) warn.push("SoC");

      const targetRef = Number.isFinite(C.effective_target_c)
        ? C.effective_target_c : C.target_temp_c;
      const hotNow = Number(s.temperatures && s.temperatures.hottest_c);
      const sensorReady = s.adapters && s.adapters.sensors === "ready";
      const fanReady = !!F.available;
      let ampel = "<span class=\"badge ok\">GRÜN</span>";
      let ampelLevel = "ok";
      const ampelGruende = [];
      if (C.safety_active || warn.length) {
        ampel = "<span class=\"badge hot\">ROT</span>";
        ampelLevel = "hot";
        if (C.safety_active) ampelGruende.push("Sicherheitsmodus aktiv");
        if (warn.length) ampelGruende.push(`Warnflag aktiv (${warn.join(" + ")})`);
      } else {
        if (!sensorReady) ampelGruende.push("Sensoradapter nicht bereit");
        if (!fanReady) ampelGruende.push("Lüfteradapter nicht bereit");
        if (Number.isFinite(hotNow) && Number.isFinite(targetRef) && hotNow >= targetRef + 5)
          ampelGruende.push(`Wärmster Sensor ${num(hotNow, 1)} °C (>= Ziel + 5 °C)`);
        if (ampelGruende.length) {
          ampel = "<span class=\"badge warn\">GELB</span>";
          ampelLevel = "warn";
        }
      }

      let ampelGrund = "1. <span class=\"reason-tag ok\">OK</span> Hauptauslöser: keiner"
        + "<br>2. <span class=\"reason-tag ok\">OK</span> Sekundär: keine";
      if (ampelGruende.length) {
        const ordered = [];
        const pushIf = (needle) => {
          const hit = ampelGruende.find((g) => g.indexOf(needle) >= 0);
          if (hit && !ordered.includes(hit)) ordered.push(hit);
        };
        /* Reihenfolge nach Dringlichkeit statt Fundreihenfolge. */
        pushIf("Sicherheitsmodus aktiv");
        pushIf("Warnflag aktiv");
        pushIf("Wärmster Sensor");
        pushIf("Sensoradapter nicht bereit");
        pushIf("Lüfteradapter nicht bereit");
        ampelGruende.forEach((g) => { if (!ordered.includes(g)) ordered.push(g); });
        const secondary = ordered.slice(1);
        const mainTag = ampel.indexOf("badge hot") >= 0
          ? "<span class=\"reason-tag hot\">ROT</span>"
          : "<span class=\"reason-tag warn\">GELB</span>";
        ampelGrund = `1. ${mainTag} Hauptauslöser: ${esc(ordered[0])}`;
        if (secondary.length) {
          ampelGrund += `<br>2. <span class=\"reason-tag warn\">INFO</span> `
            + `Sekundär: ${esc(secondary.join("; "))}`;
        } else {
          ampelGrund += `<br>2. <span class=\"reason-tag ok\">OK</span> Sekundär: keine`;
        }
      }

      const liveRows = [
        ["Ampelstatus", ampel],
        ["Ampelgrund", ampelGrund],
        ["Schwellen", "Grün: keine Warnung; Gelb: >= Ziel+5 °C oder Adapter fehlt; Rot: Warnflag oder Sicherheitsmodus"],
        ["Thermische Warnung", warn.length ? `aktiv (${warn.join(" + ")})` : "keine"],
        ["Sicherheitsmodus", C.safety_active ? "aktiv" : "aus"],
        ["Lüftersteuerung", F.available ? (F.automatic ? "automatisch" : "nur beobachten")
                 : "nicht verfügbar"],
        ["Sensoradapter", (s.adapters && s.adapters.sensors) || "--"],
        ["Lüfteradapter", (s.adapters && s.adapters.fan) || "--"],
        ["Regelziel", Number.isFinite(C.effective_target_c)
          ? `${C.effective_target_c} °C` : `${C.target_temp_c} °C`],
        ["Lüfter Soll / Ist", F.measured_valid
          ? `${F.target_duty_pct} % / ${fanPctStr(F)} %`
          : `${F.target_duty_pct} % / --`]
      ];

      if (s.messages && s.messages.sensors)
        liveRows.push(["Sensorhinweis", s.messages.sensors]);
      if (s.messages && s.messages.fan)
        liveRows.push(["Lüfterhinweis", s.messages.fan]);

      /* Only the two rows built above from fixed markup carry HTML; the rest
         includes the console's own message strings. */
      if (state.page === "system")
        setHtml(liveHealth, liveRows
          .map(([k, v]) => {
            if (k === "Ampelstatus" || k === "Ampelgrund")
              return `<div><span>${k}</span><b class="${k === "Ampelgrund" ? "multiline" : ""}">${v}</b></div>`;
            return `<div><span>${esc(k)}</span><b>${esc(v)}</b></div>`;
          }).join(""));

      const warnNote = $("#warning-countdown-note");
      if (warnNote) {
        if (C.warning_active && Number.isFinite(C.warning_countdown_s) && C.warning_countdown_s >= 0) {
          warnNote.classList.remove("ok", "hot");
          warnNote.classList.add("warn", "diag-advice");
          warnNote.textContent = `Warn-Countdown aktiv: noch ${C.warning_countdown_s}s bis Eskalationsempfehlung.`;
        } else {
          warnNote.classList.remove("warn", "hot");
          warnNote.classList.add("ok", "diag-advice");
          warnNote.textContent = "Warn-Countdown inaktiv. Temperatur aktuell unter Warnschwelle.";
        }
      }

      const lbState = $("#lightbar-state");
      const lbColor = $("#lightbar-color");
      if (lbState && lbColor) {
        const lb = C.lightbar || {};
        const lbl = lb.state_label === "hot" ? "ROT"
          : lb.state_label === "warn" ? "GELB"
          : lb.state_label === "ok" ? "GRÜN"
          : "--";
        lbState.textContent = lb.enabled ? "aktiv" : "aus";
        lbColor.textContent = lb.enabled
          ? `${lbl}${lb.supported ? "" : " (best effort)"}`
          : "nicht aktiv";
      }

      if (state.lastAmpelLevel !== ampelLevel) {
        if (state.lastAmpelLevel !== null)
          pushDiagEvent(ampelLevel, "ampel", "Ampelstatus gewechselt",
            ampelGruende.length ? ampelGruende[0] : "kein Auslöser aktiv",
            state.lastAmpelLevel, ampelLevel);
        state.lastAmpelLevel = ampelLevel;
      }
      if (state.page === "system") renderDiagEvents();
    }

    /* Verbindung */
    const conn = $("#conn");
    conn.classList.add("on"); conn.classList.remove("off");
    document.body.classList.remove("offline");
    txt("#conn-text", F.automatic ? "Verbunden · Automatik" : "Verbunden · Beobachten");

    if (state.cfg) $("#auto-mode").checked = F.automatic;   /* folgt der Konsole, auch wenn der Regler gerade angefasst ist */
  };

  /* ── Konfiguration ──────────────────────────────────────────────── */

  /* Die Formulare wurden früher nur beim Start gefüllt: was inzwischen an der Vollbild-App oder an einem zweiten Gerät geändert wurde, stand
     hier nie, und ein „Übernehmen“ schrieb die alten Werte darüber. Seit 04.12.2026 werden sie beim Seitenwechsel und beim Zurückkommen neu
     gelesen (loadConfig(true)). Was jemand angefangen und noch nicht gespeichert hat, bleibt stehen: cfgSnap hält, womit jedes Feld zuletzt
     gefüllt wurde, und ein Feld, das davon abweicht, bekommt nach dem Füllen seinen Wert zurück. */
  let cfgSnap = null;
  const cfgCtlKey = (el) => el.id || (el.name ? `${el.name}=${el.type === "radio" ? el.value : ""}` : "");
  const cfgCtlVal = (el) => (el.type === "checkbox" || el.type === "radio" ? (el.checked ? "1" : "0") : String(el.value));
  /* Felder mit eigenem Merker (Zielregler, Lüftergrenze, Zusatzabfragen, Nachtmodus, Notabschaltung) schützt loadConfig schon selbst. */
  const cfgOwn = (el) => /^(night-|oh-|probe-)/.test(el.id) || el.id === "target-range" || el.id === "fan-cap-range";
  const cfgCtls = () => $$(".page input, .page select, .page textarea").filter((el) => el.type !== "file" && cfgCtlKey(el) && !cfgOwn(el));
  const cfgEdited = () => (cfgSnap ? cfgCtls().filter((el) => cfgSnap.has(cfgCtlKey(el)) && cfgSnap.get(cfgCtlKey(el)) !== cfgCtlVal(el))
    .map((el) => [el, cfgCtlVal(el)]) : []);
  const cfgTyping = () => {
    const a = document.activeElement;
    return !!(a && /^(INPUT|SELECT|TEXTAREA)$/.test(a.tagName) && a.closest && a.closest(".page"));
  };
  const loadConfig = async (keep) => {
    if (keep && cfgTyping()) return;
    const c = await api("/api/v1/config");
    if (keep && cfgTyping()) return;                    /* inzwischen tippt jemand: nichts unter den Fingern wegziehen */
    const mine = keep ? cfgEdited() : [];
    state.cfg = c;

    if (!state.targetDirty) {
      $("#target-range").min = c.target_min_c ?? 50;
      $("#target-range").max = c.target_max_c ?? 91;
      $("#target-range").value = c.target_temp_c;
      txt("#target-out", `${c.target_temp_c} °C`);
      updateTargetHint(c.target_temp_c);
    }

    $$("input[name=profile]").forEach((r) => { r.checked = r.value === c.profile; });
    syncChoices();
    $("#auto-mode").checked = c.mode === "automatic";
    /* Fehlt das Feld (ältere App), gilt die Vorgabe „an". */
    if ($("#mic-button-status")) $("#mic-button-status").checked = c.ps_button_status !== 0;
    if ($("#bg-pause")) $("#bg-pause").checked = c.bg_pause !== 0;
    if ($("#web-fullscreen")) $("#web-fullscreen").checked = c.web_fullscreen === 1;
    if ($("#update-check")) $("#update-check").checked = c.update_check !== 0;
    if ($("#s-smp-version")) { $("#s-smp-version").value = c.smp_version || "auto"; loadSmpNote(); }
    /* Fehlt ein Feld (ältere App): keine Grenze, die Warnschwelle folgt dem Ziel. */
    if ($("#fan-cap-range")) {
      const cap = Number.isFinite(c.fan_cap_pct) ? c.fan_cap_pct : 100;
      $("#fan-cap-range").min = c.fan_cap_min_pct ?? 30;
      if (!state.fanCapDirty) { $("#fan-cap-range").value = cap; txt("#fan-cap-out", `${cap} %`); }
    }
    if ($("#s-warn-follows")) $("#s-warn-follows").checked = c.warning_follows_target !== 0;

    /* Regelbereich, Ruhezone, Intervall, Glättung und Schrittweite haben
       keine Felder mehr — sie ergeben sich aus der Betriebsart. Die Werte
       stehen weiterhin in /api/v1/config, falls jemand nachsehen will. */
    $("#s-safe").value = c.safety_temp_c;
    $("#s-wcpu").value = c.warning_cpu_c;
    $("#s-port").value = c.http_port;
    if ($("#s-bind")) $("#s-bind").value = c.bind_address || "0.0.0.0";
    if ($("#s-warn-countdown")) $("#s-warn-countdown").value = c.warning_countdown_s ?? 120;
    if ($("#s-retention-days")) $("#s-retention-days").value = c.telemetry_retention_days ?? 90;
    if ($("#s-lightbar-enabled")) $("#s-lightbar-enabled").checked = !!c.lightbar_enabled;
    if ($("#s-lightbar-warn")) $("#s-lightbar-warn").value = c.lightbar_warn_c ?? 70;
    if ($("#s-lightbar-hot")) $("#s-lightbar-hot").value = c.lightbar_hot_c ?? 76;
    if ($("#s-fan-reapply")) $("#s-fan-reapply").value = c.fan_reapply_sec ?? 15;

    txt("#eff-band", Number.isFinite(c.control_band_c) ? `${c.control_band_c} °C` : "--");
    txt("#eff-deadband", Number.isFinite(c.deadband_c) ? `±${c.deadband_c} °C` : "--");
    txt("#eff-interval", Number.isFinite(c.control_interval_s) ? `${c.control_interval_s} s` : "--");
    txt("#eff-window", Number.isFinite(c.average_window_s) ? `${c.average_window_s} s` : "--");
    txt("#eff-step", Number.isFinite(c.max_step_pct) ? `${c.max_step_pct} %` : "--");

    const directInput = $("#s-direct-threshold");
    if (directInput) {
      if (c.mode === "automatic") {
        directInput.min = String(c.target_min_c ?? 50);
        directInput.max = String(c.target_max_c ?? 91);
        directInput.value = String(c.target_temp_c ?? 66);
      } else {
        directInput.min = String(c.threshold_min_c ?? 45);
        directInput.max = String(c.threshold_max_c ?? 91);
        directInput.value = String(c.fan_threshold_c ?? 65);
      }
    }
    const directNote = $("#s-direct-threshold-note");
    if (directNote) {
      directNote.textContent = c.mode === "automatic"
        ? `Automatik: setzt die Zieltemperatur (${c.target_min_c ?? 50}-${c.target_max_c ?? 91} °C, bis 72 °C empfohlen).`
        : `Beobachten: setzt eine feste Lüfterschwelle (${c.threshold_min_c ?? 45}-${c.threshold_max_c ?? 91} °C).`;
    }

    /* Ohne diese Zeile standen die drei Schalter immer auf „aus", ganz gleich
       was gespeichert war — und weil „Übernehmen" den Wert aus ihnen
       zusammensetzt, hätte ein Klick alles abgeschaltet, was eingeschaltet
       war. Die Funktion existierte, sie wurde nur nie aufgerufen. */
    if (!probeDirty) showProbes(c.probe_mask ?? 0);
    /* A timed revert still pending on the console is this page's diagnosis
       session too, e.g. after a reload or on a second device. */
    syncProbeDiagSession(c);
    if (typeof nightFill === "function") nightFill();
    if (typeof ohFill === "function") ohFill();
    cfgSnap = new Map(cfgCtls().map((el) => [cfgCtlKey(el), cfgCtlVal(el)]));
    for (const [el, v] of mine) {
      if (el.type === "checkbox" || el.type === "radio") el.checked = v === "1"; else el.value = v;
    }
    if (mine.length) syncChoices();
  };

  /* The first load is the one every form depends on. A single failed attempt
     (console busy, slow Wi-Fi) must not leave the page with empty fields, so
     it is repeated with a growing pause until it works. */
  let cfgRetryTimer = 0;
  let cfgFailShown = false;
  const loadConfigUntilOk = (wait = 2000) => {
    clearTimeout(cfgRetryTimer);
    cfgRetryTimer = 0;
    if (state.cfg) return;
    const again = () => { cfgRetryTimer = setTimeout(() => loadConfigUntilOk(Math.min(wait * 2, 15000)), wait); };
    if (document.hidden) { again(); return; }
    loadConfig().catch((e) => {
      if (!cfgFailShown) {
        cfgFailShown = true;
        toast(`Einstellungen noch nicht geladen (${String(e.message).replace(/\.$/, "")}). Es wird weiter versucht.`, "error");
      }
      again();
    });
  };

  const updateTargetHint = (v) => {
    /* Über 72 °C (bis 78 °C seit 03.10.2026, bis 91 °C seit 07.10.2026): sehr leise, aber
       die Konsole läuft heiß. Die Notfallgrenze liegt mindestens vier Grad über dem Ziel
       (die Einstellungen heben sie von selbst an), die Warnschwelle der App bleibt, wo sie
       ist, und liegt bei hohen Zielen darunter. Bei 91 °C ist das der Wert, den die Konsole
       selbst einstellt. */
    const cfgNum = (k, dflt) => (state.cfg && Number.isFinite(state.cfg[k]) ? state.cfg[k] : dflt);
    /* mit „Warnschwelle folgt dem Ziel“ (ab Werk an) geht die Warnschwelle mit dem Ziel mit (Ziel + 2) */
    const warnC = cfgNum("warning_follows_target", 1) === 0 ? cfgNum("warning_cpu_c", 80)
                                                            : Math.max(cfgNum("warning_cpu_c", 80), v + 2);
    const safeC = Math.max(cfgNum("safety_temp_c", 78), v + 4);
    const hint = v <= 62 ? "Sehr kühl — der Lüfter ist dauerhaft gut hörbar."
               : v <= 65 ? "Kühl — spürbar mehr Lüftergeräusch."
               : v <= 68 ? "Empfohlen — leiser Betrieb bei sicheren Temperaturen."
               : v <= 72 ? "Leise — die Konsole läuft wärmer, bleibt aber im grünen Bereich."
               : v >= 91 ? `So leise wie ohne die App (91 °C stellt die Konsole selbst ein), aber heiß — die Notfallgrenze liegt bei ${safeC} °C, die Warnschwelle bei ${warnC} °C.`
                         : `Sehr leise, aber heiß — die Notfallgrenze liegt bei ${safeC} °C, die Warnschwelle bei ${warnC} °C.`;
    txt("#target-hint", hint);
  };

  /* ── Langzeitverlauf ────────────────────────────────────────────── */

  const loadHistory = async () => {
    let h;
    try { h = await api("/api/v1/history"); } catch { return; }

    const n = h.count || 0;
    txt("#hist-count", n ? `${num(n)} Messwerte` : "noch keine");
    const pk = h.peaks || {};          /* an answer without it shows "--", it does not stop the page */
    txt("#peak-cpu", pk.cpu_c   >= 0 ? `${pk.cpu_c} °C`   : "--");
    txt("#peak-soc", pk.soc_c   >= 0 ? `${pk.soc_c} °C`   : "--");
    txt("#peak-fan", pk.fan_pct >= 0 ? `${pk.fan_pct} %`  : "--");

    if (!n) {
      txt("#hist-range", "noch keine Aufzeichnung");
      /* After a reset the old curve has to go as well, and the tooltip data
         with it; only the numbers were cleared before. */
      ["#line-hcpu", "#area-hcpu", "#line-hsoc", "#gap-hist"].forEach((sel) => {
        const el = $(sel);
        if (el) el.setAttribute("d", "");
      });
      state.hist2 = null;
      return;
    }

    /* -1 markiert eine Lücke; buildPath zeichnet dort nicht durch. */
    const clean = (a) => (Array.isArray(a) ? a : []).map((v) => (v < 0 ? null : v));   /* a missing row (an older or newer app) is an empty line, no error */
    const cpu = clean(h.cpu_c), soc = clean(h.soc_c);
    state.hist2 = { t: h.t_ms, cpu, soc, fan: clean(h.fan_pct) };

    const span = (h.t_ms[n - 1] - h.t_ms[0]) / 3600000;
    /* ein Messwert je Minute: mehr als fünf Minuten zwischen zweien = die Konsole war aus (Ruhemodus, abgeschaltet). Die Linie
       setzt dort ab, statt eine Gerade über die Lücke zu ziehen, und der Zeitraum sagt es (Prüfung 30.11.2026 abends: an der Pro
       16,5 Stunden ohne Werte, unsichtbar) */
    const brk = h.t_ms.map((t, i) => i > 0 && t - h.t_ms[i - 1] > 5 * 60000);
    const gaps = brk.filter(Boolean).length;
    const hrs = num(span, 1), mins = Math.round(span * 60);
    txt("#hist-range", span >= 1
      ? (!gaps ? `letzte ${hrs} Stunden` : gaps === 1 ? `letzte ${hrs} Stunden · mit einer Lücke` : `letzte ${hrs} Stunden · mit ${gaps} Lücken`)
      : (!gaps ? `letzte ${mins} Minuten` : gaps === 1 ? `letzte ${mins} Minuten · mit einer Lücke` : `letzte ${mins} Minuten · mit ${gaps} Lücken`));

    const [lo, hi] = niceRange([...cpu, ...soc], 6, 40, 80);
    drawGrid("#grid-hist", lo, hi, "#axis-hist", "°");
    const dc = buildPath(cpu, lo, hi, brk);
    $("#line-hcpu").setAttribute("d", dc);
    $("#area-hcpu").setAttribute("d", areaFrom(dc));
    $("#line-hsoc").setAttribute("d", buildPath(soc, lo, hi, brk));
    /* je Lücke eine gestrichelte Senkrechte in der Mitte zwischen den beiden Messwerten */
    const gm = $("#gap-hist");
    if (gm) gm.setAttribute("d", brk.map((b, i) => b ? `M${(((i - 0.5) / Math.max(1, n - 1)) * W).toFixed(1)} 0 V${H}` : "").join(" ").trim());
  };

  /* ── Spielprofile ───────────────────────────────────────────────── */

  const profileLabel = { comfort: "Leise", balanced: "Ausgewogen", cool: "Kühl" };

  /* Vorschläge und Wirkung (GET /api/v1/cooling/suggestions, coolsuggest.c): aus den gemessenen Sitzungen je Spiel. Der
     Takt (alle 15 s) fragt höchstens einmal pro Minute nach – die Antwort ändert sich erst, wenn eine Sitzung endet. */
  let sgAt = 0;
  const loadSuggest = async (quiet) => {
    if (quiet && state.sg && Date.now() - sgAt < 60000) return state.sg;
    try { state.sg = await api("/api/v1/cooling/suggestions"); } catch { state.sg = state.sg || null; }
    sgAt = Date.now();
    return state.sg;
  };
  const sgGame = (id) => (state.sg && state.sg.games || []).find((g) => g.id === id);
  /* „a → b“, grün, wenn der Wert gesunken ist (weniger Zeit über dem Ziel, weniger Sprünge, kühler) */
  const sgPair = (label, a, b, unit, judge = true) => {
    if (!(a >= 0) || !(b >= 0)) return "";
    const cls = !judge || a === b ? "" : b < a ? " good" : " bad";
    return `<span>${esc(label)} <b class="sg-v${cls}">${num(a)} → ${num(b)}${unit}</b></span>`;
  };
  const sgEffect = (g) => {
    if (!g || !g.rule) return "";
    const b = g.before || { n: 0 }, a = g.after || { n: 0 };
    const need = (state.sg && state.sg.min_after) || 2;
    if (a.n < need)
      return `<div class="sg-eff"><span class="sg-eff-h">Wirkung wird gemessen: ${a.n} von ${need} Sitzungen mit diesem Profil.</span></div>`;
    const sgOne = (label, v, unit) => (v >= 0 ? `<span>${esc(label)} <b class="sg-v">${num(v)}${unit}</b></span>` : "");
    if (b.n < need)
      return `<div class="sg-eff"><span class="sg-eff-h">Mit diesem Profil (${a.n} Sitzungen):</span>
        ${sgOne("Zeit über dem Ziel", a.over_min_h, " Min./Std.")}
        ${sgOne("Lüftersprünge", a.jumps_h, " pro Std.")}
        ${sgOne("heißeste Stelle", a.hot_c, " °C")}
        <span class="sg-eff-h">Zum Vergleich fehlen Sitzungen ohne das Profil.</span></div>`;
    return `<div class="sg-eff"><span class="sg-eff-h">Wirkung, ${b.n} Sitzungen vorher, ${a.n} nachher:</span>
      ${sgPair("Zeit über dem Ziel", b.over_min_h, a.over_min_h, " Min./Std.")}
      ${sgPair("Lüftersprünge", b.jumps_h, a.jumps_h, " pro Std.")}
      ${sgPair("heißeste Stelle", b.hot_c, a.hot_c, " °C")}
      ${sgPair("Lüfter Ø", b.fan_avg, a.fan_avg, " %", false)}</div>`;
  };
  const sgRender = () => {
    const list = ((state.sg && state.sg.games) || []).filter((g) => g.state === "suggest" && !g.hidden && g.suggest);
    $("#sg-box").hidden = !list.length;
    /* Name und Kennung sind Daten des Spiels: durch esc(), auch in den data-Attributen, die die Knöpfe zurücklesen. */
    $("#sg-list").innerHTML = list.map((g) => {
      const s = g.suggest, w = g.now || {};
      const why = [];
      if (s.kind === "peaks") {
        if (g.over_n > 0) why.push(`In ${g.over_n} von ${g.n} Sitzungen über dem Ziel, im Schnitt ${num(w.over_min_h)} Min. pro Stunde.`);
        if (g.warn_n > 0) why.push(`Die Temperaturwarnung kam in ${g.warn_n} von ${g.n} Sitzungen.`);
        why.push("„Kühl“ reagiert früher und kräftiger: weniger Zeit über dem Ziel, dafür ein etwas lauterer Lüfter.");
      } else {
        why.push(`Der Lüfter springt im Schnitt ${num(w.jumps_h)}-mal pro Stunde um mindestens 10 Prozentpunkte.`);
        why.push("„Leise“ ändert die Drehzahl in kleineren Schritten: weniger Sprünge, das Ziel bleibt.");
      }
      return `<div class="sg-item">
        <div class="sg-main"><b>${esc(g.name || g.id)}</b>
          <small>Vorschlag: ${esc(profileLabel[s.profile] || s.profile)} bei ${esc(s.target_c)} °C</small>
          ${why.map((t) => `<p class="sg-why">${esc(t)}</p>`).join("")}</div>
        <div class="sg-act">
          <button class="btn primary" data-sg-take="${esc(g.id)}">Übernehmen</button>
          <button class="btn ghost" data-sg-hide="${esc(g.id)}">Ausblenden</button></div>
      </div>`;
    }).join("");
    $$("#sg-list [data-sg-take]").forEach((b) => b.addEventListener("click", async () => {
      const g = sgGame(b.dataset.sgTake);
      if (!g || !g.suggest || b.disabled) return;
      b.disabled = true;      /* ein Doppelklick schickt es nicht zweimal (Prüfung 30.11.2026 abends) */
      try {
        await api("/api/v1/games", { method: "PUT", body: JSON.stringify({
          title_id: g.id, title_name: g.name || g.id,
          target_temp_c: g.suggest.target_c, profile: g.suggest.profile }) });
        toast(`Profil für ${g.name || g.id} gespeichert.`);
        sgAt = 0;
        loadRules();
      } catch (e) { toast(e.message, "error"); } finally { b.disabled = false; }
    }));
    $$("#sg-list [data-sg-hide]").forEach((b) => b.addEventListener("click", async () => {
      if (b.disabled) return;
      b.disabled = true;
      try {
        await api("/api/v1/cooling/suggestions", { method: "POST",
          body: JSON.stringify({ title_id: b.dataset.sgHide, hide: true }) });
        sgAt = 0;
        loadRules();
      } catch (e) { toast(e.message, "error"); } finally { b.disabled = false; }
    }));
  };

  let ruleSig = "";
  const loadRules = async (quiet) => {
    let d;
    try { d = await api("/api/v1/games"); } catch { return; }
    const sg = await loadSuggest(quiet);
    state.rules = d.rules || [];
    /* der Takt (quiet) baut die Liste nur neu, wenn sich etwas geändert hat; das laufende Spiel gehört dazu, sonst bliebe
       der Kasten „Aktuelle Einstellung merken“ beim alten Spiel stehen, während der Knopf schon für das neue speichert */
    const gNow = (state.status && state.status.game) || {};
    const sig = JSON.stringify(d) + JSON.stringify(sg) + `|${gNow.title_id || ""}|${gNow.title_name || ""}`;
    if (quiet && sig === ruleSig) return;
    ruleSig = sig;
    sgRender();

    /* Title name and id are free text: a game's own metadata, or a profile
       file imported from anywhere. Both go through esc(), also inside the
       data-remove attribute that the click handler below reads back. */
    $("#rule-list").innerHTML = state.rules.length ? state.rules.map((r) => `
      <div class="rule${r.title_id === d.active ? " live" : ""}">
        <div><b>${esc(r.title_name || r.title_id)}</b>
          <small>${esc(r.target_temp_c)} °C · ${esc(profileLabel[r.profile] || r.profile)}
            · ${esc(r.title_id)}</small>${sgEffect(sgGame(r.title_id))}</div>
        <button data-remove="${esc(r.title_id)}">Entfernen</button>
      </div>`).join("")
      : `<div class="empty-state"><img src="/img/empty-profiles.png" alt="">
          <p class="muted">Noch keine Spielprofile gespeichert.</p></div>`;

    $$("#rule-list [data-remove]").forEach((b) =>
      b.addEventListener("click", async () => {
        /* Löschen fragt zuerst und nennt, was weggeht (für Spielprofile seit 28.11.2026, Wunsch des Users) */
        const r = state.rules.find((x) => x.title_id === b.dataset.remove);
        const yes = await askDelete({ title: "Profil löschen?",
          items: [{ name: r ? (r.title_name || r.title_id) : b.dataset.remove,
                    info: r ? `${r.target_temp_c} °C · ${profileLabel[r.profile] || r.profile}` : "" }] });
        if (!yes) return;
        try {
          await api("/api/v1/games", { method: "PUT",
            body: JSON.stringify({ title_id: b.dataset.remove, remove: true }) });
          toast("Spielprofil entfernt.");
          loadRules();
        } catch (e) { toast(e.message, "error"); }
      }));

    /* Der Merken-Knopf braucht ein laufendes Spiel. */
    const g = state.status && state.status.game;
    const box = $("#rule-current");
    if (g && g.title_id) {
      box.classList.remove("is-hidden");
      $("#rule-nogame").classList.add("is-hidden");
      txt("#rule-game", g.title_name || g.title_id);
      const known = state.rules.find((r) => r.title_id === g.title_id);
      txt("#rule-hint", known
        ? `gespeichert: ${known.target_temp_c} °C · ${profileLabel[known.profile]}`
        : "noch kein Profil gespeichert");
    } else {
      box.classList.add("is-hidden");
      $("#rule-nogame").classList.remove("is-hidden");
    }
  };

  /* ── Payloads (seit 1.46.0 eine eigene Seite) ───────────────────────
     Drei Listen: was gerade läuft (Prozesse, „Beenden"), was im Ordner
     /data/PS5-Cooling-Center/payloads liegt, und was auf USB-Sticks liegt
     (Hauptverzeichnis und Ordner „payloads"). „Starten" schickt die Datei an
     den Payload-Lader der Konsole. Die Seite nennt der Konsole nie einen
     Pfad, nur Ort, Ordner und Dateiname aus deren eigener Liste — was sie
     davon annimmt, prüft payloads.c noch einmal. */
  const PL_SVG = {
    box:   '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M12 3 3.5 7.5v9L12 21l8.5-4.5v-9L12 3z"/><path d="M3.5 7.5 12 12l8.5-4.5M12 12v9"/></svg>',
    star:  '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M12 3.5l2.6 5.4 5.9.8-4.3 4.1 1 5.9L12 17l-5.2 2.7 1-5.9-4.3-4.1 5.9-.8z"/></svg>',
    edit:  '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M4 20h4L19 9l-4-4L4 16v4zM13.5 6.5l4 4"/></svg>',
    play:  '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M7 4.5v15l12-7.5z"/></svg>',
    trash: '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M4 7h16M10 11v6M14 11v6M6 7l1 12a1 1 0 0 0 1 1h8a1 1 0 0 0 1-1l1-12M9 7V4h6v3"/></svg>',
    usb:   '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M12 3v13"/><circle cx="12" cy="19" r="2"/><path d="M12 9l-4-2v3M12 12l4-2v3"/><rect x="14" y="4.5" width="4" height="3" rx=".5"/><rect x="5.5" y="9" width="4" height="3" rx=".5"/></svg>',
    copy:  '<svg viewBox="0 0 24 24" aria-hidden="true"><rect x="8" y="8" width="12" height="12" rx="2"/><path d="M16 8V6a2 2 0 0 0-2-2H6a2 2 0 0 0-2 2v8a2 2 0 0 0 2 2h2"/></svg>'
  };

  const plSize = (b) => {
    if (!(b > 0)) return "0 B";
    if (b < 1024) return `${b} B`;
    if (b < 1024 * 1024) return `${Math.round(b / 1024)} KB`;
    return `${num(b / 1048576, 1)} MB`;
  };
  const plDate = (t) => (t > 0
    ? new Date(t * 1000).toLocaleDateString(LOCALE, { day: "2-digit", month: "2-digit", year: "numeric" })
    : "");
  /* „kstuff_v1.13_dr_Beta4.elf" → Titel „kstuff v1.13 dr Beta4", Version „1.13".
     Eine Version erkennt nur, wer Punkte hat; „PS5" ist keine. */
  const plTitle = (name) => name.replace(/\.elf$/i, "").replace(/_/g, " ");
  const plVersion = (name) => {
    const m = /(?:^|[^A-Za-z0-9])v?(\d+(?:\.\d+)+[A-Za-z0-9]*)/.exec(name.replace(/\.elf$/i, ""));
    return m ? m[1] : "";
  };
  const plCount = (n, one, many) => (n === 1 ? `1 ${one}` : `${n} ${many}`);

  /* Geladen oder nicht (29.10.2026): ein Punkt an jedem Payload, grün leuchtend, wenn er läuft. Die Konsole nennt den
     laufenden Prozess nach dem Payload ohne Version („shadowmountplus.elf"), die Datei trägt sie
     („ShadowMountPlus_1.7beta10.elf"). Hat die App ihn gestartet, kennt sie die Datei (Feld „file"), und nur diese
     Fassung leuchtet; sonst nur, wenn es von dem Payload genau eine Datei gibt. Dieselbe Regel wie in der Vollbild-App
     (tvapp/src/ps5cc/payload_match.cpp). */
  let plRunning = [];   // [{name, file}] ohne diese App
  let plFolder = [];    // die Namen aller Payload-Dateien (intern und USB)
  const plKey = (name) => {
    let s = String(name || "").toLowerCase().replace(/\.(elf|bin|self)$/, "");
    const m = /[_\- ]v?\d/.exec(s.slice(1));
    if (m) s = s.slice(0, m.index + 1);
    return s.replace(/[^a-z0-9]/g, "");
  };
  const plSame = (a, b) => {
    const x = plKey(a), y = plKey(b);
    if (!x || !y) return false;
    if (x === y) return true;
    const [s, l] = x.length < y.length ? [x, y] : [y, x];
    return s.length >= 6 && l.startsWith(s);
  };
  const plVer = (name) => {
    const s = String(name || "").toLowerCase().replace(/\.(elf|bin|self)$/, "").replace(/[^a-z0-9]/g, "");
    return s.slice(plKey(name).length).replace(/^v/, "");
  };
  const plFileLoaded = (file) => {
    if (!file) return false;
    if (plRunning.some((r) => r.file && r.file === file)) return true;
    /* gleich geschriebene Fassungen zählen einmal: „ShadowMountPlus_1.7beta10“ intern und „shadowmountplus_v1.7_Beta10“
       auf USB sind dieselbe Version */
    const kin = new Set(plFolder.filter((f) => plSame(f, file)).map(plVer)).size;
    return kin <= 1 && plRunning.some((r) => !r.file && plSame(r.name, file));
  };
  const plDot = (on) => `<span class="pl-dot${on ? "" : " off"}" title="${on ? "geladen" : "nicht geladen"}"></span>`;

  /* Die Zeile unter dem Namen: Pfad bzw. Dateiname wird vorne gekürzt (der Dateiname am Ende bleibt sichtbar), Größe und
     Datum bzw. Kategorie und Datum nie (B-12, 08.12.2026; vorher fielen sie bei schmalen Karten hinten weg) */
  const plRow = (file, fix, fixFirst) => {
    const f = file ? `<span class="pl-file" data-no-i18n><bdi>${esc(file)}</bdi></span>` : "";
    const x = fix ? `<span class="pl-fix">${esc(fix)}</span>` : "";
    const sep = f && x ? `<span class="pl-sep">·</span>` : "";
    return fixFirst ? x + sep + f : f + sep + x;
  };

  /* Eine Karte; alles, was von außen kommt, geht durch esc(). */
  const plCard = ({ icon, title, ver, bad, path, meta, actions, cls, loaded }) => `
    <div class="pl-card${cls ? ` ${cls}` : ""}${bad ? " bad" : ""}">
      <div class="pl-ico">${icon}${loaded === undefined ? "" : plDot(loaded)}</div>
      <div class="pl-info">
        <b class="pl-name" title="${esc(title)}">${esc(title)}</b>
        ${bad ? `<span class="pl-badtxt">${esc(bad)}</span>`
              : ver ? `<span class="pl-ver">v${esc(ver)}</span>` : ""}
        <small class="pl-path pl-row" title="${esc([path, meta].filter(Boolean).join(" · "))}">${plRow(path, meta)}</small>
      </div>
      <div class="pl-actions">${actions}</div>
    </div>`;

  const plFileMeta = (f) => [plSize(f.size), plDate(f.mtime)].filter(Boolean).join(" · ");

  let plLast = { running: "", files: "" };

  /* Bereits geladene Payloads (Prozesse); jeder trägt einen leuchtenden grünen Punkt am Symbol (29.10.2026) */
  const loadPayloads = async (force) => {
    let d;
    try { d = await api("/api/v1/payloads"); } catch { return; }
    const list = d.payloads || [];
    const runSig = JSON.stringify(list.filter((p) => !p.is_self).map((p) => [p.name, p.file || ""]));
    plRunning = list.filter((p) => !p.is_self).map((p) => ({ name: p.name, file: p.file || "" }));
    /* läuft etwas anderes, bekommen Meine Payloads und der Store die richtigen Punkte */
    if (runSig !== plLast.runSig) {
      plLast.runSig = runSig;
      if (plLast.filesData) renderPayloadFiles(plLast.filesData);
      try { psRender(); } catch (e) { /* the store part is set up later on the first load */ }
    }
    /* ohne den Speicher: der ändert sich ständig, und jedes Neuzeichnen nahm einem halb bestätigten „Beenden“ die Bestätigung */
    const sig = JSON.stringify(list.map((p) => Object.assign({}, p, { memory_mb: 0 })));
    if (!force && sig === plLast.running) return;
    plLast.running = sig;

    txt("#pl-count-running", list.length === 1 ? "1 läuft" : `${list.length} laufen`);
    /* Process names come from whatever runs on the console. */
    $("#pl-list").innerHTML = list.length ? list.map((p) => `
      <div class="pl-card${p.is_self ? " self" : ""}">
        <div class="pl-ico">${PL_SVG.box}${plDot(true)}</div>
        <div class="pl-info">
          <b class="pl-name" title="${esc(p.name)}">${esc(p.name)}</b>
          <small class="pl-path">Nr. ${esc(p.pid)}${p.memory_mb ? ` · ${esc(p.memory_mb)} MB Speicher` : ""}${p.is_self ? " · diese App" : ""}</small>
        </div>
        <div class="pl-actions">${p.is_self
          ? `<span class="pl-live">läuft</span>`
          : `<button class="btn pl-act" data-kill="${esc(p.pid)}" data-name="${esc(p.name)}">Beenden</button>`}</div>
      </div>`).join("")
      : `<p class="muted">Keine weiteren Zusatzprogramme gefunden.</p>`;

    $$("#pl-list [data-kill]").forEach((b) =>
      oneClick(b, async () => {
        try {
          await api("/api/v1/payloads/kill", { method: "POST",
            body: JSON.stringify({ pid: Number(b.dataset.kill) }) });
          toast(`${b.dataset.name} beendet.`);
          loadPayloads(true);
        } catch (e) { toast(e.message, "error"); }
      }));
  };

  /* Gespeicherte Payloads und USB-Speicher */
  const renderPayloadFiles = (d) => {
    const internal = Array.isArray(d.internal) ? d.internal : [];
    plInternal = internal;
    plLast.filesData = d;
    plFolder = internal.map((f) => f.name)
      .concat(...(Array.isArray(d.usb) ? d.usb : []).map((u) => (u.items || []).map((f) => f.name)));
    if (plEdit) { plEditSync(); plRenderEdit(); }        /* take over what is typed before the editor is drawn again from plEdit */
    const dir = d.dir || "/data/PS5-Cooling-Center/payloads";
    txt("#pl-dir", dir);
    txt("#pl-count-stored", plCount(internal.length, "Datei", "Dateien"));
    const have = new Map(internal.map((f) => [String(f.name || "").toLowerCase(), f]));

    $("#pl-stored").innerHTML = internal.length ? internal.map((f) => plCard({
      icon: PL_SVG.box, title: plTitle(f.name), ver: plVersion(f.name), loaded: plFileLoaded(f.name),
      bad: f.valid ? "" : `Nicht startbar: ${f.why || "kein gültiges ELF"}`,
      path: `${dir}/${f.name}`, meta: plFileMeta(f),
      actions:
        `<button class="btn primary pl-act" data-pl-start data-src="internal" data-name="${esc(f.name)}"${f.valid ? "" : " disabled"}>${PL_SVG.play}Starten</button>`
        + `<button class="pl-trash" data-pl-del data-name="${esc(f.name)}" title="Aus dem Ordner löschen" aria-label="${esc(f.name)} löschen">${PL_SVG.trash}</button>`
    })).join("")
      : `<p class="muted">${d.dir_exists === false
          ? "Den Ordner gibt es gerade nicht — die App legt ihn beim nächsten Start an."
          : "Noch leer. Lege .elf-Dateien in den Ordner oben (zum Beispiel per FTP) oder kopiere sie von einem USB-Stick."}</p>`;

    const drives = Array.isArray(d.usb) ? d.usb : [];
    const nUsb = drives.reduce((n, u) => n + (u.items ? u.items.length : 0), 0);
    txt("#pl-count-usb", drives.length ? plCount(nUsb, "Datei", "Dateien") : "kein Stick");
    $("#pl-usb").innerHTML = drives.length ? drives.map((u) => {
      const items = Array.isArray(u.items) ? u.items : [];
      const cards = items.map((f) => {
        const where = `${u.mount}/${f.dir ? `${f.dir}/` : ""}${f.name}`;
        const mine = have.get(f.name.toLowerCase());
        const attrs = `data-src="usb" data-mount="${esc(u.mount)}" data-dir="${esc(f.dir)}" data-name="${esc(f.name)}"`;
        /* Derselbe Name liegt schon intern: Der Knopf ersetzt ihn nach einer Rückfrage (05.12.2026). Nur anders geschrieben
           („Tool.elf“ gegen „tool.elf“) wäre es an der Konsole eine zweite Datei, die Profile nicht auseinanderhalten: gesperrt. */
        const same = !!mine && mine.name === f.name;
        const copyTitle = same ? "Ersetzt die Fassung im internen Speicher nach einer Rückfrage; das Original bleibt auf dem Stick."
          : "Kopiert die Datei in den internen Speicher; das Original bleibt auf dem Stick.";
        const copyLabel = same ? "Im internen Speicher ersetzen" : mine ? "Schon im internen Speicher" : "In den internen Speicher kopieren";
        return plCard({
          cls: "pl-wide",
          icon: PL_SVG.usb, title: plTitle(f.name), ver: plVersion(f.name), loaded: plFileLoaded(f.name),
          bad: f.valid ? "" : `Nicht startbar: ${f.why || "kein gültiges ELF"}`,
          path: where, meta: plFileMeta(f),
          actions:
            `<button class="btn primary pl-act" data-pl-start ${attrs}${f.valid ? "" : " disabled"}>${PL_SVG.play}Starten</button>`
            + `<button class="btn pl-act pl-copy" data-pl-copy ${attrs}${f.valid && (!mine || same) ? "" : " disabled"}`
            + `${same ? ` data-replace="1" data-size="${Number(f.size) || 0}" data-mtime="${Number(f.mtime) || 0}" data-label="${esc(u.label)}"` : ""}`
            + ` title="${copyTitle}">${PL_SVG.copy}${copyLabel}</button>`
        });
      }).join("");
      return `<h4 class="pl-drive">${PL_SVG.usb}<span>${esc(u.label)}</span><code>${esc(u.mount)}</code></h4>`
        + (items.length ? `<div class="pl-grid">${cards}</div>`
          : `<p class="muted">Keine .elf-Dateien im Hauptverzeichnis oder im Ordner „payloads“.</p>`);
    }).join("")
      : `<p class="muted">Kein USB-Speicher gefunden. Stick einstecken und „Aktualisieren“ drücken.</p>`;

    $$("#pl-stored [data-pl-del]").forEach((b) =>
      oneClick(b, async () => {
        if (!(await askDelete({ title: "Datei löschen?", items: [{ name: b.dataset.name, mono: true }],
                                notes: [`Ordner: ${PL_OWN_DIR}`] }))) return;
        try {
          await plPost("delete", { name: b.dataset.name });
          toast(`„${b.dataset.name}“ gelöscht.`);
          await loadPayloadFiles(true);
        } catch (e) { toast(e.message, "error"); }
      }));
  };

  const loadPayloadFiles = async (force) => {
    let d;
    try {
      d = await api("/api/v1/payload-files");
    } catch (e) {
      const msg = `<p class="muted">Die Liste ließ sich nicht laden (${esc(e.message)}).</p>`;
      $("#pl-stored").innerHTML = msg;
      $("#pl-usb").innerHTML = msg;
      plLast.files = "";
      return;
    }
    const sig = JSON.stringify(d);
    if (!force && sig === plLast.files) return;
    plLast.files = sig;
    renderPayloadFiles(d);
  };

  /* ── Payloads herunterladen (paystore.c, 19.10.2026) ──────────────────────────────────────────────
     Die Liste des Payload Managers von itsPLK und die von strongt1me (seit 21.11.2026, eine Anzeige). Beim Öffnen der Seite fragt die App
     nur dann im Internet nach, wenn schon einmal eine Liste geladen wurde und eine davon älter als drei Stunden ist (?refresh=1); das erste
     Mal lädt erst „Liste laden“. */
  const ps = { data: null, q: "", cat: "", timer: 0, sig: "" };
  const PS_CAT = { "Utilities & Tools": "Werkzeuge", "Networking & Servers": "Netzwerk & Server",
                   "System & Jailbreak": "System & Jailbreak", "Loaders": "Lader",
                   /* since Payload Manager 0.6.5 (30.11.2026) the list also uses these three */
                   "Games": "Spiele", "Files & Saves": "Dateien & Spielstände", "Monitoring & Debugging": "Überwachung & Fehlersuche" };
  const psCat = (c) => PS_CAT[c] || c || "Sonstiges";
  const psRunning = () => !!(ps.data && ps.data.job && ps.data.job.state === "running");
  const psLoad = async (mode) => {
    try { ps.data = await api(`/api/v1/paystore?refresh=${mode || 0}`, { timeoutMs: 60000 }); }
    catch (e) {
      /* eine verlorene Antwort (WLAN) während eines Downloads: die Anzeige bleibt, gleich wird noch einmal gefragt (Prüfrunde 16.12.2026) */
      if (psRunning()) { psSync(3000); return; }
      ps.data = ps.data || null; txt("#pl-count-store", "nicht verfügbar"); setHtml($("#ps-list"), `<p class="muted">${esc(e.message)}</p>`); $("#ps-refresh").disabled = false; return;
    }
    psRender();
    psSync();
  };
  const psSync = (wait = 700) => {
    clearTimeout(ps.timer);
    ps.timer = 0;
    if (state.page === "payloads" && !document.hidden && psRunning())
      ps.timer = setTimeout(async () => {
        const was = psRunning();
        await psLoad(0);
        if (was && !psRunning()) {
          const j = ps.data.job;
          if (j.state === "done") { toast(`${j.name} geladen.`); loadPayloadFiles(true); }
          else if (j.state === "failed") toast(j.error || "Der Download ist gescheitert.", "error");
        }
      }, wait);
  };
  const psPost = async (body) => {
    try {
      const r = await api("/api/v1/paystore", { method: "POST", body: JSON.stringify(body), timeoutMs: 60000 });
      if (r.message) toast(r.message);
      return true;
    } catch (e) {
      /* a foreign file of the same name (one the store did not put there, perhaps the user's own build): replacing it deletes it,
         so it is asked first and named, like every delete (review of 23.11.2026; before, any 409 replaced it in the same click) */
      if (e.code === "paystore_exists" && body.action === "install" && !body.force) {
        const it = (ps.data && Array.isArray(ps.data.items) ? ps.data.items : []).find((x) => x.id === body.id);
        const name = (it && (it.filename || it.name)) || body.id;
        if (await askYesNo({ title: "Datei ersetzen?", yes: "Ersetzen",
                             paras: [`Im Payload-Ordner liegt schon eine andere Datei namens ${name}.`,
                                     "Sie wird gelöscht und durch die Fassung aus der Liste ersetzt."] }))
          return psPost({ ...body, force: true });
        return false;
      }
      toast(e.message, "error");
      return false;
    } finally {
      await psLoad(0);
      if (body.action === "delete" || body.action === "install") loadPayloadFiles(true);
    }
  };
  const psRender = () => {
    const d = ps.data;
    if (!d) return;
    const items = Array.isArray(d.items) ? d.items : [];
    const err = $("#ps-err");
    err.hidden = !d.error;
    err.textContent = d.error || "";
    $("#ps-refresh").textContent = d.loaded ? "Liste aktualisieren" : "Liste laden";
    $("#ps-refresh").disabled = !!d.fetching;
    const age = d.age_s >= 0 ? (d.age_s < 90 ? "gerade geladen" : d.age_s < 5400 ? `Stand vor ${Math.round(d.age_s / 60)} Min.`
      : d.age_s < 172800 ? `Stand vor ${Math.round(d.age_s / 3600)} Std.` : `Stand vor ${Math.round(d.age_s / 86400)} Tagen`) : "";
    const upd = items.filter((i) => i.update).length;
    txt("#pl-count-store", d.loaded ? [plCount(items.length, "Payload", "Payloads"), upd ? `${upd} mit Update` : "", age].filter(Boolean).join(" · ") : "noch nicht geladen");
    $("#ps-tools").hidden = !d.loaded;

    /* Kategorien als Chips; „Geladen“ zeigt nur, was schon im Ordner liegt */
    const cats = Array.from(new Set(items.map((i) => psCat(i.category)))).sort();
    const chips = [["", "Alle"], ["@mine", "Geladen"], ["@upd", "Mit Update"]].concat(cats.map((c) => [c, c]));
    const chipSig = JSON.stringify(chips) + ps.cat;
    if (chipSig !== ps.chipSig) {
      ps.chipSig = chipSig;
      $("#ps-cats").innerHTML = chips.map(([k, l]) =>
        `<button type="button" class="gm-chip${ps.cat === k ? " active" : ""}" data-ps-cat="${esc(k)}">${esc(l)}</button>`).join("");
    }

    const job = d.job || {};
    const jb = $("#ps-job");
    if (job.state === "running") {
      const pc = job.total > 0 ? Math.min(100, Math.floor(job.done / job.total * 100)) : 0;
      jb.hidden = false;
      setHtml(jb, `<div class="ps-job-row"><b>${esc(job.name)} wird geladen</b><span>${job.total > 0 ? `${pc} % · ${plSize(job.done)} von ${plSize(job.total)}` : plSize(job.done)}</span>
        <button type="button" class="btn" data-ps-cancel>Abbrechen</button></div>
        <div class="cp-bar" role="progressbar" aria-label="Fortschritt" aria-valuemin="0" aria-valuemax="100" aria-valuenow="${pc}"><div style="width:${pc}%"></div></div>`);
    } else {
      jb.hidden = true;
      jb.__h = "";
    }

    if (!d.loaded) {
      setHtml($("#ps-list"), `<p class="muted">Noch keine Liste geladen. „Liste laden“ holt sie einmal von GitHub
        (rund 20 KB); danach steht sie auch ohne Internet hier.</p>`);
      return;
    }
    const q = ps.q.trim().toLowerCase();
    const shown = items.filter((i) => {
      if (ps.cat === "@mine" && !i.installed) return false;
      if (ps.cat === "@upd" && !i.update) return false;
      if (ps.cat && ps.cat[0] !== "@" && psCat(i.category) !== ps.cat) return false;
      return !q || `${i.name} ${i.description} ${i.filename}`.toLowerCase().includes(q);
    });
    const html = shown.length ? shown.map((i) => {
      const ins = i.installed;
      const busy = job.state === "running" && job.id === i.id;
      const any = job.state === "running";
      /* „gespeichert", nicht „geladen": geladen heißt jetzt „läuft", das zeigt der Punkt (29.10.2026) */
      const state = ins ? (i.update ? `Update: ${esc(ins.version)} → ${esc(i.version)}` : `gespeichert · ${esc(ins.version)}`) : "";
      /* Kategorie und Datum stehen fest, der Dateiname dahinter wird vorne gekürzt (B-12, 08.12.2026) */
      const meta = [psCat(i.category), i.last_update ? `vom ${i.last_update}` : ""].filter(Boolean).join(" · ");
      const acts = (ins ? `<button class="btn pl-act" data-ps-start="${esc(i.id)}">${PL_SVG.play}Starten</button>` : "")
        + (!ins || i.update
          ? `<button class="btn ${ins ? "primary " : ""}pl-act" data-ps-install="${esc(i.id)}"${any ? " disabled" : ""}>${busy ? "lädt …" : ins ? "Aktualisieren" : "Herunterladen"}</button>`
          : "")
        + (ins ? `<button class="pl-trash" data-ps-del="${esc(i.id)}" title="Aus dem Ordner löschen" aria-label="${esc(i.name)} löschen" data-name="${esc(i.name)}"${busy ? " disabled" : ""}>${PL_SVG.trash}</button>` : "");
      return `<div class="pl-card ps-card${i.update ? " ps-upd" : ""}${ins ? " ps-mine" : ""}">
        <div class="pl-ico ps-ico">${esc((i.name.match(/[A-Za-z0-9]/g) || ["?"]).slice(0, 2).join("").toUpperCase())}${ins ? plDot(plFileLoaded(ins.filename)) : ""}</div>
        <div class="pl-info">
          <b class="pl-name pl-name-row" title="${esc(i.name)} ${esc(i.version)}"><span class="pl-nm" data-no-i18n>${esc(i.name)}</span><span class="pl-ver">${esc(i.version)}</span></b>
          ${state ? `<span class="${i.update ? "pl-badtxt" : "pl-live"}">${state}</span>` : i.name_taken ? `<span class="pl-badtxt">Eine Datei gleichen Namens liegt schon im Ordner</span>` : ""}
          <small class="ps-desc" data-no-i18n title="${esc(i.description)}">${esc(i.description)}</small>
          <small class="pl-path pl-row" title="${esc([meta, i.filename].filter(Boolean).join(" · "))}">${plRow(i.filename, meta, true)}</small>
        </div>
        <div class="pl-actions">${acts}</div>
      </div>`;
    }).join("") : `<p class="muted">Nichts in dieser Auswahl.</p>`;
    setHtml($("#ps-list"), html);
  };
  $("#ps-refresh").addEventListener("click", async () => {
    $("#ps-refresh").disabled = true;
    txt("#pl-count-store", "wird geladen …");
    await psPost({ action: "refresh" });
    if (!psRunning()) $("#ps-refresh").disabled = false;      /* also when the answer never came: the button must not stay locked */
  });
  $("#ps-q").addEventListener("input", (e) => { ps.q = e.target.value; psRender(); });
  $("#ps-cats").addEventListener("click", (e) => {
    const b = e.target.closest("[data-ps-cat]");
    if (!b) return;
    ps.cat = b.dataset.psCat;
    psRender();
  });
  $("#ps-job").addEventListener("click", (e) => { if (e.target.closest("[data-ps-cancel]")) psPost({ action: "cancel" }); });
  $("#ps-list").addEventListener("click", async (e) => {
    const ins = e.target.closest("[data-ps-install]"), st = e.target.closest("[data-ps-start]"), del = e.target.closest("[data-ps-del]");
    if (ins && !ins.disabled) {
      const body = { action: "install", id: ins.dataset.psInstall };
      ins.disabled = true;
      /* nothing started ("Abbrechen" at the question, a refusal): the button is free again; the list is drawn anew only when it changed
         (23.11.2026, at the Slim: it stayed grey until then) */
      if (!(await psPost(body)) && ins.isConnected) ins.disabled = false;
    } else if (st) {
      await psPost({ action: "start", id: st.dataset.psStart });
    } else if (del && !del.disabled) {
      if (!(await askDelete({ title: "Datei löschen?", items: [{ name: del.dataset.name || del.dataset.psDel, mono: true }],
                              notes: [`Ordner: ${PL_OWN_DIR}`] }))) return;
      del.disabled = true;
      await psPost({ action: "delete", id: del.dataset.psDel });
    }
  });

  const loadPayloadsPage = () => { loadPayloads(); loadPayloadFiles(); loadProfiles(); psLoad(1); };

  /* ── Emulatoren (09.12.2026) ─────────────────────────────────────────
     Der Katalog des ProsperoStore (emustore.c), Kategorie „emulators“. Ein Emulator kommt in den Ordner homebrew des gewählten Speicherorts,
     ShadowMountPlus legt dafür die Kachel auf dem Startbildschirm an. Starten geht von hier oder über die Kachel, Löschen von hier (die Kachel
     und der Ordner gehen weg). Die Seite fragt, solange sie offen ist und sich etwas ändern kann, alle zwei Sekunden. */
  const em = { data: null, q: "", timer: 0 };
  const EM_STATE = { downloading: "wird geladen …", unpacking: "wird entpackt …", queued: "wartet …", running: "läuft", error: "fehlgeschlagen",
                     pending: "Kachel wird angelegt …", deleting: "wird gelöscht …" };
  /* Größen bis in die GB: Emulatoren sind bis 1,5 GB groß, der freie Platz geht in die Hunderte */
  const emSize = (b) => (b >= 1073741824 ? `${num(b / 1073741824, 1)} GB` : plSize(b));
  const emBusy = (a) => a.state === "downloading" || a.state === "unpacking" || a.state === "queued";
  const emOnDrive = (a) => a.state === "ready" || a.state === "update" || a.state === "running" || a.state === "pending" || a.state === "deleting";
  const emLoad = async (mode) => {
    try { em.data = await api(`/api/v1/emu?refresh=${mode || 0}`, { timeoutMs: 60000 }); }
    catch (e) {
      em.data = em.data || null;
      txt("#em-count-store", "nicht verfügbar");
      setHtml($("#em-list"), `<p class="muted">${esc(e.message)}</p>`);
      $("#em-refresh").disabled = false;
      /* eine verlorene Antwort darf den Fortschritt nicht stehen lassen: gleich noch einmal fragen */
      clearTimeout(em.timer);
      if (state.page === "emulators" && !document.hidden) em.timer = setTimeout(() => emLoad(0), 4000);
      return;
    }
    emRender();
    emSync();
  };
  const emSync = () => {
    clearTimeout(em.timer);
    em.timer = 0;
    const apps = em.data && Array.isArray(em.data.apps) ? em.data.apps : [];
    const moving = (a) => emBusy(a) || a.state === "running" || a.state === "pending" || a.state === "deleting";
    if (state.page === "emulators" && !document.hidden && ((em.data && em.data.fetching) || apps.some(moving)))
      em.timer = setTimeout(() => emLoad(0), 2000);
    /* a deletion that was under way and is not any more: did it work? */
    const del = apps.find((a) => a.state === "deleting");
    if (del) em.deleting = del.name;
    else if (em.deleting) { const name = em.deleting; em.deleting = ""; emDeleted(name); }
  };
  const emDeleted = async (name) => {
    let j = null;
    try { j = await api("/api/v1/library/delete"); } catch { return; }
    if (j.state === "failed") toast(j.error || "Das Löschen ist gescheitert.", "error");
    else if (j.state === "done") toast(`„${name}“ ist gelöscht.`);
    loadGames();
  };
  const emPost = async (body) => {
    try {
      /* a deletion counts the folder first: like the game list's plan, two minutes at most */
      const r = await api("/api/v1/emu", { method: "POST", body: JSON.stringify(body), timeoutMs: body.action === "delete" ? 120000 : 60000 });
      if (r.message) toast(r.message);
      return true;
    } catch (e) {
      toast(e.message, "error");
      return false;
    } finally {
      await emLoad(0);
    }
  };
  /* „Starten“: die App sagt die Titel-ID, dann startet derselbe Weg wie bei jedem Spiel (library/launch): ein laufendes Spiel wird dabei beendet. */
  const emStart = async (id, btn) => {
    btn.disabled = true;
    try {
      const r = await api("/api/v1/emu", { method: "POST", body: JSON.stringify({ action: "start", id }) });
      if (r.launch) await gmLaunch(r.launch, btn, null, r.name);
      else { if (r.message) toast(r.message); btn.disabled = false; }
    } catch (e) {
      toast(e.message, "error");
      btn.disabled = false;
    }
    await emLoad(0);
  };
  const emCard = (a, anyBusy) => {
    const busy = emBusy(a);
    const mine = emOnDrive(a);
    const startable = a.state === "ready" || a.state === "update" || a.state === "running";
    const sb = a.sandbox === "leaves" ? `<span class="pl-badtxt em-sb" title="Laut Katalog verlässt dieser Emulator die Sandbox der Konsole">Sandbox</span>` : "";
    /* ein Ordner, den die App nicht selbst geladen hat, nennt nur seine contentVersion (00.007.001): neben der Katalogfassung sagte der Pfeil nichts */
    const had = /^\d\d\.\d{3}\.\d{3}$/.test(a.installed_version || "") ? "" : a.installed_version;
    const state = a.state === "update" ? `<span class="pl-badtxt">${had ? `Update: ${esc(had)} → ${esc(a.version)}` : `Update auf ${esc(a.version)}`}</span>`
      : a.state === "running" ? `<span class="pl-live">läuft</span>`
      : a.state === "ready" ? `<span class="pl-live">${a.installed_version ? `bereit · ${esc(a.installed_version)}` : "bereit"}</span>`
      : a.state === "pending" ? `<span class="pl-badtxt">${esc(EM_STATE.pending)}</span>`
      : a.state === "deleting" ? `<span class="pl-badtxt">${esc(a.error || EM_STATE.deleting)}</span>`
      : a.state === "error" ? `<span class="pl-badtxt">${esc(a.error || EM_STATE.error)}</span>`
      : busy ? `<span class="pl-badtxt">${esc(EM_STATE[a.state])}</span>` : "";
    /* ein Update, das scheiterte: der Emulator bleibt, wie er war, und die Karte sagt warum */
    const failed = a.error && (a.state === "ready" || a.state === "update") ? `<span class="pl-badtxt">${esc(a.error)}</span>` : "";
    /* Spiele oder Spielstände, die beim Update nicht mitkamen: die Karte sagt, wo sie liegen */
    const kept = a.left && !busy ? `<span class="pl-badtxt">Eigene Dateien liegen noch in ${esc(a.left)}.</span>` : "";
    /* gelöscht wird nur, was als Ordner da ist: ein als Paket installierter Titel bleibt, wie er ist */
    const removable = mine && a.state !== "deleting" && (a.path || a.state === "pending");
    const meta = [a.author, `Version ${a.version}`, emSize(a.size), a.drive].filter(Boolean).join(" · ");
    const acts = (startable ? `<button class="btn primary pl-act" data-em-start="${esc(a.id)}"${a.state === "running" ? " disabled" : ""}>${PL_SVG.play}Starten</button>` : "")
      + (a.state === "update" ? `<button class="btn pl-act" data-em-load="${esc(a.id)}"${anyBusy ? " disabled" : ""}>Aktualisieren</button>` : "")
      + (!mine && !busy ? `<button class="btn pl-act" data-em-load="${esc(a.id)}"${anyBusy ? " disabled" : ""}>Herunterladen</button>` : "")
      + (busy ? `<button class="btn pl-act" data-em-cancel="${esc(a.id)}">Abbrechen</button>` : "")
      + (removable ? `<button class="pl-trash" data-em-del="${esc(a.id)}" data-name="${esc(a.name)}" data-path="${esc(a.path || "")}" title="Löschen" aria-label="${esc(a.name)} löschen"${a.state === "running" ? " disabled" : ""}>${PL_SVG.trash}</button>` : "");
    const bar = busy ? `<div class="cp-bar em-bar" role="progressbar" aria-label="Fortschritt" aria-valuemin="0" aria-valuemax="100" aria-valuenow="${Math.round(a.progress * 100)}"><div style="width:${Math.round(a.progress * 100)}%"></div></div>` : "";
    return `<div class="pl-card ps-card em-card${a.state === "update" ? " ps-upd" : ""}${mine ? " ps-mine" : ""}${busy ? " em-busy" : ""}">
      <div class="pl-ico ps-ico em-ico"><img src="/api/v1/emu/icon?id=${esc(a.id)}" alt="" width="44" height="44" loading="lazy">${esc((a.name.match(/[A-Za-z0-9]/g) || ["?"]).slice(0, 2).join("").toUpperCase())}</div>
      <div class="pl-info">
        <b class="pl-name pl-name-row" title="${esc(a.name)} ${esc(a.version)}"><span class="pl-nm" data-no-i18n>${esc(a.name)}</span><span class="pl-ver">${esc(a.version)}</span>${sb}</b>
        ${state}${failed}${kept}
        <small class="ps-desc" data-no-i18n title="${esc(a.description)}">${esc(a.description)}</small>
        <small class="pl-path" title="${esc(meta)}" data-no-i18n>${esc(meta)}</small>
        ${bar}
      </div>
      <div class="pl-actions">${acts}</div>
    </div>`;
  };
  const emRender = () => {
    const d = em.data;
    if (!d) return;
    const apps = Array.isArray(d.apps) ? d.apps : [];
    const err = $("#em-err");
    err.hidden = !d.error;
    err.textContent = d.error || "";
    $("#em-refresh").disabled = !!d.fetching;
    /* Speicherort: die Auswahl nur neu schreiben, wenn sich die Liste geändert hat (sonst klappt ein offenes Menü zu) */
    const sel = $("#em-place");
    const places = Array.isArray(d.places) ? d.places : [];
    const sig = JSON.stringify(places.map((p) => [p.id, p.name, emSize(p.free)])) + d.place;
    if (sel.__sig !== sig) {
      sel.__sig = sig;
      sel.innerHTML = places.map((p) => `<option value="${esc(p.id)}"${p.id === d.place ? " selected" : ""}>${esc(p.name)} · ${emSize(p.free)} frei</option>`).join("");
    }
    const any = apps.some(emBusy);
    const isMine = (a) => emOnDrive(a) || emBusy(a);
    const mine = apps.filter(isMine);
    const rest = apps.filter((a) => !isMine(a));
    const upd = apps.filter((a) => a.state === "update").length;
    txt("#em-count-mine", [plCount(mine.length, "Emulator", "Emulatoren"), upd ? `${upd} mit Update` : ""].filter(Boolean).join(" · "));
    const age = d.offline ? "Katalog nicht erreichbar, der letzte wird gezeigt" : d.catalog_date ? `Katalog vom ${d.catalog_date}` : "";
    txt("#em-count-store", d.loaded ? [plCount(rest.length, "Emulator", "Emulatoren"), age].filter(Boolean).join(" · ") : "noch nicht gelesen");
    $("#em-tools").hidden = !d.loaded;
    setHtml($("#em-mine"), mine.length ? mine.map((a) => emCard(a, any)).join("")
      : `<p class="muted">Noch nichts geladen. Wähle unten einen Emulator und drücke „Herunterladen“.</p>`);
    if (!d.loaded) {
      setHtml($("#em-list"), `<p class="muted">${d.error && !d.fetching ? "Der Katalog ließ sich nicht lesen." : "Der Katalog wird gelesen …"}</p>`);
      return;
    }
    const q = em.q.trim().toLowerCase();
    const shown = rest.filter((a) => !q || `${a.name} ${a.description} ${a.author}`.toLowerCase().includes(q));
    setHtml($("#em-list"), shown.length ? shown.map((a) => emCard(a, any)).join("") : `<p class="muted">Nichts in dieser Auswahl.</p>`);
  };
  $("#em-refresh").addEventListener("click", async () => {
    $("#em-refresh").disabled = true;
    await emPost({ action: "refresh" });
  });
  $("#em-place").addEventListener("change", (e) => emPost({ action: "place", id: e.target.value }));
  $("#em-q").addEventListener("input", (e) => { em.q = e.target.value; emRender(); });
  $("#page-emulators").addEventListener("error", (e) => { if (e.target && e.target.tagName === "IMG") e.target.remove(); }, true);   /* ohne Bild bleiben die Buchstaben */
  $("#page-emulators").addEventListener("click", async (e) => {
    const b = e.target.closest("[data-em-start],[data-em-load],[data-em-cancel],[data-em-del]");
    if (!b || b.disabled) return;
    if (b.dataset.emStart) await emStart(b.dataset.emStart, b);
    else if (b.dataset.emLoad) {
      b.disabled = true;
      /* abgelehnt: die Karten bleiben gleich und werden nicht neu geschrieben, der Knopf muss selbst wieder frei werden */
      if (!(await emPost({ action: "load", id: b.dataset.emLoad }))) b.disabled = false;
    }
    else if (b.dataset.emCancel) await emPost({ action: "cancel", id: b.dataset.emCancel });
    else if (b.dataset.emDel) {
      const items = [{ name: b.dataset.name }];
      if (b.dataset.path) items.push({ name: b.dataset.path, mono: true });
      if (!(await askDelete({ title: "Emulator löschen?", items,
                              notes: ["Die Kachel verschwindet vom Startbildschirm.", "Der Ordner des Emulators geht weg, mit allem darin.",
                                      "Auch Spiele und Spielstände, die dort liegen.", "Was in anderen Ordnern liegt, bleibt."] }))) return;
      await emPost({ action: "delete", id: b.dataset.emDel });
    }
  });
  const loadEmulatorsPage = () => emLoad(1);

  const plPost = (route, body, timeoutMs) =>
    api(`/api/v1/payload-files/${route}`, { method: "POST", body: JSON.stringify(body), timeoutMs });
  const plBody = (b) => ({
    source: b.dataset.src || "internal", mount: b.dataset.mount || "",
    dir: b.dataset.dir || "", name: b.dataset.name
  });

  /* Der Knopf bleibt kurz gesperrt: Ein Doppelklick soll nicht zweimal
     starten (die Konsole weist den zweiten ohnehin ab). */
  const plStart = async (b) => {
    const label = b.innerHTML;
    b.disabled = true;
    b.textContent = "Wird gesendet …";
    try {
      const r = await plPost("start", plBody(b), 70000);
      const first = String(r.output || "").split("\n").map((x) => x.trim()).filter(Boolean)[0];
      toast(`„${b.dataset.name}“ gesendet (${plSize(r.bytes)}).${first ? ` Antwort: ${first.slice(0, 120)}` : ""}`);
      /* Ein Payload, das dauerhaft läuft, steht gleich in der Liste oben. */
      setTimeout(() => loadPayloads(), 1500);
      setTimeout(() => loadPayloads(), 5000);
    } catch (e) {
      /* Startet das Payload diese App selbst neu, reißt die Verbindung ab,
         bevor die Antwort kommt — das ist kein Fehlschlag. */
      if (e && e.network) toast("Die Verbindung wurde unterbrochen — möglicherweise hat sich die App selbst neu gestartet.");
      else toast(e.message, "error");
    } finally {
      setTimeout(() => { b.innerHTML = label; b.disabled = false; }, 2500);
    }
  };

  const plCopy = async (b) => {
    const label = b.innerHTML;
    /* Den Namen gibt es intern schon: erst fragen (Größe und Datum beider Fassungen, Profile, läuft gerade), dann mit „replace“ kopieren. */
    const replace = b.dataset.replace === "1";
    if (replace && !(await plAskReplace({ name: b.dataset.name, size: Number(b.dataset.size) || 0, lastModified: (Number(b.dataset.mtime) || 0) * 1000 },
                                        b.dataset.label || b.dataset.mount))) return;
    b.disabled = true;
    b.textContent = replace ? "Wird ersetzt …" : "Wird kopiert …";
    try {
      const body = plBody(b);
      if (replace) body.replace = true;
      const r = await plPost("copy", body, 130000);
      toast(r.replaced ? `„${b.dataset.name}“ im internen Speicher ersetzt (${plSize(r.bytes)}).`
        : `„${b.dataset.name}“ liegt jetzt im internen Speicher (${plSize(r.bytes)}).`);
      await loadPayloadFiles(true);
    } catch (e) {
      toast(e.message, "error");
      b.innerHTML = label;
      b.disabled = false;
    }
  };


  /* ── Payload-Profile ─────────────────────────────────────────────────
     Eine Abfolge aus .elf-Dateinamen (Ordner der Konsole) und Pausen „!ms".
     Die Seite schickt das ganze Dokument; payprofiles.c prüft es noch einmal.
     Idee: ps5-payload-manager (itsPLK), hier neu gebaut. */
  let plProf = { startup: "", profiles: [] };
  let plInternal = [];
  let plEdit = null;            /* { id, name, items[], isNew } */
  let plRunTimer = 0;

  const plNewId = () => `p${Date.now().toString(36)}${Math.floor(Math.random() * 1296).toString(36)}`;
  const plIsDelay = (it) => it.charAt(0) === "!";
  const plDelayTxt = (it) => {
    const ms = Number(it.slice(1));
    return ms >= 1000 ? `${num(ms / 1000, ms % 1000 ? 1 : 0)} s Pause` : `${ms} ms Pause`;
  };
  const plSummary = (items) => {
    const files = items.filter((i) => !plIsDelay(i));
    if (!files.length) return "leer";
    const names = files.slice(0, 3).map((n) => plTitle(n)).join(" → ");
    return files.length > 3 ? `${names} → … (${files.length} Payloads)` : names;
  };

  const plProfSave = async (doc) => {
    const r = await api("/api/v1/payload-profiles", { method: "POST", body: JSON.stringify(doc) });
    plProf = { startup: r.startup || "", profiles: Array.isArray(r.profiles) ? r.profiles : [] };
    plRenderProfiles();
  };

  const plRenderProfiles = () => {
    const list = plProf.profiles;
    txt("#pl-count-prof", plCount(list.length, "Profil", "Profile"));
    const box = $("#pl-prof-list");
    if (!box) return;
    const running = plRunState && plRunState.running;
    box.innerHTML = list.length ? list.map((p) => {
      const isStart = p.id === plProf.startup;
      return `
      <div class="pl-card pl-prof${isStart ? " is-startup" : ""}">
        <div class="pl-ico">${PL_SVG.box}</div>
        <div class="pl-info">
          <b class="pl-name" title="${esc(p.name)}">${esc(p.name)}</b>
          ${isStart ? `<span class="pl-startup-tag">Startprofil</span>` : ""}
          <small class="pl-path" title="${esc(plSummary(p.items))}">${esc(plSummary(p.items))}</small>
        </div>
        <div class="pl-actions">
          <button class="btn primary pl-act" data-pp-run="${esc(p.id)}"${running || !p.items.some((i) => !plIsDelay(i)) ? " disabled" : ""}>${PL_SVG.play}Ausführen</button>
          <button class="btn pl-act pl-ib" data-pp-edit="${esc(p.id)}" title="Bearbeiten">${PL_SVG.edit}<span class="pl-sr">Bearbeiten</span></button>
          <button class="btn pl-act pl-ib${isStart ? " on" : ""}" data-pp-startup="${esc(p.id)}" title="${isStart ? "Das Startprofil wird beim Start der App nicht mehr ausgeführt." : "Dieses Profil führt die App nach jedem Start von selbst aus."}">${PL_SVG.star}<span class="pl-sr">${isStart ? "Startprofil aufheben" : "Als Startprofil"}</span></button>
        </div>
      </div>`;
    }).join("") : `<p class="muted">Noch kein Profil. „Neues Profil“ legt eines an; dort lassen sich auch Payloads vom PC importieren.</p>`;
  };

  let plRunState = null;
  const plRenderRun = (d) => {
    plRunState = d;
    const box = $("#pl-prof-run");
    if (!box) return;
    const res = Array.isArray(d.results) ? d.results : [];
    if (!d.running && !res.length) { box.classList.add("is-hidden"); return; }
    box.classList.remove("is-hidden");
    const head = d.running
      ? `„${esc(d.name)}“ läuft: Schritt ${esc(d.step)} von ${esc(d.total)}${d.startup ? " (Startprofil)" : ""}`
      : `„${esc(d.name)}“ ist fertig.`;
    box.innerHTML = `<p><b>${head}</b>${d.running ? ` <button class="btn pl-act" data-pp-stop type="button">Anhalten</button>` : ""}</p>`
      + (res.length ? `<ul>${res.map((r) => `<li class="${r.ok ? "ok" : "bad"}">${esc(plIsDelay(r.item) ? plDelayTxt(r.item) : r.item)} – ${esc(r.msg)}</li>`).join("")}</ul>` : "");
    plRenderProfiles();
  };
  const plPollRun = async () => {
    clearTimeout(plRunTimer);
    plRunTimer = 0;
    let d;
    try { d = await api("/api/v1/payload-profiles/status"); }
    catch {      /* eine verlorene Antwort hält die Anzeige eines laufenden Profils nicht an (Prüfrunde 16.12.2026) */
      if (plRunState && plRunState.running && state.page === "payloads") plRunTimer = setTimeout(plPollRun, 3000);
      return;
    }
    plRenderRun(d);
    if (d.running) plRunTimer = setTimeout(plPollRun, 1200);
  };

  const loadProfiles = async () => {
    let d;
    try { d = await api("/api/v1/payload-profiles"); } catch { return; }
    plProf = { startup: d.startup || "", profiles: Array.isArray(d.profiles) ? d.profiles : [] };
    plRenderProfiles();
    plPollRun();
  };

  /* Editor */
  const plRenderEdit = () => {
    const box = $("#pl-prof-edit");
    if (!box) return;
    if (!plEdit) { box.classList.add("is-hidden"); box.innerHTML = ""; return; }
    box.classList.remove("is-hidden");
    const have = new Set(plEdit.items.filter((i) => !plIsDelay(i)).map((i) => i.toLowerCase()));
    const opts = plInternal.filter((f) => f.valid && !have.has(f.name.toLowerCase()))
      .map((f) => `<option value="${esc(f.name)}">${esc(plTitle(f.name))}</option>`).join("");
    const rows = plEdit.items.map((it, i) => {
      const missing = !plIsDelay(it) && !plInternal.some((f) => f.name.toLowerCase() === it.toLowerCase());
      return `<li class="pl-ed-row${missing ? " bad" : ""}">
        <span class="pl-ed-n">${i + 1}</span>
        <span class="pl-ed-t">${plIsDelay(it)
          ? `<input type="number" min="1" max="600000" step="100" value="${esc(it.slice(1))}" data-pp-delay="${i}" aria-label="Pause in Millisekunden"> ms Pause`
          : `${esc(plTitle(it))}${missing ? ` <em>(Datei fehlt im Ordner)</em>` : ""}`}</span>
        <button class="btn pl-mini" data-pp-up="${i}" title="Nach oben"${i === 0 ? " disabled" : ""}>↑</button>
        <button class="btn pl-mini" data-pp-down="${i}" title="Nach unten"${i === plEdit.items.length - 1 ? " disabled" : ""}>↓</button>
        <button class="btn pl-mini" data-pp-del="${i}" title="Entfernen">✕</button>
      </li>`;
    }).join("");
    box.innerHTML = `
      <h4>${plEdit.isNew ? "Neues Profil" : "Profil bearbeiten"}</h4>
      <label class="pl-ed-name">Name <input type="text" id="pl-ed-name" maxlength="60" value="${esc(plEdit.name)}"></label>
      <ol class="pl-ed-list">${rows || `<li class="muted">Noch keine Einträge. Unten Payloads hinzufügen oder importieren.</li>`}</ol>
      <div class="pl-ed-add">
        <select id="pl-ed-pick" aria-label="Payload hinzufügen"${opts ? "" : " disabled"}><option value="">${opts ? "Payload aus dem Ordner wählen …" : "Keine weiteren Payloads im Ordner"}</option>${opts}</select>
        <button class="btn" data-pp-add type="button"${opts ? "" : " disabled"}>Hinzufügen</button>
        <button class="btn" data-pp-pause type="button">Pause einfügen</button>
        <label class="btn" for="pl-ed-import" tabindex="0" role="button">Vom PC importieren und hinzufügen</label>
        <input type="file" id="pl-ed-import" accept=".elf" multiple hidden>
      </div>
      <div class="pl-ed-foot">
        <button class="btn primary" data-pp-save type="button">Speichern</button>
        <button class="btn ghost" data-pp-cancel type="button">Abbrechen</button>
        ${plEdit.isNew ? "" : `<button class="btn pl-ed-delete" data-pp-remove type="button">Profil löschen</button>`}
      </div>`;
  };

  /* Eine Datei in den Ordner der Konsole laden (derselbe Weg wie auf der Seite „Dateien“). conflict "replace": über die vorhandene
     schreiben (die Konsole schreibt daneben und benennt um: die alte Datei bleibt ganz, bis die neue vollständig da ist). */
  const plUpload = (file, dir, conflict) => new Promise((resolve, reject) => {
    const x = new XMLHttpRequest();
    x.onload = () => {
      let d = null;
      try { d = JSON.parse(x.responseText); } catch { /* keine Antwort */ }
      if (x.status === 200 && d && d.ok) resolve("neu");
      else if (x.status === 409 && d && d.code === "exists") resolve("vorhanden");
      else reject(new Error((d && d.message) || `HTTP ${x.status}`));
    };
    x.onerror = () => reject(new Error("Die Verbindung brach ab."));
    x.open("POST", `/api/v1/files/upload?path=${encodeURIComponent(dir)}&name=${encodeURIComponent(file.name)}${conflict ? `&conflict=${conflict}` : ""}`);
    x.send(file);
  });

  /* Gibt es den Namen im Ordner schon? Die Konsole sagt es, bevor etwas gesendet wird (upload/ready). Eine andere Ablehnung (kein Platz,
     ein Ordner dieses Namens, die Konsole schreibt gerade) wirft; ohne Antwort zeigt es erst das Hochladen selbst. */
  const plNameTaken = async (file, dir) => {
    try {
      await api(`/api/v1/files/upload/ready?path=${encodeURIComponent(dir)}&name=${encodeURIComponent(file.name)}&size=${file.size || 0}`, { timeoutMs: 15000 });
      return false;
    } catch (e) {
      if (e.code === "exists" && !(e.data && e.data.is_dir)) return true;
      if (e.code) throw e;
      return false;
    }
  };

  /* Ob die Datei ein ELF ist, das ein Lader dieser Konsole starten kann: "" oder der Grund. Dieselbe Prüfung wie die der Konsole
     (payloads.c, check_header). Gefragt wird sie nur vor dem Ersetzen: Ein kaputter Download soll keinen Payload überschreiben, der läuft. */
  const plElfWhy = (file) => new Promise((resolve) => {
    const rd = new FileReader();
    rd.onerror = () => resolve("nicht lesbar");
    rd.onload = () => {
      const h = new Uint8Array(rd.result);
      if (h.length < 64) { resolve("zu klein für ein ELF"); return; }
      if (h[0] !== 0x7f || h[1] !== 0x45 || h[2] !== 0x4c || h[3] !== 0x46) { resolve("kein ELF (falscher Anfang)"); return; }
      if (h[4] !== 2 || h[5] !== 1) { resolve("kein 64-Bit-ELF für die PS5"); return; }
      if ((h[18] | (h[19] << 8)) !== 62) { resolve("für einen anderen Prozessor gebaut"); return; }
      const type = h[16] | (h[17] << 8);
      resolve(type === 2 || type === 3 ? "" : "kein ausführbares ELF");
    };
    rd.readAsArrayBuffer(file.slice(0, 64));
  });

  /* „Payload ersetzen?“ (05.12.2026, Wunsch des Users): Eine neuere Fassung eines Payloads ließ sich nicht importieren, weil der Name
     vergeben war; man musste sie über den Dateimanager in den Ordner legen. Die Frage nennt beide Dateien und sagt, was an der alten hängt. */
  /* file: { name, size, lastModified (ms) } – eine Datei vom PC oder eine von einem USB-Laufwerk (dann nennt `from` das Laufwerk). */
  const plAskReplace = (file, from) => {
    const low = file.name.toLowerCase();
    const old = plInternal.find((f) => String(f.name || "").toLowerCase() === low);
    const when = (ms) => (ms > 0 ? new Date(ms).toLocaleString(LOCALE, { dateStyle: "short", timeStyle: "short" }) : "");
    /* auf eine Stelle genau: zwei Fassungen eines Payloads sind oft fast gleich groß */
    const mb = (b) => (b >= 1048576 ? `${(b / 1048576).toLocaleString(LOCALE, { minimumFractionDigits: 1, maximumFractionDigits: 1 })} MB` : `${Math.max(1, Math.round(b / 1024))} KB`);
    const line = (size, ms) => [mb(size || 0), when(ms)].filter(Boolean).join(" · ");
    const used = (plProf.profiles || []).filter((p) => (p.items || []).some((it) => !plIsDelay(it) && it.toLowerCase() === low))
      .map((p) => `„${p.name || p.id}“`).join(", ");
    const paras = [`„${file.name}“ gibt es im Payload-Ordner schon.`];
    if (old) paras.push(`Vorhanden: ${line(old.size, old.mtime * 1000)}`);
    paras.push(from ? `Neu von ${from}: ${line(file.size, file.lastModified)}` : `Neu: ${line(file.size, file.lastModified)}`);
    if (used) paras.push(`Profile mit diesem Payload (${used}) starten danach die neue Fassung.`);
    if (plFileLoaded(file.name)) paras.push("Der Payload läuft gerade. Er läuft unverändert weiter; die neue Fassung gilt ab seinem nächsten Start.");
    paras.push("Die vorhandene Datei wird überschrieben. Das lässt sich nicht rückgängig machen.");
    return askYesNo({ title: "Payload ersetzen?", paras, yes: "Ersetzen", no: "Vorhandene behalten", danger: true });
  };

  const plImport = async (files) => {
    const dir = ($("#pl-dir") && $("#pl-dir").textContent) || "/data/PS5-Cooling-Center/payloads";
    const added = [];
    for (const f of files) {
      if (!/\.elf$/i.test(f.name)) { toast(`„${f.name}“ ist keine .elf-Datei.`, "error"); continue; }
      /* nur anders geschrieben („Tool.elf“ neben „tool.elf“): an der Konsole eine zweite Datei, die die Profile nicht auseinanderhalten –
         gesperrt wie beim Kopieren vom Stick (Prüfung 08.12.2026, U-12) */
      const twin = (plInternal || []).find((x) => String(x.name || "").toLowerCase() === f.name.toLowerCase() && x.name !== f.name);
      if (twin) { toast(`„${f.name}“ gibt es schon als „${twin.name}“. Bitte die Datei vorher gleich benennen.`, "error"); continue; }
      try {
        let taken = await plNameTaken(f, dir);          /* erst fragen, dann senden */
        for (;;) {
          let conflict = "";
          if (taken) {
            const why = await plElfWhy(f);
            if (why) { toast(`„${f.name}“ ist kein startbarer Payload: ${why}. Die vorhandene Datei bleibt.`, "error"); added.push(f.name); break; }
            if (!(await plAskReplace(f))) { toast(`„${f.name}“ gab es schon; die vorhandene Datei bleibt.`); added.push(f.name); break; }
            conflict = "replace";
          }
          const r = await plUpload(f, dir, conflict);
          if (r === "vorhanden") { taken = true; continue; }     /* der Name wurde vergeben, während die Datei unterwegs war */
          toast(conflict ? `„${f.name}“ ersetzt.` : `„${f.name}“ importiert.`);
          added.push(f.name);
          break;
        }
      } catch (e) { toast(`„${f.name}“: ${e.message}`, "error"); }
    }
    await loadPayloadFiles(true);
    return added;
  };

  const plEditSync = () => {
    if (!plEdit) return;
    const n = $("#pl-ed-name");
    if (n) plEdit.name = n.value;
    $$("#pl-prof-edit [data-pp-delay]").forEach((i) => {
      const v = Math.max(1, Math.min(600000, Math.round(Number(i.value) || 1000)));
      plEdit.items[Number(i.dataset.ppDelay)] = `!${v}`;
    });
  };

  const plDoc = (list) => ({ startup: plProf.startup, profiles: list });

  const plNewProfile = () => {
    plEdit = { id: plNewId(), name: "", items: [], isNew: true };
    plRenderEdit();
    const n = $("#pl-ed-name"); if (n) n.focus();
  };

  const wireProfiles = () => {
    const sec = $("#pl-prof-list") && $("#pl-prof-list").closest(".pl-sec");
    if (!sec) return;
    /* „Neues Profil“ steht seit 09.10.2026 in der Kachel oben, rechts neben „Aktualisieren“, also außerhalb dieses Abschnitts */
    const newBtn = $("#pl-prof-new");
    if (newBtn) newBtn.addEventListener("click", plNewProfile);
    sec.addEventListener("click", async (e) => {
      const b = e.target.closest("button");
      if (!b || b.disabled) return;
      const d = b.dataset;
      try {
        if (d.ppRun !== undefined) {
          await api("/api/v1/payload-profiles/run", { method: "POST", body: JSON.stringify({ id: d.ppRun }) });
          toast("Profil wird ausgeführt.");
          plPollRun();
        } else if (b.hasAttribute("data-pp-stop")) {
          await api("/api/v1/payload-profiles/stop", { method: "POST", body: "{}" });
          toast("Das Profil wird nach dem laufenden Schritt angehalten.");
        } else if (d.ppEdit !== undefined) {
          const p = plProf.profiles.find((x) => x.id === d.ppEdit);
          if (p) { plEdit = { id: p.id, name: p.name, items: p.items.slice(), isNew: false }; plRenderEdit(); }
        } else if (d.ppStartup !== undefined) {
          const off = plProf.startup === d.ppStartup;
          await plProfSave({ startup: off ? "" : d.ppStartup, profiles: plProf.profiles });
          toast(off ? "Kein Startprofil mehr." : "Startprofil gesetzt: Es läuft nach jedem Start der App.");
        } else if (plEdit) {
          plEditSync();
          if (d.ppUp !== undefined || d.ppDown !== undefined) {
            const i = Number(d.ppUp !== undefined ? d.ppUp : d.ppDown), j = d.ppUp !== undefined ? i - 1 : i + 1;
            if (j >= 0 && j < plEdit.items.length) [plEdit.items[i], plEdit.items[j]] = [plEdit.items[j], plEdit.items[i]];
            plRenderEdit();
          } else if (d.ppDel !== undefined) {
            plEdit.items.splice(Number(d.ppDel), 1);
            plRenderEdit();
          } else if (b.hasAttribute("data-pp-add")) {
            const v = $("#pl-ed-pick").value;
            if (v && plEdit.items.length < 64) plEdit.items.push(v);
            plRenderEdit();
          } else if (b.hasAttribute("data-pp-pause")) {
            if (plEdit.items.length < 64) plEdit.items.push("!2000");
            plRenderEdit();
          } else if (b.hasAttribute("data-pp-cancel")) {
            plEdit = null;
            plRenderEdit();
          } else if (b.hasAttribute("data-pp-save")) {
            const name = plEdit.name.trim();
            if (!name) { toast("Das Profil braucht einen Namen.", "error"); return; }
            const entry = { id: plEdit.id, name, items: plEdit.items };
            const list = plEdit.isNew ? plProf.profiles.concat([entry])
              : plProf.profiles.map((x) => (x.id === entry.id ? entry : x));
            await plProfSave(plDoc(list));
            toast(`Profil „${name}“ gespeichert.`);
            plEdit = null;
            plRenderEdit();
          } else if (b.hasAttribute("data-pp-remove")) {
            plEditSync();
            if (!(await askDelete({ title: "Profil löschen?", items: [{ name: plEdit.name.trim() || plEdit.id,
                                                                         info: `${plEdit.items.length} ${plEdit.items.length === 1 ? "Eintrag" : "Einträge"}` }] }))) return;
            const id = plEdit.id;
            const startup = plProf.startup === id ? "" : plProf.startup;
            await plProfSave({ startup, profiles: plProf.profiles.filter((x) => x.id !== id) });
            toast("Profil gelöscht.");
            plEdit = null;
            plRenderEdit();
          }
        }
      } catch (err) { toast(err.message, "error"); }
    });
    sec.addEventListener("change", async (e) => {
      const t = e.target;
      if (t.id === "pl-ed-import" && t.files && t.files.length && plEdit) {
        plEditSync();
        const added = await plImport(Array.from(t.files));
        t.value = "";
        added.forEach((n) => { if (plEdit && plEdit.items.length < 64 && !plEdit.items.includes(n)) plEdit.items.push(n); });
        plRenderEdit();
      }
    });
    /* „Neues Profil“, „Profile sichern“ und „Profile laden“ stehen seit 09.10.2026 in der Kachel oben (außerhalb dieses Abschnitts) */
    const expBtn = $("#pl-prof-export");
    if (expBtn) expBtn.addEventListener("click", () => {
      const blob = new Blob([JSON.stringify(plProf, null, 2)], { type: "application/json" });
      const a = document.createElement("a");
      a.href = URL.createObjectURL(blob);
      a.download = "payload-profile.json";
      a.click();
      setTimeout(() => URL.revokeObjectURL(a.href), 2000);
    });
    const impFile = $("#pl-prof-import-file");
    if (impFile) impFile.addEventListener("change", async () => {
      const t = impFile;
      if (!(t.files && t.files[0])) return;
      try {
        const doc = JSON.parse(await t.files[0].text());
        const profiles = Array.isArray(doc.profiles) ? doc.profiles : [];
        const known = new Set(plProf.profiles.map((p) => p.id));
        const merged = plProf.profiles.slice();
        profiles.forEach((p) => {
          const q = { id: known.has(p.id) ? plNewId() : p.id, name: p.name, items: p.items };
          known.add(q.id);
          merged.push(q);
        });
        await plProfSave({ startup: plProf.startup, profiles: merged });
        toast(`${plCount(profiles.length, "Profil", "Profile")} geladen.`);
      } catch (err) { toast(`Die Datei ließ sich nicht laden: ${err.message}`, "error"); }
      t.value = "";
    });
  };

  const wirePayloads = () => {
    const page = $("#page-payloads");
    if (!page) return;
    page.addEventListener("click", (e) => {
      const b = e.target.closest("button");
      if (!b || b.disabled || !page.contains(b)) return;
      if (b.hasAttribute("data-pl-start")) plStart(b);
      else if (b.hasAttribute("data-pl-copy")) plCopy(b);
    });
    wireProfiles();
    const imp = $("#pl-import-file");
    if (imp) imp.addEventListener("change", async () => {
      if (imp.files && imp.files.length) await plImport(Array.from(imp.files));
      imp.value = "";
    });
    /* Ziehen und Ablegen (11.12.2026, Vorschlag eines Nutzers): ELF-Dateien vom PC auf „Gespeicherte Payloads“ ziehen – derselbe Weg wie
       „Vom PC importieren“ (Rückfrage beim Ersetzen, Prüfung des Namens). Ordner tragen keine Dateien mit; sie werden genannt und übergangen. */
    const plDrop = $("#pl-sec-stored");
    if (plDrop) {
      const files = (e) => !!e.dataTransfer && [...(e.dataTransfer.types || [])].includes("Files");
      plDrop.addEventListener("dragover", (e) => { if (!files(e)) return; e.preventDefault(); e.dataTransfer.dropEffect = "copy"; plDrop.classList.add("drop"); });
      plDrop.addEventListener("dragleave", (e) => { if (!plDrop.contains(e.relatedTarget)) plDrop.classList.remove("drop"); });
      plDrop.addEventListener("drop", async (e) => {
        plDrop.classList.remove("drop");
        const dt = e.dataTransfer;
        if (!dt || !dt.files.length) return;
        e.preventDefault();
        const dirs = [...(dt.items || [])].map((i) => i.webkitGetAsEntry && i.webkitGetAsEntry()).filter((en) => en && en.isDirectory).map((en) => en.name);
        if (dirs.length) toast(`Ordner lassen sich hier nicht ablegen: ${dirs.join(", ")}. Bitte die ELF-Dateien selbst ziehen.`, "error");
        const list = Array.from(dt.files).filter((f) => !dirs.includes(f.name));
        if (list.length) await plImport(list);
      });
    }
    const refresh = $("#pl-refresh");
    if (refresh) refresh.addEventListener("click", async () => {
      refresh.disabled = true;
      try { await Promise.all([loadPayloads(true), loadPayloadFiles(true)]); }
      finally { refresh.disabled = false; }
    });
  };

  /* ── Kühlleistung über die Zeit ─────────────────────────────────── */

  const healthDate = (ms) => {
    if (!(ms > 0)) return "";
    const d = new Date(ms);
    return `${String(d.getDate()).padStart(2, "0")}.${String(d.getMonth() + 1).padStart(2, "0")}.${d.getFullYear()}`;
  };

  /* Verglichen werden nur Wochen unter den Einstellungen, die jetzt gelten (Einstellungs-Stempel, thermalog.c);
     ändert man Zieltemperatur, Modus oder Lüfterkurve, beginnt der Vergleich von vorn. */
  const loadHealth = async () => {
    const box = $("#health-box");
    if (!box) return;
    let d;
    try { d = await api("/api/v1/cooling-health"); } catch { return; }
    const since = healthDate(d.since_ms);

    if (!d.verdict_ready && d.needs_risky) {
      /* ohne Risikotelemetrie keine Auslastung, ohne Auslastung zählt keine Woche (Prüfung 30.11.2026) */
      box.innerHTML = `<p class="muted">Der Vergleich braucht die Auslastung der CPU, und die liefert nur die Risikotelemetrie (System → Zusatzabfragen). Sie ist aus; solange sammelt die App hierfür nichts.</p>`;
      box.className = "";
      return;
    }
    if (!d.verdict_ready) {
      const w = d.weeks_usable || 0;
      if (d.older_weeks > 0 || since) {
        /* Ehrlich sagen, warum es von vorn zählt, statt ein Urteil aus nicht vergleichbaren Wochen zu fällen. */
        box.innerHTML = `
          <div class="hero-copy" style="margin-bottom:10px">
            <h3 class="sub-head" style="margin-top:0">Vergleich neu gestartet</h3>
            <p class="muted">Die Einstellungen der Lüftersteuerung wurden am <b>${since}</b> geändert oder der Vergleich wurde neu begonnen.
              Mit anderen Einstellungen sind die Temperaturen nicht vergleichbar. Die App zählt deshalb neu:
              <b>${w} von 4</b> Wochen seit dem Neustart.</p>
          </div>
          <div class="kv-grid">
            <div><span>Vergleich seit</span><b>${since}</b></div>
            <div><span>Wochen erfasst</span><b>${w} von 4</b></div>
          </div>`;
        box.className = "";
        return;
      }
      box.innerHTML = `<p class="muted">Noch keine Aussage möglich —
        <b>${w} von 4</b> benötigten Wochen erfasst. Die App zählt nur
        Zeiten mit vergleichbarer Last und Drehzahl; gelegentliches Spielen
        reicht, es dauert nur.</p>`;
      return;
    }

    const dl = d.delta_c;
    let cls, title, text;
    if (dl >= 5) {
      cls = "hot"; title = "Wärmer als in den ersten Wochen";
      text = `Seit dem ${since} läuft die Konsole bei gleicher Last, Drehzahl und gleichen Einstellungen <b>${num(dl, 1)} °C wärmer</b>.
              Mögliche Ursachen: Staub im Lüfter oder in den Kühlrippen, trockene Wärmeleitpaste oder ein wärmerer Raum.
              Ein Hinweis, kein Beweis.`;
    } else if (dl >= 2) {
      cls = "warn"; title = "Etwas wärmer als in den ersten Wochen";
      text = `Seit dem ${since} <b>${num(dl, 1)} °C wärmer</b>, bei gleicher Last, Drehzahl und gleichen Einstellungen.
              Noch unkritisch — im Auge behalten.`;
    } else if (dl <= -2) {
      cls = "ok"; title = "Kühler als in den ersten Wochen";
      text = `Seit dem ${since} <b>${num(Math.abs(dl), 1)} °C kühler</b>, bei gleichen Einstellungen.
              Nach einer Reinigung oder in einem kühleren Raum zu erwarten.`;
    } else {
      cls = "ok"; title = "Stabil";
      text = `Gegenüber den ersten Wochen seit dem ${since} unverändert (${dl >= 0 ? "+" : ""}${num(dl, 1)} °C), bei gleichen Einstellungen.`;
    }

    box.innerHTML = `
      <div class="hero-copy" style="margin-bottom:10px">
        <h3 class="sub-head" style="margin-top:0">${title}</h3>
        <p class="muted">${text}</p>
      </div>
      <div class="kv-grid">
        <div><span>Am Anfang</span><b>${num(d.baseline_c, 1)} °C</b></div>
        <div><span>Jetzt</span><b>${num(d.current_c, 1)} °C</b></div>
        <div><span>Unterschied</span><b>${dl >= 0 ? "+" : ""}${num(dl, 1)} °C</b></div>
        <div><span>Wochen erfasst</span><b>${d.weeks_usable}</b></div>
      </div>`;
    box.className = cls;
  };

  const wireHealth = () => {
    const b = $("#health-restart");
    if (!b) return;
    b.addEventListener("click", async () => {
      b.disabled = true;
      try { await api("/api/v1/cooling-health", { method: "POST", body: "{}" }); } catch { /* der nächste Abruf zeigt den Stand */ }
      b.disabled = false;
      loadHealth();
    });
  };
  wireHealth();

  /* ── Zusatzabfragen ─────────────────────────────────────────────── */

  const PROBE_BITS = {
    "#probe-game": 1,
    "#probe-pad": 2,
    "#probe-netdisp": 4,
    "#probe-risky": 8,
    "#probe-drive": 16,
    "#probe-fps": 32,
    /* Befehle an USB-Laufwerke für ihre Temperatur: eigener Schalter seit 04.12.2026, nach dem Update aus. Kein Preset, keine Diagnose und
       kein Profil trägt das Bit (bis dahin gingen die Befehle mit „Laufwerkstelemetrie“ hinaus, das „Preset Voll“ einschaltet). */
    "#probe-usbtemp": 64
  };

  const PROBE_PRESETS = {
    safe: 0,
    monitor: PROBE_BITS["#probe-game"] | PROBE_BITS["#probe-netdisp"] | PROBE_BITS["#probe-risky"],
    full: PROBE_BITS["#probe-game"] | PROBE_BITS["#probe-pad"] | PROBE_BITS["#probe-netdisp"]
      | PROBE_BITS["#probe-risky"] | PROBE_BITS["#probe-drive"] | PROBE_BITS["#probe-fps"]
  };

  const PROBE_DIAG_PROFILES = {
    quick: { label: "2-Minuten-Test", mask: PROBE_PRESETS.monitor, seconds: 120 },
    medium: { label: "5-Minuten-Test", mask: PROBE_PRESETS.monitor, seconds: 300 },
    intensive: { label: "10-Minuten-Test", mask: PROBE_PRESETS.full, seconds: 600 }
  };

  const currentProbeMask = () => {
    let mask = 0;
    Object.entries(PROBE_BITS).forEach(([sel, bit]) => {
      if ($(sel) && $(sel).checked) mask |= bit;
    });
    return mask;
  };

  const fmtLeft = (sec) => {
    const s = Math.max(0, Math.floor(sec));
    const m = Math.floor(s / 60);
    const r = s % 60;
    return `${String(m).padStart(2, "0")}:${String(r).padStart(2, "0")}`;
  };

  const renderProbeDiagState = () => {
    const mode = $("#probe-diag-mode");
    const left = $("#probe-diag-left");
    const stop = $("#probe-diag-stop");
    const running = !!state.probeDiagSession;
    if (mode) mode.textContent = running ? state.probeDiagSession.label : "aus";
    if (left) {
      if (!running) left.textContent = "--";
      else left.textContent = fmtLeft((state.probeDiagSession.endsAt - Date.now()) / 1000);
    }
    if (stop) stop.disabled = !running;
  };

  const isRiskyProbeEnabled = () => {
    const el = $("#probe-risky");
    return !!(el && el.checked);
  };

  const updateRiskyAutoState = () => {
    const st = $("#risky-auto-state");
    const cur = $("#risky-auto-current");
    const riskyOn = isRiskyProbeEnabled();
    if (cur) cur.textContent = `${state.riskyAutoIntervalSec} s`;
    if (st) {
      if (!state.riskyAutoOn) st.textContent = "aus";
      else st.textContent = riskyOn ? "aktiv" : "wartet auf Zusatzabfrage";
      st.classList.toggle("probe-on", state.riskyAutoOn && riskyOn);
      st.classList.toggle("probe-off", !state.riskyAutoOn || !riskyOn);
    }
  };

  /* `opts.revertAfterS` hands the way back to the console: it applies the mask
     at once, remembers the previous one and restores it by itself after that
     many seconds, even if this page is gone by then. A write without it
     cancels a revert that is still pending. */
  const applyProbeMaskToConfig = async (mask, msg, opts = {}) => {
    const body = { probe_mask: mask };
    if (opts.revertAfterS) body.probe_revert_after_s = opts.revertAfterS;
    await api("/api/v1/config", { method: "PUT", body: JSON.stringify(body) });
    if (state.cfg) state.cfg.probe_mask = mask;      /* der Reiter System fragt danach, welche Sonden aus sind */
    showProbes(mask);
    updateRiskyAutoState();
    if (!opts.revertAfterS) endProbeDiagLocal();
    if (!opts.silent && msg) toast(msg);
  };

  /* Drops the page's side of a diagnosis session; the console owns the revert. */
  const endProbeDiagLocal = () => {
    if (state.probeDiagTickTimer) {
      clearInterval(state.probeDiagTickTimer);
      state.probeDiagTickTimer = null;
    }
    state.probeDiagSession = null;
    renderProbeDiagState();
  };

  /* Countdown at zero: the console reverts on its own clock, so this side only
     waits a moment and reads the result back. No restore is sent from here, the
     page could be showing a mask the console has long replaced. If the revert
     is still pending (clock skew), loadConfig() picks the countdown up again. */
  const finishProbeDiagSession = () => {
    endProbeDiagLocal();
    setTimeout(async () => {
      try {
        await loadConfig();
        updateRiskyAutoState();
        if (!state.probeDiagSession)
          toast("Diagnoseprofil abgeschlossen. Zusatzabfragen zurückgestellt.");
      } catch (e) {
        toast(`Diagnoseprofil abgeschlossen, Zustand nicht lesbar: ${e.message}`, "error");
      }
    }, 2000);
  };

  const ensureProbeDiagTicker = () => {
    if (state.probeDiagTickTimer) return;
    state.probeDiagTickTimer = setInterval(() => {
      const sess = state.probeDiagSession;
      if (!sess) {
        clearInterval(state.probeDiagTickTimer);
        state.probeDiagTickTimer = null;
        return;
      }
      if (sess.endsAt - Date.now() <= 0) {
        finishProbeDiagSession();
        return;
      }
      renderProbeDiagState();
    }, 1000);
  };

  /* A revert pending on the console is a session of this page as well: after a
     reload (or on another device) the countdown and the Stop button must still
     be there. The console's figures win over anything remembered here. */
  const syncProbeDiagSession = (c) => {
    if (state.probeDiagBusy) return;           /* our own write is in flight */
    const left = finiteOrNull(c.probe_revert_in_s);
    if (left === null) {
      if (state.probeDiagSession) endProbeDiagLocal();
      return;
    }
    const endsAt = Date.now() + Math.max(left, 2) * 1000;
    if (state.probeDiagSession) {
      state.probeDiagSession.endsAt = endsAt;
    } else {
      state.probeDiagSession = {
        key: "restored",
        label: "Diagnoseprofil",
        restoreMask: clampInt(c.probe_revert_mask, 0, 127, 0),   /* bis Bit 64 (USB-Laufwerkstemperatur): mit 63 als Grenze wurde aus 69 die 63 (Prüfung 04.12.2026) */
        endsAt
      };
      ensureProbeDiagTicker();
    }
    renderProbeDiagState();
  };

  const stopProbeDiagSession = async (reason) => {
    const sess = state.probeDiagSession;
    if (!sess) {
      renderProbeDiagState();
      return;
    }
    state.probeDiagBusy++;
    endProbeDiagLocal();
    try {
      /* Written without a revert time: that also cancels the pending one. */
      await applyProbeMaskToConfig(sess.restoreMask, "", { silent: true });
      toast(reason || "Diagnoseprofil beendet. Ursprüngliche Zusatzabfragen wiederhergestellt.");
    } catch (e) {
      toast(`Diagnoseprofil beendet, Rückstellung fehlgeschlagen: ${e.message}`, "error");
    } finally {
      state.probeDiagBusy--;
    }
  };

  const startProbeDiagSession = async (profileKey) => {
    const p = PROBE_DIAG_PROFILES[profileKey];
    if (!p) return;
    if (state.probeDiagSession) {
      await stopProbeDiagSession("Laufendes Diagnoseprofil gestoppt und ersetzt.");
    }
    state.probeDiagBusy++;
    try {
      const restoreMask = currentProbeMask();
      await applyProbeMaskToConfig(p.mask, "", { silent: true, revertAfterS: p.seconds });
      state.probeDiagSession = {
        key: profileKey,
        label: p.label,
        restoreMask,
        endsAt: Date.now() + (p.seconds * 1000)
      };
      /* The console knows the mask it will put back (the forms may hold
         unsaved choices) and how long is really left. */
      try {
        const c = await api("/api/v1/config");
        const left = finiteOrNull(c.probe_revert_in_s);
        if (left !== null) state.probeDiagSession.endsAt = Date.now() + left * 1000;
        if (finiteOrNull(c.probe_revert_mask) !== null)
          state.probeDiagSession.restoreMask = clampInt(c.probe_revert_mask, 0, 127, restoreMask);
      } catch { /* the local figures are close enough */ }
      ensureProbeDiagTicker();
      renderProbeDiagState();
      toast(`${p.label} gestartet. Danach wird automatisch zurückgestellt.`);
    } finally {
      state.probeDiagBusy--;
    }
  };

  const restartRiskyAutoTimer = () => {
    if (state.riskyAutoTimer) {
      clearInterval(state.riskyAutoTimer);
      state.riskyAutoTimer = null;
    }
    if (!state.riskyAutoOn) {
      updateRiskyAutoState();
      return;
    }
    const every = Math.max(10, Number(state.riskyAutoIntervalSec) || 15) * 1000;
    state.riskyAutoTimer = setInterval(() => {
      if (state.page !== "system" || document.hidden) return;        /* like the other pollers: not for a tab nobody looks at */
      loadRiskyTelemetry({ silent: true }).catch(() => {});
    }, every);
    updateRiskyAutoState();
  };

  const updateProbeLiveState = () => {
    const risky = $("#probe-risky-state");
    const drive = $("#probe-drive-state");
    const riskyOn = Boolean($("#probe-risky") && $("#probe-risky").checked);
    const driveOn = Boolean($("#probe-drive") && $("#probe-drive").checked);
    if (risky) {
      risky.textContent = riskyOn ? "aktiv" : "inaktiv";
      risky.classList.toggle("probe-on", riskyOn);
      risky.classList.toggle("probe-off", !riskyOn);
    }
    if (drive) {
      drive.textContent = driveOn ? "aktiv" : "inaktiv";
      drive.classList.toggle("probe-on", driveOn);
      drive.classList.toggle("probe-off", !driveOn);
    }
    /* Beim Zähler zählt nicht nur der Schalter: Die Konsole kann das Gerät
       verweigern. Dann steht das hier, statt stumm „aktiv" zu behaupten. */
    const fps = $("#probe-fps-state");
    if (fps) {
      const fpsOn = Boolean($("#probe-fps") && $("#probe-fps").checked);
      const st = (state.status && state.status.fps && state.status.fps.state) || "";
      const label = !fpsOn ? "inaktiv"
                  : st === "verweigert" ? "von der Konsole verweigert"
                  : st === "fehler" ? "Abfrage schlägt fehl"
                  : st === "kein Spiel" ? "aktiv, zählt sobald ein Spiel läuft"
                  : st === "ok" ? "aktiv" : "aktiv, noch kein Wert";
      fps.textContent = label;
      fps.classList.toggle("probe-on", fpsOn && st !== "verweigert" && st !== "fehler");
      fps.classList.toggle("probe-off", !fpsOn || st === "verweigert" || st === "fehler");
    }
  };

  const showProbes = (mask) => {
    probeDirty = false;
    Object.entries(PROBE_BITS).forEach(([sel, bit]) => {
      const el = $(sel);
      if (el) el.checked = (mask & bit) !== 0;
    });
    updateProbeLiveState();
  };

  const wireProbes = () => {
    const btn = $("#probe-save");
    if (!btn) return;
    /* jedes Kästchen: ein Neuladen der Einstellungen (Seitenwechsel, Startbildschirm) setzt nicht Übernommenes nicht zurück (Prüfrunde 08.12.2026) */
    Object.keys(PROBE_BITS).forEach((sel) => {
      const el = $(sel);
      if (el) el.addEventListener("change", () => {
        probeDirty = true;
        updateProbeLiveState();
        updateRiskyAutoState();
      });
    });
    updateProbeLiveState();
    updateRiskyAutoState();
    btn.addEventListener("click", async () => {
      let mask = 0;
      Object.entries(PROBE_BITS).forEach(([sel, bit]) => {
        if ($(sel) && $(sel).checked) mask |= bit;
      });
      try {
        await applyProbeMaskToConfig(mask, mask
          ? "Übernommen. Seite neu laden und beobachten."
          : "Alle Zusatzabfragen aus.");
      } catch (e) { toast(e.message, "error"); }
    });

    const setPreset = async (name, done) => {      /* done: der ganze Satz, damit die Wörterbücher ihn als Ganzes übersetzen */
      const mask = PROBE_PRESETS[name];
      if (mask === undefined) return;
      try {
        await applyProbeMaskToConfig(mask, done);
      } catch (e) {
        toast(e.message, "error");
      }
    };

    const pSafe = $("#probe-preset-safe");
    const pMonitor = $("#probe-preset-monitor");
    const pFull = $("#probe-preset-full");
    if (pSafe) pSafe.addEventListener("click", () => setPreset("safe", "Voreinstellung Sicher übernommen."));
    if (pMonitor) pMonitor.addEventListener("click", () => setPreset("monitor", "Voreinstellung Überwachung übernommen."));
    if (pFull) pFull.addEventListener("click", () => setPreset("full", "Voreinstellung Voll übernommen."));

    const d2 = $("#probe-diag-2m");
    const d5 = $("#probe-diag-5m");
    const d10 = $("#probe-diag-10m");
    const dStop = $("#probe-diag-stop");
    if (d2) d2.addEventListener("click", () => {
      startProbeDiagSession("quick").catch((e) => toast(e.message, "error"));
    });
    if (d5) d5.addEventListener("click", () => {
      startProbeDiagSession("medium").catch((e) => toast(e.message, "error"));
    });
    if (d10) d10.addEventListener("click", () => {
      startProbeDiagSession("intensive").catch((e) => toast(e.message, "error"));
    });
    if (dStop) dStop.addEventListener("click", () => {
      stopProbeDiagSession("Diagnoseprofil manuell gestoppt. Zusatzabfragen zurückgestellt.")
        .catch((e) => toast(e.message, "error"));
    });

    renderProbeDiagState();
  };

  /* ── Benutzerprofil ─────────────────────────────────────────────── */

  /* Der Hinweistext wechselt je nach Lage; das Original wird beim ersten
     Zeichnen festgehalten, damit es zurückkommen kann. */
  let userNoteDefault = null;

  const renderUser = (sys) => {
    const uid = $("#user-uid"), inp = $("#user-name"),
          btn = $("#user-save"), note = $("#user-note");
    if (!uid || !inp || !btn || !note) return;
    if (userNoteDefault === null) userNoteDefault = note.innerHTML;

    const u = sys.user;
    if (!u || !u.valid) {
      uid.textContent = "--";
      inp.value = "";
      inp.disabled = btn.disabled = true;
      note.textContent = "Es ist kein Benutzer angemeldet — im Moment lässt " +
        "sich kein Name ändern.";
      return;
    }

    uid.textContent = u.uid_hex;
    inp.maxLength = u.name_max || 16;
    state.userNameMax = u.name_max || 16;
    /* Nicht dazwischenfunken, während jemand tippt. */
    if (document.activeElement !== inp) inp.value = u.username || "";
    state.userName = u.username || "";

    inp.disabled = btn.disabled = !u.can_rename;
    note.innerHTML = u.can_rename ? userNoteDefault
      : "Diese Firmware stellt das Umbenennen nicht bereit.";
  };

  /* ── Profil-Seite (19.09.2026) ──────────────────────────────────────
     Kopf mit dem echten Profilbild der Konsole (GET …/avatar/current, rein
     lesend). Ohne eigenes Bild liefert die Konsole 404 — dann steht der
     Anfangsbuchstabe des Namens im Kreis. */
  const setProfileName = (name) => {
    txt("#pf-name", name || "--");
    txt("#pf-avatar-initial", name ? name.trim().charAt(0).toUpperCase() : "?");
  };

  const renderProfileHero = (sys) => {
    const u = sys.user || {};
    setProfileName(u.valid ? u.username : "");
    if (!u.valid) txt("#pf-name", "Kein Benutzer angemeldet");
    txt("#pf-uid", u.valid ? u.uid_hex : "--");
    txt("#pf-console", [sys.console_name, sys.model].filter(Boolean).join(" · ") || "PlayStation 5");
  };

  const refreshProfilePicture = () => {
    const box = $("#pf-avatar"), img = $("#pf-avatar-img");
    if (!box || !img) return;
    img.onload = () => { img.hidden = false; box.classList.add("has-pic"); };
    img.onerror = () => { img.hidden = true; box.classList.remove("has-pic"); };
    img.src = `/api/v1/profile/avatar/current?t=${Date.now()}`;
  };

  const loadProfile = async () => {
    let sys;
    try { sys = await api("/api/v1/system"); } catch { return; }
    renderUser(sys);
    renderProfileHero(sys);
    refreshProfilePicture();
    accLoadStatus();
  };

  const wireUsername = () => {
    const inp = $("#user-name"), btn = $("#user-save");
    if (!inp || !btn) return;

    const save = async () => {
      const name = inp.value.trim();
      if (!name) { toast("Bitte einen Namen eingeben.", "error"); return; }
      if (name === state.userName) { toast("Der Name ist unverändert."); return; }
      /* Die Konsole zählt Bytes, das Feld Zeichen: ein Umlaut belegt zwei, ein Emoji vier (Prüfung 04.12.2026). */
      const max = state.userNameMax || 16;
      if (new TextEncoder().encode(name).length > max) {
        toast(`Der Name ist zu lang: Die PS5 erlaubt ${max} Bytes, Umlaute und Sonderzeichen zählen mehrfach.`, "error");
        return;
      }

      btn.disabled = true;
      try {
        /* Die Konsole entscheidet, wie der Name am Ende lautet — deshalb wird
           ihre Antwort übernommen und nicht die Eingabe. */
        const r = await api("/api/v1/profile/username",
          { method: "POST", body: JSON.stringify({ name }) });
        state.userName = r.username;
        inp.value = r.username;
        setProfileName(r.username);
        toast(`Benutzer heißt jetzt „${r.username}“.`);
      } catch (e) {
        toast(e.message, "error");
      } finally {
        btn.disabled = false;
      }
    };

    btn.addEventListener("click", save);
    inp.addEventListener("keydown", (e) => { if (e.key === "Enter") save(); });
  };

  /* ── Offline-Konto / Fake-Anmeldung ────────────────────────────── */

  const accLoadStatus = async () => {
    const noteA = $("#acc-activate-note"), noteF = $("#fs-status-note");
    if (!noteA && !noteF) return;
    let st;
    try { st = await api("/api/v1/profile/account/status"); } catch { return; }

    const accounts = Array.isArray(st.accounts) ? st.accounts : [];
    const firstActive = accounts.find((a) => a.active);
    if (noteA) {
      if (firstActive)
        noteA.textContent = `Aktiv: Konto „${firstActive.name}“ (Platz ${firstActive.slot})`;
      else
        noteA.textContent = "Kein Offline-Konto aktiv.";
      noteA.classList.toggle("acc-active", !!firstActive);
    }
    if (noteF) {
      if (st.fakesignin)
        noteF.textContent = "Fake-Anmeldung vorhanden (auth.dat + config.dat).";
      else
        noteF.textContent = "Keine Fake-Anmeldung vorhanden.";
      noteF.classList.toggle("acc-active", !!st.fakesignin);
    }

    /* Die vorhandenen Benutzer der Konsole (OffAct listet dieselben): einer wird ausgewählt, nicht getippt. */
    const list = $("#acc-list");
    if (list) {
      list.innerHTML = accounts.length ? accounts.map((a) => `
        <div class="acc-row${a.active ? " acc-active" : ""}" role="listitem">
          <div class="acc-main"><b>${esc(a.name)}</b>
            <small class="muted">${esc(`Platz ${a.slot} · Typ ${a.type || "–"} · Konto-ID ${a.id}`)}</small></div>
          <button type="button" class="btn${a.active ? "" : " primary"}" data-acc-slot="${a.slot}">${a.active ? "Erneut aktivieren" : "Aktivieren"}</button>
        </div>`).join("") : `<p class="muted">Keine Benutzer gefunden (läuft der Jailbreak?).</p>`;
    }
  };

  const wireAccountActivate = () => {
    const list = $("#acc-list");
    if (!list) return;
    list.addEventListener("click", async (e) => {
      const btn = e.target.closest("[data-acc-slot]");
      if (!btn || btn.disabled) return;
      btn.disabled = true;
      try {
        await api("/api/v1/profile/account/activate",
          { method: "POST", body: JSON.stringify({ slot: Number(btn.dataset.accSlot) }) });
        toast("Offline-Konto aktiviert.");
      } catch (er) {
        toast(er.message, "error");
      } finally {
        accLoadStatus();                              /* zeichnet die Liste neu, auch den Knopf */
      }
    });
  };

  const wireAccountFakesignin = () => {
    const writeBtn = $("#fs-write-btn"), restoreBtn = $("#fs-restore-btn");

    if (writeBtn) {
      writeBtn.addEventListener("click", async () => {
        writeBtn.disabled = true;
        try {
          const r = await api("/api/v1/profile/account/fakesignin",
            { method: "POST" });
          toast(r.message || "np-fake-signin injiziert.");
          accLoadStatus();
        } catch (e) {
          toast(e.message, "error");
        } finally {
          writeBtn.disabled = false;
        }
      });
    }

    if (restoreBtn) {
      restoreBtn.addEventListener("click", async () => {
        restoreBtn.disabled = true;
        try {
          const r = await api("/api/v1/profile/account/restore",
            { method: "POST" });
          toast(r.message || "Fake-Anmeldung zurückgesetzt.");
          accLoadStatus();
        } catch (e) {
          toast(e.message, "error");
        } finally {
          restoreBtn.disabled = false;
        }
      });
    }
  };

  /* ── Profilbild ─────────────────────────────────────────────────── */

  /* Die PS5 liest ihr Profilbild als DXT5-komprimierte DDS-Texturen in vier
     Größen, jede doppelt abgelegt. Das Umrechnen passiert hier im Browser:
     die Konsole hat keinen Bilddecoder, den wir aufrufen könnten, und ein
     eigener wäre viel Code für wenig Gewinn. Format, Größen und die Vorlage
     für online.json stammen aus dem Quellcode von PS5Upload. */
  const AV_SIZES = [64, 128, 260, 440];

  /* Ein 4×4-Block wird zu 16 Byte: zwei Alpha-Endwerte und 16 Indizes zu je
     drei Bit, danach zwei RGB565-Farbendwerte und 16 Indizes zu je zwei Bit.
     Eins zu eins portiert aus `compress_dxt5_block`. */
  const dxt5Block = (px) => {
    const out = new Uint8Array(16);

    let aMin = 255, aMax = 0;
    for (let i = 0; i < 16; i++) {
      const a = px[i * 4 + 3];
      if (a < aMin) aMin = a;
      if (a > aMax) aMax = a;
    }
    const a0 = aMax, a1 = aMin;
    const apal = new Array(8);
    apal[0] = a0; apal[1] = a1;
    if (a0 > a1) {
      for (let i = 0; i < 6; i++)
        apal[2 + i] = Math.floor(((6 - i) * a0 + (1 + i) * a1) / 7);
    } else {
      for (let i = 0; i < 4; i++)
        apal[2 + i] = Math.floor(((4 - i) * a0 + (1 + i) * a1) / 5);
      apal[6] = 0; apal[7] = 255;
    }

    /* 16 Indizes zu drei Bit sind 48 Bit. JS rechnet bitweise nur mit 32,
       deshalb zwei Hälften zu je acht Indizes — das sind genau drei Byte. */
    let lo = 0, hi = 0;
    for (let i = 0; i < 16; i++) {
      const a = px[i * 4 + 3];
      let best = 0, dist = 256;
      for (let j = 0; j < 8; j++) {
        const d = Math.abs(a - apal[j]);
        if (d < dist) { dist = d; best = j; }
      }
      if (i < 8) lo |= best << (i * 3);
      else       hi |= best << ((i - 8) * 3);
    }
    out[0] = a0; out[1] = a1;
    out[2] = lo & 0xff; out[3] = (lo >> 8) & 0xff; out[4] = (lo >> 16) & 0xff;
    out[5] = hi & 0xff; out[6] = (hi >> 8) & 0xff; out[7] = (hi >> 16) & 0xff;

    const mn = [255, 255, 255], mx = [0, 0, 0];
    for (let i = 0; i < 16; i++)
      for (let c = 0; c < 3; c++) {
        const v = px[i * 4 + c];
        if (v < mn[c]) mn[c] = v;
        if (v > mx[c]) mx[c] = v;
      }
    const to565 = (r, g, b) => ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
    const to888 = (c) =>
      [((c >> 11) & 0x1f) << 3, ((c >> 5) & 0x3f) << 2, (c & 0x1f) << 3];

    let c0 = to565(mx[0], mx[1], mx[2]);
    let c1 = to565(mn[0], mn[1], mn[2]);
    if (c0 < c1) { const t = c0; c0 = c1; c1 = t; }
    else if (c0 === c1 && c0 < 0xffff) c0 += 1;

    const p0 = to888(c0), p1 = to888(c1);
    const pal = [p0, p1, [0, 0, 0], [0, 0, 0]];
    for (let c = 0; c < 3; c++) {
      pal[2][c] = Math.floor((2 * p0[c] + p1[c]) / 3);
      pal[3][c] = Math.floor((p0[c] + 2 * p1[c]) / 3);
    }

    let ci = 0;
    for (let i = 0; i < 16; i++) {
      const r = px[i * 4], g = px[i * 4 + 1], b = px[i * 4 + 2];
      let best = 0, dist = Infinity;
      for (let j = 0; j < 4; j++) {
        const dr = r - pal[j][0], dg = g - pal[j][1], db = b - pal[j][2];
        const d = dr * dr + dg * dg + db * db;
        if (d < dist) { dist = d; best = j; }
      }
      ci = (ci | (best << (i * 2))) >>> 0;
    }
    out[8]  = c0 & 0xff;         out[9]  = (c0 >> 8) & 0xff;
    out[10] = c1 & 0xff;         out[11] = (c1 >> 8) & 0xff;
    out[12] = ci & 0xff;         out[13] = (ci >>> 8) & 0xff;
    out[14] = (ci >>> 16) & 0xff; out[15] = (ci >>> 24) & 0xff;
    return out;
  };

  /* 128-Byte-DDS-Kopf, danach die Blöcke. Jedes Feld steht dort, wo die
     Referenz es schreibt — die Konsole prüft den Kopf. */
  const encodeDds = (rgba, size) => {
    const bw = Math.ceil(size / 4), bh = Math.ceil(size / 4);
    const comp = bw * bh * 16;
    const buf = new Uint8Array(128 + comp);
    const dv = new DataView(buf.buffer);

    buf.set([0x44, 0x44, 0x53, 0x20], 0);                 /* "DDS " */
    buf[4] = 124;
    dv.setUint32(8, 0x1 | 0x2 | 0x4 | 0x1000 | 0x80000, true);
    dv.setUint32(12, size, true);                          /* Höhe   */
    dv.setUint32(16, size, true);                          /* Breite */
    dv.setUint32(20, comp, true);
    buf[76] = 32;
    buf[80] = 4;                                           /* FOURCC */
    buf.set([0x44, 0x58, 0x54, 0x35], 84);                 /* "DXT5" */
    buf[109] = 0x10;                                       /* TEXTURE */

    const block = new Uint8Array(64);
    let p = 128;
    for (let by = 0; by < bh; by++)
      for (let bx = 0; bx < bw; bx++) {
        for (let y = 0; y < 4; y++) {
          const py = Math.min(by * 4 + y, size - 1);
          for (let x = 0; x < 4; x++) {
            const pxx = Math.min(bx * 4 + x, size - 1);
            const s = (py * size + pxx) * 4, d = (y * 4 + x) * 4;
            block[d] = rgba[s]; block[d + 1] = rgba[s + 1];
            block[d + 2] = rgba[s + 2]; block[d + 3] = rgba[s + 3];
          }
        }
        buf.set(dxt5Block(block), p);
        p += 16;
      }
    return buf;
  };

  /* Quadratisch machen und auf die Zielkante bringen. „Zuschneiden" nimmt das
     größte mittige Quadrat, „Einpassen" behält alles und füllt mit
     Transparenz auf — deshalb clearRect statt eines Hintergrunds. */
  const squareCanvas = (img, mode, size) => {
    const c = document.createElement("canvas");
    c.width = c.height = size;
    const g = c.getContext("2d");
    g.clearRect(0, 0, size, size);
    g.imageSmoothingEnabled = true;
    g.imageSmoothingQuality = "high";

    const w = img.width, h = img.height;
    if (mode === "fit") {
      const s = size / Math.max(w, h);
      g.drawImage(img, (size - w * s) / 2, (size - h * s) / 2, w * s, h * s);
    } else {
      const side = Math.min(w, h);
      g.drawImage(img, (w - side) / 2, (h - side) / 2, side, side,
                  0, 0, size, size);
    }
    return c;
  };

  /* Vorlage aus dem Referenzcode; nur firstName wird ersetzt. */
  const onlineJson = (username) => JSON.stringify({
    avatarUrl: "http://static-resource.np.community.playstation.net/avatar_xl/WWS_E/E0012_XL.png",
    firstName: username || "",
    lastName: "",
    pictureUrl: "https://image.api.np.km.playstation.net/images/?format=png&w=440&h=440&image=https%3A%2F%2Fkfscdn.api.np.km.playstation.net%2F00000000000008%2F000000000000003.png&sign=blablabla019501",
    trophySummary: "{\"level\":1,\"progress\":0,\"earnedTrophies\":{\"platinum\":0,\"gold\":0,\"silver\":0,\"bronze\":0}}",
    isOfficiallyVerified: "true",
  });

  const buildAvatarFiles = async (img, mode, username) => {
    const files = [];
    for (const size of AV_SIZES) {
      const c = squareCanvas(img, mode, size);
      const data = c.getContext("2d").getImageData(0, 0, size, size).data;
      const dds = encodeDds(data, size);
      files.push([`avatar${size}.dds`, dds]);
      files.push([`picture${size}.dds`, dds]);
    }

    const big = squareCanvas(img, mode, 440);
    const blob = await new Promise((r) => big.toBlob(r, "image/png"));
    const png = new Uint8Array(await blob.arrayBuffer());
    files.push(["avatar.png", png]);
    files.push(["picture.png", png]);

    files.push(["online.json",
      new TextEncoder().encode(onlineJson(username))]);
    return files;
  };

  /* Jeder Schritt wird angeschrieben, und es gibt keinen stillen Abbruch
     mehr. Beim ersten Anlauf hieß es „ich klicke, es passiert nichts" — und
     genau das ist der Zustand, aus dem man nichts lernt: ein deaktivierter
     Knopf, ein `return` ohne Meldung und ein Fehler im Browser sehen von
     aussen alle gleich aus. Jetzt sagt die Zeile unter den Knöpfen, wie weit
     es gekommen ist. */
  const wireAvatar = () => {
    const file = $("#av-file"), canvas = $("#av-canvas"),
          empty = $("#av-empty"), apply = $("#av-apply"),
          restore = $("#av-restore"), status = $("#av-status");

    let hasStagePack = false;

    const say = (msg, bad) => {
      if (status) {
        status.textContent = msg;
        status.classList.toggle("err", !!bad);
      }
      if (bad) toast(msg, "error");
    };

    if (!file || !canvas || !apply) {
      say("Die Bedienelemente fehlen — bitte die Seite neu laden.", true);
      return;
    }

    const mode = () =>
      ($('input[name="av-mode"]:checked') || {}).value || "crop";

    const uploadAvatarFiles = async (files) => {
      let i = 0, sent = 0;
      for (const [name, bytes] of files) {
        say(`Übertrage ${++i}/${files.length}: ${name} (${Math.round(bytes.length / 1024)} KB) …`);
        const res = await fetch(
          `/api/v1/profile/avatar/file?name=${encodeURIComponent(name)}`,
          { method: "POST", body: bytes });
        if (!res.ok) {
          const d = await res.json().catch(() => ({}));
          throw new Error(`${name}: ${d.message || "HTTP " + res.status}`);
        }
        sent += bytes.length;
      }
      hasStagePack = true;
      return { count: files.length, sent };
    };

    const preview = () => {
      if (!state.avImg) return;
      try {
        const c = squareCanvas(state.avImg, mode(), 440);
        const g = canvas.getContext("2d");
        g.clearRect(0, 0, 440, 440);
        g.drawImage(c, 0, 0);
        canvas.classList.add("on");
        if (empty) empty.style.display = "none";
      } catch (e) {
        /* Die Vorschau ist Beiwerk. Wenn sie scheitert, darf sie nicht das
           Übernehmen blockieren — dann eben ohne Bild daneben. */
        say(`Vorschau nicht möglich (${e.name}: ${e.message}) — übernehmen `
            + `geht trotzdem.`, true);
      }
    };

    /* Ein gewähltes Bild — aus einer Datei oder aus der eingebauten Auswahl —
       wird immer auf dieselbe Weise übernommen: Vorschau, vier Größen,
       Sicherung. Einen zweiten Weg zur Konsole gibt es nicht. */
    const adopt = (bmp, what) => {
      state.avImg = bmp;
      hasStagePack = false;
      /* Freigeben, bevor die Vorschau läuft: ein Fehler in der Vorschau darf
         die eigentliche Funktion nicht sperren. */
      apply.disabled = false;
      say(`${what}Bereit: ${bmp.width} × ${bmp.height} Pixel.`);
      preview();
    };

    file.addEventListener("change", async () => {
      const f = file.files && file.files[0];
      if (!f) { say("Keine Datei ausgewählt."); return; }
      hasStagePack = false;
      markPicked(null);

      say(`„${f.name}“ (${Math.round(f.size / 1024)} KB) wird gelesen …`);
      let bmp;
      try {
        bmp = await createImageBitmap(f);
      } catch (e) {
        state.avImg = null;
        apply.disabled = true;
        say(`Bild nicht lesbar (${e.name}: ${e.message}).`, true);
        return;
      }
      adopt(bmp, "");
    });

    $$('input[name="av-mode"]').forEach((r) =>
      r.addEventListener("change", preview));

    /* Die fertigen Bilder. /avatars/index.json und die Bilddateien liegen in
       der App selbst (web/avatars, gebaut mit tools/build_avatars.py): Die
       Auswahl geht deshalb von jedem Gerät aus, auch ohne Datei und ohne PC.
       Das gewählte Bild läuft danach genau wie eine Datei durch adopt(). */
    const gallery = $("#av-gallery"), galleryWrap = $("#av-gallery-wrap");
    let picking = false;

    const markPicked = (btn) => {
      $$("#av-gallery .av-thumb").forEach((b) => {
        b.classList.toggle("on", b === btn);
        b.setAttribute("aria-pressed", b === btn ? "true" : "false");
      });
    };

    const pickBuiltin = async (btn) => {
      if (picking) return;
      picking = true;
      const label = btn.dataset.label || "Bild";
      say(`„${label}“ wird geladen …`);
      try {
        const res = await fetch(`/avatars/${encodeURIComponent(btn.dataset.file)}`);
        if (!res.ok) throw new Error(`HTTP ${res.status}`);
        const bmp = await createImageBitmap(await res.blob());
        if (file) file.value = "";
        markPicked(btn);
        adopt(bmp, `„${label}“ — `);
        canvas.scrollIntoView({ block: "nearest", behavior: "smooth" });
      } catch (e) {
        say(`Bild nicht ladbar (${e.message}).`, true);
      } finally {
        picking = false;
      }
    };

    const loadGallery = async () => {
      if (!gallery || !galleryWrap) return;
      let list;
      try {
        const res = await fetch("/avatars/index.json");
        if (!res.ok) return;
        list = (await res.json()).images;
      } catch { return; }
      /* Nur schlichte Dateinamen: Das Verzeichnis kommt zwar aus der App
         selbst, aber ein Name mit Pfadteilen hat dort nichts zu suchen. */
      list = (Array.isArray(list) ? list : []).filter((im) =>
        im && typeof im.file === "string" && /^[\w.-]+\.jpg$/.test(im.file));
      if (!list.length) return;
      gallery.innerHTML = list.map((im) => {
        const label = String(im.label || im.file);
        return `<button type="button" class="av-thumb" data-file="${esc(im.file)}" `
          + `data-label="${esc(label)}" aria-pressed="false" title="${esc(label)}">`
          + `<img src="/avatars/t/${esc(encodeURIComponent(im.file))}" alt="${esc(label)}" `       /* Vorschau 132 px; ein Klick lädt die volle Datei */
          + `width="88" height="88" loading="lazy" decoding="async"></button>`;
      }).join("");
      txt("#av-gallery-count", String(list.length));
      galleryWrap.hidden = false;
    };

    if (gallery) gallery.addEventListener("click", (e) => {
      const btn = e.target.closest(".av-thumb");
      if (btn && gallery.contains(btn)) pickBuiltin(btn);
    });

    /* One click (nothing needs a second confirmation); the previous picture is backed up first and
       „Vorheriges zurückholen“ brings it back. */
    apply.addEventListener("click", async () => {
      if (!state.avImg && !hasStagePack) {
        say("Erst ein Bild auswählen.", true);
        return;
      }
      apply.disabled = true;
      try {
        if (state.avImg) {
          say("Bild wird in die vier Größen umgerechnet …");
          const files = await buildAvatarFiles(state.avImg, mode(), state.userName);
          const up = await uploadAvatarFiles(files);
          say(`${up.count} Dateien übertragen (${Math.round(up.sent / 1024)} KB) — wird übernommen …`);
        } else {
          say("Gespeichertes Paket wird übernommen …");
        }
        const r = await api("/api/v1/profile/avatar/apply", { method: "POST" });
        say(`Fertig: ${r.copied} Dateien in das Profil kopiert. Wenn das `
            + `Startmenü noch das alte Bild zeigt, hilft ein Benutzerwechsel.`);
        toast("Profilbild übernommen.");
        refreshProfilePicture();
      } catch (e) {
        say(`Fehlgeschlagen — ${e.message}`, true);
      } finally {
        apply.disabled = false;
      }
    });

    if (restore) restore.addEventListener("click", async () => {
      restore.disabled = true;
      try {
        say("Sicherung wird zurückgespielt …");
        const r = await api("/api/v1/profile/avatar/restore",
                            { method: "POST" });
        /* Null zurückgespielte Dateien ist kein Fehler: dann war vorher
           nichts da, und genau dieser Zustand wurde wiederhergestellt. */
        say(r.copied
          ? `Zurückgesetzt — ${r.copied} Datei(en) aus der Sicherung `
            + `zurückgespielt, alles Neuere entfernt.`
          : "Zurückgesetzt — die Konsole hatte vorher kein Profilbild, "
            + "der Ordner ist jetzt wieder leer.");
        refreshProfilePicture();
      } catch (e) {
        say(`Zurückholen fehlgeschlagen — ${e.message}`, true);
      } finally {
        restore.disabled = false;
      }
    });

    loadGallery().catch(() => {});
  };

  /* ── Power-Optionen ─────────────────────────────────────────────── */

  /* One click each (wish of the user: nothing needs a second confirmation). */
  const POWER_ACTIONS = {
    "#pw-standby": "standby",
    "#pw-reboot": "reboot",
    "#pw-off": "off",
    "#pw-safe": "safemode"
  };

  const wirePower = () => {
    Object.entries(POWER_ACTIONS).forEach(([sel, action]) => {
      const el = $(sel);
      if (!el) return;
      oneClick(el, async () => {
        try {
          const r = await api("/api/v1/power", { method: "POST",
            body: JSON.stringify({ action }) });
          toast(r.message || "Befehl angenommen.");
        } catch (e) { toast(e.message, "error"); }
      });
    });
  };

  /* ── Systemseite ────────────────────────────────────────────────── */

  /* Die Adresse der Seite als QR-Code (Konsole: qr.c). Wird neu geholt, wenn sich die Adresse der Konsole ändert. */
  let qrKey = null;
  let qrBusy = false;
  const loadQr = async () => {
    const img = $("#qr-img");
    if (!img) return;
    try {
      const d = await api("/api/v1/qr");
      img.src = `data:image/svg+xml;charset=utf-8,${encodeURIComponent(d.svg)}`;
      img.hidden = false;
      txt("#qr-url", d.url);
      return true;
    } catch {
      img.hidden = true;
      txt("#qr-url", "keine Netzwerkadresse");
      return false;
    }
  };

  /* Hintergründe der Vollbild-App (backdrops.c). Das Bild wird hier zugeschnitten (1280 × 720, Mitte, wie
     „cover“) und als JPEG geschickt: Die Konsole speichert es nur, die Kachel lädt es nach ein paar Sekunden. */
  const bd = { once: false, area: "" };
  /* Die Karte gibt es nur, wenn die Browser-App aus der Vollbild-App geöffnet wurde (die Adresse trägt dann ?vollbild=1, POST /api/v1/open-ui mit
     {"from":"fullscreen"}); wer nur die Browser-App öffnet, sieht sie nicht (11.11.2026). Nichts wird gemerkt: Eine andere Adresse zeigt sie nicht. */
  /* Die Marke bleibt für diesen Besuch erhalten (sessionStorage), wenn man über Handbuch oder FAQ zurückkommt (die Adresse hat dann kein ?vollbild=1 mehr):
     gilt nur, solange die Seite von einer Seite derselben App aus geöffnet wurde; ein frischer Start (Kachel, Lesezeichen: kein Verweis) löscht sie. */
  const bdOn = (() => {
    const q = /[?&]vollbild=1(&|$)/.test(location.search);
    try {
      if (q) sessionStorage.setItem("ps5vb", "1");
      else if (!document.referrer || new URL(document.referrer).origin !== location.origin) sessionStorage.removeItem("ps5vb");
      return q || sessionStorage.getItem("ps5vb") === "1";
    } catch { return q; }
  })();
  { const bc = $("#bd-card"); if (bc && bdOn) bc.hidden = false; }
  const BD_MODES = [["standard", "Standardbild"], ["custom", "Eigenes Bild"], ["off", "Kein Bild"]];
  const bdShow = (d) => {
    const grid = $("#bd-grid");
    if (!grid || !d || !Array.isArray(d.areas)) return;
    grid.innerHTML = d.areas.map((a) => {
      const id = esc(a.id);
      const pic = a.custom
        ? `<img src="/api/v1/backdrops/image?area=${id}&v=${encodeURIComponent(a.stamp || "")}" alt="">`
        : `<span>${a.mode === "off" ? "Kein Bild" : "Standardbild"}</span>`;
      const opts = BD_MODES.map(([m, label]) =>
        `<option value="${m}"${m === a.mode ? " selected" : ""}${m === "custom" && !a.custom ? " disabled" : ""}>${label}</option>`).join("");
      return `<div class="bd-item${a.mode === "off" ? " is-off" : ""}">
          <div class="bd-pic">${pic}</div>
          <div class="bd-name">${esc(a.label)}</div>
          <select data-bd-mode="${id}" aria-label="Hintergrund ${esc(a.label)}">${opts}</select>
          <div class="row-gap">
            <button class="btn" data-bd-up="${id}">Bild hochladen</button>
            ${a.custom ? `<button class="btn" data-bd-del="${id}">Löschen</button>` : ""}
          </div>
        </div>`;
    }).join("");
  };
  const bdLoad = async () => {
    try { bdShow(await api("/api/v1/backdrops")); bd.once = true; }
    catch (e) { const g = $("#bd-grid"); if (g) g.innerHTML = `<p class="muted">${esc(e.message)}</p>`; }
  };
  const bdPost = async (body) => {
    try { bdShow(await api("/api/v1/backdrops", { method: "POST", body: JSON.stringify(body) })); }
    catch (e) { toast(e.message, "error"); bdLoad(); }
  };
  const bdJpeg = async (file) => {
    const W = 1280, H = 720;
    const img = await createImageBitmap(file, { imageOrientation: "from-image" });
    const scale = Math.max(W / img.width, H / img.height);
    const sw = W / scale, sh = H / scale;
    const c = document.createElement("canvas");
    c.width = W; c.height = H;
    const g = c.getContext("2d");
    g.imageSmoothingQuality = "high";
    g.drawImage(img, (img.width - sw) / 2, (img.height - sh) / 2, sw, sh, 0, 0, W, H);
    if (img.close) img.close();
    return new Promise((ok, fail) => c.toBlob((b) => (b ? ok(b) : fail(new Error("Das Bild ließ sich nicht umwandeln."))), "image/jpeg", 0.88));
  };
  const bdGrid = $("#bd-grid");
  if (bdGrid) {
    bdGrid.addEventListener("change", (ev) => {
      const s = ev.target.closest("[data-bd-mode]");
      if (s) bdPost({ area: s.dataset.bdMode, mode: s.value });
    });
    bdGrid.addEventListener("click", (ev) => {
      const up = ev.target.closest("[data-bd-up]");
      const del = ev.target.closest("[data-bd-del]");
      if (up) { bd.area = up.dataset.bdUp; $("#bd-file").value = ""; $("#bd-file").click(); }
      else if (del) {
        const label = del.closest(".bd-item") && del.closest(".bd-item").querySelector(".bd-name");
        askDelete({ title: "Hintergrundbild löschen?", items: [{ name: label ? label.textContent.trim() : del.dataset.bdDel, info: "eigenes Bild" }],
                    warn: ["Das lässt sich nicht rückgängig machen.", "Der Bereich zeigt danach wieder das Standardbild."] })
          .then((yes) => { if (yes) bdPost({ area: del.dataset.bdDel, delete: true }); });
      }
    });
  }
  const bdFile = $("#bd-file");
  if (bdFile) bdFile.addEventListener("change", async () => {
    const f = bdFile.files[0];
    if (!f || !bd.area) return;
    try {
      const blob = await bdJpeg(f);
      bdShow(await api(`/api/v1/backdrops/upload?area=${encodeURIComponent(bd.area)}`, {
        method: "POST", body: blob, headers: { "Content-Type": "image/jpeg" }, timeoutMs: 60000 }));
      toast("Hintergrundbild gespeichert. Die Vollbild-App zeigt es gleich.");
    } catch (e) {
      toast(e && e.name === "InvalidStateError" ? "Diese Datei ist kein lesbares Bild." : e.message, "error");
    }
  });

  /* Laufnummer: Nur der neueste Aufruf zeichnet. Die direkten Aufrufe nach dem Auswerfen und nach dem Seriennummer-Knopf überholen sonst einen
     älteren 10-s-Lauf, der danach seinen alten Stand zeichnet (Durchsicht 21.11.2026). */
  let sysSeq = 0;
  /* Die Version der App beim ersten Abruf dieser Seite. Meldet die App später eine andere, kam eine neue ELF, während die Seite offen war:
     Knöpfe und Felder sind noch die alten, nur die Versionsanzeige ist neu (Meldung eines Users 25.11.2026: „keine Suche in 1.96.0“ –
     die Seite war die von 1.95.x). Der Hinweis bleibt, bis neu geladen wird; selbst lädt die Seite nicht neu (eine Eingabe ginge verloren). */
  let pageVersion = "";
  /* Die Kennung des Baus, aus dem diese Seite stammt: tools/gen_assets.py setzt sie beim Bauen ein (08.12.2026). Meldet die App eine
     andere, ist die Seite älter als die laufende ELF, auch bei gleicher Versionsnummer (ein Testbau) oder wenn der Browser eine gespeicherte
     Seite zeigt. Ohne Bau (Vorschau am PC) bleibt der Platzhalter stehen, dann wird nicht verglichen. */
  const PAGE_BUILD = "__PS5CC_PAGE_BUILD__";
  const pageVersionCheck = (v, build) => {
    if (!v) return;
    if (!pageVersion) pageVersion = v;
    const note = $("#update-note");
    if (!note) return;
    if (v !== pageVersion) {
      txt("#update-title", `Neue Version ${v} läuft`);
      txt("#update-text", `Diese Seite stammt noch von Version ${pageVersion}. Neu laden, damit alle neuen Funktionen da sind.`);
      note.hidden = false;
    } else if (build && /^[0-9a-f]{16}$/.test(PAGE_BUILD) && build !== PAGE_BUILD) {
      txt("#update-title", "Neue Fassung der App läuft");
      txt("#update-text", "Diese Seite stammt noch von einer älteren Fassung. Neu laden, damit alle Änderungen da sind.");
      note.hidden = false;
    }
  };
  /* neu laden über eine neue Adresse: der Browser der Konsole zeigte bei derselben Adresse wieder die gespeicherte Seite */
  $("#update-reload").addEventListener("click", () => {
    const keep = /[?&]vollbild=1(&|$)/.test(location.search) ? "vollbild=1&" : "";
    location.replace(`${location.pathname}?${keep}t=${Date.now()}${location.hash}`);
  });
  /* Selbst-Update (selfupdate.c, 08.12.2026): Hinweis oben, wenn auf GitHub eine neuere Version liegt. „Jetzt aktualisieren“ fragt einmal und nennt
     die Dateien (die App und nur die Kacheln, die installiert sind); danach lädt die App, prüft jede Datei gegen die Prüfsumme von GitHub,
     ersetzt die Kacheln und startet neu. „Später“ blendet den Hinweis für einen Tag aus. */
  let su = null, suTimer = 0;
  const suMb = (b) => `${(b / 1048576).toLocaleString(LOCALE, { minimumFractionDigits: 1, maximumFractionDigits: 1 })} MB`;
  const SU_KIND = { app: "App", tile_fullscreen: "Vollbild-Kachel", tile_browser: "Browser-Kachel" };
  const suRunning = (j) => ["downloading", "checking_files", "installing", "waiting", "restarting"].includes(j && j.state);
  /* 10.12.2026 (Wunsch des Users): der Knopf links unten, dort wo die Version steht. Er bleibt auch nach „Später“, das nur den Hinweis oben
     ausblendet. */
  const suSide = (j, run) => {
    const btn = $("#side-update"), badge = $("#side-version");
    if (!btn || !badge) return;
    const show = run || !!su.newer;
    btn.hidden = !show;
    badge.hidden = show;
    if (!show) return;
    btn.disabled = run;
    let title = "Jetzt aktualisieren";
    if (j.state === "downloading") title = j.total ? `Lädt … ${Math.floor((j.done / j.total) * 100)} %` : "Lädt …";
    else if (j.state === "checking_files") title = "Prüft die Dateien …";
    else if (j.state === "installing") title = "Ersetzt die Kacheln …";
    else if (run) title = "Aktualisierung läuft …";
    txt("#side-update-title", title);
    txt("#side-update-ver", `Version ${su.current} → ${su.latest}`);
  };
  const suDraw = () => {
    const note = $("#selfupd-note");
    if (!note || !su) return;
    const j = su.job || {};
    const run = suRunning(j);
    suSide(j, run);
    // a failed or cancelled try shows its message in the same note (the version is still newer); "Später" hides it too
    const show = run || (su.newer && !su.dismissed);
    note.hidden = !show;
    const st = $("#update-check-state");
    if (st) {
      st.textContent = su.checking ? "Sucht …"
        : su.check_error ? su.check_error
        : su.newer ? `Neue Version v${su.latest} auf GitHub (installiert ist v${su.current}).`
        : su.checked_at ? `Die App ist aktuell (v${su.current}).` : "";
    }
    if (!show) return;
    const files = (su.files || []).filter((f) => f.install);
    txt("#selfupd-title", run ? `Aktualisierung auf v${su.latest}` : `Neue Version v${su.latest} auf GitHub`);
    let text;
    if (j.state === "downloading") text = j.total ? `Lädt ${j.file || ""} … ${Math.floor((j.done / j.total) * 100)} %` : "Lädt …";
    else if (j.state === "checking_files") text = "Prüft die Dateien …";
    else if (j.state === "installing") text = "Ersetzt die Kacheln …";
    else if (j.state === "waiting" || j.state === "restarting") text = j.message;
    else if (j.state === "failed" || j.state === "cancelled") text = j.message;
    else text = `Installiert ist v${su.current}. Aktualisiert werden: ${files.map((f) => SU_KIND[f.kind] || f.kind).join(", ")}.`;
    txt("#selfupd-text", text || "");
    const notes = $("#selfupd-notes");
    if (notes) { notes.hidden = run || !su.url; if (su.url) notes.href = su.url; }
    $("#selfupd-install").hidden = run || !su.newer;
    $("#selfupd-later").hidden = run;
    $("#selfupd-cancel").hidden = !(j.state === "downloading" || j.state === "waiting");
  };
  const loadSelfUpdate = async () => {
    clearTimeout(suTimer);
    try { su = await api("/api/v1/update"); suDraw(); } catch { /* keine Verbindung: der Hinweis bleibt, wie er war */ }
    suTimer = setTimeout(loadSelfUpdate, su && (suRunning(su.job) || su.checking) ? 1500 : 60000);
  };
  const suPost = async (action) => {
    const r = await api("/api/v1/update", { method: "POST", body: JSON.stringify({ action }), timeoutMs: 90000 });
    await loadSelfUpdate();
    return r;
  };
  /* „Neu in v…“ (10.12.2026, Wunsch des Users): die Highlights aus dem Release-Text auf GitHub, deutsch oder sonst englisch, vor dem Aktualisieren */
  const suNews = () => {
    const h = (su && su.highlights) || {};
    const de = Array.isArray(h.de) ? h.de : [], en = Array.isArray(h.en) ? h.en : [];
    const list = (window.PS5_LANG || "de") === "de" ? (de.length ? de : en) : (en.length ? en : de);
    return list.length ? [`Neu in v${su.latest}:`, ...list.map((s) => `• ${s}`)] : [];
  };
  $("#selfupd-later").addEventListener("click", () => suPost("later").catch((e) => toast(e.message, "error")));
  $("#selfupd-cancel").addEventListener("click", () => suPost("cancel").then((r) => toast(r.message)).catch((e) => toast(e.message, "error")));
  $("#selfupd-install").addEventListener("click", async () => {
    if (!su) return;
    const files = (su.files || []).filter((f) => f.install);
    const ok = await askYesNo({
      title: `Auf v${su.latest} aktualisieren?`,
      paras: [
        ...suNews(),
        "Die App lädt von GitHub:",
        ...files.map((f) => `${f.name} · ${SU_KIND[f.kind] || f.kind} · ${suMb(f.size)}`),
        "Jede Datei wird mit der Prüfsumme von GitHub verglichen. Erst wenn alle stimmen, werden die Kacheln ersetzt und die App startet neu (etwa 10 Sekunden).",
        ...(su.tiles && su.tiles.FAKE86921 && su.tiles.FAKE86921.installed
          ? ["Ist die Vollbild-App gerade offen, wird ihre Kachel ersetzt, sobald sie geschlossen ist."] : []),
      ],
      yes: "Jetzt aktualisieren",
    });
    if (!ok) return;
    try { toast((await suPost("install")).message); } catch (e) { toast(e.message, "error"); }
  });
  if ($("#update-check-now")) $("#update-check-now").addEventListener("click", async (e) => {
    const b = e.currentTarget;
    b.disabled = true;
    if ($("#update-check-state")) $("#update-check-state").textContent = "Sucht …";
    try { toast((await suPost("check")).message); } catch (err) { toast(err.message, "error"); await loadSelfUpdate(); }
    b.disabled = false;
  });
  if ($("#side-update")) $("#side-update").addEventListener("click", () => $("#selfupd-install").click());
  /* Beim Öffnen suchen (10.12.2026): ohne Knopfdruck; die App fragt GitHub dafür höchstens alle zehn Minuten und nur bei eingeschalteter Suche. */
  const suOpened = () => suPost("opened").catch(() => { loadSelfUpdate(); });
  suOpened();
  document.addEventListener("visibilitychange", () => { if (document.visibilityState === "visible") suOpened(); });

  const loadSystem = async () => {
    if (bdOn && state.page === "system" && !bd.once) bdLoad();
    let sys;
    try { sys = await api("/api/v1/system"); } catch { return; }
    const mySeq = ++sysSeq;                         /* counted only with an answer: a failed newer call leaves the older one to draw */
    const qrNow = sys && sys.network ? String(sys.network.ip || "") : "";
    /* The key counts as done only when the picture came: one timed-out request must not leave the code gone until a reload. */
    if (qrNow !== qrKey && !qrBusy) {
      qrBusy = true;
      loadQr().then((ok) => { if (ok) qrKey = qrNow; }).finally(() => { qrBusy = false; });
    }

    /* Away from the system page only the header, the footer and the power history need /system; the three other
       questions (one of them reads the drives on the console) and the lists wait until the page is shown
       (review 19.10.2026: all four ran every 10 s on every page). */
    const onSys = state.page === "system" || !state.sysOnce;

    let diag = null;
    let chan = null;
    let drive = null;
    let driveErr = "";
    let driveOff = false;
    /* An eject is under way or just ended: the drives are not asked (the temperature sends commands straight to the drives; 03.12.2026). The file manager
       opens this page right before its eject, and this page used to ask for the drives 1.5 s before the console cut one off. */
    const driveHeld = Date.now() < state.driveHoldUntil;
    if (onSys) {
      try { diag = await api("/api/v1/controller/diag"); } catch {}
      try { chan = await api("/api/v1/channels"); } catch {}
      /* Sonde aus (Bit 0x10 in probe_mask): gar nicht erst fragen. Fragt die Seite doch (Einstellungen noch nicht
         geladen), antwortet die Konsole seit 1.75.3 mit 200 und enabled:false statt mit 409. */
      const probeKnownOff = state.cfg && Number.isFinite(state.cfg.probe_mask) && !(state.cfg.probe_mask & 0x10);
      if (probeKnownOff) driveOff = true;
      else if (driveHeld) drive = null;
      else try {
        drive = await api("/api/v1/drives");
        if (drive && drive.enabled === false) { driveOff = true; drive = null; }
      }
      catch (e) {
        driveErr = e.message || "nicht verfügbar";
        /* Ältere Fassungen antworteten mit 409, solange die Sonde aus ist. */
        driveOff = e.code === "drive_probe_disabled";
      }
    }
    if (mySeq !== sysSeq) return;                   /* a newer call is under way: it draws */

    txt("#console-model", sys.model || "PlayStation 5");
    /* txt() setzt textContent, kein innerHTML — hier gehört also das echte
       Zeichen hin und nicht &amp;, sonst stünde die Entity wörtlich da. */
    txt("#side-version", sys.app_version ? `Version ${sys.app_version}` : "");
    pageVersionCheck(sys.app_version, sys.app_build);

    /* Banner der Systemseite */
    txt("#sy-model", sys.model || "--");
    txt("#sy-fw", sys.firmware_version || "--");
    txt("#sy-uptime", sys.uptime_sec ? duration(sys.uptime_sec) : "--");

    if (!onSys) { capturePowerHistory(sys, state.status); return; }
    state.sysOnce = true;

    /* Die Seriennummer: gekürzt (die letzten vier Stellen, ab Werk) oder vollständig; ein Knopf an der Zeile schaltet um. Die Wahl steht in der Konfiguration der Konsole
       (serial_full), gilt also für alle Geräte und die Vollbild-App; die App schickt die volle Nummer nur mit, wenn sie gewählt ist (serial). */
    const snFull = !!sys.serial_full && !!sys.serial;
    const snButton = sys.serial || sys.serial_masked
      ? ` <button type="button" class="btn ghost sn-toggle" data-sn-toggle="${snFull ? "short" : "full"}" title="${snFull ? "Nur die letzten vier Stellen zeigen." : "Die ganze Seriennummer zeigen."}">${snFull ? "Gekürzt" : "Vollständig"}</button>`
      : "";
    const rows = [
      ["Modell", sys.model || "--"],
      ["Seriennummer", snFull ? sys.serial : (sys.serial_masked || "nicht verfügbar"), snButton],
      ["Firmware", sys.firmware_version || "--"],
      /* „Firmware (intern)" (Rohwert + Offset-Gruppe) stand hier einmal. Das
         war eine Entwicklerangabe — für die Bedienung sagt sie nichts, was
         die Zeile „Firmware" nicht schon sagt. /api/v1/system liefert
         firmware_raw und firmware_group weiterhin. */
      ["Laufzeit seit Start", sys.uptime_sec ? duration(sys.uptime_sec) : "--"],
      ["App-Version", sys.app_version || "--"]
    ];
    /* Nur zeigen, wenn die Konsole sie überhaupt meldet — sonst bleibt eine
       Zeile stehen, die dauerhaft „fehlt" sagt.
       Position über den Namen statt über einen Zählwert: Der feste Index 4
       zeigte auf die Zeile nach „Firmware (intern)" und wäre beim Entfernen
       jener Zeile stillschweigend verrutscht. */
    if (sys.firmware_reported && sys.firmware_reported !== sys.firmware_version)
      rows.splice(rows.findIndex(([k]) => k === "Firmware") + 1, 0,
                  ["Firmware laut System", sys.firmware_reported]);
    /* ⚠ Nicht auf c.connected prüfen. Das setzt nur der scePad-Pfad, und der
       wird einem Payload verweigert — die Zeile erschien deshalb nie. Der
       Ladestand kommt aus dem Kernelprotokoll (c.from_log) und ist völlig
       unabhängig davon, ob sich der Controller öffnen ließ. */
    const c = sys.controller;

    /* Erst der Controller, dann sein Akku — in dieser Reihenfolge liest es
       sich wie eine Aussage über ein Gerät statt wie zwei lose Zeilen.
       Ob überhaupt jemand spielt, steht nirgends sonst: die Controller-
       Schnittstelle verweigert unserer App die Auskunft, deshalb ist
       c.connected dauerhaft falsch. Ein protokollierter Druck auf die
       PS-Taste ist dagegen ein Beweis. */
    if (c && c.in_use) {
      const a = c.press_age_s;
      /* a < 0: Die App hat beim Start nur gezählt, wie viele Tastendrücke
         schon im Protokoll standen, und kann daraus keinen Zeitpunkt
         ableiten. Erst der nächste Druck liefert einen. Die Zeile trotzdem
         zeigen — dass ein Controller im Einsatz ist, steht ja fest. */
      rows.push(["Controller",
        a < 0       ? "wird benutzt — genauer Zeitpunkt ab dem nächsten Druck auf die PS-Taste"
      : a < 120     ? "gerade in Benutzung"
      : a < 5400    ? `zuletzt vor ${Math.round(a / 60)} Min. benutzt`
      : a < 172800  ? `zuletzt vor ${Math.round(a / 3600)} Std. benutzt`
                    : `zuletzt vor ${Math.round(a / 86400)} Tagen benutzt`]);
    }

    if (c && c.battery_pct !== undefined) {
      const zustand = c.full ? "voll geladen"
                    : c.charging ? "lädt"
                    : "im Akkubetrieb";
      let text = `${c.battery_pct} % · ${zustand}`;

      if (c.restored)
        text += " · aus letzter Speicherung";

      /* Der Wert wird beim Einschalten eines Controllers protokolliert, nicht
         laufend. Das Alter gehört deshalb dazu — eine Zahl ohne Alter würde
         Aktualität vortäuschen, die sie nicht hat. */
      if (c.from_log && c.age_s >= 0) {
        const a = c.age_s;
        const alt = a < 90        ? "gerade eben"
                  : a < 5400      ? `vor ${Math.round(a / 60)} Min.`
                  : a < 172800    ? `vor ${Math.round(a / 3600)} Std.`
                                  : `vor ${Math.round(a / 86400)} Tagen`;
        text += ` · Stand ${alt}`;

        /* Ab einer Stunde der Hinweis, wie man ihn auffrischt. Die Konsole
           schreibt den Ladestand nur beim Verbinden eines Controllers ins
           Protokoll; abfragen lässt er sich nicht (es gibt keine HID-
           Bibliothek im SDK). Ohne diesen Satz müsste man das wissen. */
        if (a >= 3600)
          text += " · Controller kurz aus- und einschalten für einen aktuellen Wert";   /* its own piece: the translation takes it alone */
      }
      rows.push(["Controller-Akku", text]);
    }
    setHtml($("#sys-list"), rows      /* neu gebaut nur, wenn sich etwas ändert: ein Knopf darin verlor sonst alle 10 s den Fokus */
      .map(([k, v, extra]) => `<div><span>${esc(k)}</span><b>${esc(v)}${extra || ""}</b></div>`).join(""));

    const localeCard = $("#locale-expert-card");
    const localeList = $("#locale-expert-list");
    if (localeCard && localeList) {
      if (state.expertMode && sys.locale) {
        const locRows = [];
        if (sys.locale.language !== undefined)
          locRows.push(["Sprache (Code)", String(sys.locale.language)]);
        {
          const hint = localeHint(LOCALE_LANGUAGE_HINTS, sys.locale.language);
          if (hint)
            locRows.push(["Sprache (Best-Effort)", hint]);
        }
        if (sys.locale.time_zone !== undefined)
          locRows.push(["Zeitzone (Code)", String(sys.locale.time_zone)]);
        /* Seit 1.75.4 rechnet die App die Ortszeit selbst aus (local_offset_min, Sommerzeit eingerechnet);
           timezone_offset_min ist trotz des Namens der Rohwert und zählte auf der Pro Sekunden (3600 bei UTC+1). */
        const tzMin = sys.locale.local_offset_min !== undefined ? sys.locale.local_offset_min : sys.locale.timezone_offset_min;
        if (sys.locale.time_zone !== undefined && tzMin !== undefined)
          locRows.push(["Zeitzone (Best-Effort)", `${offsetToHm(tzMin)} (aus Offset)`]);
        if (tzMin !== undefined)
          locRows.push(["Zeitzonen-Offset", `${offsetToHm(tzMin)} (${tzMin} min)`]);
        if (sys.locale.region_code !== undefined)
          locRows.push(["Region (Code)", String(sys.locale.region_code)]);
        locRows.push(["Hinweis", "Rohcodes sind maßgeblich; Zuordnung kann je Firmware/Region abweichen."]);

        localeCard.classList.remove("is-hidden");
        localeList.innerHTML = locRows.length
          ? locRows.map(([k, v]) => `<div><span>${esc(k)}</span><b>${esc(v)}</b></div>`).join("")
          : `<p class="muted">Keine Locale-Rohwerte verfügbar.</p>`;
      } else {
        localeCard.classList.add("is-hidden");
        localeList.innerHTML = "";
      }
    }

    const fwCard = $("#firmware-expert-card");
    const fwList = $("#firmware-expert-list");
    if (fwCard && fwList) {
      if (state.expertMode) {
        const liveLoad = (state.status && state.status.load) ? state.status.load : {};
        const fwRows = [
          ["Firmware (roh)", sys.firmware_raw || "--"],
          ["Firmware-Gruppe", sys.firmware_group || "--"],
          ["Firmware (Text)", sys.firmware_reported || sys.firmware_version || "--"],
          /* /status carries cpu_mode only while it is valid and has no
             separate *_valid flag (that one belongs to /sensors/risky). */
          ["CPU-Modus (roh)", Number.isFinite(liveLoad.cpu_mode) ? String(liveLoad.cpu_mode) : "nicht verfügbar"]
        ];
        fwCard.classList.remove("is-hidden");
        fwList.innerHTML = fwRows
          .map(([k, v]) => `<div><span>${esc(k)}</span><b>${esc(v)}</b></div>`).join("");
      } else {
        fwCard.classList.add("is-hidden");
        fwList.innerHTML = "";
      }
    }

    const vols = sys.volumes || [];
    const ejectNote = sys.usb_eject_blocked ? `<div class="note warn eject-blocked"><b>Auswerfen ist gesperrt.</b> Beim letzten Auswerfen ist die Konsole oder die App
        abgestürzt; damit sich das nicht wiederholt, wirft die App keine Laufwerke aus, bis du es erlaubst. Sicherer: die Konsole ganz ausschalten und das Laufwerk
        erst danach abziehen. <button type="button" class="btn ghost" data-eject-rearm>Auswerfen wieder erlauben</button></div>` : "";
    const volPct = (v) => (v.total_bytes > 0 ? Math.round((v.used_bytes / v.total_bytes) * 100) : 0);
    const volCls = (pct) => (pct >= 92 ? "hot" : pct >= 80 ? "warn" : "s1");
    const volFree = (v) => `${v.free_bytes === 0 && v.total_bytes > 0 ? "0 B" : bytes(v.free_bytes)} frei von ${bytes(v.total_bytes)}`;
    /* Neu geschrieben wird die Liste nur, wenn sich ihre Laufwerke ändern; sonst nur Zahlen und Balken. Der Abruf alle 10 s ersetzte
       sonst jedes Mal den Knopf „Auswerfen“: Der Fokus ging verloren, und ein Klick im falschen Moment auch (Prüfung 30.11.2026). */
    const sl = $("#storage-list");
    const shape = JSON.stringify([!!sys.usb_eject_blocked, !!usbEject.running, vols.map((v) => [v.path, v.label, !!v.ejectable])]);
    const volRows = sl.__shape === shape ? [...sl.children].filter((c) => c.classList.contains("vol")) : null;
    if (volRows && volRows.length === vols.length) {
      volRows.forEach((el, i) => {
        const v = vols[i], pct = volPct(v), span = el.querySelector(".vol-head > span"), bar = el.querySelector(".bar > span");
        if (span) { const t = volFree(v); if (span.textContent !== t) span.textContent = t; }
        if (bar) { bar.className = volCls(pct); bar.style.width = `${pct}%`; }
      });
    } else {
      sl.__shape = shape;
      sl.innerHTML = ejectNote + (vols.length ? vols.map((v) => {
        const pct = volPct(v);
        /* 29.10.2026: USB-Laufwerke lassen sich über ShadowMountPlus auswerfen (läuft keins, wirft die App selbst aus,
           03.12.2026), aber nur, solange kein Auftrag der App läuft (usbeject.c prüft das und sagt sonst, welcher) */
        const eject = v.ejectable ? `<button type="button" class="btn ghost vol-eject" data-eject="${esc(v.path)}"
          ${usbEject.running ? "disabled" : ""} title="Sicher auswerfen. Läuft noch ein Auftrag der App, wird nicht ausgeworfen, und die App sagt, welcher Auftrag es ist.">Auswerfen</button>` : "";
        return `<div class="vol">
          <div class="vol-head"><b>${esc(v.label)}</b>
            <span>${volFree(v)}</span>${eject}</div>
          <div class="bar"><span class="${volCls(pct)}" style="width:${pct}%"></span></div>
        </div>`;
      }).join("") : `<p class="muted">Keine Laufwerke lesbar.</p>`);
    }

    const dHost = $("#drive-telemetry-list");
    if (dHost) {
      if (drive && Array.isArray(drive.drives) && drive.drives.length) {
        const cnt = Number.isFinite(drive.count) ? Number(drive.count) : drive.drives.length;
        const daCnt = Number.isFinite(drive.raw_da_count) ? Number(drive.raw_da_count) : 0;
        const tempCnt = Number.isFinite(drive.temp_capable_count) ? Number(drive.temp_capable_count) : 0;
        const head = `<div><span>Volumes</span><b>${cnt}</b></div>
          <div><span>/dev/daN</span><b>${daCnt}</b></div>
          <div><span>Temp-Quellen</span><b>${tempCnt}</b></div>`;
        dHost.innerHTML = drive.drives.map((d) => {
          const used = Number(d.used_bytes) || 0;
          const total = Number(d.total_bytes) || 0;
          const pct = total > 0 ? Math.round((used / total) * 100) : 0;
          const cls = pct >= 92 ? "hot" : pct >= 80 ? "warn" : "s1";
          const temp = d.temp_valid ? `${d.temp_c} °C` : (d.temp_note || "nicht verfügbar");
          const kind = d.kind || "unknown";
          const dev = d.device || "kein Blockdevice";
          return `<div class="vol">
            <div class="vol-head"><b>${esc(dev)} · ${esc(d.label || "Laufwerk")}</b>
              <span>${esc(d.mount || "--")}</span></div>
            <div class="bar"><span class="${cls}" style="width:${pct}%"></span></div>
            <div class="kv-list" style="margin-top:8px">
              <div><span>Belegt</span><b>${bytes(used)} / ${bytes(total)}</b></div>
              <div><span>Typ</span><b>${esc(kind)}</b></div>
              <div><span>Temperatur</span><b>${esc(temp)}</b></div>
            </div>
          </div>`;
        }).join("");
        dHost.innerHTML = `<div class="kv-grid">${head}</div>${dHost.innerHTML}`;
      } else if (driveErr) {
        dHost.innerHTML = `<p class="muted">${esc(driveErr)}</p>`;
      } else if (driveOff) {
        dHost.innerHTML = `<p class="muted">Laufwerks-Telemetrie ist deaktiviert (Zusatzabfragen).</p>`;
      } else if (driveHeld) {
        dHost.innerHTML = `<p class="muted">Während ein USB-Laufwerk ausgeworfen wird und eine Minute danach, fragt die App kein Laufwerk ab.</p>`;
      } else {
        dHost.innerHTML = `<p class="muted">Keine /dev/daN-Laufwerke gemeldet.</p>`;
      }
    }

    capturePowerHistory(sys, state.status);
    renderPowerHistory();
    renderDiagMaster(sys, drive, driveErr, driveOff);

    const diagRows = [];
    if (diag && diag.ok) {
      const yesNo = (v) => v ? "ja" : "nein";
      diagRows.push(["Host-Test", yesNo(!!diag.host_test)]);
      const padSummary = !!(diag.scepad &&
        (diag.scepad.init || diag.scepad.open || diag.scepad.read_state ||
         diag.scepad.get_handle || diag.scepad.set_lightbar ||
         diag.scepad.reset_lightbar || diag.scepad.set_process_privilege));
      /* The three symbol flags are what the controller probe found when it
         looked (it is off by default); until then they are "not checked",
         not "absent". The two device nodes are looked at on every request. */
      const hidChecked = !!(diag.hid && diag.hid.resolved);
      const hidSummary = !!(diag.hid &&
        (diag.hid.dev_hid_present || diag.hid.dev_bluetooth_hid_present ||
         (hidChecked && (diag.hid.hidcontrol_get_battery_state ||
          diag.hid.hidcontrol_init || diag.hid.bluetoothhid_init))));
      const symState = (v) => hidChecked ? yesNo(!!v) : "nicht geprüft";
      diagRows.push(["Pad-Schnittstellen", yesNo(padSummary)]);
      diagRows.push(["HID-Schnittstellen", yesNo(hidSummary)]);

      if (state.expertMode) {
        if (diag.scepad) {
          diagRows.push(["scePadInit", yesNo(!!diag.scepad.init)]);
          diagRows.push(["scePadOpen", yesNo(!!diag.scepad.open)]);
          diagRows.push(["scePadReadState", yesNo(!!diag.scepad.read_state)]);
          diagRows.push(["scePadGetHandle", yesNo(!!diag.scepad.get_handle)]);
          diagRows.push(["scePadSetLightBar", yesNo(!!diag.scepad.set_lightbar)]);
          diagRows.push(["scePadResetLightBar", yesNo(!!diag.scepad.reset_lightbar)]);
          diagRows.push(["scePadSetProcessPrivilege",
            yesNo(!!diag.scepad.set_process_privilege)]);
          if (diag.scepad.cached_refused_rc)
            diagRows.push(["Letzte Ablehnung (rc)", `0x${(diag.scepad.cached_refused_rc >>> 0).toString(16).toUpperCase()}`]);
        }
        if (diag.hid) {
          diagRows.push(["/dev/hid vorhanden", yesNo(!!diag.hid.dev_hid_present)]);
          diagRows.push(["/dev/bluetooth_hid vorhanden",
            yesNo(!!diag.hid.dev_bluetooth_hid_present)]);
          diagRows.push(["sceHidControlGetBatteryState",
            symState(diag.hid.hidcontrol_get_battery_state)]);
          diagRows.push(["sceHidControlInit", symState(diag.hid.hidcontrol_init)]);
          diagRows.push(["sceBluetoothHidInit", symState(diag.hid.bluetoothhid_init)]);
        }
      }
    }
    $("#pad-diag-list").innerHTML = diagRows.length
      ? diagRows.map(([k, v]) => `<div><span>${esc(k)}</span><b>${esc(v)}</b></div>`).join("")
      : `<p class="muted">Noch keine Diagnose verfügbar.</p>`;

    const cExpert = $("#controller-expert-list");
    if (cExpert) {
      if (state.expertMode && c) {
        const exRows = [];
        if (c.status_byte !== undefined) exRows.push(["Statusbyte", String(c.status_byte)]);
        if (c.status_offset !== undefined) exRows.push(["Status-Offset", String(c.status_offset)]);
        if (c.candidates !== undefined) exRows.push(["Kandidaten", String(c.candidates)]);
        if (c.calibrated !== undefined) exRows.push(["Kalibriert", c.calibrated ? "ja" : "nein"]);
        if (c.raw) exRows.push(["Rohdaten", String(c.raw)]);
        if (c.from_log !== undefined) exRows.push(["Quelle", c.from_log ? "Kernel-Protokoll" : "Live-Abfrage"]);
        if (c.restored !== undefined) exRows.push(["Aus Sicherung", c.restored ? "ja" : "nein"]);

        cExpert.classList.remove("is-hidden");
        cExpert.innerHTML = exRows.length
          ? exRows.map(([k, v]) => `<div><span>${esc(k)}</span><b>${esc(v)}</b></div>`).join("")
          : `<p class="muted">Keine zusätzlichen Controller-Rohdaten vorhanden.</p>`;
      } else {
        cExpert.classList.add("is-hidden");
        cExpert.innerHTML = "";
      }
    }

    const rawBox = $("#diag-raw-box");
    if (rawBox) {
      if (state.expertMode && diag) {
        rawBox.classList.remove("is-hidden");
        rawBox.innerHTML = `<pre>${esc(JSON.stringify(diag, null, 2))}</pre>`;
      } else {
        rawBox.classList.add("is-hidden");
        rawBox.innerHTML = "";
      }
    }

    const live = state.status || {};
    const L = live.load || {};
    const K = L.clocks || null;
    const M = sys.memory || {};

    const PW = live.power || {};
    const LK = L.live_clocks || null;
    /* Grafiktemperatur seit 1.45.1: SoC-Kanal 7, vermessen nur auf der PS5
       Pro (Modellnummern CFI-7…). */
    const LT = live.temperatures || {};
    const gpuRows = [
      ["Grafiktemperatur", LT.gpu_valid
        ? `${num(LT.gpu_c)} °C · SoC-Kanal 7`
        : /^CFI-7/.test(sys.model || "") ? "nicht lesbar"
                                         : "nur auf der PS5 Pro vermessen"],
      ["GPU-Auslastung", PW.valid
        ? "kein Zähler vorhanden — siehe Grafikleistung"
        : "wird von dieser Firmware nicht bereitgestellt"]
    ];
    if (PW.valid && Array.isArray(PW.rails) && PW.rails.length >= 2) {
      gpuRows.push(["Grafikleistung", typeof PW.gpu_w === "number" ? `${num(PW.gpu_w, 1)} W` : "wird von dieser Konsole nicht gemessen"]);
      gpuRows.push(["Grafikspannung", `${num(PW.rails[0].v, 3)} V · ${num(PW.rails[0].a, 1)} A`]);
      gpuRows.push(["Grafikspeicher", typeof PW.mem_w === "number" ? `${num(PW.mem_w, 1)} W` : "wird von dieser Konsole nicht gemessen"]);
    }
    if (LK && LK.gfx_mhz) {
      gpuRows.push(["Grafiktakt live", `${num(LK.gfx_mhz)} MHz`]);
      if (LK.gfx_limit_mhz) gpuRows.push(["Grafiktakt-Grenze", `${num(LK.gfx_limit_mhz)} MHz`]);
    }
    if (K && K.gfx_mhz) gpuRows.push(["Grafiktakt laut Energiemodus", `${num(K.gfx_mhz)} MHz`]);
    if (LK && LK.mem_mhz) gpuRows.push(["Speichertakt live", `${num(LK.mem_mhz)} MHz`]);
    else if (K && K.mem_mhz) gpuRows.push(["Speichertakt", `${num(K.mem_mhz)} MHz`]);
    if (LK && LK.fabric_mhz) gpuRows.push(["Fabric-Takt live", `${num(LK.fabric_mhz)} MHz`]);
    else if (K && K.fabric_mhz) gpuRows.push(["Fabric-Takt", `${num(K.fabric_mhz)} MHz`]);
    if (K && K.pcie) gpuRows.push(["PCIe", K.pcie]);
    if (M.pt_gpu_total)
      gpuRows.push(["Seitentabellen Grafik", `${M.pt_gpu_used} / ${M.pt_gpu_total}`]);
    /* K.pcie is a string the console read out of its own log. */
    $("#gpu-list").innerHTML = gpuRows
      .map(([k, v]) => `<div><span>${esc(k)}</span><b>${esc(v)}</b></div>`).join("");

    const chanRows = [];
    const chanHints = [];
    let chanCorr = "<span class=\"muted\">Zu wenig Daten für Korrelation.</span>";
    if (chan && chan.ok && Array.isArray(chan.channels)) {
      const lastValid = (arr) => {
        if (!Array.isArray(arr)) return null;
        for (let i = arr.length - 1; i >= 0; i--) {
          const v = Number(arr[i]);
          if (Number.isFinite(v) && v >= 0) return v;
        }
        return null;
      };
      const lastByChannel = new Map();
      chan.channels.forEach((series, idx) => {
        const v = lastValid(series);
        if (v !== null) {
          chanRows.push([`Kanal ${idx}`, `${num(v, 1)} °C`]);
          lastByChannel.set(idx, v);
        }
      });

      /* Gemessen statt vermutet (1.45.1): Kanal 7 folgt als einziger der
         Grafikleistung stärker als die übrigen, auf der PS5 Pro am 26. und
         27.09.2026. Dieselbe Messung hat die früheren Vermutungen widerlegt
         (Kanal 1 = Grafikschiene, Kanal 2 = CPU-Schiene, Kanal 5 als
         Kandidat); sie sind entfallen. Als Messergebnis steht der Hinweis
         auch bei „Nur bestätigte Rohsensorwerte". */
      const liveT = (state.status && state.status.temperatures) || {};
      if (liveT.gpu_valid && lastByChannel.has(7)) {
        chanHints.push(["Zuordnung Kanal 7", "Grafikeinheit, auf der PS5 Pro gemessen"]);
      }

      /* Grobe Lag-Analyse: bei steigendem Referenzkanal wird gezählt,
        welcher Kanal in den nächsten 3 Samples zuerst deutlich anzieht. */
      const n = Math.max(...chan.channels.map((s) => Array.isArray(s) ? s.length : 0));
      const ref = Array.isArray(chan.channels[0]) ? chan.channels[0] : [];
      const wins = new Array(chan.channels.length).fill(0);
      let events = 0;
      for (let i = 1; i < n - 3; i++) {
        const rv = Number(ref[i]);
        const rp = Number(ref[i - 1]);
        if (!Number.isFinite(rv) || !Number.isFinite(rp) || rv < 0 || rp < 0) continue;
        if ((rv - rp) < 0.5) continue;

        let bestCh = -1;
        let bestLag = 99;
        let bestDelta = -999;
        /* Ab Kanal 1: Kanal 0 ist der Bezug und steigt bei jedem Ereignis
           per Definition sofort. Bis 1.45.1 zählte er mit und gewann damit
           fast jedes Mal („Kanal 0 zieht zuerst an", 13 von 14). */
        for (let ch = 1; ch < chan.channels.length; ch++) {
          const s = chan.channels[ch];
          if (!Array.isArray(s)) continue;
          for (let lag = 0; lag <= 3; lag++) {
            const a = Number(s[i + lag]);
            const b = Number(s[i + lag - 1]);
            if (!Number.isFinite(a) || !Number.isFinite(b) || a < 0 || b < 0) continue;
            const d = a - b;
            if (d < 0.35) continue;
            if (lag < bestLag || (lag === bestLag && d > bestDelta)) {
              bestLag = lag;
              bestDelta = d;
              bestCh = ch;
            }
            break;
          }
        }
        if (bestCh >= 0) {
          wins[bestCh] += 1;
          events += 1;
        }
      }
      if (events >= 4) {
        let leader = 1;
        for (let i = 2; i < wins.length; i++) if (wins[i] > wins[leader]) leader = i;
        const pct = (wins[leader] / events) * 100;
        chanCorr = `Anstiege von Kanal 0 mit Folge: <b>${events}</b>. `
          + `Am häufigsten zieht <b>Kanal ${leader}</b> als Erster nach `
          + `(<b>${wins[leader]}</b> von ${events}, ${num(pct, 0)} %). `
          + `Hinweis: heuristische Zuordnung, keine Hardware-Labels.`;

        if (state.expertMode && !state.chanrawConfirmedOnly) {
          const ranked = wins
            .map((w, ch) => ({ ch, w }))
            .filter((x) => x.ch !== 0 && x.w > 0)
            .sort((a, b) => b.w - a.w)
            .slice(0, 3);
          if (ranked.length) {
            chanHints.push([
              "Heuristik Lastdynamik",
              `früh reagierende Kanäle: ${ranked.map((x) => `K${x.ch} (${x.w}/${events})`).join(", ")} · unbestätigt`
            ]);
          }
        }
      } else if (events > 0) {
        chanCorr = `Nur ${events} auswertbare Lastspitzen gefunden. `
          + `Für eine stabilere Zuordnung länger laufen lassen.`;
      }
    }
    const chanViewRows = chanRows.concat(chanHints);
    $("#chanraw-list").innerHTML = chanViewRows.length
      ? chanViewRows.map(([k, v]) => `<div><span>${esc(k)}</span><b>${esc(v)}</b></div>`).join("")
      : `<p class="muted">Noch keine Kanalwerte verfügbar.</p>`;
    if (state.chanrawConfirmedOnly) {
      chanCorr += "<br><small>Filter aktiv: Unbestätigte Heuristik-Hinweise sind ausgeblendet.</small>";
    }
    const corrEl = $("#chanraw-corr");
    if (corrEl) corrEl.innerHTML = chanCorr;

    /* Der Konsolenname kommt aus der Registry (SYSTEM_nickname) — der einzige
       Wert aus dieser Quelle, den diese Firmware tatsächlich pflegt. */
    if (sys.console_name) {
      const cm = $("#console-model");
      if (cm) cm.textContent = `${sys.console_name} · ${sys.model || "PlayStation 5"}`;
    }

     /* Arbeitsspeicher und Energiezustand — beides aus dem Systemprotokoll,
       nicht aus einer Abfrage. Deshalb mit Altersangabe. */
     const P = sys.power_state;
    if (M) {
      const mrows = [];
      if (M.rss_mb)    mrows.push(["Belegt", `${Math.round(M.rss_mb)} MB`]);
      if (M.kernel_mb) mrows.push(["Systemkern", `${Math.round(M.kernel_mb)} MB`]);
      if (M.wire_mb)   mrows.push(["Fest reserviert", `${Math.round(M.wire_mb)} MB`]);
      if (M.pt_cpu_total) {
        mrows.push(["Seitentabellen Prozessor",
          `${M.pt_cpu_used} / ${M.pt_cpu_total}`]);
        mrows.push(["Seitentabellen Grafik",
          `${M.pt_gpu_used} / ${M.pt_gpu_total}`]);
      }
      if (P && P.mode)          mrows.push(["Energiezustand", P.mode]);
      if (P && P.idle_s >= 0)   mrows.push(["Ohne Eingabe seit",
        P.idle_s >= 60 ? `${Math.round(P.idle_s / 60)} Min.` : `${P.idle_s} s`]);
      if (P && P.age_s >= 0)    mrows.push(["Stand",
        P.age_s < 90 ? "gerade eben" : `vor ${Math.round(P.age_s / 60)} Min.`]);

      /* The power mode is text from the console's log. */
      $("#mem-list").innerHTML = mrows.length
        ? mrows.map(([k, v]) => `<div><span>${esc(k)}</span><b>${esc(v)}</b></div>`).join("")
        : `<p class="muted">Noch keine Angaben im Protokoll.</p>`;

      /* Größte Verbraucher zuerst — die Liste ist sonst nur eine Wand. */
      const ps = (M.processes || []).slice().sort((a, b) => b.used_mb - a.used_mb);
      $("#mem-procs").innerHTML = ps.length ? ps.slice(0, 12).map((p) => {
        const pct = p.total_mb > 0
          ? Math.max(0, Math.min(100, (p.used_mb / p.total_mb) * 100)) : 0;
        const mine = /ps5tm/.test(p.name);
        return `<div class="vol">
          <div class="vol-head"><b>${esc(p.name)}${mine ? " · diese App" : ""}</b>
            <span>${num(Number(p.used_mb) || 0, 1)} / ${num(Number(p.total_mb) || 0, 1)} MB</span></div>
          <div class="bar"><span class="${mine ? "s3" : "s1"}" style="width:${pct}%"></span></div>
        </div>`;
      }).join("") : "";
    }

    renderUser(sys);

    /* Netzwerk und Bildschirm — beides beantwortet „ist das so eingerichtet,
       wie ich denke", nicht die Kühlung. */
    /* Network name, address and display name are set by other devices (the
       access point, the TV's EDID), so they are text, never markup. */
    const kv = (sel, rows) =>
      $(sel).innerHTML = rows.length
        ? rows.map(([k, v]) => `<div><span>${esc(k)}</span><b>${esc(v)}</b></div>`).join("")
        : `<p class="muted">Keine Angaben verfügbar.</p>`;

    /* "Nicht gemessen" ist etwas anderes als "nichts vorhanden". Ohne diese
       Unterscheidung stand hier "Keine Angaben verfügbar", während die Seite
       über genau dieses Netzwerk ausgeliefert wurde — und der Schalter, der
       es beheben würde, war nirgends erwähnt. */
    const probeHint = `<p class="muted">Abfrage ist ausgeschaltet — einschalten
      unter „Zusatzabfragen“ im Reiter Einstellungen.</p>`;

    const n = sys.network || {};
    if (n.probed === false) $("#net-list").innerHTML = probeHint;
    else kv("#net-list", !n.up ? [] : [
      ["Verbindung", n.kind === "wlan" ? "WLAN" : "Netzwerkkabel"],
      ...(n.ssid ? [["Netzname", n.ssid]] : []),
      ...(n.ip ? [["IP-Adresse", n.ip]] : []),
      ...(n.signal_pct !== undefined ? [["Signalstärke", `${n.signal_pct} %`]] : []),
      ...(n.band_ghz !== undefined ? [["Frequenzband", `${num(+n.band_ghz, n.band_ghz % 1 ? 1 : 0)} GHz`]] : []),
      ...(n.link_mbit !== undefined ? [["Geschwindigkeit", `${n.link_mbit} Mbit/s`]] : [])
    ]);

    /* Der Bildschirm hängt an derselben Abfrage wie das Netzwerk. Ist sie an
       und kommt trotzdem nichts, liegt es nicht an der Konsole: die dafür
       nötige Systembibliothek wird bewusst nicht geladen (siehe netdisp.c).
       Das gehört hingeschrieben, statt die Karte ewig leer zu lassen. */
    const d = sys.display || {};
    if (n.probed === false) $("#disp-list").innerHTML = probeHint;
    else if (!sys.display) $("#disp-list").innerHTML =
      `<p class="muted">Noch keine Angaben. Die Abfrage läuft im Hintergrund —
       nach dem Einschalten dauert es einen Durchlauf, bis Werte erscheinen.</p>`;
    else kv("#disp-list", [
      ...(d.name ? [["Gerät", d.name]] : []),
      ...(d.width ? [["Auflösung", `${d.width} × ${d.height}`]] : []),
      ...(d.refresh_hz ? [["Bildwiederholrate", `${d.refresh_hz} Hz`]] : []),
      ...(d.hdr !== undefined ? [["HDR", d.hdr ? "aktiv" : "aus"]] : [])
    ]);
  };

  const loadRiskyTelemetry = async (opts = {}) => {
    const host = $("#risky-list");
    if (!host) return;
    if (!isRiskyProbeEnabled()) {
      host.innerHTML = `<p class="muted">Abfrage ist ausgeschaltet — einschalten unter „Zusatzabfragen“.</p>`;
      updateRiskyAutoState();
      return;
    }
    if (state.riskyBusy) return;
    state.riskyBusy = true;
    if (!opts.silent) host.innerHTML = `<p class="muted">Messung läuft …</p>`;
    try {
      const d = await api("/api/v1/sensors/risky");
      const l = d.load || {};
      const rows = [];
      rows.push(["Zeitpunkt", d.timestamp_ms
        ? new Date(d.timestamp_ms).toLocaleTimeString(LOCALE)
        : "--"]);
      rows.push(["CPU gesamt (16 logische)", l.cpu_valid ? `${num(l.cpu_pct, 1)} %` : "nicht verfügbar"]);
      if (Number.isFinite(l.game_pct)) rows.push(["Spiel-CPUs", `${num(l.game_pct, 1)} %`]);
      if (Number.isFinite(l.system_pct)) rows.push(["System-CPUs", `${num(l.system_pct, 1)} %`]);
      if (Array.isArray(l.cores) && l.cores.length) {
        const coreText = l.cores.map((v, i) => {
          if (!Number.isFinite(v) || v < 0) return `K${i + 1}: -`;
          return `K${i + 1}: ${num(v, 0)} %`;
        }).join(" · ");
        rows.push(["Kerne (je 2 logische)", coreText]);
      }
      if (Array.isArray(l.cpus) && l.cpus.length) {
        const sysMask = Number(l.system_cpu_mask) || 0;
        const cpuText = l.cpus.map((v, i) => {
          const tag = (sysMask >> i) & 1 ? "S" : "";
          return `${i}${tag}: ${Number.isFinite(v) && v >= 0 ? `${num(v, 0)} %` : "-"}`;
        }).join(" · ");
        rows.push(["Logische CPUs (S = System)", cpuText]);
      }
      rows.push(["CPU-Takt", l.cpu_mhz_valid ? `${num(l.cpu_mhz)} MHz` : "nicht verfügbar"]);
      const lk = l.live_clocks;
      if (lk && Array.isArray(lk.core_mhz))
        rows.push(["Kerntakt live", lk.core_mhz.map((v) => num(v)).join(" · ") + " MHz"]);
      if (lk && lk.gfx_mhz)
        rows.push(["Grafiktakt live", `${num(lk.gfx_mhz)} MHz${lk.gfx_limit_mhz ? ` (Grenze ${num(lk.gfx_limit_mhz)})` : ""}`]);
      rows.push(["CPU-Modus", l.cpu_mode_valid ? String(l.cpu_mode) : "nicht verfügbar"]);
      const p = d.power || {};
      if (p.valid && Array.isArray(p.rails)) {
        rows.push(["Leistung, die sich bewegt", `${num(p.live_w, 1)} W`]);
        rows.push(["Summe aller Schienen", `${num(p.total_w, 1)} W${p.cpu_live ? "" : " (enthält stillstehende Werte)"}`]);
        p.rails.forEach((r, i) => {
          /* 0 V und 0 A: eine Schiene, die diese Konsole nicht misst (die GDDR6-Schienen der Slim), keine 0 W */
          if (!r.w && !r.v && !r.a) { rows.push([`Schiene ${r.name}`, "wird von dieser Konsole nicht gemessen"]); return; }
          const still = !p.cpu_live && (i === 2 || i === 3) ? " — steht still, kein Messwert" : "";
          rows.push([`Schiene ${r.name}`, `${num(r.w, 2)} W · ${num(r.v, 3)} V · ${num(r.a, 2)} A${still}`]);
        });
        if (p.aux && Array.isArray(p.aux.bytes))
          rows.push(["Zusatzwerte (ungedeutet)", `${p.aux.bytes.join(" / ")} · ${(p.aux.words || []).join(" / ")}`]);
      } else {
        rows.push(["SoC-Leistung", l.soc_power_valid ? `${num(l.soc_power_w, 1)} W` : "nicht verfügbar"]);
      }
      /* Wer die Prozessoren beschäftigt — alle 10 s aus denselben
         Thread-Zeiten wie die Last. */
      if (Array.isArray(d.top_threads) && d.top_threads.length)
        rows.push(["Aktivste Threads (10 s)", d.top_threads
          .map((t) => `${t.name || "?"}${t.own ? " (diese App)" : ""} ${num(t.pct, 0)} %`)
          .join(" · ")]);
      host.innerHTML = rows
        .map(([k, v]) => `<div><span>${esc(k)}</span><b>${esc(v)}</b></div>`)
        .join("");
    } catch (e) {
      host.innerHTML = `<p class="muted">${esc(e.message || "nicht verfügbar")}</p>`;
    } finally {
      state.riskyBusy = false;
    }
  };

  /* ── Auslastung je Kern ─────────────────────────────────────────── */

  const renderCores = (s) => {
    const box = $("#core-list");
    if (!box) return;
    const cores = (s && s.load && s.load.cores) || [];
    if (!cores.length) {
      box.innerHTML = `<p class="muted">${!(state.cfg && Number.isFinite(state.cfg.probe_mask) && !(state.cfg.probe_mask & 8)) ? "Die Konsole meldet keine Einzelwerte." : "Die Kernlast wird nur mit der Zusatzabfrage „Risikotelemetrie“ gemessen; sie ist aus."}</p>`;
      return;
    }
    /* Ab 1 gezählt, wie in der Prozessor-Karte der Übersicht — dieselben acht
       Kerne dort als 1–8 und hier als 0–7 zu zeigen, ist nur verwirrend.
       −1 heißt „nicht gemessen" und wird als Strich gezeigt, nicht als
       „−1 %". */
    const bar = (label, pct) => {
      const un  = pct < 0;
      const val = un ? 0 : Math.max(0, Math.min(100, pct));
      const cls = pct >= 90 ? "hot" : pct >= 70 ? "warn" : "s1";
      return `<div class="vol">
        <div class="vol-head"><b>${label}</b><span>${un ? "–" : `${pct} %`}</span></div>
        <div class="bar"><span class="${cls}" style="width:${val}%"></span></div>
      </div>`;
    };
    /* Seit 1.45.0 sind das die acht physischen Kerne, jeweils der Mittelwert
       ihrer zwei logischen CPUs. Bis 1.44.0 standen hier die logischen CPUs
       0–7 unter dem Namen „Kern 1–8" — alles Spielkerne; die Last des Systems
       blieb unsichtbar. */
    let html = cores.map((pct, i) => bar(`Kern ${i + 1}`, pct)).join("");
    const cpus = (s && s.load && s.load.cpus) || [];
    if (cpus.length) {
      const sysMask = Number(s.load.system_cpu_mask) || 0;
      html += `<p class="muted mt-12">Logische CPUs — Spiele bekommen elf, das System
        fünf (mit „System“ markiert).</p>`;
      html += cpus.map((pct, i) =>
        bar(`CPU ${i}${(sysMask >> i) & 1 ? " · System" : ""}`, pct)).join("");
    }
    box.innerHTML = html;
  };

  /* ── Protokoll ──────────────────────────────────────────────────── */

  /* A log line carries whatever the app was told about: game names from the
     library, paths, other processes' names. It is data, never markup, and the
     level only selects one of three known classes. */
  const logEntryHtml = (e) => {
    const lv = String(e.level).toLowerCase();
    return `
            <div class="entry">
              <time>${new Date(e.timestamp_ms).toLocaleTimeString(LOCALE)}</time>
              <span class="lvl ${lv === "warn" || lv === "error" ? lv : "info"}">${esc(e.level)}</span>
              <div><p>${esc(e.message)}</p><code>${esc(e.code)}</code></div>
            </div>`;
  };

  let logSig = "";
  const loadLog = async (quiet) => {
    try {
      const d = await api("/api/v1/logs");
      txt("#log-count", `${d.entries.length} Einträge`);
      /* Banner: Zählung nach Stufe (die App schreibt INFO, WARN, ERROR) */
      const byLevel = (lv) => d.entries.filter((e) => String(e.level).toUpperCase() === lv).length;
      txt("#lg-total", d.entries.length);
      txt("#lg-warn", byLevel("WARN"));
      txt("#lg-err", byLevel("ERROR"));
      /* Hunderte Einträge neu zu bauen, obwohl nichts dazukam, ruckelte das Scrollen: Der Takt (quiet) lässt die Liste dann stehen. */
      const first = d.entries[0] || {}, last = d.entries[d.entries.length - 1] || {};
      const sig = `${d.entries.length}|${first.timestamp_ms}|${last.timestamp_ms}|${last.code}|${last.message}`;
      if (!(quiet && sig === logSig)) {
        logSig = sig;
        $("#log-list").innerHTML = d.entries.length
          ? d.entries.slice().reverse().map(logEntryHtml).join("")
          : `<div class="empty-state"><img src="/img/empty-log.png" alt="">
              <p class="muted">Noch keine Ereignisse.</p></div>`;
      }
    } catch (err) {
      logSig = "";
      $("#log-list").innerHTML = `<p class="muted">${esc(err.message)}</p>`;
    }
  };

  const loadLogTail = async () => {
    /* One request at a time: with the eight-second limit a slow console would
       otherwise collect up to four of them at the two-second beat. */
    if (!state.logTailOn || state.logTailBusy) return;
    state.logTailBusy = true;
    try {
      const d = await api("/api/v1/logs/tail?count=25");
      const box = $("#log-tail-box");
      if (!box) return;
      const tailSig = JSON.stringify(d.entries || []);
      if (tailSig !== state.logTailSig) {            /* nur neu zeichnen, wenn etwas dazukam */
        state.logTailSig = tailSig;
        box.innerHTML = (d.entries || []).length
          ? d.entries.slice().reverse().map(logEntryHtml).join("")
          : `<p class="muted">Noch keine Live-Einträge.</p>`;
      }
    } catch (e) {
      const box = $("#log-tail-box");
      if (box) box.innerHTML = `<p class="muted">${esc(e.message)}</p>`;
    } finally {
      state.logTailBusy = false;
    }
  };

  /* The live log runs only while it can be seen: switched on, on its own page,
     and with the page in front. Called whenever one of the three changes. */
  const syncLogTail = () => {
    const run = state.logTailOn && state.page === "system" && !document.hidden;
    if (run && !state.logTailTimer) {
      loadLogTail();
      state.logTailTimer = setInterval(loadLogTail, 2000);
    } else if (!run && state.logTailTimer) {
      clearInterval(state.logTailTimer);
      state.logTailTimer = null;
    }
  };

  /* ── Kernel-Log live (klog.c) ───────────────────────────────────────
   * Die Seite fragt im Sekundentakt, solange der Reiter vorn ist; der Server
   * schickt nur, was nach der letzten Zeilennummer kam. „Pause“ hält das
   * Fragen an, und danach kommt nach, was in der Zwischenzeit geschah (bis zu
   * ein paar tausend Zeilen; was darüber hinausgeht, ist eine Lücke, die als
   * Zeile dasteht). Die Zeilen sind Daten des Kernels und gehen nur als Text
   * in die Seite. */
  const KL_KEEP = 5000;               /* Zeilen, die die Seite behält */
  const KL_SHOW = 1500;               /* Zeilen, die zugleich im Fenster stehen */
  const kl = { tab: "app", lines: [], last: 0, timer: 0, busy: false, paused: false,
               follow: true, preset: "", inc: [], exc: [], err: "",
               lastSec: -1, lastClock: "", typing: 0 };

  const KL_RE_ERR   = /error|fail|crash|abnormal|panic|fatal|exception|\[ERR\]/i;
  const KL_RE_WARN  = /warn|retry|timeout|denied|refus/i;
  /* Was die Konsole alle paar Sekunden von selbst schreibt: Speicherberichte,
     Bildwechsel, Oberfläche, Ressourcenverwaltung. */
  const KL_RE_QUIET = /FMEM|dce-ft|Libc Heap|\[SceShellUI\] [IW]\/|ResArbitrator|AsyncStorage|AvControl|\[SceSystemStateMgr\]|BAPM|MP1\]|UninstallRecommend|CloudMessaging|LOGIN MGR|morpheus/;
  const KL_RE_GAMES = /SceLncService|Syscore App|AppMgr|EXEC \/app0|\[GAME\]|MDBG|crash/i;
  const klPreset = {
    quiet: (t) => !KL_RE_QUIET.test(t),
    app:   (t) => t.indexOf("[ps5tm.elf]") >= 0,
    games: (t) => KL_RE_GAMES.test(t),
    err:   (t) => KL_RE_ERR.test(t),
  };

  const klClock = (ms) => {
    const sec = Math.floor(ms / 1000);
    if (sec === kl.lastSec) return kl.lastClock;
    const d = new Date(ms), p2 = (n) => (n < 10 ? "0" : "") + n;
    kl.lastSec = sec;
    kl.lastClock = `${p2(d.getHours())}:${p2(d.getMinutes())}:${p2(d.getSeconds())}`;
    return kl.lastClock;
  };

  /* Hinweiszeilen der App bleiben immer stehen, auch bei einem Filter. */
  const klMatch = (e) => {
    if (e.m) return true;
    if (kl.preset && !klPreset[kl.preset](e.s)) return false;
    if (!kl.inc.length && !kl.exc.length) return true;
    const low = e.s.toLowerCase();
    return kl.inc.every((w) => low.indexOf(w) >= 0) &&
           !kl.exc.some((w) => low.indexOf(w) >= 0);
  };

  const klNode = (e) => {
    const d = document.createElement("div");
    d.className = "kl-line" + (e.m ? " kl-mark"
      : KL_RE_ERR.test(e.s) ? " kl-err"
      : KL_RE_WARN.test(e.s) ? " kl-warn"
      : e.s.indexOf("[ps5tm.elf]") >= 0 ? " kl-app" : "");
    const t = document.createElement("time");
    t.textContent = klClock(e.t);
    const x = document.createElement("span");
    x.textContent = e.s;
    d.appendChild(t);
    d.appendChild(x);
    return d;
  };

  const klSub = () => {
    const sub = $("#kl-sub"), box = $("#kl-view");
    if (!sub) return;
    sub.textContent = kl.err ||
      `${num(box ? box.childNodes.length : 0)} von ${num(kl.lines.length)} Zeilen` +
      (kl.paused ? " · angehalten" : "");
  };

  const klRenderAll = () => {
    const box = $("#kl-view");
    if (!box) return;
    const keep = [];
    for (let i = kl.lines.length - 1; i >= 0 && keep.length < KL_SHOW; i--)
      if (klMatch(kl.lines[i])) keep.push(kl.lines[i]);
    keep.reverse();
    const frag = document.createDocumentFragment();
    keep.forEach((e) => frag.appendChild(klNode(e)));
    box.textContent = "";
    box.appendChild(frag);
    if (kl.follow) box.scrollTop = box.scrollHeight;
    klSub();
  };

  const klAppend = (fresh) => {
    const box = $("#kl-view");
    if (!box) return;
    const frag = document.createDocumentFragment();
    let n = 0;
    fresh.forEach((e) => { if (klMatch(e)) { frag.appendChild(klNode(e)); n++; } });
    if (!n) return;
    box.appendChild(frag);
    while (box.childNodes.length > KL_SHOW) box.removeChild(box.firstChild);
    if (kl.follow) box.scrollTop = box.scrollHeight;
  };

  const klPoll = async () => {
    if (kl.busy) return;
    kl.busy = true;
    try {
      /* Nach einer Pause können mehr als 800 Zeilen warten: gleich weiterfragen. */
      for (let round = 0; round < 8; round++) {
        const d = await api(`/api/v1/klog?after=${kl.last}&max=800`, { timeoutMs: 6000 });
        kl.err = "";
        const fresh = [];
        if (d.lost && kl.last)
          fresh.push({ n: 0, t: Date.now(), m: 1,
            s: "— Lücke: Zeilen fehlen (die Seite hat zu lange nicht gefragt, oder die App wurde neu gestartet) —" });
        d.lines.forEach((e) => fresh.push(e));
        if (d.lines.length) kl.last = d.lines[d.lines.length - 1].n;
        if (fresh.length) {
          fresh.forEach((e) => kl.lines.push(e));
          if (kl.lines.length > KL_KEEP) kl.lines.splice(0, kl.lines.length - (KL_KEEP - 1000));
          klAppend(fresh);
        }
        if (!d.more) break;
      }
    } catch (e) {
      kl.err = e.message;
    } finally {
      kl.busy = false;
      klSub();
    }
  };

  /* Läuft nur, solange man es sehen kann: Reiter vorn, Seite vorn, nicht angehalten. */
  const syncKlog = () => {
    const run = state.page === "log" && kl.tab === "klog" && !kl.paused && !document.hidden;
    if (run && !kl.timer) {
      klPoll();
      kl.timer = setInterval(klPoll, 1000);
    } else if (!run && kl.timer) {
      clearInterval(kl.timer);
      kl.timer = 0;
    }
  };

  const klSelectTab = (which) => {
    kl.tab = which;
    $("#log-pane-app").hidden  = which !== "app";
    $("#log-pane-klog").hidden = which !== "klog";
    [["app", "#log-tab-app"], ["klog", "#log-tab-klog"]].forEach(([k, sel]) => {
      const b = $(sel);
      b.classList.toggle("active", which === k);
      b.setAttribute("aria-selected", which === k ? "true" : "false");
    });
    if (which === "app") loadLog();
    if (which === "klog") klFilesLoad();
    syncKlog();
    klRecSync();
  };

  /* ── Abfragen ───────────────────────────────────────────────────── */

  const refresh = async () => {
    let s = null;
    try { s = await api("/api/v1/status"); } catch { s = null; }
    if (s) {
      /* Ein Fehler beim Zeichnen ist keine verlorene Verbindung: er wird gemeldet, die Seite bleibt „verbunden“.
         Deshalb wird „verbunden“ vor dem Zeichnen gesetzt (Durchsicht 19.10.2026: ein Fehler im Zeichnen ließ die
         Anzeige nach einem Ausfall rot stehen). */
      const conn = $("#conn");
      conn.classList.add("on"); conn.classList.remove("off");
      document.body.classList.remove("offline");
      try {
        renderStatus(s);
        evaluateMonitorAlert(s);
        if (state.page === "system") renderCores(s);
      } catch (e) { console.error("Statusanzeige:", e); }
    } else {
      const conn = $("#conn");
      conn.classList.remove("on"); conn.classList.add("off");
      txt("#conn-text", "Keine Verbindung");
      fanVisual(NaN, false);
      document.body.classList.add("offline");   /* zeigt .offline-note */
    }
  };

  /* ── Spiele (1.46.0) ────────────────────────────────────────────────
   * Die Spiele-Reihe des Startbildschirms aus /api/v1/library, in der
   * Reihenfolge der Konsole. Cover kommen über /api/v1/library/cover und
   * dürfen im Browser-Cache bleiben: Ihre URL trägt den Zeitstempel der
   * Konsole und ändert sich mit dem Bild. */
  /* open: Karten mit aufgeklappten Infos — das Raster wird bei jedem Filtern
     und bei jedem Spielwechsel neu gebaut und soll sie dabei nicht zuklappen. */
  const gm = { list: [], meta: null, error: "", loaded: false,
               plat: "", q: "", sort: "recent", running: "", pop: "" /* Titel-ID, deren Infos-Fenster offen ist */,
               wanted: null /* {id, name, at}: Start, der an einem laufenden Spiel scheiterte */ };

  /* Manuelles Hochladen von AMPR-EMU-/PlayGo-Bibliotheken (eigener
     Backport-Ordner) und von fertig gebauten AMPR-EMU-Asset-Packs gab es
     beide einmal hier, beide am 02.10.2026 wieder entfernt: ShadowMountPlus'
     Overlay-Mount für einen eigenen Backport-Ordner schlägt bei
     exFAT-Ordner-Titeln zuverlässig mit "Operation not permitted" fehl und
     blockiert dann den Spielstart komplett (zweimal live reproduziert); das
     Asset-Pack-Hochladen funktionierte zwar technisch, wurde aber auf
     ausdrücklichen Wunsch ebenfalls entfernt. Die Erkennung, ob ein Spiel
     Backport/AMPR EMU/PlayGo selbst mitbringt (gmTags() unten), bleibt
     unverändert — die liest nur den Spielordner, baut nichts ein. */

  const gmRunningId = () => {
    const g = (state.status && state.status.game) || {};
    return g.foreground && g.title_id ? String(g.title_id) : "";
  };
  /* Läuft überhaupt, auch hinter dem Browser der Konsole: Dort steht das
     Spiel nie im Vordergrund, solange diese Seite offen ist. */
  const gmLiveId = () => {
    const g = (state.status && state.status.game) || {};
    return g.title_id ? String(g.title_id) : "";
  };

  const gmDate = (iso, withTime) => {
    if (!iso) return "—";
    const d = new Date(iso);
    if (isNaN(d.getTime())) return "—";
    return withTime
      ? d.toLocaleString(LOCALE, { day: "2-digit", month: "2-digit", year: "numeric",
                                    hour: "2-digit", minute: "2-digit" })
      : d.toLocaleDateString(LOCALE, { day: "2-digit", month: "2-digit", year: "numeric" });
  };

  const gmHasMods = (x) => !!(x.mods && x.mods.state === "checked"
    && (x.mods.backport || x.mods.ampr_emu || x.mods.playgo || x.mods.lz4 || x.mods.zstd));

  /* Form der Spieldaten (library.c, detect_storage): wie ShadowMountPlus sie
     meldet, sonst aus mount.lnk und /user/app geschlossen. */
  const GM_FORMATS = {
    folder: "Dump-Ordner",
    exfat:  "exFAT-Abbild (.exfat)",
    ffpkg:  "ffpkg (UFS-Abbild)",
    ffpfs:  "ffpfs (PFS-Abbild)",
    ffpfsc: "ffpfsc (komprimiertes PFS)",
    image:  "Abbild (ShadowMountPlus)",
    pkg:    "PKG (installiert)"
  };

  /* Das Laufwerk zu einem Pfad, wie die System-Seite es nennt. */
  const gmDrive = (p) => {
    if (!p) return "";
    if (/^\/(data|user)\//.test(p)) return "Interne SSD";
    const usb = p.match(/^\/mnt\/usb(\d)/);
    if (usb) return `usb${usb[1]}`;   /* wie die Konsole sie nennt (31.10.2026) */
    if (/^\/mnt\/ext[01]\//.test(p)) return "M.2-Erweiterung";
    return "";
  };
  const gmDir = (p) => (p && p.lastIndexOf("/") > 0 ? p.slice(0, p.lastIndexOf("/") + 1) : p || "");
  const gmBase = (p) => (p ? p.slice(p.lastIndexOf("/") + 1) : "");

  /* Das Format steht als Marke in derselben Reihe wie Backport, AMPR EMU und
     PlayGo: kurz auf der Karte, ausführlich im Hinweis (und unter „Infos &
     Metadaten"). Ein installiertes Paket heißt „Installiert“. Ob es ein echtes oder ein gefälschtes Paket (fpkg) ist, lässt
     sich nicht lesen: Beide liegen als /user/app/<ID>/app.pkg, mit denselben
     Angaben in der Datenbank — deshalb gibt es dafür keine eigene Marke. */
  const GM_FORMAT_TAGS = {
    folder: "Dump-Ordner",
    exfat:  "exFAT",
    ffpkg:  "ffpkg",
    ffpfs:  "ffpfs",
    ffpfsc: "ffpfsc",
    image:  "Abbild"
  };
  /* 29.10.2026: ein PS4Mount-Spiel liegt auch als app.pkg in /user/app, läuft aber vom USB-Laufwerk (library.c meldet
     "ps4mount"); es heißt „PS4Mount“, damit man es nicht für ein vom Paket-Installer installiertes hält. */
  /* 13.12.2026: PS4Mount ist nicht mehr Teil der App (Kraken Mount spielt PS4-Spiele seit 0.5.0 selbst). "ps4mount" heißt jetzt: die alte
     PS4Mount-Anmeldung hält das Spiel noch; es gehört im Reiter KrakenMount an Kraken Mount übergeben („PS4Mount (alt)“). */
  /* 17.11.2026: ein Spiel, das Kraken Mount (KrakenMount) eingehängt hat, meldet library.c als "fpkgmount"; es heißt „KrakenMount“, wie das PS4Mount-Spiel. */
  const gmFormatLabel = (x) => {
    if (x.format === "pkg" && x.ps4mount)
      return "PS4Mount (alt)";
    if (x.fpkgmount && (!x.format || x.format === "pkg"))
      return "KrakenMount";
    if (x.format === "pkg")
      return "Installiert";
    return GM_FORMAT_TAGS[x.format] || "";
  };

  /* Marken aus der Konsole (dump_lib.c): Disc, Stand der Installation, DLC, vorhandener Dump. Nur Anzeige. */
  const gmMarks = (x) => {
    const t = [];
    if (x.disc === "in")
      t.push(`<span class="gm-tag fmt" title="${esc("Spiel von Disc. Die Disc liegt im Laufwerk.")}">DISC</span>`);
    else if (x.disc === "out")
      t.push(`<span class="gm-tag bp" title="${esc("Spiel von Disc. Die Disc liegt nicht im Laufwerk.")}">${esc("Disc raus")}</span>`);
    const ins = x.install;
    if (ins) {
      const parts = ins.wanted
        ? ` ${`Laut Konsole sind ${ins.here} von ${ins.wanted} gewünschten Teilen da (${ins.chunks} insgesamt).`}` : "";
      if (ins.pending)
        t.push(`<span class="gm-tag bp" title="${esc(`Die Konsole lädt noch Teile dieses Spiels: ${ins.pct} % der Blöcke sind da.` + parts)}">${esc(`Installiert ${ins.pct} %`)}</span>`);
      else
        t.push(`<span class="gm-tag fmt" title="${esc(`${ins.pct} % der Blöcke sind da. Die Konsole holt oft nur die Teile, die sie braucht (Sprachen, Region); das Spiel kann trotzdem vollständig sein.` + parts)}">${esc(`${ins.pct} % installiert`)}</span>`);
    }
    if (x.dlc && x.dlc.length)
      t.push(`<span class="gm-tag fmt" title="${esc(x.dlc.map((d) => `${d.label} (${bytes(d.bytes)})`).join(" · "))}">${esc(`${x.dlc.length} DLC`)}</span>`);
    if (x.dump === "done")
      t.push(`<span class="gm-tag pg" title="${esc("Auf einem Laufwerk liegt ein Dump dieses Spiels (siehe Reiter Disc).")}">GEDUMPT</span>`);
    else if (x.dump === "unfinished")
      t.push(`<span class="gm-tag bp" title="${esc("Es gibt nur einen Dump, der nicht fertig wurde (siehe Reiter Disc).")}">UNFERTIG</span>`);
    return t;
  };

  /* Firmware, die das Spiel verlangt (10.11.2026): „FW 13.60“ aus der param.json (PS4-Titel: „PS4-FW“ aus der param.sfo). Ist ein Backport
     angewendet, steht die Firmware, die der Backport trägt: die SDK-Fassung der eboot.bin; was die param.json verlangt, steht im Hinweis.
     Nur Anzeige. */
  /* Verlangt die param.json eine neuere Firmware als die der Konsole? Ob das Spiel startet, entscheidet das SDK, mit dem es gebaut ist (die
     eboot.bin, sonst die param.json), nicht die Firmware, die die param.json nennt (23.11.2026: Marsupilami 2 an der Pro, param.json 13.60,
     eboot.bin SDK 12.00, Konsole 12.00, läuft ohne Backport). fits: das SDK passt, die Marke ist dann grau statt orange. */
  const gmFwFit = (x, m) => {
    const cfw = gm.meta && gm.meta.console_fw;
    const need = x.system_ver || "";
    if (x.platform === "PS4" || !cfw || !need || !(parseFloat(need) > parseFloat(cfw))) return { newer: false, fits: false, why: "", cfw };
    const sdk = (m && m.eboot_sdk) || x.sdk || "";
    const fits = !!sdk && parseFloat(sdk) <= parseFloat(cfw);
    const why = !fits ? `Neuer als die Firmware der Konsole (${cfw}).`
      : m && m.eboot_sdk ? `Neuer als die Firmware der Konsole (${cfw}). Die eboot.bin nutzt SDK ${sdk}, damit startet es trotzdem.`
      : `Neuer als die Firmware der Konsole (${cfw}). Laut param.json nutzt das Spiel SDK ${sdk}, damit startet es trotzdem.`;
    return { newer: true, fits, why, cfw };
  };

  const gmFw = (x) => {
    const m = x.mods && x.mods.state === "checked" ? x.mods : null;
    const ps4 = x.platform === "PS4";
    const need = x.system_ver || "";
    const name = (v) => `${ps4 ? "PS4-FW" : "FW"} ${v}`;
    if (m && m.backport && m.eboot_sdk && !ps4) {
      const why = `Backport: die Firmware, die der Backport trägt (SDK der eboot.bin ${m.eboot_sdk}).`
        + (need ? ` Laut param.json verlangt das Spiel ${need}.` : "");
      return { text: name(m.eboot_sdk), cls: "bp", title: why, backport: true };
    }
    if (!need) return null;
    const fit = gmFwFit(x, m);
    const why = (ps4 ? `Benötigte PS4-Firmware (param.sfo): ${need}` : `Benötigte Firmware (param.json): ${need}`)
      + (fit.newer ? ` · ${fit.why}` : "");
    return { text: name(need), cls: fit.newer && !fit.fits ? "bp" : "fmt", title: why, backport: false };
  };
  const gmFwTag = (fw) => `<span class="gm-tag ${fw.cls}" title="${esc(fw.title)}">${esc(fw.text)}</span>`;

  const gmTags = (x) => {
    const m = x.mods;
    const fmt = gmFormatLabel(x);
    const fw = gmFw(x);
    const t = fmt
      ? [`<span class="gm-tag fmt" title="${esc(x.ps4mount ? "PS4Mount (alt): noch von PS4Mount angemeldet – im Reiter KrakenMount an Kraken Mount übergeben" : fmt === "KrakenMount" ? "KrakenMount: ein Spiel, das Kraken Mount einhängt (FPKG, Spielordner oder Abbild), nicht installiert" : GM_FORMATS[x.format] || x.format)}">${esc(fmt)}</span>`]
      : [];
    if (fw && !fw.backport) t.push(gmFwTag(fw));
    gmMarks(x).forEach((s) => t.push(s));
    if (!m) return t.join("");
    if (m.state !== "checked") {
      /* Kurz, damit die Marke neben dem Format in eine Zeile passt; der Grund
         steht im Hinweis. */
      t.push(`<span class="gm-tag unk" title="${esc("Backport, AMPR EMU und PlayGo lassen sich gerade nicht prüfen. "
        + (m.reason || ""))}">Anpassungen unbekannt</span>`);
      return t.join("");
    }
    if (m.backport) {
      const why = [];
      if (m.eboot_sdk && x.sdk && m.eboot_sdk !== x.sdk)
        why.push(`eboot.bin auf SDK ${m.eboot_sdk} abgesenkt (param.json: SDK ${x.sdk})`);
      if (m.backport_libs > 0)
        why.push(`${m.backport_libs} Systembibliothek(en) im Ordner ${m.fakelib2 ? "fakelib2" : "fakelib"}`
          + (m.libs_from === "folder" ? " (Backport-Ordner neben dem Spiel)" : ""));
      t.push(`<span class="gm-tag bp" title="${esc(why.join(" · "))}">Backport</span>`);
      if (fw && fw.backport) t.push(gmFwTag(fw));
    }
    if (m.ampr_emu)
      t.push(`<span class="gm-tag ampr" title="${esc((m.fakelib2 ? "fakelib2" : "fakelib") + "/libSceAmpr.sprx"
        + (m.ampr_index ? " · ampr_emu.index vorhanden: die Emulation lief schon" : ""))}">AMPR EMU</span>`);
    if (m.lz4)
      t.push(`<span class="gm-tag ampr" title="ampr_assets.index · Das Spiel liegt in LZ4-Paketen">LZ4 gepackt</span>`);
    if (m.zstd)
      t.push(`<span class="gm-tag ng" title="ampr_zstd.index · Das Spiel liegt in zstd-Paketen (AMPR EMU NG)">zstd gepackt</span>`);
    if (m.playgo)
      t.push(`<span class="gm-tag pg" title="${esc((m.fakelib2 ? "fakelib2" : "fakelib") + "/libScePlayGo.sprx"
        + (m.playgo_log ? " · playlgo.log vorhanden" : ""))}">PlayGo</span>`);
    return t.join("");
  };

  /* Symbole der Spielkarten (Ansicht „kompakt“); in der großen Ansicht sind sie ausgeblendet */
  const GM_ICONS = {
    play: '<path d="M8 5v14l11-7z"/>',
    copy: '<rect x="9" y="9" width="11" height="11" rx="2"/><path d="M5 15V6a2 2 0 0 1 2-2h9"/>',
    move: '<path d="M4 12h12"/><path d="M12 7l5 5-5 5"/><path d="M20 5v14"/>',
    conv: '<path d="M5 8h13"/><path d="M14 4l4 4-4 4"/><path d="M19 16H6"/><path d="M10 12l-4 4 4 4"/>',
    pack: '<rect x="3" y="4" width="18" height="5" rx="1"/><path d="M5 9v9a2 2 0 0 0 2 2h10a2 2 0 0 0 2-2V9"/><path d="M10 13h4"/>',
    path: '<path d="M3 7a2 2 0 0 1 2-2h4l2 2h8a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z"/>',
    mount: '<path d="M12 4v10"/><path d="M8 10l4 4 4-4"/><path d="M5 19h14"/>',
    remount: '<path d="M20 12a8 8 0 1 1-2.3-5.7"/><path d="M20 4v5h-5"/>',
    unmount: '<path d="M12 5l7 8H5z"/><path d="M5 18h14"/>',
    del: '<path d="M4 7h16"/><path d="M9 7V4h6v3"/><path d="M6 7l1 13h10l1-13"/>',
    info: '<circle cx="12" cy="12" r="9"/><path d="M12 11v5"/><path d="M12 8h.01"/>'
  };
  const gmIco = (k) => `<svg class="gm-ico" viewBox="0 0 24 24" aria-hidden="true">${GM_ICONS[k] || ""}</svg>`;

  /* Die Knöpfe einer Karte: auf jeder Karte dieselben vier an derselben Stelle
     (Starten; Kopieren und Verschieben nebeneinander; Konvertieren darunter).
     So liegen sie in einer Reihe von Karten auf einer Linie, auch wenn eine
     Karte das eine oder andere nicht kann. Was nicht geht, ist ausgegraut, und
     der Hinweis dazu sagt warum. */
  const gmButtons = (x, live) => {
    const id = esc(x.title_id);
    const pkg = x.format === "pkg";
    const why = {
      launch: "Für diese Kachel gibt es keinen Startlink.",
      copy: pkg ? "Installierte Spiele (PKG) lassen sich nicht kopieren: Es gibt weder einen Ordner noch eine Abbilddatei."
        : !x.path ? "Wo die Spieldaten dieses Titels liegen, ist nicht bekannt."
        : "Dieses Spiel lässt sich nicht kopieren.",
      move: pkg ? "Installierte Spiele (PKG) lassen sich nicht verschieben."
        : !x.smp ? "Nur für Spiele, die ShadowMountPlus verwaltet."
        : "ShadowMountPlus kann dieses Spiel gerade nicht verschieben (Laufwerk nicht erreichbar, oder es bietet die Funktion nicht an).",
      convert: pkg ? "Installierte Spiele (PKG) lassen sich nicht konvertieren."
        : !x.path ? "Wo die Spieldaten dieses Titels liegen, ist nicht bekannt."
        : "Konvertieren geht nur bei Dump-Ordnern und bei Abbildern (exFAT, ffpkg, ffpfs, ffpfsc)."
    };
    /* Symbol und Hinweis sind nur für die Ansicht „kompakt“; in der großen Ansicht sieht man wie bisher nur den Text. */
    const btn = (cls, attrs, label, ok, reason, ico, hint) =>
      `<button type="button" class="btn${cls}" ${attrs}${hint ? ` data-hint="${esc(hint)}"` : ""}${ok ? "" : ` disabled title="${esc(reason)}"`}>${ico ? gmIco(ico) : ""}<span class="gm-lbl">${label}</span></button>`;
    /* Das laufende Spiel bekommt zusätzlich „Spiel beenden" (wie „Close App"
       in Elf Arsenal); die Seite fragt vorher nach. */
    const close = live
      ? `<button type="button" class="btn gm-close" data-close="${id}" title="Beendet das Spiel sofort, ohne Rückfrage. Was darin nicht gespeichert ist, geht verloren.">Spiel beenden</button>`
      : "";
    /* Aus- und einhängen über ShadowMountPlus (30.10.2026): hilft, wenn ein Spiel hängt oder nach Kopieren, Verschieben,
       Löschen neu erkannt werden soll. Eingehängt: „Neu einhängen“ und „Aushängen“, ausgehängt: „Einhängen“. Nicht, solange
       das Spiel läuft. */
    const rmWhy = pkg ? "Installierte Spiele (PKG) hängt ShadowMountPlus nicht ein."
      : !x.smp ? "Nur für Spiele, die ShadowMountPlus verwaltet."
      : live ? "Das Spiel läuft gerade. Erst beenden, dann aus- oder einhängen."
      : "Aus- und Einhängen braucht ShadowMountPlus ab 1.7beta10.";
    const rmOk = !!x.can_remount && !live;
    /* „Aushängen“ steht immer rechts neben „Einhängen“ / „Neu einhängen“ (14.11.2026), ist aber ausgegraut, solange das Spiel
       nicht eingehängt ist (es gäbe nichts auszuhängen). */
    const unmountWhy = rmOk ? "Das Spiel ist nicht eingehängt." : rmWhy;
    const remount = `${x.mounted
      ? btn("", `data-remount="remount" data-id="${id}"`, "Neu einhängen", rmOk, rmWhy, "remount", 'Hängt das Spiel aus und wieder ein; hilft, wenn es hängt.')
      : btn("", `data-remount="mount" data-id="${id}"`, "Einhängen", rmOk, rmWhy, "mount", 'Hängt das Spiel über ShadowMountPlus ein.')}
            ${btn("", `data-remount="unmount" data-id="${id}"`, "Aushängen", rmOk && !!x.mounted, unmountWhy, "unmount", 'Hängt das Spiel über ShadowMountPlus aus.')}`;
    /* läuft das Spiel schon, ist „Starten“ aus: ein zweiter Start desselben Titels kann die Konsole abstürzen lassen */
    return `${btn(" primary gm-start", `data-launch="${id}"`, "Starten", !!x.can_launch && !live, live ? "Das Spiel läuft schon." : why.launch, "play", 'Startet das Spiel. Läuft schon ein anderes, schließt die App es und startet dieses in einem Zug.')}
          ${close}
          <div class="gm-more">
            ${btn("", `data-copy="${id}"`, "Kopieren", !!x.can_copy, why.copy, "copy", 'Kopiert das Spiel (Ordner oder Abbild) auf ein anderes Laufwerk.')}
            ${btn("", `data-store="move" data-id="${id}"`, "Verschieben", !!x.can_move, why.move, "move", 'Verschiebt das Spiel über ShadowMountPlus auf ein anderes Laufwerk.')}
            ${btn(" gm-conv", `data-convert="${id}"`, "Konvertieren", !!(x.can_convert || x.can_unpack), why.convert, "conv", 'Wandelt einen Dump-Ordner in ein Abbild um oder ein Abbild in ein anderes Format.')}
            ${btn(" gm-apr", `data-apr="${id}"`, x.format === "folder" ? "LZ4-/zstd-Asset-Packs …" : "AMPR & APR-EMU …", !pkg && !!x.path, pkg ? "Installierte Spiele (PKG) haben keinen Spielordner." : why.copy, "pack", x.format === "folder" ? 'Packt die Spieldaten in LZ4- oder zstd-Pakete und stellt AMPR-Index, APR-EMU und PlayGo ein.' : 'Stellt AMPR-Index, APR-EMU und PlayGo ein. LZ4 und zstd gehen nur bei Dump-Ordnern.')}
            ${btn(" gm-del", `data-delete="${id}"`, "Löschen", true, "", "del", 'Löscht das Spiel von der Konsole. Die App fragt vorher nach.')}
            ${btn("", `data-gopath="${id}"`, "Pfad öffnen", !!x.path && !pkg, pkg ? "Ein installiertes Spiel (PKG) liegt nicht als Ordner oder Abbild vor." : why.copy, "path", 'Öffnet den Ordner des Spiels im Dateimanager.')}
            ${remount}
          </div>`;
  };

  const gmCard = (x, running, live) => {
    const m = x.mods && x.mods.state === "checked" ? x.mods : null;
    const rows = [
      ["Titel-ID", x.title_id],
      ["Content-ID", x.content_id || "—", "mono"],
      ["Version", x.version || "—"]
    ];
    /* Benötigte Firmware: bei PS5-Titeln requiredSystemSoftwareVersion aus
       param.json, bei PS4-Titeln SYSTEM_VER aus param.sfo — die PS4-Firmware,
       gegen die die Konsole nicht verglichen wird. */
    if (x.system_ver) {
      /* neuer als die Konsole: Warnung nur, wenn auch das SDK des Spiels nicht passt (23.11.2026) */
      const fit = gmFwFit(x, m);
      rows.push([x.platform === "PS4" ? "Benötigte PS4-Firmware" : "Benötigte Firmware",
                 fit.newer ? `${x.system_ver} (Konsole ${fit.cfw})` : x.system_ver,
                 fit.newer && !fit.fits ? "warn" : "", fit.why]);
    }
    if (m && m.backport && m.eboot_sdk && x.platform !== "PS4") rows.push(["Backport-Firmware", m.eboot_sdk]);
    if (x.sdk) rows.push(["SDK", x.sdk]);
    rows.push(["Spielzeit", x.played_s > 0 ? duration(x.played_s) : "—"]);
    rows.push(["Zuletzt gespielt", gmDate(x.last_played, true)]);
    rows.push(["Installiert", gmDate(x.installed, false)]);
    /* Bei eingehängten Spielen zählt die Konsole nur den Teil auf der
       internen SSD — die Spieldaten liegen woanders. */
    rows.push([x.source ? "Größe intern" : "Größe",
               x.size_bytes > 0 ? bytes(x.size_bytes) : "—"]);
    /* Wo die Daten wirklich liegen: bei einem Abbild die Datei, nicht der
       Ordner unter /mnt/shadowmnt, in den ShadowMountPlus es einhängt. */
    if (x.format || gmFormatLabel(x) === "KrakenMount") rows.push(["Format", x.ps4mount ? "PS4Mount (alt): noch von PS4Mount angemeldet – im Reiter KrakenMount an Kraken Mount übergeben" : gmFormatLabel(x) === "KrakenMount" ? "KrakenMount: ein Spiel, das Kraken Mount einhängt (FPKG, Spielordner oder Abbild), nicht installiert" : x.format === "pkg" && x.platform
      ? `${x.platform} PKG (installiert)` : (GM_FORMATS[x.format] || x.format)]);
    /* AMPR-Packs, egal in welchem Format das Spiel liegt (17.11.2026): bei Abbildern liest die App sie mit dem Abbild */
    if (m && (m.zstd || m.lz4))
      rows.push(["Gepackt", m.zstd ? "zstd (AMPR EMU NG) · ampr_zstd.index" : "LZ4 (APR-EMU) · ampr_assets.index"]);
    if (x.path) {
      const drive = gmDrive(x.path);
      rows.push(["Speicherort", gmDir(x.path), "mono"]);
      if (drive) rows.push(["Laufwerk", drive]);
      rows.push([x.format === "folder" || x.format === "pkg" ? "Ordner" : "Datei",
                 gmBase(x.path), "mono"]);
    }
    if (x.source && x.source.startsWith("/mnt/shadowmnt"))
      rows.push(["Eingehängt unter", x.source, "mono"]);
    else if (x.source && !x.path) rows.push(["Spieldaten", x.source, "mono"]);
    if (m && m.eboot_sdk && x.sdk && m.eboot_sdk !== x.sdk)
      rows.push(["eboot.bin", `SDK ${m.eboot_sdk}`]);
    if (m && m.fakelib && m.fakelib.length) {
      rows.push([m.fakelib2 ? "fakelib2" : "fakelib", m.fakelib.join(", ")
        + (m.fakelib_more ? ` +${m.fakelib_more}` : ""), "mono"]);
      rows.push(["Bibliotheken aus", m.libs_from === "folder"
        ? `dem Backport-Ordner (…/backports/${x.title_id})` : "dem Spielordner bzw. Abbild"]);
    }

    const initials = String(x.name || "").split(/\s+/)                 /* a game without a name must not empty the whole list */
      .map((w) => w.replace(NOT_LETTER_RE, "")).filter(Boolean)
      .slice(0, 2).map((w) => w[0]).join("").toUpperCase();
    const tags = gmTags(x);
    /* Die Angaben stehen hinter „Infos & Metadaten" und öffnen sich als
       Fenster über der Seite (gmPopOpen); die Karten bleiben so gleich hoch. */
    const open = gm.pop === x.title_id;
    /* Die leuchtende Linie und „läuft“ auch, wenn das Spiel hinter dem Browser der Konsole steht (29.10.2026) */
    const glow = running || live;
    return `<article class="gm-card${glow ? " running" : ""}">
      <div class="gm-cover">
        <span class="gm-fallback">${esc(initials || "?")}</span>
        <img src="${esc(x.cover)}" alt="" loading="lazy" decoding="async">
        ${x.platform ? `<span class="gm-plat">${esc(x.platform)}</span>` : ""}
        ${glow ? `<span class="gm-live">läuft</span>` : ""}
      </div>
      <div class="gm-body">
        <h3 title="${esc(x.name)}">${esc(x.name)}</h3>
        ${tags ? `<div class="gm-tags">${tags}</div>` : ""}
        <div class="gm-actions">
          <button type="button" class="btn gm-info" data-info="${esc(x.title_id)}" data-hint="Zeigt Titel-ID, Version, Format, Speicherort und weitere Angaben des Spiels."
            aria-expanded="${open ? "true" : "false"}">${gmIco("info")}<span class="gm-lbl">Infos &amp; Metadaten</span></button>
          <dl class="gm-meta" hidden>${rows.map(([k, v, cls, tip]) =>
            `<dt>${esc(k)}</dt><dd${cls ? ` class="${cls}"` : ""}${tip ? ` title="${esc(tip)}"` : ""}>${cls === "mono" ? esc(v).replace(/([/_-])/g, "$1<wbr>") : esc(v)}</dd>`).join("")}</dl>
          ${gmButtons(x, live)}
        </div>
      </div>
    </article>`;
  };

  /* „Starten" startet das Spiel direkt und vorn, wie der Homebrew Launcher
     (library.c, gemessen am 29.09.2026); läuft es schon im Hintergrund, holt
     die App es über den Link seiner Kachel nach vorn. Öffnet die Kachel nur
     eine Webseite, kommt eine Meldung mit Start-Taste.
     Läuft ein anderes Spiel, startet die App nichts und schickt auch keine
     Meldung: Sie fragt, ob genau dieses Spiel beendet und das gewünschte
     danach gestartet werden soll (Wunsch des Users, 03.10.2026). Erst nach
     „Ja" geht eine zweite Anfrage mit close=<Titel-ID> hinaus; die Konsole
     beendet das Spiel im Hintergrund und startet dann das neue (api.c).
     Ein und dasselbe Spiel wird nie zweimal gestartet — das brachte laut
     Elf Arsenal die Konsole zum Absturz. */
  const onPs5 = /PlayStation/i.test(navigator.userAgent);

  /* Im PS5-Browser startet ein Spiel hinter der Seite: Die Konsole nimmt
     der Seite im Vordergrund den Fokus nicht weg. Die App bittet deshalb die
     Systemoberfläche, zum Startbildschirm zu gehen — das schließt den
     Browser — und holt das Spiel dann über den Link seiner Kachel nach vorn
     (library.c, gemessen am 29.09.2026). Steht die Seite danach noch da,
     hat die Konsole nicht mitgespielt: Dann hilft die Kreistaste. */
  const gmShowStarted = (name, closing) => {
    let o = $("#gm-overlay");
    if (!o) {
      o = document.createElement("div");
      o.id = "gm-overlay";
      o.className = "gm-overlay";
      document.body.appendChild(o);
      o.addEventListener("click", () => o.remove());
    }
    /* role/aria und data-ov-close: ein Fenster wie die anderen – der Fokus kommt hinein und bleibt dort, Escape schließt es (Prüfung 30.11.2026) */
    const box = (text) => `<div class="gm-overlay-box" role="dialog" aria-modal="true">
        <b>▶ „${esc(name)}“ läuft</b>
        <p>${text}</p>
        <button type="button" class="btn" data-ov-close>OK</button>
      </div>`;
    const circle = "Drücke die Kreis-Taste, um diese Oberfläche zu schließen. "
                 + "Dahinter wartet das Spiel.";
    o.innerHTML = box(closing ? "Diese Oberfläche schließt sich, das Spiel kommt nach vorn."
                              : circle);
    if (closing) setTimeout(() => { if (o.isConnected) o.innerHTML = box(circle); }, 6000);
  };

  /* Das Beenden läuft auf der Konsole weiter, auch wenn diese Seite dabei
     verschwindet (im PS5-Browser schließt der Start den Browser). Solange sie
     da ist, fragt sie nach, wie es ausging. `next`: das Spiel, das danach
     gestartet werden soll — die Meldung sagt dann, dass es jetzt geht. */
  const gmFollowClose = async (next) => {
    for (let i = 0; i < 30; i++) {
      await new Promise((r) => setTimeout(r, 1000));
      let st;
      try { st = await api("/api/v1/library/close", { timeoutMs: 4000 }); } catch (e) { continue; }
      if (st.state === "done") {
        toast(next ? `${st.message} Jetzt kannst du „${next}“ starten.` : st.message);
        return;
      }
      if (st.state === "failed") { toast(st.message, "error"); return; }
    }
    toast("Keine Rückmeldung der Konsole. Was geschah, steht im Protokoll.", "error");
  };

  /* „Spiel beenden“ beendet sofort, ohne Rückfrage (Wunsch vom 03.10.2026).
     Gewarnt wird vorher, im Hinweis „läuft noch“ und am Knopf selbst. */
  const gmCloseGame = async (id, name, btn) => {
    if (btn) btn.disabled = true;
    /* Kam vorher der Hinweis „läuft noch“, nennt die Meldung danach das Spiel,
       das gestartet werden sollte. */
    const w = gm.wanted;
    gm.wanted = null;
    const next = w && w.id !== id && Date.now() - w.at < 120000 ? w.name : "";
    try {
      await api("/api/v1/library/close", { method: "POST", body: JSON.stringify({ id }) });
      toast(`„${name}“ wird beendet.`);
      await gmFollowClose(next);
    } catch (e) {
      toast(e.message, "error");
    }
    if (btn) setTimeout(() => { btn.disabled = false; }, 2000);
  };

  /* Ein Spiel über ShadowMountPlus aus- oder einhängen, ohne Rückfrage; danach zeigt die Liste den neuen Stand. */
  const gmRemount = async (id, action, btn) => {
    const g = gm.list.find((x) => x.title_id === id);
    const name = g ? g.name : id;
    btn.disabled = true;
    toast(action === "unmount" ? `„${name}“ wird ausgehängt …`
      : action === "remount" ? `„${name}“ wird neu eingehängt …` : `„${name}“ wird eingehängt …`);
    try {
      const r = await api("/api/v1/library/remount", { method: "POST", body: JSON.stringify({ id, action }), timeoutMs: 70000 });
      toast(`„${name}“: ${r.message || "erledigt."}`);
    } catch (e) {
      toast(e.message, "error");
    }
    await loadGames();
    if (btn && btn.isConnected) btn.disabled = false;      /* der Streifen baut sich bei gleichem Spiel nicht neu: der Knopf bliebe sonst gesperrt */
  };

  const gmLaunch = async (id, btn, close, hint) => {
    const g = gm.list.find((x) => x.title_id === id);
    const name = g ? g.name : hint || id;
    btn.disabled = true;
    try {
      /* up to two more launcher calls 3 s apart when ShadowMountPlus is busy for a moment (api.c start_retrying_busy): longer
         than the usual 8 s; up to 11 s more after a change inside the image (imgundo.c ps5tm_image_rest) */
      const r = await api("/api/v1/library/launch", { method: "POST", body: JSON.stringify(close ? { id, close: close.id } : { id }), timeoutMs: 30000 });
      if (r.state === "closing") {
        toast(`„${close.name}“ wird geschlossen, danach startet „${name}“.`);
        setTimeout(() => { btn.disabled = false; }, 3000);
        return;
      }
      if (r.already_starting) {
        toast(`„${name}“ startet bereits. Bitte einen Moment warten.`);
        setTimeout(() => { btn.disabled = false; }, 3000);
        return;
      }
      if (r.started || r.brought_forward || r.already_front) {
        toast(r.started ? `„${name}“ wird gestartet.`
          : r.brought_forward ? `„${name}“ wird nach vorn geholt.`
          : `„${name}“ läuft schon im Vordergrund.`);
        if ((r.started || r.brought_forward) && (r.on_console || onPs5))
          gmShowStarted(name, !!r.closing);
        setTimeout(() => { btn.disabled = false; }, 3000);
        return;
      }
      toast(r.already_running
        ? `„${name}“ läuft schon. Die Meldung auf der PS5 holt es nach vorn.`
        : r.other_running
          ? `Es läuft noch ein anderes Spiel. Auf der PS5 „Starten“ wählen, die Konsole fragt vor dem Schließen nach.`
          : `„${name}“: Meldung an die PS5 geschickt. Dort oben rechts „Starten“ wählen.`);
    } catch (e) {
      if (e.code === "other_running" && e.data && e.data.running && e.data.running.id && !close) {
        /* Nichts muss doppelt bestätigt werden (Wunsch vom 27.10.2026): „Starten“ schließt das laufende Spiel und
           startet das neue in einem Zug – die Konsole tut das nur, wenn die Anfrage genau dieses Spiel nennt (close). */
        const run = e.data.running;
        return gmLaunch(id, btn, { id: run.id, name: run.name || run.id }, hint);
      } else {
        toast(e.message, "error");
      }
    }
    setTimeout(() => { btn.disabled = false; }, 3000);
  };

  /* ── Original danach (18.11.2026) ──────────────────────────────────────
     Beim Konvertieren, Kopieren und Entpacken wählt man, was mit dem Original geschieht, wenn das Ergebnis fertig,
     zurückgelesen und geprüft ist: behalten (Vorgabe), löschen oder an einen Ort verschieben, den ShadowMountPlus nicht
     durchsucht. Die Konsole entscheidet und führt es aus (library/orig/…). Die Seite fragt den Plan (was geht, welche
     Laufwerke) einmal je Spiel beim Öffnen des Fensters, prüft den Zielordner, schickt die Wahl mit dem Start
     (orig_after, orig_dest; nur wenn nicht „behalten“) und zeigt danach die Zeile, die die Konsole dazu meldet.
     Löschen fragt beim Start zuerst und nennt den Namen (Regel seit 06.11.2026); Verschieben löscht nichts. Der alte
     Schalter „Abbild danach löschen“ des Entpackens ging in „Löschen“ auf (delete_source nimmt die Konsole weiter an). */
  const og = { id: "", plan: null, loading: false, err: "", gen: 0,
               after: "keep", touched: false, auto: false, mount: "", folder: "", check: null, checkKey: "", cbusy: false, cpend: false, ctimer: 0,
               pickOpen: false, pick: null, pickSeq: 0,
               w: null, st: 0, stBusy: false, stPend: false };

  /* OG-PURE-BEGIN: die reine Logik ohne Seite und Netz (ein Prüfskript schneidet genau diesen Abschnitt aus) */
  const OG_LIVE = { waiting: 1, running: 1 };
  /* Pfad ohne doppelte Schrägstriche, „.“ und „..“; "" bei leerem Pfad oder wenn „..“ über die Wurzel hinausführt. */
  const ogNorm = (p) => {
    const s = String(p == null ? "" : p).trim();
    if (!s) return "";
    const out = [];
    for (const seg of s.split("/")) {
      if (!seg || seg === ".") continue;
      if (seg === "..") { if (!out.length) return ""; out.pop(); continue; }
      out.push(seg);
    }
    return (s.charAt(0) === "/" ? "/" : "") + out.join("/");
  };
  /* Der Ordner aus dem Feld als absoluter Pfad: ohne „/“ am Anfang gilt er unterhalb des gewählten Datenträgers. */
  const ogResolveDest = (mount, folder) => {
    const f = String(folder == null ? "" : folder).trim();
    if (!f) return "";
    if (f.charAt(0) === "/") return ogNorm(f);
    const m = ogNorm(mount);
    return m ? ogNorm(`${m === "/" ? "" : m}/${f}`) : "";
  };
  const ogInside = (path, mount) => {
    const m = ogNorm(mount);
    return !!m && (path === m || m === "/" || path.indexOf(`${m}/`) === 0);
  };
  /* Eine Ebene höher, aber nie über den Datenträger hinaus. */
  const ogParent = (path, mount) => {
    const m = ogNorm(mount);
    const i = path.lastIndexOf("/");
    const up = i > 0 ? path.slice(0, i) : "/";
    return m && !ogInside(up, m) ? m : up;
  };
  const ogDefaultDest = (plan, d) => (!d ? "" : ogNorm(d.default_dest || `${d.mount}/${(plan && plan.default_folder) || ""}`));
  /* Vorbelegung: ein anderes Laufwerk als das des Originals, auf dem das Original Platz hat; sonst das erste andere, sonst das erste. */
  const ogPickDrive = (plan) => {
    const ds = Array.isArray(plan && plan.drives) ? plan.drives.filter((d) => d && d.mount) : [];
    const src = plan && plan.source ? plan.source.mount : "";
    const need = plan && plan.source ? Number(plan.source.size_bytes) || 0 : 0;
    return ds.find((d) => d.mount !== src && (Number(d.free_bytes) || 0) >= need)
        || ds.find((d) => d.mount !== src) || ds[0] || null;
  };
  /* Der Datenträger wechselt: Liegt der Ordner unterhalb des alten, bleibt sein Unterordner; sonst gilt die Vorgabe des neuen. */
  const ogRebase = (plan, oldMount, d, folder) => {
    const o = ogNorm(oldMount), f = ogNorm(folder);
    if (o && o !== "/" && f && ogInside(f, o)) return ogNorm(`${d.mount}/${f.slice(o.length)}`);
    return ogDefaultDest(plan, d);
  };
  /* Der Hinweis „Original und Ergebnis liegen beide im Suchordner“ bei „Behalten“: nur wenn das Ergebnis in einen Suchordner von
     ShadowMountPlus geht. Konvertieren/Kopieren: Art „Spielbar mit ShadowMountPlus“ (homebrew); „Spielbar mit Kraken Mount“ geht nach Kraken-Games,
     das ShadowMountPlus nicht durchsucht (ein FPKG immer). Entpacken: immer (das Ergebnis liegt in <Laufwerk>/homebrew). */
  const ogKeepWarn = (ctx) => !!ctx && (ctx.kind === "unpack" || (ctx.mode === "homebrew" && !ctx.fpkg));
  /* Die Übergabe an Kraken Mount (14.12.2026, Wunsch des Users): ein PS4-Paket für Kraken Mount. Kraken Mount nimmt es erst an, wenn kein anderes Werkzeug
     den Titel mehr angemeldet hat (an der Slim: „in app.db but not Kraken Mount's“, solange ShadowMountPlus das Original hielt). „Verschieben“ oder
     „Löschen“ meldet das Original ab (ShadowMountPlus' eigenes Deinstallieren bzw. das Löschen über Kraken Mount) und räumt es weg; danach lässt die
     Konsole Kraken Mount gleich neu suchen (origafter.c). Darum ist dort „Verschieben“ vorgewählt, solange man selbst nichts gewählt hat – aber nur,
     wenn Kraken Mount läuft: Ist es aus, fehlte das Spiel danach auf dem Startbildschirm, ohne dass es jemand so gewählt hätte (Prüfung 16.12.2026). */
  const ogHandover = (ctx) => !!ctx && ctx.kind === "convert" && !!ctx.ps4pkg && ctx.mode === "kraken";
  /* Die Felder der Start-Anfrage: nur wenn nicht „behalten“. */
  const ogFields = (s) => {
    /* orig_path: das Original, das die Seite gezeigt und bestätigt hat; liegt der Titel beim Start woanders, lehnt die Konsole ab (Prüfung 18.11.2026, F-301) */
    const seen = s.plan && s.plan.source && s.plan.source.path ? { orig_path: String(s.plan.source.path) } : {};
    if (s.after === "delete") return Object.assign({ orig_after: "delete" }, seen);
    if (s.after === "move") return Object.assign({ orig_after: "move", orig_dest: ogResolveDest(s.mount, s.folder) }, seen);
    return {};
  };
  /* Die Zeile unter dem Ordner (cls ok / err / warn / wait) und ob sie den Start sperrt. */
  const ogCheckView = (s) => {
    const dest = ogResolveDest(s.mount, s.folder);
    if (!dest) return { cls: "err", icon: "✕", blocks: true, note: "",
                        text: s.mount || (s.plan && s.plan.drives && s.plan.drives.length) ? "Bitte einen Ordner angeben." : "Kein Laufwerk gefunden." };
    const c = s.check;
    if (!c || s.checkKey !== `${s.id}|${dest}`) return { cls: "wait", icon: "", text: "Die Prüfung läuft …", blocks: true, note: "" };
    const bad = c.level === "error" || c.can_move === false;
    const cls = bad ? "err" : c.level === "warn" ? "warn" : "ok";
    return { cls, icon: bad ? "✕" : cls === "warn" ? "⚠" : "✓", blocks: bad,
             text: c.text || (bad ? "Dorthin kann nicht verschoben werden." : "Der Ordner passt."),
             note: bad ? "" : `Das Original wird nach ${c.target || dest} verschoben, sobald das Ergebnis zurückgelesen und geprüft ist.` };
  };
  /* Warum der Start (noch) nicht geht, oder "". Ohne Plan oder bei „Behalten“ sperrt nichts. */
  const ogBlockWhy = (s) => {
    if (!s.plan) return "";
    if (s.after === "delete") return s.plan.can_delete ? "" : (s.plan.delete_why || "Löschen ist bei diesem Spiel nicht möglich.");
    if (s.after !== "move") return "";
    if (!s.plan.can_move) return s.plan.move_why || "Verschieben ist bei diesem Spiel nicht möglich.";
    const v = ogCheckView(s);
    return v.blocks ? v.text : "";
  };
  const ogMatch = (items, kind, id) => (Array.isArray(items) ? items : []).find((it) => it && it.kind === kind && it.id === id) || null;
  /* Gehört der Eintrag der Konsole zu diesem Vorgang? w.base: undefined = kein Vergleichswert (das Fenster hat den Vorgang nicht
     gestartet: nur ein laufender Eintrag), null = vor dem Start gab es keinen Eintrag (jeder ist von diesem Vorgang), Zahl = updated_ms
     des Eintrags vor dem Start (nur ein neuerer), "fail" = die Abfrage vor dem Start ging fehl (laufend, oder schon laufend gesehen). */
  const ogItemVisible = (it, w) => {
    if (!it) return false;
    const live = !!OG_LIVE[it.state];
    const b = w ? w.base : undefined;
    if (b === null) return true;
    if (typeof b === "number") return Number(it.updated_ms) > b;
    if (b === "fail") return live || !!(w && w.seenLive);
    /* ohne Vergleichswert, aber mit dem Beginn des Auftrags (w.jobMs, monotone Uhr der Konsole): Die Wahl wird kurz vor dem Start ihres
       Auftrags notiert (armed_ms). So zeigt auch ein später wieder geöffnetes Fenster, wie „Original danach“ ausging (Prüfung 04.12.2026:
       Es zeigte nur einen laufenden Eintrag, ein fertiger erschien nie). */
    const armed = Number(it.armed_ms) || 0, began = Number(w && w.jobMs) || 0;
    if (armed > 0 && began > 0) return armed <= began && began - armed < 60000;
    return live;
  };
  /* OG-PURE-END */

  const ogCtx = () => {
    if (cp.view === "cvplan") return { kind: "convert", id: cv.id, mode: cv.mode, fpkg: cvIsFpkg(cv.op), ps4pkg: cvIsPs4Pkg(cv.op) };
    if (cp.view === "plan") return { kind: "copy", id: cp.id, mode: cp.mode, fpkg: false };
    if (cp.view === "mvplan" && mv.op === "unpack") return { kind: "unpack", id: mv.id, mode: "homebrew", fpkg: false };
    return null;
  };
  /* Gibt es für dieses Spiel die Wahl (oder lädt sie noch)? Wenn nicht, bleiben die alten Warnungen der Fenster stehen. */
  const ogOffered = (id) => og.id === id && !!(og.plan || og.loading);
  const ogBlockNow = () => { const c = ogCtx(); return c && og.plan && og.id === c.id ? ogBlockWhy(og) : ""; };
  /* Die Vorwahl der Übergabe: „Verschieben“, wenn das Fenster ein PS4-Paket für Kraken Mount baut und man „Original danach“ noch nicht selbst gewählt hat;
     wechselt das Format oder die Art wieder weg, wird die eigene Vorwahl zurückgenommen. true, wenn sich die Wahl geändert hat. */
  const ogAutoHandover = () => {
    const c = ogCtx();
    if (!c || !og.plan || og.id !== c.id || og.touched) return false;
    const want = ogHandover(c) && !!og.plan.can_move && !!og.plan.kraken_running;
    if (want && og.after === "keep") { og.after = "move"; og.auto = true; ogCheckSoon(true); return true; }
    if (!want && og.auto && og.after === "move") { og.after = "keep"; og.auto = false; og.pickOpen = false; og.pick = null; og.pickSeq++; return true; }
    return false;
  };

  const ogClose = () => {
    og.gen++;
    clearTimeout(og.ctimer);
    clearTimeout(og.st);
    og.id = ""; og.plan = null; og.loading = false; og.err = ""; og.after = "keep"; og.touched = false; og.auto = false; og.mount = ""; og.folder = "";
    og.check = null; og.checkKey = ""; og.cbusy = false; og.cpend = false;
    og.pickOpen = false; og.pick = null; og.pickSeq++;
    og.w = null; og.stBusy = false; og.stPend = false;
  };

  /* Die Fenster zeichnen sich bei jeder Wahl neu; „Original danach“ hat dazu seinen eigenen Kasten (#og-box), den nur es selbst neu zeichnet. */
  const ogRerender = () => {
    if (cp.view === "cvplan") cvRenderPlan();
    else if (cp.view === "plan") cpRenderPlan();
    else if (cp.view === "mvplan") mvRenderPlan();
  };

  const ogPickHtml = () => {
    const k = og.pick;
    if (!k) return "";
    const rows = (k.dirs || []).map((n) => `<button type="button" class="fm-pick-row og-row" data-og="nav" data-path="${esc(fmJoin(k.path, n))}">
        <span class="fm-ico dir">${FM_ICO.dir}</span><span class="fm-name">${esc(n)}</span></button>`).join("");
    const list = k.busy ? `<p class="fm-pick-empty">wird geladen …</p>`
      : k.err ? `<p class="cp-err og-pick-err">${esc(k.err)}</p>`
      : rows || `<p class="fm-pick-empty">Keine Unterordner</p>`;
    const atTop = !k.path || k.path === ogNorm(og.mount);
    return `<div class="og-pick" id="og-pick">
        <p class="muted og-pick-cur">Aktuell: <b>${esc(k.path)}</b></p>
        <div class="fm-pick-list">${list}</div>
        <div class="og-pick-bar">
          <button type="button" class="btn" data-og="up"${atTop || k.busy ? " disabled" : ""}>Zurück</button>
          <button type="button" class="btn" data-og="pickclose">Abbrechen</button>
          <button type="button" class="btn primary" data-og="pickok"${k.busy || k.err ? " disabled" : ""}>Diesen Ordner wählen</button>
        </div>
      </div>`;
  };

  const ogCheckHtml = () => {
    const v = ogCheckView(og);
    return { cls: v.cls, html: `${v.icon ? `<span class="og-ic" aria-hidden="true">${v.icon}</span> ` : ""}<span>${esc(v.text)}</span>`
      + (v.note ? `<p class="muted og-note">${esc(v.note)}</p>` : "") };
  };

  const ogMoveHtml = (p) => {
    const ds = Array.isArray(p.drives) ? p.drives.filter((d) => d && d.mount) : [];
    const here = p.source ? p.source.mount : "";
    const chips = ds.map((d) => {
      const on = d.mount === og.mount;
      const free = d.free_bytes != null && Number.isFinite(Number(d.free_bytes)) ? ` · ${cpBytes(Number(d.free_bytes))} frei` : "";
      return `<button type="button" class="fm-pick-place" data-og="drive" data-mount="${esc(d.mount)}" aria-pressed="${on}"${on ? ' aria-current="true"' : ""}>${esc(d.label || d.mount)}${free}${d.mount === here ? " · hier liegt das Original" : ""}</button>`;
    }).join("");
    const c = ogCheckHtml();
    return `<div class="cp-sub og-move">
        <h5>Datenträger</h5>
        <div class="fm-pick-places og-drives" role="group" aria-label="Datenträger">${chips || `<p class="muted">Kein Laufwerk gefunden.</p>`}</div>
        <h5>Ordner</h5>
        <div class="cv-name">
          <input type="text" name="og-folder" value="${esc(og.folder)}" maxlength="400" spellcheck="false" autocomplete="off" aria-label="Ordner auf dem Datenträger">
          <button type="button" class="btn" data-og="pick">Ordner wählen</button>
        </div>
        ${og.pickOpen ? ogPickHtml() : ""}
        <div id="og-check" class="og-check ${c.cls}" aria-live="polite">${c.html}</div>
      </div>`;
  };

  /* Der Kasten „Original danach“: drei Optionen; was der Plan sperrt, bleibt sichtbar mit dem Grund; unter „Verschieben“ Datenträger,
     Ordner und die Prüfung; unter „Löschen“ und „Behalten“ je ein Hinweis. */
  const ogBoxInner = () => {
    const ctx = ogCtx();
    if (!ctx || og.id !== ctx.id) return "";
    const head = `<h4 class="cp-step">Original danach</h4>`;
    const p = og.plan;
    if (!p) {
      return head + (og.loading ? `<p class="muted">Wird geladen …</p>`
        : `<p class="muted">Die Wahl „Original danach“ ist gerade nicht verfügbar. Das Original bleibt, wo es ist.</p>${og.err ? `<p class="muted og-err">${esc(og.err)}</p>` : ""}`);
    }
    const row = (v, title, desc, why) => `<label class="cp-choice${why ? " off" : ""}">
        <input type="radio" name="og-after" value="${v}" ${og.after === v ? "checked" : ""} ${why ? "disabled" : ""}>
        <span class="cp-choice-text"><b>${title}</b><span class="muted">${desc}</span>${why ? `<span class="cp-why">${esc(why)}</span>` : ""}</span></label>`;
    const src = p.source || {};
    const name = p.name || gmName(og.id);
    const size = Number(src.size_bytes) > 0 ? bytes(src.size_bytes) : "";
    const delWhy = p.can_delete ? "" : (p.delete_why || "Löschen ist bei diesem Spiel nicht möglich.");
    const movWhy = p.can_move ? "" : (p.move_why || "Verschieben ist bei diesem Spiel nicht möglich.");
    const list = row("keep", "Behalten", "Das Original bleibt, wo es ist (Vorgabe).", "")
      + row("delete", "Löschen", ctx.kind === "unpack"
          ? "Erst wenn das Spiel im Zielordner liegt und ShadowMountPlus das Entpacken als gelungen meldet. Die App fragt vorher und nennt den Namen."
          : "Erst nach dem Zurücklesen und Prüfen des Ergebnisses. Die App fragt vorher und nennt den Namen.", delWhy)
      + row("move", "Verschieben", "An einen Ort, den weder ShadowMountPlus noch Kraken Mount durchsucht.", movWhy)
      + (og.after === "move" && !movWhy ? ogMoveHtml(p) : "");
    const warn = og.after === "delete" && !delWhy
      ? `<div class="cp-warn"><span aria-hidden="true">⚠</span> ${size
          ? `Gelöscht wird „${esc(name)}“ (${esc(size)}) aus ${esc(src.path || "")}. Spielstände bleiben.`
          : `Gelöscht wird „${esc(name)}“ aus ${esc(src.path || "")}. Spielstände bleiben.`}</div>`
      : og.after === "keep" && ogKeepWarn(ctx)
        ? `<div class="cp-warn"><span aria-hidden="true">⚠</span> Ergebnis und Original liegen beide in einem Ordner, den ShadowMountPlus durchsucht: Er meldet dasselbe Spiel zweimal.${p.kraken_running
            ? ` <span>Kraken Mount läuft: Es kann das Ergebnis statt des Originals als Quelle des Spiels nehmen, denn beide haben dieselbe Titel-ID.</span>` : ""}</div>` : "";
    const hand = !ogHandover(ctx) ? ""
      : !p.kraken_running
        ? (og.after === "keep"
          ? `<div class="cp-warn"><span aria-hidden="true">⚠</span> Übergabe an Kraken Mount: Kraken Mount läuft gerade nicht. Es richtet das PS4-Paket erst ein, wenn es läuft und das Original nirgends mehr angemeldet ist. Schalte es zuerst im Reiter „KrakenMount“ ein.</div>`
          : `<div class="cp-warn"><span aria-hidden="true">⚠</span> Übergabe an Kraken Mount: Kraken Mount läuft gerade nicht. Nach dem Prüfen meldet die App das Original ab und räumt es weg; das Spiel fehlt dann auf dem Startbildschirm, bis Kraken Mount läuft und das PS4-Paket eingerichtet hat. Schalte es am besten zuerst im Reiter „KrakenMount“ ein.</div>`)
      : og.after === "keep"
        ? `<div class="cp-warn"><span aria-hidden="true">⚠</span> Übergabe an Kraken Mount: Solange das Original angemeldet ist (bei ShadowMountPlus oder Kraken Mount), nimmt Kraken Mount das PS4-Paket nicht an. Mit „Verschieben“ oder „Löschen“ meldet die App das Original nach dem Prüfen ab und räumt es weg, danach sucht Kraken Mount gleich neu und richtet das Paket ein.</div>`
        : og.after === "move"
          ? `<p class="muted og-handover">Übergabe an Kraken Mount: Nach dem Prüfen meldet die App das Original ab (bei ShadowMountPlus oder Kraken Mount) und verschiebt es, danach sucht Kraken Mount gleich neu und richtet das PS4-Paket ein. Spielstände bleiben.</p>`
          : `<p class="muted og-handover">Übergabe an Kraken Mount: Nach dem Prüfen meldet die App das Original ab (bei ShadowMountPlus oder Kraken Mount) und löscht es, danach sucht Kraken Mount gleich neu und richtet das PS4-Paket ein. Spielstände bleiben.</p>`;
    return `${head}<div class="cp-list">${list}</div>${warn}${hand}`;
  };

  const ogPaint = () => {
    const box = $("#og-box");
    if (!box) return;
    const html = ogBoxInner();
    if (box.__h === html) return;
    box.__h = html;
    box.innerHTML = html;
  };
  /* Der Kasten zeichnet sich bei einer Wahl neu; der Fokus (Controller, Tastatur) soll auf dem Bedienelement bleiben, das gerade gewählt wurde. */
  const ogRefocus = (sel, test) => {
    const f = $$(sel).find(test);
    if (f) { try { f.focus({ preventScroll: true }); } catch (e) { f.focus(); } }
  };
  /* Nur die Prüfzeile unter dem Ordner: Das Eintippen darf das Feld nicht neu bauen (der Fokus ginge verloren). */
  const ogPaintCheck = () => {
    const el = $("#og-check");
    if (!el) return;
    const c = ogCheckHtml();
    const cls = `og-check ${c.cls}`;
    if (el.className !== cls) el.className = cls;
    if (el.__h !== c.html) { el.__h = c.html; el.innerHTML = c.html; }
  };

  /* Die Start- und Warteschlangen-Knöpfe des offenen Fensters: Was die Prüfung von „Verschieben“ sperrt, sperrt sie hier. Freigeben
     tut sie nur, was das Fenster selbst freigegeben hat (cv.fresh: die Prüfung vor dem Start ist für den jetzigen Stand da). */
  const ogSyncButtons = () => {
    const ctx = ogCtx();
    if (!ctx) return;
    const blocked = !!ogBlockNow();
    const st = $('#cp-body [data-cp="start"]'), qu = $('#cp-body [data-cp="queue"]');
    if (ctx.kind === "convert") {
      const c = cv.fresh ? cv.check : null;
      if (st) st.disabled = blocked || !(c && c.can_start);
      if (qu) qu.disabled = blocked || !(c && c.can_queue);
    } else if (st) {
      st.disabled = blocked || !(ctx.kind === "copy" ? cp.ready : mv.ready);
    }
  };
  /* Nach jedem Zeichnen eines Plan-Fensters. */
  const ogRendered = () => {
    if (!og.plan || !ogCtx()) return;
    if (og.after === "move") ogCheckSoon(true);
    ogPaintCheck();
    ogSyncButtons();
  };

  const ogCheckSoon = (now) => {
    clearTimeout(og.ctimer);
    og.ctimer = setTimeout(ogCheckRun, now ? 0 : 350);
  };
  /* Die Prüfung des Zielordners: immer nur eine Frage zugleich; eine Antwort für einen Ordner, der inzwischen ein anderer ist, bleibt
     gespeichert (mit dem Ordner, für den sie galt) und zählt nicht: Die Zeile zeigt dann „Die Prüfung läuft …“, bis die neue da ist. */
  const ogCheckRun = async () => {
    if (!og.plan || og.after !== "move" || !ogCtx()) return;
    const gen = og.gen;
    const dest = ogResolveDest(og.mount, og.folder);
    if (!dest) { ogPaintCheck(); ogSyncButtons(); return; }
    const key = `${og.id}|${dest}`;
    if (og.check && og.checkKey === key && !og.check.fail) { ogPaintCheck(); ogSyncButtons(); return; }
    if (og.cbusy) { og.cpend = true; return; }
    og.cbusy = true;
    ogPaintCheck();
    ogSyncButtons();
    let res;
    try {
      res = await api(`/api/v1/library/orig/check?id=${encodeURIComponent(og.id)}&dest=${encodeURIComponent(dest)}`, { timeoutMs: 30000 });
      if (!res || typeof res !== "object") throw new Error("Die Antwort der Konsole war nicht lesbar.");
    } catch (e) {
      res = { level: "error", can_move: false, fail: true, text: e && e.message ? e.message : "" };
    }
    if (gen !== og.gen) return;
    og.cbusy = false;
    og.check = res;
    og.checkKey = key;
    ogPaintCheck();
    ogSyncButtons();
    if (og.cpend) { og.cpend = false; ogCheckRun(); }
  };

  /* Der Plan der Konsole: einmal je Spiel, solange das Fenster offen ist (nicht bei jedem Zeichnen). Fehlt er, bleibt das Original
     unberührt und das Fenster sagt es; die Seite stürzt nie daran ab. */
  const ogLoad = (id) => {
    if (!id) return;
    if (og.id === id && (og.plan || og.loading || og.err)) return;
    og.gen++;
    clearTimeout(og.ctimer);
    const gen = og.gen;
    Object.assign(og, { id, plan: null, loading: true, err: "", after: "keep", touched: false, auto: false, mount: "", folder: "", check: null, checkKey: "",
                        cbusy: false, cpend: false, pickOpen: false, pick: null });
    og.pickSeq++;
    api(`/api/v1/library/orig/plan?id=${encodeURIComponent(id)}`, { timeoutMs: 30000 }).then((p) => {
      if (gen !== og.gen) return;
      if (!p || typeof p.source !== "object" || !p.source) throw new Error("Die Antwort der Konsole war nicht lesbar.");
      og.plan = p;
      const d = ogPickDrive(p);
      og.mount = d ? d.mount : "";
      og.folder = ogDefaultDest(p, d);
      ogAutoHandover();
    }).catch((e) => {
      if (gen !== og.gen) return;
      og.err = e && e.message ? e.message : "";
    }).then(() => {
      if (gen !== og.gen) return;
      og.loading = false;
      const ctx = ogCtx();
      /* ging die Wahl nicht auf, brauchen die Fenster ihre alten Warnungen wieder: dann zeichnen sie sich neu */
      if (!og.plan && ctx && ogKeepWarn(ctx)) ogRerender(); else { ogPaint(); ogRendered(); }
    });
  };

  const ogSetDrive = (mount) => {
    const p = og.plan;
    const d = p && (Array.isArray(p.drives) ? p.drives : []).find((x) => x && x.mount === mount);
    if (!d) return;
    if (d.mount !== og.mount) {
      og.folder = ogRebase(p, og.mount, d, og.folder);
      og.mount = d.mount;
      og.pickOpen = false; og.pick = null; og.pickSeq++;
      ogPaint();
      ogRefocus('#og-box [data-og="drive"]', (x) => x.dataset.mount === mount);
    }
    ogCheckSoon(true);
    ogSyncButtons();
  };
  const ogChange = (t) => {
    const n = t.name || "";
    if (n === "og-after") {
      if (!["keep", "delete", "move"].includes(t.value)) return;
      og.after = t.value;
      og.touched = true; og.auto = false;                          /* die eigene Wahl gilt; die Übergabe wählt danach nichts mehr vor */
      if (og.after !== "move") { og.pickOpen = false; og.pick = null; og.pickSeq++; }
      ogPaint();
      ogRefocus('#og-box input[name="og-after"]', (x) => x.value === t.value);
      ogRendered();
    } else if (n === "og-folder") {
      og.folder = t.value;
      ogCheckSoon(true);
      ogSyncButtons();
    }
  };
  /* Beim Tippen: gleich als „wird geprüft“ zeigen (der Start ist gesperrt), gefragt wird nach einer kurzen Pause. */
  const ogFolderInput = (v) => {
    og.folder = v;
    ogPaintCheck();
    ogSyncButtons();
    ogCheckSoon(false);
  };

  /* Die kleine Ordnerauswahl unter dem Feld: nur Unterordner, auf den Datenträger beschränkt, mit „Zurück“ und „Diesen Ordner wählen“.
     Sie öffnet im Ordner des Feldes, oder im nächsten vorhandenen darüber (der Vorgabeordner liegt oft noch nicht da). */
  const ogPickList = async (path) => {
    const d = await api(`/api/v1/files/list?path=${encodeURIComponent(path)}`, { timeoutMs: 20000 });
    const dirs = (Array.isArray(d.entries) ? d.entries : []).filter((e) => e && e.type === "dir" && e.name).map((e) => String(e.name));
    dirs.sort((a, b) => a.localeCompare(b, undefined, { numeric: true, sensitivity: "base" }));
    return { path: ogNorm(d.path || path) || path, dirs, err: "", busy: false };
  };
  const ogPickGo = async (path) => {
    const seq = ++og.pickSeq;
    og.pickOpen = true;
    og.pick = { path, dirs: null, err: "", busy: true };
    ogPaint();
    try {
      const k = await ogPickList(path);
      if (seq !== og.pickSeq) return;
      og.pick = k;
    } catch (e) {
      if (seq !== og.pickSeq) return;
      og.pick = { path, dirs: [], err: e && e.message ? e.message : "Der Ordner lässt sich nicht lesen.", busy: false };
    }
    ogPaint();
    ogPickFocus();
  };
  /* Nach jedem Laden der Auswahl: der Fokus auf die erste Zeile, sonst auf „Diesen Ordner wählen“ (die Zeilen sind neu gezeichnet). */
  const ogPickFocus = () => {
    if ($$("#og-pick .og-row").length) ogRefocus("#og-pick .og-row", () => true);
    else ogRefocus('#og-pick [data-og="pickok"]', (x) => !x.disabled);
  };
  const ogPickOpen = async () => {
    const mount = ogNorm(og.mount);
    if (!mount) return;
    const seq = ++og.pickSeq;
    og.pickOpen = true;
    og.pick = { path: mount, dirs: null, err: "", busy: true };
    ogPaint();
    let path = ogResolveDest(og.mount, og.folder);
    if (!path || !ogInside(path, mount)) path = mount;
    for (let i = 0; i < 16; i++) {
      try {
        const k = await ogPickList(path);
        if (seq !== og.pickSeq) return;
        og.pick = k;
        ogPaint();
        ogPickFocus();
        return;
      } catch (e) {
        if (seq !== og.pickSeq) return;
        if (path === mount) {
          og.pick = { path, dirs: [], err: e && e.message ? e.message : "Der Ordner lässt sich nicht lesen.", busy: false };
          ogPaint();
          ogPickFocus();
          return;
        }
        path = ogParent(path, mount);
      }
    }
  };
  const ogPickChoose = () => {
    const k = og.pick;
    if (!k || k.busy || k.err || !k.path) return;
    og.folder = k.path;
    og.pickOpen = false; og.pick = null; og.pickSeq++;
    ogPaint();
    ogRefocus('#og-box [data-og="pick"]', () => true);
    ogCheckSoon(true);
    ogSyncButtons();
  };
  const ogClick = (b) => {
    const a = b.dataset.og;
    if (a === "drive") ogSetDrive(b.dataset.mount || "");
    else if (a === "pick" || a === "pickclose") {
      if (og.pickOpen && a === "pick" || a === "pickclose") {
        og.pickOpen = false; og.pick = null; og.pickSeq++;
        ogPaint();
        ogRefocus('#og-box [data-og="pick"]', () => true);
      } else ogPickOpen();
    }
    else if (a === "nav") ogPickGo(b.dataset.path || "");
    else if (a === "up") { if (og.pick && og.pick.path) ogPickGo(ogParent(og.pick.path, og.mount)); }
    else if (a === "pickok") ogPickChoose();
  };

  /* Beim Start: erst sagen, was sperrt; bei „Löschen“ fragen. Liefert null (nicht starten) oder die Felder für die Anfrage ({} bei „Behalten“). */
  const ogAskDelete = () => {
    const p = og.plan, src = p.source || {};
    /* Fenster und Frage hängen beide direkt an body; welches später dort steht, liegt oben (und bekommt den Fokus): die Frage muss zuletzt stehen. */
    const ex = $("#ad-overlay");
    if (ex) document.body.appendChild(ex);
    return askDelete({ title: "Original löschen?",
      lead: "Das Original wird erst gelöscht, wenn das Ergebnis fertig zurückgelesen und geprüft ist:",
      items: [{ name: p.name || gmName(og.id), info: Number(src.size_bytes) > 0 ? bytes(src.size_bytes) : "" }],
      notes: src.path ? [`Pfad: ${src.path}`] : [],
      warn: ["Das lässt sich nicht rückgängig machen.", "Die Spielstände bleiben erhalten."] });
  };
  const ogPrepare = async (id) => {
    if (!og.plan || og.id !== id || og.after === "keep") return {};
    const why = ogBlockWhy(og);
    if (why) { toast(why, "error"); return null; }
    if (og.after === "delete") {
      const gen = og.gen, view = cp.view;
      const yes = await ogAskDelete();
      if (!yes || gen !== og.gen || cp.view !== view) return null;
    }
    return ogFields(og);
  };

  /* Die Zeile der Konsole im Fenster des Vorgangs. Die Konsole führt eine kleine Liste ihrer letzten Auswahlen (library/orig/status);
     gezeigt wird der Eintrag mit passender Titel-ID und Art, aber nur einer, der zu diesem Vorgang gehört (ogItemVisible). Gefragt wird
     nur, solange das Fenster mit dem Vorgang offen ist und der Vorgang läuft oder sein Eintrag noch nicht zu Ende ist. */
  const OG_VIEW = { convert: "cvjob", copy: "job", unpack: "mvjob" };
  const ogJobActive = (kind) => { const j = kind === "convert" ? cv.job : kind === "copy" ? cp.job : mv.job; return !!(j && j.active); };
  /* Vor dem Start: der Stand der Liste, damit ein älterer Eintrag derselben Art und Titel-ID nicht für den neuen gilt. */
  const ogBaseline = async (kind, id) => {
    try {
      const s = await api("/api/v1/library/orig/status", { timeoutMs: 3000 });
      const it = ogMatch(s.items, kind, id);
      return it ? Number(it.updated_ms) || 0 : null;
    } catch (e) {
      return "fail";
    }
  };
  /* Nach dem Start: gemerkt wird, was gewählt wurde (bei „Behalten“ nur „nichts zu fragen“). */
  const ogWatchSet = (kind, id, fields, base) => {
    og.w = fields.orig_after
      ? { kind, id, after: fields.orig_after, dest: fields.orig_dest || "", base, item: null, seenLive: false, fails: 0, endedAt: 0, stopped: false }
      : { kind, id, none: true };
  };
  const ogStaticLine = (w) => (w.after === "delete" ? "Das Original wird gelöscht, sobald das Ergebnis zurückgelesen und geprüft ist."
    : w.after === "move" ? `Das Original wird nach ${w.dest} verschoben, sobald das Ergebnis zurückgelesen und geprüft ist.` : "");
  const ogJobInner = (kind, id) => {
    const w = og.w;
    if (!w || w.none || w.kind !== kind || w.id !== id) return "";
    const it = w.item;
    const msg = (it && it.message) || ogStaticLine(w);
    if (!msg) return "";
    const cls = it ? (it.state === "done" ? " og-ok" : it.state === "failed" ? " og-bad" : it.state === "skipped" ? " og-skip" : "") : "";
    return `<p class="og-line${cls}"><span class="muted">Original danach</span> <span>${esc(msg)}</span></p>`
      + (it && it.mode === "move" && it.target ? `<p class="cp-dest"><span class="muted">Ziel des Originals</span> <code>${esc(it.target)}</code></p>` : "");
  };
  const ogJobHtml = (kind, id) => `<div id="og-job">${ogJobInner(kind, id)}</div>`;
  const ogJobPaint = () => {
    const w = og.w, el = $("#og-job");
    if (!w || !el) return;
    const h = ogJobInner(w.kind, w.id);
    if (el.__h !== h) { el.__h = h; el.innerHTML = h; }
  };
  /* Wurde der Vorgang mit „Löschen“ oder „Verschieben“ gestartet, stimmt „das Spiel liegt jetzt zweimal vor“ am Ende nicht. */
  const ogHandled = (kind, id) => {
    const w = og.w;
    return !!(w && !w.none && w.kind === kind && w.id === id && (w.after === "delete" || w.after === "move" || w.item));
  };
  const ogSchedule = (ms) => {
    og.stPend = true;
    clearTimeout(og.st);
    og.st = setTimeout(ogStatusTick, ms);
  };
  const ogStatusTick = async () => {
    og.stPend = false;
    const w = og.w;
    if (!w || w.none || w.stopped || !$("#cp-overlay") || cp.view !== OG_VIEW[w.kind]) return;
    if (document.hidden) { ogSchedule(4000); return; }
    og.stBusy = true;
    const gen = og.gen;
    let s = null;
    try { s = await api("/api/v1/library/orig/status", { timeoutMs: 6000 }); } catch (e) { /* ohne Antwort bleibt stehen, was da steht */ }
    og.stBusy = false;
    if (gen !== og.gen || og.w !== w) return;
    if (!s) {
      if (++w.fails >= 3) { w.stopped = true; return; }
      ogSchedule(4000);
      return;
    }
    w.fails = 0;
    const it = ogMatch(s.items, w.kind, w.id);
    if (ogItemVisible(it, w)) { w.item = it; if (OG_LIVE[it.state]) w.seenLive = true; }
    ogJobPaint();
    const active = ogJobActive(w.kind);
    if (active) w.endedAt = 0; else if (!w.endedAt) w.endedAt = Date.now();
    const live = w.item && OG_LIVE[w.item.state];
    if (w.item && !live) { w.stopped = true; return; }                     /* fertig, gescheitert oder übersprungen: mehr kommt nicht */
    if (!active && !live && Date.now() - w.endedAt > 90000) { w.stopped = true; return; }
    ogSchedule(2500);
  };
  /* Ruft jedes Zeichnen eines Auftragsfensters. Ein Fenster, das einen laufenden Vorgang zeigt, den es nicht selbst gestartet hat
     (aus der Warteschlange, nach dem Wiederöffnen), fragt auch: ohne Vergleichswert, also nur einen laufenden Eintrag. */
  const ogJobSeen = (kind, id, active, startedMs) => {
    let w = og.w;
    if (!(w && w.kind === kind && w.id === id)) {
      /* ein beendeter Vorgang: nur mit seinem Beginn lässt sich sein Eintrag erkennen, und gefragt wird dafür einmal (endedAt weit zurück) */
      if (!active && !(Number(startedMs) > 0)) return;
      w = og.w = { kind, id, after: "", dest: "", base: undefined, item: null, seenLive: false, fails: 0, endedAt: active ? 0 : 1, stopped: false,
                   jobMs: Number(startedMs) || 0 };
    }
    if (w.none || w.stopped || og.stBusy || og.stPend) return;
    ogStatusTick();
  };

  /* ── Kopieren (1.46.0) ────────────────────────────────────────────────
   * Ein Spiel, das aus einem Ordner läuft, auf ein anderes Laufwerk
   * kopieren (gamecopy.c). Je Laufwerk zwei Ziele, die Wahl trifft der
   * Benutzer: der Ordner homebrew, den ShadowMountPlus durchsucht, oder
   * PS5-Sicherung/Spiele, drei Ebenen tief, wo ShadowMountPlus nie sucht.
   * Die Kopie läuft auf der Konsole weiter, auch wenn das Fenster zu ist;
   * der Streifen über den Karten zeigt sie dann an. */
  const cp = { id: "", plan: null, drive: "", mode: "", job: null,
               view: "", timer: 0, ready: false };

  /* der Auftrag, den die Konsole zuletzt meldete (das Fenster zeigt cp.job: siehe cpPoll) */
  const cpLive = () => cp.live || cp.job;
  const cpBytes = (b) => (b > 0 ? bytes(b) : "0 B");
  const cpFiles = (n) => `${num(n)} ${n === 1 ? "Datei" : "Dateien"}`;
  const cpEta = (s) => (!(s > 0) ? "" : s < 60 ? "noch unter 1 Min."
    : `noch etwa ${duration(s)}`);
  /* "exfatfs?": ein USB-Laufwerk, das die App kurz nach einem Auswerfen noch nicht fragen darf, ob es FAT32 ist (fskind.c, 05.12.2026) */
  const cpFs = (fs) => ({ exfatfs: "exFAT", msdosfs: "FAT32", "exfatfs?": "exFAT/FAT32?", ufs: "UFS",
                          nullfs: "UFS" }[fs] || fs);

  /* What the finished job says about its checksum file: where it is and how a
     PC uses it, or why there is none. The name is text from the console. */
  const cpSums = (j, what) => {
    let html = "";
    if (j.sums) {
      const base = String(j.sums).split("/").pop();
      html += `<p class="muted">Prüfsummen (SHA-256 im Format von sha256sum): <code>${esc(j.sums)}</code>.
        Am PC prüft <code>sha256sum -c ${esc(base)}</code> in dem Ordner, der ${esc(what)} und diese Datei
        enthält, die Sicherung jederzeit später.</p>`;
    }
    if (j.note) html += `<p class="cp-why">${esc(j.note)}</p>`;
    return html;
  };

  /* One dialog serves copying, converting and moving. Every open and every
     close takes a new number, and an answer to a question asked under an older
     number is dropped: scanning a plan can take a minute, and by then the
     dialog may belong to another game or another action. A move deletes its
     source, so a plan must never end up under the wrong title. */
  const dlg = { seq: 0 };

  const cpClose = () => {
    const o = $("#cp-overlay");
    if (o) o.remove();
    cp.view = "";
    dlg.seq++;
    ogClose();                                        /* „Original danach“: Wahl, Prüfung und Abfragen enden mit dem Fenster */
  };

  const cpShell = () => {
    let o = $("#cp-overlay");
    if (!o) {
      o = document.createElement("div");
      o.id = "cp-overlay";
      o.className = "gm-overlay";
      o.innerHTML = `<div class="cp-dialog" role="dialog" aria-modal="true" aria-labelledby="cp-title">
          <div class="cp-head"><h3 id="cp-title">Kopieren</h3>
            <button type="button" class="cp-x" data-cp="close" aria-label="Schließen">×</button></div>
          <div id="cp-body"></div>
        </div>`;
      document.body.appendChild(o);
      /* Dasselbe Fenster für Kopieren (cp…) und für Verschieben und
         Entpacken durch ShadowMountPlus (mv…); cp.view sagt, was drin ist. */
      o.addEventListener("click", (e) => {
        if (e.target === o) { cpClose(); return; }
        const q = e.target.closest("[data-cq]");
        if (q && !q.disabled) { cvQueueAct(q); return; }
        const g = e.target.closest("[data-og]");              /* „Original danach“: Datenträger, Ordnerauswahl */
        if (g && !g.disabled) { ogClick(g); return; }
        const b = e.target.closest("[data-cp]");
        if (!b || b.disabled) return;
        const act = b.dataset.cp;
        const kind = cp.view.slice(0, 2);
        const start = kind === "mv" ? mvStart : kind === "cv" ? cvStart : cpStart;
        const cancel = kind === "mv" ? mvCancel : kind === "cv" ? cvCancel : cpCancel;
        if (act === "close") cpClose();
        else if (act === "start") start(b);
        else if (act === "cancel") cancel(b);
        else if (act === "queue") cvQueueAdd(b);
        else if (act === "tpl") cvTemplate();
        else if (act === "dfetch") cvFetchEngine(b);
        else if (act === "guide") { cv.guide = !cv.guide; cvRenderPlan(); }
        else if (act === "dlc-all") { cvDlcList(cv.plan).filter((x) => !x.blocked).forEach((x) => cv.dlc.add(x.content_id)); cvRenderPlan(); }
        else if (act === "dlc-none") { cv.dlc.clear(); cvRenderPlan(); }
        else if (act === "queueview") cvOpenQueue();
        else if (act === "jobview") { cvRenderJob(); cvPoll(); }
      });
      /* The name of a converted image: typing only refreshes the check (a new drawing of the dialog would take the focus away). */
      o.addEventListener("input", (e) => {
        if (e.target && e.target.name === "cv-name") { cv.name = e.target.value; cvCheckSoon(); }
        else if (e.target && e.target.name === "og-folder") ogFolderInput(e.target.value);
      });
      o.addEventListener("change", (e) => {
        if (cp.view.startsWith("ap")) return;                      /* APR & LZ4 hat eigene Felder (apr…) und keinen Plan */
        const n = e.target.name || "";
        if (n === "cv-name") return;
        if (n.startsWith("og-")) { ogChange(e.target); return; }   /* „Original danach“ zeichnet nur seinen eigenen Kasten neu */
        if (n === "cp-drive") cp.drive = e.target.value;
        if (n === "cp-mode") cp.mode = e.target.value;
        if (n === "mv-dest") mv.dest = e.target.value;
        if (n === "cv-drive") cv.drive = e.target.value;
        if (n === "cv-mode") cv.mode = e.target.value;
        /* eine Art, die es für dieses Spiel und Format nicht gibt, bleibt nicht still gewählt (Prüfung 28.11.2026) */
        const cvDropMode = () => {
          if (!cv.plan) return;
          const fpkg = cvIsFpkg(cv.op), hk = planHasKraken(cv.plan), p4 = planIsPs4(cv.plan);
          if ((cv.mode === "homebrew" && fpkg && (hk || p4)) || (cv.mode === "kraken" && !hk)) cv.mode = "";
        };
        if (n === "cv-ampr") cv.ampr = e.target.checked;
        if (n === "cv-verify") cv.verify = e.target.value;
        if (n === "cv-pk") cv.pack = e.target.value;
        if (n === "cv-pl") cv.pl = Number(e.target.value);
        if (n === "cv-pz") cv.pz = Number(e.target.value);
        if (n === "cv-op") {
          if (e.target.value === "unpack") { mvOpen(cv.id, "unpack"); return; }
          cv.op = e.target.value === "fpkg" ? (cv.fl || "fpkg") : e.target.value;   /* the format "FPKG" carries the level chosen last */
          /* FPKG: Kraken Mount's folder Kraken-Games is the right place, chosen from the start (ShadowMountPlus does not mount a .pkg) */
          if (cvIsFpkg(cv.op) && (!cv.mode || cv.mode === "homebrew") && cv.plan && planHasKraken(cv.plan) && (!planIsPs4(cv.plan) || cvIsPs4Pkg(cv.op))) cv.mode = "kraken";
          cvDropMode();
        }
        if (n === "cv-fl") { cv.fl = e.target.value; cv.op = e.target.value; }
        if (n === "cv-dlc") { if (e.target.checked) cv.dlc.add(e.target.value); else cv.dlc.delete(e.target.value); }
        if (n.startsWith("mv-")) mvRenderPlan();
        else if (n.startsWith("cv-")) cvRenderPlan();
        else cpRenderPlan();
      });
    }
    return o;
  };

  /* „Als was?“ beim Kopieren und Konvertieren (27.11.2026): spielbar mit ShadowMountPlus (homebrew), spielbar mit Kraken Mount (Kraken-Games, Reiter
     KrakenMount: .pkg, Spielordner und Abbilder) oder nur aufbewahrt. Ein FPKG bindet ShadowMountPlus nicht ein. Ein PS4-Spiel spielt Kraken Mount seit
     0.5.0 auch (13.12.2026), von jedem Laufwerk, auch von der M.2-Erweiterung (an der Slim erprobt); nur A und C bringen ein PS4-Abbild nie in
     den Speicher der Konsole (cvBlocked). */
  /* Ein PS4-Spiel: der Plan des Konvertierens nennt es nur bei Ordnern (ps4), der des Kopierens gar nicht; die Spieleliste und die Titel-ID sagen es
     auch bei einem Abbild (Prüfung 28.11.2026). */
  const planIsPs4 = (p) => !!p.ps4 || /^CUSA/.test(p.title_id || "") || (gm.list.find((x) => x.title_id === p.title_id) || {}).platform === "PS4";
  /* Nennt der Plan das Ziel „kraken“? Eine ältere App auf der Konsole (die Seite ist neuer als sie) kennt es nicht: B ist dann gesperrt, ein FPKG geht
     wie früher über A. */
  const planHasKraken = (p) => Array.isArray(p.targets) && p.targets.some((d) => d && d.kraken);
  const playModes = (name, cur, fpkg, ps4, hasKraken = true) => `
        <label class="cp-choice${fpkg && hasKraken ? " off" : ""}">
          <input type="radio" name="${name}" value="homebrew" ${cur === "homebrew" && !(fpkg && hasKraken) ? "checked" : ""} ${fpkg && hasKraken ? "disabled" : ""}>
          <span class="cp-choice-text"><b>A · Spielbar mit ShadowMountPlus</b>
            <span class="muted">${fpkg && !hasKraken ? "Ordner FPKG-Games: Kraken Mount meldet es an."
              : fpkg ? "ShadowMountPlus bindet kein FPKG (.pkg) ein."
              : `In den Ordner <code>homebrew</code> des Ziels. ShadowMountPlus findet das Spiel dort und bindet es ein.`}</span></span>
        </label>
        <label class="cp-choice${!hasKraken ? " off" : ""}">
          <input type="radio" name="${name}" value="kraken" ${cur === "kraken" && hasKraken ? "checked" : ""} ${!hasKraken ? "disabled" : ""}>
          <span class="cp-choice-text"><b>B · Spielbar mit Kraken Mount</b>
            <span class="muted">${!hasKraken ? "Die App auf der Konsole kennt dieses Ziel noch nicht (ältere Fassung). Die App aktualisieren oder die Seite neu laden."
              : ps4 ? "Ordner Kraken-Games des Ziels (intern, M.2-SSD oder USB): Kraken Mount meldet das PS4-Spiel dort an."
              : `In den Ordner <code>Kraken-Games</code> des Ziels (intern, M.2-SSD oder USB). Kraken Mount (Reiter „KrakenMount“) findet das Spiel dort und meldet es an; ShadowMountPlus sucht dort nicht.`}</span></span>
        </label>
        <label class="cp-choice">
          <input type="radio" name="${name}" value="backup" ${cur === "backup" ? "checked" : ""}>
          <span class="cp-choice-text"><b>C · Sicherung</b>
            <span class="muted">In den Ordner <code>PS5-Sicherung/Spiele</code>. Dort suchen weder ShadowMountPlus noch Kraken Mount, das Spiel wird nur aufbewahrt.</span></span>
        </label>`;
  /* Original bei ShadowMountPlus, Ergebnis bei Kraken Mount: dieselbe Titel-ID bei beiden */
  const krakenTwinWarn = (id) => `<div class="cp-warn"><b>⚠ Gleiche Titel-ID</b>: Das Original und das Ergebnis haben beide die Titel-ID
          ${esc(id)}. Ist das Original bei ShadowMountPlus eingehängt, stören sich beide, sobald Kraken Mount das Ergebnis anmeldet. Hänge das
          Original erst aus oder lösche es, bevor du das Ergebnis startest.</div>`;

  /* Warum ein Laufwerk für die gewählte Art nicht in Frage kommt, oder "". */
  const cpBlocked = (d) => {
    const p = cp.plan;
    if (d.fat32_too_big) return "FAT32 nimmt keine Datei über 4 GB auf";
    if (!d.enough_space) return `Zu wenig Platz: Die Kopie braucht ${bytes(p.size_bytes)}`;
    const dest = cp.mode && d[cp.mode];
    /* The drive-wide figure above is the best case over both destinations.
       What counts is the one chosen: its own unfinished leftover is removed
       first and gives its room back, which only that destination gets. */
    if (dest && dest.enough_space === false)
      return `Zu wenig Platz: Die Kopie braucht ${bytes(p.size_bytes)}`;
    if (dest && dest.path_too_long) return "Ein Pfad im Spiel würde dort zu lang";
    if (dest && dest.path === p.source) return "Hier liegt das Original";
    if (dest && dest.exists) return "Dort gibt es diesen Ordner schon";
    /* Ziel B mit einem PS4-Spiel: jedes Laufwerk (Slim, 13.12.2026: PS4-Abbild und -Ordner liefen auch von der M.2). */
    /* Ziel A (ShadowMountPlus) mit einem PS4-Spiel: nur USB oder M.2, wie beim Konvertieren (Prüfung 14.12.2026) */
    if (cp.mode === "homebrew" && planIsPs4(p) && !/^\/mnt\/(usb|ext)/.test(d.mount || ""))
      return "Ein PS4-Spiel für ShadowMountPlus nur auf USB oder M.2";
    return "";
  };

  const cpRenderPlan = () => {
    const p = cp.plan;
    const body = $("#cp-body");
    if (!p || !body) return;
    cp.view = "plan";
    txt("#cp-title", `„${p.name}“ kopieren`);

    const drives = p.targets.map((d) => {
      const why = cpBlocked(d);
      if (why && cp.drive === d.mount) cp.drive = "";
      return `<label class="cp-choice${why ? " off" : ""}">
          <input type="radio" name="cp-drive" value="${esc(d.mount)}"
            ${cp.drive === d.mount ? "checked" : ""} ${why ? "disabled" : ""}>
          <span class="cp-choice-text"><b>${esc(d.label)}</b>
            <span class="muted">${cpBytes(d.free_bytes)} frei${d.fs ? ` · ${esc(cpFs(d.fs))}` : ""}${d.source_here ? " · hier liegt das Original" : ""}</span>
            ${why ? `<span class="cp-why">${esc(why)}</span>` : ""}</span>
        </label>`;
    }).join("");

    const sel = p.targets.find((d) => d.mount === cp.drive);
    const dest = sel && cp.mode ? sel[cp.mode] : null;
    const blockedRun = p.running ? "Das Spiel läuft gerade. Bitte erst beenden: Es schreibt womöglich in seinen Ordner."
                     : p.busy ? "Es läuft schon eine Kopie."
                     : p.other_busy ? "Es läuft gerade eine Konvertierung. Kopieren, Konvertieren und Verschieben laufen nicht gleichzeitig." : "";
    const ready = dest && !blockedRun;
    cp.ready = !!ready;

    body.innerHTML = `
      <p class="cp-src"><span class="muted">Quelle</span>
        <code>${esc(p.source)}</code>
        <span>${bytes(p.size_bytes)} in ${cpFiles(p.files)}${p.skipped
          ? ` · ${num(p.skipped)} Verknüpfungen oder Sonderdateien bleiben weg` : ""}</span></p>

      <h4 class="cp-step">1. Als was?</h4>
      <div class="cp-list">${playModes("cp-mode", cp.mode, false, planIsPs4(p), planHasKraken(p))}
      </div>
      ${cp.mode === "kraken" ? krakenTwinWarn(p.title_id)
        : cp.mode === "homebrew" && !ogOffered(cp.id) ? `<div class="cp-warn"><b>⚠ ShadowMountPlus findet das Spiel
          danach zweimal</b>: das Original und die Kopie, beide mit der Titel-ID
          ${esc(p.title_id)}. Zwei Ordner mit derselben Titel-ID können beim Einbinden
          Probleme machen: Es wird womöglich der falsche eingebunden oder das Spiel
          doppelt gemeldet. ShadowMountPlus rät, je Titel-ID nur einen Ordner zu
          behalten. Wolltest du das Spiel verschieben, lösche nach der Kopie das Original.</div>` : ""}

      <h4 class="cp-step">2. Wohin?</h4>
      <div class="cp-list">${drives || `<p class="muted">Kein Laufwerk gefunden.</p>`}</div>

      ${dest ? `<p class="cp-dest"><span class="muted">Ziel</span> <code>${esc(dest.path)}</code>
        ${dest.unfinished ? `<span class="cp-why">Dort liegt eine abgebrochene Kopie dieser App, sie wird ersetzt${
          dest.unfinished_bytes > 0 ? ` (${bytes(dest.unfinished_bytes)} werden dabei frei)` : ""}.</span>` : ""}</p>` : ""}
      ${dest && cp.mode === "kraken" && dest.not_searched ? `<div class="cp-warn"><b>Kraken Mount sucht in ${
        esc(dest.path.slice(0, dest.path.lastIndexOf("/")))} nicht.</b>
        <span>${dest.config_old ? "Kraken Mount einmal aus- und wieder einschalten (Reiter KrakenMount): Die App benennt den Ordner FPKG-Games dann in Kraken-Games um und stellt seine Suchordner um. Läuft dabei ein Spiel oder ein Auftrag, oder hält Kraken Mount noch ein Abbild aus FPKG-Games, wartet sie damit; im zweiten Fall bis nach einem Neustart der Konsole."
          : "Den Ordner auf der Seite von Kraken Mount (Port 8097) bei den Suchordnern eintragen, sonst meldet es das Spiel nicht an."}</span></div>` : ""}
      ${blockedRun ? `<p class="cp-err">${esc(blockedRun)}</p>` : ""}
      ${dest ? `<p class="muted">Jede Datei wird gleich nach dem Schreiben vom Ziel zurückgelesen und mit
        dem Original verglichen; das dauert etwa noch einmal so lange wie das Kopieren. Daneben entsteht
        <code>${esc(dest.path)}.sha256</code> mit den Prüfsummen (SHA-256).</p>` : ""}

      <div id="og-box">${ogBoxInner()}</div>

      <div class="cp-actions">
        <button type="button" class="btn" data-cp="close">Abbrechen</button>
        <button type="button" class="btn primary" data-cp="start" ${ready ? "" : "disabled"}>Kopieren starten</button>
      </div>`;
    ogRendered();
  };

  const cpRenderJob = () => {
    const j = cp.job;
    const body = $("#cp-body");
    if (!j || !body) return;
    cp.view = "job";
    txt("#cp-title", j.orig_move ? `Original von „${j.name || j.title_id}“ verschieben` : `„${j.name || j.title_id}“ kopieren`);
    /* Every byte is worked twice — written, then read back from the target —
       and both count towards the bar. */
    const work = (j.done_bytes || 0) + (j.checked_bytes || 0);
    const pct = j.total_bytes > 0 ? Math.min(100, Math.floor(work * 100 / (2 * j.total_bytes))) : 0;
    const where = `<p class="cp-dest"><span class="muted">Ziel</span> <code>${esc(j.target || "")}</code></p>`;
    let html;
    if (j.state === "scanning") {
      html = `<p>Der Spielordner wird vermessen …</p>${where}`;
    } else if (j.state === "copying" || j.state === "finishing") {
      html = `
        <div class="cp-bar"><div style="width:${pct}%"></div></div>
        <p class="cp-num"><b>${pct} %</b> · ${cpBytes(j.done_bytes)} von ${bytes(j.total_bytes)} kopiert,
          ${cpBytes(j.checked_bytes)} zurückgelesen · ${num(j.files_done)} von ${cpFiles(j.files_total)}</p>
        <p class="muted">${j.state === "finishing" ? "Die letzten Dateien werden geschrieben …"
          : `${j.bytes_per_s ? `${bytes(j.bytes_per_s)}/s` : "Tempo wird gemessen"}${j.eta_s ? ` · ${cpEta(j.eta_s)}` : ""}`}</p>
        ${j.current ? `<p class="cp-cur"><code>${esc(j.current)}</code></p>` : ""}
        ${where}
        <p class="muted">Jede Datei wird gleich nach dem Schreiben vom Ziel zurückgelesen und mit dem Original
          verglichen. Die Kopie läuft auf der PS5 weiter, auch wenn du dieses Fenster schließt.</p>`;
    } else if (j.state === "done") {
      /* What was really written, not what was planned: the console only calls a
         copy done when it matches the plan, so these are the same or more. */
      html = `<p class="cp-ok">✓ Fertig: ${bytes(j.done_bytes)} in ${cpFiles(j.files_done)} kopiert und zurückgelesen.</p>${where}
        ${cpSums(j, "die Kopie")}
        ${j.mode === "kraken" ? `<p class="muted">Kraken Mount findet die Kopie im Ordner „Kraken-Games“ des Laufwerks (Reiter „KrakenMount“, Knopf „Jetzt suchen“) und meldet sie an. Läuft das Original noch bei ShadowMountPlus, hänge es vorher aus.</p>`
        : j.mode === "homebrew" ? (ogHandled("copy", j.title_id) ? "" : `<p class="muted">ShadowMountPlus bindet die Kopie bei seinem nächsten
          Durchlauf ein. Das Spiel liegt jetzt zweimal vor. Wenn du es nur verschieben wolltest,
          lösche das Original.</p>`) : j.orig_move ? "" : `<p class="muted">Die Sicherung wird nicht eingebunden.</p>`}`;
    } else if (j.state === "cancelled") {
      html = `<p>Abgebrochen. Was schon kopiert war, hat die App wieder entfernt
        (oder ersetzt es beim nächsten Versuch, falls das Laufwerk das Löschen verweigert).</p>${where}`;
    } else if (j.state === "failed") {
      html = `<p class="cp-err">✗ ${esc(j.error || "Die Kopie ist gescheitert.")}</p>${where}
        <p class="muted">Was schon kopiert war, hat die App wieder entfernt, oder sie ersetzt es beim
          nächsten Versuch, falls das Laufwerk das Löschen verweigert. Das Original ist unberührt.</p>`;
    } else {
      html = `<p class="muted">Keine Kopie.</p>`;
    }
    const active = !!j.active;
    paintJob(body, html + ogJobHtml("copy", j.title_id), `
        ${active ? `<button type="button" class="btn" data-cp="cancel">${j.orig_move ? "Verschieben abbrechen" : "Kopie abbrechen"}</button>` : ""}
        <button type="button" class="btn${active ? "" : " primary"}" data-cp="close">${active ? "Im Hintergrund weiter" : "Schließen"}</button>`);
    if (!j.orig_move) ogJobSeen("copy", j.title_id, active, j.started_ms);
  };

  /* Auswahlkarten (.choice): die gewählte trägt .is-checked – Ersatz für :has(), das der Browser der Konsole nicht kennt. */
  const syncChoices = () => {
    $$(".choice").forEach((l) => {
      const i = l.querySelector("input");
      l.classList.toggle("is-checked", !!(i && i.checked));
    });
  };
  document.addEventListener("change", (e) => {
    if (e.target && e.target.closest && e.target.closest(".choice")) syncChoices();
  });
  setTimeout(syncChoices, 0);

  /* Fortschritt mit Knöpfen: Der Text wird bei jedem Takt neu geschrieben, die Knöpfe nur, wenn sie sich ändern.
     Vorher ersetzte jeder Takt (alle 0,8–1 s, beim Hochladen viel öfter) auch die Knöpfe, und ein Klick auf
     „Abbrechen“, der gerade in so einen Wechsel fiel, ging verloren. */
  const paintJob = (box, main, actions) => {
    let c = box.__cp;
    if (!c || c.m.parentNode !== box || c.a.parentNode !== box) {
      box.innerHTML = '<div class="cp-main"></div><div class="cp-actions"></div>';
      c = box.__cp = { m: box.firstElementChild, a: box.lastElementChild, act: null };
    }
    c.m.innerHTML = main;
    if (c.act !== actions) { c.a.innerHTML = actions; c.act = actions; }
  };

  /* Streifen über den Karten: eine laufende Kopie oder ein laufender Auftrag
     von ShadowMountPlus, oder einer, der in dieser Sitzung zu Ende ging.
     ShadowMountPlus meldet seinen letzten Auftrag für immer — alte Aufträge,
     auch aus seiner eigenen Oberfläche, bleiben deshalb weg. */
  const gmName = (id) => { const g = gm.list.find((x) => x.title_id === id); return g ? g.name : id; };
  const mvVerb = (op) => ({ move: "Verschieben", unpack: "Entpacken", copy: "Kopieren",
                           delete: "Löschen", install: "Installieren" }[op] || op || "Auftrag");
  /* since 1.7beta8 ShadowMountPlus also reports its own installs here, a PKG or a source folder/image without a title id */
  const mvName = (j) => j.title_id ? gmName(j.title_id)
    : (j.title_name || j.name || String(j.source || "").split("/").pop() || "Paket");
  const jobBanner = () => {
    const b = $("#gm-copy-banner");
    if (!b) return;
    const c = cpLive() && cpLive().state !== "idle" ? cpLive() : null;
    const m = mv.job && mv.job.job_id > 0 && (mv.job.active || mv.job.job_id === mv.seen) ? mv.job : null;
    const k = cv.job && cv.job.state !== "idle" ? cv.job : null;
    let label = "", live = false, kind = "";
    if (k && k.active) {
      const pct = k.total_bytes > 0 ? Math.min(100, Math.floor(k.done_bytes * 100 / k.total_bytes)) : 0;
      const cpct = k.check_total_bytes > 0
        ? Math.min(100, Math.floor(k.check_done_bytes * 100 / k.check_total_bytes)) : 0;
      label = `Konvertieren läuft: „${k.name || k.title_id}“ → ${cvOpName(k.op)} · ${
        k.state === "scanning" ? (cvMeasurePct(k) >= 0 ? `wird vermessen ${cvMeasurePct(k)} %` : "wird vermessen")
        : k.dlc && k.dlc.state === "running" && k.dlc.total ? `DLC-Pakete ${Math.min((k.dlc.done || 0) + 1, k.dlc.total)} von ${k.dlc.total}`
        : k.state === "verifying" ? `wird geprüft ${cpct} %` : `${pct} %`}`;
      live = true; kind = "convert";
    } else if (m && m.active) {
      const pct = Math.floor(Number(m.progress_percent) || 0);
      label = `ShadowMountPlus · ${mvVerb(m.operation)}: „${mvName(m)}“ · ${pct} %`;
      live = true; kind = "store";
    } else if (c && c.active) {
      /* written and read back count together, as in the dialog */
      const pct = c.total_bytes > 0
        ? Math.min(100, Math.floor(((c.done_bytes || 0) + (c.checked_bytes || 0)) * 100 / (2 * c.total_bytes))) : 0;
      /* zwei ganze Sätze, damit jeder als Ganzes übersetzt wird */
      label = c.orig_move
        ? `Original wird verschoben: „${c.name || c.title_id}“ → ${c.drive || ""} · ${c.state === "scanning" ? "wird vermessen" : `${pct} %`}`
        : `Kopie läuft: „${c.name || c.title_id}“ → ${c.drive || ""} · ${c.state === "scanning" ? "wird vermessen" : `${pct} %`}`;
      live = true; kind = "copy";
    }
    /* Nur was läuft steht über den Spielkarten. Das Ergebnis (fertig, gescheitert, abgebrochen) steht nur im Verlauf (Wunsch des Users, 16.11.2026;
       vorher blieb es 10 Sekunden als Band stehen). */
    b.hidden = !label;
    b.textContent = label;
    b.dataset.kind = kind;
    b.dataset.outcome = live ? "run" : "";
    b.classList.toggle("live", live);
  };
  const cpBanner = jobBanner;

  /* Jeder Abfrager hat nur eine Kette: Ein zweiter Aufruf (Abbrechen, Seite neu geöffnet), während der erste
     noch auf die Antwort wartet, ersetzt ihn; der ältere hört nach seiner Antwort auf. Ohne Auftrag wird nach
     einem Fehler nicht endlos weiter gefragt. */
  const cpPoll = async () => {
    clearTimeout(cp.timer);
    const my = cp.gen = (cp.gen || 0) + 1;
    try {
      const j = await api("/api/v1/library/copy");
      if (my !== cp.gen) return;
      /* „Original danach: Verschieben“ auf ein anderes Laufwerk läuft über denselben Auftrag der Konsole (orig_move). Das Fenster der Kopie
         lief dann noch einmal von 0 auf 100 % und nannte am Ende den Ordner des Originals als Ziel; das Ergebnis der Kopie selbst erschien
         nie, und „Kopie abbrechen“ brach den Umzug ab (Prüfung 04.12.2026). Das Fenster behält die fertige Kopie; den Umzug zeigt seine Zeile
         „Original danach“ und das Band über den Karten (cp.live). */
      cp.live = j;
      if (!(j.orig_move && cp.job && !cp.job.orig_move && cp.job.state === "done" && cp.job.title_id === j.title_id)) cp.job = j;
    } catch (e) {
      if (my !== cp.gen) return;
      if (cpLive() && cpLive().active) cp.timer = setTimeout(cpPoll, 3000);
      return;
    }
    cpBanner();
    if (cp.view === "job") cpRenderJob();
    if (cpLive().active) cp.timer = setTimeout(cpPoll, 1000);
  };

  const cpOpen = async (id) => {
    cpShell();
    const seq = ++dlg.seq;
    /* Eine laufende Kopie geht vor: Es gibt nur eine auf einmal. */
    if (cpLive() && cpLive().active || !id) {
      if (!cp.job) await cpPoll();
      if (seq !== dlg.seq) return;
      if (cp.job && cp.job.state !== "idle") { cpRenderJob(); return; }
      if (!id) { cpClose(); return; }
    }
    cp.id = id; cp.plan = null; cp.drive = ""; cp.mode = ""; cp.view = "loading";
    ogLoad(id);                                     /* „Original danach“: der Plan der Konsole, einmal je Spiel */
    const g = gm.list.find((x) => x.title_id === id);
    txt("#cp-title", `„${g ? g.name : id}“ kopieren`);
    $("#cp-body").innerHTML = `<p class="muted">Der Spielordner wird vermessen …</p>`;
    try {
      const plan = await api(`/api/v1/library/copy/plan?id=${encodeURIComponent(id)}`,
                             { timeoutMs: 120000 });
      if (seq !== dlg.seq || !$("#cp-overlay")) return;
      cp.plan = plan;
      const first = plan.targets.find((d) => !d.source_here && d.enough_space && !d.fat32_too_big);
      cp.drive = first ? first.mount : "";
      cpRenderPlan();
    } catch (e) {
      if (seq !== dlg.seq || !$("#cp-overlay")) return;
      $("#cp-body").innerHTML = `<p class="cp-err">${esc(e.message)}</p>
        <div class="cp-actions"><button type="button" class="btn primary" data-cp="close">Schließen</button></div>`;
    }
  };

  const cpStart = async (btn) => {
    btn.disabled = true;
    try {
      const orig = await ogPrepare(cp.id);              /* Sperre melden; bei „Löschen“ fragen */
      if (!orig) { ogSyncButtons(); return; }
      const base = orig.orig_after ? await ogBaseline("copy", cp.id) : undefined;
      cp.job = await api("/api/v1/library/copy", { method: "POST",
        body: JSON.stringify({ id: cp.id, target: cp.drive, mode: cp.mode, ...orig }) });
      cp.live = cp.job;
      ogWatchSet("copy", cp.id, orig, base);
      cpRenderJob();
      cpBanner();
      cp.timer = setTimeout(cpPoll, 1000);
    } catch (e) {
      toast(e.message, "error");
      btn.disabled = false;
    }
  };

  const cpCancel = async (btn) => {
    btn.disabled = true;
    try {
      await api("/api/v1/library/copy/cancel", { method: "POST" });
      toast("Die Kopie wird abgebrochen.");
    } catch (e) {
      toast(e.message, "error");
      btn.disabled = false;                 /* the cancel did not go through: the button must work again */
    }
    cpPoll();
  };

  /* ── Verschieben und Konvertieren (1.46.0) ───────────────────────────
   * Beides macht ShadowMountPlus selbst (gamemove.c): Es weiß, welches
   * Spiel wo eingetragen und was eingehängt ist. Die App plant die Ziele —
   * nur Ordner, in denen ShadowMountPlus sucht — und zeigt den Auftrag an.
   * Konvertieren heißt bisher: ein Abbild in einen Dump-Ordner entpacken.
   * Die andere Richtung beherrscht noch keiner der beiden. */
  const mv = { id: "", op: "", plan: null, dest: "", job: null,
               seen: 0, timer: 0, misses: 0, compressed: false, ready: false };

  const MV_STATES = { preparing: "Wird vorbereitet", measuring: "Wird vermessen",
    transferring: "", deleting: "Alter Ort wird geräumt", finalizing: "Wird abgeschlossen",
    waiting: "Wartet, bis die Vollbild-App geschlossen ist" };

  const mvBlocked = (d) => {
    const p = mv.plan;
    if (p.op === "move" && d.here) return "Hier liegt das Spiel schon";
    if (d.fat32_too_big) return "FAT32 nimmt keine Datei über 4 GB auf";
    if (!d.enough_space) return `Zu wenig Platz: Nötig sind mindestens ${bytes(p.size_bytes)}`;
    /* Both operations refuse an existing target now (the console re-checks at
       the start): unpack names a folder after the title, move keeps the name. */
    if (d.target_exists)
      return p.op === "unpack" ? `Dort gibt es den Ordner ${p.title_id} schon`
                               : `Dort gibt es schon „${gmBase(p.source)}“`;
    return "";
  };

  const mvRenderPlan = () => {
    const p = mv.plan;
    const body = $("#cp-body");
    if (!p || !body) return;
    cp.view = "mvplan";
    const g = gm.list.find((x) => x.title_id === p.title_id);
    const fmt = g && g.format ? (GM_FORMATS[g.format] || g.format) : "";
    const unpack = p.op === "unpack";
    const only = unpack && mv.compressed;
    txt("#cp-title", `„${gmName(p.title_id)}“ ${unpack ? (only ? "entpacken" : "konvertieren") : "verschieben"}`);

    const rows = p.destinations.map((d) => {
      const why = mvBlocked(d);
      if (why && mv.dest === d.path) mv.dest = "";
      return `<label class="cp-choice${why ? " off" : ""}">
          <input type="radio" name="mv-dest" value="${esc(d.path)}"
            ${mv.dest === d.path ? "checked" : ""} ${why ? "disabled" : ""}>
          <span class="cp-choice-text"><b><code>${esc(d.path)}/</code></b>
            <span class="muted">${esc(d.drive)} · ${cpBytes(d.free_bytes)} frei${d.fs ? ` · ${esc(cpFs(d.fs))}` : ""}${d.exists ? "" : " · Ordner wird angelegt"}</span>
            ${why ? `<span class="cp-why">${esc(why)}</span>` : ""}</span>
        </label>`;
    }).join("");

    const sel = p.destinations.find((d) => d.path === mv.dest);
    const target = sel ? (unpack ? sel.target : `${sel.path}/${gmBase(p.source)}`) : "";
    const blocked = p.running ? "Das Spiel läuft gerade. Bitte erst beenden." : "";
    mv.ready = !!(sel && !blocked);
    /* Like the conversion window ("1. Was soll entstehen?"): what the image can become, and why the other formats are not offered. */
    const what = only ? `<h4 class="cp-step">1. Was soll entstehen?</h4>
      <div class="cp-list">
        <label class="cp-choice"><input type="radio" name="mvw" value="unpack" checked>
          <span class="cp-choice-text"><b>Dump-Ordner · entpacken</b>
            <span class="muted">ShadowMountPlus entpackt das Abbild in einen Ordner namens <code>${esc(p.title_id)}</code> im gewählten Ziel.</span>
            ${p.image_type === "pfsc" ? `<span class="muted">Ein komprimiertes Abbild wird dabei deutlich größer als die Datei.</span>` : ""}</span></label>
        ${["ffpkg", "exfat", "fpkg"].map((op) => `<label class="cp-choice off"><input type="radio" name="mvw" value="${op}" disabled>
          <span class="cp-choice-text"><b>${esc(CV_OPS[op].t)}</b>
            <span class="cp-why">Aus diesem Abbild nicht möglich: erst entpacken, dann den Ordner mit „Konvertieren“ umwandeln.</span></span></label>`).join("")}
      </div>` : "";
    const intro = only ? "" : unpack
      ? `<p class="muted">ShadowMountPlus entpackt das Abbild in einen Dump-Ordner namens
          <code>${esc(p.title_id)}</code> im gewählten Ziel.${p.image_type === "pfsc"
          ? " Ein komprimiertes Abbild wird dabei deutlich größer als die Datei." : ""}
          Die andere Richtung, also ein Ordner als exFAT-, ffpkg-, ffpfs- oder ffpfsc-Abbild,
          beherrscht bisher weder ShadowMountPlus noch diese App.</p>`
      : `<p class="muted">ShadowMountPlus verschiebt das Spiel selbst: Es kopiert die Daten,
          trägt das Spiel am neuen Ort ein und löscht es am alten erst, wenn alles angekommen
          ist. Zur Wahl stehen nur Ordner, in denen ShadowMountPlus sucht, damit das Spiel
          spielbar bleibt.</p>`;

    body.innerHTML = `
      <p class="cp-src"><span class="muted">Jetzt</span> <code>${esc(p.source)}</code>
        <span>${fmt ? `${esc(fmt)} · ` : ""}${bytes(p.size_bytes)}</span></p>
      ${intro}${what}
      <h4 class="cp-step">${unpack ? (only ? "2. Wohin entpacken?" : "Wohin entpacken?") : "Wohin?"}</h4>
      <div class="cp-list">${rows || `<p class="muted">Kein Ziel gefunden.</p>`}</div>
      ${target ? `<p class="cp-dest"><span class="muted">Ziel</span> <code>${esc(target)}</code></p>` : ""}
      ${sel && !unpack ? `<div class="cp-warn">Nach dem Verschieben gibt es das Spiel am alten Ort nicht mehr.</div>` : ""}
      ${blocked ? `<p class="cp-err">${esc(blocked)}</p>` : ""}
      ${unpack ? `<div id="og-box">${ogBoxInner()}</div>` : ""}
      <div class="cp-actions">
        <button type="button" class="btn" data-cp="close">Abbrechen</button>
        <button type="button" class="btn primary" data-cp="start" ${mv.ready ? "" : "disabled"}>${unpack ? "Entpacken starten" : "Verschieben starten"}</button>
      </div>`;
    ogRendered();
  };

  const mvRenderJob = () => {
    const j = mv.job;
    const body = $("#cp-body");
    if (!j || !body) return;
    cp.view = "mvjob";
    txt("#cp-title", `„${mvName(j)}“ · ${mvVerb(j.operation)}`);
    const pct = Math.max(0, Math.min(100, Math.floor(Number(j.progress_percent) || 0)));
    const route = `<p class="cp-dest"><span class="muted">Von</span> <code>${esc(j.source || "")}</code>
        <span class="muted">nach</span> <code>${esc(j.destination || "")}</code></p>`;
    let html;
    if (j.active) {
      const left = j.speed_bytes_per_second > 0 && j.total_bytes > j.processed_bytes
        ? (j.total_bytes - j.processed_bytes) / j.speed_bytes_per_second : 0;
      const stateTxt = [MV_STATES[j.state] || "",
        j.speed_bytes_per_second > 0 ? `${bytes(j.speed_bytes_per_second)}/s` : "",
        left ? cpEta(left) : ""].filter(Boolean).join(" · ");
      html = `<div class="cp-bar"><div style="width:${pct}%"></div></div>
        <p class="cp-num"><b>${pct} %</b>${j.total_bytes > 0 ? ` · ${cpBytes(j.processed_bytes)} von ${bytes(j.total_bytes)}` : ""}${j.total_files > 0 ? ` · ${num(j.processed_files)} von ${num(j.total_files)} Dateien` : ""}</p>
        ${stateTxt ? `<p class="muted">${esc(stateTxt)}</p>` : ""}
        ${route}
        <p class="muted">ShadowMountPlus arbeitet weiter, auch wenn du dieses Fenster schließt.</p>`;
    } else if (j.state === "completed") {
      html = `<p class="cp-ok">✓ Fertig.</p>${route}
        <p class="muted">ShadowMountPlus trägt das Spiel neu ein; die Liste zeigt gleich den neuen Ort.</p>`;
    } else if (j.state === "failed") {
      html = `<p class="cp-err">✗ ${esc(j.result_error || "Der Auftrag ist gescheitert.")}</p>${route}`;
    } else if (j.state === "cancelled") {
      html = `<p>Abgebrochen.</p>${route}`;
    } else {
      html = `<p class="muted">ShadowMountPlus hat keinen Auftrag.</p>`;
    }
    /* „Original danach“ gibt es nur beim Entpacken; die Titel-ID nennt der Auftrag (fehlt sie, gilt die des Fensters) */
    const ogId = j.operation === "unpack" ? (j.title_id || (og.w && og.w.kind === "unpack" ? og.w.id : mv.id)) : "";
    paintJob(body, html + (ogId ? ogJobHtml("unpack", ogId) : ""), `
        ${j.active && j.cancellable ? `<button type="button" class="btn" data-cp="cancel" ${j.cancel_requested ? "disabled" : ""}>${j.cancel_requested ? "Wird abgebrochen …" : "Auftrag abbrechen"}</button>` : ""}
        <button type="button" class="btn${j.active ? "" : " primary"}" data-cp="close">${j.active ? "Im Hintergrund weiter" : "Schließen"}</button>`);
    if (ogId) ogJobSeen("unpack", ogId, !!j.active);
  };

  /* ShadowMountPlus can be too busy copying to answer in time. One lost answer
     must not end the display of a job it is still running: the last state
     stays and the question is asked again, like cpPoll and cvPoll do. After
     this many misses in a row the job is given up, so a listener that is gone
     is not polled for ever. With no job on screen there is nothing to keep, so
     no retry either: the page does not nag a console that has no SMP. */
  const MV_MAX_MISSES = 60;

  const mvPoll = async () => {
    clearTimeout(mv.timer);
    const my = mv.gen = (mv.gen || 0) + 1;
    let j;
    try {
      j = await api("/api/v1/library/storage");
      if (my !== mv.gen) return;
    } catch (e) {
      if (my !== mv.gen) return;
      if (mv.job && mv.job.active && ++mv.misses <= MV_MAX_MISSES) {
        mv.timer = setTimeout(mvPoll, 3000);
        return;
      }
      mv.job = null;              /* ShadowMountPlus antwortet nicht: nichts zu zeigen */
      jobBanner();
      return;
    }
    mv.misses = 0;
    const wasActive = !!(mv.job && mv.job.active);
    mv.job = j;
    if (j.active) mv.seen = j.job_id;
    jobBanner();
    if (cp.view === "mvjob") mvRenderJob();
    if (j.active) mv.timer = setTimeout(mvPoll, 1000);
    else if (wasActive) loadGames();              /* der neue Ort */
  };

  /* `compressed`: the person pressed "Konvertieren" on a game whose image the app cannot convert (a compressed ffpfsc) and landed here:
     the window then names what it does ("entpacken") and lists the formats with the reason why none of them is possible (17.11.2026). */
  const mvOpen = async (id, op, compressed) => {
    cpShell();
    const seq = ++dlg.seq;
    if (mv.job && mv.job.active) { mvRenderJob(); return; }
    mv.id = id; mv.op = op; mv.plan = null; mv.dest = "";
    mv.compressed = !!compressed && op === "unpack";
    cp.view = "mvloading";
    if (op === "unpack") ogLoad(id);                /* „Original danach“: der Plan der Konsole, einmal je Spiel (nicht beim Verschieben) */
    txt("#cp-title", `„${gmName(id)}“ ${op === "unpack" ? (mv.compressed ? "entpacken" : "konvertieren") : "verschieben"}`);
    $("#cp-body").innerHTML = `<p class="muted">Ziele werden ermittelt …</p>`;
    try {
      const plan = await api(`/api/v1/library/storage/plan?id=${encodeURIComponent(id)}&op=${encodeURIComponent(op)}`,
                             { timeoutMs: 120000 });
      if (seq !== dlg.seq || !$("#cp-overlay")) return;
      mv.plan = plan;
      mvRenderPlan();
    } catch (e) {
      if (seq !== dlg.seq || !$("#cp-overlay")) return;
      $("#cp-body").innerHTML = `<p class="cp-err">${esc(e.message)}</p>
        <div class="cp-actions"><button type="button" class="btn primary" data-cp="close">Schließen</button></div>`;
    }
  };

  const mvStart = async (btn) => {
    btn.disabled = true;
    try {
      /* Entpacken: „Original danach“ (löst den alten Schalter „Abbild danach löschen“ ab; delete_source wird nicht mehr gesendet) */
      const orig = mv.op === "unpack" ? await ogPrepare(mv.id) : {};
      if (!orig) { ogSyncButtons(); return; }
      const base = orig.orig_after ? await ogBaseline("unpack", mv.id) : undefined;
      mv.job = await api("/api/v1/library/storage", { method: "POST", timeoutMs: 20000,
        body: JSON.stringify({ id: mv.id, op: mv.op, target: mv.dest, ...orig }) });
      if (mv.op === "unpack") ogWatchSet("unpack", mv.id, orig, base);
      if (mv.job.job_id) mv.seen = mv.job.job_id;
      mvRenderJob();
      jobBanner();
      mv.timer = setTimeout(mvPoll, 1000);
    } catch (e) {
      toast(e.message, "error");
      btn.disabled = false;
    }
  };

  const mvCancel = async (btn) => {
    btn.disabled = true;
    try {
      await api("/api/v1/library/storage/cancel", { method: "POST" });
      toast("ShadowMountPlus bricht den Auftrag ab.");
    } catch (e) {
      toast(e.message, "error");
      btn.disabled = false;                 /* the cancel did not go through: the button must work again */
    }
    mvPoll();
  };

  /* ── Konvertieren (1.46.0) ───────────────────────────────────────────
   * Ordner → exFAT-Abbild oder → ffpfsc (exFAT innen, in einem Durchgang),
   * vorhandenes Abbild → ffpfsc: macht die App selbst, übertragen aus MkPFS
   * (gameconvert.c). Ein Abbild zu einem Ordner entpacken macht
   * ShadowMountPlus (mv…). Die Ziele sind die des Kopierens: der Ordner
   * homebrew eines Laufwerks oder PS5-Sicherung/Spiele. */
  const cv = { id: "", plan: null, op: "", fl: "fpkg", drive: "", mode: "", job: null, timer: 0, ampr: false,
               name: "", check: null, cseq: 0, ctimer: 0, queue: null, qtimer: 0, guide: false, fresh: false,
               pack: "", pl: 9, pz: 5, dlc: new Set() };   /* dlc: die Content-IDs der DLC, die ein eigenes .pkg bekommen (FPKG, Dump Forge 0.6.1) */                  /* Packen beim Konvertieren: "" | "lz4" | "zstd", Stufe LZ4, Stufe zstd (die Laufzeit ist seit Dump Forge 0.6.0 immer AMPR EMU NG) */

  const CV_OPS = {
    ffpfsc: {
      t: "ffpfsc · komprimiert",
      d: (p) => p.kind === "folder"
        ? "Der Ordner wird als exFAT-Abbild in einen komprimierten PFS-Container gepackt, in einem Durchgang ohne Zwischendatei. Der Aufbau, den MkPFS und ShadowMountPlus empfehlen."
        : "Das Abbild wird in einen komprimierten PFS-Container gepackt."
    },
    ffpkg: {
      t: "ffpkg (UFS2) · unkomprimiert",
      d: (p) => "Ein UFS2-Abbild direkt aus dem Ordner, im Aufbau, den ShadowMountPlus empfiehlt (64-KiB-Blöcke). Unkomprimiert"
        + (p.ffpkg_bytes && !p.ffpkg_error ? `, das Abbild wird ${bytes(p.ffpkg_bytes)} groß.` : ".")
    },
    exfat: {
      t: "exFAT-Abbild · unkomprimiert",
      d: () => "Ein exFAT-Abbild mit 64-KiB-Clustern, wie ShadowMountPlus es für seinen schnellen Weg braucht."
    },
    /* 14.11.2026 (dumpforge.c): the program Dump Forge writes it; the app starts it, gives it the job and shows its steps. */
    fpkg: {
      t: "FPKG (Debug-.pkg) · für Kraken Mount",
      d: () => "Ein Debug-Paket (.pkg), das Kraken Mount einhängt (Reiter „KrakenMount“). Es schreibt das PS5-Programm Dump Forge von quer3q, das die App dafür startet."
    },
    /* 14.12.2026: the PS4 package of a PS4 game; Kraken Mount fake-installs it and the trophies register (from a folder or an image they never do). */
    ps4pkg: {
      t: "PS4-PKG (mit Trophäen) · für Kraken Mount",
      d: () => "Ein PS4-Paket (.pkg) mit den Trophäen des Spiels, unkomprimiert. Kraken Mount richtet es ein, die Konsole meldet die Trophäen an: Aus einem Ordner oder Abbild meldet sie bei jedem Start „Trophy registration failed“. Es schreibt das PS5-Programm Dump Forge."
    }
  };
  /* The compression levels of a debug FPKG: the op the app takes, its name and what it means (Dump Forge: balanced and smallest give a
     ~2.6 % smaller package and take about 6 and 9 times as long; stored is for a console that refuses a compressed one). */
  const CV_FLEVELS = [
    ["fpkg", "Schnell (empfohlen)", "Kraken-Kompression mit kurzer Rechenzeit."],
    ["fpkg-bal", "Ausgewogen", "Das Paket wird rund 2,6 % kleiner; es dauert etwa 6-mal so lange, alle Kerne rechnen durchgehend."],
    ["fpkg-min", "Kleinste", "Das kleinste Paket; es dauert etwa 9-mal so lange, alle Kerne rechnen durchgehend."],
    ["fpkg-raw", "Unkomprimiert", "Nichts wird komprimiert: das Paket ist viel größer. Für den Fall, dass die Konsole ein komprimiertes nicht startet."]
  ];
  /* A package (.pkg) that Dump Forge writes: the debug FPKG of a PS5 game at any level, or the PS4 package of a PS4 game ("ps4pkg"). */
  const cvIsPs4Pkg = (op) => op === "ps4pkg";
  const cvIsFpkg = (op) => typeof op === "string" && (op.indexOf("fpkg") === 0 || cvIsPs4Pkg(op));
  const cvKey = (op) => (cvIsFpkg(op) ? "fpkg" : op);          /* the key of the plan's targets: both packages go where the FPKG goes */
  const cvChoice = (op) => (cvIsPs4Pkg(op) ? op : cvKey(op));   /* the radio button of step 1 */
  const cvLevelName = (op) => { const l = CV_FLEVELS.find((x) => x[0] === op); return l ? l[1].replace(" (empfohlen)", "") : ""; };
  const cvOpName = (op) => (cvIsPs4Pkg(op) ? "PS4-PKG" : cvIsFpkg(op) ? "FPKG" : op === "exfat" ? "exFAT" : op === "ffpkg" ? "ffpkg" : "ffpfsc");
  const cvOpLabel = (op) => (cvIsPs4Pkg(op) ? "PS4-PKG" : cvIsFpkg(op) ? `FPKG · ${cvLevelName(op)}` : op);
  /* A package that is stored, not compressed: the FPKG level "Unkomprimiert" and the PS4 package. */
  const cvStored = (op) => op === "fpkg-raw" || cvIsPs4Pkg(op);
  /* Squeezing: the result is smaller than the game (ffpfsc and a compressed FPKG); the step is called "Komprimieren" then. */
  const cvSqueezes = (op) => op === "ffpfsc" || (cvIsFpkg(op) && !cvStored(op));
  /* Packing while converting (19.11.2026, gameconvert.c, Dump Forge): an exFAT or ffpkg image of a PS5 game folder that is written with the
     game packed straight into LZ4 or zstd packs. Only for these two formats, only when the plan says pack_ok and Dump Forge is there. */
  const cvPackable = (op) => op === "exfat" || op === "ffpkg";
  const cvPackKind = () => (cv.plan && cv.plan.pack_ok && cv.plan.dumpforge && cv.plan.dumpforge.installed && cvPackable(cv.op)
    && (cv.pack === "lz4" || cv.pack === "zstd") ? cv.pack : "");
  /* the fields of the three requests (check, start, queue) */
  const cvPackFields = () => {
    const k = cvPackKind();
    return k ? { pack: k, pack_level: k === "zstd" ? cv.pz : cv.pl, pack_runtime: "ng" } : {};
  };
  const cvPackName = (k) => (k === "zstd" ? "zstd-Packs" : "LZ4-Packs");
  /* die angekreuzten DLC (nur beim Format FPKG) für Prüfung, Start und Warteschlange */
  const cvDlcFields = () => (cvIsFpkg(cv.op) && !cvIsPs4Pkg(cv.op) && cv.dlc.size ? { dlc: [...cv.dlc] } : {});
  /* Squeezing of a job as the server reports it: also an image written with packs */
  const cvSqueezesJob = (j) => !!j.pack || cvSqueezes(j.op);
  /* What the result is, by its name: the job view and the end of it say it, not only the choice before. */
  const CV_FMT = { ffpfsc: "ffpfsc (komprimiertes PFS)", ffpkg: "ffpkg (UFS2-Abbild)", exfat: "exFAT-Abbild (.exfat)",
                   fpkg: "FPKG (Debug-.pkg), Stufe Schnell", "fpkg-bal": "FPKG (Debug-.pkg), Stufe Ausgewogen",
                   "fpkg-min": "FPKG (Debug-.pkg), Stufe Kleinste", "fpkg-raw": "FPKG (Debug-.pkg), unkomprimiert",
                   ps4pkg: "PS4-PKG (.pkg mit Trophäen), unkomprimiert" };

  /* Games with a lot of data or texture streaming can stutter from a compressed image: the reasons the scan found (gameconvert.c,
     stream_risk), in words; "" when there are none. */
  const cvStreamReasons = (p) => {
    const r = p && p.stream_risk;
    if (!r || !r.risky) return [];
    const out = [];
    if (r.big_data) out.push(`Es hat sehr viele Daten (${bytes(r.data_bytes)}).`);
    if (r.container_bytes > 0) out.push(`Es enthält große Streaming-Container (${(r.containers || []).join(", ")}, zusammen ${bytes(r.container_bytes)}).`);
    if (r.stream_dir) out.push(`Es hat einen Streaming-Ordner („${r.stream_dir}“, ${bytes(r.stream_dir_bytes)}).`);
    return out;
  };

  /* Unsigned PS5 executables (fsign.c, 07.11.2026): the console's loader refuses a plain ELF, so such a game does not start. The
     image gets them as FSELF; the game folder is only read. The scan of the plan names them (unsigned_exec). */
  const cvUnsigned = (p) => {
    const u = p && p.unsigned_exec;
    if (!u || (!u.count && !u.refused)) return "";
    const names = (u.files || []).slice(0, 4).join(", ") + (u.count > 4 ? ", …" : "");
    return (u.count ? `<div class="cp-warn"><b>Unsignierte Programmdateien</b>
        <span>${num(u.count)} Programmdateien dieses Spiels sind einfache ELF-Dateien, die die Konsole nicht startet. Das Abbild bekommt sie fake-signiert als FSELF; der Spielordner bleibt, wie er ist.</span>
        <small><code>${esc(names)}</code></small></div>` : "")
      + (u.refused ? `<p class="cp-why">${num(u.refused)} Programmdateien sind nicht signiert und ließen sich nicht signieren (ungewöhnlicher Aufbau). Sie bleiben, wie sie sind; das Spiel startet damit womöglich nicht.</p>` : "");
  };

  const cvBlocked = (d) => {
    const p = cv.plan;
    /* A .ffpkg is as big as its own image, which is not the exFAT one's size. */
    const need = cv.op === "ffpkg" && p.ffpkg_bytes ? p.ffpkg_bytes : cvIsFpkg(cv.op) && p.fpkg_unpack_bytes ? p.fpkg_unpack_bytes : p.raw_bytes;
    const fat32 = cv.op === "ffpkg" && d.fat32_too_big_ffpkg !== undefined ? d.fat32_too_big_ffpkg : d.fat32_too_big;
    /* A compressed FPKG gets smaller than the game: the check names a FAT32 drive, it is not turned away here. */
    if (fat32 && !(cvIsFpkg(cv.op) && !cvStored(cv.op)) && !cvPackKind()) return "FAT32 nimmt keine Datei über 4 GB auf";
    if (!d.enough_space) return `Zu wenig Platz: Nötig sind bis zu ${bytes(need)}`;
    const t = cv.mode && cv.op && d[cv.mode] ? d[cv.mode][cvKey(cv.op)] : null;
    /* Per target, not per drive: the drive-wide figure is the best case, and
       the leftover of this very target gives its room back only to it. */
    if (t && t.enough_space === false) return `Zu wenig Platz: Nötig sind bis zu ${bytes(need)}`;
    if (t && t.exists) return "Dort gibt es diese Datei schon";
    /* Ziel B mit einem PS4-Spiel: jedes Laufwerk (Slim, 13.12.2026: PS4-Abbild und -Ordner liefen auch von der M.2). Das Abbild eines PS4-Ordners
       für A oder C nur auf ein USB- oder M.2-Laufwerk (gameconvert.c, ps4); der Speicher der Konsole steht seit 13.12.2026 nur für B in der Liste. */
    if (cv.mode !== "kraken" && planIsPs4(p) && !cvIsFpkg(cv.op) && !/^\/mnt\/(usb|ext)/.test(d.mount)) return "PS4-Abbild für A/C nur auf USB oder M.2";
    return "";
  };

  /* The check before the start (gameconvert.c, ps5tm_gameconvert_check): everything that speaks for or against it, in one list. Red stops the
     start, yellow only warns. It is asked again at every choice and, a moment after the last key, at every letter of the name. */
  const cvQueueOpen = () => (cv.queue && cv.queue.open > 0 ? cv.queue.open : 0);
  const cvCheckPaint = (c) => {
    const box = $("#cv-check");
    if (!box) return;
    const ic = { ok: "✓", warn: "⚠", error: "✕" };
    /* eine Antwort ohne Liste (eine ältere App): keine Ausnahme mit rohem Text, sondern ein Satz (Prüfung 30.11.2026) */
    const checks = Array.isArray(c && c.checks) ? c.checks : [];
    if (!checks.length && !(c && c.target)) {
      box.innerHTML = `<p class="cp-err">Die Konsole hat keine Prüfung geschickt. Ist die App auf der Konsole aktuell?</p>`;
    }
    else box.innerHTML = checks.map((k) => `<div class="cv-row ${esc(k.level)}"><i aria-hidden="true">${ic[k.level] || "•"}</i>
        <div><span>${esc(k.text)}</span>${k.hint ? `<small>${esc(k.hint)}</small>` : ""}</div></div>`).join("")
      + (c.target ? `<p class="cp-dest cv-target"><span class="muted">Ziel</span> <code>${esc(c.target)}</code></p>` : "");
    const st = $('#cp-body [data-cp="start"]'), qu = $('#cp-body [data-cp="queue"]');
    cv.fresh = true;
    const og1 = !!ogBlockNow();                        /* „Original danach“: ein gesperrter Ordner beim Verschieben sperrt auch hier */
    if (st) st.disabled = !c.can_start || og1;
    if (qu) qu.disabled = !c.can_queue || og1;
  };
  const cvRefreshCheck = async () => {
    const box = $("#cv-check");
    if (!box || cp.view !== "cvplan") return;
    if (cv.cbusy) { cv.cpend = true; return; }          /* one question at a time; the newest state is asked once the answer is in */
    const seq = ++cv.cseq;
    const st = $('#cp-body [data-cp="start"]'), qu = $('#cp-body [data-cp="queue"]');
    if (!cv.op || !cv.drive || !cv.mode) {
      cv.check = null;
      box.innerHTML = `<p class="muted">Wähle Format, Art und Ziel, dann erscheint die Prüfung.</p>`;
      if (st) st.disabled = true;
      if (qu) qu.disabled = true;
      return;
    }
    cv.cbusy = true;
    try {
      const c = await api("/api/v1/library/convert/check", { method: "POST", timeoutMs: 120000,
        body: JSON.stringify({ id: cv.id, op: cv.op, target: cv.drive, mode: cv.mode, name: cv.name || "", ...cvPackFields(), ...cvDlcFields() }) });
      if (seq !== cv.cseq || cp.view !== "cvplan") return;
      /* inzwischen wurde etwas anderes gewählt: diese Antwort gilt dem alten Stand und gibt den Start nicht frei; die neue Frage folgt
         gleich (finally) (Prüfung 04.12.2026) */
      if (cv.cpend) return;
      cv.check = c;
      cvCheckPaint(c);
    } catch (e) {
      if (seq !== cv.cseq || cp.view !== "cvplan" || cv.cpend) return;
      cv.check = null;
      box.innerHTML = `<p class="cp-err">${esc(e.message)}</p>`;
      if (st) st.disabled = true;
      if (qu) qu.disabled = true;
    } finally {
      cv.cbusy = false;
      if (cv.cpend) { cv.cpend = false; cvRefreshCheck(); }
    }
  };
  const cvCheckSoon = () => {
    clearTimeout(cv.ctimer);
    cv.ctimer = setTimeout(cvRefreshCheck, 250);
  };
  /* The fields of the name template: the app takes the German and the English names ({titel}/{title}, {quelle}/{source});
     a page in another language shows the English ones, so nothing German stands in the field (08.12.2026). */
  const cvFields = () => (window.PS5_LANG || "de") === "de"
    ? { title: "{titel}", source: "{quelle}" } : { title: "{title}", source: "{source}" };
  /* The template that names a result as the game is named on the console. */
  const cvTemplate = () => {
    cv.name = `${cvFields().title} [{id}] v{version}`;
    const i = $('#cp-body input[name="cv-name"]');
    if (i) i.value = cv.name;
    cvCheckSoon();
  };

  /* Dump Forge, the engine of the debug FPKG: fetch it from GitHub (the app checks SHA256SUMS), then the plan is drawn anew. */
  const cvFetchEngine = async (btn) => {
    btn.disabled = true;
    btn.textContent = "Wird geladen …";
    try {
      const r = await api("/api/v1/dumpforge", { method: "POST", timeoutMs: 620000, body: JSON.stringify({ action: "fetch" }) });
      if (r.message) toast(r.message);
    } catch (e) { toast(e.message, "error"); }
    if (cp.view !== "cvplan" || !cv.plan) return;
    try { cv.plan.dumpforge = await api("/api/v1/dumpforge"); } catch (e) { /* the plan stays as it was */ }
    cvRenderPlan();
  };
  /* The guide for Dump Forge with the plain ELF (button "Anleitung" under the format FPKG): one sentence per element, so that each is translated whole. */
  const cvGuideHtml = () => `<div class="cv-guide">
      <h4>Dump Forge bei der reinen ELF-Version</h4>
      <p class="muted">Dump Forge steckt schon in der App. Du brauchst diese Anleitung nur, wenn du eine neuere Fassung willst.</p>
      <h5>Weg 1: Die App lädt eine neuere Fassung selbst</h5>
      <ol>
        <li>Öffne die App im Browser unter der Adresse der Konsole, Port 8086:<br><code>http://&lt;IP der Konsole&gt;:8086</code></li>
        <li>Wähle bei einem Spiel „Konvertieren“ und das Format „FPKG (Debug-.pkg)“.</li>
        <li>Drücke „Neue Fassung von GitHub laden“.</li>
        <li>Gibt es eine neuere Fassung, lädt die App sie von GitHub, prüft die SHA-256-Prüfsumme und legt sie ab (rund 18 MB). Sonst meldet sie, dass die neueste schon da ist.</li>
        <li>Danach nimmt die App die neue Fassung für jeden Auftrag.</li>
      </ol>
      <h5>Weg 2: Von Hand ablegen (ohne Internet auf der Konsole)</h5>
      <ol>
        <li>Besorge dir die ELF-Datei von Dump Forge vom PC (GitHub-Projekt quer3q/ps5-dump-forge).</li>
        <li>Kopiere sie per FTP (Port 2121) oder mit dem Dateimanager der App in diesen Ordner der Konsole:<br><code>/data/PS5-Cooling-Center/dumpforge/</code><br><span class="muted">Die App legt diesen Ordner bei jedem Start selbst an.</span></li>
        <li>Der Name muss stimmen (die Version nur aus Ziffern und Punkten und neuer als die eingebaute):<br><code>ps5-dump-forge-&lt;Version&gt;-ps5.elf</code></li>
        <li>Die Datei muss zwischen 1 und 40 MiB groß sein und eine echte ELF-Datei sein.</li>
        <li>Ein Neustart der App ist nicht nötig; sie nimmt die Datei beim nächsten Auftrag.</li>
      </ol>
      <h5>Hinweise</h5>
      <ul>
        <li>Liegen mehrere Fassungen da, nimmt die App die höchste Version. Bei gleicher Version gewinnt der Ordner der App vor den Kachel-Ordnern.</li>
        <li>Dump Forge steckt in der App und damit auch in beiden Kacheln (FAKE86921, FAKE86922).</li>
        <li>Die App startet Dump Forge bei Bedarf selbst und beendet es nach dem Auftrag wieder. Du musst es nicht von Hand starten.</li>
      </ul>
    </div>`;
  /* A game with AMPR packs: Dump Forge decodes them before it writes the package, as Kraken Mount takes no package with packs in it. */
  const cvUnpackNote = (p) => {
    if (!p.fpkg_unpack) return "";
    const kind = p.fpkg_unpack === "lz4" ? "LZ4" : "zstd";
    const size = p.fpkg_unpack_bytes
      ? `Das ungepackte Spiel ist ${bytes(p.fpkg_unpack_bytes)} groß, das Paket wird je nach Stufe kleiner.`
      : "Wie groß das ungepackte Spiel wird, weiß erst Dump Forge.";
    return `<div class="cp-warn cv-engine"><b>Die Packs werden vor dem Umwandeln ausgepackt.</b>
      <span>Das Spiel liegt in AMPR-Packs (${kind}), und Kraken Mount nimmt kein Paket mit Packs an. Dump Forge löst sie deshalb beim Umwandeln auf: Das Paket enthält die ungepackten Dateien, das Original bleibt unverändert.</span>
      <span>${size}</span></div>`;
  };
  /* Where Dump Forge stands (there, or to be fetched): under the format FPKG and under the packing of an image. */
  const cvEngineHtml = (df) => {
    const ver = esc(df.version || "");
    /* Dump Forge is part of the app since 21.11.2026, so it is always "da"; the button asks GitHub for a newer one (the answer is a message: "schon da" or "geladen"). */
    return df.installed
      ? `<div class="cv-engine cv-engine-row"><p class="muted">${df.running
          ? `Dump Forge ${ver} ist da und läuft schon. Die App startet es für den Auftrag und beendet es danach wieder.`
          : `Dump Forge ${ver} ist da. Die App startet es für den Auftrag und beendet es danach wieder.`}</p>
          <button type="button" class="btn ghost" data-cp="dfetch"${df.fetching ? " disabled" : ""}>Neue Fassung von GitHub laden</button></div>`
      : `<div class="cp-warn cv-engine"><b>Dump Forge fehlt noch.</b>
          <span>Mit dem Knopf holt die App es von GitHub und vergleicht die Prüfsumme mit SHA256SUMS.</span>
          <span>Selbst laden geht auch: Lege die ELF-Datei von Dump Forge (Name: ps5-dump-forge-VERSION-ps5.elf) in diesen Ordner der PS5:</span>
          <code>${esc(df.folder || "/data/PS5-Cooling-Center/dumpforge")}</code>
          <button type="button" class="btn" data-cp="dfetch"${df.fetching ? " disabled" : ""}>Dump Forge laden</button></div>`;
  };
  /* Under the format exFAT / ffpkg: pack the game while the image is written. One group of choices: whether and which level. The runtime is AMPR EMU NG:
     Dump Forge 0.6.0 no longer carries the original APR-EMU and refuses it for LZ4 packs, so the choice of 19.11.2026 is gone (26.11.2026). */
  const cvPackExtra = (p) => {
    const df = p.dumpforge || {};
    if (!p.pack_ok) {
      return `<div class="cp-sub cv-pack"><h5>Packen (AMPR-Packs)</h5>
        <p class="cp-why">Bei diesem Spiel nicht möglich: ${esc(p.pack_error || "")}</p></div>`;
    }
    const kinds = [
      ["", "Nicht packen", "Das Abbild enthält die Dateien des Spiels, wie sie sind."],
      ["lz4", "LZ4-Packs", "Dump Forge packt das Spiel beim Schreiben in LZ4-Packs, ohne Zwischenordner, und legt AMPR EMU NG ins Spiel. Das spart Platz; AMPR EMU NG entpackt die Packs beim Spielen."],
      ["zstd", "zstd-Packs (nur AMPR EMU NG)", "Dump Forge packt das Spiel beim Schreiben in zstd-Packs und legt AMPR EMU NG ins Spiel, die einzige Fassung, die zstd liest."]
    ];
    const kind = cvPackKind();
    const radios = (name, rows, cur) => rows.map(([v, t, d, off]) => `<label class="cp-choice${off ? " off" : ""}">
        <input type="radio" name="${name}" value="${esc(String(v))}" ${String(cur) === String(v) ? "checked" : ""} ${off ? "disabled" : ""}>
        <span class="cp-choice-text"><b>${esc(t)}</b>${d ? `<span class="muted">${esc(d)}</span>` : ""}</span></label>`).join("");
    const rows = kinds.map(([v, t, d]) => [v, t, d, v !== "" && !df.installed]);          /* without Dump Forge nothing is packed: greyed out, with the button below */
    const lv = kind === "zstd" ? ZST_LEVELS : AL_LEVELS;
    return `<div class="cp-sub cv-pack"><h5>Packen (AMPR-Packs)</h5>
      <div class="cp-list">${radios("cv-pk", rows, kind)}</div>
      ${kind ? `<h5>Stufe</h5><div class="cp-list">${radios(kind === "zstd" ? "cv-pz" : "cv-pl", lv, kind === "zstd" ? cv.pz : cv.pl)}</div>` : ""}
      ${kind ? `<p class="muted cv-engine">Die Quelle wird zweimal gelesen (erst messen, dann schreiben): Das dauert länger. Das Original bleibt unverändert. Eine Prüfsummen-Datei (.sha256) entsteht dabei nicht.</p>` : ""}
      ${kind || !df.installed ? cvEngineHtml(df) : ""}</div>`;
  };

  /* Under the format FPKG: the compression level, and where Dump Forge stands (there, or to be fetched). */
  const cvFpkgExtra = (p) => {
    const df = p.dumpforge || {};
    const levels = CV_FLEVELS.map(([op, t, d]) => `<label class="cp-choice">
        <input type="radio" name="cv-fl" value="${esc(op)}" ${cv.op === op ? "checked" : ""}>
        <span class="cp-choice-text"><b>${esc(t)}</b><span class="muted">${esc(d)}</span></span></label>`).join("");
    const engine = cvEngineHtml(df);
    const guide = `<div class="cv-engine-guide"><button type="button" class="btn ghost" data-cp="guide">${cv.guide ? "Anleitung schließen" : "Anleitung"}</button></div>${cv.guide ? cvGuideHtml() : ""}`;
    return `<div class="cp-sub">${cvUnpackNote(p)}<h5>Kompressionsstufe</h5><div class="cp-list">${levels}</div>${cvDlcHtml(p)}${engine}${guide}</div>`;
  };

  /* DLC als eigene Pakete (30.11.2026, Dump Forge 0.6.1): Der Plan nennt, was dlc_emu.ini des Spiels in [PSAC] und [PSAL] auflistet. Ein
     angekreuztes DLC bekommt nach dem Paket des Spiels ein eigenes .pkg daneben (<Content-ID>.pkg), mit seinem Datenordner oder nur der
     Lizenz. Für Kraken Mount braucht es das nicht (die DLC stecken im Paket des Spiels, dlc_emu meldet sie an); gedacht ist es für das
     Installieren auf der Konsole. Ab Werk ist nichts angekreuzt. */
  const cvDlcList = (p) => (p && Array.isArray(p.dlc) ? p.dlc.filter((x) => x && typeof x.content_id === "string") : []);
  const cvDlcHtml = (p) => {
    const list = cvDlcList(p);
    if (!list.length) return p && p.dlc_note ? `<h5>DLC als eigene Pakete</h5><p class="muted cv-dlc-note">${esc(p.dlc_note)}</p>` : "";
    /* x.blocked: a DLC the console cannot build now, greyed out with the reason (no longer sent since 9767bf9: a licence alone of a game with an
       icon is built from a helper folder, "helper": true; kept for an older app or a future reason) */
    const rows = list.map((x) => `<label class="cp-choice${x.blocked ? " off" : ""}">
        <input type="checkbox" name="cv-dlc" value="${esc(x.content_id)}" ${cv.dlc.has(x.content_id) && !x.blocked ? "checked" : ""}${x.blocked ? " disabled" : ""}>
        <span class="cp-choice-text"><b data-no-i18n>${esc(x.name || x.content_id)}</b>
          <span class="muted"><span data-no-i18n>${esc(x.content_id)}</span> · ${esc(x.data ? (x.bytes > 0 ? `${bytes(x.bytes)} Daten` : "mit Daten") : "nur Lizenz, ohne Daten")}</span>
          ${x.blocked ? `<span class="muted">${esc(x.blocked)}</span>` : ""}</span></label>`).join("");
    const n = list.length, on = list.filter((x) => cv.dlc.has(x.content_id)).length;
    return `<h5>DLC als eigene Pakete</h5>
      <p class="muted cv-dlc-note">${esc(`Die dlc_emu.ini des Spiels nennt ${n} DLC. Für Kraken Mount ist nichts zu tun: Die DLC stecken im Paket des Spiels. Wer Spiel und DLC auf der Konsole installieren will, lässt hier für jedes angekreuzte DLC ein eigenes .pkg bauen. Es kommt neben das Paket des Spiels und lässt sich unter „Pakete“ installieren.`)}</p>
      <div class="cp-list">${rows}</div>
      <div class="cv-dlc-acts"><button type="button" class="btn ghost" data-cp="dlc-all">Alle</button>
        <button type="button" class="btn ghost" data-cp="dlc-none">Keine</button>
        <span class="muted">${esc(on ? `${on} von ${n} gewählt` : "Keins gewählt: nur das Paket des Spiels")}</span></div>`;
  };

  /* Why a format cannot be chosen for this game ("" when it can): the plan's ffpkg_error / fpkg_error (for "ps4pkg": a PS4 update or add-on). */
  const cvOpWhy = (p, op) => (op === "ffpkg" ? p.ffpkg_error : op === "fpkg" || op === "ps4pkg" ? p.fpkg_error : "") || "";

  const cvRenderPlan = () => {
    const p = cv.plan;
    const body = $("#cp-body");
    if (!p || !body) return;
    cp.view = "cvplan";
    ogAutoHandover();                                              /* PS4-PKG für Kraken Mount: „Verschieben“ vorwählen, auch wenn der Plan es gleich so vorschlägt */
    txt("#cp-title", `„${p.name}“ konvertieren`);
    const g = gm.list.find((x) => x.title_id === p.title_id);
    const fmt = g && g.format ? (GM_FORMATS[g.format] || g.format) : "";

    /* Only operations this page knows by name; the value is text like any other. */
    /* A .ffpkg the app already knows it cannot build (a folder with too many entries, a file too big) is shown
       with the reason, and cannot be chosen; so is the FPKG of a game whose packs cannot be handled (not looked at, or zstd and LZ4 together: fpkg_error). */
    if (!p.pack_ok || !(p.dumpforge && p.dumpforge.installed)) cv.pack = "";                   /* nothing chosen that cannot be done */
    const ops = p.ops.filter((op) => CV_OPS[op]).map((op) => {
      const why = cvOpWhy(p, op);
      const off = !!why;
      return `<label class="cp-choice${off ? " off" : ""}">
        <input type="radio" name="cv-op" value="${esc(op)}" ${cvChoice(cv.op) === op ? "checked" : ""} ${off ? "disabled" : ""}>
        <span class="cp-choice-text"><b>${esc(CV_OPS[op].t)}${op === "ffpfsc" && p.kind === "folder" ? " (empfohlen)" : ""}</b>
          <span class="muted">${esc(CV_OPS[op].d(p))}</span>
          ${off ? `<span class="cp-why">Bei diesem Spiel nicht möglich: ${esc(why)}</span>` : ""}
          ${op === "ffpfsc" && cvStreamReasons(p).length ? `<span class="cp-why">Achtung: Bei diesem Spiel sind Ruckler möglich (viele Daten oder Texture-Streaming): ein komprimiertes Abbild muss beim Spielen ständig entpackt werden.</span>` : ""}</span></label>`
        + (op === "fpkg" && cvIsFpkg(cv.op) ? cvFpkgExtra(p) : "")
        + (cvPackable(op) && cv.op === op ? cvPackExtra(p) : "");
    }).join("")
      + (g && g.can_unpack ? `<label class="cp-choice">
        <input type="radio" name="cv-op" value="unpack">
        <span class="cp-choice-text"><b>Dump-Ordner · entpacken</b>
          <span class="muted">ShadowMountPlus entpackt das Abbild in einen Ordner.</span></span></label>` : "");

    const drives = p.targets.map((d) => {
      const why = cvBlocked(d);
      if (why && cv.drive === d.mount) cv.drive = "";
      return `<label class="cp-choice${why ? " off" : ""}">
          <input type="radio" name="cv-drive" value="${esc(d.mount)}"
            ${cv.drive === d.mount ? "checked" : ""} ${why ? "disabled" : ""}>
          <span class="cp-choice-text"><b>${esc(d.label)}</b>
            <span class="muted">${cpBytes(d.free_bytes)} frei${d.fs ? ` · ${esc(cpFs(d.fs))}` : ""}${d.source_here ? " · hier liegt das Original" : ""}</span>
            ${why ? `<span class="cp-why">${esc(why)}</span>` : ""}</span>
        </label>`;
    }).join("");

    const sel = p.targets.find((d) => d.mount === cv.drive);
    const tgt = sel && cv.mode && cv.op && sel[cv.mode] ? sel[cv.mode][cvKey(cv.op)] : null;
    const target = tgt ? tgt.path : "";

    body.innerHTML = `
      <p class="cp-src"><span class="muted">Quelle</span> <code>${esc(p.source)}</code>
        <span>${fmt ? `${esc(fmt)} · ` : ""}${p.kind === "folder"
          ? `${cpFiles(p.files)}, als exFAT-Abbild ${bytes(p.raw_bytes)}`
          : bytes(p.raw_bytes)}</span></p>

      ${p.ps4 ? `<div class="cp-warn"><b>PS4-Spiel</b>: ShadowMountPlus bindet PS4-Abbilder ab Version 1.7beta8 ein,
          in allen drei Formaten. Die App legt eine <code>param.json</code> aus der <code>param.sfo</code> mit ins Abbild,
          damit auch ältere Versionen es finden. Für ShadowMountPlus und als Sicherung nur auf ein USB- oder M.2-Laufwerk: Mit
          ShadowMountPlus bringt ein PS4-Titel aus dem Speicher der Konsole sie zum Absturz. Für Kraken Mount auf jedes Laufwerk, auch in den
          Speicher der Konsole. Aus einem Ordner oder Abbild meldet die Konsole bei PS4-Spielen „Trophy registration failed“ (0x80551618), und manche Titel bleiben bei „Bitte warten“ stehen. Für die Trophäen gibt es das Format „PS4-PKG (mit Trophäen)“: Kraken Mount richtet das Paket ein wie eine Installation.</div>`
        : cvIsPs4Pkg(cv.op) ? `<div class="cp-warn"><b>PS4-Spiel</b>: Aus einem Abbild meldet die Konsole bei PS4-Spielen „Trophy registration failed“ (0x80551618). Das PS4-Paket bringt die Trophäen mit, Kraken Mount richtet es ein wie eine Installation.</div>` : ""}
      ${cvUnsigned(p)}
      <h4 class="cp-step">1. Was soll entstehen?</h4>
      <div class="cp-list">${ops}</div>
      ${p.kind === "folder" && !p.ps4 && !cvIsFpkg(cv.op) && !cvPackKind() ? `<label class="cp-choice cv-ampr">
        <input type="checkbox" name="cv-ampr" ${cv.ampr ? "checked" : ""}>
        <span class="cp-choice-text"><b>AMPR-Index vorher bauen</b>
          <span class="muted">Für Spiele mit APR-EMU: legt <code>ampr_emu.index</code> (die Liste aller Dateien) in den Ordner,
            bevor er gepackt wird; er kommt so mit ins Abbild. Ein alter Index bleibt als <code>ampr_emu.index.bak</code>.</span></span>
      </label>` : ""}

      <h4 class="cp-step">2. Als was?</h4>
      <div class="cp-list">${playModes("cv-mode", cv.mode, cvIsFpkg(cv.op), planIsPs4(p), planHasKraken(p))}
      </div>
      ${cv.mode === "kraken" ? (cvIsPs4Pkg(cv.op) && ogOffered(cv.id) ? "" : krakenTwinWarn(p.title_id))   /* PS4-PKG: „Original danach“ sagt es (Übergabe) */
        : cv.mode === "homebrew" && !ogOffered(cv.id) ? `<div class="cp-warn"><b>⚠ ShadowMountPlus findet das Spiel
          danach zweimal</b>: das Original und das neue Abbild, beide mit der Titel-ID
          ${esc(p.title_id)}. Das kann beim Einbinden Probleme machen. ShadowMountPlus rät, je
          Titel-ID nur eine Quelle zu behalten. Lösche das Original erst, wenn das neue Abbild
          startet.</div>` : ""}

      <h4 class="cp-step">3. Wohin?</h4>
      <div class="cp-list">${drives || `<p class="muted">Kein Laufwerk gefunden.</p>`}</div>

      <h4 class="cp-step">4. Name der Ausgabe</h4>
      <div class="cv-name">
        <input type="text" name="cv-name" value="${esc(cv.name)}" maxlength="190" spellcheck="false" autocomplete="off"
          placeholder="Leer: der Name des Ordners ({quelle})" aria-label="Name der Ausgabe">
        <button type="button" class="btn" data-cp="tpl">Vorlage einsetzen</button>
      </div>
      <p class="muted cv-name-hint">Felder: <code>${cvFields().title}</code> <code>{id}</code> <code>{version}</code> <code>${cvFields().source}</code>. Der Rest bleibt, wie du ihn schreibst.</p>

      <h4 class="cp-step">5. Prüfung danach</h4>
      <div class="cp-list">
        <label class="cp-choice">
          <input type="radio" name="cv-verify" value="full" ${cv.verify !== "quick" ? "checked" : ""}>
          <span class="cp-choice-text"><b>Gründlich (empfohlen)</b>
            <span class="muted">${cvIsFpkg(cv.op)
              ? "Dump Forge liest jedes Byte des fertigen Pakets noch einmal vom Laufwerk und prüft es. Das dauert länger."
              : cvPackKind()
              ? "Dump Forge liest jedes Byte des fertigen Abbilds noch einmal vom Laufwerk und prüft es. Das dauert länger."
              : "Liest das ganze Ergebnis noch einmal vom Laufwerk, prüft jeden Block und legt die Prüfsummen-Datei (SHA-256) an."}</span></span>
        </label>
        <label class="cp-choice">
          <input type="radio" name="cv-verify" value="quick" ${cv.verify === "quick" ? "checked" : ""}>
          <span class="cp-choice-text"><b>Schnell</b>
            <span class="muted">${cvIsPs4Pkg(cv.op)
              ? "Beim PS4-Paket liest Dump Forge immer jede Datei zurück: Schnell ist hier dasselbe wie Gründlich."
              : cvIsFpkg(cv.op) || cvPackKind()
              ? "Dump Forge prüft den ganzen Aufbau, kleine Dateien ganz und vom Rest eine zufällige Stichprobe."
              : cv.op === "ffpkg"
              ? "Prüft den Aufbau und alle Dateien in einem Durchgang (statt in zwei) und legt keine Prüfsummen-Datei an."
              : "Prüft den Aufbau und eine Stichprobe über das ganze Abbild; das Ergebnis wird nicht noch einmal ganz gelesen und es gibt keine Prüfsummen-Datei. Spart bei großen Spielen viel Zeit."}</span></span>
        </label>
      </div>

      <div id="og-box">${ogBoxInner()}</div>

      ${cv.op ? `<p class="cp-dest"><span class="muted">Format</span> <b>${esc(CV_FMT[cv.op] || cv.op)}${cvPackKind() ? ` · ${esc(cvPackName(cvPackKind()))}` : ""}</b></p>` : ""}
      <h4 class="cp-step">Prüfung vor dem Start</h4>
      <div id="cv-check" class="cv-check" aria-live="polite"><p class="muted">Die Prüfung läuft …</p></div>
      ${cvIsFpkg(cv.op)
        ? `<p class="muted">Dump Forge läuft dabei als eigenes Programm auf der PS5 und schreibt das Paket; die App zeigt seine Schritte hier. Bei großen Spielen dauert das.
            Eine Prüfsummen-Datei entsteht nicht.</p>`
        : cvPackKind()
        ? `<p class="muted">Dump Forge läuft dabei als eigenes Programm auf der PS5 und schreibt das Abbild; die App zeigt seine Schritte hier. Bei großen Spielen dauert das.
            Eine Prüfsummen-Datei entsteht nicht.</p>`
        : cv.verify === "quick"
        ? `<p class="muted">Die PS5 rechnet dabei mit niedriger Priorität, damit Lüftersteuerung und Oberfläche Vorrang behalten. Bei großen Spielen dauert das. Danach prüft sie das Ergebnis schnell (Aufbau und Stichprobe); eine Prüfsummen-Datei entsteht dabei nicht.</p>`
        : `<p class="muted">Die PS5 rechnet dabei mit niedriger Priorität, damit Lüftersteuerung und
        Oberfläche Vorrang behalten. Bei großen Spielen dauert das. Danach liest sie das ganze
        Ergebnis zur Prüfung noch einmal vom Laufwerk; daneben entsteht eine Datei mit der
        Endung <code>.sha256</code> und der Prüfsumme (SHA-256).</p>`}
      <div class="cp-actions">
        ${cvQueueOpen() ? `<button type="button" class="btn" data-cp="queueview">Warteschlange ansehen (${cvQueueOpen()})</button>` : ""}
        <button type="button" class="btn" data-cp="close">Abbrechen</button>
        <button type="button" class="btn" data-cp="queue" disabled>Zur Warteschlange</button>
        <button type="button" class="btn primary" data-cp="start" disabled>Konvertieren starten</button>
      </div>`;
    cv.fresh = false;                                 /* die Prüfung vor dem Start gilt erst, wenn sie für diesen Stand da ist */
    cvRefreshCheck();
    ogRendered();
  };

  /* How far the measure pass of an image with packs has come, in percent; -1 when the job does not pack, is not measuring or Dump Forge has not told its size yet */
  const cvMeasurePct = (j) => j && j.state === "scanning" && j.pack && j.measure_total_bytes > 0
    ? Math.min(100, Math.floor(j.measure_done_bytes * 100 / j.measure_total_bytes)) : -1;

  /* DLC-Pakete nach dem Paket des Spiels (30.11.2026, gameconvert.c: dlc): ein eigener Auftrag von Dump Forge. Das Paket des Spiels ist dann
     schon fertig und geprüft; ein Fehler bei den DLC ändert daran nichts. */
  const cvDlcJobHtml = (j) => {
    const d = j && j.dlc;
    if (!d || !d.total) return "";
    const n = d.total, b = d.built || 0;
    if (d.state === "waiting") return j.active ? `<p class="muted">${esc(`Danach baut Dump Forge ${n} DLC-Paket(e) neben das Paket des Spiels.`)}</p>` : "";   /* der Auftrag endete vorher */
    if (d.state === "running") {
      const pct = Math.min(100, Math.floor(((d.done || 0) * 100) / n));
      return `<div class="cv-dlc-job"><p class="cp-num"><b>DLC-Pakete</b> · ${esc(`Paket ${Math.min((d.done || 0) + 1, n)} von ${n}`)}${d.current ? ` · <span data-no-i18n>${esc(d.current)}</span>` : ""}</p>
        <div class="cp-bar"><div style="width:${pct}%"></div></div>
        <p class="muted">Das Paket des Spiels ist fertig und geprüft. Jetzt baut Dump Forge die DLC-Pakete daneben.</p></div>`;
    }
    if (d.state === "done") return `<p class="cp-ok">${esc(`✓ ${b} DLC-Paket(e) neben dem Paket des Spiels, je als Content-ID.pkg.`)}</p>
      <p class="muted">Installieren lassen sie sich unter „Pakete“. Für Kraken Mount braucht es sie nicht.</p>`;
    if (d.state === "cancelled") return `<p class="muted">${esc(`DLC-Pakete abgebrochen: ${b} von ${n} gebaut. Das Paket des Spiels ist fertig.`)}</p>
      <p class="muted">Das Original bleibt liegen.</p>`;
    return `<p class="cp-err">${esc(`DLC-Pakete: ${b} von ${n} gebaut.`)}${d.message ? ` ${esc(d.message)}` : ""}</p>
      <p class="muted">Das Paket des Spiels ist fertig und geprüft. Das Original bleibt liegen.</p>`;
  };

  const cvRenderJob = () => {
    const j = cv.job;
    const body = $("#cp-body");
    if (!j || !body) return;
    cp.view = "cvjob";
    txt("#cp-title", `„${j.name || j.title_id}“ konvertieren`);
    const pct = j.total_bytes > 0 ? Math.min(100, Math.floor(j.done_bytes * 100 / j.total_bytes)) : 0;
    const where = `<p class="cp-dest"><span class="muted">Ziel</span> <code>${esc(j.target || "")}</code></p>`
      + (CV_FMT[j.op] ? `<p class="cp-dest"><span class="muted">Format</span> <b>${esc(CV_FMT[j.op])}${j.pack ? ` · ${esc(cvPackName(j.pack))}` : ""}</b></p>` : "");
    const verb = cvSqueezes(j.op) ? "komprimiert" : "geschrieben";
    let html;
    if (j.state === "scanning") {
      /* An image with packs: the measure pass has a bar and a time to go as soon as Dump Forge has told its size (the estimate of the app, not the game's bytes) */
      const mpct = cvMeasurePct(j);
      html = mpct >= 0
        ? `<div class="cp-bar"><div style="width:${mpct}%"></div></div>
          <p class="cp-num"><b>${mpct} %</b> · wird für die Packs vermessen</p>
          <p class="muted">${j.eta_s ? cpEta(j.eta_s) : "Tempo wird gemessen"}</p>
          ${where}
          <p class="muted">Das läuft auf der PS5 weiter, auch wenn du dieses Fenster schließt.</p>`
        : `<p>${j.pack ? "Das Spiel wird für die Packs vermessen …" : "Das Spiel wird vermessen …"}</p>${where}`;
    } else if (j.state === "writing") {
      /* A job that packs: the bar's length is only an estimate (the size of the packs is not known before), so no "x of y GB" */
      html = `<div class="cp-bar"><div style="width:${pct}%"></div></div>
        <p class="cp-num"><b>${pct} %</b> · ${j.pack ? "wird gepackt und geschrieben" : `${cpBytes(j.done_bytes)} von ${bytes(j.total_bytes)} ${verb}`}</p>
        <p class="muted">${j.bytes_per_s ? `${bytes(j.bytes_per_s)}/s` : "Tempo wird gemessen"}${j.eta_s ? ` · ${cpEta(j.eta_s)}` : ""}</p>
        ${where}
        <p class="muted">Das läuft auf der PS5 weiter, auch wenn du dieses Fenster schließt.</p>`;
    } else if (j.state === "verifying" && j.dlc && j.dlc.state === "running") {
      html = `${where}<p class="muted">Das läuft auf der PS5 weiter, auch wenn du dieses Fenster schließt.</p>`;      /* the DLC block below says what runs */
    } else if (j.state === "verifying") {
      /* The result is read back from the drive and checked, all of it. */
      const cpct = j.check_total_bytes > 0
        ? Math.min(100, Math.floor(j.check_done_bytes * 100 / j.check_total_bytes)) : 0;
      html = `<div class="cp-bar"><div style="width:${cpct}%"></div></div>
        <p class="cp-num"><b>${cpct} %</b> · das Ergebnis wird vom Laufwerk zurückgelesen und geprüft</p>
        <p class="muted">${j.bytes_per_s ? `${bytes(j.bytes_per_s)}/s` : "Tempo wird gemessen"}${j.eta_s ? ` · ${cpEta(j.eta_s)}` : ""}</p>
        ${where}
        <p class="muted">Das läuft auf der PS5 weiter, auch wenn du dieses Fenster schließt.</p>`;
    } else if (j.state === "done") {
      const ratio = j.total_bytes > 0 && j.output_bytes ? Math.round(j.output_bytes * 100 / j.total_bytes) : 0;
      html = `<p class="cp-ok">${cvSqueezesJob(j) && ratio
          ? `✓ Fertig und geprüft: ${bytes(j.output_bytes)} statt ${bytes(j.total_bytes)} (${ratio} %).`
          : `✓ Fertig und geprüft: ${bytes(j.output_bytes)}.`}</p>${where}
        ${cpSums(j, "das Ergebnis")}
        ${cvIsPs4Pkg(j.op) && j.mode === "kraken" ? (ogHandled("convert", j.title_id)
          ? `<p class="muted">Übergabe an Kraken Mount: Sobald die App das Original abgemeldet und weggeräumt hat (Zeile „Original danach“), sucht Kraken Mount neu und richtet das PS4-Paket ein; dafür muss es eingeschaltet sein (Reiter „KrakenMount“). Die Trophäen meldet die Konsole beim ersten Start an.</p>`
          : `<p class="muted">Kraken Mount findet das PS4-Paket im Ordner „Kraken-Games“ des Laufwerks und richtet es ein; die Trophäen meldet die Konsole beim ersten Start an. Solange das Original angemeldet ist (bei ShadowMountPlus oder Kraken Mount), nimmt Kraken Mount das Paket nicht an: Lösche das Original in der Spieleliste (die App meldet es dabei ab), dann im Reiter „KrakenMount“ „Jetzt suchen“.</p>`)
        : j.mode === "kraken" || (cvIsFpkg(j.op) && j.mode === "homebrew") ? `<p class="muted">Kraken Mount findet das Ergebnis im Ordner „Kraken-Games“ des Laufwerks (Reiter „KrakenMount“, Knopf „Jetzt suchen“) und meldet es an. Läuft das Original noch bei ShadowMountPlus, hänge es vorher aus.</p>`
        : /^CUSA/.test(j.title_id || "") && j.mode === "homebrew" ? `<p class="muted">ShadowMountPlus findet das Abbild bei seinem nächsten Durchlauf im Ordner „homebrew“ des Laufwerks. Ob das Spiel läuft, zeigt erst ein Test. Aus einem Abbild meldet die Konsole bei PS4-Spielen „Trophy registration failed“ (0x80551618), und manche Titel bleiben bei „Bitte warten“ stehen. Für die Trophäen gibt es das Format „PS4-PKG (mit Trophäen)“ für Kraken Mount.</p>`
        : j.mode === "homebrew" ? (ogHandled("convert", j.title_id) ? "" : `<p class="muted">ShadowMountPlus findet das neue Abbild bei seinem
          nächsten Durchlauf. Das Spiel liegt jetzt zweimal vor. Lösche das Original erst, wenn das
          neue Abbild startet.</p>`) : `<p class="muted">Die Sicherung wird nicht eingebunden.</p>`}`;
    } else if (j.state === "cancelled") {
      html = `<p>Abgebrochen. Die unfertige Datei hat die App wieder entfernt
        (oder ersetzt sie beim nächsten Versuch, falls das Laufwerk das Löschen verweigert).</p>${where}`;
    } else if (j.state === "failed") {
      html = `<p class="cp-err">✗ ${esc(j.error || "Das Konvertieren ist gescheitert.")}</p>${where}
        <p class="muted">Die unfertige Datei hat die App wieder entfernt, oder sie ersetzt sie beim
          nächsten Versuch, falls das Laufwerk das Löschen verweigert. Das Original ist unberührt.</p>`;
    } else {
      html = `<p class="muted">Keine Konvertierung.</p>`;
    }
    const active = !!j.active;
    html = cvStages(j) + html + cvDlcJobHtml(j) + ogJobHtml("convert", j.title_id);
    const qn = cvQueueOpen();
    paintJob(body, html, `
        ${active ? `<button type="button" class="btn" data-cp="cancel">Konvertieren abbrechen</button>` : ""}
        ${qn || (cv.queue && cv.queue.items && cv.queue.items.length) ? `<button type="button" class="btn" data-cp="queueview">Warteschlange${qn ? ` (${qn})` : ""}</button>` : ""}
        <button type="button" class="btn${active ? "" : " primary"}" data-cp="close">${active ? "Im Hintergrund weiter" : "Schließen"}</button>`);
    ogJobSeen("convert", j.title_id, active, j.started_ms);
  };

  /* The steps of a conversion with the time each took (gameconvert.c: stages): done, running (with its share), stopped there, still to come. */
  const cvDur = (ms) => {
    const s = Math.max(0, Math.round(ms / 1000)), h = Math.floor(s / 3600), m = Math.floor((s % 3600) / 60), r = s % 60;
    return h ? `${h}:${String(m).padStart(2, "0")}:${String(r).padStart(2, "0")}` : `${m}:${String(r).padStart(2, "0")}`;
  };
  const cvStages = (j) => {
    if (!j || !j.stages || !j.stages.length) return "";
    const names = { scan: "Vermessen", write: j.pack ? "Packen und schreiben" : cvSqueezes(j.op) ? "Komprimieren" : "Schreiben", verify: "Prüfen", rename: "Umbenennen",
                    dlc: "DLC-Pakete" };
    const dl = j.dlc && j.dlc.total ? j.dlc : null;
    const dlcNow = dl ? `Paket ${Math.min((dl.done || 0) + 1, dl.total)} von ${dl.total}` : "";
    const pct = j.total_bytes > 0 ? Math.min(100, Math.floor(j.done_bytes * 100 / j.total_bytes)) : 0;
    const cpct = j.check_total_bytes > 0 ? Math.min(100, Math.floor(j.check_done_bytes * 100 / j.check_total_bytes)) : 0;
    const mpct = cvMeasurePct(j);
    return `<div class="cv-steps" role="list">${j.stages.map((x) => {
      const what = x.state === "done" ? cvDur(x.ms)
        : x.state === "now" ? `${cvDur(x.ms)}${x.id === "write" ? ` · ${pct} %` : x.id === "verify" ? ` · ${cpct} %` : x.id === "scan" && mpct >= 0 ? ` · ${mpct} %` : x.id === "dlc" && dlcNow ? ` · ${dlcNow}` : ""}`
        : x.state === "stopped" ? `${cvDur(x.ms)} · hier beendet` : "noch offen";
      return `<div class="cv-step ${esc(x.state)}" role="listitem"><b>${x.state === "done" ? "✓ " : ""}${esc(names[x.id] || x.id)}</b><span>${esc(what)}</span></div>`;
    }).join("")}</div>`;
  };

  /* The queue of conversions (convqueue.c). Added from the plan; it runs one game after the other. */
  /* cv.qseq counts the actions on the queue (twice each, at the start and at the answer): a list fetched across one is older than the action's
     answer and is dropped (review of 23.11.2026: a removed entry came back until the next poll) */
  const cvQueueLoad = async () => {
    const seq = cv.qseq || 0;
    try { const q = await api("/api/v1/library/convert/queue"); if ((cv.qseq || 0) === seq) cv.queue = q; } catch (e) { /* ohne Liste geht der Rest weiter */ }
  };
  const cvQueueAdd = async (btn) => {
    btn.disabled = true;
    try {
      const orig = await ogPrepare(cv.id);              /* „Original danach“: Sperre melden; bei „Löschen“ fragen (das Löschen kommt später, ohne dass jemand dabei ist) */
      if (!orig) { ogSyncButtons(); return; }
      cv.qseq = (cv.qseq || 0) + 1;
      cv.queue = await api("/api/v1/library/convert/queue", { method: "POST", timeoutMs: 120000,
        body: JSON.stringify({ action: "add", id: cv.id, op: cv.op, target: cv.drive, mode: cv.mode, verify: cv.verify === "quick" ? "quick" : "full", name: cv.name || "",
                               ampr_index: !!(cv.plan && cv.plan.kind === "folder" && !cv.plan.ps4 && cv.ampr && !cvIsFpkg(cv.op) && !cvPackKind()), ...cvPackFields(), ...cvDlcFields(), ...orig }) });
      cv.qseq++;
      toast("In die Warteschlange gestellt.");
      cvOpenQueue();
      cvPoll();
    } catch (e) {
      toast(e.message, "error");
      btn.disabled = false;
    }
  };
  const cvQueueAct = async (b) => {
    b.disabled = true;
    cv.qseq = (cv.qseq || 0) + 1;
    try {
      cv.queue = await api("/api/v1/library/convert/queue", { method: "POST",
        body: JSON.stringify({ action: b.dataset.cq, qid: Number(b.dataset.qid) || 0 }) });
      cv.qseq++;
      cvQueueRender(true);
    } catch (e) {
      toast(e.message, "error");
      b.disabled = false;
    }
  };
  const CV_QSTATE = { waiting: "wartet", running: "läuft", done: "fertig", failed: "gescheitert", cancelled: "abgebrochen" };
  const CV_QICON = { waiting: "…", running: "▶", done: "✓", failed: "✕", cancelled: "–" };
  /* force: draw the list anew; otherwise only when it changed (a click must not fall into a redraw), the running entry's line always. */
  const cvQueueRender = (force) => {
    const body = $("#cp-body");
    const q = cv.queue;
    if (!body || !q || cp.view !== "cvqueue") return;
    const sig = JSON.stringify([q.running, (q.items || []).map((i) => [i.qid, i.state, i.message || "", i.output_bytes || 0])]);
    const live = (i) => {
      const j = cv.job;
      if (i.state !== "running" || !j || j.queue_id !== i.qid) return i.state === "running" ? "wird gestartet …" : "";
      const names = { scanning: "Vermessen", writing: j.pack ? "Packen und schreiben" : cvSqueezes(j.op) ? "Komprimieren" : "Schreiben", verifying: "Prüfen" };
      const pct = j.state === "verifying"
        ? (j.check_total_bytes > 0 ? Math.min(100, Math.floor(j.check_done_bytes * 100 / j.check_total_bytes)) : 0)
        : (j.total_bytes > 0 ? Math.min(100, Math.floor(j.done_bytes * 100 / j.total_bytes)) : 0);
      const mpct = cvMeasurePct(j);
      if (j.dlc && j.dlc.state === "running" && j.dlc.total) return `DLC-Pakete ${Math.min((j.dlc.done || 0) + 1, j.dlc.total)} von ${j.dlc.total}`;
      return j.state === "scanning" ? (mpct >= 0 ? `Vermessen ${mpct} %` : "Vermessen …") : `${names[j.state] || j.state} ${pct} %`;
    };
    if (force || body.__qsig !== sig) {
      body.__qsig = sig;
      const items = q.items || [];
      const finished = items.some((i) => i.state === "done" || i.state === "failed" || i.state === "cancelled");
      txt("#cp-title", `Warteschlange · ${items.length === 1 ? "1 Auftrag" : `${items.length} Aufträge`}`);
      body.innerHTML = `<div class="cv-queue">${items.length ? items.map((i) => `<div class="cv-qrow ${esc(i.state)}">
          <i aria-hidden="true">${CV_QICON[i.state] || "•"}</i>
          <div class="cv-qname"><b>${esc(i.name)}</b>
            <small>${esc(cvOpLabel(i.op))}${i.pack ? ` · ${esc(cvPackName(i.pack))}` : ""}${i.dlc ? ` · ${esc(`${i.dlc} DLC-Paket(e)`)}` : ""} · ${esc(i.target)}</small>
            ${i.state === "running" ? `<small class="cv-qlive" data-qid="${i.qid}">${esc(live(i))}</small>` : ""}
            ${i.state === "done" ? `<small>${i.output_bytes && i.elapsed_s ? `Fertig und geprüft: ${esc(bytes(i.output_bytes))} in ${esc(cvDur(i.elapsed_s * 1000))}.`
              : i.output_bytes ? `Fertig und geprüft: ${esc(bytes(i.output_bytes))}.` : "Fertig und geprüft."}</small>` : ""}
            ${i.message ? `<small class="cv-qmsg">${esc(i.message)}</small>` : ""}</div>
          <span class="cv-qtag ${esc(i.state)}">${esc(CV_QSTATE[i.state] || i.state)}</span>
          ${i.state === "running" ? `<button type="button" class="btn" data-cp="jobview">Ansehen</button>` : ""}
          ${i.state === "failed" || i.state === "cancelled" ? `<button type="button" class="btn" data-cq="retry" data-qid="${i.qid}">Erneut versuchen</button>` : ""}
          ${i.state !== "running" ? `<button type="button" class="btn" data-cq="remove" data-qid="${i.qid}">Entfernen</button>` : ""}
        </div>`).join("") : `<p class="muted">Die Warteschlange ist leer. Im Fenster „Konvertieren“ eines Spiels stellst du es mit „Zur Warteschlange“ hinein.</p>`}</div>
        <p class="muted cv-qhint">${q.running ? "Die Warteschlange läuft: Sobald ein Auftrag fertig ist, beginnt der nächste. Ein Fehler hält sie nicht an."
          : q.open > 0 ? "Die Warteschlange ist angehalten. Der laufende Auftrag endet wie gewohnt, danach beginnt keiner mehr." : ""}</p>
        <div class="cp-actions">
          ${finished ? `<button type="button" class="btn" data-cq="clear">Fertige entfernen</button>` : ""}
          ${q.running ? `<button type="button" class="btn" data-cq="stop">Warteschlange stoppen</button>`
            : q.open > 0 ? `<button type="button" class="btn primary" data-cq="start">Warteschlange starten</button>` : ""}
          <button type="button" class="btn${q.running || q.open > 0 ? "" : " primary"}" data-cp="close">Schließen</button>
        </div>`;
    } else {
      $$(".cv-qlive").forEach((el) => {
        const it = (q.items || []).find((x) => String(x.qid) === el.dataset.qid);
        if (it) el.textContent = live(it);
      });
    }
  };
  const cvQueuePoll = async () => {
    clearTimeout(cv.qtimer);
    if (cp.view !== "cvqueue") return;
    await cvQueueLoad();
    try { cv.job = await api("/api/v1/library/convert"); jobBanner(); } catch (e) { /* weiter */ }
    cvQueueRender(false);
    if (cp.view === "cvqueue") cv.qtimer = setTimeout(cvQueuePoll, 2000);
  };
  const cvOpenQueue = () => {
    cpShell();
    cp.view = "cvqueue";
    dlg.seq++;
    const body = $("#cp-body");
    body.__qsig = null;
    body.innerHTML = `<p class="muted">Die Warteschlange wird geladen …</p>`;
    cvQueuePoll();
  };

  const cvPoll = async () => {
    clearTimeout(cv.timer);
    const my = cv.gen = (cv.gen || 0) + 1;
    try {
      const j = await api("/api/v1/library/convert");
      if (my !== cv.gen) return;
      cv.job = j;
    } catch (e) {
      if (my !== cv.gen) return;
      if (cv.job && cv.job.active) cv.timer = setTimeout(cvPoll, 3000);
      return;
    }
    jobBanner();
    if (cp.view === "cvjob") cvRenderJob();
    if (cv.job.active) { cv.timer = setTimeout(cvPoll, 1000); return; }
    /* Zwischen zwei Einträgen der Warteschlange läuft einen Augenblick nichts: weiterfragen, solange sie läuft und etwas offen ist. Vorher
       endete die Abfrage dort, und das Band verschwand, während die Konsole weiter konvertierte (Prüfung 04.12.2026). */
    if (!cv.queue || (cv.queue.running && cvQueueOpen() > 0)) await cvQueueLoad();
    if (my === cv.gen && cv.queue && cv.queue.running && cvQueueOpen() > 0) cv.timer = setTimeout(cvPoll, 2000);
  };

  const cvOpen = async (id) => {
    cpShell();
    const seq = ++dlg.seq;
    /* The running conversion of this very game shows its job; for another game the plan opens (it can wait in the queue). */
    if (cv.job && cv.job.active && cv.job.title_id === id) { cvRenderJob(); return; }
    const g = gm.list.find((x) => x.title_id === id);
    /* Ein komprimiertes Abbild lässt sich nur entpacken: gleich dorthin. */
    if (g && !g.can_convert && g.can_unpack) { mvOpen(id, "unpack", true); return; }
    cv.id = id; cv.plan = null; cv.op = ""; cv.drive = ""; cv.mode = ""; cv.verify = "full"; cv.name = ""; cv.check = null; cv.pack = ""; cv.dlc = new Set(); cp.view = "cvloading";
    ogLoad(id);                                     /* „Original danach“: der Plan der Konsole, einmal je Spiel */
    { const g0 = gm.list.find((x) => x.title_id === id); cv.ampr = !!(g0 && g0.mods && g0.mods.ampr_emu); }
    txt("#cp-title", `„${g ? g.name : id}“ konvertieren`);
    $("#cp-body").innerHTML = `<p class="muted">Das Spiel wird vermessen …</p>`;
    try {
      const plan = await api(`/api/v1/library/convert/plan?id=${encodeURIComponent(id)}`,
                             { timeoutMs: 120000 });
      if (seq !== dlg.seq || !$("#cp-overlay")) return;
      await cvQueueLoad();
      if (seq !== dlg.seq || !$("#cp-overlay")) return;
      cv.plan = plan;
      cv.op = plan.ops.find((op) => CV_OPS[op] && !cvOpWhy(plan, op)) || "";
      if (cvIsFpkg(cv.op) && planHasKraken(plan) && (!planIsPs4(plan) || cvIsPs4Pkg(cv.op))) cv.mode = "kraken";   /* FPKG oder PS4-PKG als erstes Format: B von Anfang an */
      const first = plan.targets.find((d) => !d.source_here && d.enough_space && !d.fat32_too_big)
                 || plan.targets.find((d) => d.enough_space && !d.fat32_too_big);
      cv.drive = first ? first.mount : "";
      cvRenderPlan();
    } catch (e) {
      if (seq !== dlg.seq || !$("#cp-overlay")) return;
      $("#cp-body").innerHTML = `<p class="cp-err">${esc(e.message)}</p>
        <div class="cp-actions"><button type="button" class="btn primary" data-cp="close">Schließen</button></div>`;
    }
  };

  const cvStart = async (btn) => {
    /* The stream-risk warning stands in the dialog beside ffpfsc; no second question (nothing needs a second confirmation).
       The one exception is deleting the original ("Original danach": Löschen fragt zuerst und nennt den Namen). */
    btn.disabled = true;
    try {
      const orig = await ogPrepare(cv.id);
      if (!orig) { ogSyncButtons(); return; }
      const base = orig.orig_after ? await ogBaseline("convert", cv.id) : undefined;
      cv.job = await api("/api/v1/library/convert", { method: "POST",
        body: JSON.stringify({ id: cv.id, op: cv.op, target: cv.drive, mode: cv.mode, verify: cv.verify === "quick" ? "quick" : "full", name: cv.name || "",
                               ampr_index: !!(cv.plan && cv.plan.kind === "folder" && !cv.plan.ps4 && cv.ampr && !cvIsFpkg(cv.op) && !cvPackKind()), ...cvPackFields(), ...cvDlcFields(), ...orig }) });
      ogWatchSet("convert", cv.id, orig, base);
      cvRenderJob();
      jobBanner();
      cv.timer = setTimeout(cvPoll, 1000);
    } catch (e) {
      toast(e.message, "error");
      btn.disabled = false;
    }
  };

  const cvCancel = async (btn) => {
    btn.disabled = true;
    try {
      /* only the job that is shown: if it has ended and the next one of the queue has begun, that one is not cancelled (the server says so) */
      await api("/api/v1/library/convert/cancel", { method: "POST", body: JSON.stringify({ queue_id: (cv.job && cv.job.queue_id) || 0 }) });
      toast("Das Konvertieren wird abgebrochen.");
    } catch (e) {
      toast(e.message, "error");
      btn.disabled = false;                 /* the cancel did not go through: the button must work again */
    }
    cvPoll();
  };

  const gmSorted = (list) => {
    const cmp = {
      name:      (a, b) => String(a.name || "").localeCompare(String(b.name || ""), "de"),
      last:      (a, b) => (b.last_played || "").localeCompare(a.last_played || ""),
      played:    (a, b) => (b.played_s || 0) - (a.played_s || 0),
      size:      (a, b) => (b.size_bytes || 0) - (a.size_bytes || 0),
      installed: (a, b) => (b.installed || "").localeCompare(a.installed || "")
    }[gm.sort];
    return cmp ? list.slice().sort(cmp) : list.slice();   /* "recent": Konsole */
  };

  /* Titelbilder in der Ansicht „kompakt“ (10.11.2026): Die Bilder der Konsole sind 512 × 512 Pixel, in der kompakten Karte stehen sie in 78 Pixel
     (156 Bildpunkte auf dem Fernseher). Der Browser der PS5 verkleinert so stark nur grob (er greift einzelne Punkte heraus): Das Bild wird
     körnig und verschwommen. Hier wird deshalb in Halbierungen verkleinert (jede Stufe mittelt je vier Punkte) und das Ergebnis in genau der
     Größe angezeigt, in der es steht. Das Original bleibt in data-full; die große Ansicht und jedes andere Fenster zeigen weiter das Original. */
  const gmCompact = () => document.documentElement.getAttribute("data-gmview") === "compact";   // die Ansicht „kompakt“ ist an
  const gmThumbCache = new Map();        // Adresse des Bildes + "@" + Bildpunkte -> Adresse des verkleinerten Bildes
  const gmHalve = (img, target) => {
    try {
      let src = img, sw = img.naturalWidth, sh = img.naturalHeight;
      const smooth = (g) => { g.imageSmoothingEnabled = true; if ("imageSmoothingQuality" in g) g.imageSmoothingQuality = "high"; };
      while (sw / 2 >= target) {                            // nie unter die Zielgröße halbieren (sonst müsste man wieder vergrößern)
        const c = document.createElement("canvas");
        c.width = Math.max(1, Math.round(sw / 2)); c.height = Math.max(1, Math.round(sh / 2));
        const g = c.getContext("2d"); smooth(g);
        g.drawImage(src, 0, 0, c.width, c.height);
        src = c; sw = c.width; sh = c.height;
      }
      const out = document.createElement("canvas");
      out.width = target; out.height = Math.max(1, Math.round(target * sh / sw));
      const g = out.getContext("2d"); smooth(g);
      g.drawImage(src, 0, 0, out.width, out.height);
      return out;
    } catch (e) { return null; }
  };
  /* Große Ansicht auf der PS5 (11.11.2026): Das Titelbild bekommt die runden oberen Ecken selbst (einmal je Bild, in der Größe, in der es steht, und
     mit durchsichtigen Ecken), damit die Karte es nicht an ihrer runden Kante beschneiden muss (style.css, „Vorbild ShadowMountPlus“). Nur quadratische
     Bilder; alle anderen und Bilder, die es noch nicht gibt, behalten das Beschneiden per CSS. r = die Rundung in CSS-Pixeln, w = die Breite des Bildes. */
  const GM_COVER_RADIUS = 13;
  const gmRoundTop = (img, target, r, all) => {                                 // all: auch die unteren Ecken (kompakte Karte)
    try {
      const base = target < img.naturalWidth ? gmHalve(img, target) : img;      // erst in Halbierungen verkleinern (wie in der kompakten Ansicht)
      if (!base) return null;
      const c = document.createElement("canvas");
      c.width = target; c.height = target;
      const g = c.getContext("2d");
      g.imageSmoothingEnabled = true; if ("imageSmoothingQuality" in g) g.imageSmoothingQuality = "high";
      g.beginPath(); g.moveTo(0, r); g.arcTo(0, 0, r, 0, r); g.lineTo(target - r, 0); g.arcTo(target, 0, target, r, r);
      if (all) { g.lineTo(target, target - r); g.arcTo(target, target, target - r, target, r); g.lineTo(r, target); g.arcTo(0, target, 0, target - r, r); }
      else { g.lineTo(target, target); g.lineTo(0, target); }
      g.closePath(); g.clip();
      g.drawImage(base, 0, 0, target, target);
      return c;
    } catch (e) { return null; }
  };
  /* Die Umwandlung der Titelbilder (Canvas, PNG) kostet je Bild einige Millisekunden Hauptlinie: Alle 25 auf einmal gaben einen Ruck. Darum eine Schlange:
     ein Bild je 50 ms, und nur, wenn seit 400 ms nicht gescrollt wurde (sonst nach 250 ms noch einmal nachsehen). */
  const gmConvQueue = [];
  let gmConvTimer = 0;
  const gmConvPump = () => {
    if (gmConvTimer || !gmConvQueue.length) return;
    const scrolling = Date.now() - gmLastScroll < 400;
    gmConvTimer = setTimeout(() => {
      gmConvTimer = 0;
      if (Date.now() - gmLastScroll >= 400) { const job = gmConvQueue.shift(); try { job(); } catch (e) { /* egal */ } }
      gmConvPump();
    }, scrolling ? 250 : 50);
  };
  /* "compact": verkleinert (kompakte Ansicht); "round": große Ansicht auf der PS5, oben gerundet; "": nichts (andere Browser, Original) */
  const gmMode = () => (gmCompact() ? "compact" : document.documentElement.classList.contains("ps5") ? "round" : "");
  const gmSharpen = () => {
    const mode = gmMode();
    document.querySelectorAll("#gm-grid .gm-cover img").forEach((img) => {
      if (img.dataset.full && img.dataset.mode !== mode) {      // zurück zum Original (andere Ansicht oder nichts mehr zu tun)
        img.src = img.dataset.full; delete img.dataset.full; delete img.dataset.mode;
        if (img.parentNode) img.parentNode.classList.remove("pre");
      }
      if (!mode || img.dataset.full) return;                    // nichts zu tun oder schon verarbeitet
      const full = img.getAttribute("src");
      const go = () => { gmConvQueue.push(work); gmConvPump(); };      // nicht sofort: nacheinander und nur in einer Scroll-Pause (gmConvPump)
      const work = () => {
        if (!img.isConnected || img.dataset.full || gmMode() !== mode) return;
        const w = img.getBoundingClientRect().width;
        const dpr = Math.max(1, window.devicePixelRatio || 1);
        if (!w || !img.naturalWidth) return;
        const ps5 = document.documentElement.classList.contains("ps5");
        const square = Math.abs(img.naturalHeight / img.naturalWidth - 1) <= 0.02;
        let target, key, make, rounded = false;
        if (mode === "compact" && !ps5) {                       // andere Browser: nur verkleinern
          target = Math.min(256, Math.round(w * dpr));
          if (img.naturalWidth <= target * 1.3) return;         // da ist nichts zu gewinnen
          key = full + "@" + target;
          make = () => gmHalve(img, target);
        } else if (mode === "compact") {                        // PS5, kompakt: verkleinert und rundum vorgerundet (Rundung 10 px wie das Kästchen)
          if (!square) return;
          target = Math.min(256, img.naturalWidth, Math.round(w * dpr));
          key = full + "@c" + target;
          make = () => gmRoundTop(img, target, 10 * target / w, true);
          rounded = true;
        } else {                                                // PS5, groß: in der angezeigten Größe, oben gerundet
          if (!square) return;                                  // nicht quadratisch: bleibt beim Beschneiden per CSS
          target = Math.min(img.naturalWidth, Math.round(w * dpr));
          key = full + "@r" + target;
          make = () => gmRoundTop(img, target, GM_COVER_RADIUS * target / w);
          rounded = true;
        }
        const apply = (url) => {
          if (img.isConnected && !img.dataset.full && gmMode() === mode) {
            img.dataset.full = full; img.dataset.mode = mode; img.src = url;
            if (rounded && img.parentNode) img.parentNode.classList.add("pre");
          }
        };
        if (gmThumbCache.has(key)) { apply(gmThumbCache.get(key)); return; }
        const out = make();
        if (!out || !out.toBlob) return;
        out.toBlob((b) => { if (!b) return; const url = URL.createObjectURL(b); gmThumbCache.set(key, url);
          if (gmThumbCache.size > 80) {                       // die ältesten freigeben, aber nie ein Bild, das noch angezeigt wird
            const shown = new Set([...document.querySelectorAll("#gm-grid .gm-cover img")].map((i) => i.src));
            for (const [k, u] of gmThumbCache) {
              if (gmThumbCache.size <= 80) break;
              if (shown.has(u)) continue;
              try { URL.revokeObjectURL(u); } catch (e) { /* egal */ }
              gmThumbCache.delete(k);
            }
          } apply(url); }, "image/png");
      };
      if (img.complete && img.naturalWidth) go(); else img.addEventListener("load", go, { once: true });
    });
  };

  /* Puffer für die Titelbilder (nur PS5, 10.11.2026): Die Bilder sind „lazy“ und werden erst entpackt, wenn man sie ins Bild scrollt;
     das Entpacken (512 × 512 Pixel) läuft im Browser der PS5 auf der Hauptlinie und bremst das Scrollen. Hier werden sie stattdessen im
     Leerlauf nacheinander geladen und entpackt (oben zuerst, nie während des Scrollens), sodass sie beim Scrollen schon bereit sind. */
  let gmLastScroll = 0, gmBufferToken = 0;
  addEventListener("scroll", () => { gmLastScroll = Date.now(); }, { passive: true, capture: true });
  const gmBuffer = async () => {
    if (!document.documentElement.classList.contains("ps5")) return;
    const token = ++gmBufferToken;
    const imgs = [...document.querySelectorAll("#gm-grid .gm-cover img")];
    await new Promise((r) => setTimeout(r, 1200));         // erst zeichnet die Seite fertig
    for (const img of imgs) {
      if (token !== gmBufferToken) return;                 // die Liste wurde neu gezeichnet
      if (!img.isConnected || img.complete || img.classList.contains("broken")) continue;   // fertig oder kaputt: nichts zu laden
      while (Date.now() - gmLastScroll < 400) {            // nicht beim Scrollen
        await new Promise((r) => setTimeout(r, 200));
        if (token !== gmBufferToken) return;
      }
      try { img.loading = "eager"; if (img.decode) await img.decode(); } catch (e) { /* kaputtes Bild: das Fehlerbild kommt anderswo */ }
      await new Promise((r) => setTimeout(r, 80));
    }
  };

  /* Ein Spiel, das die App selbst über ShadowMountPlus eingehängt hat (Knopf „Einhängen“) und das nicht läuft, hält dort den
     einen Platz für die Laufzeit-Einhängung besetzt: Jeder andere Start (Spiel oder Kachel) scheitert mit „Device busy“. An der
     Konsole nachgestellt am 14.11.2026. Die App gibt es von selbst frei (smphold.c: bei einem gescheiterten Start sofort, vor einem
     Start aus der App, sonst nach 30 Sekunden); der Streifen sagt es, damit niemand denkt, etwas sei kaputt. Er erscheint nur für
     `app_mounted`: Das Feld `mounted` allein zeigt auch ShadowMountPlus' eigene Einrichtung und Krakens Registrierung, die nichts
     blockieren (Konsolentest 14.11.2026). */
  /* Solange der Streifen steht, lädt die Seite die Liste alle 5 Sekunden still nach (sonst erst im Minutentakt): Die App gibt das
     Spiel nach 30 Sekunden oder früher frei, und der Streifen soll nicht noch eine halbe Minute danach behaupten, es sei blockiert. */
  let gmHoldTimer = 0, gmHoldTick = 0;
  const gmHoldWatch = (on) => {
    if (on && !gmHoldTimer) gmHoldTimer = setInterval(() => {
      if (document.hidden || state.page !== "games" || pt.tab !== "lib") return;
      /* ein Spiel läuft oder ein Auftrag der App arbeitet: auch der Wächter wartet, einmal pro Minute genügt */
      if ((gm.live || gm.list.some((x) => x.hold_paused)) && ++gmHoldTick % 12) return;
      loadGames(true);
    }, 5000);
    else if (!on && gmHoldTimer) { clearInterval(gmHoldTimer); gmHoldTimer = 0; }
  };
  /* Spielordner, die ShadowMountPlus noch nicht angemeldet hat (11.12.2026): Das Anmelden dauert nach dem Kopieren gut 10 Sekunden, und bisher
     stand währenddessen nichts da. Nur Name und Titel-ID; Knöpfe gibt es erst, wenn das Spiel in der Liste steht. */
  const PENDING_STUCK_S = 120;
  const gmPendingRender = () => {
    const box = $("#gm-pending");
    if (!box) return;
    const list = gm.loaded ? (gm.pending || []).filter((p) => !gm.list.some((g) => g.title_id === p.title_id)) : [];
    if (!list.length) { box.hidden = true; box.textContent = ""; return; }
    let anyStuck = false;
    box.textContent = "";
    for (const p of list) {
      const line = document.createElement("div");
      line.className = "gm-pending-line";
      /* Nach zwei Minuten ohne Anmeldung (12.12.2026) sagt der Hinweis das, statt weiter „wird angemeldet …“ zu zeigen. age_s ist das Alter
         beim Laden der Liste; die Liste kommt jetzt nur noch bei einer Änderung, daher zählt die Seite selbst weiter. */
      const age = (Number(p.age_s) || 0) + (Date.now() - (gm.pendingAt || Date.now())) / 1000;
      const stuck = age >= PENDING_STUCK_S;
      if (stuck) anyStuck = true;
      line.textContent = stuck
        ? `„${p.name}“ (${p.title_id}) ist nach ${Math.floor(age / 60)} Minuten noch nicht angemeldet.`
        : `„${p.name}“ (${p.title_id}) wird von ShadowMountPlus angemeldet …`;
      box.append(line);
    }
    const sub = document.createElement("div");
    sub.className = "gm-pending-sub";
    sub.textContent = anyStuck
      ? "Läuft das Kopieren noch? Sonst nimmt ShadowMountPlus den Ordner nicht an, etwa weil Dateien fehlen. Der Hinweis verschwindet nach 10 Minuten."
      : "Das Spiel erscheint hier, sobald es angemeldet ist.";
    box.append(sub);
    box.hidden = false;
  };
  const gmHoldRender = () => {
    const box = $("#gm-hold");
    if (!box) return;
    const g = gm.loaded ? gm.list.find((x) => x.smp && x.app_mounted && x.can_remount && x.title_id !== gm.live) : null;
    if (!g) { box.hidden = true; box.textContent = ""; gmHoldWatch(false); return; }
    const key = g.title_id, paused = g.hold_paused ? "1" : "";
    if (!box.hidden && box.dataset.id === key && (box.dataset.paused || "") === paused) return;
    box.dataset.id = key;
    box.dataset.paused = paused;
    box.textContent = "";
    const text = document.createElement("span");
    text.className = "gm-hold-text";
    text.textContent = paused ? `„${g.name}“ ist eingehängt, aber nicht gestartet. Die Wartezeit von 30 Sekunden steht, solange ein Spiel läuft oder ein Auftrag der App arbeitet.` : `„${g.name}“ ist eingehängt, aber nicht gestartet. Die App hängt es nach 30 Sekunden selbst wieder aus. Scheitert ein anderer Start (ShadowMountPlus meldet „Device busy“), gibt sie es sofort frei: dann einfach noch einmal starten.`;
    const b = document.createElement("button");
    b.type = "button"; b.className = "btn"; b.dataset.remount = "unmount"; b.dataset.id = key;
    b.textContent = "Aushängen";
    box.append(text, b);
    box.hidden = false;
    gmHoldWatch(true);
  };
  { const box = $("#gm-hold");
    if (box) box.addEventListener("click", (e) => {
      const rm = e.target.closest("button[data-remount]");
      if (rm && !rm.disabled) gmRemount(rm.dataset.id, rm.dataset.remount, rm);
    }); }

  /* Titel, die Kraken Mount und ShadowMountPlus (oder noch die alte PS4Mount-Anmeldung) zugleich wollen (src/mounters.c, 14.11.2026): Beide schreiben
     /user/app/<ID> und hängen /system_ex/app/<ID> ein, ShadowMountPlus schreibt zudem die param.json um. Die App verschiebt
     nichts selbst; sie nennt den Titel, die Person nimmt ihn aus einem der beiden heraus. Eine Zeile je Titel, höchstens fünf. */
  /* 13.12.2026: other.by "ps4mount" ist ein Titel, den Kraken Mount listet und den noch die alte PS4Mount-Anmeldung hält („PS4Mount (alt)“).
     Dafür gilt nicht der Satz über ShadowMountPlus: Solche Spiele übergibt die Karte „Alte PS4Mount-Spiele“ an Kraken Mount. */
  const dupFill = (box, list) => {
    if (!box) return;
    const all = Array.isArray(list) ? list.filter(Boolean) : [];
    if (!all.length) { box.hidden = true; box.textContent = ""; box.dataset.key = ""; return; }
    const old = all.filter((c) => c.other && c.other.by === "ps4mount");
    const smp = all.length > old.length;
    const names = old.slice(0, 5).map((c) => c.name || c.title_id).join(", ") + (old.length > 5 ? " …" : "");
    const key = `${smp ? 1 : 0}|${names}`;
    if (!box.hidden && box.dataset.key === key) return;
    box.dataset.key = key;
    box.textContent = "";
    if (smp) {
      const p = document.createElement("p");
      p.textContent = "Achtung! Lege Spiele für Kraken Mount nur in den Ordner Kraken-Games (auf dem internen Speicher /data/Kraken-Games, auf einem USB- oder M.2-Laufwerk der Ordner Kraken-Games im Hauptordner), dort sucht ShadowMountPlus nicht!";
      box.append(p);
    }
    if (old.length) {
      const p = document.createElement("p");
      p.textContent = `Noch von PS4Mount (alt) angemeldet und auch bei Kraken Mount: ${names}. Übergib sie oben unter „Alte PS4Mount-Spiele“ an Kraken Mount.`;
      box.append(p);
    }
    box.hidden = false;
  };

  const renderGames = () => {
    const grid = $("#gm-grid");
    if (!grid) return;
    gm.running = gmRunningId();
    gm.live = gmLiveId();
    /* Die Liste des Reiters Disc ist ein Ausschnitt dieser Liste und hängt am laufenden Spiel („Dumpen starten“ nur, solange keines läuft).
       Sie wurde bisher nur neu gezeichnet, wenn der Stand des Dumpens kam, und der kommt ohne laufenden Dump nicht mehr: Startete oder
       endete ein Spiel, oder kam die Bibliothek neu, blieb dort der alte Stand stehen (gefunden beim Test an der Slim, 05.12.2026). */
    if (gm.discRender) gm.discRender();
    gmHoldRender();
    gmPendingRender();

    if (!gm.loaded) {
      txt("#gm-sub", "wird gelesen …");
      grid.innerHTML = "";
      return;
    }
    if (gm.error && !gm.list.length) {
      txt("#gm-sub", "nicht verfügbar");
      grid.innerHTML = `<p class="muted">Die Spieleliste ließ sich nicht lesen: ${esc(gm.error)}</p>`;
      return;
    }

    const q = gm.q.trim().toLowerCase();
    const shown = gmSorted(gm.list).filter((x) =>
      (!gm.plat || (gm.plat === "mods" ? gmHasMods(x) : x.platform === gm.plat)) &&
      (!q || `${x.name} ${x.title_id} ${x.content_id || ""}`.toLowerCase().includes(q)));

    const n5 = gm.list.filter((x) => x.platform === "PS5").length;
    const n4 = gm.list.filter((x) => x.platform === "PS4").length;
    const nm = gm.list.filter(gmHasMods).length;
    let sub = `${gm.list.length} Spiele · ${n5} PS5, ${n4} PS4`;
    if (nm) sub += ` · ${nm} mit Backport, AMPR oder PlayGo`;
    if (shown.length !== gm.list.length) sub += ` · ${shown.length} angezeigt`;
    if (gm.meta && gm.meta.from_home_screen === false)
      sub += " · ohne Benutzerdaten (Kacheltabelle nicht gefunden)";
    /* The console's database names more titles than the app keeps. */
    if (gm.meta && gm.meta.truncated)
      sub += " · Liste unvollständig, die Datenbank enthält mehr Einträge";
    txt("#gm-sub", sub);

    grid.innerHTML = shown.length
      ? shown.map((x) => gmCard(x, x.title_id === gm.running, x.title_id === gm.live)).join("")
      : `<p class="muted">Keine Treffer.</p>`;
    /* Kein Cover: das Bild verschwindet, die Initialen dahinter bleiben. */
    $$("#gm-grid img").forEach((img) =>
      img.addEventListener("error", () => img.classList.add("broken"), { once: true }));
    gmSharpen();
    gmBuffer();
  };
  /* die Auswahl „Darstellung“ wechselt die Bilder mit (theme-boot.js setzt das Attribut erst danach, deshalb der Aufschub) */
  { const sel = $("#gm-view"); if (sel) sel.addEventListener("change", () => setTimeout(() => { gmSharpen(); }, 0)); }

  /* (Covers & Metadaten werden immer gespeichert, 11.11.2026: der Schalter und die Anzeige des Ordners sind von der Seite entfernt;
     der Zwischenspeicher selbst arbeitet in der App, libcache.c.) */

  /* `quiet` ist der Minutentakt. Die Liste ändert sich selten; ohne Änderung wird das Raster nicht neu gebaut. Das kostete jede
     Minute alle Karten samt Bildern (am PS5-Browser ein Ruckeln beim Scrollen) und nahm einem halb bestätigten Knopf auf einer
     Karte die Bestätigung. Wer die Liste selbst neu lädt oder etwas ändert, bekommt sie immer neu gezeichnet. */
  const loadGames = async (quiet) => {
    let sig = "";
    const seq = gm.loadSeq = (gm.loadSeq || 0) + 1;       /* eine ältere, langsamere Antwort überschreibt keine neuere */
    try {
      const d = await api("/api/v1/library");
      if (seq !== gm.loadSeq) return;
      gm.list  = Array.isArray(d.games) ? d.games : [];
      gm.meta  = d;
      gm.pending = Array.isArray(d.pending) ? d.pending : [];
      gm.pendingAt = Date.now();
      gm.error = "";
      /* Solange ShadowMountPlus ein neues Spiel anmeldet, fragt die Seite die Änderungsmarke alle 2 s statt alle 5 s (unten); die ganze
         Liste kommt nur, wenn sie sich ändert (12.12.2026; vorher alle 3 s die ganze Liste). age_s zählt nur hoch und gehört nicht in
         die Signatur, sonst würde das Raster bei jedem Laden neu gebaut. */
      sig = JSON.stringify(Object.assign({}, d, { pending: gm.pending.map((p) => [p.title_id, p.name, p.path]) }));
    } catch (e) {
      if (seq !== gm.loadSeq) return;
      gm.error = e.message || "nicht verfügbar";
    }
    /* Im Minutentakt ändert ein Fehlschlag bei vorhandener Liste nichts: die alte bleibt stehen, ohne Neubau, und die
       Signatur bleibt erhalten (sonst folgte nach der Erholung noch ein Neubau; Durchsicht 19.10.2026). */
    if (quiet && !sig && gm.loaded && gm.list.length) return;
    const same = !!quiet && gm.loaded && sig !== "" && sig === gm.sig;
    gm.sig = sig;
    gm.loaded = true;
    if (!same) renderGames();
  };

  /* Infos-Fenster: eines für alle Karten, fest über der Seite. Es sitzt über dem
     Knopf (oder darunter, wenn oben kein Platz ist) und folgt ihm beim Scrollen;
     schließt mit ✕, Esc, Klick daneben oder demselben Knopf. */
  let gmPop = null, gmPopBtn = null;
  const gmPopPlace = (fresh) => {
    if (!gmPop || !gmPopBtn) return;
    const r = gmPopBtn.getBoundingClientRect();
    if (!gmPopBtn.isConnected || (fresh !== true && (r.bottom < 0 || r.top > window.innerHeight))) { gmPopClose(); return; }
    const w = gmPop.offsetWidth, h = gmPop.offsetHeight;
    gmPop.style.left = Math.max(12, Math.min(r.left - 6, window.innerWidth - w - 12)) + "px";
    const up = r.top - h - 14;
    gmPop.classList.toggle("below", up < 8);
    gmPop.style.top = (up >= 8 ? up : Math.min(r.bottom + 14, Math.max(8, window.innerHeight - h - 8))) + "px";
  };
  const gmPopClose = () => {
    if (gmPop) { gmPop.remove(); gmPop = null; }
    if (gmPopBtn) gmPopBtn.setAttribute("aria-expanded", "false");
    gmPopBtn = null; gm.pop = "";
  };
  const gmPopOpen = (btn) => {
    gmPopClose();
    const card = btn.closest(".gm-card"), dl = card && card.querySelector(".gm-meta");
    if (!dl) return;
    const pop = document.createElement("div");
    pop.className = "gm-pop"; pop.setAttribute("role", "dialog");
    pop.setAttribute("aria-label", "Infos & Metadaten");
    const head = document.createElement("div"); head.className = "gm-pop-head";
    const tt = document.createElement("div");
    const b = document.createElement("b"); b.textContent = "Infos & Metadaten";
    const s = document.createElement("small"); s.textContent = card.querySelector("h3").textContent;
    tt.append(b, s);
    const x = document.createElement("button"); x.type = "button"; x.className = "gm-pop-x";
    x.setAttribute("aria-label", "Schließen"); x.textContent = "×";
    x.addEventListener("click", gmPopClose);
    head.append(tt, x);
    const body = dl.cloneNode(true); body.hidden = false;
    pop.append(head, body);
    document.body.appendChild(pop);
    gm.pop = btn.dataset.info; gmPop = pop; gmPopBtn = btn;
    btn.setAttribute("aria-expanded", "true");
    gmPopPlace(true);
  };
  document.addEventListener("keydown", (e) => { if (e.key === "Escape" && gmPop) gmPopClose(); });

  /* ── Infoleiste der kompakten Spielkarten (10.11.2026) ───────────────────────────────────────────────────────────────
     In der Ansicht „kompakt“ (Auswahl „Darstellung“ auf der Spiele-Seite, gemerkt je Gerät) stehen die Knöpfe einer Karte als
     Symbole. Fährt man mit der Maus darüber oder mit dem Steuerkreuz darauf (Fokus), steht unten, was der Knopf macht; die Taste
     „i“ zeigt es für den Knopf mit Fokus noch einmal. Die Knöpfe sind dieselben wie in der großen Ansicht (gleiche
     Attribute, Sperren und Hinweise); nur ihre Darstellung ist eine andere. In der großen Ansicht geschieht hier nichts. */
  let gmHelp = null, gmHelpTimer = 0;
  const gmHelpShow = (b) => {
    if (!b || !gmCompact()) return;
    if (!gmHelp) {
      gmHelp = document.createElement("div");
      gmHelp.className = "gm-help"; gmHelp.setAttribute("role", "status"); gmHelp.hidden = true;
      document.body.appendChild(gmHelp);
    }
    clearTimeout(gmHelpTimer);
    const lbl = b.querySelector(".gm-lbl");
    const t = document.createElement("b"); t.textContent = lbl ? lbl.textContent.trim() : "";
    const d = document.createElement("span"); d.textContent = b.dataset.hint || "";
    gmHelp.textContent = "";
    gmHelp.append(t, d);
    if (b.disabled && b.title) { const w = document.createElement("small"); w.textContent = b.title; gmHelp.append(w); }
    gmHelp.hidden = false;
  };
  const gmHelpHide = (ms) => { clearTimeout(gmHelpTimer); gmHelpTimer = setTimeout(() => { if (gmHelp) gmHelp.hidden = true; }, ms); };
  const gmHelpBtn = (e) => (e.target && e.target.closest ? e.target.closest(".gm-card .btn[data-hint]") : null);
  const gmFocusBtn = () => { const a = document.activeElement; return a && a.closest ? a.closest(".gm-card .btn[data-hint]") : null; };
  document.addEventListener("mouseover", (e) => { const b = gmHelpBtn(e); if (b) gmHelpShow(b); });
  document.addEventListener("focusin", (e) => { const b = gmHelpBtn(e); if (b) gmHelpShow(b); });
  document.addEventListener("mouseout", (e) => { if (gmHelpBtn(e)) gmHelpHide(900); });
  document.addEventListener("focusout", (e) => { if (gmHelpBtn(e)) gmHelpHide(900); });
  document.addEventListener("keydown", (e) => {
    if ((e.key === "i" || e.key === "I") && !e.ctrlKey && !e.altKey && !e.metaKey) gmHelpShow(gmFocusBtn());
  });
  /* Die Dreieck-Taste des Controllers (Abfrage der Gamepad-Schnittstelle alle 120 ms) gibt es seit dem 11.11.2026 nicht mehr: Der Browser der PS5 belegt
     sie selbst (Seite neu laden), und die Erklärung steht auch ohne sie, sobald ein Symbol den Fokus hat. */
  document.addEventListener("mousedown", (e) => {
    if (gmPop && !gmPop.contains(e.target) && !e.target.closest("button[data-info]")) gmPopClose();
  });
  window.addEventListener("scroll", () => gmPopPlace(), true);
  window.addEventListener("resize", () => gmPopPlace());

  /* Ein Listener für alle Karten — das Raster wird bei jedem Filtern neu gebaut. */
  $("#gm-grid").addEventListener("click", (e) => {
    const info = e.target.closest("button[data-info]");
    if (info) {
      /* Nur diese Karte umschalten, nicht das Raster neu bauen: Die Seite
         bliebe sonst nicht, wo sie war. */
      if (gm.pop === info.dataset.info) gmPopClose(); else gmPopOpen(info);
      return;
    }
    /* Ausgegraute Knöpfe stehen auf jeder Karte; sie tun nichts. */
    const copy = e.target.closest("button[data-copy]");
    if (copy) { if (!copy.disabled) cpOpen(copy.dataset.copy); return; }
    const store = e.target.closest("button[data-store]");
    if (store) { if (!store.disabled) mvOpen(store.dataset.id, store.dataset.store); return; }
    const conv = e.target.closest("button[data-convert]");
    if (conv) { if (!conv.disabled) cvOpen(conv.dataset.convert); return; }
    const gop = e.target.closest("button[data-gopath]");
    if (gop) {
      if (gop.disabled) return;
      const g = gm.list.find((x) => x.title_id === gop.dataset.gopath);
      if (!g || !g.path) return;
      /* Ein Abbild (Datei) liegt in einem Ordner: den zeigt der Dateimanager. */
      const dir = /\.(exfat|ffpkg|ffpfs|ffpfsc|img|iso)$/i.test(g.path) ? g.path.replace(/\/[^/]*$/, "") || "/" : g.path;
      gmPopClose();
      fm.path = dir; fm.sel.clear();
      const tab = document.querySelector('.tab[data-page="files"]');
      if (tab) tab.click();
      return;
    }
    const rm = e.target.closest("button[data-remount]");
    if (rm) { if (!rm.disabled) gmRemount(rm.dataset.id, rm.dataset.remount, rm); return; }
    const apr = e.target.closest("button[data-apr]");
    if (apr) { if (!apr.disabled) aprOpen(apr.dataset.apr); return; }
    const del = e.target.closest("button[data-delete]");
    if (del) { if (!del.disabled) dlOpen("game", del.dataset.delete); return; }
    const closeBtn = e.target.closest("button[data-close]");
    if (closeBtn) {
      if (closeBtn.disabled) return;
      const cg = gm.list.find((x) => x.title_id === closeBtn.dataset.close);
      gmCloseGame(closeBtn.dataset.close, cg ? cg.name : closeBtn.dataset.close, closeBtn);
      return;
    }
    const btn = e.target.closest("button[data-launch]");
    if (btn && !btn.disabled) gmLaunch(btn.dataset.launch, btn);
  });
  /* Dasselbe auf der Kühlungsseite, an der Kachel „Läuft gerade". */
  $("#run-close").addEventListener("click", (e) => {
    const b = e.currentTarget;
    if (b.dataset.id) gmCloseGame(b.dataset.id, b.dataset.name || b.dataset.id, b);
  });
  $("#gm-copy-banner").addEventListener("click", (e) => {
    const kind = e.currentTarget.dataset.kind;
    if (kind === "store") { cpShell(); mvRenderJob(); }
    else if (kind === "convert") { cpShell(); cvRenderJob(); }
    else cpOpen("");
  });
  /* Eine Eingabe pro Zeichen baute das ganze Raster samt Bildern neu (am Fernseher tippt man mit dem Bildschirmtastenfeld):
     jetzt erst nach einer kurzen Pause. */
  let gmSearchTimer = 0;
  $("#gm-search").addEventListener("input", (e) => {
    gm.q = e.target.value;
    clearTimeout(gmSearchTimer);
    gmSearchTimer = setTimeout(renderGames, 160);
  });
  $("#gm-reload").addEventListener("click", async (e) => {
    const b = e.currentTarget;
    b.disabled = true;
    try { await loadGames(); } finally { b.disabled = false; }
    loadDup();
  });

  /* ── Doppelte Abbilder (18.10.2026, nach „Set aside“ von exFAT2AMPR 1.95, V-10) ──
   * Dasselbe Spiel in zwei Abbildern lässt ShadowMountPlus zwischen ihnen hin und her
   * wechseln. Die Konsole sucht die Abbilder (dupimg.c); die Karte erscheint nur, wenn es
   * doppelte oder beiseitegelegte gibt. Gesucht wird beim ersten Öffnen und mit „Neu suchen“,
   * nicht im Takt. Deaktivieren und Aktivieren wirken beim ersten Klick. */
  const dup = { data: null, busy: false, loaded: false };

  const dupSetOpen = (open) => {
    $("#dup-card").classList.toggle("dup-open", open);
    try { sessionStorage.setItem("dup-open", open ? "1" : "0"); } catch {}
  };

  const dupRender = () => {
    const card = $("#dup-card");
    const d = dup.data;
    const groups = (d && d.groups) || [], aside = (d && d.aside) || [];
    const wasHidden = card.hidden;
    card.hidden = !groups.length && !aside.length;
    if (card.hidden) { card.classList.remove("dup-open"); return; }
    /* Beim ersten Sichtbarwerden: gespeicherten Zustand lesen; Standard = zugeklappt */
    if (wasHidden) {
      let open = false;
      try { open = sessionStorage.getItem("dup-open") === "1"; } catch {}
      card.classList.toggle("dup-open", open);
    }
    txt("#dup-sub", groups.length ? `${groups.length} Spiel(e) in mehr als einer Quelle` : "keine doppelten Abbilder");
    const btn = (path, undo, label, disabled, why) =>
      `<button type="button" class="btn ghost" data-dup-path="${esc(path)}" data-dup-undo="${undo ? 1 : 0}"
        ${disabled ? `disabled title="${esc(why)}"` : ""}>${label}</button>`;
    const rows = groups.map((g) => `<div class="dup-group"><b>${esc(g.name || g.title_id)} <span class="muted">${esc(g.title_id)}</span></b>
      ${g.sources.map((s) => `<div class="dup-src"><div><code>${esc(s.path)}</code>
          <span>${s.folder ? `<span class="badge quiet">Ordner</span>` : `<span class="badge quiet">${esc(bytes(s.size))}</span>`}${s.smp_uses ? `<span class="badge ok">nimmt ShadowMountPlus gerade</span>` : ""}${s.mounted ? `<span class="badge warn">eingehängt</span>` : ""}</span></div>
          ${s.folder ? "" : btn(s.path, false, "Deaktivieren", s.mounted, "ShadowMountPlus hat es gerade eingehängt.")}</div>`).join("")}</div>`).join("");
    const back = aside.length ? `<div class="dup-group"><b>Deaktiviert</b>
      ${aside.map((a) => `<div class="dup-src"><div><code>${esc(a.path)}</code>
          <span><span class="badge quiet">${esc(bytes(a.size))}</span>${a.title_id ? `<span class="badge quiet">${esc(a.title_id)}</span>` : ""}</span></div>
          ${btn(a.path, true, "Aktivieren", false, "")}</div>`).join("")}</div>` : "";
    $("#dup-list").innerHTML = rows + back;
  };

  const loadDup = async () => {
    if (dup.busy) return;
    dup.busy = true;
    const b = $("#dup-reload");
    b.disabled = true;
    try { dup.data = await api("/api/v1/library/duplicates"); dup.loaded = true; }
    catch (e) { if (dup.data) toast(e.message, "error"); }
    finally { dup.busy = false; b.disabled = false; }
    dupRender();
  };

  /* Karte auf-/zuklappen (Klick auf Kopfzeile, Leertaste/Enter per Tastatur) */
  const dupHead = $("#dup-head");
  if (dupHead) {
    dupHead.addEventListener("click", (e) => {
      if (e.target.closest("#dup-reload")) return;   /* Knopf „Neu suchen" klappt nicht auf */
      dupSetOpen(!$("#dup-card").classList.contains("dup-open"));
    });
    dupHead.addEventListener("keydown", (e) => {
      if (e.key === "Enter" || e.key === " ") { e.preventDefault(); dupHead.click(); }
    });
  }

  $("#dup-reload").addEventListener("click", loadDup);
  $("#dup-list").addEventListener("click", async (e) => {
    const b = e.target.closest("[data-dup-path]");
    if (!b || b.disabled) return;
    const path = b.dataset.dupPath, undo = b.dataset.dupUndo === "1";
    b.disabled = true;
    try {
      const r = await api("/api/v1/library/duplicates", { method: "POST", body: JSON.stringify({ path, undo }) });
      if (r.message) toast(r.message);
    } catch (err) { toast(err.message, "error"); }
    await loadDup();
  });

  $("#gm-sort").addEventListener("change", (e) => { gm.sort = e.target.value; renderGames(); });
  /* Nur die Auswahl dieser Seite: Die Reiter der Protokollseite und die Voreinstellungen
     des Kernel-Logs tragen dieselbe Klasse, und ein Klick darauf nahm der Spieleliste
     ihren Filter und den anderen Reitern ihre Hervorhebung. */
  $$("#gm-pane-lib .gm-chip").forEach((b) => b.addEventListener("click", () => {
    gm.plat = b.dataset.plat;
    $$("#gm-pane-lib .gm-chip").forEach((x) => x.classList.toggle("active", x === b));
    renderGames();
  }));

  /* ── Spielzeit (03.10.2026) ──────────────────────────────────────────
   * Die Sitzungen, die die App selbst mitschreibt (playtime.c,
   * /api/v1/playtime): wann ein Spiel lief, wie lange es vorn war und wie heiß
   * die Konsole dabei wurde. Die Spielzeit auf den Karten der Bibliothek kommt
   * dagegen von der Konsole und zählt von Anfang an.
   *
   * Gerechnet wird hier, nicht in der Konsole: Ob etwas „heute" war, entscheiden
   * Ortszeit und Konsolenuhr zusammen, und die Zeitzone kennt nur der Browser.
   * Als „jetzt" gilt die Uhr der Konsole — mit ihr sind Sitzungen und Tage in sich
   * stimmig, auch wenn sie falsch geht (dann sagt die Seite es). */
  const pt = { tab: "lib", data: null, error: "", loaded: false, shown: 15,
               rankAll: false, timer: 0 };

  const ptDay     = (ms) => { const d = new Date(ms); return new Date(d.getFullYear(), d.getMonth(), d.getDate()).getTime(); };
  const ptNextDay = (ms) => { const d = new Date(ms); return new Date(d.getFullYear(), d.getMonth(), d.getDate() + 1).getTime(); };
  const ptDaysAgo = (ms, n) => { const d = new Date(ms); return new Date(d.getFullYear(), d.getMonth(), d.getDate() - n).getTime(); };
  const ptClock = (ms) => new Date(ms).toLocaleTimeString(LOCALE, { hour: "2-digit", minute: "2-digit" });
  const ptDate = (ms) => new Date(ms).toLocaleDateString(LOCALE, { weekday: "short", day: "2-digit", month: "2-digit" });
  const ptDateFull = (ms) => new Date(ms).toLocaleDateString(LOCALE, { day: "2-digit", month: "2-digit", year: "numeric" });

  const ptDur = (sec) => {
    sec = Math.round(sec);
    if (!(sec > 0)) return "—";
    if (sec < 60) return `${sec} Sek.`;
    const h = Math.floor(sec / 3600), m = Math.floor((sec % 3600) / 60);
    return h ? `${h} Std. ${String(m).padStart(2, "0")} Min.` : `${m} Min.`;
  };
  /* Die Summenkacheln sind schmal: „18 h 06 min“ statt „18 Std. 06 Min.“. */
  const ptDurTile = (sec) => {
    sec = Math.round(sec);
    if (!(sec > 0)) return "—";
    if (sec < 60) return `${sec} s`;
    const h = Math.floor(sec / 3600), m = Math.floor((sec % 3600) / 60);
    return h ? `${h} h ${String(m).padStart(2, "0")} min` : `${m} min`;
  };
  const ptShort = (sec) => (sec >= 3600 ? `${num(sec / 3600, 1)} h` : `${Math.round(sec / 60)} min`);
  const ptTemp = (v) => (v >= 0 ? `${v} °C` : "—");

  /* Von … bis …, ohne das Datum zu wiederholen, wenn die Sitzung an einem Tag blieb. */
  const ptWhen = (start, end) => {
    const a = start * 1000, b = Math.max(end, start) * 1000;
    return ptDay(a) === ptDay(b)
      ? `${ptDate(a)}, ${ptClock(a)}–${ptClock(b)} Uhr`
      : `${ptDate(a)}, ${ptClock(a)} Uhr – ${ptDate(b)}, ${ptClock(b)} Uhr`;
  };

  /* Der Name der laufenden Sitzung; ist es nur die Titel-ID, gilt der aus den gespeicherten. */
  const ptLiveName = (d) => {
    const l = d.live;
    return l.name && l.name !== l.id ? l.name : (d.titles && d.titles[l.id]) || l.name || l.id;
  };

  const ptCompute = (d) => {
    const now = d.now * 1000;
    const today = ptDay(now);
    const perDay = new Map();
    const addDay = (day, sec) => perDay.set(day, (perDay.get(day) || 0) + sec);

    /* Die Spielzeit einer Sitzung verteilt sich auf die Tage, die sie berührt. */
    const split = (start, end, play) => {
      const s = start * 1000, e = Math.max(end, start) * 1000;
      if (e <= s) { addDay(ptDay(s), play); return; }
      for (let t = s, guard = 0; t < e && guard < 62; guard++) {
        const next = Math.min(ptNextDay(t), e);
        addDay(ptDay(t), play * (next - t) / (e - s));
        t = next;
      }
    };

    const titles = new Map();
    let total = 0, count = 0, first = 0;
    const take = (id, name, start, end, play, hot) => {
      split(start, end, play);
      total += play; count++;
      if (!first || start < first) first = start;
      let t = titles.get(id);
      if (!t) titles.set(id, (t = { id, name, play: 0, n: 0, last: 0, hot: -1 }));
      t.play += play; t.n++;
      if (end > t.last) t.last = end;
      if (hot > t.hot) t.hot = hot;
    };
    d.sessions.forEach((r) =>
      take(r.id, (d.titles && d.titles[r.id]) || r.id, r.start, r.end, r.play,
           Math.max(r.cpu_max, r.soc_max)));
    if (d.live) {
      take(d.live.id, ptLiveName(d), d.live.start, d.now, d.live.play,
           Math.max(d.live.cpu_max, d.live.soc_max));
      titles.get(d.live.id).name = ptLiveName(d);
    }

    const spanOf = (days) => {
      const from = ptDaysAgo(today, days - 1);
      let sec = 0;
      perDay.forEach((v, k) => { if (k >= from) sec += v; });
      /* Eine Sitzung zählt in einem Zeitraum, den sie berührt: Ihre Spielzeit steht ja auch dort.
         Die laufende reicht immer bis jetzt. */
      let n = d.sessions.filter((r) => r.end * 1000 >= from).length;
      if (d.live) n++;
      return { sec, n };
    };

    return {
      now, today, perDay, total, count, first,
      titles: [...titles.values()].sort((a, b) => b.play - a.play),
      spans: [["Heute", spanOf(1)], ["Letzte 7 Tage", spanOf(7)],
              ["Letzte 30 Tage", spanOf(30)], ["Insgesamt", { sec: total, n: count }]]
    };
  };

  const ptSessions = (n) => `${n} ${n === 1 ? "Sitzung" : "Sitzungen"}`;
  /* Seit 28.11.2026 misst die App je Sitzung die Zeit über dem Ziel und die deutlichen Lüftersprünge (mindestens
     10 Prozentpunkte), nur solange die Automatik regelt (auto_s). Ältere Sitzungen haben die Werte nicht. */
  const ptMeasured = (r) => {
    if (!(r.auto_s >= 300) || !(r.jumps >= 0) || !(r.over_s >= 0)) return "";   /* unter 5 Min. sagen sie nichts */
    const over = r.over_s >= 60 ? `${Math.round(r.over_s / 60)} Min. über dem Ziel`
               : r.over_s > 0 ? "kurz über dem Ziel" : "nie über dem Ziel";
    const jumps = r.jumps === 1 ? "1 Lüftersprung" : `${r.jumps} Lüftersprünge`;
    return `<small class="pt-meas">${esc(over)} · ${esc(jumps)}</small>`;
  };

  /* Oben: Hinweise, laufende Sitzung, Summen, Tage — alles, was sich während des
     Spielens bewegt. Wird bei jeder Abfrage neu gebaut, ist klein und lässt die
     Listen darunter in Ruhe. */
  const ptRenderTop = (c) => {
    const d = pt.data;

    const notes = [];
    if (d.enabled === false)
      notes.push("Die Spielerkennung ist ausgeschaltet (System → Zusatzabfragen). "
               + "Ohne sie wird keine Spielzeit mitgeschrieben.");
    const skew = Math.abs(Date.now() / 1000 - d.now);
    if (skew > 600)
      notes.push(`Die Uhr der Konsole geht um ${ptDur(skew)} ${d.now > Date.now() / 1000 ? "vor" : "nach"}. `
               + "Die Tage hier richten sich nach ihr.");
    const note = $("#pt-note");
    note.hidden = !notes.length;
    note.innerHTML = notes.map(esc).join("<br>");

    const live = $("#pt-live");
    if (d.live) {
      const l = d.live;
      const where = l.state === "front" ? "vorn"
                  : l.state === "back" ? "pausiert, der Startbildschirm ist vorn"
                  : "wird beendet …";
      const temps = l.cpu_max >= 0
        ? ` · CPU bis ${l.cpu_max} °C` + (l.soc_max >= 0 ? `, SoC bis ${l.soc_max} °C` : "") : "";
      live.hidden = false;
      live.innerHTML = `<span class="pt-live-dot ${esc(l.state)}"></span>
        <div><b>${esc(ptLiveName(d))}</b>
        <small>${esc(where)} · seit ${esc(ptClock(l.start * 1000))} Uhr · ${esc(ptDur(l.play))} gespielt${esc(temps)}</small></div>`;
    } else {
      live.hidden = true;
      live.innerHTML = "";
    }

    $("#pt-stats").innerHTML = c.spans.map(([label, s]) =>
      `<div class="pt-stat"><span class="ov-label">${esc(label)}</span>
        <strong>${esc(ptDurTile(s.sec))}</strong>
        <small>${s.n ? esc(ptSessions(s.n)) : "keine Sitzung"}</small></div>`).join("");

    txt("#pt-sub", c.count
      ? `${ptSessions(c.count)} seit dem ${ptDateFull(c.first * 1000)}`
        + (d.total >= d.kept ? ` · es bleiben die letzten ${d.kept} gespeichert` : "")
      : "noch keine Sitzung");

    const days = [];
    for (let i = 13; i >= 0; i--) {
      const k = ptDaysAgo(c.today, i);
      days.push({ k, sec: c.perDay.get(k) || 0 });
    }
    const max = Math.max(3600, ...days.map((x) => x.sec));
    $("#pt-bars").innerHTML = days.map((x) => {
      const h = x.sec > 0 ? Math.max(3, Math.round(120 * x.sec / max)) : 0;
      const wd = new Date(x.k).toLocaleDateString(LOCALE, { weekday: "short" });
      const dm = new Date(x.k).toLocaleDateString(LOCALE, { day: "2-digit", month: "2-digit" });
      const dd = new Date(x.k).getDate();
      const tip = `${ptDate(x.k)}: ${x.sec > 0 ? ptDur(x.sec) : "nicht gespielt"}`;
      return `<div class="pt-bar${x.k === c.today ? " today" : ""}" title="${esc(tip)}">
          <span class="pt-bar-val">${x.sec >= 60 ? esc(ptShort(x.sec)) : ""}</span>
          <span class="pt-bar-col" style="height:${h}px"></span><span class="pt-bar-base"></span>
          <span class="pt-bar-lbl">${esc(wd)}<br><span class="pt-d-full">${esc(dm)}</span><span class="pt-d-short">${dd}.</span></span></div>`;
    }).join("");
  };

  const ptCover = (id, name) => {
    const g = gm.list.find((x) => x.title_id === id);
    const ini = String(name).split(/\s+/)
      .map((w) => w.replace(NOT_LETTER_RE, "")).filter(Boolean)      /* wie die Spielkarten: auch kyrillische und japanische Namen */
      .slice(0, 2).map((w) => w[0]).join("").toUpperCase();
    return `<div class="pt-cover"><span>${esc(ini || "?")}</span>${g && g.cover
      ? `<img src="${esc(g.cover)}" alt="" loading="lazy" decoding="async">` : ""}</div>`;
  };

  /* Die Liste und die Rangfolge ändern sich erst, wenn eine Sitzung zu Ende ist. */
  const ptRenderRest = (c) => {
    const d = pt.data;

    const top = c.titles.length ? c.titles[0].play : 0;
    const shown = pt.rankAll ? c.titles : c.titles.slice(0, 8);
    txt("#pt-rank-sub", c.titles.length
      ? `${c.titles.length} ${c.titles.length === 1 ? "Spiel" : "Spiele"}, nach Spielzeit geordnet` : "");
    $("#pt-rank").innerHTML = shown.length ? shown.map((t) => {
      const avg = t.n ? t.play / t.n : 0;
      return `<div class="pt-row">${ptCover(t.id, t.name)}
        <div class="pt-main"><b>${esc(t.name)}</b>
          <small>${esc(ptSessions(t.n))} · im Schnitt ${esc(ptDur(avg))} · zuletzt ${esc(ptDateFull(t.last * 1000))}${
            t.hot >= 0 ? ` · höchste Temperatur ${t.hot} °C` : ""}</small>
          <div class="pt-share"><span style="width:${top ? Math.max(2, Math.round(100 * t.play / top)) : 0}%"></span></div></div>
        <div class="pt-side"><b>${esc(ptDur(t.play))}</b><small>${top ? Math.round(100 * t.play / c.total) : 0} % der Zeit</small></div>
      </div>`;
    }).join("") : `<p class="pt-empty">Noch keine Spielzeit gespeichert. Sobald ein Spiel mindestens
      30 Sekunden vorn war, steht es hier.</p>`;
    const more = $("#pt-rank-more");
    more.hidden = c.titles.length <= 8;
    more.textContent = pt.rankAll ? "Weniger anzeigen" : `Alle ${c.titles.length} anzeigen`;

    const rows = d.sessions.slice(0, pt.shown);
    txt("#pt-list-sub", d.sessions.length ? `die neuesten ${rows.length} von ${d.sessions.length}` : "");
    $("#pt-list").innerHTML = rows.length ? rows.map((r) => {
      const name = (d.titles && d.titles[r.id]) || r.id;
      const badges = (r.flags & 1 ? `<span class="badge hot" title="Die Regelung war im Notfallmodus.">Notfallmodus</span>` : "")
        + (r.flags & 2 ? `<span class="badge warn" title="Die Temperaturwarnung war aktiv.">Warnung</span>` : "")
        + (r.flags & 4 ? `<span class="badge quiet" title="Die App wurde zwischendurch beendet oder die Konsole ausgeschaltet. Das Ende ist der letzte bekannte Zeitpunkt.">Ende geschätzt</span>` : "");
      return `<div class="pt-row">${ptCover(r.id, name)}
        <div class="pt-main"><b>${esc(name)}</b>
          <small>${esc(ptWhen(r.start, r.end))}</small>${badges ? `<div>${badges}</div>` : ""}</div>
        <div class="pt-side"><b>${esc(ptDur(r.play))}</b>
          <small>CPU bis ${esc(ptTemp(r.cpu_max))} · SoC bis ${esc(ptTemp(r.soc_max))}${
            r.fan_avg >= 0 ? ` · Lüfter Ø ${r.fan_avg} %` : ""}</small>${ptMeasured(r)}</div>
      </div>`;
    }).join("") : `<p class="pt-empty">Noch keine Sitzung.</p>`;
    $("#pt-more").hidden = d.sessions.length <= pt.shown;

    /* Kein Cover: Das Bild verschwindet, die Initialen dahinter bleiben. */
    $$("#gm-pane-time .pt-cover img").forEach((img) =>
      img.addEventListener("error", () => img.classList.add("broken"), { once: true }));
  };

  const ptRender = () => {
    if (!pt.loaded) { txt("#pt-sub", "wird gelesen …"); return; }
    if (!pt.data) {
      txt("#pt-sub", "nicht verfügbar");
      $("#pt-stats").innerHTML = `<p class="pt-empty">Die Spielzeit ließ sich nicht lesen: ${esc(pt.error)}</p>`;
      ["#pt-bars", "#pt-rank", "#pt-list"].forEach((s) => { $(s).innerHTML = ""; });
      ["#pt-rank-sub", "#pt-list-sub"].forEach((s) => txt(s, ""));
      $("#pt-live").hidden = true;
      $("#pt-note").hidden = true;
      $("#pt-more").hidden = true;
      $("#pt-rank-more").hidden = true;
      return;
    }
    const c = ptCompute(pt.data);
    ptRenderTop(c);
    ptRenderRest(c);
  };

  const loadPlaytime = async () => {
    try {
      const d = await api("/api/v1/playtime");
      if (!d || !Array.isArray(d.sessions)) throw new Error("unerwartete Antwort der Konsole");
      pt.data = d;
      pt.error = "";
    } catch (e) {
      pt.error = e.message || "nicht verfügbar";
      pt.data = null;
    }
    pt.loaded = true;
    ptRender();
  };

  /* Zwischen den großen Abfragen genügt eine kleine: die laufende Sitzung und die
     Zahl der gespeicherten. Hat sich die geändert, ist eine Sitzung zu Ende und die
     Seite lädt neu. */
  const ptPoll = async () => {
    try {
      const d = await api("/api/v1/playtime?max=1");
      if (!pt.data || !d || d.total !== pt.data.total) { await loadPlaytime(); return; }
      pt.data.live = d.live;
      pt.data.now = d.now;
      pt.data.enabled = d.enabled;
      ptRenderTop(ptCompute(pt.data));
    } catch { /* die nächste Runde versucht es wieder */ }
  };

  /* Läuft nur, solange man es sehen kann: Reiter vorn, Seite vorn, nicht angehalten. */
  const syncPlaytime = () => {
    const run = state.page === "games" && pt.tab === "time" && !document.hidden;
    if (run && !pt.timer) {
      pt.timer = setInterval(ptPoll, 5000);
    } else if (!run && pt.timer) {
      clearInterval(pt.timer);
      pt.timer = 0;
    }
  };

  const ptSelectTab = (which) => {
    if (!$("#gm-pane-" + which)) which = "lib";   /* a tab that is gone (Updates, removed 29.10.2026) */
    pt.tab = which;
    $("#gm-pane-lib").hidden   = which !== "lib";
    $("#gm-pane-time").hidden  = which !== "time";
    $("#gm-pane-saves").hidden = which !== "saves";
    $("#gm-pane-pkg").hidden   = which !== "pkg";
    $("#gm-pane-fpkg").hidden  = which !== "fpkg";
    $("#gm-pane-disc").hidden  = which !== "disc";
    $("#gm-pane-bk").hidden    = which !== "bk";
    $("#gm-pane-hist").hidden  = which !== "hist";
    if (which === "lib") gmSharpen();                    /* war die Liste im Verborgenen neu gezeichnet worden, kommen hier die Vorschaubilder */
    [["lib", "#gm-tab-lib"], ["time", "#gm-tab-time"], ["saves", "#gm-tab-saves"], ["pkg", "#gm-tab-pkg"], ["fpkg", "#gm-tab-fpkg"], ["disc", "#gm-tab-disc"], ["bk", "#gm-tab-bk"], ["hist", "#gm-tab-hist"]].forEach(([k, sel]) => {
      const b = $(sel);
      b.classList.toggle("active", which === k);
      b.setAttribute("aria-selected", which === k ? "true" : "false");
    });
    if (which === "time") loadPlaytime();
    if (which === "saves") loadSaves();
    if (which === "pkg") loadPackages();
    if (which === "fpkg") loadFp();
    if (which === "disc") loadDisc();
    if (which === "disc" && typeof dpOpen === "function") dpOpen();
    if (which === "disc" && typeof dmOpen === "function") dmOpen();
    if (which === "bk") loadBackups();
    if (which === "hist") loadHistory2();
    syncPlaytime();
    svSync();
    pkSync();
    if (typeof fpSync === "function") fpSync();
    if (typeof discSync === "function") discSync();
    if (typeof dpSync === "function") dpSync();
  };
  $("#gm-tab-lib").addEventListener("click", () => ptSelectTab("lib"));
  $("#gm-tab-time").addEventListener("click", () => ptSelectTab("time"));
  $("#gm-tab-saves").addEventListener("click", () => ptSelectTab("saves"));
  $("#gm-tab-pkg").addEventListener("click", () => ptSelectTab("pkg"));
  $("#gm-tab-bk").addEventListener("click", () => ptSelectTab("bk"));
  $("#gm-tab-hist").addEventListener("click", () => ptSelectTab("hist"));


  /* ── USB auswerfen (usbeject.c, 29.10.2026) ──────────────────────────
   * Über ShadowMountPlus (ab 1.7beta10); läuft keins, bittet die App die Konsole selbst, mit denselben Prüfungen
   * (03.12.2026). Nur, wenn kein Auftrag der App läuft und kein Ordner des Laufwerks woanders eingehängt ist (etwa noch von PS4Mount angemeldete Spiele). Die Konsole sagt sonst, was noch läuft; nichts wird doppelt bestätigt. */
  const usbEject = { running: false, timer: 0, fails: 0, busy: false, okAt: 0, tickAt: 0 };
  const usbEjectStop = () => {
    clearInterval(usbEject.timer);
    usbEject.timer = 0;
    usbEject.running = false;
    usbEject.fails = 0;
    usbEject.tickAt = 0;
    if (typeof fm !== "undefined") fm.ejecting = false;
  };
  const usbEjectPoll = async () => {
    /* one question at a time, and an answer that comes after the stop counts no more: the console answers each connection on its own
       thread, and a late "running" brought "do not unplug yet" back over "is ejected" (review of 22.11.2026) */
    /* hidden (phone locked, other tab): nothing is asked, and that time does not count as "no answer": the first poll after
       waking often fails, and it alone ended the watch (review of 23.11.2026) */
    const now = Date.now();
    /* and a gap of more than 5 s between two ticks is a page that slept (iOS freezes it, Chrome slows a hidden one to a tick a minute): that
       time is not counted either */
    if (document.hidden || (usbEject.tickAt && now - usbEject.tickAt > 5000)) usbEject.okAt = now;
    usbEject.tickAt = now;
    if (document.hidden) return;
    if (usbEject.busy) return;
    usbEject.busy = true;
    try {
      const r = await api("/api/v1/storage/eject", { timeoutMs: 4000 });
      if (!usbEject.timer) return;
      usbEject.fails = 0;
      usbEject.okAt = Date.now();
      /* while it runs the message stays up ("… not yet unplug"): the toast alone went after about 5 s, the eject took up to 7 s (21.11.2026) */
      if (r.running) { if (r.message) toast(r.message); return; }
      usbEjectStop();
      state.driveHoldUntil = Date.now() + 60000;   /* as the console: no drive is asked for a minute after an eject (drivetemp.c) */
      if (r.message) toast(r.message, r.state === "done" ? "" : "error");
      if (typeof loadSystem === "function") loadSystem();
      if (typeof fmAfterEject === "function") fmAfterEject(r.state === "done" ? r.mount : "");
    } catch (e) {
      /* die nächste Runde fragt wieder – aber nicht ewig, sonst bliebe jeder Auswerfen-Knopf stumm */
      /* not for ever, or every eject button would stay mute: 40 s without an answer (polls go one at a time now, so a count of failures took minutes) */
      ++usbEject.fails;
      if (usbEject.timer && Date.now() - usbEject.okAt > 40000) { usbEjectStop(); state.driveHoldUntil = Date.now() + 60000; toast("Die Konsole antwortet nicht. Ob das Laufwerk ausgeworfen ist, zeigt die Liste nach dem Neuladen.", "error"); }
    } finally {
      usbEject.busy = false;
    }
  };
  /* Startet das Auswerfen von „mount“; der Knopf (falls einer gedrückt wurde) bleibt gesperrt, bis die Konsole fertig meldet. */
  const usbEjectStart = async (mount, b) => {
    if (usbEject.running) return;
    /* Sofort belegt, nicht erst nach der Antwort (21.11.2026): Die Seiten fragen nach „usbEject.running“, bevor sie das Laufwerk anfassen (der Dateimanager alle
       4 s die Orte), und ein zweiter Klick findet den Knopf besetzt. Die Frist ist länger als die Standardfrist: Die App wartet vor dem Auswerfen, bis Kraken
       Mount mit seiner Suche fertig ist und nichts mehr vom Laufwerk liest, lässt einer eben gesendeten Abfrage der Laufwerkstemperatur ein paar
       Sekunden (03.12.2026), schreibt alles aufs Laufwerk (sync) und fragt dann erst ShadowMountPlus. */
    usbEject.running = true;
    state.driveHoldUntil = Math.max(state.driveHoldUntil, Date.now() + 120000);   /* no ask for the drives until it ends (usbEjectPoll gives the minute after) */
    if (b) b.disabled = true;
    try {
      const r = await api("/api/v1/storage/eject", { method: "POST", body: JSON.stringify({ mount }), timeoutMs: 60000 });
      toast(r.started || r.message || "Wird ausgeworfen …");
      usbEject.okAt = Date.now();
      if (!usbEject.timer) usbEject.timer = setInterval(usbEjectPoll, 1500);
    } catch (err) {
      usbEjectStop();
      /* refused before anything was cut off: the drives may be asked again. No answer (a timeout) may be an eject that runs: the minute as after one */
      state.driveHoldUntil = err && err.status >= 400 && err.status < 500 ? 0 : Date.now() + 60000;
      toast(err.message, "error");
      if (b) b.disabled = false;
      if (typeof loadSystem === "function") loadSystem();
    }
  };
  /* Nach einem Absturz beim Auswerfen bleibt es aus, bis man es wieder erlaubt (usbeject.c, 21.11.2026). */
  const usbEjectRearm = async () => {
    try {
      await api("/api/v1/storage/eject", { method: "POST", body: JSON.stringify({ action: "rearm" }) });
      toast("Auswerfen ist wieder erlaubt.");
    } catch (err) {
      toast(err.message, "error");
    }
    if (typeof loadSystem === "function") loadSystem();
    if (typeof fmLoadPlaces === "function" && fm.loaded) fmLoadPlaces().then(() => fmRender());
  };
  $("#storage-list").addEventListener("click", (e) => {
    const b = e.target.closest("button[data-eject]");
    if (b) usbEjectStart(b.dataset.eject, b);
    if (e.target.closest("button[data-eject-rearm]")) usbEjectRearm();
  });

  /* ── KrakenMount (kraken.c, 13.11.2026) ───────────────────────────────
   * Kraken Mount von quer3q (GPL-3.0-or-later) meldet (F)PKG-Spiele und Spielordner an, ohne sie zu installieren. Die App bringt das Programm mit,
   * startet und beendet es und zeigt seine Liste (GET /api/v1/kraken; „kraken“ darin ist die Antwort seiner eigenen Schnittstelle). */
  const fp = { data: null, timer: 0 };
  const FP_STATE = {
    pending: ["warn", "Wartet"], checking: ["warn", "Wird geprüft"], building: ["warn", "Wird aufgebaut"], ready: ["ok", "Bereit"],
    error: ["bad", "Fehlgeschlagen"], duplicate: ["", "Liegt schon an anderer Stelle"]
  };
  const FP_PACK = { plain: "Ordner", zstd: "Ordner (zstd)", lz4: "Ordner (LZ4)" };

  /* Der Server arbeitet bei „fetch“ (GitHub, bis zu drei Dateien zu je 3 Minuten) und „delete“ (großer Spielordner, bis 20 s) in einem
     Zug; mit den 8 Sekunden der übrigen Aufrufe meldete die Seite „keine Antwort“, während die Konsole weiterarbeitete. */
  const FP_TIMEOUT = { fetch: 600000, delete: 40000, rebuild: 40000, rebuild_all: 40000, rescan: 40000, start: 20000, stop: 20000 };
  /* one request per action and game at a time: a double click on "Jetzt suchen" or "Neu aufbauen" sent it twice (review 14.12.2026) */
  const fpPending = new Set();
  const fpPost = async (body) => {
    const key = JSON.stringify(body);
    if (fpPending.has(key)) return;
    fpPending.add(key);
    try {
      const r = await api("/api/v1/kraken", { method: "POST", body: key, timeoutMs: FP_TIMEOUT[body.action] || 20000 });
      if (r.message) toast(r.message);
    } catch (e) { toast(e.message, "error"); }
    finally { fpPending.delete(key); }
    $("#fp-list").__h = "";                       /* die Liste neu bauen: ein per Klick gesperrter Knopf wird frei */
    await loadFp();
    if (body.action !== "fetch") setTimeout(loadFp, 4000);
  };

  const fpRender = () => {
    const d = fp.data;
    if (!d) return;
    const k = d.kraken || null;
    const games = k && k.games ? k.games : [];
    const running = new Set(k && k.running ? k.running : []);
    const drive = (m) => { const x = ((k && k.drives) || []).find((v) => v.mount === m); return x ? x.label : m; };
    txt("#fp-sub", k ? (d.stopping ? "wird beendet …" : k.waiting === "shadowmount" ? "wartet auf ShadowMountPlus" : k.waiting === "kstuff" ? "wartet auf kstuff" : k.busy ? "arbeitet gerade (sucht oder baut auf) …" : `läuft · Version ${k.version} · ${games.length} Spiel${games.length === 1 ? "" : "e"} auf den Laufwerken`)
      : d.starting ? "startet gleich …" : "ausgeschaltet");
    $("#fp-on").checked = (!!k || !!d.starting) && !d.stopping;   /* it answers for a few seconds after "quit": the switch stays off (17.11.2026) */
    $("#fp-scan").disabled = !k || !!d.stopping;
    $("#fp-rebuild-all").disabled = !k || !!d.stopping;
    $("#fp-fetch").disabled = !!d.fetching;
    const prog = [`In der App: Kraken Mount ${d.embedded_version}`];
    if (d.fetched_version) prog.push(`geladen: ${d.fetched_version} (wird beim Start genommen)`);
    txt("#fp-prog", prog.join(" · "));
    /* the page of Kraken Mount answers only while it runs: the link is grey then (a dead tab helps nobody) */
    const fpOpen = $("#fp-open");
    /* ?t= changes every minute: a browser's stored copy of an older Kraken Mount page cannot stand in for it (PS5 browser, 30.11.2026;
       per page load was not enough, the page stays open across an update of Kraken Mount) */
    const fpHref = `http://${location.hostname}:8097/?t=${Math.floor(Date.now() / 60000)}`;
    if (fpOpen.getAttribute("href") !== fpHref) fpOpen.href = fpHref;
    const fpOff = !k || !!d.stopping;
    fpOpen.classList.toggle("is-off", fpOff);
    fpOpen.setAttribute("aria-disabled", fpOff ? "true" : "false");
    fpOpen.tabIndex = fpOff ? -1 : 0;
    const roots = d.settings && Array.isArray(d.settings.scanpath) && d.settings.scanpath.length ? d.settings.scanpath : null;
    /* the folders the app writes into the config of Kraken Mount (kraken.c seed_config): /data/Kraken-Games and Kraken-Games on every drive */
    const own = ["/data/Kraken-Games", ...Array.from({ length: 8 }, (_, i) => `/mnt/usb${i}/Kraken-Games`), "/mnt/ext0/Kraken-Games", "/mnt/ext1/Kraken-Games"];
    const isOwn = roots && roots.length === own.length && roots.every((r, i) => r === own[i]);
    /* the same list under the folder's old name (until 27.11.2026): the app renames it at the next start of Kraken Mount by the app (kraken.c migrate_folders) */
    const isOld = roots && roots.length === own.length && roots.every((r, i) => r === own[i].replace("/Kraken-Games", "/FPKG-Games"));
    /* 28.11.2026: solange ShadowMountPlus nicht läuft, ergänzt die App ihre Liste um homebrew und etaHEN/games (kraken.c, "smp_folders") */
    const sf = d.smp_folders || {};
    txt("#fp-roots", isOld ? "Suchordner unter dem alten Namen FPKG-Games. Kraken Mount einmal aus- und wieder einschalten: Dann benennt die App die Ordner FPKG-Games in Kraken-Games um und stellt die Suchordner um."
      : sf.list === "app_smp" ? "Suchordner: /data/Kraken-Games und der Ordner Kraken-Games auf jedem USB- und M.2-Laufwerk, dazu, solange ShadowMountPlus nicht läuft, homebrew und etaHEN/games (intern und auf jedem Laufwerk) sowie der Hauptordner jedes Laufwerks."
      : isOwn ?"Suchordner: /data/Kraken-Games und der Ordner Kraken-Games auf jedem USB- und M.2-Laufwerk. ShadowMountPlus sucht dort nicht. Liegt dasselbe Spiel (dieselbe Titel-ID) auch bei ShadowMountPlus, kommen sich beide doch in die Quere; die App meldet es dann."
      : roots ? `Suchordner: ${roots.join(", ")}`
      : k && !d.settings ? ""                       /* it runs and did not tell its settings this time: nothing is said rather than "switched off" (review 28.11.2026) */
      : d.settings ? "Suchordner (Grundeinstellung von Kraken Mount): /data/homebrew, /data/etaHEN/games, homebrew und etaHEN/games sowie der Hauptordner jedes USB- und M.2-Laufwerks. Diese Ordner durchsucht auch ShadowMountPlus: Lege Spiele für Kraken Mount besser in den Ordner Kraken-Games (/data/Kraken-Games oder Kraken-Games auf dem Laufwerk) und trage ihn auf der Seite von Kraken Mount als Suchordner ein."
      : "Kraken Mount ist ausgeschaltet. Die App trägt beim ersten Start den Ordner Kraken-Games ein: /data/Kraken-Games und der Ordner Kraken-Games auf jedem USB- und M.2-Laufwerk.");
    /* ShadowMountPlus runs and the list still has its folders: the app is giving them back (a few seconds; longer while Kraken Mount is busy).
       Checked first, so that the page never says "läuft nicht" while it runs (review 28.11.2026). */
    const back = sf.smp === "running" && sf.list === "app_smp";
    const smpTxt = !k || d.stopping ? ""
      : back ? "ShadowMountPlus läuft: Die App gibt ihm homebrew und etaHEN/games gerade zurück."
      : sf.list === "app_smp" ? "ShadowMountPlus läuft nicht: Kraken Mount spielt auch die Spiele aus homebrew und etaHEN/games. Startet ShadowMountPlus, gibt die App ihm diese Ordner sofort zurück."
      : sf.smp === "gone" && sf.list === "app" && sf.in_s > 0 ? `ShadowMountPlus läuft nicht: In ${sf.in_s} s übernimmt Kraken Mount auch homebrew und etaHEN/games.`
      : sf.smp === "gone" && sf.list === "hand" ? "ShadowMountPlus läuft nicht. Die Suchordner von Kraken Mount wurden von Hand geändert; die App ergänzt sie deshalb nicht."
      : sf.smp === "running" && sf.list === "app" ? "ShadowMountPlus läuft und hat homebrew und etaHEN/games. Läuft es nicht, übernimmt Kraken Mount sie nach einer Minute."
      : "";
    /* das Lämpchen davor (Wunsch des Users, 28.11.2026: „damit man gleich darauf aufmerksam wird“): grün = Kraken Mount spielt
       homebrew und etaHEN/games, gelb = übernimmt sie gleich oder gibt sie gerade zurück, blau = ShadowMountPlus hat sie, grau = eigene Ordnerliste */
    const lamp = back ? "wait" : sf.list === "app_smp" ? "on" : sf.smp === "gone" && sf.list === "app" ? "wait" : sf.smp === "running" ? "smp" : "hand";
    $("#fp-smp").hidden = !smpTxt;
    $("#fp-lamp").className = `fp-lamp ${lamp}`;
    txt("#fp-smp-text", smpTxt);
    const note = $("#fp-note");
    note.hidden = !!k && !k.waiting && !(k.cache && k.cache.low_space) && !k.paused && !d.restart_needed && !d.smp_port_taken;
    if (!k) note.textContent = d.starting ? "Kraken Mount startet. Das dauert einige Sekunden." : "Kraken Mount ist ausgeschaltet. Einschalten, damit die Spiele gesucht und angemeldet werden.";
    else if (k.waiting) note.textContent = k.waiting === "kstuff" ? "Kraken Mount wartet, bis kstuff geladen ist. Vorher meldet es kein Spiel an." : "Kraken Mount wartet, bis ShadowMountPlus beendet ist. Solange es läuft, meldet Kraken Mount kein Spiel an (so arbeitet es seit Version 0.2.0).";
    else if (k.cache && k.cache.low_space) note.textContent = "Auf der internen SSD ist nur noch wenig Platz frei. Kraken Mount legt dort den Zwischenspeicher der Spiele an.";
    else if (k.paused) note.textContent = "Ein Spiel läuft. Kraken Mount sucht und baut erst nach dem Spiel weiter.";
    else if (d.restart_needed) note.textContent = "Eine ältere Fassung läuft noch: Zum Wechsel Kraken Mount aus- und wieder einschalten.";   /* it runs on from before an update (the app never stops it itself) */
    /* a copy without the app's port change answers on ShadowMountPlus's port (loaded with an older app, or sent by hand): the app's start moves it (03.12.2026) */
    else if (d.smp_port_taken) note.textContent = "Kraken Mount antwortet auf dem Port von ShadowMountPlus (eine Fassung ohne die Änderung der App). Zum Wechsel Kraken Mount aus- und wieder einschalten.";
    dupFill($("#fp-dup"), d.conflicts);
    const fpListHtml = games.length ? games.map((g) => {
      const st = running.has(g.title_id) ? ["ok", "Läuft"] : (FP_STATE[g.status] || ["", g.status]);
      /* Kraken Mount 0.4.2: an image game (.exfat, .ffpkg, .ffpfs, .ffpfsc) is a folder in its own mount; "image" names the file on the drive */
      const img = typeof g.image === "string" && g.image ? g.image : "";
      const kind = g.kind === "pkg" ? "FPKG" : g.kind === "ps4pkg" ? "PS4-PKG" : img ? `Abbild (${(img.match(/\.([^./]+)$/) || ["", "?"])[1].toLowerCase()})` : (FP_PACK[g.packing] || "Ordner");
      const meta = [g.title_id, g.version ? `Version ${g.version}` : "", g.size > 0 ? bytes(g.size) : "", drive(g.drive), kind].filter(Boolean);   /* a folder has no size of its own here */
      const busy = g.status === "building" || g.status === "checking" || running.has(g.title_id);
      /* Kraken Mount 0.3.2 (#115): a rebuild asked for and not started yet (rebuild_queued), or a game still waiting: no second one */
      const rebuildBusy = busy || g.rebuild_queued === true || g.status === "pending";
      return `<div class="p4m-row">
        <img class="p4m-icon" src="/api/v1/kraken/icon?id=${esc(g.title_id)}" alt="" loading="lazy">
        <div class="p4m-main"><div class="p4m-name" data-no-i18n>${esc(g.title_name || g.title_id)}</div>
          <div class="p4m-meta">${esc(meta.join(" · "))}</div>
          ${g.error ? `<div class="p4m-meta">${esc(g.error)}</div>` : ""}
</div>
        <span class="p4m-state ${st[0]}">${esc(st[1])}</span>
        <div class="p4m-btns">
          <button type="button" class="btn ghost" data-fp="rebuild" data-id="${esc(g.title_id)}" ${rebuildBusy ? "disabled" : ""}
            title="Baut den Zwischenspeicher dieses Spiels neu auf und meldet es neu an.">Neu aufbauen</button>
          ${(g.playgo === true || g.playgo_off === true) && typeof g.playgo_off === "boolean" ? `<button type="button" class="btn ghost" data-fp="playgo" data-id="${esc(g.title_id)}" data-off="${g.playgo_off ? 0 : 1}" ${busy ? "disabled" : ""}
            title="Ausschalten, wenn das Spiel auf einem schwarzen Bildschirm bleibt; einschalten, wenn es verlangt, den Download abzuschließen.">${g.playgo_off ? "PlayGo-Stub einschalten" : "PlayGo-Stub ausschalten"}</button>` : ""}
          <button type="button" class="btn ghost" data-fp="delete" data-id="${esc(g.title_id)}" data-path="${esc(g.path)}" data-image="${esc(img)}" data-name="${esc(g.title_name || g.title_id)}" ${busy ? "disabled" : ""}
            title="${img ? "Löscht das Abbild vom Laufwerk, dazu Kachel und Zwischenspeicher." : "Löscht die PKG-Datei bzw. den Spielordner vom Laufwerk, dazu Kachel und Zwischenspeicher."}">Spiel löschen</button>
        </div></div>`;
    }).join("") : `<p class="muted">${k ? "Kraken Mount hat auf den Laufwerken keine Spiele gefunden." : "Sobald Kraken Mount läuft, stehen hier seine Spiele."}</p>`;
    { const el = $("#fp-list");          /* nur bei geändertem Inhalt: sonst verliert der Knopf mit Fokus alle 5 s den Fokus, und jedes Symbol wird neu angefragt */
      if (el.__h !== fpListHtml) {
        setHtml(el, fpListHtml);
        $$("#fp-list .p4m-icon").forEach((im) => im.addEventListener("error", () => { im.style.visibility = "hidden"; }));
      } }
    if (k && k.log) {
      const el = $("#fp-log");
      const atEnd = el.scrollTop + el.clientHeight >= el.scrollHeight - 8;
      el.textContent = Array.isArray(k.log) ? k.log.join("\n") : String(k.log);
      if (atEnd) el.scrollTop = el.scrollHeight;
    } else if (!k) $("#fp-log").textContent = "";
  };

  /* ── Alte PS4Mount-Spiele an Kraken Mount übergeben (13.12.2026) ─────────
   * PS4Mount ist nicht mehr Teil der App; Kraken Mount spielt PS4-Spiele seit 0.5.0 selbst. Spiele, die noch PS4Mount angemeldet hat, starten
   * nach einem Neustart der Konsole nicht mehr. GET /api/v1/ps4handover nennt sie; POST {"all":true} übergibt alle übergebbaren: Spiel, Updates
   * und Zusatzinhalte kommen auf ihrem Laufwerk in den Ordner Kraken-Games (ein Unterordner je Spiel), Kraken Mount meldet das Spiel neu an.
   * Gefragt wird im Takt der Seite KrakenMount (loadFp, alle 5 s, nur solange der Reiter offen ist); gezeichnet nur bei geändertem Inhalt, sonst
   * verlöre ein Knopf mit Fokus ihn alle 5 s. Der Knopf fragt vorher (14.12.2026, Wunsch des Users): Die Konsole meldet die alten Kacheln ab,
   * und PS4Mounts Haltordner und Merkdateien werden gelöscht. Die Pakete selbst werden nur verschoben. */
  const ho = { data: null, names: new Map(), posting: false, stale: false };
  const hoRender = () => {
    const card = $("#ho-card");
    if (!card) return;
    const d = ho.data;
    const titles = d && Array.isArray(d.titles) ? d.titles.filter(Boolean) : [];
    const job = (d && d.job) || {};
    const results = Array.isArray(job.results) ? job.results.filter(Boolean) : [];
    const show = !!d && (titles.length > 0 || !!job.running || results.length > 0);
    card.hidden = !show;
    if (!show) return;
    titles.forEach((t) => { if (t.title_id && t.name) ho.names.set(t.title_id, t.name); });   /* a handed-over title leaves the list; its result keeps the name */
    const k = fp.data && fp.data.kraken;
    const drive = (m) => { const x = ((k && k.drives) || []).find((v) => v.mount === m); return x ? x.label : m; };
    const can = titles.filter((t) => t.ready && !t.running && !t.why).length;
    txt("#ho-sub", job.running ? "Übergabe läuft …"
      : titles.length === 1 ? "1 Spiel noch von PS4Mount angemeldet"
      : titles.length ? `${titles.length} Spiele noch von PS4Mount angemeldet` : "Übergabe beendet");
    const go = $("#ho-go");
    go.hidden = !titles.length && !job.running;   /* only the result is left: nothing to hand over */
    go.disabled = ho.posting || !!job.running || !d.kraken_running || !can;
    const cur = job.current ? ho.names.get(job.current) || job.current : "";
    const of = [job.done || 0, job.total || 0];
    const stateTxt = ho.stale ? "Die Konsole antwortet gerade nicht: Der Stand kann veraltet sein."
      : job.running ? (cur ? `Übergebe ${cur} … (${of[0]} von ${of[1]})` : `Übergebe … (${of[0]} von ${of[1]})`)
      : !d.kraken_running && titles.length ? "Zuerst Kraken Mount einschalten." : "";
    const st = $("#ho-state");
    st.hidden = !stateTxt;
    st.className = job.running && !ho.stale ? "muted" : "cp-why";
    txt("#ho-state", stateTxt);
    const rows = titles.map((t) => {
      /* "updates" (count of update packages) since the move of updates and add-ons; "patch" alone from before */
      const nUpd = Number.isFinite(t.updates) ? t.updates : t.patch ? 1 : 0;
      const tags = [];
      if (nUpd === 1) tags.push(`<span class="gm-tag fmt">${esc("1 Update")}</span>`);
      else if (nUpd > 1) tags.push(`<span class="gm-tag fmt">${esc(`${nUpd} Updates`)}</span>`);
      if (t.dlc > 0) tags.push(`<span class="gm-tag fmt">${esc(`${t.dlc} DLC`)}</span>`);
      if (t.running) tags.push(`<span class="gm-tag bp">${esc("läuft gerade")}</span>`);
      if (!t.ready) tags.push(`<span class="gm-tag bp">${esc("PKG nicht erreichbar")}</span>`);
      const meta = [t.title_id, t.size > 0 ? bytes(t.size) : "", t.drive_label || (t.drive ? drive(t.drive) : "")].filter(Boolean);
      return `<div class="p4m-row ho-row">
        <div class="p4m-main"><div class="p4m-name" data-no-i18n>${esc(t.name || t.title_id)}</div>
          <div class="p4m-meta">${esc(meta.join(" · "))}</div>
          ${tags.length ? `<div class="gm-tags">${tags.join("")}</div>` : ""}
          ${t.target ? `<div class="p4m-meta">${esc(`Nach: ${t.target}`)}</div>` : ""}
          ${t.why ? `<div class="p4m-meta p4m-why">${esc(t.why)}</div>` : ""}</div></div>`;
    }).join("");
    const res = results.length ? `<div class="ho-res"><div class="p4m-name">${esc("Ergebnis der Übergabe")}</div>` + results.map((r) => {
      const nm = ho.names.get(r.title_id);
      const who = nm ? `${nm} (${r.title_id})` : r.title_id || "";
      const msg = r.message || (r.ok ? "übergeben" : "fehlgeschlagen");
      return `<div class="p4m-meta"><span data-no-i18n>${esc(who)}</span> · <span${r.ok ? "" : ` class="p4m-why"`}>${esc(msg)}</span></div>`;
    }).join("") + "</div>" : "";
    setHtml($("#ho-list"), rows + res);
  };
  /* like loadFp: an older answer is dropped. An app without the route (404) has no card. */
  let hoSeq = 0, hoBusy = 0;
  const loadHo = async () => {
    const my = ++hoSeq;
    hoBusy++;
    try { const d = await api("/api/v1/ps4handover"); if (my === hoSeq) { ho.data = d; ho.stale = false; hoRender(); } }
    catch (e) {
      if (my !== hoSeq) return;
      if (e.status === 404) ho.data = null;
      else ho.stale = true;                       /* the last state stays, but it says that it may be old (review 14.12.2026) */
      hoRender();
    }
    finally { hoBusy--; }
  };

  /* An answer that comes after a newer request is dropped (a slow console must not put the switch back after "off"), and the timer
     does not stack requests while one is still on the way. */
  let fpSeq = 0, fpBusy = 0;
  const loadFp = async () => {
    if (!hoBusy) loadHo();                        /* the card „Alte PS4Mount-Spiele“ in the same beat, on its own (it must not hold up the list) */
    const my = ++fpSeq;
    fpBusy++;
    try { const d = await api("/api/v1/kraken"); if (my === fpSeq) { fp.data = d; fpRender(); if (ho.data) hoRender(); } }   /* hoRender names the drives from this list */
    catch (e) { if (my === fpSeq) txt("#fp-sub", e.message); }
    finally { fpBusy--; }
  };

  const fpSync = () => {
    const run = state.page === "games" && pt.tab === "fpkg" && !document.hidden;
    if (run && !fp.timer) fp.timer = setInterval(() => { if (!fpBusy) loadFp(); }, 5000);
    else if (!run && fp.timer) { clearInterval(fp.timer); fp.timer = 0; }
  };

  /* ── Das Laufwerk (disc.c, 21.10.2026, nach ps-disc-detect, GPL-3.0) ──
   * /api/v1/disc: welche Disc liegt drin, Titelkennung, Abbild einer PS2-DVD oder PS3-Disc mit CRC-32, MD5, SHA-1.
   * Gefragt wird das Laufwerk nur, wenn der Schalter an ist. */
  const disc = { data: null, timer: 0 };

  const discSubText = (d) => {
    if (!d.enabled) return "ausgeschaltet";
    if (d.drive === "none") return "kein Laufwerk gefunden";
    if (d.drive !== "ok") return "fragt das Laufwerk …";
    return d.present ? d.type : "keine Disc im Laufwerk";
  };

  const discNow = (d) => {
    if (!d.enabled) return `<div class="pt-note">Ausgeschaltet: Die App fragt das Laufwerk nicht. Zum Einschalten den Schalter oben rechts benutzen.</div>`;
    if (d.drive === "none") return `<div class="pt-note">Die App findet kein Laufwerk. Eine Konsole ohne Laufwerk (Digital Edition) hat keins.</div>`;
    if (!d.present) return `<p class="muted">Keine Disc im Laufwerk. Legt man eine ein, steht sie hier mit ihrer Titelkennung.</p>`;
    const job = d.job || {};
    const busy = job.state === "running" || job.state === "verifying";
    let state = ["", "erkannt"], info = "", btn = "";
    if (d.dumpable) {
      state = ["ok", "bereit zum Sichern"];
      btn = busy ? `<button type="button" class="btn ghost" data-disc-act="cancel">Abbrechen</button>`
                 : `<button type="button" class="btn primary" data-disc-act="dump">Abbild erstellen</button>`;
      if (d.title_state === "generic") info = "Die Titelkennung ließ sich nicht lesen (GENERIC). Das Abbild wird unter diesem Namen angelegt und nach Redump umbenannt, wenn die Prüfsummen passen.";
    } else if (d.has_title && (d.profile === 0xFF80 || d.profile === 0xFF90)) {
      info = "PS4- und PS5-Discs werden erkannt, aber nicht kopiert.";
    } else if (d.has_title && d.title_state === "wait") {
      state = ["", "wird gelesen"];
    } else if (!d.has_title) {
      info = "Zu dieser Disc gibt es keine Titelkennung; sie wird nur angezeigt.";
    }
    const title = d.serial ? `Titelkennung ${esc(d.serial)}` : (d.has_title ? "Titelkennung wird gelesen …" : "ohne Titelkennung");
    const rname = d.name ? ` · ${esc(d.name)}` : (d.names > 1 ? ` · ${esc(`${d.names} Namen in der Redump-Liste`)}` : "");
    const size = d.image_bytes > 0 ? ` · ${esc(bytes(d.image_bytes))}` : "";
    return `<div class="p4m-row"><div class="p4m-icon"></div>
        <div class="p4m-main"><div class="p4m-name">${esc(d.name || d.type)}</div>
          <div class="p4m-meta">${esc(d.type)} · ${title}${rname}${size}</div>${info ? `<div class="p4m-meta">${esc(info)}</div>` : ""}</div>
        <span class="p4m-state ${state[0]}">${esc(state[1])}</span><div class="p4m-btns">${btn}</div></div>`;
  };

  const discJob = (d) => {
    const j = d.job || {};
    if (!j.state || j.state === "idle") return "";
    const pc = j.total > 0 ? Math.min(100, j.done * 100 / j.total) : 0;
    let line;
    if (j.state === "running") line = `${bytes(j.done)} von ${bytes(j.total)}${j.bytes_per_s > 0 ? ` · ${bytes(j.bytes_per_s)}/s` : ""}${j.eta_s > 0 ? ` · noch etwa ${duration(j.eta_s)}` : ""}`;
    else if (j.state === "verifying") line = "Die Prüfsummen werden mit der Redump-Liste verglichen …";
    else if (j.state === "done") line = j.note || "Fertig.";
    else line = j.error || (j.state === "cancelled" ? "Abgebrochen." : "Gescheitert.");
    const head = j.state === "done" ? `${j.name} – fertig` : j.state === "failed" ? `${j.name} – gescheitert` : j.state === "cancelled" ? `${j.name} – abgebrochen` : j.name;
    return `<b>${esc(head)}</b>
        ${j.state === "running" || j.state === "verifying" ? `<div class="upd-bar"><i style="width:${pc.toFixed(1)}%"></i></div>` : ""}
        <small>${esc(line)}</small>`;
  };

  const discDumps = (d) => {
    const l = d.dumps || [];
    if (!l.length) return `<p class="muted">Noch keine Abbilder.</p>`;
    return l.slice().sort((a, b) => b.mtime - a.mtime).map((x) => `<div class="p4m-row"><div class="p4m-icon"></div>
        <div class="p4m-main"><div class="p4m-name" data-no-i18n title="${esc(x.name)}">${esc(x.name)}</div>
          <div class="p4m-meta">${esc(bytes(x.size))}${x.serial ? ` · ${esc(x.serial)}` : ""}${x.crc32 ? ` · CRC-32 ${esc(x.crc32)}` : ""}</div>
          ${x.md5 ? `<div class="p4m-meta">MD5 ${esc(x.md5)}</div>` : ""}${x.sha1 ? `<div class="p4m-meta">SHA-1 ${esc(x.sha1)}</div>` : ""}</div>
        <span class="p4m-state ${x.verified ? "ok" : ""}">${x.verified ? "Redump geprüft" : "nicht geprüft"}</span>
        <div class="p4m-btns"><button type="button" class="btn ghost" data-disc-del="${esc(x.name)}">Löschen</button></div></div>`).join("");
  };

  const discRender = () => {
    const d = disc.data;
    if (!d) return;
    $("#disc-on").checked = !!d.enabled;
    $("#disc-auto").checked = !!d.auto_dump;
    $("#disc-auto").disabled = !d.enabled;
    txt("#disc-sub", discSubText(d));
    setHtml($("#disc-now"), discNow(d));
    const jb = $("#disc-job"), jh = discJob(d);
    jb.hidden = !jh;
    setHtml(jb, jh);
    setHtml($("#disc-dumps"), discDumps(d));
    txt("#disc-dir-sub", `${d.dir}${d.free_bytes >= 0 ? ` · ${bytes(d.free_bytes)} frei` : ""}`);
    const r = d.redump || {};
    txt("#disc-redump-sub", r.present ? (r.usable ? `${r.path} · ${bytes(r.size)} · wird benutzt` : `${r.path} · nicht zu gebrauchen`) : "keine Liste auf der Konsole");
    txt("#disc-redump-hint", r.present
      ? (r.usable ? "Namen und Prüfung kommen aus dieser Liste. Eine neuere Liste ersetzt sie, indem man die Datei austauscht."
                  : "Die Datei ist größer als 64 MB oder keine SQLite-Datei und bleibt ungenutzt.")
      : "Ohne Liste heißen die Abbilder wie ihre Titelkennung und werden nicht geprüft. Die Liste baut man am PC mit tools/build_redump_db.py aus dem Projekt ps-disc-detect (sie lädt die Dateien von redump.info) und legt die erzeugte redump.db nach /data/redump.db.");
    const ev = d.events || [];
    setHtml($("#disc-events"), ev.length ? ev.map((e) => `<div class="p4m-meta">${esc(new Date(e.time).toLocaleTimeString(LOCALE))} · ${esc(e.text)}</div>`).join("") : `<p class="muted">Noch nichts.</p>`);
  };

  /* Ohne Laufwerk gibt es den Reiter Disc nicht (29.10.2026): Die Konsole sagt has_drive, auch wenn die Erkennung aus ist. */
  const discTabFor = (d) => {
    const none = !!d && d.has_drive === false;
    $("#gm-tab-disc").hidden = none;
    if (none && pt.tab === "disc") ptSelectTab("lib");
  };
  const loadDisc = async () => {
    try { disc.data = await api("/api/v1/disc"); discTabFor(disc.data); discRender(); } catch (e) { txt("#disc-sub", e.message); }
  };
  const discProbeTab = async () => {
    try { discTabFor(await api("/api/v1/disc")); } catch { /* der Reiter bleibt, wie er ist */ }
  };
  const discSync = () => {
    const run = state.page === "games" && pt.tab === "disc" && !document.hidden;
    const fast = disc.data && disc.data.enabled;
    clearTimeout(disc.timer);
    disc.timer = run ? setTimeout(async () => { await loadDisc(); discSync(); }, fast ? 2000 : 10000) : 0;
  };
  const discPost = async (body) => {
    try { const r = await api("/api/v1/disc", { method: "POST", body: JSON.stringify(body) }); if (r.message) toast(r.message); }
    catch (e) { toast(e.message, "error"); }
    await loadDisc();
    discSync();
  };

  $("#gm-tab-disc").addEventListener("click", () => ptSelectTab("disc"));
  $("#disc-on").addEventListener("change", (e) => discPost({ action: e.target.checked ? "enable" : "disable" }));
  $("#disc-auto").addEventListener("change", (e) => discPost({ action: "settings", auto_dump: e.target.checked }));
  $("#gm-pane-disc").addEventListener("click", (e) => {
    const del = e.target.closest("[data-disc-del]");
    if (del) {
      const meta = del.closest(".p4m-row") && del.closest(".p4m-row").querySelector(".p4m-meta");
      askDelete({ title: "Abbild löschen?", items: [{ name: del.dataset.discDel, mono: true, info: meta ? meta.textContent.trim().split(" · ")[0] : "" }] })
        .then((yes) => { if (yes) discPost({ action: "delete", name: del.dataset.discDel }); });
      return;
    }
    const b = e.target.closest("[data-disc-act]");
    if (b) discPost({ action: b.dataset.discAct });
  });

  $("#gm-tab-fpkg").addEventListener("click", () => ptSelectTab("fpkg"));
  /* Alte PS4Mount-Spiele: alle übergebbaren auf einmal, nach einer Frage, die nennt, was wegkommt (14.12.2026); übergeben werden genau die genannten */
  oneClick($("#ho-go"), async () => {
    const b = $("#ho-go");
    const d = ho.data;
    const games = (d && Array.isArray(d.titles) ? d.titles.filter(Boolean) : []).filter((t) => t.ready && !t.running && !t.why);
    if (!games.length) return;
    const yes = await askYesNo({
      title: "An Kraken Mount übergeben?",
      paras: [
        games.length === 1 ? "Übergeben wird 1 Spiel:" : `Übergeben werden ${games.length} Spiele:`,
        { data: games.map((t) => `${t.name || t.title_id} (${t.title_id})`).join(", ") },
        "Die Konsole meldet die alten Kacheln dieser Spiele ab, und die Haltordner und Merkdateien von PS4Mount werden gelöscht.",
        "Spiel, Updates und Zusatzinhalte werden nicht gelöscht, sondern auf ihrem Laufwerk in den Ordner Kraken-Games verschoben; Kraken Mount meldet das Spiel danach neu an.",
      ],
      yes: "Übergeben", danger: true,
    });
    if (!yes) return;
    ho.posting = true;
    b.disabled = true;
    try {
      const r = await api("/api/v1/ps4handover", { method: "POST", body: JSON.stringify({ ids: games.map((t) => t.title_id) }), timeoutMs: 20000 });   /* only the games the question named (review 14.12.2026) */
      if (r.message) toast(r.message);
    } catch (e) { toast(e.message, "error"); }
    ho.posting = false;
    await loadHo();
  });
  $("#fp-log-reload").addEventListener("click", loadFp);
  $("#fp-on").addEventListener("change", (e) => fpPost({ action: e.target.checked ? "start" : "stop" }));
  $("#fp-scan").addEventListener("click", () => fpPost({ action: "rescan" }));
  $("#fp-rebuild-all").addEventListener("click", () => fpPost({ action: "rebuild_all" }));
  $("#fp-fetch").addEventListener("click", async (e) => {
    const b = e.currentTarget;
    b.disabled = true;
    toast("Kraken Mount wird von GitHub geladen …");
    const res = $("#fp-fetch-res");
    res.hidden = false;
    res.classList.remove("err");
    txt("#fp-fetch-when", "Prüfe bei GitHub …");
    txt("#fp-fetch-msg", "");
    let msg = "", bad = false;
    try {
      const r = await api("/api/v1/kraken", { method: "POST", body: JSON.stringify({ action: "fetch" }), timeoutMs: FP_TIMEOUT.fetch });
      msg = r.message || "";
      if (msg) toast(msg);
    } catch (er) { msg = er.message; bad = true; toast(msg, "error"); }
    /* the result stays on the card: "schon aktuell" or "neu geladen" (new version) or the error */
    res.classList.toggle("err", bad);
    txt("#fp-fetch-when", `Letzte Prüfung ${new Date().toLocaleTimeString(LOCALE, { hour: "2-digit", minute: "2-digit" })}`);
    txt("#fp-fetch-msg", msg);
    $("#fp-list").__h = "";
    await loadFp();
    b.disabled = false;
  });
  $("#fp-list").addEventListener("click", async (e) => {
    const b = e.target.closest("[data-fp]");
    if (!b || b.disabled) return;
    if (b.dataset.fp === "rebuild") { fpPost({ action: "rebuild", id: b.dataset.id }); return; }
    if (b.dataset.fp === "playgo") { fpPost({ action: "playgo", id: b.dataset.id, off: b.dataset.off === "1" }); return; }
    if (b.dataset.fp === "delete") {
      /* an image game: the file that goes is the image, not Kraken Mount's mount of it; the path sent stays the one of its list (Kraken Mount checks it) */
      const image = b.dataset.image || "";
      if (!(await askDelete({ title: "Spiel löschen?", items: [{ name: b.dataset.name, info: image || b.dataset.path }],
        notes: [image ? "Gelöscht werden das Abbild auf dem Laufwerk, die Kachel auf dem Startbildschirm und der Zwischenspeicher des Spiels. Spielstände bleiben."
          : "Gelöscht werden die PKG-Datei bzw. der Spielordner auf dem Laufwerk, die Kachel auf dem Startbildschirm und der Zwischenspeicher des Spiels. Spielstände bleiben."] }))) return;
      b.disabled = true;
      fpPost({ action: "delete", id: b.dataset.id, path: b.dataset.path });
    }
  });

  /* ── Verlauf (jobhist.c, 11.10.2026) ────────────────────────────────
     Alle Vorgänge der App mit Ergebnis, aus /api/v1/jobs/history, das neueste zuerst. */
  const HV_KIND = {
    copy: ["⧉", "Kopiert"], convert: ["⇄", "Konvertiert"], delete: ["🗑", "Gelöscht"], split: ["✂", "Paket geteilt"],
    install: ["⬇", "Paket installiert"], ampr_index: ["🗜", "AMPR-Index gebaut"], dump: ["📦", "Spiel gedumpt"], disc: ["💿", "Disc-Abbild erstellt"],
    files_copy: ["📁", "Dateimanager: kopiert"], files_move: ["📁", "Dateimanager: verschoben"], files_delete: ["📁", "Dateimanager: gelöscht"],
    saves_backup: ["💾", "Spielstände gesichert"], saves_restore: ["💾", "Spielstände zurückgespielt"],
    saves_auto: ["💾", "Spielstände automatisch gesichert"], saves_verify: ["💾", "Spielstände geprüft"], saves_delete: ["💾", "Spielstände gelöscht"], saves_export: ["💾", "Spielstand als ZIP ausgelesen"], saves_import: ["💾", "Spielstand eingespielt"],
    emu_load: ["🕹", "Emulator heruntergeladen"], emu_delete: ["🕹", "Emulator gelöscht"],
    img_lz4pack: ["🗜", "LZ4 gepackt"], img_lz4copy: ["🗜", "LZ4-Kopie gemacht"], img_lz4finish: ["🗜", "Originale nach dem Packen entfernt"], img_lz4verify: ["🔍", "LZ4-Pakete geprüft"], img_lz4unpack: ["📂", "LZ4 entpackt"], ampr_emu: ["🧩", "APR-EMU geändert"], playgo: ["🧩", "PlayGo geändert"], img_check: ["🔍", "Abbild geprüft"], img_unpack: ["📂", "Abbild entpackt"], img_repair: ["🛠", "Abbild repariert"]
  };
  const HV_RES = { done: ["ok", "Fertig"], failed: ["bad", "Fehler"], cancelled: ["stop", "Abgebrochen"], partial: ["stop", "Teilweise"] };
  /* „fertig“ mit einem Fehler (das Paket des Spiels fertig, ein DLC-Paket nicht): gelb, und der Filter „Fehler“ findet es (Prüfung 30.11.2026) */
  const hvResult = (e) => (e.result === "done" && e.error ? "partial" : e.result);
  const hv = { list: [], filter: "" };
  const hvWhen = (t) => {
    const d = new Date(t * 1000), now = new Date();
    const hm = d.toLocaleTimeString(LOCALE, { hour: "2-digit", minute: "2-digit" });
    const same = (a, b) => a.getFullYear() === b.getFullYear() && a.getMonth() === b.getMonth() && a.getDate() === b.getDate();
    const y = new Date(now.getTime() - 86400000);
    return same(d, now) ? `heute, ${hm}` : same(d, y) ? `gestern, ${hm}` : `${d.toLocaleDateString(LOCALE)}, ${hm}`;
  };
  const hvRender = () => {
    const rows = hv.list.filter((e) => !hv.filter || hvResult(e) === hv.filter || (hv.filter === "failed" && hvResult(e) === "partial"));
    $$("#hv-chips .gm-chip").forEach((b) => b.classList.toggle("active", (b.dataset.hv || "") === hv.filter));
    $("#hv-list").innerHTML = rows.length ? rows.map((e) => {
      const k = HV_KIND[e.kind] || ["•", e.kind];
      const r = HV_RES[hvResult(e)] || HV_RES.done;
      const parts = [e.title, e.detail, e.bytes ? bytes(e.bytes) : "", hvWhen(e.t), e.ms >= 1000 ? ptDur(Math.round(e.ms / 1000)) : ""].filter(Boolean);
      return `<div class="hv-row"><div class="hv-ico" aria-hidden="true">${k[0]}</div>
        <div class="hv-main"><b>${esc(k[1])}</b><small>${parts.map(esc).join(" · ")}</small>
          ${e.error ? `<small class="hv-err">${esc(e.error)}</small>` : ""}</div>
        <span class="hv-res ${r[0]}">${esc(r[1])}</span></div>`;
    }).join("") : `<p class="muted">${hv.list.length ? "Nichts mit dieser Auswahl." : "Noch keine Vorgänge."}</p>`;
  };
  const loadHistory2 = async () => {
    try {
      const d = await api("/api/v1/jobs/history");
      hv.list = d.entries || [];
    } catch (e) { hv.list = []; toast(e.message, "error"); }
    hvRender();
  };
  $("#hv-chips").addEventListener("click", (e) => {
    const b = e.target.closest("button[data-hv]");
    if (!b) return;
    hv.filter = b.dataset.hv;
    hvRender();
  });
  oneClick($("#hv-clear"), async () => {
    if (!(await askDelete({ title: "Verlauf löschen?", lead: "Alle Einträge des Verlaufs der App werden gelöscht.", warn: ["Das lässt sich nicht rückgängig machen.", "Die Spiele und Dateien selbst bleiben."] }))) return;
    try { await api("/api/v1/jobs/history/clear", { method: "POST" }); hv.list = []; hvRender(); toast("Verlauf geleert."); }
    catch (e) { toast(e.message, "error"); }
  });

  /* ── APR & LZ4 (amprindex.c, imgjob.c, 11.10.2026) ──────────────────
     Ein Fenster je Spiel (dasselbe wie Kopieren, cp-overlay): der AMPR-Index, dazu bei einem Abbild Prüfen, In einen
     Ordner entpacken und Reparieren. Aufträge laufen auf der PS5 weiter, auch wenn das Fenster zu ist. */
  const apr = { id: "", info: null, job: null, img: null, ij: null, plan: null, view: "main", drive: "", timer: 0, gen: 0, planErr: "",
                emu: null, vers: null, emuSel: "", emuErr: "", emuNote: "", lz4: null, lz4s: null,
                place: "" };                       /* wohin die APR-EMU-/PlayGo-Datei kommt: "" = ins Abbild (ist es voll: Backport-Ordner), "backport" = Backport-Ordner */
  const aprViews = ["apr", "aprloading", "aprunpack", "apremu", "aplz4set"];

  const aprProgress = (j) => {
    const pct = j.work_total > 0 ? Math.min(100, Math.floor(j.work_done * 100 / j.work_total)) : 0;
    return `<div class="cp-bar apr-bar"><div style="width:${pct}%"></div></div>
      <small>${pct} % · ${esc(j.phase || "")}${j.bytes_per_s ? ` · ${bytes(j.bytes_per_s)}/s` : ""}${j.eta_s ? ` · ${cpEta(j.eta_s)}` : ""}</small>
      ${j.files_total ? `<small>${num(j.files_done)} von ${num(j.files_total)} Dateien</small>` : ""}
      ${j.current ? `<small class="apr-cur"><code>${esc(j.current)}</code></small>` : ""}`;
  };

  /* Was die Prüfung gefunden hat: die Dateien beim Namen, mit der Stelle, ab der es hakt. */
  const aprBadList = (bad, total) => bad && bad.length
    ? `<small class="apr-bad">${bad.map((b) => `<code>${esc(b.path)}</code>${b.offset ? ` · ab ${bytes(b.offset)}` : ""}`).join("<br>")}${
      total > bad.length ? `<br>… und ${num(total - bad.length)} weitere` : ""}</small>` : "";

  /* ── LZ4-Pakete (imgjob_lz4.inc, lz4pack.c, 12.10.2026) ─────────────
     Zwei Zeilen im Fenster: „LZ4-Pakete“ (packen, oder bei einem gepackten Spiel prüfen) und „Zurück zu losen Dateien“.
     Der Auftrag läuft im Platz der Abbild-Aufträge (apr.ij). Das Einstellungsfenster (view „lz4set“) fragt Stärke, Auswahl
     und was mit den Originalen geschieht; die Auswahl wird vorab berechnet (/api/v1/library/lz4/plan). */
  const AL_LEVELS = [
    [9, "Stufe 9 · ausgewogen (empfohlen)", "LZ4 HC. Gute Packung, das Packen dauert eine Weile. Beim Spielen kostet das Entpacken kaum etwas."],
    [3, "Stufe 3 · schnell", "LZ4 Fast. Packt viel schneller, spart aber weniger Platz."],
    [12, "Stufe 12 · am kleinsten", "LZ4 HC, am langsamsten. Spart am meisten."],
  ];

  /* zstd (06.11.2026, zstdpack.c): Stufe 1 bis 22; vier Anker genügen, die Vorgabe ist die von ps5-dump-forge */
  const ZST_LEVELS = [
    [5, "Stufe 5 · ausgewogen (empfohlen)", "zstd. Gute Packung, packt zügig. Beim Spielen kostet das Entpacken wenig."],
    [1, "Stufe 1 · am schnellsten", "zstd. Packt am schnellsten, spart aber am wenigsten Platz."],
    [9, "Stufe 9 · kleiner", "zstd. Spart mehr Platz, das Packen dauert deutlich länger."],
    [19, "Stufe 19 · am kleinsten", "zstd, am langsamsten. Spart am meisten; bei großen Spielen dauert das Packen sehr lange."],
  ];

  /* Was „Pakete prüfen“ außer den Paketen gerichtet hat (imgjob_lz4.inc, nach LZ4 Compression 1.4.3): jede Angabe ein eigener
     Satz, damit jeder übersetzt wird. */
  const aprLz4Repairs = (j) => {
    const out = [];
    if (j.lz4_apr_fixed) out.push(`<small>Die APR-EMU-Datei, die Pakete liest (0.4.2.1 test-pack), ist wieder eingebaut.</small>`);
    if (j.lz4_restored) out.push(`<small>${num(j.lz4_restored)} Datei(en), die die PS5 auf der Platte sucht, aus den Paketen zurückgeholt.</small>`);
    if (j.lz4_modes) out.push(`<small>Rechte von ${num(j.lz4_modes)} Dateien und Ordnern auf 0777 gesetzt.</small>`);
    return (out.length ? `<small><b>Repariert:</b></small>${out.join("")}` : "") + (j.note ? `<p class="cp-warn">${esc(j.note)}</p>` : "");
  };

  const aprLz4Rows = (z, ij, mine, anyRunning) => {
    if (!z || !z.ok) return "";
    const run = !!(mine && ij && ij.active && /^lz4/.test(ij.kind));
    const lk = mine && ij && !ij.active && /^lz4/.test(ij.kind) && ij.state !== "idle" ? ij : null;
    let result = "";
    if (lk) {
      /* was der Auftrag dazu sagt (Signieren, Rechte): jeder Teil für sich, damit er übersetzt wird; beim Packen im Ordner fehlte es ganz (Prüfrunde 16.12.2026) */
      const noted = lk.note ? String(lk.note).split(" · ").map((s) => `<p class="cp-warn">${esc(s)}</p>`).join("") : "";
      if (lk.state === "done") {
        result = lk.kind === "lz4verify" ? `<p class="cp-ok">✓ Alle Pakete gelesen: ${num(lk.lz4_packed)} Dateien in Ordnung.</p>${aprLz4Repairs(lk)}`
          : lk.kind === "lz4unpack" ? `<p class="cp-ok">✓ Entpackt: ${num(lk.lz4_packed)} Dateien, jede mit den Paketen verglichen.</p>`
          : lk.kind === "lz4finish" ? `<p class="cp-ok">✓ Originale entfernt: ${num(lk.lz4_packed)} Dateien, ${bytes(lk.lz4_logical)} frei geworden.</p>
              <small>Jede Datei wurde vorher Byte für Byte mit den Paketen verglichen.</small>${noted}`
          : lk.kind === "lz4copy" ? `<p class="cp-ok">✓ Fertig: ${num(lk.lz4_packed)} Dateien gepackt, ${bytes(lk.lz4_logical)} → ${bytes(lk.lz4_stored)}.</p>
              <small>Das gepackte Spiel liegt in:</small><small><code>${esc(lk.dest || "")}</code></small><small>Das Original blieb unberührt.</small>${noted}`
          : `<p class="cp-ok">✓ Gepackt: ${num(lk.lz4_packed)} Dateien, ${bytes(lk.lz4_logical)} → ${bytes(lk.lz4_stored)}.</p>
              <small>Jede Datei wurde Byte für Byte mit dem Original verglichen, bevor das Original entfernt wurde.</small>${noted}`;
      } else if (lk.state === "cancelled") {
        /* Die Konsole sagt dazu, was sie aufgeräumt hat oder was liegen blieb („… das Entfernen der Originale ist unterbrochen worden …“): das geht vor. „Das Spiel ist
           wie vorher“ stand auch dann da, wenn schon Originale entfernt waren (Prüfung 16.12.2026). Teile an „ · “ getrennt, damit jeder übersetzt wird. */
        const said = String(lk.error || "").split(" · ").filter((s) => s && s !== "Abgebrochen.");
        result = said.length ? `<small>Abgebrochen.</small>${said.map((s) => `<p class="cp-warn">${esc(s)}</p>`).join("")}`
          : `<small>${lk.kind === "lz4unpack" ? "Abgebrochen. Die Pakete sind noch da." : lk.kind === "lz4verify" || lk.kind === "lz4finish" ? "Abgebrochen." : "Abgebrochen. Das Spiel ist wie vorher."}</small>`;
      }
      else result = `<p class="cp-err">✗ ${esc(lk.error || "Das ging nicht.")}</p>`;
    }
    const prog = run ? aprProgress(ij) : "";
    /* LZ4 und zstd sind zwei getrennte Zeilen mit eigener Überschrift, eigenem Text und eigenem Knopf (10.11.2026): in einer Zeile
       sah es aus, als gehöre das eine zum anderen. */
    const lz4Text = `<small>Packt die Spieldaten in LZ4-Pakete (<code>ampr_assets-*.pak</code>). APR-EMU liest sie beim Spielen und entpackt jeden Block erst, wenn das Spiel ihn braucht. Das Spiel belegt danach weniger Platz.</small>`;
    const zstText = `<small>Packt die Spieldaten in zstd-Pakete (<code>ampr_zstd-*.pak</code>): Die liest nur AMPR EMU NG; gepackt wird das ganze Spiel außer den Systemdateien, das spart meist mehr Platz.</small>`;
    /* geht es nicht: der Grund steht bei LZ4, beim zstd-Knopf als Hinweis */
    const offRows = (why, state) => `<div class="apr-row"><div><b>LZ4-Asset-Packs</b>
          ${lz4Text}${state}
          <small class="cp-why">${esc(why)}</small></div>
          <button type="button" class="btn" disabled>Mit LZ4 packen …</button></div>
        <div class="apr-row"><div><b>zstd-Asset-Packs</b>
          ${zstText}</div>
          <button type="button" class="btn" disabled title="${esc(why)}">Mit zstd packen …</button></div>`;
    if (!z.can) return offRows(z.why || "Für dieses Spiel geht das nicht.", "");
    /* Kann dieses Spiel Asset-Packs überhaupt nutzen? Die gängigen Werkzeuge prüfen, ob eboot.bin oder sce_module libSceAmpr
       einbinden; ohne das gibt es nur die ffpfsc-Komprimierung. Dasselbe tut die App (ampr_import: 1 ja, 0 nein, -1 nicht lesbar). */
    if (z.ampr_import === 0 && !z.packed)
      return offRows("Dieses Spiel bindet libSceAmpr weder in eboot.bin noch in sce_module ein. Es würde seine Dateien in den Paketen nicht wiederfinden. Für solche Spiele gibt es nur die Komprimierung zu einem .ffpfsc-Abbild (Knopf „Konvertieren“).",
        `<span class="apr-state no">✗ lädt libSceAmpr nicht selbst</span>`);
    const fit = (z.ampr_import === 1 ? `<span class="apr-state ok">✓ lädt libSceAmpr selbst</span>`
      : z.ampr_import === -1 ? `<span class="apr-state no">? nicht zu erkennen, ob es libSceAmpr lädt</span>` : "")
      + (z.suggest ? ` <span class="apr-state ok">${esc(`✓ getestetes Profil: ${z.suggest.label}`)}</span>` : "");
    const guide = `<details class="apr-guide"><summary>So geht es Schritt für Schritt</summary>
        <ol>
          <li><b>APR-EMU einbauen:</b> <span>Unten bei „APR-EMU im Spiel“ die Version 0.4.2.1 test-pack wählen.</span></li>
          <li><b>Ungepackt testen:</b> <span>Das Spiel einmal starten und ein Stück spielen. Läuft es so nicht, läuft es auch gepackt nie.</span></li>
          <li><b>Packen:</b> <span>„Mit LZ4 packen …“, Stufe 9 und „Automatisch“ sind ein guter Anfang. Gibt es für das Spiel ein getestetes Profil, ist es schon gewählt.</span></li>
          <li><b>Wieder starten:</b> <span>Erst wenn das gepackte Spiel läuft, ist das Original entbehrlich. Läuft es nicht, bringt „LZ4 entpacken“ alles zurück.</span></li>
        </ol>
        <small>Ausführlich im Handbuch, Kapitel „LZ4-Asset-Packs“.</small></details>`;
    const cancel = `<button type="button" class="btn" data-apr-imgcancel>Abbrechen</button>`;
    const runWhy = anyRunning ? "Es läuft schon ein Vorgang." : "";
    if (z.packed) {
      const pk = z.pack || {};
      const zst = pk.kind === "zstd";
      const pct = pk.logical_bytes ? Math.round(pk.stored_bytes * 100 / pk.logical_bytes) : 0;
      const lc = z.last_check;
      const lastLine = lc ? `<small>Letzte Prüfung: ${esc(hvWhen(lc.when))} · ${num(lc.files)} Dateien, ${lc.bytewise ? "jede Datei Byte für Byte gleich" : "alle Blöcke gelesen und geprüft"}.</small>` : "";
      const need = pk.unpack_need || (pk.logical_bytes || 0) + 268435456;      /* die App rechnet ab, was schon lose daliegt */
      const room = z.free_bytes >= need;
      const unWhy = anyRunning ? "Es läuft schon ein Vorgang." : !room ? `Zum Entpacken fehlt Platz: nötig sind ${bytes(need)}, frei sind ${bytes(z.free_bytes)}.` : "";
      return `<div class="apr-row"><div><b>${zst ? "zstd-Asset-Packs" : "LZ4-Asset-Packs"}</b>
          ${zst ? `<small>Das Spiel liegt in zstd-Paketen. Es läuft nur mit AMPR EMU NG, das sie liest. Starte es jetzt: läuft es nicht, bringt „zstd entpacken“ alles zurück.</small>`
                : `<small>Das Spiel liegt in LZ4-Paketen. Es läuft nur mit einer APR-EMU-Version, die Pakete liest („pack“). Starte es jetzt: läuft es nicht, bringt „LZ4 entpacken“ alles zurück.</small>`}
          <span class="apr-state ok">✓ gepackt · ${bytes(pk.logical_bytes)} → ${bytes(pk.stored_bytes)} (${pct} %)</span>${zst && pk.level ? ` <span class="apr-state ok">${esc(`zstd Stufe ${pk.level}`)}</span>` : ""}
          ${(z.start_problems || []).map((t) => `<p class="cp-warn">${esc(t)}</p>`).join("")}
          ${lastLine}${prog}${result}</div>
          ${run ? cancel : `<button type="button" class="btn primary" data-apr-lz4="verify" ${anyRunning ? "disabled" : ""}>Pakete prüfen</button>`}</div>
        ${pk.originals_left ? `<div class="apr-row"><div><b>Die Originale sind noch da</b>
          <small>Das Packen wurde vor dem Ende unterbrochen: Neben den Paketen liegen noch Originaldateien und belegen Platz. „Originale entfernen“ vergleicht jede zuerst Byte für Byte mit den Paketen; weicht eine ab, bleibt alles liegen.</small></div>
          <button type="button" class="btn danger" data-apr-lz4="finish" ${anyRunning ? "disabled" : ""}>Originale entfernen …</button></div>` : ""}
        <div class="apr-row"><div><b>Zurück zu losen Dateien</b>
          <small>Entpackt die Pakete wieder in den Spielordner und prüft jede Datei. Danach lassen sich Index und APR-EMU-Version wieder ändern.</small>
          ${unWhy && !anyRunning ? `<small class="cp-why">${esc(unWhy)}</small>` : ""}</div>
          <button type="button" class="btn" data-apr-lz4="unpack" ${unWhy ? "disabled" : ""} ${unWhy ? `title="${esc(unWhy)}"` : ""}>${zst ? "zstd entpacken …" : "LZ4 entpacken …"}</button></div>`;
    }
    /* ein laufender oder eben beendeter Auftrag erscheint in der Zeile seines Formats */
    const jb = (run ? ij : lk) || {};
    const zj = jb.lz4_format === "zstd";
    const lzRun = run && !zj, zsRun = run && zj;
    return `<div class="apr-row"><div><b>LZ4-Asset-Packs</b>
        ${lz4Text}
        ${run ? "" : `<span class="apr-state no">nicht gepackt</span> ${fit}${guide}`}${zj ? "" : prog + result}</div>
        ${lzRun ? cancel : `<button type="button" class="btn primary" data-apr-lz4="open" ${anyRunning ? "disabled" : ""} ${runWhy ? `title="${esc(runWhy)}"` : ""}>Mit LZ4 packen …</button>`}</div>
      <div class="apr-row"><div><b>zstd-Asset-Packs</b>
        ${zstText}
        ${zj ? prog + result : ""}</div>
        ${zsRun ? cancel : `<button type="button" class="btn" data-apr-lz4="openz" ${anyRunning ? "disabled" : ""} ${runWhy ? `title="${esc(runWhy)}"` : ""}>Mit zstd packen …</button>`}</div>`;
  };

  /* Welches Profil der Auftrag bekommt: "" = automatisch, das getestete Profil, das zum Spiel passt (imgjob_lz4.inc, nach LZ4
     Compression 1.4.0), oder eins aus der Liste. */
  const lz4Key = (s) => s.mode === "auto" ? "" : s.mode === "tested" ? ((apr.lz4 && apr.lz4.suggest && apr.lz4.suggest.id) || "") : s.profile;

  /* die Auswahl vorab berechnen (der AMPR-Index des Spiels wird gelesen, nichts wird gepackt) */
  const aprLz4Plan = async () => {
    const s = apr.lz4s;
    if (!s) return;
    const key = lz4Key(s);
    s.planKey = key; s.plan = null; s.planErr = "";
    if (s.mode !== "auto" && !key) { aprRender(); return; }
    if (apr.lz4 && !apr.lz4.has_index) { aprRender(); return; }
    s.busy = true;
    aprRender();
    try {
      const r = await api(`/api/v1/library/lz4/plan?id=${encodeURIComponent(apr.id)}&level=${s.level}&profile=${encodeURIComponent(key)}&format=${s.fmt === "zstd" ? "zstd" : "lz4"}`);
      if (apr.lz4s !== s || s.planKey !== key) return;
      if (r.valid) s.plan = r; else s.planErr = r.error || "Die Auswahl ließ sich nicht berechnen.";
    } catch (err) { if (apr.lz4s === s && s.planKey === key) s.planErr = err.message; }
    if (apr.lz4s === s && s.planKey === key) { s.busy = false; if (apr.view === "lz4set") aprRender(); }
  };

  /* ── Optimierung per Mitschnitt und Spiel-Plugins (trace.c, plugins.c, 13.10.2026) ───────────────
     Mitschnitt: die Debug-APR-EMU liegt in fakelib2 des Spiels, das Spiel schreibt /app0/ampr_commands.bin; die App sammelt
     jede Sitzung ein und baut daraus ein Profil für genau dieses Spiel (Ordner LZ4_Profile), das beim Packen unter „Eigenes
     Profil“ zur Wahl steht. Plugins: PlayGo-Stub und DLC-Module (dlc_emu) in fakelib, auf dem neuesten Stand gehalten. */
  const aprTraceRow = (t, ij, anyRunning) => {
    if (!t || !t.ok) return "";
    if (!t.can) return t.why && !/^Nur für Spiele/.test(t.why) ? `<div class="apr-row"><div><b>Optimierung per Mitschnitt</b>
        <small>Das Spiel einmal spielen, die App liest mit, wie es seine Dateien liest, und baut daraus ein Profil für genau dieses Spiel.</small>
        <small class="cp-why">${esc(t.why)}</small></div><button type="button" class="btn" disabled>Mitschnitt starten</button></div>` : "";
    const run = anyRunning || t.busy ? "Es läuft schon ein Vorgang." : "";
    let chip, btns;
    if (!t.enabled) {
      chip = `<span class="apr-state no">Mitschnitt aus</span>`;
      btns = `<button type="button" class="btn primary" data-apr-trace="start" ${run ? "disabled" : ""}>Mitschnitt starten</button>`;
    } else {
      chip = `<span class="apr-state ok">● Mitschnitt läuft</span>`;
      const play = t.game_running ? "Das Spiel läuft noch. Beende es normal, dann kannst du die Sitzung einsammeln." : "";
      btns = `<div class="apr-btnstack">
          <button type="button" class="btn primary" data-apr-trace="collect" ${run || t.game_running || !t.journal_new ? "disabled" : ""} ${play ? `title="${esc(play)}"` : ""}>Sitzung einsammeln</button>
          <button type="button" class="btn" data-apr-trace="generate" ${run || !t.sessions ? "disabled" : ""}>Profil erzeugen</button>
          <button type="button" class="btn ghost" data-apr-trace="stop" ${run || t.game_running ? "disabled" : ""}>Mitschnitt beenden</button></div>`;
    }
    const sess = t.sessions ? `<span class="apr-state ok">${num(t.sessions)} ${t.sessions === 1 ? "Sitzung gesammelt" : "Sitzungen gesammelt"}</span>` : "";
    const prof = t.profile ? `<small>Profil gespeichert: <code>${esc(t.profile)}</code>. Beim Packen unter „Eigenes Profil“ wählen.</small>` : "";
    const how = t.enabled ? `<small>Starte das Spiel, spiele ein Stück (Menü, ein Level, Spielstand laden) und beende es normal. Dann „Sitzung einsammeln“. Mehrere Sitzungen ergeben ein besseres Profil.</small>
        <small class="cp-why">Der Debug-Bau ist langsamer. Beende den Mitschnitt, wenn das Profil fertig ist.</small>`
      : `<small>Spiele das Spiel einmal mit der Debug-APR-EMU. Die App liest mit, wie es seine Dateien liest, und baut daraus ein Profil für genau dieses Spiel. Das ist zuverlässiger als „Automatisch“.</small>`;
    const busy = t.busy ? `<p class="muted">${esc(t.phase || "Läuft")} …</p>` : "";
    const msg = !t.busy && t.msg ? `<p class="${t.msg_err ? "cp-err" : "cp-ok"}">${t.msg_err ? "✗" : "✓"} ${esc(t.msg)}</p>` : "";
    return `<div class="apr-row"><div><b>Optimierung per Mitschnitt</b>${how}${chip} ${sess}${prof}${busy}${msg}</div>${btns}</div>`;
  };

  /* The result of "Aktualisieren" as sentences, each in an element of its own so that each is translated (the console sends the numbers). */
  const aprPlugMsg = (pl) => {
    const d = pl.detail;
    if (!d) return esc(pl.msg);
    const out = [];
    if (d.written) out.push(`<span>${num(d.written)} Datei(en) aktualisiert:</span> <span>${esc(d.names || "")}.</span>`);
    if (d.fixed) out.push(`<span>Ausführungsrecht bei ${num(d.fixed)} Datei(en) gesetzt.</span>`);
    if (d.unknown) out.push(`<span>${num(d.unknown)} Datei(en) in unbekannter Fassung blieben unverändert.</span>`);
    if (!out.length) out.push(`<span>Alles schon aktuell.</span>`);
    return out.join(" ");
  };

  const aprPlugRow = (pl, anyRunning) => {
    if (!pl || !pl.ok) return "";
    /* faulty: a build known to crash the game (dlc_emu 0.3 without log, plugins.c); "Aktualisieren" replaces it */
    const names = { current: "aktuell", older: "älter", faulty: "fehlerhafte Fassung, bitte ersetzen", missing: "fehlt", unknown: "unbekannte Fassung", not_needed: "nicht nötig", noexec: "Ausführungsrecht fehlt" };
    /* one chip per project (dlc_emu is three files): the state of the worst file */
    const rank = { current: 0, noexec: 1, older: 2, unknown: 3, missing: 4, faulty: 5 };
    const byProj = {};
    for (const f of (pl.files || [])) {
      if (f.state === "not_needed") continue;
      const g = byProj[f.project] || (byProj[f.project] = { project: f.project, state: "current", n: 0 });
      g.n++;
      if ((rank[f.state] || 0) > (rank[g.state] || 0)) g.state = f.state;
    }
    const items = Object.values(byProj).map((g) =>
      `<span class="apr-state ${g.state === "current" ? "ok" : "no"}">${esc(g.project)}: ${esc(names[g.state] || g.state)}</span>`).join(" ");
    const dlc = pl.dlc && pl.dlc.present ? `<small>Im Spiel liegt eine <code>dlc_emu.ini</code> mit ${num(pl.dlc.entries)} ${pl.dlc.entries === 1 ? "DLC-Eintrag" : "DLC-Einträgen"}.</small>` : "";
    const todo = pl.state === "update" || pl.state === "missing";
    if (!pl.can) return pl.why && !/^Nur für Spiele/.test(pl.why) ? `<div class="apr-row"><div><b>Spiel-Plugins</b>
        <small>Hält die Ersatzmodule von drakmor in <code>fakelib</code> auf dem neuesten Stand: den PlayGo-Stub, wenn das Spiel PlayGo nutzt, und die DLC-Module, wenn eine <code>dlc_emu.ini</code> im Spiel liegt.</small>
        <small class="cp-why">${esc(pl.why)}</small></div><button type="button" class="btn" disabled>Prüfen</button></div>` : "";
    return `<div class="apr-row"><div><b>Spiel-Plugins</b>
        <small>Hält die Ersatzmodule von drakmor in <code>fakelib</code> auf dem neuesten Stand: den PlayGo-Stub, wenn das Spiel PlayGo nutzt, und die DLC-Module, wenn eine <code>dlc_emu.ini</code> im Spiel liegt.</small>
        ${items || `<span class="apr-state no">dieses Spiel braucht keine</span>`}${dlc}
        ${pl.msg ? `<p class="${pl.msgErr ? "cp-err" : "cp-ok"}">${pl.msgErr ? "✗" : "✓"} ${aprPlugMsg(pl)}</p>` : ""}</div>
        <button type="button" class="btn${todo ? " primary" : ""}" data-apr-plug="apply" ${anyRunning || !items ? "disabled" : ""}>${todo ? "Aktualisieren" : "Prüfen"}</button></div>`;
  };

  /* The same for packing: into a new folder the executables are written as FSELF, in the game folder they stay as they are. */
  const aprUnsigned = (pl, copy, zs, sign) => {
    const u = pl && pl.unsigned_exec;
    if (!u || (!u.count && !u.refused)) return "";
    return (u.count ? (zs
        ? `<p class="cp-why">${num(u.count)} Programmdateien dieses Spiels sind nicht signiert (einfache ELF-Dateien, die die Konsole nicht startet). Beim Packen mit zstd lassen sie sich im Spielordner durch FSELF-Fassungen ersetzen.</p>
           <label class="cp-check"><input type="checkbox" id="lz4-sign" ${sign ? "checked" : ""}>
             <span>Programmdateien als FSELF signieren (ersetzt die Dateien im Spielordner)</span></label>`
        : copy
        ? `<p class="muted">${num(u.count)} Programmdateien dieses Spiels sind nicht signiert (einfache ELF-Dateien, die die Konsole nicht startet). Im neuen Ordner stehen sie als FSELF; das Original bleibt, wie es ist.</p>`
        : `<p class="cp-why">${num(u.count)} Programmdateien dieses Spiels sind nicht signiert (einfache ELF-Dateien, die die Konsole nicht startet). Beim Packen im Spielordner bleiben sie, wie sie sind. Wähle den neuen Ordner daneben, dann stehen sie dort als FSELF.</p>`) : "")
      + (u.refused ? `<p class="cp-why">${num(u.refused)} Programmdateien sind nicht signiert und ließen sich nicht signieren (ungewöhnlicher Aufbau). Sie bleiben, wie sie sind; das Spiel startet damit womöglich nicht.</p>` : "");
  };

  const aprRenderLz4Set = (body) => {
    const z = apr.lz4, s = apr.lz4s;
    cp.view = "aplz4set";
    const zs = !!(s && s.fmt === "zstd");
    txt("#cp-title", `${zs ? "zstd" : "LZ4"}-Asset-Packs – ${apr.info ? apr.info.name : ""}`);
    if (!z || !s) { body.innerHTML = `<p class="muted">wird gelesen …</p>`; return; }
    const levels = (zs ? ZST_LEVELS : AL_LEVELS).map(([v, t, d]) => `<label class="cp-choice">
        <input type="radio" name="lz4-level" value="${v}" ${s.level === v ? "checked" : ""}>
        <span class="cp-choice-text"><b>${esc(t)}</b><span class="muted">${esc(d)}</span></span></label>`).join("");
    const profs = z.profiles || [];
    const profSel = s.mode !== "toml" ? "" : (profs.length
      ? `<div class="apr-prof"><select id="lz4-prof">${profs.map((x) => `<option value="${esc(x.id)}" ${s.profile === x.id ? "selected" : ""}>${x.where === "builtin" ? esc(`${x.name} – mitgeliefert, getestet`) : esc(x.name) + (x.where !== "app" ? ` (${esc(x.where)})` : "")}</option>`).join("")}</select></div>`
      : `<p class="muted">Noch kein Profil da. Lege eine <code>.toml</code>-Datei in den Ordner <code>/data/PS5-Cooling-Center/LZ4_Profile</code> oder in den Ordner <code>LZ4_Profile</code> auf einem USB-Laufwerk.</p>`)
      + `<p class="apr-add"><button type="button" class="btn ghost" data-apr-lz4-add>Profil hinzufügen …</button>
          <input type="file" id="apr-lz4-prof" accept=".toml" hidden><span class="muted" id="apr-lz4-up">${esc(s.upNote || "")}</span></p>`;
    let est = "";
    if (!z.has_index) est = `<p class="muted">Der AMPR-Index des Spiels wird zuerst gebaut.</p>`;
    else if (s.busy) est = `<p class="muted">wird berechnet …</p>`;
    else if (s.planErr) est = `<p class="cp-err">${esc(s.planErr)}</p>`;
    else if (s.plan) {
      const pl = s.plan, need = pl.pack_bytes / 2 + 268435456 + (s.copy ? pl.loose_bytes : 0);
      /* Dauer nach exFAT2AMPR 1.104 (V-10): gemessen auf dieser Konsole, sonst eine erste Schätzung */
      const estDur = (s) => duration(Math.max(60, s));                  /* nie „0 Min.“ */
      const dur = pl.est_s > 0 ? `<p class="muted apr-est">${pl.est_learned
          ? `Dauer: etwa ${estDur(pl.est_s)} für Packen und Prüfen, gerechnet mit der Geschwindigkeit, die diese Konsole beim letzten Packen hatte.`
          : `Dauer: etwa ${estDur(pl.est_s)} für Packen und Prüfen (erste Schätzung; nach dem ersten Packen rechnet die App mit der Geschwindigkeit dieser Konsole).`}`
          + (pl.est9_s > 0 ? ` ${`Mit Stufe 9 wären es etwa ${estDur(pl.est9_s)}; die Stufen 10 bis 12 sparen gegenüber Stufe 9 meist weniger als ein Prozent Platz.`}` : "") + `</p>` : "";
      est = `<p class="muted apr-est">${`Gepackt werden ${num(pl.pack_files)} Dateien (${bytes(pl.pack_bytes)}), ${num(pl.loose_files)} bleiben lose (${bytes(pl.loose_bytes)}).`}</p>` + dur
        + (z.free_bytes < need ? `<p class="cp-why">${`Das könnte knapp werden: frei sind ${bytes(z.free_bytes)}, die App rechnet für diese Auswahl mit etwa ${bytes(need)}.`}</p>` : "");
    }
    const base = (z.path || "").split("/").pop();
    const noGo = (!zs && s.mode !== "auto" && !lz4Key(s)) || s.busy || !!s.planErr || !s.tested;
    const sg = z.suggest;
    const sgHow = !sg ? "" : sg.how === "engine" ? (sg.engine === "unity" ? "Passt über den Aufbau der Dateien: Das Spiel nutzt die Unity-Engine." : "Passt über den Aufbau der Dateien: Das Spiel nutzt die Engine von Insomniac.")
      : sg.how === "title" ? "Passt über die Titel-ID: für genau dieses Spiel gemacht." : "Passt über den Namen des Spiels.";
    const tested = sg ? `<label class="cp-choice"><input type="radio" name="lz4-mode" value="tested" ${s.mode === "tested" ? "checked" : ""}>
          <span class="cp-choice-text"><b>${z.own_profile ? esc(`Getestetes Profil: ${sg.label}`) : esc(`Getestetes Profil: ${sg.label} (empfohlen)`)}</b><span class="muted">${esc(sgHow)}</span>
          <span class="muted">${esc(`Von danthespal geschrieben und an der Konsole getestet mit ${sg.tested}. Dateien, die es nicht nennt, bleiben lose.`)}</span></span></label>` : "";
    const zstWhat = `<p class="muted">Alles außer den Systemdateien: Programme (<code>eboot.bin</code>, <code>.sprx</code>), <code>sce_sys</code>, <code>sce_module</code>, <code>fakelib</code> und leere Dateien bleiben lose, dazu ein paar Dateien, die die PS5 selbst auf der Platte sucht. AMPR EMU NG liest das ganze Spiel aus den Paketen.</p>`;
    body.innerHTML = `
      <p class="cp-src"><span class="muted">Spiel</span> <code>${esc(z.path || "")}</code></p>
      ${zs ? `<div class="cp-warn"><b>Vorher erledigen:</b> <span>Baue unter „APR-EMU im Spiel“ AMPR EMU NG ein und starte das Spiel ungepackt. Läuft es so nicht, läuft es gepackt nie.</span>
        <label class="cp-check"><input type="checkbox" id="lz4-tested" ${s.tested ? "checked" : ""}>
          <span>Ich habe das Spiel mit AMPR EMU NG ungepackt gestartet, und es lief.</span></label></div>`
      : `<div class="cp-warn"><b>Vorher erledigen:</b> <span>Baue unter „APR-EMU im Spiel“ die Version 0.4.2.1 test-pack ein und starte das Spiel ungepackt. Läuft es so nicht, läuft es gepackt nie. Behalte das Original, bis du das gepackte Spiel gestartet hast.</span>
        <label class="cp-check"><input type="checkbox" id="lz4-tested" ${s.tested ? "checked" : ""}>
          <span>Ich habe das Spiel mit APR-EMU (test-pack) ungepackt gestartet, und es lief.</span></label></div>`}
      <h4 class="cp-step">1. Wie stark packen?</h4>
      <div class="cp-list">${levels}</div>
      <h4 class="cp-step">2. Was kommt hinein?</h4>
      ${zs ? `${zstWhat}${est}` : `<div class="cp-list">
        ${tested}
        <label class="cp-choice"><input type="radio" name="lz4-mode" value="auto" ${s.mode === "auto" ? "checked" : ""}>
          <span class="cp-choice-text"><b>${sg || z.own_profile ? "Automatisch" : "Automatisch (empfohlen)"}</b><span class="muted">Spieldaten werden gepackt. Programme (<code>eboot.bin</code>, <code>.sprx</code>), <code>sce_sys</code>, Spielstände und schon komprimierte Medien bleiben lose.</span></span></label>
        <label class="cp-choice"><input type="radio" name="lz4-mode" value="toml" ${s.mode === "toml" ? "checked" : ""}>
          <span class="cp-choice-text"><b>Eigenes Profil (TOML)</b><span class="muted">Eine Packliste, z. B. aus einem Mitschnitt des Spiels oder aus der Community. Liegt sie auf der Konsole oder einem USB-Stick, wird sie dir angeboten.</span></span></label>
      </div>
      ${profSel}${est}`}
      ${zs ? "" : `<h4 class="cp-step">3. Was geschieht mit den Originalen?</h4>
      <div class="cp-list">
        <label class="cp-choice"><input type="radio" name="lz4-where" value="inplace" ${s.copy ? "" : "checked"}>
          <span class="cp-choice-text"><b>Im Spielordner packen (spart am meisten Platz)</b><span class="muted">Die Pakete entstehen im Spielordner; erst wenn jede Datei Byte für Byte geprüft ist, werden die Originale entfernt. Bei einem Fehler bleibt alles wie vorher.</span></span></label>
        <label class="cp-choice"><input type="radio" name="lz4-where" value="copy" ${s.copy ? "checked" : ""}>
          <span class="cp-choice-text"><b>${esc(`Als neuen Ordner ${base}-${zs ? "zstd" : "lz4"} daneben`)}</b><span class="muted">Das Original bleibt unberührt. Braucht Platz für das gepackte Spiel zusätzlich.</span></span></label>
      </div>`}
      ${aprUnsigned(s.plan, s.copy, zs, s.sign)}
      ${s.copy && !zs ? `<p class="cp-why">Achtung: Dann liegen zwei Ordner mit derselben Titel-ID nebeneinander. ShadowMountPlus kann sich daran verschlucken und das Spiel im Sekundentakt umhängen. Verschiebe das Original vorher aus dem Suchpfad (zum Beispiel auf einen USB-Stick).</p>` : ""}
      ${zs ? `<div class="cp-warn"><b>⚠ Nur für Spiele, die APR-EMU nutzen.</b> Dazu legt die App <code>fakelib/libSceAmpr.sprx</code> (AMPR EMU NG) in den Spielordner; ein in zstd gepacktes Spiel läuft nur damit. Der AMPR-Index und die APR-EMU-Version lassen sich danach nicht mehr ändern, bis du es wieder entpackst.</div>
        <p class="muted">Die Originale werden entfernt, sobald jede gepackte Datei Byte für Byte mit ihrem Original verglichen ist; bei einem Fehler bleibt alles wie vorher. „zstd entpacken“ bringt alle Dateien zurück.</p>`
      : `<div class="cp-warn"><b>⚠ Nur für Spiele, die APR-EMU nutzen.</b> Dazu legt die App <code>fakelib/libSceAmpr.sprx</code> (die Version „0.4.2.1 test-pack“) in den Spielordner; ein gepacktes Spiel läuft nur damit. Der AMPR-Index und die APR-EMU-Version lassen sich danach nicht mehr ändern, bis du es wieder entpackst.</div>`}
      ${s.err ? `<p class="cp-err">${esc(s.err)}</p>` : ""}
      <p class="muted">Läuft auf der PS5 mit niedriger Priorität weiter, auch wenn du dieses Fenster schließt. Ein laufendes Spiel muss vorher beendet sein.</p>
      <div class="cp-actions">
        <button type="button" class="btn" data-apr-back>Abbrechen</button>
        <button type="button" class="btn primary" data-apr-lz4-go ${noGo ? "disabled" : ""}>Packen starten</button>
      </div>`;
  };

  document.addEventListener("change", async (e) => {
    const el = e.target;
    if (!el || cp.view !== "aplz4set" || !apr.lz4s) return;
    const s = apr.lz4s;
    if (el.id === "apr-lz4-prof") {
      const files = Array.from(el.files || []);
      el.value = "";
      for (const f of files) {
        if (!/\.toml$/i.test(f.name) || /[\\/]/.test(f.name)) { s.upNote = `„${f.name}“: Das muss eine .toml-Datei sein.`; continue; }
        if (f.size > 1048576) { s.upNote = `„${f.name}“ ist zu groß.`; continue; }
        try {
          const r = await fetch(`/api/v1/files/upload?path=${encodeURIComponent("/data/PS5-Cooling-Center/LZ4_Profile")}&name=${encodeURIComponent(f.name)}`, { method: "POST", body: f });
          const j = await r.json().catch(() => ({}));
          if (!r.ok || !j.ok) { s.upNote = `„${f.name}“: ${j.message || "HTTP " + r.status}`; continue; }
          s.upNote = `„${f.name}“ hinzugefügt.`;
          try { apr.lz4 = await api(`/api/v1/library/lz4?id=${encodeURIComponent(apr.id)}`); } catch (err) { /* die Liste bleibt, wie sie war */ }
          s.mode = "toml"; s.profile = `app:${f.name}`;
        } catch (err) { s.upNote = `„${f.name}“: ${err.message}`; }
      }
      aprRender();
      aprLz4Plan();
      return;
    }
    if (el.id === "lz4-prof") { s.profile = el.value; aprLz4Plan(); return; }
    if (el.id === "lz4-tested") s.tested = !!el.checked;
    else if (el.id === "lz4-sign") s.sign = !!el.checked;
    else if (el.name === "lz4-level") {
      s.level = +el.value;
      if (s.mode === "auto") { aprLz4Plan(); return; }                 /* die Dauer hängt an der Stufe (ein Profil nennt seine eigene) */
    }
    else if (el.name === "lz4-where") s.copy = el.value === "copy";
    else if (el.name === "lz4-mode") {
      s.mode = el.value;
      if (s.mode === "toml" && !s.profile && apr.lz4 && apr.lz4.profiles && apr.lz4.profiles.length)       /* ein eigenes zuerst, sonst ein mitgeliefertes */
        s.profile = (apr.lz4.profiles.find((x) => x.where !== "builtin") || apr.lz4.profiles[0]).id;
      aprLz4Plan();
      return;
    } else return;
    s.err = "";
    aprRender();
  });

  /* Die zwei Dateien, die ein Spiel in fakelib mitbringen kann und die dieses Fenster ersetzt: APR-EMU (libSceAmpr.sprx) und der
     PlayGo-Stub (libScePlayGo.sprx). Gleiche Regeln, anderer Ordner (AMPR_EMU, PlayGo), andere Bauarten. */
  const APR_LIBS = {
    ampr: { api: "/api/v1/ampr-emu", file: "libSceAmpr.sprx", dir: "AMPR_EMU", re: /^libSceAmpr\.sprx-\d+(\.\d+)*(-[A-Za-z0-9._-]+)?$/, example: "libSceAmpr.sprx-0.4.2.1-test-pack" },
    playgo: { api: "/api/v1/playgo", file: "libScePlayGo.sprx", dir: "PlayGo", re: /^libScePlayGo\.sprx-\d+(\.\d+)*(-[A-Za-z0-9._-]+)?$/, example: "libScePlayGo.sprx-0.5-nolog" },
  };

  /* Eine Zeile „… im Spiel“: welche Datei das Spiel lädt (amprlib.c) */
  const aprLibRow = (lib, em, j, anyRunning) => {
    if (!em || !em.ok) return "";
    const pg = lib === "playgo";
    const ins = em.installed || {};
    const emuJob = j && j.id === apr.id && j.kind === "emu" && (j.lib || "ampr") === lib;
    let chip;
    if (!ins.present) chip = `<span class="apr-state no">nicht eingebaut</span>`;
    else if (ins.known) chip = `<span class="apr-state ok">eingebaut: ${esc(ins.label)}</span>${ins.ng ? ` <span class="gm-tag ng">NG</span>` : ""}`;
    else if (ins.ng) chip = `<span class="apr-state ok"><span>eingebaut: AMPR EMU NG</span> ${esc(ins.ng_version || "")} <span>(nicht im Ordner AMPR_EMU)</span></span> <span class="gm-tag ng">NG</span>`;
    else if (ins.emu) chip = pg ? `<span class="apr-state ok">PlayGo-Stub, unbekannte Fassung (${bytes(ins.size)})</span>` : `<span class="apr-state ok">APR-EMU, unbekannte Fassung (${bytes(ins.size)})</span>`;
    else chip = pg ? `<span class="apr-state no">Datei des Spiels, kein PlayGo-Stub</span>` : `<span class="apr-state no">Datei des Spiels, kein APR-EMU</span>`;
    const notes = [];
    if (em.place === "backport") notes.push(`Ablage: Backport-Ordner <code>${esc(em.backport.dir)}/fakelib</code> – das Spiel bleibt unberührt.`);
    if (ins.has_orig) notes.push(`Die Datei, die das Spiel selbst mitbrachte, ist gesichert als <code>${APR_LIBS[lib].file}.orig</code>.`);
    if (em.fakelib2 && em.place === "game") notes.push("Im Spielordner liegt auch ein <code>fakelib2</code>: ShadowMountPlus ab 1.7beta1 liest dann nur dieses, die Datei in <code>fakelib</code> bliebe ungenutzt.");
    if (em.emus && em.emus.overrides) notes.push(`ShadowMountPlus ersetzt <code>${APR_LIBS[lib].file}</code> beim Spielstart aus <code>` + esc(em.emus.path) + "</code> (" + esc(em.emus.key || "update_emulators") + "=1): diese Datei gewinnt dann.");
    if (em.packed) notes.push("Das Spiel liegt in LZ4-Paketen: nur eine Version mit „pack“ kann sie lesen.");
    if (em.packed_zstd) notes.push("Das Spiel liegt in zstd-Paketen: nur AMPR EMU NG kann sie lesen.");
    let result = "";
    if (emuJob && !j.active && j.state === "done")
      result = `<p class="cp-ok">${j.op === "apply" ? "✓ Eingebaut." : j.op === "restore" ? "✓ Das Original ist zurück." : "✓ Entfernt."}</p>${j.note ? `<small>${esc(j.note)}</small>` : ""}${j.warn
        ? (j.warn_level === 2 ? `<div class="cp-warn"><b>⚠</b> ${esc(j.warn)}</div>` : `<small>${esc(j.warn)}</small>`) : ""}`;
    else if (emuJob && !j.active && j.state === "failed") result = `<p class="cp-err">✗ ${esc(j.error || "Das ging nicht.")}</p>`;
    const working = emuJob && j.active ? `<small>${esc(j.phase || "")}</small>` : "";
    const why = !em.can_change ? (em.why || "Für dieses Spiel geht das nicht.") : anyRunning ? "Es läuft schon ein Vorgang." : "";
    return `<div class="apr-row"><div><b>${pg ? "PlayGo im Spiel" : "APR-EMU im Spiel"}</b>
        <small>${pg
          ? `Welche PlayGo-Datei (<code>fakelib/libScePlayGo.sprx</code>) dieses Spiel lädt: den PlayGo-Stub einbauen, das Original zurückholen oder die Datei entfernen. Hilft bei Spielen, die PlayGo-Inhalte als fehlend behandeln.`
          : `Welche APR-EMU-Datei (<code>fakelib/libSceAmpr.sprx</code>) dieses Spiel lädt: eine Version wählen und einbauen, das Original zurückholen oder die Datei entfernen. Nach dem Einbau baut die App den AMPR-Index des Spiels gleich neu.`}</small>${chip}
        ${notes.map((n) => `<small>${n}</small>`).join("")}${working}${result}${!em.can_change && em.why ? `<small class="cp-why">${esc(em.why)}</small>` : ""}</div>
        <button type="button" class="btn" data-apr-emu data-lib="${lib}" ${why ? "disabled" : ""} ${why ? `title="${esc(why)}"` : ""}>${emuJob && j.active ? "Läuft …" : "Version wählen …"}</button></div>`;
  };

  /* Passen die Tabellen des Packs in AMPR EMU NG? (src/indexlimit.c, 14.11.2026) AMPR EMU NG liefert keine gepackte Datei aus, wenn die Tabellen,
     die es aus dem Pack-Index aufbaut, nicht in seinen Speicher passen: Das Spiel startet dann nicht (0.4.0: Final Fantasy XVI 49 MiB, Demon's Souls
     62 MiB; ampr-emu-ng #67, #61, #53). Die App schätzt es aus den Köpfen von ampr_zstd.index bzw. ampr_assets.index und ampr_emu.index; „knapp“ heißt:
     innerhalb von 2 MiB um die Grenze. `c` ist das Ergebnis für die neueste mitgelieferte Fassung (c.ng_version, seit 17.12.2026 0.5.4, seit 10.12.2026 0.5.3, seit 05.12.2026 0.5.2, seit 24.11.2026 0.5.1, seit 20.11.2026 0.5.0, seit 15.11.2026 0.4.1: Ansicht
     aller Dateien + Paket-Tabellen in 80 MiB Indexspeicher; die zweite mitgelieferte Fassung 0.5.3 hat dasselbe Modell). Die Schätzung für
     eine ältere Fassung (index_check_old, 0.4.0) liefert die App seit der Rückkehr zu 0.3.5 als zweiter Fassung nicht mehr. */
  const aprCheckRow = (c) => {
    if (!c) return "";
    const ver = c.ng_version || "0.4.0";
    const mib = (b) => (Math.abs(b) / 1048576).toLocaleString(LOCALE, { minimumFractionDigits: 1, maximumFractionDigits: 1 });
    const chip = c.state === "over"
      ? `<span class="apr-state bad">${esc(`zu groß · Tabellen ≈ ${mib(c.need_bytes)} MiB, es fehlen ≈ ${mib(c.headroom_bytes)} MiB`)}</span>`
      : c.state === "tight"
        ? `<span class="apr-state no">${esc(c.headroom_bytes < 0
          ? `knapp · Tabellen ≈ ${mib(c.need_bytes)} MiB, es fehlen ≈ ${mib(c.headroom_bytes)} MiB`
          : `knapp · Tabellen ≈ ${mib(c.need_bytes)} MiB, Spielraum ≈ ${mib(c.headroom_bytes)} MiB`)}</span>`
        : `<span class="apr-state ok">${esc(`passt · Tabellen ≈ ${mib(c.need_bytes)} MiB, Spielraum ≈ ${mib(c.headroom_bytes)} MiB`)}</span>`;
    const counts = c.kind === "lz4"
      ? `${num(c.files)} Dateien · ${num(c.chunks)} Chunks · ${num(c.volumes)} Pakete · Schätzung für NG ${ver}`
      : `${num(c.files)} Dateien · ${num(c.chunks)} Chunks · ${num(c.volumes)} Volumes · Schätzung für NG ${ver}`;
    const note = c.state === "over"
      ? `NG ${ver} liefert die gepackten Dateien dieses Spiels nicht aus, das Spiel startet nicht. Nach den Berichten startet es mit NG 0.3.4; sonst das Spiel mit weniger Dateien packen.`
      : c.state === "tight"
        ? "Das liegt nahe an der Grenze (Schätzung, 2 MiB Spielraum). Startet das Spiel nicht, ist wahrscheinlich dies der Grund."
        : "";
    const what = ver === "0.4.0"
      ? `Die Tabellen, die AMPR EMU NG ${ver} aus dem Pack-Index aufbaut, müssen in seinen Speicher passen (Grenze 48 MiB, abzüglich des Platzes für ampr_emu.index und 16 MiB Seitencache). Passt es nicht, liefert NG keine gepackte Datei aus und das Spiel startet nicht (ampr-emu-ng #67, #61, #53).`
      : `Die Ansicht aller Dateien und die Paket-Tabellen müssen in den Indexspeicher von 80 MiB passen (AMPR EMU NG ${ver}). Passt es nicht, liefert NG keine gepackte Datei aus und das Spiel startet nicht.`;
    return `<div class="apr-row"><div><b>Passt der Index in AMPR EMU NG?</b>
        <small>${esc(what)}</small>${chip}
        <small>${esc(counts)}</small>${note ? `<small>${esc(note)}</small>` : ""}</div></div>`;
  };

  const aprRender = () => {
    const body = $("#cp-body");
    const i = apr.info;
    if (!body || !i) return;
    if (!aprViews.includes(cp.view)) return;      /* inzwischen ist ein anderes Fenster offen (Kopieren, Konvertieren …): nicht hineinmalen (Prüfung 04.12.2026) */
    const img = apr.img || {};
    const j = apr.job, ij = apr.ij;
    const mine = ij && ij.id === apr.id;
    const ampRunning = !!(j && j.active);
    const idxRunning = ampRunning && j.kind !== "emu";
    const imgRunning = !!(ij && ij.active);
    const anyRunning = ampRunning || imgRunning;
    const fmtName = GM_FORMATS[img.format || i.format] || img.format || i.format;

    if (apr.view === "unpack") { aprRenderUnpack(body); return; }
    if (apr.view === "emu") { aprRenderEmu(body); return; }
    if (apr.view === "lz4set") { aprRenderLz4Set(body); return; }
    cp.view = "apr";
    /* LZ4 und zstd gibt es nur bei Dump-Ordnern; bei einem Abbild bleiben AMPR-Index, APR-EMU und PlayGo (10.11.2026) */
    txt("#cp-title", `${i.format === "folder" ? "LZ4-/zstd-Asset-Packs & APR-EMU" : "AMPR & APR-EMU"} – ${i.name}`);

    /* AMPR-Index */
    const state = i.has_index
      ? `<span class="apr-state ok">vorhanden · ${num(i.files)} Dateien${i.mtime ? ` · ${esc(new Date(i.mtime * 1000).toLocaleDateString(LOCALE))}` : ""}</span>`
      : `<span class="apr-state no">noch keiner</span>`;
    const lastAmpr = j && !j.active && j.id === apr.id && j.state !== "idle" && j.kind !== "emu"
      ? (j.state === "done" ? `<p class="cp-ok">✓ Gebaut: ${num(j.files)} Dateien${j.collisions ? ` (${num(j.collisions)} Namen, die sich nur in Groß-/Kleinschreibung unterscheiden, einmal genommen)` : ""}.</p>${j.note ? `<small>${esc(j.note)}</small>` : ""}`
                            : `<p class="cp-err">✗ ${esc(j.error || "Fehlgeschlagen.")}</p>`) : "";
    const ampr = `<div class="apr-row"><div><b>AMPR-Index</b>
        <small>Die Liste aller Dateien des Spiels, die APR-EMU zum Finden braucht (<code>ampr_emu.index</code>).
          Neu bauen, wenn Dateien dazukamen oder sich geändert haben.</small>${state}
        ${idxRunning ? `<small>${esc(j.phase || "")}</small>` : ""}${lastAmpr}</div>
        <button type="button" class="btn${i.can_build ? " primary" : ""}" data-apr-build ${i.can_build && !anyRunning ? "" : "disabled"}
          ${i.why ? `title="${esc(i.why)}"` : ""}>${idxRunning ? "Wird gebaut …" : i.has_index ? "Neu bauen" : "Bauen"}</button></div>
      ${i.why ? `<p class="muted apr-note">${esc(i.why)}</p>` : `<p class="muted apr-note">Ein alter Index bleibt als
        <code>ampr_emu.index.bak</code> <span>liegen.</span> ${i.format === "folder" ? ""
          : i.index_place === "backport"
            ? `<span>Der Index kommt in den Backport-Ordner</span> <code>${esc(i.backport_dir || "")}</code>; <span>ShadowMountPlus legt ihn beim Spielstart über das Abbild. Das Abbild wird dafür nur zum Lesen eingehängt.</span>`
            : "<span>Der Index wird direkt in die Abbilddatei geschrieben; ein eingehängtes Abbild gibt ShadowMountPlus dafür kurz frei. Ist es voll oder nur lesbar, kommt der Index in den Backport-Ordner daneben.</span>"}</p>`}`;
    /* every sentence in a node of its own: glued to "liegen." it was found in no dictionary (review 08.12.2026, U-5) */

    /* APR-EMU und PlayGo im Spiel: welche libSceAmpr.sprx und libScePlayGo.sprx das Spiel lädt */
    const emuRow = aprLibRow("ampr", apr.emu, j, anyRunning) + aprLibRow("playgo", apr.pgo, j, anyRunning);

    /* Abbild prüfen / entpacken / reparieren: nur bei einem Abbild */
    let imgRows = "";
    if (img.can_check) {
      const why = anyRunning ? "Es läuft schon ein Vorgang." : "";
      /* prüfen */
      let check;
      if (mine && imgRunning && ij.kind === "check") check = aprProgress(ij);
      else {
        const lc = img.last_check;
        if (mine && !imgRunning && ij.kind === "check" && ij.state === "failed") check = `<p class="cp-err">✗ ${esc(ij.error || "Die Prüfung ist gescheitert.")}</p>`;
        else if (mine && !imgRunning && ij.kind === "check" && ij.state === "cancelled") check = `<small>Abgebrochen.</small>`;
        else check = "";
        if (lc) {
          check += lc.clean
            ? `<span class="apr-state ok">✓ in Ordnung · ${esc(hvWhen(lc.when))} · ${num(lc.files)} Dateien</span>${lc.note ? `<small>${esc(lc.note)}</small>` : ""}`
            : `<p class="cp-err apr-res">✗ ${lc.container ? esc(lc.container) : "Im Abbild wurden Fehler gefunden."}${
              lc.bad_files ? ` ${num(lc.bad_files)} ${lc.bad_files === 1 ? "Datei ist" : "Dateien sind"} betroffen:` : ""}</p>${aprBadList(lc.bad, lc.bad_files + lc.bad_dirs)}`;
        }
      }
      const checkBtn = mine && imgRunning && ij.kind === "check"
        ? `<button type="button" class="btn" data-apr-imgcancel>Abbrechen</button>`
        : `<button type="button" class="btn${img.last_check ? "" : " primary"}" data-apr-img="check" ${why ? "disabled" : ""} ${why ? `title="${esc(why)}"` : ""}>${img.last_check ? "Noch einmal prüfen" : "Prüfen"}</button>`;
      imgRows += `<div class="apr-row"><div><b>Abbild prüfen</b>
          <small>${img.format === "ffpfsc"
            ? "Liest den ganzen Container (jeden Block) und prüft die Dateien darin, ohne das Abbild einzuhängen. Findet es etwas Defektes, nennt es die betroffenen Dateien beim Namen."
            : "Liest jede Datei des Abbilds vollständig, ohne es einzuhängen. Findet es etwas Defektes, nennt es die betroffenen Dateien beim Namen."}</small>${check}</div>${checkBtn}</div>`;

      /* entpacken */
      let unpack = "";
      if (mine && imgRunning && ij.kind === "unpack") unpack = `${aprProgress(ij)}<small>Ziel: <code>${esc(ij.dest || "")}</code></small>`;
      else if (mine && ij.kind === "unpack" && ij.state === "done")
        unpack = `<p class="cp-ok">✓ Entpackt: ${num(ij.files_done)} Dateien, jede nach dem Schreiben zurückgelesen und geprüft.</p>
          <small>Ziel: <code>${esc(ij.dest || "")}</code></small>
          <small>Das Spiel liegt jetzt zweimal vor (Abbild und Ordner). ShadowMountPlus findet den Ordner bei seinem nächsten Durchlauf; lösche das Abbild erst, wenn der Ordner startet.</small>`;
      else if (mine && ij.kind === "unpack" && ij.state === "failed") unpack = `<p class="cp-err">✗ ${esc(ij.error || "Das Entpacken ist gescheitert.")}</p><small>Der unfertige Ordner wurde wieder entfernt.</small>`;
      else if (mine && ij.kind === "unpack" && ij.state === "cancelled") unpack = `<small>Abgebrochen. Der unfertige Ordner wurde wieder entfernt.</small>`;
      const unpackBtn = mine && imgRunning && ij.kind === "unpack"
        ? `<button type="button" class="btn" data-apr-imgcancel>Abbrechen</button>`
        : `<button type="button" class="btn" data-apr-unpack ${!img.can_unpack || why ? "disabled" : ""} ${!img.can_unpack ? `title="${esc(img.note || "Dieses Abbild lässt sich nicht entpacken.")}"` : why ? `title="${esc(why)}"` : ""}>Entpacken …</button>`;
      imgRows += `<div class="apr-row"><div><b>In einen Ordner entpacken</b>
          <small>Schreibt alle Dateien in einen Ordner auf einem Laufwerk deiner Wahl und prüft jede danach Byte für Byte. Das Abbild bleibt unberührt.</small>${unpack}</div>${unpackBtn}</div>`;

      /* reparieren: nur ein komprimiertes Abbild */
      if (img.format === "ffpfsc" || (img.repair && img.repair.state !== "na")) {
        const rp = img.repair || { state: "na" };
        let chip, rbtn;
        if (mine && imgRunning && ij.kind === "repair") { chip = aprProgress(ij); rbtn = `<button type="button" class="btn" disabled>Läuft …</button>`; }
        else {
          chip = rp.state === "fixable" ? `<span class="apr-state no">Größe stimmt nicht: ${bytes(rp.actual)} statt ${bytes(rp.declared)}</span>`
               : rp.state === "broken" ? `<span class="apr-state no">nicht reparierbar</span><small>${esc(rp.why || "")}</small>`
               : `<span class="apr-state ok">nichts zu reparieren</span>`;
          if (mine && !imgRunning && ij.kind === "repair") {
            /* the engine keeps the last result: it is only the truth while the image is as it was left */
            if (ij.state === "done" && rp.state === "fine") chip = ij.fixed_from === ij.fixed_to ? `<span class="apr-state ok">nichts zu reparieren</span>`
              : `<p class="cp-ok">✓ Repariert: Größe von ${bytes(ij.fixed_from)} auf ${bytes(ij.fixed_to)}, danach den Container noch einmal ganz geprüft.</p>`;
            else if (ij.state === "failed") chip = `<p class="cp-err">✗ ${esc(ij.error || "Die Reparatur ist gescheitert.")}</p>`;
          }
          rbtn = `<button type="button" class="btn${rp.state === "fixable" ? " primary" : ""}" data-apr-img="repair" ${rp.state === "fixable" && !anyRunning ? "" : "disabled"}>Reparieren</button>`;
        }
        imgRows += `<div class="apr-row"><div><b>Reparieren</b>
            <small>Nur, wo es sicher geht: stimmt die Größe der Datei nicht mit dem Kopf des Abbilds überein (Daten vollständig, überzählige Bytes leer), setzt die App sie richtig. Defekte Blöcke lassen sich ohne Original nicht wiederherstellen.</small>${chip}</div>${rbtn}</div>`;
      }
    } else if (img.why || img.note) {
      imgRows = `<p class="muted apr-note">${esc(img.why || img.note)}</p>`;
    }

    paintJob(body, `
      <p class="muted" style="margin:0 0 14px">${esc(fmtName)}${img.image_bytes ? ` · ${bytes(img.image_bytes)}` : ""}</p>
      ${ampr}${aprCheckRow(i.index_check)}${aprLz4Rows(apr.lz4, ij, mine, anyRunning)}${aprTraceRow(apr.trace, ij, anyRunning)}${emuRow}${aprPlugRow(apr.plug, anyRunning)}${imgRows}`,
      `<button type="button" class="btn" data-cp="close">${anyRunning ? "Im Hintergrund weiter" : "Schließen"}</button>`);
  };

  /* Version wählen (amprlib.c): die Dateien im Ordner /data/PS5-Cooling-Center/AMPR_EMU oder …/PlayGo (ein Teil ist in der App mitgeliefert),
     in der Reihenfolge „neueste zuerst“. Gesichert wird nur die Datei, die das Spiel selbst mitbrachte. */
  const aprRenderEmu = (body) => {
    const L = APR_LIBS[apr.lib] || APR_LIBS.ampr, pg = apr.lib === "playgo";
    const em = pg ? apr.pgo : apr.emu, v = apr.vers;
    cp.view = "apremu";
    txt("#cp-title", pg ? `PlayGo-Version – ${apr.info ? apr.info.name : ""}` : `APR-EMU-Version – ${apr.info ? apr.info.name : ""}`);
    if (apr.emuErr && !v) {
      body.innerHTML = `<p class="cp-err">${esc(apr.emuErr)}</p>
        <div class="cp-actions"><button type="button" class="btn" data-apr-back>Zurück</button></div>`;
      return;
    }
    if (!v || !em) { body.innerHTML = `<p class="muted">wird gelesen …</p>`; return; }
    const ins = em.installed || {};
    const sel = v.versions.find((x) => x.name === apr.emuSel);
    /* Drei Gruppen mit eigenem Titel (nur bei der APR-EMU; PlayGo hat eine Liste ohne Titel): AMPR EMU NG von quer3q (alle NG-Fassungen, auch spätere),
       AMPR EMU von drakmor (die übrigen) und die Fassungen nur für LZ4-Pakete (test-pack, test-debug-pack) als „LZ4 Asset Pack Version“. */
    const lz4Only = (x) => !pg && x.pack && !x.ng;
    const ngOnly = (x) => !pg && !!x.ng;
    const row = (x) => {
      const off = !x.valid;
      const packBlock = (em.packed && !x.pack) || (em.packed_zstd && !x.ng);
      const folder = x.stored ? (pg ? "im Ordner PlayGo" : "im Ordner AMPR_EMU") : "in der App, noch nicht im Ordner";
      return `<button type="button" class="cp-choice apr-drive${apr.emuSel === x.name ? " on" : ""}${off || packBlock ? " off" : ""}" data-apr-emu-pick="${esc(x.name)}" ${off || packBlock ? "disabled" : ""}>
          <span class="cp-choice-text"><b>${esc(x.label)}</b>
            ${x.ng || x.pack || x.debug || x.bundled ? `<span class="apr-tags">${x.ng ? `<span class="gm-tag ng">NG</span>` : ""}${x.pack ? `<span class="gm-tag ampr">LZ4</span>` : ""}${x.ng ? `<span class="gm-tag ampr">ZSTD</span>` : ""}${x.debug ? `<span class="gm-tag bp">mit Protokoll</span>` : ""}${x.bundled ? `<span class="gm-tag fmt">mitgeliefert</span>` : ""}</span>` : ""}
            <span class="muted"><span>${bytes(x.size)}</span> · ${x.ng ? `<span>AMPR EMU NG (quer3q)</span> · ` : ""}${pg ? "" : `<span>${x.pack ? (x.ng ? "kann LZ4- und zstd-Pakete lesen" : "kann LZ4-Pakete lesen") : "ohne Paketunterstützung"}</span> · `}<span>${folder}</span>${ins.sha256 && ins.sha256 === x.sha256 ? ` · <b>so eingebaut</b>` : ""}</span>
            ${off ? `<span class="cp-why">${pg ? "kein gültiger PlayGo-Stub" : "keine gültige APR-EMU-Datei"}</span>` : packBlock ? `<span class="cp-why">${em.packed_zstd ? "Das Spiel liegt in zstd-Paketen: diese Version kann sie nicht lesen." : "Das Spiel liegt in LZ4-Paketen: diese Version kann sie nicht lesen."}</span>` : ""}</span></button>`;
    };
    const ngList = v.versions.filter(ngOnly).map(row).join("");
    const list = v.versions.filter((x) => !lz4Only(x) && !ngOnly(x)).map(row).join("");
    const lz4List = v.versions.filter(lz4Only).sort((a, b) => (a.debug ? 1 : 0) - (b.debug ? 1 : 0)).map(row).join("");   /* ohne Protokoll zuerst */
    const cur = ins.present ? (ins.known ? esc(ins.label) : ins.ng ? `<span>AMPR EMU NG</span> ${esc(ins.ng_version || "")}` : ins.emu ? (pg ? `<span>PlayGo-Stub, unbekannte Fassung (${bytes(ins.size)})</span>` : `<span>APR-EMU, unbekannte Fassung (${bytes(ins.size)})</span>`)
      : (pg ? `<span>die Datei des Spiels (kein PlayGo-Stub)</span>` : `<span>die Datei des Spiels (kein APR-EMU)</span>`)) : `<span>nichts</span>`;
    const warn = [];
    if (em.fakelib2 && em.place === "game") warn.push(pg
      ? `<b>⚠ Im Spielordner liegt auch ein <code>fakelib2</code>.</b> ShadowMountPlus ab 1.7beta1 liest dann nur dieses; der PlayGo-Stub in <code>fakelib</code> bliebe ungenutzt.`
      : `<b>⚠ Im Spielordner liegt auch ein <code>fakelib2</code>.</b> ShadowMountPlus ab 1.7beta1 liest dann nur dieses; der AMPR EMU in <code>fakelib</code> bliebe ungenutzt.`);
    if (em.emus && em.emus.overrides) warn.push(`<b>⚠ ShadowMountPlus ersetzt die Datei beim Spielstart</b> aus <code>${esc(em.emus.path)}</code> (${esc(em.emus.key || "update_emulators")}=1). Dort liegt eine <code>${L.file}</code>; sie gewinnt gegen die Datei, die du hier einbaust.`);
    const missing = v.versions.filter((x) => x.bundled && !x.stored).length;
    const ngr = !pg && v.ng_release ? v.ng_release : null;
    const noStore = !v.versions.length ? (pg
      ? `<p class="muted">Noch keine Versionen im Speicher. Lege Dateien namens <code>libScePlayGo.sprx-0.5-nolog</code> mit „Datei hinzufügen“ ab.</p>`
      : `<p class="muted">Noch keine Versionen im Speicher. Lege Dateien namens <code>libSceAmpr.sprx-0.4.2.1-test-pack</code> (so heißen sie bei drakmors Veröffentlichungen) mit „Datei hinzufügen“ ab.</p>`) : "";
    const busy = !!((apr.job && apr.job.active) || (apr.ij && apr.ij.active));
    const canApply = !!(sel && sel.valid && em.can_change && !busy && !(em.packed && !sel.pack) && !(em.packed_zstd && !sel.ng));
    /* Wohin die Datei kommt (19.11.2026): bei einem Abbild ins Abbild oder in den Backport-Ordner daneben. Der Backport-Ordner lässt das Abbild unberührt
       und geht auch, wenn es voll ist; ist es voll und nichts gewählt, nimmt die App ihn selbst. Gewählt werden kann nur, wo es keine Vorgabe gibt
       (komprimiertes Abbild oder schon vorhandener Backport-Ordner: dort steht die Ablage fest). */
    const po = em.place_options || {};
    const placeBox = em.place_choice ? `
      <h4 class="cp-step">Wohin kommt die Datei?</h4>
      <div class="cp-list">
        <button type="button" class="cp-choice apr-drive${em.place === "game" ? " on" : ""}${po.game && po.game.ok === false ? " off" : ""}" data-apr-place="" ${po.game && po.game.ok === false ? "disabled" : ""}>
          <span class="cp-choice-text"><b>Im Abbild</b>
            <span class="muted">ShadowMountPlus hängt das Abbild kurz zum Schreiben ein, die Datei kommt in den Ordner <code>fakelib</code> darin. Ist das Abbild voll, legt die App die Datei selbst im Backport-Ordner ab.</span>
            ${po.game && po.game.ok === false ? `<span class="cp-why">${esc(po.game.why || "")}</span>` : ""}</span></button>
        <button type="button" class="cp-choice apr-drive${em.place === "backport" ? " on" : ""}${po.backport && po.backport.ok === false ? " off" : ""}" data-apr-place="backport" ${po.backport && po.backport.ok === false ? "disabled" : ""}>
          <span class="cp-choice-text"><b>Im Backport-Ordner</b>
            <span class="muted">Die Datei kommt in den Ordner <code>backports/${esc(apr.id)}</code> neben dem Abbild; das Abbild selbst bleibt unberührt und wird nicht eingehängt. Der Ordner verdeckt die <code>fakelib</code> des Spiels, deshalb werden deren Dateien hineinkopiert.</span>
            ${po.backport && po.backport.ok === false ? `<span class="cp-why">${esc(po.backport.why || "")}</span>` : ""}</span></button>
      </div>` : "";
    const backportNote = em.place !== "backport" ? ""
      : em.place_reason === "chosen" ? `<p class="muted">Die Datei kommt auf deinen Wunsch in den Backport-Ordner; das Spiel selbst bleibt unberührt. Ein neuer Backport-Ordner verdeckt die <code>fakelib</code> des Spiels, deshalb werden deren Dateien hineinkopiert.</p>`
      : em.place_reason === "existing" ? `<p class="muted">Dieses Spiel hat schon einen Backport-Ordner, den ShadowMountPlus zuerst liest: Die Datei kommt dorthin, das Spiel selbst bleibt unberührt.</p>`
      : `<p class="muted">Dieses Spiel bekommt die Datei im Backport-Ordner (ein komprimiertes Abbild lässt sich nicht beschreiben); das Spiel selbst bleibt unberührt. Ein neuer Backport-Ordner verdeckt die <code>fakelib</code> des Spiels, deshalb werden deren Dateien hineinkopiert.</p>`;
    body.innerHTML = `
      <p class="cp-src"><span class="muted">Spiel</span> <code>${esc(em.place === "backport" ? em.backport.dir + "/fakelib" : (em.game_path + (em.format === "folder" ? "/fakelib" : " › fakelib")))}</code>
        <span><span>eingebaut:</span> <b>${cur}</b>${ins.has_orig ? ` · <span>Original des Spiels gesichert</span>` : ""}</span></p>
      ${placeBox}
      <h4 class="cp-step">Welche Version?</h4>
      <p class="muted apr-folder">Die Dateien liegen im Ordner <code>${esc(v.dir)}</code>; ein Teil ist in der App mitgeliefert und kommt beim Einbauen (oder mit dem Knopf unten) dorthin.</p>
      ${ngList ? `<h4 class="cp-step">AMPR EMU NG @quer3q</h4><div class="cp-list">${ngList}</div>` : ""}
      ${list ? `${pg ? "" : `<h4 class="cp-step">AMPR EMU @Drakmor</h4>`}<div class="cp-list">${list}</div>` : ""}
      ${lz4List ? `<h4 class="cp-step">LZ4 Asset Pack Version</h4><div class="cp-list">${lz4List}</div>` : ""}
      ${noStore}
      <p class="apr-add">
        ${missing ? `<button type="button" class="btn" data-apr-emu-install>Mitgelieferte Versionen in den Ordner legen</button>` : ""}
        ${ngr ? `<button type="button" class="btn" data-apr-emu-ng ${ngr.busy ? "disabled" : ""}>Auf neue AMPR-EMU-NG-Fassung prüfen und laden</button>` : ""}
        <button type="button" class="btn ghost" data-apr-emu-add>Datei hinzufügen …</button>
        <input type="file" id="apr-emu-file" multiple hidden>
        <span class="muted" id="apr-emu-up">${esc(apr.emuNote || "")}</span></p>
      ${ngr ? `<p class="muted"><span>AMPR EMU NG ist eine Weiterentwicklung von quer3q und liest LZ4- und zstd-Pakete.</span> <span>Zwei Fassungen stehen zur Auswahl (siehe die Liste oben). Der Knopf fragt GitHub nach der neuesten stabilen Veröffentlichung; ist sie neuer, kommt sie ganz nach oben und die älteste entfällt. Geladen wird nur auf Knopfdruck, die Prüfsumme wird gegen SHA256SUMS der Veröffentlichung geprüft.</span>
        <span>Dateien einer neueren Veröffentlichung (libSceAmpr.sprx, libSceAmpr-debug.sprx) benennt „Datei hinzufügen“ passend um.</span>
        <span>Beim Einbauen fragt die App, ob die automatische Fakelib-Aktualisierung in ShadowMountPlus abgeschaltet werden soll, weil ShadowMountPlus die NG-Datei sonst beim Spielstart wieder ersetzt.</span></p>` : ""}
      ${warn.map((w) => `<div class="cp-warn">${w}</div>`).join("")}
      ${backportNote}
      <p class="muted">${pg
        ? "Gesichert wird nur die Datei, die das Spiel selbst mitbrachte – ein früherer PlayGo-Stub gilt nicht als Original. Das Spiel muss beendet sein."
        : "Gesichert wird nur die Datei, die das Spiel selbst mitbrachte – ein früherer APR-EMU gilt nicht als Original. Das Spiel muss beendet sein."}</p>
      ${apr.emuErr ? `<p class="cp-err">${esc(apr.emuErr)}</p>` : ""}
      <div class="cp-actions">
        <button type="button" class="btn" data-apr-back>Zurück</button>
        ${ins.has_orig ? `<button type="button" class="btn" data-apr-emu-act="restore" ${em.can_change && !busy ? "" : "disabled"}>Original wiederherstellen</button>` : ""}
        ${!ins.has_orig && ins.present && ins.emu ? `<button type="button" class="btn" data-apr-emu-act="remove" ${em.can_change && !busy ? "" : "disabled"}>Entfernen</button>` : ""}
        <button type="button" class="btn primary" data-apr-emu-act="apply" ${canApply ? "" : "disabled"}>Diese Version einbauen</button>
      </div>`;
  };

  /* Wohin entpacken? Die Laufwerke der Konsole mit dem Platz; der Plan zählt die Dateien des Abbilds vorher. */
  const aprRenderUnpack = (body) => {
    const p = apr.plan;
    cp.view = "aprunpack";
    txt("#cp-title", `Entpacken – ${apr.info ? apr.info.name : ""}`);
    if (apr.planErr) {
      body.innerHTML = `<p class="cp-err">${esc(apr.planErr)}</p>
        <div class="cp-actions"><button type="button" class="btn" data-apr-back>Zurück</button></div>`;
      return;
    }
    if (!p) { body.innerHTML = `<p class="muted">Das Abbild wird gezählt …</p>`; return; }
    const blocked = (d) => d.exists ? "Dort gibt es den Ordner schon." : !d.enough_space ? `Nicht genug Platz: nötig sind ${bytes(p.size_bytes + 256 * 1048576)}.`
      : d.fat32_too_big ? "FAT32 nimmt keine Dateien über 4 GB." : d.path_too_long ? "Ein Pfad im Abbild wäre dort zu lang." : "";
    const drives = p.targets.map((d) => {
      const why = blocked(d);
      if (why && apr.drive === d.mount) apr.drive = "";
      return `<button type="button" class="cp-choice apr-drive${apr.drive === d.mount ? " on" : ""}${why ? " off" : ""}" data-apr-drive="${esc(d.mount)}" ${why ? "disabled" : ""}>
          <span class="cp-choice-text"><b>${esc(d.label)}</b>
            <span class="muted">${cpBytes(d.free_bytes)} frei${d.fs ? ` · ${esc(cpFs(d.fs))}` : ""}${d.source_here ? " · hier liegt das Abbild" : ""}</span>
            <span class="muted"><code>${esc(d.path)}</code></span>
            ${why ? `<span class="cp-why">${esc(why)}</span>` : ""}</span></button>`;
    }).join("");
    const sel = p.targets.find((d) => d.mount === apr.drive);
    const blockedRun = p.damaged ? "Das Abbild ist beschädigt: ein Ordner darin lässt sich nicht lesen. Zuerst „Abbild prüfen“." : p.busy ? "Es läuft schon ein Vorgang an einem Abbild." : "";
    body.innerHTML = `
      <p class="cp-src"><span class="muted">Abbild</span> <code>${esc(p.image)}</code>
        <span>${cpFiles(p.files)}, ${bytes(p.size_bytes)} entpackt</span></p>
      <h4 class="cp-step">Wohin?</h4>
      <div class="cp-list">${drives || `<p class="muted">Kein Laufwerk gefunden.</p>`}</div>
      ${sel ? `<p class="cp-dest"><span class="muted">Ziel</span> <code>${esc(sel.path)}</code></p>` : ""}
      ${blockedRun ? `<p class="cp-err">${esc(blockedRun)}</p>` : ""}
      <p class="muted">Jede Datei wird erst in einen Ordner mit der Endung <code>.ps5cc-teil</code> geschrieben, danach vom Laufwerk
        zurückgelesen und mit dem verglichen, was aus dem Abbild kam. Erst wenn alles stimmt, bekommt der Ordner seinen Namen.
        Bei einem Fehler oder Abbruch wird er wieder entfernt. Die PS5 rechnet dabei mit niedriger Priorität.</p>
      <div class="cp-actions">
        <button type="button" class="btn" data-apr-back>Zurück</button>
        <button type="button" class="btn primary" data-apr-unpack-go ${sel && !blockedRun ? "" : "disabled"}>Entpacken starten</button>
      </div>`;
  };

  const aprLoad = async () => {
    const my = ++apr.gen;
    try {
      /* erst die Aufträge, dann die Angaben: so zeigt das Fenster nach dem Ende schon das neue Ergebnis */
      const job = await api("/api/v1/library/ampr/job");
      const ij = await api("/api/v1/library/image/job");
      const info = await api(`/api/v1/library/ampr?id=${encodeURIComponent(apr.id)}`);
      const img = await api(`/api/v1/library/image?id=${encodeURIComponent(apr.id)}`).catch(() => ({}));
      const placeQ = apr.place ? `&place=${apr.place}` : "";
      const emu = await api(`/api/v1/library/emu?id=${encodeURIComponent(apr.id)}&lib=ampr${placeQ}`).catch(() => null);
      const pgo = await api(`/api/v1/library/emu?id=${encodeURIComponent(apr.id)}&lib=playgo${placeQ}`).catch(() => null);
      const lz4 = await api(`/api/v1/library/lz4?id=${encodeURIComponent(apr.id)}`).catch(() => null);
      const trace = await api(`/api/v1/library/trace?id=${encodeURIComponent(apr.id)}`).catch(() => null);
      const plug = await api(`/api/v1/library/plugins?id=${encodeURIComponent(apr.id)}`).catch(() => null);
      if (my !== apr.gen || !aprViews.includes(cp.view)) return;
      apr.info = info; apr.job = job; apr.ij = ij; apr.img = img; apr.emu = emu; apr.pgo = pgo; apr.lz4 = lz4;
      apr.trace = trace;
      if (plug && apr.plug && apr.plug.msg) { plug.msg = apr.plug.msg; plug.detail = apr.plug.detail; plug.msgErr = apr.plug.msgErr; } apr.plug = plug;
      aprRender();
      clearTimeout(apr.timer);
      if (job.active || ij.active || (trace && trace.busy)) apr.timer = setTimeout(aprLoad, 1000);
    } catch (e) {
      /* closed meanwhile, or another window (copy, convert) opened in the same frame: the error is not its business (review of 23.11.2026) */
      if (my !== apr.gen || !aprViews.includes(cp.view)) return;
      const bodyEl = $("#cp-body");
      if (!bodyEl) return;                         /* the dialog was closed while the request was failing */
      /* an answer lost while a job runs does not end its window: asked again (review of 16.12.2026) */
      if ((apr.job && apr.job.active) || (apr.ij && apr.ij.active) || (apr.trace && apr.trace.busy)) {
        clearTimeout(apr.timer);
        apr.timer = setTimeout(aprLoad, 3000);
        return;
      }
      bodyEl.innerHTML = `<p class="cp-err">${esc(e.message)}</p>
        <div class="cp-actions"><button type="button" class="btn primary" data-cp="close">Schließen</button></div>`;
    }
  };
  const aprOpen = (id) => {
    cpShell();
    if (apr.id !== id) apr.place = "";
    apr.id = id; apr.info = null; apr.job = null; apr.img = null; apr.ij = null; apr.plan = null; apr.view = "main"; apr.drive = ""; apr.planErr = "";
    apr.emu = null; apr.pgo = null; apr.lib = "ampr"; apr.vers = null; apr.emuSel = ""; apr.emuErr = ""; apr.emuNote = ""; apr.lz4 = null; apr.lz4s = null; apr.trace = null; apr.plug = null;
    cp.view = "aprloading";
    const opened = gm.list.find((x) => x.title_id === id);
    txt("#cp-title", opened && opened.format !== "folder" ? "AMPR & APR-EMU" : "LZ4-/zstd-Asset-Packs & APR-EMU");
    $("#cp-body").innerHTML = `<p class="muted">wird gelesen …</p>`;
    $("#cp-overlay").hidden = false;
    aprLoad();
  };
  document.addEventListener("change", async (e) => {
    const fi = e.target;
    if (!fi || fi.id !== "apr-emu-file" || !fi.files || !fi.files.length) return;
    const files = Array.from(fi.files);
    fi.value = "";
    const L = APR_LIBS[apr.lib] || APR_LIBS.ampr;
    const say = (m) => { const s = $("#apr-emu-up"); if (s) s.textContent = m; };
    let ok = 0;
    for (const f of files) {
      let name = f.name;
      /* AMPR EMU NG names its files libSceAmpr.sprx / libSceAmpr-debug.sprx: the version comes from the mark in the file */
      if (apr.lib !== "playgo" && !L.re.test(name) && /^libSceAmpr(-debug)?\.sprx$/i.test(name) && f.size <= 4 * 1048576) {
        try {
          const bin = new TextDecoder("latin1").decode(await f.arrayBuffer());
          const m = /ampr-emu-ng (\d+(?:\.\d+)*)/.exec(bin);
          if (m) name = `libSceAmpr.sprx-${m[1]}-ng${/-debug/i.test(f.name) ? "-debug" : ""}`;
        } catch (_) { /* stays as it is */ }
      }
      if (!L.re.test(name)) { say(`„${f.name}“: Der Name muss so aussehen wie ${L.example}.`); continue; }
      if (f.size > 4 * 1048576) { say(`„${f.name}“ ist zu groß.`); continue; }
      say(`„${f.name}“ wird hochgeladen …`);
      try {
        const d = (apr.vers && apr.vers.dir) || "/data/PS5-Cooling-Center/" + L.dir;
        const r = await fetch(`/api/v1/files/upload?path=${encodeURIComponent(d)}&name=${encodeURIComponent(name)}`, { method: "POST", body: f });
        const j = await r.json().catch(() => ({}));
        if (!r.ok || !j.ok) { say(`„${f.name}“: ${j.message || "HTTP " + r.status}`); continue; }
        ok++;
      } catch (err) { say(`„${f.name}“: ${err.message}`); }
    }
    if (ok) {
      try { apr.vers = await api(L.api); } catch (err) { apr.emuErr = err.message; }
      if (apr.view === "emu") aprRender();
      say(`${ok} ${ok === 1 ? "Datei" : "Dateien"} hinzugefügt.`);
    }
  });
  const aprStartImg = async (kind, target) => {
    try {
      apr.ij = await api("/api/v1/library/image", { method: "POST", body: JSON.stringify({ kind, id: apr.id, target: target || "" }) });
      apr.view = "main";
      aprLoad();
    } catch (err) { toast(err.message, "error"); aprLoad(); }
  };
  document.addEventListener("click", async (e) => {
    const t = e.target && e.target.closest ? e.target : null;
    if (!t || !$("#cp-overlay") || !aprViews.includes(cp.view) || cp.view === "aprloading") return;
    const b = t.closest("button");
    if (!b || b.disabled) return;
    if (b.hasAttribute("data-apr-build")) {
      b.disabled = true;
      try {
        apr.job = await api("/api/v1/library/ampr", { method: "POST", body: JSON.stringify({ id: apr.id }) });
        aprLoad();
      } catch (err) { toast(err.message, "error"); b.disabled = false; }
    } else if (b.hasAttribute("data-apr-emu")) {
      apr.lib = b.dataset.lib === "playgo" ? "playgo" : "ampr";
      apr.view = "emu"; apr.vers = null; apr.emuErr = ""; apr.emuSel = ""; apr.emuNote = "";
      aprRender();
      const my = apr.gen;
      try { apr.vers = await api(APR_LIBS[apr.lib].api); } catch (err) { apr.emuErr = err.message; }
      if (apr.view === "emu" && my === apr.gen) aprRender();
    } else if (b.hasAttribute("data-apr-emu-pick")) {
      apr.emuSel = b.dataset.aprEmuPick;
      aprRender();
    } else if (b.hasAttribute("data-apr-place")) {
      /* the other place: the states are read again with it (what can be changed there, and why not) */
      const was = apr.place, want = b.dataset.aprPlace || "", id = apr.id;
      apr.place = want;
      const my = apr.gen, lib = apr.lib, q = apr.place ? `&place=${apr.place}` : "";
      try {
        const st = await api(`/api/v1/library/emu?id=${encodeURIComponent(apr.id)}&lib=${lib}${q}`);
        if (apr.id !== id) return;                  /* inzwischen ein anderes Spiel offen */
        if (lib === "playgo") apr.pgo = st; else apr.emu = st;
      } catch (err) {
        if (apr.id !== id) return;
        apr.emuErr = err.message;
        /* die Markierung zeigt weiter den alten Ort (die alte Antwort): dann wird auch der gesendet (Prüfung 04.12.2026) */
        if (apr.place === want) apr.place = was;
      }
      if (apr.view === "emu" && my === apr.gen) aprRender();
    } else if (b.hasAttribute("data-apr-emu-install")) {
      b.disabled = true;
      try {
        const r = await api(APR_LIBS[apr.lib].api + "/install", { method: "POST", body: "{}" });
        apr.vers = r;
        apr.emuNote = r.installed ? `${r.installed} ${r.installed === 1 ? "Version" : "Versionen"} im Ordner abgelegt.` : "Es war schon alles im Ordner.";
        apr.emuErr = "";
      } catch (err) { apr.emuErr = err.message; }
      if (apr.view === "emu") aprRender();
    } else if (b.hasAttribute("data-apr-emu-ng")) {
      b.disabled = true;
      apr.emuNote = "Prüfe bei GitHub …";
      const s = $("#apr-emu-up");
      if (s) s.textContent = apr.emuNote;
      try {
        const r = await api("/api/v1/ampr-emu/fetch-ng", { method: "POST", body: "{}", timeoutMs: 180000 });
        apr.vers = r;
        apr.emuNote = r.message || (r.installed ? `${r.installed} ${r.installed === 1 ? "Datei" : "Dateien"} von AMPR EMU NG im Ordner abgelegt.` : "Es war schon alles im Ordner.");
        apr.emuErr = "";
      } catch (err) { apr.emuErr = err.message; apr.emuNote = ""; }
      if (apr.view === "emu") aprRender();
    } else if (b.hasAttribute("data-apr-emu-add")) {
      const fi = $("#apr-emu-file");
      if (fi) fi.click();
    } else if (b.hasAttribute("data-apr-emu-act")) {
      const action = b.dataset.aprEmuAct;
      /* AMPR EMU NG, solange ShadowMountPlus die fakelib selbst aktualisiert: Es würde die Datei beim Spielstart wieder
         ersetzen. Erst fragen, ob das abgeschaltet werden soll; „Ja“ ändert nur die Zeile update_emulators (ab 1.7beta12
         update_enabled) in dessen config.ini und baut NG dann ein, „Abbrechen“ (oder Schließen) lässt alles, wie es ist.
         Hat die Person noch nie gesagt, welche Version von ShadowMountPlus läuft (smp_version leer), fragt die App das
         zuerst, einmal (09.11.2026); die Antwort steht danach in den Einstellungen. */
      if (action === "apply" && apr.lib === "ampr" && apr.vers && apr.vers.emus && apr.vers.emus.update_emulators) {
        const pick = apr.vers.versions.find((x) => x.name === apr.emuSel);
        if (pick && pick.ng) {
          let smpKey = apr.vers.emus.key || "update_emulators";
          if (state.cfg && state.cfg.smp_version === "") {
            const ver = await askChoice({
              title: "Welche Version von ShadowMountPlus nutzt du?",
              paras: [
                "Ab Version 1.7beta12 hat ShadowMountPlus eine neue config.ini (mit Abschnitten statt einer flachen Liste). Die App ändert darin gleich eine Zeile und muss wissen, welche Version bei dir läuft.",
                "Du kannst das später jederzeit auf der Seite System ganz oben in der Karte ShadowMountPlus ändern. Mit „Abbrechen“ bleibt alles, wie es ist, und NG wird nicht eingebaut.",
              ],
              options: [
                { value: "v2", label: "Ab 1.7beta12" },
                { value: "old", label: "Vor 1.7beta12" },
                { value: "auto", label: "Automatisch erkennen" },
              ],
            });
            if (!ver) return;
            try {
              await saveConfig({ smp_version: ver });
              const now = await api("/api/v1/ampr-emu/smp-update");
              smpKey = now.key || smpKey;
              if (now.warning) toast(now.warning);
            } catch (err) { toast(err.message, "error"); return; }
          }
          const ans = await askYesNo({
            title: "ShadowMountPlus umstellen?",
            paras: [
              "Die automatische Fakelib-Aktualisierung von ShadowMountPlus ist eingeschaltet. Dann ersetzt ShadowMountPlus die NG-Datei beim Spielstart wieder durch die Fassung aus seinem Emulator-Ordner.",
              "Soll die automatische Fakelib-Aktualisierung in ShadowMountPlus deaktiviert werden?",
              `Die App ändert dafür nur die Zeile ${smpKey} in /data/shadowmount/config.ini. Mit „Abbrechen“ bleibt alles, wie es ist, und NG wird nicht eingebaut.`,
            ],
          });
          if (!ans) return;
          try {
            const r = await api("/api/v1/ampr-emu/smp-update", { method: "POST", body: JSON.stringify({ enabled: false }) });
            apr.vers.emus.update_emulators = !!r.update_emulators;
            apr.vers.emus.key = r.key || apr.vers.emus.key;
            const swUpd = $("#s-smp-update");
            if (swUpd) swUpd.checked = !!r.update_emulators;
            toast(r.message || "Die automatische Fakelib-Aktualisierung in ShadowMountPlus ist abgeschaltet.");
            if (r.warning) toast(r.warning);
          } catch (err) { toast(err.message, "error"); return; }      /* ließ sich nicht ändern: dann auch nichts einbauen */
        }
      }
      b.disabled = true;
      try {
        apr.job = await api("/api/v1/library/emu", { method: "POST", body: JSON.stringify({ id: apr.id, lib: apr.lib, action, name: action === "apply" ? apr.emuSel : "", place: action === "apply" ? apr.place : "" }) });
        apr.view = "main"; apr.emuErr = "";
        aprLoad();
      } catch (err) { apr.emuErr = err.message; aprRender(); }
    } else if (b.hasAttribute("data-apr-lz4")) {
      const what = b.dataset.aprLz4;
      if (what === "openz") {                          /* zstd: kein Profil, alles außer den Systemdateien (06.11.2026) */
        apr.lz4s = { fmt: "zstd", level: 5, mode: "auto", profile: "", copy: false, plan: null, planErr: "",
                     planKey: "", busy: false, err: "", upNote: "", tested: false, sign: true };
        apr.view = "lz4set";
        aprRender();
        aprLz4Plan();
      } else if (what === "open") {
        const z0 = apr.lz4 || {};                      /* ein eigenes Profil für das Spiel geht vor, dann das getestete, sonst automatisch */
        apr.lz4s = { fmt: "lz4", level: 9, mode: z0.own_profile ? "toml" : z0.suggest ? "tested" : "auto", profile: z0.own_profile || "", copy: false, plan: null, planErr: "",
                     planKey: "", busy: false, err: "", upNote: "", tested: false };
        apr.view = "lz4set";
        aprRender();
        aprLz4Plan();
      } else {
        const id = apr.id, finish = what === "finish";
        if (finish) {
          const g = gm.list.find((x) => x.title_id === id);
          if (!(await askDelete({ title: "Originale entfernen?", lead: "Die Originaldateien neben den Paketen werden gelöscht:", items: [{ name: (g && g.name) || id, info: id }],
                                  notes: ["Vorher wird jede mit den Paketen verglichen."], warn: ["Das Spiel liegt danach nur noch in den Paketen.", "„LZ4 entpacken“ oder „zstd entpacken“ bringt die Dateien zurück."] }))) return;
          if (apr.id !== id || !aprViews.includes(cp.view)) return;      /* das Fenster wurde inzwischen geschlossen oder zeigt ein anderes Spiel */
        }
        b.disabled = true;
        try {
          const zst = !!(apr.lz4 && apr.lz4.pack && apr.lz4.pack.kind === "zstd");
          apr.ij = await api("/api/v1/library/lz4", { method: "POST", body: JSON.stringify(finish ? { id, kind: what, sign: zst } : { id, kind: what }) });
          apr.view = "main";
          aprLoad();
        } catch (err) { toast(err.message, "error"); aprLoad(); }
      }
    } else if (b.hasAttribute("data-apr-lz4-go")) {
      const s = apr.lz4s;
      b.disabled = true;
      try {
        apr.ij = await api("/api/v1/library/lz4", { method: "POST", body: JSON.stringify({ id: apr.id, kind: s.copy && s.fmt !== "zstd" ? "copy" : "pack", level: s.level, profile: s.fmt === "zstd" ? "" : lz4Key(s), format: s.fmt === "zstd" ? "zstd" : "lz4",
          sign: s.fmt === "zstd" && !!s.sign && !!(s.plan && s.plan.unsigned_exec && s.plan.unsigned_exec.count > 0) }) });
        apr.view = "main";
        aprLoad();
      } catch (err) { s.err = err.message; aprRender(); }
    } else if (b.hasAttribute("data-apr-trace")) {
      const what = b.dataset.aprTrace;
      b.disabled = true;
      try {
        await api("/api/v1/library/trace", { method: "POST", body: JSON.stringify({ id: apr.id, action: what }) });
      } catch (err) { toast(err.message, "error"); }
      aprLoad();
    } else if (b.hasAttribute("data-apr-plug")) {
      b.disabled = true;
      try {
        const r = await api("/api/v1/library/plugins", { method: "POST", body: JSON.stringify({ id: apr.id, action: "apply" }) });
        if (apr.plug) { apr.plug.msg = r.message || ""; apr.plug.detail = r.detail || null; apr.plug.msgErr = false; }
      } catch (err) { if (apr.plug) { apr.plug.msg = err.message; apr.plug.detail = null; apr.plug.msgErr = true; } }
      aprLoad();
    } else if (b.hasAttribute("data-apr-lz4-add")) {
      const fi = $("#apr-lz4-prof");
      if (fi) fi.click();
    } else if (b.hasAttribute("data-apr-img")) {
      aprStartImg(b.dataset.aprImg);
    } else if (b.hasAttribute("data-apr-imgcancel")) {
      try { await api("/api/v1/library/image/cancel", { method: "POST" }); } catch (err) { toast(err.message, "error"); }
      aprLoad();
    } else if (b.hasAttribute("data-apr-unpack")) {
      apr.view = "unpack"; apr.plan = null; apr.planErr = ""; apr.drive = "";
      aprRender();
      const my = apr.gen;
      try { apr.plan = await api(`/api/v1/library/image/plan?id=${encodeURIComponent(apr.id)}`, { timeoutMs: 120000 }); }
      catch (err) { apr.planErr = err.message; }
      if (apr.view === "unpack" && my === apr.gen) aprRender();
    } else if (b.hasAttribute("data-apr-drive")) {
      apr.drive = b.dataset.aprDrive;
      aprRender();
    } else if (b.hasAttribute("data-apr-back")) {
      apr.view = "main"; apr.planErr = ""; apr.emuErr = "";
      aprLoad();
    } else if (b.hasAttribute("data-apr-unpack-go")) {
      if (apr.drive) aprStartImg("unpack", apr.drive);
    }
  });

  /* ── Löschen (gamedelete.c) ─────────────────────────────────────────
     Ein Spiel (installiert: über die Deinstallation der Konsole; ShadowMountPlus: abmelden, dann die Datei löschen)
     oder eine Sicherung der App. Der Plan der Konsole sagt genau, was weggeht, und gibt ein Kennwort aus, ohne das
     nichts gelöscht wird. Die Seite holt den Plan und zeigt im Fenster, was weggeht; erst „Löschen“ startet (seit
     06.11.2026, vorher ging es sofort). Lehnt die Konsole ab, steht der Grund da. Die Spielstände bleiben immer. */
  /* seq: jedes Öffnen und Schließen zählt hoch; eine Antwort, die zu einem früheren Öffnen gehört, wird verworfen
     (Durchsicht 19.10.2026: der Plan von Spiel A konnte im Dialog für Spiel B landen) */
  const dl = { kind: "", id: "", plan: null, poll: 0, seq: 0 };
  const dlShell = () => {
    let o = $("#dl-overlay");
    if (o) return o;
    o = document.createElement("div");
    o.id = "dl-overlay";
    o.className = "gm-overlay";
    o.hidden = true;
    o.innerHTML = `<div class="cp-dialog dl-dialog" role="dialog" aria-modal="true" aria-labelledby="dl-title">
        <div class="cp-head"><h3 id="dl-title">Löschen</h3>
          <button type="button" class="cp-x" data-dl="close" aria-label="Schließen">×</button></div>
        <div id="dl-body"></div>
      </div>`;
    document.body.appendChild(o);
    o.addEventListener("click", (e) => {
      if (e.target === o) { dlClose(); return; }
      const b = e.target.closest("[data-dl]");
      if (!b || b.disabled) return;
      if (b.dataset.dl === "close") dlClose();
      else if (b.dataset.dl === "go") dlGo();
    });
    return o;
  };
  const dlClose = () => {
    const old = dl.seq++, kind = dl.kind, running = dl.poll;
    const o = $("#dl-overlay");
    if (o) o.hidden = true;
    clearTimeout(dl.poll);
    dl.poll = 0;
    if (running) setTimeout(() => dlFollow(old, kind), 2000);   /* the list must still learn when it is over */
  };
  const dlOpen = async (kind, id) => {
    const o = dlShell();
    const seq = ++dl.seq;
    dl.kind = kind;
    dl.id = id;
    dl.plan = null;
    $("#dl-title").textContent = kind === "backup" ? "Sicherung löschen" : "Spiel löschen";
    $("#dl-body").innerHTML = `<p class="muted">Die Konsole prüft, was gelöscht würde …</p>`;
    o.hidden = false;
    try {
      /* The plan counts the whole tree (a big game on a USB disk takes a while): 2 minutes like the plans of copy/move/convert. */
      const plan = await api("/api/v1/library/delete/plan", { method: "POST", body: JSON.stringify({ kind, id }), timeoutMs: 120000 });
      if (seq !== dl.seq) return;
      dl.plan = plan;
      dlRenderPlan();       /* fragt: erst „Löschen“ im Fenster startet (dlGo) */
    } catch (e) {
      if (seq !== dl.seq) return;
      $("#dl-body").innerHTML = `<p class="cp-err">${esc(e.message)}</p>
        <div class="cp-actions"><button type="button" class="btn" data-dl="close">Schließen</button></div>`;
    }
  };
  const dlRenderPlan = () => {
    const p = dl.plan;
    const what = p.kind === "installed" ? "installiertes Spiel"
      : p.kind === "smp" ? "Spiel von ShadowMountPlus"
      : p.kind === "kraken" ? "Spiel von Kraken Mount"
      : p.kind === "ps4mount" ? "Spiel von PS4Mount (alt)"
      : p.kind === "backup" ? "Sicherung der App" : "Spiel";
    const size = p.size_bytes > 0 ? ` · ${bytes(p.size_bytes)}` : "";
    const ver = p.version ? ` · Version ${esc(p.version)}` : "";
    const items = (p.items || []).map((t) => `<li>${esc(t)}</li>`).join("");
    const ok = !!p.can_delete;
    const pid = p.id || dl.id || "";                    /* ein Plan ohne Kennung: die, nach der gefragt wurde */
    $("#dl-body").innerHTML = `<p class="dl-name"><b>${esc(p.name || pid)}</b><br>
        <span class="muted">${esc(what)}${p.kind !== "backup" && pid ? ` · ${esc(pid)}` : ""}${ver}${size}</span></p>
      ${p.path ? `<p class="muted">Ort: <code>${esc(p.path)}</code></p>` : ""}
      ${items ? `<p>Gelöscht wird:</p><ul class="dl-items">${items}</ul>` : ""}
      ${p.keeps ? `<p class="muted">Bleibt liegen: <code>${esc(p.keeps)}</code> – die Spieldaten, auf die das Spiel verweist. Welche Dateien dazugehören, weiß die App nicht sicher; sie lassen sich danach von Hand löschen.</p>` : ""}
      ${p.note ? `<p class="muted">${esc(p.note)}</p>` : ""}
      <p class="dl-keep">Deine Spielstände bleiben erhalten.</p>
      ${ok ? `<p class="fm-del-warn">Das lässt sich nicht rückgängig machen.</p>
      <div class="cp-actions">
        <button type="button" class="btn" data-dl="close">Abbrechen</button>
        <button type="button" class="btn danger" data-dl="go">Löschen</button>
      </div>`
           : `<p class="cp-err">${esc(p.why || "Das lässt sich gerade nicht löschen.")}</p>
      <div class="cp-actions"><button type="button" class="btn" data-dl="close">Schließen</button></div>`}`;
    const no = $("#dl-body .btn[data-dl=close]");
    if (ok && no) no.focus();                 /* der Fokus liegt auf „Abbrechen“: ein Enter löscht nichts */
  };
  const dlGo = async () => {
    if (!dl.plan || !dl.plan.can_delete) return;
    const seq = dl.seq, kind = dl.kind;
    $("#dl-body").innerHTML = `<p class="muted">Wird gelöscht …</p>`;
    try {
      /* der Start vermisst den Ordner noch einmal (wie der Plan): bei großen Spielen dauert das länger als die üblichen 8 s */
      await api("/api/v1/library/delete", { method: "POST", timeoutMs: 120000,
        body: JSON.stringify({ kind: dl.kind, id: dl.id, confirm: dl.plan.confirm }) });
      /* auch wenn das Fenster inzwischen zu ist: die Liste soll erfahren, wann es vorbei ist (dlFollow wartet dann still; Prüfung 30.11.2026) */
      dlFollow(seq, kind);
    } catch (e) {
      if (seq !== dl.seq) return;
      $("#dl-body").innerHTML = `<p class="cp-err">${esc(e.message)}</p>
        <div class="cp-actions"><button type="button" class="btn" data-dl="close">Schließen</button></div>`;
    }
  };
  /* seq/kind belong to the dialog that started the job: once it is closed or another one opened, the chain only
     waits for the end quietly and then refreshes the list, without writing into the new dialog. */
  const dlFollow = async (seq = dl.seq, kind = dl.kind, idle = 0) => {
    let j = null;
    try { j = await api("/api/v1/library/delete"); } catch { /* gleich noch einmal */ }
    /* "idle" although a job was started: the app was restarted and no longer knows it. Three answers in a row, so that
       a start which is not yet counted is not taken for it; without this the dialog would wait for ever. */
    const idleNow = !!(j && !j.active && j.state === "idle");
    idle = idleNow ? idle + 1 : 0;
    const lost = idleNow && idle >= 3;
    const ended = lost || !!(j && !j.active && (j.state === "done" || j.state === "failed"));
    if (seq !== dl.seq) {
      if (ended) { if (kind === "backup") loadBackups(); else loadGames(); }
      else setTimeout(() => dlFollow(seq, kind, idle), 2000);
      return;
    }
    if (ended) {
      const name = esc(j.name || (dl.plan && dl.plan.name) || dl.id);
      $("#dl-body").innerHTML = lost
        ? `<p class="cp-err">Die Rückmeldung der App ging verloren (vermutlich wurde sie neu gestartet). Bitte in der Liste prüfen, ob „${name}“ noch da ist.</p>
           <div class="cp-actions"><button type="button" class="btn" data-dl="close">Schließen</button></div>`
        : j.state === "done"
        ? `<p class="dl-done">„${name}“ ist gelöscht.</p>${j.note ? `<p class="muted">${esc(j.note)}</p>` : ""}
           <p class="dl-keep">Die Spielstände sind erhalten.</p>
           <div class="cp-actions"><button type="button" class="btn" data-dl="close">Schließen</button></div>`
        : `<p class="cp-err">${esc(j.error || "Das Löschen ist gescheitert.")}</p>
           <div class="cp-actions"><button type="button" class="btn" data-dl="close">Schließen</button></div>`;
      dl.poll = 0;
      if (dl.kind === "backup") loadBackups(); else loadGames();
      return;
    }
    const phase = j && j.phase ? esc(j.phase) : "Wird gelöscht";
    const pc = Math.max(0, Math.min(100, j && Number.isFinite(j.percent) ? Math.floor(j.percent) : 0));
    const amount = j && j.bytes_total > 0 ? `${j.bytes_done > 0 ? esc(bytes(j.bytes_done)) : "0 B"} von ${esc(bytes(j.bytes_total))} gelöscht` : "";
    const since = j && j.elapsed_s > 0 ? `seit ${esc(ptDur(j.elapsed_s))}` : "";
    const cur = [amount, since].filter(Boolean).join(" · ");
    $("#dl-body").innerHTML = `<p><b>${esc((dl.plan && dl.plan.name) || dl.id)}</b></p>
      <p class="cp-num"><b>${phase}</b> · ${pc} %</p>
      <div class="cp-bar" role="progressbar" aria-label="Fortschritt beim Löschen" aria-valuemin="0" aria-valuemax="100" aria-valuenow="${pc}"><div style="width:${pc}%"></div></div>
      ${cur ? `<p class="muted cp-cur">${cur}</p>` : ""}<p class="muted">Bitte die Seite offen lassen.</p>`;
    dl.poll = setTimeout(() => dlFollow(seq, kind, idle), 1000);
  };

  /* ── Dateimanager (06.10.2026) ──────────────────────────────────────
     Was geändert werden darf, entscheidet die Konsole (filemgr.c); die Seite zeigt es nur an (writable je Ordner
     und Eintrag). Kopieren und Verschieben gehen über eine Zwischenablage: auswählen, „Kopieren“ oder
     „Ausschneiden“, in den Zielordner gehen, „Hier einfügen“. Löschen fragt zuerst und nennt, was weggeht
     (Plan mit Kennwort). Hochladen läuft je Datei über XMLHttpRequest, weil nur das den Fortschritt
     des Sendens meldet. Namen kommen von der Konsole und gehen durch esc(); Knöpfe tragen nur Nummern. */
  const fm = { path: "", places: [], list: null, sel: new Set(), clip: null, poll: 0, xhr: null,
               upJobs: [], upBusy: false, upCur: null, upRate: [],
               loaded: false, pick: null,
               sort: "name", desc: false, sorted: [], sizes: new Map(), sizing: false, viewSeq: 0,
               q: "", deep: false, search: null, searchSeq: 0, searchTimer: 0, flash: "" };
  /* Die Sortierung merkt sich der Browser (nur eine Annehmlichkeit, nichts davon hängt daran). */
  try {
    const s = JSON.parse(localStorage.getItem("fmSort") || "null");
    if (s && ["name", "size", "date"].includes(s.sort)) { fm.sort = s.sort; fm.desc = !!s.desc; }
  } catch { /* ohne gespeicherte Sortierung: nach Namen */ }
  const fmSaveSort = () => { try { localStorage.setItem("fmSort", JSON.stringify({ sort: fm.sort, desc: fm.desc })); } catch { /* egal */ } };
  const fmJoin = (dir, name) => `${dir === "/" ? "" : dir}/${name}`;
  const fmWhen = (s) => (s > 0 ? new Date(s * 1000).toLocaleString(LOCALE, { day: "2-digit", month: "2-digit",
    year: "numeric", hour: "2-digit", minute: "2-digit" }) : "");
  const FM_ICO = {
    dir: '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M3 6.5A1.5 1.5 0 0 1 4.5 5H9l2 2h8.5A1.5 1.5 0 0 1 21 8.5v9a1.5 1.5 0 0 1-1.5 1.5h-15A1.5 1.5 0 0 1 3 17.5z"/></svg>',
    file: '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M6 3h8l4 4v14H6z"/><path d="M14 3v4h4"/></svg>',
    link: '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M10 14a4 4 0 0 0 5.7 0l3-3a4 4 0 0 0-5.7-5.7l-1 1"/><path d="M14 10a4 4 0 0 0-5.7 0l-3 3a4 4 0 0 0 5.7 5.7l1-1"/></svg>',
  };
  /* Die Einträge in der Reihenfolge, in der sie auf der Seite stehen: Die Knöpfe tragen Nummern aus dieser Liste. */
  const fmEntries = () => fm.sorted;
  /* Ein Treffer der Suche in Unterordnern trägt seinen ganzen Pfad (full); alles andere liegt im geöffneten Ordner. Die Auswahl merkt sich den Pfad. */
  const fmFull = (e) => e.full || fmJoin(fm.path, e.name);
  const fmKey = (e) => e.full || e.name;
  const fmSelected = () => fmEntries().filter((e) => fm.sel.has(fmKey(e)));
  const fmIsDir = (e) => e.type === "dir" || e.type === "dirlink";
  const fmSelectable = (e) => e.type !== "link" && e.type !== "dirlink" && e.type !== "other";
  /* Ordner stehen immer zuerst. Innerhalb der Gruppen: nach Namen (ohne Groß-/Kleinschreibung, Zahlen als Zahlen),
     nach Größe (ein Ordner zählt mit der berechneten Größe, ohne sie als 0) oder nach Datum. Gleiche Werte
     fallen auf den Namen zurück. */
  const fmSortList = (list) => {
    const dir = fm.desc ? -1 : 1;
    const size = (e) => {
      if (e.type === "file") return e.size;
      const s = fm.sizes.get(fmFull(e));
      return s ? s.bytes : 0;
    };
    const byName = (a, b) => String(a.name || "").localeCompare(String(b.name || ""), undefined, { sensitivity: "base", numeric: true })
      || (a.name < b.name ? -1 : a.name > b.name ? 1 : 0);
    return list.slice().sort((a, b) => {
      const g = (fmIsDir(a) ? 0 : 1) - (fmIsDir(b) ? 0 : 1);
      if (g) return g;
      if (fm.sort === "name") return byName(a, b) * dir;
      const c = fm.sort === "size" ? size(a) - size(b) : a.mtime - b.mtime;
      return c ? c * dir : byName(a, b);
    });
  };

  /* NTFS-Sticks (23.11.2026, Treiber aus PS5-NTFS-BROWSER): ihre Pfade beginnen mit /ntfs0 … /ntfs7. Dort ersetzt, ändert und benennt die App
     nichts um; sie legt nur an und löscht. */
  const fmIsNtfs = (path) => /^\/ntfs[0-7](\/|$)/.test(path || "");

  const fmLoadPlaces = async () => {
    try { const r = await api("/api/v1/files/places"); fm.places = r.places || []; fm.ejectBlocked = !!r.eject_blocked; fm.ntfsKraken = !!r.ntfs_kraken; } catch { fm.places = []; }
  };

  /* Nach dem Auswerfen (usbEjectPoll): „mount“ ist das Laufwerk, das weg ist (leer: es blieb stecken). Die Orte werden neu gelesen;
     lag der geöffnete Ordner auf dem Laufwerk, geht der Dateimanager auf die interne SSD, statt einen Fehler zu zeigen. */
  const fmAfterEject = async (mount) => {
    if (!fm.loaded) return;
    await fmLoadPlaces();
    const inside = mount && fm.path && (fm.path === mount || fm.path.startsWith(`${mount}/`));
    if (inside) {
      fm.sel.clear();
      const clipAt = fm.clip ? (fm.clip.root || fm.clip.from) : "";   /* Treffer aus mehreren Ordnern haben kein „from“, aber den Ordner, in dem gesucht wurde */
      fm.clip = clipAt && (clipAt === mount || clipAt.startsWith(`${mount}/`)) ? null : fm.clip;
      await fmLoad("/data");
    } else {
      fmRender();
    }
  };

  /* Auswerfen aus dem Dateimanager (21.11.2026): erst aus dem Laufwerk herausgehen, dann auswerfen. So macht es der Bereich System, der nichts vom
     Laufwerk liest: Der Dateimanager stand sonst beim Auswerfen noch in einem Ordner des Laufwerks, und eine laufende Größenberechnung oder ein
     Download las weiter, während ShadowMountPlus es abtrennte (die Konsole stürzte ab). fmSeq weiterzählen lässt die Antworten und die Schleife der
     Ordnergrößen auf dem Laufwerk fallen; was auf der Konsole noch liest, wartet das Auswerfen ab (die App weist es sonst mit der Begründung ab). */
  /* Ein NTFS-Stick wird hier ausgeworfen: Die App schreibt Ausstehendes hinaus und gibt ihn frei (POST /api/v1/files/eject); ShadowMountPlus ist
     daran nicht beteiligt. Der Dateimanager verlässt den Stick vorher. */
  const fmEjectNtfs = async (p, btn) => {
    if (fm.ejecting) return;
    fm.ejecting = true;
    btn.disabled = true;
    fmSeq++;
    const inDrive = (path) => !!path && (path === p.path || path.startsWith(`${p.path}/`));
    if (inDrive(fm.path)) {
      fm.sel.clear();
      if (fm.clip && inDrive(fm.clip.root || fm.clip.from)) fm.clip = null;
      /* erst den Stick verlassen, dann auswerfen (Prüfung 23.11.2026): sonst blieb seine Liste bis zu 60 s anklickbar, und Öffnen oder
         Herunterladen liefen in „wird gerade benutzt“ */
      await fmLoad("/data");
    }
    try {
      const r = await api("/api/v1/files/eject", { method: "POST", body: JSON.stringify({ path: p.path }), timeoutMs: 60000 });
      toast(r.message || "Ausgeworfen.");
    } catch (e) {
      toast(e.message, "error");
    } finally {
      fm.ejecting = false;
      await fmAfterEject(p.path);
    }
  };

  const fmEjectPlace = async (p, btn) => {
    if (p.fs === "ntfs") { await fmEjectNtfs(p, btn); return; }
    if (usbEject.running || fm.ejecting) return;
    const inDrive = (path) => !!path && (path === p.path || path.startsWith(`${p.path}/`));
    /* 21.11.2026, as under System and not only "a bit like it": the Dateimanager page ends here (its places every 4 s, its lists, its sizes and downloads stop with
       it: fmPlacesRefresh and the rest ask for state.page), the System page opens, and only then the same function as there starts the eject. Before, the page
       stayed on "Dateien" and read the places (statfs and statvfs on the drive) up to the moment the console cut the drive off; the consoles of users crashed
       there, while the same drive ejected from System never did. */
    fm.ejecting = true;
    btn.disabled = true;
    /* the System page that opens below does not ask for the drives (their temperature sends commands straight to the drives; 03.12.2026: a console
       crashed shortly after this button, with 2.4.0, the first version that sends such commands) */
    state.driveHoldUntil = Math.max(state.driveHoldUntil, Date.now() + 120000);
    fmSeq++;                                      /* answers and the loop of folder sizes that are under way fall away */
    if (inDrive(fm.path)) {
      fm.sel.clear();
      if (fm.clip && inDrive(fm.clip.root || fm.clip.from)) fm.clip = null;
      fm.path = "/data";                          /* back on this page it opens the internal storage, not the drive */
      fm.want = "/data";                          /* a finished upload does not reload the ejected drive's folder (review 30.11.2026) */
    }
    const tab = document.querySelector('.tab[data-page="system"]');
    if (tab) tab.click();
    toast("Das Laufwerk wird über System → Speicherplatz ausgeworfen. Davor liest die App nichts mehr davon.");
    await new Promise((r) => setTimeout(r, 1500)); /* what was under way on the page finishes; the app waits for it as well before it asks the console */
    await usbEjectStart(p.path, null);
    if (!usbEject.running) fm.ejecting = false;
  };

  /* Nur die neueste Antwort zählt: Ein Neuladen nach einem fertigen Auftrag, das erst ankommt, wenn schon ein
     anderer Ordner offen ist, darf nicht zurückspringen (und die Auswahl dort löschen). */
  let fmSeq = 0;
  const fmLoad = async (path, keepSearch) => {
    const seq = ++fmSeq;
    fm.want = path;                                   /* der Ordner, der zuletzt verlangt wurde (fm.path wechselt erst mit der Antwort) */
    txt("#fm-sub", "wird geladen …");
    try {
      const d = await api(`/api/v1/files/list?path=${encodeURIComponent(path)}`, { timeoutMs: 30000 });
      if (seq !== fmSeq) return;
      if (fm.path !== d.path) fm.sel.clear();
      /* Ein anderer Ordner: die Suche endet, das Feld wird leer – aber erst jetzt, wo der Ordner da ist (ließ er sich nicht lesen, bleiben die Treffer,
         wie sie sind; Prüfung 26.11.2026). Dasselbe Verzeichnis neu gelesen (nach Umbenennen, Löschen, Hochladen, „Aktualisieren“) behält die Suche. */
      const same = !!keepSearch && d.path === fm.path;
      if (!same && (fm.q || fm.search)) {
        fmSearchStop();
        fm.q = "";
        fm.search = null;
        const q = $("#fm-q");
        if (q) q.value = "";
      }
      fm.path = d.path;
      fm.list = d;
      fm.sizes = new Map();                          /* berechnete Ordnergrößen gelten nur für diesen Stand */
      /* die Treffer der Unterordner-Suche stammen vom Stand davor: neu suchen (läuft gerade eine, ist sie neu genug) */
      if (same && fmDeepOn() && fm.q && !fm.searching && !(fm.search && fm.search.state === "cancelled")) { fmSearchStart(); return; }
    } catch (e) {
      if (seq !== fmSeq) return;
      fm.want = fm.path;                                /* der Ordner, der stehen bleibt, ist der gezeigte (Prüfung 30.11.2026) */
      txt("#fm-sub", `Nicht lesbar: ${e.message}`);
      if (!fm.list) $("#fm-list").innerHTML = "";
      return false;
    }
    fmRender();
    return true;
  };

  /* ── „Hoch“ mit der O-Taste (08.12.2026, Wunsch des Users) ──
     Die O-Taste geht wie der Knopf „Hoch“ eine Ebene nach oben, bis zum Anfang des Orts, in dem man ist (der längste Ort oben, in dem
     der Ordner liegt: /data, usb0, ntfs0 …); dort ist Schluss, und der nächste Druck zeigt die Meldung „Browser schließen?“. Der Fokus
     steht danach auf dem Ordner, aus dem man kam. Gelesen wird nur, was auch „Hoch“ liest. */
  const fmPlaceRoot = (path) => {
    let root = "";
    (fm.places || []).forEach((pl) => {
      const p = pl && pl.path;
      if (!p || p.length <= root.length) return;
      if (path === p || path.startsWith(p === "/" ? "/" : `${p}/`)) root = p;
    });
    return root;
  };
  /* Lädt gerade noch ein Ordner (O schnell hintereinander), zählt er: der nächste Druck geht von ihm aus eine Ebene höher */
  const fmUpBase = () => (fm.want && fm.want !== fm.path ? fm.want : fm.path);
  const fmCanUpByO = () => {
    const base = fmUpBase();
    if (!base || !fm.list) return false;
    if (base === fm.path && (!fm.list.parent || $("#fm-up").disabled)) return false;
    const root = fmPlaceRoot(base);
    return !!root && base !== root;
  };
  const fmUpByO = async () => {
    if (!fmCanUpByO()) return false;
    const base = fmUpBase();
    const target = base === fm.path ? fm.list.parent : fmParent(base);
    fm.flash = base;
    fm.flashFocus = true;
    if (await fmLoad(target) !== false) return true;   /* auch, wenn ein neuerer Druck diesen überholt hat */
    fm.flash = ""; fm.flashFocus = false;
    return false;
  };

  /* Die Orte (Laufwerke) oben im Dateimanager: der längste, in dem der Pfad liegt, ist hervorgehoben. */
  const fmRenderPlaces = () => {
    const d = fm.list;
    if (!d || !$("#fm-places")) return;
    let cur = "";
    fm.places.forEach((p) => {
      if ((d.path === p.path || d.path.startsWith(p.path === "/" ? "/" : `${p.path}/`)) && p.path.length > cur.length) cur = p.path;
    });
    $("#fm-places").innerHTML = fm.places.map((p, i) => `<span class="fm-place"><button type="button" class="gm-chip${p.path === cur ? " active" : ""}" data-fm-place="${i}"${p.read_only_why ? ` title="${esc(p.read_only_why)}"` : ""}>${esc(p.label)}${p.writable && p.free_bytes > 0 ? ` <small>${esc(bytes(p.free_bytes))} frei</small>` : ""}${p.fs === "ntfs" && !p.writable ? " <small>nur lesbar</small>" : ""}</button>${p.ejectable ? `<button type="button" class="gm-chip fm-eject" data-fm-eject="${i}" ${(p.fs !== "ntfs" && usbEject.running) || fm.ejecting ? "disabled" : ""} title="${p.fs === "ntfs" ? "Sicher auswerfen: Die App schreibt alles Ausstehende auf den Stick und gibt ihn frei. Danach kann er abgezogen werden." : "Sicher auswerfen. Die App wechselt dazu auf System → Speicherplatz, wirft dort aus und liest davor nichts mehr vom Laufwerk. Läuft noch ein Auftrag der App, wird nicht ausgeworfen, und die App sagt, welcher Auftrag es ist."}">Auswerfen</button>` : ""}</span>`).join("") +
      (fm.ejectBlocked ? ` <span class="muted fm-eject-blocked">Auswerfen ist gesperrt (die Konsole ist beim letzten Auswerfen abgestürzt).</span> <button type="button" class="gm-chip" data-fm-rearm>Wieder erlauben</button>` : "") +
      /* a Kraken Mount sent by hand mounts NTFS sticks itself: the app shows none meanwhile (src/kraken.c ntfs_foreign_look, 19.12.2026) */
      (fm.ntfsKraken ? ` <span class="muted fm-ntfs-kraken">Ein selbst geladenes Kraken Mount hängt NTFS-Laufwerke gerade selbst ein. Damit nicht zwei Programme auf einen Stick schreiben, zeigt die App sie erst wieder, wenn es beendet ist.</span>` : "");
  };

  /* Die Orte nachführen (21.11.2026): Ein Laufwerk, das angeschlossen oder abgezogen wird, erschien erst, wenn man den Bereich wechselte und
     zurückkam. Solange die Seite offen ist, fragt sie alle paar Sekunden nach; gezeichnet wird nur, wenn sich die Liste (nicht nur der freie Platz)
     geändert hat, und ein Fehler lässt die alte Liste stehen. Nicht während des Auswerfens (die Konsole liest dann nichts vom Laufwerk). */
  const fmPlacesSig = (list) => (list || []).map((p) => `${p.path}|${p.label}|${p.ejectable ? 1 : 0}|${p.writable ? 1 : 0}`).join(";");
  let fmPlacesBusy = false;
  const fmPlacesRefresh = async () => {
    if (fmPlacesBusy || !fm.loaded || state.page !== "files" || document.hidden || usbEject.running || fm.ejecting) return;
    fmPlacesBusy = true;
    try {
      const r = await api("/api/v1/files/places");
      const list = (r && r.places) || [];
      if (!list.length) return;
      const blocked = !!(r && r.eject_blocked), ntfsKraken = !!(r && r.ntfs_kraken);
      const changed = fmPlacesSig(list) !== fmPlacesSig(fm.places) || blocked !== !!fm.ejectBlocked || ntfsKraken !== !!fm.ntfsKraken;
      fm.places = list;
      fm.ejectBlocked = blocked;
      fm.ntfsKraken = ntfsKraken;
      if (changed) fmRenderPlaces();
    } catch (e) {
      /* die alte Liste bleibt */
    } finally {
      fmPlacesBusy = false;
    }
  };
  setInterval(fmPlacesRefresh, 4000);

  const fmRender = () => {
    const d = fm.list;
    if (!d || typeof d.path !== "string" || !Array.isArray(d.entries)) return;       /* an answer without them is no folder to show */
    fmMenuClose();                                    /* das Menü einer Zeile gehört zur alten Liste (Prüfung 30.11.2026) */
    fmRenderPlaces();
    /* der Pfad zum Anklicken */
    const parts = d.path === "/" ? [] : d.path.slice(1).split("/");
    let acc = "";
    /* ein NTFS-Stick (/ntfs0 …) liegt nicht unter „/“ der Konsole: die Leiste beginnt bei ihm */
    const ntfsHere = fmIsNtfs(d.path);
    $("#fm-crumbs").innerHTML = (ntfsHere ? "" : `<button type="button" class="fm-crumb" data-fm-crumb="/">/</button>`) + parts.map((p, i) => {
      acc += `/${p}`;
      return `${ntfsHere && i === 0 ? "" : `<span class="fm-sep">›</span>`}<button type="button" class="fm-crumb" data-fm-crumb="${esc(acc)}">${esc(p)}</button>`;
    }).join("");
    const n = d.entries.length;
    txt("#fm-sub", `${d.path} · ${n} ${n === 1 ? "Eintrag" : "Einträge"}${d.truncated ? ` (die ersten ${n} von ${d.total})` : ""}`);
    txt("#fm-free", d.free_bytes > 0 ? `${bytes(d.free_bytes)} frei` : "");
    $("#fm-ro").hidden = !!d.writable;
    $("#fm-syswarn").hidden = !d.system;
    txt("#fm-ro", d.read_only_why ? `Nur lesbar · ${d.read_only_why}` : "Nur ansehen – hier darf nichts geändert werden");
    $("#fm-mkdir").disabled = !d.writable;
    $("#fm-upload-lbl").classList.toggle("disabled", !d.writable);
    $("#fm-upload").disabled = !d.writable;
    $("#fm-updir-lbl").classList.toggle("disabled", !d.writable);
    $("#fm-updir").disabled = !d.writable;
    $("#fm-up").disabled = !d.parent;
    fm.sorted = fmSortList(d.entries);
    const sortSel = $("#fm-sort");
    if (sortSel) sortSel.value = fm.sort;
    const dirBtn = $("#fm-dir");
    if (dirBtn) {
      dirBtn.textContent = fm.desc ? "↓" : "↑";
      dirBtn.setAttribute("aria-label", fm.desc ? "absteigend sortiert" : "aufsteigend sortiert");
      dirBtn.title = fm.desc ? "Absteigend (zum Umkehren tippen)" : "Aufsteigend (zum Umkehren tippen)";
    }
    const deep = fmSearchDeepShown();
    if (deep) fm.sorted = fmSortList(fmSearchEntries());
    else if (fm.q) fm.sorted = fm.sorted.filter((e) => fmMatch(fm.q, e.name) || (e.title && fmMatch(fm.q, e.title)));
    fmSearchRenderHead(n);
    $("#fm-sizes").hidden = deep || !fm.sorted.some((e) => e.type === "dir");
    const shown = fm.sorted.length;
    $("#fm-list").innerHTML = shown ? fm.sorted.map((e, i) => {
      const isDir = fmIsDir(e);
      const ico = isDir ? FM_ICO.dir : (e.type === "link" ? FM_ICO.link : FM_ICO.file);
      const canSel = fmSelectable(e);
      const label = fm.q ? fmMark(fm.q, e.name) : esc(e.name);
      const name = isDir ? `<button type="button" class="fm-name fm-open" data-fm-open="${i}">${label}</button>`
        : `<span class="fm-name">${label}</span>`;
      // the game a folder or image named after a title ID belongs to (from its param.json/param.sfo or the installed
      // titles; 25.11.2026): "PPSA01325" alone says nothing
      // the title is data, not interface: it is not run through the translation ("Update", "System" and the pieces around a mark were; audit 26.11.2026)
      const game = e.title ? `<span class="fm-game" title="Spiel"><span data-no-i18n>${fm.q ? fmMark(fm.q, e.title) : esc(e.title)}</span></span>` : "";
      // "Ordner: …" has an entry in every language; "in …" had none and stayed German
      const where = e.full ? `<span class="fm-where">${esc(`Ordner: ${fmParent(e.full)}`)}</span>` : "";
      const kind = e.type === "dirlink" ? "Verknüpfung zu einem Ordner" : e.type === "link" ? "Verknüpfung" : e.type === "other" ? "Gerät oder Sonderdatei" : "";
      const sz = e.type === "dir" ? fm.sizes.get(fmFull(e)) : null;   /* a hit's own path, not a folder of the same name beside the search */
      const sizeText = e.type === "file" ? (e.size === 0 ? "0 B" : bytes(e.size))
        : sz ? `${bytes(sz.bytes) === "--" ? "0 B" : bytes(sz.bytes)}${sz.partial ? "+" : ""} · ${num(sz.files)} ${sz.files === 1 ? "Datei" : "Dateien"}${sz.partial ? " (mindestens)" : ""}` : "";
      const selected = fm.sel.has(fmKey(e));
      const more = e.full
        ? `<button type="button" class="btn ghost fm-goto" data-fm-goto="${i}" title="Öffnet den Ordner und zeigt den Eintrag"><span class="fm-goto-long">Ordner öffnen</span><span class="fm-goto-short">Öffnen</span></button>`
        : `<button type="button" class="fm-dots" data-fm-menu="${i}" aria-label="${esc(e.name)} Menü" title="Aktionen">···</button>`;
      return `<div class="fm-row${selected ? " sel" : ""}${fm.flash && fm.flash === fmFull(e) ? " fm-flash" : ""}" role="listitem">
          <label class="fm-checkhit"><input type="checkbox" class="fm-check" data-fm-sel="${i}" aria-label="${esc(e.name)} auswählen"${selected ? " checked" : ""}${canSel ? "" : " disabled"}></label>
          <span class="fm-ico${isDir ? " dir" : ""}">${ico}</span>
          <div class="fm-main">${name}${game}${where}<small class="muted">${[sizeText, fmWhen(e.mtime), kind].filter(Boolean).map(esc).join(" · ")}</small></div>
          <div class="fm-more">${more}</div>
        </div>`;
    }).join("") : `<p class="muted fm-empty">${deep ? (fm.search && fm.search.state === "running" ? "Noch kein Treffer …" : "Kein Treffer.")
      : fm.q && n ? "Kein Eintrag in diesem Ordner passt zur Suche." : "Dieser Ordner ist leer."}</p>`;
    if (fm.flash) {
      const row = $("#fm-list .fm-flash");
      if (row) row.scrollIntoView({ block: "center", behavior: "smooth" });
      const b = row && fm.flashFocus ? row.querySelector(".fm-open") : null;   /* zurück mit der O-Taste: der verlassene Ordner hat den Fokus */
      if (b) { try { b.focus({ preventScroll: true }); } catch { b.focus(); } }
      fm.flash = "";
      fm.flashFocus = false;
    }
    fmRenderBars();
  };

  /* ---- Suche (25.11.2026, Wunsch des Users) ----
     Ohne „Auch Unterordner“ filtert das Feld den geöffneten Ordner beim Tippen (hier im Browser). Mit dem Haken sucht die Konsole im Ordner und
     allem darunter (POST /api/v1/files/search, dann GET bis zum Ende); die Treffer ersetzen die Liste, „Ordner öffnen“ springt hin und zeigt den
     Eintrag. Regeln wie auf der Konsole (fm_search.inc): ohne * und ? ein Teil des Namens, mit ihnen der ganze Name; Groß und klein gleich. */
  const fmFold = (s) => String(s || "").toLocaleLowerCase("de-DE");
  const fmGlobRe = (q) => new RegExp(`^${fmFold(q).replace(/[.+^${}()|[\]\\]/g, "\\$&").replace(/\*/g, ".*").replace(/\?/g, ".")}$`, "su");
  const fmMatch = (q, name) => {
    if (!q) return true;
    if (/[*?]/.test(q)) { try { return fmGlobRe(q).test(fmFold(name)); } catch { return false; } }
    return fmFold(name).includes(fmFold(q));
  };
  /* der passende Teil gelb; bei Platzhaltern (der ganze Name passt) nichts markieren */
  const fmMark = (q, name) => {
    const s = String(name || "");
    if (!q || /[*?]/.test(q)) return esc(s);
    const i = fmFold(s).indexOf(fmFold(q));
    if (i < 0) return esc(s);
    return `${esc(s.slice(0, i))}<mark>${esc(s.slice(i, i + q.length))}</mark>${esc(s.slice(i + q.length))}`;
  };
  const fmParent = (p) => { const i = p.lastIndexOf("/"); return i > 0 ? p.slice(0, i) : "/"; };
  /* „Auch Unterordner“ zählt nur, wo die Konsole auch sucht: in „/“ nie. Dort bleibt der Haken gemerkt, die Liste wird aber nur gefiltert
     (vorher stand dort für immer „Die Suche beginnt …“; Prüfung 26.11.2026). */
  const fmDeepOn = () => !!(fm.deep && fm.list && fm.list.path !== "/");
  const fmSearchDeepShown = () => !!(fmDeepOn() && fm.q && fm.search && fm.search.path === fm.path);
  const fmSearchEntries = () => ((fm.search && fm.search.hits) || []).map((h) => {
    const p = String(h.path || "");
    return { name: p.slice(p.lastIndexOf("/") + 1), full: p, type: h.type === "other" ? "other" : h.type, size: h.size || 0,
             mtime: h.mtime || 0, writable: !!h.writable, title: h.title || "" };
  });
  const fmSearchRenderHead = (n) => {
    const box = $("#fm-search");
    if (!box) return;
    const d = fm.list;
    const deepOk = d && d.path !== "/";
    $("#fm-deep").disabled = !deepOk;
    $("#fm-deep").closest("label").title = deepOk ? "Sucht auch in allen Ordnern darunter. Vom Laufwerk aus: auf dem ganzen Laufwerk."
      : "Das ganze System wird nicht durchsucht. Bitte zuerst ein Laufwerk oder einen Ordner öffnen.";
    $("#fm-qx").hidden = !fm.q;
    const hits = $("#fm-hits");
    const job = $("#fm-searchjob");
    if (!fm.q) { hits.hidden = true; job.hidden = true; return; }
    hits.hidden = false;
    if (!fmDeepOn()) {
      job.hidden = true;
      txt("#fm-hits", n === 1 ? `${num(fm.sorted.length)} von 1 Eintrag in diesem Ordner` : `${num(fm.sorted.length)} von ${num(n)} Einträgen in diesem Ordner`);
      return;
    }
    const s = fm.search;
    if (!s || s.path !== fm.path) { txt("#fm-hits", "Die Suche beginnt …"); job.hidden = true; return; }
    const count = (s.hits || []).length;
    const where = `in ${s.path} und darunter`;
    if (s.state === "running") {
      txt("#fm-hits", [`${num(count)} Treffer bisher`, where].join(" · "));
      job.hidden = false;
      job.innerHTML = `<span>Sucht in ${esc(s.current || s.path)} … ${esc(num(s.scanned || 0))} Einträge geprüft</span><span class="fm-sbar"><i></i></span>`
        + `<button type="button" class="btn ghost" id="fm-scancel">Abbrechen</button>`;
      return;
    }
    job.hidden = true;
    if (s.state === "failed") { txt("#fm-hits", s.error || "Die Suche ging nicht."); return; }
    /* Sätze mit „ · “ dazwischen: jeder wird für sich übersetzt */
    txt("#fm-hits", [`${num(count)} Treffer`, where, s.truncated ? "Es gibt mehr; bitte genauer suchen." : "",
      s.state === "cancelled" ? "Abgebrochen." : "", s.error || "", `${num(s.scanned || 0)} Einträge geprüft`].filter(Boolean).join(" · "));
  };
  /* Die Konsole sucht; die Seite fragt alle 700 ms nach, solange sie läuft. Ein neuer Begriff startet eine neue Suche (die alte endet dabei). */
  const fmSearchCancel = () => api("/api/v1/files/search/cancel", { method: "POST", body: "{}" }).catch(() => {});
  const fmSearchPoll = async (seq) => {
    let fails = 0, shown = "";
    while (seq === fm.searchSeq && state.page === "files") {
      let r;
      try {
        r = await api("/api/v1/files/search", { timeoutMs: 15000 });
        fails = 0;
      } catch (e) {
        /* eine verlorene Antwort ist kein Ende: noch zweimal fragen, dann sagen, dass es nicht ging (vorher blieb „Sucht in …“ für immer stehen) */
        if (seq !== fm.searchSeq) return;
        if (++fails < 3) { await new Promise((res) => setTimeout(res, 1500)); continue; }
        fm.searching = false;
        fm.search = { ...(fm.search || { path: fm.path, hits: [] }), state: "failed", error: e.message };
        fmRender();
        return;
      }
      if (seq !== fm.searchSeq) return;
      fm.search = r;
      /* Die Liste wird nur neu gebaut, wenn sich etwas an ihr geändert hat (Stand oder Zahl der Treffer); sonst nur die Zeile darüber. Vorher entstand
         alle 700 ms alles neu: Ein Klick oder Haken, der so einen Neuaufbau überspannte, ging verloren, und der Tastaturfokus sprang weg. */
      const key = `${r.state}|${(r.hits || []).length}|${r.path}`;
      if (key !== shown) { shown = key; fmRender(); }
      else fmSearchRenderHead(fm.list ? fm.list.entries.length : 0);
      if (r.state !== "running") { fm.searching = false; return; }
      await new Promise((res) => setTimeout(res, 700));
    }
    /* die Seite wurde verlassen: Niemand fragt mehr nach, also gilt die Suche hier nicht mehr als unterwegs (beim Wiederkommen sucht fmLoad neu) */
    if (seq === fm.searchSeq) fm.searching = false;
  };
  const fmSearchStart = async () => {
    const seq = ++fm.searchSeq;
    fm.sel.clear();
    fm.search = null;
    fmRender();
    if (!fmDeepOn() || !fm.q) return;
    fm.searching = true;                             /* ab jetzt sucht die Konsole: Ein Ende vor ihrer ersten Antwort bricht dort auch ab (fmSearchStop) */
    try {
      await api("/api/v1/files/search", { method: "POST", body: JSON.stringify({ path: fm.list.path, q: fm.q }), timeoutMs: 15000 });
    } catch (e) {
      if (seq !== fm.searchSeq) return;
      fm.searching = false;
      fm.search = { state: "failed", path: fm.list.path, error: e.message, hits: [] };
      fmRender();
      return;
    }
    if (seq !== fm.searchSeq) {
      /* inzwischen beendet, und keine neue Suche unterwegs: Das Abbrechen von vorhin kam vielleicht vor dem Start an – noch einmal */
      if (!fm.searching) fmSearchCancel();
      return;
    }
    fmSearchPoll(seq);
  };
  /* Die Seite fragt nicht mehr nach und sagt deshalb selbst, wie die Suche endete: „Abbrechen“ zeigte vorher weiter „Sucht in …“ (Prüfung 26.11.2026). */
  const fmSearchStop = () => {
    fm.searchSeq++;
    if (fm.searching || (fm.search && fm.search.state === "running")) fmSearchCancel();
    fm.searching = false;
    if (fm.search && fm.search.state === "running") fm.search = { ...fm.search, state: "cancelled", current: "" };
  };
  /* Feld leeren: der Ordner steht wieder ganz da; eine laufende Suche endet */
  const fmSearchClear = () => {
    fmSearchStop();
    fm.q = "";
    fm.search = null;
    const q = $("#fm-q");
    if (q) q.value = "";
    fm.sel.clear();
    fmRender();
  };
  const fmSearchInput = () => {
    fm.q = $("#fm-q").value.trim();
    clearTimeout(fm.searchTimer);
    if (!fmDeepOn()) { fm.sel.clear(); fmRender(); return; }
    /* auf der Konsole erst, wenn eine halbe Sekunde nichts mehr getippt wurde */
    fm.searchTimer = setTimeout(() => { if (fm.q) fmSearchStart(); else fmSearchClear(); }, 500);
    if (!fm.q) fmRender();
  };

  const fmRenderBars = () => {
    const s = fmSelected();
    /* „Alle auswählen“: an, wenn alles Wählbare gewählt ist; halb, wenn nur ein Teil */
    const selectable = fmEntries().filter(fmSelectable);
    const all = $("#fm-selall");
    if (all) {
      all.disabled = !selectable.length;
      all.checked = selectable.length > 0 && s.length === selectable.length;
      all.indeterminate = s.length > 0 && s.length < selectable.length;
    }
    $("#fm-selbar").hidden = !s.length;
    txt("#fm-selcount", `${s.length} ausgewählt`);
    const allW = s.length && s.every((e) => e.writable);
    $("#fm-cut").disabled = !allW;
    $("#fm-moveto").disabled = !allW;
    $("#fm-del").disabled = !allW;
    $("#fm-cut").title = allW ? "" : "Geschützt: „/“, /dev, /proc und Verknüpfungen";
    $("#fm-moveto").title = $("#fm-cut").title;
    $("#fm-del").title = $("#fm-cut").title;
    const c = fm.clip;
    $("#fm-clipbar").hidden = !c;
    if (c) {
      const cn = c.paths.length;                     /* zwei ganze Sätze: jeder hat seinen Eintrag im Wörterbuch */
      txt("#fm-cliptext", c.from
        ? `${cn} ${cn === 1 ? "Eintrag" : "Einträge"} zum ${c.move ? "Verschieben" : "Kopieren"} gemerkt (aus ${c.from})`
        : `${cn} ${cn === 1 ? "Eintrag" : "Einträge"} zum ${c.move ? "Verschieben" : "Kopieren"} gemerkt`);
      /* solange die Konsole für das Einfügen zählt: gesperrt und „…“, wie der Knopf im Fenster „Kopieren nach“ (Prüfung 04.12.2026: Die Leiste
         zeigte nichts, und ein zweiter Klick wirkte wie ein Fehler) */
      /* auch solange der eingefügte Auftrag noch läuft: Ein zweiter Klick bekam sonst „beschäftigt“ (Prüfung 14.12.2026) */
      const pasteRuns = !!fm.pasting || (!!c.pasted && !!fm.jobActive);
      $("#fm-paste").disabled = pasteRuns || !(fm.list && fm.list.writable) || c.from === fm.path;
      txt("#fm-paste", pasteRuns ? "…" : "Hier einfügen");
      $("#fm-paste").title = c.from === fm.path ? "Erst in den Zielordner wechseln" : (fm.list && fm.list.writable ? "" : "Hierhin darf nichts kopiert werden");
    }
  };

  /* ein kleines Fenster für Namen und das Löschen */
  const fmShell = () => {
    let o = $("#fm-overlay");
    if (o) return o;
    o = document.createElement("div");
    o.id = "fm-overlay";
    o.className = "gm-overlay";
    o.hidden = true;
    o.innerHTML = `<div class="cp-dialog" role="dialog" aria-modal="true" aria-labelledby="fm-dlg-title">
        <div class="cp-head"><h3 id="fm-dlg-title"></h3>
          <button type="button" class="cp-x" data-fmd="close" aria-label="Schließen">×</button></div>
        <div id="fm-dlg-body"></div>
      </div>`;
    document.body.appendChild(o);
    o.addEventListener("click", (e) => {
      if (e.target === o) { fmClose(); return; }
      const pre = e.target.closest("[data-fm-preset]");
      if (pre) { fmPermSet(pre.dataset.fmPreset); return; }
      const b = e.target.closest("[data-fmd]");
      if (!b || b.disabled) return;
      if (b.dataset.fmd === "close") fmClose();
      else if (b.dataset.fmd === "name") fmNameOk();
      else if (b.dataset.fmd === "perm") fmPermOk();
      else if (b.dataset.fmd === "perm-undo") fmPermUndo(b);
    });
    o.addEventListener("change", (e) => { if (e.target.closest("#fm-perm")) fmPermSync(e.target); });
    o.addEventListener("input", (e) => { if (e.target.id === "fm-perm-oct") fmPermSync(e.target); });
    o.addEventListener("keydown", (e) => { if (e.key === "Enter" && e.target.id === "fm-name") { e.preventDefault(); fmNameOk(); } });
    return o;
  };
  const fmClose = () => {
    const o = $("#fm-overlay");
    if (o) { o.hidden = true; o.querySelector(".cp-dialog").classList.remove("fm-view"); $("#fm-dlg-title").removeAttribute("data-no-i18n"); }
    fm.viewSeq++;                                     /* eine noch laufende Vorschau darf nichts mehr einsetzen */
    fm.pick = null;
    if (fm.ask) { const r = fm.ask; fm.ask = null; r(null); }   /* das Fenster „Namen schon vorhanden“ wurde geschlossen */
  };

  /* Kopieren und Verschieben starten. Gibt es im Ziel schon Namen, fragt ein Fenster (wie im Prospero Manager):
     Ersetzen, Beide behalten oder Überspringen. Ersetzen legt eine Datei neben die alte und tauscht sie erst am Ende
     aus; ein Ordner wird zusammengeführt. true, wenn der Auftrag läuft. */
  const fmAskConflict = (names, ntfs, onDir) => new Promise((resolve) => {
    if (fm.ask) { const r = fm.ask; fm.ask = null; r(null); }   /* eine Frage, die noch offen stand, gilt als abgebrochen */
    const o = fmShell();
    o.querySelector(".cp-dialog").classList.remove("fm-view");
    txt("#fm-dlg-title", "Namen schon vorhanden");
    const shown = names.slice(0, 6).map((n) => `<li><code>${esc(n)}</code></li>`).join("");
    const more = names.length > 6 ? `<li class="muted">${esc(`und ${names.length - 6} weitere`)}</li>` : "";
    $("#fm-dlg-body").innerHTML = `
      <p>Im Ziel gibt es schon:</p>
      <ul class="fm-conflict-list">${shown}${more}</ul>
      <p class="muted" style="font-size:12px">${onDir ? "Im Ziel ist das ein Ordner; eine Datei ersetzt ihn nicht. „Beide behalten“ legt die Datei mit „(2)“ im Namen daneben." : ntfs ? "Auf einem NTFS-Laufwerk ersetzt die App nichts. „Beide behalten“ legt die neue Fassung mit „(2)“ im Namen daneben." : "Ordner werden zusammengeführt; gleichnamige Dateien darin werden ersetzt."}</p>
      <div class="cp-actions">
        <button type="button" class="btn" data-fmc="">Abbrechen</button>
        <button type="button" class="btn" data-fmc="skip">Überspringen</button>
        <button type="button" class="btn${ntfs || onDir ? " primary" : ""}" data-fmc="keep">Beide behalten</button>
        ${ntfs || onDir ? "" : `<button type="button" class="btn primary" data-fmc="replace">Ersetzen</button>`}
      </div>`;
    fm.ask = resolve;
    o.hidden = false;
    $("#fm-dlg-body").querySelectorAll("[data-fmc]").forEach((b) => b.addEventListener("click", () => {
      const r = fm.ask;
      fm.ask = null;
      if (r) r(b.dataset.fmc || null);
    }));
  });
  const fmTransfer = async (move, paths, dest) => {
    const send = (conflict) => api(`/api/v1/files/${move ? "move" : "copy"}`, {
      method: "POST", body: JSON.stringify(conflict ? { paths, dest, conflict } : { paths, dest }), timeoutMs: 120000,
    });
    try { await send(); return true; } catch (e) {
      const names = e.data && Array.isArray(e.data.conflicts) ? e.data.conflicts : [];
      if (!(e.status === 409 && e.code === "exists" && names.length)) { toast(e.message, "error"); return false; }
      const choice = await fmAskConflict(names, fmIsNtfs(dest));
      if (!choice) return false;
      try { await send(choice); return true; } catch (e2) { toast(e2.message, "error"); return false; }
    }
  };

  /* ⋯ Menü je Zeile */
  let fmMenuEl = null, fmMenuIdx = -1;
  const fmMenuClose = () => {
    if (fmMenuEl) { fmMenuEl.remove(); fmMenuEl = null; fmMenuIdx = -1; }
  };
  const FM_TEXT_EXT = /\.(txt|cfg|ini|conf|config|json|yaml|yml|toml|sh|py|js|ts|log|csv|md|xml|html?|css|bat|cmd|properties|env|lst|m3u|pls|nfo|diz|reg|inf|htaccess|gitignore)$/i;
  const fmMenuOpen = (i, btn) => {
    fmMenuClose();
    const e = fmEntries()[i];
    if (!e) return;
    fmMenuIdx = i;
    const isFile = e.type === "file";
    const isDir = fmIsDir(e);
    const full = fmFull(e);
    const fullEnc = encodeURIComponent(full);
    const items = [];
    if (isFile) items.push(`<button type="button" data-fmma="view" data-fmmi="${i}">Ansehen</button>`);
    const ntfs = fmIsNtfs(full);                       /* NTFS: anlegen und löschen, nie ändern oder umbenennen */
    if (isFile && FM_TEXT_EXT.test(e.name) && !ntfs) items.push(`<button type="button" data-fmma="edit" data-fmmi="${i}">Bearbeiten</button>`);
    if (isFile) items.push(`<a href="/api/v1/files/download?path=${fullEnc}" download>Herunterladen</a>`);
    if (isDir && !fm.sizes.has(full)) items.push(`<button type="button" data-fmma="size" data-fmmi="${i}">Größe berechnen</button>`);
    if (e.writable && !ntfs) {
      items.push(`<div class="fm-menu-sep"></div>`);
      items.push(`<button type="button" data-fmma="ren" data-fmmi="${i}">Umbenennen</button>`);
      if (isFile || e.type === "dir") items.push(`<button type="button" data-fmma="perm" data-fmmi="${i}">Berechtigungen …</button>`);
    }
    items.push(`<div class="fm-menu-sep"></div>`);
    items.push(`<button type="button" data-fmma="copy" data-fmmi="${i}">Kopieren nach …</button>`);
    if (e.writable) items.push(`<button type="button" data-fmma="move" data-fmmi="${i}">Verschieben nach …</button>`);
    if (e.writable) {
      items.push(`<div class="fm-menu-sep"></div>`);
      items.push(`<button type="button" class="fm-menu-danger" data-fmma="del1" data-fmmi="${i}">Löschen</button>`);
    }
    const menu = document.createElement("div");
    menu.className = "fm-menu";
    menu.innerHTML = items.join("");
    btn.closest(".fm-more").appendChild(menu);
    fmMenuEl = menu;
    oPush(() => fmMenuEl === menu, fmMenuClose, () => $(`#fm-list [data-fm-menu="${i}"]`) || btn);
    const br = menu.getBoundingClientRect();
    if (br.bottom > window.innerHeight - 8) { menu.style.top = "auto"; menu.style.bottom = "calc(100% + 4px)"; }
  };

  /* Zielordner-Auswahl Dialog */
  const fmPickDest = async (title, srcPath, move, onStarted) => {
    const srcs = Array.isArray(srcPath) ? srcPath : [srcPath];       /* ein Eintrag oder die ganze Auswahl */
    fm.pick = { path: fm.path };
    if (!fm.places || !fm.places.length) await fmLoadPlaces();
    const o = fmShell();
    o.querySelector(".cp-dialog").classList.add("fm-view");
    txt("#fm-dlg-title", title);
    const render = async () => {
      const pp = fm.pick ? fm.pick.path : fm.path;
      $("#fm-dlg-body").innerHTML = `<p class="muted" style="padding:4px 0 8px">wird geladen …</p>`;
      o.hidden = false;
      let d;
      try { d = await api(`/api/v1/files/list?path=${encodeURIComponent(pp)}`); }
      catch (er) {
        $("#fm-dlg-body").innerHTML = `<p class="cp-err">${esc(er.message)}</p>
          <div class="cp-actions"><button type="button" class="btn" data-fmd="close">Abbrechen</button></div>`;
        return;
      }
      if (!fm.pick) return;
      fm.pick.path = d.path;
      /* ein NTFS-Stick liegt nicht unter „/“ der Konsole: seine Leiste beginnt bei ihm, wie die des Dateimanagers (Prüfung 23.11.2026) */
      const ntfsPick = fmIsNtfs(d.path);
      const parts = d.path === "/" ? ["/"] : ntfsPick ? d.path.slice(1).split("/") : ["", ...d.path.slice(1).split("/")];
      const crumbs = parts.map((p, i) => {
        const full = ntfsPick ? `/${parts.slice(0, i + 1).join("/")}` : i === 0 ? "/" : parts.slice(0, i + 1).join("/");
        return i === parts.length - 1
          ? `<b>${esc(p || "/")}</b>`
          : `<button type="button" class="fm-pick-nav" data-fmpicknav="${esc(full)}">${esc(p || "/")}</button>`;
      }).join(" / ");
      const dirs = d.entries.filter((e) => e.type === "dir" || e.type === "dirlink");
      /* Knöpfe, damit man auch mit der Tastatur hindurchkommt; „.. (Übergeordnet)“ ist kein Name und wird übersetzt (Prüfrunde 16.12.2026) */
      const rows = (d.parent ? [`<button type="button" class="fm-pick-row og-row" data-fmpicknav="${esc(d.parent)}"><span class="fm-ico dir">${FM_ICO.dir}</span><span class="fm-up">.. (Übergeordnet)</span></button>`] : [])
        .concat(dirs.map((e) => `<button type="button" class="fm-pick-row og-row" data-fmpicknav="${esc(fmJoin(d.path, e.name))}"><span class="fm-ico dir">${FM_ICO.dir}</span><span class="fm-name">${esc(e.name)}</span></button>`))
        .join("");
      /* die Laufwerke und Orte der Konsole: von jedem Ordner aus ein Sprung dorthin */
      const inPlace = (pl) => d.path === pl.path || d.path.startsWith(pl.path === "/" ? "/" : `${pl.path}/`);
      /* nur der genaueste Ort leuchtet: „Ganzes System“ (/) umfasst jeden Pfad, soll aber nicht neben der SSD blau sein */
      const best = (fm.places || []).filter(inPlace).reduce((a, b) => (!a || b.path.length > a.path.length ? b : a), null);
      const places = (fm.places || []).map((pl) => {
        const here = pl === best;
        return `<button type="button" class="fm-pick-place" data-fmpicknav="${esc(pl.path)}" title="${esc(pl.path)}"${here ? ' aria-current="true"' : ""}>${esc(pl.label)}</button>`;
      }).join("");
      const canDrop = !!d.writable;
      const parentOf = (p) => (p.includes("/") ? p.slice(0, p.lastIndexOf("/")) || "/" : "/");
      const sameDir = srcs.every((p) => parentOf(p) === d.path);
      const okLbl = move ? "Hierhin verschieben" : "Hierhin kopieren";
      const okTip = !canDrop ? "Hierher nicht möglich" : (move && sameDir) ? "Schon im Zielordner" : "";
      const okDis = !canDrop || (move && sameDir);
      $("#fm-dlg-body").innerHTML = `
        ${places ? `<div class="fm-pick-places" id="fm-pick-places">${places}</div>` : ""}
        <p class="fm-pick-crumb" id="fm-pick-crumb">${crumbs}</p>
        <div class="fm-pick-list" id="fm-pick-list">${rows || `<p class="fm-pick-empty">Keine Unterordner</p>`}</div>
        <p class="muted" style="font-size:12px;margin:0 0 10px">Aktuell: <b>${esc(d.path)}</b></p>
        <div class="cp-actions">
          <button type="button" class="btn" data-fmd="close">Abbrechen</button>
          <button type="button" class="btn primary" id="fm-pick-ok"${okDis ? " disabled" : ""} title="${esc(okTip)}">${esc(okLbl)}</button>
        </div>`;
      for (const box of [$("#fm-pick-list"), $("#fm-pick-places"), $("#fm-pick-crumb")]) {
        if (!box) continue;
        box.addEventListener("click", (ev) => {
          const row = ev.target.closest("[data-fmpicknav]");
          if (!row || !fm.pick) return;
          fm.pick.path = row.dataset.fmpicknav;
          render();
        });
      }
      const okBtn = $("#fm-pick-ok");
      if (okBtn && !okBtn.disabled) {
        okBtn.addEventListener("click", async () => {
          okBtn.disabled = true; okBtn.textContent = "…";
          const dest = fm.pick ? fm.pick.path : d.path;
          const started = await fmTransfer(move, srcs, dest);
          fm.pick = null;
          fmClose();
          if (started) { fm.jobSeenAgo = Infinity; if (onStarted) onStarted(); fmFollow(); }
        });
      }
    };
    await render();
  };

  /* Löschen: erst fragen, dann löschen (06.11.2026; vorher ging es sofort). Das Fenster nennt, was weggeht: die Namen, ob
     Ordner oder Datei (mit Größe), den Ordner, in dem sie liegen – und sobald die Konsole gezählt hat, wie viele Dateien
     und wie viel Platz. Erst „Löschen“ startet, mit dem Kennwort des Plans (einmal, genau diese Liste); „Abbrechen“ hat den
     Fokus, ein Enter löscht also nichts. Schließen, × und ein Klick daneben löschen nichts. */
  const FM_DEL_SHOWN = 6;
  /* Systembereich: alles außer /data, USB, M.2 und NTFS (wie system_area in src/filemgr.c) */
  const fmSystemPath = (p) => !/^\/(data|mnt\/usb\d+|mnt\/ext\d+|ntfs\d+)(\/|$)/.test(p);
  const fmAskDelete = async (list, fromSelection) => {
    const rows = list.filter((e) => e && e.writable);
    if (!rows.length) return;
    const paths = rows.map(fmFull);
    const o = fmShell();
    o.querySelector(".cp-dialog").classList.remove("fm-view");
    txt("#fm-dlg-title", rows.length > 1 ? `${rows.length} Einträge löschen?` : fmIsDir(rows[0]) ? "Ordner löschen?" : "Datei löschen?");
    /* Treffer der Unterordner-Suche liegen nicht im offenen Ordner: Jeder steht mit seinem ganzen Pfad da, und die Zeile „Ordner: …“ entfällt
       (vorher stand dort der durchsuchte Ordner, und gleichnamige Treffer waren nicht zu unterscheiden; Prüfung 26.11.2026). */
    const deepRows = rows.some((e) => e.full);
    const names = rows.slice(0, FM_DEL_SHOWN).map((e) => `<li><code>${esc(deepRows ? fmFull(e) : e.name)}</code> <span class="muted">${esc(fmIsDir(e) ? "Ordner" : bytes(e.size))}</span></li>`).join("");
    const more = rows.length > FM_DEL_SHOWN ? `<li class="muted">${esc(`und ${rows.length - FM_DEL_SHOWN} weitere`)}</li>` : "";
    const hasDir = rows.some(fmIsDir);
    $("#fm-dlg-body").innerHTML = `
      <p>Das wird endgültig gelöscht:</p>
      <ul class="fm-conflict-list fm-del-list">${names}${more}</ul>
      ${deepRows ? "" : `<p class="muted fm-del-in">${esc(`Ordner: ${fm.path}`)}</p>`}
      <p class="muted fm-del-sum" id="fm-del-sum">${hasDir ? "Die Konsole zählt nach …" : ""}</p>
      <p class="fm-del-warn">Das lässt sich nicht rückgängig machen.</p>
      ${hasDir ? `<p class="fm-del-warn">Ordner werden mit allem gelöscht, was darin liegt.</p>` : ""}
      ${paths.some(fmSystemPath) ? `<p class="fm-del-warn">⚠ Systembereich der Konsole: Ein Fehlgriff kann Spiele, Apps, Spielstände oder die Konsole selbst unbrauchbar machen.</p>` : ""}
      <p class="cp-err" id="fm-del-err" hidden></p>
      <div class="cp-actions">
        <button type="button" class="btn" id="fm-del-no" data-fmd="close">Abbrechen</button>
        <button type="button" class="btn danger" id="fm-del-go" disabled>Löschen</button>
      </div>`;
    o.hidden = false;
    $("#fm-del-no").focus();
    const mine = ++fm.viewSeq;                         /* fmClose zählt hoch: eine späte Antwort darf nichts mehr einsetzen */
    const fail = (er) => {
      if (mine !== fm.viewSeq) return;
      $("#fm-del-sum").textContent = "";
      const box = $("#fm-del-err");
      box.textContent = er.message;
      box.hidden = false;
      $("#fm-del-go").disabled = true;
    };
    let plan = null;
    try {
      plan = await api("/api/v1/files/delete/plan", { method: "POST", body: JSON.stringify({ paths }), timeoutMs: 60000 });
    } catch (er) { fail(er); return; }
    if (mine !== fm.viewSeq) return;
    if (hasDir) {
      const n = Number(plan.files) || 0;
      /* zwei Textstücke: „… · {1}“ als Ganzes träfe ein anderes Muster („{0} Dateien · {1}“) und ließe „Insgesamt“ stehen */
      /* plan.partial: die Konsole zählt höchstens 8 s (12.12.2026: 205.000 Dateien auf einem USB-Stick) – dann „mehr als“, den Rest zählt das Löschen selbst */
      /* bis zum Ende der 8 s nur Ordner gesehen: kein „Mehr als 0 Dateien“ (Prüfung 13.12.2026) */
      /* partial is also a folder that could not be read (filemgr.c): not always "sehr viele Ordner"; no "mehr als --" for 0 bytes (review 14.12.2026) */
      $("#fm-del-sum").innerHTML = plan.partial && n === 0
        ? `<span>${esc("Nicht alles ließ sich zählen: Die Konsole zählt beim Löschen weiter.")}</span>`
        : plan.partial
        ? `<span>Mehr als ${num(n)} Dateien</span>${plan.bytes > 0 ? ` · <span>mehr als ${esc(bytes(plan.bytes))}</span>` : ""}`
        : `<span>${n === 0 ? "Insgesamt keine Dateien" : n === 1 ? "Insgesamt 1 Datei" : `Insgesamt ${num(n)} Dateien`}</span> · <span>${esc(bytes(plan.bytes || 0))}</span>`;
    }
    const go = $("#fm-del-go");
    go.disabled = false;
    go.addEventListener("click", async () => {
      go.disabled = true;
      /* Die Konsole zählt den Baum vor ihrer Antwort noch einmal durch: so lange warten wie beim Kopieren, nicht 8 s. Blieb die Antwort aus
         oder wurde das Fenster inzwischen geschlossen, kann der Auftrag trotzdem laufen: seine Anzeige folgt ihm dann auch (Prüfung
         04.12.2026: vorher „Die Konsole antwortet nicht.“, während sie löschte, ohne Balken und mit alter Liste). */
      try {
        await api("/api/v1/files/delete", { method: "POST", body: JSON.stringify({ paths: plan.paths, confirm: plan.confirm }), timeoutMs: 120000 });
      } catch (er) {
        if (mine === fm.viewSeq) fail(er);
        if (!er.status) { fm.jobSeenAgo = Infinity; fmFollow(); }
        return;
      }
      fm.jobSeenAgo = Infinity;
      fmFollow();
      if (mine !== fm.viewSeq) return;
      fmClose();
      if (fromSelection) fm.sel.clear();
    });
  };

  /* Einzelnen Eintrag löschen (ohne Mehrfachauswahl) */
  const fmDeleteOne = (i) => fmAskDelete([fmEntries()[i]], false);

  /* Texteditor */
  const FM_EDIT_MAX = 65536;
  const fmSaveEdit = async (path, content) => {
    const ctl = new AbortController();
    const stop = setTimeout(() => ctl.abort(), 30000);       /* not "…" for ever when the console does not answer */
    let r;
    try {
      r = await fetch(`/api/v1/files/write?path=${encodeURIComponent(path)}`, {
        method: "POST",
        headers: { "Content-Type": "text/plain; charset=utf-8" },
        body: content,
        signal: ctl.signal,
      });
    } catch (er) {
      throw new Error(er && er.name === "AbortError" ? "Die Konsole antwortet nicht." : er.message);
    } finally { clearTimeout(stop); }
    if (!r.ok) {
      let m = "";
      try { m = (await r.json()).message; } catch { }
      throw new Error(m || `HTTP ${r.status}`);
    }
  };
  const fmEdit = async (i) => {
    const e = fmEntries()[i];
    if (!e) return;
    const full = fmFull(e);
    const url = `/api/v1/files/view?path=${encodeURIComponent(full)}&max=${FM_EDIT_MAX}`;
    const o = fmShell();
    o.querySelector(".cp-dialog").classList.add("fm-view");
    $("#fm-dlg-title").setAttribute("data-no-i18n", "");
    txt("#fm-dlg-title", e.name);
    $("#fm-dlg-body").innerHTML = `<p class="muted">wird geladen …</p>`;
    o.hidden = false;
    const mine = ++fm.viewSeq;
    const ctl = new AbortController();
    const stop = setTimeout(() => ctl.abort(), 30000);
    try {
      const r = await fetch(url, { cache: "no-store", signal: ctl.signal });
      if (!r.ok) {
        let m = "";
        try { m = (await r.json()).message; } catch { }
        throw new Error(m || `HTTP ${r.status}`);
      }
      /* decoded by hand: a file that is not clean UTF-8, or whose line ends a textarea would change (it gives LF only), is not
         saved back from here (it would come back changed); CRLF alone is kept (audit 13.11.2026, N-2) */
      const buf = await r.arrayBuffer();
      clearTimeout(stop);                                    /* the wait runs to the end of the body */
      if (mine !== fm.viewSeq) return;
      let text, exact = true;
      try { text = new TextDecoder("utf-8", { fatal: true, ignoreBOM: true }).decode(buf); } catch {
        text = new TextDecoder("utf-8", { ignoreBOM: true }).decode(buf); exact = false;
      }
      const nlAll = (text.match(/\n/g) || []).length, nlCr = (text.match(/\r\n/g) || []).length;
      const eolCrlf = nlCr > 0 && nlCr === nlAll;
      if (/\r(?!\n)/.test(text) || (nlCr > 0 && !eolCrlf)) exact = false;
      const truncated = r.headers.get("X-Fm-Truncated") === "1";
      const total = Number(r.headers.get("X-Fm-Size"));
      if (truncated) {
        $("#fm-dlg-body").innerHTML = `<p class="cp-err">Diese Datei ist zu groß für den Editor (${bytes(total)}, Limit 64 KiB). Bitte herunterladen, bearbeiten und wieder hochladen.</p>
          <div class="cp-actions"><button type="button" class="btn" data-fmd="close">Schließen</button></div>`;
        return;
      }
      if (!e.writable || !exact || fmIsNtfs(full)) {
        $("#fm-dlg-body").innerHTML = `<pre class="fm-view-text"></pre>
          <p class="muted fm-view-note">${esc(bytes(e.size))} · ${esc(fmWhen(e.mtime))} · <em>${fmIsNtfs(full) ? "Auf einem NTFS-Laufwerk lassen sich Dateien nicht ändern, nur neu anlegen und löschen." : e.writable ? "Nur ansehen: andere Zeichenkodierung oder gemischte Zeilenenden, hier würde das Speichern die Datei verändern. Bitte herunterladen, bearbeiten und wieder hochladen." : "schreibgeschützt"}</em></p>
          <div class="cp-actions"><button type="button" class="btn" data-fmd="close">Schließen</button></div>`;
        $("#fm-dlg-body .fm-view-text").textContent = text || "(leer)";
        return;
      }
      $("#fm-dlg-body").innerHTML = `<textarea class="fm-edit-area" id="fm-edit-ta" spellcheck="false" data-no-i18n autocomplete="off" autocorrect="off" autocapitalize="off"></textarea>
        <p class="muted fm-view-note" id="fm-edit-note">${esc(bytes(e.size))} · ${esc(fmWhen(e.mtime))}</p>
        <p class="cp-err" id="fm-edit-err" hidden></p>
        <div class="cp-actions">
          <button type="button" class="btn" data-fmd="close">Schließen</button>
          <button type="button" class="btn primary" id="fm-edit-save">Speichern</button>
        </div>`;
      $("#fm-edit-ta").value = text;
      $("#fm-edit-ta").focus();
      $("#fm-edit-save").addEventListener("click", async () => {
        const btn = $("#fm-edit-save");
        btn.disabled = true; btn.textContent = "…";
        const err = $("#fm-edit-err");
        err.hidden = true;
        try {
          const val = $("#fm-edit-ta").value;                  /* the textarea gives LF; a file with CRLF gets its CRLF back */
          await fmSaveEdit(full, eolCrlf ? val.replace(/\n/g, "\r\n") : val);
          txt("#fm-edit-note", "Gespeichert ✓");
          btn.textContent = "Gespeichert";
          setTimeout(() => { if (btn) { btn.disabled = false; btn.textContent = "Speichern"; } }, 2000);
          fmLoad(fm.want || fm.path, true);
        } catch (ex) {
          err.textContent = ex.message; err.hidden = false;
          btn.disabled = false; btn.textContent = "Speichern";
        }
      });
    } catch (er) {
      clearTimeout(stop);
      if (mine !== fm.viewSeq) return;
      const msg = er && er.name === "AbortError" ? "Die Konsole antwortet nicht." : er.message;
      $("#fm-dlg-body").innerHTML = `<p class="cp-err">${esc(msg)}</p>
        <div class="cp-actions"><button type="button" class="btn" data-fmd="close">Schließen</button></div>`;
    }
  };

  let fmNameAct = null;
  const fmAskName = (title, label, value, act) => {
    const o = fmShell();
    txt("#fm-dlg-title", title);
    $("#fm-dlg-body").innerHTML = `<label class="fm-field"><span>${esc(label)}</span>
        <input type="text" id="fm-name" autocomplete="off" spellcheck="false" maxlength="255" value="${esc(value)}"></label>
      <p class="cp-err" id="fm-name-err" hidden></p>
      <div class="cp-actions"><button type="button" class="btn" data-fmd="close">Abbrechen</button>
        <button type="button" class="btn primary" data-fmd="name">OK</button></div>`;
    fmNameAct = act;
    o.hidden = false;
    const inp = $("#fm-name");
    inp.focus();
    const dot = value.lastIndexOf(".");
    inp.setSelectionRange(0, dot > 0 ? dot : value.length);
  };
  const fmNameOk = async () => {
    const v = $("#fm-name").value.trim();
    const err = $("#fm-name-err");
    if (!v || v === "." || v === ".." || /[\/\\]/.test(v)) { err.textContent = "Bitte einen Namen ohne / und \\ eingeben."; err.hidden = false; return; }
    try {
      await fmNameAct(v);
      fmClose();
      fmLoad(fm.want || fm.path, true);
    } catch (e) { err.textContent = e.message; err.hidden = false; }
  };

  /* Berechtigungen (11.12.2026, Vorschlag eines Nutzers): die Rechte einer Datei oder eines Ordners, auf Wunsch auch für alles darin.
     Hilft, wenn sich ein Ordner sonst nicht ersetzen lässt (Zugriff verweigert, auch über FTP). Der Warnhinweis steht immer da; ändern
     geht ohne weitere Rückfrage. */
  const FM_PERM_WHO = [["Besitzer", 6], ["Gruppe", 3], ["Andere", 0]];
  const FM_PERM_WHAT = [["Lesen", 4], ["Schreiben", 2], ["Ausführen", 1]];
  const fmPermText = (m) => FM_PERM_WHO.map(([, sh]) => FM_PERM_WHAT.map(([, b], k) => ((m >> sh) & b ? "rwx"[k] : "-")).join("")).join("");
  let fmPermEntry = null;
  const fmPerm = (en) => {
    fmPermEntry = en;
    const o = fmShell();
    const dir = en.type === "dir";
    const m = Number.isInteger(en.mode) ? en.mode & 0o777 : 0o755;
    txt("#fm-dlg-title", "Berechtigungen");
    $("#fm-dlg-body").innerHTML = `<div id="fm-perm">
      <p class="fm-perm-name"><b data-no-i18n>${esc(en.name)}</b>${Number.isInteger(en.mode) ? ` <span class="muted">· Jetzt: <code>${fmPermText(en.mode & 0o777)}</code> <code>${(en.mode & 0o777).toString(8).padStart(3, "0")}</code></span>` : ""}</p>
      <table class="fm-perm-grid"><thead><tr><th></th>${FM_PERM_WHAT.map(([w], k) => `<th id="fm-perm-what${k}">${esc(w)}</th>`).join("")}</tr></thead><tbody>
        ${FM_PERM_WHO.map(([who, sh], i) => `<tr><th id="fm-perm-who${i}">${esc(who)}</th>${FM_PERM_WHAT.map(([, b], k) =>
          `<td><input type="checkbox" data-perm-bit="${b << sh}"${m & (b << sh) ? " checked" : ""} aria-labelledby="fm-perm-who${i} fm-perm-what${k}"></td>`).join("")}</tr>`).join("")}
      </tbody></table>
      <div class="fm-perm-row"><label class="fm-field"><span>Als Zahl</span>
        <input type="text" id="fm-perm-oct" inputmode="numeric" maxlength="3" autocomplete="off" value="${m.toString(8).padStart(3, "0")}"></label>
        <div class="fm-perm-presets"><button type="button" class="btn" data-fm-preset="777">777 · alle dürfen alles</button>
          <button type="button" class="btn" data-fm-preset="755">755</button><button type="button" class="btn" data-fm-preset="644">644</button></div></div>
      ${dir ? `<label class="fm-perm-check"><input type="checkbox" id="fm-perm-deep"> Auch für alles darin (Unterordner und Dateien)</label>
        <p class="muted">Ordner behalten das Recht zum Öffnen, wo Lesen erlaubt ist.</p>` : ""}
      <div class="cp-warn"><b>⚠ Vorsicht:</b> <span>Falsche Berechtigungen können Apps, Spiele oder Spielstände unbrauchbar machen. Nur ändern, wenn klar ist, wofür – zum Beispiel, wenn sich ein Ordner sonst nicht ersetzen lässt.</span></div>
      <div class="cp-warn" id="fm-perm-deepwarn" hidden><b>⚠ Gilt für jede Datei und jeden Ordner darin.</b> <span>Die bisherigen Rechte merkt sich die App für „Rückgängig“ (bis 50 000 Einträge, bis zur nächsten Änderung).</span></div>
      <div class="fm-perm-undo" id="fm-perm-undo" hidden></div>
      <p class="cp-err" id="fm-perm-err" hidden></p>
      <div class="cp-actions"><button type="button" class="btn" data-fmd="close">Abbrechen</button>
        <button type="button" class="btn primary" data-fmd="perm">Ändern</button></div></div>`;
    o.hidden = false;
    fmPermUndoShow(en);
  };
  /* Rückgängig (11.12.2026): Die App merkt sich die alten Rechte der letzten Änderung. Steht dieser Eintrag dort, bietet das Fenster
     den Weg zurück an – auch nach dem Neuladen der Seite und einem Neustart der App (files-chmod-undo.bin). */
  const fmPermUndoLine = (u) => `<span>${esc(`Zuletzt geändert auf ${u.new_mode}${u.entries === 1 ? ", dazu 1 Eintrag darin" : u.entries ? `, dazu ${u.entries} Einträge darin` : ""}.`)}</span>
      <button type="button" class="btn" data-fmd="perm-undo">Rückgängig: zurück auf ${esc(u.old_mode)}</button>`;
  const fmPermUndoShow = async (en) => {
    const path = fmFull(en);
    let u = null;
    try { u = await api("/api/v1/files/chmod/undo"); } catch { return; }
    const box = $("#fm-perm-undo");
    if (!box || fmPermEntry !== en || !u || !u.available || u.path !== path) return;
    box.innerHTML = fmPermUndoLine(u);
    box.hidden = false;
  };
  /* Steht das Fenster noch da, in dem „Ändern“ gedrückt wurde? Ein großer Ordner braucht lange; wer es schließt und ein anderes öffnet,
     bekommt die späte Antwort als Meldung und nicht in das neue Fenster (Prüfrunde 16.12.2026). */
  const fmPermOpen = (en) => fmPermEntry === en && !!$("#fm-perm") && !fmShell().hidden;
  const fmPermUndo = async (b) => {
    if (!fmPermEntry) return;
    const en = fmPermEntry;
    b.disabled = true;
    try {
      const r = await api("/api/v1/files/chmod/undo", { method: "POST", body: JSON.stringify({ path: fmFull(en) }), timeoutMs: 120000 });
      if (fmPermOpen(en)) fmClose();
      toast(r.message || "Alte Rechte wiederhergestellt.", r.failed ? "error" : undefined);
      fmLoad(fm.path, true);
    } catch (e) {
      const err = fmPermOpen(en) ? $("#fm-perm-err") : null;
      if (err) { err.textContent = e.message; err.hidden = false; } else toast(e.message, "error");
      b.disabled = false;
    }
  };
  const fmPermSet = (oct) => {
    const m = parseInt(oct, 8);
    $("#fm-perm-oct").value = oct;
    for (const c of document.querySelectorAll("#fm-perm [data-perm-bit]")) c.checked = !!(m & +c.dataset.permBit);
    $("#fm-perm-err").hidden = true;
  };
  const fmPermSync = (t) => {
    if (t.id === "fm-perm-deep") { $("#fm-perm-deepwarn").hidden = !t.checked; return; }
    if (t.id === "fm-perm-oct") {
      if (/^[0-7]{3}$/.test(t.value)) fmPermSet(t.value);
      return;
    }
    let m = 0;
    for (const c of document.querySelectorAll("#fm-perm [data-perm-bit]")) if (c.checked) m |= +c.dataset.permBit;
    $("#fm-perm-oct").value = m.toString(8).padStart(3, "0");
  };
  const fmPermOk = async () => {
    const oct = $("#fm-perm-oct").value.trim(), err = $("#fm-perm-err");
    if (!/^[0-7]{3}$/.test(oct)) { err.textContent = "Bitte drei Ziffern von 0 bis 7 eingeben, z. B. 755."; err.hidden = false; return; }
    const deep = !!($("#fm-perm-deep") && $("#fm-perm-deep").checked);
    const btn = document.querySelector('#fm-perm [data-fmd="perm"]');
    btn.disabled = true;
    const en = fmPermEntry;
    try {
      const r = await api("/api/v1/files/chmod", { method: "POST", body: JSON.stringify({ path: fmFull(en), mode: oct, recursive: deep }), timeoutMs: 120000 });
      fmLoad(fm.path, true);
      const here = fmPermOpen(en);
      if (!here || (!r.undo && !r.undo_full)) { if (here) fmClose(); toast(r.message || "Berechtigungen geändert.", r.failed ? "error" : undefined); return; }
      /* das Ergebnis im Fenster, mit dem Weg zurück daneben */
      const old = Number.isInteger(fmPermEntry.mode) ? (fmPermEntry.mode & 0o777).toString(8).padStart(3, "0") : "";
      $("#fm-dlg-body").innerHTML = `<div id="fm-perm">
        <p class="fm-perm-name"><b data-no-i18n>${esc(fmPermEntry.name)}</b></p>
        <p class="${r.failed ? "cp-err" : "fm-perm-done"}">${esc(r.message || "Berechtigungen geändert.")}</p>
        ${r.undo_full ? `<p class="muted">Rückgängig ist hier nicht möglich: mehr als 50 000 Einträge.</p>` : ""}
        <p class="cp-err" id="fm-perm-err" hidden></p>
        <div class="cp-actions">${r.undo ? `<button type="button" class="btn" data-fmd="perm-undo">${old ? `Rückgängig: zurück auf ${old}` : "Rückgängig"}</button>` : ""}
          <button type="button" class="btn primary" data-fmd="close">Fertig</button></div></div>`;
    } catch (e) { if (!fmPermOpen(en)) toast(e.message, "error"); err.textContent = e.message; err.hidden = false; btn.disabled = false; }
  };

  /* Löschen der Auswahl: fragt zuerst (fmAskDelete), der Plan der Konsole liefert das Kennwort. */
  const fmDelete = () => fmAskDelete(fmSelected(), true);

  /* der laufende Auftrag (Kopieren, Verschieben, Löschen) */
  const FM_KIND = { copy: "Kopieren", move: "Verschieben", delete: "Löschen" };
  const fmFollow = async () => {
    clearTimeout(fm.poll);
    const my = fm.gen = (fm.gen || 0) + 1;
    let j = null;
    try { j = await api("/api/v1/files/job"); } catch {
      /* eine verlorene Antwort (WLAN) beendet die Anzeige nicht: gleich noch einmal */
      if (my === fm.gen) fm.poll = setTimeout(fmFollow, 2500);
      return;
    }
    if (my !== fm.gen) return;
    const active = !!(j && j.active);
    if (active !== !!fm.jobActive) { fm.jobActive = active; if (fm.clip && fm.clip.pasted) fmRenderBars(); }
    const box = $("#fm-job");
    if (!j || (!j.active && j.state === "idle")) { box.hidden = true; return; }
    box.hidden = false;
    const what = FM_KIND[j.kind] || "Vorgang";
    /* Kopieren und Verschieben zählen zuerst im Auftrag, was sie mitnehmen (12.12.2026: 205.000 Dateien auf einem USB-Stick brauchten
       länger, als die Seite auf die Antwort wartete). Ohne Prozent: wie viel es wird, steht erst danach fest. */
    if (j.active && j.state === "counting") {
      fm.jobSeenAgo = Infinity;
      /* wie beim laufenden Auftrag: ein Löschen hat kein Ziel, es zeigt seinen Ordner (Prüfung 13.12.2026) */
      const route = j.kind === "delete" ? (j.from ? `Ordner: ${j.from}` : "")
        : j.dest ? (j.from ? `von ${j.from} nach ${j.dest}` : `Ziel: ${j.dest}`) : "";
      const head = j.kind === "delete" ? "Löschen: zähle Dateien …" : j.kind === "move" ? "Verschieben: zähle Dateien …" : "Kopieren: zähle Dateien …";
      /* Ordner mit (Test 13.12.2026: 200.000 leere Ordner zählten lange „0 Dateien“) */
      const counted = `${num(j.files_total)} Dateien gezählt${j.folders_total > 0 ? ` · ${num(j.folders_total)} Ordner` : ""}`;
      const size = j.bytes_total > 0 ? ` · ${esc(bytes(j.bytes_total))}` : "";
      const since = j.elapsed_s > 0 ? ` · seit ${esc(ptDur(j.elapsed_s))}` : "";
      paintJob(box, `<p class="cp-num"><b>${esc(head)}</b></p>
        ${route ? `<p class="muted cp-cur">${esc(route)}</p>` : ""}
        <p class="muted cp-cur">${counted}${size}${since}</p>
        <p class="muted cp-cur">${j.kind === "delete" ? "Danach beginnt das Löschen." : "Danach prüft die Konsole den Platz im Ziel und beginnt."}</p>
        ${j.current ? `<p class="muted cp-cur"><code>${esc(j.current)}</code></p>` : ""}`,
        `<button type="button" class="btn" id="fm-cancel">Abbrechen</button>`);
      fm.poll = setTimeout(fmFollow, 800);
      return;
    }
    if (j.active) {
      fm.jobSeenAgo = Infinity;
      const pc = Math.max(0, Math.min(100, Math.floor(Number(j.percent) || 0)));
      const amount = j.bytes_total > 0 ? `${j.bytes_done > 0 ? esc(bytes(j.bytes_done)) : "0 B"} von ${esc(bytes(j.bytes_total))}` : `${num(j.files_done)} von ${num(j.files_total)} Dateien`;
      /* Geschwindigkeit und Restzeit, solange etwas kopiert oder verschoben wird (der Server misst sie) */
      const mbs = (bps) => (bps >= 1048576 ? `${num(bps / 1048576, bps >= 10485760 ? 0 : 1)} MB/s` : `${Math.max(1, Math.round(bps / 1024))} KB/s`);
      const pace = (j.rate_bps > 0 ? ` · ${esc(mbs(j.rate_bps))}` : "") + (j.eta_s > 0 ? ` · noch ca. ${esc(ptDur(j.eta_s))}` : "");
      /* „Kopiere 1 von 2 Dateien/Ordnern“ und darunter „von … nach …“ (von = der Ordner, aus dem alles kommt; fehlt bei gemischten Quellen) */
      const verb = { copy: "Kopiere", move: "Verschiebe", delete: "Lösche" }[j.kind];
      const nth = Math.min((j.items_done || 0) + 1, j.items || 1);
      const head = verb && j.items > 1 ? `${verb} ${nth} von ${j.items} Dateien/Ordnern` : verb && j.items === 1 ? `${verb} 1 Datei/Ordner` : what;
      const route = j.kind === "delete" ? (j.from ? `Ordner: ${j.from}` : "")
        : j.dest ? (j.from ? `von ${j.from} nach ${j.dest}` : `Ziel: ${j.dest}`) : "";
      const files = j.bytes_total > 0 && j.files_total > 1 ? ` · ${num(j.files_done)} von ${num(j.files_total)} Dateien` : "";
      /* ein Löschen zählt auch die Ordner, die weg sind: lauter leere Ordner standen sonst minutenlang auf „0 von 0 Dateien“ (Test 13.12.2026) */
      const gone = j.kind === "delete" && j.folders_done > 0 ? `${num(j.folders_done)} Ordner gelöscht` : "";
      const shown = gone && !j.bytes_total && !j.files_total ? gone : amount + files + (gone ? ` · ${gone}` : "");
      paintJob(box, `<p class="cp-num"><b>${esc(head)}</b> · ${pc} %</p>
        ${route ? `<p class="muted cp-cur">${esc(route)}</p>` : ""}
        <div class="cp-bar" role="progressbar" aria-label="Fortschritt" aria-valuemin="0" aria-valuemax="100" aria-valuenow="${pc}"><div style="width:${pc}%"></div></div>
        <p class="muted cp-cur">${shown}${pace}${j.elapsed_s > 0 ? ` · seit ${esc(ptDur(j.elapsed_s))}` : ""}${j.current ? `<br><code>${esc(j.current)}</code>` : ""}</p>`,
        `<button type="button" class="btn" id="fm-cancel">Abbrechen</button>`);
      fm.poll = setTimeout(fmFollow, 800);
      return;
    }
    /* only empty folders (0 bytes): no size, bytes() would say "--" (23.11.2026, seen copying an empty folder onto an NTFS stick) */
    const msg = j.state === "done" ? `${esc(what)} fertig: ${num(j.items_done)} ${j.items_done === 1 ? "Eintrag" : "Einträge"}${j.bytes_done > 0 ? `, ${esc(bytes(j.bytes_done))}` : ""}.`
      : j.state === "cancelled" ? `${esc(what)} abgebrochen.` : `${esc(what)} gescheitert.`;
    box.innerHTML = `<p class="${j.state === "failed" ? "cp-err" : "dl-done"}">${msg}</p>
      ${j.error ? `<p class="cp-err">${esc(j.error)}</p>` : ""}${j.note ? `<p class="muted">${esc(j.note)}</p>` : ""}
      <div class="cp-actions"><button type="button" class="btn ghost" id="fm-jobhide">Ausblenden</button></div>`;
    /* Einmal je fertigem Auftrag neu laden, nicht bei jeder Abfrage seiner letzten fünf Sekunden. Ein neues Ende zeigt sich an einem kleineren
       „fertig seit“ als dem zuletzt gesehenen: Ein schneller Auftrag ist oft schon vorbei, bevor die Seite ihn je als laufend sieht. */
    const seenAgo = fm.jobSeenAgo === undefined ? Infinity : fm.jobSeenAgo;
    const fresh = j.finished_ago_s >= 0 && j.finished_ago_s < seenAgo;
    /* Das Eingefügte ist nicht mehr gemerkt – einmal, wenn sein Auftrag fertig ist. Vorher nahm ein alter, fertiger Verschiebe-Auftrag bei jeder
       Rückkehr auf die Seite auch eine neue Merkliste weg, und die Leiste „Hier einfügen“ blieb ohne Wirkung stehen (Prüfung 04.12.2026). Seit
       13.12.2026 wartet auch das Kopieren auf sein Ende: Es zählt und prüft den Platz im Auftrag, „nicht genug Platz“ oder „Abbrechen“ beim
       Zählen kamen sonst, nachdem die Merkliste schon weg war. Nur die Merkliste, die eingefügt wurde (pasted), nicht eine neue. */
    if (fresh && j.state === "done" && fm.clip && fm.clip.pasted && j.kind === (fm.clip.move ? "move" : "copy")) { fm.clip = null; fmRenderBars(); }
    /* Gescheitert oder abgebrochen: Die Merkliste bleibt, gilt aber wieder als nicht eingefügt. Sonst zeigte „Hier einfügen“ bei jedem späteren
       Auftrag „…“, und das Ende eines anderen Kopierens warf sie weg (Prüfung 14.12.2026). */
    else if (fresh && (j.state === "failed" || j.state === "cancelled") && fm.clip && fm.clip.pasted && j.kind === (fm.clip.move ? "move" : "copy")) { fm.clip.pasted = false; fmRenderBars(); }
    if (fresh && j.finished_ago_s < 5) fmLoad(fm.want || fm.path, true);
    if (j.finished_ago_s >= 0) fm.jobSeenAgo = j.finished_ago_s;
  };

  const fmPaste = async () => {
    const c = fm.clip;
    if (!c || fm.pasting) return;
    /* Solange die Konsole zählt, ist kein Fenster offen: Die Frage eines Hochladens wartet so lange (fmOverlayFree), sonst schloss das
       fmClose() hier ihr Fenster oder die Frage des Einfügens ersetzte es, und das Hochladen blieb für immer stehen (Prüfung 04.12.2026). */
    fm.pasting = true;
    fmRenderBars();
    let started = false;
    try { started = await fmTransfer(c.move, c.paths, fm.path); } finally { fmClose(); fm.pasting = false; fmRenderBars(); }
    if (!started) return;
    c.pasted = true;                                   /* vergessen erst, wenn der Auftrag fertig ist (fmFollow) */
    fmRenderBars();
    fm.jobSeenAgo = Infinity;
    fmFollow();
  };

  /* Hochladen mit Warteschlange (29.11.2026, Wunsch des Users: mehrere Ordner nacheinander). Jede Auswahl wird ein Eintrag:
     „Hochladen“ (eine oder mehrere Dateien), „Ordner hochladen“ (ein Ordner) und beim Hineinziehen jeder Ordner für sich, lose
     Dateien zusammen. Die Einträge laufen nacheinander, Datei für Datei; was dazukommt, stellt sich hinten an, auch aus einem
     anderen Ordner (jeder Eintrag merkt sich sein Ziel). Scheitert ein Eintrag oder wird er abgebrochen, geht es mit dem nächsten
     weiter. Wartende Einträge lassen sich entfernen (das löscht nichts, deshalb ohne Rückfrage). Vorher leerte eine gescheiterte
     Datei die ganze Warteschlange, der Zähler stimmte nach dem Nachlegen nicht („120 von 80“), und das Anlegen der Ordner eines
     zweiten Ordners überschrieb die Anzeige des laufenden. Alles läuft im Browser: Die Seite muss offen bleiben. */
  let fmUpSeq = 0, fmUpPainted = 0;
  const fmUpPause = (ms) => new Promise((r) => setTimeout(r, ms));
  const fmUpB = (n) => (n > 0 ? bytes(n) : "0 B");                 /* 0 Bytes sind „0 B“, nicht „--“ */
  /* Belegt (der Dateimanager oder ein Auftrag der App arbeitet, oder die vorige Datei ist noch nicht ganz abgeschlossen): warten statt
     scheitern, höchstens FM_UP_WAIT_TRIES-mal (Prüfung 30.11.2026) */
  const FM_UP_BUSY = new Set(["files_busy", "job_busy", "upload_busy"]), FM_UP_WAIT_TRIES = 60, FM_UP_WAIT_MS = 3000;
  const FM_UP_ASK_BYTES = 1048576;                    /* ab dieser Größe fragt die Seite vor dem Senden nach (fmUpRun) */
  /* Das Fenster „Namen schon vorhanden“ wartet, bis kein anderes Fenster des Dateimanagers offen ist (sonst ersetzte es dessen Inhalt). */
  const fmOverlayFree = () => { const o = $("#fm-overlay"); return !fm.pasting && (!o || o.hidden); };
  const fmUpWritable = () => {
    if (fm.list && fm.list.writable) return true;
    toast("Hierhin darf nichts geladen werden (geschützt sind nur „/“, /dev, /proc und Verknüpfungen).", "error");
    return false;
  };
  const fmUpAdd = (job) => {
    if (!fm.upBusy) fm.upJobs = fm.upJobs.filter((j) => j.state === "wait");      /* die fertigen Einträge eines früheren Laufs gehen */
    fm.upJobs.push({ ...job, id: ++fmUpSeq, state: "wait", files: job.items.length,
                     bytes: job.items.reduce((s, it) => s + (it.f.size || 0), 0),
                     done: 0, skipped: 0, doneBytes: 0, sentBytes: 0, loaded: 0, mk: 0, mkTotal: 0, cur: null,
                     error: "", cancel: false, started: false, fresh: new Set(), waiting: "", waitKind: "" });
  };
  const fmUpFilesJob = (list, dir, skipExisting) => ({
    kind: "files", dir, dirs: [], name: list.length === 1 ? list[0].name : `${num(list.length)} Dateien`,
    names: list.length > 1 ? list.slice(0, 3).map((f) => f.name).join(", ") + (list.length > 3 ? ", …" : "") : "",
    items: list.map((f) => ({ f, dir, skipExisting })) });
  const fmUpload = (files) => {
    if (!fmUpWritable()) return;
    const list = [...files];
    if (!list.length) return;
    fmUpAdd(fmUpFilesJob(list, fm.path, false));
    fmUpRender();
    fmUpPump();
  };

  /* Ganze Ordner: items [{ f, rel: "Ordner/unter/datei" }], dirs: leere Ordner als relative Pfade. Ein Eintrag je Ordner der
     obersten Ebene; seine Ordner legt die Konsole an, wenn er an der Reihe ist (von oben nach unten, ein schon vorhandener zählt
     als da). Was es am Ziel schon gibt, wird übersprungen, nie überschrieben. */
  const fmUploadTree = (items, dirs = [], dest) => {
    if (dest === undefined && !fmUpWritable()) return;      /* mit dest hat der Aufrufer schon gefragt, als der Ordner noch offen war */
    const base = dest === undefined ? fm.path : dest, groups = new Map(), loose = [];
    const group = (top) => {
      if (!groups.has(top)) groups.set(top, { items: [], dirs: [] });
      return groups.get(top);
    };
    items.forEach((it) => {
      const cut = it.rel.indexOf("/");
      if (cut < 0) loose.push(it.f);
      else group(it.rel.slice(0, cut)).items.push(it);
    });
    dirs.filter(Boolean).forEach((rel) => group(rel.split("/")[0]).dirs.push(rel));
    if (loose.length) fmUpAdd(fmUpFilesJob(loose, base, true));
    groups.forEach((g, top) => fmUpAdd({
      kind: "tree", dir: base, name: top, names: "", dirs: g.dirs,
      items: g.items.map(({ f, rel }) => ({ f, rel, skipExisting: true,
                                            dir: rel.split("/").slice(0, -1).reduce((p, s) => fmJoin(p, s), base) })) }));
    fmUpRender();
    fmUpPump();
  };

  /* Beim Hineinziehen: Ordner über die Einträge des Browsers ablaufen (readEntries liefert in Portionen). */
  const fmReadDrop = async (dt) => {
    const items = [], dirs = [];
    const all = (r) => new Promise((ok, no) => {
      const out = [];
      const more = () => r.readEntries((es) => { if (!es.length) ok(out); else { out.push(...es); more(); } }, no);
      more();
    });
    const walk = async (en, prefix) => {
      const rel = prefix ? `${prefix}/${en.name}` : en.name;
      if (en.isFile) {
        const f = await new Promise((ok, no) => en.file(ok, no));
        items.push({ f, rel });
      } else if (en.isDirectory) {
        const kids = await all(en.createReader());
        if (!kids.length) dirs.push(rel);
        for (const k of kids) await walk(k, rel);
      }
    };
    const entries = [...dt.items].map((i) => i.webkitGetAsEntry && i.webkitGetAsEntry()).filter(Boolean);
    for (const en of entries) await walk(en, "");
    return { items, dirs };
  };

  /* „Namen schon vorhanden“ für eine oder mehrere Dateien eines Eintrags: wartet, bis kein anderes Fenster offen ist, dann die Frage.
     "retry" mit der Wahl in it.conflict jeder dieser Dateien, sonst "stop". Namen, die im Ziel ein Ordner hat (it.onDir), werden für sich
     gefragt, ohne „Ersetzen“: Eine Datei ersetzt keinen Ordner, und die Konsole lehnte das erst ab, nachdem die ganze Datei gesendet war
     (04.12.2026). */
  const fmUpConflict = async (job, its) => {
    job.loaded = 0;                                   /* nichts gespeichert: kein „100 %“, solange gefragt wird */
    for (const part of [its.filter((it) => !it.onDir), its.filter((it) => it.onDir)]) {
      if (!part.length) continue;
      if (!fmOverlayFree()) { job.waitKind = "dialog"; fmUpRender(); }
      while (!fmOverlayFree() && !job.cancel) await fmUpPause(300);
      job.waitKind = "";
      if (job.cancel) return "stop";
      fmUpRender();
      const choice = await fmAskConflict(part.map((it) => it.f.name), fmIsNtfs(part[0].dir), !!part[0].onDir);
      fmClose();                                      /* das Fenster hat seine Aufgabe getan, mit oder ohne Wahl */
      if (!choice) return "stop";
      /* „Überspringen“ sendet nichts mehr: Vorher ging die ganze Datei mit conflict=skip an die Konsole, nur damit sie sie verwirft, und
         über 64 MiB brach das mit „Die Verbindung brach ab“ (Prüfung 04.12.2026). */
      part.forEach((it) => { it.conflict = choice; it.skip = choice === "skip"; });
    }
    return "retry";
  };
  /* „Ordner hochladen“ lässt aus, was es am Ziel schon gibt. Hat dort aber ein Ordner den Namen der Datei, ist sie nicht da: Das zählte
     als „übersprungen, weil es sie am Ziel schon gibt“ (Prüfung 04.12.2026). Jetzt scheitert der Eintrag damit, wie umgekehrt bei einer
     Datei, wo ein Ordner hin soll. */
  const fmUpHave = (it) => (it.onDir ? { error: "Im Ziel gibt es einen Ordner dieses Namens, keine Datei." } : "skip");
  /* Was das Hochladen dieser Datei jetzt antworten würde (GET, nichts wird gesendet): {} frei (oder keine Antwort), { busy } oder
     { code, message }. Bei „gibt es schon“ merkt sich die Datei, ob ein Ordner den Namen hat (it.onDir). */
  const fmUpReady = async (it, broke) => {
    /* broke: nach einem Hochladen, das ohne Antwort abbrach. Hat die Konsole es selbst beendet (kein Platz mehr mitten im Schreiben, das
       Laufwerk weg), nennt sie hier einmal den Grund, statt „frei“ zu sagen (Prüfung 04.12.2026: Die Datei ging sonst ein zweites Mal hinaus). */
    const q = `path=${encodeURIComponent(it.dir)}&name=${encodeURIComponent(it.f.name)}&size=${it.f.size || 0}${it.conflict ? `&conflict=${it.conflict}` : ""}${broke ? "&broke=1" : ""}`;
    try {
      await api(`/api/v1/files/upload/ready?${q}`, { timeoutMs: 15000 });
      return {};
    } catch (e) {
      if (e.status === 409 && FM_UP_BUSY.has(e.code)) return { busy: e.message || "" };
      if (e.code === "exists") it.onDir = !!(e.data && e.data.is_dir);
      if (e.code) return { code: e.code, message: e.message };
      return {};
    }
  };

  /* Eine Datei: "ok", "skip" (gab es schon), "retry" (nach der Wahl im Fenster „Namen schon vorhanden“ noch einmal), { busy } (gleich
     noch einmal), "cancel" (abgebrochen, während sie lief), "stop" (abgebrochen, ohne dass etwas gesendet wurde) oder { error, broke? }. */
  const fmUpSend = (job, it) => new Promise((resolve) => {
    const x = new XMLHttpRequest();
    fm.xhr = x;
    job.loaded = 0;
    const end = (r) => { fm.xhr = null; job.loaded = 0; resolve(r); };
    x.upload.onprogress = (e) => {
      if (!e.lengthComputable) return;
      job.loaded = Math.min(e.loaded, it.f.size || 0);
      fmUpTick();
    };
    x.onload = async () => {
      let d = null;
      try { d = JSON.parse(x.responseText); } catch { /* keine Antwort */ }
      if (x.status === 200 && d && d.ok) { end(d.skipped ? "skip" : "ok"); return; }
      if (x.status === 409 && d && FM_UP_BUSY.has(d.code)) { end({ busy: d.message || "" }); return; }
      if (x.status === 409 && d && d.code === "exists" && it.skipExisting) { it.onDir = !!d.is_dir; end(fmUpHave(it)); return; }
      if (x.status === 409 && d && d.code === "exists" && !it.conflict) {
        fm.xhr = null;
        it.onDir = !!d.is_dir;
        end(await fmUpConflict(job, [it]));
        return;
      }
      end({ error: (d && d.message) || `HTTP ${x.status}` });
    };
    x.onerror = () => end({ error: "Die Verbindung brach ab.", broke: true });
    x.onabort = () => end("cancel");
    const conflictQ = it.conflict ? `&conflict=${it.conflict}` : "";
    x.open("POST", `/api/v1/files/upload?path=${encodeURIComponent(it.dir)}&name=${encodeURIComponent(it.f.name)}${conflictQ}`);
    x.send(it.f);
  });

  /* Ein Eintrag: erst seine Ordner, dann seine Dateien. Am Ende steht sein Zustand in job.state; job.errName/job.error sagen, woran
     es scheiterte (der Name wird nicht übersetzt, die Meldung schon). */
  const fmUpFail = (job, name, msg) => { job.state = "fail"; job.errName = name; job.error = msg; };
  const fmUpRun = async (job) => {
    fm.upCur = job;
    job.started = true;
    if (job.kind === "tree") {
      const need = new Set();
      const addUp = (rel) => {                          /* ein Ordner mit allen über ihm (auch über einem leeren, Prüfung 30.11.2026) */
        const parts = rel.split("/");
        for (let i = 1; i <= parts.length; i++) need.add(parts.slice(0, i).join("/"));
      };
      job.dirs.forEach(addUp);
      job.items.forEach(({ rel }) => { const cut = rel.lastIndexOf("/"); if (cut > 0) addUp(rel.slice(0, cut)); });
      const sorted = [...need].sort((a, b) => a.split("/").length - b.split("/").length || a.localeCompare(b));
      job.state = "mkdir";
      job.mkTotal = sorted.length;
      fmUpRender();
      /* wo jeder Ordner wirklich liegt: auf NTFS passt die Konsole Namen an, die Windows nicht kennt (die Antwort nennt den Pfad);
         fresh: neu angelegt, also leer (wird nicht nachgesehen) */
      const real = new Map([["", job.dir]]);
      for (const rel of sorted) {
        if (job.cancel) { job.state = "cancel"; return; }
        const cut = rel.lastIndexOf("/");
        const name = rel.slice(cut + 1), parent = real.get(cut < 0 ? "" : rel.slice(0, cut)) || job.dir;
        for (let tries = 0; ; tries++) {
          try {
            const r = await api("/api/v1/files/mkdir", { method: "POST", body: JSON.stringify({ path: parent, name }) });
            real.set(rel, (r && r.path) || fmJoin(parent, name));
            job.fresh.add(real.get(rel));
            break;
          } catch (e) {
            if (job.cancel) { job.state = "cancel"; return; }   /* abgebrochen, während die Anfrage lief */
            const d = e.data || {};
            if (e.status === 409 && e.code === "mkdir_failed" && d.exists) {        /* gibt es schon: als Ordner gut, als Datei nicht */
              if (d.is_dir === false) { fmUpFail(job, rel, "Im Ziel gibt es eine Datei dieses Namens, keinen Ordner."); return; }
              real.set(rel, d.path || fmJoin(parent, name));
              break;
            }
            if (e.status === 409 && FM_UP_BUSY.has(e.code) && tries < FM_UP_WAIT_TRIES && !job.cancel) {
              job.waiting = e.message;
              job.waitKind = "busy";
              fmUpRender();
              await fmUpPause(FM_UP_WAIT_MS);
              job.waiting = "";
              job.waitKind = "";
              if (job.cancel) { job.state = "cancel"; return; }   /* während des Wartens abgebrochen (Prüfung 30.11.2026) */
              continue;
            }
            fmUpFail(job, rel, e.message);
            return;
          }
        }
        job.mk++;
        fmUpTick();
      }
      job.items.forEach((it) => {
        const cut = it.rel.lastIndexOf("/");
        it.dir = real.get(it.rel.slice(0, cut)) || it.dir;
      });
    }
    /* Was es am Ziel schon gibt und übersprungen wird: je Zielordner einmal nachsehen, statt jede Datei zu senden, nur damit die Konsole
       „gibt es schon“ sagt (Prüfung 30.11.2026). Klappt das Nachsehen nicht, entscheidet wie bisher die Konsole je Datei. Gerade angelegte
       Ordner sind leer und werden nicht gefragt. Der Eintrag läuft schon dabei (Abbrechen geht, Entfernen nicht mehr). */
    job.state = "run";
    fmUpRender();
    const have = new Map(), taken = new Map();
    for (const dir of new Set(job.items.filter((it) => !job.fresh.has(it.dir)).map((it) => it.dir))) {
      if (job.cancel) { job.state = "cancel"; return; }
      try {
        const d = await api(`/api/v1/files/list?path=${encodeURIComponent(dir)}`, { timeoutMs: 30000 });
        const es = d.entries || [];
        have.set(dir, new Set(es.filter((e) => e.type === "file").map((e) => e.name)));
        /* jeder Name, auch der eines Ordners; eine gekürzte Liste (mehr als 3000 Einträge) sagt nichts über die fehlenden */
        if (!d.truncated) taken.set(dir, { exact: new Set(es.map((e) => e.name)), fold: new Set(es.map((e) => e.name.toLowerCase())),
                                           dirs: new Set(es.filter((e) => e.type === "dir").map((e) => e.name)) });
      } catch (e) { /* die Konsole fragt je Datei */ }
    }
    if (job.cancel) { job.state = "cancel"; return; }
    /* Namen, die es am Ziel schon gibt: fragen, bevor irgendetwas gesendet wird, einmal für alle Dateien des Eintrags (04.12.2026, Meldung
       des Users: Die Datei wurde erst ganz hochgeladen, dann kam die Frage, und nach „Ersetzen“ lud sie noch einmal). Die Konsole lehnt einen
       vergebenen Namen erst ab, nachdem sie den Inhalt mitgelesen hat, und der Browser liest ihre Antwort erst nach dem Senden. Steht der
       Name genau so in der Liste, ist er vergeben; steht er nur in anderer Groß- und Kleinschreibung da, entscheidet die Konsole (exFAT und
       NTFS unterscheiden nicht, das interne Laufwerk schon). */
    const dup = [];
    for (const it of job.items) {
      if (it.skipExisting || it.conflict) continue;
      const t = taken.get(it.dir);
      if (t && t.exact.has(it.f.name)) { it.onDir = t.dirs.has(it.f.name); dup.push(it); continue; }
      if (t && !t.fold.has(it.f.name.toLowerCase())) continue;
      /* andere Schreibweise, oder der Ordner ließ sich nicht (ganz) auflisten: Die Konsole sagt es, auch das vorab, damit die Frage nicht
         erst mitten in der Warteschlange kommt */
      const q = await fmUpReady(it);
      if (job.cancel) { job.state = "cancel"; return; }
      if (q.code === "exists") dup.push(it);
      else if (q.busy === undefined && !q.code) it.asked = true;
    }
    if (dup.length && (await fmUpConflict(job, dup)) === "stop") { job.state = "cancel"; return; }
    let waits = 0;
    for (let i = 0; i < job.items.length; i++) {
      if (job.cancel) { job.state = "cancel"; return; }
      const it = job.items[i];
      job.cur = it;
      const known = it.skipExisting && have.get(it.dir);
      if (it.skip || (known && known.has(it.f.name))) {
        job.done++;
        job.doneBytes += it.f.size || 0;
        job.skipped++;
        fmUpTick();
        continue;
      }
      fmUpTick();
      /* Eine große Datei, oder eine, deren Zielordner sich nicht auflisten ließ: erst fragen, was das Hochladen antworten würde (GET), dann
         senden. Sonst gingen bis zu 64 MiB an die Konsole, nur damit sie „gibt es schon“, „belegt“ oder „kein Platz“ sagt (04.12.2026). */
      let r;
      if ((it.f.size || 0) >= FM_UP_ASK_BYTES || (!it.skipExisting && !it.conflict && !it.asked && !taken.has(it.dir))) {
        const q = await fmUpReady(it);
        if (job.cancel) { job.state = "cancel"; return; }
        if (q.busy !== undefined) r = q;
        else if (q.code === "exists") r = it.skipExisting ? fmUpHave(it) : await fmUpConflict(job, [it]);
        else if (q.code) r = { error: q.message };
      }
      if (r === undefined) r = await fmUpSend(job, it);
      if (r === "retry") { i--; continue; }
      if (r === "cancel") { job.state = "cancel"; job.cut = true; return; }
      if (r === "stop") { job.state = "cancel"; return; }
      /* Abgebrochene Verbindung: Eine Ablehnung einer großen Datei liest die Konsole nur bis 64 MiB oder 15 s mit, dann schließt sie –
         die Seite sah „Verbindung brach ab“, wo die Konsole belegt war oder der Name schon vergeben. Sie fragt deshalb, was das Hochladen
         dieser Datei antworten würde, und handelt danach; ist alles frei, einmal neu (Prüfung 30.11.2026). */
      if (r && r.broke) {
        if (job.cancel) { job.state = "cancel"; return; }
        const q = await fmUpReady(it, true);
        if (job.cancel) { job.state = "cancel"; return; }
        if (q.busy !== undefined) r = q;
        else if (q.code === "exists") r = it.skipExisting ? fmUpHave(it) : await fmUpConflict(job, [it]);
        else if (q.code) r = { error: q.message };
        else if (!it.brokeOnce) { it.brokeOnce = true; i--; continue; }
        if (r === "retry") { i--; continue; }
        if (r === "stop") { job.state = "cancel"; return; }
      }
      /* Belegt: warten und nachfragen (GET), die Datei erst wieder senden, wenn die Konsole frei ist – nicht alle 3 s die ganze Datei, von
         der die Konsole bis zu 64 MiB liest und verwirft (Prüfung 30.11.2026). */
      if (r && r.busy !== undefined) {
        let msg = r.busy;
        for (;;) {
          if (++waits > FM_UP_WAIT_TRIES) { fmUpFail(job, it.rel || it.f.name, msg || "Die Konsole ist belegt."); return; }
          job.waiting = msg;
          job.waitKind = "busy";
          fmUpRender();
          await fmUpPause(FM_UP_WAIT_MS);
          job.waiting = "";
          job.waitKind = "";
          if (job.cancel) { job.state = "cancel"; return; }
          const q = await fmUpReady(it);
          if (job.cancel) { job.state = "cancel"; return; }
          if (q.busy === undefined) break;              /* frei, oder eine andere Antwort: die gibt das Hochladen selbst */
          msg = q.busy;
        }
        i--;
        continue;
      }
      waits = 0;
      if (r === "ok" || r === "skip") {
        job.done++;
        job.doneBytes += it.f.size || 0;
        if (r === "skip") job.skipped++;
        else job.sentBytes += it.f.size || 0;
        continue;
      }
      fmUpFail(job, it.rel || it.f.name, r.error);
      return;
    }
    job.cur = null;
    job.state = "done";
  };

  /* Arbeitet die Warteschlange ab, solange etwas wartet; nur eine Runde zur Zeit. */
  const fmUpPump = async () => {
    if (fm.upBusy) return;
    fm.upBusy = true;
    fm.upRate = [];
    for (let job = fm.upJobs.find((j) => j.state === "wait"); job; job = fm.upJobs.find((j) => j.state === "wait")) {
      await fmUpRun(job);
      fm.upCur = null;
      fmUpRender();
      /* der neue Ordner zeigt sich, sobald er fertig ist – nur wenn sein Ziel gerade gezeigt (oder verlangt) wird: ein Neuladen des alten
         Ordners verdrängte sonst einen Wechsel, der noch unterwegs ist */
      const here = fm.want || fm.path;
      if (here === job.dir || here.startsWith(job.dir === "/" ? "/" : `${job.dir}/`)) fmLoad(here, true);   /* auch ein Unterordner des Ziels */
    }
    fm.upBusy = false;
    fmUpRender();
  };

  const fmUpCancel = (id) => {
    const job = fm.upJobs.find((j) => j.id === id);
    if (!job || (job.state !== "run" && job.state !== "mkdir")) return;
    job.cancel = true;
    if (fm.xhr) fm.xhr.abort();
    fmUpRender();
  };

  /* Anzeige: Kopf mit Gesamtfortschritt, darunter ein Eintrag je Auswahl. Neu gezeichnet wird alles nur, wenn sich ein Zustand
     ändert; dazwischen nur Kopf, Balken und der laufende Eintrag (sonst ginge ein Klick auf „Entfernen“ verloren, der in so einen
     Wechsel fällt, siehe paintJob). */
  const fmUpCount = (n) => `${num(n)} ${n === 1 ? "Datei" : "Dateien"}`;
  const fmUpMbs = (bps) => (bps >= 1048576 ? `${num(bps / 1048576, bps >= 10485760 ? 0 : 1)}\xa0MB/s` : `${Math.max(1, Math.round(bps / 1024))}\xa0KB/s`);
  const fmUpTotals = () => {
    let total = 0, done = 0, sent = 0;
    for (const j of fm.upJobs) {
      const live = j === fm.upCur ? j.loaded : 0;
      total += j.state === "fail" || j.state === "cancel" ? j.doneBytes : j.bytes;
      done += j.doneBytes + live;
      sent += j.sentBytes + live;
    }
    return { total, done, sent };
  };
  /* Tempo über die letzten 15 s des Laufs (nur wirklich gesendete Bytes, übersprungene Dateien zählen nicht); null, solange
     weniger als 3 s gemessen sind. */
  const fmUpSpeed = (sent) => {
    const now = Date.now(), r = fm.upRate;
    if (!r.length || now - r[r.length - 1].t >= 500) r.push({ t: now, b: sent });
    while (r.length > 2 && now - r[0].t > 15000) r.shift();
    const dt = (r[r.length - 1].t - r[0].t) / 1000;
    return dt >= 3 ? (r[r.length - 1].b - r[0].b) / dt : null;
  };
  const fmUpHead = () => {
    const jobs = fm.upJobs, { total, done, sent } = fmUpTotals();
    const files = jobs.reduce((s, j) => s + (j.state === "fail" || j.state === "cancel" ? j.done : j.files), 0);
    const filesDone = jobs.reduce((s, j) => s + j.done, 0);
    /* nur leere Dateien: nach Dateien gezählt, sonst stünde gleich 100 % da */
    const pc = total > 0 ? Math.min(100, Math.floor((done / total) * 100)) : files > 0 ? Math.floor((filesDone / files) * 100) : fm.upBusy ? 0 : 100;
    if (fm.upBusy) {
      const nth = Math.max(1, jobs.indexOf(fm.upCur) + 1);
      const rate = fmUpSpeed(sent);
      const eta = rate > 0 ? (total - done) / rate : 0;
      return { pc, html: `<b>${esc(`Hochladen · Auftrag ${nth} von ${jobs.length}`)}</b> · ${esc(`gesamt ${pc} %`)}`
        + `${rate > 0 ? ` · ${esc(fmUpMbs(rate))}` : ""}${eta >= 1 ? ` · ${esc(`noch ca. ${ptDur(eta)}`)}` : ""}` };
    }
    const sum = (k) => jobs.reduce((s, j) => s + j[k], 0);
    const sent_ = sum("done") - sum("skipped"), skipped = sum("skipped");
    const failed = jobs.filter((j) => j.state === "fail").length, cancelled = jobs.filter((j) => j.state === "cancel").length;
    return { pc, html: `<b>Hochladen fertig</b> · ${esc(fmUpCount(sent_))}${sum("sentBytes") > 0 ? ` · ${esc(bytes(sum("sentBytes")))}` : ""}`
      + `${skipped ? ` · ${esc(`${num(skipped)} übersprungen`)}` : ""}${failed ? ` · ${esc(`${num(failed)} gescheitert`)}` : ""}`
      + `${cancelled ? ` · ${esc(`${num(cancelled)} abgebrochen`)}` : ""}` };
  };
  const fmUpProg = (j) => {
    const wait = j.waitKind === "busy" ? `<p class="muted">${esc("Die Konsole ist gerade belegt; es geht gleich weiter.")}</p>${j.waiting ? `<p class="muted">${esc(j.waiting)}</p>` : ""}`
      : j.waitKind === "dialog" ? `<p class="muted">${esc("Wartet, bis das andere Fenster geschlossen ist.")}</p>` : "";
    if (j.state === "mkdir") return `<p class="cp-num"><b>${esc(`Lege Ordner an: ${num(j.mk)} von ${num(j.mkTotal)}`)}</b></p>${wait}`;
    const done = j.doneBytes + (j === fm.upCur ? j.loaded : 0);
    const pc = j.bytes > 0 ? Math.min(100, Math.floor((done / j.bytes) * 100)) : j.files > 0 ? Math.floor((j.done / j.files) * 100) : 0;
    const cur = j.cur;
    return `<p class="cp-num"><b>${esc(`Datei ${num(Math.min(j.done + 1, j.files))} von ${num(j.files)}`)}</b>`
      + ` · ${esc(`${fmUpB(done)} von ${fmUpB(j.bytes)} hochgeladen`)} · ${pc} %</p>
      <div class="cp-bar"><div style="width:${pc}%"></div></div>
      ${cur ? `<p class="muted cp-cur"><code>${esc(cur.rel || cur.f.name)}</code> · ${esc(fmUpB(cur.f.size || 0))}</p>` : ""}${wait}`;
  };
  const FM_UP_STATE = { wait: ["wait", "Wartet"], mkdir: ["run", "Läuft"], run: ["run", "Läuft"], done: ["done", "Fertig"],
                        fail: ["fail", "Gescheitert"], cancel: ["cancel", "Abgebrochen"] };
  const fmUpRow = (j) => {
    const [cls, label] = FM_UP_STATE[j.state];
    const live = j.state === "run" || j.state === "mkdir";
    const count = j.files ? fmUpCount(j.files) : "keine Dateien, nur Ordner";
    const sub = `${esc(`nach ${j.dir}`)} · ${esc(count)}${j.bytes ? ` · ${esc(bytes(j.bytes))}` : ""}`
      + `${j.names ? ` · <span data-no-i18n>${esc(j.names)}</span>` : ""}`;
    const own = j.kind === "files" && j.files > 1;            /* „3 Dateien“ wird übersetzt, ein Datei- oder Ordnername nicht */
    const act = j.state === "wait" ? `<button type="button" class="btn ghost" data-up-remove="${j.id}">Entfernen</button>`
      : live ? `<button type="button" class="btn ghost" data-up-cancel="${j.id}"${j.cancel ? " disabled" : ""}>${j.cancel ? "Wird abgebrochen …" : "Abbrechen"}</button>` : "";
    /* der Name bleibt, wie er ist; die Meldung und die Sätze werden je für sich übersetzt (Prüfung 30.11.2026) */
    const cancelWhy = () => {
      if (!j.started) return `<span>${esc("Nicht gestartet.")}</span>`;
      /* die Zahl allein im Satz, das Wort steht darin: Russisch braucht nach „из“ den Genitiv („из 3 файлов“; Prüfung 30.11.2026) */
      const parts = [j.done || j.files ? `<span>${esc(j.files === 1 ? `Abgebrochen: ${num(j.done)} von 1 Datei hochgeladen.`
                                                                   : `Abgebrochen: ${num(j.done)} von ${num(j.files)} Dateien hochgeladen.`)}</span>`
        : `<span>${esc("Abgebrochen.")}</span>`];
      if (j.cut) parts.push(`<span>${esc("Die angefangene Datei wurde nicht gespeichert.")}</span>`);
      if (j.kind === "tree" && j.mk > 0) parts.push(`<span>${esc("Die schon angelegten Ordner bleiben.")}</span>`);
      return parts.join(" ");
    };
    const why = j.state === "fail" ? `<p class="pq-why bad">${j.errName ? `<code>${esc(j.errName)}</code>: ` : ""}<span>${esc(j.error)}</span></p>`
      : j.state === "cancel" ? `<p class="pq-why">${cancelWhy()}</p>`
      : j.state === "done" && j.skipped ? `<p class="pq-why">${esc(`${num(j.skipped)} übersprungen, weil es sie am Ziel schon gibt.`)}</p>` : "";
    return `<li class="pq-row${live ? " pq-run" : ""}">
      <span class="pq-ico fm-ico${j.kind === "tree" ? " dir" : ""}">${j.kind === "tree" ? FM_ICO.dir : FM_ICO.file}</span>
      <div class="pq-main"><b title="${esc(j.name)}"${own ? "" : " data-no-i18n"}>${esc(j.name)}</b><small>${sub}</small></div>
      <span class="pq-state ${cls}">${esc(label)}</span><span class="pq-act">${act}</span>
      ${live ? `<div class="pq-prog" data-up-prog="${j.id}">${fmUpProg(j)}</div>` : why}
    </li>`;
  };
  /* Eine Zeile wird nur neu gebaut, wenn sich ihr Zustand ändert; neue kommen dazu, entfernte gehen (Prüfung 30.11.2026: vorher wurde bei jedem
     Wechsel die ganze Liste neu geschrieben, bei Hunderten Einträgen merklich). */
  const fmUpRowKey = (j) => `${j.state}:${j.cancel ? 1 : 0}`;
  const fmUpRowEl = (j) => {
    const t = document.createElement("template");
    t.innerHTML = fmUpRow(j).trim();
    const li = t.content.firstElementChild;
    li.dataset.upId = String(j.id);
    li.dataset.upKey = fmUpRowKey(j);
    return li;
  };
  const fmUpRender = () => {
    const box = $("#fm-uploads");
    if (!box) return;
    fmUpPainted = Date.now();
    if (!fm.upJobs.length) { box.hidden = true; box.innerHTML = ""; box.__upShell = ""; return; }
    box.hidden = false;
    const head = fmUpHead();
    const shell = `${fm.upBusy}`;
    if (box.__upShell !== shell || !box.querySelector("[data-up-head]")) {
      box.__upShell = shell;
      box.__cp = null;                                   /* paintJob der alten Anzeige gilt nicht mehr */
      box.innerHTML = `<p class="cp-num" data-up-head></p>
        <div class="cp-bar" role="progressbar" aria-label="Fortschritt beim Hochladen" aria-valuemin="0" aria-valuemax="100" aria-valuenow="0"><div data-up-bar style="width:0%"></div></div>
        <ul class="pq-list fm-up-list"></ul>
        ${fm.upBusy ? `<p class="muted pq-foot">Weitere Dateien oder Ordner kommen hinten dazu, auch aus einem anderen Ordner. Scheitert ein Eintrag, geht es mit dem nächsten weiter. Diese Seite muss offen bleiben, bis alles hochgeladen ist.</p>` : ""}
        <div class="cp-actions">${fm.upBusy ? `<button type="button" class="btn ghost" id="fm-upcancelall">Alle abbrechen</button>`
          : `<button type="button" class="btn ghost" id="fm-uphide">Ausblenden</button>`}</div>`;
    }
    const ul = box.querySelector(".fm-up-list");
    const old = new Map([...ul.children].map((li) => [li.dataset.upId, li]));
    let prev = null;
    for (const j of fm.upJobs) {
      let li = old.get(String(j.id));
      old.delete(String(j.id));
      if (li && li.dataset.upKey !== fmUpRowKey(j)) { const n = fmUpRowEl(j); li.replaceWith(n); li = n; }
      else if (!li) li = fmUpRowEl(j);
      const at = prev ? prev.nextSibling : ul.firstChild;
      if (at !== li) ul.insertBefore(li, at);
      prev = li;
    }
    old.forEach((li) => li.remove());
    box.querySelector("[data-up-head]").innerHTML = head.html;
    const bar = box.querySelector("[data-up-bar]");
    bar.style.width = `${head.pc}%`;
    bar.parentNode.setAttribute("aria-valuenow", head.pc);
    const prog = fm.upCur && box.querySelector(`[data-up-prog="${fm.upCur.id}"]`);
    if (prog) prog.innerHTML = fmUpProg(fm.upCur);
  };
  /* Fortschritt meldet der Browser viel öfter als nötig: höchstens viermal je Sekunde zeichnen. */
  const fmUpTick = () => { if (Date.now() - fmUpPainted >= 250) fmUpRender(); };
  window.addEventListener("beforeunload", (e) => { if (fm.upBusy) { e.preventDefault(); e.returnValue = ""; } });

  /* Ordnergrößen: die Konsole zählt (höchstens 8 Sekunden je Ordner, dann „mindestens“). Je Ordner ein Knopf, oder
     alle Ordner dieser Ansicht nacheinander (höchstens 60). Ein Wechsel des Ordners bricht das Durchzählen ab. */
  const fmSizeFetch = async (e) => {
    const full = fmJoin(fm.path, e.name);
    const r = await api(`/api/v1/files/size?path=${encodeURIComponent(full)}`, { timeoutMs: 20000 });
    fm.sizes.set(full, { bytes: r.bytes, files: r.files, folders: r.folders, partial: !!r.partial });
  };
  const fmSizeOne = async (i) => {
    const e = fmEntries()[i];
    if (!e || fm.sizing) return;
    const seq = fmSeq;
    fm.sizing = true;
    try { await fmSizeFetch(e); } catch (er) { toast(`${e.name}: ${er.message}`, "error"); }
    fm.sizing = false;
    if (seq === fmSeq) { fm.sorted = fmSortList(fm.list.entries); fmRender(); }
  };
  const fmSizeAll = async () => {
    if (fm.sizing) return;
    const seq = fmSeq;
    const dirs = fmEntries().filter((e) => e.type === "dir" && !fm.sizes.has(fmJoin(fm.path, e.name))).slice(0, 60);
    if (!dirs.length) return;
    fm.sizing = true;
    const btn = $("#fm-sizes");
    btn.disabled = true;
    let done = 0;
    for (const e of dirs) {
      if (seq !== fmSeq) break;
      btn.textContent = `Ordnergrößen ${done + 1} von ${dirs.length} …`;
      try { await fmSizeFetch(e); } catch (er) { toast(`${e.name}: ${er.message}`, "error"); }
      done++;
    }
    fm.sizing = false;
    btn.disabled = false;
    btn.textContent = "Ordnergrößen";
    if (seq === fmSeq) { fm.sorted = fmSortList(fm.list.entries); fmRender(); }
  };

  /* Vorschau: ein Bild (nach der Endung, nie SVG) oder der Anfang einer Textdatei, nur zum Ansehen. */
  const FM_IMG = /\.(png|jpe?g|gif|webp|bmp|ico)$/i;
  const fmView = async (i) => {
    const e = fmEntries()[i];
    if (!e) return;
    const full = encodeURIComponent(fmFull(e));
    const url = `/api/v1/files/view?path=${full}`;
    const o = fmShell();
    o.querySelector(".cp-dialog").classList.add("fm-view");
    $("#fm-dlg-title").setAttribute("data-no-i18n", "");   /* a file name, not a word to translate */
    txt("#fm-dlg-title", e.name);
    const actions = `<div class="cp-actions"><a class="btn ghost" href="/api/v1/files/download?path=${full}" download>Herunterladen</a>
        <button type="button" class="btn" data-fmd="close">Schließen</button></div>`;
    $("#fm-dlg-body").innerHTML = `<p class="muted">wird geladen …</p>`;
    o.hidden = false;
    const mine = ++fm.viewSeq;
    if (FM_IMG.test(e.name)) {
      $("#fm-dlg-body").innerHTML = `<img class="fm-view-img" data-no-i18n alt="${esc(e.name)}" src="${url}">
        <p class="muted fm-view-note">${esc(bytes(e.size))} · ${esc(fmWhen(e.mtime))}</p>${actions}`;
      const img = $("#fm-dlg-body .fm-view-img");
      img.addEventListener("error", () => {
        if (mine !== fm.viewSeq) return;
        $("#fm-dlg-body").innerHTML = `<p class="cp-err">Das Bild lässt sich nicht anzeigen (zu groß, beschädigt oder kein Bild).</p>${actions}`;
      });
      return;
    }
    /* Nicht ewig „wird geladen …“, wenn die Konsole nicht mehr antwortet; die Uhr läuft bis zum Ende des Texts. */
    const ctl = new AbortController();
    const stop = setTimeout(() => ctl.abort(), 30000);
    try {
      const r = await fetch(url, { cache: "no-store", signal: ctl.signal });
      if (!r.ok) {
        let m = "";
        try { m = (await r.json()).message; } catch { /* keine Meldung */ }
        throw new Error(m || `HTTP ${r.status}`);
      }
      const text = await r.text();
      clearTimeout(stop);
      if (mine !== fm.viewSeq) return;
      const truncated = r.headers.get("X-Fm-Truncated") === "1";
      const total = Number(r.headers.get("X-Fm-Size"));
      const shown = Number(r.headers.get("Content-Length")) || text.length;
      $("#fm-dlg-body").innerHTML = `<pre class="fm-view-text"></pre>
        <p class="muted fm-view-note">${truncated ? `Nur der Anfang: ${esc(bytes(shown))} von ${esc(bytes(total))}. ` : ""}${esc(bytes(e.size))} · ${esc(fmWhen(e.mtime))}</p>${actions}`;
      $("#fm-dlg-body .fm-view-text").textContent = text || "(leer)";
    } catch (er) {
      clearTimeout(stop);
      if (mine !== fm.viewSeq) return;
      const msg = er && er.name === "AbortError" ? "Die Konsole antwortet nicht." : er.message;
      $("#fm-dlg-body").innerHTML = `<p class="cp-err">${esc(msg)}</p>${actions}`;
    }
  };

  const fmOpen = async () => {
    if (!fm.loaded) {
      fm.loaded = true;
      await fmLoadPlaces();
      fm.path = fm.path || (fm.places[0] && fm.places[0].path) || "/data";
    } else {
      fmPlacesRefresh();                             /* beim Wiederkommen auf die Seite: die Orte neu lesen, ohne zu warten */
    }
    await fmLoad(fm.path, true);
    fmFollow();
  };

  $("#page-files").addEventListener("click", (e) => {
    /* Schließt das ⋯ Menü bei Klick außerhalb */
    if (fmMenuEl && !e.target.closest(".fm-menu") && !e.target.closest("[data-fm-menu]")) {
      fmMenuClose();
    }
    const t = e.target.closest("button, a");
    if (!t || t.disabled) return;
    const d = t.dataset;
    if (d.fmMenu !== undefined) {
      const idx = +d.fmMenu;
      if (fmMenuIdx === idx && fmMenuEl) { fmMenuClose(); return; }
      fmMenuOpen(idx, t);
      return;
    }
    if (d.fmma !== undefined) {
      const idx = +d.fmmi;
      const en = fmEntries()[idx];
      fmMenuClose();
      if (!en) return;
      const act = d.fmma;
      if (act === "view") fmView(idx);
      else if (act === "edit") fmEdit(idx);
      else if (act === "size") fmSizeOne(idx);
      else if (act === "ren") fmAskName("Umbenennen", "Neuer Name", en.name, (v) => api("/api/v1/files/rename", { method: "POST", body: JSON.stringify({ path: fmFull(en), name: v }) }));
      else if (act === "copy" || act === "move") fmPickDest(act === "move" ? "Verschieben nach" : "Kopieren nach", fmFull(en), act === "move");
      else if (act === "del1") fmDeleteOne(idx);
      else if (act === "perm") fmPerm(en);
      return;
    }
    if (d.fmPlace !== undefined) { const p = fm.places[+d.fmPlace]; if (p) fmLoad(p.path); }
    else if (d.fmRearm !== undefined) usbEjectRearm();
    else if (d.fmEject !== undefined) {
      const p = fm.places[+d.fmEject];
      if (p && p.ejectable) fmEjectPlace(p, t);
    }
    else if (d.fmCrumb !== undefined) fmLoad(d.fmCrumb);
    else if (d.fmOpen !== undefined) { const en = fmEntries()[+d.fmOpen]; if (en) fmLoad(fmFull(en)); }
    else if (d.fmGoto !== undefined) {
      /* ein Treffer: seinen Ordner öffnen und den Eintrag dort zeigen (die Suche endet) */
      const en = fmEntries()[+d.fmGoto];
      if (en) { fm.flash = en.full; fmLoad(fmParent(en.full)); }
    }
    else if (t.id === "fm-qx") fmSearchClear();
    else if (t.id === "fm-scancel") { fmSearchStop(); fmRender(); }
    else if (d.fmView !== undefined) fmView(+d.fmView);
    else if (t.id === "fm-sizes") fmSizeAll();
    else if (t.id === "fm-dir") { fm.desc = !fm.desc; fmSaveSort(); fmRender(); }
    else if (t.id === "fm-up") { if (fm.list && fm.list.parent) fmLoad(fm.list.parent); }
    else if (t.id === "fm-reload") { fmLoadPlaces().then(() => fmLoad(fm.path, true)); }
    else if (t.id === "fm-mkdir") fmAskName("Neuer Ordner", "Name des Ordners", "Neuer Ordner", (v) => api("/api/v1/files/mkdir", { method: "POST", body: JSON.stringify({ path: fm.path, name: v }) }));
    else if (t.id === "fm-copy" || t.id === "fm-cut") {
      if (!fmSelected().length) return;
      /* „aus …“ und die Sperre „erst in den Zielordner wechseln“ gelten dem Ordner, in dem die Einträge liegen: bei Treffern aus mehreren Ordnern keinem */
      const clipPaths = fmSelected().map(fmFull);
      const clipDirs = new Set(clipPaths.map(fmParent));
      fm.clip = { move: t.id === "fm-cut", from: clipDirs.size === 1 ? [...clipDirs][0] : "", root: fm.path, paths: clipPaths };
      fm.sel.clear();
      fmRender();
      toast(fm.clip.move ? "Gemerkt. Jetzt den Zielordner öffnen und „Hier einfügen“." : "Gemerkt. Jetzt den Zielordner öffnen und „Hier einfügen“.");
    }
    else if (t.id === "fm-copyto" || t.id === "fm-moveto") {
      const sel = fmSelected();
      if (!sel.length) return;
      const move = t.id === "fm-moveto";
      fmPickDest(move ? "Verschieben nach" : "Kopieren nach", sel.map(fmFull), move,
        () => { fm.sel.clear(); fmRender(); });
    }
    else if (t.id === "fm-paste") fmPaste();
    else if (t.id === "fm-clipclear") { fm.clip = null; fmRenderBars(); }
    else if (t.id === "fm-del") fmDelete();
    else if (t.id === "fm-selnone") { fm.sel.clear(); fmRender(); }
    else if (t.id === "fm-cancel") { api("/api/v1/files/job/cancel", { method: "POST", body: "{}" }).catch((er) => toast(er.message, "error")); }
    else if (t.id === "fm-jobhide") $("#fm-job").hidden = true;
    else if (d.upCancel !== undefined) fmUpCancel(+d.upCancel);
    else if (d.upRemove !== undefined) {               /* ein wartender Eintrag geht aus der Warteschlange; gelöscht wird nichts */
      fm.upJobs = fm.upJobs.filter((j) => !(j.id === +d.upRemove && j.state === "wait"));
      fmUpRender();
    } else if (t.id === "fm-upcancelall") {
      fm.upJobs.forEach((j) => { if (j.state === "wait") j.state = "cancel"; });
      if (fm.upCur) fmUpCancel(fm.upCur.id);
      fmUpRender();
    } else if (t.id === "fm-uphide") { if (!fm.upBusy) { fm.upJobs = []; fmUpRender(); } }
  });
  $("#page-files").addEventListener("change", (e) => {
    const c = e.target;
    if (c.dataset && c.dataset.fmSel !== undefined) {
      const en = fmEntries()[+c.dataset.fmSel];
      if (!en) return;
      if (c.checked) fm.sel.add(fmKey(en)); else fm.sel.delete(fmKey(en));
      c.closest(".fm-row").classList.toggle("sel", c.checked);
      fmRenderBars();
    } else if (c.id === "fm-upload" && c.files && c.files.length) {
      fmUpload(c.files);
      c.value = "";
    } else if (c.id === "fm-updir" && c.files && c.files.length) {
      const items = [...c.files].map((f) => ({ f, rel: f.webkitRelativePath || f.name }));
      c.value = "";
      fmUploadTree(items);
    } else if (c.id === "fm-sort") {
      /* Größe und Datum: das Größte und Neueste zuerst; Name: von A bis Z */
      fm.sort = ["name", "size", "date"].includes(c.value) ? c.value : "name";
      fm.desc = fm.sort !== "name";
      fmSaveSort();
      fmRender();
    } else if (c.id === "fm-selall") {
      if (c.checked) fmEntries().filter(fmSelectable).forEach((en) => fm.sel.add(fmKey(en)));
      else fm.sel.clear();
      fmRender();
    } else if (c.id === "fm-deep") {
      fm.deep = c.checked;
      try { localStorage.setItem("fmDeep", fm.deep ? "1" : "0"); } catch { /* egal */ }
      if (fmDeepOn() && fm.q) fmSearchStart();
      else { fmSearchStop(); fm.search = null; fm.sel.clear(); fmRender(); }
    }
  });
  $("#fm-q").addEventListener("input", fmSearchInput);
  $("#fm-q").addEventListener("keydown", (e) => {
    if (e.key === "Escape") { e.preventDefault(); fmSearchClear(); }
    else if (e.key === "Enter" && fmDeepOn() && fm.q) { e.preventDefault(); clearTimeout(fm.searchTimer); fmSearchStart(); }
  });
  try { fm.deep = localStorage.getItem("fmDeep") === "1"; $("#fm-deep").checked = fm.deep; } catch { /* ohne: nur der Ordner */ }
  /* Eine Datei, die neben eine Ablagefläche fällt (oder auf einen Ordner, in den nichts darf), öffnete der Browser selbst: Die App war weg,
     und ein laufendes Hochladen brach ab (Prüfung 04.12.2026). Was kein eigenes Ziel annimmt, wird jetzt nirgends abgelegt. */
  const dragHasFiles = (e) => !!e.dataTransfer && [...(e.dataTransfer.types || [])].includes("Files");
  window.addEventListener("dragover", (e) => {
    if (e.defaultPrevented || !dragHasFiles(e)) return;
    e.preventDefault();
    e.dataTransfer.dropEffect = "none";
  });
  window.addEventListener("drop", (e) => { if (!e.defaultPrevented && dragHasFiles(e)) e.preventDefault(); });
  const fmDrop = $("#fm-list");
  fmDrop.addEventListener("dragover", (e) => { if (fm.list && fm.list.writable) { e.preventDefault(); fmDrop.classList.add("drop"); } });
  fmDrop.addEventListener("dragleave", () => fmDrop.classList.remove("drop"));
  fmDrop.addEventListener("drop", (e) => {
    fmDrop.classList.remove("drop");
    const dt = e.dataTransfer;
    if (!dt || !dt.files.length) return;
    e.preventDefault();
    /* Ein Ordner kommt als Eintrag ohne Inhalt an: dann über die Einträge gehen, sonst wie bisher Datei für Datei.
       Die Einträge nur hier, im Ereignis selbst, holen – danach gibt der Browser sie nicht mehr heraus. */
    const hasDir = [...(dt.items || [])].some((i) => { const en = i.webkitGetAsEntry && i.webkitGetAsEntry(); return en && en.isDirectory; });
    if (!hasDir) { fmUpload(dt.files); return; }
    /* Das Ziel ist der Ordner, der jetzt offen ist: Das Einlesen eines großen Ordners dauert, und wer inzwischen den Ordner wechselte, bekam
       ihn dorthin (Prüfung 04.12.2026). */
    if (!fmUpWritable()) return;
    const dest = fm.path;
    fmReadDrop(dt).then(({ items, dirs }) => fmUploadTree(items, dirs, dest))
      .catch((er) => toast(`Der Ordner ließ sich nicht lesen: ${er.message || er}`, "error"));
  });

  /* Die Sicherungen der App, mit „Löschen“ je Eintrag. */
  const bk = { list: [] };
  const loadBackups = async () => {
    try {
      const d = await api("/api/v1/library/backups", { timeoutMs: 30000 });
      bk.list = d.backups || [];
    } catch (e) {
      $("#bk-sub").textContent = `Nicht lesbar: ${e.message}`;
      return;
    }
    const total = bk.list.reduce((s, x) => s + (x.size_bytes > 0 ? x.size_bytes : 0), 0);
    $("#bk-sub").textContent = bk.list.length
      ? `${bk.list.length} ${bk.list.length === 1 ? "Sicherung" : "Sicherungen"}, zusammen ${bytes(total)} (Ordner PS5-Sicherung/Spiele)`
      : "Keine Sicherungen gefunden (Ordner PS5-Sicherung/Spiele auf der internen SSD und den Laufwerken).";
    $("#bk-list").innerHTML = bk.list.map((x, i) => {
      const when = x.modified ? new Date(x.modified * 1000).toLocaleDateString(LOCALE) : "";
      return `<div class="bk-row">
          <div><b>${esc(x.name)}</b>${x.unfinished ? ` <span class="badge warn">unfertig</span>` : ""}${x.sums ? ` <span class="badge">mit Prüfsumme</span>` : ""}<br>
            <span class="muted">${esc(x.type)} · ${esc(x.drive)} · ${bytes(x.size_bytes)}${when ? ` · ${esc(when)}` : ""}</span></div>
          <button type="button" class="btn ghost gm-del" data-bk-del="${i}">Löschen</button>
        </div>`;
    }).join("");
  };
  $("#bk-reload").addEventListener("click", () => loadBackups());
  $("#bk-list").addEventListener("click", (e) => {
    const b = e.target.closest("button[data-bk-del]");
    if (!b) return;
    const x = bk.list[Number(b.dataset.bkDel)];
    if (x) dlOpen("backup", x.path);
  });
  $("#pt-more").addEventListener("click", () => { pt.shown += 30; ptRender(); });
  $("#pt-rank-more").addEventListener("click", () => {
    pt.rankAll = !pt.rankAll;
    ptRender();
    if (pt.rankAll) oPush(() => pt.rankAll, () => { pt.rankAll = false; ptRender(); }, () => $("#pt-rank-more"));
  });

  /* Die Tabelle: eine Zeile je Sitzung, ältere zuerst, mit der Ortszeit des Browsers. */
  $("#pt-export").addEventListener("click", () => {
    const d = pt.data;
    if (!d || !d.sessions.length) { toast("Es gibt noch nichts zu speichern."); return; }
    const p2 = (n) => (n < 10 ? "0" : "") + n;
    const stamp = (sec) => {
      const x = new Date(sec * 1000);
      return `${x.getFullYear()}-${p2(x.getMonth() + 1)}-${p2(x.getDate())} `
           + `${p2(x.getHours())}:${p2(x.getMinutes())}:${p2(x.getSeconds())}`;
    };
    /* Ein Spielname, der mit = + - @ beginnt, läse eine Tabellenkalkulation als Formel. */
    const q = (s) => {
      let t = String(s);
      if (/^[=+\-@\t\r]/.test(t)) t = "'" + t;
      return `"${t.replace(/"/g, '""')}"`;
    };
    const v = (n) => (n >= 0 ? n : "");
    const out = [["Titel-ID", "Spiel", "Beginn", "Ende", "Spielzeit in Sekunden", "CPU max", "CPU Mittel",
                  "SoC max", "SoC Mittel", "Lüfter Mittel in %", "Lüfter max in %",
                  "Notfallmodus", "Warnung", "Ende geschätzt"].map(q).join(";")];
    d.sessions.slice().reverse().forEach((r) => out.push([
      q(r.id), q((d.titles && d.titles[r.id]) || r.id), q(stamp(r.start)), q(stamp(r.end)), r.play,
      v(r.cpu_max), v(r.cpu_avg), v(r.soc_max), v(r.soc_avg), v(r.fan_avg), v(r.fan_max),
      r.flags & 1 ? "ja" : "nein", r.flags & 2 ? "ja" : "nein", r.flags & 4 ? "ja" : "nein"].join(";")));
    const url = URL.createObjectURL(new Blob(["\ufeff" + out.join("\r\n") + "\r\n"],
                                             { type: "text/csv;charset=utf-8" }));
    Object.assign(document.createElement("a"), { href: url, download: "ps5-spielzeit.csv" }).click();
    setTimeout(() => URL.revokeObjectURL(url), 2000);
  });

  oneClick($("#pt-reset"), async () => {
    if (!(await askDelete({ title: "Spielzeit-Verlauf löschen?", lead: "Alle aufgezeichneten Sitzungen der Spielzeit werden gelöscht.", warn: ["Das lässt sich nicht rückgängig machen.", "Die Spiele und ihre Spielstände bleiben."] }))) return;
    try {
      await api("/api/v1/playtime/reset", { method: "POST" });
      toast("Spielzeit-Verlauf gelöscht.");
      pt.shown = 15;
      loadPlaytime();
    } catch (e) { toast(e.message, "error"); }
  });

  /* ── Spielstände (04.10.2026) ────────────────────────────────────────
   * Sichern und Zurückspielen der Spielstände (savebackup.c, /api/v1/saves). Die Seite
   * zeigt, was die Konsole hat, wohin gesichert werden kann und was an Sicherungen schon
   * da ist. Der Auftrag selbst läuft auf der Konsole; die Seite fragt ihn im Sekundentakt
   * ab, solange er läuft und man ihn sehen kann.
   *
   * Zurückspielen schreibt in die Ordner der Konsole selbst. Es verlangt deshalb zwei
   * Klicks auf denselben Knopf (wie das Löschen anderswo hier), und die Anfrage trägt
   * "confirm": true — die Konsole nimmt sie sonst nicht an. */
  const sv = { data: null, error: "", loaded: false, sel: new Set(), drive: "",
               open: new Set(), timer: 0, polling: false, job: null, dismissed: "" };

  const svWhen = (sec) => (sec > 0
    ? new Date(sec * 1000).toLocaleString(LOCALE, { day: "2-digit", month: "2-digit", year: "numeric",
                                                      hour: "2-digit", minute: "2-digit" })
    : "—");
  /* Für Bildschirmleser: zwei Sicherungen derselben Minute sollen sich unterscheiden lassen. */
  const svWhenSec = (sec) => (sec > 0
    ? new Date(sec * 1000).toLocaleString(LOCALE, { day: "2-digit", month: "2-digit", year: "numeric",
                                                      hour: "2-digit", minute: "2-digit", second: "2-digit" })
    : "—");
  const svName = (t) => t.name || t.id;
  const svActive = () => !!(sv.job && sv.job.active);
  const SV_KIND = { backup: "Sicherung", auto: "Automatische Sicherung", verify: "Prüfung", restore: "Zurückspielen", delete: "Löschen", export: "Auslesen", import: "Einspielen" };
  /* PS5 und PS4 getrennt, Spiele und Apps getrennt (YouTube & Co. sind keine Spiele). */
  const SV_GROUPS = [["PS5", "game", "PS5-Spiele"], ["PS4", "game", "PS4-Spiele"], ["ProsperoEden", "game", "ProsperoEden-Spiele"]];   /* apps are never listed (the app leaves them alone) */

  const svSyncSelection = () => {
    const keys = new Set();
    sv.data.users.forEach((u) => u.titles.forEach((t) => keys.add(`${u.uid}/${t.id}`)));
    /* nothing is chosen on its own (user, 13.11.2026): the person ticks what to back up; what is gone from the console is gone from the choice too */
    [...sv.sel].forEach((k) => { if (!keys.has(k)) sv.sel.delete(k); });
  };

  const svSelBytes = () => {
    let n = 0;
    sv.data.users.forEach((u) => u.titles.forEach((t) => { if (sv.sel.has(`${u.uid}/${t.id}`)) n += t.bytes; }));
    return n;
  };

  /* Die Kopfkästchen der Benutzer stehen auf „alle", „keiner" oder dazwischen. */
  const svUserBoxes = () => {
    sv.data.users.forEach((u) => {
      const cb = $(`#sv-users [data-sv-user="${u.uid}"]`);
      if (!cb) return;
      const n = u.titles.filter((t) => sv.sel.has(`${u.uid}/${t.id}`)).length;
      cb.checked = n > 0 && n === u.titles.length;
      cb.indeterminate = n > 0 && n < u.titles.length;
    });
  };

  const svRenderUsers = () => {
    const d = sv.data, host = $("#sv-users");
    if (!d.users.length) {
      host.innerHTML = `<p class="pt-empty">Auf der Konsole wurden keine Spielstände gefunden.</p>`;
      return;
    }
    host.innerHTML = d.users.map((u) => `<div class="sv-user">
      <label class="sv-user-head"><input type="checkbox" data-sv-user="${esc(u.uid)}">
        <span class="sv-avatar" aria-hidden="true">${esc((u.name || "?").trim().charAt(0).toUpperCase())}${u.emulator ? "" : `<img src="/api/v1/saves/avatar?uid=${esc(u.uid)}" alt="" loading="lazy">`}</span>
        <span class="sv-user-name"><b>${esc(u.name)}</b><span class="muted">${u.emulator ? "Emulator" : "Benutzer"}</span></span>
        <span class="muted sv-user-sum">${esc(String(u.titles.length))} Titel · ${esc(bytes(u.bytes))}</span></label>
      ${SV_GROUPS.map(([plat, kind, label]) => {
        const list = u.titles.filter((t) => t.platform === plat && (t.kind === "app" ? "app" : "game") === kind);
        if (!list.length) return "";
        return `<h4 class="sv-group">${esc(label)} <span class="muted">${esc(String(list.length))}</span></h4>`
          + list.map((t) => {
            const k = `${u.uid}/${t.id}`;
            /* saves (PS5 and PS4) can be read out as ZIP files of plain files for another console: one button per title, the app reads out every slot the game keeps (no choice to make) */
            const slots = Array.isArray(t.slots) ? t.slots : [];
            const zips = slots.length ? `<button type="button" class="btn ghost sv-zip" data-sv-export="${esc(k)}" data-name="${esc(svName(t))}"
              aria-label="${esc(svName(t))} als ZIP-Datei auslesen">Als ZIP</button>` : "";
            /* ProsperoEden keeps plain files: backed up and put back here, deleted or moved to another console in the file manager (the console refuses the rest) */
            if (t.emulator) return `<div class="sv-title-row"><label class="sv-title"><input type="checkbox" data-sv-title="${esc(k)}"${sv.sel.has(k) ? " checked" : ""}>
          <span class="sv-t-name"><b>${esc(svName(t))}</b>
            <small>${esc(t.id)} · Emulator · ${esc(String(t.files || 0))} Dateien${t.installed ? "" : " · nicht installiert"}</small></span>
          <span class="sv-t-size">${esc(bytes(t.bytes))}<small>${t.mtime ? esc(svWhen(t.mtime)) : ""}</small></span></label>
          <span class="muted sv-pe-note">Gewöhnliche Dateien: löschen oder übertragen im Dateimanager</span></div>`;
            return `<div class="sv-title-row"><label class="sv-title"><input type="checkbox" data-sv-title="${esc(k)}"${sv.sel.has(k) ? " checked" : ""}>
          <span class="sv-t-name"><b>${esc(svName(t))}</b>
            <small>${esc(t.id)} · ${esc(t.platform)}${t.kind === "app" ? " · App" : ""}${t.installed ? "" : " · nicht installiert"}</small></span>
          <span class="sv-t-size">${esc(bytes(t.bytes))}<small>${t.mtime ? esc(svWhen(t.mtime)) : ""}</small></span></label>
          ${zips}
          <button type="button" class="btn ghost sv-del" data-sv-delete="${esc(k)}" data-name="${esc(svName(t))}" aria-label="${esc(svName(t))} löschen">Löschen</button></div>`;
          }).join("");
      }).join("")}</div>`).join("");
    /* No inline handler (the page's CSP forbids it): a user without a picture keeps the initial. */
    host.querySelectorAll(".sv-avatar img").forEach((im) => im.addEventListener("error", () => im.remove(), { once: true }));
    svUserBoxes();
  };

  const svRenderDrives = () => {
    const drives = sv.data.drives;
    if (!drives.some((x) => x.mount === sv.drive)) {
      /* Besser auf einen Stick oder eine Platte als auf den Speicher, der die Spielstände selbst hält. */
      const ext = drives.find((x) => x.mount !== "/user");
      sv.drive = (ext || drives[0] || {}).mount || "";
    }
    $("#sv-drives").innerHTML = drives.length ? drives.map((x) =>
      `<label class="cp-choice"><input type="radio" name="sv-drive" value="${esc(x.mount)}"${x.mount === sv.drive ? " checked" : ""}>
        <span class="cp-choice-text"><b>${esc(x.label)}</b><span class="muted">${esc(bytes(x.free_bytes))} frei</span></span></label>`).join("")
      : `<p class="pt-empty">Es wurde kein Laufwerk gefunden.</p>`;
  };

  /* Der Sicherungsknopf und der Satz darunter, der sagt, warum er gesperrt ist. */
  const svRenderStart = () => {
    const d = sv.data, btn = $("#sv-start"), hint = $("#sv-hint");
    const drive = d.drives.find((x) => x.mount === sv.drive);
    const need = svSelBytes();
    let why = "";
    if (d.game_running) why = "Es läuft ein Spiel. Beende es zuerst.";
    else if (svActive()) why = "Es läuft schon ein Vorgang.";
    else if (!sv.sel.size) why = "Wähle mindestens einen Titel.";
    else if (!drive) why = "Wähle ein Ziel.";
    else if (drive.free_bytes < need + 64 * 1048576) why = "Auf dem Ziel ist zu wenig Platz.";
    btn.disabled = !!why;
    hint.textContent = why || `${sv.sel.size} Titel ausgewählt, zusammen ${bytes(need)}.`;
    txt("#sv-sub", `${d.users.length} Benutzer · `
      + `${d.users.reduce((n, u) => n + u.titles.length, 0)} Titel · `
      + `${bytes(d.users.reduce((n, u) => n + u.bytes, 0))} auf der Konsole`);
  };

  /* ── Automatisch sichern (07.12.2026): nach dem Ende eines Spiels, nur bei geänderten Spielständen; „behalten“ räumt nur die automatischen
     Sicherungen desselben Spiels auf demselben Laufwerk auf. Jede Änderung gilt sofort (/api/v1/saves/auto). */
  const svTitleName = (id) => {
    for (const u of (sv.data && sv.data.users) || []) {
      const t = u.titles.find((x) => x.id === id || (id === "PPSA99016" && x.id === "PPSA99008"));
      if (t) return svName(t);
    }
    return id;
  };
  /* What „behalten“ takes away at the next automatic backup of each game (U-28, 08.12.2026). The app (savebackup.c, sa_prune) keeps the
     newest `keep` automatic backups of a game - of this console, on the target drive, holding that game alone (ProsperoEden's two ids are
     one series) - and the new backup counts as one of them. Lowering the number deletes nothing at once: the page names beforehand what
     will go. Backups of accounts the app does not know stay; the list does not say whose they are, so this is the most that can go. */
  const svAutoLosses = (keepN) => {
    const a = sv.data && sv.data.auto;
    if (!a || !(keepN > 0)) return [];
    const series = (id) => (id === "PPSA99016" ? "PPSA99008" : id);
    const count = new Map();
    for (const b of (sv.data.backups || [])) {
      const titles = b.titles || [];
      if (b.kind !== "auto" || !b.this_console || b.mount !== a.target || !titles.length) continue;
      const id = series(titles[0].id);
      if (!titles.every((t) => series(t.id) === id)) continue;
      count.set(id, (count.get(id) || 0) + 1);
    }
    return [...count].map(([id, n]) => ({ id, n: n + 1 - keepN })).filter((x) => x.n > 0);
  };
  const svRenderAuto = () => {
    const a = sv.data && sv.data.auto;
    const on = $("#sv-auto-on"), sel = $("#sv-auto-target"), keep = $("#sv-auto-keep");
    $("#sv-auto-card").hidden = !a;
    if (!a) return;
    on.checked = !!a.enabled;
    const drives = sv.data.drives || [];
    const opts = drives.map((x) => [x.mount, `${x.label} · ${bytes(x.free_bytes)} frei`]);
    if (a.target && !drives.some((x) => x.mount === a.target)) opts.push([a.target, `${a.target === "/user" ? "Interne SSD" : a.target} (nicht da)`]);
    const html = opts.map(([v, l]) => `<option value="${esc(v)}"${v === a.target ? " selected" : ""}>${esc(l)}</option>`).join("");
    if (sel.innerHTML !== html && document.activeElement !== sel) sel.innerHTML = html;
    if (document.activeElement !== keep) keep.value = String(a.keep);
    keep.max = String(a.keep_max || 100);
    const tgt = opts.find(([v]) => v === a.target);
    txt("#sv-auto-sub", a.enabled
      ? `an · ${tgt ? tgt[1].split(" · ")[0] : a.target} · ${a.keep ? `die neuesten ${a.keep} je Spiel` : "alle behalten"}`
      : "aus");
    const parts = [];
    /* watching_known false: the game ran already when the backup began; with nothing to compare with, its end backs it up in any case */
    if (a.enabled && a.watching) parts.push(`Läuft gerade: ${svTitleName(a.watching)}. ${a.watching_known === false
      ? "Es lief schon, als die Sicherung begann: Nach dem Ende wird auf jeden Fall gesichert."
      : "Nach dem Ende wird gesichert, wenn sich etwas geändert hat."}`);
    if (a.enabled && Array.isArray(a.pending) && a.pending.length) parts.push(`Wartet auf die Sicherung: ${a.pending.map(svTitleName).join(", ")}.`);
    if (a.last && a.last.when) parts.push(`Zuletzt (${svWhen(a.last.when)}, ${svTitleName(a.last.id)}): ${a.last.text}`);
    const loss = a.enabled ? svAutoLosses(a.keep) : [];
    if (loss.length) parts.push(`Bei der nächsten Sicherung dieser Spiele löscht die App ältere automatische: ${loss.map((x) => `${svTitleName(x.id)} (${x.n})`).join(", ")}.`);
    const st = $("#sv-auto-state");
    /* je Satz ein eigener Knoten: die Übersetzung erkennt nur ganze Sätze als Muster (Prüfrunde 08.12.2026) */
    st.innerHTML = parts.map((p) => `<span>${esc(p)}</span>`).join(" ");
    st.classList.toggle("cp-err", !!(a.last && a.last.result === "failed" && !a.watching && !(a.pending || []).length));
  };
  const svAutoSet = async (body) => {
    try {
      const r = await api("/api/v1/saves/auto", { method: "POST", body: JSON.stringify(body) });
      if (sv.data) { sv.data.auto = r; svRenderAuto(); }
    } catch (e) {
      toast(e.message, "error");
      svRenderAuto();
    }
  };
  $("#sv-auto-on").addEventListener("change", (e) => svAutoSet({ enabled: e.target.checked }));
  $("#sv-auto-target").addEventListener("change", (e) => svAutoSet({ target: e.target.value }));
  $("#sv-auto-keep").addEventListener("change", (e) => {
    const n = Math.floor(Number(e.target.value));
    const max = (sv.data && sv.data.auto && sv.data.auto.keep_max) || 100;
    if (!Number.isFinite(n) || n < 0 || n > max) { toast(`Bitte eine Zahl von 0 bis ${max}.`, "error"); svRenderAuto(); return; }
    svAutoSet({ keep: n });
  });

  /* the games of a backup, for its heading: the first three, then "+N" (the list said only when, not which game) */
  const svBkGames = (b) => {
    const names = (b.titles || []).map((t) => svName(t));
    return names.slice(0, 3).join(", ") + (names.length > 3 ? ` +${names.length - 3}` : "");
  };
  const svRenderBackups = () => {
    const list = Array.isArray(sv.data.backups) ? sv.data.backups : [];
    txt("#sv-bk-sub", list.length ? `${list.length} ${list.length === 1 ? "Sicherung" : "Sicherungen"}, die neueste zuerst` : "");
    const un = sv.data.unfinished > 0 ? sv.data.unfinished : 0;
    const note = $("#sv-unfinished");
    note.hidden = !un;
    note.textContent = un
      ? `${un} ${un === 1 ? "unfertige Sicherung liegt" : "unfertige Sicherungen liegen"} auf den Laufwerken (zum Beispiel nach einem Stromausfall mitten im Sichern). `
        + "Sie sind unbrauchbar und belegen Platz; die App zeigt und löscht sie nicht. Zu erkennen sind sie an der Datei .ps5cc-unfertig "
        + "im Ordner unter PS5-Sicherung/Spielstaende; am PC oder per FTP lassen sie sich entfernen."
      : "";
    $("#sv-backups").innerHTML = list.length ? list.map((b) => {
      const open = sv.open.has(b.path);
      return `<div class="sv-bk">
        <div class="sv-bk-head">
          <div class="sv-bk-main"><b>${esc(svBkGames(b) || svWhen(b.created))}</b>
            ${b.kind === "undo" ? `<span class="badge quiet" title="So war der Stand, bevor ein Titel zurückgespielt wurde.">Stand vor dem Zurückspielen</span>` : ""}
            ${b.kind === "auto" ? `<span class="badge quiet" title="Nach dem Ende des Spiels von selbst angelegt.">automatisch</span>` : ""}
            ${b.this_console ? "" : `<span class="badge warn" title="Diese Sicherung stammt von einer anderen Konsole und lässt sich hier nicht zurückspielen.">andere Konsole</span>`}
            <small>${esc(svWhen(b.created))} · ${esc(b.label)} · ${esc(String((b.titles || []).length))} Titel · ${esc(bytes(b.bytes))}
              · ${esc(String(b.users.length))} Benutzer</small></div>
          <div class="row-gap">
            <button type="button" class="btn ghost" data-sv-verify="${esc(b.path)}" aria-label="${b.kind === "undo" ? "Stand vor dem Zurückspielen" : "Sicherung"} vom ${esc(svWhenSec(b.created))} prüfen">Prüfen</button>
            <button type="button" class="btn ghost" data-sv-open="${esc(b.path)}" aria-expanded="${open ? "true" : "false"}">${open ? "Titel ausblenden" : "Titel anzeigen"}</button>
          </div>
        </div>
        <div class="sv-bk-titles"${open ? "" : " hidden"}>${b.titles.map((t) => {
          const u = b.users.find((x) => x.uid === t.uid);
          return `<div class="sv-bk-row">
            <span class="sv-t-name"><b>${esc(svName(t))}</b><small>${esc(t.id)} · ${esc(t.platform)}${u && b.users.length > 1 ? " · " + esc(u.name) : ""}</small></span>
            <span class="sv-t-size">${esc(bytes(t.bytes))}</span>
            ${b.this_console ? `<button type="button" class="btn ghost" data-sv-restore="${esc(b.path)}" data-uid="${esc(t.uid)}"
                data-id="${esc(t.id)}" data-name="${esc(svName(t))}" aria-label="${esc(svName(t))}${u && b.users.length > 1 ? " von " + esc(u.name) : ""} aus ${b.kind === "undo" ? "dem Stand vor dem Zurückspielen" : "der Sicherung"} vom ${esc(svWhenSec(b.created))} zurückspielen">Zurückspielen</button>` : ""}
          </div>`;
        }).join("")}</div>
      </div>`;
    }).join("") : `<p class="pt-empty">Noch keine Sicherung. Wähle oben aus, was gesichert werden soll, und wohin.</p>`;
  };

  /* The ZIPs that are ready to be downloaded (and the ones to be deleted again). */
  const svRenderExports = () => {
    const list = (sv.data && sv.data.exports) || [];
    txt("#sv-tr-sub", list.length ? `${list.length} ${list.length === 1 ? "ZIP-Datei" : "ZIP-Dateien"} bereit, die neueste zuerst` : "");
    $("#sv-exports").innerHTML = list.length ? list.map((x) => `<div class="sv-ex-row">
        <span class="sv-t-name"><b>${esc(x.name)}</b><small>${esc(bytes(x.bytes))} · ${esc(svWhen(x.created))}</small></span>
        <a class="btn ghost" href="/api/v1/saves/export/download?name=${encodeURIComponent(x.name)}" download>Herunterladen</a>
        <button type="button" class="btn ghost" data-sv-exdel="${esc(x.name)}" aria-label="${esc(x.name)} löschen">Löschen</button>
      </div>`).join("")
      : `<p class="pt-empty">Noch keine ZIP-Datei. Drücke oben bei einem Titel auf „Als ZIP“.</p>`;
  };


  /* ── Einspielen: ein Spielstand aus einer ZIP-Datei (saveimport.c) ───────────────
     Die ZIP-Datei geht über den Upload des Dateimanagers in den Eingangsordner der Konsole, die App prüft sie (…/import/plan) und
     zeigt, was drin ist; dann wählt man den Benutzer. Erst „Einspielen“ ändert etwas. */
  const svIm = { name: "", names: [], plan: null, user: "", busy: false, msg: "" };
  const svImName = (fname) => {
    const n = String(fname).replace(/\.zip$/i, "").replace(/[^A-Za-z0-9._-]/g, "_").replace(/\.{2,}/g, "_").replace(/^\.+/, "").slice(0, 80) || "spielstand";
    return `import-${Date.now()}-${n}.zip`;
  };

  const svImRender = () => {
    const host = $("#sv-im-plan");
    txt("#sv-im-state", svIm.msg);
    const p = svIm.plan, d = sv.data;
    if (!p) { host.innerHTML = ""; return; }
    if (!p.importable) {
      host.innerHTML = `<div class="sv-im-card"><p class="cp-err">${esc(p.why)}</p>
        <div class="cp-actions"><button type="button" class="btn" data-sv-imdrop>Verwerfen</button></div></div>`;
      return;
    }
    const users = p.users || [];
    if (!users.some((u) => u.uid === svIm.user)) svIm.user = (users[0] || {}).uid || "";
    const sel = users.find((u) => u.uid === svIm.user);
    const drive = d && d.drives.find((x) => x.mount === sv.drive);
    const needBackup = !!(sel && sel.has_title);
    const why = d && d.game_running ? "Es läuft ein Spiel. Beende es zuerst."
      : svActive() ? "Es läuft schon ein Vorgang."
      : !users.length ? "Auf der Konsole gibt es keinen Benutzer."
      : needBackup && !drive ? "Für den Stand davor wird ein Ziel gebraucht: oben bei „Wohin soll gesichert werden?“ eines wählen."
      : p.free_bytes >= 0 && p.free_bytes < 2 * p.image_bytes + 64 * 1048576 ? "Auf der internen Platte ist zu wenig Platz."
      : "";
    host.innerHTML = `<div class="sv-im-card">
      <p><b>${esc(p.title_name || p.main_title || p.title_id)}</b> <span class="muted">${esc(p.title_id)} · ${esc(p.platform || "PS5")} · ${esc(p.slot)}</span></p>
      <p class="muted">${esc(String(p.files))} Dateien, ${esc(bytes(p.bytes))}</p>
      ${p.converted ? `<p class="muted">Dieser Spielstand liegt im neueren Abbildformat der Konsole. Er wird als klassisches Abbild angelegt; ob das Spiel ihn annimmt, zeigt erst ein Start des Spiels.</p>` : ""}
      ${svIm.names.length > 1 ? `<p class="muted">${esc(String(svIm.names.length))} ZIP-Dateien: Alle Spielstände dieses Titels werden nacheinander eingespielt.</p>` : ""}
      <p class="cp-step">Für welchen Benutzer?</p>
      <div class="cp-list">${users.map((u) => `<label class="cp-choice"><input type="radio" name="sv-im-user" value="${esc(u.uid)}"${u.uid === svIm.user ? " checked" : ""}>
        <span class="cp-choice-text"><b>${esc(u.name)}</b><span class="muted">${u.has_slot ? "hat diesen Spielstand schon: er wird ersetzt" : u.has_title ? "hat schon Spielstände dieses Titels" : "noch kein Spielstand dieses Titels"}</span></span></label>`).join("")}</div>
      ${needBackup && drive ? `<p class="muted">Der jetzige Stand wird vorher auf ${esc(drive.label)} gesichert.</p>` : ""}
      <div class="cp-actions"><p class="muted sv-hint">${esc(why)}</p>
        <button type="button" class="btn" data-sv-imdrop>Verwerfen</button>
        <button type="button" class="btn primary" id="sv-im-go"${why ? " disabled" : ""}>Einspielen</button></div></div>`;
  };

  /* one or several ZIP files (the slots of one title): all are uploaded, the first is shown, the import puts them in one after the other */
  const svImPick = async (files) => {
    const list = Array.from(files || []);
    if (!list.length || svIm.busy) return;
    if (list.some((f) => !/\.zip$/i.test(f.name))) { toast("Bitte eine ZIP-Datei wählen.", "error"); return; }
    if (list.length > 16) { toast("Höchstens 16 ZIP-Dateien auf einmal.", "error"); return; }
    svIm.busy = true;
    svIm.plan = null;
    svIm.names = [];
    svIm.msg = "wird hochgeladen …";
    svImRender();
    const names = [];
    try {
      const inbox = await api("/api/v1/saves/import/inbox", { method: "POST" });
      for (const file of list) {
        const name = svImName(file.name);
        /* erst fragen, dann senden: Eine Ablehnung („belegt“, „kein Platz“) kam sonst erst nach der ganzen ZIP, bei einer großen gar nicht
           (Prüfung 04.12.2026) */
        await api(`/api/v1/files/upload/ready?path=${encodeURIComponent(inbox.path)}&name=${encodeURIComponent(name)}&size=${file.size || 0}`, { timeoutMs: 15000 });
        const r = await fetch(`/api/v1/files/upload?path=${encodeURIComponent(inbox.path)}&name=${encodeURIComponent(name)}`, { method: "POST", body: file });
        let d = null;
        try { d = await r.json(); } catch { /* keine Antwort */ }
        if (!r.ok || !d || d.ok === false) throw new Error((d && d.message) || `Die Konsole meldet einen Fehler (HTTP ${r.status}).`);
        names.push(name);
        await new Promise((res) => setTimeout(res, 2));     /* Date.now() in the names: never twice the same */
      }
      svIm.msg = "wird geprüft …";
      svImRender();
      svIm.plan = await api("/api/v1/saves/import/plan", { method: "POST", body: JSON.stringify({ name: names[0] }) });
      svIm.name = names[0];
      svIm.names = names;
    } catch (e) {
      toast(e instanceof TypeError ? "Die Verbindung brach ab." : e.message, "error");
      for (const name of names) { try { await api("/api/v1/saves/import/discard", { method: "POST", body: JSON.stringify({ name }) }); } catch { /* weg oder nie da */ } }
    }
    svIm.msg = "";
    svIm.busy = false;
    svImRender();
  };

  const svImGo = async () => {
    const p = svIm.plan;
    if (!p) return;
    const sel = (p.users || []).find((u) => u.uid === svIm.user);
    const drive = sv.data && sv.data.drives.find((x) => x.mount === sv.drive);
    const body = svIm.names.length > 1 ? { names: svIm.names, user: svIm.user } : { name: p.name, user: svIm.user };
    if (sel && sel.has_title && drive) body.mount = drive.mount;
    $("#sv-im-go").disabled = true;
    try {
      svStarted(await api("/api/v1/saves/import", { method: "POST", body: JSON.stringify(body) }));
    } catch (e) { toast(e.message, "error"); svImRender(); }
  };

  const svImDrop = async () => {
    const names = svIm.names.length ? svIm.names : svIm.name ? [svIm.name] : [];
    svIm.plan = null;
    svIm.name = "";
    svIm.names = [];
    svImRender();
    for (const name of names) { try { await api("/api/v1/saves/import/discard", { method: "POST", body: JSON.stringify({ name }) }); } catch { /* weg oder nie da */ } }
  };

  const svRenderJob = () => {
    const j = sv.job, card = $("#sv-job-card");
    const recent = j && j.state !== "idle" && (j.active || (j.finished_ago_s >= 0 && j.finished_ago_s < 900));
    if (!recent || (!j.active && sv.dismissed === `${j.kind}|${j.path}|${j.state}`)) { card.hidden = true; return; }
    card.hidden = false;
    const kind = SV_KIND[j.kind] || "Vorgang";
    const cancel = $("#sv-cancel");
    let body = "";
    if (j.active) {
      txt("#sv-job-title", `${kind} läuft`);
      txt("#sv-job-sub", j.elapsed_s > 0 ? `seit ${ptDur(j.elapsed_s)}` : "");
      body = `<p class="cp-num"><b>${esc(j.phase)}</b> · ${esc(String(j.percent))} %</p>
        <div class="cp-bar" role="progressbar" aria-label="Fortschritt" aria-valuemin="0" aria-valuemax="100" aria-valuenow="${Math.max(0, Math.min(100, j.percent))}"><div style="width:${Math.max(0, Math.min(100, j.percent))}%"></div></div>
        <p class="muted cp-cur">${j.kind === "export" || j.kind === "import" ? esc(j.current || "") : `${esc(String(j.files_done))} von ${esc(String(j.files_total))} Dateien${j.current ? " · " + esc(j.current) : ""}`}</p>`;
      cancel.textContent = "Abbrechen";
      cancel.hidden = !j.can_cancel;       /* beim Ersetzen der Dateien nimmt die Konsole keinen Abbruch mehr an */
    } else {
      cancel.hidden = false;
      cancel.textContent = "Ausblenden";
      if (j.state === "done") {
        txt("#sv-job-title", `${kind} fertig`);
        txt("#sv-job-sub", "");
        if (j.kind === "backup" || j.kind === "auto")
          body = `<p class="cp-ok">${esc(String(j.ok_files))} Dateien gesichert, zurückgelesen und geprüft.</p>
            <p class="sv-job-path muted">Ordner: <code>${esc(j.path)}</code></p>
            ${j.note ? `<p class="muted">${esc(j.note)}</p>` : ""}`;
        else if (j.kind === "verify")
          body = `<p class="cp-ok">Alle ${esc(String(j.ok_files))} Dateien stimmen mit der Sicherung überein.</p>`;
        else if (j.kind === "export")
          body = `<p class="cp-ok">${esc(String(j.ok_files))} Dateien ausgelesen und in eine ZIP-Datei gepackt.</p>
            <p class="sv-job-path muted">Datei: <code>${esc(j.path)}</code></p>
            ${j.note ? `<p class="muted">${esc(j.note)}</p>` : ""}
            <a class="btn primary sv-job-dl" href="/api/v1/saves/export/download?name=${encodeURIComponent(String(j.path).split("/").pop())}" download>Herunterladen</a>`;
        else if (j.kind === "import")
          body = `<p class="cp-ok">${esc(String(j.ok_files))} Dateien eingespielt, im neuen Abbild zurückgelesen und geprüft.</p>
            <p class="sv-job-path muted">Abbild: <code>${esc(j.path)}</code></p>
            ${j.undo ? `<p class="sv-job-path muted">Der Stand davor liegt hier und lässt sich zurückspielen: <code>${esc(j.undo)}</code></p>` : ""}
            ${j.note ? `<p class="muted">${esc(j.note)}</p>` : ""}
            <p class="muted">Starte jetzt das Spiel und prüfe den Spielstand.</p>`;
        else if (j.kind === "delete")
          body = `<p class="cp-ok">Die Spielstände wurden gelöscht.</p>
            ${j.undo ? `<p class="sv-job-path muted">Der Stand davor liegt hier und lässt sich zurückspielen: <code>${esc(j.undo)}</code></p>` : ""}
            ${j.note ? `<p class="muted">${esc(j.note)}</p>` : ""}`;
        else
          body = `<p class="cp-ok">${esc(String(j.ok_files))} Dateien zurückgespielt und geprüft.</p>
            ${j.undo ? `<p class="sv-job-path muted">Der Stand davor liegt hier und lässt sich genauso zurückspielen: <code>${esc(j.undo)}</code></p>` : ""}
            ${j.note ? `<p class="muted">${esc(j.note)}</p>` : ""}`;
      } else if (j.state === "failed") {
        txt("#sv-job-title", `${kind} fehlgeschlagen`);
        txt("#sv-job-sub", "");
        body = `<p class="cp-err">${esc(j.error)}</p>
          ${j.undo ? `<p class="sv-job-path muted">Der Stand davor liegt hier: <code>${esc(j.undo)}</code></p>` : ""}`;
      } else {
        txt("#sv-job-title", `${kind} abgebrochen`);
        txt("#sv-job-sub", "");
        body = `<p class="muted">${j.kind === "verify" ? "Die Prüfung wurde abgebrochen."
          : j.kind === "restore" || j.kind === "import" ? "Auf der Konsole wurde nichts verändert."
          : "Das Angefangene wurde entfernt."}</p>
          ${j.kind === "restore" && j.undo ? `<p class="sv-job-path muted">Die Sicherung des jetzigen Stands, die schon fertig war, bleibt liegen: <code>${esc(j.undo)}</code></p>` : ""}`;
      }
    }
    $("#sv-job").innerHTML = body;
  };

  const svRender = () => {
    if (!sv.loaded) { txt("#sv-sub", "wird gelesen …"); return; }
    if (!sv.data) {
      txt("#sv-sub", "nicht verfügbar");
      $("#sv-users").innerHTML = `<p class="pt-empty">Die Spielstände ließen sich nicht lesen: ${esc(sv.error)}</p>`;
      ["#sv-drives", "#sv-backups", "#sv-exports", "#sv-auto-target"].forEach((s) => { $(s).innerHTML = ""; });
      txt("#sv-auto-sub", "");
      txt("#sv-auto-state", "");
      txt("#sv-tr-sub", "");
      txt("#sv-bk-sub", "");
      txt("#sv-hint", "");
      $("#sv-start").disabled = true;
      $("#sv-game").hidden = true;
      $("#sv-job-card").hidden = true;
      return;
    }
    const d = sv.data;
    const game = $("#sv-game");
    game.hidden = !d.game_running;
    game.textContent = d.game_running
      ? `Ein Spiel läuft (${d.game_id}). Solange es läuft, werden keine Spielstände gesichert oder zurückgespielt, `
        + "auch von pausierten Spielen nicht. Beende das Spiel zuerst." : "";
    svRenderUsers();
    svRenderDrives();
    svRenderStart();
    svRenderAuto();
    svRenderBackups();
    svRenderExports();
    svImRender();
    svRenderJob();
  };

  const loadSaves = async () => {
    const seq = sv.loadSeq = (sv.loadSeq || 0) + 1;       /* eine ältere, langsamere Antwort überschreibt keine neuere */
    try {
      /* Die Konsole misst jeden Titel nach; während einer Sicherung dauert das länger. */
      const d = await api("/api/v1/saves", { timeoutMs: 20000 });
      if (seq !== sv.loadSeq) return;
      if (!d || !Array.isArray(d.users) || !Array.isArray(d.drives) || !Array.isArray(d.backups))
        throw new Error("unerwartete Antwort der Konsole");
      sv.data = d;
      if (d.job) sv.job = d.job;
      sv.error = "";
      svSyncSelection();
    } catch (e) {
      if (seq !== sv.loadSeq) return;
      sv.error = e.message || "nicht verfügbar";
      sv.data = null;
    }
    sv.loaded = true;
    svRender();
    svSync();
  };

  /* Zwischen den großen Abfragen genügt der Auftrag allein. Ist er zu Ende, lädt die Seite
     neu: Es gibt dann eine Sicherung mehr, und ein Spiel kann inzwischen laufen. */
  const svPoll = async () => {
    if (sv.polling) return;                     /* die Konsole antwortet langsam: nicht stapeln */
    sv.polling = true;
    try {
      const j = await api("/api/v1/saves/job");
      const was = svActive();
      sv.job = j;
      svRenderJob();
      /* die hochgeladene Datei ist verbraucht; bei mehreren ZIP-Dateien auch nach einem Teilerfolg (die fertigen sind gelöscht), dann neu wählen */
      if (was && !j.active && j.kind === "import" && (j.state === "done" || ((j.state === "failed" || j.state === "cancelled") && svIm.names.length > 1))) {
        const left = j.state === "done" ? [] : svIm.names.slice();      /* was der Auftrag nicht verbraucht hat, bleibt sonst für immer im Eingang liegen */
        svIm.plan = null; svIm.name = ""; svIm.names = [];
        svImRender();
        for (const name of left) { try { await api("/api/v1/saves/import/discard", { method: "POST", body: JSON.stringify({ name }) }); } catch { /* schon verbraucht (404) */ } }
      }
      if (was && !j.active) await loadSaves();
      svSync();
    } catch { /* die nächste Runde versucht es wieder */ }
    sv.polling = false;
  };

  /* Läuft nur, solange man es sehen kann: Reiter vorn, Seite vorn, ein Auftrag läuft. */
  const svSync = () => {
    const run = state.page === "games" && pt.tab === "saves" && !document.hidden && svActive();
    if (run && !sv.timer) {
      sv.timer = setInterval(svPoll, 1000);
    } else if (!run && sv.timer) {
      clearInterval(sv.timer);
      sv.timer = 0;
    }
  };

  const svStarted = (j) => {
    sv.job = j;
    sv.dismissed = "";
    if (sv.data) svRenderStart();
    svRenderJob();
    svSync();
    /* Wer weiter unten in der Liste geklickt hat, soll den Fortschritt sehen. */
    $("#sv-job-card").scrollIntoView({ behavior: "smooth", block: "start" });
  };

  const svStart = async () => {
    const d = sv.data;
    if (!d) return;
    const users = d.users.filter((u) => u.titles.some((t) => sv.sel.has(`${u.uid}/${t.id}`))).map((u) => u.uid);
    try {
      svStarted(await api("/api/v1/saves/backup", { method: "POST",
        body: JSON.stringify({ target: sv.drive, users, titles: [...sv.sel] }) }));
    } catch (e) { toast(e.message, "error"); }
  };

  const svPane = $("#gm-pane-saves");
  svPane.addEventListener("change", (e) => {
    const t = e.target;
    if (t.matches("[data-sv-title]")) {
      if (t.checked) sv.sel.add(t.dataset.svTitle); else sv.sel.delete(t.dataset.svTitle);
      svUserBoxes();
      svRenderStart();
    } else if (t.matches("[data-sv-user]")) {
      const u = sv.data.users.find((x) => x.uid === t.dataset.svUser);
      if (u) u.titles.forEach((x) => {
        const k = `${u.uid}/${x.id}`;
        if (t.checked) sv.sel.add(k); else sv.sel.delete(k);
      });
      $$(`#sv-users [data-sv-title^="${t.dataset.svUser}/"]`).forEach((cb) => { cb.checked = t.checked; });
      svUserBoxes();
      svRenderStart();
    } else if (t.name === "sv-drive") {
      sv.drive = t.value;
      svRenderStart();
      svImRender();
    } else if (t.id === "sv-im-file") {
      const f = Array.from(t.files || []);
      t.value = "";
      svImPick(f);
    } else if (t.name === "sv-im-user") {
      svIm.user = t.value;
      svImRender();
    }
  });
  /* Dateiwähler, die als <label class="btn"> aussehen wie Knöpfe: mit Tab erreichbar (tabindex) und mit Enter/Leertaste zu öffnen, wie
     ein Knopf (Prüfung 30.11.2026 abends: nur „ZIP-Datei wählen …“ ging) */
  document.addEventListener("keydown", (e) => {
    if (e.key !== "Enter" && e.key !== " ") return;
    const l = e.target && e.target.closest ? e.target.closest("label.btn[role=button]") : null;
    if (!l || e.target !== l) return;
    const c = l.control || l.querySelector("input[type=file]");
    if (!c || c.disabled) return;
    e.preventDefault();
    c.click();
  });
  svPane.addEventListener("click", async (e) => {
    const b = e.target.closest("button");
    if (!b) return;
    if (b.id === "sv-start") { svStart(); return; }
    if (b.id === "sv-im-go") { svImGo(); return; }
    if (b.dataset.svImdrop !== undefined) { svImDrop(); return; }
    if (b.id === "sv-reload") { loadSaves(); return; }
    if (b.id === "sv-cancel") {
      if (svActive()) {
        try { svStarted(await api("/api/v1/saves/cancel", { method: "POST" })); } catch (err) { toast(err.message, "error"); }
      } else if (sv.job) {
        sv.dismissed = `${sv.job.kind}|${sv.job.path}|${sv.job.state}`;
        svRenderJob();
      }
      return;
    }
    if (b.dataset.svOpen) {
      const path = b.dataset.svOpen;
      const open = !sv.open.has(path);
      if (open) sv.open.add(path); else sv.open.delete(path);
      b.setAttribute("aria-expanded", open ? "true" : "false");
      b.textContent = open ? "Titel ausblenden" : "Titel anzeigen";
      const box = b.closest(".sv-bk").querySelector(".sv-bk-titles");
      if (box) box.hidden = !open;
      if (open) oPush(() => sv.open.has(path), () => { const x = $(`[data-sv-open="${CSS.escape(path)}"]`); if (x) x.click(); },
        () => $(`[data-sv-open="${CSS.escape(path)}"]`));
      return;
    }
    if (b.dataset.svVerify) {
      try {
        svStarted(await api("/api/v1/saves/verify", { method: "POST", body: JSON.stringify({ path: b.dataset.svVerify }) }));
      } catch (err) { toast(err.message, "error"); }
      return;
    }
    if (b.dataset.svDelete) {
      const key = b.dataset.svDelete, name = b.dataset.name;
      const [uid, id] = key.split("/");
      const drive = sv.drive;     /* the drive the question names: a different one (or none) at the click is not what was agreed to */
      /* Asks first (06.11.2026). Then the state before is backed up to the chosen drive (the first suitable one by
         default); with no drive at all the console allows no_backup, and the question says so. */
      const yes = await askDelete(drive
        ? { title: "Spielstände löschen?", lead: "Das wird gelöscht:", items: [{ name, info: "Spielstände" }], notes: [`Sie werden vorher auf ${drive} gesichert.`], warn: "" }
        : { title: "Spielstände löschen?", items: [{ name, info: "Spielstände" }],
            notes: [`Kein Laufwerk für eine Sicherung da: Die Spielstände von „${name}“ werden ohne Sicherung gelöscht.`] });
      if (!yes) return;
      if ((sv.drive || "") !== (drive || "")) { toast("Das Laufwerk für die Sicherung hat sich geändert. Bitte noch einmal löschen.", "error"); return; }
      b.disabled = true;
      try {
        svStarted(await api("/api/v1/saves/delete", { method: "POST",
          body: JSON.stringify(drive ? { uid, id, mount: drive } : { uid, id, no_backup: true }) }));
      } catch (err) { toast(err.message, "error"); } finally { b.disabled = false; }
      return;
    }
    if (b.dataset.svExport) {
      const [uid, id] = b.dataset.svExport.split("/");
      b.disabled = true;
      try {
        svStarted(await api("/api/v1/saves/export", { method: "POST", body: JSON.stringify({ user: uid, title: id }) }));
      } catch (err) { toast(err.message, "error"); } finally { b.disabled = false; }
      return;
    }
    if (b.dataset.svExdel) {
      const name = b.dataset.svExdel;
      const yes = await askDelete({ title: "ZIP-Datei löschen?", lead: "Das wird gelöscht:", items: [{ name, mono: true, info: "ZIP-Datei" }],
                                    notes: ["Der Spielstand an der Konsole bleibt unverändert."], warn: "" });
      if (!yes) return;
      try {
        await api("/api/v1/saves/export/delete", { method: "POST", body: JSON.stringify({ name }) });
        await loadSaves();
      } catch (err) { toast(err.message, "error"); }
      return;
    }
    if (b.dataset.svRestore) {
      const path = b.dataset.svRestore, uid = b.dataset.uid, id = b.dataset.id, name = b.dataset.name;
      /* one click; the state now is kept as its own backup first (on the console's side) */
      b.disabled = true;
      try {
        svStarted(await api("/api/v1/saves/restore", { method: "POST",
          body: JSON.stringify({ path, user: uid, title: id, confirm: true }) }));
        toast(`„${name}“ wird zurückgespielt; der jetzige Stand wird vorher gesichert.`);
      } catch (err) { toast(err.message, "error"); } finally { b.disabled = false; }
    }
  });

  /* ── Dumps (22.10.2026) ──────────────────────────────────────────────
   * Die Dumps, die auf den Laufwerken liegen (dump_lib.c, /api/v1/dumps): nur Anzeige. Die Suche läuft auf der Konsole
   * im Hintergrund; die Seite fragt, solange sie läuft und man sie sieht. */
  const dp = { data: null, error: "", timer: 0 };
  const DP_STATE = { done: ["ok", "fertig"], running: ["warn", "läuft noch"], failed: ["warn", "fehlgeschlagen"], aborted: ["warn", "abgebrochen"], "": ["", "ohne Info-Datei"] };

  const dpRender = () => {
    const d = dp.data;
    if (!d) { txt("#dp-sub", dp.error || "wird gelesen …"); return; }
    const n = (d.dumps || []).length;
    const when = d.ever && d.scanned_at ? new Date(d.scanned_at * 1000).toLocaleString(LOCALE) : "";
    txt("#dp-sub", d.scanning ? "die Suche läuft …" : !d.ever ? "noch nicht gesucht"
      : `${n} ${n === 1 ? "Dump" : "Dumps"} · gesucht ${when}${d.truncated ? " · Liste gekürzt" : ""}`);
    $("#dp-scan").disabled = !!d.scanning;
    const rows = (d.dumps || []).map((x) => {
      const st = DP_STATE[x.state] || ["", x.state];
      const size = x.measured != null ? bytes(x.measured) : x.bytes > 0 ? bytes(x.bytes) : "";
      const tags = [];
      if (x.kind === "dlc") tags.push("DLC");
      if (x.kind === "patch") tags.push("Patch");
      if (x.decrypt) tags.push("entschlüsselt");
      if (x.fself) tags.push("FSELF");
      if (x.backport) tags.push("Backport");
      const where = `${x.mount}${x.dir ? "/" + x.dir : ""}`;
      const fields = `data-mount="${esc(x.mount)}" data-dir="${esc(x.dir)}" data-folder="${esc(x.folder)}"`;
      // "running" is also a try a crash left behind: deletable while no dump job and no dump queue runs (as the fullscreen app; the app
      // refuses with 409 meanwhile anyway)
      const dpBusy = !!(dm.data && ((dm.data.job && dm.data.job.active) || (dm.data.queue && dm.data.queue.active)));
      const img = `<div class="p4m-btns">${x.state === "running" && dpBusy ? "" : `<button type="button" class="btn ghost" data-dpdel="1" ${fields}>Löschen</button>`}</div>`;
      return `<div class="p4m-row">
        <div class="p4m-main"><div class="p4m-name" data-no-i18n title="${esc(x.title || x.folder)}">${esc(x.title || x.folder)}</div>
          <div class="p4m-meta">${esc(x.folder)} · ${esc(where)}${size ? " · " + esc(size) : ""}${tags.length ? " · " + esc(tags.join(" · ")) : ""}</div></div>
        <span class="p4m-state ${st[0]}">${esc(st[1])}</span>${img}</div>`;
    });
    setHtml($("#dp-list"), rows.length ? rows.join("")
      : `<p class="muted">${d.ever ? "Aus diesem Reiter ist noch kein Dump entstanden." : "Die Suche hat noch nicht stattgefunden."}</p>`);
  };

  const loadDumps = async () => {
    try { dp.data = await api("/api/v1/dumps"); dp.error = ""; } catch (e) { dp.error = e.message; }
    dpRender();
  };
  const dpSync = () => {
    clearTimeout(dp.timer);
    const run = state.page === "games" && pt.tab === "disc" && !document.hidden && dp.data && dp.data.scanning;
    dp.timer = run ? setTimeout(async () => { await loadDumps(); dpSync(); }, 2000) : 0;
  };
  const dpScan = async () => {
    try { dp.data = await api("/api/v1/dumps/scan", { method: "POST", body: JSON.stringify({ measure: $("#dp-measure").checked }) }); dp.error = ""; }
    catch (e) { toast(e.message, "error"); }
    dpRender();
    dpSync();
  };
  const dpOpen = async () => {
    await loadDumps();
    const old = dp.data && dp.data.ever && dp.data.now - dp.data.scanned_at > 60;
    if (dp.data && !dp.data.scanning && (!dp.data.ever || old)) await dpScan();
    dpSync();
  };
  $("#dp-scan").addEventListener("click", dpScan);

  $("#dp-list").addEventListener("click", async (e) => {
    const del = e.target.closest("button[data-dpdel]");
    if (!del) return;
    const row = del.closest(".p4m-row");
    const nm = row && row.querySelector(".p4m-name");
    const dumpWhere = `${del.dataset.mount}${del.dataset.dir ? "/" + del.dataset.dir : ""}`;
    if (!(await askDelete({ title: "Dump löschen?", items: [{ name: del.dataset.folder, mono: true, info: nm && nm.textContent.trim() !== del.dataset.folder ? nm.textContent.trim() : "" }],
                            notes: [`Ordner: ${dumpWhere}`] }))) return;
    del.disabled = true;
    try {
      const r = await api("/api/v1/dumps/delete", { method: "POST", body: JSON.stringify({ mount: del.dataset.mount, dir: del.dataset.dir, folder: del.dataset.folder }) });
      if (r.message) toast(r.message);
    } catch (err) { toast(err.message, "error"); }
    await loadDumps();
    dpSync();
    if (typeof loadGames === "function") loadGames();
  });

  /* ── Spiel dumpen (23.10.2026) ───────────────────────────────────────
   * Ein laufendes PS5- oder PS4-Spiel samt Metadaten und eingehängten DLC auf ein Laufwerk (dump_job.c, /api/v1/dump). Die Konsole
   * kopiert und führt Buch; die Seite fragt, solange ein Dump läuft und man sie sieht. Pfade nennt der Browser nie: Das Ziel
   * ist eines der Laufwerke aus der Liste der Konsole, der Ordner darunter wird dort geprüft. */
  const dm = { data: null, sel: "", err: "", timer: 0, hidden: "", was: false, subdirTyped: false, subdirErr: "" };

  /* Die Disc-Spiele (library.c, Marke „disc“): von Disc installierte PS5- und PS4-Spiele, an jedem „Starten“ oder – läuft es – „Dumpen“. */
  /* "Dumpen starten" (vorher „Starten“, 16.11.2026): startet das Spiel und dumpt es gleich. Nur wenn nichts dagegen spricht; sonst startet der Knopf nur das Spiel. */
  const dgAuto = (g) => {
    const dd = dm.data || {}, dq = dd.queue || {};
    /* kein anderes Spiel läuft, auch keines hinter dem Browser der Konsole (gmLiveId): Vorher zählte nur ein Spiel im Vordergrund, die
       Konsole lehnte den Dump dann ab, und das Spiel startete ohne ihn (Prüfung 04.12.2026) */
    return !!g && g.dump !== "done" && !gm.running && !gmLiveId() && !!(dd.settings && dd.settings.target) && !dq.active
      && !(dq.items || []).some((it) => it.state === "pending" || it.state === "waiting_disc" || it.state === "launching" || it.state === "settling" || it.state === "dumping")
      && !(dd.job && (dd.job.state === "running" || dd.job.state === "verifying"));
  };
  const dgRunning = (x) => !!x.dump_mounted || (dm.sel === x.title_id && !!(dm.data && dm.data.title && dm.data.title.mounted));
  const dgRender = () => {
    const el = $("#dg-list");
    if (!el) return;
    const rows = (gm.list || []).filter((x) => (x.platform === "PS5" || x.platform === "PS4") && x.disc);
    txt("#dg-sub", !gm.loaded ? "wird gelesen …" : rows.length ? `${rows.length} ${rows.length === 1 ? "Spiel" : "Spiele"} von Disc` : "keine Disc-Spiele gefunden");
    const j = dm.data && dm.data.job;
    const busy = !!(j && j.active);
    /* Solange ein Dump läuft oder gleich beginnt, steht oben, was zu tun ist: nichts (Wunsch des Users, 16.11.2026). */
    const wq = dqData();
    const cur = wq.active && (wq.items || []).find((it) => ["pending", "waiting_disc", "launching", "settling"].includes(it.state));   /* nur bei laufender Warteschlange: ein Titel, der nur in der Liste steht, startet nichts */
    const wait = $("#dg-wait");
    if (wait) {
      const txtWait = busy || (wq.active && (wq.items || []).some((it) => it.state === "dumping"))
        ? "Der Dump wird erstellt. Bitte warten, bis er fertig ist, und so lange nichts tun."
        : cur ? "Das Dumpen startet gleich, sobald das Spiel geladen ist. Bitte warten, bis der Dump erstellt wurde, und so lange nichts tun." : "";
      wait.hidden = !txtWait;
      if (txtWait && wait.dataset.k !== txtWait) { wait.dataset.k = txtWait; wait.innerHTML = `<span>${esc(txtWait)}</span>`; }
    }
    const dgBlocked = busy || !!wq.active;
    setHtml(el, rows.length ? rows.map((x) => {
      const id = esc(x.title_id);
      const run = dgRunning(x);
      const size = x.size_bytes > 0 ? ` · ${esc(bytes(x.size_bytes))}` : "";
      const note = !run && x.disc === "out" ? `<div class="p4m-meta">${esc("Die Disc liegt nicht im Laufwerk. Zum Starten und Dumpen muss sie drin liegen.")}</div>` : "";
      const q = dqData();
      const queued = (q.items || []).some((it) => it.id === x.title_id);
      const act = (run
        ? `<button type="button" class="btn primary" data-dg="dump" data-id="${id}"${busy || q.active ? ` disabled title="${esc("Es läuft schon ein Dump.")}"` : ""}>Dumpen</button>`
        : `<button type="button" class="btn primary" data-dg="launch" data-id="${id}"${dgBlocked ? ` disabled title="${esc("Es läuft schon ein Dump.")}"` : x.can_launch ? "" : ` disabled title="${esc("Für dieses Spiel gibt es keinen Startlink.")}"`}>${dgAuto(x) ? "Dumpen starten" : "Starten"}</button>`)
        + `<button type="button" class="btn ghost" data-dg="queue" data-id="${id}"${queued || q.active ? ` disabled title="${esc(queued ? "Dieses Spiel steht schon in der Warteschlange." : "Die Warteschlange läuft, die Liste lässt sich jetzt nicht ändern.")}"` : ""}>${queued ? "In der Warteschlange" : "In die Warteschlange"}</button>`;
      return `<div class="p4m-row">
        ${x.cover ? `<img class="p4m-icon" src="${esc(x.cover)}" alt="" loading="lazy" decoding="async">` : `<div class="p4m-icon"></div>`}
        <div class="p4m-main"><div class="p4m-name" data-no-i18n title="${esc(x.name)}">${esc(x.name)}</div>
          <div class="p4m-meta">${id} · ${esc(x.platform)}${size}</div><div class="gm-tags">${gmMarks(x).join("")}</div>${note}</div>
        <span class="p4m-state ${run ? "ok" : ""}">${run ? "läuft" : "läuft nicht"}</span>
        <div class="p4m-btns">${act}</div></div>`;
    }).join("") : `<p class="muted">${gm.loaded ? "Auf der Konsole ist kein Spiel von Disc installiert. Eine Disc muss erst installiert sein; die Konsole kopiert sie beim Einlegen." : "wird gelesen …"}</p>`);
  };
  gm.discRender = dgRender;                     /* renderGames ruft es: bei neuer Bibliothek und wenn das laufende Spiel wechselt */
  /* Das laufende Spiel hat gewechselt (renderStatus). Ob ein Disc-Spiel läuft („läuft“, Knopf „Dumpen“), sagt die Bibliothek (dump_mounted)
     und der Stand des Dumpens (title.mounted); beide wurden dafür nicht neu geholt, die Zeile blieb bis zu einer Minute oder bis zum nächsten
     Öffnen des Reiters stehen. Ein paar Sekunden gewartet, weil das System den Bereich des Spiels erst nach dem Ende wegräumt. */
  let dgLiveTimer = 0, svLiveTimer = 0;
  gm.liveChanged = () => {
    clearTimeout(dgLiveTimer);
    dgLiveTimer = setTimeout(async () => {
      if (state.page !== "games") return;
      await loadGames(true);
      if (pt.tab === "disc") { await dmLoad(); dmSync(); }
      if (pt.tab === "saves") loadSaves();
    }, 4000);
    /* Spielstände: Die automatische Sicherung beginnt 20 s nach dem Spielende. Ohne erneutes Laden stand weiter
       „Läuft gerade: …“, die Sicherung lief unsichtbar, und „Sichern“ bekam „belegt“ (Prüfrunde 08.12.2026). */
    clearTimeout(svLiveTimer);
    svLiveTimer = setTimeout(() => {
      if (state.page === "games" && pt.tab === "saves" && !document.hidden && !svActive()) loadSaves();
    }, 25000);
  };
  /* Start und Dump in einem Zug (src/dump_queue.c, „queue_launch“); sagt die Konsole nein (zum Beispiel: kein Disc-Spiel, Platz fehlt), startet das Spiel wie sonst. */
  const dgLaunchDump = async (id, btn) => {
    btn.disabled = true;
    try {
      const r = await api("/api/v1/dump", { method: "POST", body: JSON.stringify({ action: "queue_launch", id }) });
      toast(r.message || `„${dmName(id)}“ wird gestartet und gedumpt.`);
      await dmLoad(); dmSync();
    } catch (e) {
      toast(e.message, "error");
      btn.disabled = false;
      gmLaunch(id, btn);                        /* wenigstens das Spiel starten */
      dmOpen();
    }
  };
  $("#dg-list").addEventListener("click", (e) => {
    const b = e.target.closest("button[data-dg]");
    if (!b || b.disabled) return;
    const id = b.dataset.id;
    if (b.dataset.dg === "queue") { dmPost({ action: "queue_add", id, disc: true }); return; }
    const g = (gm.list || []).find((x) => x.title_id === id);
    dm.sel = id;
    dm.hidden = dm.data && dm.data.job && dm.data.job.state ? dmJobKey(dm.data.job) : dm.hidden;
    if (b.dataset.dg === "launch") {
      /* „Starten“ startet das Spiel und dumpt es gleich (Wunsch des Users, 16.11.2026): Das Spiel liegt dann vor der App, und man
         müsste die App erst wieder öffnen, um „Dumpen“ zu drücken. Das tut die Warteschlange für einen Titel (Start, Ladezeit, Dump).
         Nur wenn nichts dagegen spricht: kein anderes Spiel läuft, es gibt noch keinen Dump, ein Ziel ist gewählt, die Warteschlange ist frei. */
      if (dgAuto(g)) { dgLaunchDump(id, b); return; }
      gmLaunch(id, b); dmOpen(); return;
    }
    /* ein fertiger Dump liegt schon da: die Karte „Dump“ fragt vor dem Ersetzen */
    if (g && g.dump === "done") {
      dmOpen();
      const c = $("#dm-card");
      if (c) c.scrollIntoView({ behavior: "smooth", block: "start" });
      return;
    }
    dmPost({ action: "start", id });
  });

  const dmName = (id) => { const g = (gm.list || []).find((x) => x.title_id === id); return g ? g.name : id; };
  const dmJobKey = (j) => `${j.title_id}|${j.kind}|${j.state}|${j.started || ""}`;

  /* Ersetzen und Abbrechen wirken beim ersten Klick (nichts muss doppelt bestätigt werden); key bleibt in der
     Signatur, damit die Aufrufer gleich bleiben. */
  const dmBtn = (act, label, cls, key, dis, why) =>
    `<button type="button" class="btn ${cls}" data-dm="${esc(act)}"${dis ? ` disabled title="${esc(why || "")}"` : ""}>${esc(label)}</button>`;

  const DM_RUN_PS5 = "So startest du den Dump: ShadowMountPlus findet einen Ordner nur, wenn er direkt in einem seiner Suchordner liegt (zum Beispiel „homebrew“ auf dem Laufwerk) und darin „sce_sys/param.json“ hat. Im Standardordner „homebrew/ps5-app-dumper/dumps“ sucht es nicht. Trage dafür oben bei „Ordner auf dem Ziel“ „homebrew“ ein.";
  const DM_RUN_PS4 = "Dieser PS4-Dump ist eine Sicherung. ShadowMountPlus startet nur PS5-Spiele (es liest „sce_sys/param.json“). Kraken Mount spielt ihn, wenn er in einem Ordner Kraken-Games liegt: auf jedem Laufwerk (Speicher der Konsole, USB oder M.2).";
  const dmJobHtml = (j) => {
    const act = !!j.active;
    const withVer = !!j.verify;
    const work = j.done_bytes + (withVer ? j.checked_bytes : 0);
    const pc = j.total_bytes > 0 ? Math.min(100, work * 100 / (j.total_bytes * (withVer ? 2 : 1))) : 0;
    const head = act ? `${j.name} · ${j.stage || ""}`
      : j.state === "done" ? `${j.name} · Dump fertig`
      : j.state === "cancelled" ? `${j.name} · abgebrochen` : `${j.name} · gescheitert`;
    let stat = `${bytes(j.done_bytes)} von ${bytes(j.total_bytes)}`;
    if (act && j.rate > 0) stat += ` · ${bytes(j.rate)}/s`;
    if (act && j.eta_s > 0) stat += ` · ${cpEta(j.eta_s)}`;
    const files = `${cpFiles(j.files_done)} von ${num(j.files_total)}${j.dlc_total ? ` · DLC ${j.dlc_done} von ${j.dlc_total}` : ""}${j.dec_total ? ` · Entschlüsselt: ${num(j.dec_done)} von ${num(j.dec_total)} Dateien` : ""}${j.dec_failed ? ` · ${num(j.dec_failed)} nicht entschlüsselt` : ""}${j.bp_total ? ` · Backport: ${num(j.bp_done)} von ${num(j.bp_total)} Dateien` : ""}`;
    let out = `<b>${esc(head)}</b>`;
    if (act || j.state === "done") out += `<div class="upd-bar"><i style="width:${(j.state === "done" ? 100 : pc).toFixed(1)}%"></i></div>`;
    out += `<small>${esc(stat)} · ${esc(files)}${withVer && act ? esc(` · zurückgelesen ${bytes(j.checked_bytes)}`) : ""}</small>`;
    if (act && j.current) out += `<div class="p4m-meta" data-no-i18n>${esc(j.current)}</div>`;
    out += `<div class="p4m-meta">${esc(`${j.kind === "dlc" ? "nur DLC" : "Spiel"} · ${j.drive || ""} · `)}<code>${esc(j.dest || "")}/${esc(j.folder || "")}</code></div>`;
    if (j.state === "cancelled") out += `<p class="cp-why">${esc("Was bis dahin geschrieben wurde, bleibt unfertig im Ziel. Der nächste Dump dieses Spiels entfernt es zuerst.")}</p>`;
    if (j.error) out += `<p class="cp-why">${esc(j.error)}</p>`;
    if (j.note) out += `<p class="muted">${esc(j.note)}</p>`;
    if (j.state === "done" && j.kind !== "dlc") out += `<p class="muted">${esc(/^CUSA/.test(j.folder || "") ? DM_RUN_PS4 : DM_RUN_PS5)}</p>`;
    if (j.log) out += `<p class="muted">${esc("Protokoll:")} <code>${esc(j.log)}</code></p>`;
    out += `<div class="cp-actions">${act ? dmBtn("cancel", "Stoppen", "ghost", "cancel") : dmBtn("close", "Schließen", "ghost", "")}</div>`;
    return out;
  };

  const dmTitleHtml = (d) => {
    const t = d.title;
    const j = d.job || {};
    if (!dm.sel || !t) return `<p class="muted">${esc("Noch kein Spiel gewählt. Oben bei „Disc-Spiele dumpen“ auf „Starten“ drücken, und wenn das Spiel läuft, auf „Dumpen“.")}</p>`;
    const busy = !!j.active;
    const noTarget = !d.settings.target || !(d.targets || []).some((x) => x.mount === d.settings.target);
    let out = `<div class="p4m-row"><div class="p4m-main"><div class="p4m-name" data-no-i18n>${esc(dmName(dm.sel))}</div>
      <div class="p4m-meta">${esc(dm.sel)} · ${t.mounted ? esc("läuft, der Dump kann beginnen") : esc("läuft nicht")}${t.dlc.length ? ` · ${esc(`${t.dlc.length} DLC eingehängt`)}` : ""}</div></div></div>`;
    const why = busy ? "Es läuft schon ein Dump." : "Bitte unten ein Ziel wählen.";
    if (!t.mounted) {
      out += `<p class="muted">${esc("Das Spiel muss laufen. Auf „Starten“ drücken und warten, bis es geladen ist; diese Seite merkt es nach einigen Sekunden.")}</p>`;
      out += `<div class="cp-actions">${dmBtn("launch", "Starten", "primary", "", false)}${dmBtn("reload", "Erneut prüfen", "ghost", "", false)}</div>`;
      return out;
    }
    if (noTarget) out += `<p class="cp-why">${esc("Bitte unten bei den Einstellungen ein Ziel wählen.")}</p>`;
    if (t.exists === "unfinished") out += `<p class="muted">${esc("Am Ziel liegt ein unfertiger Dump dieses Spiels; er wird zuerst entfernt.")}</p>`;
    const dis = busy || noTarget;
    if (t.exists === "done") {
      out += `<p class="cp-why">${esc("Am Ziel liegt schon ein fertiger Dump dieses Spiels. „Vorhandenen Dump ersetzen und starten“ überschreibt ihn.")}</p>`;
      out += `<div class="cp-actions">${dmBtn("start_over", "Vorhandenen Dump ersetzen und starten", "primary", "over", dis, why)}`;
    } else {
      out += `<div class="cp-actions">${dmBtn("start", "Dump starten", "primary", "", dis, why)}`;
    }
    if (t.dlc.length) out += dmBtn("dlc", `Nur DLC (${t.dlc.length})`, "ghost", "", dis, why);
    out += "</div>";
    return out;
  };

  const dmRender = () => {
    const d = dm.data;
    if (!d) { txt("#dm-sub", dm.err || "wird gelesen …"); return; }
    const j = d.job || {};
    const last = { done: "zuletzt: fertig", failed: "zuletzt: gescheitert", cancelled: "zuletzt: abgebrochen" }[j.state] || "bereit";
    txt("#dm-sub", j.active ? `läuft: ${j.name}` : last);
    const showJob = !!j.state && j.state !== "idle" && dm.hidden !== dmJobKey(j);
    $("#dm-job").hidden = !showJob;
    if (showJob) setHtml($("#dm-job"), dmJobHtml(j));
    setHtml($("#dm-title"), dmTitleHtml(d));
    const sel = $("#dm-target");
    if (document.activeElement !== sel) {
      sel.innerHTML = `<option value="">— Ziel wählen —</option>` + (d.targets || []).map((x) =>
        `<option value="${esc(x.mount)}">${esc(`${x.label || x.mount} · ${bytes(x.free_bytes)} frei${x.console ? " (10 GB bleiben frei)" : ""}${x.fs ? " · " + cpFs(x.fs) : ""}`)}</option>`).join("");
      sel.value = (d.targets || []).some((x) => x.mount === d.settings.target) ? d.settings.target : "";
    }
    /* A refused folder name stays in the field with the reason beneath it (16.11.2026: it was put back to the old folder after a moment, and the dump went there) */
    if (document.activeElement !== $("#dm-subdir") && !dm.subdirErr && !dm.subdirTyped) $("#dm-subdir").value = d.settings.subdir;
    const sh = $("#dm-subdir-hint");
    if (sh) { sh.textContent = dm.subdirErr || "Bis zu 3 Ordner tief"; sh.classList.toggle("dm-bad", !!dm.subdirErr); }
    $("#dm-titles").checked = !!d.settings.folder_titles;
    $("#dm-dlc").checked = !!d.settings.dump_dlc;
    $("#dm-verify").checked = !!d.settings.verify;
    $("#dm-split").value = String(d.settings.ps4_split === undefined ? 3 : d.settings.ps4_split);
    const dec = $("#dm-decrypt"), fs = $("#dm-fself");
    dec.checked = !!d.settings.decrypt;
    fs.checked = !!d.settings.fself && dec.checked;
    fs.disabled = !dec.checked;
    const bp = $("#dm-bp");
    bp.checked = !!d.settings.backport && dec.checked;
    bp.disabled = !dec.checked;
    if (document.activeElement !== $("#dm-bp4")) $("#dm-bp4").value = String(d.settings.ps4_backport_level || 4);
    if (document.activeElement !== $("#dm-bp5")) $("#dm-bp5").value = String(d.settings.ps5_backport_level || 1);
    $("#dm-bp4").disabled = $("#dm-bp5").disabled = !bp.checked;
    /* „Für Fortgeschrittene“ ist zu; ein eingeschalteter Backport klappt es beim ersten Anzeigen auf, damit er nicht übersehen wird */
    if (!dm.advShown) { dm.advShown = true; if (bp.checked) $("#dm-adv").open = true; }
    if (d.settings.decrypt_supported === false) {
      txt("#dm-decrypt-hint", "Diese Firmware kann nicht entschlüsseln: Der Dump läuft ohne weiter.");
    }
    dgRender();
    dqRender();
  };

  const dmLoad = async () => {
    try {
      dm.data = await api("/api/v1/dump" + (dm.sel ? "?title=" + encodeURIComponent(dm.sel) : ""));
      dm.err = "";
    } catch (e) { dm.err = e.message; }
    /* Ein Dump ist gerade zu Ende gegangen: die Spieleliste kennt ihn dann als GEDUMPT. */
    const act = !!(dm.data && ((dm.data.job && dm.data.job.active) || (dm.data.queue && dm.data.queue.active)));
    if (dm.was && !act && typeof loadGames === "function") Promise.resolve(loadGames()).then(() => { loadDumps(); dgRender(); });
    dm.was = act;
    dmRender();
  };
  const dmSync = () => {
    clearTimeout(dm.timer);
    const j = dm.data && dm.data.job;
    const waiting = !!(dm.sel && dm.data && dm.data.title && !dm.data.title.mounted);
    const qa = !!(dm.data && dm.data.queue && dm.data.queue.active);
    const run = state.page === "games" && pt.tab === "disc" && !document.hidden && ((j && j.active) || qa || waiting);
    dm.timer = run ? setTimeout(async () => { await dmLoad(); dmSync(); }, (j && j.active) || qa ? 1000 : 4000) : 0;
  };
  const dmPost = async (body, quiet, fail) => {
    let ok = true;
    try {
      const r = await api("/api/v1/dump", { method: "POST", body: JSON.stringify(body) });
      if (r.message && !quiet) toast(r.message);
    } catch (e) { ok = false; if (fail) fail(e.message); toast(e.message, "error"); }
    await dmLoad();
    dmSync();
    return ok;
  };
  const dmOpen = async () => { await dmLoad(); dmSync(); };
  const dmOpenFor = (id) => {
    dm.sel = id;
    dm.hidden = dm.data && dm.data.job && dm.data.job.state ? dmJobKey(dm.data.job) : dm.hidden;
    ptSelectTab("disc");
    dmOpen();
    const c = $("#dm-card");
    if (c) c.scrollIntoView({ behavior: "smooth", block: "start" });
  };
  const dmSettingsRun = () => dmPost({ action: "settings", target: $("#dm-target").value, subdir: $("#dm-subdir").value.trim(),
    folder_titles: $("#dm-titles").checked, dump_dlc: $("#dm-dlc").checked, verify: $("#dm-verify").checked,
    ps4_split: Number($("#dm-split").value), decrypt: $("#dm-decrypt").checked,
    fself: $("#dm-decrypt").checked && $("#dm-fself").checked,
    backport: $("#dm-decrypt").checked && $("#dm-bp").checked,
    ps4_backport_level: Math.min(6, Math.max(1, Math.round(Number($("#dm-bp4").value)) || 4)),
    ps5_backport_level: Math.min(10, Math.max(1, Math.round(Number($("#dm-bp5").value)) || 1)) }, true,
    (m) => { if (/Ordner/.test(m)) dm.subdirErr = m; }).then((ok) => {
    if (ok) { dm.subdirErr = ""; dm.subdirTyped = false; dmRender(); }
    return ok;
  });
  /* The settings go one after the other, each with the values of the moment it is sent (16.11.2026): two at once (the change event of the field and the click on
     "Dump starten") wrote the same temporary file in the app, and a start after a change of the drive could reach the app before the change. Every start waits for them. */
  let dmSettingsChain = Promise.resolve(true);
  const dmSettings = () => {
    const p = dmSettingsChain.then(() => dmSettingsRun());
    dmSettingsChain = p.catch(() => true);
    return p;
  };
  /* A typed folder is saved before a dump starts from it: the change event of the field and the click on "Dump starten" came in the same moment, and the start
     could reach the app first, so that the dump went to the old folder. A refused name stops the start. */
  const dmFlushFolder = async () => { if (dm.subdirTyped || dm.subdirErr) return dmSettings(); await dmSettingsChain; return true; };
  $("#dm-subdir").addEventListener("input", () => { dm.subdirTyped = true; dm.subdirErr = ""; });
  ["#dm-target", "#dm-titles", "#dm-dlc", "#dm-verify", "#dm-split", "#dm-decrypt", "#dm-fself", "#dm-bp", "#dm-bp4", "#dm-bp5"].forEach((s) => $(s).addEventListener("change", dmSettings));
  $("#dm-subdir").addEventListener("change", dmSettings);
  $("#dm-card").addEventListener("click", (e) => {
    const b = e.target.closest("[data-dm]");
    if (!b || b.disabled) return;
    const act = b.dataset.dm;
    if (act === "start") dmFlushFolder().then((ok) => { if (ok) dmPost({ action: "start", id: dm.sel }); });
    else if (act === "start_over") dmFlushFolder().then((ok) => { if (ok) dmPost({ action: "start", id: dm.sel, overwrite: true }); });
    else if (act === "dlc") dmFlushFolder().then((ok) => { if (ok) dmPost({ action: "dlc_only", id: dm.sel }); });
    else if (act === "cancel") dmPost({ action: "cancel" });
    else if (act === "reload") dmLoad();
    else if (act === "launch") gmLaunch(dm.sel, b);
    else if (act === "close") {
      const j = dm.data && dm.data.job;
      if (j) dm.hidden = dmJobKey(j);
      dmRender();
    }
  });

  /* ── Dump-Warteschlange (25.10.2026) ─────────────────────────────────
   * Mehrere Spiele nacheinander dumpen (dump_queue.c): Liste, Einstellungen je Titel, Start, Stopp. Die Liste liegt auf der Konsole
   * und kommt mit GET /api/v1/dump (Feld „queue“); alles läuft über POST /api/v1/dump {action: queue_…}. */
  const dq = { open: "" };
  const DQ_ST = { pending: ["", "wartet"], waiting_disc: ["warn", "wartet auf die Disc"], launching: ["", "wird gestartet"],
    settling: ["", "lädt"], dumping: ["", "wird gedumpt"], done: ["ok", "fertig"], failed: ["warn", "gescheitert"], skipped: ["", "übersprungen"] };
  function dqData() { return (dm && dm.data && dm.data.queue) || { items: [], active: false }; }
  const dqBtn = (act, label, cls, key, id, dis, why) =>
    `<button type="button" class="btn ${cls}" data-dq="${esc(act)}"${id ? ` data-id="${esc(id)}"` : ""}${dis ? ` disabled title="${esc(why || "")}"` : ""}>${esc(label)}</button>`;

  const dqPanel = (it) => {
    const o = it.options || {};
    return `<div class="p4m-set" data-dq-panel="${esc(it.id)}">
      <label class="dm-row"><span><b>Programmdateien entschlüsseln</b><small>Nötig zum Spielen · noch nicht an der Konsole getestet</small></span><span class="switch"><input type="checkbox" data-dq-o="decrypt"${o.decrypt ? " checked" : ""}><i></i></span></label>
      <label class="dm-row"><span><b>Als FSELF signieren</b><small>Nötig zum Spielen · braucht „Entschlüsseln“</small></span><span class="switch"><input type="checkbox" data-dq-o="fself"${o.fself ? " checked" : ""}><i></i></span></label>
      <label class="dm-row warn"><span><b>SDK herunterpatchen (Backport)</b><small>Nur für ältere Firmware nötig · kann den Dump beschädigen · braucht „Entschlüsseln“</small></span><span class="switch"><input type="checkbox" data-dq-o="backport"${o.backport ? " checked" : ""}><i></i></span></label>
      <div class="dm-two"><label class="dm-field"><span>PS4-Ziel</span><select data-dq-o="ps4_backport_level"><option value="1"${(o.ps4_backport_level || 4) === 1 ? " selected" : ""}>SDK 5.05</option><option value="2"${(o.ps4_backport_level || 4) === 2 ? " selected" : ""}>SDK 6.00</option><option value="3"${(o.ps4_backport_level || 4) === 3 ? " selected" : ""}>SDK 7.00</option><option value="4"${(o.ps4_backport_level || 4) === 4 ? " selected" : ""}>SDK 9.00 (Standard)</option><option value="5"${(o.ps4_backport_level || 4) === 5 ? " selected" : ""}>SDK 10.00</option><option value="6"${(o.ps4_backport_level || 4) === 6 ? " selected" : ""}>SDK 11.00</option></select></label>
        <label class="dm-field"><span>PS5-Ziel</span><select data-dq-o="ps5_backport_level"><option value="1"${(o.ps5_backport_level || 1) === 1 ? " selected" : ""}>SDK 1.00 (Standard)</option><option value="2"${(o.ps5_backport_level || 1) === 2 ? " selected" : ""}>SDK 2.00</option><option value="3"${(o.ps5_backport_level || 1) === 3 ? " selected" : ""}>SDK 3.00</option><option value="4"${(o.ps5_backport_level || 1) === 4 ? " selected" : ""}>SDK 4.00</option><option value="5"${(o.ps5_backport_level || 1) === 5 ? " selected" : ""}>SDK 5.00</option><option value="6"${(o.ps5_backport_level || 1) === 6 ? " selected" : ""}>SDK 6.00</option><option value="7"${(o.ps5_backport_level || 1) === 7 ? " selected" : ""}>SDK 7.00</option><option value="8"${(o.ps5_backport_level || 1) === 8 ? " selected" : ""}>SDK 8.00</option><option value="9"${(o.ps5_backport_level || 1) === 9 ? " selected" : ""}>SDK 9.00</option><option value="10"${(o.ps5_backport_level || 1) === 10 ? " selected" : ""}>SDK 10.00</option></select></label></div>
      <label class="dm-field"><span>Nur bei PS4-Spielen: Spiel und Update</span><select data-dq-o="ps4_split"><option value="3"${o.ps4_split === 3 ? " selected" : ""}>Spiel und Update getrennt (Standard)</option><option value="1"${o.ps4_split === 1 ? " selected" : ""}>Nur Spiel</option><option value="2"${o.ps4_split === 2 ? " selected" : ""}>Nur Update</option><option value="0"${o.ps4_split === 0 ? " selected" : ""}>Spiel und Update in einem Ordner</option></select></label>
      <div class="cp-actions">${dqBtn("opt_save", "Für dieses Spiel speichern", "primary", "", it.id)}${it.custom ? dqBtn("opt_reset", "Wie die Einstellungen oben", "ghost", "", it.id) : ""}</div></div>`;
  };

  const dqRender = () => {
    const card = $("#dq-card");
    if (!card) return;
    const q = dqData();
    const items = q.items || [];
    const act = !!q.active;
    const cur = items[q.current];
    txt("#dq-sub", act ? `läuft: ${q.current + 1} von ${items.length}${cur ? " · " + cur.name : ""}` : !items.length ? "leer" : `${items.length} Titel bereit`);
    setHtml($("#dq-notice"), q.interrupted ? `<p class="cp-why">${esc("Die Warteschlange wurde unterbrochen, weil die App neu gestartet wurde. Die Liste ist weg; lege die Spiele noch einmal hinein.")}</p>` : "");
    setHtml($("#dq-list"), items.length ? items.map((it, i) => {
      const [cls, label] = DQ_ST[it.state] || ["", it.state];
      const tags = [
        `<span class="gm-tag fmt">DISC</span>`,
        it.disc && !it.disc_in ? `<span class="gm-tag bp" title="${esc("Die Disc liegt nicht im Laufwerk.")}">${esc("Disc raus")}</span>` : "",
        it.custom ? `<span class="gm-tag ampr" title="${esc("Dieses Spiel wird mit eigenen Einstellungen gedumpt.")}">EIGENE</span>` : "",
        it.dumped ? `<span class="gm-tag pg" title="${esc("Auf einem Laufwerk liegt ein fertiger Dump dieses Spiels.")}">GEDUMPT</span>` : ""
      ].join("");
      const wait = act && i === q.current && q.wait > 0 ? ` · noch ${q.wait} s` : "";
      return `<div class="p4m-row" data-dq-row="${esc(it.id)}">
        <div class="p4m-main"><div class="p4m-name" data-no-i18n>${i + 1}. ${esc(it.name)}</div>
          <div class="p4m-meta">${esc(it.id)}${esc(wait)}</div><div class="gm-tags">${tags}</div>
          ${it.message ? `<div class="p4m-meta${it.state === "failed" ? " cp-why" : ""}">${esc(it.message)}</div>` : ""}</div>
        <span class="p4m-state ${cls}">${esc(label)}</span>
        <div class="p4m-btns">${dqBtn("opts", "Einstellungen", "ghost", "", it.id, act, "Die Liste lässt sich jetzt nicht ändern.")}${dqBtn("remove", "Entfernen", "ghost", "", it.id, act, "Die Liste lässt sich jetzt nicht ändern.")}</div>
        ${dq.open === it.id && !act ? dqPanel(it) : ""}</div>`;
    }).join("") : `<p class="muted">${esc("Die Warteschlange ist leer. Oben bei „Disc-Spiele dumpen“ auf „In die Warteschlange“ drücken oder unten ein Spiel hinzufügen.")}</p>`);

    const add = $("#dq-add");
    if (add && !add.contains(document.activeElement)) {
      const have = new Set(items.map((x) => x.id));
      /* nur Spiele von Disc (wie „Disc-Spiele dumpen“): installierte PKG-Spiele gehören nicht hinein (29.10.2026) */
      const cand = (gm.list || []).filter((x) => (x.platform === "PS5" || x.platform === "PS4") && x.disc && !have.has(x.title_id));
      setHtml(add, `<div class="row-gap"><select id="dq-pick"${act ? " disabled" : ""}><option value="">— weiteres Spiel wählen —</option>${cand.map((x) => `<option value="${esc(x.title_id)}">${esc(`${x.name} (${x.title_id})`)}</option>`).join("")}</select>
        ${dqBtn("add", "Hinzufügen", "ghost", "", "", act || items.length >= (q.max || 64), "Die Liste lässt sich jetzt nicht ändern.")}</div>`);
    }
    const rep = $("#dq-replace"), del = $("#dq-delay");
    if (document.activeElement !== rep) rep.value = q.replace ? "1" : "0";
    if (document.activeElement !== del) del.value = String(q.delay || 30);
    rep.disabled = del.disabled = act;

    let acts = "";
    if (!act) {
      acts += dqBtn("start", q.replace ? "Warteschlange starten (ersetzt vorhandene Dumps)" : "Warteschlange starten", "primary", "qstart", "", !items.length, "Die Warteschlange ist leer.");
      acts += dqBtn("clear", "Liste leeren", "ghost", "", "", !items.length, "Die Liste ist leer.");
    } else {
      acts += dqBtn("stop", "Warteschlange stoppen", "ghost", "qstop", "");
      if (cur && ["waiting_disc", "launching", "settling"].includes(cur.state)) acts += dqBtn("skip", "Diesen Titel überspringen", "ghost", "", "");
      if (cur && cur.state === "dumping") acts += dqBtn("skip", "Diesen Dump stoppen", "ghost", "qskip", "");
    }
    setHtml($("#dq-actions"), acts + (!act && items.length ? `<p class="muted upd-hint">${esc("Beim Start wird ein laufendes Spiel beendet, sobald der erste Titel startet. Beim Stoppen eines laufenden Dumps bleiben die bisher geschriebenen Dateien unvollständig im Ziel.")}</p>` : ""));
  };

  const dqOptions = (panel) => {
    const v = (k) => panel.querySelector(`[data-dq-o="${k}"]`);
    return { decrypt: v("decrypt").checked, fself: v("fself").checked, backport: v("backport").checked,
      ps4_backport_level: Number(v("ps4_backport_level").value) || 4, ps5_backport_level: Number(v("ps5_backport_level").value) || 1,
      ps4_split: Number(v("ps4_split").value) };
  };
  $("#dq-card").addEventListener("click", (e) => {
    const b = e.target.closest("button[data-dq]");
    if (!b || b.disabled) return;
    const act = b.dataset.dq, id = b.dataset.id;
    const q = dqData();
    if (act === "add") { const p = $("#dq-pick"); if (p && p.value) dmPost({ action: "queue_add", id: p.value }); }
    else if (act === "remove") dmPost({ action: "queue_remove", id });
    else if (act === "clear") dmPost({ action: "queue_clear" });
    else if (act === "opts") {
      dq.open = dq.open === id ? "" : id;
      dqRender();
      if (dq.open === id) oPush(() => dq.open === id, () => { dq.open = ""; dqRender(); }, () => $(`button[data-dq="opts"][data-id="${CSS.escape(id)}"]`));
    }
    else if (act === "opt_save") { const pn = b.closest("[data-dq-panel]"); if (pn) { dq.open = ""; dmPost({ action: "queue_set", id, options: dqOptions(pn) }); } }
    else if (act === "opt_reset") { dq.open = ""; dmPost({ action: "queue_set", id, reset: true }); }
    else if (act === "start") dmFlushFolder().then((ok) => { if (ok) dmPost({ action: "queue_start", confirm_close: true }); });
    else if (act === "stop") dmPost({ action: "queue_stop" });
    else if (act === "skip") dmPost({ action: "queue_skip" });
  });
  const dqSettings = () => dmPost({ action: "queue_settings", replace: $("#dq-replace").value === "1",
    delay: Math.min(600, Math.max(5, Math.round(Number($("#dq-delay").value)) || 30)) }, true);
  $("#dq-replace").addEventListener("change", dqSettings);
  $("#dq-delay").addEventListener("change", dqSettings);

  /* ── Pakete (04.10.2026) ─────────────────────────────────────────────
   * Spiel-Pakete (.pkg) auf Sticks, Discs und im Konsolenspeicher (pkgscan.c, /api/v1/packages):
   * finden, anzeigen und große Pakete in Teile aufteilen (pkgsplit.c), die auf einen FAT32-Stick
   * oder auf Discs passen. Die Suche und das Aufteilen laufen auf der Konsole; die Seite fragt
   * den Auftrag im Sekundentakt ab, solange er läuft und man ihn sehen kann.
   *
   * Der Browser nennt der Konsole nie einen Pfad: Pakete haben eine Kennung aus der Liste der
   * letzten Suche, und nur danach wird gefragt (Bild, Aufteilen). */
  const pk = { data: null, error: "", loaded: false, q: "", kind: "", open: "", target: "", preset: "fat32", gb: "",
               timer: 0, polling: false, job: null, dismissed: "", scanning: false,
               ipanel: "", iplan: null, iplanErr: "", ijob: null, idismissed: "",
               igen: 0, iplanTok: 0, ipollFail: 0, ijobRetry: 0, ijobTimer: 0 };
  const PK_KIND = { base: "Spiel", update: "Update", dlc: "Zusatzinhalt" };
  /* Die SDK-Version einer PS5-Datei (0x05000033), wie sie gedruckt wird: die Hauptnummer ist hexadezimal-dezimal gepackt (0x11 = 11.xx). */
  const pkSdk = (v) => {
    const major = (Number(v) >>> 24) & 255;
    return major && (major >> 4) <= 9 && (major & 15) <= 9 ? `${(major >> 4) * 10 + (major & 15)}.xx` : "";
  };
  const PK_PRESET = {
    fat32: { mb: 4095, label: "FAT32-Stick", sub: "Teile bis 4095 MB (eine Datei darf dort nicht größer sein)" },
    bd25:  { mb: 23 * 1024, label: "Blu-ray, 25 GB", sub: "Teile von höchstens 23 GB" },
    bd50:  { mb: 46 * 1024, label: "Blu-ray, 50 GB", sub: "Teile von höchstens 46 GB" },
  };
  const PK_MIN_MB = 64;
  const PK_RESERVE = 64 * 1048576;
  const pkActive = () => !!(pk.job && pk.job.active);
  const pkiActive = () => !!(pk.ijob && pk.ijob.active);

  /* Die Warteschlange der Installationen (pkgqueue.c): Pakete der letzten Suche, die nacheinander installiert werden. Die Konsole
     fragt bei jedem Paket erst dann, ob es sich installieren lässt, wenn es dran ist; was sie ablehnt, steht mit dem Grund in seiner
     Zeile. Ein Fehler hält die Warteschlange an. */
  const pq = { data: null, busy: false };
  const pqCounts = () => (pq.data && pq.data.counts) || { total: 0, waiting: 0, running: 0, done: 0, failed: 0, skipped: 0, cancelled: 0 };
  const pqRunning = () => !!(pq.data && pq.data.running);
  const pqActive = () => !!(pq.data && (pq.data.running || pq.data.counts.running > 0));
  const pqState = (id) => { const it = pq.data && pq.data.items.find((x) => x.id === id); return it ? it.state : ""; };
  const pqRefresh = async () => {
    try {
      const d = await api("/api/v1/packages/queue");
      if (d && Array.isArray(d.items) && d.counts) { pq.data = d; return true; }
    } catch { /* die nächste Runde fragt wieder */ }
    return false;
  };

  /* Was die Konsole als Zustand nennt, auf Deutsch; ein Wort, das hier fehlt, bleibt, wie es ist. */
  const PK_SYS_WORD = { running: "läuft", playable: "spielbar", completed: "abgeschlossen", installing: "wird installiert", queued: "wartet",
                        paused: "pausiert", error: "Fehler", none: "noch nicht angemeldet" };
  const pkiSysWord = (w) => PK_SYS_WORD[w] || w;

  /* Fragt den Installationsauftrag und übernimmt die Antwort nur, wenn zwischen Frage und Antwort nichts gestartet oder
     abgebrochen wurde (pk.igen zählt das): eine Antwort, die vor dem Start abgeschickt wurde, zeigt sonst „ruht“, obwohl
     die Installation läuft, und mit ihr stünden die Knöpfe wieder da und die Abfrage im Sekundentakt still. */
  const pkiRefresh = async () => {
    const g = pk.igen;
    try {
      const ij = await api("/api/v1/packages/install/job");
      if (g !== pk.igen || !ij || typeof ij.state !== "string") return false;
      pk.ipollFail = 0;
      if (pk.ijob && pk.ijob.state === "lost" && ij.state === "idle") return true;     /* „unterbrochen“ bleibt stehen, bis man es ausblendet */
      pk.ijob = ij;
      return true;
    } catch { return false; }
  };
  /* Beim Laden der Seite scheitert die Frage nach dem Auftrag manchmal einmal (die Konsole ist beschäftigt); dann wird sie
     noch ein paarmal wiederholt, damit eine laufende Installation nicht unsichtbar bleibt. */
  const pkiRetry = async () => {
    pk.ijobTimer = 0;
    if (pk.ijobRetry >= 3) return;
    pk.ijobRetry++;
    if (await pkiRefresh()) { pkRender(); pkSync(); } else pk.ijobTimer = setTimeout(pkiRetry, 2500);
  };

  /* Teilgröße in MB nach der Auswahl; 0, wenn die eigene Eingabe keine Zahl ist. */
  const pkMb = () => {
    if (pk.preset !== "custom") return PK_PRESET[pk.preset].mb;
    const v = Number(String(pk.gb).replace(",", "."));
    return Number.isFinite(v) && v > 0 ? Math.round(v * 1024) : 0;
  };
  /* Wie viele Teile es würden und wie viel Platz sie brauchen (auf 4096 Byte Kopf je Teil genau; das Bild kommt dazu). */
  const pkPlan = (p, mb) => {
    const per = mb * 1048576 - 4096;
    const parts = per > 0 ? Math.max(1, Math.ceil(p.size / per)) : 0;
    return { parts, need: p.size + parts * 4096 + PK_RESERVE };
  };
  const pkInitials = (n) => (String(n).match(LETTER_RE) || ["?"]).slice(0, 2).join("").toUpperCase();

  const pkMatch = (p) => {
    if (pk.kind && p.kind !== pk.kind) return false;
    const q = pk.q.trim().toLowerCase();
    return !q || [p.name, p.title_id, p.file, p.content_id].some((s) => String(s || "").toLowerCase().includes(q));
  };

  /* Das Aufteilen: wohin, in welchen Stücken, und ob der Platz reicht. Wird bei jeder Auswahl an Ort und Stelle
     aufgefrischt, damit die Tastaturführung nicht verloren geht. */
  const pkPanelHtml = (p) => {
    const d = pk.data;
    if (!d.drives.some((x) => x.mount === pk.target)) {
      const other = d.drives.find((x) => x.mount !== p.drive && x.mount !== "/user") || d.drives.find((x) => x.mount !== p.drive) || d.drives[0];
      pk.target = other ? other.mount : "";
    }
    return `<div class="pk-split" data-pk-panel="${esc(p.id)}">
      <p class="cp-step">Wohin sollen die Teile?</p>
      <div class="cp-list">${d.drives.map((x) =>
        `<label class="cp-choice"><input type="radio" name="pk-target" value="${esc(x.mount)}"${x.mount === pk.target ? " checked" : ""}>
          <span class="cp-choice-text"><b>${esc(x.label)}</b><span class="muted">${esc(bytes(x.free_bytes))} frei<span data-pk-room="${esc(x.mount)}"></span></span></span></label>`).join("")}</div>
      <p class="cp-step">Wie groß darf ein Teil sein?</p>
      <div class="cp-list">${Object.keys(PK_PRESET).map((k) =>
        `<label class="cp-choice"><input type="radio" name="pk-preset" value="${k}"${k === pk.preset ? " checked" : ""}>
          <span class="cp-choice-text"><b>${esc(PK_PRESET[k].label)}</b><span class="muted">${esc(PK_PRESET[k].sub)}</span></span></label>`).join("")}
        <label class="cp-choice"><input type="radio" name="pk-preset" value="custom"${pk.preset === "custom" ? " checked" : ""}>
          <span class="cp-choice-text"><b>Eigene Größe</b><span class="muted"><input type="text" inputmode="decimal" class="pk-gb" id="pk-gb" value="${esc(pk.gb)}"
            placeholder="z. B. 8" aria-label="Größe eines Teils in GB"> GB</span></span></label></div>
      <p class="muted pk-note" id="pk-split-hint"></p>
      <div class="cp-actions"><button type="button" class="btn ghost" data-pk-close>Schließen</button>
        <button type="button" class="btn primary" data-pk-split="${esc(p.id)}" disabled>Aufteilen</button></div>
    </div>`;
  };

  const pkPanelUpdate = () => {
    const panel = $("#pk-list [data-pk-panel]");
    if (!panel || !pk.data) return;
    const p = pk.data.packages.find((x) => x.id === panel.dataset.pkPanel);
    if (!p) return;
    const mb = pkMb(), { parts, need } = pkPlan(p, mb);
    const drive = pk.data.drives.find((x) => x.mount === pk.target);
    $$("#pk-list [data-pk-room]").forEach((s) => {
      const x = pk.data.drives.find((y) => y.mount === s.dataset.pkRoom);
      s.textContent = parts >= 2 && x && x.free_bytes < need ? " · zu wenig Platz" : "";
    });
    let why = "", ok = false;
    if (!drive) why = "Es ist kein Ziel gewählt.";
    else if (!(mb >= PK_MIN_MB)) why = `Ein Teil muss mindestens ${PK_MIN_MB} MB groß sein.`;
    else if (parts < 2) why = "Das Paket ist nicht größer als ein Teil und muss nicht geteilt werden.";
    else if (parts > 256) why = "Das wären mehr als 256 Teile. Bitte größere Teile wählen.";
    else if (drive.free_bytes < need) why = `Auf dem Ziel ist nicht genug Platz: nötig sind etwa ${bytes(need)}, frei sind ${bytes(drive.free_bytes)}.`;
    else if (pkActive()) why = "Es läuft schon ein Vorgang mit einem Paket.";
    else if (pk.data.scanning) why = "Die Suche läuft noch.";
    else ok = true;
    $("#pk-split-hint").textContent = why || `Etwa ${parts} Teile, zusammen ${bytes(p.size)}. Auf dem Ziel müssen etwa ${bytes(need)} frei sein; `
      + `die Teile kommen in den Ordner pkg des Ziels, jeder wird nach dem Schreiben zurückgelesen und geprüft, und das Paket bleibt unverändert.`;
    panel.querySelector("[data-pk-split]").disabled = !ok;
  };

  /* Die Pakete eines Titels in der Reihenfolge der Installation: das Spiel, dann die Updates (die älteren zuerst), dann die Zusatzinhalte.
     Nur auf der Karte des ersten Pakets des Titels in der Liste, und nur bei zwei oder mehr vollständigen Paketen. */
  const pqVerKey = (v) => String(v || "").replace(/^v/i, "").split(".").map((x) => parseInt(x, 10) || 0);
  const pqVerCmp = (a, b) => {
    const x = pqVerKey(a), y = pqVerKey(b);
    for (let i = 0; i < Math.max(x.length, y.length); i++) { const d = (x[i] || 0) - (y[i] || 0); if (d) return d; }
    return 0;
  };
  const PQ_ORDER = { base: 0, update: 1, dlc: 2 };
  const pqTitleGroup = (p) => {
    if (!pk.data || !p.title_id || p.title_id === "UNKNOWN") return null;
    const all = pk.data.packages.filter((x) => x.title_id === p.title_id && (!x.parts || x.parts.complete) && x.kind in PQ_ORDER);
    if (all.length < 2 || all[0].id !== p.id) return null;
    if (all.every((x) => pqState(x.id) === "waiting" || pqState(x.id) === "running")) return null;        /* nichts mehr hinzuzufügen */
    all.sort((x, y) => (PQ_ORDER[x.kind] - PQ_ORDER[y.kind]) || (x.kind === "update" ? pqVerCmp(x.version, y.version) : String(x.name).localeCompare(String(y.name))));
    return all.map((x) => x.id);
  };

  const pkCardHtml = (p) => {
    const open = pk.open === p.id;
    const parts = p.parts;
    const plat = p.plat === 5 ? "PS5" : p.plat === 4 ? "PS4" : "";
    const canSplit = !parts && p.size >= PK_MIN_MB * 1048576 * 2 && !pkActive() && !pkiActive() && !pqRunning();
    const canInstall = (!parts || parts.complete) && !pkActive() && !pkiActive() && !pqRunning();
    const canQueue = !parts || parts.complete;
    const qs = pqState(p.id);
    const inQueue = qs === "waiting" || qs === "running";
    const group = pqTitleGroup(p);
    const iopen = pk.ipanel === p.id;
    return `<div class="pk-card" data-pk-id="${esc(p.id)}">
      <div class="pk-ico">${p.has_icon ? `<img src="/api/v1/packages/icon?id=${esc(p.id)}&m=${esc(String(p.mtime))}" alt="" loading="lazy">` : ""}<span>${esc(pkInitials(p.name))}</span></div>
      <div class="pk-main"><b title="${esc(p.name)}">${esc(p.name)}</b>
        <small>${esc(p.title_id)}${p.version ? " · " + esc(p.version) : ""}</small>
        <div class="pk-badges"><span class="badge">${esc(PK_KIND[p.kind] || "Paket")}</span>${plat ? `<span class="badge quiet">${plat}</span>` : ""}${p.sdk && pkSdk(p.sdk) ? `<span class="badge quiet" title="Gebaut mit dem SDK der Firmware-Reihe ${esc(pkSdk(p.sdk))}">SDK ${esc(pkSdk(p.sdk))}</span>` : ""}
          ${parts ? `<span class="badge ${parts.complete ? "quiet" : "warn"}">${parts.complete ? "geteilt, vollständig" : `Teile: ${esc(String(parts.found))} von ${esc(String(parts.total))}`}</span>` : ""}</div>
        ${parts && !parts.complete ? `<small>Es fehlt: ${parts.missing.map((n) => "Teil " + esc(String(n))).join(", ")}. Die fehlenden Teile liegen vielleicht auf einem anderen Laufwerk.</small>` : ""}
        <small class="pk-path" title="${esc(p.path)}">${esc(p.path)}</small></div>
      <div class="pk-side"><span class="pk-size">${esc(bytes(parts ? p.total : p.size))}</span>
        ${canInstall ? `<button type="button" class="btn primary" data-pk-install="${esc(p.id)}"${pkActive() || pkiActive() ? " disabled" : ""}
            aria-label="${esc(p.name)} installieren">Installieren</button>` : ""}
        ${canQueue ? (inQueue
          ? `<button type="button" class="btn ghost" disabled aria-label="${esc(p.name)} steht in der Warteschlange">In der Warteschlange</button>`
          : `<button type="button" class="btn ghost" data-pk-qadd="${esc(p.id)}" aria-label="${esc(p.name)} in die Warteschlange">In die Warteschlange</button>`) : ""}
        ${canSplit ? `<button type="button" class="btn ghost" data-pk-open="${esc(p.id)}" aria-expanded="${open ? "true" : "false"}"
            aria-label="${esc(p.name)} aufteilen">${open ? "Schließen" : "Aufteilen …"}</button>` : ""}</div>
      ${group ? `<div class="pk-qtitle"><button type="button" class="btn ghost" data-pk-qtitle="${esc(group.join(","))}">Alle ${esc(String(group.length))} Pakete dieses Titels in die Warteschlange</button></div>` : ""}
      ${open ? pkPanelHtml(p) : ""}
      ${iopen ? pkInstPanelHtml(p) : ""}
    </div>`;
  };

  /* Das Installieren beginnt mit dem ersten Klick (Wunsch vom 28.10.2026, nichts doppelt bestätigen): Die Konsole prüft beim
     Start alles selbst. Nur wenn sie ablehnt, öffnet sich darunter der Plan und zeigt, was im Weg ist. */
  const PK_INST_KIND = { base: "Spiel", update: "Update", dlc: "Zusatzinhalt" };
  const pkInstPanelHtml = (p) => {
    const q = pk.iplan && pk.iplan.id === p.id ? pk.iplan : null;
    let body;
    if (pk.iplanErr) {
      body = `<p class="cp-err">${esc(pk.iplanErr)}</p>`;
    } else if (!q) {
      body = `<p class="muted">Die Konsole prüft das Paket …</p>`;
    } else {
      const inst = q.installed && q.installed.state === 1
        ? `<li>Schon installiert: ${esc(q.installed.version || "Version unbekannt")}</li>` : "";
      body = `<ul class="pk-facts">
          <li><b>${esc(q.name)}</b> · ${esc(PK_INST_KIND[q.kind] || "Paket")}${q.version ? " · " + esc(q.version) : ""} · ${q.plat === 5 ? "PS5" : q.plat === 4 ? "PS4" : "unbekannte Plattform"}</li>
          <li>${esc(bytes(q.size))}${q.parts ? ` in ${esc(String(q.parts))} Teilen` : ""}${q.space && q.space.known ? ` · auf dem internen Speicher sind ${esc(bytes(q.space.free))} frei` : ""}</li>
          ${inst}</ul>
        ${q.warning ? `<p class="cp-warn">${esc(q.warning)}</p>` : ""}
        ${q.blocked ? `<p class="cp-err">${esc(q.blocked)}</p>` : ""}
        <p class="muted pk-note">Die Konsole installiert das Paket selbst, mit ihrer eigenen Installation. Die App stellt es ihr dafür bereit
          (nur auf der Konsole selbst, für diese eine Installation) und zeigt den Fortschritt. Das Paket wird nur gelesen; es wird nichts
          gelöscht oder überschrieben. Bricht man ab, stoppt die Installation; was die Konsole schon angelegt hat, kann liegen bleiben.
          Mit Netzwerkverbindung (LAN oder WLAN, Internet ist nicht nötig) läuft es so. Ohne Netzwerkverbindung liest die Konsole ein Paket
          aus einer einzigen Datei selbst vom Laufwerk; den Fortschritt zeigen dann nur ihre Benachrichtigungen, und abbrechen lässt es sich hier nicht.</p>`;
    }
    const ok = !!(q && q.can_install && !pkActive() && !pkiActive() && !(pk.data && pk.data.scanning));
    return `<div class="pk-split" data-pk-ipanel="${esc(p.id)}">
      <p class="cp-step">Installieren</p>
      ${body}
      <div class="cp-actions"><button type="button" class="btn ghost" data-pk-iclose>Schließen</button>
        <button type="button" class="btn primary" data-pk-install="${esc(p.id)}"${ok ? "" : " disabled"}>Jetzt installieren</button></div>
    </div>`;
  };

  const pkiOpen = async (id) => {
    pk.ipanel = id;
    pk.open = "";
    pk.iplan = null;
    pk.iplanErr = "";
    const tok = ++pk.iplanTok;                           /* nur die Antwort auf die letzte Frage zählt, auch bei A → B → A */
    pkRenderList();
    oPush(() => pk.ipanel === id, () => { pk.ipanel = ""; pkRenderList(); }, () => $(`[data-pk-open="${CSS.escape(id)}"]`));
    try {
      const q = await api(`/api/v1/packages/install/plan?id=${encodeURIComponent(id)}`);
      if (tok !== pk.iplanTok || pk.ipanel !== id) return;     /* der Nutzer hat inzwischen etwas anderes aufgemacht */
      pk.iplan = q;
    } catch (e) {
      if (tok !== pk.iplanTok || pk.ipanel !== id) return;
      pk.iplanErr = e.message || "Die Konsole konnte das Paket nicht prüfen.";
    }
    pkRenderList();
  };

  /* ── Ein Paket direkt vom PC (pkglive.c) ─────────────────────────────
     Die Seite schneidet die gewählte .pkg-Datei in Stücke zu einem Megabyte und schickt, was die Konsole gerade braucht,
     während sie das Paket installiert; nichts wird auf der Konsole gespeichert. Die Seite fragt die Konsole im Wartemodus
     (GET state mit since/wait: die Antwort kommt, sobald sich etwas ändert) und lebt von diesen Antworten und vom Ende
     ihrer eigenen Übertragungen, nicht von Zeitgebern: Ein Reiter im Hintergrund, dessen Zeitgeber der Browser bremst,
     überträgt so weiter. Die Seite muss offen bleiben; schließt man sie, bricht die Konsole die Installation nach
     etwa 40 Sekunden ab. */
  const LV_SEG = 1048576, LV_PAR = 3;
  const lv = { gen: 0, active: false, starting: false, id: "", file: null, st: null, plan: null, planErr: "", planBusy: false,
               inflight: new Set(), err: "", fails: 0, sent: 0, once: 0, seen: new Set(), t0: 0, installing: false, ended: "", last: "" };

  const lvReset = () => {
    lv.gen++;
    Object.assign(lv, { active: false, starting: false, id: "", file: null, st: null, plan: null, planErr: "", planBusy: false,
                        inflight: new Set(), err: "", fails: 0, sent: 0, once: 0, seen: new Set(), t0: 0, installing: false, ended: "", last: "" });
  };

  const lvJson = async (url, opts) => {
    const r = await fetch(url, Object.assign({ cache: "no-store" }, opts));
    let d = null;
    try { d = await r.json(); } catch { /* keine Antwort in JSON */ }
    if (!r.ok) {
      const e = new Error((d && d.message) || `HTTP ${r.status}`);
      e.status = r.status;
      throw e;
    }
    return d;
  };

  const lvPlanHtml = (q) => {
    const inst = q.installed && q.installed.state === 1 ? `<li>Schon installiert: ${esc(q.installed.version || "Version unbekannt")}</li>` : "";
    return `<ul class="pk-facts">
        <li><b>${esc(q.name)}</b> · ${esc(PK_INST_KIND[q.kind] || "Paket")}${q.version ? " · " + esc(q.version) : ""} · ${q.plat === 5 ? "PS5" : q.plat === 4 ? "PS4" : "unbekannte Plattform"}</li>
        <li>${esc(bytes(q.size))}${q.space && q.space.known ? ` · auf dem internen Speicher sind ${esc(bytes(q.space.free))} frei` : ""}</li>
        ${inst}</ul>
      ${q.warning ? `<p class="cp-warn">${esc(q.warning)}</p>` : ""}
      ${q.blocked ? `<p class="cp-err">${esc(q.blocked)}</p>` : ""}`;
  };

  const lvRender = () => {
    const host = $("#pk-live");
    if (!host) return;
    const busy = lv.active || pkiActive() || pkActive();
    const pick = $("#pk-live-file");
    if (pick) pick.disabled = busy;
    $("#pk-live-pick").classList.toggle("disabled", busy);
    $("#pk-live-drop").hidden = lv.active || !!lv.ended;
    const cancel = $("#pk-live-cancel");
    cancel.hidden = !(lv.active || lv.ended);
    cancel.textContent = lv.active ? "Abbrechen" : "Schließen";
    const st = lv.st || {};
    let html = "", sub = "Eine .pkg-Datei von diesem Rechner direkt installieren";
    if (lv.starting) {
      html = `<p class="muted">Die Übertragung wird vorbereitet …</p>`;
    } else if (lv.active) {
      const f = lv.file ? lv.file.name : st.name;
      sub = f || sub;
      const secs = lv.t0 ? Math.max(1, (Date.now() - lv.t0) / 1000) : 1;
      const rate = lv.sent / secs;
      /* lv.once zählt jedes Stück einmal: liest die Konsole Stücke erneut, stieg „Gesendet“ sonst über die Größe des Pakets (Prüfung
         04.12.2026). Das Tempo rechnet weiter mit allem, was wirklich über die Leitung ging (lv.sent). */
      const sentTxt = st.size ? `Gesendet: ${esc(bytes(Math.min(lv.once, st.size)))} von ${esc(bytes(st.size))}` : `Gesendet: ${esc(bytes(lv.once))}`;
      const rateTxt = rate > 0 && lv.installing ? ` · etwa ${esc(bytes(rate))}/s` : "";
      const prog = `<p class="muted cp-cur">${sentTxt}${rateTxt}</p>`;
      if (lv.err) {
        html = `<p class="cp-err">${esc(lv.err)}</p>`;
      } else if (st.state === "failed") {
        html = `<p class="cp-err">${esc(st.error || "Die Datei ließ sich nicht lesen.")}</p>`;
      } else if (st.state === "ready" && !lv.installing) {
        const q = lv.plan;
        const ok = !!(q && q.can_install && !pkiActive() && !pkActive());
        html = (lv.planErr ? `<p class="cp-err">${esc(lv.planErr)}</p>` : q ? lvPlanHtml(q) : `<p class="muted">Die Konsole prüft das Paket …</p>`)
          + `<p class="muted pk-note">Die Konsole installiert das Paket selbst. Diese Seite schickt ihr die Datei dafür in Stücken, während die Installation läuft;
            sie wird nicht auf der Konsole gespeichert. <b>Die Seite muss dabei offen bleiben</b>, bis die Installation fertig ist. Schließt man sie, bricht
            die Konsole nach etwa 40 Sekunden ab; was sie schon angelegt hat, kann liegen bleiben. Die Konsole muss mit einem Netzwerk verbunden sein
            (LAN oder WLAN, Internet ist nicht nötig).</p>
          <div class="cp-actions"><button type="button" class="btn primary" data-lv-install${ok ? "" : " disabled"}>Jetzt installieren</button></div>`;
      } else if (lv.installing) {
        html = `${prog}<p class="cp-warn">Diese Seite muss offen bleiben, bis die Installation fertig ist.</p>`;
      } else {
        html = `<p class="muted">Die Konsole liest den Anfang des Pakets …</p>${prog}`;
      }
    } else if (lv.ended) {
      html = `<p class="cp-warn">${esc(lv.ended)}</p>`;
    }
    const key = `${sub}|${html}`;
    if (key === lv.last) return;
    lv.last = key;
    txt("#pk-live-sub", sub);
    host.innerHTML = html;
  };

  const lvSend = async (n, gen) => {
    lv.inflight.add(n);
    try {
      const buf = await lv.file.slice(n * LV_SEG, Math.min(lv.file.size, (n + 1) * LV_SEG)).arrayBuffer();
      const d = await lvJson(`/api/v1/packages/live/segment?id=${encodeURIComponent(lv.id)}&n=${n}`, { method: "PUT", body: buf });
      if (gen === lv.gen) {
        lv.sent += buf.byteLength; lv.fails = 0; if (d && d.state) lv.st = d;
        if (!lv.seen.has(n)) { lv.seen.add(n); lv.once += buf.byteLength; }
        if (lv.err && lv.err.startsWith("Das Senden scheitert")) lv.err = "";        /* it works again */
      }
    } catch (e) {
      if (gen !== lv.gen) return;
      if (e.status === 410 || e.status === 404) lv.ended = e.message;               /* die Konsole hat die Übertragung beendet */
      else if (e.status !== 503 && ++lv.fails > 6) lv.err = e.name === "NotReadableError" ? "Die Datei lässt sich nicht mehr lesen." : `Das Senden scheitert: ${e.message}`;
    } finally {
      if (gen === lv.gen) lv.inflight.delete(n);
    }
  };

  const lvPlan = async (gen) => {
    lv.planBusy = true;
    try {
      const q = await lvJson(`/api/v1/packages/install/plan?id=${encodeURIComponent(lv.id)}`);
      if (gen === lv.gen) { lv.plan = q; lv.planErr = ""; }
    } catch (e) {
      if (gen === lv.gen) lv.planErr = e.message || "Die Konsole konnte das Paket nicht prüfen.";
    }
    if (gen === lv.gen) { lv.planBusy = false; lvRender(); }
  };

  const lvLoop = async (gen) => {
    let ver = -1, bad = 0;
    while (lv.active && lv.gen === gen) {
      let st;
      try {
        st = await lvJson(`/api/v1/packages/live/state?id=${encodeURIComponent(lv.id)}${ver >= 0 ? `&since=${ver}&wait=1000` : ""}`);
        bad = 0;
        if (lv.err === "Die Seite erreicht die App nicht mehr.") lv.err = "";        /* the connection is back: the message must go too */
      } catch (e) {
        if (e.status === 404) {
          st = { state: "ended", error: "Die Übertragung gibt es nicht mehr." };
        } else {
          if (++bad >= 5) lv.err = "Die Seite erreicht die App nicht mehr.";
          lvRender();
          await new Promise((r) => setTimeout(r, 1000));
          continue;
        }
      }
      if (lv.gen !== gen) return;
      lv.st = st;
      ver = typeof st.ver === "number" ? st.ver : -1;
      if (st.state === "ended" || lv.ended) {
        lv.active = false;
        lv.ended = lv.ended || st.error || "Die Übertragung ist beendet.";
        if (lv.installing) { lv.installing = false; pkiRefresh().then(() => { pkRender(); pkSync(); }); }
        lvRender();
        return;
      }
      for (const n of st.send || []) {
        if (lv.inflight.size >= LV_PAR) break;
        if (!lv.inflight.has(n)) lvSend(n, gen);
      }
      if (st.state === "ready" && !lv.plan && !lv.planBusy && !lv.installing) lvPlan(gen);
      lvRender();
    }
  };

  const lvStart = async (file) => {
    if (!file || lv.active) return;
    if (!/\.pkg$/i.test(file.name)) { toast("Das ist keine .pkg-Datei.", "error"); return; }
    if (pkActive() || pkiActive()) { toast("Es läuft schon ein Vorgang mit einem Paket.", "error"); return; }
    lvReset();
    lv.file = file;
    lv.active = true;
    lv.starting = true;
    const gen = lv.gen;
    lvRender();
    try {
      const st = await lvJson("/api/v1/packages/live/init", { method: "POST", headers: { "Content-Type": "application/json" },
                                                              body: JSON.stringify({ name: file.name, size: file.size }) });
      if (gen !== lv.gen) return;
      lv.id = st.id;
      lv.st = st;
      lv.starting = false;
      lv.t0 = Date.now();
      lvLoop(gen);
    } catch (e) {
      if (gen === lv.gen) lvReset();
      toast(e.message, "error");
    }
    lvRender();
  };

  const lvInstall = async () => {
    if (!lv.active || !lv.plan || !lv.plan.can_install) return;
    try {
      pk.igen++;
      pk.ijob = await api("/api/v1/packages/install", { method: "POST", body: JSON.stringify({ id: lv.id }) });
      pk.idismissed = "";
      lv.installing = true;
      lv.t0 = Date.now();
      lv.sent = 0;
      pkRender();
      pkSync();
      lvRender();
      $("#pk-inst-card").scrollIntoView({ behavior: "smooth", block: "start" });
    } catch (e) {
      toast(e.message, "error");
      lv.plan = null;                                      /* der Plan zeigt, was jetzt im Weg ist */
      lvRender();
    }
  };

  const lvCancel = async () => {
    if (lv.active && lv.installing && pkiActive()) {
      try { pk.ijob = await api("/api/v1/packages/install/cancel", { method: "POST" }); pkRender(); pkSync(); } catch (e) { toast(e.message, "error"); }
      return;
    }
    const id = lv.id;
    lvReset();
    if (id) { try { await lvJson("/api/v1/packages/live/cancel", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ id }) }); } catch { /* schon beendet */ } }
    lvRender();
  };

  const wireLive = () => {
    const pick = $("#pk-live-file"), drop = $("#pk-live-drop");
    if (!pick) return;
    pick.addEventListener("change", () => { const f = pick.files && pick.files[0]; pick.value = ""; lvStart(f); });
    ["dragenter", "dragover"].forEach((ev) => drop.addEventListener(ev, (e) => { e.preventDefault(); drop.classList.add("over"); }));
    ["dragleave", "drop"].forEach((ev) => drop.addEventListener(ev, (e) => { e.preventDefault(); drop.classList.remove("over"); }));
    drop.addEventListener("drop", (e) => { const f = e.dataTransfer && e.dataTransfer.files && e.dataTransfer.files[0]; lvStart(f); });
    $("#pk-live-cancel").addEventListener("click", lvCancel);
    $("#pk-live").addEventListener("click", (e) => { if (e.target.closest("[data-lv-install]")) lvInstall(); });
    window.addEventListener("beforeunload", (e) => { if (lv.active && lv.installing) { e.preventDefault(); e.returnValue = ""; } });
  };

  const pkiRenderJob = () => {
    const j = pk.ijob, card = $("#pk-inst-card");
    /* Eine Installation, die die Warteschlange gestartet hat, zeigt sich in deren Zeile, nicht noch einmal hier. */
    if (j && j.seq && pq.data && pq.data.job_seq === j.seq && pq.data.counts.total > 0) { card.hidden = true; return; }
    const recent = j && j.state !== "idle" && (j.active || j.state === "lost" || (j.finished_ago_s >= 0 && j.finished_ago_s < 900));
    const key = j ? `${j.name}|${j.state}|${j.finished_ago_s >= 0 || j.state === "lost" ? "end" : ""}` : "";
    if (!recent || (!j.active && pk.idismissed === key)) { card.hidden = true; return; }
    card.hidden = false;
    const cancel = $("#pk-inst-cancel");
    let body = "";
    txt("#pk-inst-sub", j.name ? `${j.name}${j.version ? " · " + j.version : ""}` : "");
    const note = j.note ? `<p class="cp-warn">${esc(j.note)}</p>` : "";
    const left = `<p class="muted">${j.started ? "Was die Konsole schon angelegt hat, kann liegen bleiben; die App löscht nichts." : "Auf der Konsole wurde nichts angelegt; die App löscht nichts."}</p>`;
    if (j.active) {
      txt("#pk-inst-title", j.cancelling ? "Installieren wird abgebrochen" : "Paket wird installiert");
      /* ohne Netzwerkverbindung: die Konsole liest selbst, ohne Zahlen und ohne Abbrechen (pkginstall.c, 30.11.2026) */
      cancel.hidden = !!j.direct && !j.can_cancel && !j.cancelling;
      const pc = Math.max(0, Math.min(100, Number.isFinite(j.percent) ? j.percent : 0));
      const sys = j.system_status ? ` · Konsole: ${esc(pkiSysWord(j.system_status))}` : "";
      const remain = j.remain_s > 0 && j.remain_s < 30 * 86400 && pc < 100 ? " · noch etwa " + esc(ptDur(j.remain_s)) : "";
      const stale = pk.ipollFail >= 3 ? `<p class="cp-warn">Die Seite erreicht die App gerade nicht. Die Anzeige kann veraltet sein; die Installation läuft auf der Konsole weiter.</p>` : "";
      body = j.direct && !(j.bytes_done > 0)
        ? `<p class="cp-num"><b>${esc(j.cancelling ? "Wird abgebrochen …" : j.phase)}</b></p>
        <p class="muted cp-cur">${esc("Den Fortschritt zeigen die Benachrichtigungen der PS5.")}${j.elapsed_s > 0 ? " · " + esc("seit " + ptDur(j.elapsed_s)) : ""}</p>${stale}${note}`
        : `<p class="cp-num"><b>${esc(j.cancelling ? "Wird abgebrochen …" : j.phase)}</b> · ${esc(String(Math.round(pc)))} %</p>
        <div class="cp-bar" role="progressbar" aria-label="Fortschritt" aria-valuemin="0" aria-valuemax="100" aria-valuenow="${pc}"><div style="width:${pc}%"></div></div>
        <p class="muted cp-cur">${esc(bytes(j.bytes_done))} von ${esc(bytes(j.bytes_total))}${sys}${j.attempt > 1 ? ` · Versuch ${esc(String(j.attempt))}` : ""}${j.elapsed_s > 0 ? " · seit " + esc(ptDur(j.elapsed_s)) : ""}${remain}</p>${stale}${note}`;
      cancel.textContent = j.cancelling ? "Wird abgebrochen …" : "Abbrechen";
      cancel.disabled = !!j.cancelling;
    } else {
      cancel.textContent = "Ausblenden";
      cancel.disabled = false;
      cancel.hidden = false;
      if (j.state === "done" && j.verified) {
        txt("#pk-inst-title", "Paket installiert");
        body = `<p class="cp-ok">Die Konsole hat „${esc(j.name)}“ installiert${j.elapsed_s > 0 ? " (" + esc(ptDur(j.elapsed_s)) + ")" : ""}.</p>${note}`;
      } else if (j.state === "done" && j.direct) {
        /* ohne Netzwerkverbindung, und die Konsole hat das Ende nicht selbst gemeldet: Der Hinweis des Auftrags sagt, was gilt */
        txt("#pk-inst-title", "Fertig, nicht bestätigt");
        body = `<p class="cp-warn">${j.elapsed_s > 0
          ? esc(`„${j.name}“: Die App konnte das Ende der Installation nicht bestätigen (${ptDur(j.elapsed_s)}).`)
          : esc(`„${j.name}“: Die App konnte das Ende der Installation nicht bestätigen.`)}</p>${note}`;
      } else if (j.state === "done" && j.blind) {
        /* Der Installationshelfer war nicht mehr zu haben: die App hat das ganze Paket geliefert, die Konsole aber nie nach dem Ergebnis fragen können. */
        txt("#pk-inst-title", "Paket geliefert, Ergebnis nicht bestätigt");
        body = `<p class="cp-warn">Die App hat „${esc(j.name)}“ vollständig an die Konsole geliefert${j.elapsed_s > 0 ? " (" + esc(ptDur(j.elapsed_s)) + ")" : ""}. Die Konsole ließ sich dabei nicht nach dem Fortschritt fragen, und ob die Installation fertig ist, ließ sich nicht bestätigen. Bitte an der Konsole nachsehen.</p>${note}`;
      } else if (j.state === "done") {
        /* Die Konsole sagt „fertig“, aber das Ergebnis steht (noch) nicht in ihrer Liste: das ist kein Erfolg, den die App bestätigen kann. */
        txt("#pk-inst-title", "Von der Konsole als fertig gemeldet");
        body = `<p class="cp-warn">Die Konsole meldet „${esc(j.name)}“ als fertig installiert${j.elapsed_s > 0 ? " (" + esc(ptDur(j.elapsed_s)) + ")" : ""}. Dass der Titel in ihrer Liste steht, ließ sich nicht bestätigen. Bitte an der Konsole nachsehen.</p>${note}`;
      } else if (j.state === "failed") {
        txt("#pk-inst-title", "Installieren fehlgeschlagen");
        body = `<p class="cp-err">${esc(j.error)}</p>${note}${left}`;
      } else if (j.state === "lost") {
        txt("#pk-inst-title", "Installieren unterbrochen");
        body = `<p class="cp-err">Die App weiß von dieser Installation nichts mehr (sie wurde vermutlich neu gestartet). Ob die Konsole sie zu Ende bringt, steht in ihrer Download-Liste.</p>${left}`;
      } else {
        txt("#pk-inst-title", "Installieren abgebrochen");
        body = note || `<p class="muted">Die Installation wurde gestoppt.</p>`;
      }
    }
    $("#pk-inst").innerHTML = body;
  };

  const pkRenderList = () => {
    const d = pk.data, host = $("#pk-list");
    const shown = d.packages.filter(pkMatch);
    if (!d.packages.length) {
      host.innerHTML = `<p class="pt-empty">${d.scanning ? "Die Suche läuft …" : "Auf den angesteckten Laufwerken liegt kein Paket. Gesucht wird im Hauptordner und im Ordner pkg jedes Laufwerks (im Konsolenspeicher nur in /data/pkg)."}</p>`;
      return;
    }
    if (!shown.length) { host.innerHTML = `<p class="pt-empty">Keine Treffer.</p>`; return; }
    host.innerHTML = d.drives.map((x) => {
      const mine = shown.filter((p) => p.drive === x.mount);
      if (!mine.length) return "";
      return `<h3 class="pk-drive"><span>${esc(x.label)}</span><span class="muted">${esc(String(mine.length))} ${mine.length === 1 ? "Paket" : "Pakete"} · ${esc(bytes(x.free_bytes))} frei</span></h3>
        ${mine.map(pkCardHtml).join("")}`;
    }).join("");
    /* Kein Bild im Paket oder nicht lesbar: das Bild verschwindet, die Initialen dahinter bleiben. */
    $$("#pk-list .pk-ico img").forEach((img) => img.addEventListener("error", () => img.classList.add("broken"), { once: true }));
    if (pk.open) pkPanelUpdate();
  };

  const pkRenderJob = () => {
    const j = pk.job, card = $("#pk-job-card");
    const recent = j && j.state !== "idle" && (j.active || (j.finished_ago_s >= 0 && j.finished_ago_s < 900));
    if (!recent || (!j.active && pk.dismissed === `${j.file}|${j.state}|${j.finished_ago_s >= 0 ? "end" : ""}`)) { card.hidden = true; return; }
    card.hidden = false;
    const cancel = $("#pk-cancel");
    let body = "";
    txt("#pk-job-sub", j.name || "");
    if (j.active) {
      txt("#pk-job-title", "Paket wird aufgeteilt");
      const pc = Math.max(0, Math.min(100, j.percent));
      body = `<p class="cp-num"><b>${esc(j.phase)}</b> · ${esc(String(Math.round(pc)))} %</p>
        <div class="cp-bar" role="progressbar" aria-label="Fortschritt" aria-valuemin="0" aria-valuemax="100" aria-valuenow="${pc}"><div style="width:${pc}%"></div></div>
        <p class="muted cp-cur">${j.part ? `Teil ${esc(String(j.part))} von ${esc(String(j.parts))} · ` : ""}${esc(bytes(j.bytes_done))} von ${esc(bytes(j.bytes_total))}${j.elapsed_s > 0 ? " · seit " + esc(ptDur(j.elapsed_s)) : ""}</p>`;
      cancel.textContent = "Abbrechen";
    } else {
      cancel.textContent = "Ausblenden";
      if (j.state === "done") {
        txt("#pk-job-title", "Paket aufgeteilt");
        body = `<p class="cp-ok">${esc(j.note)}</p>
          <p class="muted pk-sha">SHA-256 des Pakets: <code>${esc(j.sha256)}</code></p>`;
      } else if (j.state === "failed") {
        txt("#pk-job-title", "Aufteilen fehlgeschlagen");
        body = `<p class="cp-err">${esc(j.error)}</p><p class="muted">Auf dem Ziel wurde nichts angelegt.</p>`;
      } else {
        txt("#pk-job-title", "Aufteilen abgebrochen");
        body = `<p class="muted">Das Angefangene wurde entfernt.</p>`;
      }
    }
    $("#pk-job").innerHTML = body;
  };

  const pkRender = () => {
    lvRender();
    if (!pk.loaded) { txt("#pk-sub", "wird gelesen …"); return; }
    if (!pk.data) {
      txt("#pk-sub", "nicht verfügbar");
      $("#pk-list").innerHTML = `<p class="pt-empty">Die Pakete ließen sich nicht lesen: ${esc(pk.error)}</p>`;
      $("#pk-job-card").hidden = true;
      $("#pk-inst-card").hidden = true;
      return;
    }
    const d = pk.data, n = d.packages.length;
    txt("#pk-sub", d.scanning
      ? `Die Suche läuft … ${d.parsed} gelesen${d.current ? " · " + d.current : ""}`
      : n ? `${n} ${n === 1 ? "Paket" : "Pakete"}${d.scanned_at ? ", gesucht " + svWhen(d.scanned_at) : ""}` : "keine Pakete gefunden");
    $("#pk-scan").disabled = !!d.scanning;
    pkRenderList();
    pkRenderJob();
    pkiRenderJob();
    pqRender();
  };

  /* ── die Karte der Warteschlange ── */
  const PQ_LABEL = { waiting: ["wait", "wartet"], running: ["run", "läuft"], done: ["done", "fertig"], failed: ["fail", "Fehler"],
                     skipped: ["skip", "übersprungen"], cancelled: ["cancel", "abgebrochen"] };

  const pqProgressHtml = (d) => {
    const j = pk.ijob;
    if (!j || !j.active || j.seq !== d.job_seq) return `<div class="pq-prog"><p class="muted cp-cur">Wird vorbereitet …</p></div>`;
    /* ohne Netzwerkverbindung liest die Konsole das Paket selbst: Zahlen nur, wenn sie welche nennt (pkginstall.c, 30.11.2026) */
    if (j.direct && !(j.bytes_done > 0))
      return `<div class="pq-prog"><p class="cp-num"><b>${esc(d.cancelling ? "Wird abgebrochen …" : j.phase)}</b></p>
        <p class="muted cp-cur">${esc("Den Fortschritt zeigen die Benachrichtigungen der PS5.")}${j.elapsed_s > 0 ? " · " + esc("seit " + ptDur(j.elapsed_s)) : ""}</p>
        ${j.note ? `<p class="cp-warn">${esc(j.note)}</p>` : ""}</div>`;
    const pc = Math.max(0, Math.min(100, Number.isFinite(j.percent) ? j.percent : 0));
    const rate = j.elapsed_s > 3 ? j.bytes_sent / j.elapsed_s : 0;
    const remain = j.remain_s > 0 && j.remain_s < 30 * 86400 && pc < 100 ? " · noch etwa " + ptDur(j.remain_s) : "";
    const speed = rate > 0 ? ` · etwa ${bytes(rate)}/s` : "";
    const sys = j.system_status ? ` · Konsole: ${pkiSysWord(j.system_status)}` : "";
    return `<div class="pq-prog"><p class="cp-num"><b>${esc(d.cancelling ? "Wird abgebrochen …" : j.phase)}</b> · ${esc(String(Math.round(pc)))} %</p>
      <div class="cp-bar" role="progressbar" aria-label="Fortschritt" aria-valuemin="0" aria-valuemax="100" aria-valuenow="${pc}"><div style="width:${pc}%"></div></div>
      <p class="muted cp-cur">${esc(bytes(j.bytes_done))} von ${esc(bytes(j.bytes_total))}${esc(speed)}${esc(sys)}${esc(remain)}</p>
      ${j.note ? `<p class="cp-warn">${esc(j.note)}</p>` : ""}</div>`;
  };

  const pqRowHtml = (it, d) => {
    const lab = PQ_LABEL[it.state] || ["wait", it.state];
    const plat = it.plat === 5 ? "PS5" : it.plat === 4 ? "PS4" : "";
    const sub = [PK_KIND[it.kind] || "Paket", it.version, plat, bytes(it.size)].filter(Boolean).join(" · ");
    const verified = it.state === "done" && !it.verified;
    const label = verified ? "fertig, nicht bestätigt" : lab[1];
    let act = "";
    if (it.state === "waiting") act = `<button type="button" class="btn ghost" data-pq-remove="${esc(it.id)}">Entfernen</button>`;
    else if (it.state === "running") {
      /* ohne Netzwerkverbindung liest die Konsole das Paket selbst: nichts abzubrechen (wie die Karte der Einzelinstallation); ein „Abbrechen“
         hier beendete nur das Beobachten, und „Wiederholen“ startete dasselbe Paket ein zweites Mal (Prüfung 30.11.2026 abends) */
      const j = pk.ijob;
      const direct = !!(j && j.active && j.seq === d.job_seq && j.direct && !j.can_cancel);
      if (!direct) act = `<button type="button" class="btn ghost" data-pq-cancel${d.cancelling ? " disabled" : ""}>Abbrechen</button>`;
    }
    else if (it.state === "failed" || it.state === "cancelled")
      act = `<button type="button" class="btn ghost" data-pq-retry="${esc(it.id)}">Wiederholen</button><button type="button" class="btn ghost" data-pq-remove="${esc(it.id)}">Entfernen</button>`;
    else act = `<button type="button" class="btn ghost" data-pq-remove="${esc(it.id)}">Entfernen</button>`;
    const why = it.message && it.state !== "running" ? `<p class="pq-why${it.state === "failed" ? " bad" : ""}">${esc(it.message)}</p>` : "";
    return `<li class="pq-row${it.state === "running" ? " pq-run" : ""}" data-pq-id="${esc(it.id)}">
      <span class="pq-ico">${it.has_icon ? `<img src="/api/v1/packages/icon?id=${esc(it.id)}&m=${esc(String(it.mtime))}" alt="" loading="lazy">` : ""}<span>${esc(pkInitials(it.name))}</span></span>
      <div class="pq-main"><b title="${esc(it.name)}">${esc(it.name)}</b><small>${esc(sub)}</small></div>
      <span class="pq-state ${lab[0]}${verified ? " skip" : ""}">${esc(label)}</span><span class="pq-act">${act}</span>
      ${it.state === "running" ? pqProgressHtml(d) : ""}${why}</li>`;
  };

  const pqRender = () => {
    const card = $("#pk-queue-card"), d = pq.data;
    if (!d || !d.counts.total) {
      card.hidden = true;
      const l = $("#pk-queue-list");
      l.innerHTML = "";
      l.dataset.sig = "";
      return;
    }
    card.hidden = false;
    const c = d.counts;
    const finished = c.done + c.failed + c.skipped + c.cancelled;
    const bits = [];
    if (d.halted) bits.push("angehalten");
    bits.push(`${c.done} von ${c.total} erledigt`);
    if (c.running) bits.push("läuft");
    if (c.waiting) bits.push(`wartend: ${c.waiting}`);
    if (c.skipped) bits.push(`übersprungen: ${c.skipped}`);
    if (c.failed) bits.push(`Fehler: ${c.failed}`);
    if (c.cancelled) bits.push(`abgebrochen: ${c.cancelled}`);
    txt("#pk-queue-sub", bits.join(" · "));
    const go = $("#pk-queue-go");
    if (d.running) {
      go.hidden = false;
      go.disabled = !!d.pause_requested || !!d.cancelling;
      go.classList.remove("primary");
      go.textContent = d.pause_requested ? "Hält nach diesem Paket an" : "Nach diesem Paket anhalten";
      go.dataset.pqAct = "pause";
    } else if (c.waiting > 0) {
      go.hidden = false;
      go.disabled = false;
      go.classList.add("primary");
      go.textContent = d.halted || finished > 0 ? "Weiter" : "Starten";
      go.dataset.pqAct = "start";
    } else {
      go.hidden = true;
    }
    $("#pk-queue-clear").hidden = finished === 0;
    $("#pk-queue-clearall").hidden = d.running || c.total === 0;
    let note = "";
    if (d.halted && d.halt_kind === "failed")
      note = `<p class="pq-note bad">Die Warteschlange hat angehalten, weil ein Paket nicht installiert werden konnte. Mit „Weiter“ geht es beim nächsten Paket weiter; „Wiederholen“ versucht das fehlgeschlagene noch einmal.</p>`;
    else if (d.halted && d.halt_kind === "stopped")
      note = `<p class="pq-note warn">Die Warteschlange ist angehalten, weil ein Paket abgebrochen wurde. Mit „Weiter“ geht es beim nächsten Paket weiter.</p>`;
    else if (d.halted && d.halt_kind === "wait")
      note = `<p class="pq-note warn"><span>${esc(d.halt_reason)}</span> <span>Mit „Weiter“ versucht die Warteschlange es noch einmal.</span></p>`;
    else if (d.running && d.pause_requested)
      note = `<p class="pq-note">Die Warteschlange hält nach dem laufenden Paket an.</p>`;
    else if (!d.running && c.waiting === 0 && c.running === 0 && c.done > 0 && c.failed === 0)
      note = `<p class="pq-note ok">Alle Pakete sind abgearbeitet.</p>`;
    if ($("#pk-queue-note").innerHTML !== note) $("#pk-queue-note").innerHTML = note;
    const html = d.items.map((it) => pqRowHtml(it, d)).join("");
    const list = $("#pk-queue-list");
    if (list.dataset.sig !== html) {
      list.dataset.sig = html;
      list.innerHTML = html;
      $$("#pk-queue-list .pq-ico img").forEach((img) => img.addEventListener("error", () => img.classList.add("broken"), { once: true }));
    }
  };

  const pqPost = async (what, body) => {
    if (pq.busy) return null;
    pq.busy = true;
    try {
      const d = await api(`/api/v1/packages/queue/${what}`, { method: "POST", body: JSON.stringify(body || {}) });
      if (d && Array.isArray(d.items)) pq.data = d;
      return d;
    } catch (e) {
      toast(e.message, "error");
      await pqRefresh();
      return null;
    } finally {
      pq.busy = false;
      pkRender();
      await pkiRefresh();
      pkRender();
      pkSync();
    }
  };

  const pqAdd = async (ids) => {
    const d = await pqPost("add", { ids });
    if (!d) return;
    if (d.added) toast(`In die Warteschlange gelegt: ${d.added}`);
    if (d.ignored && !d.added) toast(`Schon in der Warteschlange: ${d.ignored}`);
    if (d.message) toast(d.message, "error");
  };

  const loadPackages = async (scan) => {
    try {
      const d = await api(scan ? "/api/v1/packages/scan" : "/api/v1/packages", scan ? { method: "POST" } : {});
      if (!d || !Array.isArray(d.packages) || !Array.isArray(d.drives)) throw new Error("unerwartete Antwort der Konsole");
      pk.data = d;
      pk.error = "";
      /* Noch nie gesucht: das tut die erste Ansicht von selbst. */
      if (!d.ever && !d.scanning && !scan) { loadPackages(true); return; }
      /* The list is in: a side question that fails (the console is busy searching) must not throw it away, or the polling
         that would fetch it again ends with it. */
      try {
        const j = await api("/api/v1/packages/job");
        if (j && typeof j.state === "string") pk.job = j;
      } catch { /* the next poll asks again */ }
      try { await pqRefresh(); } catch { /* same */ }
      /* eine Installation, die schon läuft, zeigt sich auch nach dem Neuladen; scheitert die Frage, wird sie bald wiederholt */
      if (await pkiRefresh()) pk.ijobRetry = 0;
      else if (!pk.ijobTimer) { pk.ijobRetry = 0; pk.ijobTimer = setTimeout(pkiRetry, 2500); }
    } catch (e) {
      pk.error = e.message || "nicht verfügbar";
      pk.data = null;
    }
    pk.loaded = true;
    pkRender();
    pkSync();
  };

  /* Läuft nur, solange man es sehen kann: Reiter vorn, Seite vorn, eine Suche oder ein Auftrag läuft. */
  const pkSync = () => {
    const run = state.page === "games" && pt.tab === "pkg" && !document.hidden && (pkActive() || pkiActive() || pqActive() || !!(pk.data && pk.data.scanning));
    if (run && !pk.timer) {
      pk.timer = setInterval(pkPoll, 1000);
    } else if (!run && pk.timer) {
      clearInterval(pk.timer);
      pk.timer = 0;
    }
  };

  const pkPoll = async () => {
    if (pk.polling) return;                     /* die Konsole antwortet langsam: nicht stapeln */
    pk.polling = true;
    try {
      const wasJob = pkActive(), wasScan = !!(pk.data && pk.data.scanning);
      if (wasJob) {
        const j = await api("/api/v1/packages/job");
        pk.job = j;
        pkRenderJob();
        if (!j.active) await loadPackages();    /* es gibt jetzt Teile mehr: die Liste neu */
      }
      if (pkiActive()) {
        const was = pk.ijob;
        if (await pkiRefresh()) {
          /* Eine Installation, die eben noch lief und jetzt „ruht“, ist nicht still zu Ende gegangen: die App wurde neu gestartet. */
          if (was.active && pk.ijob.state === "idle") pk.ijob = { state: "lost", active: false, name: was.name, version: was.version, started: was.started, finished_ago_s: 0 };
          pkiRenderJob();
          if (!pk.ijob.active) await loadPackages();    /* das Paket ist jetzt installiert (oder nicht): die Liste neu */
        } else if (pk.ijob === was) {
          pk.ipollFail++;                              /* die Antwort blieb aus: nach drei Runden sagt die Karte, dass sie veraltet sein kann */
          pkiRenderJob();
        }
      }
      if (pqActive()) {
        const was = pq.data;
        if (await pqRefresh()) {
          await pkiRefresh();                                   /* der Fortschritt des laufenden Pakets */
          pqRender();
          if (was.running && !pq.data.running) await loadPackages();        /* die Liste neu: was installiert wurde, steht jetzt dort */
        }
      }
      /* Während der Suche nur die Liste fragen und nur bei Änderung neu bauen; die ganze Runde (vier Fragen, alle Karten)
         erst, wenn die Suche fertig ist (Durchsicht 19.10.2026: jede Sekunde alles neu, der Controller verlor den Fokus). */
      if (wasScan) {
        try {
          const d = await api("/api/v1/packages");
          if (d && Array.isArray(d.packages) && Array.isArray(d.drives)) {
            if (!d.scanning) { pk.scanSig = ""; await loadPackages(); }
            else {
              pk.data = d;
              const sig = JSON.stringify(d.packages);
              if (sig !== pk.scanSig) { pk.scanSig = sig; pkRender(); }
              else txt("#pk-sub", `Die Suche läuft … ${d.parsed} gelesen${d.current ? " · " + d.current : ""}`);
            }
          }
        } catch { /* die nächste Runde fragt wieder */ }
      }
      pkSync();
    } catch { /* die nächste Runde versucht es wieder */ }
    pk.polling = false;
  };

  $("#pk-scan").addEventListener("click", () => loadPackages(true));
  $("#pk-search").addEventListener("input", (e) => { pk.q = e.target.value; if (pk.data) pkRenderList(); });
  $$("#gm-pane-pkg [data-pk-kind]").forEach((b) => b.addEventListener("click", () => {
    pk.kind = b.dataset.pkKind;
    $$("#gm-pane-pkg [data-pk-kind]").forEach((x) => x.classList.toggle("active", x === b));
    if (pk.data) pkRenderList();
  }));
  $("#pk-cancel").addEventListener("click", async () => {
    const j = pk.job;
    if (!j) return;
    if (!j.active) { pk.dismissed = `${j.file}|${j.state}|${j.finished_ago_s >= 0 ? "end" : ""}`; pkRenderJob(); return; }
    try {
      pk.job = await api("/api/v1/packages/cancel", { method: "POST" });
      pkRenderJob();
      pkSync();
      if (!pk.job.active) loadPackages();       /* schon zu Ende: die Knöpfe an den Karten kommen wieder, nichts fragt später danach */
    } catch (e) { toast(e.message, "error"); }
  });
  $("#pk-inst-cancel").addEventListener("click", async () => {
    const j = pk.ijob;
    if (!j) return;
    if (!j.active) { pk.idismissed = `${j.name}|${j.state}|${j.finished_ago_s >= 0 || j.state === "lost" ? "end" : ""}`; pkiRenderJob(); return; }
    if (j.cancelling) return;
    pk.igen++;                                   /* Antworten, die vor dem Abbrechen abgeschickt wurden, gelten nicht mehr */
    j.cancelling = true;                         /* die Karte sagt es sofort; die Konsole bestätigt es mit der Antwort */
    pkiRenderJob();
    try {
      pk.ijob = await api("/api/v1/packages/install/cancel", { method: "POST" });
      pkiRenderJob();
      pkSync();
      if (!pk.ijob.active) loadPackages();      /* schon zu Ende: die Knöpfe an den Karten kommen wieder, nichts fragt später danach */
    } catch (e) {
      j.cancelling = false;
      pkiRenderJob();
      toast(e.message, "error");
    }
  });
  wireLive();
  $("#pk-queue-card").addEventListener("click", async (e) => {
    const b = e.target.closest("button");
    if (!b || b.disabled) return;
    if (b.id === "pk-queue-go") { await pqPost(b.dataset.pqAct === "pause" ? "pause" : "start"); return; }
    if (b.id === "pk-queue-clear") { await pqPost("clear", { all: false }); return; }
    if (b.id === "pk-queue-clearall") { await pqPost("clear", { all: true }); return; }
    if (b.hasAttribute("data-pq-cancel")) { await pqPost("cancel"); return; }
    if (b.dataset.pqRemove) { await pqPost("remove", { id: b.dataset.pqRemove }); return; }
    if (b.dataset.pqRetry) { await pqPost("retry", { id: b.dataset.pqRetry }); }
  });
  $("#pk-list").addEventListener("click", async (e) => {
    const qadd = e.target.closest("[data-pk-qadd]");
    if (qadd && !qadd.disabled) { await pqAdd([qadd.dataset.pkQadd]); return; }
    const qtitle = e.target.closest("[data-pk-qtitle]");
    if (qtitle && !qtitle.disabled) { await pqAdd(qtitle.dataset.pkQtitle.split(",")); return; }
    if (e.target.closest("[data-pk-iclose]")) { pk.ipanel = ""; pkRenderList(); return; }
    const inst = e.target.closest("[data-pk-install]");
    if (inst && !inst.disabled) {
      inst.disabled = true;
      pk.igen++;                                          /* eine ältere Antwort auf die Frage nach dem Auftrag gilt von jetzt an nicht mehr */
      try {
        pk.ijob = await api("/api/v1/packages/install", { method: "POST", body: JSON.stringify({ id: inst.dataset.pkInstall }) });
        pk.idismissed = "";
        pk.ipanel = "";
        pkRender();
        pkSync();
        $("#pk-inst-card").scrollIntoView({ behavior: "smooth", block: "start" });
      } catch (err) {
        toast(err.message, "error");
        /* Blieb die Antwort aus (Zeitüberschreitung, kein Netz), kann der Start trotzdem angekommen sein: erst nachsehen. */
        if (!err.status && await pkiRefresh() && pkiActive()) { pk.ipanel = ""; pkRender(); pkSync(); return; }
        pkiOpen(inst.dataset.pkInstall);                /* der Plan zeigt, was jetzt im Weg ist */
      }
      return;
    }
    const open = e.target.closest("[data-pk-open]");
    if (open) {
      const id = open.dataset.pkOpen;
      pk.open = pk.open === id ? "" : id; pk.ipanel = ""; pkRenderList();
      if (pk.open === id) oPush(() => pk.open === id, () => { pk.open = ""; pk.ipanel = ""; pkRenderList(); }, () => $(`[data-pk-open="${CSS.escape(id)}"]`));
      return;
    }
    if (e.target.closest("[data-pk-close]")) { pk.open = ""; pkRenderList(); return; }
    const go = e.target.closest("[data-pk-split]");
    if (go && !go.disabled) {
      go.disabled = true;
      try {
        pk.job = await api("/api/v1/packages/split", { method: "POST",
          body: JSON.stringify({ id: go.dataset.pkSplit, target: pk.target, part_mb: pkMb() }) });
        pk.dismissed = "";
        pk.open = "";
        pkRender();
        pkSync();
        $("#pk-job-card").scrollIntoView({ behavior: "smooth", block: "start" });
      } catch (err) {
        toast(err.message, "error");
        pkPanelUpdate();
      }
    }
  });
  $("#pk-list").addEventListener("change", (e) => {
    if (e.target.name === "pk-target") pk.target = e.target.value;
    else if (e.target.name === "pk-preset") pk.preset = e.target.value;
    else return;
    pkPanelUpdate();
  });
  $("#pk-list").addEventListener("input", (e) => {
    if (e.target.id !== "pk-gb") return;
    pk.gb = e.target.value;
    pk.preset = "custom";
    const radio = $('#pk-list input[name=pk-preset][value=custom]');
    if (radio) radio.checked = true;
    pkPanelUpdate();
  });

  /* ── Bedienung ──────────────────────────────────────────────────── */

  /* Seriennummer: gekürzt (ab Werk) oder vollständig. Der Knopf speichert die Wahl in der Konfiguration der Konsole (serial_full): Browser und Vollbild-App zeigen dasselbe. */
  $("#sys-list").addEventListener("click", (e) => {
    const b = e.target.closest("[data-sn-toggle]");
    if (!b) return;
    b.disabled = true;
    saveConfig({ serial_full: b.dataset.snToggle === "full" ? 1 : 0 })
      .then(() => loadSystem())
      .catch((err) => { b.disabled = false; toast(err.message, "error"); });
  });

  $$(".tab").forEach((b) => b.addEventListener("click", () => {
    if (!b.dataset.page) return;                       /* Handbuch und FAQ sind Links, keine Seiten */
    /* eine andere Seite beginnt oben (Durchsicht 15.10.2026: mit L1/R1 landete man mitten auf der nächsten Seite) */
    if (state.page !== b.dataset.page) { try { window.scrollTo(0, 0); } catch { /* alte Browser */ } }
    if (state.cfg && state.page !== b.dataset.page) loadConfig(true).catch(() => {});   /* Einstellungen, die woanders geändert wurden */
    state.page = b.dataset.page;
    try { sessionStorage.setItem("ps5page", state.page); } catch { /* ohne Speicher: kein Merken */ }
    $$(".tab").forEach((x) => {
      x.classList.toggle("active", x === b);
      if (x.getAttribute("role") === "tab") x.setAttribute("aria-selected", x === b ? "true" : "false");   /* nicht an Handbuch/FAQ-Links */
    });
    txt("#page-title", b.textContent.trim());
    $$(".page").forEach((p) =>
      p.classList.toggle("active", p.id === `page-${state.page}`));
    if (state.page === "games") gmSharpen();           /* eine Liste, die im Verborgenen neu gezeichnet wurde, bekommt hier ihre Vorschaubilder */
    if (state.page === "credits") crProbe();
    if (state.page === "files") fmOpen();
    if (state.page === "log" && kl.tab === "app") loadLog();
    if (state.page === "log" && kl.tab === "klog") klFilesLoad();
    syncKlog();
    klRecSync();
    if (state.page === "system") {
      loadSystem(); loadHealth();
      if (state.status) renderCores(state.status);
    }
    if (state.page === "cooling") { loadRules(); renderCharts(); loadHistory(); fcLoad(); }
    if (state.page === "payloads") loadPayloadsPage();
    if (state.page === "emulators") loadEmulatorsPage();
    if (state.page === "profile") loadProfile();
    if (state.page === "games") {
      loadGames(); cpPoll(); mvPoll(); cvPoll(); discProbeTab();
      if (!dup.loaded) loadDup();                 /* doppelte Abbilder: einmal je Sitzung, danach mit „Neu suchen“ */
      if (pt.tab === "time") loadPlaytime();
      if (pt.tab === "saves") loadSaves();
      if (pt.tab === "pkg") loadPackages();
      if (pt.tab === "fpkg") loadFp();
      if (pt.tab === "disc") { loadDisc(); dpOpen(); dmOpen(); }   /* their polls stop off the tab and do not restart by themselves */
      if (pt.tab === "bk") loadBackups();         /* these two have no poll: coming back must show what happened meanwhile */
      if (pt.tab === "hist") loadHistory2();
    }
    syncPlaytime();
    svSync();
    pkSync();
    fpSync();
    discSync();
    syncLogTail();
  }));

  /* L1 und R1 des Controllers schalten zwischen den Seiten um (14.10.2026): L1 zurück, R1 weiter. Der Browser der Konsole meldet
   * sie als Tastendrücke F5 (L1) und F6 (R1), L2 und R2 als F7 und F8, nicht über die Gamepad-Schnittstelle (gemessen an der Konsole). */
  const stepPage = (d) => {
    /* hinter einem offenen Fenster wird nicht umgeblättert (Durchsicht 19.10.2026: der Fokus blieb sonst auf einer
       ausgeblendeten Seite) */
    if (openOverlay()) return;
    const tabs = $$(".tab[data-page]");
    const i = tabs.findIndex((x) => x.classList.contains("active"));
    if (tabs.length && i >= 0) {
      const t = tabs[(i + d + tabs.length) % tabs.length];
      t.click();
      try { t.focus({ preventScroll: true }); } catch { t.focus(); }
    }
  };

  /* ── Fenster (Kopieren, Löschen, Dateimanager …) mit dem Controller (Durchsicht 19.10.2026) ──
     Öffnet sich ein Fenster, kommt der Fokus hinein (auf den ersten Knopf seines Inhalts, sonst auf „×“); schließt es,
     geht er zurück zu dem, was ihn vorher hatte. Escape (am PS5-Browser die Kreis-Taste) schließt es über sein „×“.
     Solange es offen ist, bleibt der Fokus darin: Mit dem Steuerkreuz landete man sonst hinter dem Fenster und löste
     unsichtbare Knöpfe aus. */
  const OV_BOX = ".cp-dialog, .gm-overlay-box";
  const openOverlay = () => {
    const all = $$(".gm-overlay").filter((o) => !o.hidden && o.isConnected && o.querySelector(OV_BOX));
    return all.length ? all[all.length - 1] : null;
  };
  const FOCUSABLE = "button:not([disabled]), [href], input:not([disabled]), select:not([disabled]), textarea:not([disabled]), [tabindex]:not([tabindex='-1'])";
  const ovFocusFirst = (o) => {
    const box = o.querySelector(OV_BOX) || o;
    const items = Array.from(box.querySelectorAll(FOCUSABLE)).filter((x) => x.offsetParent !== null);
    const first = items.find((x) => !x.classList.contains("cp-x")) || items[0];
    if (!first) return;
    first.__autoX = first.classList.contains("cp-x");   /* nur „×“, weil der Inhalt noch lädt: kommt er, geht der Fokus hinein */
    try { first.focus({ preventScroll: true }); } catch { first.focus(); }
  };
  /* Auch ein Fenster, das beim Schließen aus der Seite genommen wird (Kopieren, Konvertieren, Verschieben), gibt den Fokus an den
     zurück, der es geöffnet hat: gemerkt in ovOpen, denn $$(".gm-overlay") findet es danach nicht mehr (Prüfung 30.11.2026). */
  const ovOpen = new Set();
  /* Was zuletzt außerhalb eines Fensters den Fokus hatte: Fragen wie askDelete fokussieren ihren Knopf schon, bevor der Beobachter
     unten läuft – dann wäre der eigene „Abbrechen“-Knopf der Öffner, und nach dem Schließen landete der Fokus auf der Seite (Prüfung
     30.11.2026 abends). */
  const ovFocusHist = [];      /* die zuletzt fokussierten Elemente, das neueste zuletzt (auch in einem Fenster, das ein zweites öffnet) */
  document.addEventListener("focusin", (ev) => {
    const t = ev.target;
    if (!t || !t.tagName) return;
    const i = ovFocusHist.indexOf(t);
    if (i >= 0) ovFocusHist.splice(i, 1);
    ovFocusHist.push(t);
    if (ovFocusHist.length > 12) ovFocusHist.shift();
  }, true);
  const ovOpenerFor = (o) => {
    for (let i = ovFocusHist.length - 1; i >= 0; i--) {
      const el = ovFocusHist[i];
      if (el.isConnected && !o.contains(el)) return el;
    }
    return null;
  };
  const ovWatch = new MutationObserver(() => {
    new Set([...$$(".gm-overlay"), ...ovOpen]).forEach((o) => {
      if (!o.querySelector(OV_BOX)) return;
      const open = !o.hidden && o.isConnected;
      if (open && !o.__open) {
        o.__open = true;
        ovOpen.add(o);
        const act = document.activeElement;
        o.__opener = act && o.contains(act) ? ovOpenerFor(o) : act;
        setTimeout(() => { if (!o.hidden && !o.contains(document.activeElement)) ovFocusFirst(o); }, 0);
      } else if (!open && o.__open) {
        o.__open = false;
        ovOpen.delete(o);
        const back = o.__opener;
        o.__opener = null;
        if (back && back.isConnected && back.offsetParent !== null) { try { back.focus({ preventScroll: true }); } catch { back.focus(); } }
      }
    });
  });
  /* Schreibt ein Fenster seinen Inhalt neu (Kopieren, Konvertieren, Verschieben bei jeder Wahl), ging der Fokus mit dem alten
     Knoten verloren: Er lag auf der Seite, und Tab begann wieder oben. Gemerkt wird, was ihn zuletzt hatte (seine Kennung oder
     seine data-Merkmale), und danach bekommt das gleiche Element ihn wieder, sonst das erste (Prüfung 30.11.2026). */
  const focusKey = (el) => {
    if (!el || !el.tagName || !window.CSS || !CSS.escape) return "";
    if (el.id) return `#${CSS.escape(el.id)}`;
    const attrs = [...el.attributes].filter((a) => a.name.startsWith("data-") || a.name === "name" ||
      (a.name === "value" && (el.type === "radio" || el.type === "checkbox")));
    return attrs.length ? el.tagName.toLowerCase() + attrs.map((a) => `[${a.name}="${CSS.escape(a.value)}"]`).join("") : "";
  };
  document.addEventListener("focusin", (e) => {
    const o = e.target && e.target.closest ? e.target.closest(".gm-overlay") : null;
    if (o) o.__lastKey = focusKey(e.target);
  });
  const ovKeepFocus = new MutationObserver(() => {
    const o = openOverlay();
    if (!o) return;
    const a = document.activeElement;
    if (a && a !== document.body && o.contains(a)) {
      if (a.__autoX && a.classList.contains("cp-x")) {
        const box = o.querySelector(OV_BOX) || o;
        if ([...box.querySelectorAll(FOCUSABLE)].some((x) => !x.classList.contains("cp-x") && x.offsetParent !== null)) { a.__autoX = false; ovFocusFirst(o); }
      }
      return;
    }
    if (a && a !== document.body) return;               /* der Fokus ist mit Absicht woanders */
    let t = null;
    if (o.__lastKey) { try { t = o.querySelector(o.__lastKey); } catch { t = null; } }
    if (t && t.offsetParent !== null && !t.disabled) { try { t.focus({ preventScroll: true }); } catch { t.focus(); } }
    else ovFocusFirst(o);
  });
  ovWatch.observe(document.body, { childList: true, subtree: false, attributes: true, attributeFilter: ["hidden"], attributeOldValue: false });
  /* die Fenster hängen direkt an body; ihr hidden-Attribut wird an ihnen selbst gesetzt */
  const ovAttach = () => $$(".gm-overlay").forEach((o) => {
    if (o.__watched) return;
    o.__watched = true;
    ovWatch.observe(o, { attributes: true, attributeFilter: ["hidden"] });
    ovKeepFocus.observe(o, { childList: true, subtree: true });
  });
  new MutationObserver(ovAttach).observe(document.body, { childList: true });
  ovAttach();
  document.addEventListener("keydown", (e) => {
    if (e.key !== "Escape") return;
    const o = openOverlay();
    if (!o) return;
    const x = o.querySelector(".cp-x") || o.querySelector("[data-ov-close]");
    if (x) { e.preventDefault(); x.click(); }
  });

  /* ── Die O-Taste am Browser der Konsole (08.12.2026, Wunsch des Users) ──
     Der Browser meldet die O-Taste als Escape. Bisher schloss er sich selbst, sobald die Seite nichts damit anfing. Jetzt geht sie
     Schritt für Schritt zurück: zuerst schließt sie, was geöffnet wurde (Fenster, Infokasten, Menü, Aufklapper, die Suche im
     Dateimanager), dann geht sie im Dateimanager wie „Hoch“ bis zum Anfang des Orts, und erst danach erscheint die Meldung „Browser
     schließen?“. Ein kurzer Druck schließt die Meldung wieder; nur ein langer Druck (O_LONG_MS) schließt den Browser: Die App
     holt dazu den Startbildschirm nach vorn (POST /api/v1/browser/close, nur vom Browser der Konsole selbst).
     Nur am Browser der Konsole; am Handy und PC bleibt Escape, wie es war. Zum Ausprobieren am PC: localStorage „ps5ccOTaste“ = "1"
     (dann schließt ein langer Druck nichts, die Seite meldet es nur).
     Gemessen an der Konsole (08.12.2026, Messseite des USB-Formatierers an der Pro): die O-Taste kommt als keydown Escape mit keyCode 27,
     das keyup etwa 0,1 s später; gehalten kommt alle ~80 ms ein weiteres keydown ohne repeat-Kennzeichen, das keyup erst beim Loslassen.
     preventDefault beim keydown hält den Browser offen; window.close() und history.back() schließen ihn nicht. Die App selbst kann es
     (wie vor dem Start eines Spiels). Ein langer Druck zählt nur, wenn die Taste belegt noch gedrückt ist; sonst schließt er nichts.
     Geht der Browser trotzdem selbst einen Schritt zurück (popstate), fängt ein zusätzlicher Eintrag im Verlauf das ab und zählt als
     kurzer Druck. Beim Laden steht eine Zeile im Protokoll („ui_otaste … Seite geladen“): So sieht man, ob die Konsole die neue Seite hat. */
  const oOnConsole = /PlayStation/i.test(navigator.userAgent || "");
  let oTry = false;
  try { oTry = !oOnConsole && localStorage.getItem("ps5ccOTaste") === "1"; } catch { oTry = false; }
  if (oOnConsole || oTry) {
    const O_LONG_MS = 1000;
    let oUpSeen = false;                                 /* der Browser meldet das Loslassen (gemerkt je Gerät) */
    try { oUpSeen = localStorage.getItem("ps5ccOUp") === "1"; } catch { oUpSeen = false; }
    let hold = null;                                     /* der laufende Druck: { t0, last, repeats, up, timer } */
    let lastDownAt = 0, logLeft = 15, popCount = 0, closing = false;
    const oLog = (msg) => {
      if (logLeft <= 0) return;
      logLeft--;
      try { fetch("/api/v1/log/client", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ msg, where: "otaste" }) }).catch(() => {}); } catch { /* egal */ }
    };
    const oAsk = () => {
      const o = adShell();
      if (adDone) adDone(false);
      txt("#ad-title", "Browser schließen?");
      $("#ad-body").innerHTML = `<p>${esc("Zum Schließen des Browsers die O-Taste lange gedrückt halten.")}</p>
        <p class="muted">${esc("Ein kurzer Druck schließt nur diese Meldung.")}</p>
        <div class="cp-actions"><button type="button" class="btn primary" data-ad="no">${esc("OK")}</button></div>`;
      adDone = () => { adDone = null; o.hidden = true; };
      o.hidden = false;
      const b = o.querySelector('.btn[data-ad="no"]');
      if (b) b.focus();
    };
    const oCloseBrowser = async () => {
      if (closing) return;
      closing = true;
      if (adDone) adDone(false);
      if (!oOnConsole) { toast("Langer Druck erkannt: Am Browser der Konsole würde er sich jetzt schließen."); closing = false; return; }
      toast("Der Browser wird geschlossen …");
      try {
        /* aus der Vollbild-App geöffnet (?vollbild=1, für diesen Besuch gemerkt): danach kommt sie wieder nach vorn, nicht der
           Startbildschirm (12.12.2026, Wunsch des Users: sonst wirkte die Vollbild-App mit geschlossen) */
        let fromTv = /[?&]vollbild=1(&|$)/.test(location.search);
        try { fromTv = fromTv || sessionStorage.getItem("ps5vb") === "1"; } catch { /* ohne Speicher nur die Adresse */ }
        await api("/api/v1/browser/close", { method: "POST", body: JSON.stringify({ back: fromTv ? "fullscreen" : "" }) });
        setTimeout(() => { closing = false; }, 5000);  /* blieb er doch offen, geht der lange Druck danach wieder (Prüfrunde 08.12.2026) */
      } catch (e) {
        closing = false;
        try { window.close(); } catch { /* geht nicht */ }
        toast(`Der Browser ließ sich nicht schließen: ${e.message}`, "error");
      }
    };
    /* ein kurzer Druck: das Nächste, das zu schließen ist, oder einen Schritt zurück, sonst die Meldung */
    const oShort = () => {
      const ov = openOverlay();
      if (ov) {
        const x = ov.querySelector(".cp-x") || ov.querySelector("[data-ov-close]");
        if (x) x.click();
        return "fenster";
      }
      if (gmPop) { const b = gmPopBtn; gmPopClose(); if (b && b.isConnected) { try { b.focus({ preventScroll: true }); } catch { b.focus(); } } return "infokasten"; }
      if (state.page === "files" && (fm.q || fm.search || fm.searching)) { fmSearchClear(); return "suche"; }
      if (oCloseLast()) return "aufklapper";
      if (state.page === "files" && fmCanUpByO()) {
        fmUpByO();                                       /* ließ sich der Ordner nicht lesen, sagt der Dateimanager das selbst */
        return "hoch";
      }
      oAsk();
      return "meldung";
    };
    const isO = (e) => e.key === "Escape" || e.key === "Esc" || e.keyCode === 27 || e.key === "GoBack" || e.key === "BrowserBack";
    window.addEventListener("keydown", (e) => {
      if (!isO(e)) return;
      e.preventDefault();
      e.stopPropagation();                               /* die übrigen Escape-Griffe der Seite (Fenster, Infokasten, Suche) macht oShort */
      const now = Date.now();
      /* gehalten: der Browser wiederholt die Taste (mit oder ohne e.repeat), solange kein Loslassen dazwischen kam */
      if (hold && !hold.up && (e.repeat || now - hold.last < (oUpSeen ? 700 : 250))) { hold.repeats++; hold.last = now; return; }
      if (hold && hold.timer) clearTimeout(hold.timer);
      lastDownAt = now;
      const h = { t0: now, last: now, repeats: 0, up: false, timer: 0, did: "" };
      hold = h;
      h.did = oShort();
      h.timer = setTimeout(() => {
        h.timer = 0;
        const held = !h.up && (oUpSeen || (h.repeats > 0 && Date.now() - h.last < 400));
        oLog(`lang ${O_LONG_MS} ms: ${held ? "gehalten" : "nicht belegt"}, Wiederholungen ${h.repeats}, keyup bisher ${oUpSeen ? "ja" : "nein"}, zuerst ${h.did}`);
        if (held) oCloseBrowser();
      }, O_LONG_MS);
    }, true);
    window.addEventListener("keyup", (e) => {
      if (!isO(e)) return;
      e.preventDefault();
      e.stopPropagation();
      if (!oUpSeen) { oUpSeen = true; try { localStorage.setItem("ps5ccOUp", "1"); } catch { /* nur für diesen Besuch */ } }
      const h = hold;
      if (!h || h.up) return;
      h.up = true;
      if (h.timer) {
        clearTimeout(h.timer); h.timer = 0;
        oLog(`kurz ${Date.now() - h.t0} ms, Wiederholungen ${h.repeats}, ${h.did}, popstate ${popCount}`);
      }
    }, true);
    /* Geht der Browser trotzdem selbst zurück, landet er auf dem Eintrag davor: wieder nach vorn, und es zählt als kurzer Druck
       (kam die Taste gerade eben als Escape an, ist sie schon behandelt). */
    try {
      history.replaceState({ ps5ccO: 0 }, "");
      history.pushState({ ps5ccO: 1 }, "");
    } catch { /* ohne Verlauf: nur die Taste */ }
    window.addEventListener("popstate", (e) => {
      if (e.state && e.state.ps5ccO === 1) return;       /* vorwärts auf den eigenen Eintrag */
      popCount++;
      try { history.pushState({ ps5ccO: 1 }, ""); } catch { /* egal */ }
      if (Date.now() - lastDownAt < 800) return;
      const did = oShort();
      oLog(`popstate ohne Taste: ${did}`);
    });
    if (oOnConsole) oLog(`Seite geladen, O-Taste abgefangen (Verlauf ${history.length}, keyup ${oUpSeen ? "schon gesehen" : "noch nicht gesehen"})`);
  }
  document.addEventListener("focusin", (e) => {
    const o = openOverlay();
    if (o && !o.contains(e.target)) ovFocusFirst(o);
  });
  /* L2 (F7) rollt die Seite nach oben, R2 (F8) nach unten, je knapp eine Bildschirmhöhe. */
  const scrollPage = (d) => {
    const top = d * Math.round(window.innerHeight * 0.8);
    /* Ist ein Fenster offen, rollt es (die Seite dahinter ist dann festgehalten); sonst die Seite */
    const ov = document.querySelector(".gm-overlay:not([hidden])");
    const box = ov ? (ov.querySelector(".cp-dialog") || ov) : null;
    const t = box || window;
    try { t.scrollBy({ top, behavior: "smooth" }); } catch { t.scrollBy(0, top); }
  };
  /* Der Stick der Konsole kommt als Pfeiltaste an. Auf einer Auswahlliste, einem Optionsknopf oder einem Zahlenfeld
     änderten Hoch/Runter sonst still den gewählten Wert (Reiter Disc, 28.10.2026), statt weiterzugehen; dort gehen sie
     zum vorigen/nächsten Bedienelement. Gewählt wird nur mit ✕ (die Liste öffnet sich) – ein Schieberegler behält
     links/rechts für seinen Wert. */
  const navFocusables = (scope) => [...scope.querySelectorAll("a[href], button, input, select, textarea, [tabindex]:not([tabindex='-1'])")]
    .filter((el) => !el.disabled && el.type !== "hidden" && el.offsetParent !== null && !el.closest("[hidden]"));
  const navGuard = (t, key) => {
    if (t.tagName === "SELECT") return true;
    if (t.tagName !== "INPUT") return false;
    if (t.type === "radio" || t.type === "number") return true;
    return t.type === "range" && (key === "ArrowUp" || key === "ArrowDown");
  };
  window.addEventListener("keydown", (e) => {
    if (!["ArrowUp", "ArrowDown", "ArrowLeft", "ArrowRight"].includes(e.key) || e.altKey || e.ctrlKey || e.metaKey) return;
    const t = e.target;
    if (!t || !navGuard(t, e.key)) return;
    e.preventDefault();
    const scope = t.closest(".gm-overlay:not([hidden])") || document;
    const all = navFocusables(scope);
    const i = all.indexOf(t);
    const next = all[i + (e.key === "ArrowUp" || e.key === "ArrowLeft" ? -1 : 1)];
    if (!next) return;
    try { next.focus({ preventScroll: true }); } catch { next.focus(); }
    try { next.scrollIntoView({ block: "nearest", behavior: "smooth" }); } catch { next.scrollIntoView(); }
  }, true);
  /* Rollen über einem gewählten Zahlenfeld änderte dessen Wert: das Feld gibt den Fokus ab, die Seite rollt */
  window.addEventListener("wheel", () => {
    const a = document.activeElement;
    if (a && a.tagName === "INPUT" && a.type === "number") a.blur();
  }, { passive: true, capture: true });
  window.addEventListener("keydown", (e) => {
    if (e.key === "F5" || e.key === "F6") { e.preventDefault(); stepPage(e.key === "F5" ? -1 : 1); }
    else if (e.key === "F7" || e.key === "F8") { e.preventDefault(); scrollPage(e.key === "F7" ? -1 : 1); }
  });

  /* (Das Zurückkehren auf die Seite nach dem Sprachwechsel steht am Ende der Datei: Der Klick führt den Tab-Handler aus,
     und der braucht Funktionen, die weiter unten als const stehen — an dieser Stelle wirft das einen ReferenceError.) */

  $("#target-range").addEventListener("input", (e) => {
    state.targetDirty = true;
    txt("#target-out", `${e.target.value} °C`);
    updateTargetHint(Number(e.target.value));
  });

  $("#apply-target").addEventListener("click", async () => {
    if (!needCfg()) return;
    try {
      await saveConfig({ target_temp_c: Number($("#target-range").value) },
                       "Zieltemperatur gespeichert.");
      state.targetDirty = false;
    } catch (e) { toast(e.message, "error"); }
  });

  $$("input[name=profile]").forEach((r) => r.addEventListener("change", () => {
    saveConfig({ profile: r.value }, "Betriebsart geändert.")
      .catch((e) => {      /* abgelehnt: die Auswahl zeigt wieder, was die App wirklich hat */
        const was = state.cfg && state.cfg.profile;
        if (was) $$("input[name=profile]").forEach((x) => { x.checked = x.value === was; });
        toast(e.message, "error");
      });
  }));

  /* Obergrenze der Lüfterdrehzahl: beim Ziehen nur die Anzeige, gespeichert wird beim Loslassen. */
  if ($("#fan-cap-range")) {
    $("#fan-cap-range").addEventListener("input", (e) => {
      state.fanCapDirty = true;
      txt("#fan-cap-out", `${e.target.value} %`);
    });
    $("#fan-cap-range").addEventListener("change", async (e) => {
      if (!needCfg()) return;
      const v = Number(e.target.value);
      try {
        await saveConfig({ fan_cap_pct: v }, v >= 100 ? "Obergrenze der Lüfterdrehzahl aufgehoben." : "Obergrenze der Lüfterdrehzahl gespeichert.");
      } catch (err) { toast(err.message, "error"); }
      state.fanCapDirty = false;
      if (state.cfg) { const c = Number.isFinite(state.cfg.fan_cap_pct) ? state.cfg.fan_cap_pct : 100; e.target.value = c; txt("#fan-cap-out", `${c} %`); }
    });
  }
  /* Warnschwelle folgt dem Ziel: gilt sofort, der Hinweis bei der Zieltemperatur zeigt die wirksame Schwelle. */
  if ($("#s-warn-follows")) $("#s-warn-follows").addEventListener("change", (e) => {
    saveConfig({ warning_follows_target: e.target.checked ? 1 : 0 },
               e.target.checked ? "Die Warnschwelle folgt jetzt dem Ziel."
                                : "Die Warnschwelle ist jetzt fest.")
      .catch((err) => { toast(err.message, "error"); loadConfig().catch(() => {}); });
  });

  $("#auto-mode").addEventListener("change", (e) => {
    saveConfig({ mode: e.target.checked ? "automatic" : "observe" },
               e.target.checked ? "Automatik eingeschaltet."
                                : "Automatik aus — nur Beobachtung.")
      .catch((err) => toast(err.message, "error"));
  });

  /* ShadowMountPlus (09.11.2026): welche Version läuft, und wie die config.ini aussieht (Zeile, Format, Hinweis bei Widerspruch). */
  async function loadSmpNote() {
    const n = $("#s-smp-note");
    if (!n) return;
    try {
      const r = await api("/api/v1/ampr-emu/smp-update");
      const sw = $("#s-smp-update");
      if (sw) sw.checked = !!r.update_emulators;
      const base = r.format === "flat" ? "Die config.ini ist im alten Format (Zeile update_emulators)."
                 : r.format === "v2" ? "Die config.ini ist im neuen Format (Zeile update_enabled)."
                 : `Es gibt noch keine config.ini mit Inhalt. Die App legt beim Ändern die Zeile ${r.key} an.`;
      n.textContent = "";                              /* zwei Elemente: jeder Satz wird für sich übersetzt */
      const a = document.createElement("span");
      a.textContent = base;
      n.appendChild(a);
      if (r.warning) {
        n.appendChild(document.createTextNode(" "));
        const w = document.createElement("span");
        w.textContent = r.warning;
        n.appendChild(w);
      }
    } catch (err) { n.textContent = err.message; }
  }
  /* Die automatische Fakelib-Aktualisierung von ShadowMountPlus wieder an- oder abschalten (nur diese eine Zeile seiner config.ini) */
  if ($("#s-smp-update")) $("#s-smp-update").addEventListener("change", async (e) => {
    const sw = e.target;
    const want = sw.checked;
    sw.disabled = true;
    try {
      const r = await api("/api/v1/ampr-emu/smp-update", { method: "POST", body: JSON.stringify({ enabled: want }) });
      sw.checked = !!r.update_emulators;
      toast(r.message || (want ? "Die automatische Fakelib-Aktualisierung in ShadowMountPlus ist wieder eingeschaltet."
                               : "Die automatische Fakelib-Aktualisierung in ShadowMountPlus ist abgeschaltet."));
      if (r.warning) toast(r.warning);
    } catch (err) { sw.checked = !want; toast(err.message, "error"); }
    sw.disabled = false;
    loadSmpNote();
  });
  if ($("#s-smp-version")) $("#s-smp-version").addEventListener("change", (e) => {
    saveConfig({ smp_version: e.target.value }, "Version von ShadowMountPlus gespeichert.")
      .catch((err) => { if (state.cfg) e.target.value = state.cfg.smp_version || "auto"; toast(err.message, "error"); });
  });

  /* Der Schlüssel heißt weiter ps_button_status: so bleiben alte Einstellungen
     und die API gültig, obwohl die Anzeige seit 1.46.0 auf der Mikrofon-Taste liegt. */
  if ($("#mic-button-status")) $("#mic-button-status").addEventListener("change", (e) => {
    saveConfig({ ps_button_status: e.target.checked ? 1 : 0 },
               e.target.checked ? "Anzeige per Mikrofon-Taste eingeschaltet."
                                : "Anzeige per Mikrofon-Taste ausgeschaltet.")
      .catch((err) => { e.target.checked = !e.target.checked; toast(err.message, "error"); });     /* der Schalter zeigt wieder, was die App wirklich hat */
  });

  /* Selbst-Update (selfupdate.c, 08.12.2026): täglich nachsehen ist ab Werk an (Entscheidung des Users), abschaltbar */
  if ($("#update-check")) $("#update-check").addEventListener("change", (e) => {
    saveConfig({ update_check: e.target.checked ? 1 : 0 },
               e.target.checked ? "Die Suche nach neuen Versionen ist eingeschaltet."
                                : "Die Suche nach neuen Versionen ist ausgeschaltet.")
      .then(() => loadSelfUpdate())
      .catch((err) => { e.target.checked = !e.target.checked; toast(err.message, "error"); });
  });

  /* 17.11.2026 (bgpause.c): the game that waits in the background is paused when the home screen is in front, so that a tap on a tile of the
     app starts it without the failed first start and the console's error message. */
  if ($("#bg-pause")) $("#bg-pause").addEventListener("change", (e) => {
    saveConfig({ bg_pause: e.target.checked ? 1 : 0 },
               e.target.checked ? "Spiel im Hintergrund pausieren eingeschaltet."
                                : "Spiel im Hintergrund pausieren ausgeschaltet.")
      .catch((err) => { e.target.checked = !e.target.checked; toast(err.message, "error"); });
  });

  /* 17.12.2026 (webfull.c): die Kachel öffnet die Browser-App gleich über den ganzen Fernseher */
  if ($("#web-fullscreen")) $("#web-fullscreen").addEventListener("change", (e) => {
    saveConfig({ web_fullscreen: e.target.checked ? 1 : 0 },
               e.target.checked ? "Die App öffnet sich auf dem Fernseher künftig im Vollbild."
                                : "Die App öffnet sich auf dem Fernseher künftig im Fenster.")
      .catch((err) => { e.target.checked = !e.target.checked; toast(err.message, "error"); });
  });

  /* [field, config key, label]. The allowed range is the field's own min/max.
     An empty or non-numeric field is refused, never sent as 0: Number("") is 0,
     the console would clamp a 0 port to 1, and the page would be unreachable
     (and the saved setting would keep it so after every restart). */
  const ADV_FIELDS = [
    ["#s-safe", "safety_temp_c", "Notfallgrenze"],
    ["#s-wcpu", "warning_cpu_c", "Warnung ab"],
    ["#s-port", "http_port", "Port der Weboberfläche"],
    ["#s-warn-countdown", "warning_countdown_s", "Warn-Countdown"],
    ["#s-retention-days", "telemetry_retention_days", "Retention"],
    ["#s-lightbar-warn", "lightbar_warn_c", "Lightbar GELB"],
    ["#s-lightbar-hot", "lightbar_hot_c", "Lightbar ROT"],
    ["#s-fan-reapply", "fan_reapply_sec", "Reapply-Intervall"]
  ];

  const readAdvancedPatch = () => {
    const patch = {}, bad = [];
    ADV_FIELDS.forEach(([sel, key, label]) => {
      const el = $(sel);
      if (!el) return;
      const raw = String(el.value).trim();
      const v = Number(raw);
      const lo = el.min === "" ? -Infinity : Number(el.min);
      const hi = el.max === "" ? Infinity : Number(el.max);
      if (raw === "" || !Number.isInteger(v) || v < lo || v > hi)
        bad.push(Number.isFinite(lo) && Number.isFinite(hi) ? `${label} (${lo}–${hi})` : label);
      else
        patch[key] = v;
    });
    return { patch, bad };
  };

  /* Die Weboberfläche lauscht jetzt auf einem anderen Port (gespeichert in den Einstellungen oder mit einer importierten Konfiguration):
     die neue Adresse nennen und auf Wunsch dorthin wechseln. r: die Antwort der Konsole auf das Speichern. */
  const portMoved = async (port, was, r) => {
    state.cfg.http_port = port;
    const paras = [];
    /* die Seite kam über genau diesen Port: dann ist die neue Adresse dieselbe mit dem neuen; sonst (eine Weiterleitung davor) nur der Port */
    const direct = Number(location.port || (location.protocol === "https:" ? 443 : 80)) === was;
    const addr = `${location.protocol}//${location.hostname}:${port}/`;
    paras.push(direct ? `Die Weboberfläche ist jetzt unter ${addr} erreichbar. Unter der bisherigen Adresse antwortet sie nicht mehr.`
                      : `Die Weboberfläche lauscht jetzt auf Port ${port}. Unter dem bisherigen Port ${was} antwortet sie nicht mehr.`);
    if (port !== 8086) paras.push("Die Kacheln im Startmenü rufen fest Port 8086 auf und finden die App jetzt nicht mehr.");
    if (r && r.restart_required && r.message) paras.push(r.message);
    if (!direct) { toast(paras[0]); return; }                 /* ein Satz, damit er als Ganzes übersetzt wird */
    if (await askYesNo({ title: "Port geändert", paras, yes: "Dorthin wechseln", no: "Schließen" })) location.href = addr + location.hash;
  };

  $("#save-adv").addEventListener("click", () => {
    if (!needCfg()) return;
    const { patch, bad } = readAdvancedPatch();
    if (bad.length) {
      toast(`Bitte ganze Zahlen im erlaubten Bereich eintragen: ${bad.join(", ")}.`, "error");
      return;
    }
    patch.bind_address = String($("#s-bind") ? $("#s-bind").value : "0.0.0.0").trim() || "0.0.0.0";
    patch.lightbar_enabled = $("#s-lightbar-enabled") && $("#s-lightbar-enabled").checked ? 1 : 0;
    const was = Number(state.cfg.http_port), port = patch.http_port;
    if (port === was) { saveConfig(patch, "Einstellungen gespeichert.").catch((e) => toast(e.message, "error")); return; }
    /* Ein anderer Port: Die Konsole schließt den bisherigen binnen einer Sekunde, und unter der Adresse dieser Seite antwortet dann nichts
       mehr. Die Seite sagte „Einstellungen gespeichert“ und verlor die Verbindung, ohne die neue Adresse zu nennen (Prüfung 04.12.2026).
       Sie nennt sie jetzt und wechselt auf Wunsch dorthin; die Einstellungen liest sie hier nicht neu (die Anfrage ginge an den alten Port). */
    api("/api/v1/config", { method: "PUT", body: JSON.stringify(patch) }).then((r) => portMoved(port, was, r)).catch((e) => toast(e.message, "error"));
  });

  const applyDirectThreshold = $("#apply-direct-threshold");
  const applyDirectValue = async (value) => {
    /* An empty field is not a 0: Number("") would pass the check below. */
    const val = value === "" || value === null || value === undefined ? NaN : Number(value);
    if (!Number.isFinite(val)) {
      toast("Bitte einen gültigen Direktwert eingeben.", "error");
      return;
    }
    try {
      const r = await api("/api/v1/fan/threshold", {
        method: "POST",
        body: JSON.stringify({ threshold_c: Math.round(val) })
      });
      toast(r.message || "Direktwert gesetzt.");
      state.targetDirty = false;       /* ein am Regler angefangener, nicht übernommener Wert verdrängt sonst den neuen im Regler */
      await loadConfig();
      await refresh();
    } catch (e) {
      toast(e.message, "error");
    }
  };

  if (applyDirectThreshold)
    applyDirectThreshold.addEventListener("click", () => {
      const inp = $("#s-direct-threshold");
      applyDirectValue(inp ? inp.value : NaN);
    });

  const presetApply = (kind) => {
    /* Mode and limits come from what the console reports right now, the same
       source that labels the buttons (renderReactor). A config that is stale
       or not loaded yet must not turn an automatic-mode click into an
       observe-mode value: 58 would be clamped to the lower end of the range. */
    const auto = state.status ? !!state.status.fan.automatic
               : state.cfg ? state.cfg.mode === "automatic" : null;
    if (auto === null) {
      toast("Der Zustand der Konsole ist noch nicht geladen.", "error");
      return Promise.resolve();
    }
    let value = PRESETS[auto ? "automatic" : "observe"][kind];
    if (value === undefined) return Promise.resolve();
    if (auto) {
      const lo = state.cfg && Number.isFinite(state.cfg.target_min_c) ? state.cfg.target_min_c : 50;
      const hi = state.cfg && Number.isFinite(state.cfg.target_max_c) ? state.cfg.target_max_c : 91;
      value = Math.max(lo, Math.min(hi, value));
    }
    const inp = $("#s-direct-threshold");
    if (inp) inp.value = String(value);
    return applyDirectValue(value);
  };

  /* Die drei Voreinstellungen — die Schnellwahl der Kühlungsseite
     (.co-preset, #preset-*). Während der
     Anfrage gesperrt, damit ein Doppeldruck nicht zweimal sendet. Kein
     eigenes refresh() danach: Der Sekundentakt unten hat eine Sperre gegen
     sich stapelnde Abfragen, an der ein Extra-Aufruf vorbeiliefe. */
  $$(".co-preset").forEach((b) => b.addEventListener("click", async () => {
    b.disabled = true;
    try { await presetApply(b.dataset.kind); } finally { b.disabled = false; }
  }));

  const bindLan = $("#bind-lan");
  if (bindLan) bindLan.addEventListener("click", () => {
    const inp = $("#s-bind");
    if (inp) inp.value = "0.0.0.0";
    toast("Bind-Adresse auf LAN-Zugriff vorbereitet. Mit Speichern übernehmen.");
  });
  const bindLocal = $("#bind-local");
  if (bindLocal) bindLocal.addEventListener("click", () => {
    const inp = $("#s-bind");
    if (inp) inp.value = "127.0.0.1";
    toast("Bind-Adresse auf lokal vorbereitet. Mit Speichern übernehmen.");
  });

  $("#hist-reset").addEventListener("click", async () => {
    /* it deletes the stored readings and peaks for good: asked like every delete (review 08.12.2026, U-1) */
    if (!(await askDelete({ title: "Temperaturverlauf löschen?", lead: "Der gespeicherte Langzeitverlauf wird gelöscht:",
      items: [{ name: "history.csv", mono: true, info: "Messwerte der letzten 24 Stunden (CPU, SoC, Lüfter) und Höchstwerte" }],
      warn: ["Das lässt sich nicht rückgängig machen.", "Die Lüftereinstellungen bleiben."] }))) return;
    try {
      await api("/api/v1/history", { method: "POST" });
      toast("Verlauf zurückgesetzt.");
      loadHistory();
    } catch (e) { toast(e.message, "error"); }
  });

  $("#rule-save").addEventListener("click", async () => {
    const g = state.status && state.status.game;
    if (!g || !g.title_id) { toast("Es läuft kein erkanntes Spiel.", "error"); return; }
    if (!needCfg()) return;
    const c = state.cfg;
    try {
      await api("/api/v1/games", { method: "PUT", body: JSON.stringify({
        title_id:      g.title_id,
        title_name:    g.title_name || g.title_id,
        target_temp_c: c.target_temp_c,
        profile:       c.profile
      })});
      toast(`Profil für ${g.title_name || g.title_id} gespeichert.`);
      loadRules();
    } catch (e) { toast(e.message, "error"); }
  });

  wireTooltip("#host-hist", "#cross-hist", "#tip-hist", (_, idx) => {
    const h = state.hist2;
    if (!h) return "";
    return `<b>${new Date(h.t[idx]).toLocaleString(LOCALE)}</b>
      <u><i style="background:var(--s1)"></i>CPU ${h.cpu[idx] ?? "--"} °C</u>
      <u><i style="background:var(--s2)"></i>Hauptchip ${h.soc[idx] ?? "--"} °C</u>
      <u><i style="background:var(--s3)"></i>Lüfter ${h.fan[idx] ?? "--"} %</u>`;
  }, () => (state.hist2 ? state.hist2.t.length : 0));

  wirePayloads();
  wirePower();
  wireProbes();
  wireUsername();
  wireAccountActivate();
  wireAccountFakesignin();
  wireAvatar();
  const diagWindow = $("#diag-window");
  if (diagWindow) {
    state.diagWindowMin = loadDiagWindowMin();
    diagWindow.querySelectorAll("button[data-minutes]")
      .forEach((b) => b.classList.toggle("active",
        Number(b.getAttribute("data-minutes")) === state.diagWindowMin));
    diagWindow.querySelectorAll("button[data-minutes]").forEach((btn) => {
      btn.addEventListener("click", () => {
        const mins = Number(btn.getAttribute("data-minutes"));
        if (!Number.isFinite(mins) || mins <= 0) return;
        state.diagWindowMin = mins;
        saveDiagWindowMin(mins);
        diagWindow.querySelectorAll("button[data-minutes]")
          .forEach((b) => b.classList.toggle("active", b === btn));
        renderDiagEvents(true);
      });
    });
  }
  const diagClear = $("#diag-events-clear");
  if (diagClear) {
    diagClear.addEventListener("click", () => {
      state.diagEvents.length = 0;
      state.lastAmpelLevel = null;
      state.lastFanDiagLevel = null;
      renderDiagEvents();
      toast("Diagnose-Zeitleiste zurückgesetzt.");
    });
  }
  $("#reload-log").addEventListener("click", loadLog);

  $("#log-tab-app").addEventListener("click", () => klSelectTab("app"));
  $("#log-tab-klog").addEventListener("click", () => klSelectTab("klog"));
  $("#kl-pause").addEventListener("click", () => {
    kl.paused = !kl.paused;
    $("#kl-pause").textContent = kl.paused ? "Weiter" : "Pause";
    klSub();
    syncKlog();
  });
  $("#kl-clear").addEventListener("click", () => { kl.lines = []; klRenderAll(); });
  $("#kl-follow").addEventListener("change", (ev) => {
    kl.follow = ev.target.checked;
    if (kl.follow) { const v = $("#kl-view"); v.scrollTop = v.scrollHeight; }
  });
  /* Wer hochscrollt, will lesen: „Mitlaufen“ geht aus, und kommt wieder, wenn
     er ans Ende zurückscrollt. */
  $("#kl-view").addEventListener("scroll", () => {
    const v = $("#kl-view");
    const atEnd = v.scrollHeight - v.scrollTop - v.clientHeight < 24;
    if (atEnd !== kl.follow) { kl.follow = atEnd; $("#kl-follow").checked = atEnd; }
  });
  $("#kl-filter").addEventListener("input", (ev) => {
    const words = ev.target.value.toLowerCase().split(/\s+/).filter(Boolean);
    kl.inc = words.filter((w) => w[0] !== "-");
    kl.exc = words.filter((w) => w[0] === "-" && w.length > 1).map((w) => w.slice(1));
    clearTimeout(kl.typing);
    kl.typing = setTimeout(klRenderAll, 150);
  });
  $("#kl-presets").addEventListener("click", (ev) => {
    const b = ev.target.closest("[data-kl]");
    if (!b) return;
    kl.preset = b.dataset.kl;
    $$("#kl-presets .gm-chip").forEach((x) => x.classList.toggle("active", x === b));
    klRenderAll();
  });
  /* Der Auszug, den der Filter durchlässt, mit Datum und Uhrzeit des Browsers (die Zeitzone steht in
     der ersten Zeile). Er geht als Datei herunter („Herunterladen“) und auf die Konsole („Speichern“,
     Ordner klog-live-log). */
  const klExcerpt = () => {
    const p2 = (n) => (n < 10 ? "0" : "") + n;
    const out = [];
    kl.lines.forEach((e) => {
      if (!klMatch(e)) return;
      const d = new Date(e.t);
      out.push(`${d.getFullYear()}-${p2(d.getMonth() + 1)}-${p2(d.getDate())} ` +
               `${p2(d.getHours())}:${p2(d.getMinutes())}:${p2(d.getSeconds())}  ${e.s}`);
    });
    if (!out.length) return "";
    const tz = -new Date().getTimezoneOffset();
    const zone = tz === 0 ? "UTC" : `UTC${tz < 0 ? "-" : "+"}${p2(Math.floor(Math.abs(tz) / 60))}:${p2(Math.abs(tz) % 60)}`;
    return `# PS5 Kernel-Log, Auszug (Filter angewandt); Zeiten nach der Zeitzone des Browsers (${zone})\n` +
           out.join("\n") + "\n";
  };

  $("#kl-dl").addEventListener("click", () => {
    const text = klExcerpt();
    if (!text) { toast("Keine Zeilen zum Herunterladen."); return; }
    const url = URL.createObjectURL(new Blob([text], { type: "text/plain;charset=utf-8" }));
    Object.assign(document.createElement("a"), { href: url, download: "ps5-kernel-log.log" }).click();
    setTimeout(() => URL.revokeObjectURL(url), 2000);
  });

  $("#kl-save").addEventListener("click", async () => {
    const text = klExcerpt();
    if (!text) { toast("Keine Zeilen zum Speichern."); return; }
    const btn = $("#kl-save");
    btn.disabled = true;
    try {
      const r = await api(`/api/v1/klog/save?tz=${-new Date().getTimezoneOffset()}`, {
        method: "POST", body: text, headers: { "Content-Type": "text/plain; charset=utf-8" }, timeoutMs: 30000 });
      toast(`Gespeichert auf der Konsole: ${r.name} (${bytes(r.bytes)}), Ordner klog-live-log.`);
      klFilesLoad();
    } catch (e) { toast(e.message, "error"); }
    btn.disabled = false;
  });

  /* Aufnahme: die Konsole schreibt selbst mit (klogfiles.c); die Seite zeigt nur den Stand. */
  const klRec = { on: false, timer: 0 };
  const klRecShow = (r) => {
    klRec.on = !!(r && r.recording);
    const b = $("#kl-rec");
    b.setAttribute("aria-pressed", klRec.on ? "true" : "false");
    b.textContent = klRec.on ? "Aufnahme beenden" : "Aufnahme";
  };
  const klRecPoll = () => klFilesLoad(true);
  /* Fragt alle zwei Sekunden, solange man es sehen kann und eine Aufnahme läuft. */
  const klRecSync = () => {
    const run = klRec.on && state.page === "log" && kl.tab === "klog" && !document.hidden;
    if (run && !klRec.timer) {
      klRec.timer = setInterval(klRecPoll, 2000);
    } else if (!run && klRec.timer) {
      clearInterval(klRec.timer);
      klRec.timer = 0;
    }
  };
  $("#kl-rec").addEventListener("click", async () => {
    const btn = $("#kl-rec");
    btn.disabled = true;
    try {
      const r = await api("/api/v1/klog/record", { method: "POST",
        body: JSON.stringify({ on: !klRec.on, tz: -new Date().getTimezoneOffset() }) });
      klRecShow(r);
      toast(r.recording ? `Aufnahme läuft: ${r.file}` : "Aufnahme beendet.");
      klFilesLoad();
    } catch (e) { toast(e.message, "error"); }
    btn.disabled = false;
    klRecSync();
  });

  /* Was im Ordner liegt. `quiet`: nur die Liste auffrischen, keine Fehlermeldung. */
  const klFilesLoad = async (quiet) => {
    try {
      const d = await api("/api/v1/klog/files");
      const was = klRec.on;
      klRecShow(d.record);
      /* ended by itself (size, space, a write error) or from another tab: say why */
      if (was && d.record && !d.record.recording && d.record.reason && d.record.reason !== "angehalten")
        toast(`Aufnahme beendet: ${d.record.reason}`);
      txt("#kl-files-sub", d.count
        ? `${num(d.count)} ${d.count === 1 ? "Datei" : "Dateien"} · ${bytes(d.bytes)}` +
          (d.record && d.record.recording ? ` · Aufnahme läuft: ${bytes(d.record.bytes)}` : "")
        : "noch nichts gespeichert");
      $("#kl-files").innerHTML = d.files.length ? d.files.map((f) => `<div class="kl-file">
        <span class="kl-file-name"><b>${esc(f.name)}</b>
          <small>${f.kind === "rec" ? "Aufnahme" : "Auszug"} · ${esc(new Date(f.mtime * 1000).toLocaleString(LOCALE, {
            day: "2-digit", month: "2-digit", year: "numeric", hour: "2-digit", minute: "2-digit" }))}</small></span>
        ${f.active ? `<span class="badge warn">läuft</span>` : ""}
        <span class="kl-file-size">${esc(bytes(f.size))}</span>
        <a class="btn ghost" href="/api/v1/klog/file?name=${encodeURIComponent(f.name)}" download>Herunterladen</a>
      </div>`).join("") : `<p class="pt-empty">Der Ordner ist leer.</p>`;
      klRecSync();
    } catch (e) {
      if (!quiet) { txt("#kl-files-sub", "nicht lesbar"); $("#kl-files").innerHTML = `<p class="pt-empty">${esc(e.message)}</p>`; }
    }
  };
  $("#kl-files-reload").addEventListener("click", () => klFilesLoad());
  oneClick($("#kl-files-clear"), async () => {
    if (!(await askDelete({ title: "Dateien löschen?", lead: "Alle gespeicherten Kernel-Log-Dateien werden gelöscht.", warn: ["Das lässt sich nicht rückgängig machen.", "Die laufende Aufnahme bleibt."] }))) return;
    try {
      const r = await api("/api/v1/klog/files/clear", { method: "POST" });
      toast(r.deleted ? `${r.deleted} ${r.deleted === 1 ? "Datei" : "Dateien"} gelöscht (${bytes(r.bytes)}).` +
                        (r.kept ? ` ${r.kept} bleibt: die laufende Aufnahme.` : "") : "Es gab nichts zu löschen.");
      klFilesLoad();
    } catch (e) { toast(e.message, "error"); }
  });

  $("#export-log").addEventListener("click", async () => {
    try {
      const res = await fetch("/api/v1/logs/export");
      if (!res.ok) throw new Error("Export fehlgeschlagen");
      const url = URL.createObjectURL(await res.blob());
      Object.assign(document.createElement("a"),
        { href: url, download: "ps5-temperatur-manager.log" }).click();
      setTimeout(() => URL.revokeObjectURL(url), 2000);
    } catch (e) { toast(e.message, "error"); }
  });

  const rulesExport = $("#rules-export");
  if (rulesExport) {
    rulesExport.addEventListener("click", async () => {
      try {
        const res = await fetch("/api/v1/games/export");
        if (!res.ok) throw new Error("Export fehlgeschlagen");
        const url = URL.createObjectURL(await res.blob());
        Object.assign(document.createElement("a"),
          { href: url, download: "ps5tm-game-rules.json" }).click();
        setTimeout(() => URL.revokeObjectURL(url), 2000);
      } catch (e) { toast(e.message, "error"); }
    });
  }

  const rulesImport = $("#rules-import");
  if (rulesImport) {
    rulesImport.addEventListener("click", async () => {
      const fi = $("#rules-import-file");
      const f = fi && fi.files && fi.files[0];
      if (!f) { toast("Bitte zuerst eine JSON-Datei wählen.", "error"); return; }
      try {
        const txtRaw = await f.text();
        await api("/api/v1/games/import", { method: "POST", body: txtRaw });
        toast("Spielprofile importiert.");
        loadRules();
      } catch (e) { toast(e.message, "error"); }
    });
  }

  const cfgExport = $("#config-export");
  if (cfgExport) {
    cfgExport.addEventListener("click", async () => {
      try {
        const res = await fetch("/api/v1/config/export");
        if (!res.ok) throw new Error("Export fehlgeschlagen");
        const url = URL.createObjectURL(await res.blob());
        Object.assign(document.createElement("a"),
          { href: url, download: "ps5tm-config.json" }).click();
        setTimeout(() => URL.revokeObjectURL(url), 2000);
      } catch (e) { toast(e.message, "error"); }
    });
  }

  const cfgImport = $("#config-import");
  if (cfgImport) {
    cfgImport.addEventListener("click", async () => {
      const fi = $("#config-import-file");
      const f = fi && fi.files && fi.files[0];
      if (!f) { toast("Bitte zuerst eine JSON-Datei wählen.", "error"); return; }
      try {
        const txtRaw = await f.text();
        const was = Number(state.cfg && state.cfg.http_port);
        let want = NaN;
        try { const j = JSON.parse(txtRaw); want = Number(j && j.config && j.config.http_port); } catch { /* was an der Datei falsch ist, sagt die Konsole */ }
        const imp = await api("/api/v1/config/import", { method: "POST", body: txtRaw });
        /* Die Datei nennt einen anderen Port: Die Konsole nimmt ihn, wenn er gültig und frei ist, und schließt den bisherigen binnen einer
           Sekunde. Antwortet sie danach hier nicht mehr, ist sie umgezogen: die neue Adresse nennen, statt mit „Keine Verbindung“ stehen zu
           bleiben (Prüfung 04.12.2026, wie beim Speichern des Ports in den Einstellungen). */
        if (Number.isInteger(want) && Number.isInteger(was) && want !== was) {
          await new Promise((res) => setTimeout(res, 1500));
          let here = true;
          for (let k = 0; k < 2; k++) {                   /* eine langsame Konsole ist noch kein Umzug: einmal mit mehr Zeit nachfragen */
            try { await api("/api/v1/config", { timeoutMs: k ? 9000 : 4000 }); here = true; break; }
            catch (e) { here = !!e.status; if (here) break; }
          }
          if (!here) { toast("Konfiguration importiert."); await portMoved(want, was, imp); return; }
        }
        toast(imp && imp.restart_required && imp.message ? imp.message : "Konfiguration importiert.");
        await loadConfig();
        await refresh();
        await loadRules();
        await loadSystem();
      } catch (e) { toast(e.message, "error"); }
    });
  }

  const webProfileExport = $("#webprofile-export");
  if (webProfileExport) {
    webProfileExport.addEventListener("click", async () => {
      try {
        const out = await buildWebProfileObject();
        const json = `${JSON.stringify(out, null, 2)}\n`;
        const blob = new Blob([json], { type: "application/json" });
        const url = URL.createObjectURL(blob);
        const stamp = new Date().toISOString().replace(/[:]/g, "-").replace(/\..+$/, "");
        Object.assign(document.createElement("a"), {
          href: url,
          download: `ps5tm-web-profile-${stamp}.json`
        }).click();
        setTimeout(() => URL.revokeObjectURL(url), 2000);
        toast("Web-Profil exportiert.");
      } catch (e) {
        toast(e.message || "Web-Profil-Export fehlgeschlagen.", "error");
      }
    });
  }

  const webProfileImport = $("#webprofile-import");
  if (webProfileImport) {
    webProfileImport.addEventListener("click", async () => {
      const fi = $("#webprofile-import-file");
      const f = fi && fi.files && fi.files[0];
      if (!f) { toast("Bitte zuerst eine Web-Profildatei wählen.", "error"); return; }
      try {
        const textRaw = await f.text();
        const parsed = JSON.parse(textRaw);
        const payload = parsed && parsed.profile ? parsed.profile : parsed;
        if (!parsed || parsed.format !== WEB_PROFILE_FORMAT || !payload) {
          throw new Error("Dateiformat nicht unterstützt.");
        }

        const backend = payload.backend && typeof payload.backend === "object"
          ? payload.backend
          : {};
        const browser = payload.browser && typeof payload.browser === "object"
          ? payload.browser
          : {};

        const patch = {};
        if (typeof backend.mode === "string") patch.mode = backend.mode;
        if (typeof backend.profile === "string") patch.profile = backend.profile;
        if (backend.target_temp_c !== undefined)
          patch.target_temp_c = clampInt(backend.target_temp_c, 50, 91, 66);
        if (backend.fan_threshold_c !== undefined)
          patch.fan_threshold_c = clampInt(backend.fan_threshold_c, 45, 91, 65);     /* the server and the input field allow 45..91 */
        if (backend.fan_reapply_sec !== undefined)
          patch.fan_reapply_sec = clampInt(backend.fan_reapply_sec, 1, 300, 15);
        if (backend.warning_cpu_c !== undefined)
          patch.warning_cpu_c = clampInt(backend.warning_cpu_c, 40, 110, 80);
        if (backend.warning_follows_target !== undefined)
          patch.warning_follows_target = backend.warning_follows_target ? 1 : 0;
        if (backend.fan_cap_pct !== undefined)
          patch.fan_cap_pct = clampInt(backend.fan_cap_pct, 30, 100, 100);
        /* Übertemperaturschutz (02.12.2026): ein Profil aus einer älteren App hat die Felder nicht, dann bleibt die Einstellung wie sie ist. */
        if (backend.overheat_shutdown !== undefined) patch.overheat_shutdown = backend.overheat_shutdown ? 1 : 0;
        if (backend.overheat_fast_c !== undefined) patch.overheat_fast_c = clampInt(backend.overheat_fast_c, 90, 100, 95);
        if (backend.overheat_fast_s !== undefined) patch.overheat_fast_s = clampInt(backend.overheat_fast_s, 10, 60, 15);
        if (backend.overheat_slow_c !== undefined) patch.overheat_slow_c = clampInt(backend.overheat_slow_c, 80, 90, 85);
        if (backend.overheat_slow_min !== undefined) patch.overheat_slow_min = clampInt(backend.overheat_slow_min, 1, 30, 5);
        if (backend.safety_temp_c !== undefined)
          patch.safety_temp_c = clampInt(backend.safety_temp_c, 72, 95, 78);
        if (backend.probe_mask !== undefined)
          /* Bit 64 (USB-Laufwerkstemperatur) kommt nie aus einem Profil: Es bleibt, wie es an dieser Konsole steht. */
          patch.probe_mask = (clampInt(backend.probe_mask, 0, 127, 0) & 63)
            | ((state.cfg && Number.isFinite(state.cfg.probe_mask) ? state.cfg.probe_mask : 0) & 64);
        if (Array.isArray(backend.curve))
          patch.curve = normalizeCurvePoints(backend.curve);

        if (Object.keys(patch).length) {
          await saveConfig(patch, null);
        } else {
          await loadConfig();
        }

        applyWebProfileBrowser(browser);
        await refresh();
        await loadSystem();
        await loadRules();
        toast("Web-Profil importiert.");
      } catch (e) {
        toast(e.message || "Web-Profil-Import fehlgeschlagen.", "error");
      }
    });
  }

  /* Der Schalter steht nur noch auf der System-Seite (11.11.2026; vorher auch oben in der Kopfzeile). Die Klasse am <body> blendet den
     Expertenbereich ein (siehe .expert-only in style.css). */
  const expertSwitches = ["#expert-mode"].map((sel) => $(sel)).filter(Boolean);
  const applyExpertMode = (on) => {
    state.expertMode = !!on;
    document.body.classList.toggle("expert", state.expertMode);
    expertSwitches.forEach((el) => { el.checked = state.expertMode; });
    if (!state.expertMode) {                            /* ohne Expertenansicht ist der Scroll-Test nicht mehr zu sehen: alles wieder an */
      [...document.documentElement.classList].filter((c) => c.startsWith("perf-")).forEach((c) => document.documentElement.classList.remove(c));
      document.querySelectorAll("input[data-perf]").forEach((b) => { b.checked = false; });
    }
  };
  applyExpertMode(loadExpertMode());

  /* Die Sprache der Konsole im Browser der PS5 (12.11.2026): Ohne eigene Wahl (Auto) gilt die Systemsprache der Konsole, wenn die App sie
     hat, sonst Englisch. i18n-boot.js nimmt beim ersten Mal die Sprache des Browsers; hier erfährt die Seite die der Konsole (Code wie
     sceSystemServiceParamGetInt), merkt sie als "lang_sys" und lädt einmal neu, wenn sie von der gezeigten abweicht. Andere Browser
     (PC, Handy) folgen ihrer eigenen Sprache. */
  (async () => {
    if (!window.PS5_LANG_AUTO || !/PlayStation/i.test(navigator.userAgent)) return;
    let sys;
    try { sys = await api("/api/v1/system"); } catch { return; }
    const code = sys && sys.locale ? sys.locale.language : undefined;
    if (typeof code !== "number") return;
    const MAP = { 2: "fr", 22: "fr", 3: "es", 20: "es", 4: "de", 5: "it", 8: "ru", 13: "sv" };
    const sysLang = MAP[code] || "en";
    try {
      localStorage.setItem("lang_sys", sysLang);
      if (sysLang !== window.PS5_LANG && sessionStorage.getItem("lang_sys_reload") !== sysLang) {
        sessionStorage.setItem("lang_sys_reload", sysLang);
        const page = sessionStorage.getItem("ps5page");
        if (page) sessionStorage.setItem("ps5restore", page);
        location.reload();
      }
    } catch { /* ohne Speicher bleibt es bei der Browsersprache */ }
  })();
  expertSwitches.forEach((el) => el.addEventListener("change", async () => {
    applyExpertMode(el.checked);
    saveExpertMode(state.expertMode);
    if (state.page === "cooling") renderCharts();
    if (state.page === "system") await loadSystem();
  }));

  /* ── Vollbild (Wunsch 19.09.2026) ──────────────────────────────────
     Die Kachel öffnet den Browser der PS5; dessen Leiste und Rahmen kann
     eine Seite nicht selbst entfernen. Auf der Konsole macht das seit
     17.12.2026 die App (webfull.c): die Quadrat-Taste wechselt an Ort und
     Stelle, der Knopf öffnet die Seite in der anderen Größe neu. Überall
     sonst bleibt die Vollbild-Schnittstelle des Browsers: Der Knopf
     erscheint nur, wenn der Browser sie anbietet, und verschwindet wieder,
     sobald er sie ablehnt.
     „Direkt im Vollbild starten": Browser erlauben Vollbild nur als Folge
     eines Klicks, nie beim Laden. Deshalb schaltet der ERSTE Druck
     irgendwo auf der Seite um; die gedrückte Schaltfläche tut trotzdem ihre
     Arbeit (nur lauschen, nichts abfangen). Wer „Vollbild beenden" drückt,
     schaltet das Automatische für die nächsten Starts ab. */
  /* Seit 05.11.2026 schaltet der erste Druck nur noch im Browser der PS5 selbst auf Vollbild (dort gibt es keine Taskleiste,
     die man brauchen könnte). Am PC und am Handy bleibt die Seite im normalen Fenster, bis jemand „Vollbild“ drückt; das
     merkt sich der Knopf für die nächsten Starts ("1"), „Vollbild beenden“ schaltet es wieder ab ("0"). */
  const fsIsConsole = /PlayStation/i.test(navigator.userAgent || "");
  const fsAutoWanted = () => {
    try {
      const v = localStorage.getItem(FULLSCREEN_KEY);
      return v === null ? fsIsConsole : v !== "0";
    } catch { return fsIsConsole; }
  };
  const fsAutoSave = (on) => {
    try { localStorage.setItem(FULLSCREEN_KEY, on ? "1" : "0"); } catch {}
  };
  /* A refusal is remembered for a week, not for good: it can have a passing
     cause, and a firmware update can change the answer. Only the explicit
     "Vollbild beenden" above is a permanent choice. */
  const FS_REFUSED_KEY = "ps5tm.fullscreenRefusedUntil";
  const fsRefusedRecently = () => {
    try { return Number(localStorage.getItem(FS_REFUSED_KEY)) > Date.now(); } catch { return false; }
  };
  const fsRememberRefusal = () => {
    try { localStorage.setItem(FS_REFUSED_KEY, String(Date.now() + 7 * 86400000)); } catch {}
  };
  const fsBtn = $("#fs-btn");
  /* Der Browser der Konsole, über die Kachel geöffnet: 1540 Punkte breit im Fenster, 1920 im Vollbild (gemessen 17.12.2026). */
  const tvBrowser = fsIsConsole && /^(127\.0\.0\.1|localhost)$/.test(location.hostname);
  if (fsBtn && tvBrowser) {
    const isFull = () => window.innerWidth >= 1800;
    const sync = () => {
      const on = isFull();
      document.documentElement.classList.toggle("tvfull", on);
      txt("#fs-text", on ? "Fenster" : "Vollbild");
      fsBtn.setAttribute("aria-pressed", on ? "true" : "false");
    };
    let opening = false;
    fsBtn.hidden = false;
    sync();
    window.addEventListener("resize", sync);
    fsBtn.addEventListener("click", async () => {
      if (opening) return;
      opening = true;
      try {
        await api("/api/v1/web-fullscreen", { method: "POST",
          body: JSON.stringify({ full: !isFull(), page: state.page, vollbild: !!bdOn }) });
      } catch (e) {
        toast(e.message, "error");
        if (e.code === "not_supported") fsBtn.hidden = true;      /* diese Firmware kann es nicht: kein Knopf, der nie wirkt */
      }
      setTimeout(() => { opening = false; }, 3000);      /* bis dahin hat die neue Seite diese abgelöst */
    });
  } else if (fsBtn) {
    const root = document.documentElement;
    const fsRequest = root.requestFullscreen || root.webkitRequestFullscreen || root.webkitRequestFullScreen;
    const fsExit = document.exitFullscreen || document.webkitExitFullscreen || document.webkitCancelFullScreen;
    const fsOn = () => !!(document.fullscreenElement || document.webkitFullscreenElement
      || document.webkitCurrentFullScreenElement);
    const allowed = document.fullscreenEnabled ?? document.webkitFullscreenEnabled ?? true;
    let refused = fsRefusedRecently();
    const refuse = () => {
      if (refused) return;           /* Promise und Fehlerereignis melden beide */
      refused = true;
      fsBtn.hidden = true;
      fsRememberRefusal();           /* sonst käme der Hinweis bei jedem Öffnen */
      toast("Der Browser der Konsole lässt kein Vollbild zu.", "error");
    };
    const sync = () => {
      const on = fsOn();
      txt("#fs-text", on ? "Vollbild beenden" : "Vollbild");
      fsBtn.setAttribute("aria-pressed", on ? "true" : "false");
    };
    const enter = () => {
      if (refused || fsOn()) return;
      try {
        const r = fsRequest.call(root);
        if (r && typeof r.catch === "function") r.catch(refuse);
      } catch (e) { refuse(); }
    };
    if (fsRequest && fsExit && allowed && !refused) {
      fsBtn.hidden = false;
      ["fullscreenchange", "webkitfullscreenchange"].forEach((ev) => document.addEventListener(ev, sync));
      ["fullscreenerror", "webkitfullscreenerror"].forEach((ev) => document.addEventListener(ev, refuse));

      /* Erster Druck irgendwo → Vollbild. Der Knopf selbst ist ausgenommen,
         sonst gingen zwei Anfragen hinaus (Einfang-Phase läuft vor ihm).
         Only a real click counts, no key press: Shift, Ctrl or Tab are no
         dependable permission in every browser, and a refusal of such a
         request used to switch the feature off for good. */
      const stopAuto = () => document.removeEventListener("click", autoClick, true);
      const autoClick = (e) => {
        if (!e.isTrusted || fsBtn.contains(e.target)) return;
        stopAuto();
        enter();
      };
      if (fsAutoWanted()) document.addEventListener("click", autoClick, true);

      fsBtn.addEventListener("click", () => {
        stopAuto();
        if (fsOn()) {
          fsAutoSave(false);
          try { fsExit.call(document); } catch (err) { /* bleibt im Vollbild, Knopf bleibt */ }
          return;
        }
        fsAutoSave(true);
        enter();
      });
    }
  }

  const chanrawConfirmedOnly = $("#chanraw-confirmed-only");
  state.chanrawConfirmedOnly = loadChanrawConfirmedOnly();
  if (chanrawConfirmedOnly) {
    chanrawConfirmedOnly.checked = state.chanrawConfirmedOnly;
    chanrawConfirmedOnly.addEventListener("change", async () => {
      state.chanrawConfirmedOnly = !!chanrawConfirmedOnly.checked;
      saveChanrawConfirmedOnly(state.chanrawConfirmedOnly);
      if (state.page === "system") await loadSystem();
    });
  }

  const logTailToggle = $("#log-tail-toggle");
  if (logTailToggle) {
    logTailToggle.addEventListener("click", () => {
      state.logTailOn = !state.logTailOn;
      logTailToggle.textContent = state.logTailOn
        ? "Live-Protokoll stoppen"
        : "Live-Protokoll starten";
      syncLogTail();
    });
  }

  const riskyRefresh = $("#risky-refresh");
  if (riskyRefresh)
    riskyRefresh.addEventListener("click", () => {
      loadRiskyTelemetry().catch((e) => toast(e.message, "error"));
    });

  const snapshotExport = $("#snapshot-export");
  if (snapshotExport) {
    snapshotExport.addEventListener("click", async () => {
      snapshotExport.disabled = true;
      const oldLabel = snapshotExport.textContent;
      snapshotExport.textContent = "Snapshot wird gesammelt …";
      try {
        const out = await buildSnapshotObject();

        const json = `${JSON.stringify(out, null, 2)}\n`;
        const blob = new Blob([json], { type: "application/json" });
        const url = URL.createObjectURL(blob);
        const stamp = new Date().toISOString().replace(/[:]/g, "-").replace(/\..+$/, "");
        Object.assign(document.createElement("a"), {
          href: url,
          download: `ps5tm-diagnose-snapshot-${stamp}.json`
        }).click();
        setTimeout(() => URL.revokeObjectURL(url), 2000);
        toast("Diagnose-Snapshot exportiert.");
      } catch (e) {
        toast(e.message || "Snapshot-Export fehlgeschlagen.", "error");
      } finally {
        snapshotExport.disabled = false;
        snapshotExport.textContent = oldLabel || "Diagnose-Snapshot exportieren";
      }
    });
  }

  const snapshotCompareFile = $("#snapshot-compare-file");
  const snapshotCompareRun = $("#snapshot-compare-run");
  const snapshotCompareClear = $("#snapshot-compare-clear");
  if (snapshotCompareRun) {
    snapshotCompareRun.addEventListener("click", async () => {
      try {
        const f = snapshotCompareFile && snapshotCompareFile.files && snapshotCompareFile.files[0];
        if (!f) {
          toast("Bitte zuerst eine Referenzdatei wählen.", "error");
          return;
        }
        const text = await f.text();
        const refSnap = JSON.parse(text);
        const curSnap = await buildSnapshotObject();
        renderSnapshotCompare(refSnap, curSnap);
        toast("Snapshot-Vergleich erstellt.");
      } catch (e) {
        toast(`Snapshot-Vergleich fehlgeschlagen: ${e.message || e}`, "error");
      }
    });
  }
  if (snapshotCompareClear) {
    snapshotCompareClear.addEventListener("click", () => {
      const host = $("#snapshot-compare-result");
      if (host) host.innerHTML = `<p class="muted">Kein Snapshot-Vergleich aktiv.</p>`;
    });
  }

  const riskyAutoToggle = $("#risky-auto-toggle");
  const riskyAutoInterval = $("#risky-auto-interval");
  state.riskyAutoOn = loadRiskyAutoOn();
  state.riskyAutoIntervalSec = loadRiskyAutoIntervalSec();
  if (riskyAutoInterval) riskyAutoInterval.value = String(state.riskyAutoIntervalSec);
  if (riskyAutoToggle) riskyAutoToggle.checked = state.riskyAutoOn;
  if (riskyAutoInterval) {
    riskyAutoInterval.addEventListener("change", () => {
      const v = Number(riskyAutoInterval.value);
      state.riskyAutoIntervalSec = [10, 15, 30, 60].includes(v) ? v : 15;
      saveRiskyAutoIntervalSec(state.riskyAutoIntervalSec);
      updateRiskyAutoState();
      restartRiskyAutoTimer();
    });
  }
  if (riskyAutoToggle) {
    riskyAutoToggle.addEventListener("change", () => {
      state.riskyAutoOn = !!riskyAutoToggle.checked;
      saveRiskyAutoOn(state.riskyAutoOn);
      updateRiskyAutoState();
      restartRiskyAutoTimer();
      if (state.riskyAutoOn && state.page === "system") {
        loadRiskyTelemetry({ silent: true }).catch(() => {});
      }
    });
  }
  restartRiskyAutoTimer();

  const monEnable = $("#mon-alert-enable");
  const monWarn = $("#mon-alert-warn");
  const monHot = $("#mon-alert-hot");
  const monFanMin = $("#mon-alert-fanmin");
  const monSave = $("#mon-alert-save");
  const monReset = $("#mon-alert-reset");
  const monPresetQuiet = $("#mon-alert-preset-quiet");
  const monPresetStandard = $("#mon-alert-preset-standard");
  const monPresetStrict = $("#mon-alert-preset-strict");
  const powerHistClear = $("#power-hist-clear");

  state.monitorAlertEnabled = loadMonitorBool(MON_ALERT_ENABLED_KEY, false);
  state.monitorWarnC = loadMonitorNum(MON_ALERT_WARN_C_KEY, 74, 55, 95);
  state.monitorHotC = loadMonitorNum(MON_ALERT_HOT_C_KEY, 79, 56, 98);
  state.monitorFanMinPct = loadMonitorNum(MON_ALERT_FAN_MIN_KEY, 28, 15, 95);

  if (monEnable) monEnable.checked = state.monitorAlertEnabled;
  if (monWarn) monWarn.value = String(state.monitorWarnC);
  if (monHot) monHot.value = String(state.monitorHotC);
  if (monFanMin) monFanMin.value = String(state.monitorFanMinPct);

  if (monEnable) {
    monEnable.addEventListener("change", () => {
      state.monitorAlertEnabled = !!monEnable.checked;
      saveMonitorBool(MON_ALERT_ENABLED_KEY, state.monitorAlertEnabled);
      state.monitorAlertLevel = null;
      renderMonitorAlert();
    });
  }

  if (monSave) {
    monSave.addEventListener("click", () => {
      const warnC = Math.max(55, Math.min(95, Math.round(Number(monWarn && monWarn.value) || 74)));
      const hotCBase = Math.max(56, Math.min(98, Math.round(Number(monHot && monHot.value) || 79)));
      const fanMin = Math.max(15, Math.min(95, Math.round(Number(monFanMin && monFanMin.value) || 28)));
      const hotC = Math.max(warnC + 1, hotCBase);

      state.monitorWarnC = warnC;
      state.monitorHotC = hotC;
      state.monitorFanMinPct = fanMin;

      if (monWarn) monWarn.value = String(state.monitorWarnC);
      if (monHot) monHot.value = String(state.monitorHotC);
      if (monFanMin) monFanMin.value = String(state.monitorFanMinPct);

      saveMonitorNum(MON_ALERT_WARN_C_KEY, state.monitorWarnC);
      saveMonitorNum(MON_ALERT_HOT_C_KEY, state.monitorHotC);
      saveMonitorNum(MON_ALERT_FAN_MIN_KEY, state.monitorFanMinPct);
      toast("Monitoring-Grenzwerte gespeichert.");
      state.monitorAlertLevel = null;
      renderMonitorAlert();
    });
  }

  const applyMonPreset = (preset, label) => {
    if (!preset) return;
    state.monitorWarnC = preset.warn_c;
    state.monitorHotC = Math.max(state.monitorWarnC + 1, preset.hot_c);
    state.monitorFanMinPct = preset.fan_min_pct;
    if (monWarn) monWarn.value = String(state.monitorWarnC);
    if (monHot) monHot.value = String(state.monitorHotC);
    if (monFanMin) monFanMin.value = String(state.monitorFanMinPct);
    saveMonitorNum(MON_ALERT_WARN_C_KEY, state.monitorWarnC);
    saveMonitorNum(MON_ALERT_HOT_C_KEY, state.monitorHotC);
    saveMonitorNum(MON_ALERT_FAN_MIN_KEY, state.monitorFanMinPct);
    state.monitorAlertLevel = null;
    renderMonitorAlert();
    toast(`Monitoring-Profil ${label} aktiviert.`);
  };

  if (monPresetQuiet)
    monPresetQuiet.addEventListener("click", () => applyMonPreset(MON_ALERT_PRESETS.quiet, "Leise"));
  if (monPresetStandard)
    monPresetStandard.addEventListener("click", () => applyMonPreset(MON_ALERT_PRESETS.standard, "Standard"));
  if (monPresetStrict)
    monPresetStrict.addEventListener("click", () => applyMonPreset(MON_ALERT_PRESETS.strict, "Streng"));

  if (monReset) {
    monReset.addEventListener("click", () => {
      state.monitorAlertEvents.length = 0;
      state.monitorAlertLevel = null;
      renderMonitorAlert();
      toast("Monitoring-Verlauf zurückgesetzt.");
    });
  }

  if (powerHistClear) {
    powerHistClear.addEventListener("click", () => {
      state.powerHist.length = 0;
      renderPowerHistory();
      toast("Power-Telemetrie-Verlauf zurückgesetzt.");
    });
  }

  renderMonitorAlert();
  renderPowerHistory();

  wireTooltip("#host-temp", "#cross-temp", "#tip-temp", (r) => `
    <b>${new Date(r.t).toLocaleTimeString(LOCALE)}</b>
    <u><i style="background:var(--s1)"></i>CPU ${r.cpu ?? "--"} °C</u>
    <u><i style="background:var(--s2)"></i>Hauptchip ${r.soc ?? "--"} °C</u>${r.gpu != null ? `
    <u><i style="background:var(--s4)"></i>Grafik ${r.gpu} °C</u>` : ""}`);

  wireTooltip("#host-fan", "#cross-fan", "#tip-fan", (r) => `
    <b>${new Date(r.t).toLocaleTimeString(LOCALE)}</b>
    <u><i style="background:var(--s3)"></i>Lüfter ${r.fan ?? "--"} %</u>`);

  /* ── Start ──────────────────────────────────────────────────────── */

  fanMotionApply();

  /* Dateiauswahl: Das Feld des Browsers schreibt seine Texte („Choose File“, „No file chosen“) in der Sprache des Browsers, und der
     alte Browser der Konsole zeichnet es eckig. Darum bleibt es unsichtbar im Dokument, und ein eigener runder Knopf mit eigenem Text
     öffnet es. Wird sein Wert von der Seite zurückgesetzt, springt der Text mit zurück. Versteckte Felder (hidden) bleiben, wie sie sind. */
  const enhanceFileInputs = () => {
    const valueDesc = Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value");
    $$("input[type=file]").forEach((inp) => {
      if (inp.hidden || inp.dataset.pick) return;
      inp.dataset.pick = "1";
      const wrap = document.createElement("span");
      wrap.className = "file-pick";
      const btn = document.createElement("button");
      btn.type = "button"; btn.className = "btn ghost file-btn";
      btn.textContent = inp.multiple ? "Dateien auswählen" : "Datei auswählen";
      const name = document.createElement("span");
      name.className = "file-name";
      const sync = () => {
        const n = inp.files ? inp.files.length : 0;
        name.textContent = n === 0 ? "Keine Datei ausgewählt." : n === 1 ? inp.files[0].name : `${n} Dateien ausgewählt`;
        name.title = n === 1 ? inp.files[0].name : "";
      };
      btn.addEventListener("click", () => inp.click());
      inp.addEventListener("change", sync);
      if (valueDesc && valueDesc.set) {
        Object.defineProperty(inp, "value", {
          configurable: true,
          get() { return valueDesc.get.call(this); },
          set(v) { valueDesc.set.call(this, v); sync(); }
        });
      }
      inp.classList.add("file-native");
      inp.tabIndex = -1;
      inp.setAttribute("aria-hidden", "true");
      wrap.append(btn, name);
      inp.insertAdjacentElement("afterend", wrap);
      sync();
    });
  };
  enhanceFileInputs();
  refresh();
  loadConfigUntilOk();
  loadSystem();
  loadHistory();
  loadRules();

  /* Verkettet statt starr im Takt.
   *
   * `setInterval` startet jede Sekunde einen neuen Durchgang, ganz gleich ob
   * der vorige fertig ist. Hängt die Verbindung, stapeln sich die offenen
   * Abfragen, und weil jede für sich noch wartet, wird der Fehlerzweig nie
   * erreicht — die Ampel blieb grün. Ein Durchgang zur Zeit: dauert einer
   * länger als eine Sekunde, wird der nächste Takt einfach ausgelassen. */
  const pollBusy = { status: false, system: false };
  const pollStatus = () => {
    if (pollBusy.status) return;
    pollBusy.status = true;
    refresh().finally(() => { pollBusy.status = false; });
  };
  const pollSystem = () => {
    if (pollBusy.system) return;
    pollBusy.system = true;
    loadSystem().finally(() => { pollBusy.system = false; });
  };

  /* ── Nachtmodus und Lüfter-Selbsttest (fan.c, 17.10.2026) ─────────────────────────────────────────────── */

  /* Nachtmodus: zwischen zwei Uhrzeiten gilt das Nachtziel (control.night_active im Status). Die Uhrzeit ist die des Geräts,
     auf dem die Seite offen ist; die Konsole kennt keine Zeitzone und bekommt den Versatz beim Speichern mit. */
  const minToHHMM = (m) => `${String(Math.floor(m / 60) % 24).padStart(2, "0")}:${String(m % 60).padStart(2, "0")}`;
  const hhmmToMin = (v) => {
    const m = /^(\d{1,2}):(\d{2})$/.exec(String(v || ""));
    if (!m) return NaN;
    const h = Number(m[1]), mi = Number(m[2]);
    return h > 23 || mi > 59 ? NaN : h * 60 + mi;
  };
  const localTzOffsetMin = () => -new Date().getTimezoneOffset();     /* Minuten östlich von UTC */
  let nightDirty = false;
  let nightTzSent = false;

  const nightFill = () => {
    const c = state.cfg;
    if (!c || !$("#night-on")) return;
    if (!nightDirty) {
      $("#night-on").checked = !!c.night_enabled;
      $("#night-from").value = minToHHMM(Number.isFinite(c.night_start_min) ? c.night_start_min : 1380);
      $("#night-to").value = minToHHMM(Number.isFinite(c.night_end_min) ? c.night_end_min : 420);
      $("#night-target").value = Number.isFinite(c.night_target_c) ? c.night_target_c : 75;
    }
    /* Sommer-/Winterzeit: stimmt der gespeicherte Versatz nicht mehr mit diesem Gerät überein, wird er still nachgezogen. */
    if (c.night_enabled && !nightTzSent && Number.isFinite(c.night_tz_offset_min) && c.night_tz_offset_min !== localTzOffsetMin()) {
      nightTzSent = true;
      api("/api/v1/config", { method: "PUT", body: JSON.stringify({ night_tz_offset_min: localTzOffsetMin() }) })
        .then(() => loadConfig()).catch(() => {});
    }
    nightRender(state.status);
  };

  const nightRender = (s) => {
    const note = $("#night-note");
    const c = state.cfg;
    if (!note || !c) return;
    const from = minToHHMM(c.night_start_min), to = minToHHMM(c.night_end_min);
    let t;
    if (!c.night_enabled) t = "Aus. Der Lüfter richtet sich immer nach der Zieltemperatur.";
    else if (c.night_start_min === c.night_end_min) t = "Beginn und Ende sind gleich – der Nachtmodus wird nie aktiv.";
    else if (s && s.control && s.control.night_active) t = `Aktiv: jetzt gilt das Nachtziel ${c.night_target_c} °C, bis ${to} Uhr.`;
    else t = `Nicht aktiv. Beginnt um ${from} Uhr mit dem Nachtziel ${c.night_target_c} °C.`;
    if (note.textContent !== t) note.textContent = t;
  };

  const nightSave = async () => {
    if (!needCfg()) return;
    const from = hhmmToMin($("#night-from").value), to = hhmmToMin($("#night-to").value);
    const tgt = Math.round(Number($("#night-target").value));
    if (!Number.isFinite(from) || !Number.isFinite(to)) { toast("Bitte beide Uhrzeiten eintragen.", "error"); return; }
    const lo = state.cfg.target_min_c ?? 50, hi = state.cfg.target_max_c ?? 91;
    if (!Number.isFinite(tgt) || tgt < lo || tgt > hi) { toast(`Das Nachtziel muss zwischen ${lo} und ${hi} °C liegen.`, "error"); return; }
    try {
      await saveConfig({ night_enabled: $("#night-on").checked ? 1 : 0, night_start_min: from, night_end_min: to,
                         night_target_c: tgt, night_tz_offset_min: localTzOffsetMin() }, "Nachtmodus gespeichert.");
      nightDirty = false;
      nightTzSent = true;
      nightFill();
    } catch (e) { toast(e.message, "error"); }
  };

  ["#night-on", "#night-from", "#night-to", "#night-target"].forEach((sel) => {
    const el = $(sel);
    if (el) el.addEventListener("input", () => { nightDirty = true; });
  });
  if ($("#night-save")) $("#night-save").addEventListener("click", nightSave);

  /* Übertemperaturschutz (02.12.2026): die Einstellungen stehen in der Karte #oh-card, der Zustand kommt aus control.overheat (fanguard.c).
     Der Banner oben erscheint, sobald der Schutz zählt, und wird rot für die letzten zehn Sekunden. */
  let ohDirty = false;

  const ohFill = () => {
    const c = state.cfg;
    const card = $("#oh-card");
    if (!c || !card) return;
    card.hidden = c.overheat_shutdown === undefined;     /* eine ältere App kennt ihn nicht */
    if (card.hidden) return;
    const lim = (id, lo, hi) => { const e = $(id); if (e) { e.min = lo; e.max = hi; } };
    lim("#oh-fast-c", c.overheat_fast_min_c ?? 90, c.overheat_fast_max_c ?? 100);
    lim("#oh-fast-s", c.overheat_fast_min_s ?? 10, c.overheat_fast_max_s ?? 60);
    lim("#oh-slow-c", c.overheat_slow_min_c ?? 80, c.overheat_slow_max_c ?? 90);
    lim("#oh-slow-min", c.overheat_slow_min_min ?? 1, c.overheat_slow_max_min ?? 30);
    if (!ohDirty) {
      $("#oh-on").checked = !!c.overheat_shutdown;
      $("#oh-fast-c").value = c.overheat_fast_c ?? 95;
      $("#oh-fast-s").value = c.overheat_fast_s ?? 15;
      $("#oh-slow-c").value = c.overheat_slow_c ?? 85;
      $("#oh-slow-min").value = c.overheat_slow_min ?? 5;
    }
    ohRender(state.status);
  };

  const ohRender = (s) => {
    const c = state.cfg;
    const oh = s && s.control ? s.control.overheat : null;
    const banner = $("#oh-banner");
    if (banner) {
      const st = oh && oh.enabled ? oh.state : 0;
      banner.classList.toggle("is-hidden", st < 1);
      if (st >= 1) {
        banner.classList.toggle("hot", st >= 2);
        const left = Math.max(0, oh.left_s);
        const t = st >= 3 ? "Die Konsole wird jetzt ausgeschaltet."
          : st === 2 ? `Die Konsole wird in ${left} s ausgeschaltet (heißester Sensor ${oh.hot_c} °C).`
          : left < 60 ? `Zu heiß: ${oh.hot_c} °C. Ohne Abkühlung wird die Konsole in ${left} s ausgeschaltet.`
          : `Zu heiß: ${oh.hot_c} °C. Ohne Abkühlung wird die Konsole in ${Math.ceil(left / 60)} Min. ausgeschaltet.`;
        if ($("#oh-banner-text").textContent !== t) $("#oh-banner-text").textContent = t;
      }
    }
    const note = $("#oh-note");
    if (!note || !c || c.overheat_shutdown === undefined) return;
    const t = c.overheat_shutdown
      ? `Ein. Schnell: ab ${c.overheat_fast_c} °C für ${c.overheat_fast_s} s. Langsam: ab ${c.overheat_slow_c} °C für ${c.overheat_slow_min} Min., wenn der Lüfter schon voll läuft.`
      : "Aus. Die App schaltet die Konsole nie von selbst aus.";
    if (note.textContent !== t) note.textContent = t;
    /* the last shutdown is a sentence of its own, so that it finds its translation (the dictionary reads one text at a time) */
    const lastEl = $("#oh-last");
    if (lastEl) {
      const last = oh && oh.last;
      let l = "";
      if (last) {
        const when = last.at_ms > 1.6e12 ? new Date(last.at_ms).toLocaleString(LOCALE) : "";
        const slow = last.rule === 2;
        l = when
          ? (slow ? `Zuletzt hat der Schutz die Konsole am ${when} ausgeschaltet: ${last.hot_c} °C (langsame Regel).`
                  : `Zuletzt hat der Schutz die Konsole am ${when} ausgeschaltet: ${last.hot_c} °C (schnelle Regel).`)
          : (slow ? `Zuletzt hat der Schutz die Konsole ausgeschaltet: ${last.hot_c} °C (langsame Regel).`
                  : `Zuletzt hat der Schutz die Konsole ausgeschaltet: ${last.hot_c} °C (schnelle Regel).`);
      }
      lastEl.hidden = !l;
      if (lastEl.textContent !== l) lastEl.textContent = l;
    }
  };

  const ohSave = async () => {
    if (!needCfg()) return;
    const c = state.cfg;
    const num = (id) => Math.round(Number($(id).value));
    const v = { fc: num("#oh-fast-c"), fs: num("#oh-fast-s"), sc: num("#oh-slow-c"), sm: num("#oh-slow-min") };
    const bad = (x, lo, hi) => !Number.isFinite(x) || x < lo || x > hi;
    let lo = c.overheat_fast_min_c ?? 90, hi = c.overheat_fast_max_c ?? 100;
    if (bad(v.fc, lo, hi)) { toast(`Die schnelle Temperatur muss zwischen ${lo} und ${hi} °C liegen.`, "error"); return; }
    lo = c.overheat_fast_min_s ?? 10; hi = c.overheat_fast_max_s ?? 60;
    if (bad(v.fs, lo, hi)) { toast(`Die schnelle Zeit muss zwischen ${lo} und ${hi} Sekunden liegen.`, "error"); return; }
    lo = c.overheat_slow_min_c ?? 80; hi = c.overheat_slow_max_c ?? 90;
    if (bad(v.sc, lo, hi)) { toast(`Die langsame Temperatur muss zwischen ${lo} und ${hi} °C liegen.`, "error"); return; }
    lo = c.overheat_slow_min_min ?? 1; hi = c.overheat_slow_max_min ?? 30;
    if (bad(v.sm, lo, hi)) { toast(`Die langsame Zeit muss zwischen ${lo} und ${hi} Minuten liegen.`, "error"); return; }
    const on = $("#oh-on").checked;
    try {
      await saveConfig({ overheat_shutdown: on ? 1 : 0, overheat_fast_c: v.fc, overheat_fast_s: v.fs, overheat_slow_c: v.sc, overheat_slow_min: v.sm },
                       on ? "Übertemperaturschutz gespeichert – er ist eingeschaltet." : "Übertemperaturschutz gespeichert – er ist ausgeschaltet.");
      ohDirty = false;
      ohFill();
    } catch (e) { toast(e.message, "error"); }
  };

  ["#oh-on", "#oh-fast-c", "#oh-fast-s", "#oh-slow-c", "#oh-slow-min"].forEach((sel) => {
    const el = $(sel);
    if (el) el.addEventListener("input", () => { ohDirty = true; });
  });
  if ($("#oh-save")) $("#oh-save").addEventListener("click", ohSave);

  /* Lüfterkurve (16.11.2026): GET /api/v1/fan/curve gibt die Punkte der Kurve und die Temperatur von jetzt; die Karte zeichnet sie. */
  const fcSvgNs = "http://www.w3.org/2000/svg";
  const fcLoad = async () => {
    const svg = $("#fc-svg");
    if (!svg) return;
    let c;
    try { c = await api("/api/v1/fan/curve"); } catch { return; }
    const pts = c.points || [];
    if (pts.length < 2) return;
    /* Am Handy wird das Bild (720 Einheiten breit) etwa auf die Hälfte verkleinert, die Schrift mit: 11 Einheiten waren 5–6 px
       (Prüfrunde 08.12.2026, B-4). Schmal bekommt sie größere Einheiten und die Prozentspalte mehr Platz. */
    const small = svg.getBoundingClientRect().width < 480;
    svg.classList.toggle("fc-small", small);
    const X0 = small ? 84 : 46, X1 = 700, Y0 = 206, Y1 = 12;           /* the plot, in picture units */
    const t0 = pts[0].c, t1 = pts[pts.length - 1].c;
    const px = (t) => X0 + (X1 - X0) * (t - t0) / Math.max(1, t1 - t0);
    const py = (p) => Y0 - (Y0 - Y1) * Math.max(0, Math.min(100, p)) / 100;
    const grid = $("#fc-grid");
    const tx = px(c.target_c), sx = px(c.safety_c);
    const k = small ? 2 : 1, ly = small ? 232 : 226;                  /* font scale and baseline of the labels under the plot */
    const gridKey = `${t0}-${t1}-${k}-${Math.round(tx)}-${Math.round(sx)}`;
    let g = "";
    for (let p = 0; p <= 100; p += 25) g += `<path d="M${X0} ${py(p).toFixed(1)}H${X1}" class="fc-g"></path><text class="fc-ax" data-no-i18n x="${X0 - 6}" y="${(py(p) + (small ? 8 : 4)).toFixed(1)}" text-anchor="end">${p} %</text>`;
    for (let t = Math.ceil(t0 / 10) * 10; t <= t1; t += 10) {
      const x = px(t);
      /* a degree mark under „Ziel“ or „Notfallgrenze“ (end-anchored at its line) is left out: the two ran into each other */
      if (Math.abs(x - tx) < 42 * k || (x > sx - 120 * k && x < sx + 16 * k)) continue;
      g += `<text class="fc-ax" data-no-i18n x="${x.toFixed(1)}" y="${small ? ly : Y0 + 16}" text-anchor="middle">${t}°</text>`;
    }
    if (grid.dataset.k !== gridKey) { grid.dataset.k = gridKey; grid.innerHTML = g; }      /* the grid only when the range moved: not every 5 s (the translator watches every change) */
    const drawn = pts.filter((p) => p.pct > 0);                       /* where nothing is asked for there is no curve: the console runs by itself */
    if (drawn.length < 2) return;
    const d = drawn.map((p, i) => `${i ? "L" : "M"}${px(p.c).toFixed(1)} ${py(p.pct).toFixed(1)}`).join("");
    $("#fc-line").setAttribute("d", d);
    $("#fc-area").setAttribute("d", `${d}L${px(drawn[drawn.length - 1].c).toFixed(1)} ${Y0}L${px(drawn[0].c).toFixed(1)} ${Y0}Z`);
    const tl = $("#fc-target"), sl = $("#fc-safety");
    tl.setAttribute("x1", tx); tl.setAttribute("x2", tx);
    sl.setAttribute("x1", sx); sl.setAttribute("x2", sx);
    const lt = $("#fc-lbl-target"), ls = $("#fc-lbl-safety");
    lt.setAttribute("x", tx); lt.setAttribute("y", ly); lt.setAttribute("text-anchor", "middle");
    const ltText = `Ziel ${c.target_c} °C`;                            /* with the degrees: “Ziel” alone is the place a job writes to (es, it have two words) */
    if (lt.dataset.t !== ltText) { lt.dataset.t = ltText; lt.textContent = ltText; }      /* only when it changed: the translator has put its own words there */
    ls.setAttribute("x", sx); ls.setAttribute("y", ly); ls.setAttribute("text-anchor", "end");
    const now = c.now_c10 >= 0 ? c.now_c10 / 10 : null;
    const dot = $("#fc-now");
    let curveAt = null;
    if (now !== null && now >= t0 && now <= t1) {
      const lo = pts.filter((p) => p.c <= now).pop() || pts[0];
      const hi = pts.find((p) => p.c >= now) || pts[pts.length - 1];
      curveAt = lo.c === hi.c ? lo.pct : lo.pct + (hi.pct - lo.pct) * (now - lo.c) / (hi.c - lo.c);
      dot.setAttribute("cx", px(now).toFixed(1)); dot.setAttribute("cy", py(curveAt).toFixed(1));
    } else { dot.setAttribute("cx", -20); dot.setAttribute("cy", -20); }
    const parts = [];
    if (now !== null) parts.push(`<span data-no-i18n>${now.toLocaleString(LOCALE, { minimumFractionDigits: 1, maximumFractionDigits: 1 })} °C</span>`);
    if (c.now_fan_pct >= 0) parts.push(`<span>Lüfter</span> <span data-no-i18n>${c.now_fan_pct} %</span>`);
    if (curveAt !== null) parts.push(`<span>Kurve</span> <span data-no-i18n>${Math.round(curveAt)} %</span>`);
    const note = $("#fc-note");
    const sig = c.automatic ? parts.join(" · ") : "off";
    if (note && note.dataset.sig !== sig) {                              /* only touched when the text changes, so the translator is not run every 5 s */
      note.dataset.sig = sig;
      note.innerHTML = c.automatic ? sig : "<span>Automatik aus: Die Konsole regelt selbst, die Kurve gilt nicht.</span>";
    }
  };
  const fcSave = async () => {
    const b = $("#fc-trace-save");
    if (b) b.disabled = true;
    try {
      const r = await api("/api/v1/fan/trace/save", { method: "POST", body: "{}" });
      toast(r.message || "Regelaufzeichnung gespeichert.");
    } catch (e) { toast(e.message, "error"); }
    if (b) b.disabled = false;
  };
  if ($("#fc-trace-save")) $("#fc-trace-save").addEventListener("click", fcSave);
  if (state.page === "cooling") fcLoad();

  /* Lüfter-Selbsttest: der Knopf startet ihn oder bricht den laufenden ab; die Seite fragt jede Sekunde nach, solange er läuft. */
  const fanTest = { timer: 0, last: null };
  const ftRunning = (r) => !!r && (r.state === "requested" || r.state === "running");

  const ftRender = (r) => {
    const body = $("#fan-test-body"), go = $("#fan-test-go");
    if (!body || !go) return;
    const running = ftRunning(r);
    go.textContent = running ? "Test abbrechen" : "Lüfter jetzt testen";
    if (!r || r.state === "idle") { body.hidden = true; return; }
    body.hidden = false;
    const smp = Array.isArray(r.samples) ? r.samples : [];
    const lastV = smp.length ? smp[smp.length - 1] : r.baseline_pct;
    let tag = "warn", line = "";
    if (r.state === "requested") { line = "Der Test beginnt …"; }
    else if (r.state === "running") {
      line = `Test läuft: ${r.elapsed_s} s von höchstens ${r.limit_s} s · Drehzahl jetzt ${lastV} % (Start ${r.baseline_pct} %)`;
    } else if (r.verdict === "responds") {
      tag = "ok";
      line = `Der Lüfter reagiert: Drehzahl von ${r.baseline_pct} % auf ${r.peak_pct} % in ${r.elapsed_s} s.`;
    } else if (r.verdict === "no_response") {
      tag = "hot";
      line = `Der Lüfter reagiert nicht: höchstens ${r.peak_pct} % (Start ${r.baseline_pct} %) nach ${r.elapsed_s} s.`;
    } else if (r.verdict === "aborted") {
      line = `Abgebrochen: ${r.why}`;
    } else {
      line = `Nicht möglich: ${r.why}`;
    }
    const label = tag === "ok" ? "OK" : tag === "hot" ? "ROT" : "GELB";
    $("#fan-test-state").innerHTML = `<i class="reason-tag ${tag}">${label}</i> ${esc(line)}`;

    /* Verlauf der Drehzahl als kleine Linie */
    const path = $("#fan-test-path");
    if (path) {
      const top = Math.max(40, ...smp, r.peak_pct || 0);
      const span = Math.max(smp.length, 12) - 1;
      path.setAttribute("d", smp.map((v, i) => `${i ? "L" : "M"}${(i * 280 / span).toFixed(1)},${(46 - (v / top) * 44).toFixed(1)}`).join(" "));
    }
    /* Zwei getrennte Zeilen statt eines angehängten Satzes: Übersetzt wird immer ein ganzer Text. */
    let meta = "", hint = "";
    if (r.state === "finished" && r.verdict !== "not_possible") {
      meta = `Schwelle während des Tests: ${r.threshold_c} °C bei ${r.hottest_c} °C`;
      if (r.verdict === "no_response")
        hint = "Mögliche Ursachen: Die Firmware beachtet die Schwelle nicht, kstuff ist nicht geladen oder die Lüftersteuerung ist nicht verfügbar.";
    }
    const m = $("#fan-test-meta"), h = $("#fan-test-hint");
    if (m && m.textContent !== meta) m.textContent = meta;
    if (h && h.textContent !== hint) h.textContent = hint;
  };

  const ftPoll = async () => {
    clearTimeout(fanTest.timer);
    fanTest.timer = 0;
    let r = null;
    try { r = await api("/api/v1/fan/selftest"); } catch { r = null; }
    /* eine verlorene Antwort mitten im Test: den letzten Stand behalten und gleich noch einmal fragen (höchstens fünfmal hintereinander) */
    if (r === null && ftRunning(fanTest.last) && (fanTest.lost = (fanTest.lost || 0) + 1) <= 5) { fanTest.timer = setTimeout(ftPoll, 1000); return; }
    fanTest.lost = 0;
    fanTest.last = r;
    ftRender(r);
    if (ftRunning(r)) fanTest.timer = setTimeout(ftPoll, 1000);
  };

  if ($("#fan-test-go")) $("#fan-test-go").addEventListener("click", async () => {
    const go = $("#fan-test-go");
    go.disabled = true;
    try {
      await api("/api/v1/fan/selftest", { method: "POST", body: JSON.stringify({ action: ftRunning(fanTest.last) ? "abort" : "start" }) });
    } catch (e) {
      toast(e.message, "error");
    } finally {
      go.disabled = false;
    }
    ftPoll();
  });
  ftPoll();

  /* Beim Scrollen ruht das Nachzeichnen (PS5-Browser: Zeichnen und Scrollen teilen sich die CPU). Läuft ein Beat in ein Scrollen,
     fällt er aus; 250 ms nach dem letzten Scroll-Schritt wird der Status sofort nachgeholt. */
  let scrolling = false, scrollTimer = 0, scrollSkipped = false;
  addEventListener("scroll", () => {
    scrolling = true;
    clearTimeout(scrollTimer);
    scrollTimer = setTimeout(() => { scrolling = false; if (scrollSkipped) { scrollSkipped = false; pollStatus(); } }, 250);
  }, { passive: true, capture: true });

  /* Scroll-Test (Expertenmodus, Seite System, 10.11.2026): Die Schalter setzen je eine Klasse perf-… an <html> (style.css); sie werden nicht gemerkt.
     Die Messung des Scrollens (unten) schreibt die eingeschalteten Schalter in ihre Zeile. */
  const PERF_KEYS = ["round", "shadow", "grad", "img", "anim", "contain", "cardround", "cardglow", "btnround", "coverclip"];
  const PERF_CODE = { round: "r", shadow: "s", grad: "g", img: "i", anim: "a", contain: "c", cardround: "R", cardglow: "S", btnround: "B", coverclip: "C" };   /* ein Buchstabe je Schalter in der Zeile „scroll …“ */
  const perfFlags = () => PERF_KEYS.filter((k) => document.documentElement.classList.contains("perf-" + k)).map((k) => PERF_CODE[k]).join("") || "none";
  let perfAutoOn = false;                               /* der automatische Durchlauf scrollt selbst: die Messung beim Scrollen (unten) schweigt dann */
  (() => {
    /* nicht gemerkt: nach einem Neuladen ist alles wieder an, ein vergessener Schalter kann nichts dauerhaft verstecken */
    try { localStorage.removeItem("perfLab"); } catch (e) { /* egal */ }
    document.querySelectorAll("input[data-perf]").forEach((box) => {
      box.addEventListener("change", () => document.documentElement.classList.toggle("perf-" + box.dataset.perf, box.checked));
    });
  })();

  /* Automatischer Durchlauf (11.11.2026, Knopf auf der Karte): Die Seite „Spiele“ scrollt selbst (hin und her, mit gleichbleibender Geschwindigkeit,
     je Einstellung 7 Sekunden), und je Bild wird der Abstand zum vorigen gemessen (requestAnimationFrame). Reihenfolge: ein Vorlauf (nicht gewertet:
     Bilder laden und entpacken sich dabei), alles an, je ein Schalter aus (seit dem 11.11. nachmittags auch die vier feineren für die Spielkarten und
     alle vier zusammen), am Ende noch einmal alles an als Kontrolllauf. Danach stehen die Schalter wie vorher, die Seite ist wieder die, auf der der
     Knopf war, und die Werte stehen auf der Karte und (eine Kopfzeile und vier mit je bis zu vier Messungen, unter der Grenze von 10 Zeilen je Minute) im
     Protokoll als „scrollauto v2 …“: je Messung „Schlüssel Mittel p95 größter langsam“. Skripte scrollen nicht ganz wie der Controller; verglichen
     werden aber nur die Einstellungen untereinander. */
  (() => {
    const btn = $("#perf-auto-btn"), stateEl = $("#perf-auto-state"), out = $("#perf-auto-out"), note = $("#perf-auto-note");
    if (!btn || !stateEl || !out || !note) return;
    const html = document.documentElement;
    const ORDER = ["none", "round", "shadow", "grad", "img", "anim", "contain", "cardround", "cardglow", "btnround", "coverclip", "cards", "none"];
    const NAME = { none: "Alles an", round: "Rundungen aus", shadow: "Schatten aus", grad: "Verläufe aus", img: "Bilder aus", anim: "Übergänge aus", contain: "Karten nicht einzeln zeichnen aus",
                   cardround: "Kartenrundung aus", cardglow: "Kartenschein aus", btnround: "Knopfrundung aus", coverclip: "Beschneiden der Karte aus", cards: "Karten: alles aus" };
    const SETS = { cards: ["cardround", "cardglow", "btnround", "coverclip"] };     /* ein Schritt, der mehrere Schalter zusammen abschaltet; sonst genau der eine */
    const PASS_MS = 7000, SPEED = 1800, SKIP = 5;       /* ms je Durchgang, Pixel je Sekunde, die ersten Bilder eines Durchgangs zählen nicht */
    let running = false, stop = false;
    const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
    const setOnly = (k) => { const on = SETS[k] || [k]; PERF_KEYS.forEach((x) => html.classList.toggle("perf-" + x, on.includes(x))); };   /* null und „none“: alles an */
    const num = (x, d) => (+x.toFixed(d)).toLocaleString(LOCALE);
    const pass = () => new Promise((resolve) => {
      const frames = [];
      let t0 = 0, last = 0;
      const L = Math.max(1, Math.min(html.scrollHeight - innerHeight, 9000));
      const step = (ts) => {
        if (stop) return resolve(frames);
        if (!t0) t0 = ts;
        const el = ts - t0;
        if (last) frames.push(ts - last);
        last = ts;
        if (el >= PASS_MS) return resolve(frames);
        const p = ((el / 1000) * SPEED) % (2 * L);
        window.scrollTo(0, p < L ? p : 2 * L - p);
        requestAnimationFrame(step);
      };
      requestAnimationFrame(step);
    });
    const stats = (f) => {
      const a = f.slice(SKIP).sort((x, y) => x - y);
      if (a.length < 20) return null;
      return { n: a.length, avg: a.reduce((s, x) => s + x, 0) / a.length, p95: a[Math.floor(a.length * 0.95)], max: a[a.length - 1], slow: a.filter((x) => x > 50).length };
    };
    /* gibt das Versprechen der Anfrage zurück: die Zeilen werden nacheinander gesendet und kommen so in der richtigen Reihenfolge an */
    const report = (line) => {
      try { return fetch("/api/v1/log/client", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ msg: line, where: "perf" }) }).catch(() => {}); } catch (e) { return Promise.resolve(); }
    };
    const run = async () => {
      running = true; stop = false; perfAutoOn = true;
      const before = PERF_KEYS.filter((k) => html.classList.contains("perf-" + k));
      const page0 = state.page;
      const res = [];
      btn.textContent = "Abbrechen";
      out.classList.add("is-hidden"); note.classList.add("is-hidden"); out.innerHTML = "";
      stateEl.textContent = "Vorlauf …";
      try {
        const games = $('.tab[data-page="games"]');
        if (!games) throw new Error("no games tab");
        games.click();
        let cards = 0;
        for (let i = 0; i < 40 && !stop; i++) {            /* bis zu 10 s warten, bis die Liste da ist */
          cards = document.querySelectorAll("#page-games .gm-card").length;
          if (cards >= 4 && html.scrollHeight > innerHeight * 1.5) break;     /* die kompakte Ansicht ist nur etwa dreimal so hoch wie das Fenster */
          await sleep(250);
        }
        if (stop) { stateEl.textContent = "Abgebrochen."; }
        else if (cards < 4 || html.scrollHeight <= innerHeight * 1.5) {
          stateEl.textContent = "Die Spieleliste ist noch leer. Bitte erst die Seite „Spiele“ laden lassen und noch einmal messen.";
          await report(`scrollauto skip cards ${cards} height ${html.scrollHeight} win ${innerWidth}x${innerHeight} view ${html.getAttribute("data-gmview") === "compact" ? "compact" : "classic"}`);   /* damit sich aus dem Protokoll ablesen lässt, warum */
        }
        else {
          /* Erst warten, bis alle Titelbilder geladen und umgewandelt sind (Schlange leer, eine Sekunde Ruhe, höchstens 40 s): sonst fällt diese Arbeit
             in die ersten Messungen und verfälscht sie (Messung 5: 47 ms im ersten Schritt). */
          gmSharpen();
          for (let i = 0, quiet = 0; i < 160 && !stop && quiet < 4; i++) {
            const imgs = [...document.querySelectorAll("#page-games .gm-cover img")];
            imgs.forEach((x) => { if (x.loading === "lazy") x.loading = "eager"; });
            if (imgs.every((x) => x.complete) && !gmConvQueue.length && !gmConvTimer) quiet++; else quiet = 0;
            await sleep(250);
          }
          setOnly(null); await sleep(300); await pass();   /* Vorlauf */
          for (let i = 0; i < ORDER.length && !stop; i++) {
            const k = ORDER[i];
            stateEl.textContent = `Messung ${i + 1} von ${ORDER.length}: ${NAME[k]}`;
            setOnly(k); await sleep(400);
            const s = stats(await pass());
            if (s && !stop) res.push({ k: i === ORDER.length - 1 ? "none2" : k, name: i === ORDER.length - 1 ? "Alles an (Kontrolllauf)" : NAME[k], s });
          }
          stateEl.textContent = stop ? "Abgebrochen." : "Fertig.";
          if (res.length) {
            const card0 = document.querySelector("#page-games .gm-card");   /* Ansicht, Fenster und Kartenhöhe: damit eindeutig ist, was gemessen wurde (große oder kompakte Ansicht) */
            await report(`scrollauto info ps5 ${html.classList.contains("ps5") ? 1 : 0} view ${html.getAttribute("data-gmview") === "compact" ? "compact" : "classic"} win ${innerWidth}x${innerHeight} dpr ${window.devicePixelRatio || 1} card ${card0 ? Math.round(card0.getBoundingClientRect().height) : 0} nodes ${document.querySelectorAll("*").length} cards ${cards} height ${html.scrollHeight} speed ${SPEED} pass ${PASS_MS}`);
            /* je Messung „Schlüssel Mittel p95 größter langsam“, vier je Zeile (die Route nimmt nur 150 Zeichen und 10 Zeilen je Minute) */
            const one = (r) => `${r.k} ${num(r.s.avg, 1).replace(",", ".")} ${num(r.s.p95, 0)} ${num(r.s.max, 0)} ${r.s.slow}`;
            for (let i = 0; i < res.length; i += 4) await report(`scrollauto v2 ${res.slice(i, i + 4).map(one).join(", ")}`);
          }
        }
      } catch (e) {
        stateEl.textContent = "Abgebrochen.";
      }
      try {                                               /* was auch geschieht: Knopf und Messung beim Handscrollen kommen wieder */
        setOnly(null);
        before.forEach((k) => html.classList.add("perf-" + k));
        $$("input[data-perf]").forEach((b) => { b.checked = before.includes(b.dataset.perf); });
        const back = $('.tab[data-page="' + page0 + '"]');
        if (back && state.page !== page0) back.click();
        else window.scrollTo(0, 0);
        if (res.length) {
          const baseRow = res.find((r) => r.k === "none");   /* die Änderung gilt gegenüber „Alles an“; fehlt diese Messung, steht keine */
          out.innerHTML = res.map((r) => {
            const parts = [`Ø ${num(r.s.avg, 1)} ms`, `${Math.round(1000 / r.s.avg)} Bilder/s`, `langsam ${r.s.slow}`];
            if (baseRow && r !== baseRow) {
              const d = Math.round((r.s.avg / baseRow.s.avg - 1) * 100);
              parts.push(`${d > 0 ? "+" : ""}${d} %`);
            }
            return `<div><span>${r.name}</span><b>${parts.join(" · ")}</b></div>`;
          }).join("");
          out.classList.remove("is-hidden"); note.classList.remove("is-hidden");
        }
      } finally {
        btn.textContent = "Automatisch messen";
        perfAutoOn = false; running = false;
      }
    };
    btn.addEventListener("click", () => { if (running) stop = true; else run(); });
  })();

  /* Messung des Scrollens (nur PS5, 10.11.2026): Wie flüssig läuft es wirklich? Beim Scrollen zählt die Seite die Bildabstände (requestAnimationFrame)
     und meldet 400 ms nach dem letzten Schritt eine Zeile ins Protokoll („scroll games frames 52 avg 41 max 190 slow 12 nodes 2867“: Seite, Anzahl,
     mittlerer und größter Abstand in ms, Anzahl über 50 ms, Knoten der Seite). Höchstens eine Meldung je 30 Sekunden (die Route teilt sich 10 Zeilen je Minute mit echten Skriptfehlern). */
  (() => {
    if (!document.documentElement.classList.contains("ps5") || !window.requestAnimationFrame) return;
    let active = false, last = 0, frames = [], endTimer = 0, sentAt = 0, sent = 0;
    const tick = (t) => { if (!active) return; if (last) frames.push(t - last); last = t; requestAnimationFrame(tick); };
    const finish = () => {
      active = false; last = 0;
      const f = frames; frames = [];
      if (perfAutoOn || f.length < 8) return;
      const avg = f.reduce((a, b) => a + b, 0) / f.length;
      const max = f.reduce((a, b) => (b > a ? b : a), 0);
      const slow = f.filter((x) => x > 50).length;
      const now = Date.now();
      if (now - sentAt < 30000 || sent >= 20) return;
      sentAt = now; sent++;
      const msg = `scroll ${state.page || "x"} frames ${f.length} avg ${Math.round(avg)} max ${Math.round(max)} slow ${slow} nodes ${document.querySelectorAll("*").length} off ${perfFlags()}`;
      try { fetch("/api/v1/log/client", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ msg, where: "perf" }) }).catch(() => {}); } catch (e) { /* egal */ }
    };
    addEventListener("scroll", () => {
      if (perfAutoOn) return;                             /* der automatische Durchlauf (oben) misst selbst */
      if (!active) { active = true; last = 0; frames = []; requestAnimationFrame(tick); }
      clearTimeout(endTimer);
      endTimer = setTimeout(finish, 400);
    }, { passive: true, capture: true });
  })();

  /* A page that is not in front needs no live data. The beat keeps running
     but idles while document.hidden and takes up again by itself, so a browser
     that never sends visibilitychange cannot leave it stopped. */
  setInterval(() => { if (document.hidden) return; if (scrolling) { scrollSkipped = true; return; } pollStatus(); }, 1000);
  setInterval(() => { if (!document.hidden && !scrolling) pollSystem(); }, 10000);
  setInterval(() => { if (!document.hidden && !scrolling && state.page === "log" && kl.tab === "app") loadLog(true); }, 5000);
  /* A minute is the sampling period, so anything faster would redraw the
     same picture. */
  setInterval(() => { if (!document.hidden && !scrolling && state.page === "cooling") loadHistory(); }, 60000);
  setInterval(() => { if (!document.hidden && !scrolling && state.page === "cooling") loadRules(true); }, 15000);
  setInterval(() => { if (!document.hidden && !scrolling && state.page === "cooling") fcLoad(); }, 5000);
  /* Payloads: was läuft, ändert sich nach jedem Start; die Dateilisten nur,
     wenn jemand einen Stick steckt oder per FTP kopiert. Neu gezeichnet wird
     nur bei einer Änderung (plLast), damit ein halb bestätigtes „Löschen"
     nicht mitten im Klick verschwindet. */
  setInterval(() => { if (!document.hidden && !scrolling && state.page === "payloads") loadPayloads(); }, 8000);
  setInterval(() => { if (!document.hidden && !scrolling && state.page === "payloads") loadPayloadFiles(); }, 15000);
  /* Spielzeit und „zuletzt gespielt" ändern sich erst nach einer Sitzung. */
  setInterval(() => { if (!document.hidden && !scrolling && state.page === "games") loadGames(true); }, 60000);
  /* Alle 5 s nur die Änderungsmarke der Spieleliste (12.12.2026): ein neu angemeldetes oder entferntes Spiel, ein Auftrag der App oder ein
     neu kopierter Spielordner ändert sie, und erst dann kommt die ganze Liste (sonst bis zu einer Minute später). Solange ein Spielordner
     auf die Anmeldung wartet, alle 2 s, und der Hinweis dazu wird dabei neu gesetzt (er zählt die Minuten). Ein Fehler hier sagt nichts:
     der Minutentakt bleibt. */
  { let stamp = "";
    const pendingShown = () => gm.loaded && (gm.pending || []).some((p) => !gm.list.some((g) => g.title_id === p.title_id));
    const tick = async () => {
      if (!document.hidden && !scrolling && state.page === "games") {
        try {
          const d = await api("/api/v1/library/stamp", { timeoutMs: 4000 });
          const s = typeof d.stamp === "string" ? d.stamp : "";
          if (s && stamp && s !== stamp) await loadGames(true);
          if (s) stamp = s;
        } catch (e) { /* eine ältere App kennt die Marke nicht, oder die Verbindung fehlt kurz */ }
        if (pendingShown()) gmPendingRender();
      }
      setTimeout(tick, pendingShown() ? 2000 : 5000);
    };
    setTimeout(tick, 5000); }

  /* Back in front: look at once instead of waiting for the next beat. The
     two-minute charts run by sample, not by time, so after a longer pause they
     would join two unrelated moments; they start over. */
  let hiddenSince = 0;
  document.addEventListener("visibilitychange", () => {
    if (document.hidden) {
      hiddenSince = Date.now();
    } else {
      if (hiddenSince && Date.now() - hiddenSince > 15000) {
        state.hist.length = 0;
        state.fanDiagHist.length = 0;
      }
      hiddenSince = 0;
      pollStatus();
      pollSystem();
      if (state.cfg) loadConfig(true).catch(() => {}); else loadConfigUntilOk();
      if (state.page === "games" && pt.tab === "disc") { loadDumps().then(dpSync); dmOpen(); loadDisc().then(discSync); }   /* a running dump or disc image must not stay frozen */
      if (state.page === "emulators") emLoad(0);                                          /* nor an emulator that is loading */
    }
    syncLogTail();
    syncKlog();
    klRecSync();
    syncPlaytime();
    svSync();
    pkSync();
    fpSync();
    psSync();
  });

  /* Nach dem Umschalten der Sprache lädt die Seite neu (i18n.js); sie öffnet dann wieder die Seite, auf der man war.
     Ganz am Ende, weil der Klick den Tab-Handler ausführt und der alles braucht, was oben als const definiert ist
     (klRecSync, klFilesLoad ...): davor brach er mit einem ReferenceError ab, bevor die Seite ihre Daten lud. */
  /* Vollbild und Fenster auf der Konsole: die neu geöffnete Seite nennt den Reiter in der Adresse (?seite=…, webfull.c). Er gilt einmal:
     Ein späteres Neuladen soll nicht dorthin zurückspringen. */
  let asked = "";
  {
    const m = /[?&]seite=([a-z-]{1,24})(?=&|$)/.exec(location.search);
    if (m) {
      asked = m[1];
      try { history.replaceState(null, "", location.pathname + location.search.replace(m[0], "").replace(/^&/, "?") + location.hash); } catch { /* bleibt stehen */ }
    }
  }
  try {
    asked = sessionStorage.getItem("ps5restore") || asked;
    sessionStorage.removeItem("ps5restore");
  } catch { /* ohne Speicher: nur die Adresse zählt */ }
  if (asked) {
    const tab = $(`.tab[data-page="${asked}"]`);
    if (tab) tab.click();
  }
})();
