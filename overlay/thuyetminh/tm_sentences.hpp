/* Cuts a text into sentences: the translator knows single ones best. */
#pragma once
#include <string>
#include <vector>

namespace tm_sentences {

/* A paragraph is translated sentence by sentence. */
inline std::vector<std::string> sentences(const std::string& s) {
  std::vector<std::string> out;
  size_t from = 0;
  for (size_t i = 0; i + 2 < s.size(); ++i) {
    if ((s[i] != '.' && s[i] != '!' && s[i] != '?') || s[i + 1] != ' ') continue;
    if (i + 1 - from < 8 || s[i + 2] < 'A' || s[i + 2] > 'Z') continue;
    if (s[i] == '.') {
      if (s[i - 1] == '.') continue;                        // "Wait... Geralt?"
      size_t w = i;
      while (w > from && s[w - 1] != ' ') --w;
      const std::string last = s.substr(w, i - w);
      bool title = last.size() == 1;                         // initials
      for (const char* t : {"Mr", "Mrs", "Ms", "Dr", "St", "Lt", "Sgt", "Capt", "Gen", "Col", "Prof", "Jr", "Sr", "No", "vs"})
        title |= last == t;
      if (title) continue;
    }
    out.push_back(s.substr(from, i + 1 - from));
    from = i + 2;
  }
  out.push_back(s.substr(from));
  return out;
}

}  // namespace tm_sentences
