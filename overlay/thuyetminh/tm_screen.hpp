/* Translate the text of a game menu in place: which boxes belong together, what
 * colours they have, and whether they still show the same words.
 * Works on plain pictures, so it can be tested without a console.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "tm_sentences.hpp"
#include "../payload/psvh_tm_view.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace tm_screen {

struct Color { uint8_t r = 0, g = 0, b = 0; };
inline int luma(Color c) { return (c.r * 77 + c.g * 150 + c.b * 29) >> 8; }
inline int apart(Color a, Color b) {
  return std::max({std::abs(a.r - b.r), std::abs(a.g - b.g), std::abs(a.b - b.b)});
}

/* The letters themselves, measured in the picture. */
struct Ink {
  bool ok = false;
  float left = 0, right = 0;     // where they begin and end
  float base = 0, cap = 0;       // the line they stand on, height of a capital
  float rim = 0;                 // width of their outline, 0 = none
  float stem = 0;                // width of a stroke, in capital heights
  int reach = 0;                 // how far outline or shadow go
  bool bright = true;            // than the scene
  int from = 0, to = 1 << 20;    // icons beside the text begin here
};

struct Line {   // screen pixels
  int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  float conf = 0;
  std::string text;
  float first = -1, last = -1;   // middle of the first and the last letter, if known
  Ink ink;
};

/* A colour picture `scale` times smaller than the screen. */
struct Picture {
  const uint8_t* rgb;
  int w, h, scale;
  Color at(int x, int y) const {
    const uint8_t* p = rgb + ((size_t)y * w + x) * 3;
    return {p[0], p[1], p[2]};
  }
};

/* ------------------------------------------------------------ small text helpers */

inline unsigned next_cp(const std::string& s, size_t& i) {
  const unsigned char c = (unsigned char)s[i++];
  if (c < 0x80) return c;
  int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
  unsigned cp = c & (0x3F >> more);
  while (more-- && i < s.size()) cp = cp << 6 | ((unsigned char)s[i++] & 0x3F);
  return cp;
}

inline void put_cp(std::string& o, unsigned cp) {
  if (cp < 0x80) o += (char)cp;
  else if (cp < 0x800) { o += (char)(0xC0 | cp >> 6); o += (char)(0x80 | (cp & 0x3F)); }
  else { o += (char)(0xE0 | cp >> 12); o += (char)(0x80 | (cp >> 6 & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
}

inline unsigned upper_cp(unsigned c) {
  if ((c >= 'a' && c <= 'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7)) return c - 32;
  if (c == 0x1B0) return 0x1AF;
  const bool odd_is_small = c == 0x103 || c == 0x111 || c == 0x129 || c == 0x169 || c == 0x1A1 ||
                            (c >= 0x1EA1 && c <= 0x1EF9);
  return odd_is_small && (c & 1) ? c - 1 : c;
}

inline std::string upper(const std::string& s) {
  std::string o;
  for (size_t i = 0; i < s.size();) put_cp(o, upper_cp(next_cp(s, i)));
  return o;
}

struct Shape { int letters = 0, capitals = 0, digits = 0, words = 0, longest = 0; };
inline Shape shape_of(const std::string& s) {
  Shape n;
  int run = 0;
  for (size_t i = 0; i < s.size();) {
    const unsigned c = next_cp(s, i);
    const bool small = c >= 'a' && c <= 'z', big = c >= 'A' && c <= 'Z';
    if (small || big || c >= 0xC0) {
      ++n.letters;
      n.capitals += big || (c >= 0xC0 && upper_cp(c) == c);
      if (!run) ++n.words;
      n.longest = std::max(n.longest, ++run);
    } else {
      n.digits += c >= '0' && c <= '9';
      if (c != '\'') run = 0;
    }
  }
  return n;
}

inline bool all_capitals(const std::string& s) {
  const Shape n = shape_of(s);
  return n.letters >= 2 && n.capitals * 10 >= n.letters * 9;
}

/* "SAVED OUTFITS" -> "Saved outfits": the translator knows words, not signs. */
inline std::string sentence_case(const std::string& s) {
  static const char* keep[] = {"AI", "DLC", "FOV", "FPS", "HDR", "HP", "HUD", "MP", "NPC", "PC", "PS4", "PS5", "RGB", "TV", "UI", "VR", "VRR", "XP"};
  std::string o = s;
  bool first = true;
  for (char& c : o) {
    if (c < 'A' || (c > 'Z' && c < 'a') || c > 'z') continue;
    if (!first && c <= 'Z') c += 32;
    first = false;
  }
  auto part = [](char c) { return isalnum((unsigned char)c) != 0; };
  for (size_t i = 0; i < s.size();) {
    size_t end = i;
    while (end < s.size() && part(s[end])) ++end;
    for (const char* k : keep) if (s.compare(i, end - i, k) == 0) o.replace(i, end - i, k);
    i = end + 1;
  }
  return o;
}

/* Worth translating: real words, read with confidence, not a number or a key. */
inline bool is_label(const Line& l, float min_conf) {
  const Shape n = shape_of(l.text);
  const int h = l.y1 - l.y0;
  return l.conf >= min_conf && h >= 15 && h <= 170 && n.longest >= 3 && n.letters >= n.digits;
}

/* The model sometimes answers a short label with a stray word or a speech. */
inline bool fits_label(const std::string& src, const std::string& vi) {
  if (vi.find("_BAR_") != std::string::npos) return false;      // its word for a sign it does not know
  const Shape a = shape_of(src), b = shape_of(vi);
  return b.letters * 3 >= a.letters && b.letters <= a.letters * 3 + 12 && b.words <= a.words * 4 + 2;
}

using tm_sentences::sentences;

/* Boxes of all texts on the screen, x0 y0 x1 y1, and the subtitle x y w h. A
 * scene has few other texts; a menu has many, and rows under each other. */
inline bool menu_open(const std::vector<std::array<int, 4>>& all, const std::array<int, 4>& line, int* others = nullptr) {
  std::vector<std::array<int, 4>> v;
  for (const auto& b : all) {
    const int mx = (b[0] + b[2]) / 2, my = (b[1] + b[3]) / 2;
    if (mx >= line[0] - 12 && mx < line[0] + line[2] + 12 && my >= line[1] - 12 && my < line[1] + line[3] + 12) continue;
    if ((b[2] - b[0]) * 10 >= (b[3] - b[1]) * 9) v.push_back(b);
  }
  if (others) *others = (int)v.size();
  if (v.size() >= 16) return true;
  if (v.size() < 8) return false;
  for (const auto& a : v) {
    int left = 0, mid = 0;
    for (const auto& b : v) {
      const int tall = std::max(a[3] - a[1], b[3] - b[1]), low = std::min(a[3] - a[1], b[3] - b[1]);
      if (tall * 10 > low * 17) continue;
      left += std::abs(a[0] - b[0]) < 10;
      mid += std::abs(a[0] + a[2] - b[0] - b[2]) < 16;
    }
    if (left >= 4 || mid >= 4) return true;
  }
  return false;
}

/* ------------------------------------------------------------ one box, several texts */

struct Glyph { std::string c; float x, conf; };   // x: middle of the letter, screen pixels

/* The detector joins neighbours such as "ADD TO TRUNK (icon) EXIT". Cut where
 * the letters stand far apart, and pull the ends in so that icons stay visible. */
inline std::vector<Line> cut_line(const std::vector<Glyph>& g, int x0, int y0, int x1, int y1) {
  std::vector<Line> out;
  const float h = (float)(y1 - y0);
  std::vector<float> steps;
  for (size_t i = 1; i < g.size(); ++i)
    if (g[i].c != " " && g[i - 1].c != " ") steps.push_back(g[i].x - g[i - 1].x);
  float usual = h * .3f;
  if (!steps.empty()) {
    std::nth_element(steps.begin(), steps.begin() + steps.size() / 2, steps.end());
    usual = steps[steps.size() / 2];
  }
  const float far = std::max(h * .82f, usual * 3.2f);   // wide lettering is not a gap
  size_t from = 0;
  /* An icon beside a label reads as one odd letter: "O Accessories". */
  auto icon = [&](size_t i) {
    const std::string& c = g[i].c;
    return !(c == "A" || c == "I" || (c[0] >= '0' && c[0] <= '9'));
  };
  auto close = [&](size_t to) {
    while (from < to && g[from].c == " ") ++from;
    size_t end = to;
    while (end > from && g[end - 1].c == " ") --end;
    if (from + 3 < end && g[from + 1].c == " " && icon(from)) from += 2;
    if (from + 3 < end && g[end - 2].c == " " && icon(end - 1)) end -= 2;
    if (end > from) {
      Line l;
      l.x0 = std::max(x0, (int)(g[from].x - usual * .66f - h * .08f));
      l.x1 = std::min(x1, (int)(g[end - 1].x + usual * .66f + h * .08f));
      if (l.x0 - x0 < h * .22f) l.x0 = x0;
      if (x1 - l.x1 < h * .22f) l.x1 = x1;
      l.y0 = y0;
      l.y1 = y1;
      float sum = 0;
      for (size_t i = from; i < end; ++i) { l.text += g[i].c; sum += g[i].conf; }
      l.first = g[from].x;
      l.last = g[end - 1].x;
      l.conf = sum / (end - from);
      out.push_back(std::move(l));
    }
    from = to;
  };
  size_t seen = 0;
  for (size_t i = 1; i < g.size(); ++i) {
    if (g[i].c == " ") continue;
    if (g[i].x - g[seen].x > far) close(i);
    seen = i;
  }
  close(g.size());
  return out;
}

/* ------------------------------------------------------------ what one text looks like */

/* A thumbnail without brightness and contrast: a menu row that is highlighted
 * changes both but keeps its words. */
struct Look {
  static constexpr int w = 48, h = 8;
  std::array<float, w * h> px{};
  float mean = 0, dev = 0;
};

/* With `ink`, the brightness of the letters, only they count and a moving
 * picture behind them does not. */
inline Look look_at(const uint8_t* gray, int pitch, int x, int y, int bw, int bh, int ink = -1) {
  Look k;
  float sum = 0, sq = 0;
  for (int j = 0; j < Look::h; ++j)
    for (int i = 0; i < Look::w; ++i) {
      const int x0 = x + bw * i / Look::w, x1 = std::max(x0 + 1, x + bw * (i + 1) / Look::w);
      const int y0 = y + bh * j / Look::h, y1 = std::max(y0 + 1, y + bh * (j + 1) / Look::h);
      const int sx = std::max(1, (x1 - x0) / 4), sy = std::max(1, (y1 - y0) / 3);
      int s = 0, n = 0;
      for (int yy = y0; yy < y1; yy += sy)
        for (int xx = x0; xx < x1; xx += sx) {
          const int v = gray[(size_t)yy * pitch + xx];
          s += ink < 0 ? v : std::max(0, 255 - 4 * std::abs(v - ink));
          ++n;
        }
      const float v = (float)s / n;
      k.px[j * Look::w + i] = v;
      sum += v;
      sq += v * v;
    }
  const float n = Look::w * Look::h;
  k.mean = sum / n;
  k.dev = std::sqrt(std::max(0.f, sq / n - k.mean * k.mean));
  for (float& v : k.px) v = k.dev > .5f ? (v - k.mean) / k.dev : 0;
  return k;
}

inline int ink_level(const uint8_t* gray, int pitch, int x, int y, int bw, int bh, bool bright) {
  int hist[256] = {}, n = 0;
  for (int j = 0; j < bh; j += 2)
    for (int i = 0; i < bw; i += 2, ++n) ++hist[gray[(size_t)(y + j) * pitch + x + i]];
  int at = bright ? 255 : 0;
  for (int left = n / 30; at > 0 && at < 256; at += bright ? -1 : 1)
    if ((left -= hist[at]) < 0) break;
  if (!bright && at == 0)
    for (int left = n / 30; at < 255 && (left -= hist[at]) >= 0;) ++at;
  return at;
}

/* 1 = the same words, also in inverted colours. */
inline float alike(const Look& a, const Look& b) {
  if (a.dev <= .5f || b.dev <= .5f) return 0;
  float s = 0;
  for (size_t i = 0; i < a.px.size(); ++i) s += a.px[i] * b.px[i];
  return std::fabs(s / a.px.size());
}

/* One other digit hardly changes the whole: compare it part by part. */
inline bool same_parts(const Look& a, const Look& b) {
  constexpr int span = 4;
  float s = 0;
  for (size_t i = 0; i < a.px.size(); ++i) s += a.px[i] * b.px[i];
  const float sign = s < 0 ? -1.f : 1.f;
  std::array<float, Look::w> off{};
  for (int i = 0; i < Look::w; ++i)
    for (int j = 0; j < Look::h; ++j) {
      const float d = a.px[j * Look::w + i] - sign * b.px[j * Look::w + i];
      off[i] += d * d;
    }
  for (int i = 0; i + span <= Look::w; ++i)
    if (off[i] + off[i + 1] + off[i + 2] + off[i + 3] > .06f * span * Look::h) return false;
  return true;
}

/* ------------------------------------------------------------ colours */

constexpr int k_strips = 10;      // the overlay has room for two rows of them

struct Paint {
  Color text{255, 255, 255};
  std::vector<Color> back;        // left to right, the lower half after the upper one
  int rows = 1;                   // 2: both halves have their own colours
  bool flat = false;              // one colour, such as a button
  int x = 0, y = 0, w = 0, h = 0; // what the background covers, screen pixels
};

inline Color median(std::vector<Color>& v) {
  auto channel = [&](uint8_t Color::* c) {
    auto mid = v.begin() + v.size() / 2;
    std::nth_element(v.begin(), mid, v.end(), [c](const Color& a, const Color& b) { return a.*c < b.*c; });
    return (*mid).*c;
  };
  if (v.empty()) return {};
  Color out;
  out.r = channel(&Color::r);
  out.g = channel(&Color::g);
  out.b = channel(&Color::b);
  return out;
}

/* A flat background is the most common colour between the letters. On a picture
 * it is read along the upper and lower edge of the box, where the detector
 * leaves a margin. The text is what differs most from it. `bright` 1 or 0 when
 * it is known, so that an outline is not taken for the letters. */
inline Paint colors_of(const Picture& pic, int x, int y, int w, int h, int bright = -1) {
  Paint out;
  const int s = pic.scale;
  const int x0 = std::clamp(x / s, 0, pic.w - 1), x1 = std::clamp((x + w) / s, x0 + 1, pic.w);
  int y0 = std::clamp(y / s, 0, pic.h - 1), y1 = std::clamp((y + h) / s, y0 + 1, pic.h);
  const int edge = std::clamp((y1 - y0) / 9, 1, 2);
  auto border = [&](int from, int to, bool upper, bool lower) {
    std::vector<Color> v;
    for (int e = 0; e < edge; ++e)
      for (int xx = from; xx < to; ++xx) {
        if (upper) v.push_back(pic.at(xx, y0 + e));
        if (lower) v.push_back(pic.at(xx, y1 - 1 - e));
      }
    return median(v);
  };
  Color whole = border(x0, x1, true, true);
  out.x = x;
  out.y = y;
  out.w = w;
  out.h = h;

  std::array<int, 32> count{};
  const int band0 = y0 + (y1 - y0) / 4, band1 = std::max(band0 + 1, y1 - (y1 - y0) / 4);
  for (int yy = band0; yy < band1; ++yy)
    for (int xx = x0; xx < x1; ++xx) ++count[luma(pic.at(xx, yy)) / 8];
  auto near = [&](int i) { return count[i] + (i ? count[i - 1] : 0) + (i < 31 ? count[i + 1] : 0); };
  int top = 0, other = -1;
  for (int i = 1; i < 32; ++i) if (near(i) > near(top)) top = i;
  for (int i = 0; i < 32; ++i) if (std::abs(i - top) > 3 && (other < 0 || near(i) > near(other))) other = i;
  const int all = (band1 - band0) * (x1 - x0);
  bool flat = near(top) * 100 >= all * 52;
  if (!flat && other >= 0 && near(top) * 100 >= all * 30) {
    /* Heavy letters on a button: its colour is the one at both ends. */
    int side[2] = {};
    const int depth = std::max(1, (y1 - y0) / 12);
    for (int yy = band0; yy < band1; ++yy)
      for (int i = 0; i < depth; ++i)
        for (int xx : {x0 + i, x1 - 1 - i}) {
          const int c = luma(pic.at(xx, yy)) / 8;
          side[0] += std::abs(c - top) <= 1;
          side[1] += std::abs(c - other) <= 1;
        }
    if (side[1] > side[0]) std::swap(top, other);
    flat = std::max(side[0], side[1]) * 100 >= (band1 - band0) * depth * 2 * 85;
  }
  out.flat = flat;
  if (flat) {
    std::vector<Color> v;
    for (int yy = band0; yy < band1; ++yy)
      for (int xx = x0; xx < x1; ++xx) {
        const Color c = pic.at(xx, yy);
        if (std::abs(luma(c) / 8 - top) <= 1) v.push_back(c);
      }
    const Color mid = median(v);
    if (apart(mid, whole) > 26) {
      /* The box reaches over the edge of a button: cover the button only. */
      auto inside = [&](int yy) {
        int n = 0;
        for (int xx = x0; xx < x1; ++xx) n += apart(pic.at(xx, yy), mid) < 26;
        return n * 100 >= (x1 - x0) * 30;
      };
      int a = y0, b = y1;
      while (a < band0 && !inside(a)) ++a;
      while (b > band1 && !inside(b - 1)) --b;
      out.y = a * s;
      out.h = (b - a) * s;
      y0 = a;
      y1 = b;
      out.back.assign(1, mid);
    }
    whole = mid;
  }
  int parts = 1;
  if (out.back.empty()) {
    /* On a picture: strips, and a second row when it is lighter above than below. */
    parts = std::clamp((x1 - x0) / 24, 1, k_strips);
    int spread = 0, steep = 0;
    std::vector<Color> upper, lower;
    for (int i = 0; i < parts; ++i) {
      const int a = x0 + (x1 - x0) * i / parts, b = x0 + (x1 - x0) * (i + 1) / parts;
      out.back.push_back(border(a, b, true, true));
      upper.push_back(border(a, b, true, false));
      lower.push_back(border(a, b, false, true));
      spread = std::max(spread, apart(out.back.back(), whole));
      steep = std::max(steep, apart(upper.back(), lower.back()));
    }
    /* Soft steps: a hard one between two strips draws the eye. */
    auto soften = [parts](std::vector<Color>& v) {
      const std::vector<Color> o = v;
      auto mix = [](int a, int b, int c) { return (uint8_t)((a + 2 * b + c + 2) / 4); };
      for (int i = 0; i < parts; ++i) {
        const Color &a = o[std::max(0, i - 1)], &b = o[i], &c = o[std::min(parts - 1, i + 1)];
        v[i] = {mix(a.r, b.r, c.r), mix(a.g, b.g, c.g), mix(a.b, b.b, c.b)};
      }
    };
    soften(out.back);
    soften(upper);
    soften(lower);
    if (steep > 16) {
      out.rows = 2;
      out.back = std::move(upper);
      out.back.insert(out.back.end(), lower.begin(), lower.end());
    } else if (spread < 9) {
      out.back.assign(1, whole);
      parts = 1;
    }
  }

  std::vector<std::pair<int, Color>> ink;
  for (int yy = y0; yy < y1; ++yy)
    for (int xx = x0; xx < x1; ++xx) {
      const Color c = pic.at(xx, yy);
      const int part = std::min(parts - 1, (xx - x0) * parts / (x1 - x0));
      const int d = apart(c, out.back[part + (out.rows > 1 && yy * 2 >= y0 + y1 ? parts : 0)]);
      if (d >= 40) ink.push_back({d, c});
    }
  const int base = luma(whole);
  if (ink.size() >= 6) {
    /* White letters with a black outline: the letters are the bright half. */
    std::vector<std::pair<int, Color>> light, dark;
    long lit = 0, dim = 0;
    for (auto& p : ink) {
      const bool up = luma(p.second) >= base;
      (up ? light : dark).push_back(p);
      (up ? lit : dim) += p.first;
    }
    const bool pale = bright < 0 ? lit * 3 >= dim : bright;
    /* As light as the scene, only the colour differs: then the outline is what
     * is dark, and the rest are the letters. */
    if (bright == 1 && light.size() * 8 < dark.size())
      for (auto& p : dark) if (luma(p.second) * 10 > base * 7) light.push_back(p);
    auto& side = pale && !light.empty() ? light : dark;
    const size_t core = std::max<size_t>(3, side.size() / 14);   // thin letters are mostly soft edge
    if (side.size() > core)
      std::nth_element(side.begin(), side.begin() + core, side.end(),
                       [](auto& a, auto& b) { return a.first > b.first; });
    std::vector<Color> v;
    for (size_t i = 0; i < std::min(core, side.size()); ++i) v.push_back(side[i].second);
    out.text = median(v);
  }
  const int least = bright < 0 ? 70 : 35;      // measured letters are where they are said to be
  if (std::abs(luma(out.text) - base) < least && apart(out.text, whole) < least)
    out.text = base > 140 ? Color{16, 16, 16} : Color{245, 245, 245};
  return out;
}

/* How far to the right (or left) of a box the background stays the same: a
 * longer translation may use that space, but never crosses the edge of a panel. */
inline int free_space(const Picture& pic, const Paint& p, int x, int w, bool right, int most) {
  const int s = pic.scale, y0 = std::clamp(p.y / s, 0, pic.h - 1), y1 = std::clamp((p.y + p.h) / s, y0 + 1, pic.h);
  const int strips = (int)p.back.size() / p.rows;
  const Color back = p.back[right ? strips - 1 : 0];
  int n = 0;
  for (int xx = right ? (x + w) / s : x / s - 1; xx >= 0 && xx < pic.w && n * s < most; xx += right ? 1 : -1, ++n) {
    int off = 0;
    for (int yy = y0; yy < y1; ++yy) off += apart(pic.at(xx, yy), back) > 22;
    if (off * 5 > y1 - y0) break;
  }
  return n * s;
}

/* The background keeps its colours below (or above) a text for this many pixels. */
inline int free_height(const Picture& pic, const Paint& p, bool below, int most) {
  const int s = pic.scale, x0 = std::clamp(p.x / s, 0, pic.w - 1), x1 = std::clamp((p.x + p.w) / s, x0 + 1, pic.w);
  const int strips = (int)p.back.size() / p.rows;
  int n = 0;
  for (int yy = below ? (p.y + p.h) / s : p.y / s - 1; yy >= 0 && yy < pic.h && n * s < most; yy += below ? 1 : -1, ++n) {
    int off = 0;
    for (int xx = x0; xx < x1; ++xx) {
      const int i = std::min(strips - 1, (xx - x0) * strips / (x1 - x0));
      off += apart(pic.at(xx, yy), p.back[below && p.rows > 1 ? strips + i : i]) > 22;
    }
    if (off * 12 > x1 - x0) break;
  }
  return n * s;
}

/* ------------------------------------------------------------ measuring letters */

/* The largest (or smallest) of 2r+1 neighbours. Whole rows at a time, which the
 * compiler turns into vector code. */
template <bool most>
void slide_row(uint8_t* __restrict out, const uint8_t* __restrict in, int n) {
  for (int i = 0; i < n; ++i) out[i] = most ? std::max(out[i], in[i]) : std::min(out[i], in[i]);
}

template <bool most>
std::vector<uint8_t> slide(const std::vector<uint8_t>& in, int w, int h, int r) {
  std::vector<uint8_t> a = in, b;
  for (int y = 0; y < h; ++y) {
    const uint8_t* row = &in[(size_t)y * w];
    uint8_t* to = &a[(size_t)y * w];
    for (int k = 1; k <= std::min(r, w - 1); ++k) {
      slide_row<most>(to + k, row, w - k);
      slide_row<most>(to, row + k, w - k);
    }
  }
  b = a;
  for (int y = 0; y < h; ++y)
    for (int k = std::max(0, y - r); k <= std::min(h - 1, y + r); ++k)
      if (k != y) slide_row<most>(&b[(size_t)y * w], &a[(size_t)k * w], w);
  return b;
}

/* Letters are brighter (or darker) than what surrounds them, and thin. The size
 * comes from the height of a capital and not from the box, whose height changes
 * with accents and tails; the base line keeps rows from jumping up and down.
 * `whole`: the text begins and ends in this box, with the middle of its first
 * and last letter at `first_x` and `last_x`. `light_ink`: 1 bright letters, 0 dark
 * ones, -1 find out. */
inline Ink measure_as(int light_ink, const uint8_t* gray, int pitch, int sw, int sh, const Picture& pic, int bx0, int by0, int bx1,
                   int by1, const std::string& text, bool whole = true, float first_x = -1, float last_x = -1) {
  Ink out;
  bx0 = std::max(bx0, 0); by0 = std::max(by0, 0); bx1 = std::min(bx1, sw); by1 = std::min(by1, sh);
  if (by1 - by0 < 10 || bx1 - bx0 < 8) return out;
  /* The box reaches over the edge of a button: only the button counts. */
  const Paint paper = colors_of(pic, bx0, by0, bx1 - bx0, by1 - by0);
  if (paper.flat) { by0 = paper.y; by1 = std::min(by1, paper.y + paper.h); }
  const int bh = by1 - by0, bw = bx1 - bx0;
  if (bh < 10 || bw < 8) return out;
  const int side = bh * 35 / 100 + 9, room = 18;
  const int x0 = std::max(0, bx0 - side), y0 = std::max(0, by0 - room);
  const int x1 = std::min(sw, bx1 + side), y1 = std::min(sh, by1 + room);
  const int w = x1 - x0, h = y1 - y0, ox0 = bx0 - x0, oy0 = by0 - y0, ox1 = bx1 - x0, oy1 = by1 - y0;
  const size_t n = (size_t)w * h;
  std::vector<uint8_t> v(n);
  for (int y = 0; y < h; ++y) memcpy(&v[(size_t)y * w], gray + (size_t)(y0 + y) * pitch + x0, w);

  auto share = [&](const std::vector<uint8_t>& p, int part) {      // value that `part` percent stay below
    int hist[256] = {}, left = bw * bh * part / 100, at = 0;
    for (int y = oy0; y < oy1; ++y) for (int x = ox0; x < ox1; ++x) ++hist[p[(size_t)y * w + x]];
    while (at < 255 && (left -= hist[at]) >= 0) ++at;
    return at;
  };
  auto thin = [&](bool bright) {
    std::vector<uint8_t> a = v;
    if (!bright) for (uint8_t& c : a) c = (uint8_t)(255 - c);
    const int r = std::max(2, (int)std::lround(bh * .14f));
    const std::vector<uint8_t> open = slide<true>(slide<false>(a, w, h, r), w, h, r);
    for (size_t i = 0; i < n; ++i) a[i] = (uint8_t)(a[i] - std::min(a[i], open[i]));
    return a;
  };

  /* Bright letters often have a black outline, which differs more from the
   * scene than the letters do. So bright is the first guess. */
  const int rim = std::max(1, bh * 12 / 100);
  int hist[256] = {}, count = 0, around = 0;
  for (int y = 0; y < rim; ++y)
    for (int x = ox0; x < ox1; ++x, count += 2) { ++hist[v[(size_t)(oy0 + y) * w + x]]; ++hist[v[(size_t)(oy1 - 1 - y) * w + x]]; }
  for (int left = count / 2; around < 255 && (left -= hist[around]) >= 0;) ++around;
  if (paper.flat) around = luma(paper.back[0]);
  bool bright = (share(v, 98) - around) * 3 >= around - share(v, 2);
  if (light_ink >= 0) bright = light_ink;
  std::vector<uint8_t> over = thin(bright);
  if (!bright && light_ink < 0) {
    /* As light as the scene but of another colour: still letters. The gaps
     * between dark letters have the colour of the scene. */
    const std::vector<uint8_t> light = thin(true);
    const int top = share(light, 96) * 7 / 10;
    std::vector<Color> strokes, scene;
    for (int y = oy0; y < oy1; y += 2)
      for (int x = ox0; x < ox1; x += 2) {
        const Color c = pic.at(std::min((x0 + x) / pic.scale, pic.w - 1), std::min((y0 + y) / pic.scale, pic.h - 1));
        if (light[(size_t)y * w + x] > std::max(top, 8)) strokes.push_back(c);
        if (y < oy0 + rim || y >= oy1 - rim) scene.push_back(c);
      }
    if (strokes.size() > 8 && apart(median(strokes), median(scene)) > 30) { bright = true; over = light; }
  }
  /* The frame around the highlighted row often touches its neighbours. Letters
   * never fill a whole row, and none stand left and right of the box. */
  for (int y = 0; y < h; ++y) {
    uint8_t* row = &over[(size_t)y * w];
    int filled = 0;
    for (int x = 0; x < w; ++x) filled += row[x] > 20;
    if (filled * 10 >= w * 9) std::fill(row, row + w, (uint8_t)0);
  }
  const int strong = share(over, 96);
  if (strong < 24) return out;

  /* Faint pixels count when they touch clear ones: pebbles and leaves do not. */
  const int weak = std::max(12, strong / 5), clear = strong * 42 / 100;
  std::vector<uint8_t> ink(n);
  std::vector<int> open;
  for (size_t i = 0; i < n; ++i) if (over[i] > clear) { ink[i] = 1; open.push_back((int)i); }
  while (!open.empty()) {
    const int i = open.back(), cx = i % w, cy = i / w;
    open.pop_back();
    for (int y = std::max(0, cy - 1); y <= std::min(h - 1, cy + 1); ++y)
      for (int x = std::max(0, cx - 1); x <= std::min(w - 1, cx + 1); ++x)
        if (!ink[(size_t)y * w + x] && over[(size_t)y * w + x] > weak) { ink[(size_t)y * w + x] = 1; open.push_back(y * w + x); }
  }
  /* A piece at either end that stands apart from the first or last word is an
   * icon or the edge of one. */
  if (whole) {
    std::vector<uint8_t> used(w);
    const int left = std::max(0, ox0 - 1), right = std::min(w, ox1 + 1);
    for (int y = oy0; y < oy1; ++y) for (int x = left; x < right; ++x) used[x] |= ink[(size_t)y * w + x];
    struct Gap { int at, end; };
    std::vector<Gap> gaps;
    int seen = -1;
    for (int x = left; x < right; ++x) {
      if (!used[x]) continue;
      if (seen >= 0 && x - seen > 1) gaps.push_back({seen + 1, x});
      seen = x;
    }
    std::vector<int> wide;
    for (const Gap& g : gaps) wide.push_back(g.end - g.at);
    std::sort(wide.begin(), wide.end());
    const float usual = wide.empty() ? 0 : wide[wide.size() / 2];
    const float apart_px = first_x >= 0 ? std::max(bh * .07f, usual * 1.3f) : std::max(bh * .1f, usual * 2.2f);
    if (first_x >= 0) {
      /* The reader places a letter only roughly: a piece of the size of a letter
       * must lie clearly outside. */
      const float step = text.size() > 1 ? (last_x - first_x) / (text.size() - 1) : 0;
      for (const Gap& g : gaps) {
        if (g.end - g.at <= apart_px) continue;
        const bool sliver = seen + 1 - g.end < bh * .1f;
        if (g.end + x0 <= first_x) out.from = g.at + 1;
        if (g.at + x0 >= last_x + (sliver ? 0 : step * .25f)) { out.to = g.end - 1; break; }
      }
    } else if (!gaps.empty()) {
      auto letters = [&](size_t a, size_t b) { return b == std::string::npos ? text.size() : b - a; };
      const size_t tail_at = text.rfind(' ');
      if (letters(0, text.find(' ')) > 1 && gaps[0].end - gaps[0].at > apart_px) out.from = gaps[0].at + 1;
      if (gaps.size() > 1 && gaps.back().end - gaps.back().at > apart_px &&
          (tail_at == std::string::npos || text.size() - tail_at > 2)) out.to = gaps.back().end - 1;
    }
    for (int y = 0; y < h; ++y)
      for (int x = 0; x < w; ++x) if (x < out.from || x >= out.to) ink[(size_t)y * w + x] = 0;
    out.from += out.from ? x0 : 0;
    if (out.to < w) out.to += x0;
    else out.to = 1 << 20;
  }
  std::vector<float> cover(n), rows(h + 6);
  float* a = &rows[3];
  for (int y = std::max(0, oy0 - 1); y < std::min(h, oy1 + 1); ++y)
    for (int x = std::max(0, ox0 - 1); x < std::min(w, ox1 + 1); ++x) {
      const size_t i = (size_t)y * w + x;
      if (!ink[i]) continue;
      cover[i] = std::clamp(((float)over[i] / strong - .28f) / .72f, 0.f, 1.f);
      a[y] += cover[i];
    }

  /* The base line is where most of the ink ends; tails go on below it. */
  const int mid = oy0 + bh / 2;
  int foot = mid, head = 0;
  float best = -1e9f;
  for (int y = mid; y < h; ++y) {
    const float v2 = a[y - 1] + a[y] - a[y + 1] - a[y + 2];
    if (v2 > best) { best = v2; foot = y; }
  }
  const float tails = std::min(a[foot + 1], a[foot + 2]), full = std::max(a[foot - 1], a[foot]);
  float base = (float)foot;
  for (int y = foot; y < foot + 3; ++y) base += std::clamp((a[y] - tails) / std::max(.1f, full - tails), 0.f, 1.f);
  best = -1e9f;
  for (int y = 0; y < mid; ++y) {
    const float v2 = a[y] + a[y + 1] - a[y - 1] - a[y - 2];
    if (v2 > best) { best = v2; head = y; }
  }
  float top = head + 1 - std::clamp(a[head] / std::max(.1f, a[head + 1]), 0.f, 1.f);

  int first = -1, last = -1;
  std::vector<float> tops, lead;       // where the ink of each column begins; of the first letter
  bool joined = true;
  for (int x = 0; x < w; ++x) {
    int y = 0;
    while (y < h && cover[(size_t)y * w + x] < .35f) ++y;
    if (y == h) { joined &= first < 0; continue; }
    if (first < 0) first = x;
    last = x;
    const float t = y + 1 - cover[(size_t)y * w + x] - (y ? cover[(size_t)(y - 1) * w + x] : 0);
    tops.push_back(t);
    if (joined && x < first + bh) lead.push_back(t);
  }
  if (tops.empty()) return out;
  const bool small = std::any_of(text.begin(), text.end(), [](char c) { return c >= 'a' && c <= 'z'; });
  if (small) {
    int tall = 0, accents = 0;
    for (char c : text) {
      tall += strchr("bdfhkl", c) || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
      accents += (unsigned char)c >= 0xC0;
    }
    std::sort(tops.begin(), tops.end());
    if (whole && text[0] >= 'A' && text[0] <= 'Z' && lead.size() >= 3) {
      std::sort(lead.begin(), lead.end());
      top = (lead[0] + lead[1] + lead[2]) / 3;
    } else if (tall) {
      const size_t at = whole ? tall + accents * bh / 6 : tops.size() / 32;
      top = base - (base - tops[std::min(at, tops.size() - 1)]) / 1.04f;
    } else {
      top = base - (base - top) / .74f;      // "summer"
    }
  }
  const float cap = base - top;
  if (cap < std::max(7.f, bh * .24f) || cap > bh * 1.1f) return out;

  /* Outline and shadow end where the brightness stops changing. */
  constexpr int far = 8;
  float ring[far] = {};
  std::vector<uint8_t> away(n);        // distance to the nearest ink, at most far + 1
  for (size_t i = 0; i < n; ++i) away[i] = ink[i] ? 0 : far + 1;
  auto nearer = [&](size_t i, size_t k) { away[i] = std::min<uint8_t>(away[i], away[k] + 1); };
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const size_t i = (size_t)y * w + x;
      if (!away[i]) continue;
      if (x) nearer(i, i - 1);
      if (y) for (int k = x ? -1 : 0; k <= (x + 1 < w); ++k) nearer(i, i - w + k);
    }
  for (int y = h - 1; y >= 0; --y)
    for (int x = w - 1; x >= 0; --x) {
      const size_t i = (size_t)y * w + x;
      if (!away[i]) continue;
      if (x + 1 < w) nearer(i, i + 1);
      if (y + 1 < h) for (int k = x ? -1 : 0; k <= (x + 1 < w); ++k) nearer(i, i + w + k);
    }
  double sum[far] = {};
  int many[far] = {};
  for (int y = std::max(0, oy0 - 3); y < std::min(h, oy1 + 3); ++y)
    for (int x = std::max(0, ox0 - 3); x < std::min(w, ox1 + 3); ++x) {
      const size_t i = (size_t)y * w + x;
      if (away[i] >= 1 && away[i] <= far) { sum[away[i] - 1] += v[i]; ++many[away[i] - 1]; }
    }
  for (int d = 0; d < far; ++d) ring[d] = many[d] ? (float)(sum[d] / many[d]) : -1;
  std::fill(hist, hist + 256, 0);
  count = 0;
  for (size_t i = 0; i < n; ++i) if (away[i] > far) { ++hist[v[i]]; ++count; }
  int level = 0;
  if (paper.flat) level = around;
  else if (count > 50) for (int left = count / 2; level < 255 && (left -= hist[level]) >= 0;) ++level;
  else level = around;
  for (float& q : ring) if (q < 0) q = (float)level;
  const float same = std::max(4.f, strong * .05f);
  int reach = far - 1;
  for (int d = 1; d < far - 1; ++d)
    if (std::all_of(ring + d, ring + far, [&](float q) { return std::fabs(q - ring[d]) < same; })) { reach = d; break; }
  ++reach;
  float dip = 0;
  for (int d = 0; d < std::min(reach, far); ++d) dip = std::max(dip, (bright ? 1 : -1) * (level - ring[d]));

  /* Width of a stroke: the runs of ink in the lower half of the letters. */
  std::vector<float> runs;
  for (int y = std::max(0, (int)(base - cap * .62f)); y < std::min(h, (int)(base - cap * .12f)); ++y) {
    float run = 0;
    for (int x = 0; x < w; ++x) {
      const float c = cover[(size_t)y * w + x];
      if (c > .05f) run += c;
      else if (run > 0) { runs.push_back(run); run = 0; }
    }
  }
  if (!runs.empty()) {
    std::nth_element(runs.begin(), runs.begin() + runs.size() / 2, runs.end());
    out.stem = runs[runs.size() / 2] / cap;
  }
  out.ok = true;
  out.left = (float)(x0 + first);
  out.right = (float)(x0 + last + 1);
  out.base = y0 + base;
  out.cap = cap;
  out.reach = reach;
  out.bright = bright;
  out.rim = bright && dip > std::max(14.f, strong * .12f) ? reach * .62f : 0;
  if (!out.rim) out.reach = std::min(reach, 3);
  return out;
}

/* Not ok = better left alone. The words are known, so their width tells whether
 * the height can be right; if not, light and dark were mixed up. */
inline Ink measure(const uint8_t* gray, int pitch, int sw, int sh, const Picture& pic, int x0, int y0, int x1, int y1,
                   const std::string& text, bool whole = true, float first_x = -1, float last_x = -1) {
  Ink a = measure_as(-1, gray, pitch, sw, sh, pic, x0, y0, x1, y1, text, whole, first_x, last_x);
  if (!whole) return a;
  float em = 0;
  for (const char* p = text.c_str(); *p;) em += tm_view::cp_advance_em(tm_view::next_u8_cp(p), true);
  if (em < 1) return a;
  /* Narrow lettering is common in games, very wide lettering is not. */
  auto off = [&](const Ink& i) {
    if (!i.ok) return 9.f;
    const float r = std::log(i.cap * em / ((i.right - i.left) * tm_view::font_cap));
    return r > 0 ? std::max(0.f, r - .2f) : -r;
  };
  if (off(a) > .45f) {
    const Ink b = measure_as(a.ok ? !a.bright : 0, gray, pitch, sw, sh, pic, x0, y0, x1, y1, text, whole, first_x, last_x);
    if (off(b) < off(a) - .1f) a = b;
  }
  a.ok = off(a) < .75f;
  return a;
}

inline float middle(std::vector<float> v);

/* All subtitles of a game have one size. A line in front of a restless scene
 * can be measured wrongly, so it gets the size of the lines before it. */
class Sizes {
 public:
  float level(float cap, float row) {
    std::vector<float> like;
    for (const auto& s : seen_) if (std::fabs(s.second - row) < std::max(s.second, row) * .25f) like.push_back(s.first);
    seen_.push_back({cap, row});
    if (seen_.size() > 12) seen_.erase(seen_.begin());
    if (like.size() < 2) return cap;
    like.push_back(cap);
    return middle(like);
  }
  void clear() { seen_.clear(); }

 private:
  std::vector<std::pair<float, float>> seen_;
};

inline float middle(std::vector<float> v) {
  std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
  return v[v.size() / 2];
}

/* The outline is only seen where the scene is bright, but the letters have it
 * all the time: once it was found it stays, or they would look thin and thick. */
class Rims {
 public:
  float level(float rim) {
    seen_.push_back(rim);
    if (seen_.size() > 16) seen_.erase(seen_.begin());
    std::vector<float> with;
    for (float r : seen_) if (r > 0) with.push_back(r);
    return with.size() >= 2 && with.size() * 5 >= seen_.size() ? middle(with) : rim;
  }
  void clear() { seen_.clear(); }

 private:
  std::vector<float> seen_;
};

/* A line in the middle of a paragraph that could not be measured, for example
 * because it is underlined, stands like its neighbour. Others are left out. */
inline void complete_lines(std::vector<Line>& lines) {
  const std::vector<Line> own = lines;
  for (Line& l : lines) {
    if (l.ink.ok) continue;
    const int h = l.y1 - l.y0;
    const Line* best = nullptr;
    for (const Line& o : own) {
      const int oh = o.y1 - o.y0, far = std::abs(o.y0 - l.y0);
      if (!o.ink.ok || std::abs(oh - h) * 4 > h || far > h * 2 || far < h / 2) continue;
      if (std::min(o.x1, l.x1) - std::max(o.x0, l.x0) < std::min(o.x1 - o.x0, l.x1 - l.x0) / 2) continue;
      if (!best || far < std::abs(best->y0 - l.y0)) best = &o;
    }
    if (!best) continue;
    l.ink = best->ink;
    l.ink.base += (l.y0 + l.y1 - best->y0 - best->y1) / 2.f;
    l.ink.left = l.x0 + std::clamp(best->ink.left - best->x0, 0.f, h * .4f);
    l.ink.right = l.x1 - std::clamp(best->x1 - best->ink.right, 0.f, h * .4f);
    l.ink.from = 0;
    l.ink.to = 1 << 20;
  }
  lines.erase(std::remove_if(lines.begin(), lines.end(), [](const Line& l) { return !l.ink.ok; }), lines.end());
}

/* Lines of nearly the same height are exactly the same height, cards in a row
 * stand on one line: a small difference comes from measuring. */
inline void level_lines(std::vector<Line>& lines) {
  /* One row of a list with quite other letters than the rest of its column, in
   * a box of the same height, was measured wrongly. */
  std::vector<float> right;
  for (const Line& a : lines) {
    const float h = (float)(a.y1 - a.y0);
    std::vector<float> share;
    for (const Line& b : lines) {
      const bool column = std::abs(a.x0 - b.x0) < 8 || std::abs(a.x1 - b.x1) < 8 || std::abs(a.x0 + a.x1 - b.x0 - b.x1) < 14;
      const float tall = (float)(b.y1 - b.y0);
      if (&a != &b && column && std::fabs(tall / h - 1) < .2f) share.push_back(b.ink.cap / tall);
    }
    const float usual = share.size() < 2 ? 0 : middle(share);
    int agree = 0;
    for (float s : share) agree += std::fabs(s / usual - 1) < .15f;
    right.push_back(agree >= 2 && agree * 3 >= (int)share.size() * 2 && std::fabs(a.ink.cap / h / usual - 1) > .3f ? usual * h : a.ink.cap);
  }
  for (size_t i = 0; i < lines.size(); ++i) lines[i].ink.cap = right[i];

  std::vector<Ink> own;
  for (const Line& l : lines) own.push_back(l.ink);
  for (size_t i = 0; i < lines.size(); ++i) {
    std::vector<float> caps, bases;
    for (const Ink& o : own) {
      if (std::fabs(o.cap / own[i].cap - 1) < .07f) caps.push_back(o.cap);
      if (std::fabs(o.base - own[i].base) < 3.3f) bases.push_back(o.base);
    }
    lines[i].ink.cap = middle(caps);
    lines[i].ink.base = middle(bases);
  }
}

/* The console offers light (.08), medium (.16) and bold (.20) strokes. Ordinary
 * lettering (.12) is closer to medium: light looks faint on a TV. */
inline int weight_of(float stem, int now) {
  float light = .105f, bold = .18f;
  if (now >= 0) { light += now == 0 ? .012f : -.012f; bold += now == 2 ? -.012f : .012f; }
  return stem < light ? 0 : stem < bold ? 1 : 2;
}

/* ------------------------------------------------------------ boxes that belong together */

struct Item {
  int x = 0, y = 0, w = 0, h = 0;
  int rows = 1, line_h = 0;    // lines in the game, and the height of one box
  float left = 0, right = 0;   // ink of the longest line
  float base = 0, pitch = 0;   // the line the first row stands on, distance of the rows
  float cap = 0, rim = 0, stem = 0;
  bool bright = true;
  float anchor = 0;            // left end, middle or right end of the translation
  int align = 0;               // 0 left, 1 centred, 2 right
  int width = 0, room = 0;     // of the original, and the widest that touches nothing
  int extra = 0;               // rows that still fit below
  int cover[4] = {};           // x, y, w, h: the original with its outline
  bool sign = false;           // a logo or a title in huge letters
  double wait = 0;             // it came and went too often: shown after this time
  std::string text;            // as read
  std::string vi;              // empty: not translated yet, or nothing to add
  bool asked = false;          // the translator had its say
  unsigned id = 0;
  Paint paint;
  Look look, mask;
  int ink = 0;
  int misses = 0;
  double checked = 0;          // when the reader last confirmed its words
  int votes = 0;               // rows that agree on `align`
  double born = 0;             // when it was first seen

  /* Only the letters: the frame of a highlighted row passes close by. */
  std::array<int, 4> band() const {
    const int y0 = std::max(0, (int)(base - cap));
    return {std::max(0, (int)left), y0, std::max(8, (int)std::lround(right - left)),
            std::max(6, (int)std::lround(base + (rows - 1) * pitch) - y0)};
  }
};

/* The patch stops before the edge of a button, a line or an icon: go outwards
 * from the letters until most of a row (or column) looks different. */
inline void trim_cover(const Picture& pic, Item& it, const int (&letters)[4]) {
  const int s = pic.scale;
  int box[4] = {it.cover[0] / s, it.cover[1] / s, (it.cover[0] + it.cover[2] + s - 1) / s, (it.cover[1] + it.cover[3] + s - 1) / s};
  const int in[4] = {std::max(letters[0] / s, box[0]), std::max(letters[1] / s, box[1]),
                     std::min(letters[2] / s, box[2]), std::min(letters[3] / s, box[3])};
  box[2] = std::min(box[2], pic.w);
  box[3] = std::min(box[3], pic.h);
  for (int side = 0; side < 4; ++side) {
    const bool row = side & 1;
    const int step = side < 2 ? -1 : 1, from = in[side] + (side < 2 ? 0 : -1), stop = side < 2 ? box[side] - 1 : box[side];
    const int a = row ? in[0] : in[1], b = row ? in[2] : in[3];
    if (from < 0 || from >= (row ? pic.h : pic.w) || b <= a) continue;
    for (int k = from + step; k != stop; k += step) {
      int off = 0;
      for (int i = a; i < b; ++i)
        off += row ? apart(pic.at(i, k), pic.at(i, from)) > 24 : apart(pic.at(k, i), pic.at(from, i)) > 24;
      if (off * 10 < (b - a) * 6) continue;
      box[side] = side < 2 ? k + 1 : k;
      break;
    }
  }
  const int x0 = std::max(it.cover[0], box[0] * s), y0 = std::max(it.cover[1], box[1] * s);
  const int x1 = std::min(it.cover[0] + it.cover[2], box[2] * s), y1 = std::min(it.cover[1] + it.cover[3], box[3] * s);
  if (x1 - x0 < 8 || y1 - y0 < 8) return;
  it.cover[0] = x0; it.cover[1] = y0; it.cover[2] = x1 - x0; it.cover[3] = y1 - y0;
}

inline Paint colors_of(const Picture& pic, const Item& it, bool first) {
  /* A row that gets the cursor may turn from light to dark letters, but not
   * when they have an outline. */
  return colors_of(pic, it.cover[0], it.cover[1], it.cover[2], it.cover[3], first || it.rim > 0 ? it.bright : -1);
}

inline bool ends_line(const std::string& s) { return !s.empty() && strchr(".!?:", s.back()) != nullptr; }

/* Lines come top to bottom. Two lines are one paragraph when they are set like
 * one and the words run on. The rows of a list stay apart. */
inline std::vector<Item> group(std::vector<Line> lines, const Picture& pic) {
  struct Block { std::vector<Line> l; bool left = true, mid = true; };
  std::vector<Block> blocks;
  for (Line& n : lines) {
    Block* home = nullptr;
    for (Block& b : blocks) {
      const Line& p = b.l.back();
      const int h = std::min(p.y1 - p.y0, n.y1 - n.y0), tall = std::max(p.y1 - p.y0, n.y1 - n.y0);
      const int pitch = (n.y0 + n.y1 - p.y0 - p.y1) / 2;
      if (tall * 10 > h * 14 || pitch < h * 6 / 10 || pitch * 10 > h * 18) continue;
      const bool left = std::abs(p.x0 - n.x0) * 2 < h;
      const bool mid = std::abs(p.x0 + p.x1 - n.x0 - n.x1) < h * 12 / 10;
      if (!(left && b.left) && !(mid && b.mid)) continue;
      const Shape words = shape_of(p.text), next = shape_of(n.text);
      int widest = 0;
      for (const Line& l : b.l) widest = std::max(widest, l.x1 - l.x0);
      /* A short line with a full stop closes its paragraph. */
      if (ends_line(p.text) && ((p.x1 - p.x0) * 10 < widest * 6 || next.words < 3)) continue;
      const char c = n.text[0];
      const bool small = c >= 'a' && c <= 'z';
      /* Answers to choose from: every row is a sentence of its own. */
      if (b.l.size() == 1 && p.text[0] >= 'A' && p.text[0] <= 'Z' && !small && ends_line(p.text) && ends_line(n.text)) continue;
      const bool runs_on = small || words.words >= 6 ||
                           (words.words >= 4 && (ends_line(p.text) || p.text.back() == ',' || b.l.size() > 1));
      if (!runs_on || (words.words < 3 && !small)) continue;
      if (pitch * 10 > h * 13 && !small) continue;      // set wide, like a list
      b.left = b.left && left;
      b.mid = b.mid && mid;
      home = &b;
      break;
    }
    if (!home) { blocks.push_back({}); home = &blocks.back(); }
    home->l.push_back(std::move(n));
  }

  std::vector<Item> out;
  for (Block& b : blocks) {
    Item it;
    int x0 = 1 << 20, y0 = 1 << 20, x1 = 0, y1 = 0, tall = 0, reach = 0, from = 0, to = 1 << 20;
    float tail = 0;
    std::vector<float> caps, stems, rims;
    it.left = 1e9f;
    for (const Line& l : b.l) {
      x0 = std::min(x0, l.x0); y0 = std::min(y0, l.y0);
      x1 = std::max(x1, l.x1); y1 = std::max(y1, l.y1);
      tall += l.y1 - l.y0;
      it.left = std::min(it.left, l.ink.left);
      it.right = std::max(it.right, l.ink.right);
      reach = std::max(reach, l.ink.reach);
      from = std::max(from, l.ink.from);
      to = std::min(to, l.ink.to);
      caps.push_back(l.ink.cap);
      stems.push_back(l.ink.stem);
      rims.push_back(l.ink.rim);
      if (!it.text.empty()) it.text += ' ';
      it.text += l.text;
    }
    const Line &head = b.l.front(), &foot = b.l.back();
    if (foot.text.find_first_of("gjpqy()[]/") != std::string::npos) tail = .33f;
    else if (foot.text.find_first_of("Q,;") != std::string::npos) tail = .2f;
    it.x = x0; it.y = y0; it.w = x1 - x0; it.h = y1 - y0;
    it.rows = (int)b.l.size();
    it.line_h = tall / it.rows;
    it.cap = middle(caps);
    it.stem = middle(stems);
    it.rim = middle(rims);
    it.bright = head.ink.bright;
    it.base = head.ink.base;
    it.pitch = it.rows > 1 ? (foot.ink.base - head.ink.base) / (it.rows - 1) : it.cap * 1.7f;
    it.width = (int)std::lround(it.right - it.left);
    it.align = it.rows > 1 && b.mid && !b.left ? 1 : 0;
    /* Only the letters, their outline and a little around them. */
    const float pad = reach + 4.f;
    it.cover[0] = std::max(from, (int)std::floor(it.left - pad));
    it.cover[1] = std::max(0, (int)std::floor(it.base - it.cap * 1.06f - pad));
    it.cover[2] = std::min(to, (int)std::ceil(it.right + pad)) - it.cover[0];
    it.cover[3] = (int)std::ceil(foot.ink.base + it.cap * tail + pad) - it.cover[1];
    const int letters[4] = {(int)it.left - reach - 1, (int)(it.base - it.cap * 1.06f) - reach - 1, (int)it.right + reach + 2,
                            (int)(foot.ink.base + it.cap * tail) + reach + 2};
    trim_cover(pic, it, letters);
    out.push_back(std::move(it));
  }
  return out;
}

/* The size of every translation, 0 = there is no room for readable letters and
 * the original stays. The rows of a list get one size: the longest decides, as
 * long as the others do not become much smaller for it. */
inline std::vector<float> level_sizes(const std::vector<const Item*>& items) {
  std::vector<float> fits, out;
  for (const Item* i : items) {
    const float px = i->cap / tm_view::font_cap;
    const auto at = tm_view::stand_text(i->vi.c_str(), px, i->rows, i->base, i->pitch, (float)i->width, (float)i->room, i->extra,
                                        i->align == 1, false, true);
    fits.push_back(at.fit.px / px);
  }
  for (size_t i = 0; i < items.size(); ++i) {
    const Item& a = *items[i];
    float k = fits[i];
    for (size_t n = 0; n < items.size(); ++n) {
      const Item& b = *items[n];
      if (a.align != b.align || a.rows != b.rows || std::fabs(a.anchor - b.anchor) > 4 || std::fabs(a.cap / b.cap - 1) > .08f) continue;
      if (fits[n] < k) k = std::max(fits[n], std::min(k, .82f));
    }
    const float px = a.cap / tm_view::font_cap;
    out.push_back(k < .74f && px * k < 17 ? 0 : px * k);
  }
  return out;
}

/* Which edge the text keeps, how far it may grow, and where it begins. */
inline void arrange(std::vector<Item>& items, const Picture& pic) {
  const int screen_w = pic.w * pic.scale, screen_h = pic.h * pic.scale;
  auto bottom = [](const Item& i) { return i.base + (i.rows - 1) * i.pitch; };
  std::vector<float> caps;
  for (const Item& i : items) caps.push_back(i.cap);
  for (Item& a : items) {
    const float gap = std::max(10.f, a.cap / 2);
    /* Nothing touches the edge of the screen, unless the game does it as well. */
    const float edge = std::max(gap, std::min({screen_w * .03f, a.left, screen_w - a.right}));
    float left = a.left - edge, right = screen_w - edge - a.right;
    int lefts = 0, mids = 0, rights = 0, same_left = 0;
    bool under = true, beside = false;
    for (const Item& b : items) {
      if (&a == &b) continue;
      const float cross = std::min(bottom(a), bottom(b)) - std::max(a.base - a.cap, b.base - b.cap);
      if (cross > std::min(a.cap, b.cap) / 4) {
        if (b.left >= a.right) right = std::min(right, b.left - gap - a.right);
        else if (b.right <= a.left) { left = std::min(left, a.left - gap - b.right); beside = true; }
      } else {
        if (std::fabs(a.base - b.base) < a.line_h * 6) {
          /* Words of one width share every edge and tell nothing. */
          const bool other = std::fabs(a.width - b.width) > 20;
          lefts += std::fabs(a.left - b.left) < 7;
          same_left += other && std::fabs(a.left - b.left) < 7;
          rights += std::fabs(a.right - b.right) < 7;
          mids += std::fabs(a.left + a.right - b.left - b.right) < 9 && other;
        }
        const float below = b.base - b.cap - bottom(a);
        if (below > 0 && below < a.pitch * 1.5f && b.left < a.right && b.right > a.left) under = false;
      }
    }
    /* The rows above and below tell which edge they share. */
    if (a.rows == 1) {
      if (mids > same_left && (mids > 1 || !lefts) && mids >= rights) a.align = 1;
      else if (lefts) a.align = 0;
      else if (rights > 1 || (rights && beside)) a.align = 2;      // a value at the end of its row
      else if (mids || std::fabs(a.left + a.right - screen_w) < 64) a.align = 1;
      a.votes = a.align == 1 ? mids : a.align == 2 ? rights : same_left;
    }
    const int most = std::max(std::min(a.width * 7 / 10, 420), 140);
    const auto space = [&](bool to_right) {
      return (float)free_space(pic, a.paint, a.cover[0], a.cover[2], to_right, most) - 4;
    };
    if (a.align != 2) right = std::min(right, space(true));
    if (a.align != 0) left = std::min(left, space(false));
    const float grow = a.align == 0 ? right : a.align == 2 ? left : 2 * std::min(left, right);
    a.room = a.width + (int)std::clamp(grow, 0.f, (float)most);
    const float line = a.cap / tm_view::font_cap * 1.2f;
    a.extra = under && bottom(a) + line * 1.4f < screen_h && free_height(pic, a.paint, true, (int)(line * 1.4f)) >= line * 1.1f;
    const float size = a.cap / tm_view::font_cap;
    const char* p = a.text.c_str();
    a.anchor = a.align == 1 ? (a.left + a.right) / 2
             : a.align == 2 ? a.right + size * .05f
                            : a.left - size * tm_view::cp_bearing_em(tm_view::next_u8_cp(p));
    a.sign = items.size() >= 4 && a.cap > 38 && a.cap > middle(caps) * 2.2f && shape_of(a.text).words <= 4;
  }
  /* The rows of a list begin on one line. */
  std::vector<float> own;
  for (const Item& a : items) own.push_back(a.anchor);
  for (size_t i = 0; i < items.size(); ++i) {
    std::vector<float> v;
    for (size_t k = 0; k < items.size(); ++k)
      if (items[k].align == items[i].align && std::fabs(own[k] - own[i]) < 3.3f) v.push_back(own[k]);
    items[i].anchor = middle(v);
  }
}

/* A place where the text comes and goes, such as a clock or a blinking hint,
 * stays in the language of the game until it rests. */
class Blinks {
 public:
  void left(int x, int y, double now) {
    for (Place& p : places_)
      if (std::abs(p.x - x) < 12 && std::abs(p.y - y) < 12) { p.at[p.n++ % 3] = now; return; }
    if (places_.size() > 60) places_.erase(places_.begin());
    places_.push_back({x, y, 1, {now, -1e9, -1e9}});
  }
  /* 0, or the time until which a text at this place should wait. */
  double wait(int x, int y, double now) const {
    for (const Place& p : places_)
      if (std::abs(p.x - x) < 12 && std::abs(p.y - y) < 12 && p.n >= 3 && now - p.at[p.n % 3] < 12000) return now + 3000;
    return 0;
  }
  void clear() { places_.clear(); }

 private:
  struct Place { int x, y; unsigned n; double at[3]; };
  std::vector<Place> places_;
};

/* ------------------------------------------------------------ when to read the screen again */

/* A menu keeps most of the picture still. While the camera moves the screen is
 * read rarely, and only when something in it came to rest, so playing costs
 * little more than this comparison. */
class Watch {
 public:
  static constexpr int cols = 96, rows = 54, cells = cols * rows;

  /* Feed one frame. True: the picture holds something new that is worth reading. */
  bool feed(const uint8_t* gray, int w, int h, int pitch, double now) {
    std::array<uint8_t, cells> cur;
    int moving = 0, fresh = 0, rested = 0;
    for (int j = 0; j < rows; ++j)
      for (int i = 0; i < cols; ++i) {
        const int c = j * cols + i;
        const uint8_t* p = gray + (size_t)(h * (2 * j + 1) / (2 * rows)) * pitch + w * (2 * i + 1) / (2 * cols);
        cur[c] = (uint8_t)((p[0] + p[2] + p[2 * pitch] + p[2 * pitch + 2]) / 4);
        const bool moved = started_ && std::abs(cur[c] - last_[c]) > 10;
        calm_[c] = moved ? 0 : (uint8_t)std::min(calm_[c] + 1, 200);
        moving += moved;
        if (std::abs(cur[c] - read_[c]) > 14) {
          fresh += calm_[c] >= 2;
          rested += calm_[c] >= 6;
        }
      }
    last_ = cur;
    started_ = true;
    const bool was = still_;
    still_ = moving * 100 <= cells * (was ? 34 : 22);
    if (!still_ || !was) still_since_ = now;
    if (!still_) return now - read_at_ >= 3500 && (!read_once_ || rested >= 24);
    if (now - still_since_ < 300 || now - read_at_ < 700) return false;
    return forced_ || !read_once_ || fresh >= 7;
  }

  void was_read(double now) { read_ = last_; read_at_ = now; read_once_ = true; forced_ = false; }
  void read_again() { forced_ = true; }
  bool still() const { return still_; }
  void reset() { *this = Watch(); }

 private:
  std::array<uint8_t, cells> last_{}, read_{}, calm_{};
  bool started_ = false, still_ = false, read_once_ = false, forced_ = false;
  double still_since_ = 0, read_at_ = -1e9;
};

}  // namespace tm_screen
