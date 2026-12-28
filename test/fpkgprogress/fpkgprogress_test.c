/* Host test of src/fpkgprogress.h: Dump Forge's job-wide progress as the two bars of the page (audit of the console, 18.11.2026). */
#include <stdio.h>
#include <stdint.h>

#include "fpkgprogress.h"

static int fails;
#define CHECK(c, ...) do { if(!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while(0)
/* the same text (not the same pointer: equal literals need not share storage) */
static int same(const char *a, const char *b) { return a && b && !strcmp(a, b); }

int
main(void) {
  /* the numbers of the run on the console: PPSA34356 unpacked from zstd, 17.51 GB of files, package 5.19 GB */
  const uint64_t F = 17513002957ull, E0 = 70052011831ull, W = 5192166199ull;
  ps5tm_fpkgprog_t p = {0};
  uint64_t d, t;

  /* first look at the compress pass: the game is a quarter of the job-wide total, the bar is at its start */
  ps5tm_fpkgprog_write(&p, 1, 400000000ull, E0, &d, &t);
  CHECK(t == E0 / 4 && t > F - 4 && t < F + 4, "game %llu", (unsigned long long)t);
  CHECK(d == 400000000ull, "done %llu", (unsigned long long)d);

  /* later in the pass: the job-wide total did not change, the count grows */
  ps5tm_fpkgprog_write(&p, 1, F / 2, E0, &d, &t);
  CHECK(d == F / 2 && t == E0 / 4, "half");
  /* the time to go uses these: half of the game left */
  CHECK(t - d == t / 2 + (t & 1), "left");

  /* the end of the compress pass: the bar is full */
  ps5tm_fpkgprog_write(&p, 1, F, E0, &d, &t);
  CHECK(d == t, "full at the end of compress (%llu of %llu)", (unsigned long long)d, (unsigned long long)t);

  /* the write pass: the job-wide count goes on, the total was renewed (17.5 + 2 x 5.19 + 17.5); the bar stays full and does not move */
  ps5tm_fpkgprog_write(&p, 0, F + W / 2, F + 2 * W + F, &d, &t);
  CHECK(d == t && t == E0 / 4, "stays full while the package is written");

  /* an estimate that was too low: the pass reads more than a quarter of the total, the bar stays at its end and the total grows */
  ps5tm_fpkgprog_t q = {0};
  ps5tm_fpkgprog_write(&q, 1, 1000, 8000, &d, &t);
  CHECK(t == 2000 && d == 1000, "small start");
  ps5tm_fpkgprog_write(&q, 1, 3000, 8000, &d, &t);
  CHECK(t == 3000 && d == 3000, "grown to what was read (%llu of %llu)", (unsigned long long)d, (unsigned long long)t);

  /* a first look in the write stage (a tiny game, the compress pass was over before the first look): the game is what was read so far */
  ps5tm_fpkgprog_t r = {0};
  ps5tm_fpkgprog_write(&r, 0, 5000, 12000, &d, &t);
  CHECK(t == 5000 && d == 5000, "first look in write");

  /* Dump Forge 0.7.3 with a game of 7.2 GB (its numbers of 28.12.2026, measured on the PC): the job-wide total is 21.7 GB, so a quarter of it said 5.4 GB and the
     bar was full with a quarter of the game still to come. The stage's own numbers are the image: the total stands still from the first look to the last */
  const uint64_t SJ = 21670870931ull, ST = 7180517376ull, SB = 7667712ull;       /* the job's total, the stage's, what was counted before the stage */
  CHECK(SJ / 4 < ST / 4 * 3 + ST / 100, "the old guess is about three quarters of the game");
  ps5tm_fpkgprog_t n = {0};
  ps5tm_fpkgprog_write_stage(&n, 1, 2530889045ull, ST, SB + 2530889045ull, SJ, &d, &t);
  CHECK(d == 2530889045ull && t == ST, "stage: %llu of %llu", (unsigned long long)d, (unsigned long long)t);
  ps5tm_fpkgprog_write_stage(&n, 1, SJ / 4 + 1, ST, SB + SJ / 4 + 1, SJ, &d, &t);
  CHECK(t == ST && d * 100 / t == 75, "where the old guess was full the bar says 75 %% (%llu %%)", (unsigned long long)(d * 100 / t));
  ps5tm_fpkgprog_write_stage(&n, 1, ST, ST, SB + ST, SJ, &d, &t);
  CHECK(d == ST && t == ST, "stage full at its end");
  ps5tm_fpkgprog_write_stage(&n, 1, ST + 5, ST, SB + ST + 5, SJ, &d, &t);
  CHECK(d == ST && t == ST, "never past its end");
  /* the stages after it have totals of their own (the package): the bar stays full and keeps the game's size */
  ps5tm_fpkgprog_write_stage(&n, 0, 1000, 3471242130ull, SB + ST + 1000, SJ, &d, &t);
  CHECK(d == ST && t == ST, "stays full while the package is written (%llu of %llu)", (unsigned long long)d, (unsigned long long)t);

  /* the first look falls before the stage's first byte: the guess, and the real size as soon as it is told */
  ps5tm_fpkgprog_t e = {0};
  ps5tm_fpkgprog_write_stage(&e, 1, 0, 0, SB, SJ, &d, &t);
  CHECK(t == SJ / 4 && d == SB, "no stage numbers yet: the guess");
  ps5tm_fpkgprog_write_stage(&e, 1, 100, ST, SB + 100, SJ, &d, &t);
  CHECK(t == ST && d == 100, "then the stage's own");
  /* an older Dump Forge tells no stage numbers at all: as before */
  ps5tm_fpkgprog_t o = {0};
  ps5tm_fpkgprog_write_stage(&o, 1, 0, 0, F / 2, E0, &d, &t);
  CHECK(d == F / 2 && t == E0 / 4, "an older Dump Forge");
  /* a tiny game whose compress pass was over before the first look */
  ps5tm_fpkgprog_t y = {0};
  ps5tm_fpkgprog_write_stage(&y, 0, 10, 900, 5000, 12000, &d, &t);
  CHECK(d == 5000 && t == 5000, "first look in write, with stage numbers");

  /* reading back: the bar starts at 0 where the check began and ends at the job's end */
  const uint64_t ET = F + 2 * W + F;                     /* the job-wide total after the write pass renewed it */
  ps5tm_fpkgprog_t c = {0};
  ps5tm_fpkgprog_check(&c, F + W, ET, &d, &t);
  CHECK(d == 0 && t == ET - (F + W), "check starts at 0 (%llu of %llu)", (unsigned long long)d, (unsigned long long)t);
  ps5tm_fpkgprog_check(&c, F + W + (ET - (F + W)) / 2, ET, &d, &t);
  CHECK(d * 2 >= t - 1 && d * 2 <= t + 1, "check at half");
  ps5tm_fpkgprog_check(&c, ET, ET, &d, &t);
  CHECK(d == t && t > 0, "check ends full");

  /* a total that is renewed lower than the count (a pass that came out smaller): never more than 100 %, never a negative size */
  ps5tm_fpkgprog_check(&c, ET + 10, ET, &d, &t);
  CHECK(d == t, "capped");
  ps5tm_fpkgprog_t z = {0};
  ps5tm_fpkgprog_check(&z, 500, 100, &d, &t);
  CHECK(t == 1 && d == 0, "total below the start of the check");

  /* an image with packs (19.11.2026): the measure pass ended at M, the write pass begins there; its size is a share of what the job still has to move */
  {
    const uint64_t M = 20000000000ull, REST = 150000000000ull;           /* measure moved 20 GB; 150 GB are left: the write pass, then the checks */
    ps5tm_fpkgprog_t w = {0};
    ps5tm_fpkgprog_packwrite(&w, 1, M, M + REST, &d, &t);                /* first look in the write stage: the bar is at its start */
    CHECK(d == 0 && t == REST / 100 * 35, "pack write starts at 0 (%llu of %llu)", (unsigned long long)d, (unsigned long long)t);
    ps5tm_fpkgprog_packwrite(&w, 1, M + t / 2, M + REST, &d, &t);
    CHECK(d == t / 2 || d == t / 2 + 1 || d + 1 == t / 2, "pack write at half");
    ps5tm_fpkgprog_packwrite(&w, 1, M + REST / 100 * 35, M + REST, &d, &t);
    CHECK(d == t, "the share's end: full");
    /* a pass that reads more than the share: the bar stays at its end and the total grows with it, never a count beyond the total */
    ps5tm_fpkgprog_packwrite(&w, 1, M + REST / 2, M + REST, &d, &t);
    CHECK(d == t && d == REST / 2, "past the share: capped (%llu of %llu)", (unsigned long long)d, (unsigned long long)t);
    /* a total that was renewed higher (a pass learned its size): the share grows and never shrinks */
    ps5tm_fpkgprog_t w2 = {0};
    ps5tm_fpkgprog_packwrite(&w2, 1, 100, 1100, &d, &t);
    const uint64_t t1 = t;
    ps5tm_fpkgprog_packwrite(&w2, 1, 200, 2100, &d, &t);
    CHECK(t >= t1 && d == 100, "the share grows with the total");
    ps5tm_fpkgprog_packwrite(&w2, 1, 300, 800, &d, &t);                  /* the total comes out lower again: not lower than before */
    CHECK(t >= t1 && d == 200 && d <= t, "the share does not shrink");
    /* quick check: most of what is left is the write pass */
    ps5tm_fpkgprog_t w3 = {0};
    ps5tm_fpkgprog_packwrite(&w3, 0, M, M + REST, &d, &t);
    CHECK(t == REST / 100 * 85, "quick: the write pass is most of the rest");
    /* nothing left, a total below the count, a first look at zero: no division, no underflow */
    ps5tm_fpkgprog_t w4 = {0};
    ps5tm_fpkgprog_packwrite(&w4, 1, 500, 100, &d, &t);
    CHECK(t >= 1 && d == 0 && d <= t, "total below the count");
    ps5tm_fpkgprog_t w5 = {0};
    ps5tm_fpkgprog_packwrite(&w5, 1, 0, 0, &d, &t);
    CHECK(t >= 1 && d == 0, "all zero");
    /* the count goes down (a pass that began again): the bar starts again from there */
    ps5tm_fpkgprog_t w6 = {0};
    ps5tm_fpkgprog_packwrite(&w6, 1, 1000, 100000, &d, &t);
    ps5tm_fpkgprog_packwrite(&w6, 1, 400, 100000, &d, &t);
    CHECK(d == 0 && d <= t, "count went down");
  }

  /* the measure pass of an image with packs (20.11.2026): the numbers are Dump Forge's own, as at the first event of the pass:
     done = what moved before it (0 here), total = pass + write (src) + checks (2 * src when every byte is read back) */
  {
    const uint64_t SRC = 6000000000ull;                                  /* the game's files by the plan */
    const uint64_t LZ = 5400000000ull;                                   /* LZ4: the packed files, read once (90 % of the game) */
    const uint64_t ZS = 2 * 5400000000ull;                               /* zstd: the same files, counted twice */
    ps5tm_fpkgprog_t m = {0};
    /* full check, LZ4: the length is exact (total - 3 * src) */
    ps5tm_fpkgprog_measure(&m, 1, 0, SRC, 0, LZ + 3 * SRC, &d, &t);
    CHECK(d == 0 && t == LZ, "measure LZ4 full: exact (%llu of %llu)", (unsigned long long)d, (unsigned long long)t);
    ps5tm_fpkgprog_measure(&m, 1, 0, SRC, LZ / 2, LZ + 3 * SRC, &d, &t);
    CHECK(d == LZ / 2 && t == LZ, "measure LZ4 half");
    ps5tm_fpkgprog_measure(&m, 1, 0, SRC, LZ, LZ + 3 * SRC, &d, &t);
    CHECK(d == t && t == LZ, "measure LZ4 end");
    /* zstd counts every file twice */
    ps5tm_fpkgprog_t z2 = {0};
    ps5tm_fpkgprog_measure(&z2, 1, 1, SRC, 0, ZS + 3 * SRC, &d, &t);
    CHECK(d == 0 && t == ZS, "measure zstd full: exact (%llu)", (unsigned long long)t);
    /* what moved before the pass (a scan that counted bytes) is not part of the bar: it starts where the pass began */
    ps5tm_fpkgprog_t b = {0};
    ps5tm_fpkgprog_measure(&b, 1, 0, SRC, 1000, 1000 + LZ + 3 * SRC, &d, &t);
    CHECK(d == 0 && t == LZ, "measure: base before the pass");
    ps5tm_fpkgprog_measure(&b, 1, 0, SRC, 1000 + LZ / 4, 1000 + LZ + 3 * SRC, &d, &t);
    CHECK(d == LZ / 4 && t == LZ, "measure: quarter after a base");
    /* a derived length above the guess (the plan's size was wrong) is not believed: the guess holds */
    ps5tm_fpkgprog_t w = {0};
    ps5tm_fpkgprog_measure(&w, 1, 0, SRC, 0, 9 * SRC, &d, &t);
    CHECK(t == SRC, "measure: derived above the guess -> the guess (%llu)", (unsigned long long)t);
    /* a quick check reads a sample of unknown size: the guess is the length (all files packed) */
    ps5tm_fpkgprog_t q = {0};
    ps5tm_fpkgprog_measure(&q, 0, 0, SRC, 0, SRC + SRC + SRC / 10, &d, &t);
    CHECK(t == SRC, "measure quick LZ4: the guess");
    ps5tm_fpkgprog_t qz = {0};
    ps5tm_fpkgprog_measure(&qz, 0, 1, SRC, 0, 2 * SRC + SRC + SRC / 10, &d, &t);
    CHECK(t == 2 * SRC, "measure quick zstd: the guess counts twice");
    /* the game's size is not known: the shares of the job (LZ4 full 1/4, zstd full 2/5, quick 1/2 and 2/3) */
    ps5tm_fpkgprog_t u1 = {0}, u2 = {0}, u3 = {0}, u4 = {0};
    ps5tm_fpkgprog_measure(&u1, 1, 0, 0, 0, 4000, &d, &t);
    CHECK(t == 1000, "measure without size, LZ4 full");
    ps5tm_fpkgprog_measure(&u2, 1, 1, 0, 0, 5000, &d, &t);
    CHECK(t == 2000, "measure without size, zstd full");
    ps5tm_fpkgprog_measure(&u3, 0, 0, 0, 0, 2000, &d, &t);
    CHECK(t == 1000, "measure without size, LZ4 quick");
    ps5tm_fpkgprog_measure(&u4, 0, 1, 0, 0, 3000, &d, &t);
    CHECK(t == 2000, "measure without size, zstd quick");
    /* the pass goes on past its estimate: the bar stays at its end, the total grows with it */
    ps5tm_fpkgprog_t o = {0};
    ps5tm_fpkgprog_measure(&o, 1, 0, SRC, 0, LZ + 3 * SRC, &d, &t);
    ps5tm_fpkgprog_measure(&o, 1, 0, SRC, LZ + 100, LZ + 3 * SRC, &d, &t);
    CHECK(d == t && d == LZ + 100, "measure past its estimate: capped (%llu of %llu)", (unsigned long long)d, (unsigned long long)t);
    /* all zero, a count below the total, a count that goes down: no division, no underflow */
    ps5tm_fpkgprog_t e1 = {0}, e2 = {0}, e3 = {0};
    ps5tm_fpkgprog_measure(&e1, 1, 0, 0, 0, 0, &d, &t);
    CHECK(t >= 1 && d == 0, "measure: all zero");
    ps5tm_fpkgprog_measure(&e2, 1, 0, SRC, 500, 100, &d, &t);
    CHECK(t >= 1 && d == 0 && d <= t, "measure: total below the count");
    ps5tm_fpkgprog_measure(&e3, 1, 0, SRC, 1000, 1000 + LZ + 3 * SRC, &d, &t);
    ps5tm_fpkgprog_measure(&e3, 1, 0, SRC, 400, 1000 + LZ + 3 * SRC, &d, &t);
    CHECK(d == 0 && d <= t, "measure: count went down");
  }

  /* Dump Forge 0.6.0 tells the stage's own bytes: taken as they are, never past the end; without them (an older version) the guess does it */
  {
    uint64_t d = 7, t = 7;
    CHECK(ps5tm_fpkgprog_stage(0, 0, &d, &t) == 0 && d == 7 && t == 7, "stage: nothing told, nothing changed");
    CHECK(ps5tm_fpkgprog_stage(500, 0, &d, &t) == 0, "stage: a count without a total is not a bar");
    CHECK(ps5tm_fpkgprog_stage(0, 4000, &d, &t) == 1 && d == 0 && t == 4000, "stage: start");
    CHECK(ps5tm_fpkgprog_stage(1000, 4000, &d, &t) == 1 && d == 1000 && t == 4000, "stage: a quarter");
    CHECK(ps5tm_fpkgprog_stage(4000, 4000, &d, &t) == 1 && d == t, "stage: end");
    CHECK(ps5tm_fpkgprog_stage(4100, 4000, &d, &t) == 1 && d == 4000 && t == 4000, "stage: never past the end");
  }

  /* The PS4 package: one write stage for two passes (2 * files), then the package compared. The writing bar runs to its end with the files, the check bar
     through the digests and the comparison, and neither goes back. */
  {
    const uint64_t F = 5010554880ull, P = 5023268864ull;
    uint64_t d = 7, t = 7;
    CHECK(ps5tm_fpkgprog_ps4write(0, 0, &d, &t) == 0 && d == 7 && t == 7, "ps4: nothing told, nothing changed");
    CHECK(ps5tm_fpkgprog_ps4write(0, 1, &d, &t) == 0 && d == 7 && t == 7, "ps4: the stage's mark is not a bar");
    CHECK(ps5tm_fpkgprog_ps4write(0, 2 * F, &d, &t) == 1 && d == 0 && t == F, "ps4: start");
    CHECK(ps5tm_fpkgprog_ps4write(F / 2, 2 * F, &d, &t) == 1 && d == F / 2 && t == F, "ps4: half of the files is half of the bar");
    CHECK(ps5tm_fpkgprog_ps4write(F - 1, 2 * F, &d, &t) == 1 && d == F - 1 && t == F, "ps4: the last file");
    CHECK(ps5tm_fpkgprog_ps4write(F, 2 * F, &d, &t) == 2 && d == 0 && t == 2 * F, "ps4: the digests begin the check");
    CHECK(ps5tm_fpkgprog_ps4write(2 * F, 2 * F, &d, &t) == 2 && d == F && t == 2 * F, "ps4: the digests end at the check's half");
    CHECK(ps5tm_fpkgprog_ps4write(3 * F, 2 * F, &d, &t) == 2 && d == F && t == 2 * F, "ps4: never past the half");
    CHECK(ps5tm_fpkgprog_ps4check(0, 0, &d, &t) == 0 && d == F, "ps4 check: nothing told, nothing changed");
    CHECK(ps5tm_fpkgprog_ps4check(0, P, &d, &t) == 1 && d * 2 == t, "ps4 check: goes on at the half");
    CHECK(ps5tm_fpkgprog_ps4check(P, P, &d, &t) == 1 && d == t && t == 2 * P, "ps4 check: end");
    CHECK(ps5tm_fpkgprog_ps4check(P + 9, P, &d, &t) == 1 && d == t, "ps4 check: never past the end");
  }
  /* Dump Forge 0.7.0 writes the PS4 package with its own stages: the image in "compress", its digests in "write", then "verify" */
  {
    const uint64_t I = 5012000768ull;
    uint64_t d = 7, t = 7;
    CHECK(ps5tm_fpkgprog_ps4stage("compress", 0, 0, 0, &d, &t) == 0 && d == 7 && t == 7, "ps4 0.7: nothing told, nothing changed");
    CHECK(ps5tm_fpkgprog_ps4stage("plan", 0, 1, 1, &d, &t) == 0 && d == 7, "ps4 0.7: another stage is no bar");
    CHECK(ps5tm_fpkgprog_ps4stage("compress", 0, I / 4, I, &d, &t) == 1 && d == I / 4 && t == I, "ps4 0.7: the writing bar is the image");
    CHECK(ps5tm_fpkgprog_ps4stage("compress", 0, I + 5, I, &d, &t) == 1 && d == I, "ps4 0.7: never past the end");
    CHECK(ps5tm_fpkgprog_ps4stage("write", 0, I / 2, I, &d, &t) == 2 && d == I / 2 && t == 2 * I, "ps4 0.7: the digests are the check's first half");
    CHECK(ps5tm_fpkgprog_ps4stage("write", 0, I, I, &d, &t) == 2 && d * 2 == t, "ps4 0.7: the digests end at the half");
    /* compressed (0.7.1): both passes of "compress" on one scale of twice the image, shown in the game's own bytes */
    CHECK(ps5tm_fpkgprog_ps4stage("compress", 1, I, 2 * I, &d, &t) == 1 && d == I / 2 && t == I, "ps4 0.7.1: the first pass ends at the half");
    CHECK(ps5tm_fpkgprog_ps4stage("compress", 1, 2 * I, 2 * I, &d, &t) == 1 && d == I && t == I, "ps4 0.7.1: the second one at the end");
    CHECK(ps5tm_fpkgprog_ps4stage("write", 1, I / 2, I, &d, &t) == 2 && d == I / 2 && t == 2 * I, "ps4 0.7.1: the digests as before");
    d = t = 7;
    CHECK(ps5tm_fpkgprog_ps4stage("compress", 1, 0, 1, &d, &t) == 0 && d == 7 && t == 7, "ps4 0.7.1: a scale of one is no bar");
    /* the check bar of a compressed package (22.12.2026): 2 GB of package read for its digests, then 5 GB of files compared; one length from the start */
    const uint64_t P = 2000000000ull, F = 5000000000ull;
    ps5tm_fpkgprog_ps4hash(P / 2, P, F, &d, &t);
    CHECK(d == P / 2 && t == P + F, "ps4 check: the first reading on the whole length");
    ps5tm_fpkgprog_ps4hash(P + 9, P, F, &d, &t);
    CHECK(d == P && t == P + F, "ps4 check: the first reading ends where the second begins");
    CHECK(ps5tm_fpkgprog_ps4compare(P, 0, F, &d, &t) == 1 && d == P && t == P + F, "ps4 check: no jump at the change");
    CHECK(ps5tm_fpkgprog_ps4compare(P, F + 1, F, &d, &t) == 1 && d == t, "ps4 check: it ends at the end");
    ps5tm_fpkgprog_ps4hash(P / 4, P, 0, &d, &t);
    CHECK(d == P / 4 && t == 2 * P, "ps4 check: files not known, as long as the package");
    d = t = 7;
    CHECK(ps5tm_fpkgprog_ps4compare(P, 0, 0, &d, &t) == 0 && d == 7 && t == 7, "ps4 check: nothing told, nothing changed");
  }
  /* Only a game (CATEGORY "gd") becomes a PS4 package: the plan's reason for any other category, and the same words for Dump Forge's refusal (19.12.2026:
     a PS2 classic, "gdo", was offered and refused two seconds after the start) */
  {
    CHECK(ps5tm_ps4pkg_category_why("gd") == NULL, "category: a game has no reason");
    CHECK(ps5tm_ps4pkg_category_why("") == NULL && ps5tm_ps4pkg_category_why(NULL) == NULL, "category: none read, Dump Forge decides");
    CHECK(same(ps5tm_ps4pkg_category_why("gp"), ps5tm_ps4pkg_refusal_why("this is a PS4 update (CATEGORY gp), and only a game")), "category: update");
    CHECK(same(ps5tm_ps4pkg_category_why("ac"), ps5tm_ps4pkg_refusal_why("this is a PS4 add-on (CATEGORY ac), and only a game")), "category: add-on");
    CHECK(ps5tm_ps4pkg_category_why("gdo") != NULL, "category: a PS2 classic is greyed out");
    CHECK(same(ps5tm_ps4pkg_category_why("gdo"), ps5tm_ps4pkg_refusal_why("this isn't a PS4 game: its param.sfo says CATEGORY \"gdo\", where a game says \"gd\"")),
          "category: the PS2 classic gets the same words before and after the start");
    CHECK(!same(ps5tm_ps4pkg_category_why("gdo"), ps5tm_ps4pkg_category_why("gp")) && !same(ps5tm_ps4pkg_category_why("gdo"), ps5tm_ps4pkg_category_why("ac")),
          "category: a PS2 classic is neither an update nor an add-on");
    CHECK(same(ps5tm_ps4pkg_category_why("gde"), ps5tm_ps4pkg_category_why("gdo")), "category: any other category is no game either");
    CHECK(same(ps5tm_ps4pkg_category_why("gp"), ps5tm_ps4pkg_refusal_why("a PS4 update holds only the changed files")), "category: 0.7.0's own update text");
    CHECK(same(ps5tm_ps4pkg_category_why("ac"), ps5tm_ps4pkg_refusal_why("only a PS4 game becomes a package")), "category: 0.7.0's own add-on text");
    CHECK(ps5tm_ps4pkg_refusal_why("this isn't a PS4 game: it has no sce_sys/param.sfo") == NULL, "refusal: no param.sfo keeps Dump Forge's own words");
    CHECK(ps5tm_ps4pkg_refusal_why("disk full") == NULL && ps5tm_ps4pkg_refusal_why(NULL) == NULL, "refusal: another error is not a category");
    /* Dump Forge 0.7.3: the word "this is the whole game" refused (its two texts, ps4.rs); the first names "(CATEGORY gp)" and is no update's reason */
    {
      const char *not_upd = ps5tm_ps4pkg_refusal_why("the whole game with its update installed is for a PS4 source whose param.sfo says it is an update (CATEGORY gp)");
      const char *only = ps5tm_ps4pkg_refusal_why("the whole game with its update installed is converted from a folder, image or archive: not from a .pkg, with a base game, or by another job");
      CHECK(not_upd != NULL && same(not_upd, only), "refusal: the whole game, both texts say the same");
      CHECK(!same(not_upd, ps5tm_ps4pkg_category_why("gp")), "refusal: the whole game refused is not the update's reason");
      CHECK(strstr(ps5tm_ps4pkg_category_why("gp"), "Das ist das ganze Spiel") != NULL && strstr(not_upd, "Das ist das ganze Spiel") != NULL, "the update's reason and the refusal name the switch");
      CHECK(same(ps5tm_ps4pkg_category_why("gp"), ps5tm_ps4pkg_refusal_why("a PS4 update holds only the files it changed: merge it into its game; if this folder or image is the whole game with its update installed, say so")),
            "refusal: 0.7.3's update text, which names the whole game too, is the update's reason");
    }
  }

  printf(fails ? "%d FAILED\n" : "all passed\n", fails);
  return fails != 0;
}
