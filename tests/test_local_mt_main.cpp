#undef NDEBUG
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <string>
#include "../overlay/thuyetminh/tm_translate.h"
#include "../overlay/thuyetminh/tm_local_mt.h"

extern "C" void tm_log(const char*, ...) {}

int main() {
  const char* model = "release/thuyetminh/models/mt/opus-en-vi.bin";
  const char* cache = "build/test_tm_cache";
  std::remove("build/test_tm_cache/default.tsv");
  std::remove("build/test_tm_cache/PPSA99999.tsv");
  tm_mt_set_model_path(model);
  tm_mt_release();
  assert(tm_mt_model_exists());
  assert(!tm_mt_loaded());

  TmTrConfig cfg;
  cfg.mode = TM_TR_HYBRID;
  cfg.style = 0;
  tm_tr_init("release/thuyetminh/viethoa", cache);
  tm_tr_set_active_game("", "default");

  TmTrResult r;
  tm_tr_translate("I will protect you.", cfg, true, &r);
  assert(r.ok && r.translated && !r.text.empty());
  assert(r.source == "opus_mt");
  assert(r.text.find("Tôi") != std::string::npos);
  assert(tm_mt_loaded());

  /* Several sentences at once: none may be dropped. */
  tm_tr_translate("Hold on. I hear something. Get down!", cfg, false, &r);
  assert(r.ok && r.text.find("Tôi nghe") != std::string::npos && r.text.find("Tôi nghe") > 4);
  assert(std::count(r.text.begin(), r.text.end(), '.') + std::count(r.text.begin(), r.text.end(), '!') == 3);

  cfg.style = 2;
  tm_tr_translate("I will protect you.", cfg, false, &r);
  assert(r.ok && !r.text.empty());

  TmTrConfig packs = cfg;
  packs.mode = TM_TR_OFFLINE_ONLY;
  tm_tr_translate("A sentence that is absent from every pack.", packs, false, &r);
  assert(!r.ok && r.text.empty() && r.source == "offline_miss");

  tm_tr_translate("I will protect you.", packs, false, &r);
  assert(r.ok && r.source == "cache" && !r.text.empty());

  // Another reading of the same line finds it; a doubtful one is not kept.
  tm_tr_translate("I will protect you", packs, false, &r);
  assert(r.ok && r.source == "cache");
  tm_tr_translate("The old bridge is gone.", cfg, true, &r, false);
  assert(r.ok && r.source == "opus_mt");
  tm_tr_translate("The old bridge is gone.", packs, false, &r);
  assert(!r.ok);
  assert(tm_tr_stats().active_cache_lines == 1 && tm_tr_stats().saved_age_ms >= 0);
  assert(!tm_tr_stats().save_failed && !tm_tr_stats().pack_loading);

  // Each game has its own lines, and they survive a restart without a network.
  tm_tr_set_active_game("PPSA99999", "");
  tm_tr_translate("I will protect you.", packs, false, &r);
  assert(!r.ok);
  tm_tr_translate("We leave at dawn.", cfg, true, &r);
  assert(r.ok);
  tm_tr_init("release/thuyetminh/viethoa", cache);
  tm_tr_translate("I will protect you.", packs, false, &r);
  assert(r.ok && r.source == "cache");
  std::string list = tm_tr_saved_json();
  assert(list.find("\"lines\":2") != std::string::npos && list.find("PPSA99999") != std::string::npos);
  int files = 0;
  assert(tm_tr_clean_saved(&files) == 2 && files == 2);

  // Menu labels: their own words, saved for next time, never part of a dialogue.
  TmTrConfig menu = cfg, menu_packs = packs;
  menu.menu = menu_packs.menu = true;
  for (auto [en, vi] : {std::pair{"Outfits", "Trang phục"}, {"New Game", "Trò chơi mới"},
                        {"New Game+", "Chơi mới+ (New Game+)"}, {"ADD TO TRUNK", "Thêm vào cốp xe"},
                        {"Controller vibration", "Rung tay cầm"}}) {
    tm_tr_translate(en, menu_packs, false, &r);
    assert(r.ok && r.text == vi);
  }
  tm_tr_translate("Right", packs, false, &r);
  assert(!r.ok);
  tm_tr_translate("Show the old bridge on the map", menu, false, &r);
  assert(r.ok && r.source == "opus_mt" && !tm_tr_is_fragment_of_recent("the old bridge on the map"));
  tm_tr_translate("Show the old bridge on the map", menu_packs, false, &r);
  assert(r.ok && r.source == "cache");
  assert(tm_tr_clear_saved(false) == 2);
  tm_tr_translate("We leave at dawn.", cfg, true, &r);
  assert(r.ok);

  // Clearing one game leaves the others; clearing all leaves nothing.
  assert(tm_tr_clear_saved(false) == 1);
  tm_tr_translate("I will protect you.", packs, false, &r);
  assert(!r.ok);
  assert(tm_tr_clean_saved(&files) == 1 && files == 1);
  assert(tm_tr_clear_saved(true) == 1 && tm_tr_clean_saved(&files) == 0 && files == 0);

  tm_mt_set_model_path("build/no-such-opus-mt.bin");
  tm_mt_release();
  tm_tr_translate("This must fail without a local model.", cfg, false, &r);
  assert(!r.ok && r.text.empty() && !r.error.empty());
  assert(tm_mt_load_failed());
  tm_mt_set_model_path(model);
  tm_mt_release();
  assert(tm_mt_model_exists());

  puts("PASS local OPUS-MT, style rules, cache, offline miss and missing-model handling");
}
