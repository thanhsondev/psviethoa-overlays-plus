// What is remembered about the first minutes of a build, over a restart.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <string>
#include "../overlay/common/psvh_start_guard.h"

int main() {
  const std::string note = "build/start_guard_note.txt", awake = "build/start_guard_awake";
  const psvh_guard_t g = {note.c_str(), awake.c_str()};
  psvh_guard_note_t n;
  auto restart = [&] { remove(awake.c_str()); };   // memory is empty after it
  auto state = [&] { return psvh_guard_read(&g, &n) ? std::string(n.state) : std::string(); };
  remove(note.c_str());
  restart();

  // Never run: nothing happened, nothing is known.
  assert(!psvh_guard_died(&g, &n) && state().empty());

  // Sent twice without a restart: the first copy was replaced, no panic.
  assert(psvh_guard_try(&g, "b3 aaaa fw12.70", "tìm hình của game") == 1 && state() == "trying");
  assert(!psvh_guard_died(&g, &n));

  // The console went down in that step.
  restart();
  assert(psvh_guard_died(&g, &n));
  assert(std::string(n.stage) == "tìm hình của game" && std::string(n.build) == "b3 aaaa fw12.70");
  assert(psvh_guard_write(&g, n.build, "idle", n.stage) == 0);
  assert(!psvh_guard_died(&g, &n));                // said once, not at every start

  // The player tries again and it holds: the build is proven and writes no more.
  assert(psvh_guard_try(&g, "b3 aaaa fw12.70", "tìm hình của game") == 1);
  assert(psvh_guard_write(&g, "b3 aaaa fw12.70", "ok", "đọc hình của game") == 0);
  restart();
  assert(!psvh_guard_died(&g, &n));
  assert(psvh_guard_try(&g, "b3 aaaa fw12.70", "tìm hình của game") == 0 && state() == "ok");

  // An update or another firmware starts over.
  assert(psvh_guard_try(&g, "b3 aaaa fw13.00", "x") == 1 && state() == "trying");
  assert(psvh_guard_write(&g, "b3 aaaa fw13.00", "ok", "x") == 0);
  assert(psvh_guard_try(&g, "b4 bbbb fw13.00", "x") == 1);

  // Switched off in good order, then the PS5 is turned off.
  assert(psvh_guard_write(&g, "b4 bbbb fw13.00", "idle", "x") == 0);
  restart();
  assert(!psvh_guard_died(&g, &n));

  // No room for the mark in memory: say nothing instead of a panic every time.
  const psvh_guard_t blind = {note.c_str(), "build/no-such-folder/awake"};
  assert(psvh_guard_try(&blind, "b5 cccc fw13.00", "x") == 0);
  assert(!psvh_guard_died(&blind, &n) && state() == "idle");

  // A damaged or foreign note is no panic either.
  FILE* f = fopen(note.c_str(), "w");
  fputs("stage=\n\nbuild", f);
  fclose(f);
  assert(!psvh_guard_died(&g, &n));
  remove(note.c_str());
  puts("PASS a build that took the console down is noticed after the restart, once");
}
