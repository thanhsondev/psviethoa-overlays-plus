/* Which process is the engine? A number alone is not enough: after a restart,
 * or after the engine ended, the same number belongs to something else, and
 * killing that can take the console down. So its name and start time are kept
 * too, in memory that is empty after a restart.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <sys/sysctl.h>
#include <sys/user.h>

#define PSVH_ENGINE_PID "/system_tmp/psvh_engine.pid"

/* "<pid> <seconds> <microseconds> <name>", or nothing when it does not run. */
static inline int psvh_pid_describe(pid_t pid, char *out, size_t size) {
  int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, pid};
  union {
    struct kinfo_proc ki;
    char room[4096];   /* the console may know a longer record than the SDK */
  } u;
  size_t len = sizeof u;
  memset(&u, 0, sizeof u);
  if (sysctl(mib, 4, &u, &len, NULL, 0) != 0 || len == 0 || u.ki.ki_pid != pid) return 0;
  snprintf(out, size, "%d %lld %ld %.19s", (int)pid, (long long)u.ki.ki_start.tv_sec,
           (long)u.ki.ki_start.tv_usec, u.ki.ki_comm);
  return 1;
}

static inline void psvh_pid_save(pid_t pid) {
  char text[96];
  if (!psvh_pid_describe(pid, text, sizeof text)) return;
  FILE *f = fopen(PSVH_ENGINE_PID, "w");
  if (!f) return;
  fprintf(f, "%s\n", text);
  fclose(f);
}

/* The process that wrote the note, or 0 when it is gone. */
static inline pid_t psvh_pid_saved(void) {
  char kept[96] = "", now[96] = "";
  FILE *f = fopen(PSVH_ENGINE_PID, "r");
  if (!f) return 0;
  if (!fgets(kept, sizeof kept, f)) kept[0] = '\0';
  fclose(f);
  kept[strcspn(kept, "\r\n")] = '\0';
  int pid = 0;
  if (sscanf(kept, "%d", &pid) != 1 || pid <= 1) return 0;
  return psvh_pid_describe((pid_t)pid, now, sizeof now) && !strcmp(kept, now) ? (pid_t)pid : 0;
}
