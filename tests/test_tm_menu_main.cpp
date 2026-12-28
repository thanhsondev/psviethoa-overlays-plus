// What the TV menu says about translation: parsing, status lines, messages.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <string>
#include "../overlay/payload/psvh_tm_menu.hpp"

using namespace tm_menu;

static int letters(const char* s) {
  int n = 0;
  for (; *s; ++s) n += ((unsigned char)*s & 0xC0) != 0x80;
  return n;
}

int main() {
  State s = start;
  assert(!parse("", s) && !parse("not found\n", s) && !parse(nullptr, s));
  assert(parse("v1\nversion=x\nmode=voice\nai=0\nstyle=9\nsub_cover=1\nsub_src=1\nsub_size=24\nsub_bg=100\n"
               "volume=900\nspeed=125\nnames=1\nframe=1\nstage=ready\nlines=629280\nsaved=25|1200|0\n"
               "settings_saved=0\nvoice=3|30|Yến Nhi (Miền Nam)\npack=GTA VI\nnew_field=1\n", s));
  assert(s.mode == MODE_VOICE && !s.ai && s.style == 3 && s.sub_cover && s.sub_src && s.sub_size == 24);
  assert(s.volume == max_volume && s.speed == 125 && s.names && s.frame && s.lines == 629280);
  assert(s.saved == 25 && s.saved_age == 1200 && !s.save_failed && !s.settings_saved);
  assert(s.voice_at == 3 && s.voices == 30 && std::string(s.voice) == "Yến Nhi (Miền Nam)");
  assert(std::string(s.stage) == "ready");
  assert(!s.menu_tr && !s.sub_match && place(s) == PLACE_COVER);
  assert(parse("v1\nmenu_tr=1\nsub_match=1\n", s) && s.menu_tr && place(s) == PLACE_MATCH);
  for (const Text& t : place_names) assert(letters(t.vi) <= 18 && letters(t.en) <= 18);
  for (const char* f : place_fields) assert(strlen(f) < 96);
  // An unknown mode of a newer version changes nothing.
  assert(parse("v1\nmode=karaoke\n", s) && s.mode == MODE_VOICE);

  // Left and right visit every mode once; Off sits at the end.
  Mode m = MODE_BOTH;
  for (int i = 0; i < MODES; ++i) { assert(step(step(m, 1), -1) == m); m = step(m, 1); }
  assert(m == MODE_BOTH && step(MODE_BOTH, -1) == MODE_OFF);

  char n[16];
  assert(std::string(count_text(629280, true, n)) == "629.280" && std::string(count_text(1234567, false, n)) == "1,234,567");
  assert(std::string(count_text(25, true, n)) == "25" && std::string(count_text(-1, true, n)) == "0");

  // Every status fits its line on the TV, and none is empty.
  const char* stages[] = {"install", "start", "no_ocr", "off", "pack", "no_ai", "home", "wait", "ai", "voice", "ready"};
  int widest = 0;
  auto check = [&](const State& st) {
    for (bool vi : {true, false}) {
      char out[200] = "";
      stage_text(st, vi, out, sizeof(out));
      assert(out[0]);
      if (letters(out) > widest) widest = letters(out);
      assert(letters(out) <= 62);
    }
  };
  for (const char* stage : stages)
    for (int mode = 0; mode < MODES; ++mode)
      for (int bits = 0; bits < 128; ++bits) {
        State t = start;
        snprintf(t.stage, sizeof(t.stage), "%s", stage);
        t.mode = (Mode)mode;
        t.answers = bits & 1;
        t.wanted = bits & 2;
        t.crashed = bits & 64;
        t.ai = bits & 4;
        t.lines = bits & 8 ? 629280 : 0;
        t.saved_age = bits & 16 ? 100 : -1;
        t.save_failed = bits & 32;
        t.saved = 8192;
        t.quiet = bits & 8 ? 60 : 0;
        check(t);
      }
  // After a panic the first page says why it is off, and only while it is off.
  State down = start;
  down.crashed = true;
  char why[200];
  stage_text(down, true, why, sizeof(why));
  assert(!strstr(why, "tắt đột ngột"));
  down.wanted = false;
  stage_text(down, true, why, sizeof(why));
  assert(strstr(why, "tắt đột ngột") && strstr(why, "← →"));
  for (auto& help : mode_help) assert(letters(help.vi) <= 62 && letters(help.en) <= 62);
  for (auto& name : mode_names) assert(letters(name.vi) <= 22 && letters(name.en) <= 22);

  Card card;
  for (const char* code : {"loading", "ready", "ready_vi", "ai_off", "no_ai", "no_ocr"})
    for (int packs : {0, 629280})
      for (bool vi : {true, false}) {
        assert(notice_text(code, packs, 8192, vi, card) && card.title[0] && card.text[0]);
        assert(letters(card.title) <= 32 && letters(card.text) <= 42);
      }
  assert(!notice_text("something_new", 0, 0, true, card));
  printf("PASS menu state, modes, numbers and status lines (widest %d of 62)\n", widest);
}
