#pragma once
#include "config.hpp"
#include <cstring>

// Geometry and frame sampling are independent of the PS5 widget runtime.
namespace hud {
struct Metric {
    const char* name;
    const char* placeholder;
    int chars;
};
constexpr Metric metrics[METRIC_COUNT] = {
    {"FPS","--",3}, {"CPU","--°C",5}, {"LOAD","--%",5}, {"CCLK","---- MHz",9},
    {"GPU","--°C",5}, {"GCLK","---- MHz",9}, {"RAM","-- GB",10}, {"VRAM","-- GB",7},
    {"SSD","--°C",5}, {"FAN","--%",5}, {"PWR","--- W",6}, {"IP","Offline",15}
};

struct Item {
    MetricType type;
    float x, y, title, value;
    int row;
};
struct Plan {
    Item items[METRIC_COUNT];
    int count;
    float x, y, w, h, row_height;
};

inline float maxf(float a, float b) { return a > b ? a : b; }
inline float limit(float x, float hi) { return x > 0 ? (x < hi ? x : hi) : 0; }

// Text width estimates, in font sizes. The web preview uses the same numbers.
constexpr float title_em = 0.70f, value_em = 0.60f, gap_em = 0.35f, gutter_em = 0.80f;
constexpr float edge_pad = 8; // Edge bar: background margin beside the text.

inline Plan arrange(const OverlayConfig& c) {
    Plan p = {};
    if (!c.enabled) return p;
    const float fs = (float)c.font_size;
    const float gap = gap_em * fs, gutter = gutter_em * fs;
    // The edge bar touches the corner of the screen, whatever the offsets say.
    const bool edge = c.hud_layout == HUD_EDGE;
    const float ox = edge ? edge_pad : limit(c.offset_x, 400), oy = edge ? 0 : limit(c.offset_y, 200);
    const float available = 1920 - 2 * ox;
    const bool strip = c.hud_layout == HUD_HORIZONTAL || edge;
    const bool solo = c.hud_layout == HUD_FPS;
    float col_title[2] = {}, col_value[2] = {};
    for (int i = 0; i < METRIC_COUNT; i++) {
        const int id = c.order[i];
        if (id < 0 || id >= METRIC_COUNT || (solo ? id != METRIC_FPS : !c.metrics[id].enabled)) continue;
        Item& it = p.items[p.count];
        it.type = (MetricType)id;
        it.title = (float)strlen(metrics[id].name) * fs * title_em;
        it.value = metrics[id].chars * fs * value_em;
        const int col = c.hud_layout == HUD_GRID ? p.count % 2 : 0;
        col_title[col] = maxf(col_title[col], it.title);
        col_value[col] = maxf(col_value[col], it.value);
        ++p.count;
    }
    if (!p.count) return p;
    const float first = col_title[0] + gap + col_value[0];
    const bool grid = c.hud_layout == HUD_GRID && p.count > 1 &&
        first + gutter + col_title[1] + gap + col_value[1] <= available;
    float widths[METRIC_COUNT] = {};
    int row = 0;
    for (int i = 0; i < p.count; ++i) {
        Item& it = p.items[i];
        if (!strip) {
            const int col = grid ? i % 2 : 0;
            row = grid ? i / 2 : i;
            it.title = grid ? col_title[col] : maxf(col_title[0], col_title[1]);
            it.value = grid ? col_value[col] : maxf(col_value[0], col_value[1]);
        }
        const float w = it.title + gap + it.value;
        if (strip && widths[row] && widths[row] + gutter + w > available) ++row;
        it.row = row;
        it.x = widths[row] ? widths[row] + gutter : 0;
        widths[row] = it.x + w;
        p.w = maxf(p.w, widths[row]);
    }
    p.row_height = edge ? fs * 1.28f : maxf(fs * 1.28f, c.bar_height);
    p.h = p.row_height * (row + 1);
    const float inset = limit(oy, 1080 - p.h);
    const float align = c.position_horizontal == 1 ? 0.5f : c.position_horizontal == 2 ? 1 : 0;
    p.x = ox + (available - p.w) * align;
    p.y = c.position_vertical == 1 ? 1080 - p.h - inset : inset;
    for (int i = 0; i < p.count; ++i) {
        Item& it = p.items[i];
        it.x += p.x + (strip ? (p.w - widths[it.row]) * align : 0);
        it.y = p.y + it.row * p.row_height + (p.row_height - fs * 1.28f) * 0.5f;
        it.title += gap;
    }
    return p;
}

struct Value {
    char text[32];
    int level;
    bool changed(const char* next) const { return strcmp(text, next) != 0; }
    void remember(const char* next) {
        strncpy(text, next, sizeof(text) - 1);
        text[sizeof(text) - 1] = 0;
    }
};

// Seven-segment face, clockwise from the top, middle bar last.
struct Segment { int x, y, w, h; };
constexpr Segment segments[] = {
    {1,0,4,1}, {5,1,1,4}, {5,6,1,4}, {1,10,4,1}, {0,6,1,4}, {0,1,1,4}, {1,5,4,1}
};
inline unsigned digits(const char* text) {
    constexpr unsigned masks[] = {63,6,91,79,102,109,125,7,127,111};
    unsigned bits = 0;
    for (int i = 0; i < 3 && text[i]; ++i) {
        const char ch = text[i];
        bits |= (ch >= '0' && ch <= '9' ? masks[ch - '0'] : 64u) << (7 * i);
    }
    return bits;
}

inline bool valid_fps(float f) { return f >= 0.5f && f <= 245.0f; }

inline float read_sample(const unsigned char* buf, size_t n) {
    if (n < 32 || !buf[12]) return 0;
    uint32_t magic;
    float fps;
    memcpy(&magic, buf, sizeof(magic));
    memcpy(&fps, buf + 16, sizeof(fps));
    return magic == 0x4F465053u && valid_fps(fps) ? fps : 0;
}

inline float read_text(const char* s) {
    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') ++s;
    float f = 0, scale = 1;
    bool point = false;
    for (; *s && *s != ' ' && *s != '\n' && *s != '\t' && *s != '\r'; ++s) {
        if (*s == '.' && !point) { point = true; continue; }
        if (*s < '0' || *s > '9') return 0;
        if (point) {
            scale *= 0.1f;
            f += (*s - '0') * scale;
        } else {
            f = f * 10 + (*s - '0');
        }
    }
    return valid_fps(f) ? f : 0;
}

inline bool fresh(int64_t modified, int64_t now) {
    return now > 0 && modified > 0 && modified <= now + 1 && modified >= now - 3;
}

struct FrameCounter {
    uint64_t previous, time_ns;
    float fps;

    float sample(uint64_t frames, uint64_t now) {
        if (!time_ns || now <= time_ns || frames < previous || now - time_ns > 3000000000ULL) {
            fps = 0;
        } else {
            if (now - time_ns < 200000000ULL) return fps;
            float rate = (float)((frames - previous) * 1.e9 / (double)(now - time_ns));
            fps = valid_fps(rate) ? rate : 0;
        }
        previous = frames;
        time_ns = now;
        return fps;
    }
};
} // namespace hud
