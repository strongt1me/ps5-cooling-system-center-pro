/* PS5 Cooling & System Center - Pro: comparing version texts (vercmp.h, 18.11.2026). Without any I/O, so a host test can try it (test/vercmp).
 *
 * The version of a program of another project is text from outside ("0.5.6", but a pre-release or a build of someone's own may say "0.5.0-pre1", "v0.5.6",
 * "0.5.0+x"): comparing it must end for every text (the first version of this loop ran for ever on "0.5.0-pre1": audit 18.11.2026, two reviewers). */
#ifndef PS5TM_VERCMP_H
#define PS5TM_VERCMP_H

#include <stdlib.h>
#include <string.h>

/* 1 when version a is newer than b, numbers part by part ("0.5.5" against "0.5.4"; "" is the oldest; a leading "v" is skipped; text without digits after a
   number ("-pre1", "+x") ends the comparison: what came before decides, else equal). */
static inline int
ps5tm_ver_newer(const char *a, const char *b) {
  if(*a == 'v' || *a == 'V') a++;
  if(*b == 'v' || *b == 'V') b++;
  for(int part = 0; (*a || *b) && part < 16; part++) {
    char *ea, *eb;
    const long x = strtol(a, &ea, 10), y = strtol(b, &eb, 10);
    if(x != y) return x > y;
    if(ea == a && eb == b) break;                      /* neither side has a number here: the rest is no more number */
    a = ea;
    b = eb;
    if(*a == '.') a++;
    if(*b == '.') b++;
  }
  return 0;
}

/* 1 when the text starts with a digit (after an optional "v"): a version that can be compared at all. */
static inline int
ps5tm_ver_known(const char *v) {
  if(*v == 'v' || *v == 'V') v++;
  return *v >= '0' && *v <= '9';
}

/* 1 when this version of ShadowMountPlus puts the fakelib of a game and the fakelib of its backport folder together (1.7beta14 on, its commit
   1454763d, 23.12.2026: the backport's file wins where both have one of the same name). Every version before takes the backport's alone. The names
   its releases carry: "1.7alpha13fix1", "1.7beta13b", "1.7-beta5fix1", "1.7", a build in between "1.7beta14a-3-g1a2b3c". 1.7beta13b calls itself
   "1.17beta13b" (a slip in its tag). 0 for anything that is no version. */
static inline int
ps5tm_smp_ver_merges(const char *v) {
  if(*v == 'v' || *v == 'V') v++;
  if(*v < '0' || *v > '9' || !strncmp(v, "1.17beta13", 10)) return 0;
  char *e;
  const long major = strtol(v, &e, 10);
  if(*e != '.' || e[1] < '0' || e[1] > '9') return 0;
  const long minor = strtol(e + 1, &e, 10);
  if(major != 1 || minor != 7) return major > 1 || (major == 1 && minor > 7);
  if(*e == '-') e++;
  if(!strncmp(e, "beta", 4)) return strtol(e + 4, NULL, 10) >= 14;
  return *e != 'a' && *e != 't';                         /* alpha (also "aplha") and test come before every beta; "1.7", "1.7.1", "1.7rc1" after */
}

#endif
