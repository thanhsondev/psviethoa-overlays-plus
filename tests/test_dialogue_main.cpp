/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "../overlay/thuyetminh/tm_dialogue.hpp"
#include <cstdio>

using namespace tm_dialogue;

int main() {
  int failures = 0;
  auto check = [&](bool ok, const char* name) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) ++failures;
  };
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
  frame("", 200);
  check(frame("Tôi nghe thấy rồi.", 5100) == "Tôi nghe thấy rồi.", "repeat after blank");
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
        !said.repeats("Yet we did not banish it, instead studying the arcane.", 46000),
        "a line is spoken once per window");
  check(!said.repeats("No.", 50000) && !said.repeats("No.", 50500) &&
        !said.repeats("Meet me there in 10 minutes.", 51000) &&
        !said.repeats("Meet me there in 16 minutes.", 51500), "short replies and new numbers are spoken");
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
