/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "../overlay/thuyetminh/tm_dialogue.hpp"
#include <cstdio>

using namespace tm_dialogue;

/* Reads a screen the way the engine does; returns the lines used and how often it had to look again. */
struct Reader {
  SubBox region;
  Window window;
  int again = 0;
  std::string read(const std::vector<SubBox>& screen) {
    for (again = 0; again < 9; ++again) {
      const SubBox w = window.of(region);
      std::vector<SubBox> seen;
      std::vector<int> id;
      for (size_t i = 0; i < screen.size(); ++i) {
        const SubBox& s = screen[i];
        const int x0 = std::max(s.x, w.x), y0 = std::max(s.y, w.y);
        const int x1 = std::min(s.x + s.w, w.x + w.w), y1 = std::min(s.y + s.h, w.y + w.h);
        if (x1 - x0 < 12 || y1 - y0 < 10) continue;
        seen.push_back({x0, y0, x1 - x0, y1 - y0});
        id.push_back((int)i);
      }
      auto in = Window::belong(region, seen);
      Window::only_middle(seen, in);
      if (window.grow(region, seen, in)) continue;
      std::string o;
      for (size_t i = 0; i < seen.size(); ++i) {
        if (!in[i] || window.cut(region, seen[i])) continue;
        const SubBox& s = screen[id[i]];
        o += (char)('0' + id[i]);
        if (seen[i].w != s.w || seen[i].h != s.h) o += '!';      // only a part of it
      }
      return o;
    }
    return "endless";
  }
};

/* Lines the reader saw in The Witcher 3, where the voice said them twice, and
 * rows of its menus, which the voice must not say at all. */
static bool test_voice() {
  bool ok = true;
  auto expect = [&](const char* name, bool good) {
    if (!good) std::printf("FAIL %s\n", name);
    ok = ok && good;
  };
  auto keys = [](const char* s) { return split_words(collapse_spaces(s)).keys; };
  const char* same[][2] = {
      {"It's uninstructive. Not to mention unreasonable.", "If's uninstructive. Not to mention unreasonable."},
      {"And yet you do not plead? You do not kneel to dust yourheads with ash?", "And yet you do not plead? You do not kneel to dustiyour heads with ash?"},
      {"Go and train with her. Then come back. Itll give me a chance to put my face on.", "Go and train with her. Then come back. Itill give me a chance to put my face on."},
      {"Of all the women l've known, youte the only one who does that before...", "Of all the women N've known, youte the only one who does that before..."}};
  for (auto& p : same) {
    expect(p[1], same_line(keys(p[0]), keys(p[1])));
    RollingMemory m;
    expect("said once", !m.extract_new(p[0], 1000).empty() && m.extract_new(p[1], 1400).empty());
    SpokenGuard g;
    expect("not repeated", !g.repeats(p[0], 1000) && g.repeats(p[1], 9000));
  }
  // The Witcher 3, 2026-12-28 18:23: this line stood still and was spoken six times.
  {
    const char* right = "It's uninstructive. Not to mention unreasonable.", *wrong = "W's uninstructive. Not to mention unreasonable.";
    expect(wrong, same_line(keys(right), keys(wrong)) && same_line(keys(wrong), keys(right)));
    SpokenGuard g;
    bool quiet = !g.repeats(right, 16000);
    for (double at : {22000., 31000., 73000., 94000., 96000.}) quiet = quiet && g.repeats(wrong, at);
    expect("a paused line is said once", quiet);
    expect("somebody else speaks", !g.repeats("We must look into the trials we failed long ago!", 97000));
  }
  const char* other[][2] = {
      {"Reach the tower before wave 1 begins.", "Reach the tower before wave 2 begins."},
      {"We have 10 minutes left to do this.", "We have 16 minutes left to do this."},
      {"Turn to the left at the old bridge.", "Turn to the right at the old bridge."},
      {"I told you to wait for me at home", "I told you to wait for me at home, go"},
      {"He went to the market with your brother.", "She went to the market with your brother."},
      {"You have to go to the old mill.", "You have to go to the new mill."},
      {"We have to be there before the king.", "We have to be here before the king."},
      {"You must not go back in there.", "You must now go back in there."},
      {"Cái đó nó to lắm rồi đấy", "Cái đó nó nhỏ lắm rồi đấy"},
      {"Đừng đi về phía bên trái nhé con.", "Đừng đi về phía bên phải nhé con."}};
  for (auto& p : other) expect(p[1], !same_line(keys(p[0]), keys(p[1])));

  for (const char* s : {"Hide Minimap During Exploration Off", "Witcher Se", "Witcher", "REMASTERED", "NEW GAME", "Main Quests", "Subtitle Font Size 0"})
    expect(s, looks_like_label(s));
  for (const char* s : {"Shit -mountain pass is beautiful as ever.", "You've known many?", "Come here", "No.", "GET DOWN!", "Chúng ta đi thôi",
                        "What's it matter? Only ever thought of you...", "\"Why have the gods forsaken us?\"", "Geralt, wait for me", "Đi nào con"})
    expect(s, !looks_like_label(s));

  Home home;
  const SubBox line{727, 844, 482, 42}, next{183, 844, 1574, 41}, row{586, 818, 813, 40};
  for (int i = 0; i < 2; ++i) { expect("a new place", !home.knows(next, i * 2000.)); home.add(line, i * 2000.); }
  expect("the usual place", home.knows(next, 30000) && !home.knows(row, 6000) && !home.knows(next, 50000));

  auto left = [&](const SubBox& region, const std::vector<SubBox>& all) {
    auto in = Window::belong(region, all);
    Window::only_middle(all, in);
    Window::not_right(region, all, in);
    std::string o;
    for (size_t i = 0; i < in.size(); ++i) if (in[i]) o += (char)('0' + i);
    return o;
  };
  const SubBox wide{97, 792, 1734, 118};
  expect("hints for the buttons are not read", left(wide, {{1546, 826, 207, 37}, {1551, 866, 199, 32}}).empty() &&
         left(wide, {{724, 866, 467, 46}, {1546, 826, 207, 37}}) == "0");
  expect("a long line found in pieces", left(wide, {{621, 843, 480, 42}, {1110, 840, 396, 46}}) == "01");
  expect("a game that writes at the left keeps its voice", left(wide, {{340, 812, 200, 40}}) == "0");
  expect("a region drawn at the right", left({1300, 792, 560, 118}, {{1546, 826, 207, 37}}) == "0");

  // White letters over scenery that moves.
  const SubBox win{0, 0, 400, 80}, at{40, 20, 320, 40};
  auto picture = [&](int text, int noise) {
    std::vector<uint8_t> p(200 * 40);
    for (int y = 0; y < 40; ++y)
      for (int x = 0; x < 200; ++x) {
        const bool in = x >= 20 && x < 180 && y >= 10 && y < 30, ink = in && ((x * 7 + text * 13) / 5 + y / 7 * 3 + text) % 5 == 0;
        p[(size_t)y * 200 + x] = ink ? 235 : (uint8_t)(40 + (x * 31 + y * 17 + noise * 97) % 110);
      }
    return p;
  };
  expect("letters stay over moving scenery", letters_stay(picture(1, 1), picture(1, 9), win, at));
  expect("other letters are noticed", !letters_stay(picture(1, 1), picture(2, 1), win, at) &&
         !letters_stay(picture(1, 1), std::vector<uint8_t>(200 * 40, 60), win, at));
  expect("snow is not lettering", !letters_stay(std::vector<uint8_t>(200 * 40, 240), std::vector<uint8_t>(200 * 40, 240), win, at));

  Recall<int> recall;
  recall.add("Your kings have failed you, so now you turn to the gods!", .97f, 0, 7);
  const int* hit = recall.find("Your kings have failed you, so now youturn to the gods!", .96f, 11000);
  expect("a lost space needs no new translation", hit && *hit == 7);
  recall.add("itcher Senses Hold now", .92f, 0, 8);
  expect("a better reading is translated", !recall.find("Witcher Senses Hold now", .96f, 100) && !recall.find("You must run!", .9f, 100));

  const SubBox region{320, 785, 1280, 150};
  auto used = [&](const std::vector<SubBox>& all) {
    auto in = Window::belong(region, all);
    Window::only_middle(all, in);
    std::string o;
    for (size_t i = 0; i < in.size(); ++i) if (in[i]) o += (char)('0' + i);
    return o;
  };
  expect("answers beside the subtitle", used({{1090, 780, 520, 38}, {1090, 826, 430, 38}, {690, 872, 560, 40}}) == "2");
  expect("a line found in pieces", used({{621, 843, 294, 42}, {924, 840, 396, 51}}) == "01");
  expect("two centred rows", used({{520, 812, 880, 40}, {600, 862, 720, 40}}) == "01");
  expect("a paragraph from the left", used({{420, 812, 1080, 40}, {420, 862, 610, 40}}) == "01");
  expect("a game that writes at the left", used({{340, 812, 700, 40}, {340, 862, 610, 40}}) == "01");
  return ok;
}

static bool test_places() {
  bool ok = true;
  auto expect = [&](const char* name, const std::string& got, const std::string& want) {
    if (got != want) std::printf("FAIL %s: got '%s', want '%s'\n", name, got.c_str(), want.c_str());
    ok = ok && got == want;
  };
  const SubBox usual{320, 860, 1280, 150}, skip{1652, 962, 80, 38};
  Reader r{usual};
  expect("inside", r.read({{600, 915, 720, 40}}), "0");
  if (r.again) { std::puts("FAIL a line inside needs no second look"); ok = false; }
  r = {usual};
  expect("cut at the top (The Witcher 3)", r.read({{738, 844, 464, 40}, skip}), "0");
  expect("as wide as the screen", r.read({{110, 846, 1704, 40}, skip}), "0");
  expect("next line stays complete", r.read({{744, 846, 452, 40}, skip}), "0");
  r = {usual};
  expect("two rows, one outside", r.read({{520, 812, 880, 40}, {600, 862, 720, 40}, skip}), "01");
  r = {usual};
  expect("cut at the bottom", r.read({{520, 930, 880, 40}, {600, 984, 720, 40}}), "01");
  r = {usual};
  expect("other texts near it", r.read({{640, 900, 640, 40}, {60, 905, 180, 30}, {1700, 905, 160, 30}, {900, 780, 120, 24}}), "0");
  r = {{500, 900, 920, 90}};
  expect("a region that leaves out the buttons", r.read({{620, 925, 680, 40}, {830, 1010, 260, 26}}), "0");
  r = {{320, 1000, 1280, 80}};
  expect("edge of the screen", r.read({{600, 1036, 720, 40}}), "0");
  r = {usual};
  expect("a tall picture is not a line", r.read({{700, 500, 300, 500}}), "");

  Scout s;
  ok = ok && !s.due(1000, 0) && s.due(1600, 0) && !s.due(2000, 0) && s.due(2800, 0) && !s.due(9000, 8000);
  ok = ok && Scout::place({744, 700, 452, 40}) && Scout::place({200, 700, 1520, 40}) && !Scout::place({60, 700, 452, 40}) &&
       !Scout::place({900, 700, 120, 40}) && !Scout::place({500, 700, 920, 120});
  ok = ok && s.sure({744, 700, 452, 40}, "We leave at dawn, all of us.", .95f, 0);
  s.reset();
  const SubBox at{744, 700, 452, 40};
  ok = ok && !s.sure(at, "Hold to open the door", .95f, 0) && !s.sure(at, "Hold to open the door", .95f, 3000) &&
       s.sure({700, 703, 540, 40}, "She never came back", .95f, 6000) && !s.sure(at, "ee you gauer", .7f, 9000);
  const SubBox home = Scout::home(at);
  ok = ok && home.y <= 645 && home.y + home.h >= 745 && Scout::home({700, 1050, 400, 30}).y == 930;
  return ok;
}

int main() {
  int failures = 0;
  auto check = [&](bool ok, const char* name) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) ++failures;
  };
  check(test_places(), "cut lines are read whole, the region finds the subtitles");
  check(test_voice(), "only dialogue is spoken, and a line only once");
  Runtime r;
  auto frame = [&](const char* text, double ms, float conf = .97f, int stable = 60) {
    std::string result;
    for (auto& line : r.process_observation(text, conf, ms, stable)) {
      auto fresh = r.rolling.extract_new(line.text, ms);
      if (fresh.empty()) continue;
      if (!result.empty()) result += "|";
      result += fresh;
    }
    return result;
  };
  check(frame("Chúng ta đi thôi.", 0) == "Chúng ta đi thôi.", "complete sentence");
  check(frame("Chúng ta đi thôi.", 80).empty(), "static duplicate");
  check(frame("Chúng ta đi thôi. Nhanh!", 150) == "Nhanh!", "new short ending");
  r = {};
  check(frame("Anh có nghe tôi", 0).empty() &&
        frame("Anh có nghe tôi không?", 40) == "Anh có nghe tôi không?", "typewriter completion");
  r = {};
  check(frame("Đi", 0).empty() && frame("Chúng ta trễ rồi.", 32) == "Đi|Chúng ta trễ rồi.", "displaced two letters");
  r = {};
  check(frame("Chúng ta đi", 0, .96f, 0) == "Chúng ta đi", "zero stability");
  r = {};
  check(frame("Chúng ta đi", 0).empty() && frame("Chúng ta đi", 65) == "Chúng ta đi" &&
        frame("Chúng ta đi đi!", 160) == "đi!", "one repeated word added");
  r = {};
  check(frame("Cẩn thận ở phía sau.", 0) == "Cẩn thận ở phía sau." &&
        frame("Cẩn thận ở phía sau. Đi!", 100) == "Đi!", "rolling two-letter command");
  r = {};
  frame("Đừng đi về bên phải.", 0);
  check(frame("Đừng đi về bên trái.", 500) == "Đừng đi về bên trái.", "similar sentence with different meaning");
  r = {};
  frame("Tôi nghe thấy rồi.", 0);
  for (int ms = 200; ms < 5000; ms += 600) frame("", ms);
  check(frame("Tôi nghe thấy rồi.", 5100) == "Tôi nghe thấy rồi.", "repeat after blank");
  r = {};
  frame("Tôi nghe thấy rồi.", 0);
  check(frame("Tôi nghe thấy rồi.", 10500).empty(), "a busy console that did not look for ten seconds");
  r = {};
  frame("Chờ tôi", 0, .77f);
  check(frame("Chờ tôi", 60, .77f).empty() && frame("Chờ tôi", 280, .77f) == "Chờ tôi", "low confidence requires stability");
  check(sample_action(true, false, true, 30, 40) == Sample::Wait &&
        sample_action(true, false, true, 105, 40) == Sample::Read &&
        sample_action(true, false, false, 60, 40) == Sample::Wait &&
        sample_action(true, false, false, 100, 40) == Sample::Read &&
        sample_action(true, false, false, 300, 200) == Sample::Wait &&
        sample_action(true, false, true, 451, 900) == Sample::Read, "OCR leaves CPU time for the game");
  check(sample_action(true, true, true, 40, 90) == Sample::Reuse &&
        sample_action(true, true, false, 700, 30) == Sample::Read, "static frame cache");
  check(looks_like_sign("CHỌN") && !looks_like_sign("ĐI!"), "HUD and command");
  r = {};
  frame("Đến đây ngay. Mau lên.", 0);
  check(frame("Mau lên. Chạy đi!", 200) == "Chạy đi!", "two rows rolling");
  r = {};
  check(frame("Đi!", 0) == "Đi!" && frame("Ừ!", 35) == "Ừ!", "fast short commands");
  r = {};
  frame("Đừng đi về bên trái.", 0);
  check(frame("Đừng đi về", 60).empty() && frame("Đừng đi về", 130).empty() &&
        frame("Đừng đi về bên trái.", 200).empty(), "last row flicker");
  r = {};
  frame("Tôi sẽ đến ngay.", 0);
  check(frame("", 80).empty() && frame("Tôi sẽ đến ngay.", 160).empty(), "brief blank");
  r = {};
  frame("Tôi sẽ đến ngay.", 0);
  check(frame("Tôi sẽ đến ngay.", 3300).empty() &&
        frame("Tôi sẽ đến ngay. Nhớ nhé!", 3500) == "Nhớ nhé!", "long lived line plus suffix");
  // The Witcher 3 on PS5, 2026-12-28: one still line was spoken four times.
  r = {};
  check(frame("I see you gather before me... hungry... terrified...", 0) ==
            "I see you gather before me... hungry... terrified..." &&
        frame("I see you gather before me... hungry..o terrified...", 2000, .95f).empty() &&
        frame("I see you gather before me... hungry. terrified...", 4000, .95f).empty() &&
        frame("I see you gather before me... hungry.o terrified...", 4600, .92f).empty() &&
        frame("Clutching your babes to your breast.", 5200) == "Clutching your babes to your breast.",
        "flickering ellipsis on a still line");
  check(mend_ellipsis("hungry..o terrified.o") == "hungry... terrified..." &&
        mend_ellipsis("J.O. said 3.00, etc. go. Too") == "J.O. said 3.00, etc. go. Too" &&
        mend_ellipsis("Đợi đã.. tôi") == "Đợi đã.. tôi" && mend_ellipsis("Khoan.. tôi") == "Khoan... tôi",
        "ellipsis repair leaves initials and numbers alone");
  r = {};
  frame("You do not kneel to dust yourheads with ash?", 0);
  check(frame("You do not kneel to dust your heads with ash?", 300).empty() &&
        frame("You do not kneeI to dust your hcads with ash?", 600).empty(), "lost space and wrong letter");
  r = {};
  frame("You can trust him with this.", 0);
  check(!frame("You can't trust him with this.", 300).empty(), "negation is a new line");
  r = {};
  frame("Meet me at the gate in 10 minutes.", 0);
  check(!frame("Meet me at the gate in 16 minutes.", 300).empty(), "number is a new line");
  r = {};
  frame("The gods allowed unholy forces to slip into our domain.", 0);
  check(frame("The gods allowed unholy forces to slip into our domain. Run!", 300) == "Run!", "short word added in English");
  r = {};
  frame("We must look into the trials we failed long ago!", 0);
  frame("We mst lok nto te trals we fled lng ago!", 100);
  check(frame("We must look into the trials we failed long ago!", 200).empty(), "line returns after a bad frame");
  r = {};
  frame("Chúng ta phải đi ngay bây giờ.", 0);
  frame("ngay bây giờ.", 100);
  check(frame("Chúng ta phải đi ngay bây giờ.", 200).empty(), "first row flicker");
  r = {};
  frame("Yet we did not banish it.", 0);
  const bool held = r.still_shows("Yet we did not banish it.");
  frame("", 100);
  check(held && !r.still_shows("Yet we did not banish it."), "translation follows its source line");
  // The Witcher 3, 2026-12-28 08:33: the closed game's last line was spoken again.
  LiveGate gate;
  gate.reset(1000);
  check(!gate.settled(5900) && gate.settled(6000), "a starting game is left alone");
  bool stale = false;
  for (int i = 0; i < 600; ++i) stale |= gate.feed(77);
  check(!stale && !gate.feed(78) && !gate.feed(79) && gate.feed(80) && gate.feed(80),
        "frozen capture buffer is never read");
  gate.reset(9000);
  check(!gate.live && !gate.feed(80), "the next game waits again");
  SpokenGuard said;
  check(!said.repeats("Yet we did not banish it, instead studying the arcane.", 0) &&
        said.repeats("Yet we did not banish lt, instead studying the arcane.", 9000) &&
        said.repeats("Yet we did not banish it, instead studying the arcane.", 25000) &&
        !said.repeats("Yet we did not banish it, instead studying the arcane.", 146000),
        "a line is spoken once per window");
  check(!said.repeats("No.", 150000) && !said.repeats("No.", 150500) &&
        !said.repeats("Meet me there in 10 minutes.", 151000) &&
        !said.repeats("Meet me there in 16 minutes.", 151500), "short replies and new numbers are spoken");
  check(is_lone_letter("..o") && is_lone_letter("...3") && !is_lone_letter("I...") &&
        !is_lone_letter("Ừ.") && !is_lone_letter("No.") && !is_lone_letter("..."),
        "the first letter of a line being drawn is not a reply");

  // A line keeps the confidence of its own frames, not of the empty one after it.
  tm_dialogue::Runtime own;
  check(own.process_observation("Come here", .93f, 0, 60).empty(), "not stable yet");
  auto brief = own.process_observation("", 0.f, 40, 60);
  check(brief.size() == 1 && brief[0].text == "Come here" && brief[0].conf == .93f, "own confidence");
  own = {};
  own.process_observation("TOR", .80f, 0, 60);
  check(own.process_observation("", 0.f, 40, 60).empty(), "a flash of scenery is not a line");
  own = {};
  own.process_observation("Run!", .80f, 0, 60);
  check(own.process_observation("", 0.f, 40, 60).size() == 1, "a short shout still counts");
  return failures ? 1 : 0;
}
