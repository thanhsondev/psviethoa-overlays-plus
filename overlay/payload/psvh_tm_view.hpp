/* In-game narration view state. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <cstdint>
#include <cstring>
#include <initializer_list>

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

/* Width of a letter in the system font, close enough to place lines with. */
inline unsigned next_u8_cp(const char*& p) {
    unsigned char c = (unsigned char)*p++;
    if (c < 0x80) return c;
    int n = (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : 4;
    unsigned cp = n == 2 ? (c & 0x1F) : n == 3 ? (c & 0x0F) : (c & 0x07);
    for (int k = 1; k < n && *p; k++) {
        if (((unsigned char)*p & 0xC0) != 0x80) break;
        cp = (cp << 6) | ((unsigned char)*p++ & 0x3F);
    }
    return cp;
}

/* "ậ" -> 'a': an accent does not change the width of its letter. */
inline unsigned base_letter(unsigned cp) {
    if (cp < 0xC0) return cp;
    struct Range { unsigned short from, to; char upper; };
    static constexpr Range latin[] = {{0xC0, 0xC5, 'A'}, {0xC8, 0xCB, 'E'}, {0xCC, 0xCF, 'I'}, {0xD2, 0xD6, 'O'},
                                      {0xD9, 0xDC, 'U'}, {0xDD, 0xDD, 'Y'}};
    for (const Range& r : latin) {
        if (cp >= r.from && cp <= r.to) return (unsigned)r.upper;
        if (cp >= r.from + 32u && cp <= r.to + 32u) return (unsigned)r.upper + 32;
    }
    static constexpr Range pairs[] = {{0x102, 0x103, 'A'}, {0x110, 0x111, 'D'}, {0x128, 0x129, 'I'}, {0x168, 0x169, 'U'},
                                      {0x1A0, 0x1A1, 'O'}, {0x1EA0, 0x1EB7, 'A'}, {0x1EB8, 0x1EC7, 'E'},
                                      {0x1EC8, 0x1ECB, 'I'}, {0x1ECC, 0x1EE3, 'O'}, {0x1EE4, 0x1EF1, 'U'},
                                      {0x1EF2, 0x1EF9, 'Y'}};
    if (cp == 0x1AF) return 'U';
    if (cp == 0x1B0) return 'u';
    for (const Range& r : pairs) if (cp >= r.from && cp <= r.to) return (unsigned)r.upper + (cp & 1 ? 32 : 0);
    return cp;
}

/* The system font SST, measured: heights and widths for a size of one. */
constexpr float font_cap = .714f, font_up = 1.077f, font_line = 1.307f;

inline float cp_advance_em(unsigned cp, bool bold) {
    static constexpr short bold_w[95] = {
        260, 317, 449, 605, 569, 848, 730, 263, 333, 333, 444, 553, 305, 396, 305, 489, 631, 446, 557,
        558, 598, 561, 603, 523, 609, 603, 361, 361, 553, 553, 553, 497, 959, 717, 659, 622, 733, 559,
        537, 735, 721, 302, 360, 650, 521, 925, 737, 777, 637, 777, 653, 568, 543, 710, 679, 980, 656,
        673, 603, 333, 489, 333, 553, 488, 461, 583, 642, 479, 643, 590, 350, 641, 632, 282, 282, 573,
        282, 946, 632, 630, 642, 642, 397, 492, 367, 632, 564, 864, 556, 566, 511, 333, 465, 333, 553};
    static constexpr short plain_w[95] = {
        260, 305, 391, 555, 539, 804, 713, 242, 310, 310, 413, 539, 279, 400, 279, 493, 613, 398, 531,
        533, 583, 548, 581, 495, 582, 581, 335, 335, 539, 539, 539, 464, 930, 668, 618, 605, 699, 540,
        504, 717, 694, 263, 314, 592, 504, 872, 701, 754, 601, 754, 623, 542, 542, 675, 627, 953, 598,
        611, 582, 310, 493, 310, 539, 465, 465, 554, 613, 490, 613, 567, 335, 611, 598, 251, 251, 515,
        251, 913, 598, 602, 613, 613, 352, 469, 354, 598, 510, 802, 502, 512, 491, 310, 465, 310, 539};
    if (cp >= 0x0300 && cp <= 0x036F) return 0.0f;      // combining accents
    if (cp == '\t') cp = ' ';
    cp = base_letter(cp);
    if (cp >= 32 && cp < 127) return (bold ? bold_w : plain_w)[cp - 32] / 1000.0f;
    return cp == 0x2026 ? 0.95f : 0.6f;
}

/* Empty space in front of a letter: round and straight letters line up. */
inline float cp_bearing_em(unsigned cp) {
    static constexpr signed char space[62] = {
        48, 6, 34, 24, 18, 35, 47, 33, 38, 36, 2, 83, 54, 83, 83, 83, 54, 83, 83, 2, 83,
        83, 83, 83, 56, 83, 56, 83, 45, 12, 72, 3, 36, 2, 1, 42, 45, 76, 51, 51, 50, 10,
        50, 76, 75, -36, 76, 76, 76, 76, 51, 76, 51, 76, 42, 14, 71, 5, 23, 9, 5, 41};
    cp = base_letter(cp);
    const int i = cp >= '0' && cp <= '9' ? (int)cp - '0' : cp >= 'A' && cp <= 'Z' ? (int)cp - 'A' + 10
                : cp >= 'a' && cp <= 'z' ? (int)cp - 'a' + 36 : -1;
    return i < 0 ? 0.05f : space[i] / 1000.0f;
}

/* Where a subtitle breaks. The overlay decides this itself: the text widget of
 * the console breaks wherever its box ends and leaves single words behind.
 * A line that fits stays whole; longer text is cut into even lines, after a
 * comma or full stop when there is one nearby. */
constexpr int max_sub_lines = 4, max_lines = 8;
struct Lines {
    int count;
    struct Part { int at, bytes; float width; } part[max_lines];
    float width() const {
        float w = 0;
        for (int i = 0; i < count; ++i) if (part[i].width > w) w = part[i].width;
        return w;
    }
};

// `measure(begin, end)` returns the width of a word without spaces.
template<class Measure>
Lines break_lines(const char* text, float limit, float space, Measure measure, int allowed = max_sub_lines) {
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
    static float cost[max_lines + 1][max_words + 1];
    static short from[max_lines + 1][max_words + 1];
    constexpr float never = 1e30f;
    const int most = n < allowed ? n : allowed;   // a line holds at least one word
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

/* A translation in the place of the game's own text. It is as large as the
 * original when it fits; otherwise a little smaller, then on one more line,
 * then smaller again. Nothing is ever cut off. */
struct Fit {
    float px, pitch;         // letter size and distance of the lines
    Lines lines;
    float width;
};

// `measure(begin, end)` returns the width of a word at a size of one pixel.
// `pitch` is the distance of the lines in the game, `extra` lines have room.
// `steady`: a subtitle. The next one must not be larger or smaller, so it takes
// another line first; there is always room above it.
template<class Measure>
Fit fit_text(const char* text, float px, int rows, float pitch, float width, float room, int extra, Measure measure,
             bool steady = false) {
    constexpr float space = .26f, tight = 1.2f;      // accents of two lines must not touch
    Fit out{};
    if (rows < 1) rows = 1;
    const float block = (rows - 1) * pitch + tight * px;
    const float column = width * 1.08f < room ? width * 1.08f : room;   // of a paragraph
    auto fits = [&](float size, int most, float limit) {
        if (most > max_lines) most = max_lines;
        out.px = size;
        out.lines = break_lines(text, limit / size, space, measure, most);
        out.width = out.lines.width() * size;
        out.pitch = out.lines.count <= rows && rows > 1 && pitch >= tight * size ? pitch : tight * size;
        return out.lines.count <= most && out.width <= limit * 1.005f;
    };
    if (steady) {
        const float usual = width * 1.15f > 900.0f ? width * 1.15f : 900.0f;
        if (rows > 1 && fits(px, rows, usual < room ? usual : room)) return out;
        for (int more = 0; more < 3; ++more) if (fits(px, rows + more, room)) return out;
    }
    struct Step { float from, to; int extra; };
    for (Step step : {Step{1, .85f, 0}, Step{1, .85f, extra}, Step{.85f, .6f, extra}})
        for (float k = step.from; k >= step.to - .001f; k -= .03f) {
            const float size = px * k;
            int most = rows + step.extra;
            // More lines than before: only as many as the old block can hold.
            while (rows > 1 && most > rows && most * tight * size > block + step.extra * tight * px) --most;
            if (rows > 1 && rows * tight * size > block * 1.06f) continue;
            // A paragraph keeps its width, a label may grow to the side.
            if (fits(size, most, rows > 1 ? column : room)) return out;
            if (rows > 1 && k < .9f && fits(size, most, room)) return out;
        }
    fits(px * .6f, max_lines, room > width ? room : width);
    return out;
}

inline float word_width(const char* p, const char* end, bool bold) {
    float w = 0;
    while (p < end) w += cp_advance_em(next_u8_cp(p), bold);
    return w;
}

/* Where the lines of a translation stand: `first` is the base line of the top
 * one. A subtitle grows upwards, a menu text grows downwards. */
struct Stand {
    Fit fit;
    int px;
    float first;
};
inline Stand stand_text(const char* text, float px, int rows, float base, float pitch, float width, float room, int extra,
                        bool middle, bool subtitle, bool bold) {
    Stand out{};
    out.fit = fit_text(text, px, rows, pitch, width, room, extra,
                       [&](const char* p, const char* end) { return word_width(p, end, bold); }, subtitle);
    const int n = out.fit.lines.count;
    out.px = (int)(out.fit.px + 0.5f);
    const float shrunk = font_cap * (px - out.fit.px), last = base + (rows - 1) * pitch;
    out.first = base - (n == 1 && rows == 1 ? shrunk * 0.5f : shrunk);
    if (subtitle && n > rows) out.first = last - (n - 1) * out.fit.pitch;
    else if ((subtitle || middle) && n < rows) out.first = (base + last - (n - 1) * out.fit.pitch) * 0.5f;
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
