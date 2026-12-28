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

/* One word of a line was read differently: another line, or the eyes? "It's" and
 * "W's": only one of them is a word, so it is the same line (1). "He" and "She"
 * are both words, so somebody says something else (-1). 0: cannot tell. */
inline int odd_word(const std::vector<std::string>& line, size_t at, const std::string& other) {
  static const char* sure[] = {"the", "you", "not", "of", "and", "is", "it", "that", "in", "for", "we", "he", "she", "was", "are",
                               "have", "with", "this", "what", "they", "his", "her", "your", "my", "will", "but", "from", "its",
                               "im", "were", "has", "had"};
  static const char* also[] = {
      "a", "i", "to", "do", "an", "so", "no", "can", "me", "be", "at", "on", "by", "or", "if", "as", "up", "us", "go", "all",
      "one", "out", "who", "how", "now", "get", "got", "too", "see", "say", "him", "our", "any", "did", "may", "let", "old",
      "new", "way", "two", "day", "man", "men", "here", "then", "them", "than", "when", "come", "back", "time", "good", "just",
      "know", "like", "make", "over", "only", "such", "take", "well", "want", "very", "even", "down", "look", "tell", "some",
      "into", "been", "each", "more", "much", "must", "said", "same", "find", "give", "keep", "last", "left", "long", "need",
      "once", "open", "part", "seem", "show", "side", "sure", "turn", "wait", "went", "work", "gone", "home", "life", "stay",
      "talk", "true", "dead", "kill", "king", "lord", "why", "yes", "yet", "off", "own", "put", "ran", "run", "sit", "son",
      "try", "use", "war", "there", "where", "their", "these", "those", "never", "ever", "am", "ill", "ive", "id", "youd", "hed", "wed", "hes", "shes", "lets", "cant", "dont", "wont",
      "isnt", "aint", "nor", "ago", "ask", "bad", "big", "boy", "die", "end", "eye", "far", "few", "god", "gods", "help",
      "hold", "hope", "kind", "land", "late", "live", "lost", "love", "mind", "move", "name", "next", "nor", "play", "read",
      "rest", "road", "safe", "save", "stop", "that", "town", "till", "upon", "wall", "ways", "week", "wish", "word", "year"};
  auto in = [](const auto& list, const std::string& w) {
    return std::any_of(std::begin(list), std::end(list), [&](const char* k) { return w == k; });
  };
  auto known = [&](const std::string& w) { return in(sure, w) || in(also, w); };
  auto digit = [](const std::string& w) { return std::any_of(w.begin(), w.end(), [](char c) { return c >= '0' && c <= '9'; }); };
  const std::string& word = line[at];
  if (digit(word) || digit(other)) return 0;
  if (known(word) && known(other)) return -1;
  if (line.size() < 5 || word.size() > 4 || other.size() > 4 || known(word) == known(other)) return 0;
  for (size_t i = 0; i < line.size(); ++i) if (i != at && in(sure, line[i])) return 1;
  return 0;
}

/* The same subtitle, still on screen, read slightly differently. In a long line
 * one short word may be a letter off as well: "It's" is read as "If's". */
inline bool same_line(const std::vector<std::string>& a, const std::vector<std::string>& b) {
  if (a.empty() || b.empty()) return false;
  auto digits = [](const std::vector<std::string>& v) {
    std::string o;
    for (auto& k : v) for (char c : k) if (c >= '0' && c <= '9') o += c;
    return o;
  };
  /* "can" and "can't" are one letter apart as well. */
  auto denials = [](const std::vector<std::string>& v) {
    static const char* no[] = {"no", "not", "never", "cannot", "cant", "dont", "wont", "isnt", "aint", "arent", "didnt", "doesnt",
                               "wasnt", "werent", "couldnt", "wouldnt", "shouldnt", "hasnt", "havent", "hadnt"};
    return std::count_if(v.begin(), v.end(), [](const std::string& k) {
      return std::any_of(std::begin(no), std::end(no), [&](const char* n) { return k == n; });
    });
  };
  if (a.size() == b.size()) {
    int errors = 0, odd = 0;
    size_t odd_at = 0;
    size_t length = 0;
    for (size_t i = 0; i < a.size(); ++i) {
      const int e = word_errors(a[i], b[i]);
      if (e < 0) { ++odd; odd_at = i; }
      errors += std::max(e, 0);
      length += a[i].size();
    }
    if (!odd) return errors <= std::clamp((int)length / 16, 1, 4);
    if (const int same = odd == 1 ? odd_word(a, odd_at, b[odd_at]) : 0; same && (same < 0 || !errors)) return same > 0;
  }
  // Compare without spaces: one may be lost or invented. Words appended to the
  // line are never swallowed, and numbers must agree.
  std::string x, y;
  for (auto& k : a) x += fuzzy_norm(k);
  for (auto& k : b) y += fuzzy_norm(k);
  if (x == y) return true;
  const size_t len = std::min(x.size(), y.size()), most = std::max(x.size(), y.size());
  if (len < 16 || most - len > 1 || !x.compare(0, len, y, 0, len) || digits(a) != digits(b) ||
      denials(a) != denials(b)) return false;
  const int limit = len >= 48 ? 2 : 1;
  return edit_distance(x, y, limit) <= limit;
}

/* The voice is for what people say. A name, a button or a setting has no full
 * stop and is one word, all capitals or Written Like This. */
inline bool looks_like_label(const std::string& text) {
  static const char* small[] = {"a", "an", "and", "at", "by", "for", "from", "in", "of", "on", "or", "the", "to", "vs", "with"};
  const std::string line = collapse_spaces(text);
  if (line.empty() || ends_sentence(line) || strchr(",;:-\"", line.back())) return false;
  int words = 0, big = 0, rest = 0, letters = 0, capitals = 0;
  for (size_t i = 0; i < line.size();) {
    size_t end = line.find(' ', i);
    if (end == std::string::npos) end = line.size();
    const std::string w = line.substr(i, end - i);
    i = end + 1;
    size_t k = 0;
    while (k < w.size() && !((unsigned char)w[k] >= 0x80 || isalpha((unsigned char)w[k]))) ++k;
    if (k == w.size()) continue;
    if ((unsigned char)w[k] >= 0x80) { ++words; ++rest; continue; }
    for (char c : w) { letters += isalpha((unsigned char)c) != 0; capitals += c >= 'A' && c <= 'Z'; }
    ++words;
    if (w[k] >= 'A' && w[k] <= 'Z') ++big;
    else if (std::none_of(std::begin(small), std::end(small), [&](const char* s) { return w == s; })) ++rest;
  }
  if (words <= 1) return true;
  if (letters && capitals * 10 >= letters * 9) return words <= 6;
  return !rest && big >= 2;
}

/* Where the subtitles of this game stand. A line in the usual place needs no
 * look at the rest of the screen, which takes a third of a second and more. */
class Home {
 public:
  template <class Box>
  bool knows(const Box& b, double now) const {
    int like = 0;
    for (const Seen& s : seen_) like += near(s, b);
    return like >= 2 && now - at_ < 45000;
  }
  template <class Box>
  void add(const Box& b, double now) {
    seen_.push_back({b.x + b.w / 2, b.y + b.h, b.h / std::max(1, b.rows)});
    if (seen_.size() > 12) seen_.erase(seen_.begin());
    at_ = now;
  }
  void clear() { seen_.clear(); at_ = -1e9; }

 private:
  struct Seen { int mid, bottom, row; };
  template <class Box>
  static bool near(const Seen& s, const Box& b) {
    const int row = b.h / std::max(1, b.rows);
    return std::abs(s.mid - b.x - b.w / 2) < 16 && std::abs(s.bottom - b.y - b.h) < 12 && std::abs(s.row - row) < 9;
  }
  std::vector<Seen> seen_;
  double at_ = -1e9;
};

// Only trim a contiguous run of whole words from the last visible subtitle.
// Fuzzy prefix scores swallow short additions like "đi!" after a long line.
struct RollingMemory {
  struct Seen { std::vector<std::string> keys; double at; };
  std::vector<std::string> previous;
  std::vector<Seen> replaced;  // long lines that were on screen a moment ago
  double visible_at = 0;
  int misses = 3;              // looks at the screen since then that did not find it

  std::string extract_new(const std::string& text, double now) {
    const auto line = collapse_spaces(text);
    auto [keys, starts] = split_words(line);
    if (keys.empty()) return {};
    /* Time alone proves nothing: a busy console may not have looked at all. */
    if (now - visible_at > 3000 && misses >= 3) previous.clear();
    misses = 0;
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
 * region or profile changes, and two regions may cover the same line. A paused
 * game shows its line for minutes; until somebody says something else it is not
 * said again. One word such as "No." is often said twice for real and passes. */
struct SpokenGuard {
  static constexpr double window_ms = 60000, last_ms = 120000, short_ms = 8000;
  struct Said { std::vector<std::string> keys; double at; };
  std::vector<Said> said;

  bool repeats(const std::string& text, double now) {
    auto keys = split_words(collapse_spaces(text)).keys;
    if (keys.size() < 2) return false;
    for (size_t i = 0; i < said.size(); ++i) {
      const bool last = i + 1 == said.size();
      const double limit = keys.size() < 4 ? (last ? short_ms : 0) : last ? last_ms : window_ms;
      if (now - said[i].at > limit || !same_line(said[i].keys, keys)) continue;
      said[i].at = now;
      return true;
    }
    if (said.size() >= 16) said.erase(said.begin());
    said.push_back({std::move(keys), now});
    return false;
  }
};

/* A line that comes back a letter different needs no second translation. The
 * better reading wins: after "itcher Senses" the real words are translated. */
template <class Result>
class Recall {
 public:
  const Result* find(const std::string& text, float conf, double now) {
    const auto keys = split_words(collapse_spaces(text)).keys;
    if (keys.size() < 3) return nullptr;
    for (auto& e : list_) {
      if (now - e.at > 60000 || e.conf + .02f < conf || !same_line(e.keys, keys)) continue;
      e.at = now;
      return &e.result;
    }
    return nullptr;
  }
  void add(const std::string& text, float conf, double now, const Result& r) {
    if (list_.size() >= 12) list_.erase(list_.begin());
    list_.push_back({split_words(collapse_spaces(text)).keys, conf, now, r});
  }
  void clear() { list_.clear(); }

 private:
  struct Entry { std::vector<std::string> keys; float conf; double at; Result result; };
  std::vector<Entry> list_;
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
  int x = 0, y = 0, w = 0, h = 0, rows = 1;
};

/* What is read for a region. A subtitle often sticks out of it: half letters
 * give nonsense, so the window grows until the line is complete, with room for
 * one more row. Only lines that belong to the region are used. */
class Window {
 public:
  SubBox of(const SubBox& region) const {
    const int x0 = std::max(0, region.x - side_), y0 = std::max(0, region.y - top_);
    return {x0, y0, std::min(k_w, region.x + region.w + side_) - x0, std::min(k_h, region.y + region.h + bottom_) - y0};
  }

  /* `lines` in pixels of the screen, all that were found in the window. */
  static std::vector<bool> belong(const SubBox& region, const std::vector<SubBox>& lines) {
    std::vector<bool> in(lines.size());
    for (size_t i = 0; i < lines.size(); ++i) {
      const SubBox& l = lines[i];
      in[i] = common(l.y, l.h, region.y, region.h) * 100 >= l.h * 45 &&
              common(l.x, l.w, region.x, region.w) * 100 >= std::min(l.w, region.w) * 45;
    }
    for (bool more = true; more;) {
      more = false;
      for (size_t i = 0; i < lines.size(); ++i) {
        if (in[i]) continue;
        for (size_t k = 0; k < lines.size() && !in[i]; ++k) if (in[k] && joined(lines[i], lines[k])) in[i] = more = true;
      }
    }
    return in;
  }

  /* Answers to choose from often stand right beside the subtitle. When a line
   * is in the middle of the screen, rows that are not belong to something else,
   * unless both begin at the same edge like one paragraph. */
  static void only_middle(const std::vector<SubBox>& lines, std::vector<bool>& in) {
    std::vector<SubBox> row(lines.size());
    std::vector<bool> mid(lines.size());
    bool any = false;
    for (size_t i = 0; i < lines.size(); ++i) {
      if (!in[i]) continue;
      int x0 = lines[i].x, x1 = x0 + lines[i].w;      // a row may be found in pieces
      for (size_t k = 0; k < lines.size(); ++k)
        if (in[k] && common(lines[i].y, lines[i].h, lines[k].y, lines[k].h) * 2 > std::min(lines[i].h, lines[k].h)) {
          x0 = std::min(x0, lines[k].x);
          x1 = std::max(x1, lines[k].x + lines[k].w);
        }
      row[i] = {x0, lines[i].y, x1 - x0, lines[i].h};
      mid[i] = std::abs(x0 + x1 - k_w) < 56;
      any |= mid[i];
    }
    if (!any) return;
    for (size_t i = 0; i < lines.size(); ++i)
      for (size_t k = 0; k < lines.size(); ++k)
        if (in[i] && in[k] && mid[i] && !mid[k] && std::abs(row[i].x - row[k].x) < lines[i].h / 2) return;
    for (size_t i = 0; i < lines.size(); ++i) if (in[i] && !mid[i]) in[i] = false;
  }

  /* Hints for the buttons stand at the right, level with the subtitles. A row
   * that begins right of the middle is not what somebody says. */
  static void not_right(const SubBox& region, const std::vector<SubBox>& lines, std::vector<bool>& in) {
    if (region.x > k_w / 2 - 200 || region.x + region.w < k_w / 2 + 200) return;   // put there on purpose
    std::vector<bool> right(lines.size());
    for (size_t i = 0; i < lines.size(); ++i) {
      int x0 = lines[i].x;
      for (size_t k = 0; k < lines.size(); ++k)
        if (common(lines[i].y, lines[i].h, lines[k].y, lines[k].h) * 2 > std::min(lines[i].h, lines[k].h) && lines[k].x < x0 &&
            joined(lines[i], lines[k])) x0 = lines[k].x;
      right[i] = x0 > k_w / 2 + 80;
    }
    for (size_t i = 0; i < lines.size(); ++i) if (right[i]) in[i] = false;
  }

  /* True: the window was too small, read again before anything is believed. */
  bool grow(const SubBox& region, const std::vector<SubBox>& lines, const std::vector<bool>& in) {
    const SubBox w = of(region);
    int top = top_, bottom = bottom_, side = side_;
    for (size_t i = 0; i < lines.size(); ++i) {
      if (!in[i]) continue;
      const SubBox& l = lines[i];
      const int row = std::clamp(l.h, 24, 80);
      if (l.y <= w.y + 3) top = std::max(top, top_ + 64);
      else if (l.y - row < w.y) top = std::max(top, region.y - (l.y - row - 12));
      if (l.y + l.h >= w.y + w.h - 3) bottom = std::max(bottom, bottom_ + 64);
      else if (l.y + l.h + row > w.y + w.h) bottom = std::max(bottom, l.y + l.h + row + 12 - region.y - region.h);
      if (l.x <= w.x + 6 || l.x + l.w >= w.x + w.w - 6) side = k_w;
    }
    top = std::min(top, k_above);
    bottom = std::min(bottom, k_below);
    side = std::min(side, std::max({0, region.x - k_edge, k_w - k_edge - region.x - region.w}));
    if (top <= top_ && bottom <= bottom_ && side <= side_) return false;
    top_ = std::max(top, top_);
    bottom_ = std::max(bottom, bottom_);
    side_ = std::max(side, side_);
    const SubBox now = of(region);
    return now.x != w.x || now.y != w.y || now.w != w.w || now.h != w.h;
  }

  /* The window cannot grow any more and the letters are still cut. */
  bool cut(const SubBox& region, const SubBox& l) const {
    const SubBox w = of(region);
    return (w.y > 0 && l.y <= w.y + 1) || (w.y + w.h < k_h && l.y + l.h >= w.y + w.h - 1);
  }

 private:
  static constexpr int k_w = 1920, k_h = 1080, k_edge = 40, k_above = 170, k_below = 110;
  static int common(int a, int an, int b, int bn) { return std::max(0, std::min(a + an, b + bn) - std::max(a, b)); }
  static bool joined(const SubBox& a, const SubBox& b) {
    const int low = std::min(a.h, b.h), high = std::max(a.h, b.h);
    if (high * 10 > low * 15) return false;
    if (common(a.y, a.h, b.y, b.h) * 10 >= low * 6)      // the rest of the same row
      return std::max(a.x, b.x) - std::min(a.x + a.w, b.x + b.w) < low * 6 / 5;
    const int gap = std::max(a.y, b.y) - std::min(a.y + a.h, b.y + b.h);
    return gap < low * 7 / 10 && common(a.x, a.w, b.x, b.w) * 2 >= std::min(a.w, b.w) &&
           (std::abs(2 * a.x + a.w - 2 * b.x - b.w) < low * 3 || std::abs(a.x - b.x) * 10 < low * 7);
  }
  /* A little more than the region from the start: half a line may not even be
   * recognised as text. */
  int top_ = 28, bottom_ = 28, side_ = 0;
};

/* The letters of the line are where they were, whatever moves behind them. The
 * pictures are the 2x2 samples of the window that take_region_sig() makes. */
inline bool letters_stay(const std::vector<uint8_t>& was, const std::vector<uint8_t>& is, const SubBox& window, const SubBox& line) {
  const int sw = (window.w + 1) / 2, sh = (window.h + 1) / 2;
  if (was.size() != is.size() || was.size() != (size_t)sw * sh || line.w <= 0) return false;
  const int x0 = std::max(0, (line.x - window.x) / 2), x1 = std::min(sw, (line.x + line.w - window.x) / 2);
  const int y0 = std::max(0, (line.y - window.y) / 2), y1 = std::min(sh, (line.y + line.h - window.y) / 2);
  int bright = 0, kept = 0;
  for (int y = y0; y < y1; ++y)
    for (int x = x0; x < x1; ++x) {
      if (was[(size_t)y * sw + x] <= 195) continue;
      ++bright;
      kept += is[(size_t)y * sw + x] > 165;
    }
  const int area = std::max(0, x1 - x0) * std::max(0, y1 - y0);
  return bright >= 60 && bright * 25 >= area && bright * 100 <= area * 45 && kept * 100 >= bright * 93;
}

/* Finds the subtitles of a game for which nobody has drawn a region. They stand
 * in the middle of the lower half and change; a hint or a label does not. */
class Scout {
 public:
  static constexpr int x = 200, y = 580, w = 1520, h = 480;

  /* Only while the region itself has nothing to read. */
  bool due(double now, double last_text) {
    if (now - last_text < 1500 || now < next_) return false;
    next_ = now + (++tries_ < 200 ? 1100 : 2600);
    return true;
  }
  static bool place(const SubBox& b) {
    return b.h >= 18 && b.h <= 76 && b.w >= b.h * 4 && std::abs(2 * b.x + b.w - 1920) < 160;
  }
  bool sure(const SubBox& b, const std::string& text, float conf, double now) {
    const int words = count_letter_words(text), mid = b.y + b.h / 2;
    if (conf < .85f || words < 3) return false;
    const bool other = std::abs(mid - seen_y_) < 14 && now - seen_at_ < 12000 && key_alnum(text) != seen_;
    if (other || (words >= 4 && conf >= .9f && ends_sentence(text))) return true;
    if (std::abs(mid - seen_y_) >= 14 || now - seen_at_ >= 12000) { seen_ = key_alnum(text); seen_y_ = mid; }
    seen_at_ = now;
    return false;
  }
  /* A region of the usual size with this line in the middle. */
  static SubBox home(const SubBox& b) { return {320, std::clamp(b.y + b.h / 2 - 75, 0, 1080 - 150), 1280, 150}; }
  void reset() { *this = Scout(); }

 private:
  double next_ = 0, seen_at_ = -1e9;
  int tries_ = 0, seen_y_ = -100;
  std::string seen_;
};

struct Runtime {  // One independent tracker per OCR region.
  std::vector<uint8_t> last_sig;
  double last_ocr_at = 0;
  bool have_ocr = false;
  std::string last_ocr_text;
  float last_ocr_conf = 0;
  SubBox last_box;
  Window window;
  int half_drawn_count = 0;

  double ocr_cost_ms = 40;
  Home home;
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
    if (cand_key.empty()) { ++rolling.misses; return accepted; }
    if (!spoken) {
      ++rolling.misses;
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
      rolling.misses = 0;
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
