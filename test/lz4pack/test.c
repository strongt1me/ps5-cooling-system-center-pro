/* SPDX-License-Identifier: GPL-3.0-or-later
 * Host test of src/lz4pack.c: a made-up game folder is packed in place; the removal of its originals is interrupted and goes on later
 * ("Originale entfernen", review 16.12.2026: until then that was a dead end); then it is unpacked again and every file compared.
 * Usage: test <workdir>   (the work folder is made fresh) */
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "lz4pack.h"

static int g_fail, g_checks;
#define CHECK(c) do { g_checks++; if(!(c)) { g_fail++; printf("FAIL line %d: %s (%s)\n", __LINE__, #c, err); } } while(0)

static const struct { const char *rel; size_t size; int kind; } k_file[] = {   /* kind 0 text-like, 1 random; .bin and .dat stay loose in the automatic profile */
  { "data/a.txt", 100000, 0 }, { "data/big.tex", 5 * 1024 * 1024 + 77, 0 }, { "data/rand.tex", 700000, 1 },
  { "data/sub/b.mesh", 300000, 0 }, { "data/sub/c.mesh", 65536, 0 }, { "eboot.bin", 5000, 1 },
  { "levels/one.lvl", 400000, 0 }, { "levels/two.lvl", 400001, 1 }, { "sce_sys/param.json", 900, 0 },
};
#define NF (sizeof(k_file) / sizeof(k_file[0]))

static uint8_t
byte_at(size_t f, size_t i) {
  if(k_file[f].kind == 0) return (uint8_t)("the quick brown fox jumps over the lazy dog "[(i + (i >> 9) + f) % 44]);
  uint64_t x = (i + 1) * 0x9E3779B97F4A7C15ull + f * 77777;
  x ^= x >> 31; x *= 0xBF58476D1CE4E5B9ull; x ^= x >> 27;
  return (uint8_t)(x >> 13);
}

static void
path_of(char *p, size_t n, const char *root, size_t f) { snprintf(p, n, "%s/%s", root, k_file[f].rel); }

static void
make_file(const char *root, size_t f) {
  char p[PATH_MAX];
  path_of(p, sizeof(p), root, f);
  for(char *s = p + 1; *s; s++) if(*s == '/') { *s = 0; mkdir(p, 0777); *s = '/'; }
  FILE *o = fopen(p, "wb");
  if(!o) { perror(p); exit(2); }
  for(size_t i = 0; i < k_file[f].size; i++) fputc(byte_at(f, i), o);
  fclose(o);
}

static int
is_whole(const char *root, size_t f) {
  char p[PATH_MAX];
  path_of(p, sizeof(p), root, f);
  FILE *o = fopen(p, "rb");
  if(!o) return 0;
  size_t i = 0;
  int c, ok = 1;
  while((c = fgetc(o)) != EOF) if(i >= k_file[f].size || (uint8_t)c != byte_at(f, i++)) { ok = 0; break; }
  fclose(o);
  return ok && i == k_file[f].size;
}

static int
is_there(const char *root, size_t f) {
  char p[PATH_MAX];
  struct stat st;
  path_of(p, sizeof(p), root, f);
  return lstat(p, &st) == 0;
}

static void put32(FILE *f, uint32_t v) { for(int i = 0; i < 4; i++) fputc((int)(v >> (8 * i)) & 255, f); }
static void put64(FILE *f, uint64_t v) { for(int i = 0; i < 8; i++) fputc((int)(v >> (8 * i)) & 255, f); }

/* ampr_emu.index as amprindex.c lays it out, without the hash table (the packer reads the records and the paths) */
static void
make_index(const char *root, const char *upper) {      /* upper: the backport folder; a file there is named with its size */
  char p[PATH_MAX];
  snprintf(p, sizeof(p), "%s/" LZP_AMPR_INDEX, root);
  FILE *f = fopen(p, "wb");
  if(!f) { perror(p); exit(2); }
  uint32_t at = 0, blob = 0;
  for(size_t i = 0; i < NF; i++) blob += (uint32_t)strlen(k_file[i].rel) + 7;
  fwrite("AMPRIDX3", 1, 8, f);
  put32(f, 3); put32(f, 24); put64(f, NF); put64(f, blob); put64(f, 0); put64(f, 0);
  for(size_t i = 0; i < NF; i++) {
    char fp[PATH_MAX];
    struct stat st;
    uint64_t size = k_file[i].size;
    if(upper) path_of(fp, sizeof(fp), upper, i);
    if(upper && stat(fp, &st) == 0) size = (uint64_t)st.st_size;
    else {
      path_of(fp, sizeof(fp), root, i);
      if(stat(fp, &st) != 0) { perror(fp); exit(2); }
    }
    const uint32_t l = (uint32_t)strlen(k_file[i].rel) + 6;
    put32(f, at); put32(f, l); put64(f, size); put64(f, (uint64_t)st.st_mtime);
    at += l + 1;
  }
  for(size_t i = 0; i < NF; i++) { fputs("/app0/", f); fputs(k_file[i].rel, f); fputc(0, f); }
  fclose(f);
}

static void
flip(const char *root, size_t f, long at) {
  char p[PATH_MAX];
  path_of(p, sizeof(p), root, f);
  FILE *o = fopen(p, "r+b");
  if(!o) return;
  fseek(o, at, SEEK_SET);
  const int c = fgetc(o);
  fseek(o, at, SEEK_SET);
  fputc(c ^ 0x5a, o);
  fclose(o);
}

/* The packs end on a whole page: how many do, and how many end in leftovers (run.sh: as on the console's own drive). */
static void
pack_ends(const char *root, int *packs, int *dirty) {
  *packs = *dirty = 0;
  DIR *d = opendir(root);
  struct dirent *e;
  while(d && (e = readdir(d)) != NULL) {
    char p[PATH_MAX + 300];
    char magic[8] = "";
    snprintf(p, sizeof(p), "%s/%s", root, e->d_name);
    FILE *f = e->d_name[0] == '.' ? NULL : fopen(p, "rb");
    if(!f) continue;
    if(fread(magic, 1, 8, f) == 8 && !memcmp(magic, "AMPRDAT3", 8)) {
      uint8_t end[64];
      int all = 1;
      (*packs)++;
      if(fseek(f, -(long)sizeof(end), SEEK_END) == 0 && fread(end, 1, sizeof(end), f) == sizeof(end))
        for(size_t i = 0; i < sizeof(end); i++) if(end[i] != OLDBLOCKS_BYTE) all = 0;
      *dirty += all;
    }
    fclose(f);
  }
  if(d) closedir(d);
}

int
main(int argc, char **argv) {
  if(argc < 2) return 2;
  char root[PATH_MAX], cmd[PATH_MAX + 32], err[500] = "";
  snprintf(root, sizeof(root), "%s/game", argv[1]);
  snprintf(cmd, sizeof(cmd), "rm -rf '%s'", argv[1]);
  if(system(cmd) != 0) return 2;
  mkdir(argv[1], 0777);
  mkdir(root, 0777);
  for(size_t i = 0; i < NF; i++) make_file(root, i);
  make_index(root, NULL);

  lzc_cfg_t cfg;
  memset(&cfg, 0, sizeof(cfg));
  lzc_automatic(&cfg, 3, 16, 1);
  cfg.workers = 2;
  lzp_plan_t pl;
  lzp_stats_t st, vs;
  CHECK(lzp_plan(root, &cfg, &pl, NULL, err, sizeof(err)) == 0);
  CHECK(pl.pack_files > 3);
  CHECK(lzp_pack(root, root, &cfg, &st, NULL, err, sizeof(err)) == 0);
  CHECK(lzp_verify(root, root, &vs, NULL, err, sizeof(err)) == 0);

  int packs = 0, dirty = 0;
  pack_ends(root, &packs, &dirty);
  CHECK(packs > 0 && dirty == 0);

  {
    /* what a packing leaves when the power goes: its temporary files go, the finished set and the game's own files stay (review 30.12.2026) */
    static const char *const names[] = { "ampr_assets-007.pak" LZP_PART_SUFFIX, "ampr_assets.index" LZP_PART_SUFFIX, "ampr_assets.index.crc" LZP_PART_SUFFIX,
                                         "movie.bin" LZP_PART_SUFFIX, "ampr_zstd-000.pak" LZP_PART_SUFFIX };
    char p[PATH_MAX + 64];
    struct stat fs;
    for(size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
      snprintf(p, sizeof(p), "%s/%s", root, names[i]);
      FILE *f = fopen(p, "w");
      CHECK(f != NULL);
      if(f) { fputs("rest", f); fclose(f); }
    }
    snprintf(p, sizeof(p), "%s/ampr_assets-008.pak" LZP_PART_SUFFIX, root);
    CHECK(mkdir(p, 0777) == 0);                                 /* a folder of that name: none of ours */
    lzp_remove_parts(root);
    for(size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
      snprintf(p, sizeof(p), "%s/%s", root, names[i]);
      CHECK((stat(p, &fs) == 0) == (i >= 3));
      if(i >= 3) unlink(p);
    }
    snprintf(p, sizeof(p), "%s/ampr_assets-008.pak" LZP_PART_SUFFIX, root);
    CHECK(rmdir(p) == 0);
    int packs2 = 0, dirty2 = 0;
    pack_ends(root, &packs2, &dirty2);
    CHECK(packs2 == packs && dirty2 == 0);
    CHECK(lzp_verify(root, root, &vs, NULL, err, sizeof(err)) == 0);
  }

  lzp_list_t pk;
  CHECK(lzp_list(root, &pk, err, sizeof(err)) == 0);
  int packed[NF], goes[NF], n_goes = 0;
  for(size_t i = 0; i < NF; i++) {
    packed[i] = lzp_list_has(&pk, k_file[i].rel);
    goes[i] = packed[i] && !lzc_keep_on_disk(k_file[i].rel, k_file[i].size) && !lzc_root_launcher(root, k_file[i].rel);
    n_goes += goes[i];
  }
  CHECK(n_goes >= 4);
  CHECK(!packed[5] && !packed[8]);                              /* eboot.bin and sce_sys are never packed */
  lzp_list_free(&pk);

  /* the game was started while it was packed: all originals are there */
  CHECK(lzp_sources_left(root, root) == 1);

  /* interrupted: the first ones are gone, a later one is not */
  size_t first = NF, last = NF;
  for(size_t i = 0; i < NF; i++) if(goes[i]) { if(first == NF) first = i; last = i; }
  char p[PATH_MAX];
  path_of(p, sizeof(p), root, first);
  CHECK(unlink(p) == 0);
  CHECK(lzp_sources_left(root, root) == 1);
  CHECK(lzp_verify(root, root, &vs, NULL, err, sizeof(err)) != 0);       /* the plain check wants every original */
  err[0] = 0;
  CHECK(lzp_verify_left(root, root, &vs, NULL, err, sizeof(err)) == 0);
  CHECK(vs.files_packed == st.files_packed);                    /* the gone one was read in the packs all the same */

  /* an original that is no longer the packed one stops it */
  flip(root, last, 1234);
  CHECK(lzp_verify_left(root, root, &vs, NULL, err, sizeof(err)) != 0);
  flip(root, last, 1234);
  err[0] = 0;
  CHECK(lzp_verify_left(root, root, &vs, NULL, err, sizeof(err)) == 0);

  /* the rest goes */
  CHECK(lzp_remove_sources(root, root, 1, &vs, NULL, err, sizeof(err)) == 0);
  CHECK(vs.files_packed == (uint64_t)n_goes - 1);
  for(size_t i = 0; i < NF; i++) CHECK(is_there(root, i) == !goes[i]);
  CHECK(lzp_sources_left(root, root) == 0);
  CHECK(lzp_verify(root, NULL, &vs, NULL, err, sizeof(err)) == 0);

  /* and everything comes back from the packs */
  CHECK(lzp_unpack(root, root, &vs, NULL, err, sizeof(err)) == 0);
  for(size_t i = 0; i < NF; i++) CHECK(is_whole(root, i));
  CHECK(lzp_remove_set(root, err, sizeof(err)) == 0);
  CHECK(lzp_sources_left(root, root) == 0);                     /* no set, no leftovers */

  /* a backport folder (23.12.2026): one packed file is replaced there with another size, another is only there. Both are in the index and stay
     loose: from a pack the game's own would win over the replaced one, and the other cannot be packed */
  char up[PATH_MAX];
  snprintf(up, sizeof(up), "%s/backport", argv[1]);
  const uint64_t before = pl.pack_files;
  path_of(p, sizeof(p), up, first);
  for(char *s = p + 1; *s; s++) if(*s == '/') { *s = 0; mkdir(p, 0777); *s = '/'; }
  FILE *uf = fopen(p, "wb");
  CHECK(uf && fwrite("new", 1, 3, uf) == 3);
  if(uf) fclose(uf);
  make_file(up, last);
  path_of(p, sizeof(p), root, last);
  CHECK(unlink(p) == 0);
  make_index(root, up);
  err[0] = 0;
  CHECK(lzp_plan(root, &cfg, &pl, NULL, err, sizeof(err)) != 0 && strstr(err, "Index"));      /* not told of the folder: refused */
  cfg.upper = up;
  err[0] = 0;
  CHECK(lzp_plan(root, &cfg, &pl, NULL, err, sizeof(err)) == 0 && pl.pack_files == before - 2);
  CHECK(lzp_pack(root, root, &cfg, &st, NULL, err, sizeof(err)) == 0);
  CHECK(lzp_verify(root, root, &vs, NULL, err, sizeof(err)) == 0);
  CHECK(lzp_list(root, &pk, err, sizeof(err)) == 0);
  CHECK(!lzp_list_has(&pk, k_file[first].rel) && !lzp_list_has(&pk, k_file[last].rel) && pk.n == before - 2);
  lzp_list_free(&pk);
  CHECK(lzp_remove_sources(root, root, 1, &vs, NULL, err, sizeof(err)) == 0);
  CHECK(is_there(root, first));                                 /* the game's own stays too: the backport folder may be taken away */
  CHECK(lzp_unpack(root, root, &vs, NULL, err, sizeof(err)) == 0);
  for(size_t i = 0; i < NF; i++) CHECK(i == last || is_whole(root, i));
  cfg.upper = NULL;

  lzc_free(&cfg);
  printf("lz4pack: %d checks, %d failed\n", g_checks, g_fail);
  return g_fail ? 1 : 0;
}
