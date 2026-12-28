/* Is everything that belongs in /data/thuyetminh there, and whole?
 *
 * The folder is copied by hand over FTP, 600 MB of it, and a copy that breaks
 * off leaves files that exist but end too early. The release brings files.txt
 * with the size of every file, written by tools/pack_release.py:
 *     <size><TAB><path below the folder>
 * A folder without that list (older release) is checked for the names only.
 * A bigger file is somebody's own version and none of our business.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define PSVH_DATA_LIST "files.txt"

typedef struct {
  char file[72];
  int need;     /* nothing works without it */
  int partly;   /* there, but not all of it */
} psvh_bad_file_t;

/* An ELF tells its own length, so a fixed engine sent alone needs no new list. */
static inline int psvh_elf_whole(const char *path) {
  unsigned char h[64];
  FILE *f = fopen(path, "rb");
  if (!f) return 0;
  int ok = fread(h, 1, sizeof h, f) == sizeof h && !memcmp(h, "\177ELF\2\1", 6);
  unsigned long long phoff, shoff, end = 0;
  memcpy(&phoff, h + 32, 8);
  memcpy(&shoff, h + 40, 8);
  const unsigned phsize = h[54] | h[55] << 8, phnum = h[56] | h[57] << 8;
  const unsigned shsize = h[58] | h[59] << 8, shnum = h[60] | h[61] << 8;
  ok = ok && phnum && phsize == 56 && phoff < 4096;
  if (shoff) end = shoff + (unsigned long long)shsize * shnum;
  for (unsigned i = 0; ok && i < phnum; i++) {
    unsigned char p[56];
    unsigned long long at, size;
    ok = !fseek(f, (long)(phoff + i * phsize), SEEK_SET) && fread(p, 1, sizeof p, f) == sizeof p;
    memcpy(&at, p + 8, 8);
    memcpy(&size, p + 32, 8);
    if (ok && at + size > end) end = at + size;
  }
  fclose(f);
  struct stat st;
  return ok && stat(path, &st) == 0 && (unsigned long long)st.st_size >= end;
}

/* Fills bad[] with up to max files, the needed ones first, and returns how many
 * there are in all. *needed counts those that keep the engine from working. */
static inline int psvh_data_check(const char *root, psvh_bad_file_t *bad, int max, int *needed) {
  static const char *const known[] = {
    "tm_engine.elf", "models/ocr/det.ort", "models/ocr/rec.ort",
    "models/mt/opus-en-vi.bin", "models/tts/kokoro_vi_lite.ort",
    "models/tts/trada_enc.ort", "models/tts/piper_csa.ort",
  };
  const int names = (int)(sizeof known / sizeof *known);
  int found = 0, kept = 0;
  char path[256], line[160];
  *needed = 0;
  for (int pass = 0; pass < 2; pass++) {   /* needed files, then the rest */
    unsigned listed = 0;
    snprintf(path, sizeof path, "%s/" PSVH_DATA_LIST, root);
    FILE *list = fopen(path, "r");
    for (int i = 0;;) {
      const char *name;
      long long size = 1;
      if (list) {
        if (!fgets(line, sizeof line, list)) {
          fclose(list);
          list = NULL;
          continue;
        }
        char *tab = strchr(line, '\t');
        if (line[0] < '0' || line[0] > '9' || !tab) continue;
        name = tab + 1;
        tab[1 + strcspn(name, "\r\n")] = '\0';
        if (!*name || strpbrk(name, "\"\\") || strstr(name, "..")) continue;
        size = atoll(line);
        for (int k = 0; k < names; k++)
          if (!strcmp(name, known[k])) listed |= 1u << k;
      } else {
        if (i >= names) break;
        if (listed & 1u << i++) continue;
        name = known[i - 1];
      }
      const int engine = !strcmp(name, "tm_engine.elf");
      const int need = engine || !strncmp(name, "models/ocr/", 11);
      if (need == pass) continue;
      snprintf(path, sizeof path, "%s/%s", root, name);
      struct stat st;
      const int there = stat(path, &st) == 0 && (st.st_mode & S_IFMT) == S_IFREG && st.st_size > 0;
      if (there && (engine ? psvh_elf_whole(path) : st.st_size >= size)) continue;
      found++;
      *needed += need;
      if (kept >= max) continue;
      snprintf(bad[kept].file, sizeof bad[kept].file, "%s", name);
      bad[kept].need = need;
      bad[kept++].partly = there;
    }
  }
  return found;
}
