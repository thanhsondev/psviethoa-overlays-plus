/* Thuyet Minh HTTP API and subtitle watcher.
 * Changed crops feed a per-region tracker. Vietnamese lines go directly
 * to speech, while the translation worker processes other lines in order.
 * See API.md for the HTTP contract.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "tm_service.h"
#include "tm_thread.h"

#include "tm_capture.h"
#include "tm_dialogue.hpp"
#include "tm_file.hpp"
#include "tm_mode.hpp"
#include "tm_saved.hpp"
#include "tm_speech.hpp"
#include "tm_voice.hpp"
#include "tm_ocr.h"
#include "tm_screen.hpp"
#include "tm_screen.h"
#include "tm_translate.h"
#include "tm_local_mt.h"
#include "tm_tts.h"
#include "../common/psvh_pid.h"
#include "../common/psvh_start_guard.h"

#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <sys/user.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>

#include <dirent.h>
#include <errno.h>
#include <ps5/kernel.h>
#include <ps5/klog.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include "third_party/stb_image_write.h"

extern "C" {
typedef struct {
  uint32_t app_id;
  uint64_t unknown1;
  char title_id[14];
  char padding[0x60];
} tm_app_info_t;
int sceKernelGetAppInfo(pid_t pid, tm_app_info_t* info);
}

namespace {

constexpr int kMaxRegions = 8;
constexpr int kLogMax = 30;
const char* const kModelsOcr = TM_ROOT "/models/ocr";
const char* const kModelsTts = TM_ROOT "/models/tts";

/* ------------------------------------------------------------- utilities */

double now_ms() {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

bool file_exists(const char* p) {
  struct stat st;
  return stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

std::string json_esc(const std::string& s) {
  std::string o;
  o.reserve(s.size() + 8);
  for (unsigned char c : s) {
    switch (c) {
      case '"': o += "\\\""; break;
      case '\\': o += "\\\\"; break;
      case '\n': o += "\\n"; break;
      case '\r': o += "\\r"; break;
      case '\t': o += "\\t"; break;
      default:
        if (c < 0x20) {
          char b[8];
          snprintf(b, sizeof b, "\\u%04x", c);
          o += b;
        } else {
          o += (char)c;
        }
    }
  }
  return o;
}

/* --- tiny tolerant JSON readers (bodies come from our own web page) --- */

const char* json_find(const char* s, const char* key) {
  std::string pat = std::string("\"") + key + "\"";
  const char* p = s;
  while ((p = strstr(p, pat.c_str())) != nullptr) {
    const char* q = p + pat.size();
    while (*q == ' ' || *q == '\t' || *q == '\n' || *q == '\r') q++;
    if (*q == ':') {
      q++;
      while (*q == ' ' || *q == '\t' || *q == '\n' || *q == '\r') q++;
      return q;
    }
    p = q;
  }
  return nullptr;
}

bool json_num(const char* s, const char* key, double* out) {
  const char* v = json_find(s, key);
  if (!v) return false;
  if (*v == '"') v++;
  char* end = nullptr;
  double d = strtod(v, &end);
  if (end == v) return false;
  *out = d;
  return true;
}

bool json_bool(const char* s, const char* key, bool* out) {
  const char* v = json_find(s, key);
  if (!v) return false;
  if (!strncmp(v, "true", 4) || *v == '1') { *out = true; return true; }
  if (!strncmp(v, "false", 5) || *v == '0') { *out = false; return true; }
  return false;
}

void put_utf8(std::string& o, unsigned cp) {
  if (cp < 0x80) o += (char)cp;
  else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F)); }
  else { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
}

bool json_str(const char* s, const char* key, std::string* out) {
  const char* v = json_find(s, key);
  if (!v || *v != '"') return false;
  v++;
  std::string o;
  while (*v && *v != '"') {
    if (*v == '\\' && v[1]) {
      v++;
      switch (*v) {
        case 'n': o += '\n'; break;
        case 't': o += '\t'; break;
        case 'r': break;
        case 'u': {
          unsigned cp = 0;
          for (int i = 1; i <= 4 && v[i]; i++) {
            char c = v[i];
            cp = cp * 16 + (unsigned)(c >= 'a' ? c - 'a' + 10 : c >= 'A' ? c - 'A' + 10 : c - '0');
          }
          put_utf8(o, cp);
          v += 4;
          break;
        }
        default: o += *v;
      }
      v++;
    } else {
      o += *v++;
    }
  }
  *out = o;
  return true;
}

/* Split the objects of a JSON array that starts at `p` ('['). */
std::vector<std::string> json_objects(const char* p) {
  std::vector<std::string> out;
  if (!p || *p != '[') return out;
  int depth = 0;
  bool in_str = false;
  const char* start = nullptr;
  for (const char* q = p + 1; *q; q++) {
    char c = *q;
    if (in_str) {
      if (c == '\\' && q[1]) q++;
      else if (c == '"') in_str = false;
      continue;
    }
    if (c == '"') in_str = true;
    else if (c == '{') { if (depth++ == 0) start = q; }
    else if (c == '}') { if (--depth == 0 && start) out.emplace_back(start, (size_t)(q - start + 1)); }
    else if (c == ']' && depth == 0) break;
  }
  return out;
}

using namespace tm_dialogue;

std::string clean_field(const std::string& s) {
  std::string o = s;
  for (char& c : o)
    if (c == '|' || c == '\n' || c == '\r') c = ' ';
  return o;
}

/* ------------------------------------------------------------- state */

struct Region {
  int x = 320, y = 860, w = 1280, h = 150;
  bool on = true;
  std::string name = "Phụ đề chính";
  bool floats = false;       /* nobody placed it: it may move to where the subtitles are */
  /* runtime, not saved */
  std::string text;
  float conf = 0;
  double at = 0;
  SubBox seen;               /* where its last line stood, may stick out of the region */
  unsigned line = 0;         /* the subtitle that stands there now, 0 = none */
  bool menu = false;         /* a menu stands there now: its rows are not subtitles */
  double menu_at = 0;        /* when text was last seen in it */
};

struct Settings {
  bool enabled = true;       /* master OCR + translation/narration toggle */
  bool debug = false;        /* show green OCR region box on TV */
  bool skip_speaker = true;  /* strip "Speaker: dialogue" prefix before speaking */
  bool tts_enabled = true;   /* read Vietnamese voiceover via HDMI audio */
  bool sub_enabled = true;   /* show translated Vietnamese subtitle on PS5 TV */
  bool sub_cover = false;    /* true = cover OCR region box; false = bottom cinema bar */
  bool sub_show_src = false; /* also show original English line above Vietnamese */
  int sub_size = 32;         /* TV subtitle font size (20..54) */
  int sub_y = 928;           /* TV subtitle Y position when !sub_cover */
  int sub_bg = 100;          /* TV subtitle black background opacity (0..100%) */
  bool sub_match = false;    /* subtitle in the place, colours and size of the original */
  bool menu_tr = false;      /* translate every text of the game's menus in its place */
  std::string sub_color = "#FFFFFF";
  std::string voice;
  double speed = 1.0;
  int volume = 100;
  double min_conf = 0.68;
  int stable_ms = 60;
  int hz = 30;
  int tr_mode_on = TM_TR_HYBRID;  /* what to return to after "already Vietnamese" */
  TmTrConfig tr;
};

static bool detect_ps5_pro() {
  uint64_t mem = 0;
  size_t sz = sizeof(mem);
  int mib[2] = {CTL_HW, HW_PHYSMEM};
  if (sysctl(mib, 2, &mem, &sz, nullptr, 0) == 0 && mem > (16ULL << 30)) {
    return true;
  }
  return false;
}
static bool g_is_pro = false;

/* Strip leading "Speaker: text" prefix when it looks like a character name. */
std::string strip_speaker_prefix(const std::string& s) {
  size_t colon = std::string::npos;
  size_t colon_len = 1;
  size_t lim = std::min(s.size(), (size_t)44);
  for (size_t i = 0; i < lim; i++) {
    if (s[i] == ':') { colon = i; colon_len = 1; break; }
    if (i + 2 < s.size() && (unsigned char)s[i] == 0xEF &&
        (unsigned char)s[i + 1] == 0xBC && (unsigned char)s[i + 2] == 0x9A) {
      colon = i; colon_len = 3; break; /* fullwidth '：' */
    }
  }
  if (colon == std::string::npos || colon == 0) return s;
  /* Do not strip times like "12:30" */
  if (colon + colon_len < s.size() &&
      s[colon - 1] >= '0' && s[colon - 1] <= '9' &&
      s[colon + colon_len] >= '0' && s[colon + colon_len] <= '9') {
    return s;
  }
  int words = 0;
  bool in_w = false;
  for (size_t i = 0; i < colon; i++) {
    char c = s[i];
    if (c == '.' || c == '!' || c == '?' || c == ',' || c == ';') return s;
    if (c == ' ' || c == '\t') { in_w = false; }
    else if (!in_w) { in_w = true; words++; }
  }
  if (words == 0 || words > 4) return s;
  size_t rest = colon + colon_len;
  while (rest < s.size() && (s[rest] == ' ' || s[rest] == '\t')) rest++;
  if (rest >= s.size()) return s;
  return s.substr(rest);
}

struct LogEntry {
  double at;
  int region;
  std::string text;
  std::string src_text;
  std::string engine;
  float conf;
};

std::mutex g_mu;  /* guards everything below */
Settings g_set;
// Keep existing credentials on disk for rollback. Never expose them to the
// translation worker, the web UI or the state endpoint.
std::string g_legacy_ini;
std::vector<Region> g_regions;
std::deque<LogEntry> g_log;
std::string g_title;        /* running game, "" on the home screen */
std::string g_profile = "default";
std::string g_profile_catalog_id; /* per-title bound ps5tiengviet catalog id */
bool g_editing = false;
unsigned g_regions_gen = 1;
unsigned g_qr_seq = 0;      /* bumped when phone/web asks to re-show QR on TV */
float g_det_ms = 0, g_rec_ms = 0;
std::atomic<bool> g_quit{false};
int g_server_fd = -1;

/* Active translated subtitle displayed on PS5 TV (polled via /api/tm/overlay.txt) */
struct ActiveSub {
  std::string vi;
  std::string src;
  std::string source;
  int reg_idx = 0;
  SubBox box;
  double shown_at = 0;
  double expires_at = 0;
  unsigned id = 0;
  bool there = false;        /* the original is on the screen */
} g_sub;
unsigned g_sub_ids = 0;
double g_line_at = 0;       /* when dialogue last had something new */

/* Async translation job queue so model inference never blocks the OCR watch thread */
struct PendingTrJob {
  int reg_idx = 0;
  unsigned line = 0;         /* its number, known to the screen reader */
  std::string raw_acc;
  std::string fresh;
  float conf = 0.0f;
  SubBox box;
  unsigned generation;
  unsigned speech_epoch;
  bool vietnamese = false;   /* the game speaks Vietnamese: only for the voice */
};
unsigned g_speech_epoch = 0;

/* What a line is. The reader looks around while the line is being translated. */
struct Verdict { unsigned line; bool menu, voice; };
std::deque<Verdict> g_verdicts;

const Verdict* verdict_locked(unsigned line) {
  for (const Verdict& v : g_verdicts) if (v.line == line) return &v;
  return nullptr;
}
unsigned g_translation_overflow = 0;
bool g_tts_loading = true;
bool g_starting = true;     /* text reader and voices are still loading */
bool g_installing = false;  /* new data is being checked after an update */
bool g_live = false;        /* the running game shows moving pictures */
bool g_ready_pending = false;
bool g_settings_saved = true;

/* A short message for the TV. The overlay owns the words and the language. */
struct Notice {
  unsigned seq = 0;
  double at = 0;
  const char* code = "";
  int packs = 0, saved = 0;
} g_notice;
bool g_release_requested = false;
bool g_preload_requested = false;
SpokenGuard g_spoken;
std::condition_variable g_job_cv;
std::deque<PendingTrJob> g_jobs;

tm_mode::Switches switches_locked() {
  return {g_set.enabled, g_set.tts_enabled, g_set.sub_enabled, g_set.tr.mode, g_set.tr_mode_on};
}

void set_switches_locked(const tm_mode::Switches& sw) {
  g_set.enabled = sw.enabled;
  g_set.tts_enabled = sw.speak;
  g_set.sub_enabled = sw.subtitles;
  g_set.tr.mode = sw.translate;
  g_set.tr_mode_on = sw.translate_on;
}

bool working_locked() { return tm_mode::current(switches_locked()) != tm_mode::Off; }
bool speaks_locked() { return working_locked() && g_set.tts_enabled; }
bool uses_ai_locked() { return working_locked() && g_set.tr.mode == TM_TR_HYBRID; }

void notify_locked(const char* code, int packs = 0, int saved = 0) {
  g_notice = Notice{g_notice.seq + 1, now_ms(), code, packs, saved};
}

// g_mu serializes publishing, cancelling and the final post-translation check.
void reset_dialogue_locked() {
  ++g_regions_gen;
  g_jobs.clear();
  g_sub = {};
  tm_tts_stop();
}

// `source` is the line as the game shows it.
void narrate_locked(const std::string& text, const std::string& source) {
  if (!g_set.tts_enabled || (!g_tts_loading && !tm_tts_ready()) || text.empty()) return;
  if (g_spoken.repeats(source, now_ms())) return;
  tm_tts_say(text.c_str(), g_set.voice.c_str(), (float)g_set.speed, g_set.volume, 2);
}

/* ------------------------------------------------------------- logging */

std::mutex g_log_mu;

}  // namespace

extern "C" void tm_log(const char* fmt, ...) {
  std::lock_guard<std::mutex> g(g_log_mu);
  const char* path = TM_ROOT "/engine.log";
  struct stat st;
  if (stat(path, &st) == 0 && st.st_size > 512 * 1024) rename(path, TM_ROOT "/engine.old.log");
  FILE* f = fopen(path, "a");
  if (!f) return;
  time_t t = time(nullptr);
  struct tm tmv;
  localtime_r(&t, &tmv);
  char msg[1024];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(msg, sizeof msg, fmt, ap);
  va_end(ap);
  fprintf(f, "[%02d:%02d:%02d] %s\n", tmv.tm_hour, tmv.tm_min, tmv.tm_sec, msg);
  // fclose flushes the log. A synchronous disk barrier stalls speech workers.
  fclose(f);
  klog_printf("[thuyetminh] %s\n", msg);
}

/* What a new build is doing in its first minutes, see psvh_start_guard.h. */
class FirstRun {
 public:
  void stage(const char* what) {
    std::lock_guard<std::mutex> g(mu_);
    if (proven_ || stage_ == what) return;
    stage_ = what;
    open_ = psvh_guard_try(&guard_, build(), what) != 0;
    proven_ = !open_;
  }
  void live(double now) {
    std::lock_guard<std::mutex> g(mu_);
    if (!open_) return;
    if (since_ < 0) {
      since_ = now;
      stage_ = "đọc hình của game";
      psvh_guard_write(&guard_, build(), "trying", stage_.c_str());
    } else if (now - since_ > kProvenMs) {
      psvh_guard_write(&guard_, build(), "ok", stage_.c_str());
      open_ = false;
      proven_ = true;
      tm_log("bản %s đã chạy ổn định trong game", build());
    }
  }
  /* The game was closed or translation switched off: no step is open. */
  void stop() {
    std::lock_guard<std::mutex> g(mu_);
    if (open_) psvh_guard_write(&guard_, build(), "idle", stage_.c_str());
    open_ = false;
    stage_.clear();
    since_ = -1;
  }
  /* The engine leaves; the reading thread must not open a note behind it. */
  void end() {
    stop();
    std::lock_guard<std::mutex> g(mu_);
    if (open_) psvh_guard_write(&guard_, build(), "idle", stage_.c_str());
    open_ = false;
    proven_ = true;
  }
  static const char* build() {
    static const std::string text = [] {
      const uint32_t fw = kernel_get_fw_version();
      char b[48];
      snprintf(b, sizeof b, "%s %s fw%x.%02x", PSVH_VERSION, PSVH_BUILD, fw >> 24, (fw >> 16) & 0xff);
      return std::string(b);
    }();
    return text.c_str();
  }

 private:
  static constexpr double kProvenMs = 5 * 60 * 1000;
  const psvh_guard_t guard_ = PSVH_GUARD_ENGINE;
  std::mutex mu_;
  std::string stage_;
  bool open_ = false, proven_ = false;
  double since_ = -1;
};
FirstRun g_first_run;

extern "C" void tm_first_run(const char* stage) { g_first_run.stage(stage); }
extern "C" void tm_first_run_stop(void) { g_first_run.stop(); }
extern "C" void tm_first_run_end(void) { g_first_run.end(); }

namespace {

/* ------------------------------------------------------- persistence */

std::string profile_path(const std::string& name) {
  return std::string(TM_ROOT "/profiles/") + name + ".ini";
}

/* Every change is on disk before it is confirmed. */
bool save_settings_locked() {
  mkdir(TM_ROOT, 0777);
  auto one_line = [](std::string s) {
    for (char& c : s) if (c == '\r' || c == '\n') c = ' ';
    return s;
  };
  std::string o = "# Thuyet Minh & Dich Game PS5 settings\n";
  auto num = [&](const char* key, int v) { o += std::string(key) + "=" + std::to_string(v) + "\n"; };
  auto real = [&](const char* key, double v) {
    char b[64];
    snprintf(b, sizeof b, "%s=%.2f\n", key, v);
    o += b;
  };
  auto text = [&](const char* key, const std::string& v) { o += std::string(key) + "=" + one_line(v) + "\n"; };
  num("enabled", g_set.enabled);
  num("debug", g_set.debug);
  num("skip_speaker", g_set.skip_speaker);
  num("tts_enabled", g_set.tts_enabled);
  num("sub_enabled", g_set.sub_enabled);
  num("sub_cover", g_set.sub_cover);
  num("sub_show_src", g_set.sub_show_src);
  num("sub_size", g_set.sub_size);
  num("sub_y", g_set.sub_y);
  num("sub_bg", g_set.sub_bg);
  num("sub_match", g_set.sub_match);
  num("menu_tr", g_set.menu_tr);
  text("sub_color", g_set.sub_color);
  text("voice", g_set.voice);
  real("speed", g_set.speed);
  num("volume", g_set.volume);
  real("min_conf", g_set.min_conf);
  num("stable_ms", g_set.stable_ms);
  num("hz", g_set.hz);
  num("tr_mode", g_set.tr.mode);
  num("tr_mode_on", g_set.tr_mode_on);
  text("tr_provider", "local");
  num("tr_style", g_set.tr.style);
  text("tr_catalog_id", g_set.tr.catalog_id);
  text("extra_prompt", g_set.tr.extra_prompt);
  g_settings_saved = tm_replace_file(TM_ROOT "/config.ini", o + g_legacy_ini);
  if (!g_settings_saved) tm_log("không lưu được config.ini (errno %d)", errno);
  return g_settings_saved;
}

void load_settings_locked() {
  FILE* f = fopen(TM_ROOT "/config.ini", "r");
  if (!f) return;
  bool knows_mode_on = false;
  char line[2048];
  while (fgets(line, sizeof line, f)) {
    char* eq = strchr(line, '=');
    if (!eq || line[0] == '#') continue;
    *eq = 0;
    char* v = eq + 1;
    v[strcspn(v, "\r\n")] = 0;
    if (!strcmp(line, "enabled")) g_set.enabled = atoi(v) != 0;
    else if (!strcmp(line, "debug")) g_set.debug = atoi(v) != 0;
    else if (!strcmp(line, "skip_speaker")) g_set.skip_speaker = atoi(v) != 0;
    else if (!strcmp(line, "tts_enabled")) g_set.tts_enabled = atoi(v) != 0;
    else if (!strcmp(line, "sub_enabled")) g_set.sub_enabled = atoi(v) != 0;
    else if (!strcmp(line, "sub_cover")) g_set.sub_cover = atoi(v) != 0;
    else if (!strcmp(line, "sub_show_src")) g_set.sub_show_src = atoi(v) != 0;
    else if (!strcmp(line, "sub_size")) g_set.sub_size = std::max(18, std::min(atoi(v), 58));
    else if (!strcmp(line, "sub_y")) g_set.sub_y = std::max(100, std::min(atoi(v), 1040));
    else if (!strcmp(line, "sub_bg")) g_set.sub_bg = std::max(0, std::min(atoi(v), 100));
    else if (!strcmp(line, "sub_match")) g_set.sub_match = atoi(v) != 0;
    else if (!strcmp(line, "menu_tr")) g_set.menu_tr = atoi(v) != 0;
    else if (!strcmp(line, "sub_color") && v[0] == '#') g_set.sub_color = v;
    else if (!strcmp(line, "voice")) g_set.voice = v;
    else if (!strcmp(line, "speed")) g_set.speed = atof(v);
    else if (!strcmp(line, "volume")) g_set.volume = std::clamp(atoi(v), 0, tm_voice::max_volume);
    else if (!strcmp(line, "min_conf")) g_set.min_conf = atof(v);
    else if (!strcmp(line, "stable_ms")) g_set.stable_ms = std::clamp(atoi(v), 0, 350);
    else if (!strcmp(line, "hz")) g_set.hz = atoi(v);
    else if (!strcmp(line, "tr_mode")) g_set.tr.mode = std::max(0, std::min(atoi(v), 2));
    else if (!strcmp(line, "tr_mode_on")) { g_set.tr_mode_on = std::clamp(atoi(v), 1, 2); knows_mode_on = true; }
    else if (!strcmp(line, "tr_style")) g_set.tr.style = std::clamp(atoi(v), 0, 3);
    else if (!strcmp(line, "tr_catalog_id")) g_set.tr.catalog_id = v;
    else if (!strncmp(line, "gemini_", 7) || !strncmp(line, "groq_", 5) || !strncmp(line, "custom_", 7))
      g_legacy_ini += std::string(line) + "=" + v + "\n";
    else if (!strcmp(line, "extra_prompt")) g_set.tr.extra_prompt = v;
  }
  fclose(f);
  if (knows_mode_on) return;
  /* Older versions switched subtitles off for games in Vietnamese and forgot
   * what was set before. */
  if (g_set.tr.mode) g_set.tr_mode_on = g_set.tr.mode;
  else g_set.sub_enabled = true;
  if (g_set.sub_bg == 78) g_set.sub_bg = 100;   /* the old default let the game shine through */
}

void clamp_region(Region& r) {
  r.w = std::max(24, std::min(r.w, TM_W));
  r.h = std::max(24, std::min(r.h, TM_H));
  r.x = std::max(0, std::min(r.x, TM_W - r.w));
  r.y = std::max(0, std::min(r.y, TM_H - r.h));
  if (r.name.empty()) r.name = "Vùng";
  if (r.name.size() > 60) r.name.resize(60);
}

bool save_regions_locked() {
  mkdir(TM_ROOT, 0777);
  mkdir(TM_ROOT "/profiles", 0777);
  std::string o = "# Thuyet Minh PS5 regions for " + g_profile + "\n";
  if (!g_profile_catalog_id.empty()) o += "catalog_id=" + clean_field(g_profile_catalog_id) + "\n";
  for (const Region& r : g_regions) {
    char b[96];
    snprintf(b, sizeof b, "region=%d|%d|%d|%d|%d|", r.on ? 1 : 0, r.x, r.y, r.w, r.h);
    o += b + clean_field(r.name) + "\n";
    if (r.floats) o += "auto=1\n";
  }
  return tm_replace_file(profile_path(g_profile), o);
}

bool load_regions_locked(const std::string& name) {
  FILE* f = fopen(profile_path(name).c_str(), "r");
  if (!f) return false;
  std::vector<Region> out;
  std::string bound_cat;
  char line[512];
  while (fgets(line, sizeof line, f)) {
    line[strcspn(line, "\r\n")] = 0;
    if (!strncmp(line, "catalog_id=", 11)) {
      bound_cat = line + 11;
      continue;
    }
    if (!strcmp(line, "auto=1") && !out.empty()) { out.back().floats = true; continue; }
    if (strncmp(line, "region=", 7)) continue;
    Region r;
    int on = 1;
    char nm[256] = {0};
    if (sscanf(line + 7, "%d|%d|%d|%d|%d|%255[^\n]", &on, &r.x, &r.y, &r.w, &r.h, nm) >= 5) {
      r.on = on != 0;
      if (nm[0]) r.name = nm;
      clamp_region(r);
      if ((int)out.size() < kMaxRegions) out.push_back(r);
    }
  }
  fclose(f);
  if (out.empty()) return false;
  g_regions = out;
  g_profile_catalog_id = bound_cat;
  return true;
}

/* Switch to the profile of `title` ("" = home screen -> default). Returns the
 * forced pack id for tm_tr_set_active_game(), which may read a large file and
 * must run without g_mu. */
std::string use_profile_locked(const std::string& title) {
  std::string want = title.empty() ? "default" : title;
  bool changed = (want != g_profile || g_regions.empty());
  if (changed) {
    reset_dialogue_locked();
    g_profile = want;
    g_profile_catalog_id.clear();
    g_regions.clear();
    if (!load_regions_locked(want)) {
      /* Auto-load preset regions from ps5tiengviet catalog if TITLE_ID matches! */
      std::string matched_id = tm_tr_match_title_id(title);
      std::vector<TmPresetRegion> presets;
      if (!matched_id.empty() && tm_tr_get_preset_regions(matched_id, &presets)) {
        g_regions.clear();
        for (const auto& pr : presets) {
          Region r;
          r.name = pr.name; r.x = pr.x; r.y = pr.y; r.w = pr.w; r.h = pr.h; r.on = true;
          clamp_region(r);
          g_regions.push_back(r);
        }
        g_profile_catalog_id = matched_id;
      } else {
        if (want != "default") load_regions_locked("default");
        if (g_regions.empty()) g_regions.push_back(Region());
        if (want != "default" && g_regions.size() == 1) g_regions[0].floats = true;
      }
    }
    tm_log("profile %s (cat='%s'): %zu vùng", g_profile.c_str(), g_profile_catalog_id.c_str(), g_regions.size());
  }
  return !g_set.tr.catalog_id.empty() && g_set.tr.catalog_id != "auto" ? g_set.tr.catalog_id
                                                                       : g_profile_catalog_id;
}

/* ------------------------------------------------------- game detection */

std::string find_game_title() {
  int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0};
  size_t size = 0;
  if (sysctl(mib, 4, nullptr, &size, nullptr, 0) != 0 || !size) return "";
  size += size / 4;
  std::vector<char> buf(size);
  if (sysctl(mib, 4, buf.data(), &size, nullptr, 0) != 0) return "";
  std::string fallback_id;
  for (char* p = buf.data(); p < buf.data() + size;) {
    struct kinfo_proc* ki = (struct kinfo_proc*)p;
    if (ki->ki_structsize <= 0) break;
    p += ki->ki_structsize;
    if (ki->ki_pid <= 1) continue;
    tm_app_info_t info;
    memset(&info, 0, sizeof info);
    if (sceKernelGetAppInfo(ki->ki_pid, &info) != 0) continue;
    char id[16] = {0};
    snprintf(id, sizeof id, "%.9s", info.title_id);
    if (!strncmp(id, "NPXS", 4) || !strncmp(id, "FAKE", 4) || strlen(id) != 9) continue;
    bool ok = true;
    for (int i = 0; i < 4; i++) ok = ok && id[i] >= 'A' && id[i] <= 'Z';
    for (int i = 4; i < 9; i++) ok = ok && id[i] >= '0' && id[i] <= '9';
    if (!ok) continue;
    if (strstr(ki->ki_comm, "eboot.bin")) return id;
    if (fallback_id.empty()) fallback_id = id;
  }
  return fallback_id;
}

/* ------------------------------------------------------- the watch loop */

/* A 2x2 sample grid is enough to detect most bright subtitle changes. */
void take_region_sig(const uint8_t* luma, const SubBox& r, std::vector<uint8_t>& out, int* range_out) {
  int sw = (r.w + 1) / 2, sh = (r.h + 1) / 2;
  out.resize((size_t)sw * sh);
  int mn = 255, mx = 0;
  for (int j = 0; j < sh; j++) {
    const uint8_t* row = luma + (size_t)(r.y + j * 2) * TM_PITCH + r.x;
    uint8_t* dst = &out[(size_t)j * sw];
    for (int i = 0; i < sw; i++) {
      uint8_t v = row[i * 2];
      dst[i] = v;
      if (v < mn) mn = v;
      if (v > mx) mx = v;
    }
  }
  *range_out = mx - mn;
}

bool same_picture(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
  if (a.size() != b.size() || a.empty()) return false;
  int diff = 0;
  int lim = std::clamp((int)(a.size() / 1600), 4, 36);
  for (size_t i = 0; i < a.size(); i++) {
    bool bright = (a[i] > 195) != (b[i] > 195);
    bool contrast = ((a[i] > 130) != (b[i] > 130)) && std::abs((int)a[i] - b[i]) > 56;
    if ((bright || contrast) && ++diff > lim) return false;
  }
  return true;
}

void add_log_locked(int region, const std::string& text, const std::string& src_text,
                    const std::string& engine, float conf) {
  g_log.push_front(LogEntry{now_ms(), region, text, src_text, engine, conf});
  while ((int)g_log.size() > kLogMax) g_log.pop_back();
}

void set_tv_subtitle_locked(int reg_idx, unsigned line, const std::string& vi, const std::string& src,
                            const std::string& source, SubBox box = SubBox{}) {
  double now = now_ms();
  double hold = std::max(4500.0, std::min(12000.0, 2200.0 + (double)vi.size() * 75.0));
  g_sub.vi = vi;
  g_sub.src = src;
  g_sub.source = source;
  g_sub.reg_idx = reg_idx;
  g_sub.box = box;
  g_sub.id = line;
  g_sub.there = box.w > 0 && reg_idx < (int)g_regions.size() && g_regions[reg_idx].line == line;
  g_sub.shown_at = now;
  /* In the place of the original: too late when the next line stands there. */
  g_sub.expires_at = g_set.sub_match && box.w > 0 && !g_sub.there ? now : now + hold;
}

/* A paused scene or a slow line keeps its translation for as long as the
 * original stays on screen. An expired or cleared subtitle never comes back. */
void hold_tv_subtitle_locked(int reg_idx, const Runtime& R, double now) {
  if (g_sub.vi.empty() || g_sub.reg_idx != reg_idx || now >= g_sub.expires_at) return;
  if (!g_set.sub_match && g_sub.expires_at >= now + 1500.0) return;
  g_sub.there = R.still_shows(g_sub.src);
  if (g_sub.there) g_sub.expires_at = std::max(g_sub.expires_at, now + 1500.0);
  /* In the place of the original it leaves with the original. */
  else if (g_set.sub_match && g_sub.box.w > 0) g_sub.expires_at = now;
}

void* translate_worker_thread(void*) {
  tm_thread_priority(TM_TRANSLATE_PRIORITY);
  Recall<TmTrResult> recall;
  std::string recall_for;
  while (!g_quit) {
    PendingTrJob job;
    Settings set;
    {
      std::unique_lock<std::mutex> lk(g_mu);
      g_job_cv.wait_for(lk, std::chrono::milliseconds(400), [] { return !g_jobs.empty() || g_release_requested || g_preload_requested || g_quit; });
      if (g_quit) break;
      if (g_release_requested) {
        g_release_requested = false;
        lk.unlock();
        tm_mt_release();
        continue;
      }
      if (g_preload_requested) {
        g_preload_requested = false;
        lk.unlock();
        tm_mt_preload();
        continue;
      }
      if (g_jobs.empty()) {
        lk.unlock();
        tm_mt_keep_warm();
        continue;
      }
      job = std::move(g_jobs.front());
      g_jobs.pop_front();
      set = g_set;
      const Verdict* v = verdict_locked(job.line);
      if (v && v->menu && set.menu_tr && !job.vietnamese) continue;
    }

    /* Only what people say is spoken. */
    auto voice = [&](std::unique_lock<std::mutex>& lk) {
      g_job_cv.wait_for(lk, std::chrono::milliseconds(900), [&] { return verdict_locked(job.line) || g_quit; });
      const Verdict* v = verdict_locked(job.line);
      return !v || v->voice;
    };
    if (job.vietnamese) {
      std::unique_lock<std::mutex> lk(g_mu);
      if (voice(lk) && job.generation == g_regions_gen && g_set.enabled && job.speech_epoch == g_speech_epoch)
        narrate_locked(job.fresh, job.fresh);
      continue;
    }

    TmTrResult res;
    /* Another game or another way of translating: what was said before is void. */
    const std::string now_for = std::to_string(job.generation) + "|" + std::to_string(set.tr.mode) + "|" +
                                std::to_string(set.tr.style) + "|" + set.tr.catalog_id + "|" + set.tr.extra_prompt;
    if (now_for != recall_for) { recall.clear(); recall_for = now_for; }
    if (const TmTrResult* known = recall.find(job.fresh, job.conf, now_ms())) {
      res = *known;
      res.elapsed_ms = 0;
      if (res.source == "opus_mt") res.source = "cache";
    } else {
      tm_tr_translate(job.fresh, set.tr, true, &res, job.conf >= tm_saved::min_conf);
      if (res.ok && !res.text.empty()) recall.add(job.fresh, job.conf, now_ms(), res);
    }
    if (!res.ok || res.text.empty()) {
      std::lock_guard<std::mutex> g(g_mu);
      if (job.generation == g_regions_gen && g_set.enabled) {
        g_sub = {};
        add_log_locked(job.reg_idx, "", job.fresh, res.source, job.conf);
      }
      continue;
    }
    std::string final_vi = std::move(res.text);
    std::string eng_tag = res.source.empty() ? "orig" : res.source;

    /* If the game screen had no speaker label (e.g. speaker names OFF in God of War),
     * strip leading "ATREUS: " from offline .vhbin Vietnamese lines so TV & TTS stay clean! */
    if (!final_vi.empty() && strip_speaker_prefix(job.raw_acc) == job.raw_acc) {
      std::string stripped_vi = strip_speaker_prefix(final_vi);
      if (!stripped_vi.empty() && stripped_vi != final_vi) final_vi = stripped_vi;
    }

    {
      std::unique_lock<std::mutex> lk(g_mu);
      /* A row of a menu is translated with the rest of that menu. */
      if (g_set.menu_tr) {
        voice(lk);
        const Verdict* v = verdict_locked(job.line);
        if (v && v->menu) continue;
      }
      if (job.generation != g_regions_gen || !g_set.enabled) continue;
      /* A name or sign the model leaves as it is: the game shows it already. */
      const bool useful = !res.same || count_letter_words(final_vi) > 2;
      add_log_locked(job.reg_idx, final_vi,
                     (res.translated && job.fresh != final_vi) ? job.fresh : "",
                     eng_tag, job.conf);
      /* Only render TV subtitle overlay when text was actually translated (never duplicate already-Vietnamese game text) */
      if (useful && g_set.sub_enabled && set.tr.mode != TM_TR_OFF && res.translated && !final_vi.empty()) {
        set_tv_subtitle_locked(job.reg_idx, job.line, final_vi, job.fresh, eng_tag, job.box);
      } else if (set.tr.mode == TM_TR_OFF) {
        g_sub.expires_at = 0;
      }
      if (useful && voice(lk) && job.generation == g_regions_gen && g_set.enabled && job.speech_epoch == g_speech_epoch)
        narrate_locked(g_set.skip_speaker ? strip_speaker_prefix(final_vi) : final_vi, job.fresh);
    }

    tm_log("dịch [%s|%.1fms] %.2f: %s => %s",
           eng_tag.c_str(), res.elapsed_ms, job.conf, job.fresh.c_str(), final_vi.c_str());

  }
  return nullptr;
}

/* OCR a gray crop and join the confident lines + return tight pixel bounding box. */
/* Read the window of a region. `grew`: the line sticks out of the window, which is
 * larger now; nothing was read. The box is in pixels of the screen. */
std::string ocr_text(const uint8_t* pix, const SubBox& at, const SubBox& region, bool menus, Window& window, double min_conf,
                     float* conf_out, SubBox* box_out, bool* grew) {
  const int w = at.w, h = at.h;
  static int box[32][4];
  static char line[1024];
  const double t0 = now_ms();
  /* Wide windows are searched as finely as a region of the usual size. */
  const int n = tm_ocr_find(pix, w, h, w, std::max(640, w / 2), box, 32);
  const double t1 = now_ms();
  std::vector<SubBox> all;
  for (int i = 0; i < n; i++) {
    const int x0 = std::max(0, box[i][0]), y0 = std::max(0, box[i][1]);
    all.push_back({at.x + x0, at.y + y0, std::min(w, box[i][2]) - x0, std::min(h, box[i][3]) - y0});
  }
  std::vector<bool> in = Window::belong(region, all);
  Window::only_middle(all, in);
  if (!menus) Window::not_right(region, all, in);
  *grew = window.grow(region, all, in);
  std::string text;
  double cs = 0;
  int cn = 0;
  int bx0 = TM_W, by0 = TM_H, bx1 = 0, by1 = 0, rows = 0, low = -1;
  for (size_t i = 0; i < all.size() && !*grew; i++) {
    const SubBox& b = all[i];
    if (!in[i] || window.cut(region, b)) continue;
    const float conf = tm_ocr_read(pix + (size_t)(b.y - at.y) * w + (b.x - at.x), b.w, b.h, w, line, sizeof line);
    if (conf < min_conf || !line[0]) continue;
    if (!text.empty()) text += ' ';
    text += line;
    cs += conf;
    cn++;
    bx0 = std::min(bx0, b.x);
    by0 = std::min(by0, b.y);
    bx1 = std::max(bx1, b.x + b.w);
    by1 = std::max(by1, b.y + b.h);
    const int mid = b.y + b.h / 2;
    if (mid > low) { ++rows; low = b.y + b.h; }
  }
  if (n >= 0) {
    std::lock_guard<std::mutex> g(g_mu);
    g_det_ms = (float)(t1 - t0);
    if (!*grew) g_rec_ms = (float)(now_ms() - t1);
  }
  *conf_out = cn ? (float)(cs / cn) : 0.0f;
  *box_out = cn ? SubBox{bx0, by0, bx1 - bx0, by1 - by0, rows} : SubBox{0, 0, 0, 0};
  return text;
}

/* Subtitles outside the region, in a copy of the lower half of the screen. */
bool find_subtitle(const uint8_t* pix, const SubBox& window, Scout& scout, SubBox* home) {
  static int box[40][4];
  const int n = tm_ocr_find(pix, Scout::w, Scout::h, Scout::w, 640, box, 40);
  for (int i = 0; i < n; i++) {
    const SubBox b{Scout::x + box[i][0], Scout::y + box[i][1], box[i][2] - box[i][0], box[i][3] - box[i][1]};
    const int mid = b.y + b.h / 2;
    if (!Scout::place(b) || (mid >= window.y && mid < window.y + window.h)) continue;
    std::string text;
    float conf = 0;
    int letters = 0;
    for (const auto& l : tm_ocr_read_box(pix, Scout::w, box[i][0], box[i][1], box[i][2], box[i][3])) {
      if (!text.empty()) text += ' ';
      text += l.text;
      conf += l.conf * l.text.size();
      letters += (int)l.text.size();
    }
    if (letters && scout.sure(b, text, conf / letters, now_ms())) { *home = Scout::home(b); return true; }
  }
  return false;
}

/* What the engine is doing, in the order a player would care about. */
const char* stage_locked(const TmTrStats& trs) {
  if (g_installing) return "install";
  if (g_starting) return "start";
  if (!tm_ocr_ready()) return "no_ocr";
  if (!working_locked()) return "off";
  if (trs.pack_loading) return "pack";
  if (uses_ai_locked() && (tm_mt_load_failed() || !tm_mt_model_exists())) return "no_ai";
  if (g_title.empty()) return "home";
  if (!g_live) return "wait";
  if (uses_ai_locked() && (g_preload_requested || tm_mt_loading())) return "ai";
  if (speaks_locked() && tm_tts_loading()) return "voice";
  return "ready";
}

/* Tell the player once per game when lines will be read and translated. */
void announce_ready() {
  const TmTrStats trs = tm_tr_stats();
  std::lock_guard<std::mutex> g(g_mu);
  if (!g_ready_pending) return;
  const std::string stage = stage_locked(trs);
  if (stage != "ready" && stage != "no_ai" && stage != "no_ocr") return;
  g_ready_pending = false;
  const bool nothing = g_set.tr.mode == TM_TR_OFFLINE_ONLY && !trs.active_viethoa_lines;
  notify_locked(stage == "ready" ? (nothing ? "ai_off" : g_set.tr.mode ? "ready" : "ready_vi") : stage == "no_ai" ? "no_ai" : "no_ocr",
                trs.active_viethoa_lines, trs.active_cache_lines);
}

void* watch_thread(void*) {
  std::vector<Runtime> rt;
  std::vector<std::vector<uint8_t>> crops;
  unsigned gen = 0;
  double next_title = 0;
  LiveGate gate;
  Scout scout;
  std::vector<uint8_t> lower;
  double last_text = 0;
  int title_misses = 0;
  useconds_t grab_wait = 500000;
  tm_thread_priority(TM_READ_PRIORITY);
  while (!g_quit) {
    double t0 = now_ms();

    if (t0 >= next_title) {
      next_title = t0 + 1000;
      std::string title = find_game_title();
      std::string forced;
      std::unique_lock<std::mutex> g(g_mu);
      /* One failed process query is not a closed game. */
      if (!title.empty()) title_misses = 0;
      else if (!g_title.empty() && ++title_misses < 3) title = g_title;
      if (title != g_title) {
        gate.reset(t0);
        scout.reset();
        last_text = t0;
        grab_wait = 500000;
        tm_log("game: '%s' -> '%s'", g_title.c_str(), title.c_str());
        g_title = title;
        g_live = false;
        g_ready_pending = !title.empty();
        if (!title.empty() && working_locked()) notify_locked("loading");
        /* Auto-switch to the newly launched PS5 game's own VietHoa pack if TitleID matches! */
        if (!title.empty()) {
          std::string matched = tm_tr_match_title_id(title);
          if (!matched.empty() && g_set.tr.catalog_id != "auto" && g_set.tr.catalog_id != matched) {
            g_set.tr.catalog_id = "auto";
            save_settings_locked();
          }
        } else {
          /* Hand the memory of the models back; the next game loads them again. */
          tm_tts_release();
          g_release_requested = true;
          g_preload_requested = false;
          g_job_cv.notify_one();
        }
      }
      forced = use_profile_locked(g_title);
      g.unlock();
      tm_tr_set_active_game(title, forced);
      announce_ready();
    }

    std::vector<Region> regs;
    Settings set;
    bool working;
    {
      std::lock_guard<std::mutex> g(g_mu);
      regs = g_regions;
      set = g_set;
      working = working_locked();
      if (gen != g_regions_gen) {
        gen = g_regions_gen;
        rt.assign(regs.size(), Runtime());
      }
    }
    bool any = false;
    int y0 = TM_H, y1 = 0;
    std::vector<SubBox> wins(regs.size());
    for (size_t i = 0; i < regs.size(); i++) {
      if (!regs[i].on) continue;
      wins[i] = rt[i].window.of({regs[i].x, regs[i].y, regs[i].w, regs[i].h});
      any = true;
      y0 = std::min(y0, wins[i].y);
      y1 = std::max(y1, wins[i].y + wins[i].h);
    }
    if (!working || !any || !tm_ocr_ready() || g_title.empty() || !gate.settled(t0)) {
      tm_first_run_stop();
      usleep(200000);
      continue;
    }

    const bool search = gate.live && regs.size() == 1 && regs[0].floats && scout.due(t0, last_text);
    if (search) { y0 = std::min(y0, Scout::y); y1 = std::max(y1, Scout::y + Scout::h); }

    /* grab + PSTranslate SamePicture check under capture lock */
    std::vector<int> todo_ocr;
    std::vector<int> todo_reuse;
    crops.resize(regs.size());
    if (!gate.live) tm_first_run("tìm hình của game");
    tm_cap_lock();
    if (tm_cap_grab_rows(y0, y1) != 0) {
      tm_cap_unlock();
      /* Searching for the buffer walks another process's memory: ease off. */
      usleep(grab_wait);
      grab_wait = std::min<useconds_t>(grab_wait * 2, 3000000);
      continue;
    }
    grab_wait = 500000;
    if (!gate.live) {
      const bool live = gate.feed(tm_cap_frame_seq());
      tm_cap_unlock();
      if (live) {
        std::lock_guard<std::mutex> g(g_mu);
        g_live = true;
        if (speaks_locked()) tm_tts_prepare(g_set.voice.c_str());
        g_preload_requested = uses_ai_locked();
        g_job_cv.notify_one();
      }
      usleep(100000);
      continue;
    }
    g_first_run.live(t0);
    const uint8_t* luma = tm_cap_luma();
    std::vector<uint8_t> cur_sig;
    for (size_t i = 0; i < regs.size(); i++) {
      if (!regs[i].on) continue;
      Runtime& R = rt[i];
      int luma_range = 0;
      const SubBox& win = wins[i];
      take_region_sig(luma, win, cur_sig, &luma_range);
      const bool same = same_picture(R.last_sig, cur_sig) ||
                        (R.spoken && !R.last_ocr_text.empty() && letters_stay(R.last_sig, cur_sig, win, R.last_box));
      auto action = sample_action(R.have_ocr, same,
                                  tm_tts_synthesizing(), t0 - R.last_ocr_at, R.ocr_cost_ms);
      if (action == Sample::Wait) continue;
      if (action == Sample::Reuse) {
        todo_reuse.push_back((int)i);
      } else {
        R.last_sig = cur_sig;
        R.have_ocr = true;
        R.last_ocr_at = t0;
        if (luma_range < 24) {
          crops[i].clear();  /* completely flat region: skip OCR (0 ms!) */
        } else {
          crops[i].resize((size_t)win.w * win.h);
          for (int y = 0; y < win.h; y++)
            memcpy(&crops[i][(size_t)y * win.w], luma + (size_t)(win.y + y) * TM_PITCH + win.x, (size_t)win.w);
        }
        todo_ocr.push_back((int)i);
      }
    }
    if (search) {
      lower.resize((size_t)Scout::w * Scout::h);
      for (int y = 0; y < Scout::h; y++)
        memcpy(&lower[(size_t)y * Scout::w], luma + (size_t)(Scout::y + y) * TM_PITCH + Scout::x, Scout::w);
    }
    tm_cap_unlock();

    auto feed_region = [&](int i, const std::string& raw_text, float conf, bool ran_ocr) {
      Runtime& R = rt[i];
      double now = now_ms();
      std::string text = raw_text;
      /* LineHygiene.LooksHalfDrawn (up to 5 fade frames) */
      if (!text.empty() && looks_half_drawn(text)) {
        R.half_drawn_count++;
        if (R.half_drawn_count <= 5) return;
        text = without_stray(text);
      } else {
        R.half_drawn_count = 0;
      }
      /* LineHygiene.LooksLikeSign: only skip Vietnamese ALL-CAPS 1-3 word HUD labels when translation is OFF;
       * when translation is ON, short English menu/HUD items like "NEW STORY", "CONTINUE" SHOULD be translated! */
      if (!text.empty() && set.tr.mode == TM_TR_OFF && looks_like_sign(text)) text.clear();

      std::vector<std::pair<unsigned, std::string>> queued;
      bool look_around = false, menus = false;
      {
        std::lock_guard<std::mutex> g(g_mu);
        if (gen != g_regions_gen || i >= (int)g_regions.size()) return;
        Region& r = g_regions[i];
        if (ran_ocr) {
          r.text = raw_text;
          r.conf = conf;
          r.at = now;
          if (!raw_text.empty()) r.seen = R.last_box;
          if (!raw_text.empty()) r.menu_at = now;
          else if (now - r.menu_at > 1500) r.menu = false;
        }
        /* Clear expired TV subtitle promptly once screen region has been blank for >= 1.8s */
        if (raw_text.empty() && !g_sub.vi.empty() && g_sub.reg_idx == i &&
            (now - g_sub.shown_at) >= 1800.0) {
          g_sub.expires_at = std::min(g_sub.expires_at, now + 350.0);
        }
        auto accepted = R.process_observation(text, conf, now, set.stable_ms);
        hold_tv_subtitle_locked(i, R, now);
        for (const auto& [acc, sure] : accepted) {
          std::string cleaned = set.skip_speaker ? strip_speaker_prefix(acc) : acc;
          std::string fresh = R.rolling.extract_new(cleaned, now);
          if (fresh.empty()) continue;
          g_line_at = now;
          /* Filter 1-2 char non-word noise, while allowing valid short menu words ("Continue", "Options") */
          if (count_letter_words(fresh) == 0 || (fresh.size() < 3 && !ends_sentence(fresh)) ||
              is_lone_letter(fresh)) continue;
          // Fresh rolling words and short replies may legitimately occur in
          // the previous translation. Only reject incomplete, uncertain text.
          if (set.tr.mode != TM_TR_OFF && sure < .90f && !ends_sentence(fresh) &&
              fresh == cleaned && tm_tr_is_fragment_of_recent(fresh)) continue;
          if (set.tr.mode == TM_TR_OFF) {
            g_sub.expires_at = 0;
            add_log_locked(i, fresh, "", "vi_ready", sure);
            if (!speaks_locked()) continue;
            PendingTrJob job{i, ++g_sub_ids, acc, fresh, sure, R.last_box, gen, g_speech_epoch, true};
            if (tm_speech::enqueue(g_jobs, std::move(job))) queued.push_back({g_sub_ids, fresh});
            else ++g_translation_overflow;
          } else {
            SubBox sb = R.last_box;
            if (sb.w <= 0 || sb.h <= 0) sb = SubBox{r.x, r.y, r.w, r.h};
            PendingTrJob job{i, ++g_sub_ids, acc, fresh, sure, sb, gen, g_speech_epoch};
            if (tm_speech::enqueue(g_jobs, std::move(job))) queued.push_back({g_sub_ids, fresh});
            else ++g_translation_overflow;
          }
        }
        if (!R.spoken) r.line = 0;
        else if (!queued.empty()) r.line = queued.back().first;
        menus = g_set.menu_tr && set.tr.mode != TM_TR_OFF;
        look_around = menus || speaks_locked();
      }
      if (queued.empty()) return;
      g_job_cv.notify_one();
      const SubBox& at = R.last_box;
      const std::array<int, 4> box{at.x, at.y, at.w, at.h};
      if (set.tr.mode != TM_TR_OFF && set.sub_match && set.sub_enabled && at.w > 0)
        tm_screen_measure_line(queued.back().first, box, at.rows, queued.back().second);

      /* Something people say, or a row of a menu that stands in the frame? */
      const bool label = looks_like_label(queued.back().second);
      bool menu = false;
      if (look_around && at.w > 0 && (label ? menus : !R.home.knows(at, now))) {
        int others = 0;
        const double t = now_ms();
        menu = tm_screen_menu_open(box, &others);
        tm_log("nhìn quanh: %d chữ khác -> %s%s, dòng %d,%d %dx%d, %.0f ms", others, menu ? "menu" : "thoại",
               label ? " (nhãn)" : "", at.x, at.y, at.w, at.h, now_ms() - t);
      }
      if (!menu && !label) R.home.add(at, now_ms());
      std::lock_guard<std::mutex> g(g_mu);
      for (const auto& q : queued) g_verdicts.push_front({q.first, menu, !menu && !looks_like_label(q.second)});
      while (g_verdicts.size() > 40) g_verdicts.pop_back();
      if (gen == g_regions_gen && i < (int)g_regions.size()) g_regions[i].menu = menu && menus;
      if (menu) g_line_at = 0;      // the menu is not kept waiting
      g_job_cv.notify_one();
    };

    for (int i : todo_ocr) {
      Runtime& R = rt[i];
      float conf = 0;
      std::string text;
      SubBox cbox;
      if (!crops[i].empty()) {
        double started = now_ms();
        bool grew = false;
        text = ocr_text(crops[i].data(), wins[i], {regs[i].x, regs[i].y, regs[i].w, regs[i].h}, set.menu_tr, R.window, set.min_conf,
                        &conf, &cbox, &grew);
        R.ocr_cost_ms = .75 * R.ocr_cost_ms + .25 * (now_ms() - started);
        if (grew) { R.have_ocr = false; continue; }
      }
      R.last_ocr_text = text;
      R.last_ocr_conf = conf;
      if (!text.empty()) last_text = now_ms();
      if (cbox.w > 0 && cbox.h > 0) {
        R.last_box = cbox;
      }
      feed_region(i, text, conf, true);
    }
    for (int i : todo_reuse) {
      Runtime& R = rt[i];
      if (R.spoken && !R.half_drawn_count) {
        const double now = now_ms();
        R.rolling.visible_at = now;
        std::lock_guard<std::mutex> g(g_mu);
        if (gen == g_regions_gen) hold_tv_subtitle_locked(i, R, now);
      } else if (!R.cand_key.empty() || R.half_drawn_count)
        feed_region(i, R.last_ocr_text, R.last_ocr_conf, false);
    }

    if (search && now_ms() - last_text >= 1500) {
      SubBox home;
      if (find_subtitle(lower.data(), wins[0], scout, &home)) {
        std::lock_guard<std::mutex> g(g_mu);
        if (gen == g_regions_gen && g_regions.size() == 1 && g_regions[0].floats && !g_editing) {
          Region& r = g_regions[0];
          tm_log("phụ đề nằm ở y=%d: dời khung đọc từ y=%d", home.y + home.h / 2, r.y);
          r.x = home.x; r.y = home.y; r.w = home.w; r.h = home.h;
          r.text.clear();
          ++g_regions_gen;
          save_regions_locked();
        }
      }
    }

    /* 15 looks per second still catch every subtitle on the base console. */
    int hz = std::max(2, std::min(set.hz, g_is_pro ? 30 : 15));
    double spent = now_ms() - t0, period = 1000.0 / hz;
    if (spent < period) usleep((useconds_t)((period - spent) * 1000));
  }
  return nullptr;
}

/* What the screen reader should do now. */
TmScreenAsk ask_screen() {
  TmScreenAsk a;
  std::lock_guard<std::mutex> g(g_mu);
  const double now = now_ms();
  if (!working_locked() || !g_live || g_title.empty() || !g_set.tr.mode || !tm_ocr_ready()) return a;
  a.menus = g_set.menu_tr && !g_editing;
  a.busy = !g_jobs.empty() || now - g_line_at < 1800;
  a.game = g_title;
  a.tr = g_set.tr;
  a.min_conf = (float)g_set.min_conf;
  for (const Region& r : g_regions) {
    if (!r.on) continue;
    if (r.menu) { ++a.lent; continue; }
    a.skip.push_back({r.x, r.y, r.w, r.h});
    if (r.seen.w && now - r.at < 30000) a.skip.push_back({r.seen.x - 8, r.seen.y - 8, r.seen.w + 16, r.seen.h + 16});
  }
  if (g_set.sub_match && g_set.sub_enabled && g_sub.there && now < g_sub.expires_at && g_sub.box.w > 0) {
    a.line = g_sub.id;
    a.box = {g_sub.box.x, g_sub.box.y, g_sub.box.w, g_sub.box.h};
    a.rows = std::max(1, g_sub.box.rows);
    a.words = g_sub.src;
  }
  return a;
}

/* ------------------------------------------------------------- HTTP */

int send_all(int fd, const void* data, size_t len) {
  const char* p = (const char*)data;
  while (len) {
    ssize_t n = send(fd, p, len, 0);
    if (n <= 0) return -1;
    p += n;
    len -= (size_t)n;
  }
  return 0;
}

const char* kCors =
    "Access-Control-Allow-Origin: *\r\n"
    "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
    "Access-Control-Allow-Headers: Content-Type\r\n";

void reply(int fd, int code, const char* ctype, const std::string& body) {
  char hdr[512];
  const char* reason = code == 200 ? "OK" : code == 204 ? "No Content" : code == 404 ? "Not Found"
                       : code == 503 ? "Service Unavailable" : "Error";
  int n = snprintf(hdr, sizeof hdr,
                   "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
                   "Cache-Control: no-store\r\n%sConnection: close\r\n\r\n",
                   code, reason, ctype, body.size(), kCors);
  send_all(fd, hdr, (size_t)n);
  if (!body.empty()) send_all(fd, body.data(), body.size());
}

void reply_json(int fd, const std::string& body) { reply(fd, 200, "application/json; charset=utf-8", body); }

int qparam(const std::string& q, const char* key, int def) {
  size_t kl = strlen(key);
  size_t p = 0;
  while (p < q.size()) {
    size_t e = q.find('&', p);
    if (e == std::string::npos) e = q.size();
    if (q.compare(p, kl, key) == 0 && p + kl < q.size() && q[p + kl] == '=')
      return atoi(q.c_str() + p + kl + 1);
    p = e + 1;
  }
  return def;
}

struct Crop { int x, y, w, h, s; };

Crop parse_crop(const std::string& q, int def_s) {
  Crop c{qparam(q, "x", 0), qparam(q, "y", 0), qparam(q, "w", TM_W), qparam(q, "h", TM_H),
         qparam(q, "s", def_s)};
  c.s = std::max(1, std::min(c.s, 8));
  c.x = std::max(0, std::min(c.x, TM_W - 1));
  c.y = std::max(0, std::min(c.y, TM_H - 1));
  if (c.w < 1 || c.x + c.w > TM_W) c.w = TM_W - c.x;
  if (c.h < 1 || c.y + c.h > TM_H) c.h = TM_H - c.y;
  return c;
}

/* grab + downscale a crop into `out` (ow*oh) */
int grab_crop(const Crop& c, std::vector<uint8_t>& out, int* ow, int* oh) {
  *ow = std::max(1, c.w / c.s);
  *oh = std::max(1, c.h / c.s);
  out.resize((size_t)*ow * *oh);
  tm_cap_lock();
  int rc = tm_cap_grab_rows(c.y, c.y + c.h);
  if (rc == 0) {
    const uint8_t* l = tm_cap_luma();
    for (int y = 0; y < *oh; y++) {
      const uint8_t* src = l + (size_t)(c.y + y * c.s) * TM_PITCH + c.x;
      uint8_t* dst = &out[(size_t)y * *ow];
      if (c.s == 1) memcpy(dst, src, (size_t)*ow);
      else for (int x = 0; x < *ow; x++) dst[x] = src[x * c.s];
    }
  }
  tm_cap_unlock();
  return rc;
}

void jpg_write(void* ctx, void* data, int size) {
  std::string* s = (std::string*)ctx;
  s->append((const char*)data, (size_t)size);
}

std::mutex g_jpg_mu;
std::string g_jpg_cache;
std::string g_jpg_key;
double g_jpg_at = 0;

void serve_frame(int fd, const std::string& q) {
  Crop c = parse_crop(q, 1);
  int quality = std::max(20, std::min(qparam(q, "q", 86), 95));
  int ow = std::max(1, c.w / c.s), oh = std::max(1, c.h / c.s);
  char kbuf[64];
  snprintf(kbuf, sizeof kbuf, "%d:%d:%d:%d:%d:%d", c.x, c.y, c.w, c.h, c.s, quality);
  std::string key(kbuf);
  double now = now_ms();
  double ttl = tm_tts_synthesizing() ? 450.0 : 120.0;
  {
    std::lock_guard<std::mutex> g(g_jpg_mu);
    if (!g_jpg_cache.empty() && g_jpg_key == key && (now - g_jpg_at) < ttl) {
      reply(fd, 200, "image/jpeg", g_jpg_cache);
      return;
    }
  }
  tm_thread_background();  /* this thread only serves this picture */
  std::vector<uint8_t> rgb((size_t)ow * oh * 3);
  tm_cap_lock();
  int rc = tm_cap_grab_rgb(c.x, c.y, c.w, c.h, c.s, rgb.data());
  tm_cap_unlock();
  if (rc) {
    reply(fd, 503, "text/plain; charset=utf-8", tm_cap_status());
    return;
  }
  std::string jpg;
  stbi_write_jpg_to_func(jpg_write, &jpg, ow, oh, 3, rgb.data(), quality);
  {
    std::lock_guard<std::mutex> g(g_jpg_mu);
    g_jpg_cache = jpg;
    g_jpg_key = key;
    g_jpg_at = now_ms();
  }
  reply(fd, 200, "image/jpeg", jpg);
}

void serve_mjpeg(int fd, const std::string& q) {
  Crop c = parse_crop(q, 2);
  int fps = std::max(1, std::min(qparam(q, "fps", 12), 30));
  int quality = std::max(20, std::min(qparam(q, "q", 70), 95));
  char hdr[512];
  int n = snprintf(hdr, sizeof hdr,
                   "HTTP/1.1 200 OK\r\nContent-Type: multipart/x-mixed-replace; boundary=tmframe\r\n"
                   "Cache-Control: no-store\r\n%sConnection: close\r\n\r\n", kCors);
  if (send_all(fd, hdr, (size_t)n)) return;
  tm_thread_background();
  std::vector<uint8_t> pix;
  std::string jpg;
  double period = 1000.0 / fps;
  while (!g_quit) {
    double t0 = now_ms();
    int ow, oh;
    if (grab_crop(c, pix, &ow, &oh)) {
      usleep(500000);
      continue;
    }
    jpg.clear();
    stbi_write_jpg_to_func(jpg_write, &jpg, ow, oh, 1, pix.data(), quality);
    n = snprintf(hdr, sizeof hdr,
                 "--tmframe\r\nContent-Type: image/jpeg\r\nContent-Length: %zu\r\n\r\n", jpg.size());
    if (send_all(fd, hdr, (size_t)n) || send_all(fd, jpg.data(), jpg.size()) ||
        send_all(fd, "\r\n", 2))
      break;
    double spent = now_ms() - t0;
    if (spent < period) usleep((useconds_t)((period - spent) * 1000));
  }
}

std::string state_json() {
  TmTrStats trs = tm_tr_stats();
  const bool model_exists = tm_mt_model_exists();
  std::lock_guard<std::mutex> g(g_mu);
  char b[640];
  std::string o = "{\"ok\":true,\"version\":\"" TM_VERSION "\"";
  snprintf(b, sizeof b, ",\"hw\":\"%s\",\"vi_game_mode\":%s,\"enabled\":%s,\"debug_frames\":%s,\"editing\":%s",
           g_is_pro ? "PS5 Pro" : "PS5 Fat/Slim",
           g_set.tr.mode == TM_TR_OFF ? "true" : "false",
           g_set.enabled ? "true" : "false", g_set.debug ? "true" : "false",
           g_editing ? "true" : "false");
  o += b;
  o += ",\"play_mode\":\"" + std::string(tm_mode::names[tm_mode::current(switches_locked())]) +
       "\",\"stage\":\"" + stage_locked(trs) +
       "\",\"settings_saved\":" + (g_settings_saved ? "true" : "false");
  o += ",\"title\":\"" + json_esc(g_title) + "\",\"profile\":\"" + json_esc(g_profile) + "\"";
  o += ",\"capture\":{\"ok\":" + std::string(tm_cap_ok() ? "true" : "false") +
       ",\"status\":\"" + json_esc(tm_cap_status()) + "\"}";
  snprintf(b, sizeof b, ",\"det_ms\":%.1f,\"rec_ms\":%.1f}", g_det_ms, g_rec_ms);
  o += ",\"ocr\":{\"ready\":" + std::string(tm_ocr_ready() ? "true" : "false") +
       ",\"status\":\"" + json_esc(tm_ocr_status()) + "\"" + b;
  o += ",\"tts\":{\"ready\":" + std::string(tm_tts_ready() ? "true" : "false") +
       ",\"status\":\"" + json_esc(g_tts_loading ? "Đang nạp giọng" : tm_tts_status()) + "\"" +
       ",\"start_ms\":" + std::to_string(tm_tts_start_ms()) +
       ",\"overflow\":" + std::to_string(tm_tts_overflow() + g_translation_overflow) + "}";
  snprintf(b, sizeof b,
           ",\"settings\":{\"voice\":\"%s\",\"speed\":%.2f,\"volume\":%d,\"min_conf\":%.2f,"
           "\"stable_ms\":%d,\"hz\":%d,\"skip_speaker\":%s,\"tts_enabled\":%s,"
           "\"sub_enabled\":%s,\"sub_cover\":%s,\"sub_show_src\":%s,"
           "\"sub_size\":%d,\"sub_y\":%d,\"sub_bg\":%d,\"sub_match\":%s,\"menu_tr\":%s,\"sub_color\":\"%s\"}",
           json_esc(g_set.voice).c_str(), g_set.speed, g_set.volume, g_set.min_conf,
           g_set.stable_ms, g_set.hz, g_set.skip_speaker ? "true" : "false",
           g_set.tts_enabled ? "true" : "false", g_set.sub_enabled ? "true" : "false",
           g_set.sub_cover ? "true" : "false", g_set.sub_show_src ? "true" : "false",
           g_set.sub_size, g_set.sub_y, g_set.sub_bg, g_set.sub_match ? "true" : "false",
           g_set.menu_tr ? "true" : "false", json_esc(g_set.sub_color).c_str());
  o += b;
  o += ",\"screen\":" + tm_screen_json();
  b[0] = 0;
  o += b;
  snprintf(b, sizeof b,
           ",\"translate\":{\"local_only\":true,\"provider\":\"local\",\"mode\":%d,\"tr_style\":%d,"
           "\"local_model_loaded\":%s,\"local_model_exists\":%s,\"local_model_failed\":%s,\"local_model_status\":\"%s\","
           "\"catalog_games\":%d,\"viethoa_lines\":%d,\"unique_keys\":%d,\"cache_lines\":%d,\"common_ui\":%d,"
           "\"hits_viethoa\":%d,\"hits_cache\":%d,\"hits_local\":%d,\"errors_local\":%d,"
           "\"last_pos\":%d,\"last_ms\":%.2f,",
           g_set.tr.mode, g_set.tr.style, trs.local_model_loaded ? "true" : "false",
           model_exists ? "true" : "false", tm_mt_load_failed() ? "true" : "false",
           json_esc(tm_mt_status()).c_str(),
           trs.catalog_games, trs.active_viethoa_lines, trs.active_unique_keys,
           trs.active_cache_lines, trs.common_ui_lines, trs.hits_viethoa, trs.hits_cache,
           trs.hits_local, trs.errors_local, trs.last_script_pos, trs.last_ms);
  o += b;
  o += "\"ai_on\":" + std::string(g_set.tr_mode_on == TM_TR_HYBRID ? "true" : "false") +
       ",\"saved_age_ms\":" + std::to_string(trs.saved_age_ms) +
       ",\"save_failed\":" + (trs.save_failed ? "true" : "false") + ",";
  o += "\"catalog_id\":\"" + json_esc(g_set.tr.catalog_id) + "\","
       "\"active_id\":\"" + json_esc(trs.active_id) + "\","
       "\"active_name\":\"" + json_esc(trs.active_name) + "\","
       "\"active_genre\":\"" + json_esc(trs.active_genre) + "\","
       "\"last_engine\":\"" + json_esc(trs.last_engine) + "\","
       "\"last_match\":\"" + json_esc(trs.last_match_kind) + "\","
       "\"last_error\":\"" + json_esc(trs.last_error) + "\","
       "\"extra_prompt\":\"" + json_esc(g_set.tr.extra_prompt) + "\"}";
  o += ",\"voices\":[";
  for (int i = 0; i < tm_tts_voice_count(); i++) {
    if (i) o += ',';
    o += "{\"id\":\"" + json_esc(tm_tts_voice_id(i)) + "\",\"name\":\"" +
         json_esc(tm_tts_voice_name(i)) + "\",\"gender\":\"" +
         json_esc(tm_tts_voice_gender(i)) + "\",\"desc\":\"" +
         json_esc(tm_tts_voice_desc(i)) + "\"}";
  }
  o += "],\"regions\":[";
  double now = now_ms();
  for (size_t i = 0; i < g_regions.size(); i++) {
    const Region& r = g_regions[i];
    if (i) o += ',';
    snprintf(b, sizeof b, "{\"id\":%zu,\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d,\"on\":%s,\"conf\":%.3f,\"age_ms\":%d,",
             i, r.x, r.y, r.w, r.h, r.on ? "true" : "false", r.conf,
             r.at ? (int)(now - r.at) : -1);
    o += b;
    o += "\"name\":\"" + json_esc(r.name) + "\",\"text\":\"" + json_esc(r.text) + "\"}";
  }
  o += "],\"log\":[";
  for (size_t i = 0; i < g_log.size(); i++) {
    const LogEntry& e = g_log[i];
    if (i) o += ',';
    snprintf(b, sizeof b, "{\"ago_ms\":%d,\"region\":%d,\"conf\":%.3f,", (int)(now - e.at),
             e.region, e.conf);
    o += b;
    o += "\"engine\":\"" + json_esc(e.engine) + "\",\"src\":\"" + json_esc(e.src_text) +
         "\",\"text\":\"" + json_esc(e.text) + "\"}";
  }
  o += "]}";
  return o;
}

/* Everything the TV menu shows, short enough for its small buffer. */
std::string menu_txt() {
  const TmTrStats trs = tm_tr_stats();
  const bool named = trs.active_viethoa_lines > 0;
  std::lock_guard<std::mutex> g(g_mu);
  const int voice = tm_tts_voice_find(g_set.voice.c_str());
  char b[512];
  snprintf(b, sizeof b,
           "v1\nversion=" TM_VERSION "\nmode=%s\nai=%d\nstyle=%d\nsub_cover=%d\nsub_src=%d\n"
           "sub_size=%d\nsub_bg=%d\nsub_match=%d\nmenu_tr=%d\nvolume=%d\nspeed=%d\nnames=%d\nframe=%d\nstage=%s\n"
           "lines=%d\nsaved=%d|%d|%d\nsettings_saved=%d\n",
           tm_mode::names[tm_mode::current(switches_locked())], g_set.tr_mode_on == TM_TR_HYBRID ? 1 : 0,
           g_set.tr.style, g_set.sub_cover ? 1 : 0, g_set.sub_show_src ? 1 : 0, g_set.sub_size,
           g_set.sub_bg, g_set.sub_match ? 1 : 0, g_set.menu_tr ? 1 : 0, g_set.volume, (int)std::lround(g_set.speed * 100), g_set.skip_speaker ? 0 : 1,
           g_set.debug ? 1 : 0, stage_locked(trs), trs.active_viethoa_lines, trs.active_cache_lines,
           trs.saved_age_ms, trs.save_failed ? 1 : 0, g_settings_saved ? 1 : 0);
  std::string o = b;
  o += "voice=" + std::to_string(voice + 1) + "|" + std::to_string(tm_tts_voice_count()) + "|" +
       clean_field(voice >= 0 ? tm_tts_voice_name(voice) : "") + "\n";
  o += "pack=" + clean_field(named ? trs.active_name : "") + "\n";
  return o;
}

std::string overlay_txt() {
  const std::string pack = tm_tr_stats().active_name;
  std::lock_guard<std::mutex> g(g_mu);
  double now = now_ms();
  std::string o = "v1\n";
  char b[320];
  snprintf(b, sizeof b, "enabled=%d\ndebug=%d\nediting=%d\ntitle=%s\nqr_seq=%u\ntr_meta=%d|%s|%d\n",
           g_set.enabled ? 1 : 0, g_set.debug ? 1 : 0, g_editing ? 1 : 0,
           g_title.c_str(), g_qr_seq,
           g_set.tr.mode, "local", g_set.tts_enabled ? 1 : 0);
  o += b;
  snprintf(b, sizeof b, "sub_cfg=%d|%d|%d|%d|%d|%s|%d\n",
           g_set.sub_enabled && g_set.tr.mode ? 1 : 0, g_set.sub_cover ? 1 : 0, g_set.sub_size,
           g_set.sub_y, g_set.sub_bg, clean_field(g_set.sub_color).c_str(),
           g_set.sub_show_src ? 1 : 0);
  o += b;
  bool sub_active = g_set.enabled && g_set.sub_enabled && !g_sub.vi.empty() && now < g_sub.expires_at;
  int rx = 268, ry = g_set.sub_y, rw = 1382, rh = 44;
  if (g_sub.box.w > 0 && g_sub.box.h > 0) {
    rx = g_sub.box.x; ry = g_sub.box.y; rw = g_sub.box.w; rh = g_sub.box.h;
  } else if (g_sub.reg_idx >= 0 && g_sub.reg_idx < (int)g_regions.size()) {
    const Region& sr = g_regions[g_sub.reg_idx];
    rx = sr.x; ry = sr.y + sr.h / 2 - 20; rw = sr.w; rh = 40;
  }
  snprintf(b, sizeof b, "sub_box=%d|%d|%d|%d\n", rx, ry, rw, rh);
  o += b;
  unsigned screen = 0;
  tm_screen_txt(&screen);
  o += "screen=" + std::to_string(screen) + "\n";
  if (g_set.sub_match) {
    std::string look;
    if (sub_active && g_sub.there && (look = tm_screen_line_look(g_sub.id)).empty()) look = "?";
    o += "sub_look=" + std::to_string(g_sub.id) + "|" + std::to_string(g_sub.box.rows) + "|" + look + "\n";
  }
  o += std::string("sub_text=") + (sub_active ? "1|" : "0|") +
       clean_field(g_sub.source) + "|" +
       clean_field(sub_active ? g_sub.vi : "") + "|" +
       clean_field(sub_active ? g_sub.src : "") + "\n";
  if (g_notice.seq && now - g_notice.at < 8000) {
    snprintf(b, sizeof b, "notice=%u|%s|%d|%d|", g_notice.seq, g_notice.code, g_notice.packs, g_notice.saved);
    o += b + clean_field(g_notice.packs ? pack : "") + "\n";
  }
  for (size_t i = 0; i < g_regions.size(); i++) {
    const Region& r = g_regions[i];
    snprintf(b, sizeof b, "region=%zu|%d|%d|%d|%d|%d|", i, r.on ? 1 : 0, r.x, r.y, r.w, r.h);
    o += b;
    o += clean_field(r.name) + "|" + clean_field(r.text) + "\n";
  }
  return o;
}

void handle(int fd) {
  std::string req;
  char buf[8192];
  size_t hdr_end = std::string::npos;
  while (hdr_end == std::string::npos && req.size() < 65536) {
    ssize_t n = recv(fd, buf, sizeof buf, 0);
    if (n <= 0) return;
    req.append(buf, (size_t)n);
    hdr_end = req.find("\r\n\r\n");
  }
  if (hdr_end == std::string::npos) return;
  size_t clen = 0;
  {
    std::string head = req.substr(0, hdr_end);
    for (char& c : head) c = (char)tolower((unsigned char)c);
    size_t p = head.find("content-length:");
    if (p != std::string::npos) clen = (size_t)atol(head.c_str() + p + 15);
  }
  clen = std::min(clen, (size_t)8 * 1024 * 1024);
  std::string body = req.substr(hdr_end + 4);
  while (body.size() < clen) {
    ssize_t n = recv(fd, buf, sizeof buf, 0);
    if (n <= 0) break;
    body.append(buf, (size_t)n);
  }

  size_t sp1 = req.find(' ');
  size_t sp2 = req.find(' ', sp1 + 1);
  if (sp1 == std::string::npos || sp2 == std::string::npos) return;
  std::string method = req.substr(0, sp1);
  std::string target = req.substr(sp1 + 1, sp2 - sp1 - 1);
  std::string path = target, query;
  size_t qm = target.find('?');
  if (qm != std::string::npos) { path = target.substr(0, qm); query = target.substr(qm + 1); }

  if (method == "OPTIONS") { reply(fd, 204, "text/plain", ""); return; }
  const char* b = body.c_str();

  if (path == "/debug/maps") {
    std::string out(256 * 1024, '\0');
    int n = tm_cap_debug_maps(&out[0], out.size());
    out.resize(n > 0 ? (size_t)n : 0);
    reply(fd, 200, "text/plain; charset=utf-8", out);
    return;
  }
  if (path == "/debug/raw") {
    /* a = hex address, n = byte count (max 16 MiB) */
    uint64_t a = 0;
    size_t n = 0;
    size_t pa = query.find("a=");
    if (pa != std::string::npos) a = strtoull(query.c_str() + pa + 2, nullptr, 16);
    size_t pn = query.find("n=");
    if (pn != std::string::npos) n = (size_t)strtoull(query.c_str() + pn + 2, nullptr, 10);
    if (!a || !n || n > (16u << 20)) { reply(fd, 400, "text/plain", "a=<hex>&n=<bytes>"); return; }
    std::string out(n, '\0');
    if (tm_cap_debug_read(a, &out[0], n)) { reply(fd, 502, "text/plain", "read failed"); return; }
    reply(fd, 200, "application/octet-stream", out);
    return;
  }
  if (path == "/stream.mjpg") { serve_mjpeg(fd, query); return; }
  if (path == "/frame.jpg") { serve_frame(fd, query); return; }
  if (path == "/api/tm/state") { reply_json(fd, state_json()); return; }
  if (path == "/api/tm/overlay.txt") { reply(fd, 200, "text/plain; charset=utf-8", overlay_txt()); return; }

  if (path == "/api/tm/screen.txt") { reply(fd, 200, "text/plain; charset=utf-8", tm_screen_txt(nullptr)); return; }
  if (path == "/api/tm/menu") { reply(fd, 200, "text/plain; charset=utf-8", menu_txt()); return; }
  if (path == "/api/tm/saved") { reply_json(fd, tm_tr_saved_json()); return; }
  if (path == "/api/tm/saved/clear") {
    bool all = false;
    json_bool(b, "all", &all);
    reply_json(fd, "{\"ok\":true,\"removed\":" + std::to_string(tm_tr_clear_saved(all)) + "}");
    return;
  }

  if (path == "/api/tm/profiles") {
    reply_json(fd, tm_tr_catalog_json());
    return;
  }
  if (path == "/api/tm/show_qr") {
    std::lock_guard<std::mutex> g(g_mu);
    g_qr_seq++;
    reply_json(fd, "{\"ok\":true}");
    return;
  }
  if (path == "/api/tm/apply_profile") {
    std::string id;
    bool apply_regs = true;
    json_str(b, "id", &id);
    json_bool(b, "apply_regions", &apply_regs);
    std::string title;
    {
      std::lock_guard<std::mutex> g(g_mu);
      reset_dialogue_locked();
      g_set.tr.catalog_id = (id == "auto") ? "" : id;
      g_profile_catalog_id = g_set.tr.catalog_id;
      if (apply_regs && !g_set.tr.catalog_id.empty()) {
        std::vector<TmPresetRegion> presets;
        if (tm_tr_get_preset_regions(g_set.tr.catalog_id, &presets)) {
          g_regions.clear();
          for (const auto& pr : presets) {
            Region r;
            r.name = pr.name; r.x = pr.x; r.y = pr.y; r.w = pr.w; r.h = pr.h; r.on = true;
            clamp_region(r);
            g_regions.push_back(r);
          }
        }
      }
      save_settings_locked();
      save_regions_locked();
      title = g_title;
      id = g_set.tr.catalog_id;
    }
    tm_tr_set_active_game(title, id);
    TmTrStats st = tm_tr_stats();
    char jb[256];
    snprintf(jb, sizeof jb, "{\"ok\":true,\"active_id\":\"%s\",\"viethoa_lines\":%d,\"cache_lines\":%d}",
             json_esc(st.active_id).c_str(), st.active_viethoa_lines, st.active_cache_lines);
    reply_json(fd, jb);
    return;
  }
  if (path == "/api/tm/translate_test") {
    std::string text;
    bool show_tv = false, speak = false;
    json_str(b, "text", &text);
    json_bool(b, "show_tv", &show_tv);
    json_bool(b, "speak", &speak);
    Settings set;
    {
      std::lock_guard<std::mutex> g(g_mu);
      set = g_set;
    }
    TmTrResult res;
    tm_tr_translate(text, set.tr, false, &res);
    {
      std::lock_guard<std::mutex> g(g_mu);
      if (!uses_ai_locked()) {
        g_release_requested = true;
        g_job_cv.notify_one();
      }
    }
    if (res.ok && show_tv && !res.text.empty()) {
      std::lock_guard<std::mutex> g(g_mu);
      set_tv_subtitle_locked(0, ++g_sub_ids, res.text, text, res.source);
    }
    if (res.ok && speak && tm_tts_ready() && !res.text.empty()) {
      tm_tts_say(res.text.c_str(), set.voice.c_str(), (float)set.speed, set.volume, 1);
    }
    char jb[256];
    snprintf(jb, sizeof jb, "{\"ok\":%s,\"translated\":%s,\"pos\":%d,\"score\":%.3f,\"ms\":%.2f,",
             res.ok ? "true" : "false", res.translated ? "true" : "false",
             res.script_pos, res.score, res.elapsed_ms);
    std::string out = std::string(jb) +
                      "\"source\":\"" + json_esc(res.source) + "\","
                      "\"match_kind\":\"" + json_esc(res.match_kind) + "\","
                      "\"matched_key\":\"" + json_esc(res.matched_key) + "\","
                      "\"text\":\"" + json_esc(res.text) + "\","
                      "\"error\":\"" + json_esc(res.error) + "\"}";
    reply_json(fd, out);
    return;
  }
  if (path == "/api/tm/compare_test") {
    std::string text;
    double after_d = -1;
    bool suite = false;
    json_str(b, "text", &text);
    json_num(b, "after_pos", &after_d);
    json_bool(b, "suite", &suite);
    reply_json(fd, tm_tr_compare_test_json(text, (int)after_d, suite));
    return;
  }
  if (path == "/api/tm/upload_viethoa") {
    std::string id;
    size_t pid = query.find("id=");
    if (pid != std::string::npos) {
      size_t e = query.find('&', pid + 3);
      id = (e == std::string::npos) ? query.substr(pid + 3) : query.substr(pid + 3, e - (pid + 3));
    }
    if (id.empty()) {
      std::lock_guard<std::mutex> g(g_mu);
      id = !g_set.tr.catalog_id.empty() ? g_set.tr.catalog_id : (!g_title.empty() ? g_title : "default");
    }
    int lines = 0;
    std::string err;
    if (tm_tr_save_custom_tsv(id, body, &lines, &err)) {
      reply_json(fd, "{\"ok\":true,\"id\":\"" + json_esc(id) + "\",\"lines\":" + std::to_string(lines) + "}");
    } else {
      reply_json(fd, "{\"ok\":false,\"msg\":\"" + json_esc(err) + "\"}");
    }
    return;
  }
  if (path == "/api/tm/config") {
    /* Only the fields in the request change, so two screens that are open at
     * the same time never undo each other. */
    std::string title, catalog, mode;
    bool cat_changed = false, saved = false, ai_went = false;
    {
      std::lock_guard<std::mutex> g(g_mu);
      bool bv;
      double d;
      std::string s;
      const Settings old = g_set;
      const bool spoke = speaks_locked(), used_ai = uses_ai_locked();
      if (json_bool(b, "debug_frames", &bv)) g_set.debug = bv;
      if (json_bool(b, "skip_speaker", &bv)) g_set.skip_speaker = bv;
      if (json_bool(b, "sub_cover", &bv)) g_set.sub_cover = bv;
      if (json_bool(b, "sub_show_src", &bv)) g_set.sub_show_src = bv;
      if (json_bool(b, "sub_match", &bv)) g_set.sub_match = bv;
      if (json_bool(b, "menu_tr", &bv)) g_set.menu_tr = bv;
      if (json_num(b, "sub_size", &d)) g_set.sub_size = std::max(18, std::min((int)d, 58));
      if (json_num(b, "sub_y", &d)) g_set.sub_y = std::max(100, std::min((int)d, 1040));
      if (json_num(b, "sub_bg", &d)) g_set.sub_bg = std::max(0, std::min((int)d, 100));
      if (json_str(b, "sub_color", &s) && !s.empty() && s[0] == '#') g_set.sub_color = s;
      if (json_str(b, "voice", &s)) g_set.voice = s;
      const int voices = tm_tts_voice_count();
      if (json_num(b, "voice_step", &d) && voices > 0) {
        const int at = tm_tts_voice_find(g_set.voice.c_str()) + (d < 0 ? -1 : 1);
        g_set.voice = tm_tts_voice_id((at + voices) % voices);
      }
      if (json_num(b, "speed", &d)) g_set.speed = std::max(0.5, std::min(d, 2.5));
      if (json_num(b, "volume", &d)) g_set.volume = std::clamp((int)d, 0, tm_voice::max_volume);
      if (json_num(b, "min_conf", &d)) g_set.min_conf = std::max(0.3, std::min(d, 0.99));
      if (json_num(b, "stable_ms", &d)) g_set.stable_ms = std::clamp((int)d, 0, 350);
      if (json_num(b, "hz", &d)) g_set.hz = std::max(2, std::min((int)d, 30));

      auto sw = switches_locked();
      if (json_bool(b, "tts_enabled", &bv)) sw.speak = bv;
      if (json_bool(b, "sub_enabled", &bv)) sw.subtitles = bv;
      if (json_num(b, "tr_mode", &d)) {
        sw.translate = std::max(0, std::min((int)d, 2));
        if (sw.translate) sw.translate_on = sw.translate;
      }
      if (json_bool(b, "ai_on", &bv)) {
        sw.translate_on = bv ? TM_TR_HYBRID : TM_TR_OFFLINE_ONLY;
        if (sw.translate) sw.translate = sw.translate_on;
      }
      if (json_bool(b, "vi_game_mode", &bv)) {
        if (bv) tm_mode::apply(sw, tm_mode::Vietnamese);
        else if (!sw.translate) sw.translate = sw.translate_on;
      }
      if (json_bool(b, "enabled", &bv)) {
        if (bv && !json_find(b, "tts_enabled") && !json_find(b, "sub_enabled")) tm_mode::turn_on(sw);
        else sw.enabled = bv;
      }
      if (json_str(b, "play_mode", &s)) {
        const auto want = tm_mode::from_name(s.c_str());
        if (want != tm_mode::count) tm_mode::apply(sw, want);
      }
      set_switches_locked(sw);
      if (!g_set.sub_enabled || g_set.tr.mode == TM_TR_OFF) g_sub.expires_at = 0;

      if (json_num(b, "tr_style", &d) && std::isfinite(d))
        g_set.tr.style = (int)std::clamp(d, 0.0, 3.0);
      if (json_str(b, "tr_catalog_id", &s)) {
        std::string want = (s == "auto") ? "" : s;
        if (want != g_set.tr.catalog_id) { g_set.tr.catalog_id = want; cat_changed = true; }
      }
      if (json_str(b, "extra_prompt", &s) && s.size() <= 2000) {
        for (char& c : s) if (c == '\r' || c == '\n') c = ';';
        g_set.tr.extra_prompt = s;
      }
      saved = save_settings_locked();
      if (cat_changed || old.enabled != g_set.enabled || old.tts_enabled != g_set.tts_enabled ||
          old.tr.mode != g_set.tr.mode || old.tr.style != g_set.tr.style ||
          old.tr.extra_prompt != g_set.tr.extra_prompt) reset_dialogue_locked();
      ai_went = old.tr.mode == TM_TR_HYBRID && g_set.tr.mode == TM_TR_OFFLINE_ONLY;
      if (old.tr.mode != g_set.tr.mode) tm_log("chế độ dịch: %d -> %d", old.tr.mode, g_set.tr.mode);
      title = g_title;
      catalog = g_set.tr.catalog_id;
      mode = tm_mode::names[tm_mode::current(switches_locked())];

      /* Models are only held while a game needs them. Switched on in the middle
       * of a game, they load now and not with the next line. */
      if (!speaks_locked()) tm_tts_release();
      else if (g_live && (!spoke || old.voice != g_set.voice)) tm_tts_prepare(g_set.voice.c_str());
      if (!uses_ai_locked()) {
        g_release_requested = true;
        g_preload_requested = false;
      } else if (g_live && !used_ai) {
        g_release_requested = false;
        g_preload_requested = true;
      }
      g_job_cv.notify_one();
    }
    if (cat_changed) tm_tr_set_active_game(title, catalog);
    /* Without the AI and without ready-made lines nothing new gets translated:
     * say so, it looks like a fault otherwise. */
    if (ai_went && !title.empty() && !tm_tr_stats().active_viethoa_lines) {
      std::lock_guard<std::mutex> g(g_mu);
      notify_locked("ai_off");
    }
    reply_json(fd, "{\"ok\":true,\"saved\":" + std::string(saved ? "true" : "false") +
                   ",\"play_mode\":\"" + mode + "\"}");
    return;
  }
  if (path == "/api/tm/regions") {
    std::vector<Region> out;
    for (const std::string& o : json_objects(json_find(b, "regions"))) {
      Region r;
      double d;
      bool bv;
      std::string s;
      if (json_num(o.c_str(), "x", &d)) r.x = (int)d;
      if (json_num(o.c_str(), "y", &d)) r.y = (int)d;
      if (json_num(o.c_str(), "w", &d)) r.w = (int)d;
      if (json_num(o.c_str(), "h", &d)) r.h = (int)d;
      if (json_bool(o.c_str(), "on", &bv)) r.on = bv;
      if (json_str(o.c_str(), "name", &s)) r.name = s;
      clamp_region(r);
      if ((int)out.size() < kMaxRegions) out.push_back(r);
    }
    std::lock_guard<std::mutex> g(g_mu);
    g_regions = out;
    reset_dialogue_locked();
    save_regions_locked();
    reply_json(fd, "{\"ok\":true}");
    return;
  }
  if (path == "/api/tm/ocr") {
    if (!tm_ocr_ready()) {
      reply_json(fd, "{\"ok\":false,\"msg\":\"" + json_esc(tm_ocr_status()) + "\"}");
      return;
    }
    double d;
    Crop c{320, 860, 1280, 150, 1};
    if (json_num(b, "x", &d)) c.x = (int)d;
    if (json_num(b, "y", &d)) c.y = (int)d;
    if (json_num(b, "w", &d)) c.w = (int)d;
    if (json_num(b, "h", &d)) c.h = (int)d;
    Region rr;
    rr.x = c.x; rr.y = c.y; rr.w = c.w; rr.h = c.h;
    clamp_region(rr);
    c = Crop{rr.x, rr.y, rr.w, rr.h, 1};
    std::vector<uint8_t> pix;
    int ow, oh;
    if (grab_crop(c, pix, &ow, &oh)) {
      reply_json(fd, "{\"ok\":false,\"msg\":\"" + json_esc(tm_cap_status()) + "\"}");
      return;
    }
    tm_log("api/ocr: grab %dx%d ok, running tm_ocr_run...", ow, oh);
    static tm_ocr_line_t lines[32];
    tm_ocr_timing_t t{};
    int n = tm_ocr_run(pix.data(), ow, oh, ow, lines, 32, &t);
    tm_log("api/ocr: done n=%d det=%.1f rec=%.1f", n, t.det_ms, t.rec_ms);
    std::string o = "{\"ok\":" + std::string(n >= 0 ? "true" : "false") + ",\"lines\":[";
    std::string joined;
    char tmp[256];
    for (int i = 0; i < n; i++) {
      if (i) o += ',';
      snprintf(tmp, sizeof tmp, "{\"box\":[%d,%d,%d,%d],\"conf\":%.3f,\"text\":\"",
               lines[i].x0 + c.x, lines[i].y0 + c.y, lines[i].x1 + c.x, lines[i].y1 + c.y,
               lines[i].conf);
      o += tmp;
      o += json_esc(lines[i].text) + "\"}";
      if (!joined.empty()) joined += ' ';
      joined += lines[i].text;
    }
    snprintf(tmp, sizeof tmp, "],\"det_ms\":%.1f,\"rec_ms\":%.1f,\"text\":\"", t.det_ms, t.rec_ms);
    o += tmp;
    o += json_esc(joined) + "\"}";
    reply_json(fd, o);
    return;
  }
  if (path == "/api/tm/edit") {
    bool on = false;
    json_bool(b, "on", &on);
    std::lock_guard<std::mutex> g(g_mu);
    g_editing = on;
    reply_json(fd, "{\"ok\":true}");
    return;
  }
  if (path == "/api/tm/speak") {
    std::string text, voice;
    json_str(b, "text", &text);
    json_str(b, "voice", &voice);
    Settings s;
    {
      std::lock_guard<std::mutex> g(g_mu);
      s = g_set;
      if (g_tts_loading) {
        reply_json(fd, "{\"ok\":false,\"msg\":\"Đang nạp giọng\"}");
        return;
      }
    }
    if (!tm_tts_ready()) {
      reply_json(fd, "{\"ok\":false,\"msg\":\"" + json_esc(tm_tts_status()) + "\"}");
      return;
    }
    // Preview current values even while the debounced config save is pending.
    double d;
    if (json_num(b, "speed", &d)) s.speed = std::clamp(d, .5, 2.5);
    if (json_num(b, "volume", &d)) s.volume = std::clamp((int)d, 0, tm_voice::max_volume);
    const std::string& use_voice = voice.empty() ? s.voice : voice;
    int rc = tm_tts_say(text.c_str(), use_voice.c_str(), (float)s.speed, s.volume, 1);
    {
      std::lock_guard<std::mutex> g(g_mu);
      if (!speaks_locked() || g_title.empty()) tm_tts_release(); /* once the preview is done */
    }
    reply_json(fd, rc == 0 ? "{\"ok\":true}" : "{\"ok\":false,\"msg\":\"không đọc được\"}");
    return;
  }
  if (path == "/api/tm/stop") {
    {
      std::lock_guard<std::mutex> g(g_mu);
      ++g_speech_epoch;
      tm_tts_stop();
    }
    reply_json(fd, "{\"ok\":true}");
    return;
  }
  if (path == "/api/tm/bench") {
    char out[2048] = {};
    tm_tts_bench(out, sizeof out);
    reply_json(fd, out[0] ? out : "{\"ok\":false}");
    return;
  }
  if (path == "/api/tm/clearlog") {
    std::lock_guard<std::mutex> g(g_mu);
    g_log.clear();
    reply_json(fd, "{\"ok\":true}");
    return;
  }
  if (path == "/api/tm/overlay/region" || path == "/api/tm/overlay/add" ||
      path == "/api/tm/overlay/del" || path == "/api/tm/overlay/edit") {
    std::lock_guard<std::mutex> g(g_mu);
    bool ok = true;
    if (path == "/api/tm/overlay/region") {
      int id, x, y, w, h;
      if (sscanf(b, "%d|%d|%d|%d|%d", &id, &x, &y, &w, &h) == 5 && id >= 0 &&
          id < (int)g_regions.size()) {
        Region& r = g_regions[id];
        r.x = x; r.y = y; r.w = w; r.h = h;
        r.floats = false;
        clamp_region(r);
        reset_dialogue_locked();
        save_regions_locked();
      } else ok = false;
    } else if (path == "/api/tm/overlay/add") {
      Region r;
      char nm[128] = {0};
      if ((int)g_regions.size() < kMaxRegions &&
          sscanf(b, "%d|%d|%d|%d|%127[^\n]", &r.x, &r.y, &r.w, &r.h, nm) >= 4) {
        r.name = nm[0] ? nm : ("Vùng " + std::to_string(g_regions.size() + 1));
        clamp_region(r);
        g_regions.push_back(r);
        reset_dialogue_locked();
        save_regions_locked();
      } else ok = false;
    } else if (path == "/api/tm/overlay/del") {
      int id = atoi(b);
      if (id >= 0 && id < (int)g_regions.size()) {
        g_regions.erase(g_regions.begin() + id);
        reset_dialogue_locked();
        save_regions_locked();
      } else ok = false;
    } else {
      g_editing = atoi(b) != 0;
    }
    reply(fd, 200, "text/plain", ok ? "OK\n" : "ERR\n");
    return;
  }
  if (path == "/api/tm/quit") {
    reply_json(fd, "{\"ok\":true}");
    g_quit = 1;
    if (g_server_fd >= 0) { close(g_server_fd); g_server_fd = -1; }
    close(fd);
    tm_log("engine thoát (theo yêu cầu)");
    tm_first_run_end();
    _exit(0);
  }
  if (path == "/" || path == "/index.html") {
    reply(fd, 200, "text/html; charset=utf-8",
          "<!doctype html><meta charset=utf-8><title>Thuyet Minh engine</title>"
          "<p>Thuyết Minh engine " TM_VERSION " đang chạy. Cài đặt ở tab <b>Thuyết minh</b> "
          "của trang PSVIETHOA OSD (cổng 8386).</p><p><a href='/frame.jpg'>Ảnh hiện tại</a></p>");
    return;
  }
  reply(fd, 404, "text/plain", "not found\n");
}

void* client_thread(void* arg) {
  int fd = (int)(intptr_t)arg;
  int one = 1;
  setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
  handle(fd);
  close(fd);
  return nullptr;
}

void* accept_thread(void*) {
  while (!g_quit) {
    struct pollfd pfd = {g_server_fd, POLLIN, 0};
    if (poll(&pfd, 1, 500) <= 0) continue;
    int c = accept(g_server_fd, nullptr, nullptr);
    if (c < 0) {
      usleep(100000);
      continue;
    }
    pthread_t t;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 2 * 1024 * 1024);
    if (pthread_create(&t, &at, client_thread, (void*)(intptr_t)c) == 0) pthread_detach(t);
    else close(c);
    pthread_attr_destroy(&at);
  }
  close(g_server_fd);
  g_server_fd = -1;
  return nullptr;
}

std::string read_small(const char* path) {
  std::string out;
  if (FILE* f = fopen(path, "rb")) {
    char b[512];
    out.assign(b, fread(b, 1, sizeof b, f));
    fclose(f);
  }
  return out;
}

/* Games with ready-made lines, and a fingerprint of all translation data. */
int g_pack_games = 0;

std::string data_stamp() {
  std::vector<std::string> names;
  long long bytes = 0;
  if (DIR* d = opendir(TM_ROOT "/viethoa")) {
    while (const dirent* e = readdir(d)) {
      const std::string name = e->d_name;
      struct stat st;
      if (stat((std::string(TM_ROOT "/viethoa/") + name).c_str(), &st) != 0 || !S_ISREG(st.st_mode)) continue;
      bytes += st.st_size;
      const size_t dot = name.rfind('.');
      if (dot == std::string::npos) continue;
      const std::string stem = name.substr(0, dot), type = name.substr(dot);
      if ((type == ".vhbin" || type == ".tsv") && stem != "common_ui" && stem != "profiles" && stem != "terms")
        names.push_back(stem);
    }
    closedir(d);
  }
  std::sort(names.begin(), names.end());
  names.erase(std::unique(names.begin(), names.end()), names.end());
  g_pack_games = (int)names.size();
  unsigned char head[16] = {};
  if (FILE* f = fopen(TM_MT_MODEL_PATH, "rb")) {
    if (fread(head, 1, sizeof head, f) != sizeof head) memset(head, 0, sizeof head);
    fclose(f);
  }
  char b[256];
  snprintf(b, sizeof b, TM_VERSION " packs=%d bytes=%lld model=%02x%02x%02x%02x\n", g_pack_games, bytes,
           head[12], head[13], head[14], head[15]);
  return b;
}

/* After an update: tidy the saved lines and read the whole translation model
 * once, so a file damaged on its way to the console is noticed now and not in
 * the middle of a game. Needs no network. */
void install_data(const std::string& stamp) {
  const double t0 = now_ms();
  int files = 0;
  const int lines = tm_tr_clean_saved(&files);
  tm_mt_preload();
  const bool ok = tm_mt_loaded();
  mkdir(TM_ROOT "/cache", 0777);
  if (ok) tm_replace_file(TM_ROOT "/cache/version.txt", stamp);
  tm_log("dữ liệu mới: %d game có sẵn câu, %d câu đã lưu trong %d tệp, AI: %s, %.0f ms", g_pack_games,
         lines, files, tm_mt_status().c_str(), now_ms() - t0);
  if (ok) {
    char msg[320];
    snprintf(msg, sizeof msg, "PSVietHoa: đã cài xong. %d game có sẵn câu dịch, game khác dùng AI trên PS5.\n"
             "Translation data installed, works without a network.", g_pack_games);
    tm_notify(msg);
  } else if (g_set.tr_mode_on == TM_TR_HYBRID) {
    tm_notify("PSVietHoa: tệp AI dịch thiếu hoặc hỏng. Chép lại thư mục thuyetminh/models/mt vào /data.\n"
              "AI file missing or damaged. Copy thuyetminh/models/mt to /data again.");
  }
  std::lock_guard<std::mutex> g(g_mu);
  g_installing = false;
  if (ok && !(g_live && uses_ai_locked())) {
    g_release_requested = true;
    g_job_cv.notify_one();
  }
}

void* init_thread(void*) {
  tm_thread_background();
  g_is_pro = detect_ps5_pro();
  const std::string data = data_stamp();
  const bool new_data = read_small(TM_ROOT "/cache/version.txt") != data;
  if (new_data) {
    std::lock_guard<std::mutex> g(g_mu);
    g_installing = true;
  }
  if (new_data) tm_notify("PSVietHoa: đang cài dữ liệu dịch mới, không cần mạng…\nInstalling translation data, no network needed…");
  /* Auto-detect unlocked logical CPUs on PS5 Fat/Slim vs PS5 Pro */
  uint64_t mask = 0;
  syscall(487 /* SYS_cpuset_getaffinity */, 3 /* CPU_LEVEL_WHICH */, 1 /* CPU_WHICH_TID */, -1, sizeof(mask), &mask);
  int avail_cpus = mask ? __builtin_popcountll(mask) : 5;
  /* The game needs these cores too: more threads finish a line only slightly
   * sooner, but stall every game thread that shares them. */
  int ort_threads = (g_is_pro && avail_cpus >= 6) ? 3 : 2;
  {
    std::lock_guard<std::mutex> g(g_mu);
    int target_hz = g_is_pro ? 30 : 25;
    if (g_set.hz < 20) g_set.hz = target_hz;
  }
  tm_log("phần cứng: %s (cpuset=0x%llx, %d luồng CPU) -> %d luồng ORT",
         g_is_pro ? "PS5 Pro" : "PS5 Fat/Slim",
         (unsigned long long)mask, avail_cpus, ort_threads);
  /* OCR + TTS share 1 global thread pool (2 MB stack, allow_spinning=0) */
  if (!file_exists(TM_ROOT "/models/ocr/det.ort") || !file_exists(TM_ROOT "/models/ocr/rec.ort")) {
    tm_log("thiếu model OCR trong %s", kModelsOcr);
  } else {
    double t0 = now_ms();
    int rc = tm_ocr_init(kModelsOcr, ort_threads);
    tm_log("OCR init rc=%d %.0f ms: %s", rc, now_ms() - t0, tm_ocr_status());
  }
  /* voice: shares the global ORT thread pool */
  int rc = tm_tts_init(kModelsTts, ort_threads);
  {
    std::lock_guard<std::mutex> g(g_mu);
    g_tts_loading = g_starting = false;
    if (rc != 0) tm_tts_stop();
    else if (g_live && speaks_locked()) tm_tts_prepare(g_set.voice.c_str());
  }
  tm_log("TTS init rc=%d: %s", rc, tm_tts_status());
  if (new_data) install_data(data);
  return nullptr;
}

}  // namespace

extern "C" void tm_service_ask_old_to_quit(void) {
  auto port_open = []() -> bool {
    int c = socket(AF_INET, SOCK_STREAM, 0);
    if (c < 0) return false;
    struct sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(TM_PORT);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bool ok = connect(c, (struct sockaddr*)&a, sizeof a) == 0;
    close(c);
    return ok;
  };
  int c = socket(AF_INET, SOCK_STREAM, 0);
  if (c >= 0) {
    struct sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(TM_PORT);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(c, (struct sockaddr*)&a, sizeof a) == 0) {
      const char q[] = "POST /api/tm/quit HTTP/1.0\r\nContent-Length: 0\r\n\r\n";
      send(c, q, sizeof q - 1, 0);
      struct timeval tv = {1, 0};
      setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
      char tmp[128];
      recv(c, tmp, sizeof tmp, 0);
    }
    close(c);
  }
  for (int i = 0; i < 15 && port_open(); i++) usleep(100000);
  const pid_t old_pid = port_open() ? psvh_pid_saved() : 0;
  if (old_pid > 1 && old_pid != getpid()) {
    tm_log("kill old engine pid %d", (int)old_pid);
    kill(old_pid, SIGKILL);
    for (int i = 0; i < 20 && port_open(); i++) usleep(100000);
  }
}

extern "C" int tm_service_start(void) {
  mkdir(TM_ROOT, 0777);
  mkdir(TM_ROOT "/profiles", 0777);
  unlink(TM_ROOT "/engine.pid");   /* up to beta 2: survived a restart and then named another process */
  tm_tr_init(TM_ROOT "/viethoa", TM_ROOT "/cache");
  {
    std::lock_guard<std::mutex> g(g_mu);
    load_settings_locked();
    use_profile_locked("");   /* the "default" pack is loaded by tm_tr_init() */
  }
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) return -1;
  int one = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#ifdef SO_REUSEPORT
  setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof one);
#endif
  struct sockaddr_in a;
  memset(&a, 0, sizeof a);
  a.sin_family = AF_INET;
  a.sin_port = htons(TM_PORT);
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (bind(fd, (struct sockaddr*)&a, sizeof a) != 0) {
    if (errno == EADDRINUSE) {
      for (int i = 0; i < 20; i++) {
        usleep(150000);
        if (bind(fd, (struct sockaddr*)&a, sizeof a) == 0) goto bound;
      }
    }
    tm_log("không mở được cổng %d (errno %d)", TM_PORT, errno);
    close(fd);
    return -1;
  }
bound:
  if (listen(fd, 16) != 0) {
    tm_log("listen cổng %d lỗi (errno %d)", TM_PORT, errno);
    close(fd);
    return -1;
  }
  g_server_fd = fd;
  psvh_pid_save(getpid());
  pthread_t t;
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setstacksize(&at, 2 * 1024 * 1024);
  pthread_create(&t, &at, accept_thread, nullptr);
  pthread_detach(t);
  pthread_create(&t, &at, init_thread, nullptr);
  pthread_detach(t);
  pthread_create(&t, &at, watch_thread, nullptr);
  pthread_detach(t);
  pthread_create(&t, &at, translate_worker_thread, nullptr);
  pthread_detach(t);
  tm_screen_start(ask_screen);
  pthread_attr_destroy(&at);
  tm_log("engine " TM_VERSION " nghe cổng %d", TM_PORT);
  return 0;
}

extern "C" int tm_service_alive(void) { return !g_quit || g_server_fd >= 0; }
