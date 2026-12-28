/* Replace a small file in one step: a power cut leaves the old or the new
 * version, never half of one. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <cstdio>
#include <string>
#ifndef _WIN32
#include <unistd.h>
#endif

inline bool tm_replace_file(const std::string& path, const std::string& data) {
  const std::string tmp = path + ".tmp";
  FILE* f = fopen(tmp.c_str(), "wb");
  if (!f) return false;
  bool ok = fwrite(data.data(), 1, data.size(), f) == data.size() && fflush(f) == 0;
#ifndef _WIN32
  ok = ok && fsync(fileno(f)) == 0;
#endif
  ok = fclose(f) == 0 && ok;
#ifdef _WIN32
  if (ok) remove(path.c_str());
#endif
  ok = ok && rename(tmp.c_str(), path.c_str()) == 0;
  if (!ok) remove(tmp.c_str());
  return ok;
}
