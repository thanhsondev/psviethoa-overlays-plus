/* PSVIETHOA Thuyet Minh: see psvh_tm_launch.h.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "psvh_tm_launch.h"

#include "notify.h"
#include "psvh_lang_loader.h"
#include "psvh_tile.h"
#include "psvh_tm_assets.h"
#include "../common/log.h"
#include "../common/psvh_data_check.h"
#include "../common/psvh_pid.h"
#include "../common/psvh_start_guard.h"
#include "../common/psvh_version.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#define TM_TILE_ID     "FAKE08390"
#define ELFLDR_PORT    9021
#define TM_MODE_FILE   PSVH_TM_ROOT "/service_mode.txt"

/* "1", "0", or "0 crash" while it is off because of the last run. */
static void read_mode(char (*b)[16]) {
  memset(*b, 0, sizeof *b);
  int fd = open(TM_MODE_FILE, O_RDONLY);
  if (fd < 0) return;
  (void)!read(fd, *b, sizeof *b - 1);
  close(fd);
}

static void write_mode(const char *text) {
  int fd = open(TM_MODE_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0666);
  if (fd < 0) return;
  (void)!write(fd, text, strlen(text));
  close(fd);
}

int psvh_tm_get_mode(void) {
  char b[16];
  read_mode(&b);
  return b[0] != '0'; /* default ON */
}

void psvh_tm_set_mode(int on) { write_mode(on ? "1\n" : "0\n"); }

void psvh_tm_off_after_crash(void) {
  if (psvh_tm_get_mode()) write_mode("0 crash\n");
}

static int off_after_crash(void) {
  char b[16];
  read_mode(&b);
  return !strncmp(b, "0 crash", 7);
}

/* The start of the engine's answer, or 0 bytes. */
static int engine_get(const char *path, char *buf, size_t size) {
  int c = socket(AF_INET, SOCK_STREAM, 0);
  if (c < 0) return 0;
  struct timeval tv = {0, 800000};
  setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  setsockopt(c, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
  struct sockaddr_in a;
  memset(&a, 0, sizeof a);
  a.sin_family = AF_INET;
  a.sin_port = htons(PSVH_TM_PORT);
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  size_t got = 0;
  if (connect(c, (struct sockaddr *)&a, sizeof a) == 0) {
    char req[96];
    const int n = snprintf(req, sizeof req, "GET %s HTTP/1.0\r\n\r\n", path);
    if (send(c, req, (size_t)n, 0) == n) {
      ssize_t r;
      while (got + 1 < size && (r = recv(c, buf + got, size - 1 - got, 0)) > 0) got += (size_t)r;
    }
  }
  close(c);
  buf[got] = '\0';
  return got >= 12 && strncmp(buf, "HTTP/1.", 7) == 0 ? (int)got : 0;
}

static int engine_listening(void) {
  char buf[32];
  return engine_get("/api/tm/overlay.txt", buf, sizeof buf) > 0;
}

/* The ELF and the folder are copied separately, so one of them is easily
 * forgotten in an update. That looks like a fault of the program. */
static void compare_versions(void) {
  char buf[1024];
  for (int i = 0; i < 30; i++) {
    sleep(1);
    if (!engine_get("/api/tm/menu", buf, sizeof buf)) continue;
    char *v = strstr(buf, "\nversion=");
    if (!v) return;
    v += strlen("\nversion=");
    v[strcspn(v, "\r\n")] = '\0';
    if (!strcmp(v, PSVH_VERSION)) return;
    LOG_WARN("Ban khong khop: overlay %s, engine %s", PSVH_VERSION, v);
    notify_send(PSVH_T("PSVietHoa: hai phần không cùng bản (ELF %s, thư mục thuyetminh %s).\n"
                       "Chép lại thư mục thuyetminh của bản mới vào /data/ rồi khởi động lại PS5.",
                       "PSVietHoa: the two parts differ (ELF %s, thuyetminh folder %s).\n"
                       "Copy the thuyetminh folder of the new release to /data/, then restart the PS5."),
                PSVH_VERSION, v);
    return;
  }
}

int psvh_tm_check_json(char *out, size_t out_size) {
  psvh_bad_file_t bad[4];   /* the menu reads this answer into 512 bytes */
  int needed;
  const int count = psvh_data_check(PSVH_TM_ROOT, bad, 4, &needed);
  size_t n = (size_t)snprintf(out, out_size,
                              "{\"ok\":%s,\"mode\":%s,\"crashed\":%s,\"running\":%s,\"root\":\"" PSVH_TM_ROOT
                              "\",\"missing_count\":%d,\"missing\":[",
                              needed ? "false" : "true", psvh_tm_get_mode() ? "true" : "false",
                              off_after_crash() ? "true" : "false", engine_listening() ? "true" : "false", count);
  for (int i = 0; i < count && i < 4 && n < out_size; i++)
    n += (size_t)snprintf(out + n, out_size - n, "%s{\"file\":\"%s\",\"need\":%s,\"partly\":%s}", i ? "," : "",
                          bad[i].file, bad[i].need ? "true" : "false", bad[i].partly ? "true" : "false");
  if (n < out_size) snprintf(out + n, out_size - n, "]}");
  return needed;
}

/* Names the files on the TV. Returns how many of them the engine cannot do without. */
static int tell_bad_files(void) {
  psvh_bad_file_t bad[5];
  int needed, n = 0;
  const int count = psvh_data_check(PSVH_TM_ROOT, bad, 5, &needed);
  if (!count) return 0;
  char names[512] = "";
  for (int i = 0; i < count && i < 5; i++)
    n += snprintf(names + n, sizeof names - (size_t)n, "\n- %s%s", bad[i].file,
                  bad[i].partly ? PSVH_T(" (chép dở)", " (cut off)") : "");
  if (count > 5) snprintf(names + n, sizeof names - (size_t)n, PSVH_T("\n… và %d tệp khác", "\n… and %d more"), count - 5);
  LOG_WARN("Du lieu chua du: %d tep, %d tep bat buoc%s", count, needed, names);
  notify_send(needed ? PSVH_T("PSVietHoa: chưa đủ dữ liệu nên chưa bật được phần dịch. Chép lại vào /data/thuyetminh:%s",
                              "PSVietHoa: translation cannot start, data is incomplete. Copy to /data/thuyetminh again:%s")
                     : PSVH_T("PSVietHoa: vài tệp chưa chép đủ. Chép lại vào /data/thuyetminh:%s",
                              "PSVietHoa: some files are incomplete. Copy to /data/thuyetminh again:%s"),
              names);
  return needed;
}

/* Hand the engine ELF to elfldr, exactly like sending it from a PC. */
static int send_to_elfldr(const char *path, char *msg, size_t msg_size) {
  int fd = open(path, O_RDONLY);
  if (fd < 0) {
    snprintf(msg, msg_size, "không mở được %s", path);
    return -1;
  }
  struct stat st;
  fstat(fd, &st);
  size_t size = (size_t)st.st_size;
  unsigned char *buf = malloc(size);
  if (!buf) {
    close(fd);
    snprintf(msg, msg_size, "thiếu bộ nhớ (%zu byte)", size);
    return -1;
  }
  size_t got = 0;
  while (got < size) {
    ssize_t r = read(fd, buf + got, size - got);
    if (r <= 0) break;
    got += (size_t)r;
  }
  close(fd);
  if (got != size) {
    free(buf);
    snprintf(msg, msg_size, "đọc %s lỗi", path);
    return -1;
  }
  int c = socket(AF_INET, SOCK_STREAM, 0);
  struct sockaddr_in a;
  memset(&a, 0, sizeof a);
  a.sin_family = AF_INET;
  a.sin_port = htons(ELFLDR_PORT);
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (c < 0 || connect(c, (struct sockaddr *)&a, sizeof a) != 0) {
    if (c >= 0) close(c);
    free(buf);
    snprintf(msg, msg_size, "không gọi được elfldr (cổng %d)", ELFLDR_PORT);
    return -1;
  }
  size_t sent = 0;
  while (sent < size) {
    ssize_t w = send(c, buf + sent, size - sent, 0);
    if (w <= 0) break;
    sent += (size_t)w;
  }
  close(c);
  free(buf);
  if (sent != size) {
    snprintf(msg, msg_size, "gửi engine cho elfldr bị ngắt");
    return -1;
  }
  snprintf(msg, msg_size, "đã gửi tm_engine.elf (%zu byte) cho elfldr", size);
  return 0;
}

int psvh_tm_start_engine(char *msg, size_t msg_size) {
  psvh_tm_set_mode(1);
  if (engine_listening()) {
    snprintf(msg, msg_size, "engine đang chạy");
    return 0;
  }
  if (tell_bad_files()) {
    snprintf(msg, msg_size, "thiếu tệp trong " PSVH_TM_ROOT);
    return -2;
  }
  return send_to_elfldr(PSVH_TM_ROOT "/tm_engine.elf", msg, msg_size);
}

int psvh_tm_stop_engine(char *msg, size_t msg_size) {
  psvh_tm_set_mode(0);
  int c = socket(AF_INET, SOCK_STREAM, 0);
  int got_reply = 0;
  if (c >= 0) {
    struct timeval tv = {1, 0};
    setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(c, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(PSVH_TM_PORT);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(c, (struct sockaddr *)&a, sizeof a) == 0) {
      const char *req = "POST /api/tm/quit HTTP/1.0\r\nContent-Length: 0\r\n\r\n";
      (void)!send(c, req, strlen(req), 0);
      char buf[128];
      if (recv(c, buf, sizeof buf, 0) > 0) got_reply = 1;
    }
    close(c);
  }
  if (!got_reply) {
    const pid_t pid = psvh_pid_saved();
    if (pid > 1 && pid != getpid()) {
      static const psvh_guard_t guard = PSVH_GUARD_ENGINE;
      psvh_guard_note_t note;
      kill(pid, SIGKILL);
      /* It cannot close its own note any more. */
      if (psvh_guard_read(&guard, &note) && !strcmp(note.state, "trying"))
        psvh_guard_write(&guard, note.build, "idle", note.stage);
    }
  }
  snprintf(msg, msg_size, "đã tắt chế độ Thuyết Minh (0%% CPU/RAM)");
  return 0;
}

int psvh_tm_install_tile(void) {
  char msg[256];
  int rc = psvh_tile_install_custom(TM_TILE_ID, psvh_tm_icon_png, psvh_tm_icon_png_len,
                                    psvh_tm_param_json, psvh_tm_param_json_len, msg,
                                    sizeof msg);
  if (rc == 0) LOG_INFO("Tile Thuyet Minh: %s", msg);
  else LOG_WARN("Tile Thuyet Minh chua tao duoc (%d): %s", rc, msg);
  return rc;
}

static void *tm_thread(void *arg) {
  (void)arg;
  /* let the cheat service and the notifications go first */
  sleep(2);

  if (!psvh_tm_get_mode()) {
    LOG_INFO("Thuyet Minh: dang o che do TAT (tiet kiem CPU/RAM) — khong tu chay engine");
    return NULL;
  }

  char msg[256];
  int rc = -1;

  for (int attempt = 0; attempt < 3; attempt++) {
    rc = psvh_tm_start_engine(msg, sizeof msg);
    LOG_INFO("Thuyet Minh engine [try %d] (%d): %s", attempt + 1, rc, msg);
    if (rc == 0 || rc == -2) break;
    sleep(1);
  }
  if (rc == -2) return NULL;   /* told already, file by file */
  if (rc != 0)
    notify_send(PSVH_T("Thuyết Minh: không bật được engine — %s",
                       "Narration: could not start the engine — %s"), msg);
  else
    compare_versions();
  return NULL;
}

void psvh_tm_autostart(void) {
  pthread_t t;
  if (pthread_create(&t, NULL, tm_thread, NULL) == 0) pthread_detach(t);
}
