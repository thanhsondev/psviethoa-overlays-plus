/* Subtitle tracking shared by the PS5 engine and the host regression tests.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace tm_dialogue {

inline unsigned next_cp(const std::string& s, size_t& i) {
  unsigned char c = (unsigned char)s[i];
  int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : 4;
  unsigned cp = n == 1 ? c : n == 2 ? (c & 0x1F) : n == 3 ? (c & 0x0F) : (c & 0x07);
  for (int k = 1; k < n && i + k < s.size(); k++)
    cp = (cp << 6) | ((unsigned char)s[i + k] & 0x3F);
  i += (size_t)n;
  return cp;
}

inline bool is_letter_cp(unsigned cp) {
  return (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z') ||
         (cp >= 0xC0 && cp <= 0x1EFF && cp != 0xD7 && cp != 0xF7);
}

inline bool is_lower_cp(unsigned cp) {
  if (cp >= 'a' && cp <= 'z') return true;
  if (cp >= 0xE0 && cp <= 0xFE && cp != 0xF7) return true;
  if (cp == 0x103 || cp == 0x111 || cp == 0x129 || cp == 0x169 || cp == 0x1A1 || cp == 0x1B0) return true;
  if (cp >= 0x1EA1 && cp <= 0x1EF9 && (cp & 1) == 1) return true;
  return false;
}

/* Fold Vietnamese accented letters to ASCII base letters (TextKit.Fold + OcrFuzzyDeduplicator). */
inline unsigned vi_base_cp(unsigned cp) {
  if (cp >= 'A' && cp <= 'Z') return cp + 32;
  switch (cp) {
    case 0xC0: case 0xC1: case 0xC2: case 0xC3: case 0xE0: case 0xE1: case 0xE2: case 0xE3:
    case 0x102: case 0x103:
      return 'a';
    case 0xC8: case 0xC9: case 0xCA: case 0xE8: case 0xE9: case 0xEA:
      return 'e';
    case 0xCC: case 0xCD: case 0xEC: case 0xED: case 0x128: case 0x129:
      return 'i';
    case 0xD2: case 0xD3: case 0xD4: case 0xD5: case 0xF2: case 0xF3: case 0xF4: case 0xF5:
    case 0x1A0: case 0x1A1:
      return 'o';
    case 0xD9: case 0xDA: case 0xF9: case 0xFA: case 0x168: case 0x169: case 0x1AF: case 0x1B0:
      return 'u';
    case 0xDD: case 0xFD:
      return 'y';
    case 0x110: case 0x111:
      return 'd';
    default: break;
  }
  if (cp >= 0x1EA0 && cp <= 0x1EB7) return 'a';
  if (cp >= 0x1EB8 && cp <= 0x1EC7) return 'e';
  if (cp >= 0x1EC8 && cp <= 0x1ECB) return 'i';
  if (cp >= 0x1ECC && cp <= 0x1EE3) return 'o';
  if (cp >= 0x1EE4 && cp <= 0x1EF1) return 'u';
  if (cp >= 0x1EF2 && cp <= 0x1EF9) return 'y';
  return cp;
}

inline std::string collapse_spaces(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  bool sp = true;
  for (char c : s) {
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
      if (!sp) { out += ' '; sp = true; }
    } else {
      out += c;
      sp = false;
    }
  }
  if (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

/* LineHygiene.IsStray / LooksHalfDrawn / WithoutStray / LooksLikeSign */
inline bool is_stray_cp(unsigned cp) {
  if (cp < 0x80) {
    const char* stray = "<>{}|\\^~`=_#@*";
    return strchr(stray, (int)cp) != nullptr;
  }
  if (cp == 0x2022 || cp == 0xB7 || cp == 0x25E6 || cp == 0x25AA || cp == 0x25A0 ||
      cp == 0x25A1 || cp == 0x25CF || cp == 0x25CB || cp == 0x25C6 || cp == 0x25C7 ||
      cp == 0xA4 || cp == 0xA6 || cp == 0xA7 || cp == 0xA8 || cp == 0xAC || cp == 0xA9 ||
      cp == 0xAE || cp == 0xB0 || cp == 0xB1 || cp == 0xB6 || cp == 0xD7 || cp == 0xF7) {
    return true;
  }
  return false;
}

inline bool looks_half_drawn(const std::string& text) {
  int stray = 0, words = 0;
  bool in_w = false;
  for (size_t i = 0; i < text.size();) {
    unsigned cp = next_cp(text, i);
    if (is_stray_cp(cp)) stray++;
    if (is_letter_cp(cp)) { if (!in_w) { in_w = true; words++; } }
    else if (cp == ' ' || cp == '\n' || cp == '\t') in_w = false;
  }
  if (stray >= 2) return true;
  if (stray >= 1 && words <= 4) return true;
  return false;
}

inline std::string without_stray(const std::string& text) {
  std::string out;
  out.reserve(text.size());
  for (size_t i = 0; i < text.size();) {
    size_t s0 = i;
    unsigned cp = next_cp(text, i);
    if (!is_stray_cp(cp)) out.append(text, s0, i - s0);
  }
  return collapse_spaces(out);
}

/* LineHygiene.LooksLikeSign: ALL-CAPS 1-3 word HUD labels like "NGỒI", "MỞ", "CHỌN". */
inline bool looks_like_sign(const std::string& text) {
  if (text.empty() || text.find('!') != std::string::npos || text.find('?') != std::string::npos)
    return false;
  int letters = 0, lowers = 0, words = 0;
  bool in_w = false;
  for (size_t i = 0; i < text.size();) {
    unsigned cp = next_cp(text, i);
    if (is_letter_cp(cp)) {
      letters++;
      if (is_lower_cp(cp)) lowers++;
      if (!in_w) { in_w = true; words++; }
    } else if (cp == ' ' || cp == '\n' || cp == '\t') {
      in_w = false;
    }
  }
  if (letters == 0 || (double)lowers > (double)letters * 0.2) return false;
  return words > 0 && words <= 3;
}

inline bool ends_sentence(const std::string& s) {
  size_t end = s.size();
  while (end > 0 && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\n' ||
                     s[end - 1] == '"' || s[end - 1] == '\'' || s[end - 1] == ')' || s[end - 1] == ']'))
    end--;
  if (end == 0) return false;
  char last = s[end - 1];
  if (last == '.' || last == '!' || last == '?') return true;
  /* UTF-8 ellipsis '…' (E2 80 A6) or right quotes '”' (E2 80 9D) */
  if (end >= 3 && (unsigned char)s[end - 3] == 0xE2 && (unsigned char)s[end - 2] == 0x80 &&
      ((unsigned char)s[end - 1] == 0xA6 || (unsigned char)s[end - 1] == 0x9D))
    return true;
  return false;
}

inline int count_letter_words(const std::string& s) {
  int words = 0;
  bool in_w = false, has_l = false;
  for (size_t i = 0; i < s.size();) {
    unsigned cp = next_cp(s, i);
    if (cp == ' ' || cp == '\t' || cp == '\n') {
      if (in_w && has_l) words++;
      in_w = false; has_l = false;
    } else {
      in_w = true;
      if (is_letter_cp(cp)) has_l = true;
    }
  }
  if (in_w && has_l) words++;
  return words;
}

/* "..o": the first letter of a line that is still being drawn. Capital and
 * accented letters stay, since "I..." and "Ừ." are whole replies. */
inline bool is_lone_letter(const std::string& s) {
  int count = 0;
  bool plain = false;
  for (size_t i = 0; i < s.size();) {
    const unsigned cp = next_cp(s, i);
    if (!is_letter_cp(cp) && !(cp >= '0' && cp <= '9')) continue;
    if (++count > 1) return false;
    plain = cp < 0x80 && !(cp >= 'A' && cp <= 'Z');
  }
  return count == 1 && plain;
}

/* Normalized comparison key: lowercase folded alphanumeric (matches OcrFuzzyDeduplicator.Normalize). */
inline std::string fuzzy_norm(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size();) {
    unsigned cp = vi_base_cp(next_cp(s, i));
    if (cp == '!' || cp == '1' || cp == 'i' || cp == 'l' || cp == '|') { out += 'i'; continue; }
    if (cp == '0' || cp == 'o') { out += 'o'; continue; }
    if (cp == 'u' || cp == 'v') { out += 'u'; continue; }
    if ((cp >= 'a' && cp <= 'z') || (cp >= '0' && cp <= '9')) out += (char)cp;
  }
  return out;
}

inline std::string key_alnum(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size();) {
    unsigned cp = vi_base_cp(next_cp(s, i));
    if ((cp >= 'a' && cp <= 'z') || (cp >= '0' && cp <= '9')) out += (char)cp;
  }
  return out;
}

/* OCR reads the dots of "hungry..." as "hungry..o" or "hungry.o" from one frame
 * to the next. Put the ellipsis back so the line keeps one key and translates well. */
inline std::string mend_ellipsis(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  int letters = 0;
  for (size_t i = 0; i < s.size();) {
    if (s[i] == '.' && letters >= 3) {
      size_t end = i;
      while (end < s.size() && strchr(".oO0", s[end])) ++end;
      const bool closes = end == s.size() || strchr(" \t\n\"'!?)", s[end]);
      if (closes && end - i >= 2) {
        out += "...";
        i = end;
        letters = 0;
        continue;
      }
    }
    const size_t start = i;
    letters = is_letter_cp(next_cp(s, i)) ? letters + 1 : 0;
    out.append(s, start, i - start);
  }
  return out;
}

inline int edit_distance(const std::string& a, const std::string& b, int limit) {
  if (std::abs((int)a.size() - (int)b.size()) > limit) return limit + 1;
  std::vector<int> row(b.size() + 1);
  for (size_t j = 0; j <= b.size(); ++j) row[j] = (int)j;
  for (size_t i = 1; i <= a.size(); ++i) {
    int diag = row[0], best = row[0] = (int)i;
    for (size_t j = 1; j <= b.size(); ++j) {
      const int keep = diag + (a[i - 1] != b[j - 1]);
      diag = row[j];
      row[j] = std::min({keep, row[j] + 1, row[j - 1] + 1});
      best = std::min(best, row[j]);
    }
    if (best > limit) return limit + 1;
  }
  return row[b.size()];
}

struct Words {
  std::vector<std::string> keys;    // folded letters and digits
  std::vector<size_t> starts;
};

inline Words split_words(const std::string& line) {
  Words w;
  for (size_t i = 0; i < line.size();) {
    const size_t end = line.find(' ', i);
    std::string key = key_alnum(line.substr(i, end - i));
    if (!key.empty()) {
      w.keys.push_back(std::move(key));
      w.starts.push_back(i);
    }
    if (end == std::string::npos) break;
    i = end + 1;
  }
  return w;
}

/* Letters OCR confuses. Short words and numbers must match: "trái"/"phải",
 * "can"/"can't" and "10"/"16" change the meaning, "yourheads"/"yourhead" does not. */
inline int word_errors(const std::string& a, const std::string& b) {
  if (a == b) return 0;
  auto digit = [](char c) { return c >= '0' && c <= '9'; };
  const bool numeric = std::all_of(a.begin(), a.end(), digit) || std::all_of(b.begin(), b.end(), digit);
  if (numeric) return -1;
  const std::string x = fuzzy_norm(a), y = fuzzy_norm(b);
  if (x == y) return 0;
  const size_t len = std::min(x.size(), y.size());
  const int limit = len >= 8 && x[0] == y[0] ? 2 : len >= 5 ? 1 : 0;
  const int d = limit ? edit_distance(x, y, limit) : 1;
  return d <= limit ? d : -1;
}

/* The same subtitle, still on screen, read slightly differently. */
inline bool same_line(const std::vector<std::string>& a, const std::vector<std::string>& b) {
  if (a.empty() || b.empty()) return false;
  if (a.size() == b.size()) {
    int errors = 0;
    size_t length = 0;
    for (size_t i = 0; i < a.size(); ++i) {
      const int e = word_errors(a[i], b[i]);
      if (e < 0) return false;
      errors += e;
      length += a[i].size();
    }
    return errors <= std::clamp((int)length / 16, 1, 4);
  }
  // A lost or invented space: compare without spaces, but never swallow words
  // appended to the line.
  std::string x, y;
  for (auto& k : a) x += fuzzy_norm(k);
  for (auto& k : b) y += fuzzy_norm(k);
  if (x == y) return true;
  const size_t len = std::min(x.size(), y.size());
  return len >= 16 && x.compare(0, len, y, 0, len) && edit_distance(x, y, 1) <= 1;
}

// Only trim a contiguous run of whole words from the last visible subtitle.
// Fuzzy prefix scores swallow short additions like "đi!" after a long line.
struct RollingMemory {
  struct Seen { std::vector<std::string> keys; double at; };
  std::vector<std::string> previous;
  std::vector<Seen> replaced;  // long lines that were on screen a moment ago
  double visible_at = 0;

  std::string extract_new(const std::string& text, double now) {
    const auto line = collapse_spaces(text);
    auto [keys, starts] = split_words(line);
    if (keys.empty()) return {};
    if (now - visible_at > 3000) previous.clear();
    const double last_visible = visible_at;
    visible_at = now;
    if (same_line(previous, keys)) return {};
    auto same = [](const std::string& a, const std::string& b) { return word_errors(a, b) >= 0; };
    // During a fade the last row can vanish for a frame and then reappear.
    // Preserve the longer history so neither the prefix nor its tail replays.
    if (keys.size() < previous.size() && keys.size() >= 2 &&
        std::equal(keys.begin(), keys.end(), previous.begin(), same) && !ends_sentence(line))
      return {};
    // A bad frame was taken for a new line, and now the real one is back.
    for (auto& old : replaced) {
      if (now - old.at > 2000 || !same_line(old.keys, keys)) continue;
      std::swap(old.keys, previous);
      old.at = last_visible;
      return {};
    }
    size_t overlap = std::min(previous.size(), keys.size());
    while (overlap) {
      // A single common word between different sentences is not a rolling line.
      if (overlap == 1 && previous.size() > 1) { overlap = 0; break; }
      if (std::equal(previous.end() - overlap, previous.end(), keys.begin(), same)) break;
      --overlap;
    }
    // Only the tail is readable for now: remember the whole line.
    if (overlap == keys.size()) return {};
    if (previous.size() >= 4) {
      replaced.insert(replaced.begin(), Seen{std::move(previous), last_visible});
      if (replaced.size() > 3) replaced.pop_back();
    }
    previous = std::move(keys);
    return overlap ? line.substr(starts[overlap]) : line;
  }
};

/* The last picture of a closed game stays in the capture buffer. Reading it
 * when a game starts would speak a line from the previous session, so wait for
 * the start to settle and then for pictures that really move. */
struct LiveGate {
  static constexpr double settle_ms = 5000;
  static constexpr uint64_t fresh_frames = 3;
  double since = 0;
  uint64_t first = 0;
  bool counting = false, live = false;

  void reset(double now) { *this = {}; since = now; }
  bool settled(double now) const { return now - since >= settle_ms; }
  // Call after each grab. True once enough new pictures have arrived.
  bool feed(uint64_t frame) {
    if (!counting) { counting = true; first = frame; }
    if (frame - first >= fresh_frames) live = true;
    return live;
  }
};

/* Last check before the voice. The trackers above forget everything when a
 * region or profile changes, and two regions may cover the same line. Short
 * replies such as "No." are often said twice for real, so they always pass. */
struct SpokenGuard {
  static constexpr double window_ms = 20000;
  struct Said { std::vector<std::string> keys; double at; };
  std::vector<Said> said;

  bool repeats(const std::string& text, double now) {
    auto keys = split_words(collapse_spaces(text)).keys;
    if (keys.size() < 4) return false;
    said.erase(std::remove_if(said.begin(), said.end(),
                              [&](const Said& s) { return now - s.at > window_ms; }), said.end());
    for (auto& s : said) {
      if (!same_line(s.keys, keys)) continue;
      s.at = now;
      return true;
    }
    if (said.size() >= 16) said.erase(said.begin());
    said.push_back({std::move(keys), now});
    return false;
  }
};

enum class Sample { Read, Reuse, Wait };

inline Sample sample_action(bool have, bool same, bool busy, double age_ms, double cost_ms) {
  if (!have) return Sample::Read;
  if (same && age_ms < 600.0) return Sample::Reuse;
  // A changed picture must never advance stability with stale OCR text.
  // Moving scenery behind the subtitles changes every frame, so reading must
  // leave the game at least as much CPU time as it takes, voice or not.
  double interval = std::clamp(cost_ms * (busy ? 2.5 : 2.0), 100.0, 450.0);
  return age_ms < interval ? Sample::Wait : Sample::Read;
}

struct SubBox {
  int x = 0, y = 0, w = 0, h = 0;
};

struct Runtime {  // One independent tracker per OCR region.
  std::vector<uint8_t> last_sig;
  double last_ocr_at = 0;
  bool have_ocr = false;
  std::string last_ocr_text;
  float last_ocr_conf = 0;
  SubBox last_box;
  int half_drawn_count = 0;

  double ocr_cost_ms = 40;
  RollingMemory rolling;
  std::string cand_key, cand_orig;
  double cand_since = 0;
  float cand_conf = 0;
  bool spoken = false;

  struct Accepted { std::string text; float conf; };  // conf of the line itself

  std::vector<Accepted> process_observation(const std::string& seen, float conf,
                                            double now, int stable_ms) {
    const std::string orig = mend_ellipsis(seen);
    std::vector<Accepted> accepted;
    std::string key = key_alnum(orig);
    if (key != cand_key) {
      // Preserve a brief line displaced by a different one. Let unfinished
      // typewriter text grow until punctuation or a stable frame arrives.
      bool grows = !cand_key.empty() && key.size() > cand_key.size() &&
                   key.compare(0, cand_key.size(), cand_key) == 0;
      // One lone word that was never stable is mostly scenery: be strict.
      const float sure = count_letter_words(cand_orig) < 2 && !ends_sentence(cand_orig) ? .92f : .70f;
      if (!spoken && !grows && cand_conf >= sure && cand_key.size() >= 2)
        accepted.push_back({cand_orig, cand_conf});
      bool noise = spoken && !grows && !key.empty() &&
                   same_line(split_words(collapse_spaces(orig)).keys,
                             split_words(collapse_spaces(cand_orig)).keys);
      spoken = noise;
      cand_key = std::move(key);
      cand_orig = orig;
      cand_conf = conf;
      cand_since = now;
    } else if (!spoken) {
      if (conf >= cand_conf || ends_sentence(orig)) cand_orig = orig;
      cand_conf = std::max(cand_conf, conf);
    }
    if (cand_key.empty()) return accepted;
    if (!spoken) {
      int words = count_letter_words(cand_orig);
      bool complete = ends_sentence(cand_orig) && words > 0 &&
                      cand_conf >= (words >= 3 ? .90f : .95f);
      double wait = cand_conf >= .85f ? std::clamp(stable_ms, 0, 350)
                                     : std::clamp(stable_ms, 250, 350);
      if (complete || now - cand_since >= wait) {
        accepted.push_back({cand_orig, cand_conf});
        spoken = true;
      }
    } else {
      rolling.visible_at = now;
    }
    return accepted;
  }

  /* True while the line a translation came from is still being shown. */
  bool still_shows(const std::string& source) const {
    if (!spoken || cand_key.empty()) return false;
    const std::string key = key_alnum(source);
    return !key.empty() && (cand_key.find(key) != std::string::npos ||
                            same_line(split_words(collapse_spaces(source)).keys,
                                      split_words(collapse_spaces(cand_orig)).keys));
  }
};

}  // namespace tm_dialogue
