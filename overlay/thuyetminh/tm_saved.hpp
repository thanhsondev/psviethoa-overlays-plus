/* Machine translations kept for the next time a line appears, one small text
 * file per game: "original<TAB>translation". Works without a network.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "tm_sentences.hpp"
#include "tm_file.hpp"

#include <cstdio>
#include <cstring>
#include <list>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace tm_saved {

constexpr size_t max_lines = 8192;
constexpr float min_conf = .85f;   // less certain readings are shown but not kept
constexpr char file_head[] = "#tm-saved 3";

inline std::string one_line(std::string s) {
  for (char& c : s) if (c == '\t' || c == '\r' || c == '\n') c = ' ';
  return s;
}

/* Two readings of one line often differ in a comma or a space. Everything that
 * can change the meaning stays: words, digits, "?", signs, letter case. */
inline std::string key(const std::string& s) {
  auto digit = [&](size_t i) { return i < s.size() && s[i] >= '0' && s[i] <= '9'; };
  std::string out;
  bool gap = false, asks = false;
  auto put = [&](const char* p, size_t n) {
    if (gap && !out.empty()) out += ' ';
    gap = false;
    out.append(p, n);
  };
  for (size_t i = 0; i < s.size();) {
    const unsigned char c = (unsigned char)s[i];
    if (c >= 0x80) {
      size_t n = 1;
      while (i + n < s.size() && ((unsigned char)s[i + n] & 0xC0) == 0x80) ++n;
      if (n == 3 && c == 0xE2 && (unsigned char)s[i + 1] == 0x80) {
        const unsigned char last = (unsigned char)s[i + 2];
        if (last == 0x98 || last == 0x99) put("'", 1);   // curly apostrophes
        else gap = true;                                  // dashes, quotes, dots
      } else {
        put(s.data() + i, n);
      }
      i += n;
      continue;
    }
    const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    const bool inside = i && digit(i - 1) && digit(i + 1) && strchr(".,:/", c);
    const bool minus = c == '-' && digit(i + 1) && (!i || s[i - 1] == ' ');
    if (letter || digit(i) || inside || minus || strchr("'$%+#&", c)) put(s.data() + i, 1);
    else gap = true;
    if (c == '?') asks = true;
    else if (letter || digit(i)) asks = false;
    ++i;
  }
  if (asks && !out.empty()) out += " ?";
  return out;
}

/* A translation equal to its original says nothing the game does not show. */
inline bool says_nothing_new(const std::string& src, const std::string& vi) {
  return key(src) == key(vi);
}

/* One word in capitals without an end mark is a logo or a sign on the screen
 * ("REMASTERED"). The model makes nonsense of it; dialogue has a full stop. */
inline bool is_logo(const std::string& s) {
  for (char c : s) if (c < 'A' || c > 'Z') return false;
  return s.size() >= 4;
}

inline bool worth_keeping(const std::string& src, const std::string& vi) {
  if (src.empty() || vi.empty() || src.size() > 512 || vi.size() > 2048) return false;
  int run = 0, best = 0;
  for (unsigned char c : src) {
    run = (c >= 0x80 || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) ? run + 1 : 0;
    if (run > best) best = run;
  }
  return best >= 2 && !is_logo(src) && !says_nothing_new(src, vi);
}

class Store {
  struct Line { std::string key, src, vi; };
  std::list<Line> lines_;   // oldest first
  std::unordered_map<std::string_view, std::list<Line>::iterator> index_;

  void drop(std::list<Line>::iterator it) {
    index_.erase(it->key);
    lines_.erase(it);
  }

 public:
  Store() = default;
  Store(Store&&) = default;   // list nodes keep their address when moved
  Store& operator=(Store&&) = default;
  Store(const Store&) = delete;
  Store& operator=(const Store&) = delete;

  size_t size() const { return lines_.size(); }
  void clear() { index_.clear(); lines_.clear(); }

  const std::string* find(const std::string& src) const {
    auto it = index_.find(key(src));
    return it == index_.end() ? nullptr : &it->second->vi;
  }

  // The newest translation of a line wins. When full, the oldest line goes.
  bool add(const std::string& src, const std::string& vi) {
    if (!worth_keeping(src, vi)) return false;
    Line line{key(src), one_line(src), one_line(vi)};
    auto known = index_.find(line.key);
    if (known != index_.end()) drop(known->second);
    else if (lines_.size() >= max_lines) drop(lines_.begin());
    lines_.push_back(std::move(line));
    index_.emplace(lines_.back().key, std::prev(lines_.end()));
    return true;
  }

  struct Loaded {
    int read = 0;
    bool current = false;   // written by this version
  };

  Loaded load(const std::string& path) {
    clear();
    Loaded result;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) { result.current = true; return result; }
    char line[4096];
    bool first = true, skip = false;
    while (fgets(line, sizeof line, f)) {
      const size_t n = strlen(line);
      const bool whole = n && line[n - 1] == '\n';
      const bool part = skip;       // rest of a line that did not fit
      skip = !whole && n + 1 == sizeof line;
      if (part || skip) continue;
      line[strcspn(line, "\r\n")] = 0;
      if (std::exchange(first, false) && !strcmp(line, file_head)) { result.current = true; continue; }
      char* tab = strchr(line, '\t');
      if (!tab || tab == line) continue;
      *tab++ = 0;
      ++result.read;
      /* Older versions translated several sentences at once and lost some. */
      if (!result.current && tm_sentences::sentences(line).size() > 1) continue;
      add(line, tab);
    }
    fclose(f);
    return result;
  }

  bool save(const std::string& path) const {
    std::string all = std::string(file_head) + "\n";
    for (const Line& line : lines_) all += line.src + "\t" + line.vi + "\n";
    return tm_replace_file(path, all);
  }

  // Load a file and rewrite it once when it is from an older version or holds
  // lines that are no longer kept. Returns how many lines were dropped.
  int load_clean(const std::string& path) {
    const Loaded found = load(path);
    const int dropped = found.read - (int)size();
    if (!found.current || dropped > 0) save(path);
    return dropped;
  }
};

// One line per translation, so a new one never rewrites the file.
inline bool append(const std::string& path, const std::string& src, const std::string& vi) {
  FILE* f = fopen(path.c_str(), "ab");
  if (!f) return false;
  fseek(f, 0, SEEK_END);
  bool ok = ftell(f) > 0 || fprintf(f, "%s\n", file_head) > 0;
  ok = ok && fprintf(f, "%s\t%s\n", one_line(src).c_str(), one_line(vi).c_str()) > 0;
  return fclose(f) == 0 && ok;
}

}  // namespace tm_saved
