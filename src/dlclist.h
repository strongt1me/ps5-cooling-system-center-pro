/* PS5 Cooling & System Center - Pro - the DLC a game's dlc_emu.ini lists (30.11.2026).
 *
 * Dump Forge 0.6.1 (quer3q) builds a debug package of its own for a DLC that the game's dlc_emu.ini lists in a [PSAC] section
 * (additional content: with its data folder) or a [PSAL] section (a licence alone). The app shows that list in the convert
 * dialog (format FPKG) and sends the chosen content ids along ("dlc" of /api/start_job). This reads the file the way Dump Forge
 * does (crates/ps5-dump-forge-core/src/dlc.rs, entries and content_id_of, read as knowledge, not copied):
 *
 *   - byte-order marks at the start are skipped, each line is trimmed (blanks and the Unicode spaces Rust's trim() drops);
 *   - "# text" or "; text" right above a section is that DLC's name, unless it holds a "=" or nothing alphanumeric;
 *   - "[PSAC]" / "[PSAL]" (any case, whatever follows the "]") opens a section; other sections are skipped; a "[" line without
 *     "]" is no head (Dump Forge reads it as a key line of the section before);
 *   - "key = value" (key in any case) inside a section: the first content_id, download_status ("INSTALLED" when unset or
 *     empty) and mount_point count;
 *   - a section counts only with a valid content id ("XX0000-XXXX00000_00-" + 16 upper-case letters or digits, "-ac" at the
 *     end allowed and dropped); the first section of a repeated id is kept;
 *   - the first entitlement_key of a section is its licence key, as it stands (Dump Forge refuses one that is not 32 hex digits). Without it the
 *     line "<last 16 characters of the id> <32 hex digits>" of the game's entitlements.txt counts (package.rs, entitlements_key).
 *
 * Whether a [PSAC] entry has data: download_status is not NO_EXTRA_DATA and mount_point is "/app0/<folder>" with sane parts;
 * whether that folder really holds files is for the caller to look (the game folder or the image). */
#ifndef PS5TM_DLCLIST_H
#define PS5TM_DLCLIST_H

#include <ctype.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <strings.h>
#include <sys/stat.h>

#define PS5TM_DLC_MAX      64                 /* more is not offered (Dump Forge takes any number; the dialog would not show them) */
#define PS5TM_DLC_ID_LEN   36
#define PS5TM_DLC_INI_MAX  (1024 * 1024)      /* Dump Forge ignores a bigger file: it is not a list of DLC */

typedef struct {
  char content_id[PS5TM_DLC_ID_LEN + 1];
  char name[96];                              /* the comment above the section, "" when none */
  char section[5];                            /* "PSAC" or "PSAL" */
  char status[32];                            /* download_status */
  char key[72];                               /* entitlement_key as written (a longer one is cut: no key either way) */
  unsigned char has_key;                      /* the section has an entitlement_key line, an empty one too */
  char folder[256];                           /* the data folder ("<folder>" of mount_point "/app0/<folder>"), "" when the entry has none
                                                 (or a longer one: the dialog then shows the DLC without data) */
} ps5tm_dlc_t;

/* s[0..n) as a content id into out (36 characters and a NUL); "-ac" at the end is allowed and dropped. 1 when it is one. */
static inline int
ps5tm_dlc_content_id(const char *s, size_t n, char out[PS5TM_DLC_ID_LEN + 1]) {
  if(n == PS5TM_DLC_ID_LEN + 3 && !memcmp(s + PS5TM_DLC_ID_LEN, "-ac", 3)) n = PS5TM_DLC_ID_LEN;
  if(n != PS5TM_DLC_ID_LEN) return 0;
  for(size_t i = 0; i < n; i++) {
    const unsigned char c = (unsigned char)s[i];
    const int up = c >= 'A' && c <= 'Z', dig = c >= '0' && c <= '9';
    if(i < 2 ? !up : i < 6 ? !dig : i == 6 ? c != '-' : i < 11 ? !up : i < 16 ? !dig : i == 16 ? c != '_' : i < 19 ? !dig : i == 19 ? c != '-' : !(up || dig))
      return 0;
  }
  memcpy(out, s, n);
  out[n] = 0;
  return 1;
}

/* The data folder of mount_point "/app0/<folder>" (slashes at the end dropped) into out; 0 when it is none (another prefix, an
   empty part, "." or "..", a backslash, too long). */
static inline int
ps5tm_dlc_folder_of(const char *mount, char *out, size_t out_len) {
  out[0] = 0;
  if(strncmp(mount, "/app0/", 6) != 0) return 0;
  const char *f = mount + 6;
  size_t n = strlen(f);
  while(n && f[n - 1] == '/') n--;
  if(!n || n >= out_len || memchr(f, '\\', n)) return 0;
  for(size_t i = 0; i < n;) {
    size_t j = i;
    while(j < n && f[j] != '/') j++;
    const size_t len = j - i;
    if(!len || (len == 1 && f[i] == '.') || (len == 2 && f[i] == '.' && f[i + 1] == '.')) return 0;
    i = j + 1;
  }
  memcpy(out, f, n);
  out[n] = 0;
  return 1;
}

/* The length of a Unicode space (UTF-8) at s[0..n), 0 when there is none there. */
static inline size_t
ps5tm_dlc__uspace(const unsigned char *s, size_t n) {
  if(n >= 2 && s[0] == 0xC2 && (s[1] == 0x85 || s[1] == 0xA0)) return 2;
  if(n < 3) return 0;
  if(s[0] == 0xE1 && s[1] == 0x9A && s[2] == 0x80) return 3;
  if(s[0] == 0xE2 && s[1] == 0x80 && (s[2] <= 0x8A || s[2] == 0xA8 || s[2] == 0xA9 || s[2] == 0xAF)) return s[2] >= 0x80 ? 3 : 0;
  if(s[0] == 0xE2 && s[1] == 0x81 && s[2] == 0x9F) return 3;
  if(s[0] == 0xE3 && s[1] == 0x80 && s[2] == 0x80) return 3;
  return 0;
}

/* *s / *n without the blanks at both ends. */
static inline void
ps5tm_dlc__trim(const char **s, size_t *n) {
  const unsigned char *p = (const unsigned char *)*s;
  size_t len = *n, k;
  for(;;) {
    if(len && isspace(*p)) { p++; len--; }
    else if((k = ps5tm_dlc__uspace(p, len)) != 0) { p += k; len -= k; }
    else break;
  }
  for(;;) {
    if(len && isspace(p[len - 1])) len--;
    else if(len >= 2 && ps5tm_dlc__uspace(p + len - 2, 2) == 2) len -= 2;
    else if(len >= 3 && ps5tm_dlc__uspace(p + len - 3, 3) == 3) len -= 3;
    else break;
  }
  *s = (const char *)p;
  *n = len;
}

/* Whether s[0..n) is lit, without regard to ASCII case; a NUL inside s makes it something else (Rust compares the whole string). */
static inline int
ps5tm_dlc__is(const char *s, size_t n, const char *lit) {
  return n == strlen(lit) && !memchr(s, 0, n) && !strncasecmp(s, lit, n);
}

/* Whether the UTF-8 character at s[0..n) counts as a letter or digit for a DLC's name (Rust's char::is_alphanumeric, roughly: the
   punctuation and symbol blocks are not; an invalid sequence is U+FFFD, which is not). Its length into *len. */
static inline int
ps5tm_dlc__alnum(const unsigned char *s, size_t n, size_t *len) {
  if(s[0] < 0x80) { *len = 1; return isalnum(s[0]) != 0; }
  const size_t l = s[0] >= 0xF5 ? 0 : s[0] >= 0xF0 ? 4 : s[0] >= 0xE0 ? 3 : s[0] >= 0xC2 ? 2 : 0;
  if(!l || l > n) { *len = 1; return 0; }
  uint32_t c = s[0] & (0x7F >> l);
  for(size_t k = 1; k < l; k++) {
    if((s[k] & 0xC0) != 0x80) { *len = 1; return 0; }
    c = (c << 6) | (s[k] & 0x3F);
  }
  *len = l;
  /* overlong, a surrogate or past U+10FFFF: invalid (U+FFFD), not a letter */
  if((l == 3 && c < 0x800) || (l == 4 && (c < 0x10000 || c > 0x10FFFF)) || (c >= 0xD800 && c <= 0xDFFF)) { *len = 1; return 0; }
  if(c < 0xC0) return c == 0xAA || c == 0xB2 || c == 0xB3 || c == 0xB5 || c == 0xB9 || c == 0xBA || (c >= 0xBC && c <= 0xBE);
  if(c == 0xD7 || c == 0xF7) return 0;
  if(c >= 0x2000 && c <= 0x206F) return 0;                   /* general punctuation */
  if(c >= 0x2190 && c <= 0x23FF) return 0;                   /* arrows, mathematical and technical signs */
  if(c >= 0x2500 && c <= 0x25FF) return 0;                   /* box drawing, blocks, shapes */
  if(c >= 0x3000 && c <= 0x3003) return 0;                   /* ideographic space and punctuation */
  if(c >= 0x3008 && c <= 0x3011) return 0;
  if(c >= 0xFE30 && c <= 0xFE4F) return 0;
  if((c >= 0xFF01 && c <= 0xFF0F) || c == 0xFFFD || c == 0xFEFF) return 0;
  if(c >= 0x0300 && c <= 0x036F) return 0;                   /* combining marks */
  if(c >= 0x20A0 && c <= 0x20FF) return 0;                   /* currency signs, combining marks for symbols */
  if(c >= 0x2600 && c <= 0x27BF) return 0;                   /* miscellaneous symbols, dingbats */
  if(c >= 0xE000 && c <= 0xF8FF) return 0;                   /* private use */
  if(c >= 0xFE00 && c <= 0xFE0F) return 0;                   /* variation selectors */
  if(c >= 0x1F000 && c <= 0x1FAFF) return 0;                 /* emoji and pictographs */
  return 1;
}

/* s[0..n) trimmed into dst; a longer text is cut before a whole UTF-8 character. */
static inline void
ps5tm_dlc__copy_trim(char *dst, size_t cap, const char *s, size_t n) {
  ps5tm_dlc__trim(&s, &n);
  if(n >= cap) {
    n = cap - 1;
    while(n && ((unsigned char)s[n] & 0xC0) == 0x80) n--;   /* s[n] would be the middle of a character: leave the whole one out */
  }
  memcpy(dst, s, n);
  dst[n] = 0;
}

/* The entries of a dlc_emu.ini in order (at most max). Returns how many. */
static inline int
ps5tm_dlc_parse(const char *text, size_t len, ps5tm_dlc_t *out, int max) {
  while(len >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) { text += 3; len -= 3; }
  int n = 0;
  int in = 0;                                   /* 1: inside a [PSAC] / [PSAL] section, 2: inside another one */
  ps5tm_dlc_t cur;
  char comment[96] = "", mount[300] = "";
  int has_id = 0, id_seen = 0, status_seen = 0, mount_seen = 0, no_extra = 0;                  /* only the first content_id of a section counts, as in Dump Forge */
  memset(&cur, 0, sizeof(cur));
  size_t i = 0;
  for(;;) {
    const int end = i >= len;
    size_t a = i, b = i;
    if(!end) {
      while(b < len && text[b] != '\n') b++;
      i = b + 1;
    }
    const char *ls = text + a;
    size_t ln = b - a;
    ps5tm_dlc__trim(&ls, &ln);
    a = (size_t)(ls - text);
    const size_t e = a + ln;
    const int head = !end && a < e && text[a] == '[' && memchr(text + a, ']', e - a) != NULL;   /* "[" without "]": no head */
    /* a section ends at the next head or at the end of the text */
    if((head || end) && in == 1) {
      if(has_id && n < max) {
        int dup = 0;
        for(int k = 0; k < n; k++) if(!strcmp(out[k].content_id, cur.content_id)) dup = 1;
        if(!dup) {
          if(!cur.status[0]) snprintf(cur.status, sizeof(cur.status), "INSTALLED");
          if(!strcmp(cur.section, "PSAC") && !no_extra) ps5tm_dlc_folder_of(mount, cur.folder, sizeof(cur.folder));
          out[n++] = cur;
        }
      }
      in = 0;
    }
    if(end) break;
    if(a == e) { comment[0] = 0; continue; }
    if(text[a] == '#' || text[a] == ';') {
      /* a name, not a commented-out key or a rule line */
      const char *c = text + a + 1;
      size_t cn = e - a - 1;
      int alnum = 0;
      for(size_t k = 0, cl = 1; k < cn && !alnum; k += cl) alnum = ps5tm_dlc__alnum((const unsigned char *)c + k, cn - k, &cl);
      if(memchr(c, '=', cn) || !alnum) comment[0] = 0;
      else ps5tm_dlc__copy_trim(comment, sizeof(comment), c, cn);
      continue;
    }
    if(head) {
      const char *close = memchr(text + a, ']', e - a);
      memset(&cur, 0, sizeof(cur));
      mount[0] = 0;
      has_id = id_seen = status_seen = mount_seen = no_extra = 0;
      in = 2;
      if(close) {
        const char *hs = text + a + 1;
        size_t hn = (size_t)(close - text - a - 1);
        ps5tm_dlc__trim(&hs, &hn);
        if(ps5tm_dlc__is(hs, hn, "PSAC") || ps5tm_dlc__is(hs, hn, "PSAL")) {
          in = 1;
          snprintf(cur.section, sizeof(cur.section), "%s", ps5tm_dlc__is(hs, hn, "PSAC") ? "PSAC" : "PSAL");
          snprintf(cur.name, sizeof(cur.name), "%s", comment);
        }
      }
      comment[0] = 0;
      continue;
    }
    comment[0] = 0;
    if(in != 1) continue;
    const char *eq = memchr(text + a, '=', e - a);
    if(!eq) continue;
    const char *ks = text + a;
    size_t kn = (size_t)(eq - text - a);
    ps5tm_dlc__trim(&ks, &kn);
    const char *v = eq + 1;                    /* the value as it is, NULs and all (strlen would stop at one where Dump Forge does not) */
    size_t vn = (size_t)(text + e - eq - 1);
    ps5tm_dlc__trim(&v, &vn);
    if(ps5tm_dlc__is(ks, kn, "content_id")) {
      if(!id_seen) has_id = ps5tm_dlc_content_id(v, vn, cur.content_id);
      id_seen = 1;
    } else if(ps5tm_dlc__is(ks, kn, "download_status") && !status_seen) {
      status_seen = 1;
      no_extra = ps5tm_dlc__is(v, vn, "NO_EXTRA_DATA");   /* the whole value (a NUL in it: something else) */
      if(vn) ps5tm_dlc__copy_trim(cur.status, sizeof(cur.status), v, vn);   /* a longer one is no status the emulator knows: cut */
    } else if(ps5tm_dlc__is(ks, kn, "entitlement_key") && !cur.has_key) {
      cur.has_key = 1;
      ps5tm_dlc__copy_trim(cur.key, sizeof(cur.key), v, vn);
    } else if(ps5tm_dlc__is(ks, kn, "mount_point") && !mount_seen) {
      mount_seen = 1;
      if(vn < sizeof(mount) && !memchr(v, 0, vn)) {   /* longer, or with a NUL: no folder this side can name (shown without data) */
        memcpy(mount, v, vn);
        mount[vn] = 0;
      }
    }
  }
  return n;
}

/* The licence key the game's entitlements.txt names for the content id: the second word of the first line whose first word is the id's last 16
   characters, any case. 1 when there is such a line (key "" when it holds no second word, so that Dump Forge refuses it as it does on its own). */
static inline int
ps5tm_dlc_txt_key(const char *text, size_t len, const char *content_id, char *out, size_t out_len) {
  const char *label = strlen(content_id) == PS5TM_DLC_ID_LEN ? content_id + 20 : content_id;
  while(len >= 3 && !memcmp(text, "\xEF\xBB\xBF", 3)) { text += 3; len -= 3; }
  for(size_t i = 0; i < len;) {
    size_t b = i;
    while(b < len && text[b] != '\n') b++;
    const char *w = text + i;
    size_t n = b - i;
    i = b + 1;
    ps5tm_dlc__trim(&w, &n);
    size_t k = 0;
    while(k < n && !isspace((unsigned char)w[k])) k++;
    if(!ps5tm_dlc__is(w, k, label)) continue;
    ps5tm_dlc__copy_trim(out, out_len, w + k, n - k);
    return 1;
  }
  return 0;
}

/* The section for one DLC without data in the dlc_emu.ini of the app's helper folder (gameconvert.c, dlc_helper_make), written at out. With a
   licence key it gets folder, a folder of the helper with one small file, as its data: Dump Forge 0.7.4 builds a key without data as a package without
   an image, and the console refuses to install that (0x80B2116C: on a Slim, 01.01.2027, and quer3q/ps5-dump-forge#142); with data it gets an image, as
   every DLC package had before. Without a key the package has an image anyway: no data then. Returns the length, -1 when it does not fit. */
static inline int
ps5tm_dlc_helper_section(char *out, size_t out_len, const ps5tm_dlc_t *e, const char *key, const char *folder) {
  const int n = key ? snprintf(out, out_len, "%s%s%s[PSAC]\ncontent_id=%s\nentitlement_key=%s\nmount_point=/app0/%s\n\n", e->name[0] ? "# " : "", e->name,
                               e->name[0] ? "\n" : "", e->content_id, key, folder)
                    : snprintf(out, out_len, "%s%s%s[%s]\ncontent_id=%s\ndownload_status=NO_EXTRA_DATA\n\n", e->name[0] ? "# " : "", e->name,
                               e->name[0] ? "\n" : "", e->section, e->content_id);
  return n > 0 && (size_t)n < out_len ? n : -1;
}

/* Whether the console has the DLC installed: <root>/addcont/<title id>/<last 16 characters of the content id>/ac.pkg under one of the roots (NULL ends
   them). Until 01.01.2027 the app looked for a folder with the whole content id, which the console never makes: every DLC installed from the
   Packages page waited a minute and a half and then ended with "steht noch nicht in ihrer Liste" (seen on a Slim). */
static inline int
ps5tm_dlc_on_console(const char *const *roots, const char *title_id, const char *content_id) {
  if(strlen(content_id) != PS5TM_DLC_ID_LEN) return 0;
  for(const char *c = title_id; *c; c++) if(!isalnum((unsigned char)*c)) return 0;          /* both go into a path */
  for(const char *c = content_id + 20; *c; c++) if(!isalnum((unsigned char)*c)) return 0;
  for(; title_id[0] && *roots; roots++) {
    char p[240];
    struct stat st;
    const int k = snprintf(p, sizeof(p), "%s/addcont/%s/%s/ac.pkg", *roots, title_id, content_id + 20);
    if(k > 0 && (size_t)k < sizeof(p) && stat(p, &st) == 0 && S_ISREG(st.st_mode)) return 1;
  }
  return 0;
}

#endif
