/* PSVIETHOA Thuyet Minh PS5: Standalone Offline VietHoa (1:1 FrozenMemory Compare-Text)
 * + in-process OPUS-MT English -> Vietnamese inference.
 *
 * All subtitle processing runs directly inside tm_engine.elf.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <string>
#include <vector>

enum TmTranslateMode {
  TM_TR_OFF          = 0, /* Khong dich (chi doc chu tieng Viet san co) */
  TM_TR_OFFLINE_ONLY = 1, /* Chi tra goi Viet Hoa ps5tiengviet + cache offline tren PS5 */
  TM_TR_HYBRID       = 2  /* Uu tien Viet Hoa offline (0 ms) -> OPUS-MT tren PS5 */
};

struct TmPresetRegion {
  std::string name;
  int x = 268;
  int y = 832;
  int w = 1382;
  int h = 194;
};

struct TmTrConfig {
  int mode = TM_TR_HYBRID;          /* 0=off, 1=pack only, 2=pack + local OPUS-MT */
  std::string catalog_id;           /* "" = auto-detect by PS5/PS4 TITLE_ID, or explicit id */
  int style = 0;  // 0=original, 1=cha/con, 2=ta/ngươi, 3=tôi/bạn
  std::string extra_prompt;         /* Vietnamese word substitutions, applied after cache lookup */
  bool menu = false;                /* a label on the screen, not a line of dialogue */
};

struct TmTrStats {
  bool local_model_loaded = false;
  int catalog_games = 0;
  int active_viethoa_lines = 0;
  int active_unique_keys = 0;
  int active_cache_lines = 0;
  int saved_age_ms = -1;      /* since a new line was kept, -1 = not in this session */
  bool save_failed = false;   /* storage refused the last line */
  bool pack_loading = false;
  int common_ui_lines = 0;
  int hits_viethoa = 0;
  int hits_cache = 0;
  int hits_local = 0;
  int errors_local = 0;
  int last_script_pos = -1;
  float last_ms = 0.0f;
  std::string active_id;
  std::string active_name;
  std::string active_genre;
  std::string last_engine;
  std::string last_match_kind;
  std::string last_error;
};

struct TmTrResult {
  bool ok = false;
  bool translated = false;
  bool same = false;      /* the model returned the original words */
  int script_pos = -1;
  double score = 0.0;
  std::string matched_key;
  std::string match_kind; /* "exact", "following", "near", "opening", "ui", "cache", "local", "orig" */
  std::string text;       /* final Vietnamese text */
  std::string source;     /* "viethoa", "cache", "opus_mt", "local_error", "orig" */
  std::string error;
  float elapsed_ms = 0.0f;
};

void tm_tr_init(const char* viethoa_dir, const char* cache_dir);
void tm_tr_set_active_game(const std::string& ps5_title_id, const std::string& forced_catalog_id);
bool tm_tr_get_preset_regions(const std::string& catalog_id, std::vector<TmPresetRegion>* out);
std::string tm_tr_match_title_id(const std::string& ps5_title_id);

bool tm_tr_needs_translation(const std::string& text);
bool tm_tr_is_fragment_of_recent(const std::string& piece);
/* keep=false: use the translation now but do not save it for later. */
void tm_tr_translate(const std::string& src, const TmTrConfig& cfg, bool push_context, TmTrResult* out,
                     bool keep = true);
void tm_tr_clear_context();

/* Run 1:1 Console Translator compare-text query or self-test benchmark on PS5 */
std::string tm_tr_compare_test_json(const std::string& query, int after_pos, bool run_suite);

/* Lines saved on the console. Cleaning rewrites files of older versions and
 * returns the lines left; clearing returns the lines removed. */
int tm_tr_clean_saved(int* files);
int tm_tr_clear_saved(bool all);
std::string tm_tr_saved_json();

TmTrStats tm_tr_stats();
std::string tm_tr_catalog_json();
bool tm_tr_save_custom_tsv(const std::string& catalog_id, const std::string& tsv_body, int* lines_out, std::string* err_out);
