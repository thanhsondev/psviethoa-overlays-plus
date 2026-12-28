/* Controller shortcut detection, kept free of PS5 headers so it can be tested
 * on a PC (tests/test_combo_main.cpp).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <cstdint>

namespace psvh {

/* Every digital button a combo can name. Other bits are ignored. */
constexpr uint32_t kComboButtons = 0x0010FFFEu;

/* Fires once when exactly `combo` has been held for hold_ms. Any extra button
 * means the player is fighting or steering, so the timer starts over. All combo
 * buttons must be released before it can fire again. */
struct ComboHold {
    uint64_t since = 0;
    bool fired = false;

    void reset() { since = 0; fired = false; }

    bool update(uint32_t held, uint32_t combo, int hold_ms, uint64_t now) {
        held &= kComboButtons;
        if (!combo || !(held & combo)) { reset(); return false; }
        if (fired) return false;
        if (held != combo) { since = 0; return false; }
        if (!since) since = now ? now : 1;
        if (hold_ms > 0 && now - since < (uint64_t)hold_ms) return false;
        fired = true;
        return true;
    }
};

}  // namespace psvh
