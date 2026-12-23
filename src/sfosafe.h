/* A PS4 param.sfo whose id fields are damaged can power the console off when its package is installed (22.12.2026).
 *
 * ps4mount (gasb07) reported it, Kraken Mount 0.6.1 refuses such a package on its Install tab and Dump Forge 0.7.1 blanks the field it saw most often, an
 * add-on service id "SERVICE_ID_ADDCONT_ADD_n" with line breaks in it (quer3q/kraken-mount#186, quer3q/ps5-dump-forge#124). The same rules here, for the
 * two places where the app hands such a file to the console itself: its package installer (pkgparse.c, pkginstall.c) refuses the package, and the image of a
 * PS4 folder (dump_image.c) gets the field blanked. Not looked at: an image that is made of another image (copied as it is; what is in it was in use before),
 * and a value that is empty by its length but has bytes behind it in its room (the two programs these rules are from read it by its length as well). Rules after sfo_check in Kraken Mount's crates/kraken-mount-pkg/src/ps4fake.rs (GPL-3.0-or-later,
 * a port of ps4mount's pkg.c) and blank_addcont in Dump Forge's vendored ps4_merge.rs (GPL-3.0-or-later).
 *
 * No I/O and nothing of the console in here: test/sfosafe. */
#ifndef PS5TM_SFOSAFE_H
#define PS5TM_SFOSAFE_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum { SFOSAFE_OK = 0, SFOSAFE_DAMAGED, SFOSAFE_FIELD, SFOSAFE_ADDCONT };   /* FIELD: an id or version; ADDCONT: an add-on service id */

/* Limits against a file made to keep the console busy (review 22.12.2026: every look at an entry measured its key and its value up to the end of the file,
   16 000 entries times 128 KiB). A real param.sfo has well under 100 entries, keys of some 30 bytes and values of at most 2 KiB; none of the fields judged
   here is longer than 36 bytes, so a value cut at 4 KiB is judged as the whole one would be. */
enum { SFOSAFE_MAX_ENTRIES = 1024, SFOSAFE_KEY_SCAN = 256, SFOSAFE_VAL_SCAN = 4096 };

#define SFOSAFE_CONTENT_ID "AA9999-AAAA99999_00-XXXXXXXXXXXXXXXX"
#define SFOSAFE_SERVICE_ID "AA9999-AAAA99999_00"
#define SFOSAFE_ADDCONT_KEY "SERVICE_ID_ADDCONT_ADD_"

static inline uint32_t
sfosafe_le32(const uint8_t *p) {
  return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* The n bytes at s follow the pattern: 'A' a capital letter, '9' a digit, 'X' either, anything else itself. */
static inline int
sfosafe_like(const uint8_t *s, size_t n, const char *pat) {
  if(n != strlen(pat)) return 0;
  for(size_t i = 0; i < n; i++) {
    const int up = s[i] >= 'A' && s[i] <= 'Z', num = s[i] >= '0' && s[i] <= '9';
    if(pat[i] == 'A' ? !up : pat[i] == '9' ? !num : pat[i] == 'X' ? !up && !num : s[i] != (uint8_t)pat[i]) return 0;
  }
  return 1;
}

typedef struct {
  const char    *key;                  /* not ended by a NUL when the file ends with it: key_n counts */
  size_t         key_n;
  const uint8_t *val;                  /* a text up to its first NUL; NULL for a number */
  size_t         val_n;
  size_t         row, at;              /* where the entry's row and its value begin in the file */
  uint16_t       fmt;
} sfosafe_item_t;

/* Entry i of the file. 0, or -1 when an offset or a length leaves the file. */
static inline int
sfosafe_item(const uint8_t *d, size_t len, uint32_t i, sfosafe_item_t *it) {
  const uint64_t keys = sfosafe_le32(d + 8), vals = sfosafe_le32(d + 12);
  const uint8_t *e = d + 20 + (size_t)i * 16;                               /* the caller has checked the count */
  const uint64_t k = keys + (uint64_t)(e[0] | e[1] << 8), v = vals + (uint64_t)sfosafe_le32(e + 12);
  it->fmt = (uint16_t)(e[2] | e[3] << 8);
  const uint64_t vn = it->fmt == 0x0404 ? 4 : sfosafe_le32(e + 4);
  if(k >= len || v > len || vn > len - v) return -1;
  it->row = (size_t)(e - d);
  it->at = (size_t)v;
  it->key = (const char *)d + k;
  it->key_n = strnlen(it->key, len - (size_t)k < SFOSAFE_KEY_SCAN ? len - (size_t)k : SFOSAFE_KEY_SCAN);
  it->val = it->fmt == 0x0404 ? NULL : d + v;
  it->val_n = it->val ? strnlen((const char *)it->val, vn < SFOSAFE_VAL_SCAN ? (size_t)vn : SFOSAFE_VAL_SCAN) : 0;
  return 0;
}

/* The number of entries, or -1: no param.sfo, a count the file cannot hold, or more entries than any real one has. */
static inline int64_t
sfosafe_count(const uint8_t *d, size_t len) {
  if(!d || len < 20 || memcmp(d, "\0PSF", 4)) return -1;
  const uint32_t n = sfosafe_le32(d + 16);
  return n > (len - 20) / 16 || n > SFOSAFE_MAX_ENTRIES ? -1 : (int64_t)n;
}

static inline int
sfosafe_is(const sfosafe_item_t *it, const char *key) {
  return it->key_n == strlen(key) && !memcmp(it->key, key, it->key_n);
}

/* An add-on service id the console can read: empty, or shaped like one. */
static inline int
sfosafe_addcont_bad(const sfosafe_item_t *it) {
  const size_t n = strlen(SFOSAFE_ADDCONT_KEY);
  if(it->key_n < n || memcmp(it->key, SFOSAFE_ADDCONT_KEY, n)) return 0;
  return !it->val || (it->val_n && !sfosafe_like(it->val, it->val_n, SFOSAFE_SERVICE_ID));
}

/* Whether the console may be given a PS4 package with this param.sfo. content_id is the one in the package's header; NULL when there is none to compare with
   (a game folder): then only the form of the fields counts. field gets the name of the first bad entry (cut to letters the message can carry), "" for a
   damaged file. */
static inline int
sfosafe_check(const uint8_t *d, size_t len, const char *content_id, char *field, size_t fn) {
  static const struct { const char *key, *pat; int must; } k_id[] = {
    { "TITLE_ID", "AAAA99999", 1 }, { "CONTENT_ID", SFOSAFE_CONTENT_ID, 1 }, { "APP_VER", "99.99", 0 }, { "VERSION", "99.99", 0 } };
  if(fn) field[0] = 0;
  const int64_t count = sfosafe_count(d, len);
  if(count < 0) return SFOSAFE_DAMAGED;
  sfosafe_item_t it;
  for(uint32_t i = 0; i < (uint32_t)count; i++)
    if(sfosafe_item(d, len, i, &it) != 0) return SFOSAFE_DAMAGED;
  const size_t cn = content_id ? strlen(content_id) : 0;
  const int head_ok = cn && sfosafe_like((const uint8_t *)content_id, cn, SFOSAFE_CONTENT_ID);
  for(size_t f = 0; f < sizeof(k_id) / sizeof(k_id[0]); f++) {
    int seen = 0, bad = 0, head = 0;
    for(uint32_t i = 0; i < (uint32_t)count && !seen; i++) {
      if(sfosafe_item(d, len, i, &it) != 0 || !sfosafe_is(&it, k_id[f].key)) continue;
      seen = 1;                                                             /* the first of its name counts, as the console reads it */
      bad = !it.val || !sfosafe_like(it.val, it.val_n, k_id[f].pat);
      /* a header whose own content id is not one: nothing can be compared with it. Said as the content id, not as the title id that happens to be
         compared first (a package of a game whose content id has small letters was reported with "TITLE_ID"; 22.12.2026) */
      if(!bad && content_id && f <= 1 && !head_ok) bad = head = 1;
      else if(!bad && content_id && f == 0) bad = memcmp(it.val, content_id + 7, 9) != 0;       /* "AA9999-" and then the title id */
      else if(!bad && content_id && f == 1) bad = memcmp(it.val, content_id, cn) != 0;
    }
    if(bad || (!seen && k_id[f].must)) {
      if(fn) snprintf(field, fn, "%s", head ? "CONTENT_ID" : k_id[f].key);
      return SFOSAFE_FIELD;
    }
  }
  for(uint32_t i = 0; i < (uint32_t)count; i++) {
    if(sfosafe_item(d, len, i, &it) != 0 || !sfosafe_addcont_bad(&it)) continue;
    size_t n = 0;
    for(size_t k = 0; fn && k < it.key_n && n + 1 < fn; k++) {
      const char c = it.key[k];
      if((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_') field[n++] = c;
    }
    if(fn) field[n] = 0;
    return SFOSAFE_ADDCONT;
  }
  return SFOSAFE_OK;
}

/* What is left to say against a param.sfo that goes into an image (after sfosafe_blank): SFOSAFE_OK nothing, SFOSAFE_DAMAGED it cannot be read, SFOSAFE_ADDCONT
   an add-on service id is still malformed. */
static inline int
sfosafe_left(const uint8_t *d, size_t len) {
  const int64_t count = sfosafe_count(d, len);
  if(count < 0) return SFOSAFE_DAMAGED;
  sfosafe_item_t it;
  int bad = 0;
  for(uint32_t i = 0; i < (uint32_t)count; i++) {
    if(sfosafe_item(d, len, i, &it) != 0) return SFOSAFE_DAMAGED;
    if(sfosafe_addcont_bad(&it)) bad = 1;
  }
  return bad ? SFOSAFE_ADDCONT : SFOSAFE_OK;
}

/* Where the value of entry j begins and how many bytes of it are used, from its row alone (the rows are checked by then). */
static inline void
sfosafe_span(const uint8_t *d, uint32_t j, size_t *at, size_t *used) {
  const uint8_t *e = d + 20 + (size_t)j * 16;
  *at = (size_t)sfosafe_le32(d + 12) + sfosafe_le32(e + 12);
  *used = (e[2] | e[3] << 8) == 0x0404 ? 4 : sfosafe_le32(e + 4);
}

/* Where the room of entry i ends that may be filled with zeros: its room as the file states it, but not past the end of the file and not into the value
   of another entry. The room is a number of the file itself, and in a file whose add-on ids are rubbish it may be rubbish too: filled as stated, a room of
   megabytes blanked TITLE_ID and VERSION behind it, which are just the fields that must stay right (review 22.12.2026). -1 when another value lies on this
   one's first byte: not a file to write into. */
static inline int
sfosafe_room_end(const uint8_t *d, size_t len, uint32_t count, uint32_t i, size_t *end) {
  size_t at, used, a, u;
  sfosafe_span(d, i, &at, &used);
  const size_t room = sfosafe_le32(d + 20 + (size_t)i * 16 + 8);
  *end = room > len - at ? len : at + room;
  for(uint32_t j = 0; j < count; j++) {
    if(j == i) continue;
    sfosafe_span(d, j, &a, &u);
    if(a > at) { if(a < *end) *end = a; }
    else if(u && a + u > at) return -1;
  }
  return 0;
}

/* Blanks every malformed add-on service id in place: its room filled with zeros (sfosafe_room_end), its used length 1 (an empty text; 0 when it has no
   room at all). The file keeps its size and every other byte. Returns how many were blanked, -1 for a file that is damaged or not laid out as the tools
   write it (the table, then the keys, then the values, no value on another): that one is left as it is, nothing is half done. An entry that is a number
   is left, a number has no empty text: sfosafe_left tells whether anything stayed. */
static inline int
sfosafe_blank(uint8_t *d, size_t len) {
  const int64_t count = sfosafe_count(d, len);
  if(count < 0) return -1;
  const size_t keys = sfosafe_le32(d + 8), vals = sfosafe_le32(d + 12);
  if(keys < 20 + (size_t)count * 16 || vals < keys) return -1;              /* nothing is written into the table or the keys */
  sfosafe_item_t it;
  size_t end;
  for(uint32_t i = 0; i < (uint32_t)count; i++) {
    if(sfosafe_item(d, len, i, &it) != 0 || (size_t)((const uint8_t *)it.key - d) + it.key_n >= vals) return -1;
    if(it.fmt != 0x0404 && sfosafe_addcont_bad(&it) && sfosafe_room_end(d, len, (uint32_t)count, i, &end) != 0) return -1;
  }
  int done = 0;
  for(uint32_t i = 0; i < (uint32_t)count; i++) {
    if(sfosafe_item(d, len, i, &it) != 0 || it.fmt == 0x0404 || !sfosafe_addcont_bad(&it)) continue;
    if(sfosafe_room_end(d, len, (uint32_t)count, i, &end) != 0) continue;   /* cannot be: asked above, and a blanked value lies on no other */
    memset(d + it.at, 0, end - it.at);
    d[it.row + 4] = end > it.at ? 1 : 0;
    d[it.row + 5] = d[it.row + 6] = d[it.row + 7] = 0;
    done++;
  }
  return done;
}

#endif
