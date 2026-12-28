/* See psvh_start.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include "psvh_start.h"

#include "notify.h"
#include "psvh_lang_loader.h"
#include "psvh_tm_launch.h"
#include "../common/log.h"
#include "../common/psvh_start_guard.h"
#include "../common/psvh_version.h"

#include <ps5/kernel.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>

#define PROVEN_AFTER 180   /* seconds */

static const psvh_guard_t s_overlay = PSVH_GUARD_OVERLAY;
static const psvh_guard_t s_engine = PSVH_GUARD_ENGINE;
static char s_build[48];
static char s_stage[96];
static int s_trying, s_careful, s_seconds;

/* The end of a log is what counts, and a report has to stay small. */
static void add_file(FILE *out, const char *path, long most) {
  struct stat st;
  FILE *in = fopen(path, "rb");
  if (!in) return;
  char when[32] = "?";
  struct tm tmv;
  if (fstat(fileno(in), &st) == 0 && localtime_r(&st.st_mtime, &tmv))
    strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", &tmv);
  fprintf(out, "\n===== %s (%s)\n", path, when);
  if (fseek(in, 0, SEEK_END) == 0) {
    const long size = ftell(in);
    fseek(in, size > most ? size - most : 0, SEEK_SET);
  }
  char buf[4096];
  size_t n;
  while ((n = fread(buf, 1, sizeof buf, in)) > 0) fwrite(buf, 1, n, out);
  fclose(in);
}

/* Settings are left out on purpose: those of beta 1 can hold an API key. */
static void write_report(const psvh_guard_note_t *overlay, const psvh_guard_note_t *engine) {
  FILE *f = fopen(PSVH_REPORT_FILE, "w");
  if (!f) return;
  fprintf(f, "PSVietHoa %s\n", s_build);
  if (overlay) fprintf(f, "overlay: %s | %s\n", overlay->build, overlay->stage);
  if (engine) fprintf(f, "engine: %s | %s\n", engine->build, engine->stage);
  add_file(f, "/data/overlay/overlay.log", 48 * 1024);
  add_file(f, PSVH_TM_ROOT "/engine.log", 48 * 1024);
  add_file(f, PSVH_TM_ROOT "/boot.txt", 4 * 1024);
  add_file(f, PSVH_TM_ROOT "/crash.txt", 4 * 1024);
  fflush(f);
  fsync(fileno(f));
  fclose(f);
}

void psvh_start_begin(void) {
  psvh_guard_note_t overlay, engine;
  const uint32_t fw = kernel_get_fw_version();
  snprintf(s_build, sizeof s_build, "%s %s fw%x.%02x", PSVH_VERSION, PSVH_BUILD, fw >> 24, (fw >> 16) & 0xff);
  LOG_INFO("PSVietHoa %s", s_build);
  mkdir("/data/PSVIETHOA", 0777);

  const int bad_overlay = psvh_guard_died(&s_overlay, &overlay);
  const int bad_engine = psvh_guard_died(&s_engine, &engine);
  if (!bad_overlay && !bad_engine) return;

  /* The engine starts last, so its note is the closer one. */
  const char *stage = bad_engine ? engine.stage : overlay.stage;
  s_careful = 1;
  LOG_WARN("Lan truoc PS5 tat dot ngot khi dang: %s", stage);
  write_report(bad_overlay ? &overlay : NULL, bad_engine ? &engine : NULL);
  psvh_tm_off_after_crash();
  if (bad_engine) psvh_guard_write(&s_engine, engine.build, "idle", engine.stage);
  if (g_psvh_lang == PSVH_LANG_VI)
    notify_send("PSVietHoa: lần trước PS5 tắt đột ngột khi đang %s.\n"
                "Phần dịch đang tắt để an toàn, bật lại trong menu. Tệp báo lỗi: " PSVH_REPORT_FILE, stage);
  else
    notify_send("PSVietHoa: the PS5 went down during the last run.\n"
                "Translation is off to be safe, switch it on in the menu. Report file: " PSVH_REPORT_FILE);
}

int psvh_start_careful(void) { return s_careful; }

void psvh_start_stage(const char *stage) {
  snprintf(s_stage, sizeof s_stage, "%s", stage);
  s_trying = psvh_guard_try(&s_overlay, s_build, stage);
}

void psvh_start_tick(void) {
  if (!s_trying || ++s_seconds < PROVEN_AFTER) return;
  s_trying = 0;
  psvh_guard_write(&s_overlay, s_build, "ok", s_stage);
  LOG_INFO("Ban %s da chay on dinh %d giay", s_build, PROVEN_AFTER);
}

void psvh_start_stop(void) {
  psvh_guard_note_t n;
  if (!s_trying) return;
  s_trying = 0;
  /* A newer loader may be trying already; that note is not ours to close. */
  if (psvh_guard_read(&s_overlay, &n) && !strcmp(n.build, s_build) && !strcmp(n.stage, s_stage))
    psvh_guard_write(&s_overlay, s_build, "idle", s_stage);
}
