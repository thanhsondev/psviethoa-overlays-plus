/* PSVIETHOA Thuyet Minh PS5: Standalone Offline VietHoa (1:1 FrozenMemory Compare-Text)
 * + Local OPUS-MT English to Vietnamese.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "tm_translate.h"
#include "tm_service.h"
#include "tm_local_mt.h"
#include "tm_local_rules.hpp"
#include "tm_saved.hpp"
#include "tm_sentences.hpp"

#include <dirent.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#endif
#include <chrono>
#include <cstdint>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string_view>
#include <unordered_map>

namespace {

void ensure_directory(const char* path) {
#ifdef _WIN32
  _mkdir(path);
#else
  mkdir(path, 0777);
#endif
}

/* Console Translator TranslationMemory constants (1:1) */
constexpr int kMinimumFuzzyWords = 4;
constexpr double kMinimumSimilarity = 0.90;
constexpr int kConversationBehind = 3;
constexpr int kConversationAhead = 15;
constexpr double kConversationSimilarity = 0.75;
constexpr int kMaxFuzzyLen = 360;

double tr_now_ms() {
  using namespace std::chrono;
  return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

/* ================= UTF-8 & Vietnamese Detection ================= */

unsigned next_utf8(const std::string& s, size_t& i) {
  unsigned char c = (unsigned char)s[i];
  int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : 4;
  unsigned cp = n == 1 ? c : n == 2 ? (c & 0x1F) : n == 3 ? (c & 0x0F) : (c & 0x07);
  for (int k = 1; k < n && i + k < s.size(); k++)
    cp = (cp << 6) | ((unsigned char)s[i + k] & 0x3F);
  i += (size_t)n;
  return cp;
}

void append_utf8(std::string& out, unsigned cp) {
  if (cp < 0x80) {
    out += (char)cp;
  } else if (cp < 0x800) {
    out += (char)(0xC0 | (cp >> 6));
    out += (char)(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    out += (char)(0xE0 | (cp >> 12));
    out += (char)(0x80 | ((cp >> 6) & 0x3F));
    out += (char)(0x80 | (cp & 0x3F));
  } else {
    out += (char)(0xF0 | (cp >> 18));
    out += (char)(0x80 | ((cp >> 12) & 0x3F));
    out += (char)(0x80 | ((cp >> 6) & 0x3F));
    out += (char)(0x80 | (cp & 0x3F));
  }
}

bool is_vi_unique_cp(unsigned cp) {
  if (cp >= 0x1EA0 && cp <= 0x1EF9) return true;
  switch (cp) {
    case 0x0102: case 0x0103:
    case 0x0110: case 0x0111:
    case 0x0128: case 0x0129:
    case 0x0168: case 0x0169:
    case 0x01A0: case 0x01A1:
    case 0x01AF: case 0x01B0:
      return true;
    default:
      return false;
  }
}

bool is_latin_accented_cp(unsigned cp) {
  return (cp >= 0x00C0 && cp <= 0x00FF && cp != 0x00D7 && cp != 0x00F7);
}

unsigned fold_ascii_lower(unsigned cp) {
  if (cp >= 'A' && cp <= 'Z') return cp + 32;
  if (cp == 0x0110 || cp == 0x0111 || cp == 0x00D0 || cp == 0x00F0) return 'd'; /* Đ đ Ð ð */
  if (cp == 0x00DE || cp == 0x00FE) return 'p'; /* Old Norse Þ þ -> p */
  if (cp == 0x0102 || cp == 0x0103 || (cp >= 0x1EA0 && cp <= 0x1EB7) || (cp >= 0xC0 && cp <= 0xC5) || (cp >= 0xE0 && cp <= 0xE5)) return 'a';
  if ((cp >= 0x1EB8 && cp <= 0x1EC7) || (cp >= 0xC8 && cp <= 0xCB) || (cp >= 0xE8 && cp <= 0xEB)) return 'e';
  if (cp == 0x0128 || cp == 0x0129 || (cp >= 0x1EC8 && cp <= 0x1ECB) || (cp >= 0xCC && cp <= 0xCF) || (cp >= 0xEC && cp <= 0xEF)) return 'i';
  if (cp == 0x01A0 || cp == 0x01A1 || cp == 0x00D8 || cp == 0x00F8 || (cp >= 0x1ECC && cp <= 0x1EE3) || (cp >= 0xD2 && cp <= 0xD6) || (cp >= 0xF2 && cp <= 0xF6)) return 'o';
  if (cp == 0x0168 || cp == 0x0169 || cp == 0x01AF || cp == 0x01B0 || (cp >= 0x1EE4 && cp <= 0x1EF1) || (cp >= 0xD9 && cp <= 0xDC) || (cp >= 0xF9 && cp <= 0xFC)) return 'u';
  if ((cp >= 0x1EF2 && cp <= 0x1EF9) || cp == 0xDD || cp == 0xFD) return 'y';
  return cp;
}

std::string trim_str(const std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && (unsigned char)s[a] <= ' ') a++;
  while (b > a && (unsigned char)s[b - 1] <= ' ') b--;
  return s.substr(a, b - a);
}

std::string unescape_tsv(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); i++) {
    if (s[i] == '\\' && i + 1 < s.size()) {
      char nx = s[++i];
      if (nx == 'n') out += '\n';
      else if (nx == 't') out += '\t';
      else out += nx;
    } else {
      out += s[i];
    }
  }
  return out;
}

std::vector<std::string> split_char(const std::string& s, char sep) {
  std::vector<std::string> out;
  size_t p = 0;
  while (p <= s.size()) {
    size_t q = s.find(sep, p);
    if (q == std::string::npos) {
      out.push_back(s.substr(p));
      break;
    }
    out.push_back(s.substr(p, q - p));
    p = q + 1;
  }
  return out;
}

std::vector<std::string_view> split_sv_spaces(std::string_view sv) {
  std::vector<std::string_view> out;
  size_t p = 0;
  while (p < sv.size()) {
    while (p < sv.size() && sv[p] == ' ') p++;
    if (p >= sv.size()) break;
    size_t q = p;
    while (q < sv.size() && sv[q] != ' ') q++;
    out.push_back(sv.substr(p, q - p));
    p = q;
  }
  return out;
}

std::string json_escape(const std::string& s) {
  std::string o;
  o.reserve(s.size() + 16);
  for (unsigned char c : s) {
    switch (c) {
      case '"':  o += "\\\""; break;
      case '\\': o += "\\\\"; break;
      case '\n': o += "\\n"; break;
      case '\r': o += "\\r"; break;
      case '\t': o += "\\t"; break;
      default:
        if (c < 0x20) {
          char b[8];
          snprintf(b, sizeof b, "\\u%04x", c);
          o += b;
        } else {
          o += (char)c;
        }
    }
  }
  return o;
}

/* ================= 1:1 TranslationMemory Compare-Text Primitives ================= */

std::string ui_label_key(const std::string& src) {
  std::string k;
  k.reserve(src.size());
  for (size_t i = 0; i < src.size();) {
    unsigned cp = fold_ascii_lower(next_utf8(src, i));
    if ((cp >= 'a' && cp <= 'z') || (cp >= '0' && cp <= '9')) k += (char)cp;
    else if (cp == '+' && !k.empty()) k += '+';   /* "New Game+" is not "New Game" */
  }
  return k;
}

/* Exact 1:1 port of C# TranslationMemory.Key(text, keepingLabel) */
std::string tm_mem_key(const std::string& text, bool keep_label = false) {
  std::string lower;
  lower.reserve(text.size());
  for (size_t i = 0; i < text.size();) {
    unsigned raw_cp = next_utf8(text, i);
    if (raw_cp >= 0x0300 && raw_cp <= 0x036F) continue;
    if (raw_cp == 0x00C6 || raw_cp == 0x00E6) { lower += "ae"; continue; }
    if (raw_cp == 0x00DF) { lower += "ss"; continue; }
    unsigned cp = fold_ascii_lower(raw_cp);
    if (cp < 0x80) lower += (char)cp;
    else append_utf8(lower, cp);
  }
  if (!keep_label) {
    size_t colon = lower.find(':');
    if (colon != std::string::npos && colon <= 40) {
      int w = 0;
      bool in_w = false, punct = false;
      for (size_t i = 0; i < colon; i++) {
        char c = lower[i];
        if (c == '.' || c == '!' || c == '?') { punct = true; break; }
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') in_w = false;
        else if (!in_w) { in_w = true; w++; }
      }
      if (!punct && w <= 3) lower = lower.substr(colon + 1);
    }
  }
  std::string folded;
  folded.reserve(lower.size());
  for (char c : lower) {
    if (c == '1' || c == '|' || c == '!') folded += 'l';
    else if (c == '0') folded += 'o';
    else if (c == '5') folded += 's';
    else folded += c;
  }
  std::string rnm;
  rnm.reserve(folded.size());
  for (size_t i = 0; i < folded.size(); i++) {
    if (folded[i] == 'r' && i + 1 < folded.size() && folded[i + 1] == 'n') {
      rnm += 'm';
      i++;
    } else {
      rnm += folded[i];
    }
  }
  std::string out;
  out.reserve(rnm.size());
  bool sp = true;
  for (unsigned char c : rnm) {
    if (c >= 'a' && c <= 'z') {
      out += (char)c;
      sp = false;
    } else if (!sp) {
      out += ' ';
      sp = true;
    }
  }
  if (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

std::vector<std::string> tm_keys_of(const std::string& line) {
  std::vector<std::string> out;
  std::string k0 = tm_mem_key(line, false);
  if (!k0.empty()) out.push_back(k0);
  std::string k1 = tm_mem_key(line, true);
  if (!k1.empty() && k1 != k0) out.push_back(k1);
  return out;
}

int count_words_sv(std::string_view k) {
  if (k.empty()) return 0;
  int w = 1;
  for (char c : k) if (c == ' ') w++;
  return w;
}

void fill_hist27(std::string_view k, uint8_t out[27]) {
  memset(out, 0, 27);
  for (unsigned char c : k) {
    int idx = (c >= 'a' && c <= 'z') ? (c - 'a') : 26;
    if (out[idx] < 255) out[idx]++;
  }
}

int edit_dist_sv(std::string_view a, std::string_view b, int max_d = 999999) {
  int na = (int)a.size(), nb = (int)b.size();
  if (std::abs(na - nb) > max_d) return max_d + 1;
  int stack_row[512];
  std::vector<int> heap_row;
  int* row = (nb + 1 <= 512) ? stack_row : (heap_row.resize(nb + 1), heap_row.data());
  for (int j = 0; j <= nb; j++) row[j] = j;
  for (int i = 0; i < na; i++) {
    int prev = row[0];
    row[0] = i + 1;
    int rmin = row[0];
    char ca = a[i];
    for (int j = 0; j < nb; j++) {
      int cur = row[j + 1];
      int v = std::min({cur + 1, row[j] + 1, prev + (ca == b[j] ? 0 : 1)});
      row[j + 1] = v;
      if (v < rmin) rmin = v;
      prev = cur;
    }
    if (rmin > max_d) return max_d + 1;
  }
  return row[nb];
}

/* Exact 1:1 port of TranslationMemory.WordsAgree ("Brian" vs "Bean" guard) */
bool tm_words_agree(std::string_view reading, std::string_view known) {
  auto a = split_sv_spaces(reading);
  auto b = split_sv_spaces(known);
  if (a.size() != b.size()) return true;
  for (size_t i = 0; i < a.size(); i++) {
    if (a[i] == b[i]) continue;
    int mx = (int)std::max(a[i].size(), b[i].size());
    if (edit_dist_sv(a[i], b[i]) >= 0.4 * mx) return false;
  }
  return true;
}

/* Exact 1:1 port of TranslationMemory.Closeness */
double tm_closeness(std::string_view k, std::string_view candidate) {
  if (candidate == k) return 2.0;
  if (k.size() >= 6 && candidate.size() >= k.size() &&
      candidate.substr(0, k.size()) == k &&
      (double)k.size() >= (k.size() >= 20 ? 0.25 : 0.40) * (double)candidate.size())
    return 1.5;
  if (k.size() >= 8 && candidate.find(k) != std::string_view::npos &&
      (double)k.size() >= 0.50 * (double)candidate.size())
    return 1.4;
  if (candidate.size() >= 8 && k.size() >= candidate.size() &&
      k.substr(0, candidate.size()) == candidate &&
      (double)candidate.size() >= 0.60 * (double)k.size())
    return 1.45;
  int mx = (int)std::max(k.size(), candidate.size());
  if (k.size() >= 8 && std::abs((int)candidate.size() - (int)k.size()) <= mx / 4) {
    double sim = 1.0 - (double)edit_dist_sv(k, candidate) / (double)mx;
    return sim >= kConversationSimilarity ? sim : 0.0;
  }
  if (k.size() >= 10 && candidate.size() > k.size() &&
      (double)k.size() >= 0.25 * (double)candidate.size()) {
    double head = 1.0 - (double)edit_dist_sv(k, candidate.substr(0, k.size())) / (double)k.size();
    double tail = 1.0 - (double)edit_dist_sv(k, candidate.substr(candidate.size() - k.size())) / (double)k.size();
    double best = std::max(head, tail);
    if (best >= kConversationSimilarity) return 1.0 + best * 0.3;
  }
  return 0.0;
}

/* Exact 1:1 port of TranslationMemory.IsFragment */
bool tm_is_fragment(const std::string& piece, const std::string& line, bool or_longer) {
  std::string whole = tm_mem_key(line);
  std::string pkey = tm_mem_key(piece);
  auto pwords_all = split_sv_spaces(pkey);
  std::vector<std::string_view> words;
  int total = 0;
  for (auto w : pwords_all) {
    if (w.size() >= 2) { words.push_back(w); total += (int)w.size(); }
  }
  if (total == 0 || pkey == whole || (!or_longer && pkey.size() >= whole.size())) return false;
  auto lwords = split_sv_spaces(whole);
  auto part = [&](std::string_view word) -> bool {
    if (word.size() < 3) return false;
    for (auto lw : lwords) {
      if (lw.size() >= word.size() &&
          (lw.substr(0, word.size()) == word || lw.substr(lw.size() - word.size()) == word))
        return true;
    }
    return false;
  };
  auto inside = [&](std::string_view word) -> bool {
    for (auto lw : lwords) if (lw == word) return true;
    if (part(word)) return true;
    return word.size() >= 4 && (part(word.substr(0, word.size() - 1)) || part(word.substr(1)));
  };
  int in_sum = 0;
  for (auto w : words) if (inside(w)) in_sum += (int)w.size();
  return (double)in_sum >= (double)total * 0.80;
}

uint64_t fnv1a_sv(std::string_view sv) {
  uint64_t h = 14695981039346656037ULL;
  for (unsigned char c : sv) {
    h ^= c;
    h *= 1099511628211ULL;
  }
  return h ? h : 1ULL;
}

/* ================= FrozenMemory: Zero-Allocation Flat Arena for 600,000+ Lines ================= */

struct MemMatch {
  int pos = -1;
  double score = 0.0;
  std::string known;
  std::string vi;
  const char* kind = "";
};

class FrozenMemory {
 public:
  /* vector::clear() keeps its capacity: leaving a 600,000-line game would hold
   * on to more than 100 MB. Swap with empty vectors to give it back. */
  void clear() {
    n_ = 0;
    unique_count_ = 0;
    ht_mask_ = 0;
    free_vec(key_arena_);
    free_vec(vi_arena_);
    free_vec(key_off_);
    free_vec(vi_off_);
    free_vec(next_same_);
    free_vec(ht_pos_);
    free_vec(ht_hash_);
    free_vec(sorted_unique_);
    for (int i = 0; i <= kMaxFuzzyLen; i++) {
      free_vec(fuzzy_pos_[i]);
      free_vec(fuzzy_hist_[i]);
    }
  }

  int count() const { return n_; }
  int unique_count() const { return unique_count_; }

  std::string_view key_at(int p) const {
    return std::string_view(key_arena_.data() + key_off_[p], key_off_[p + 1] - key_off_[p]);
  }
  std::string_view vi_at(int p) const {
    return std::string_view(vi_arena_.data() + vi_off_[p], vi_off_[p + 1] - vi_off_[p]);
  }

  bool load_vhbin(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    char magic[8];
    uint32_t hdr[2] = {0, 0};
    if (fread(magic, 1, 8, f) != 8 || memcmp(magic, "PSVHBIN1", 8) != 0 ||
        fread(hdr, sizeof(uint32_t), 2, f) != 2) {
      fclose(f);
      return false;
    }
    uint32_t cnt = hdr[0];
    if (cnt == 0 || cnt > 2000000u) { fclose(f); return false; }

    std::vector<uint32_t> pairs((size_t)(cnt + 1) * 2);
    if (fread(pairs.data(), sizeof(uint32_t), pairs.size(), f) != pairs.size()) {
      fclose(f);
      return false;
    }
    clear();
    n_ = (int)cnt;
    key_off_.resize(cnt + 1);
    vi_off_.resize(cnt + 1);
    for (uint32_t i = 0; i <= cnt; i++) {
      key_off_[i] = pairs[i * 2];
      vi_off_[i] = pairs[i * 2 + 1];
    }
    uint32_t k_bytes = key_off_[cnt];
    uint32_t v_bytes = vi_off_[cnt];
    key_arena_.resize(k_bytes);
    vi_arena_.resize(v_bytes);
    bool ok = (k_bytes == 0 || fread(key_arena_.data(), 1, k_bytes, f) == k_bytes) &&
              (v_bytes == 0 || fread(vi_arena_.data(), 1, v_bytes, f) == v_bytes);
    fclose(f);
    if (!ok) { clear(); return false; }
    build_indices();
    return true;
  }

  bool load_tsv(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    clear();
    key_off_.push_back(0);
    vi_off_.push_back(0);
    char line[4096];
    while (fgets(line, sizeof line, f)) {
      char* tab = strchr(line, '\t');
      if (!tab) continue;
      *tab = '\0';
      char* vi = tab + 1;
      vi[strcspn(vi, "\r\n")] = '\0';
      std::string k = tm_mem_key(line, false);
      std::string v = trim_str(vi);
      if (k.empty() || v.empty()) continue;
      key_arena_.insert(key_arena_.end(), k.begin(), k.end());
      vi_arena_.insert(vi_arena_.end(), v.begin(), v.end());
      key_off_.push_back((uint32_t)key_arena_.size());
      vi_off_.push_back((uint32_t)vi_arena_.size());
      n_++;
    }
    fclose(f);
    if (n_ == 0) { clear(); return false; }
    build_indices();
    return true;
  }

  void add_dynamic(const std::string& raw_en, const std::string& raw_vi) {
    std::string k = tm_mem_key(raw_en, false);
    std::string v = trim_str(raw_vi);
    if (k.empty() || v.empty()) return;
    if (n_ == 0) {
      key_off_.assign(1, 0);
      vi_off_.assign(1, 0);
    }
    int p = n_++;
    key_arena_.insert(key_arena_.end(), k.begin(), k.end());
    vi_arena_.insert(vi_arena_.end(), v.begin(), v.end());
    key_off_.push_back((uint32_t)key_arena_.size());
    vi_off_.push_back((uint32_t)vi_arena_.size());
    build_indices();
    (void)p;
  }

  bool find(const std::string& line, int after_pos, MemMatch* out) const {
    if (n_ <= 0 || !out) return false;
    auto keys = tm_keys_of(line);
    if (keys.empty()) return false;

    /* 1. Following conversation window [after_pos - 3 .. after_pos + 15] */
    if (after_pos >= 0) {
      MemMatch fm;
      if (following(keys, after_pos, &fm)) {
        *out = std::move(fm);
        return true;
      }
    }

    /* 2. Exact key match (closest to after_pos if multiple script occurrences!) */
    for (const std::string& k : keys) {
      int pos = closest_pos(find_first(k), after_pos);
      if (pos >= 0) {
        out->pos = pos;
        out->score = 2.0;
        out->known = std::string(key_at(pos));
        out->vi = std::string(vi_at(pos));
        out->kind = "exact";
        return true;
      }
    }

    /* 3. Near (4+ words, >=90% + WordsAgree) OR Opening (3+ words, >=60% unique prefix) */
    for (const std::string& k : keys) {
      double sc = 0.0;
      int fpos = near_match(k, &sc);
      const char* kind = "near";
      if (fpos < 0) {
        fpos = opening_match(k, &sc);
        kind = "opening";
      }
      if (fpos >= 0) {
        int pos = closest_pos(fpos, after_pos);
        out->pos = pos;
        out->score = sc;
        out->known = std::string(key_at(pos));
        out->vi = std::string(vi_at(pos));
        out->kind = kind;
        return true;
      }
    }
    return false;
  }

 private:
  template <class T> static void free_vec(std::vector<T>& v) { std::vector<T>().swap(v); }

  int n_ = 0;
  int unique_count_ = 0;
  std::vector<char> key_arena_;
  std::vector<char> vi_arena_;
  std::vector<uint32_t> key_off_;
  std::vector<uint32_t> vi_off_;
  std::vector<int32_t> next_same_;

  /* Open-addressing hash table -> first position of each unique key */
  std::vector<int32_t> ht_pos_;
  std::vector<uint32_t> ht_hash_; /* high half; key_at() settles collisions */
  size_t ht_mask_ = 0;

  std::vector<int32_t> sorted_unique_;
  std::vector<int32_t> fuzzy_pos_[kMaxFuzzyLen + 1];
  std::vector<uint8_t> fuzzy_hist_[kMaxFuzzyLen + 1];

  void build_indices() {
    next_same_.assign(n_, -1);
    for (int i = 0; i <= kMaxFuzzyLen; i++) {
      fuzzy_pos_[i].clear();
      fuzzy_hist_[i].clear();
    }
    sorted_unique_.clear();
    unique_count_ = 0;
    if (n_ <= 0) return;

    size_t cap = 16;
    while (cap < (size_t)n_ * 2) cap <<= 1;
    ht_pos_.assign(cap, -1);
    ht_hash_.assign(cap, 0);
    ht_mask_ = cap - 1;

    std::vector<int32_t> last_pos_slot(cap, -1);
    uint8_t hist[27];

    for (int p = 0; p < n_; p++) {
      std::string_view kv = key_at(p);
      uint64_t h = fnv1a_sv(kv);
      const uint32_t tag = (uint32_t)(h >> 32);
      size_t slot = (size_t)h & ht_mask_;
      while (ht_pos_[slot] >= 0) {
        if (ht_hash_[slot] == tag && key_at(ht_pos_[slot]) == kv) break;
        slot = (slot + 1) & ht_mask_;
      }
      if (ht_pos_[slot] >= 0) {
        next_same_[last_pos_slot[slot]] = p;
        last_pos_slot[slot] = p;
      } else {
        ht_pos_[slot] = p;
        ht_hash_[slot] = tag;
        last_pos_slot[slot] = p;
        unique_count_++;
        sorted_unique_.push_back(p);
        int L = (int)kv.size();
        if (L <= kMaxFuzzyLen && count_words_sv(kv) >= kMinimumFuzzyWords) {
          fuzzy_pos_[L].push_back(p);
          fill_hist27(kv, hist);
          fuzzy_hist_[L].insert(fuzzy_hist_[L].end(), hist, hist + 27);
        }
      }
    }

    /* These grew by doubling, which leaves up to half of them unused. */
    sorted_unique_.shrink_to_fit();
    for (int i = 0; i <= kMaxFuzzyLen; i++) {
      fuzzy_pos_[i].shrink_to_fit();
      fuzzy_hist_[i].shrink_to_fit();
    }

    std::sort(sorted_unique_.begin(), sorted_unique_.end(), [&](int32_t a, int32_t b) {
      return key_at(a) < key_at(b);
    });
  }

  int find_first(std::string_view kv) const {
    if (ht_pos_.empty()) return -1;
    uint64_t h = fnv1a_sv(kv);
    const uint32_t tag = (uint32_t)(h >> 32);
    size_t slot = (size_t)h & ht_mask_;
    while (ht_pos_[slot] >= 0) {
      if (ht_hash_[slot] == tag && key_at(ht_pos_[slot]) == kv) return ht_pos_[slot];
      slot = (slot + 1) & ht_mask_;
    }
    return -1;
  }

  int closest_pos(int first, int after_pos) const {
    if (first < 0) return -1;
    if (after_pos < 0 || next_same_[first] < 0) return first;
    int best = first;
    int best_d = std::abs(first - after_pos);
    for (int p = next_same_[first]; p >= 0; p = next_same_[p]) {
      int d = std::abs(p - after_pos);
      if (d < best_d) { best_d = d; best = p; }
    }
    return best;
  }

  bool following(const std::vector<std::string>& keys, int last, MemMatch* out) const {
    int from = std::max(0, last - kConversationBehind);
    int to = std::min(n_ - 1, last + kConversationAhead);
    int best_pos = -1;
    double best_ranked = 0.0, best_score = 0.0;

    for (const std::string& k : keys) {
      if (count_words_sv(k) < 2 && find_first(k) < 0) continue;
      for (int pos = from; pos <= to; pos++) {
        double sc = tm_closeness(k, key_at(pos));
        if (sc <= 0.0) continue;
        int dist = (pos > last) ? (pos - last - 1) : ((last - pos) + kConversationAhead);
        double ranked = sc - (double)dist * 0.001;
        if (ranked > best_ranked) {
          best_ranked = ranked;
          best_pos = pos;
          best_score = sc;
        }
      }
    }
    if (best_pos < 0) return false;
    out->pos = best_pos;
    out->score = best_score;
    out->known = std::string(key_at(best_pos));
    out->vi = std::string(vi_at(best_pos));
    out->kind = "following";
    return true;
  }

  int near_match(std::string_view k, double* score_out) const {
    if ((int)k.size() > kMaxFuzzyLen || count_words_sv(k) < kMinimumFuzzyWords) return -1;
    uint8_t kh[27];
    fill_hist27(k, kh);
    int L = (int)k.size();
    int slack = L / 10 + 1;
    int best_first = -1;
    double best_score = 0.0;

    for (int len = std::max(1, L - slack); len <= std::min(kMaxFuzzyLen, L + slack); len++) {
      const auto& plist = fuzzy_pos_[len];
      if (plist.empty()) continue;
      const uint8_t* hbase = fuzzy_hist_[len].data();
      int longest = std::max(L, len);
      int max_d = (int)std::floor((1.0 - kMinimumSimilarity) * longest + 1e-9);
      for (size_t e = 0; e < plist.size(); e++) {
        const uint8_t* ch = hbase + e * 27;
        int diff = 0;
        for (int i = 0; i < 27; i++) diff += std::abs((int)kh[i] - (int)ch[i]);
        if (1.0 - (double)((diff + 1) / 2) / (double)longest < kMinimumSimilarity) continue;
        std::string_view cand = key_at(plist[e]);
        int dist = edit_dist_sv(k, cand, max_d);
        if (dist > max_d) continue;
        double sc = 1.0 - (double)dist / (double)longest;
        if (sc >= kMinimumSimilarity && sc > best_score && tm_words_agree(k, cand)) {
          best_score = sc;
          best_first = plist[e];
        }
      }
    }
    if (best_first >= 0 && score_out) *score_out = best_score;
    return best_first;
  }

  int opening_match(std::string_view k, double* score_out) const {
    if (count_words_sv(k) < 3 || sorted_unique_.empty()) return -1;
    auto it = std::lower_bound(sorted_unique_.begin(), sorted_unique_.end(), k,
                               [&](int32_t pos, std::string_view prefix) {
                                 return key_at(pos) < prefix;
                               });
    int found = -1;
    for (; it != sorted_unique_.end(); ++it) {
      std::string_view cand = key_at(*it);
      if (cand.size() < k.size() || cand.substr(0, k.size()) != k) break;
      if ((double)k.size() < (double)cand.size() * 0.60) continue;
      if (found >= 0) return -1; /* ambiguous prefix -> wait for more letters */
      found = *it;
    }
    if (found >= 0 && score_out) *score_out = (double)k.size() / (double)key_at(found).size();
    return found;
  }
};

struct GameProfile {
  std::string id;
  std::string name;
  std::string genre;
  std::vector<TmPresetRegion> regions;
};

/* ================= Global Translation State ================= */

/* A large pack takes over a second to load. g_load_mu serializes loading and is
 * always taken before g_tr_mu, which is only ever held for short work. */
std::mutex g_load_mu;
std::mutex g_tr_mu;
std::atomic<bool> g_pack_loading{false};
std::string g_vh_dir = TM_ROOT "/viethoa";
std::string g_cache_dir = TM_ROOT "/cache";

std::vector<GameProfile> g_profiles;
std::unordered_map<std::string, size_t> g_id_to_idx;
std::unordered_map<std::string, std::string> g_tid_to_id;
std::unordered_map<std::string, std::string> g_common_ui;
std::unordered_map<std::string, std::string> g_menu_ui;   /* only for menu labels: too ambiguous in dialogue */

GameProfile g_default_profile{
  "default",
  "Mặc định (Mọi game PS5/PS4)",
  "Hành động / Cốt truyện",
  {TmPresetRegion{"Phụ đề chính", 268, 832, 1382, 194}}
};

std::string g_active_id = "default";
uint64_t g_pack_revision = 0;
FrozenMemory g_active_viethoa;
// Machine translations use their own store: the OCR-tolerant pack matcher can
// conflate quantities ("Collect 2" and "Collect 3") and rebuilds all indices on
// every insertion.
tm_saved::Store g_active_cache;
double g_saved_at = 0;          // last time a new line was kept
bool g_save_failed = false;     // the storage refused the last line

std::string saved_path(const std::string& id) { return g_cache_dir + "/" + id + ".tsv"; }

struct SentLine { std::string text; double at; bool known; };
std::vector<SentLine> g_recent_sent;
int g_last_pos = -1;
double g_last_pos_at = 0;

int g_hits_viethoa = 0;
int g_hits_cache = 0;
int g_hits_local = 0;
int g_errors_local = 0;
float g_last_ms = 0.0f;
std::string g_last_engine = "viethoa";
std::string g_last_match_kind = "";
std::string g_last_error;

void record_sent_locked(const std::string& text, bool known, double now) {
  g_recent_sent.erase(std::remove_if(g_recent_sent.begin(), g_recent_sent.end(), [&](const SentLine& s) {
    return (now - s.at) >= 10000.0;
  }), g_recent_sent.end());
  g_recent_sent.push_back(SentLine{text, now, known});
}

void save_line_locked(const std::string& src, const std::string& vi) {
  if (g_active_cache.find(src) || !g_active_cache.add(src, vi)) return;
  ensure_directory(g_cache_dir.c_str());
  g_save_failed = !tm_saved::append(saved_path(g_active_id), src, vi);
  g_saved_at = tr_now_ms();
}

// Needs g_load_mu, not g_tr_mu. Lookups wait for it; status calls do not.
void load_active_packs(const std::string& id) {
  std::string safe_id = id.empty() ? "default" : id;
  if (safe_id.size() > 128 || safe_id.find_first_of("/\\:") != std::string::npos ||
      safe_id.find("..") != std::string::npos) safe_id = "default";
  const double t0 = tr_now_ms();
  g_pack_loading = true;
  std::string pack_path, cache_path;
  {
    std::lock_guard<std::mutex> g(g_tr_mu);
    ++g_pack_revision;
    g_active_id = safe_id;
    g_active_viethoa.clear();   // before the next pack: both would not fit well
    g_active_cache.clear();
    g_recent_sent.clear();
    g_last_pos = -1;
    pack_path = g_vh_dir + "/" + safe_id;
    cache_path = saved_path(safe_id);
  }
  FrozenMemory pack;
  tm_saved::Store saved;
  /* Prefer pre-indexed flat binary (.vhbin) -> fallback to .tsv */
  if (!pack.load_vhbin(pack_path + ".vhbin")) pack.load_tsv(pack_path + ".tsv");
  const int dropped = saved.load_clean(cache_path);
  tm_log("viethoa: nạp hồ sơ '%s' (%d câu, %d khóa riêng, cache=%d, bỏ %d dòng rác) trong %.1f ms",
         safe_id.c_str(), pack.count(), pack.unique_count(), (int)saved.size(), dropped,
         tr_now_ms() - t0);
  std::lock_guard<std::mutex> g(g_tr_mu);
  g_active_viethoa = std::move(pack);
  g_active_cache = std::move(saved);
  g_pack_loading = false;
}

// Every game with saved lines, as ids. Needs g_load_mu.
std::vector<std::string> saved_ids(const std::string& dir) {
  std::vector<std::string> ids;
  DIR* d = opendir(dir.c_str());
  if (!d) return ids;
  while (const dirent* e = readdir(d)) {
    const std::string name = e->d_name;
    if (name.size() > 4 && !name.compare(name.size() - 4, 4, ".tsv"))
      ids.push_back(name.substr(0, name.size() - 4));
  }
  closedir(d);
  std::sort(ids.begin(), ids.end());
  return ids;
}

bool lookup_common_ui_locked(const std::string& src, std::string* vi_out, bool menu = false) {
  std::string k = ui_label_key(src);
  if (k.empty()) return false;
  if (menu)
    if (auto m = g_menu_ui.find(k); m != g_menu_ui.end()) {
      *vi_out = m->second;
      return true;
    }
  auto it = g_common_ui.find(k);
  if (it != g_common_ui.end()) {
    *vi_out = it->second;
    return true;
  }
  std::string t = trim_str(src);
  size_t slash = t.rfind('/');
  if (slash != std::string::npos && slash > 1 && slash + 1 < t.size()) {
    size_t r = slash + 1;
    while (r < t.size() && t[r] == ' ') r++;
    size_t rend = r;
    while (rend < t.size() && std::isdigit((unsigned char)t[rend])) rend++;
    if (rend == t.size() && rend > r) {
      size_t l = slash;
      while (l > 0 && t[l - 1] == ' ') l--;
      size_t lstart = l;
      while (lstart > 0 && std::isdigit((unsigned char)t[lstart - 1])) lstart--;
      if (lstart < l && lstart > 0) {
        std::string words_k = ui_label_key(t.substr(0, lstart));
        auto wit = g_common_ui.find(words_k);
        if (wit != g_common_ui.end()) {
          *vi_out = wit->second + " " + t.substr(lstart, l - lstart) + " / " + t.substr(r, rend - r);
          return true;
        }
      }
    }
  }
  return false;
}

const GameProfile& current_profile_locked() {
  auto it = g_id_to_idx.find(g_active_id);
  if (it != g_id_to_idx.end() && it->second < g_profiles.size())
    return g_profiles[it->second];
  return g_default_profile;
}

}  // namespace

/* ================= Public API ================= */

void tm_tr_init(const char* viethoa_dir, const char* cache_dir) {
  std::lock_guard<std::mutex> load(g_load_mu);
  std::unique_lock<std::mutex> g(g_tr_mu);
  if (viethoa_dir && viethoa_dir[0]) g_vh_dir = viethoa_dir;
  if (cache_dir && cache_dir[0]) g_cache_dir = cache_dir;

  g_profiles.clear();
  g_id_to_idx.clear();
  g_tid_to_id.clear();
  g_common_ui.clear();
  g_menu_ui.clear();

  for (auto [name, table] : {std::pair{"/common_ui.tsv", &g_common_ui}, std::pair{"/menu_ui.tsv", &g_menu_ui}}) {
    std::string p = g_vh_dir + name;
    FILE* f = fopen(p.c_str(), "r");
    if (f) {
      char line[2048];
      while (fgets(line, sizeof line, f)) {
        char* tab = strchr(line, '\t');
        if (!tab) continue;
        *tab = '\0';
        char* vi = tab + 1;
        vi[strcspn(vi, "\r\n")] = '\0';
        std::string k = ui_label_key(line);
        if (!k.empty() && vi[0]) (*table)[k] = vi;
      }
      fclose(f);
    }
  }

  {
    std::string p = g_vh_dir + "/profiles.tsv";
    FILE* f = fopen(p.c_str(), "r");
    if (f) {
      std::string row;
      char chunk[4096];
      auto process_row = [&](const std::string& ln) {
        auto cols = split_char(ln, '\t');
        if (cols.size() < 7) return;
        GameProfile gp;
        gp.id = trim_str(cols[0]);
        gp.name = unescape_tsv(cols[1]);
        gp.genre = unescape_tsv(cols[2]);
        if (!cols[4].empty()) {
          for (const std::string& tid : split_char(cols[4], ',')) {
            std::string t = trim_str(tid);
            if (t.size() >= 9) {
              std::string t9 = t.substr(0, 9);
              if (!g_tid_to_id.count(t9)) g_tid_to_id[t9] = gp.id;
            }
          }
        }
        if (!cols[5].empty()) {
          for (const std::string& rs : split_char(cols[5], ';')) {
            auto rc = split_char(rs, ',');
            if (rc.size() >= 5) {
              TmPresetRegion r;
              r.name = rc[0].empty() ? "Phụ đề chính" : rc[0];
              r.x = std::max(0, std::min((int)std::lround(atof(rc[1].c_str()) * 1920.0), 1896));
              r.y = std::max(0, std::min((int)std::lround(atof(rc[2].c_str()) * 1080.0), 1056));
              r.w = std::max(24, std::min((int)std::lround(atof(rc[3].c_str()) * 1920.0), 1920 - r.x));
              r.h = std::max(24, std::min((int)std::lround(atof(rc[4].c_str()) * 1080.0), 1080 - r.y));
              gp.regions.push_back(r);
            }
          }
        }
        if (gp.regions.empty()) gp.regions.push_back(TmPresetRegion{});
        if (!gp.id.empty()) {
          g_id_to_idx[gp.id] = g_profiles.size();
          g_profiles.push_back(std::move(gp));
        }
      };

      while (fgets(chunk, sizeof chunk, f)) {
        row += chunk;
        if (!row.empty() && row.back() == '\n') {
          while (!row.empty() && (row.back() == '\n' || row.back() == '\r')) row.pop_back();
          if (!row.empty()) process_row(row);
          row.clear();
        }
      }
      if (!row.empty()) process_row(row);
      fclose(f);
    }
  }

  tm_log("viethoa: %zu hồ sơ, %zu câu UI", g_profiles.size(), g_common_ui.size());
  g.unlock();
  load_active_packs("default");
}

std::string tm_tr_match_title_id(const std::string& ps5_title_id) {
  if (ps5_title_id.size() < 9) return "";
  std::lock_guard<std::mutex> g(g_tr_mu);
  auto it = g_tid_to_id.find(ps5_title_id.substr(0, 9));
  return it != g_tid_to_id.end() ? it->second : "";
}

void tm_tr_set_active_game(const std::string& ps5_title_id, const std::string& forced_catalog_id) {
  std::lock_guard<std::mutex> load(g_load_mu);
  std::string want = trim_str(forced_catalog_id);
  {
    std::lock_guard<std::mutex> g(g_tr_mu);
    if (want.empty() || want == "auto") {
      want.clear();
      if (ps5_title_id.size() >= 9) {
        auto it = g_tid_to_id.find(ps5_title_id.substr(0, 9));
        if (it != g_tid_to_id.end()) want = it->second;
      }
    }
    if (want.empty()) want = ps5_title_id.empty() ? "default" : ps5_title_id;
    if (want == g_active_id) return;
  }
  load_active_packs(want);
}

int tm_tr_clean_saved(int* files) {
  std::lock_guard<std::mutex> load(g_load_mu);
  std::string dir;
  {
    std::lock_guard<std::mutex> g(g_tr_mu);
    dir = g_cache_dir;
  }
  int lines = 0;
  const auto ids = saved_ids(dir);
  for (const std::string& id : ids) {
    tm_saved::Store store;
    store.load_clean(dir + "/" + id + ".tsv");
    lines += (int)store.size();
  }
  if (files) *files = (int)ids.size();
  return lines;
}

int tm_tr_clear_saved(bool all) {
  std::lock_guard<std::mutex> load(g_load_mu);
  std::lock_guard<std::mutex> g(g_tr_mu);
  int lines = 0;
  for (const std::string& id : all ? saved_ids(g_cache_dir) : std::vector<std::string>{g_active_id}) {
    tm_saved::Store store;
    store.load(saved_path(id));
    if (remove(saved_path(id).c_str()) == 0) lines += (int)store.size();
  }
  g_active_cache.clear();
  g_saved_at = 0;
  g_save_failed = false;
  tm_log("cache: đã xóa %d câu đã lưu (%s)", lines, all ? "mọi game" : g_active_id.c_str());
  return lines;
}

std::string tm_tr_saved_json() {
  std::lock_guard<std::mutex> load(g_load_mu);
  std::lock_guard<std::mutex> g(g_tr_mu);
  int total = 0;
  std::string games;
  for (const std::string& id : saved_ids(g_cache_dir)) {
    tm_saved::Store store;
    store.load(saved_path(id));
    if (!store.size()) continue;
    total += (int)store.size();
    auto it = g_id_to_idx.find(id);
    const std::string name = it != g_id_to_idx.end() ? g_profiles[it->second].name
                           : id == "default" ? "Màn hình chính" : id;
    if (!games.empty()) games += ',';
    games += "{\"id\":\"" + json_escape(id) + "\",\"name\":\"" + json_escape(name) +
             "\",\"lines\":" + std::to_string(store.size()) + "}";
  }
  return "{\"ok\":true,\"active_id\":\"" + json_escape(g_active_id) +
         "\",\"active_lines\":" + std::to_string(g_active_cache.size()) +
         ",\"lines\":" + std::to_string(total) + ",\"games\":[" + games + "]}";
}

bool tm_tr_get_preset_regions(const std::string& catalog_id, std::vector<TmPresetRegion>* out) {
  if (!out) return false;
  std::lock_guard<std::mutex> g(g_tr_mu);
  auto it = g_id_to_idx.find(catalog_id);
  if (it == g_id_to_idx.end()) return false;
  *out = g_profiles[it->second].regions;
  return !out->empty();
}

bool tm_tr_needs_translation(const std::string& text) {
  int ascii_letters = 0, vi_unique = 0, lat_acc = 0;
  for (size_t i = 0; i < text.size();) {
    unsigned cp = next_utf8(text, i);
    if ((cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z')) ascii_letters++;
    else if (is_vi_unique_cp(cp)) vi_unique++;
    else if (is_latin_accented_cp(cp)) lat_acc++;
  }
  if (vi_unique >= 1) return false;
  if (lat_acc >= 2 && (ascii_letters + lat_acc) <= 12) return false;
  return (ascii_letters + lat_acc) >= 2;
}

bool tm_tr_is_fragment_of_recent(const std::string& piece) {
  double now = tr_now_ms();
  std::lock_guard<std::mutex> g(g_tr_mu);
  for (const SentLine& s : g_recent_sent) {
    if ((now - s.at) < 10000.0 && tm_is_fragment(piece, s.text, s.known))
      return true;
  }
  return false;
}

void tm_tr_clear_context() {
  std::lock_guard<std::mutex> g(g_tr_mu);
  g_recent_sent.clear();
  g_last_pos = -1;
}

void tm_tr_translate(const std::string& src, const TmTrConfig& cfg, bool push_context, TmTrResult* out,
                     bool keep) {
  if (!out) return;
  *out = TmTrResult{};
  double t0 = tr_now_ms();
  std::string clean_src = trim_str(src);
  if (clean_src.empty()) {
    out->ok = true;
    out->text = "";
    out->source = "orig";
    out->match_kind = "orig";
    return;
  }

  if (cfg.mode == TM_TR_OFF || !tm_tr_needs_translation(clean_src)) {
    out->ok = true;
    out->translated = false;
    out->text = clean_src;
    out->source = (cfg.mode == TM_TR_OFF) ? "vi_ready" : "orig";
    out->match_kind = out->source;
    out->elapsed_ms = (float)(tr_now_ms() - t0);
    return;
  }

  uint64_t revision;
  /* A line read while the pack is still loading must not go to the model. */
  { std::lock_guard<std::mutex> loaded(g_load_mu); }

  /* 1. Tier 1 & Tier 2: 1:1 Console Translator FrozenMemory Compare-Text Lookup */
  {
    std::lock_guard<std::mutex> g(g_tr_mu);
    g_last_error.clear();
    int after = (g_last_pos >= 0 && (t0 - g_last_pos_at) < 30000.0) ? g_last_pos : -1;
    std::string hit;

    if (lookup_common_ui_locked(clean_src, &hit, cfg.menu)) {
      g_hits_viethoa++;
      g_last_engine = "viethoa";
      g_last_match_kind = "ui";
      g_last_ms = (float)(tr_now_ms() - t0);
      out->ok = true;
      out->translated = true;
      out->text = hit;
      out->source = "viethoa";
      out->match_kind = "ui";
      out->score = 2.0;
      out->elapsed_ms = g_last_ms;
      return;
    }

    MemMatch mm;
    if (g_active_viethoa.find(clean_src, cfg.menu ? -1 : after, &mm)) {
      g_hits_viethoa++;
      g_last_engine = "viethoa";
      g_last_match_kind = mm.kind;
      if (push_context) {
        g_last_pos = mm.pos;
        g_last_pos_at = t0;
      }
      g_last_ms = (float)(tr_now_ms() - t0);
      if (push_context) {
        record_sent_locked(mm.known, true, t0);
      }
      out->ok = true;
      out->translated = true;
      out->script_pos = mm.pos;
      out->score = mm.score;
      out->matched_key = mm.known;
      out->match_kind = mm.kind;
      out->text = mm.vi;
      out->source = "viethoa";
      out->elapsed_ms = g_last_ms;
      return;
    }

    if (tm_saved::is_logo(clean_src)) {
      out->ok = out->same = true;
      out->text = clean_src;
      out->source = out->match_kind = g_last_engine = g_last_match_kind = "logo";
      out->elapsed_ms = g_last_ms = (float)(tr_now_ms() - t0);
      return;
    }

    if (const std::string* saved = g_active_cache.find(clean_src)) {
      ++g_hits_cache;
      g_last_engine = "cache";
      g_last_match_kind = "cache";
      if (push_context) record_sent_locked(clean_src, false, t0);
      out->ok = out->translated = true;
      out->score = 2.0;
      out->matched_key = clean_src;
      out->match_kind = out->source = "cache";
      out->text = tm_local_apply_rules(*saved, clean_src, cfg);
      out->elapsed_ms = g_last_ms = (float)(tr_now_ms() - t0);
      return;
    }

    if (cfg.mode != TM_TR_HYBRID) {
      out->ok = false;
      out->translated = false;
      out->source = g_last_engine = "offline_miss";
      out->match_kind = g_last_match_kind = "miss";
      out->error = g_last_error = "Chưa có câu này trong gói Việt Hóa offline";
      out->elapsed_ms = g_last_ms = (float)(tr_now_ms() - t0);
      return;
    }

    revision = g_pack_revision;
  }

  /* Mode 2 is deliberately local-only. The model and its cache stay on the
   * console, so an OCR miss never opens a socket or falls back to a cloud API. */
  {
    std::string vi, err;
    /* The model knows single sentences: of two at once it likes to drop one. */
    bool ok = true;
    for (const std::string& part : tm_sentences::sentences(clean_src)) {
      std::string one;
      if (!(ok = tm_mt_translate(part, one, err))) break;
      /* The model writes this for a sign it does not know. */
      for (size_t k; (k = one.find("_BAR_")) != std::string::npos;) one.erase(k, 5 + (k + 5 < one.size() && one[k + 5] == ' '));
      if (!vi.empty() && !one.empty()) vi += ' ';
      vi += one;
    }
    const float elapsed = (float)(tr_now_ms() - t0);
    {
      std::lock_guard<std::mutex> g(g_tr_mu);
      if (revision != g_pack_revision) {
        out->source = "cancelled";
        out->error = "Đã đổi hồ sơ game";
        return;
      }
      g_last_ms = elapsed;
      g_last_engine = ok ? "opus_mt" : "local_error";
      g_last_match_kind = ok ? "local" : "error";
      g_last_error = err;
      if (ok) {
        ++g_hits_local;
        if (keep && (push_context || cfg.menu)) save_line_locked(clean_src, vi);
        if (push_context) record_sent_locked(clean_src, false, tr_now_ms());
      } else {
        ++g_errors_local;
      }
    }
    out->ok = ok;
    out->translated = ok;
    if (ok) {
      out->text = tm_local_apply_rules(vi, clean_src, cfg);
      out->same = tm_saved::says_nothing_new(clean_src, vi);
    }
    out->source = ok ? "opus_mt" : "local_error";
    out->match_kind = ok ? "local" : "error";
    out->error = err;
    out->elapsed_ms = elapsed;
    return;
  }

}

/* Live Compare-Text Test & 1:1 TranslationMemoryChecks Suite on PS5 */
std::string tm_tr_compare_test_json(const std::string& query, int after_pos, bool run_suite) {
  std::lock_guard<std::mutex> g(g_tr_mu);
  char b[512];
  if (!run_suite) {
    double t0 = tr_now_ms();
    int use_after = after_pos >= 0 ? after_pos : g_last_pos;
    std::string ui_hit;
    if (lookup_common_ui_locked(query, &ui_hit)) {
      snprintf(b, sizeof b, "{\"ok\":true,\"hit\":true,\"kind\":\"ui\",\"pos\":-1,\"score\":2.0,\"ms\":%.3f,",
               tr_now_ms() - t0);
      return std::string(b) + "\"key\":\"" + json_escape(ui_label_key(query)) +
             "\",\"vi\":\"" + json_escape(ui_hit) + "\"}";
    }
    MemMatch mm;
    bool hit = g_active_viethoa.find(query, use_after, &mm);
    double ms = tr_now_ms() - t0;
    snprintf(b, sizeof b, "{\"ok\":true,\"hit\":%s,\"kind\":\"%s\",\"pos\":%d,\"score\":%.3f,\"ms\":%.3f,",
             hit ? "true" : "false", hit ? mm.kind : "miss", hit ? mm.pos : -1, hit ? mm.score : 0.0, ms);
    return std::string(b) + "\"query_key\":\"" + json_escape(tm_mem_key(query)) +
           "\",\"matched_key\":\"" + json_escape(mm.known) +
           "\",\"vi\":\"" + json_escape(mm.vi) +
           "\",\"pack_id\":\"" + json_escape(g_active_id) +
           "\",\"pack_lines\":" + std::to_string(g_active_viethoa.count()) + "}";
  }

  /* Run 1:1 Console Translator TranslationMemoryChecks unit suite + live pack benchmark on PS5! */
  int total = 0, passed = 0;
  std::string details = "[";
  auto add_case = [&](const char* name, bool ok, const std::string& info) {
    if (total > 0) details += ",";
    total++;
    if (ok) passed++;
    details += "{\"name\":\"" + json_escape(name) + "\",\"ok\":" + (ok ? "true" : "false") +
               ",\"info\":\"" + json_escape(info) + "\"}";
  };

  /* Build fixture memory matching TranslationMemoryChecks.cs */
  FrozenMemory fx;
  fx.add_dynamic("Hello there.", "Xin chào.");
  fx.add_dynamic("Nasty wound. Run into a drowner?", "Vết thương tệ nhỉ.");
  fx.add_dynamic("Listen, we can work this out man to man. I give you gold, you don't turn me in.", "Nghe đây.");
  fx.add_dynamic("There is a conflict in key bindings.", "Phím được chọn bị trùng");
  fx.add_dynamic("Bean wants something taken care of", "Bean muốn xử lý một việc");
  fx.add_dynamic("But what I don't understand is...", "Điều ta không hiểu là...");
  fx.add_dynamic("Stay with me.", "Ở bên tôi.");
  fx.add_dynamic("Something far away in another chapter.", "Một cảnh khác.");
  fx.add_dynamic("Stay with me.", "Đi sát tao.");

  MemMatch m;
  /* Case 1: Key folding (1/|/!->l, 0->o, 5->s, rn->m, Speaker: strip) */
  std::string k1 = tm_mem_key("Wukong: There is a confl1ct in key bindlngs.");
  std::string k2 = tm_mem_key("He1p rne 0ut!");
  add_case("Gộp ký tự OCR nhầm (1/l, 0/o, 5/s, rn/m, Tên:)",
           k1 == "there is a confllct in key bindlngs" && k2 == "help me outl",
           k1 + " | " + k2);

  /* Case 2: Near match despite OCR mistakes */
  bool c2 = fx.find("Wukong: There is a confl1ct in key bindlngs", -1, &m) && m.vi == "Phím được chọn bị trùng";
  add_case("So khớp mờ (Near >= 90%) câu dài bị lỗi OCR", c2, m.vi);

  /* Case 3: WordsAgree prevents wrong proper name ("Brian" != "Bean") */
  bool c3 = !fx.find("Brian wants something taken care of", -1, &m);
  add_case("Chặn nhầm tên riêng (WordsAgree: Brian vs Bean)", c3, c3 ? "Đã chặn đúng" : "Bị nhầm");

  /* Case 4: Opening fade-in prefix (>= 60% unique prefix) */
  bool c4 = fx.find("But what I don't unde", -1, &m) && m.vi == "Điều ta không hiểu là...";
  add_case("Bắt sớm phụ đề đang hiện dần (Opening >= 60%)", c4, m.vi);

  /* Case 5: Conversation Following [-3..+15] rescues heavy OCR corruption (75%) */
  MemMatch m_prev;
  fx.find("Nasty wound. Run into a drowner?", -1, &m_prev);
  bool c5_no_ctx = !fx.find("Listen, we can wark this aut man ta man", -1, &m);
  bool c5_ctx = fx.find("Listen, we can wark this aut man ta man", m_prev.pos, &m) && m.vi == "Nghe đây.";
  add_case("Bám mạch hội thoại kế tiếp (Following 75% + trailing junk)", c5_no_ctx && c5_ctx, m.vi);

  /* Case 6: Closest script position disambiguates duplicate English lines */
  MemMatch m_early, m_late;
  fx.find("Stay with me.", 5, &m_early);
  fx.find("Stay with me.", 8, &m_late);
  add_case("Chọn bản dịch đúng ngữ cảnh cảnh phim (Closest Position)",
           m_early.vi == "Ở bên tôi." && m_late.vi == "Đi sát tao.",
           m_early.vi + " / " + m_late.vi);

  /* Case 7: IsFragment drops fading subtitle pieces */
  const std::string full_ln = "to threaten me to obey and serve once more. Hmm, I understand that too.";
  bool c7 = tm_is_fragment("nce more. Hmm, 1 ur / hat too.", full_ln, false) &&
            !tm_is_fragment("How far to the Goh mart?", "Can we stop by the Goh mart?", false);
  add_case("Lọc mảnh chữ đang mờ đi (IsFragment)", c7, c7 ? "Chuẩn 1:1" : "Lỗi");

  /* Benchmark on active game pack (e.g. 629,280 lines of GTA VI!) */
  int bench_n = 0, bench_hits = 0;
  double bench_ms = 0.0;
  if (g_active_viethoa.count() > 0) {
    int cnt = g_active_viethoa.count();
    int trials = std::min(400, cnt);
    uint32_t rng = 20261212u;
    double bt0 = tr_now_ms();
    for (int i = 0; i < trials; i++) {
      rng = rng * 1664525u + 1013904223u;
      int p = (int)(rng % (uint32_t)cnt);
      std::string k(g_active_viethoa.key_at(p));
      if (k.size() >= 18 && (i % 3) == 1) {
        /* Inject a realistic 1-char OCR typo on 4+ word lines */
        if (count_words_sv(k) >= 4) {
          size_t mid = k.size() / 2;
          if (k[mid] != ' ') k[mid] = (k[mid] == 'e') ? 'a' : 'e';
        }
      }
      MemMatch bm;
      if (g_active_viethoa.find(k, (i % 2 == 0) ? std::max(0, p - 1) : -1, &bm)) bench_hits++;
      bench_n++;
    }
    bench_ms = tr_now_ms() - bt0;
    char bi[192];
    snprintf(bi, sizeof bi, "%d/%d khớp trên gói %s (%d câu) — trung bình %.3f ms/câu",
             bench_hits, bench_n, g_active_id.c_str(), cnt, bench_ms / std::max(1, bench_n));
    add_case("Benchmark thực tế trên PS5", bench_hits >= (bench_n * 95) / 100, bi);
  }
  details += "]";

  snprintf(b, sizeof b,
           "{\"ok\":true,\"passed\":%d,\"total\":%d,\"pack_id\":\"%s\",\"pack_lines\":%d,"
           "\"bench_queries\":%d,\"bench_hits\":%d,\"avg_ms\":%.4f,\"cases\":",
           passed, total, json_escape(g_active_id).c_str(), g_active_viethoa.count(),
           bench_n, bench_hits, bench_n ? (bench_ms / bench_n) : 0.0);
  return std::string(b) + details + "}";
}

TmTrStats tm_tr_stats() {
  std::lock_guard<std::mutex> g(g_tr_mu);
  const GameProfile& gp = current_profile_locked();
  TmTrStats s;
  s.local_model_loaded = tm_mt_loaded();
  s.catalog_games = (int)g_profiles.size();
  s.active_viethoa_lines = g_active_viethoa.count();
  s.active_unique_keys = g_active_viethoa.unique_count();
  s.active_cache_lines = (int)g_active_cache.size();
  s.pack_loading = g_pack_loading;
  s.saved_age_ms = g_saved_at ? (int)std::min(tr_now_ms() - g_saved_at, 1e9) : -1;
  s.save_failed = g_save_failed;
  s.common_ui_lines = (int)g_common_ui.size();
  s.hits_viethoa = g_hits_viethoa;
  s.hits_cache = g_hits_cache;
  s.hits_local = g_hits_local;
  s.errors_local = g_errors_local;
  s.last_script_pos = g_last_pos;
  s.last_ms = g_last_ms;
  s.active_id = g_active_id;
  s.active_name = gp.name;
  s.active_genre = gp.genre;
  s.last_engine = g_last_engine;
  s.last_match_kind = g_last_match_kind;
  s.last_error = g_last_error;
  return s;
}

std::string tm_tr_catalog_json() {
  std::string path;
  {
    std::lock_guard<std::mutex> g(g_tr_mu);
    path = g_vh_dir + "/catalog_ui.json";
  }
  FILE* f = fopen(path.c_str(), "rb");
  if (f) {
    std::string data;
    char buf[8192];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) data.append(buf, n);
    fclose(f);
    if (!data.empty()) return data;
  }
  return "{\"revision\":0,\"count\":0,\"games\":[]}";
}

bool tm_tr_save_custom_tsv(const std::string& catalog_id, const std::string& tsv_body, int* lines_out, std::string* err_out) {
  std::string id;
  for (char c : catalog_id) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_')
      id += c;
  }
  if (id.empty()) {
    if (err_out) *err_out = "Mã hồ sơ game không hợp lệ";
    return false;
  }
  size_t p = 0;
  int valid_lines = 0;
  std::string clean_tsv;
  clean_tsv.reserve(tsv_body.size());
  while (p < tsv_body.size()) {
    size_t nl = tsv_body.find('\n', p);
    std::string ln = (nl == std::string::npos) ? tsv_body.substr(p) : tsv_body.substr(p, nl - p);
    if (!ln.empty() && ln.back() == '\r') ln.pop_back();
    size_t tab = ln.find('\t');
    if (tab != std::string::npos && tab > 0 && tab + 1 < ln.size()) {
      clean_tsv += ln + "\n";
      valid_lines++;
    }
    if (nl == std::string::npos) break;
    p = nl + 1;
  }
  if (valid_lines == 0) {
    if (err_out) *err_out = "File TSV không có dòng 'English<TAB>Tiếng Việt' hợp lệ";
    return false;
  }
  std::lock_guard<std::mutex> load(g_load_mu);
  bool active;
  {
    std::lock_guard<std::mutex> g(g_tr_mu);
    ensure_directory(g_vh_dir.c_str());
    if (!tm_replace_file(g_vh_dir + "/" + id + ".tsv", clean_tsv)) {
      if (err_out) *err_out = "Không ghi được file vào /data/thuyetminh/viethoa";
      return false;
    }
    active = id == g_active_id;
  }
  if (active) load_active_packs(id);
  if (lines_out) *lines_out = valid_lines;
  tm_log("viethoa: đã lưu gói TSV '%s' (%d dòng)", id.c_str(), valid_lines);
  return true;
}
