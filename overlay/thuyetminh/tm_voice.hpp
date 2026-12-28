/* Vietnamese phrase preparation and pitch-preserving playback rate.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace tm_voice {

inline unsigned next_utf8(const std::string& s, size_t& i) {
  unsigned char c = (unsigned char)s[i];
  int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : 4;
  unsigned cp = n == 1 ? c : n == 2 ? (c & 0x1F) : n == 3 ? (c & 0x0F) : (c & 0x07);
  for (int k = 1; k < n && i + k < s.size(); k++)
    cp = (cp << 6) | ((unsigned char)s[i + k] & 0x3F);
  i += (size_t)n;
  return cp;
}

inline void append_utf8(std::string& o, unsigned cp) {
  if (cp < 0x80) o += (char)cp;
  else if (cp < 0x800) {
    o += (char)(0xC0 | (cp >> 6));
    o += (char)(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    o += (char)(0xE0 | (cp >> 12));
    o += (char)(0x80 | ((cp >> 6) & 0x3F));
    o += (char)(0x80 | (cp & 0x3F));
  } else {
    o += (char)(0xF0 | (cp >> 18));
    o += (char)(0x80 | ((cp >> 12) & 0x3F));
    o += (char)(0x80 | ((cp >> 6) & 0x3F));
    o += (char)(0x80 | (cp & 0x3F));
  }
}

inline unsigned vi_tolower_cp(unsigned cp) {
  if (cp >= 'A' && cp <= 'Z') return cp + 32;
  if (cp >= 0xC0 && cp <= 0xDE && cp != 0xD7) return cp + 32;
  if (cp == 0x102) return 0x103; /* Ă -> ă */
  if (cp == 0x110) return 0x111; /* Đ -> đ */
  if (cp == 0x128) return 0x129; /* Ĩ -> ĩ */
  if (cp == 0x168) return 0x169; /* Ũ -> ũ */
  if (cp == 0x1A0) return 0x1A1; /* Ơ -> ơ */
  if (cp == 0x1AF) return 0x1B0; /* Ư -> ư */
  if (cp >= 0x1EA0 && cp <= 0x1EF8 && (cp & 1) == 0) return cp + 1; /* Ạ..Ỹ */
  return cp;
}

inline bool is_word_cp(unsigned cp) {
  if ((cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z')) return true;
  if (cp >= 0xC0 && cp <= 0x1EFF) return true;
  return false;
}

inline std::string vi_number_group(int n, bool full_hundred) {
  static const char* kD[] = {"không", "một", "hai", "ba", "bốn", "năm", "sáu", "bảy", "tám", "chín"};
  int h = n / 100, t = (n / 10) % 10, u = n % 10;
  std::string o;
  if (h > 0 || full_hundred) {
    o += kD[h];
    o += " trăm";
  }
  if (t > 1) {
    if (!o.empty()) o += ' ';
    o += kD[t];
    o += " mươi";
    if (u == 1) o += " mốt";
    else if (u == 5) o += " lăm";
    else if (u > 0) { o += ' '; o += kD[u]; }
  } else if (t == 1) {
    if (!o.empty()) o += ' ';
    o += "mười";
    if (u == 5) o += " lăm";
    else if (u > 0) { o += ' '; o += kD[u]; }
  } else {
    if (u > 0) {
      if (!o.empty()) o += " lẻ ";
      o += kD[u];
    } else if (o.empty()) {
      o = "không";
    }
  }
  return o;
}

inline std::string vi_number(long long v) {
  if (v == 0) return "không";
  std::string o;
  if (v < 0) { o = "âm "; v = -v; }
  long long bil = v / 1000000000LL;
  long long mil = (v / 1000000LL) % 1000;
  long long tho = (v / 1000LL) % 1000;
  long long rem = v % 1000;
  bool started = false;
  if (bil > 0) { o += vi_number_group((int)(bil % 1000), false) + " tỷ"; started = true; }
  if (mil > 0) { if (started) o += ' '; o += vi_number_group((int)mil, started) + " triệu"; started = true; }
  if (tho > 0) { if (started) o += ' '; o += vi_number_group((int)tho, started) + " nghìn"; started = true; }
  if (rem > 0) { if (started) o += ' '; o += vi_number_group((int)rem, started); }
  return o;
}

// 0 Kokoro/Trà Đá, 1 Piper, 2 VieNeu. Send the first phrase to playback
// as soon as possible while retaining a few words of context at each end.
inline std::vector<std::string> normalize_and_chunk(const std::string& raw, int chunk_mode) {
  std::string norm;
  norm.reserve(raw.size() * 2);
  for (size_t i = 0; i < raw.size();) {
    unsigned char c = (unsigned char)raw[i];
    if (c >= '0' && c <= '9') {
      long long val = 0;
      size_t j = i;
      while (j < raw.size() && ((raw[j] >= '0' && raw[j] <= '9') ||
             ((raw[j] == ',' || raw[j] == '.') && j + 1 < raw.size() && raw[j+1] >= '0' && raw[j+1] <= '9'))) {
        if (raw[j] >= '0' && raw[j] <= '9') {
          if (val < 100000000000LL) val = val * 10 + (raw[j] - '0');
        }
        j++;
      }
      if (!norm.empty() && norm.back() != ' ') norm += ' ';
      norm += vi_number(val);
      norm += ' ';
      i = j;
      continue;
    }
    if (c == '%') { norm += " phần trăm "; i++; continue; }
    if (c == '$') { norm += " đô la "; i++; continue; }
    if (c == '&') { norm += " và "; i++; continue; }
    if (c == '\n' || c == '\r' || c == '\t') { norm += ' '; i++; continue; }
    if (c == ';' || c == ':') { norm += ", "; i++; continue; }
    if (c == '-' && !norm.empty() && norm.back() != ' ' && i + 1 < raw.size() && raw[i + 1] != ' ') {
      norm += ' ';
      i++;
      continue;
    }
    unsigned cp = next_utf8(raw, i);
    append_utf8(norm, vi_tolower_cp(cp));
  }

  const size_t limit = chunk_mode == 2 ? 7 : chunk_mode == 1 ? 10 : 12;
  std::vector<std::string> words, chunks;
  for (size_t i = 0; i < norm.size();) {
    if (norm[i] == ' ') { ++i; continue; }
    size_t j = norm.find(' ', i);
    if (j == std::string::npos) j = norm.size();
    words.emplace_back(norm.substr(i, j - i));
    i = j;
  }
  for (size_t first = 0; first < words.size();) {
    size_t stop = std::min(first + limit, words.size());
    if (words.size() - stop <= 2) stop = words.size();
    size_t bytes = 0, pause = first;
    for (size_t j = first; j < stop; ++j) {
      bytes += words[j].size() + 1;
      if (bytes > 128 && j > first) { stop = j; break; }
      if (j >= first + 4 && words[j].find_last_of(",.!?") == words[j].size() - 1)
        pause = j + 1;
    }
    if (stop < words.size() && pause > first && words.size() - pause > 2) stop = pause;
    std::string chunk = words[first];
    for (size_t j = first + 1; j < stop; ++j) chunk += " " + words[j];
    chunks.push_back(std::move(chunk));
    first = stop;
  }
  return chunks;
}

// Split again if a model reports more tokens or frames than it can decode.
// Never discard the remainder of a long line or divide a UTF-8 code point.
struct SplitChunk {};
inline size_t split_point(const std::string& s) {
  size_t mid = s.size() / 2;
  size_t space = s.rfind(' ', mid);
  if (space == std::string::npos || !space) space = s.find(' ', mid);
  if (space != std::string::npos && space > 0 && space + 1 < s.size()) return space;
  while (mid && (s[mid] & 0xc0) == 0x80) --mid;
  return mid;
}

// WSOLA. Anchor both ends and search only the overlapping samples. Normalized
// correlation avoids preferring a loud vowel over a quiet consonant.
inline std::vector<float> pstranslate_time_stretch(const std::vector<float>& in,
                                                   float rate, int sr) {
  const double r = std::clamp((double)rate, .5, 4.);
  if (in.size() < 4 || std::abs(r - 1.) < .001) return in;
  const int n = (int)in.size();
  const int length = (int)std::llround(n / r);
  const int hop = std::min({sr / (r >= 1.6 ? 100 : 60), n / 4, length / 4});
  if (hop < 2) return in;
  const int frame = 2 * hop;
  const int search = hop * 3 / 5;
  const int steps = (length - frame + hop - 1) / hop;
  std::vector<float> out(length);
  std::copy_n(in.data(), frame, out.data());
  int previous = 0;
  for (int step = 1; step <= steps; ++step) {
    int at = (int)((int64_t)(length - frame) * step / steps);
    int overlap = previous + frame - at;
    int target = (int)((int64_t)(n - frame) * step / steps);
    int best = target;
    if (step < steps) {
      const int lo = std::max(0, target - search);
      const int hi = std::min(n - frame, target + search);
      const float* ref = out.data() + at;
      double score = -2.;
      auto match = [&](int pos) {
        const float* samples = in.data() + pos;
        float dot = 0, energy = 0;
        for (int i = 0; i < overlap; i += 2) {
          dot += ref[i] * samples[i];
          energy += samples[i] * samples[i];
        }
        double value = dot / std::sqrt(energy + 1e-10f);
        if (value > score || (value == score && std::abs(pos - target) < std::abs(best - target))) {
          best = pos;
          score = value;
        }
      };
      match(target);
      for (int pos = lo; pos <= hi; pos += 4) match(pos);
      int coarse = best;
      for (int pos = std::max(lo, coarse - 3); pos <= std::min(hi, coarse + 3); ++pos)
        match(pos);
    }
    for (int i = 0; i < overlap; ++i) {
      float w = (float)i / overlap;
      w *= w * (3.f - 2.f * w);
      out[at + i] = (1.f - w) * out[at + i] + w * in[best + i];
    }
    std::copy(in.begin() + best + overlap, in.begin() + best + frame, out.begin() + at + overlap);
    previous = at;
  }
  return out;
}

struct Loudness {
  float before = 0, after = 0;  // level of the spoken parts, 0..1
};

inline float spoken_level(const std::vector<float>& wav, int rate) {
  const size_t block = std::max<size_t>(1, rate / 50);
  std::vector<double> power;
  for (size_t i = 0; i < wav.size(); i += block) {
    const size_t end = std::min(i + block, wav.size());
    double sum = 0;
    for (size_t k = i; k < end; ++k) sum += (double)wav[k] * wav[k];
    power.push_back(sum / (double)(end - i));
  }
  const double loudest = power.empty() ? 0 : *std::max_element(power.begin(), power.end());
  double sum = 0;
  int spoken = 0;  // pauses do not count
  for (double p : power) if (p > loudest * .01) sum += p, ++spoken;
  return spoken ? (float)std::sqrt(sum / spoken) : 0.f;
}

/* Every voice speaks at the same level, whichever model made it. `volume` is a
 * percentage of that level, 0..300. Samples cannot go past full scale, so a
 * soft curve rounds the peaks off. It leaves quiet samples alone. Measured on a
 * recorded voice this keeps words clearer than a limiter or a compressor. */
constexpr int max_volume = 300;

inline Loudness set_loudness(std::vector<float>& wav, int rate, int volume) {
  constexpr float level_at_100 = .22f;
  Loudness out;
  out.before = out.after = spoken_level(wav, rate);
  if (out.before < 1e-4f || volume <= 0) {
    std::fill(wav.begin(), wav.end(), 0.f);
    out.after = 0;
    return out;
  }
  const float target = level_at_100 * (float)std::min(volume, max_volume) / 100.f;
  // Rounding peaks costs some level, so high volumes need a second push.
  for (int pass = 0; pass < 3 && (!pass || out.after < target * .97f); ++pass) {
    const float gain = std::min(target / out.after, pass ? 2.f : 30.f);
    for (float& sample : wav) {
      const float x = sample * gain, x2 = x * x;
      sample = .995f * x / std::sqrt(std::sqrt(1.f + x2 * x2));
    }
    out.after = spoken_level(wav, rate);
  }
  return out;
}

}  // namespace tm_voice
