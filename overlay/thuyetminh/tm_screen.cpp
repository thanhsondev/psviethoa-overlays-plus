/* Translates game menus in place.  SPDX-License-Identifier: GPL-3.0-or-later */
#include "tm_screen.h"
#include "tm_screen.hpp"

#include "tm_capture.h"
#include "tm_ocr.h"
#include "tm_thread.h"

#include <pthread.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <deque>
#include <mutex>
#include <unordered_map>

extern "C" void tm_log(const char* fmt, ...);

namespace {

using namespace tm_screen;

constexpr int kFind = 1280, kGlance = 640;   // picture width while searching for text
constexpr size_t kItems = 64, kReads = 320, kWords = 3000;

double now_ms() {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

std::mutex g_out;               // guards what other threads may read
std::string g_text = "v1\n";
unsigned g_seq = 1;
int g_shown = 0, g_find_ms = 0, g_read_ms = 0;
std::vector<std::pair<unsigned, std::string>> g_lines;      // the last subtitles and their places
std::atomic<bool> g_stop{false};
TmScreenAsk (*g_ask)() = nullptr;

std::string hex(Color c) {
  char b[8];
  snprintf(b, sizeof b, "%02X%02X%02X", c.r, c.g, c.b);
  return b;
}

std::string hex(const std::vector<Color>& v) {
  std::string o;
  for (const Color& c : v) o += (o.empty() ? "" : ",") + hex(c);
  return o;
}

bool overlap(const Item& a, const Item& b) {
  return std::min(a.x + a.w, b.x + b.w) > std::max(a.x, b.x) && std::min(a.y + a.h, b.y + b.h) > std::max(a.y, b.y);
}

/* Follow the scene, not its noise: some strips changed a lot, or most of them. */
bool repainted(const Paint& a, const Paint& b) {
  if (a.back.size() != b.back.size() || a.rows != b.rows || a.y != b.y || a.h != b.h || a.x != b.x || a.w != b.w) return true;
  if (apart(a.text, b.text) > 12) return true;
  size_t much = 0, some = 0;
  for (size_t i = 0; i < a.back.size(); ++i) {
    much += apart(a.back[i], b.back[i]) > 20;
    some += apart(a.back[i], b.back[i]) > 9;
  }
  return much * 5 > a.back.size() || some * 2 > a.back.size();
}

int tenths(float v) { return (int)std::lround(v * 10); }

/* The fields of GET /api/tm/screen.txt up to the text. */
std::string place_of(const Item& it, int weight, float size = 0) {
  char b[240];
  const float own = it.cap / tm_view::font_cap;
  /* Smaller letters stand in the middle of the height of the original ones. */
  const float base = size && it.rows == 1 ? it.base - tm_view::font_cap * (own - size) / 2 : it.base;

  snprintf(b, sizeof b, "%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|", it.paint.x, it.paint.y, it.paint.w, it.paint.h,
           tenths(it.anchor), tenths(base), tenths(it.pitch), it.rows, it.extra, it.width, it.room, it.align,
           tenths(size ? size : own), weight, tenths(it.rim));
  std::vector<Color> upper(it.paint.back.begin(), it.paint.back.begin() + it.paint.back.size() / it.paint.rows);
  std::string o = b + hex(it.paint.text) + "|" + hex(upper);
  if (it.paint.rows > 1) o += ";" + hex(std::vector<Color>(it.paint.back.begin() + upper.size(), it.paint.back.end()));
  return o + "|";
}

/* One game has one typeface: all texts seen lately decide how bold it is. */
class Weight {
 public:
  void add(float stem) {
    if (stem < .05f || stem > .4f) return;
    seen_.push_back(stem);
    if (seen_.size() > 40) seen_.pop_front();
    now_ = weight_of(middle(std::vector<float>(seen_.begin(), seen_.end())), now_);
  }
  int get() const { return now_ < 0 ? 1 : now_; }
  void clear() { *this = Weight(); }

 private:
  std::deque<float> seen_;
  int now_ = -1;
};

/* The subtitle. It is measured as soon as it is read, while the translation is
 * still being made, so that both appear in one go. The scene behind it is
 * followed afterwards. */
class LineLook {
 public:
  void measure(unsigned id, const std::array<int, 4>& box, int rows, const std::string& words) {
    const double t0 = now_ms();
    std::lock_guard<std::mutex> g(mu_);
    tm_cap_lock();
    const double t1 = now_ms();
    const bool ok = colors(box) && tm_cap_grab_rows(box[1] - kAround, box[1] + box[3] + kAround) == 0;
    Item it;
    if (ok) it = letters(box, std::max(1, rows), words);
    tm_cap_unlock();
    if (!ok) return;
    if (it.cap) {
      it.paint = colors_of(picture(), it, true);
      weight_.add(it.stem);
    }
    lines_.push_front({id, now_ms(), std::move(it)});
    if (lines_.size() > 4) lines_.pop_back();
    tell();
    tm_log("đo phụ đề: %.0f ms, chờ %.0f ms", now_ms() - t1, t1 - t0);
  }

  void follow(const TmScreenAsk& ask) {
    std::unique_lock<std::mutex> g(mu_);
    const auto l = std::find_if(lines_.begin(), lines_.end(), [&](const Entry& e) { return e.id == ask.line; });
    if (l == lines_.end()) {
      g.unlock();
      measure(ask.line, ask.box, ask.rows, ask.words);
      return;
    }
    if (!l->item.cap || now_ms() - l->at < 300) return;
    l->at = now_ms();
    tm_cap_lock();
    const bool ok = colors(ask.box);
    tm_cap_unlock();
    if (!ok) return;
    Paint p = colors_of(picture(), l->item, true);
    /* The letters keep their colour, only the scene changes. The first look may
     * have met them while they faded in: once, stronger letters count. */
    const Color old = l->item.paint.text;
    if (l->sure || p.back.empty() || apart(p.text, p.back[0]) <= apart(old, p.back[0])) p.text = old;
    l->sure = true;
    if (!repainted(l->item.paint, p)) return;
    l->item.paint = std::move(p);
    tell();
  }

  void clear() {
    std::lock_guard<std::mutex> g(mu_);
    lines_.clear();
    weight_.clear();
    sizes_.clear();
    rims_.clear();
    tell();
  }

 private:
  struct Entry { unsigned id; double at; Item item; bool sure = false; };

  /* Measuring looks this far above and below the line. */
  static constexpr int kAround = 80;

  void tell() {
    std::vector<std::pair<unsigned, std::string>> o;
    for (const Entry& e : lines_) o.push_back({e.id, e.item.cap ? place_of(e.item, weight_.get()) : "-"});
    std::lock_guard<std::mutex> g(g_out);
    g_lines = std::move(o);
  }

  bool colors(const std::array<int, 4>& box) {      // caller holds the capture lock
    rgb_.resize((size_t)(TM_W / 2) * (TM_H / 2) * 3);
    return tm_cap_grab_rgb_band(std::max(0, box[1] - kAround), std::min(TM_H, box[1] + box[3] + kAround), 2, rgb_.data()) == 0;
  }
  Picture picture() const { return {rgb_.data(), TM_W / 2, TM_H / 2, 2}; }

  Item letters(const std::array<int, 4>& b, int rows, const std::string& words) {      // caller holds the capture lock
    Item it;
    std::vector<float> caps, stems, rims;
    float first = 0, last = 0;
    int from = -1, to = -1, reach = 0;
    it.left = TM_W;
    for (int i = 0; i < rows; ++i) {
      const Ink k = tm_screen::measure(tm_cap_luma(), TM_PITCH, TM_W, TM_H, picture(), b[0], b[1] + b[3] * i / rows, b[0] + b[2],
                            b[1] + b[3] * (i + 1) / rows, words, rows == 1);
      if (!k.ok) continue;
      if (from < 0) { from = i; first = k.base; it.bright = k.bright; }
      to = i;
      last = k.base;
      it.left = std::min(it.left, k.left);
      it.right = std::max(it.right, k.right);
      reach = std::max(reach, k.reach);
      caps.push_back(k.cap);
      stems.push_back(k.stem);
      rims.push_back(k.rim);
    }
    if (caps.empty()) return {};
    it.rows = rows;
    it.cap = sizes_.level(middle(caps), (float)b[3] / rows);
    it.stem = middle(stems);
    it.rim = rims_.level(middle(rims));
    it.pitch = to > from ? (last - first) / (to - from) : rows > 1 ? (float)b[3] / rows : it.cap * 1.7f;
    it.base = first - from * it.pitch;
    it.width = (int)std::lround(it.right - it.left);
    const float mid = (it.left + it.right) / 2, pad = reach + 4.f;
    it.align = std::fabs(mid - TM_W / 2) < 100 ? 1 : 0;
    it.anchor = it.align ? mid : it.left;
    const float side = it.align ? 2 * std::min(mid - 60, TM_W - 60 - mid) : TM_W - 60 - it.left;
    it.room = std::max(it.width, (int)std::min(side, 1500.f));
    it.extra = 1;
    it.cover[0] = std::max(0, (int)std::floor(it.left - pad));
    it.cover[1] = std::max(0, (int)std::floor(it.base - it.cap * 1.06f - pad));
    it.cover[2] = (int)std::ceil(it.right + pad) - it.cover[0];
    it.cover[3] = (int)std::ceil(it.base + (rows - 1) * it.pitch + it.cap * .33f + pad) - it.cover[1];
    return it;
  }

  std::mutex mu_;
  std::vector<uint8_t> rgb_;
  std::deque<Entry> lines_;      // cap 0 = could not be measured
  Weight weight_;
  Sizes sizes_;
  Rims rims_;
};
LineLook g_line_looks;

class Screen {
 public:
  void run() {
    while (!g_stop) {
      ask_ = g_ask();
      const double t0 = now_ms();
      if (ask_.game != game_ || ask_.tr.mode != tr_.mode || ask_.tr.style != tr_.style ||
          ask_.tr.extra_prompt != tr_.extra_prompt || ask_.tr.catalog_id != tr_.catalog_id) {
        game_ = ask_.game;
        tr_ = ask_.tr;
        words_.clear();
        blinks_.clear();
        weight_.clear();
        g_line_looks.clear();
        clear();
      }
      if (!ask_.menus && (!items_.empty() || !reads_.empty())) clear();
      /* The frame of the subtitles now belongs to a menu, or no longer does. */
      if (ask_.menus && ask_.lent != lent_) watch_.read_again();
      lent_ = ask_.lent;
      if (!ask_.menus && !ask_.line) {
        rest(250);
        continue;
      }
      const bool worth = look_around() && ask_.menus && !ask_.busy;
      if (ask_.line) g_line_looks.follow(ask_);
      if (worth) read_screen();
      const double period = ask_.line ? 150 : watch_.still() ? 200 : 330;
      rest(std::max(20.0, period - (now_ms() - t0)));
    }
    clear();
  }

 private:
  static void rest(double ms) { usleep((useconds_t)(ms * 1000)); }

  void clear() {
    items_.clear();
    reads_.clear();
    watch_.reset();
    gray_ = {};
    publish();
  }

  void see(Item& it, const uint8_t* gray, int pitch) {
    const auto b = it.band();
    it.ink = ink_level(gray, pitch, b[0], b[1], b[2], b[3], luma(it.paint.text) > luma(it.paint.back[0]));
    it.look = look_at(gray, pitch, b[0], b[1], b[2], b[3]);
    it.mask = look_at(gray, pitch, b[0], b[1], b[2], b[3], it.ink);
  }

  /* A row that looks different, for example since it is highlighted now. */
  struct Doubt {
    unsigned id;
    int rows, w, h;
    std::vector<uint8_t> gray;
    Look look, mask;
  };

  /* The reader has the last word: a translation that leaves and comes back a
   * second later is worse than the few milliseconds this takes. */
  static bool still_says(const Doubt& d, const std::string& text) {
    std::string now;
    for (int i = 0; i < d.rows; ++i)
      for (const Line& l : tm_ocr_read_box(d.gray.data(), d.w, 0, d.h * i / d.rows, d.w, d.h * (i + 1) / d.rows)) now += l.text;
    auto plain = [](const std::string& s) {
      std::string o;
      for (char c : s) if (c != ' ' && c != '.' && c != ',' && c != '\'') o += c;
      return o;
    };
    return plain(now) == plain(text);
  }

  bool colors() {      // caller holds the capture lock
    rgb_.resize((size_t)(TM_W / 2) * (TM_H / 2) * 3);
    return tm_cap_grab_rgb(0, 0, TM_W, TM_H, 2, rgb_.data()) == 0;
  }
  Picture picture() const { return {rgb_.data(), TM_W / 2, TM_H / 2, 2}; }

  /* Compare the screen with what is shown. A text that is gone takes its
   * translation with it; one that was only highlighted gets its new colours. */
  bool look_around() {
    const double now = now_ms();
    if (!ask_.menus) return false;
    bool changed = held_ && now > held_, repaint = false, worth = false;
    tm_cap_lock();
    if (tm_cap_grab() != 0) {
      tm_cap_unlock();
      failed_ = true;
      return false;
    }
    failed_ = false;
    const uint8_t* gray = tm_cap_luma();
    worth = watch_.feed(gray, TM_W, TM_H, TM_PITCH, now);
    std::vector<Doubt> doubts;
    for (Item& it : items_) {
      const auto b = it.band();
      const Look k = look_at(gray, TM_PITCH, b[0], b[1], b[2], b[3]);
      const Look mask = look_at(gray, TM_PITCH, b[0], b[1], b[2], b[3], it.ink);
      const float like = std::max(alike(k, it.look), alike(mask, it.mask));
      const bool edited = watch_.still() && !same_parts(k, it.look) && !same_parts(mask, it.mask);
      it.misses = like < .45f ? 2 : like < .62f || edited ? it.misses + 1 : 0;
      if (it.misses >= 2 && now - it.checked < 600) it.misses = 1;
      if (it.misses >= 2) {
        Doubt d{it.id, it.rows, it.w, it.h, {}, k, mask};
        d.gray.resize((size_t)it.w * it.h);
        for (int y = 0; y < it.h; ++y) memcpy(&d.gray[(size_t)y * it.w], gray + (size_t)(it.y + y) * TM_PITCH + it.x, it.w);
        doubts.push_back(std::move(d));
      }
      if (it.wait && now >= it.wait) { it.wait = 0; changed = true; }
      repaint |= !it.misses && (std::fabs(k.mean - it.look.mean) > 7 || std::fabs(k.dev - it.look.dev) > 7);
    }
    if (repaint && now - painted_at_ > 240 && colors()) {
      painted_at_ = now;
      for (Item& it : items_) {
        if (it.misses) continue;
        Paint p = colors_of(picture(), it, false);
        if (!repainted(it.paint, p)) continue;
        it.paint = std::move(p);
        see(it, gray, TM_PITCH);
        changed |= !it.vi.empty();
      }
    }
    tm_cap_unlock();
    /* Many at once: the menu was closed or scrolled. */
    const size_t ask_reader = doubts.size() <= 4 ? doubts.size() : 0;
    for (size_t i = 0; i < doubts.size(); ++i) {
      const auto it = std::find_if(items_.begin(), items_.end(), [&](const Item& o) { return o.id == doubts[i].id; });
      if (it == items_.end()) continue;
      if (i < ask_reader && still_says(doubts[i], it->text)) {
        it->misses = 0;
        it->checked = now_ms();
        it->look.px = doubts[i].look.px;      // brightness stays: the colours are looked at next
        it->mask = doubts[i].mask;
        continue;
      }
      changed |= !it->vi.empty();
      blinks_.left(it->x, it->y, now);
      items_.erase(it);
      watch_.read_again();
    }
    if (changed) publish();
    return worth;
  }

  /* Between two pieces of work: false when the screen moved on. */
  bool go_on() {
    const double now = now_ms();
    if (g_stop) return false;
    if (now - checked_at_ < 220) return true;
    ask_ = g_ask();
    if (!ask_.menus || ask_.game != game_) return false;
    for (int i = 0; ask_.busy && i < 40; ++i) {
      rest(50);
      ask_ = g_ask();
    }
    const bool was = watch_.still();
    look_around();
    if (ask_.line) g_line_looks.follow(ask_);
    checked_at_ = now_ms();
    return !failed_ && (watch_.still() || !was);
  }

  std::vector<Line> read_box(const int (&b)[4]) {
    const Look k = look_at(gray_.data(), TM_PITCH, b[0], b[1], b[2] - b[0], b[3] - b[1]);
    for (Read& r : reads_)
      if (std::abs(r.x0 - b[0]) < 7 && std::abs(r.y0 - b[1]) < 7 && std::abs(r.x1 - b[2]) < 9 &&
          std::abs(r.y1 - b[3]) < 9 && alike(r.look, k) > .94f && same_parts(r.look, k)) return r.lines;
    Read r{b[0], b[1], b[2], b[3], k, tm_ocr_read_box(gray_.data(), TM_PITCH, b[0], b[1], b[2], b[3])};
    reads_.push_front(r);
    if (reads_.size() > kReads) reads_.pop_back();
    return r.lines;
  }

  void read_screen() {
    const double t0 = now_ms();
    const bool moving = !watch_.still();
    tm_cap_lock();
    bool ok = tm_cap_grab() == 0;
    if (ok) {
      gray_.assign(tm_cap_luma(), tm_cap_luma() + (size_t)TM_PITCH * TM_H);
      ok = colors();
    }
    tm_cap_unlock();
    watch_.was_read(t0);
    if (!ok) return;

    static int box[160][4];
    /* While the camera moves, a small picture tells whether there is a menu. */
    if (moving && tm_ocr_find(gray_.data(), TM_W, TM_H, TM_PITCH, kGlance, box, 160) < 3) return;
    const int n = tm_ocr_find(gray_.data(), TM_W, TM_H, TM_PITCH, kFind, box, 160);
    const double found = now_ms();
    if (n < 0) return;
    checked_at_ = found - 1000;
    std::vector<Line> lines;
    for (int i = 0; i < n; ++i) {
      const int cx = (box[i][0] + box[i][2]) / 2, cy = (box[i][1] + box[i][3]) / 2, h = box[i][3] - box[i][1];
      if (h < 14 || h > 180 || (box[i][2] - box[i][0]) * 10 < h * 9) continue;
      bool skip = false;
      for (const auto& r : ask_.skip) skip |= cx >= r[0] && cx < r[0] + r[2] && cy >= r[1] && cy < r[1] + r[3];
      if (skip) continue;
      if (!go_on()) { watch_.read_again(); return; }
      for (Line& l : read_box(box[i]))
        if (is_label(l, std::max(ask_.min_conf, .72f))) lines.push_back(std::move(l));
    }
    /* A text that cannot be measured stays as it is: better than a patch in
     * the wrong place. */
    for (Line& l : lines)
      l.ink = measure(gray_.data(), TM_PITCH, TM_W, TM_H, picture(), l.x0, l.y0, l.x1, l.y1, l.text, true, l.first,
                      l.last);
    complete_lines(lines);
    level_lines(lines);
    std::vector<Item> next = group(std::move(lines), picture());
    if (next.size() > kItems) next.resize(kItems);
    for (Item& it : next) {
      it.paint = colors_of(picture(), it, true);
      see(it, gray_.data(), TM_PITCH);
    }
    arrange(next, picture());
    for (Item& it : next) {
      it.id = ++ids_;
      const auto known = words_.find(it.text);
      if (known != words_.end()) { it.vi = known->second; it.asked = true; }
      const Item* same = nullptr;
      for (const Item& old : items_)
        if (old.text == it.text && !old.misses && std::abs(old.x - it.x) < 7 && std::abs(old.y - it.y) < 7 &&
            std::fabs(old.cap / it.cap - 1) < .05f && old.rows == it.rows) same = &old;
      if (same) {      // measured before: the letters must not swell and shrink
        Item keep = *same;
        if (it.align != keep.align && it.votes > keep.votes) {      // more rows are known now
          keep.align = it.align;
          keep.anchor = it.anchor;
          keep.room = it.room;
          keep.votes = it.votes;
        }
        see(keep, gray_.data(), TM_PITCH);
        it = std::move(keep);
      } else {
        weight_.add(it.stem);
        it.born = t0;
        it.wait = blinks_.wait(it.x, it.y, t0);
      }
    }
    /* What is still there but was not found this time stays. */
    for (Item& old : items_) {
      bool replaced = next.size() >= kItems || old.misses;
      for (const Item& it : next) replaced |= overlap(old, it);
      if (!replaced) next.push_back(std::move(old));
    }
    items_ = std::move(next);
    look_around();       // reading took a while: is all of it still there?
    publish();
    {
      std::lock_guard<std::mutex> g(g_out);
      g_find_ms = (int)(found - t0);
      g_read_ms = (int)(now_ms() - found);
    }
    translate_items();
  }

  void translate_items() {
    double shown = now_ms();
    int added = 0;
    for (;;) {
      const bool moved_on = !go_on();
      Item* next = nullptr;
      for (Item& it : items_) if (!it.asked) { next = &it; break; }
      if (!next) break;
      if (moved_on) { watch_.read_again(); break; }
      const std::string text = next->text;
      const std::string vi = translate(text, next->sign);
      if (words_.size() > kWords) words_.clear();
      words_[text] = vi;
      for (Item& it : items_)
        if (it.text == text) { it.vi = vi; it.asked = true; added += !vi.empty(); }
      if (added && now_ms() - shown > 200) { publish(); added = 0; shown = now_ms(); }
    }
    if (added || held_) publish();
  }

  /* Empty when the original says it as well. */
  std::string translate(const std::string& text, bool sign) {
    std::string out;
    bool any = false;
    for (const std::string& part : sentences(text)) {
      const bool capitals = all_capitals(part);
      const std::string src = capitals ? sentence_case(part) : part;
      TmTrConfig cfg = tr_;
      cfg.menu = true;
      /* One word alone is a name as often as not, and without a sentence the
       * model guesses. Such words come from the word list, and so do the huge
       * letters of a title: the name of the game stays. */
      if (sign || shape_of(part).words < 2) cfg.mode = std::min(cfg.mode, (int)TM_TR_OFFLINE_ONLY);
      TmTrResult r;
      tm_tr_translate(src, cfg, false, &r);
      std::string vi = r.ok && r.translated && !r.same ? r.text : "";
      if (!vi.empty() && !fits_label(part, vi)) vi.clear();
      any |= !vi.empty();
      if (!out.empty()) out += ' ';
      out += vi.empty() ? part : capitals ? upper(vi) : vi;
    }
    return any && out != text ? out : "";
  }

  void publish() {
    std::string o;
    int shown = 0;
    const double now = now_ms();
    std::vector<const Item*> ready;
    held_ = 0;
    for (const Item& it : items_) {
      if (it.vi.empty() || it.wait) continue;
      /* A list appears as a whole and in one size, unless it takes too long. */
      bool more = false;
      for (const Item& b : items_) more |= !b.asked && b.align == it.align && std::fabs(b.anchor - it.anchor) < 4;
      if (!more || now - it.born > 1500) ready.push_back(&it);
      else held_ = std::max(held_, it.born + 1500);
    }
    const std::vector<float> sizes = level_sizes(ready);
    for (size_t i = 0; i < ready.size(); ++i) {
      const Item& it = *ready[i];
      if (!sizes[i] || o.size() + it.vi.size() > 13000) continue;
      std::string vi = it.vi;
      for (char& c : vi) if (c == '|' || c == '\n' || c == '\r') c = ' ';
      o += "item=" + place_of(it, weight_.get(), sizes[i]) + vi + "\n";
      ++shown;
    }
    std::lock_guard<std::mutex> g(g_out);
    o = "v1\n" + o;
    if (o == g_text) return;
    g_text = std::move(o);
    g_shown = shown;
    ++g_seq;
  }

  struct Read { int x0, y0, x1, y1; Look look; std::vector<Line> lines; };

  TmScreenAsk ask_;
  TmTrConfig tr_;
  std::string game_;
  std::vector<Item> items_;
  std::deque<Read> reads_;                                // boxes seen lately
  std::unordered_map<std::string, std::string> words_;    // settled in this game
  std::vector<uint8_t> gray_, rgb_;
  Watch watch_;
  double painted_at_ = 0, checked_at_ = 0;
  unsigned ids_ = 0;
  int lent_ = 0;
  double held_ = 0;      // a list waits for its last rows until then
  Weight weight_;
  Blinks blinks_;
  bool failed_ = false;
};

void* screen_thread(void*) {
  tm_thread_background();
  Screen* screen = new Screen;
  screen->run();
  delete screen;
  return nullptr;
}

}  // namespace

void tm_screen_start(TmScreenAsk (*ask)()) {
  g_ask = ask;
  g_stop = false;
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
  pthread_attr_setstacksize(&at, 1024 * 1024);
  pthread_t t;
  if (pthread_create(&t, &at, screen_thread, nullptr) != 0) tm_log("không mở được luồng dịch menu");
  pthread_attr_destroy(&at);
}

void tm_screen_stop() { g_stop = true; }

std::string tm_screen_txt(unsigned* seq) {
  std::lock_guard<std::mutex> g(g_out);
  if (seq) *seq = g_seq;
  return g_text;
}

void tm_screen_measure_line(unsigned line, const std::array<int, 4>& box, int rows, const std::string& words) {
  g_line_looks.measure(line, box, rows, words);
}

bool tm_screen_menu_open(const std::array<int, 4>& line, int* others) {
  constexpr int s = 3, w = TM_W / s, h = TM_H / s;
  static std::vector<uint8_t> rgb((size_t)w * h * 3), gray((size_t)w * h);
  *others = -1;
  tm_cap_lock();
  const bool ok = tm_cap_grab_rgb(0, 0, TM_W, TM_H, s, rgb.data()) == 0;
  tm_cap_unlock();
  if (!ok) return false;
  for (size_t i = 0; i < gray.size(); ++i) gray[i] = (uint8_t)luma({rgb[i * 3], rgb[i * 3 + 1], rgb[i * 3 + 2]});
  static int box[160][4];
  const int n = tm_ocr_find(gray.data(), w, h, w, w, box, 160);
  std::vector<std::array<int, 4>> all;
  for (int i = 0; i < n; ++i) all.push_back({box[i][0] * s, box[i][1] * s, box[i][2] * s, box[i][3] * s});
  return menu_open(all, line, others);
}

std::string tm_screen_line_look(unsigned line) {
  std::lock_guard<std::mutex> g(g_out);
  for (const auto& l : g_lines) if (l.first == line) return l.second;
  return "";
}

std::string tm_screen_json() {
  std::lock_guard<std::mutex> g(g_out);
  return "{\"items\":" + std::to_string(g_shown) + ",\"find_ms\":" + std::to_string(g_find_ms) +
         ",\"read_ms\":" + std::to_string(g_read_ms) + "}";
}
