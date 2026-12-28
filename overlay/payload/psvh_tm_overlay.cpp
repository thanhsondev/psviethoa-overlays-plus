/* PSVIETHOA Thuyet Minh & Dich Game PS5 TV Overlay:
 *  - Startup shortcut and on-demand phone pairing card
 *  - Live Translated Vietnamese Subtitle Overlay (Cinema Bottom Bar OR Cover Game Box)
 *  - Debug Region Outlines & On-TV DualSense Region Editor
 *
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "psvh_tm_overlay.hpp"

#include "psvh_lang.h"
#include "psvh_pad.hpp"
#include "psvh_combo.hpp"
#include "psvh_qr.hpp"
#include "psvh_tm_menu.hpp"
#include "psvh_tm_view.hpp"
#include "psvh_tv_style.hpp"
#include "psvh_logo.hpp"
#include "config.hpp"
#include "../common/log.h"
#include "psvh_ui.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" long __syscall(long num, ...);

#define SYS_read       3
#define SYS_write      4
#define SYS_close      6
#define SYS_socket     97
#define SYS_connect    98
#define SYS_setsockopt 105

#define TM_AF_INET     2
#define TM_SOCK_STREAM 1
#define TM_SOL_SOCKET  0xffff
#define TM_SO_RCVTIMEO 0x1006
#define TM_SO_SNDTIMEO 0x1005
#define TM_ENGINE_PORT 8390

namespace {

uint64_t view_time_ms() {
    struct { long sec, nsec; } ts{};
    __syscall(232 /* clock_gettime */, 4 /* CLOCK_MONOTONIC */, &ts);
    return (uint64_t)ts.sec * 1000 + ts.nsec / 1000000;
}

constexpr float kOffscreen = -4000.0f;

struct bsd_sockaddr_in {
    uint8_t  sin_len;
    uint8_t  sin_family;
    uint16_t sin_port;
    uint32_t sin_addr;
    uint8_t  sin_zero[8];
};

long tm_http(const char* method, const char* path, const char* body, char* out,
             unsigned out_size) {
    long fd = __syscall(SYS_socket, TM_AF_INET, TM_SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct { long tv_sec; long tv_usec; } tv = {0, 80000};
    __syscall(SYS_setsockopt, fd, TM_SOL_SOCKET, TM_SO_RCVTIMEO, &tv, sizeof(tv));
    __syscall(SYS_setsockopt, fd, TM_SOL_SOCKET, TM_SO_SNDTIMEO, &tv, sizeof(tv));

    bsd_sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_len = sizeof(addr);
    addr.sin_family = TM_AF_INET;
    addr.sin_port = (uint16_t)(((TM_ENGINE_PORT & 0xFF) << 8) | ((TM_ENGINE_PORT >> 8) & 0xFF));
    addr.sin_addr = 0x0100007F;
    if (__syscall(SYS_connect, fd, &addr, sizeof(addr)) < 0) {
        __syscall(SYS_close, fd);
        return -1;
    }
    char req[512];
    unsigned blen = body ? (unsigned)strlen(body) : 0;
    int n = snprintf(req, sizeof(req), "%s %s HTTP/1.0\r\nContent-Length: %u\r\n\r\n%s", method,
                     path, blen, body ? body : "");
    if (n <= 0 || __syscall(SYS_write, fd, req, (unsigned)n) != n) {
        __syscall(SYS_close, fd);
        return -1;
    }
    static char raw[20480];
    unsigned total = 0;
    while (total + 1 < sizeof(raw)) {
        long r = __syscall(SYS_read, fd, raw + total, sizeof(raw) - 1 - total);
        if (r <= 0) break;
        total += (unsigned)r;
    }
    raw[total] = '\0';
    __syscall(SYS_close, fd);
    const char* b = strstr(raw, "\r\n\r\n");
    if (!b || strncmp(raw, "HTTP/1.", 7) != 0 || strncmp(raw + 9, "200", 3) != 0) return -1;
    b += 4;
    unsigned len = (unsigned)strlen(b);
    if (!out || !out_size) return (long)len;
    if (len + 1 > out_size) len = out_size - 1;
    memcpy(out, b, len);
    out[len] = '\0';
    return (long)len;
}

constexpr int kMax = 8;

struct TmRegion {
    int id, on, x, y, w, h;
    char name[64];
};

constexpr int k_items = 64, k_patches = 20;

/* One text of the game with its translation, a line of GET /api/tm/screen.txt. */
struct ScreenItem {
    int x, y, w, h;          // the patch over the original
    float anchor, base, pitch;
    int rows, extra, width, room, align, weight;
    float px, rim;
    unsigned ink, back[k_patches];
    int strips, back_rows;   // colours of the patch, 0 = no patch
    const char* text;        // inside s_screen
    uint64_t sig, words;     // of the whole line, and of the text alone
};
char s_screen[16384];

struct {
    bool engine_ok;
    bool enabled, debug, editing_remote;
    int count;
    TmRegion r[kMax];
    int poll_wait;
    unsigned dbg_sig;
    bool dbg_built;

    /* Live TV Subtitle state from /api/tm/overlay.txt */
    bool sub_built;
    bool sub_cfg_on;
    bool sub_cover;
    bool sub_show_src;
    int  sub_size;
    int  sub_y;
    int  sub_bg;
    char sub_color[16];
    int  sub_bx, sub_by, sub_bw, sub_bh;
    bool sub_active;
    char sub_src_tag[24];
    char sub_vi[640];
    char sub_src[480];

    /* Translations in the place, colours and size of the game's own text */
    bool match;              // subtitles too
    unsigned match_id, applied_match_id;
    int match_rows;
    enum { MATCH_GONE, MATCH_THERE, MATCH_UNCLEAR, MATCH_WAIT } match_state;
    ScreenItem match_at;     // where the original stands, for match_at_id
    unsigned match_at_id, match_wait_id;
    int match_waits;
    uint64_t applied_match, applied_match_at;
    unsigned screen_seq, screen_have;
    int item_count;
    ScreenItem item[k_items];
    uint64_t drawn[k_items], drawn_words[k_items]; // what each slot shows, 0 = free
    bool shown[k_items];     // a page appears in one go, not word by word
    float home_x[k_items][2];
    bool items_hidden;

    /* Cached applied subtitle style to avoid unnecessary Mono calls */
    int  applied_sub_size;
    int  applied_sub_bg;
    char applied_sub_color[16];
    char applied_vi[640];
    char applied_src[480];
    bool applied_sub_vis;
    bool sub_placed = false;
    float sub_px = 0, sub_py = 0; /* top left corner of the subtitle box */
    tm_view::Layout applied_layout;

    /* Startup & Menu QR Code Card state */
    bool welcome_shown;
    uint64_t welcome_until;
    float welcome_y;
    bool welcome_first;      // the address card, not a message of the engine
    bool notice_new;
    unsigned notice_seq;
    int notice_packs, notice_saved;
    char notice_code[16];
    bool qr_built;
    tm_view::CardTimer qr;
    int  qr_last_sec;
    char qr_built_url[96];
    unsigned last_qr_seq;
    bool have_qr_seq;

    /* Region editor */
    bool open;
    int sel;
    TmRegion e[kMax];
    int ecount;
    int hold_ticks;
    psvh::ComboHold combo;
    bool edit_built;
    int built_sel;
    int built_count;
    bool open_requested;
    bool wait_release;
    int reopen_cooldown;
} s;

PsvhTmRoots* s_roots = nullptr;

enum {
    R_DBG = 0,
    R_OTHERS = 1,
    R_BAR = 2,
    R_BAR_CELL0 = 3, R_BAR_CELL1, R_BAR_CELL2,
    R_BAR_LBL0 = 6, R_BAR_LBL1, R_BAR_LBL2,
    R_FILL = 9,
    R_EDGE0 = 10,   /* 10..13 */
    R_HANDLE0 = 14, /* 14..17 */
    R_CHIP = 18, R_CHIP_CELL = 19, R_CHIP_LBL = 20,

    /* Persistent Subtitle slots */
    R_SUB_ROOT = 24,
    R_SUB_BG = 25,
    R_SUB_CELL0 = 40, /* 40..43 translation, 44..45 original */
    R_SUB_LBL0 = 46,  /* 46..49 translation, 50..51 original */

    /* Startup / Menu QR Card slots */
    R_QR_ROOT = 34,
    R_QR_CNT_CELL = 35,
    R_QR_CNT_LBL = 36,
    R_WELCOME = 37,

    /* Texts in place: one layer for the menu, one widget tree per text */
    R_SCREEN = 52,
    R_SCREEN_BACK = 53,    /* all patches lie under all letters */
    R_SCREEN_TEXT = 54,
    R_MATCH = 55,
    R_MATCH_PATCH0 = 56,   /* 56..75 */
    R_BACK0 = 76,          /* 76..139 */
    R_ITEM0 = 140,         /* 140..203 */
};
constexpr int k_src_lines = 2, k_sub_labels = tm_view::max_sub_lines + k_src_lines;

MonoObject*& slot(int i) { return reinterpret_cast<MonoObject*&>(s_roots->slot[i]); }

using tv_style::Rgb;
constexpr Rgb C_WHITE = tv_style::bright, C_MUTED = tv_style::muted;
constexpr Rgb C_ACCENT = tv_style::accent, C_CARD = tv_style::ink;
constexpr Rgb C_HEAD = tv_style::panel, C_LINE = tv_style::muted;
const Rgb C_PUREW = {1.000f, 1.000f, 1.000f};
const Rgb C_PUREB = {0.000f, 0.000f, 0.000f};

int hex_nib(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return 15;
}

Rgb rgb_of(unsigned c) {
    return Rgb{(float)(c >> 16 & 255) / 255.0f, (float)(c >> 8 & 255) / 255.0f, (float)(c & 255) / 255.0f};
}

/* "RRGGBB,RRGGBB" */
int parse_colors(const char* p, unsigned* out, int most) {
    int n = 0;
    for (; *p && n < most; ++n) {
        char* end = nullptr;
        out[n] = (unsigned)strtoul(p, &end, 16);
        if (end == p) break;
        p = *end == ',' ? end + 1 : end;
    }
    return n;
}

/* The fields both lists share. Returns what follows them, or nullptr. */
const char* parse_place(const char* p, ScreenItem& it) {
    int anchor, base, pitch, px, rim, at = 0;
    char ink[8] = "";
    if (sscanf(p, "%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%6[0-9A-F]|%n", &it.x, &it.y, &it.w, &it.h, &anchor,
               &base, &pitch, &it.rows, &it.extra, &it.width, &it.room, &it.align, &px, &it.weight, &rim, ink, &at) < 16 || !at)
        return nullptr;
    it.anchor = anchor / 10.0f;
    it.base = base / 10.0f;
    it.pitch = pitch / 10.0f;
    it.px = px / 10.0f;
    it.rim = rim / 10.0f;
    it.ink = (unsigned)strtoul(ink, nullptr, 16);
    p += at;
    const char* end = strchr(p, '|');
    const char* lower = strchr(p, ';');
    if (!end) return nullptr;
    it.strips = parse_colors(p, it.back, k_patches / 2);
    it.back_rows = 1;
    if (lower && lower < end && parse_colors(lower + 1, it.back + it.strips, it.strips) == it.strips) it.back_rows = 2;
    return it.strips && it.px >= 6 ? end + 1 : nullptr;
}

Rgb parse_hex_rgb(const char* hex) {
    if (!hex || hex[0] != '#' || strlen(hex) < 7) return C_PUREW;
    int r = (hex_nib(hex[1]) << 4) | hex_nib(hex[2]);
    int g = (hex_nib(hex[3]) << 4) | hex_nib(hex[4]);
    int b = (hex_nib(hex[5]) << 4) | hex_nib(hex[6]);
    return Rgb{(float)r / 255.0f, (float)g / 255.0f, (float)b / 255.0f};
}

tm_view::Lines break_text(const char* text, int fpx, bool bold, float limit) {
    return tm_view::break_lines(text, limit, 0.27f * fpx, [&](const char* p, const char* end) {
        float w = 0;
        while (p < end) w += tm_view::cp_advance_em(tm_view::next_u8_cp(p), bold) * fpx;
        return w;
    });
}

/* Direct CreateUIColor helpers (NO 16-byte RawUIColor truncation -> 100% GC safe!) */
MonoObject* make_rect(MonoDomain* d, MonoClass* pc, MonoObject* parent, float x, float y,
                      float w, float h, Rgb c, float alpha) {
    MonoObject* p = mono_object_new(d, pc);
    if (!p) return nullptr;
    mono_runtime_object_init(p);
    Set_Property(pc, p, "Name", mono_string_new(d, "psvhTm"));
    Set_Property(pc, p, "X", x);
    Set_Property(pc, p, "Y", y);
    Set_Property(pc, p, "Width", w);
    Set_Property(pc, p, "Height", h);
    Set_Property(pc, p, "BackgroundVisibility", true);
    MonoObject* col = CreateUIColor(c.r, c.g, c.b, alpha);
    if (col) Set_Property_Invoke(pc, p, "BackgroundColor", col);
    if (parent) Widget_Append_Child(parent, p);
    return p;
}

MonoObject* make_container(MonoDomain* d, MonoClass* pc, MonoObject* root, float x = 0.0f, float y = 0.0f) {
    MonoObject* p = mono_object_new(d, pc);
    if (!p) return nullptr;
    mono_runtime_object_init(p);
    Set_Property(pc, p, "Name", mono_string_new(d, "psvhTmLayer"));
    Set_Property(pc, p, "X", x);
    Set_Property(pc, p, "Y", y);
    Set_Property(pc, p, "Width", 1920.0f);
    Set_Property(pc, p, "Height", 1080.0f);
    Set_Property(pc, p, "BackgroundVisibility", false);
    if (root) Widget_Append_Child(root, p);
    return p;
}

MonoObject* make_text(MonoDomain* d, MonoClass* pc, MonoClass* lc, MonoObject* parent, float x,
                      float y, float w, float h, int size, Rgb c, float alpha, const char* text,
                      MonoObject** cell_out, int halign = 0, int max_lines = 1, bool bold = false) {
    float sw = w < 200.0f ? 200.0f : w;
    MonoObject* cell = mono_object_new(d, pc);
    if (!cell) return nullptr;
    if (cell_out) *cell_out = cell;
    mono_runtime_object_init(cell);
    Set_Property(pc, cell, "Name", mono_string_new(d, "psvhTm"));
    Set_Property(pc, cell, "X", x);
    Set_Property(pc, cell, "Y", y);
    Set_Property(pc, cell, "Width", sw);
    Set_Property(pc, cell, "Height", h);
    Set_Property(pc, cell, "BackgroundVisibility", false);
    if (parent) Widget_Append_Child(parent, cell);

    MonoObject* label = mono_object_new(d, lc);
    if (!label) return nullptr;
    mono_runtime_object_init(label);
    Set_Property(lc, label, "Name", mono_string_new(d, "psvhTm"));
    Set_Property(lc, label, "PositionType", 1);
    Set_Property(lc, label, "MarginLeft", 0.0f);
    Set_Property(lc, label, "MarginTop", 0.0f);
    Set_Property(lc, label, "Width", sw);
    Set_Property(lc, label, "Height", h);
    Set_Property(lc, label, "Text", mono_string_new(d, text ? text : ""));
    MonoObject* font = CreateUIFont(size, 0, bold ? 2 : 0);
    if (font) Set_Property_Invoke(lc, label, "Font", font);
    Set_Property(lc, label, "HorizontalAlignment", halign);
    Set_Property(lc, label, "VerticalAlignment", 1);
    Set_Property(lc, label, "FitWidthToText", false);
    Set_Property(lc, label, "FitHeightToText", true);
    Set_Property(lc, label, "NumberOfLines", max_lines);
    Set_Property(lc, label, "EnableThemedTextShadow", true);
    MonoObject* col = CreateUIColor(c.r, c.g, c.b, alpha);
    if (col) Set_Property_Invoke(lc, label, "TextColor", col);
    Widget_Append_Child(cell, label);
    return label;
}

void place(MonoClass* pc, MonoObject* w, float x, float y, float ww, float hh) {
    if (!w) return;
    Set_Property(pc, w, "X", x);
    Set_Property(pc, w, "Y", y);
    Set_Property(pc, w, "Width", ww);
    Set_Property(pc, w, "Height", hh);
}

void place_cell_lbl(MonoClass* pc, MonoClass* lc, MonoObject* cell, MonoObject* lbl,
                    float x, float y, float w, float h, int max_lines) {
    float sw = w < 200.0f ? 200.0f : w;
    if (cell) {
        Set_Property(pc, cell, "X", x);
        Set_Property(pc, cell, "Y", y);
        Set_Property(pc, cell, "Width", sw);
        Set_Property(pc, cell, "Height", h);
    }
    if (lbl) {
        Set_Property(lc, lbl, "Width", sw);
        Set_Property(lc, lbl, "Height", h);
        Set_Property(lc, lbl, "NumberOfLines", max_lines);
    }
}

void remove_widget(MonoClass* wc, MonoObject*& w) {
    if (!w) return;
    static MonoMethod* rm = nullptr;
    if (!rm && wc) rm = mono_class_get_method_from_name(wc, "RemoveFromParent", 0);
    if (rm) psvh_ui([&] {
        MonoObject* exc = nullptr;
        mono_runtime_invoke(rm, w, nullptr, &exc);
    });
    w = nullptr;
}

/* ------------------------------------------------------------- engine sync */

void parse_overlay(const char* t) {
    s.count = 0;
    s.enabled = s.debug = s.editing_remote = false;
    s.sub_active = false;
    s.match = false;
    s.match_state = s.MATCH_GONE;
    s.screen_seq = 0;
    for (const char* line = t; line && *line;) {
        const char* nl = strchr(line, '\n');
        size_t len = nl ? (size_t)(nl - line) : strlen(line);
        char buf[2048];
        if (len >= sizeof(buf)) len = sizeof(buf) - 1;
        memcpy(buf, line, len);
        buf[len] = '\0';
        if (!strncmp(buf, "enabled=", 8)) s.enabled = atoi(buf + 8) != 0;
        else if (!strncmp(buf, "debug=", 6)) s.debug = atoi(buf + 6) != 0;
        else if (!strncmp(buf, "editing=", 8)) s.editing_remote = atoi(buf + 8) != 0;
        else if (!strncmp(buf, "qr_seq=", 7)) {
            unsigned seq = (unsigned)strtoul(buf + 7, nullptr, 10);
            if (!s.have_qr_seq) {
                s.last_qr_seq = seq;
                s.have_qr_seq = true;
            } else if (seq != s.last_qr_seq) {
                s.last_qr_seq = seq;
                s.qr.pending = 25;
            }
        } else if (!strncmp(buf, "notice=", 7)) {
            unsigned seq = 0;
            char code[16] = "";
            int packs = 0, saved = 0;
            if (sscanf(buf + 7, "%u|%15[^|]|%d|%d", &seq, code, &packs, &saved) == 4 && seq != s.notice_seq) {
                s.notice_seq = seq;
                s.notice_packs = packs;
                s.notice_saved = saved;
                memcpy(s.notice_code, code, sizeof(code));
                s.notice_new = true;
            }
        } else if (!strncmp(buf, "sub_cfg=", 8)) {
            char* f[8] = {0};
            int nf = 0;
            char* p = buf + 8;
            f[nf++] = p;
            while (*p && nf < 8) {
                if (*p == '|') { *p = '\0'; f[nf++] = p + 1; }
                p++;
            }
            if (nf >= 7) {
                s.sub_cfg_on = atoi(f[0]) != 0;
                s.sub_cover = atoi(f[1]) != 0;
                s.sub_size = atoi(f[2]);
                if (s.sub_size < 18) s.sub_size = 32;
                s.sub_y = atoi(f[3]);
                s.sub_bg = atoi(f[4]);
                snprintf(s.sub_color, sizeof(s.sub_color), "%s", f[5][0] == '#' ? f[5] : "#FFFFFF");
                s.sub_show_src = atoi(f[6]) != 0;
            }
        } else if (!strncmp(buf, "screen=", 7)) {
            s.screen_seq = (unsigned)strtoul(buf + 7, nullptr, 10);
        } else if (!strncmp(buf, "sub_look=", 9)) {
            s.match = true;
            int at = 0;
            if (sscanf(buf + 9, "%u|%d|%n", &s.match_id, &s.match_rows, &at) >= 2 && at) {
                const char* p = buf + 9 + at;
                ScreenItem place{};
                if (*p == '?') {
                    s.match_state = s.MATCH_WAIT;
                } else if (*p == '-') {
                    s.match_state = s.MATCH_UNCLEAR;
                } else if (parse_place(p, place)) {
                    s.match_state = s.MATCH_THERE;
                    s.match_at = place;
                    s.match_at_id = s.match_id;
                }
            }
        } else if (!strncmp(buf, "sub_box=", 8)) {
            sscanf(buf + 8, "%d|%d|%d|%d", &s.sub_bx, &s.sub_by, &s.sub_bw, &s.sub_bh);
        } else if (!strncmp(buf, "sub_text=", 9)) {
            char* f[5] = {0};
            int nf = 0;
            char* p = buf + 9;
            f[nf++] = p;
            while (*p && nf < 4) {
                if (*p == '|') { *p = '\0'; f[nf++] = p + 1; }
                p++;
            }
            if (nf >= 4) {
                s.sub_active = atoi(f[0]) != 0 && f[2][0] != '\0';
                snprintf(s.sub_src_tag, sizeof(s.sub_src_tag), "%s", f[1]);
                tm_view::copy_text(s.sub_vi, f[2]);
                tm_view::copy_text(s.sub_src, f[3]);
            }
        } else if (!strncmp(buf, "region=", 7) && s.count < kMax) {
            TmRegion& r = s.r[s.count];
            char* f[8] = {0};
            int nf = 0;
            char* p = buf + 7;
            f[nf++] = p;
            while (*p && nf < 8) {
                if (*p == '|') { *p = '\0'; f[nf++] = p + 1; }
                p++;
            }
            if (nf >= 7) {
                r.id = atoi(f[0]); r.on = atoi(f[1]);
                r.x = atoi(f[2]); r.y = atoi(f[3]); r.w = atoi(f[4]); r.h = atoi(f[5]);
                snprintf(r.name, sizeof(r.name), "%s", f[6]);
                s.count++;
            }
        }
        line = nl ? nl + 1 : nullptr;
    }
}

/* Cuts the fields apart inside the buffer; the texts stay there. */
void parse_screen(char* t) {
    s.item_count = 0;
    for (char* line = t; line && *line && s.item_count < k_items;) {
        char* nl = strchr(line, '\n');
        if (!nl) break;      // a cut off last line
        *nl = '\0';
        ScreenItem& it = s.item[s.item_count];
        const char* text = strncmp(line, "item=", 5) ? nullptr : parse_place(line + 5, it);
        if (text && *text) {
            auto hash = [](const char* p) {
                uint64_t h = 1469598103934665603ull;
                for (; *p; ++p) h = (h ^ (unsigned char)*p) * 1099511628211ull;
                return h ? h : 1;
            };
            it.sig = hash(line);
            it.words = hash(text);
            it.text = text;
            ++s.item_count;
        }
        line = nl + 1;
    }
}

bool poll_engine() {
    static char body[8192];
    long n = tm_http("GET", "/api/tm/overlay.txt", nullptr, body, sizeof(body));
    s.engine_ok = n > 0 && !strncmp(body, "v1", 2);
    if (s.engine_ok) parse_overlay(body);
    else s.screen_seq = 0;
    if (s.screen_seq == s.screen_have) return s.engine_ok;
    psvh_ui_flush();         // no drawing job may still read the old texts
    if (!s.screen_seq) {
        s.item_count = 0;
        s.screen_have = 0;
    } else if (tm_http("GET", "/api/tm/screen.txt", nullptr, s_screen, sizeof(s_screen)) > 0) {
        parse_screen(s_screen);
        s.screen_have = s.screen_seq;
    }
    return s.engine_ok;
}

/* ------------------------------------------- Startup & Menu QR Code Card */

// No QR matrix or countdown labels in the startup path.
void show_card(MonoDomain* d, MonoClass* pc, MonoClass* lc, MonoObject* root,
               const char* title, const char* hint) {
    s.welcome_y = tv_style::notice_y(0, tm_view::welcome_seconds * 1000u);
    MonoObject* notice = make_container(d, pc, nullptr, 0.0f, s.welcome_y);
    if (!notice) return;
    slot(R_WELCOME) = notice;
    const bool wide = strlen(hint) > 36;   // bytes: Vietnamese letters take two or three
    const float w = wide ? tm_view::banner_wide : tm_view::banner_w;
    constexpr float h = tm_view::banner_h;
    const int hint_size = wide ? 20 : 22;
    const bool hud_right = g_config.enabled && g_config.position_vertical == 0 &&
                           g_config.position_horizontal == 2;
    const float x = hud_right ? 84.0f : 1920.0f - w - 84.0f;
    constexpr float y = 64.0f;
    make_rect(d, pc, notice, x, y, w, h, C_CARD, 0.96f);
    make_rect(d, pc, notice, x, y + h - 4, w, 4, C_ACCENT, 1.0f);
    for (auto r : tv_style::logo_rects)
        make_rect(d, pc, notice, x + 22 + 2*r.x, y + 26 + 2*r.y,
                  2*r.w, 2*r.h, tv_style::logo_colors[r.color], 1.0f);
    make_rect(d, pc, notice, x + 130, y + 22, 2, 56, C_LINE, 0.25f);
    make_text(d, pc, lc, notice, x + 154, y + 14, w - 166, 30, 20, C_ACCENT, 1, title, nullptr, 0, 1, true);
    make_text(d, pc, lc, notice, x + 154, y + 49, w - 166, 36, hint_size, C_WHITE, 1, hint, nullptr);
    Widget_Append_Child(root, notice);
}

void show_welcome(MonoDomain* d, MonoClass* pc, MonoClass* lc, MonoObject* root,
                  const char* ip, int port) {
    const bool lan = tm_view::lan_address(ip);
    if (!g_config.cheat_menu_enabled && !lan) return;
    char title[96], hint[144];
    if (lan)
        snprintf(title, sizeof(title), "%s:%d", ip, port > 0 ? port : 8386);
    else
        snprintf(title, sizeof(title), "PSVietHoa");
    const char* combo = psvh_pad_parse_combo(g_config.cheat_combo) ? g_config.cheat_combo : "L1+R1";
    if (g_config.cheat_menu_enabled) {
        const char* action = g_config.cheat_hold_ms > 0 ? PSVH_T("Giữ", "Hold") : PSVH_T("Nhấn", "Press");
        snprintf(hint, sizeof(hint), PSVH_T("%s %s để mở menu", "%s %s to open menu"), action, combo);
    } else {
        snprintf(hint, sizeof(hint), "%s", PSVH_T("Mở địa chỉ trên bằng điện thoại", "Open this address on your phone"));
    }
    show_card(d, pc, lc, root, title, hint);
}

void destroy_qr(MonoClass* wc) {
    remove_widget(wc, slot(R_QR_ROOT));
    slot(R_QR_CNT_CELL) = nullptr;
    slot(R_QR_CNT_LBL) = nullptr;
    s.qr_built = false;
    s.qr_built_url[0] = '\0';
    s.qr_last_sec = -1;
}

void build_qr_card(MonoDomain* d, MonoClass* wc, MonoClass* pc, MonoClass* lc,
                   MonoObject* root, const char* url, int secs_left) {
    destroy_qr(wc);
    struct QrBuildTmp {
        PsvhQrMatrix qr;
        uint8_t used[PsvhQrMatrix::SIZE][PsvhQrMatrix::SIZE];
    };
    QrBuildTmp* tmp = (QrBuildTmp*)malloc(sizeof(QrBuildTmp));
    if (!tmp) return;
    memset(tmp, 0, sizeof(QrBuildTmp));
    if (!psvh_qr_encode(url, &tmp->qr)) {
        free(tmp);
        return;
    }

    /* CRITICAL: Build qroot DETACHED (parent = nullptr) first and pin it in slot(R_QR_ROOT)
     * immediately, then attach to live SceShellUI RootWidget in ONE single atomic call at the end! */
    MonoObject* qroot = make_container(d, pc, nullptr, 0.0f, 0.0f);
    if (!qroot) {
        free(tmp);
        return;
    }
    slot(R_QR_ROOT) = qroot;

    const float cw = tm_view::card_width, ch = tm_view::card_height;
    const float cx = 1920.0f - cw - 36.0f;
    const float cy = 36.0f;

    make_rect(d, pc, qroot, cx - 1, cy - 1, cw + 2, ch + 2, C_LINE, 0.16f);
    make_rect(d, pc, qroot, cx, cy, cw, ch, C_CARD, 0.97f);
    make_rect(d, pc, qroot, cx, cy, cw, 70.0f, C_HEAD, 1.0f);
    make_text(d, pc, lc, qroot, cx + 12, cy + 9, cw - 24, 28, 22,
              C_WHITE, 1.0f, PSVH_T("Kết nối điện thoại", "Connect your phone"), nullptr, 1, 1, true);
    make_text(d, pc, lc, qroot, cx + 12, cy + 37, cw - 24, 24, 17,
              C_MUTED, 1.0f, PSVH_T("Quét mã bằng điện thoại cùng mạng", "Scan from the same Wi-Fi network"), nullptr, 1, 1, false);

    const float mod_px = tm_view::module_px;
    const float grid_px = (float)PsvhQrMatrix::SIZE * mod_px;
    const float pad_px = tm_view::quiet_px;
    const float box_px = grid_px + pad_px * 2.0f;
    const float bx = cx + (int)((cw - box_px) * 0.5f);
    const float by = cy + 82.0f;

    make_rect(d, pc, qroot, bx, by, box_px, box_px, C_PUREW, 1.0f);
    const float gx0 = bx + pad_px;
    const float gy0 = by + pad_px;
    for (int r = 0; r < PsvhQrMatrix::SIZE; r++) {
        for (int c = 0; c < PsvhQrMatrix::SIZE; c++) {
            if (tmp->used[r][c] || !tmp->qr.get(r, c)) continue;
            int c1 = c + 1;
            while (c1 < PsvhQrMatrix::SIZE && !tmp->used[r][c1] && tmp->qr.get(r, c1)) c1++;
            int r1 = r + 1;
            while (r1 < PsvhQrMatrix::SIZE) {
                bool full_row = true;
                for (int cc = c; cc < c1; cc++) {
                    if (tmp->used[r1][cc] || !tmp->qr.get(r1, cc)) { full_row = false; break; }
                }
                if (!full_row) break;
                r1++;
            }
            for (int rr = r; rr < r1; rr++)
                for (int cc = c; cc < c1; cc++)
                    tmp->used[rr][cc] = 1;
            make_rect(d, pc, qroot,
                      gx0 + (float)c * mod_px,
                      gy0 + (float)r * mod_px,
                      (float)(c1 - c) * mod_px,
                      (float)(r1 - r) * mod_px,
                      C_PUREB, 1.0f);
        }
    }
    free(tmp);

    const float uy = by + box_px + 8.0f;
    make_text(d, pc, lc, qroot, cx + 16.0f, uy, cw - 32.0f, 32.0f, 20,
              C_ACCENT, 1.0f, url + 7, nullptr, 1, 1, true);

    char cnt[128];
    snprintf(cnt, sizeof(cnt), PSVH_T("○  Đóng  ·  Tự ẩn sau %d giây", "○  Close  ·  Hides in %ds"), secs_left);
    slot(R_QR_CNT_LBL) = make_text(d, pc, lc, qroot, cx + 16.0f, uy + 36.0f, cw - 32.0f, 28.0f, 17,
                                   C_MUTED, 1.0f, cnt, &slot(R_QR_CNT_CELL), 1, 1, false);

    /* Single atomic append to live RootWidget after all children are ready */
    Widget_Append_Child(root, qroot);

    snprintf(s.qr_built_url, sizeof(s.qr_built_url), "%s", url);
    s.qr_last_sec = secs_left;
    s.qr_built = true;
    LOG_INFO("psvh_tm: built QR card (%s)", url);
}

/* ------------------------------------------- Persistent TV Subtitle Layer */

void destroy_sub(MonoClass* wc) {
    remove_widget(wc, slot(R_SUB_ROOT));
    slot(R_SUB_BG) = nullptr;
    for (int i = 0; i < k_sub_labels; ++i) slot(R_SUB_CELL0 + i) = slot(R_SUB_LBL0 + i) = nullptr;
    s.sub_built = false;
    s.sub_placed = false;
    s.applied_sub_vis = false;
    s.applied_vi[0] = '\0';
    s.applied_src[0] = '\0';
    s.applied_sub_size = 0;
    s.applied_sub_bg = -1;
    s.applied_sub_color[0] = '\0';
}

void ensure_sub_built(MonoDomain* d, MonoClass* pc, MonoClass* lc, MonoObject* root) {
    if (s.sub_built && slot(R_SUB_ROOT)) return;
    MonoObject* sroot = make_container(d, pc, nullptr, kOffscreen, 0.0f);
    if (!sroot) return;
    slot(R_SUB_ROOT) = sroot;
    slot(R_SUB_BG) = make_rect(d, pc, sroot, 240.0f, 890.0f, 1440.0f, 96.0f, C_PUREB, 1.0f);
    for (int i = 0; i < k_sub_labels; ++i) {
        const bool src = i >= tm_view::max_sub_lines;
        slot(R_SUB_LBL0 + i) = make_text(d, pc, lc, sroot, kOffscreen, 0.0f, 1400.0f, 40.0f, src ? 22 : 32,
                                         src ? C_MUTED : C_PUREW, 1.0f, "", &slot(R_SUB_CELL0 + i), 1, 1, !src);
    }
    Widget_Append_Child(root, sroot);
    s.applied_sub_size = 32;
    s.applied_sub_bg = 100;
    snprintf(s.applied_sub_color, sizeof(s.applied_sub_color), "#FFFFFF");
    s.applied_sub_vis = false;
    s.sub_built = true;
}

/* Slide the finished subtitle in, or out while the menu would cover it. */
void show_sub(MonoClass* pc, bool menu_open) {
    const bool vis = !(menu_open && tv_style::menu_covers(s.sub_px, s.sub_py));
    if (vis == s.applied_sub_vis) return;
    Set_Property(pc, slot(R_SUB_ROOT), "X", vis ? 0.0f : kOffscreen);
    s.applied_sub_vis = vis;
}

void update_sub_ui(MonoDomain* d, MonoClass* pc, MonoClass* lc, MonoObject* root, bool menu_open) {
    bool want = !s.open && s.engine_ok && s.enabled && s.sub_cfg_on && !s.match && s.sub_active && s.sub_vi[0];
    if (!want) {
        if (s.sub_built && s.applied_sub_vis && slot(R_SUB_ROOT)) {
            Set_Property(pc, slot(R_SUB_ROOT), "X", kOffscreen);
            s.applied_sub_vis = false;
        }
        return;
    }

    ensure_sub_built(d, pc, lc, root);
    if (!s.sub_built) return;

    int fpx = s.sub_size >= 18 ? s.sub_size : 32;
    if (fpx > 56) fpx = 56;
    const int src_px = fpx * 70 / 100 < 16 ? 16 : fpx * 70 / 100;
    if (fpx != s.applied_sub_size) {
        for (int i = 0; i < k_sub_labels; ++i) {
            const bool src = i >= tm_view::max_sub_lines;
            MonoObject* font = CreateUIFont(src ? src_px : fpx, 0, src ? 0 : 2);
            if (font && slot(R_SUB_LBL0 + i)) Set_Property_Invoke(lc, slot(R_SUB_LBL0 + i), "Font", font);
        }
        s.applied_sub_size = fpx;
    }

    int bg_pct = s.sub_bg < 0 ? 0 : (s.sub_bg > 100 ? 100 : s.sub_bg);
    if (bg_pct != s.applied_sub_bg && slot(R_SUB_BG)) {
        MonoObject* bc = CreateUIColor(0.0f, 0.0f, 0.0f, (float)bg_pct / 100.0f);
        if (bc) Set_Property_Invoke(pc, slot(R_SUB_BG), "BackgroundColor", bc);
        s.applied_sub_bg = bg_pct;
    }

    if (strcmp(s.sub_color, s.applied_sub_color) != 0) {
        const Rgb tc = parse_hex_rgb(s.sub_color);
        for (int i = 0; i < tm_view::max_sub_lines; ++i) {
            MonoObject* col = CreateUIColor(tc.r, tc.g, tc.b, 1.0f);
            if (col && slot(R_SUB_LBL0 + i)) Set_Property_Invoke(lc, slot(R_SUB_LBL0 + i), "TextColor", col);
        }
        snprintf(s.applied_sub_color, sizeof(s.applied_sub_color), "%s", s.sub_color);
    }

    bool has_src = s.sub_show_src && s.sub_src[0] != '\0' && strcmp(s.sub_src, s.sub_vi) != 0;
    const char* src_txt = has_src ? s.sub_src : "";

    tm_view::Layout layout{fpx, s.sub_y, s.sub_bx, s.sub_by, s.sub_bw, s.sub_bh, s.sub_cover};
    if (s.sub_placed && layout.matches(s.applied_layout) &&
        !strcmp(s.sub_vi, s.applied_vi) && !strcmp(src_txt, s.applied_src)) {
        show_sub(pc, menu_open);
        return;
    }
    s.applied_layout = layout;
    snprintf(s.applied_vi, sizeof(s.applied_vi), "%s", s.sub_vi);
    snprintf(s.applied_src, sizeof(s.applied_src), "%s", src_txt);

    /* The box is only as large as the text, wherever it is placed. The width of
     * the game's own line does not limit it: that cut short lines to pieces. */
    constexpr float line_limit = 1500.0f;
    const tm_view::Lines vi = break_text(s.sub_vi, fpx, true, line_limit);
    tm_view::Lines src = break_text(src_txt, src_px, false, line_limit);
    if (src.count > k_src_lines) src.count = k_src_lines;
    const float vi_w = vi.width(), src_w = src.width();

    float content_w = (has_src && src_w > vi_w) ? src_w : vi_w;
    if (content_w < 28.0f) content_w = 28.0f;

    /* The width is an estimate: a little slack keeps the glyphs off the edge. */
    content_w *= 1.06f;
    const float pad_x = (float)fpx * 0.75f;
    const float pad_y = (float)fpx * 0.34f;
    const float line_h = (float)fpx * 1.26f;
    const float src_line_h = (float)src_px * 1.26f;
    const float main_h = (float)vi.count * line_h;
    const float src_h = has_src ? src.count * src_line_h + (float)fpx * 0.20f : 0.0f;

    float box_w = content_w + pad_x * 2.0f;
    if (box_w > 1760.0f) box_w = 1760.0f;
    float box_h = main_h + src_h + pad_y * 2.0f;

    float box_cx = 960.0f;
    float box_y = 900.0f;
    if (s.sub_cover && s.sub_bw >= 24) {
        box_cx = (float)s.sub_bx + (float)s.sub_bw * 0.5f;
        float det_cy = (float)s.sub_by + (float)(s.sub_bh > 12 ? s.sub_bh : 40) * 0.5f;
        box_y = det_cy - box_h * 0.5f;
    } else {
        float target_bottom = (float)(s.sub_y > 150 ? s.sub_y : 928) + 42.0f;
        if (target_bottom > 1054.0f) target_bottom = 1054.0f;
        box_y = tm_view::beside(target_bottom, box_h, s.sub_by, s.sub_bh);
    }

    float box_x = box_cx - box_w * 0.5f;
    if (box_x < 24.0f) { box_x = 24.0f; box_cx = box_x + box_w * 0.5f; }
    if (box_x + box_w > 1896.0f) { box_x = 1896.0f - box_w; box_cx = box_x + box_w * 0.5f; }
    if (box_y < 24.0f) box_y = 24.0f;
    if (box_y + box_h > 1060.0f) box_y = 1060.0f - box_h;

    place(pc, slot(R_SUB_BG), box_x, box_y, box_w, box_h);

    /* One widget per line, much wider than its text, so none of them ever wraps. */
    const float lbl_w = content_w * 1.25f + 120.0f;
    for (int i = 0; i < k_sub_labels; ++i) {
        const bool original = i >= tm_view::max_sub_lines;
        const int line = original ? i - tm_view::max_sub_lines : i;
        const tm_view::Lines& lines = original ? src : vi;
        MonoObject *cell = slot(R_SUB_CELL0 + i), *lbl = slot(R_SUB_LBL0 + i);
        if (line >= lines.count) {
            if (cell) Set_Property(pc, cell, "X", kOffscreen);
            continue;
        }
        char text[640];
        snprintf(text, sizeof(text), "%.*s", lines.part[line].bytes,
                 (original ? src_txt : s.sub_vi) + lines.part[line].at);
        if (lbl) Set_Property(lc, lbl, "Text", mono_string_new(d, text));
        const float h = original ? src_line_h : line_h;
        place_cell_lbl(pc, lc, cell, lbl, box_cx - lbl_w * 0.5f,
                       box_y + pad_y + (original ? 0.0f : src_h) + line * h, lbl_w, h, 1);
    }

    s.sub_px = box_x;
    s.sub_py = box_y;
    s.sub_placed = true;
    show_sub(pc, menu_open);
}

/* ------------------------------------------------------- debug frames */

/* --------------------------------------------- texts in the place of the game's own */

/* One line of text that stands on `base`. Its box is wider than the text, so it
 * never wraps. */
MonoObject* make_letters(MonoDomain* d, MonoClass* pc, MonoClass* lc, MonoObject* parent, const ScreenItem& it,
                         float base, float width, int px, Rgb color, const char* text, float* home) {
    MonoObject* cell = mono_object_new(d, pc);
    if (!cell) return nullptr;
    const float w = width + 160.0f + px, h = tm_view::font_line * px + 2;
    const float x = it.align == 1 ? it.anchor - w * 0.5f : it.align == 2 ? it.anchor - w : it.anchor;
    if (home) *home = x;
    mono_runtime_object_init(cell);
    Set_Property(pc, cell, "Name", mono_string_new(d, "psvhTm"));
    Set_Property(pc, cell, "X", x);
    Set_Property(pc, cell, "Y", base - tm_view::font_up * px);
    Set_Property(pc, cell, "Width", w);
    Set_Property(pc, cell, "Height", h);
    Set_Property(pc, cell, "BackgroundVisibility", false);
    MonoObject* label = mono_object_new(d, lc);
    if (!label) return nullptr;
    mono_runtime_object_init(label);
    Set_Property(lc, label, "Name", mono_string_new(d, "psvhTm"));
    Set_Property(lc, label, "PositionType", 1);
    Set_Property(lc, label, "MarginLeft", 0.0f);
    Set_Property(lc, label, "MarginTop", 0.0f);
    Set_Property(lc, label, "Width", w);
    Set_Property(lc, label, "Height", h);
    Set_Property(lc, label, "Text", mono_string_new(d, text));
    MonoObject* font = CreateUIFont(px, 0, it.weight);
    if (font) Set_Property_Invoke(lc, label, "Font", font);
    Set_Property(lc, label, "HorizontalAlignment", it.align);
    Set_Property(lc, label, "VerticalAlignment", 0);
    Set_Property(lc, label, "FitWidthToText", false);
    Set_Property(lc, label, "FitHeightToText", true);
    Set_Property(lc, label, "NumberOfLines", 1);
    MonoObject* col = CreateUIColor(color.r, color.g, color.b, 1.0f);
    if (col) Set_Property_Invoke(lc, label, "TextColor", col);
    Widget_Append_Child(cell, label);
    if (parent) Widget_Append_Child(parent, cell);
    return cell;
}

/* Hides the original under its own background. Edges fall between two pixels.
 * `patch` keeps the coloured parts for later. */
MonoObject* build_back(MonoDomain* d, MonoClass* pc, const ScreenItem& it, MonoObject** patch, float* home) {
    const int parts = it.strips * it.back_rows;
    if (parts == 1) {
        *home = (float)it.x;
        MonoObject* r = make_rect(d, pc, nullptr, (float)it.x, (float)it.y, (float)it.w, (float)it.h, rgb_of(it.back[0]), 1.0f);
        if (patch) patch[0] = r;
        return r;
    }
    *home = 0;
    MonoObject* box = make_container(d, pc, nullptr, 0.0f, 0.0f);
    for (int i = 0; box && i < parts; ++i) {
        const int col = i % it.strips, row = i / it.strips;
        const int x0 = it.x + it.w * col / it.strips, x1 = it.x + it.w * (col + 1) / it.strips;
        const int y0 = it.y + it.h * row / it.back_rows, y1 = it.y + it.h * (row + 1) / it.back_rows;
        MonoObject* r = make_rect(d, pc, box, (float)x0, (float)y0, (float)(x1 - x0), (float)(y1 - y0), rgb_of(it.back[i]), 1.0f);
        if (patch) patch[i] = r;
    }
    return box;
}

/* Writes the translation where the original stands. A subtitle gets an outline
 * and grows upwards, a menu text grows downwards. */
MonoObject* build_letters(MonoDomain* d, MonoClass* pc, MonoClass* lc, const ScreenItem& it, bool subtitle, float* home) {
    const tm_view::Stand at = tm_view::stand_text(it.text, it.px, it.rows, it.base, it.pitch, (float)it.width, (float)it.room,
                                                  it.extra, it.align == 1, subtitle, it.weight > 0);
    const tm_view::Fit& fit = at.fit;
    const int n = fit.lines.count, px = at.px;
    if (!n) return nullptr;

    char text[640];
    auto line = [&](int i) {
        snprintf(text, sizeof(text), "%.*s", fit.lines.part[i].bytes, it.text + fit.lines.part[i].at);
        return at.first + i * fit.pitch;
    };
    if (n == 1 && !subtitle) {
        const float base = line(0);
        return make_letters(d, pc, lc, nullptr, it, base, fit.width, px, rgb_of(it.ink), text, home);
    }
    *home = 0;
    MonoObject* box = make_container(d, pc, nullptr, 0.0f, 0.0f);
    if (!box) return nullptr;
    if (subtitle) {
        /* All outlines first: the one of the next line must not cut an accent. */
        const float o = it.rim < 1.6f ? 1.6f : it.rim > 3.2f ? 3.2f : it.rim;
        static constexpr float around[8][2] = {{-.71f, -.71f}, {.71f, -.71f}, {-.71f, .71f}, {.71f, .71f}, {0, -1}, {0, 1}, {-1, 0}, {1, 0}};
        for (int i = 0; i < n; ++i)
            for (int k = 0; k < (n > 2 ? 4 : 8); ++k) {
                const float base = line(i);
                ScreenItem moved = it;
                moved.anchor += around[k][0] * o;
                make_letters(d, pc, lc, box, moved, base + around[k][1] * o, fit.width, px, C_PUREB, text, nullptr);
            }
    }
    for (int i = 0; i < n; ++i) {
        const float base = line(i);
        make_letters(d, pc, lc, box, it, base, fit.width, px, rgb_of(it.ink), text, nullptr);
    }
    return box;
}

void drop_item(MonoClass* wc, int i) {
    remove_widget(wc, slot(R_BACK0 + i));
    remove_widget(wc, slot(R_ITEM0 + i));
    s.drawn[i] = 0;
}

/* Menu texts. Those that are gone leave at once. New ones are made a few at a
 * time, so the shell keeps its frame rate, and appear together. */
void update_items(MonoDomain* d, MonoClass* wc, MonoClass* pc, MonoClass* lc, MonoObject* root, bool hide) {
    if (!slot(R_SCREEN)) {
        if (!s.item_count) return;
        MonoObject* layer = make_container(d, pc, nullptr, hide ? kOffscreen : 0.0f, 0.0f);
        if (!layer) return;
        slot(R_SCREEN) = layer;
        slot(R_SCREEN_BACK) = make_container(d, pc, layer, 0.0f, 0.0f);
        slot(R_SCREEN_TEXT) = make_container(d, pc, layer, 0.0f, 0.0f);
        Widget_Append_Child(root, layer);
        s.items_hidden = hide;
    }
    if (!slot(R_SCREEN_BACK) || !slot(R_SCREEN_TEXT)) return;
    if (hide != s.items_hidden) {
        Set_Property(pc, slot(R_SCREEN), "X", hide ? kOffscreen : 0.0f);
        s.items_hidden = hide;
    }
    bool have[k_items] = {}, old[k_items] = {};
    for (int i = 0; i < k_items; ++i) {
        if (!s.drawn[i]) continue;
        int at = 0;
        while (at < s.item_count && (have[at] || s.item[at].sig != s.drawn[i])) ++at;
        if (at < s.item_count) have[at] = true;
        else old[i] = true;
    }
    /* New colours for the same words: the old ones stay until those are ready. */
    for (int i = 0; i < k_items; ++i) {
        if (!old[i]) continue;
        bool again = false;
        for (int at = 0; at < s.item_count; ++at) again |= !have[at] && s.shown[i] && s.item[at].words == s.drawn_words[i];
        if (again) continue;
        drop_item(wc, i);
        old[i] = false;
    }
    int budget = 6, missing = 0;
    for (int at = 0, i = 0; at < s.item_count; ++at) {
        if (have[at]) continue;
        if (!budget) { ++missing; continue; }
        while (i < k_items && s.drawn[i]) ++i;
        if (i == k_items) {
            for (int k = 0; k < k_items; ++k) if (old[k]) { drop_item(wc, k); old[k] = false; i = k < i ? k : i; }
            if (i == k_items) break;
        }
        const ScreenItem& it = s.item[at];
        MonoObject* back = build_back(d, pc, it, nullptr, &s.home_x[i][0]);
        MonoObject* text = back ? build_letters(d, pc, lc, it, false, &s.home_x[i][1]) : nullptr;
        if (!text) return;
        Set_Property(pc, back, "X", kOffscreen);
        Set_Property(pc, text, "X", kOffscreen);
        slot(R_BACK0 + i) = back;
        slot(R_ITEM0 + i) = text;
        Widget_Append_Child(slot(R_SCREEN_BACK), back);
        Widget_Append_Child(slot(R_SCREEN_TEXT), text);
        s.drawn[i] = it.sig;
        s.drawn_words[i] = it.words;
        s.shown[i] = false;
        --budget;
    }
    if (missing) return;
    for (int i = 0; i < k_items; ++i) {
        if (s.drawn[i] && !s.shown[i]) {
            Set_Property(pc, slot(R_BACK0 + i), "X", s.home_x[i][0]);
            Set_Property(pc, slot(R_ITEM0 + i), "X", s.home_x[i][1]);
            s.shown[i] = true;
        }
        if (old[i]) drop_item(wc, i);
    }
}

bool items_pending() {
    int drawn = 0;
    for (int i = 0; i < k_items; ++i) {
        if (!s.drawn[i]) continue;
        if (!s.shown[i]) return true;
        ++drawn;
    }
    if (drawn != s.item_count) return true;
    for (int at = 0; at < s.item_count; ++at) {
        int i = 0;
        while (i < k_items && s.drawn[i] != s.item[at].sig) ++i;
        if (i == k_items) return true;
    }
    return false;
}

void destroy_items(MonoClass* wc) {
    remove_widget(wc, slot(R_SCREEN));
    slot(R_SCREEN_BACK) = slot(R_SCREEN_TEXT) = nullptr;
    for (int i = 0; i < k_items; ++i) {
        slot(R_BACK0 + i) = slot(R_ITEM0 + i) = nullptr;
        s.drawn[i] = 0;
        s.shown[i] = false;
    }
    s.items_hidden = false;
}

void destroy_match(MonoClass* wc) {
    remove_widget(wc, slot(R_MATCH));
    for (int i = 0; i < k_patches; ++i) slot(R_MATCH_PATCH0 + i) = nullptr;
    s.applied_match = 0;
}

/* The subtitle in the place of the original: no box, letters with an outline. */
void update_match(MonoDomain* d, MonoClass* wc, MonoClass* pc, MonoClass* lc, MonoObject* root, bool menu_open) {
    const bool want = !s.open && !menu_open && s.engine_ok && s.enabled && s.sub_cfg_on && s.match && s.sub_active &&
                      s.sub_vi[0] && s.sub_bw > 0;
    if (!want) {
        if (slot(R_MATCH)) destroy_match(wc);
        return;
    }
    bool same = slot(R_MATCH) && s.applied_match_id == s.match_id;
    if (s.match_state == s.MATCH_WAIT) {
        /* Its place is known in a moment: better than a jump. */
        if (s.match_wait_id != s.match_id) { s.match_wait_id = s.match_id; s.match_waits = 0; }
        if (same) return;
        if (s.match_waits++ < 8) {
            if (slot(R_MATCH)) destroy_match(wc);
            return;
        }
    }
    ScreenItem it{};
    const bool blind = s.match_state == s.MATCH_UNCLEAR || s.match_state == s.MATCH_WAIT;
    if (s.match_at_id == s.match_id) {
        it = s.match_at;
        if (s.match_state != s.MATCH_THERE) it.strips = 0;      // nothing left to cover
    } else {
        it.rows = s.match_rows > 0 ? s.match_rows : 1;
        const float row = (float)s.sub_bh / it.rows, mid = s.sub_bx + s.sub_bw * 0.5f;
        it.px = row * 0.66f < 22 ? 22 : row * 0.66f;
        it.base = s.sub_by + row * 0.5f + it.px * tm_view::font_cap * 0.5f;
        it.pitch = row;
        it.align = mid > 860 && mid < 1060 ? 1 : 0;
        it.anchor = it.align ? mid : (float)s.sub_bx;
        it.width = s.sub_bw;
        const float side = it.align ? 2 * (mid < 960 ? mid - 60 : 1860 - mid) : 1860.0f - s.sub_bx;
        it.room = side < 1500 ? (int)side : 1500;
        if (it.room < it.width) it.room = it.width;
        it.extra = 1;
        it.weight = 1;
        it.ink = 0xFFFFFF;
        if (blind) {
            /* Its letters could not be measured: a black box, never two texts on each other. */
            it.x = s.sub_bx - 8;
            it.y = s.sub_by - 4;
            it.w = s.sub_bw + 16;
            it.h = s.sub_bh + 8;
            it.strips = it.back_rows = 1;
            it.back[0] = 0;
        }
    }
    it.text = s.sub_vi;
    uint64_t look = 14695981039346656037ull, at = look;
    auto mix = [](uint64_t& h, int v) { h = (h ^ (unsigned)v) * 1099511628211ull; };
    for (int v : {(int)(it.anchor * 10), (int)(it.base * 10), (int)(it.px * 10), it.rows, it.weight, (int)it.ink,
                  it.strips * it.back_rows, it.strips}) mix(at, v);
    for (int i = 0; i < it.strips * it.back_rows; ++i) mix(look, (int)it.back[i]);
    same = same && at == s.applied_match_at;
    if (same && look == s.applied_match) return;
    if (same) {
        /* The scene behind the line changed: only the patch follows. */
        for (int i = 0; i < it.strips * it.back_rows; ++i) {
            const Rgb c = rgb_of(it.back[i]);
            MonoObject* col = CreateUIColor(c.r, c.g, c.b, 1.0f);
            if (col && slot(R_MATCH_PATCH0 + i)) Set_Property_Invoke(pc, slot(R_MATCH_PATCH0 + i), "BackgroundColor", col);
        }
        s.applied_match = look;
        return;
    }
    MonoObject* patch[k_patches] = {};
    float home = 0;
    MonoObject* box = make_container(d, pc, nullptr, 0.0f, 0.0f);
    MonoObject* back = it.strips ? build_back(d, pc, it, patch, &home) : nullptr;
    MonoObject* text = box ? build_letters(d, pc, lc, it, true, &home) : nullptr;
    if (!text) return;
    if (back) Widget_Append_Child(box, back);
    Widget_Append_Child(box, text);
    destroy_match(wc);
    slot(R_MATCH) = box;
    for (int i = 0; i < k_patches; ++i) slot(R_MATCH_PATCH0 + i) = patch[i];
    Widget_Append_Child(root, box);
    s.applied_match = look;
    s.applied_match_at = at;
    s.applied_match_id = s.match_id;
}

unsigned dbg_signature() {
    unsigned h = 2166136261u;
    auto mix = [&](int v) { h = (h ^ (unsigned)v) * 16777619u; };
    mix(s.enabled); mix(s.debug); mix(s.count);
    for (int i = 0; i < s.count; i++) {
        mix(s.r[i].on); mix(s.r[i].x); mix(s.r[i].y); mix(s.r[i].w); mix(s.r[i].h);
        for (const char* c = s.r[i].name; *c; c++) mix(*c);
    }
    return h;
}

// A constant four edges per region, regardless of screen size.
void outline(MonoDomain* d, MonoClass* pc, MonoObject* parent, const TmRegion& r, Rgb color) {
    make_rect(d, pc, parent, r.x, r.y, r.w, 2, color, 0.9f);
    make_rect(d, pc, parent, r.x, r.y + r.h - 2, r.w, 2, color, 0.9f);
    make_rect(d, pc, parent, r.x, r.y + 2, 2, r.h - 4, color, 0.9f);
    make_rect(d, pc, parent, r.x + r.w - 2, r.y + 2, 2, r.h - 4, color, 0.9f);
}

void build_debug(MonoDomain* d, MonoClass* pc, MonoClass* lc, MonoObject* root) {
    MonoObject* droot = make_container(d, pc, nullptr);
    if (!droot) return;
    slot(R_DBG) = droot;
    for (int i = 0; i < s.count; i++) {
        const TmRegion& r = s.r[i];
        if (!r.on) continue;
        outline(d, pc, droot, r, C_ACCENT);
        float x = r.x > 1616 ? 1616.0f : (float)r.x;
        float y = r.y >= 36 ? (float)r.y - 34 : (float)r.y + 2;
        make_rect(d, pc, droot, x, y, 304, 34, C_CARD, 0.93f);
        make_text(d, pc, lc, droot, x + 12, y + 1, 280, 32, 20, C_WHITE, 1, r.name, nullptr);
    }
    Widget_Append_Child(root, droot);
}

/* ------------------------------------------------------------ editor */

void clamp(TmRegion& r) {
    if (r.w < 24) r.w = 24;
    if (r.h < 24) r.h = 24;
    if (r.w > 1920) r.w = 1920;
    if (r.h > 1080) r.h = 1080;
    if (r.x < 0) r.x = 0;
    if (r.y < 0) r.y = 0;
    if (r.x + r.w > 1920) r.x = 1920 - r.w;
    if (r.y + r.h > 1080) r.y = 1080 - r.h;
}

static tm_view::Box s_editor_boxes[R_CHIP_CELL + 1];
static int s_controls_y;
constexpr float kEditorWidth = 1120.0f;
constexpr float kEditorX = (1920.0f - kEditorWidth) / 2;

// Moving a region changes its position, but usually not its size.
void place_editor(MonoClass* pc, int id, float x, float y, float w, float h) {
    if (!slot(id)) return;
    unsigned diff = s_editor_boxes[id].changes({x, y, w, h});
    if (diff & 1) Set_Property(pc, slot(id), "X", x);
    if (diff & 2) Set_Property(pc, slot(id), "Y", y);
    if (diff & 4) Set_Property(pc, slot(id), "Width", w);
    if (diff & 8) Set_Property(pc, slot(id), "Height", h);
}

void place_selected(MonoClass* pc) {
    if (s.sel < 0 || s.sel >= s.ecount) return;
    const TmRegion& r = s.e[s.sel];
    const float x = (float)r.x, y = (float)r.y, w = (float)r.w, h = (float)r.h, t = 3.0f;
    place_editor(pc, R_FILL, x, y, w, h);
    place_editor(pc, R_EDGE0 + 0, x, y, w, t);
    place_editor(pc, R_EDGE0 + 1, x, y + h - t, w, t);
    place_editor(pc, R_EDGE0 + 2, x, y, t, h);
    place_editor(pc, R_EDGE0 + 3, x + w - t, y, t, h);
    const float hs = 12.0f, o = hs / 2.0f;
    place_editor(pc, R_HANDLE0 + 0, x - o, y - o, hs, hs);
    place_editor(pc, R_HANDLE0 + 1, x + w - o, y - o, hs, hs);
    place_editor(pc, R_HANDLE0 + 2, x - o, y + h - o, hs, hs);
    place_editor(pc, R_HANDLE0 + 3, x + w - o, y + h - o, hs, hs);
    const float cx = x > 1616 ? 1616.0f : x;
    float cy = y >= 44 ? y - 42.0f : y + h + 8.0f;
    if (cy > 1044) cy = y + 8;
    place_editor(pc, R_CHIP, cx, cy, 304, 34);
    place_editor(pc, R_CHIP_CELL, cx + 12, cy + 1, 280, 32);
    int dock = tm_view::controls_y(r.y, r.h);
    if (dock != s_controls_y) {
        s_controls_y = dock;
        const int ids[] = {R_BAR, R_BAR_CELL0, R_BAR_CELL1, R_BAR_CELL2};
        const int offsets[] = {0, 12, 54, 12};
        for (int i = 0; i < 4; ++i)
            if (slot(ids[i])) Set_Property(pc, slot(ids[i]), "Y", (float)(dock + offsets[i]));
    }
}

void destroy_editor(MonoClass* wc) {
    /* Single atomic RemoveFromParent on the editor container slot(R_OTHERS) */
    remove_widget(wc, slot(R_OTHERS));
    static const int kClear[] = {
        R_BAR, R_BAR_CELL0, R_BAR_CELL1, R_BAR_CELL2,
        R_BAR_LBL0, R_BAR_LBL1, R_BAR_LBL2,
        R_FILL, R_EDGE0, R_EDGE0 + 1, R_EDGE0 + 2, R_EDGE0 + 3,
        R_HANDLE0, R_HANDLE0 + 1, R_HANDLE0 + 2, R_HANDLE0 + 3,
        R_CHIP, R_CHIP_CELL, R_CHIP_LBL
    };
    for (unsigned i = 0; i < sizeof(kClear) / sizeof(kClear[0]); i++)
        slot(kClear[i]) = nullptr;
    s.edit_built = false;
}

void build_editor(MonoDomain* d, MonoClass* wc, MonoClass* pc, MonoClass* lc, MonoObject* root) {
    if (!g_psvh_ui.running()) {
        psvh_ui([&] { build_editor(d, wc, pc, lc, root); });
        return;
    }
    destroy_editor(wc);
    /* Build ALL editor widgets inside detached container eroot first, then attach in 1 atomic call! */
    MonoObject* eroot = make_container(d, pc, nullptr);
    if (!eroot) return;
    slot(R_OTHERS) = eroot;
    for (int i = 0; i < s.ecount; i++) {
        if (i == s.sel) continue;
        const TmRegion& r = s.e[i];
        outline(d, pc, eroot, r, C_MUTED);
        make_text(d, pc, lc, eroot, (float)r.x, (float)(r.y + 4), 400.0f, 28.0f, 20,
                  C_WHITE, 1.0f, r.name, nullptr);
    }
    if (s.sel < 0 || s.sel >= s.ecount) s.sel = 0;
    s_controls_y = s.ecount ? tm_view::controls_y(s.e[s.sel].y, s.e[s.sel].h) : tm_view::edge;
    const float bx = kEditorX, by = (float)s_controls_y, bw = kEditorWidth;
    slot(R_BAR) = make_rect(d, pc, eroot, bx, by, bw, tm_view::control_h, C_CARD, 0.97f);
    char title[120];
    if (s.ecount > 0)
        snprintf(title, sizeof(title), PSVH_T("Vùng %02d / %02d   ·   Hãy tạm dừng game", "Area %02d / %02d   ·   Pause the game first"),
                 s.sel + 1, s.ecount);
    else
        snprintf(title, sizeof(title), "%s", PSVH_T("△  Thêm vùng phụ đề", "△  Add a subtitle area"));
    slot(R_BAR_LBL0) = make_text(d, pc, lc, eroot, bx + 28, by + 12, 448, 36, 26,
                                 C_ACCENT, 1, title, &slot(R_BAR_CELL0), 0, 1, true);
    slot(R_BAR_LBL1) = make_text(
        d, pc, lc, eroot, bx + 28, by + 54, bw - 56, 32, 21, C_MUTED, 1,
        PSVH_T("D-pad   Di chuyển       R2 + D-pad   Đổi cỡ       L1 / R1   Đổi vùng       △   Thêm       □   Xóa",
               "D-pad   Move       R2 + D-pad   Resize       L1 / R1   Switch area       △   Add       □   Delete"),
        &slot(R_BAR_CELL1));
    slot(R_BAR_LBL2) = make_text(
        d, pc, lc, eroot, bx + bw - 448, by + 12, 420, 36, 22, C_WHITE, 1,
        PSVH_T("×   Lưu vùng        ○   Hủy", "×   Save        ○   Cancel"), &slot(R_BAR_CELL2), 2, 1, true);

    if (s.ecount > 0) {
        memset(s_editor_boxes, 0, sizeof(s_editor_boxes));
        slot(R_FILL) = make_rect(d, pc, eroot, 0, 0, 10, 10, C_ACCENT, 0.06f);
        for (int i = 0; i < 4; i++) slot(R_EDGE0 + i) = make_rect(d, pc, eroot, 0, 0, 10, 10, C_ACCENT, 1.0f);
        for (int i = 0; i < 4; i++) slot(R_HANDLE0 + i) = make_rect(d, pc, eroot, 0, 0, 10, 10, C_WHITE, 1.0f);
        slot(R_CHIP) = make_rect(d, pc, eroot, 0, 0, 304, 34, C_ACCENT, 1.0f);
        slot(R_CHIP_LBL) = make_text(d, pc, lc, eroot, 0, 0, 280.0f, 32.0f, 20, C_CARD, 1.0f,
                                     s.e[s.sel].name, &slot(R_CHIP_CELL), 0, 1, true);
        place_selected(pc);
    }
    Widget_Append_Child(root, eroot);
    s.edit_built = true;
    s.built_sel = s.sel;
    s.built_count = s.ecount;
}

void editor_load_from_engine() {
    s.ecount = s.count;
    memcpy(s.e, s.r, sizeof(s.e));
    if (s.sel >= s.ecount) s.sel = s.ecount - 1;
    if (s.sel < 0) s.sel = 0;
}

void open_editor(const char* src) {
    if (!poll_engine()) return;
    s.open = true;
    s.open_requested = false;
    s.wait_release = true;
    s.sel = 0;
    s.hold_ticks = 0;
    editor_load_from_engine();
    tm_http("POST", "/api/tm/overlay/edit", "1", nullptr, 0);
    LOG_INFO("psvh_tm: mo trinh chinh vung (%d vung, tu %s)", s.ecount, src ? src : "?");
}

void close_editor(MonoClass* wc, bool save) {
    char tmp[64];
    if (save) {
        for (int i = 0; i < s.ecount; i++) {
            char b[96];
            snprintf(b, sizeof(b), "%d|%d|%d|%d|%d", s.e[i].id, s.e[i].x, s.e[i].y, s.e[i].w, s.e[i].h);
            tm_http("POST", "/api/tm/overlay/region", b, tmp, sizeof(tmp));
        }
    }
    if (tm_http("POST", "/api/tm/overlay/edit", "0", tmp, sizeof(tmp)) < 0)
        tm_http("POST", "/api/tm/overlay/edit", "0", tmp, sizeof(tmp));
    destroy_editor(wc);
    s.open = false;
    s.open_requested = false;
    s.editing_remote = false;
    s.dbg_sig = 0;
    s.poll_wait = 4;
    s.reopen_cooldown = 15;
    LOG_INFO("psvh_tm: dong trinh chinh vung (%s)", save ? "luu" : "huy");
}

}  // namespace

void psvh_tm_overlay_bind_roots(PsvhTmRoots* roots) {
    if (!roots) return;
    memset(roots, 0, sizeof(*roots));
    s_roots = roots;
}

void psvh_tm_overlay_request_editor() { s.open_requested = true; }

void psvh_tm_overlay_request_qr(int seconds) {
    if (seconds < 5) seconds = 5;
    if (seconds > 120) seconds = 120;
    s.qr.pending = seconds;
}

bool psvh_tm_overlay_is_open() { return s.open; }

bool psvh_tm_overlay_wants_home_root() {
    return s.qr.until || s.qr.pending;
}

void psvh_tm_overlay_destroy(MonoClass* widget_class) {
    if (!s_roots) return;
    if (!g_psvh_ui.running()) {
        psvh_ui([&] { psvh_tm_overlay_destroy(widget_class); });
        return;
    }
    remove_widget(widget_class, slot(R_DBG));
    s.dbg_built = false;
    s.dbg_sig = 0;
    destroy_sub(widget_class);
    destroy_match(widget_class);
    destroy_items(widget_class);
    remove_widget(widget_class, slot(R_WELCOME));
    s.welcome_until = 0;
    s.welcome_shown = false;
    destroy_qr(widget_class);
    s.qr = {};
    s.engine_ok = false;
    s.sub_active = false;
    s.poll_wait = 0;
    s.combo.reset();
    s.open = s.open_requested = false;
    destroy_editor(widget_class);
}

bool psvh_tm_overlay_tick(MonoDomain* domain, MonoClass* widget_class, MonoClass* panel_class,
                          MonoClass* label_class, MonoObject* root_widget, bool menu_open,
                          const char* ps5_ip, int web_port, bool in_game) {
    if (!s_roots) return false;

    if (!root_widget) {
        if (s.dbg_built || s.edit_built || s.sub_built || slot(R_SCREEN) || slot(R_MATCH) || s.qr_built || s.welcome_shown || slot(R_WELCOME))
            psvh_tm_overlay_destroy(widget_class);
        s.open = false;
        return false;
    }

    PsvhPadState pad;
    bool pad_ok = psvh_pad_poll(&pad);

    const uint64_t now = view_time_ms();
    const bool blocked = menu_open || s.open || s.open_requested;
    const bool dismiss = !blocked && pad_ok && (pad.pressed & PSVH_PAD_CIRCLE);
    int secs = s.qr.update(now, blocked, dismiss);
    if (in_game && !s.welcome_shown) {
        s.welcome_shown = true;
        if (!blocked && !secs && !dismiss) {
            s.welcome_until = now + tm_view::welcome_seconds * 1000u;
            s.welcome_first = true;
            psvh_ui([&] {
                show_welcome(domain, panel_class, label_class, root_widget, ps5_ip, web_port);
            });
        }
    }
    if (slot(R_WELCOME) && (blocked || dismiss || secs || now >= s.welcome_until))
        remove_widget(widget_class, slot(R_WELCOME));
    /* Loading / ready messages of the engine use the same card. The menu shows
     * them itself, and the address card is never cut short. */
    if (blocked || secs) s.notice_new = false;
    if (in_game && s.notice_new && !(slot(R_WELCOME) && s.welcome_first)) {
        s.notice_new = false;
        tm_menu::Card card;
        if (tm_menu::notice_text(s.notice_code, s.notice_packs, s.notice_saved,
                                 g_psvh_lang == PSVH_LANG_VI, card)) {
            s.welcome_until = now + tm_view::welcome_seconds * 1000u;
            s.welcome_first = false;
            psvh_ui([&] {
                if (slot(R_WELCOME)) remove_widget(widget_class, slot(R_WELCOME));
                show_card(domain, panel_class, label_class, root_widget, card.title, card.text);
            });
        }
    }
    if (slot(R_WELCOME) && now < s.welcome_until) {
        const unsigned left = (unsigned)(s.welcome_until - now);
        const float y = tv_style::notice_y(tm_view::welcome_seconds * 1000u - left, left);
        if (y != s.welcome_y) {
            s.welcome_y = y;
            psvh_ui_later([panel_class, y] { Set_Property(panel_class, slot(R_WELCOME), "Y", y); });
        }
    }
    if (secs && tm_view::lan_address(ps5_ip)) {
        char url[96];
        snprintf(url, sizeof(url), "http://%s:%d/#translate", ps5_ip, web_port > 0 ? web_port : 8386);
        if (!s.qr_built || strcmp(url, s.qr_built_url) != 0) {
            psvh_ui([&] {
                build_qr_card(domain, widget_class, panel_class, label_class, root_widget, url, secs);
            });
        } else if (secs != s.qr_last_sec && slot(R_QR_CNT_LBL)) {
            char cnt[96];
            snprintf(cnt, sizeof(cnt), PSVH_T("○  Đóng  ·  Tự ẩn sau %d giây", "○  Close  ·  Hides in %ds"), secs);
            psvh_ui([&] {
                Set_Property(label_class, slot(R_QR_CNT_LBL), "Text", mono_string_new(domain, cnt));
            });
            s.qr_last_sec = secs;
        }
    } else if (s.qr_built) {
        destroy_qr(widget_class);
    }

    /* On Home Screen (not in-game), only the QR card runs */
    if (!in_game) {
        if (s.dbg_built) { remove_widget(widget_class, slot(R_DBG)); s.dbg_built = false; }
        if (s.sub_built) destroy_sub(widget_class);
        if (slot(R_MATCH)) destroy_match(widget_class);
        if (slot(R_SCREEN)) destroy_items(widget_class);
        if (s.edit_built) destroy_editor(widget_class);
        s.open = false;
        return false;
    }

    if (s.reopen_cooldown > 0) s.reopen_cooldown--;

    if (s.open_requested && !s.open && !menu_open) {
        s.open_requested = false;
        open_editor("menu");
    }

    // Refresh active subtitles about every 160 ms. Back off when idle or unavailable.
    if (!s.open && --s.poll_wait <= 0) {
        poll_engine();
        s.poll_wait = !s.engine_ok ? 20 : ((s.enabled && s.sub_cfg_on) ? (menu_open ? 5 : 2) : 10);
        if (s.engine_ok && s.editing_remote && !menu_open && s.reopen_cooldown <= 0)
            open_editor("web");
    } else if (s.open && --s.poll_wait <= 0) {
        s.poll_wait = 20;
        static char body[8192];
        if (tm_http("GET", "/api/tm/overlay.txt", nullptr, body, sizeof(body)) > 0 &&
            strstr(body, "editing=0")) {
            destroy_editor(widget_class);
            s.open = false;
            s.dbg_sig = 0;
        }
    }

    /* --- 2. Update On-TV Vietnamese Subtitle Overlay --- */
    if (s.applied_sub_vis || (s.engine_ok && s.sub_active && s.sub_vi[0]))
        psvh_ui_later([=] { update_sub_ui(domain, panel_class, label_class, root_widget, menu_open); });
    if (slot(R_MATCH) || (s.engine_ok && s.match && s.sub_active))
        psvh_ui_later([=] { update_match(domain, widget_class, panel_class, label_class, root_widget, menu_open); });
    const bool hide_items = menu_open || s.open;
    if (items_pending() || (slot(R_SCREEN) && hide_items != s.items_hidden))
        psvh_ui_later([=] { update_items(domain, widget_class, panel_class, label_class, root_widget, hide_items); });

    /* --- 3. Region Editor Shortcut (user-defined, off by default) & Controls --- */
    if (!pad_ok || menu_open || !s.engine_ok) {
        s.combo.reset();
    } else if (!s.open && s.reopen_cooldown <= 0) {
        uint32_t combo = psvh_pad_parse_combo(g_config.edit_combo);
        if (combo == psvh_pad_parse_combo(g_config.cheat_combo)) combo = 0; /* the menu wins */
        if (s.combo.update(pad.held, combo, g_config.edit_hold_ms, now)) open_editor(g_config.edit_combo);
    }
    if (s.open) {
        if (s.dbg_built) {
            remove_widget(widget_class, slot(R_DBG));
            s.dbg_built = false;
        }
        if (!s.edit_built) build_editor(domain, widget_class, panel_class, label_class, root_widget);
        if (!pad_ok || menu_open) return true;
        if (s.wait_release) {
            /* The shortcut itself must not move, add or delete a region. */
            if ((pad.held & psvh::kComboButtons) == 0) s.wait_release = false;
            return true;
        }

        if (pad.pressed & PSVH_PAD_CROSS) { close_editor(widget_class, true); return false; }
        if (pad.pressed & PSVH_PAD_CIRCLE) { close_editor(widget_class, false); return false; }

        bool rebuild = false;
        if (s.ecount > 0 && (pad.pressed & PSVH_PAD_R1)) { s.sel = (s.sel + 1) % s.ecount; rebuild = true; }
        if (s.ecount > 0 && (pad.pressed & PSVH_PAD_L1)) { s.sel = (s.sel + s.ecount - 1) % s.ecount; rebuild = true; }
        if (pad.pressed & PSVH_PAD_TRIANGLE) {
            if (s.ecount < kMax) {
                char b[96], tmp[32];
                int y = 860 - 60 * s.ecount;
                if (y < 40) y = 40;
                snprintf(b, sizeof(b), "320|%d|1280|150|%s %d", y, PSVH_T("Vùng", "Region"), s.ecount + 1);
                TmRegion keep[kMax];
                int kc = s.ecount;
                memcpy(keep, s.e, sizeof(keep));
                tm_http("POST", "/api/tm/overlay/add", b, tmp, sizeof(tmp));
                poll_engine();
                editor_load_from_engine();
                for (int i = 0; i < kc && i < s.ecount; i++) s.e[i] = keep[i];
                s.sel = s.ecount - 1;
                rebuild = true;
            }
        }
        if ((pad.pressed & PSVH_PAD_SQUARE) && s.ecount > 0) {
            char b[16], tmp[32];
            snprintf(b, sizeof(b), "%d", s.e[s.sel].id);
            TmRegion keep[kMax];
            int kc = 0;
            for (int i = 0; i < s.ecount; i++) if (i != s.sel) keep[kc++] = s.e[i];
            tm_http("POST", "/api/tm/overlay/del", b, tmp, sizeof(tmp));
            poll_engine();
            editor_load_from_engine();
            for (int i = 0; i < kc && i < s.ecount; i++) s.e[i] = keep[i];
            rebuild = true;
        }
        if (rebuild || s.built_sel != s.sel || s.built_count != s.ecount) {
            build_editor(domain, widget_class, panel_class, label_class, root_widget);
            return true;
        }

        const uint32_t dpad = pad.held & (PSVH_PAD_UP | PSVH_PAD_DOWN | PSVH_PAD_LEFT | PSVH_PAD_RIGHT);
        if (dpad && s.ecount > 0) {
            s.hold_ticks++;
            int step = s.hold_ticks > 30 ? 18 : s.hold_ticks > 10 ? 8 : 3;
            int dx = ((dpad & PSVH_PAD_RIGHT) ? step : 0) - ((dpad & PSVH_PAD_LEFT) ? step : 0);
            int dy = ((dpad & PSVH_PAD_DOWN) ? step : 0) - ((dpad & PSVH_PAD_UP) ? step : 0);
            TmRegion& r = s.e[s.sel];
            if (pad.held & PSVH_PAD_R2) { r.w += dx; r.h += dy; }
            else { r.x += dx; r.y += dy; }
            clamp(r);
            psvh_ui_later([panel_class] { place_selected(panel_class); });
        } else {
            s.hold_ticks = 0;
        }
        return true;
    }

    /* --- 4. Debug Region Outlines --- */
    bool want_dbg = s.engine_ok && s.debug && !menu_open;
    unsigned sig = want_dbg ? dbg_signature() : 0;
    if (!want_dbg) {
        if (s.dbg_built) {
            remove_widget(widget_class, slot(R_DBG));
            s.dbg_built = false;
            s.dbg_sig = 0;
        }
    } else if (!s.dbg_built || sig != s.dbg_sig) {
        psvh_ui([&] {
            remove_widget(widget_class, slot(R_DBG));
            build_debug(domain, panel_class, label_class, root_widget);
        });
        s.dbg_built = slot(R_DBG) != nullptr;
        s.dbg_sig = sig;
    }
    return false;
}
