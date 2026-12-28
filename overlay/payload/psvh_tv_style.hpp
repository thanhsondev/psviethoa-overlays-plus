/* PS5 TV layout in 1920 x 1080 scene coordinates. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

namespace tv_style {

struct Rgb { float r, g, b; };
// Neutral graphite surfaces; the pink of the PSVH mark is the only accent.
constexpr Rgb ink    = {0.067f, 0.067f, 0.075f};
constexpr Rgb panel  = {0.090f, 0.090f, 0.100f};
constexpr Rgb focus  = {0.212f, 0.168f, 0.200f};
constexpr Rgb accent = {1.000f, 0.545f, 0.667f};
constexpr Rgb bright = {0.957f, 0.949f, 0.941f};
constexpr Rgb muted  = {0.665f, 0.655f, 0.685f};
constexpr Rgb groove = {0.270f, 0.262f, 0.285f};
constexpr Rgb active = {0.420f, 0.820f, 0.620f};
constexpr Rgb gold   = {0.950f, 0.760f, 0.500f};

// A short, bounded ease-out. There is no timer thread or property write at rest.
constexpr float ease_out(float t) {
    return t <= 0 ? 0 : t >= 1 ? 1 : 1 - (1-t)*(1-t)*(1-t);
}

constexpr float ease_smooth(float t) {
    return t <= 0 ? 0 : t >= 1 ? 1 : t*t*(3 - 2*t);
}
enum Curve : unsigned char { CURVE_OUT, CURVE_SMOOTH };

struct Slide {
    float from, to, value;
    unsigned elapsed, duration, wait;
    Curve curve;

    void start(float a, float b, unsigned ms, unsigned delay = 0, Curve c = CURVE_OUT) {
        *this = {a, b, a, 0, a == b ? 0u : ms, a == b ? 0u : delay, c};
        if (!duration) value = b;
    }
    bool active() const { return elapsed < duration; }
    bool step(unsigned ms) {
        if (elapsed >= duration) return false;
        if (wait >= ms) { wait -= ms; return false; }
        ms -= wait;
        wait = 0;
        elapsed += ms < duration - elapsed ? ms : duration - elapsed;
        const float t = (float)elapsed / duration;
        const float k = curve == CURVE_SMOOTH ? ease_smooth(t) : ease_out(t);
        float next = elapsed == duration ? to : from + (to - from) * k;
        if (next == value) return false;
        value = next;
        return true;
    }
};

constexpr float notice_y(unsigned elapsed, unsigned remaining) {
    if (remaining < 200) return -14 * (1 - ease_out(remaining / 200.0f));
    return -22 * (1 - ease_out(elapsed / 320.0f));
}

constexpr int rows = 11;
constexpr int left = 80, top = 60, width = 640, pad = 24;
constexpr int banner = 124, bar = 40, header = banner + bar, rail = 2, gap = 8;
constexpr int row = 38, info = 52, keys = 32, footer = 60, value = 240;
constexpr int foot = info + keys + footer;
constexpr float hidden = -4000;
constexpr int row_top(int i) { return top + header + rail + gap + i * row; }
constexpr int used(int count) { return count < 1 ? 1 : count > rows ? rows : count; }
constexpr int info_top(int count) { return row_top(used(count)) + gap; }
constexpr int height(int count) { return info_top(count) + foot - top; }
static_assert(top + height(rows) <= 1026, "TV safe area");
// The menu sits in the top left corner, so most subtitles can stay visible.
constexpr bool menu_covers(float x, float y) {
    return x < left + width + 8 && y < top + height(rows) + 8;
}

// Lists are cut into named groups. A heading takes one line but no cursor stop.
struct Section { int at; const char* vi; const char* en; };
struct Sections {
    const Section* list;
    int n;

    int lines(int count) const { return count > 0 ? line_of(count - 1) + 1 : 0; }
    int line_of(int item) const {
        int line = item;
        for (int i = 0; i < n; ++i) line += list[i].at <= item;
        return line;
    }
    // The item on a line, or -(k + 1) for the heading of section k.
    int item_at(int line) const {
        for (int i = n - 1; i >= 0; --i) {
            if (line == list[i].at + i) return -(i + 1);
            if (line > list[i].at + i) return line - i - 1;
        }
        return line;
    }
    // Keep the cursor visible, together with the heading right above it.
    int scroll_to(int item, int scroll, int count) const {
        const int line = line_of(item), first = line > 0 && item_at(line - 1) < 0 ? line - 1 : line;
        const int last = lines(count) - rows;
        if (scroll > last) scroll = last;
        if (scroll > first) scroll = first;
        if (scroll < line - rows + 1) scroll = line - rows + 1;
        return scroll < 0 ? 0 : scroll;
    }
};

struct MenuLayout {
    int used_rows;
    int selected;
    int tab;
    int tabs;

    bool resize(int count) {
        int n = used(count);
        if (used_rows == n) return false;
        used_rows = n;
        return true;
    }
    bool move(int cursor, int scroll, int count) {
        int pos = cursor >= 0 && cursor < count ? cursor - scroll : -1;
        if (pos < 0 || pos >= rows) pos = -1;
        if (pos == selected) return false;
        selected = pos;
        return true;
    }
    bool page(int index, int total) {
        if (index == tab && total == tabs) return false;
        tab = index;
        tabs = total;
        return true;
    }
};

// Everything that moves in the menu. No Mono here, so the PC tests cover it.
struct MenuPose {
    float x, info, focus, marker, list;
    float name[rows], state[rows], level[rows];
};

struct MenuMotion {
    static constexpr float roll_top = top + header + rail;

    Slide enter, roll, focus, marker, list;
    Slide line[rows], indent[rows], level[rows];
    int selected;
    bool closing;

    void open(int count) {
        closing = false;
        enter.start(-(left + width), 0, 280);
        roll.start(roll_top, (float)info_top(count), 320, 120);
        list.start(0, 0, 0);
        for (auto& l : line) l.start(-20, 0, 220);
    }
    void close() {
        closing = true;
        enter.start(enter.value, -(left + width), 176, 0, CURVE_SMOOTH);
    }
    // Rows cascade in from the side of the tab that was opened.
    void change_page(int dir) {
        for (int i = 0; i < rows; ++i) line[i].start(dir < 0 ? -20 : 20, 0, 180, i * 12);
    }
    void resize(int count) {
        roll.start(roll.value, (float)info_top(count), 180, roll.wait);
    }
    void scroll(int dir) { list.start(dir < 0 ? -gap : gap, 0, 128); }
    // The marker runs ahead of the highlight, which gives the glide some weight.
    void select(int pos, bool glide) {
        const float y = pos < 0 ? hidden : (float)row_top(pos);
        glide = glide && selected >= 0 && pos >= 0;
        focus.start(glide ? focus.value : y, y, 160);
        marker.start(glide ? marker.value : y, y, 96);
        for (int i = 0; i < rows; ++i) {
            const float x = i == pos ? 6 : 0;
            if (indent[i].to != x) indent[i].start(indent[i].value, x, 128);
        }
        selected = pos;
    }
    // Switch knobs and slider fills travel to a new value of the same setting.
    void set_level(int i, float v, bool glide) {
        if (glide && level[i].to == v) return;
        level[i].start(glide ? level[i].value : v, v, 144);
    }
    // Rows appear only after the panel has unrolled far enough to hold them.
    bool shown(float y) const { return y >= top && y + row <= roll.value + 0.5f; }

    void step(unsigned ms) {
        enter.step(ms);
        if (closing) return;
        roll.step(ms);
        focus.step(ms);
        marker.step(ms);
        list.step(ms);
        for (int i = 0; i < rows; ++i) {
            if (shown(row_top(i))) line[i].step(ms);
            indent[i].step(ms);
            level[i].step(ms);
        }
    }
    bool active() const {
        if (enter.active() || closing) return true;
        if (roll.active() || focus.active() || marker.active() || list.active()) return true;
        for (int i = 0; i < rows; ++i)
            if (indent[i].active() || level[i].active() || (line[i].active() && shown(row_top(i)))) return true;
        return false;
    }
    MenuPose pose() const {
        MenuPose p{};
        p.x = enter.value;
        p.info = roll.value;
        p.focus = shown(focus.value) ? focus.value : hidden;
        p.marker = shown(marker.value) ? marker.value : hidden;
        p.list = list.value;
        for (int i = 0; i < rows; ++i) {
            const bool on = shown(row_top(i));
            p.name[i] = on ? left + pad + line[i].value + indent[i].value : hidden;
            p.state[i] = on ? left + width - pad - value + line[i].value : hidden;
            p.level[i] = level[i].value;
        }
        return p;
    }
};

// Every row owns two small rectangles, `a` and `b`. They draw its control.
enum RowKind : unsigned char { ROW_TEXT, ROW_SWITCH, ROW_SLIDER, ROW_HEAD };
struct Bar { float x, y, w, h; };
constexpr float switch_w = 38, switch_h = 18, knob = 14, slider_w = 96;
constexpr float state_shift(RowKind k) {
    return k == ROW_SWITCH ? -(switch_w + 12) : k == ROW_SLIDER ? -(slider_w + 14) : 0;
}
// `slide` is the row's sideways motion, `text` the width of a heading.
constexpr void row_bars(RowKind kind, int i, float slide, float level, float text, Bar& a, Bar& b) {
    const float right = left + width - pad + slide, mid = row_top(i) + (row - 2) / 2.0f;
    a = b = {hidden, 0, 1, 1};
    if (kind == ROW_SWITCH) {
        a = {right - switch_w, mid - switch_h / 2, switch_w, switch_h};
        b = {a.x + 2 + level * (switch_w - knob - 4), mid - knob / 2, knob, knob};
    } else if (kind == ROW_SLIDER) {
        a = {right - slider_w, mid - 2, slider_w, 4};
        b = {a.x, a.y, level * slider_w < 2 ? 2 : level * slider_w, 4};
    } else if (kind == ROW_HEAD) {
        const float side = (width - 2 * pad - text) / 2 - 14;
        a = {left + pad + slide, mid, side, 1};
        b = {right - side, mid, side, 1};
    }
}

}  // namespace tv_style
