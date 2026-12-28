/* The one choice a player makes: what happens to the dialogue of a game.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <cstring>

namespace tm_mode {

enum Mode { Off, Both, Subtitles, Voice, Vietnamese, count };
constexpr const char* names[count] = {"off", "both", "subs", "voice", "vi"};

struct Switches {
  bool enabled = true;
  bool speak = true;
  bool subtitles = true;
  int translate = 2;      // 0 = the game already speaks Vietnamese
  int translate_on = 2;   // 1 or 2: what to go back to after 0
};

inline Mode current(const Switches& s) {
  if (!s.enabled) return Off;
  if (!s.translate) return s.speak ? Vietnamese : Off;
  if (s.speak) return s.subtitles ? Both : Voice;
  return s.subtitles ? Subtitles : Off;
}

// Off and Vietnamese leave the other switches alone, so leaving them again
// brings back what the player had.
inline void apply(Switches& s, Mode mode) {
  s.enabled = mode != Off;
  if (mode == Off) return;
  s.speak = mode != Subtitles;
  if (mode == Vietnamese) {
    s.translate = 0;
    return;
  }
  s.translate = s.translate_on;
  s.subtitles = mode != Voice;
}

// Switched on with nothing left to do: start with everything.
inline void turn_on(Switches& s) {
  s.enabled = true;
  if (current(s) == Off) apply(s, Both);
}

inline Mode from_name(const char* name) {
  for (int i = 0; i < count; ++i)
    if (name && !strcmp(name, names[i])) return (Mode)i;
  return count;
}

}  // namespace tm_mode
