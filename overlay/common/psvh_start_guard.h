/* Remembers whether a new build has run on this console before.
 *
 * A kernel panic leaves nothing behind. So until a build has worked for a few
 * minutes, it writes down what it is about to do. A note that still says
 * "trying" after the console was started again means that step took it down;
 * the loader then leaves translation off instead of doing the same again.
 * A build that has proven itself writes nothing any more.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stdio.h>
#include <string.h>
#ifndef _WIN32
#include <unistd.h>
#endif

typedef struct {
  const char *file;    /* the note, kept over a restart */
  const char *awake;   /* lives in memory: gone means the console restarted */
} psvh_guard_t;

typedef struct {
  char build[48], state[12], stage[96];
} psvh_guard_note_t;

#define PSVH_GUARD_OVERLAY {"/data/PSVIETHOA/start.txt", "/system_tmp/psvh_start_overlay"}
#define PSVH_GUARD_ENGINE  {"/data/thuyetminh/start.txt", "/system_tmp/psvh_start_engine"}

static inline int psvh_guard_read(const psvh_guard_t *g, psvh_guard_note_t *n) {
  memset(n, 0, sizeof *n);
  FILE *f = fopen(g->file, "r");
  if (!f) return 0;
  char line[160];
  while (fgets(line, sizeof line, f)) {
    line[strcspn(line, "\r\n")] = '\0';
    if (!strncmp(line, "build=", 6)) snprintf(n->build, sizeof n->build, "%s", line + 6);
    else if (!strncmp(line, "state=", 6)) snprintf(n->state, sizeof n->state, "%s", line + 6);
    else if (!strncmp(line, "stage=", 6)) snprintf(n->stage, sizeof n->stage, "%s", line + 6);
  }
  fclose(f);
  return n->state[0] != '\0';
}

/* On the disk when it returns: the next step may be the last one. */
static inline int psvh_guard_write(const psvh_guard_t *g, const char *build,
                                   const char *state, const char *stage) {
  char tmp[160];
  snprintf(tmp, sizeof tmp, "%s.tmp", g->file);
  FILE *f = fopen(tmp, "w");
  if (!f) return -1;
  int ok = fprintf(f, "build=%s\nstate=%s\nstage=%s\n", build, state, stage) > 0 && fflush(f) == 0;
#ifdef _WIN32
  remove(g->file);
#else
  ok = fsync(fileno(f)) == 0 && ok;
#endif
  ok = fclose(f) == 0 && ok;
  if (ok && rename(tmp, g->file) == 0) return 0;
  remove(tmp);
  return -1;
}

/* 1 = the console went down while this note was open. */
static inline int psvh_guard_died(const psvh_guard_t *g, psvh_guard_note_t *n) {
  if (!psvh_guard_read(g, n) || strcmp(n->state, "trying")) return 0;
  FILE *f = fopen(g->awake, "r");
  if (!f) return 1;
  fclose(f);
  return 0;
}

/* Before a step. 0 = this build is proven, nothing to write any more. */
static inline int psvh_guard_try(const psvh_guard_t *g, const char *build, const char *stage) {
  psvh_guard_note_t n;
  if (psvh_guard_read(g, &n) && !strcmp(n.state, "ok") && !strcmp(n.build, build)) return 0;
  FILE *f = fopen(g->awake, "w");
  if (!f) return 0;   /* without it every restart would look like a panic */
  fclose(f);
  psvh_guard_write(g, build, "trying", stage);
  return 1;
}
