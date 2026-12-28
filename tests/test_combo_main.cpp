/* SPDX-License-Identifier: GPL-3.0-or-later */
#undef NDEBUG
#include "../overlay/payload/psvh_combo.hpp"
#include <cassert>
#include <cstdio>

int main() {
  constexpr uint32_t L3 = 2, R3 = 4, L2 = 0x100, L1 = 0x400, R1 = 0x800;
  psvh::ComboHold c;
  // Fires once after the hold time, then needs a full release.
  assert(!c.update(L1 | R1, L1 | R1, 800, 1000));
  assert(!c.update(L1 | R1, L1 | R1, 800, 1799));
  assert(c.update(L1 | R1, L1 | R1, 800, 1800));
  assert(!c.update(L1 | R1, L1 | R1, 800, 5000));
  assert(!c.update(L1, L1 | R1, 800, 5100));
  assert(!c.update(L1 | R1, L1 | R1, 800, 9000));
  assert(!c.update(0, L1 | R1, 800, 9100));
  assert(!c.update(L1 | R1, L1 | R1, 800, 9200));
  assert(c.update(L1 | R1, L1 | R1, 800, 10000));
  // An extra gameplay button restarts the timer.
  c.reset();
  assert(!c.update(L1 | R1, L1 | R1, 800, 1000));
  assert(!c.update(L1 | R1 | L2, L1 | R1, 800, 1700));
  assert(!c.update(L1 | R1, L1 | R1, 800, 1900));
  assert(!c.update(L1 | R1, L1 | R1, 800, 2600));
  assert(c.update(L1 | R1, L1 | R1, 800, 2700));
  // Zero hold fires at once; an empty combo is disabled; unknown bits are ignored.
  c.reset();
  assert(c.update(L3 | R3, L3 | R3, 0, 0));
  c.reset();
  assert(!c.update(L3 | R3, 0, 0, 10));
  assert(c.update(L3 | R3 | 0x80000000u, L3 | R3, 0, 10));
  puts("PASS controller shortcuts");
}
