/* PS5 Cooling & System Center - Pro: what Dump Forge says in its job log that the person should hear (dfhints.h, 28.12.2026). Without any I/O, so a host
 * test can try it (test/dfhints).
 *
 * Dump Forge writes a line for every step of a job (GET /api/jobs, "log"). The app showed the last one while the job ran and nothing of it afterwards. Among
 * them are lines that say the result differs from what one expects although the job goes on and ends well: "warning: ..." (sdk_rules::notes and the size
 * notes of its build.rs) and what it does instead of what it was to do ("PlayGo: the game's own layout is not kept (<why>); building the generated
 * layout": found on a Slim, 28.12.2026, with a dump whose playgo-hash-table.dat was a leftover of another tool; the package was built and ran, and the job
 * said nothing of it). Those lines are kept for the job: as a sentence of the app where it knows the line, with Dump Forge's own words where it does not.
 * They stop nothing.
 *
 * Not kept: what a job says of its ordinary work ("leaving out ...", "languages: ...", "keeping fakelib/..."), and "PlayGo: N file(s) not in the game's
 * file map went to chunk 0", which a backported dump says of every file the backport added. */
#ifndef PS5TM_DFHINTS_H
#define PS5TM_DFHINTS_H

#include <stdio.h>
#include <string.h>

#define PS5TM_DFHINT_MAX 6      /* sentences kept for one job */
#define PS5TM_DFHINT_LEN 300    /* bytes of one, the 0 included */

typedef struct ps5tm_dfhints {
  int  n;                                         /* sentences in text[] */
  int  more;                                      /* the log held further ones that found no room */
  char text[PS5TM_DFHINT_MAX][PS5TM_DFHINT_LEN];
} ps5tm_dfhints_t;

/* A text that was cut may end inside a UTF-8 character: the unfinished one goes. */
static inline void
ps5tm_dfhint_trim(char *s) {
  size_t n = strlen(s), k = n;
  while(k > 0 && n - k < 3 && ((unsigned char)s[k - 1] & 0xC0) == 0x80) k--;     /* back over the continuation bytes */
  if(k == 0) return;
  const unsigned char lead = (unsigned char)s[k - 1];
  const size_t want = lead < 0x80 ? 1 : (lead & 0xE0) == 0xC0 ? 2 : (lead & 0xF0) == 0xE0 ? 3 : (lead & 0xF8) == 0xF0 ? 4 : 0;
  if(want > 1 && n - (k - 1) < want) s[k - 1] = 0;
}

/* The words of Dump Forge (a path, a reason) as part of a sentence: n bytes of src at most, no control characters (the text holds names of the game's
   files), whole characters only. */
static inline void
ps5tm_dfhint_copy(char *dst, size_t dst_len, const char *src, size_t n) {
  size_t o = 0;
  for(size_t i = 0; i < n && src[i] && o + 1 < dst_len; i++) {
    const unsigned char c = (unsigned char)src[i];
    dst[o++] = c < 0x20 || c == 0x7f ? ' ' : (char)c;
  }
  dst[o] = 0;
  ps5tm_dfhint_trim(dst);
  while(o > 0 && (o = strlen(dst)) > 0 && dst[o - 1] == ' ') dst[o - 1] = 0;
}

/* The pages join sentences with " · " and look each one up whole: every hint ends as a sentence does, also one that ends with Dump Forge's words. */
static inline void
ps5tm_dfhint_stop(char *s, size_t len) {
  const size_t n = strlen(s);
  if(n && n + 1 < len && !strchr(".!?", s[n - 1])) { s[n] = '.'; s[n + 1] = 0; }
}

/* 1 and the sentence for it, when the line of Dump Forge's job log is one the person should hear; else 0. The line carries the job's name in front
   ("fpkg: warning: ..."), so the words are looked for anywhere in it. */
static inline int
ps5tm_dfhint_of(const char *line, char *out, size_t out_len) {
  static const char kept[] = "PlayGo: the game's own layout is not kept (";
  static const char lic[] = "licence-only package: ";
  static const char nodata[] = ": a licence only: ";
  static const char png[] = " is not an 8-bit RGBA PNG, as the console expects";
  char part[200];
  const char *p;
  if(!line || !out || out_len < 2) return 0;
  out[0] = 0;
  if((p = strstr(line, kept)) != NULL) {
    p += sizeof(kept) - 1;
    const char *e = strstr(p, "); ");
    if(!e) e = strrchr(p, ')');
    /* 170 bytes of the reason at most: the sentence around it has 119, and it has to keep its stop (the pages find the sentence by it) */
    ps5tm_dfhint_copy(part, 171, p, e ? (size_t)(e - p) : strlen(p));
    snprintf(out, out_len, "Die PlayGo-Aufteilung des Spiels wurde nicht übernommen, das Paket bekommt eine neu erzeugte. Grund laut Dump Forge: %s.", part);
  } else if((p = strstr(line, "PlayGo: the localized images are too large")) != NULL) {
    ps5tm_dfhint_copy(part, sizeof(part), p, strlen(p));
    snprintf(out, out_len, "Dump Forge meldet: %s", part);
  } else if((p = strstr(line, "warning: ")) != NULL) {
    p += 9;
    const size_t n = strlen(p);
    unsigned a = 0, b = 0;
    if(n > sizeof(png) - 1 && !strcmp(p + n - (sizeof(png) - 1), png)) {
      ps5tm_dfhint_copy(part, sizeof(part), p, n - (sizeof(png) - 1));
      snprintf(out, out_len, "%s ist kein 8-Bit-RGBA-PNG, wie es die Konsole erwartet.", part);
    } else if(!strncmp(p, lic, sizeof(lic) - 1)) {
      /* a DLC that is a key alone (0.7.4). What it says of the firmware comes with every such DLC (its param.json is a generated one) and nobody can do
         anything about it: no hint. */
      p += sizeof(lic) - 1;
      if(strstr(p, "sce_sys/icon0.png is not a 512x512"))
        snprintf(out, out_len, "Das Symbolbild des Spiels ist kein RGB-PNG mit 512 x 512 Punkten ohne Transparenz. Das DLC-Paket nur mit Lizenzschlüssel enthält es trotzdem so.");
      else if(strstr(p, "has no conceptId"))
        snprintf(out, out_len, "Die param.json des Spiels nennt keine conceptId, deshalb fehlt sie auch im DLC-Paket nur mit Lizenzschlüssel.");
      else return 0;
    } else if(!strncmp(p, "dlc: ", 5) && strstr(p, nodata) != NULL) {
      /* a DLC the game's dlc_emu.ini lists with data, and the dump has none (seen in English in the first console test of 0.7.4, 01.01.2027) */
      p += 5;
      ps5tm_dfhint_copy(part, 64, p, (size_t)(strstr(p, nodata) - p));
      snprintf(out, out_len, "Im Spielordner liegen keine Daten für das DLC %s, sein Paket enthält nur den Lizenzschlüssel.", part);
    } else if(sscanf(p, "the game uses %u PlayGo chunks; the package gets %u", &a, &b) == 2) {
      snprintf(out, out_len, "Das Spiel nutzt %u PlayGo-Chunks, das Paket bekommt %u.", a, b);
    } else {
      ps5tm_dfhint_copy(part, sizeof(part), p, n);
      if(!part[0]) return 0;
      snprintf(out, out_len, "Dump Forge warnt: %s", part);
    }
  } else return 0;
  ps5tm_dfhint_trim(out);
  ps5tm_dfhint_stop(out, out_len);
  return out[0] != 0;
}

/* One line of a job's log for its hints: 1 when it gave a sentence that was not there yet. A sentence that found no room counts in *over (the caller
   looks at the whole log at every poll, so it sets h->more from that count instead of adding up). */
static inline int
ps5tm_dfhints_line(ps5tm_dfhints_t *h, const char *line, int *over) {
  char s[PS5TM_DFHINT_LEN];
  if(!h || !ps5tm_dfhint_of(line, s, sizeof(s))) return 0;
  for(int i = 0; i < h->n; i++) if(!strcmp(h->text[i], s)) return 0;
  if(h->n >= PS5TM_DFHINT_MAX) { if(over) (*over)++; return 0; }
  snprintf(h->text[h->n++], PS5TM_DFHINT_LEN, "%s", s);
  return 1;
}

/* What the pages say when the log held more than fit. */
#define PS5TM_DFHINT_MORE "Dump Forge gab noch weitere Hinweise, hier stehen die ersten sechs."

#endif
