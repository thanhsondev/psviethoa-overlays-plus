/* Reads the whole screen and keeps a translation for every text in its place.
 * One background thread. It only asks and publishes, the service owns the settings.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "tm_translate.h"

#include <array>
#include <string>
#include <vector>

struct TmScreenAsk {
  bool menus = false;        /* translate everything on the screen */
  bool busy = false;         /* dialogue is waiting: it goes first */
  std::string game;
  TmTrConfig tr;
  float min_conf = .68f;
  std::vector<std::array<int, 4>> skip;   /* x, y, w, h: read as subtitles */
  int lent = 0;              /* subtitle frames in which a menu stands now: not in `skip` */

  unsigned line = 0;         /* the subtitle to match, 0 = none */
  std::array<int, 4> box{};
  int rows = 1;
  std::string words;         /* as the game shows it */
};

void tm_screen_start(TmScreenAsk (*ask)());
void tm_screen_stop();

/* One line per text, see GET /api/tm/screen.txt.  `seq` changes with it. */
std::string tm_screen_txt(unsigned* seq);
/* Look at a subtitle that was just read. Its translation comes later under the
 * same number and then knows its place at once. */
void tm_screen_measure_line(unsigned line, const std::array<int, 4>& box, int rows, const std::string& words);
/* The same fields for that subtitle, "-" when it cannot be measured, or empty
 * when it was not looked at yet. */
std::string tm_screen_line_look(unsigned line);
/* A quick look at the whole screen: does this line belong to a menu? `others`
 * gets the number of other texts, -1 when there was no picture. */
bool tm_screen_menu_open(const std::array<int, 4>& line, int* others);
/* {"items":..,"read_ms":..} for the state endpoint. */
std::string tm_screen_json();
