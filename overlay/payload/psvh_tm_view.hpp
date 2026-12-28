/* In-game narration view state. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <cstdint>
#include <cstring>

namespace tm_view {

constexpr int welcome_seconds = 5;
constexpr int banner_w = 510;
constexpr int banner_wide = 600;
constexpr int banner_h = 104;
constexpr int control_h = 100;
constexpr int edge = 56;

inline int controls_y(int y, int h) {
    // Prefer the upper edge. If the selection crosses it, use the larger gap.
    return y >= edge + control_h + 12 || y >= 1080 - y - h
        ? edge : 1080 - edge - control_h;
}

struct Box {
    float x, y, w, h;
    unsigned changes(Box next) {
        unsigned diff = (x != next.x) | ((y != next.y) << 1) |
                        ((w != next.w) << 2) | ((h != next.h) << 3);
        *this = next;
        return diff;
    }
};
constexpr int module_px = 5;
constexpr int quiet_px = 4 * module_px;
constexpr int card_width = 392;
constexpr int card_height = 392;

inline bool lan_address(const char* ip) {
    return ip && *ip && strcmp(ip, "Offline") && strcmp(ip, "0.0.0.0") && strncmp(ip, "127.", 4);
}

struct CardTimer {
    int pending;
    uint64_t until;

    int update(uint64_t now, bool blocked, bool dismiss) {
        if (blocked) {
            until = 0; // Close an existing card, keep a queued request for when the menu closes.
            return 0;
        }
        if (pending) {
            until = now + pending * 1000u;
            pending = 0;
        }
        if (dismiss || now >= until) until = 0;
        if (!until) return 0;
        return (int)((until - now + 999) / 1000);
    }
};

struct Layout {
    int size, y, x0, y0, width, height;
    bool cover;

    bool matches(const Layout& o) const {
        return size == o.size && y == o.y && cover == o.cover &&
               x0 == o.x0 && y0 == o.y0 && width == o.width && height == o.height;
    }
};

// Top of the translation when it does not cover the game's own line. It keeps
// the chosen height unless that would touch the line (y0, height), then it
// moves above it, or below when there is no room above.
inline float beside(float bottom, float h, int y0, int height) {
    constexpr float space = 14, top = 24, low = 1060;
    float y = bottom - h;
    if (height > 0 && y < y0 + height + space && y + h + space > y0) {
        y = y0 - space - h;
        if (y < top) y = y0 + height + space;
    }
    return y + h > low ? low - h : y < top ? top : y;
}

/* Where a subtitle breaks. The overlay decides this itself: the text widget of
 * the console breaks wherever its box ends and leaves single words behind.
 * A line that fits stays whole; longer text is cut into even lines, after a
 * comma or full stop when there is one nearby. */
constexpr int max_sub_lines = 4;
struct Lines {
    int count;
    struct Part { int at, bytes; float width; } part[max_sub_lines];
    float width() const {
        float w = 0;
        for (int i = 0; i < count; ++i) if (part[i].width > w) w = part[i].width;
        return w;
    }
};

// `measure(begin, end)` returns the width of a word without spaces.
template<class Measure>
Lines break_lines(const char* text, float limit, float space, Measure measure) {
    constexpr int max_words = 200;
    static int at[max_words], end[max_words];
    static float upto[max_words + 1];     // width of the first i words, no spaces
    int n = 0;
    upto[0] = 0;
    for (const char* p = text; *p && n < max_words;) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
        if (!*p) break;
        const char* q = p;
        while (*q && *q != ' ' && *q != '\t' && *q != '\r' && *q != '\n') ++q;
        at[n] = (int)(p - text);
        end[n] = (int)(q - text);
        upto[n + 1] = upto[n] + measure(p, q);
        ++n;
        p = q;
    }
    Lines out{};
    if (!n) return out;
    auto width = [&](int from, int to) { return upto[to] - upto[from] + space * (to - from - 1); };
    auto clause_end = [&](int word) {
        const char c = text[end[word] - 1];
        return c == '.' || c == ',' || c == '!' || c == '?' || c == ';' || c == ':';
    };
    static float cost[max_sub_lines + 1][max_words + 1];
    static short from[max_sub_lines + 1][max_words + 1];
    constexpr float never = 1e30f;
    const int most = n < max_sub_lines ? n : max_sub_lines;   // a line holds at least one word
    int lines = width(0, n) <= limit ? 1 : (int)(width(0, n) / limit) + 1;
    for (;; ++lines) {
        if (lines > most) lines = most;
        const float even = width(0, n) / lines;
        for (int k = 0; k <= lines; ++k)
            for (int i = 0; i <= n; ++i) cost[k][i] = never;
        cost[0][0] = 0;
        for (int k = 1; k <= lines; ++k)
            for (int i = k; i <= n; ++i)
                for (int j = i - 1; j >= k - 1; --j) {
                    const float w = width(j, i);
                    if (w > limit && i - j > 1) break;
                    if (cost[k - 1][j] >= never) continue;
                    const float off = (w - even) / limit;
                    float c = cost[k - 1][j] + off * off;
                    if (i < n && !clause_end(i - 1)) c += .012f;
                    if (c < cost[k][i]) { cost[k][i] = c; from[k][i] = (short)j; }
                }
        if (cost[lines][n] < never || lines == most) break;
    }
    out.count = lines;
    if (cost[lines][n] >= never) {        // far too long: fill the lines from the top
        for (int k = 0, i = 0; k < lines; ++k) {
            int j = i + 1;
            while (j < n && (k == lines - 1 || width(i, j + 1) <= limit)) ++j;
            out.part[k] = {at[i], end[j - 1] - at[i], width(i, j)};
            i = j;
        }
        return out;
    }
    for (int k = lines, i = n; k > 0; --k) {
        const int j = from[k][i];
        out.part[k - 1] = {at[j], end[i - 1] - at[j], width(j, i)};
        i = j;
    }
    return out;
}

// Keep a valid UTF-8 prefix even when a long bilingual subtitle fills the buffer.
template<size_t N>
void copy_text(char (&dst)[N], const char* src) {
    size_t n = strlen(src);
    if (n >= N) {
        n = N - 1;
        while (n && (src[n] & 0xc0) == 0x80) --n;
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

}  // namespace tm_view
