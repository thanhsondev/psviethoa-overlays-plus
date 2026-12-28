/* SPDX-License-Identifier: GPL-3.0-or-later */
#undef NDEBUG
#include "../overlay/payload/psvh_tm_view.hpp"
#include "../overlay/payload/psvh_tv_style.hpp"
#include "../overlay/payload/psvh_logo.hpp"
#include "../overlay/payload/psvh_qr.hpp"
#include <cassert>
#include <initializer_list>
#include <algorithm>
#include <cstdio>
#include <string>

/* Texts in the place of the game's own. */
static void test_stand() {
  using namespace tm_view;
  assert(base_letter(0x1EAD) == 'a' && base_letter(0x1EA4) == 'A' && base_letter(0x111) == 'd' && base_letter(0x1B0) == 'u');
  assert(base_letter(0xE0) == 'a' && base_letter(0xDD) == 'Y' && base_letter('m') == 'm');
  const char* label = "Trò chơi mới";
  const float w = word_width(label, label + strlen(label), false) * 30;
  Stand a = stand_text(label, 30, 1, 400, 40, 120, w + 20, 0, false, false, false);
  assert(a.fit.lines.count == 1 && a.px == 30 && a.first == 400);           // fits: same size, same base line
  a = stand_text(label, 30, 1, 400, 40, 120, w * .92f, 0, false, false, false);
  assert(a.fit.lines.count == 1 && a.px < 30 && a.px >= 26 && a.first < 400 && a.first > 397);
  a = stand_text(label, 30, 1, 400, 40, 120, w * .6f, 1, false, false, false);
  assert(a.fit.lines.count == 2 && a.px >= 25);                             // room below: a second line
  const char* text = "Lên chuyến phà cũ ra đảo và tìm người gác hải đăng trước khi nước dâng ngập con đường trở về làng.";
  a = stand_text(text, 28, 3, 700, 46, 500, 620, 1, false, false, false);
  assert(a.fit.lines.count == 3 && a.fit.pitch == 46 && a.first == 700 && a.fit.width <= 541);
  a = stand_text(text, 28, 1, 900, 40, 700, 800, 1, true, true, true);
  assert(a.fit.lines.count == 2 && a.first + a.fit.pitch == 900);           // a subtitle grows upwards
  /* All subtitles of a scene have one size, however long they are. */
  for (const char* line : {"Nhốt con vào ngực.", text, "Hoàng đế Emhyr đã hành quân vào lãnh thổ của chúng ta... bao vây mọi pháo đài từ đây tới Ngọn "
                           "Núi Xanh. Bị nguyền rủa và đói khát, hắn cắn và cắn."})
    for (int rows : {1, 2}) assert(stand_text(line, 31, rows, 871, 40, 700, 1500, 1, true, true, true).px == 31);
  for (float room = 60; room < 900; room += 37) {
    a = stand_text(text, 32, 1, 900, 40, 50, room, 1, true, true, true);
    int bytes = 0;
    for (int i = 0; i < a.fit.lines.count; ++i) bytes += a.fit.lines.part[i].bytes;
    assert(a.fit.lines.count >= 1 && bytes + a.fit.lines.count - 1 == (int)strlen(text));   // no word is lost
  }
  std::puts("PASS translations keep the base line, shrink a little, then use another line");
}

int main() {
  using namespace tm_view;
  static_assert(welcome_seconds == 5);
  static_assert(sizeof(tv_style::logo_rects) / sizeof(tv_style::LogoRect) <= 60);
  for (auto rect : tv_style::logo_rects) {
    assert(rect.w && rect.h && rect.x + rect.w <= 44 && rect.y + rect.h <= 24);
    assert(rect.color < sizeof(tv_style::logo_colors) / sizeof(tv_style::Rgb));
  }
  assert(tv_style::notice_y(0, 5000) < 0);
  assert(tv_style::notice_y(320, 4680) == 0);
  assert(tv_style::notice_y(4800, 200) == 0);
  assert(tv_style::notice_y(4920, 80) < 0);
  tv_style::Slide slide{};
  for (unsigned ms : {96u, 160u, 224u}) {
    slide.start(-28, 0, ms);
    for (unsigned i = 0; i < ms; i += 32) {
      float previous = slide.value;
      assert(slide.step(32) && slide.value > previous && slide.value <= 0);
    }
    assert(slide.value == 0 && !slide.step(32));
    slide.start(500, 0, ms);
    assert(slide.step(32) && slide.value > 0 && slide.value < 500);
    slide.start(slide.value, 300, ms);
    assert(slide.step(ms + 17) && slide.value == 300 && !slide.step(1));
    slide.start(10, 10, ms);
    assert(!slide.step(32) && slide.value == 10);
  }
  std::puts("PASS logo bounds, welcome, focus reversal, tab motion and idle frames");
  assert(controls_y(820, 160) == edge);
  assert(controls_y(20, 90) + control_h <= 1080 - edge);
  assert(controls_y(20, 90) > 110);
  Box stored{};
  assert(stored.changes({12, 18, 100, 80}) == 15);
  assert(stored.changes({12, 18, 100, 80}) == 0);
  assert(stored.changes({13, 18, 100, 80}) == 1);
  assert(stored.changes({13, 18, 110, 90}) == 12);
  std::puts("PASS editor docking and geometry updates");
  tv_style::MenuLayout menu{0, -1, 0, 4};
  for (int count : {0, 1, 5, 6, 8, 9, 11, 128}) {
    menu.resize(count);
    assert(!menu.resize(count));
    assert(tv_style::top + tv_style::height(count) < 1080 - 54);
    for (int i = 0; i < count; ++i) {
      const int scroll = i < tv_style::rows ? 0 : i - tv_style::rows + 1;
      menu.move(i, scroll, count);
      assert(tv_style::row_top(menu.selected) + tv_style::row <= tv_style::info_top(count));
      assert(!menu.move(i, scroll, count));
    }
  }
  assert(menu.move(0, 0, 0) && menu.selected == -1);
  assert(menu.page(3, 5) && !menu.page(3, 5) && menu.page(3, 6));
  std::puts("PASS hub, tabs, empty and scrolling lists, unchanged frame");
  {
    using namespace tv_style;
    static constexpr Section cut[] = {{0, "a", "a"}, {3, "b", "b"}, {8, "c", "c"}};
    const Sections s{cut, 3}, flat{nullptr, 0};
    assert(s.lines(0) == 0 && s.lines(3) == 4 && s.lines(9) == 12 && flat.lines(9) == 9);
    assert(s.item_at(0) == -1 && s.item_at(4) == -2 && s.item_at(10) == -3 && flat.item_at(7) == 7);
    for (int count : {1, 3, 9, 128})
      for (const Sections& set : {s, flat}) {
        int scroll = 0;
        for (int step = 0; step < count * 2; ++step) {  // down to the end, then back up
          const int item = step < count ? step : 2 * count - 1 - step, line = set.line_of(item);
          assert(set.item_at(line) == item);
          scroll = set.scroll_to(item, scroll, count);
          assert(scroll >= 0 && line >= scroll && line < scroll + rows);
          assert(scroll == 0 || scroll + rows <= set.lines(count));
          if (line && set.item_at(line - 1) < 0) assert(scroll < line);  // its heading shows too
        }
      }
  }
  std::puts("PASS list sections, cursor mapping and scrolling");
  {
    using namespace tv_style;
    MenuMotion m{};
    const float x0 = left + pad;
    for (int count : {0, 1, 6, 11, 128}) {
      m.select(count ? 0 : -1, false);
      m.open(count);
      assert(m.pose().x == -(left + width) && m.pose().name[0] == hidden);
      unsigned ms = 0;
      float roll = 0;
      while (m.active()) {
        m.step(16);
        ms += 16;
        assert(ms <= 720);  // and then nothing moves until the next button
        const MenuPose p = m.pose();
        assert(p.info >= roll && p.info <= info_top(count));
        roll = p.info;
        for (int i = 0; i < rows; ++i)  // never drawn below the unrolled panel
          assert(p.name[i] == hidden || row_top(i) + row <= p.info + 1);
      }
      const MenuPose p = m.pose();
      assert(p.x == 0 && p.info == info_top(count));
      // An empty list keeps one blank row and no highlight.
      assert(p.name[0] == x0 + (count ? 6 : 0) && p.focus == (count ? row_top(0) : hidden));
    }
    static_assert(!menu_covers(240, 890) && menu_covers(400, 300) && !menu_covers(1000, 300));
    // Any row glides, never past its target, and the marker arrives first.
    m.select(5, true);
    m.step(16);
    float a = m.pose().focus;
    assert(a > row_top(0) && a < row_top(5) && m.pose().marker > a);
    m.select(1, true);  // reversed half way: continue from where it is
    assert(m.pose().focus == a);
    for (int i = 0; i < 12; ++i) m.step(16);
    assert(m.pose().focus == row_top(1) && m.pose().name[1] == x0 + 6 && m.pose().name[5] == x0);
    m.change_page(1);
    assert(m.pose().name[8] == x0 + 20);
    m.scroll(1);
    for (int i = 0; i < 24; ++i) m.step(16);
    assert(m.pose().name[8] == x0 && m.pose().list == 0);
    m.set_level(2, 0, false);
    m.set_level(2, 1, true);
    m.step(16);
    assert(m.pose().level[2] > 0 && m.pose().level[2] < 1);
    m.set_level(2, 1, true);  // a redraw half way must not restart it
    for (int i = 0; i < 9; ++i) m.step(16);
    assert(m.pose().level[2] == 1);
    for (float level : {0.f, .5f, 1.f}) {
      Bar track, knob_bar;
      row_bars(ROW_SWITCH, 3, 0, level, 0, track, knob_bar);
      assert(knob_bar.x >= track.x + 2 && knob_bar.x + knob_bar.w <= track.x + track.w - 2);
      assert(track.x + track.w == left + width - pad && knob_bar.y > track.y);
      row_bars(ROW_SLIDER, 3, 0, level, 0, track, knob_bar);
      assert(knob_bar.x == track.x && knob_bar.w > 0 && knob_bar.w <= track.w);
    }
    m.open(6);
    m.step(48);
    m.close();  // closed before it finished opening
    for (int i = 0; i < 11; ++i) { assert(m.active()); m.step(16); }
    assert(!m.enter.active() && m.pose().x == -(left + width));
    m.open(6);
    assert(!m.closing);
  }
  std::puts("PASS menu opening, staggered rows, glide, controls, tab change and closing");
  CardTimer card{30, 0};
  assert(card.update(1000, false, false) == 30);
  assert(card.update(1080, false, false) == 30);
  assert(card.update(2032, false, false) == 29);
  assert(card.update(4000, true, false) == 0);
  assert(card.update(9000, false, false) == 0);
  card.pending = 25;
  assert(card.update(10000, true, false) == 0);
  assert(card.update(14000, false, false) == 25);
  assert(card.update(14032, false, true) == 0);
  assert(card.update(15000, false, false) == 0);
  card.pending = 30;
  assert(card.update(16000, false, false) == 30);
  assert(card.update(45999, false, false) == 1);
  assert(card.update(46000, false, false) == 0);
  assert(!lan_address(nullptr) && !lan_address("127.0.0.1") && !lan_address("Offline"));
  assert(lan_address("192.168.1.23"));
  std::puts("PASS variable cadence, pairing, menu suppression, dismiss and offline");
  Layout a{32, 950, 50, 90, 400, 120, false};
  Layout b = a;
  b.x0 += 50;
  assert(!a.matches(b));  // the translation also has to stay clear of a moved line
  b = a;
  b.cover = true;
  assert(!a.matches(b));
  a.cover = true;
  ++b.x0;
  assert(!a.matches(b));
  b = a;
  ++b.size;
  assert(!a.matches(b));
  for (float h : {60.f, 110.f, 200.f})
    for (int y0 : {0, 40, 500, 880, 930, 1010})
      for (int lh : {0, 40, 90}) {
        const float y = beside(970, h, y0, lh);
        assert(y >= 24 && y + h <= 1060.01f);
        assert(!lh || y + h <= y0 || y >= y0 + lh);
      }
  assert(beside(970, 60, 0, 0) == 910 && beside(970, 60, 300, 40) == 910);
  assert(beside(970, 60, 900, 40) == 826);  // directly above the game's line
  char tmp[6];
  copy_text(tmp, "Đường");
  assert(!strcmp(tmp, "Đư"));
  std::puts("PASS subtitle layout invalidation and UTF-8");

  // Ten units per byte, so widths are easy to follow.
  auto broken = [](const char* text, float limit) {
    const Lines l = break_lines(text, limit, 10, [](const char* p, const char* q) { return (float)(q - p) * 10; });
    std::string out;
    for (int i = 0; i < l.count; ++i) {
      if (i) out += "|";
      out.append(text + l.part[i].at, l.part[i].bytes);
      assert(l.part[i].width == (float)l.part[i].bytes * 10);
    }
    return out;
  };
  assert(broken("", 200).empty() && broken("   ", 200).empty());
  assert(broken("One line stays one line", 230) == "One line stays one line");
  // No single word left behind on the last line.
  assert(broken("aaaa bbbb cccc dddd eeee", 230) == "aaaa bbbb cccc|dddd eeee" ||
         broken("aaaa bbbb cccc dddd eeee", 230) == "aaaa bbbb|cccc dddd eeee");
  // A nearby comma wins over a slightly more even cut.
  assert(broken("Come with me now, or stay here", 200) == "Come with me now,|or stay here");
  // Longer than all lines together: nothing is lost and it still ends.
  std::string lots;
  for (int i = 0; i < 90; ++i) lots += "word ";
  const std::string cut = broken(lots.c_str(), 300);
  assert(std::count(cut.begin(), cut.end(), '|') == max_sub_lines - 1);
  assert(std::count(cut.begin(), cut.end(), 'w') == 90);
  // Fewer words than the width asks for lines.
  assert(broken("averyveryverylongwordwithoutspaces", 100) == "averyveryverylongwordwithoutspaces");
  assert(broken("averyveryverylongword anotherveryverylongword", 50) ==
         "averyveryverylongword|anotherveryverylongword");
  // Every length and limit: nothing lost, no line over the limit unless it is one word.
  for (int words = 1; words <= 60; ++words)
    for (int limit = 40; limit <= 900; limit += 37) {
      std::string text;
      for (int i = 0; i < words; ++i) text += std::string(1 + (i * 7 + words) % 9, 'a' + i % 26) + (i % 5 == 4 ? ", " : " ");
      const Lines l = break_lines(text.c_str(), (float)limit, 10,
                                  [](const char* p, const char* q) { return (float)(q - p) * 10; });
      assert(l.count >= 1 && l.count <= max_sub_lines);
      size_t at = 0;
      for (int i = 0; i < l.count; ++i) {
        assert(l.part[i].bytes > 0 && l.part[i].at == (int)at);
        at += l.part[i].bytes + 1;
        const std::string line = text.substr(l.part[i].at, l.part[i].bytes);
        if (i + 1 < l.count) assert(l.part[i].width <= limit || line.find(' ') == std::string::npos);
      }
      assert(at == text.size());
    }
  std::puts("PASS subtitles stay on one line or break evenly");
  PsvhQrMatrix qr{};
  assert(psvh_qr_encode("http://192.168.1.23:8386/#translate", &qr));
  const int width = qr.SIZE * module_px + quiet_px * 2;
  assert(width < card_width && 82 + width + 72 < card_height);
  std::puts("PASS QR encoding and geometry");
  test_stand();
}
