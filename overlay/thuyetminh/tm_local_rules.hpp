// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "tm_translate.h"

#include <algorithm>
#include <cctype>
#include <utility>

// Substitutions are applied to the raw machine translation after cache lookup.
// Match complete words, longest first, and never reprocess replacement text.
inline std::string tm_local_apply_rules(const std::string& raw, const std::string& src, const TmTrConfig& cfg) {
  if (cfg.extra_prompt.empty() && !cfg.style) return raw;
  using Rule = std::pair<std::string, std::string>;
  std::vector<Rule> rules;
  auto trim = [](const std::string& s) {
    const size_t begin = s.find_first_not_of(" \r\n\t");
    return begin == std::string::npos ? std::string() : s.substr(begin, s.find_last_not_of(" \r\n\t") - begin + 1);
  };
  const auto& prompt = cfg.extra_prompt;
  for (size_t pos = 0; pos < prompt.size();) {
    const size_t end = prompt.find(';', pos);
    auto item = prompt.substr(pos, end - pos);
    pos = end == std::string::npos ? prompt.size() : end + 1;
    size_t eq = item.find('=');
    if (eq == std::string::npos) continue;
    auto key = trim(item.substr(0, eq)), value = trim(item.substr(eq + 1));
    if (!key.empty() && !value.empty() && key.size() <= 80 && value.size() <= 80)
      rules.emplace_back(key, value);
    if (rules.size() == 16) break;
  }
  auto word = [](unsigned char ch) { return ch >= 128 || std::isalnum(ch) || ch == '_'; };
  if (cfg.style > 0 && cfg.style <= 3) {
    static const char* first[] = {"", "cha", "ta", "tôi"};
    static const char* second[] = {"", "con", "ngươi", "bạn"};
    std::string lower = src;
    for (char& ch : lower) if (!word(ch)) ch = ' '; else if (ch >= 'A' && ch <= 'Z') ch += 32;
    lower = " " + lower + " ";
    auto pronoun = [&](std::string key, std::string value) {
      rules.emplace_back(key, value);
      key[0] -= 32;
      value[0] -= 32;
      rules.emplace_back(key, value);
    };
    if (lower.find(" i ") != std::string::npos || lower.find(" me ") != std::string::npos)
      pronoun("tôi", first[cfg.style]);
    if (lower.find(" you ") != std::string::npos) {
      for (auto key : {"anh", "cô", "bạn", "cậu", "ngươi"}) pronoun(key, second[cfg.style]);
    }
  }
  std::stable_sort(rules.begin(), rules.end(), [](const Rule& a, const Rule& b) {
    return a.first.size() > b.first.size();
  });
  std::string out;
  for (size_t pos = 0; pos < raw.size();) {
    bool matched = false;
    if (!pos || !word(raw[pos - 1])) {
      for (const auto& [key, value] : rules) {
        if (raw.compare(pos, key.size(), key)) continue;
        size_t end = pos + key.size();
        if (end < raw.size() && word(raw[end])) continue;
        out += value;
        pos = end;
        matched = true;
        break;
      }
    }
    if (!matched) out += raw[pos++];
    if (out.size() > 2048) return raw;
  }
  return out;
}
