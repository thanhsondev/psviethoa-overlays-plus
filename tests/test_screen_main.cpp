/* Menu translation in place, run against a drawn screen.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#undef NDEBUG
#include "../overlay/thuyetminh/tm_capture.h"
#include "../overlay/thuyetminh/tm_ocr.h"
#include "../overlay/thuyetminh/tm_screen.h"
#include "../overlay/thuyetminh/tm_screen.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <functional>
#include <mutex>
#include <thread>

using namespace tm_screen;

/* ------------------------------------------------ a console made of rectangles */

struct Label { int x, y, w, h; std::string text; Color ink, back; };
static std::mutex world_mu, cap_mu;
static std::vector<Label> world;
static int cursor[4] = {};               // x, y, w, h of the frame around the chosen row
static Color scene{40, 44, 60};
static std::atomic<int> camera{0};      // changes every frame while the player moves
static std::atomic<bool> camera_runs{false};
static std::atomic<int> finds{0}, reads{0}, models{0};
static uint8_t frame[1088][TM_PITCH], rgb[1080][1920][3];

static void put(int x, int y, Color c) {
  rgb[y][x][0] = c.r; rgb[y][x][1] = c.g; rgb[y][x][2] = c.b;
  frame[y][x] = (uint8_t)luma(c);
}

static void draw() {
  std::lock_guard<std::mutex> g(world_mu);
  if (camera_runs) ++camera;
  for (int y = 0; y < 1080; ++y)
    for (int x = 0; x < 1920; ++x) {
      Color c = scene;
      if (camera) c.r = c.g = c.b = (uint8_t)(40 + ((x / 20 * 37 + y / 20 * 91 + camera * 53) % 120));
      put(x, y, c);
    }
  for (const Label& l : world)
    for (int y = 0; y < l.h; ++y)
      for (int x = 0; x < l.w; ++x) {
        const int margin = l.h / 5, step = std::max<int>(8, (l.w - 2 * margin) / (int)l.text.size());
        const int at = (x - margin) / step;
        bool ink = x >= margin && x < l.w - margin && y >= margin && y < l.h - margin && at < (int)l.text.size();
        if (ink) {
          const unsigned c = (unsigned char)l.text[at] * 2654435761u;      // a pattern for each letter
          ink = l.text[at] != ' ' && (c >> ((x - margin) % step * 4 / step + 4 * ((y - margin) * 5 / (l.h - 2 * margin))) & 1);
        }
        put(l.x + x, l.y + y, ink ? l.ink : l.back);
      }
  const int cx = cursor[0], cy = cursor[1], cw = cursor[2], ch = cursor[3];
  for (int i = 0; i < 2 && ch; ++i) {
    for (int x = 0; x < cw; ++x) { put(cx + x, cy + i, {230, 230, 230}); put(cx + x, cy + ch - 1 - i, {230, 230, 230}); }
    for (int y = 0; y < ch; ++y) { put(cx + i, cy + y, {230, 230, 230}); put(cx + cw - 1 - i, cy + y, {230, 230, 230}); }
  }
}

extern "C" {
void tm_cap_lock(void) { cap_mu.lock(); }
void tm_cap_unlock(void) { cap_mu.unlock(); }
int tm_cap_grab(void) { draw(); return 0; }
const uint8_t* tm_cap_luma(void) { return frame[0]; }
int tm_cap_grab_rgb(int, int, int w, int h, int s, uint8_t* out) {
  for (int y = 0; y < h / s; ++y)
    for (int x = 0; x < w / s; ++x) memcpy(out + ((size_t)y * (w / s) + x) * 3, rgb[y * s][x * s], 3);
  return 0;
}
int tm_cap_grab_rgb_band(int, int, int s, uint8_t* out) { return tm_cap_grab_rgb(0, 0, TM_W, TM_H, s, out); }
int tm_cap_grab_rows(int, int) { return tm_cap_grab(); }
void tm_log(const char*, ...) {}
int tm_ocr_find(const uint8_t*, int, int, int, int, int (*out)[4], int max) {
  ++finds;
  std::lock_guard<std::mutex> g(world_mu);
  int n = 0;
  for (const Label& l : world) if (n < max) { int b[4] = {l.x, l.y, l.x + l.w, l.y + l.h}; memcpy(out[n++], b, sizeof b); }
  return n;
}
}

std::vector<Line> tm_ocr_read_box(const uint8_t* gray, int pitch, int x0, int y0, int x1, int y1) {
  ++reads;
  std::lock_guard<std::mutex> g(world_mu);
  if (pitch != TM_PITCH) {      // a copy of one row, to be read once more: whose letters are these?
    for (const Label& l : world) {
      bool same = l.w == x1 && l.h == y1;
      for (int y = l.h / 5; same && y < l.h - l.h / 5; ++y) same = !memcmp(gray + (size_t)y * pitch, &frame[l.y + y][l.x], l.w);
      if (same) return {Line{x0, y0, x1, y1, .98f, l.text}};
    }
    return {};
  }
  for (const Label& l : world)
    if (l.x == x0 && l.y == y0) return {Line{x0, y0, x1, y1, .98f, l.text}};
  return {};
}

void tm_tr_translate(const std::string& s, const TmTrConfig& cfg, bool context, TmTrResult* r, bool) {
  assert(cfg.menu && !context);      // a label never enters the dialogue
  *r = {};
  if (s == "Settings") { r->ok = r->translated = true; r->text = "Cài đặt"; return; }
  if (cfg.mode != TM_TR_HYBRID) return;
  ++models;
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  r->ok = r->translated = true;
  r->text = s == "Saved outfits" ? "Trang phục đã lưu" : s == "Beach shirt" ? "Áo đi biển" : "Dịch: " + s;
}

/* ------------------------------------------------------------------- helpers */

static std::mutex ask_mu;
static TmScreenAsk want;
static TmScreenAsk ask() { std::lock_guard<std::mutex> g(ask_mu); return want; }
static void set(std::function<void(TmScreenAsk&)> f) { std::lock_guard<std::mutex> g(ask_mu); f(want); }
static void change(std::function<void()> f) { std::lock_guard<std::mutex> g(world_mu); f(); }
static std::string text() { return tm_screen_txt(nullptr); }
static bool has(const char* s) { return text().find(s) != std::string::npos; }
static double wait_for(const char* what, std::function<bool()> f, int ms = 4000) {
  const auto t0 = std::chrono::steady_clock::now();
  for (;;) {
    const double d = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (f()) return d;
    if (d > ms) { std::printf("FAIL %s\n%s", what, text().c_str()); std::fflush(stdout); std::abort(); }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
}
static void pause(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

/* --------------------------------------------------------------------- tests */

static std::vector<Glyph> glyphs(const char* s, float x, float step) {
  std::vector<Glyph> g;
  for (; *s; ++s, x += step) if (*s != '~') g.push_back({std::string(1, *s), x, .99f});
  return g;
}

static void test_text() {
  assert(upper("Áo đi biển, thưởng ổ khóa") == "ÁO ĐI BIỂN, THƯỞNG Ổ KHÓA");
  assert(sentence_case("ADD TO TRUNK (1/5)") == "Add to trunk (1/5)");
  assert(all_capitals("EXIT") && all_capitals("L1 SHOP") && !all_capitals("Exit") && !all_capitals("52,954"));
  assert(sentences("Reduces damage. Armour applies to hits. ok").size() == 2);
  assert(sentences("Ask Mr. Smith about the old mill. He knows.").size() == 2 && sentences("I met J. Carver there. He ran.").size() == 2);
  assert(sentences("I see you gather before me... Hungry and terrified.").size() == 1);
  assert(is_label({0, 0, 90, 30, .9f, "Exit"}, .7f) && !is_label({0, 0, 90, 30, .5f, "Exit"}, .7f));
  assert(!is_label({0, 0, 90, 30, .9f, "52,954"}, .7f) && !is_label({0, 0, 90, 30, .9f, "R1"}, .7f));
  assert(fits_label("Add to trunk", "Thêm vào cốp xe") && !fits_label("Controller vibration", "Tên"));

  auto cut = cut_line(glyphs("ADD TO TRUNK~~~~~~~~~EXIT", 110, 11), 100, 50, 400, 90);
  assert(cut.size() == 2 && cut[0].text == "ADD TO TRUNK" && cut[1].text == "EXIT" && cut[1].x0 > cut[0].x1);
  cut = cut_line(glyphs("O ACCESSORIES", 110, 14), 100, 50, 300, 90);
  assert(cut.size() == 1 && cut[0].text == "ACCESSORIES" && cut[0].x0 > 118);
  cut = cut_line(glyphs("A new day", 110, 14), 100, 50, 240, 90);
  assert(cut.size() == 1 && cut[0].text == "A new day" && cut[0].x0 == 100);
  std::puts("PASS letters, labels, joined boxes and icons");
}

/* Letters made of bars, so that every edge is known. */
struct Canvas {
  std::vector<uint8_t> gray, rgb;
  std::vector<Color> px;
  explicit Canvas(Color c) : gray(1920 * 1080), rgb(960 * 540 * 3), px(1920 * 1080, c) {}
  void bar(int x, int y, int w, int h, Color c) {
    for (int j = y; j < y + h; ++j) for (int i = x; i < x + w; ++i) px[(size_t)j * 1920 + i] = c;
  }
  /* Returns where the ink ends. cap: height of a capital, stem: width of a bar. */
  int write(const char* t, int x, int base, int cap, int stem, Color c, int grow = 0) {
    const int low = cap * 74 / 100, wide = cap * 6 / 10;
    int end = x;
    auto b = [&](int bx, int by, int w, int h) { bar(bx - grow, by - grow, w + 2 * grow, h + 2 * grow, c); end = bx + w; };
    for (; *t; ++t) {
      const bool big = *t >= 'A' && *t <= 'Z';
      const int top = big ? cap : low;
      if (*t == ' ') { x += cap / 2; continue; }
      if (*t == 'i' || *t == 'l') { b(x, base - cap - 1, stem, cap + 1); x += stem + cap / 6; continue; }
      b(x, base - top, stem, *t == 'p' ? top + cap / 3 : top);
      b(x, base - top, wide, stem);
      b(x + wide - stem, base - top, stem, top);
      if (*t == 'p' || *t == 'o') b(x, base - stem, wide, stem);
      x += wide + cap / 6;
    }
    return end;
  }
  Picture done() {
    for (size_t i = 0; i < px.size(); ++i) gray[i] = (uint8_t)luma(px[i]);
    for (int y = 0; y < 540; ++y)
      for (int x = 0; x < 960; ++x) {
        const Color c = px[(size_t)y * 2 * 1920 + x * 2];
        memcpy(&rgb[((size_t)y * 960 + x) * 3], &c, 3);
      }
    return {rgb.data(), 960, 540, 2};
  }
  Ink ink(int x0, int y0, int x1, int y1, const char* t, float first = -1, float last = -1) {
    const Picture p = done();
    return measure(gray.data(), 1920, 1920, 1080, p, x0, y0, x1, y1, t, true, first, last);
  }
};
static bool about(float a, float b, float d) { return std::fabs(a - b) <= d; }

static void test_measure() {
  const Color white{240, 240, 240}, dark{40, 38, 51}, black{12, 12, 14}, gold{246, 214, 96}, brick{206, 160, 120};
  {
    Canvas c(dark);
    const int end = c.write("Anno pin", 200, 400, 28, 3, white);
    const Ink k = c.ink(190, 362, end + 9, 414, "Anno pin");
    assert(k.ok && k.bright && about(k.base, 400, .6f) && about(k.cap, 28, 1.2f) && about(k.left, 200, 1) && about(k.right, end, 1));
    assert(!k.rim && weight_of(k.stem, -1) == 1);
  }
  {   /* a button that is smaller than the box, heavy dark letters */
    Canvas c(dark);
    c.bar(180, 372, 220, 36, white);
    const int end = c.write("ANNO", 200, 400, 18, 4, black);
    const Ink k = c.ink(186, 360, 330, 420, "ANNO");
    assert(k.ok && !k.bright && about(k.base, 400, .6f) && about(k.cap, 18, 1) && about(k.right, end, 1) && weight_of(k.stem, -1) == 2);
  }
  {   /* yellow with a black outline on a wall that is just as light */
    Canvas c(brick);
    c.write("ANNO PAN", 200, 400, 28, 4, black, 2);
    const int end = c.write("ANNO PAN", 200, 400, 28, 4, gold);
    const Ink k = c.ink(190, 362, end + 9, 414, "ANNO PAN");
    assert(k.ok && k.bright && k.rim > 1 && about(k.base, 400, .7f) && about(k.cap, 28, 1.5f));
    Item it;
    it.cover[0] = 192; it.cover[1] = 364; it.cover[2] = end - 184; it.cover[3] = 44;
    it.rim = k.rim;
    it.bright = k.bright;
    const Paint p = colors_of(c.done(), it, true);
    assert(apart(p.text, gold) < 12 && apart(p.back[0], brick) < 12);
  }
  for (int icon : {6, 18}) {   /* an icon in front: the patch spares it */
    Canvas c(dark);
    c.bar(192 - icon, 378, icon, 22, gold);
    const int end = c.write("Anno", 204, 400, 22, 3, white);
    const Ink k = c.ink(174, 368, end + 9, 412, "Anno", 210, (float)end - 6);
    assert(k.ok && about(k.left, 204, 1) && k.from <= 204 && (k.from >= 192 || icon > 10));
    std::vector<Line> l(1);
    l[0] = {174, 368, end + 9, 412, 1, "Anno", 210, (float)end - 6, k};
    const auto g = group(l, c.done());
    assert(g.size() == 1 && g[0].cover[0] >= 192 && g[0].cover[1] <= 376 && g[0].cover[1] + g[0].cover[3] >= 403);
  }
  {   /* nothing to see: hands off */
    Canvas c(dark);
    assert(!c.ink(190, 362, 400, 414, "Anno").ok);
  }
  {
    Canvas c(dark);
    const int end = c.write("Anno pin anno pin anno pin", 200, 400, 28, 4, white);
    const Picture p = c.done();
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 40; ++i) assert(measure(c.gray.data(), 1920, 1920, 1080, p, 190, 362, end + 9, 414, "Anno pin anno pin anno pin").ok);
    std::printf("PASS letters measured: base line, height, ends, outline, icons (%.2f ms a line)\n",
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 40);
  }
}

static void test_changes() {
  Canvas a(Color{40, 38, 51});
  a.write("Anno pin no", 200, 400, 28, 4, {240, 240, 240});
  a.done();
  Canvas b = a;
  b.bar(371, 380, 6, 6, {240, 240, 240});       // one letter differs a little
  b.done();
  const Look x = look_at(a.gray.data(), 1920, 190, 362, 230, 52), y = look_at(b.gray.data(), 1920, 190, 362, 230, 52);
  assert(alike(x, y) > .94f && !same_parts(x, y) && same_parts(x, x));
  Canvas inv(Color{230, 230, 230});
  inv.write("Anno pin no", 200, 400, 28, 4, {30, 30, 30});
  inv.done();
  assert(same_parts(x, look_at(inv.gray.data(), 1920, 190, 362, 230, 52)));
  std::puts("PASS one changed letter is seen, other colours are not a change");

  Blinks blink;
  for (int i = 0; i < 3; ++i) { assert(blink.wait(50, 60, i * 1000) == 0); blink.left(50, 60, i * 1000); }
  assert(blink.wait(52, 61, 3000) == 6000 && blink.wait(300, 60, 3000) == 0 && blink.wait(50, 60, 20000) == 0);
  assert(weight_of(.08f, -1) == 0 && weight_of(.12f, -1) == 1 && weight_of(.16f, -1) == 1 && weight_of(.2f, -1) == 2);
  assert(weight_of(.11f, 0) == 0 && weight_of(.11f, 1) == 1);
  std::puts("PASS blinking places rest, the weight of the letters does not flicker");
}

static Line line(int x0, int y0, int x1, int y1, const char* t) {
  Line l{x0, y0, x1, y1, 1, t, -1, -1, {}};
  l.ink = {true, x0 + 5.f, x1 - 5.f, y1 - 7.f, 16.f, 0, .12f, 2, true, 0, 1 << 20};
  return l;
}

static void test_groups() {
  Canvas c(Color{40, 38, 51});
  const Picture pic = c.done();
  std::vector<Line> l = {
      line(100, 100, 500, 130, "Resistance lowers the damage you take from"),
      line(100, 134, 480, 164, "elements such as fire and cold. You can"),
      line(100, 168, 300, 198, "raise it with gear."),
      line(100, 260, 260, 290, "New Game"), line(700, 260, 800, 290, "Very Hard"),
      line(100, 300, 230, 330, "Load Game"), line(750, 300, 800, 330, "Off"),
      line(100, 340, 220, 370, "Options"),
      line(1100, 500, 1400, 530, "I do not know that man."),
      line(1100, 532, 1380, 562, "Tell me more about him."),
      line(100, 700, 500, 730, "Take the old ferry to the island and find"),
      line(100, 750, 480, 780, "the keeper before the tide")};
  l[3].ink.cap = 16.6f;
  l[5].ink.base += 1;
  l[1].ink.ok = false;                    // underlined, say
  complete_lines(l);
  assert(l.size() == 12 && l[1].ink.ok && about(l[1].ink.base, 157, 1));
  level_lines(l);
  assert(l[3].ink.cap == l[5].ink.cap && l[5].ink.cap == l[7].ink.cap);
  auto g = group(l, pic);
  assert(g.size() == 9 && g[0].rows == 3 && g[0].text.find("You can raise") != std::string::npos && about(g[0].pitch, 34, .6f));
  assert(g[1].text == "New Game" && g[5].text == "Options" && g[6].text == "I do not know that man." && g[8].rows == 2);
  for (Item& it : g) it.paint = colors_of(pic, it, true);
  arrange(g, pic);
  assert(g[1].align == 0 && g[2].align == 2 && g[4].align == 2 && g[1].anchor == g[3].anchor && g[2].anchor == g[4].anchor);
  assert(g[1].room > g[1].width && g[1].left + g[1].room < g[2].left && g[8].extra == 1 && g[1].extra == 0);

  /* One long line in the middle of the screen (the notice of The Witcher 3)
   * stays in the middle, and nothing runs to the edge of the screen. */
  std::vector<Line> one = {line(315, 500, 1625, 540, "This game saves automatically. Please do not turn off the console.")};
  auto alone = group(one, pic);
  for (Item& it : alone) it.paint = colors_of(pic, it, true);
  arrange(alone, pic);
  assert(alone[0].align == 1 && about(alone[0].anchor, 970, 1) && alone[0].anchor + alone[0].room / 2 < 1920 - 50);
  one = {line(100, 500, 1500, 540, "A long line that begins at the left of the screen and goes on")};
  alone = group(one, pic);
  for (Item& it : alone) it.paint = colors_of(pic, it, true);
  arrange(alone, pic);
  assert(alone[0].align == 0 && alone[0].left + alone[0].room < 1920 - 50);

  /* Rows around one middle, some of nearly the same width: not a list with one
   * left edge. The same widths from one left edge: a list. */
  std::vector<Line> column, list;
  const int wide[] = {82, 80, 50, 134, 74};
  for (int i = 0; i < 5; ++i) {
    const std::string name = std::string("Row ") + "ABCDE"[i];
    column.push_back(line(330 - wide[i] / 2, 400 + 43 * i, 330 + wide[i] / 2, 424 + 43 * i, name.c_str()));
    list.push_back(line(200, 400 + 43 * i, 200 + wide[i], 424 + 43 * i, name.c_str()));
  }
  for (auto* rows : {&column, &list}) {
    auto r = group(*rows, pic);
    assert(r.size() == 5);
    for (Item& it : r) it.paint = colors_of(pic, it, true);
    arrange(r, pic);
    for (Item& it : r) assert(it.align == (rows == &column) && (rows == &list || about(it.anchor, 330, 1.5f)));
  }

  Sizes sizes;
  assert(sizes.level(22, 40) == 22 && sizes.level(22.4f, 41) == 22.4f);
  assert(about(sizes.level(12, 40), 22, .1f) && about(sizes.level(21.8f, 39), 22, .3f) && sizes.level(40, 70) == 40);

  /* The name of the game in huge letters stays. */
  l.push_back(line(100, 860, 700, 960, "TIDE BREAK"));
  l.back().ink.cap = 74;
  g = group(l, pic);
  for (Item& it : g) it.paint = colors_of(pic, it, true);
  arrange(g, pic);
  assert(g.back().sign && !g[0].sign);
  std::puts("PASS paragraphs join, rows and answers stay apart, values keep their right edge");
}

static void test_thread() {
  const Color white{250, 250, 250}, dark{40, 38, 51}, black{16, 16, 18}, pale{245, 245, 248};
  std::vector<Label> menu = {{60, 60, 260, 44, "SETTINGS", white, dark},
                             {60, 200, 300, 40, "Saved outfits", white, dark},
                             {60, 260, 300, 40, "Beach shirt", black, pale},
                             {60, 320, 120, 40, "Geralt", white, dark},
                             {900, 900, 420, 40, "This is a subtitle", white, dark}};
  set([](TmScreenAsk& a) { a.game = "PPSA00001"; a.tr.mode = TM_TR_HYBRID; a.skip = {{320, 860, 1280, 150}}; });
  world = menu;
  tm_screen_start(ask);
  pause(700);
  assert(finds == 0 && text() == "v1\n");
  std::puts("PASS switched off: the screen is not read");

  set([](TmScreenAsk& a) { a.menus = true; });
  const double first = wait_for("menu", [] { return has("CÀI ĐẶT") && has("Trang phục đã lưu") && has("Áo đi biển"); });
  assert(!has("Geralt") && !has("subtitle"));
  assert(has("|FAFAFA|282633|Trang phục") && has("|101012|F5F5F8|Áo đi biển"));
  std::printf("PASS menu in the colours of the game after %.0f ms\n", first);

  const int seen = finds, known = models;
  pause(1500);
  assert(finds == seen);
  std::puts("PASS a still menu is read once");

  /* The cursor moves up one row: new colours, no new reading. */
  change([&] { std::swap(world[1].ink, world[2].ink); std::swap(world[1].back, world[2].back);
               world[1].ink = black; world[1].back = pale; world[2].ink = white; world[2].back = dark; });
  const double tint = wait_for("highlight", [] { return has("|101012|F5F5F8|Trang phục") && has("|FAFAFA|282633|Áo đi biển"); });
  assert(models == known);
  std::printf("PASS the highlight follows in %.0f ms without the model\n", tint);

  /* The list scrolls: the old words must be gone before the new ones come. */
  change([&] { world[1].text = "Winter jackets"; });
  const double gone = wait_for("old row", [] { return !has("Trang phục đã lưu"); });
  assert(gone < 700);
  const double next = wait_for("new row", [] { return has("Dịch: Winter jackets"); });
  assert(has("CÀI ĐẶT") && has("Áo đi biển") && models == known + 1);
  std::printf("PASS a changed row leaves after %.0f ms and is back after %.0f ms\n", gone, next);

  /* One digit: the same width, nearly the same picture. */
  change([&] { world.push_back({60, 420, 300, 40, "Level number 10", white, dark}); });
  wait_for("number", [] { return has("Dịch: Level number 10"); });
  change([&] { world.back().text = "Level number 16"; });
  const double digit = wait_for("other number", [] { return has("Dịch: Level number 16") && !has("number 10"); });
  change([&] { world.pop_back(); });
  wait_for("number gone", [] { return !has("Level number"); });
  std::printf("PASS a changed digit is read again after %.0f ms\n", digit);

  set([](TmScreenAsk& a) { a.busy = true; });
  change([&] { world[1].text = "Summer dresses"; });
  pause(1200);
  assert(!has("Summer"));
  set([](TmScreenAsk& a) { a.busy = false; });
  wait_for("after dialogue", [] { return has("Dịch: Summer dresses"); });
  std::puts("PASS dialogue goes first");

  /* The frame around the chosen row touches the rows next to it (The Witcher 3). */
  const Color night{6, 6, 8};
  change([&] { world.clear(); for (int i = 0; i < 4; ++i) { static const char* const names[] = {"Begin story", "Sound levels", "Add ons", "Release highlights"};
                 const int w = 20 + 12 * (int)strlen(names[i]); world.push_back({330 - w / 2, 400 + 43 * i, w, 36, names[i], white, night}); } });
  auto choose = [&](int i) { change([&] { const int at[4] = {150, 390 + 43 * i, 360, 56}; memcpy(cursor, at, sizeof at); }); };
  auto all = [] { return has("Dịch: Begin story") && has("Dịch: Sound levels") && has("Dịch: Add ons") && has("Dịch: Release highlights"); };
  choose(0);
  wait_for("list with a frame", all, 6000);
  pause(500);
  for (int i = 1; i < 9; ++i) {
    choose(i % 7 < 4 ? i % 7 : 6 - i % 7);
    for (int k = 0; k < 60; ++k) { assert(all()); pause(5); }
  }
  change([] { memset(cursor, 0, sizeof cursor); });
  std::puts("PASS a frame that moves through a list takes no translation away");

  change([] { world.clear(); });
  wait_for("closed menu", [] { return text() == "v1\n"; }, 1000);
  camera_runs = true;
  pause(400);
  const int before = finds, read = reads;
  pause(5000);
  std::printf("PASS menu closed; %d short looks in 5 s of moving camera\n", finds - before);
  assert(finds - before <= 2 && reads == read);

  /* A menu over a moving picture: found, and it does not blink. */
  change([&] { world = {menu[0], menu[1], menu[2], menu[3]}; });
  wait_for("menu over a moving scene", [] { return has("CÀI ĐẶT") && has("Trang phục đã lưu"); }, 7000);
  for (int i = 0; i < 40; ++i) { assert(has("CÀI ĐẶT")); pause(50); }
  std::puts("PASS menu over a moving scene stays");

  set([](TmScreenAsk& a) { a.line = 7; a.box = {60, 200, 300, 40}; a.words = "Saved outfits"; });
  wait_for("subtitle look", [] { return !tm_screen_line_look(7).empty(); });
  assert(tm_screen_line_look(7).find("|FAFAFA|282633") != std::string::npos && tm_screen_line_look(6).empty());
  /* Measured when it was read: the place is there before anybody asks for the line. */
  tm_screen_measure_line(8, {60, 200, 300, 40}, 1, "Saved outfits");
  const auto place = [](unsigned line) { const std::string l = tm_screen_line_look(line); return l.substr(0, l.find("|FAFAFA|")); };
  assert(place(8) == place(7) && place(8).size() > 20);      // the scene itself is moving
  tm_screen_measure_line(9, {900, 900, 300, 40}, 1, "Nothing there");
  assert(tm_screen_line_look(9) == "-" && !tm_screen_line_look(8).empty());
  set([](TmScreenAsk& a) { a.menus = false; a.line = 0; });
  wait_for("off", [] { return text() == "v1\n"; }, 800);
  tm_screen_stop();
  pause(400);
  std::puts("PASS subtitle colours, and switching off clears the screen");
}

/* What a quick look finds in pictures of real games: x, y, w, h. */
static void test_menu_or_scene() {
  auto look = [](std::vector<std::array<int, 4>> v, const std::array<int, 4>& line) {
    for (auto& b : v) { b[2] += b[0]; b[3] += b[1]; }
    int others = 0;
    const bool menu = menu_open(v, line, &others);
    return menu ? others : -others;
  };
  const std::array<int, 4> line{586, 818, 813, 40};
  const std::vector<std::array<int, 4>> main_menu = {{177, 60, 321, 84}, {306, 39, 60, 36}, {213, 132, 111, 45}, {333, 129, 132, 48}, {234, 195, 204, 54},
      {303, 249, 60, 39}, {237, 282, 189, 48}, {303, 405, 57, 45}, {306, 360, 54, 45}, {300, 450, 66, 45}, {1536, 927, 252, 48}, {1440, 996, 354, 57}};
  assert(look(main_menu, line) == 12);
  const std::vector<std::array<int, 4>> list = {{36, 171, 183, 42}, {33, 234, 270, 42}, {30, 288, 315, 51}, {33, 357, 243, 42}, {33, 420, 297, 42},
      {36, 546, 165, 39}, {24, 1011, 156, 48}, {1500, 1008, 396, 57}, {586, 818, 280, 40}, {1370, 818, 30, 40}};
  assert(look(list, line) == 8);
  /* A scene: the button to skip it, or the signs of the game while people talk. */
  assert(look({{723, 843, 480, 45}, {1647, 957, 87, 45}}, {727, 844, 482, 42}) == -1);
  const std::vector<std::array<int, 4>> hud = {{1480, 40, 90, 24}, {1540, 160, 90, 30}, {1660, 300, 150, 34}, {1590, 345, 290, 34}, {1595, 372, 280, 34},
      {1570, 720, 190, 30}, {90, 60, 70, 30}, {40, 930, 120, 30}, {60, 980, 60, 30}, {690, 845, 560, 42}};
  assert(look(hud, {690, 845, 560, 42}) == -9);
  std::puts("PASS a menu is told from a scene with a few signs");
}

static void test_even_sizes() {
  auto row = [](const char* vi, float anchor, int width, int room, float cap = 20) {
    Item i;
    i.vi = vi; i.anchor = anchor; i.width = width; i.room = room; i.cap = cap; i.base = 400; i.pitch = 40; i.align = 0;
    return i;
  };
  const std::vector<Item> v = {row("Ẩn mục tiêu khi khám phá", 593, 292, 330), row("Cỡ chữ", 593, 148, 330), row("Giao diện", 593, 114, 330),
                               row("Bật", 1367, 25, 300), row("1 giờ chiều / quang đãng", 60, 90, 90, 14), row("Giữ", 300, 60, 90, 14)};
  std::vector<const Item*> p;
  for (const Item& i : v) p.push_back(&i);
  const auto s = level_sizes(p);
  const float full = 20 / tm_view::font_cap;
  assert(s[0] < full && s[0] > full * .8f && s[1] == s[0] && s[2] == s[0]);      // one list, one size
  assert(s[3] == full);                                                         // the values stand elsewhere
  assert(s[4] == 0 && s[5] > 0);                                                 // too small to read: left alone
  Rims r;
  float last = 0;
  for (float x : {0.f, 2.5f, 0.f, 2.4f, 0.f, 0.f, 0.f}) last = r.level(x);
  assert(last > 2);
  r.clear();
  for (int i = 0; i < 6; ++i) last = r.level(0);
  assert(last == 0);
  assert(sentence_case("HDR SETTINGS") == "HDR settings" && sentence_case("RESCALE HUD") == "Rescale HUD" && sentence_case("CHUD") == "Chud");
  assert(!fits_label("CD PROJEKT RED Account", "Tài khoản _BAR_ CD"));
  std::puts("PASS the rows of a list share one size, unreadable ones stay as they are");
}

int main() {
  test_text();
  test_menu_or_scene();
  test_even_sizes();
  test_measure();
  test_changes();
  test_groups();
  test_thread();
}
