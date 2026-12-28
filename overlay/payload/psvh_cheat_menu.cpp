/* PSVIETHOA: xem psvh_cheat_menu.hpp. */
#include "psvh_cheat_menu.hpp"
#include "psvh_image.hpp"
#include "psvh_lang.h"

#include "config.hpp"
#include "psvh_pad.hpp"
#include "psvh_tm_menu.hpp"
#include "psvh_tm_overlay.hpp"
#include "psvh_tv_style.hpp"
#include "psvh_logo.hpp"
#include "psvh_fan.hpp"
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

#define AF_INET     2
#define SOCK_STREAM 1
#define SOL_SOCKET  0xffff
#define SO_RCVTIMEO 0x1006
#define SO_SNDTIMEO 0x1005

struct bsd_sockaddr_in {
    uint8_t  sin_len;
    uint8_t  sin_family;
    uint16_t sin_port;
    uint32_t sin_addr;
    uint8_t  sin_zero[8];
};

/* ----------------------------------------------------------- noi voi dich vu */

/* Goi mot lenh sang dich vu cheat, nhan tra loi. Tra ve so byte, hoac -1.
 *
 * Co thoi gian cho ro rang: dich vu nam cung may nhung neu no chet thi menu
 * khong duoc treo theo — nguoi dung dang o trong game. */
long psvh_cheat_call(const char* cmd, char* out, unsigned out_size, int wait_s) {
    long fd = __syscall(SYS_socket, AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    struct { long tv_sec; long tv_usec; } tv = {wait_s, 0};
    __syscall(SYS_setsockopt, fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    __syscall(SYS_setsockopt, fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    struct bsd_sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_len = sizeof(addr);
    addr.sin_family = AF_INET;
    addr.sin_port = (uint16_t)(((PSVH_CHEAT_MENU_PORT & 0xFF) << 8) |
                               ((PSVH_CHEAT_MENU_PORT >> 8) & 0xFF));
    addr.sin_addr = 0x0100007F; /* 127.0.0.1, da o dang big-endian cua mang */

    if (__syscall(SYS_connect, fd, &addr, sizeof(addr)) < 0) {
        __syscall(SYS_close, fd);
        return -1;
    }

    unsigned clen = (unsigned)strlen(cmd);
    if (__syscall(SYS_write, fd, cmd, clen) != (long)clen) {
        __syscall(SYS_close, fd);
        return -1;
    }

    unsigned total = 0;
    while (total + 1 < out_size) {
        long n = __syscall(SYS_read, fd, out + total, out_size - 1 - total);
        if (n <= 0) break;
        total += (unsigned)n;
    }
    out[total] = '\0';
    __syscall(SYS_close, fd);
    return (long)total;
}

/* PSVIETHOA: gui mot lenh co than DAI sang dich vu: `head`, roi `first` (phan
 * than da nam san trong bo dem), roi doc tiep `remaining` byte tu socket
 * `src_fd` (trinh duyet) chuyen thang sang — khong gom ca file vao bo nho. */
long psvh_cheat_stream(const char* head, const char* first, unsigned first_len,
                       long src_fd, unsigned remaining, char* out,
                       unsigned out_size) {
    long fd = __syscall(SYS_socket, AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    struct { long tv_sec; long tv_usec; } tv = {20, 0};
    __syscall(SYS_setsockopt, fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    __syscall(SYS_setsockopt, fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    struct bsd_sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_len = sizeof(addr);
    addr.sin_family = AF_INET;
    addr.sin_port = (uint16_t)(((PSVH_CHEAT_MENU_PORT & 0xFF) << 8) |
                               ((PSVH_CHEAT_MENU_PORT >> 8) & 0xFF));
    addr.sin_addr = 0x0100007F;
    if (__syscall(SYS_connect, fd, &addr, sizeof(addr)) < 0) {
        __syscall(SYS_close, fd);
        return -1;
    }

    auto send_all = [&](const char* p, unsigned n) -> bool {
        while (n) {
            long w = __syscall(SYS_write, fd, p, n);
            if (w <= 0) return false;
            p += w;
            n -= (unsigned)w;
        }
        return true;
    };

    bool ok = send_all(head, (unsigned)strlen(head));
    if (ok && first_len) ok = send_all(first, first_len);
    static char chunk[16384];
    while (ok && remaining) {
        unsigned ask = remaining < sizeof(chunk) ? remaining : (unsigned)sizeof(chunk);
        long r = __syscall(SYS_read, src_fd, chunk, ask);
        if (r <= 0) { ok = false; break; }
        ok = send_all(chunk, (unsigned)r);
        remaining -= (unsigned)r;
    }

    unsigned total = 0;
    while (total + 1 < out_size) {
        long n = __syscall(SYS_read, fd, out + total, out_size - 1 - total);
        if (n <= 0) break;
        total += (unsigned)n;
    }
    out[total] = '\0';
    __syscall(SYS_close, fd);
    return (long)total;
}

/* ------------------------------------------------------------ trang thai --- */

#define PSVH_MENU_MAX_ITEMS 128
constexpr int PSVH_MENU_ROWS = tv_style::rows; /* so dong nhin thay cung luc */

struct MenuItem {
    char name[96];
    bool on;
    bool master;
};

static struct {
    bool visible;
    int  cursor;
    int  scroll;
    int  count;
    MenuItem items[PSVH_MENU_MAX_ITEMS];

    char game[128];
    char title_id[16];
    char version[32];
    char note[200];
    bool mismatch;

    char status[200];
    int  status_ticks; /* con bao nhieu nhip nua thi xoa dong trang thai */

    bool pad_ready;
    int  pad_retry;    /* dem nguoc toi lan thu mo tay cam ke tiep */
    int  refresh_countdown;

    uint32_t repeat_mask; /* huong dang giu */
    int      repeat_wait; /* con bao nhieu nhip nua thi lap lai */

    /* PSVIETHOA:
     * TAB_HUB   = Tong quan (chon nhanh)
     * TAB_TR    = Dich Game (Viet Hoa Offline & OPUS-MT)
     * TAB_TM    = Thuyet Minh (Giong doc AI & Che do Game san Tieng Viet)
     * TAB_CHEAT = Cheat cua game dang chay
     * TAB_FG    = Tao khung hinh (GTA VI mvfg) */
    int  tab;
    int  fg_cursor;
    int  fg_scroll;
    int  hub_cursor;
    int  hud_cursor;
    int  tr_cursor;
    int  tr_scroll;
    int  tm_cursor;
    int  tm_scroll;
} s_menu;

enum { TAB_CHEAT = 0, TAB_FG = 1, TAB_HUB = 2, TAB_TM = 3, TAB_TR = 4, TAB_HUD = 5 };

enum { HUB_MODE, HUB_TR, HUB_TM, HUB_AREA, HUB_STATS, HUB_HUD, HUB_CHEAT, HUB_QR, HUB_ROWS };
enum { H_ENABLE, H_LAYOUT, H_FONT, H_SIZE, H_ANCHOR, H_BG, H_FAN, H_TARGET, H_SAVE, H_ROWS };
static OverlayConfig s_draft;

static void hud_adjust(int row, int delta) {
    auto& c = s_draft;
    switch (row) {
    case H_ENABLE: c.enabled = !c.enabled; break;
    case H_LAYOUT: c.hud_layout = (c.hud_layout + delta + HUD_LAYOUTS) % HUD_LAYOUTS; break;
    case H_FONT: c.hud_font = (c.hud_font + delta + HUD_FONTS) % HUD_FONTS; break;
    case H_SIZE:
        if (c.font_size + delta >= 10 && c.font_size + delta <= 48) c.font_size += delta;
        break;
    case H_ANCHOR: {
        int pos = (c.position_vertical * 3 + c.position_horizontal + delta + 6) % 6;
        c.position_vertical = pos / 3;
        c.position_horizontal = pos % 3;
        break;
    }
    case H_BG: c.bg_visible = !c.bg_visible; break;
    case H_FAN: c.fan_auto = !c.fan_auto; break;
    case H_TARGET:
        if (c.fan_target + delta >= PSVH_FAN_TARGET_MIN && c.fan_target + delta <= PSVH_FAN_TARGET_MAX)
            c.fan_target += delta;
        break;
    }
}

/* Showing or hiding the performance bar needs no separate save. */
static ConfigResult hud_toggle() {
    auto next = g_config;
    next.enabled = !next.enabled;
    const ConfigResult result = config_commit(next);
    if (result != CONFIG_CONFLICT) {
        s_draft.enabled = next.enabled;
        s_draft.revision = next.revision + 1;
    }
    return result;
}

static const char* hud_option(int row, char* buf, size_t size) {
    const auto& c = s_draft;
    const char* layouts[] = {PSVH_T("Cột dọc","Vertical"), PSVH_T("Hàng ngang","Horizontal"),
                             PSVH_T("Hai cột","Two columns"), PSVH_T("Chỉ FPS","FPS only"),
                             PSVH_T("Thanh sát mép","Edge bar")};
    const char* fonts[] = {PSVH_T("Thường","Regular"), PSVH_T("Đậm","Bold"),
                           PSVH_T("Cổ điển","Classic"), PSVH_T("Số điện tử","Digital")};
    const char* anchors[] = {PSVH_T("Trên trái","Top left"), PSVH_T("Trên giữa","Top center"),
        PSVH_T("Trên phải","Top right"), PSVH_T("Dưới trái","Bottom left"),
        PSVH_T("Dưới giữa","Bottom center"), PSVH_T("Dưới phải","Bottom right")};
    switch (row) {
    case H_ENABLE: return c.enabled ? PSVH_T("Bật","On") : PSVH_T("Tắt","Off");
    case H_LAYOUT: return layouts[c.hud_layout];
    case H_FONT: return fonts[c.hud_font];
    case H_SIZE: snprintf(buf, size, "%d pt", c.font_size); return buf;
    case H_ANCHOR: {
        int pos = c.position_vertical * 3 + c.position_horizontal;
        return pos >= 0 && pos < 6 ? anchors[pos] : "--";
    }
    case H_BG: return c.bg_visible ? PSVH_T("Bật","On") : PSVH_T("Tắt","Off");
    case H_FAN: return c.fan_auto ? PSVH_T("Theo CPU","CPU threshold") : PSVH_T("Hệ thống","System");
    case H_TARGET: snprintf(buf, size, "%d°C", c.fan_target); return buf;
    default: return PSVH_T("Áp dụng ›","Apply ›");
    }
}

/* What happens to the dialogue is one choice on the first page (HUB_MODE). The
 * two pages below only hold the details of the translation and the voice. */
enum { TR_ROW_AI, TR_ROW_MENU, TR_ROW_STYLE, TR_ROW_SAVED, TR_ROW_COVER, TR_ROW_BACK, TR_ROW_SIZE, TR_ROW_SRC, TR_ROW_FRAME, TR_ROWS };
enum { TM_ROW_VOICE, TM_ROW_VOLUME, TM_ROW_SPEED, TM_ROW_NAMES, TM_ROW_TRY, TM_ROWS };

static const char* const k_tr_styles[4] = {"Tự nhiên", "Cha / con", "Ta / ngươi", "Tôi / bạn"};
static const char* const k_tr_styles_en[4] = {"Natural", "Father / child", "Ta / nguoi", "Toi / ban"};
static const int k_sub_sizes[6] = {24, 28, 32, 36, 40, 44};

static void set_status(const char* text, int ticks = 80 /* ~3 s */) {
    snprintf(s_menu.status, sizeof(s_menu.status), "%s", text);
    s_menu.status_ticks = ticks;
}

static tm_menu::State s_tm = tm_menu::start;
static int s_mode_wait;                    // ticks until the picked mode is applied
static int s_mode_send = -1;               // mode the engine still has to be told
static int s_mode_tries;
static int s_clear_armed;                  // ticks left to confirm deleting saved lines

static int sub_size_index() {
    int best = 0;
    for (int i = 1; i < 6; i++)
        if (abs(s_tm.sub_size - k_sub_sizes[i]) < abs(s_tm.sub_size - k_sub_sizes[best])) best = i;
    return best;
}

static long tm_http_call(const char* method, const char* path, const char* body,
                         char* out, unsigned out_size, long wait_ms) {
    long fd = __syscall(SYS_socket, AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct { long tv_sec; long tv_usec; } tv = {wait_ms / 1000, wait_ms % 1000 * 1000};
    __syscall(SYS_setsockopt, fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    __syscall(SYS_setsockopt, fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    struct bsd_sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_len = sizeof(addr);
    addr.sin_family = AF_INET;
    addr.sin_port = (uint16_t)(((8390 & 0xFF) << 8) | ((8390 >> 8) & 0xFF));
    addr.sin_addr = 0x0100007F;
    if (__syscall(SYS_connect, fd, &addr, sizeof(addr)) < 0) {
        __syscall(SYS_close, fd);
        return -1;
    }
    char req[768];
    unsigned blen = body ? (unsigned)strlen(body) : 0;
    int n = snprintf(req, sizeof(req),
                     "%s %s HTTP/1.0\r\nContent-Type: application/json\r\nContent-Length: %u\r\n\r\n%s",
                     method, path, blen, body ? body : "");
    if (n <= 0 || __syscall(SYS_write, fd, req, (unsigned)n) != n) {
        __syscall(SYS_close, fd);
        return -1;
    }
    static char raw[8192];
    unsigned total = 0;
    while (total + 1 < sizeof(raw)) {
        long r = __syscall(SYS_read, fd, raw + total, sizeof(raw) - 1 - total);
        if (r <= 0) break;
        total += (unsigned)r;
    }
    raw[total] = '\0';
    __syscall(SYS_close, fd);
    const char* b = strstr(raw, "\r\n\r\n");
    if (!b) return -1;
    b += 4;
    if (out && out_size) {
        unsigned l = (unsigned)strlen(b);
        if (l + 1 > out_size) l = out_size - 1;
        memcpy(out, b, l);
        out[l] = '\0';
        return (long)l;
    }
    return 0;
}

/* True when something on screen has to change. */
static bool tm_tv_refresh() {
    static tm_menu::State prev;
    memcpy(&prev, &s_tm, sizeof(prev));
    static char text[1024];
    tm_menu::State next = s_tm;
    next.answers = tm_http_call("GET", "/api/tm/menu", nullptr, text, sizeof(text), 250) > 0 &&
                   tm_menu::parse(text, next);
    next.quiet = next.answers ? 0 : s_tm.quiet < 60 ? s_tm.quiet + 1 : 60;
    if (next.answers) {
        next.wanted = true;
        next.crashed = false;
    } else {
        char buf[512];
        if (psvh_cheat_call("TMSTAT\n", buf, sizeof(buf)) > 0) {
            next.wanted = strstr(buf, "\"mode\":true") != nullptr;
            next.crashed = strstr(buf, "\"crashed\":true") != nullptr;
        }
        if (!next.wanted) next.mode = tm_menu::MODE_OFF;
    }
    // Keep showing what was just picked until the engine has it.
    if (s_mode_wait > 0 || s_mode_send >= 0) next.mode = s_tm.mode;
    s_tm = next;
    return memcmp(&prev, &s_tm, sizeof(prev)) != 0;
}

/* Sends one changed setting, never the whole page: the phone may be open on the
 * same settings. The answer says whether it is really on the disk. */
static bool tm_tv_send(const char* fields) {
    char body[160], reply[160];
    snprintf(body, sizeof(body), "{%s}", fields);
    const bool ok = tm_http_call("POST", "/api/tm/config", body, reply, sizeof(reply), 1500) > 0 &&
                    strstr(reply, "\"ok\":true");
    if (!ok)
        set_status(!s_tm.wanted ? PSVH_T("Đang tắt. Hãy chọn Chế độ ở trang đầu trước.", "Off. Choose a mode on the first page first.")
                                : PSVH_T("Chưa đổi được. Đợi vài giây rồi thử lại.", "Not changed. Wait a few seconds and try again."));
    else if (strstr(reply, "\"saved\":false"))
        set_status(PSVH_T("Đã đổi nhưng chưa lưu được. Kiểm tra dung lượng PS5.", "Changed but not saved. Check free space."));
    else
        set_status(PSVH_T("Đã lưu.", "Saved."), 45);
    tm_tv_refresh();
    return ok;
}

/* The service really stops when the mode is Off, so the game gets the memory. */
static void tm_tv_apply_mode() {
    char reply[256];
    if (s_tm.mode == tm_menu::MODE_OFF) {
        s_mode_send = -1;
        if (psvh_cheat_call("TMSTOP\n", reply, sizeof(reply)) > 0) {
            s_tm.wanted = false;
            set_status(PSVH_T("Đã tắt dịch và đọc.", "Translation and voice are off."));
        } else if (tm_tv_send("\"play_mode\":\"off\"")) {
            set_status(PSVH_T("Đã tắt dịch và đọc.", "Translation and voice are off."));
        }
        return;
    }
    s_mode_send = s_tm.mode;
    s_mode_tries = 0;
    if (s_tm.answers) return;
    if (psvh_cheat_call("TMSTART\n", reply, sizeof(reply), 6) > 0 && strstr(reply, "\"ok\":true")) {
        s_tm.wanted = true;
        set_status(PSVH_T("Đang bật, chờ vài giây…", "Switching on, a few seconds…"));
    } else {
        s_mode_send = -1;
        s_tm.mode = tm_menu::MODE_OFF;
        set_status(PSVH_T("Chưa bật được. Chép đủ thư mục thuyetminh rồi nạp lại ELF.",
                          "Could not start. Copy the whole thuyetminh folder and load the ELF again."));
    }
}

/* Runs on every tick, open menu or not: a mode picked right before the menu was
 * closed still has to reach an engine that is only just starting. */
static bool tm_tv_mode_tick() {
    static int pause;
    if (s_mode_wait > 0) {
        if (--s_mode_wait) return false;
        tm_tv_apply_mode();
        pause = 1;
        return true;
    }
    if (s_mode_send < 0 || --pause > 0) return false;
    pause = 15;
    char body[64], reply[160];
    snprintf(body, sizeof(body), "{\"play_mode\":\"%s\"}", tm_menu::mode_ids[s_mode_send]);
    if (tm_http_call("POST", "/api/tm/config", body, reply, sizeof(reply), 1500) > 0 && strstr(reply, "\"ok\":true")) {
        s_mode_send = -1;
        set_status(strstr(reply, "\"saved\":false")
            ? PSVH_T("Đã đổi nhưng chưa lưu được. Kiểm tra dung lượng PS5.", "Changed but not saved. Check free space.")
            : PSVH_T("Đã lưu chế độ.", "Mode saved."), 45);
        tm_tv_refresh();
        return true;
    }
    if (++s_mode_tries < 40) return false;
    s_mode_send = -1;
    set_status(PSVH_T("Dịch vụ không trả lời. Hãy nạp lại ELF.", "The service does not answer. Load the ELF again."));
    tm_tv_refresh();
    return true;
}

static void tm_tv_clear_saved() {
    char text[160], reply[128], n[16];
    if (!s_tm.answers) {
        set_status(PSVH_T("Đang tắt. Hãy chọn Chế độ ở trang đầu trước.", "Off. Choose a mode on the first page first."));
        return;
    }
    if (!s_tm.saved) {
        set_status(PSVH_T("Game này chưa có câu nào được lưu.", "No saved lines for this game yet."));
        return;
    }
    const bool vi = g_psvh_lang == PSVH_LANG_VI;
    if (!s_clear_armed) {
        snprintf(text, sizeof(text), PSVH_T("Bấm × lần nữa để xóa %s câu đã lưu của game này.",
                                            "Press × again to delete %s saved lines of this game."),
                 tm_menu::count_text(s_tm.saved, vi, n));
        set_status(text, 120);
        s_clear_armed = 120;
        return;
    }
    s_clear_armed = 0;
    const char* removed = tm_http_call("POST", "/api/tm/saved/clear", "{}", reply, sizeof(reply), 1500) > 0
        ? strstr(reply, "\"removed\":") : nullptr;
    if (removed) {
        snprintf(text, sizeof(text), PSVH_T("Đã xóa %s câu. AI sẽ dịch lại khi gặp.",
                                            "Deleted %s lines. The AI translates them again when needed."),
                 tm_menu::count_text(atoi(removed + strlen("\"removed\":")), vi, n));
        set_status(text);
    } else {
        set_status(PSVH_T("Chưa xóa được. Hãy thử lại.", "Not deleted. Please try again."));
    }
    tm_tv_refresh();
}

bool psvh_cheat_menu_pad_ok() { return s_menu.pad_ready; }

/* ------------------------------------------------- tab tao khung hinh ----- */

/* ps5-mvfg (github.com/Swordpdf/ps5-mvfg): tao khung hinh cho GTA VI. No la
 * payload rieng; moi tuy chon la cong tac /data/ps5-fg-<ten>, loader doc/ghi
 * ho (FGSTAT / FGSET, psvh_mvfg.c). Bang duoi la menu cua chinh mvfg
 * (native/m3b3/menu_draw.h), cung cong tac, ghi tieng Viet.
 *
 * Ma GTA VI: PPSA38500 (Ultimate, ban mvfg viet cho), PPSA01547 (ban thuong),
 * PPSA29660 (Nhat). ELF mvfg hien chi nhan PPSA38500 — hai ma kia van hien
 * tab nhung ghi ro la chua ho tro. */
static bool is_gta6(const char* id) {
    return !strcmp(id, "PPSA38500") || !strcmp(id, "PPSA01547") ||
           !strcmp(id, "PPSA29660");
}

enum FgKind {
    FG_RUN, FG_AUTOSTART, FG_GEN, FG_ENGINE, FG_RCAS, FG_PROFILE, FG_HUDBOX,
    FG_STALE, FG_CUT, FG_HUDEDGE, FG_LSFGHDR, FG_FLOW, FG_STATS, FG_COLOR,
    FG_FPS, FG_120HZ, FG_BLUR, FG_FPSCOUNTER, FG_GPUMEM, FG_SKIPINTRO,
    FG_CLOSEFIX, FG_ROWS
};

struct FgRow {
    const char* vi;
    const char* en;
    int nvals;
    const char* vvi[4];
    const char* ven[4];
    const char* hvi;
    const char* hen;
};

static const FgRow k_fg[FG_ROWS] = {
    {"Chạy mvfg", "Run mvfg", 0, {}, {},
     "×  chạy / dừng mvfg  ·  file auto-mvfg120.elf để trong thư mục backport GTA VI",
     "×  start / stop mvfg  ·  put auto-mvfg120.elf in the GTA VI backport folder"},
    {"Tự Chạy Cùng Overlay", "Start With The Overlay", 2,
     {"Tắt", "Bật"}, {"Off", "On"},
     "Overlay nạp lên lúc bật máy là chạy luôn mvfg, khỏi gửi tay",
     "Starts mvfg whenever the overlay loads, no manual send"},
    {"Tạo Khung Hình", "Frame Generation", 3,
     {"Tự động", "1×", "Tắt"}, {"Auto", "1×", "Off"},
     "Tự động: 2 khung tạo thêm ở 120 Hz, 1 ở 60 Hz  ·  Tắt: chỉ khung thật",
     "Auto: 2 generated frames at 120 Hz, 1 at 60 Hz  ·  Off: real frames only"},
    {"Bộ Tạo", "Generator", 3,
     {"Vector", "LSFG", "FSR3"}, {"Motion", "LSFG", "FSR3"},
     "Vector: vector chuyển động của game  ·  LSFG: Lossless Scaling  ·  FSR3: AMD FSR 3.1, nhanh",
     "Motion: the game's motion vectors  ·  LSFG: Lossless Scaling  ·  FSR3: AMD FSR 3.1, fast"},
    {"Độ Nét RCAS", "RCAS Sharpness", 4,
     {"Tắt", "Thấp", "Vừa", "Cao"}, {"Off", "Low", "Med", "High"},
     "Làm nét FidelityFX cho cả khung thật lẫn khung tạo thêm  ·  áp dụng ngay",
     "FidelityFX sharpening on real and generated frames  ·  at once"},
    {"Độ Phân Giải Render", "Render Profile", 4,
     {"Chất lượng", "Cân bằng", "Nhanh", "Hiệu năng"}, {"Quality", "Balanced", "Fast", "Perf"},
     "Game render 67% / 60% / 55% / 50% rồi đưa lên 4K  ·  áp dụng lần mở game sau",
     "Game renders at 67% / 60% / 55% / 50% of 4K  ·  next launch"},
    {"Ô HUD", "HUD Boxes", 2,
     {"Luôn", "Dò"}, {"Always", "Detect"},
     "Luôn: lấy bản đồ nhỏ, ô HUD từ khung thật  ·  Dò: chỉ khi chúng đang hiện",
     "Always: minimap and HUD boxes from the real frame  ·  Detect: only when seen"},
    {"Menu & Tạm Dừng", "Menus & Pauses", 2,
     {"Thật", "Trộn"}, {"Real", "Blend"},
     "Thật: menu và lúc tạm dừng lặp lại khung thật  ·  Trộn: vẫn tạo khung",
     "Real: menus and pauses repeat the real frame  ·  Blend: generate anyway"},
    {"Chuyển Cảnh", "Camera Cuts", 2,
     {"Thật", "Trộn"}, {"Real", "Blend"},
     "Thật: lúc chuyển cảnh hiện khung thật, không trộn hai cảnh khác nhau",
     "Real: show the real frame on a cut instead of blending two shots"},
    {"Viền HUD", "HUD Edges", 2,
     {"Sắc nét", "Trộn"}, {"Sharp", "Blend"},
     "Sắc nét: giữ ô HUD từ khung thật  ·  Trộn: tạo cùng phần còn lại",
     "Sharp: HUD rectangles from the real frame  ·  Blend: generate them too"},
    {"LSFG Khi HDR", "LSFG In HDR", 2,
     {"Tắt", "Bật"}, {"Off", "On"},
     "Cho LSFG chạy khi xuất HDR  ·  thử nghiệm, mới thử trên PS5 thường",
     "Lets LSFG run with HDR output  ·  experimental, base PS5 only"},
    {"Độ Phân Giải Luồng LSFG", "LSFG Flow Scale", 4,
     {"Tự động", "50%", "75%", "100%"}, {"Auto", "50%", "75%", "100%"},
     "Độ phân giải optical flow của LSFG: thấp hơn thì nhanh hơn  ·  áp dụng lần mở game sau",
     "LSFG optical-flow resolution: lower is faster  ·  next launch"},
    {"Bảng Thông Số", "Stats Overlay", 2,
     {"Tắt", "Bật"}, {"Off", "On"},
     "Góc trên trái: FPS thật / tổng, nhiệt CPU / GPU, quạt  ·  áp dụng ngay",
     "Top left: real / total fps, CPU / GPU temperature, fan  ·  at once"},
    {"Màu Sắc & Tương Phản", "Color & Contrast", 4,
     {"Gốc", "Nhẹ", "Rực", "Điện ảnh"}, {"Off", "Subtle", "Vivid", "Cinema"},
     "Tăng độ rực và tương phản mà không làm cháy vùng sáng  ·  áp dụng ngay",
     "Vibrance and highlight-safe contrast  ·  at once"},
    {"Khung Hình/Giây", "Frame Rate", 4,
     {"Tắt", "Mở khoá", "Khoá 40", "Tối đa"}, {"Off", "Unlocked", "40 lock", "Full"},
     "Mở khoá: bỏ giới hạn 30  ·  Khoá 40 cần màn 120 Hz  ·  áp dụng lần mở game sau",
     "Unlocked lifts the 30 cap  ·  40 lock needs 120 Hz  ·  next launch"},
    {"Xuất 120 Hz", "120 Hz Output", 2,
     {"Tự động", "Ép 120"}, {"Auto", "Forced"},
     "Ép 120: yêu cầu xuất 120 Hz ngay và mỗi lần mở game (cần màn 120 Hz)",
     "Forced asks for 120 Hz output now and every launch (120 Hz screen)"},
    {"Làm Mờ Chuyển Động", "Motion Blur", 2,
     {"Bật", "Tắt"}, {"On", "Off"},
     "Tắt: khung tạo thêm không bị nhoè  ·  áp dụng lần mở game sau",
     "Off: no blur smearing generated frames  ·  next launch"},
    {"Bộ Đếm FPS Của Game", "Game FPS Counter", 2,
     {"Tắt", "Bật"}, {"Off", "On"},
     "Bộ đếm FPS / CPU / GPU sẵn có trong game  ·  áp dụng lần mở game sau",
     "The game's own FPS / CPU / GPU counter  ·  next launch"},
    {"Bộ Nhớ GPU", "GPU Memory", 2,
     {"Gốc", "-1 GIB"}, {"Stock", "-1 GIB"},
     "PS5 thường tự áp dụng (bớt 1 GiB cho game)  ·  không dùng trên PS5 Pro",
     "Base PS5 applies it by itself (1 GiB less for the game)  ·  not on Pro"},
    {"Bỏ Logo Mở Đầu", "Skip Intro Logos", 2,
     {"Tắt", "Bật"}, {"Off", "On"},
     "Bỏ đoạn logo lúc mở game  ·  áp dụng lần mở game sau",
     "Skips the logo movie at startup  ·  next launch"},
    {"Sửa Lỗi Thoát Game", "Close Game Fix", 2,
     {"Tắt", "Bật"}, {"Off", "On"},
     "Không treo / lỗi CE-108255-1 khi thoát game sau khi tải save  ·  lần mở sau",
     "No hang / CE-108255-1 when closing after loading a save  ·  next launch"},
};

static const char* const k_fg_flags[] = {
    "gens0", "gens1", "lsfg", "mvfg", "hudalways", "huddetect", "nostale",
    "nocut", "nohudmask", "lsfg-hdr", "flow50", "flow75", "flow100", "stats",
    "patch-fps-unlock", "patch-fps-40", "patch-fps-full", "patch-120hz",
    "patch-noblur", "patch-fpscounter", "patch-gpumem", "patch-skipintro",
    "patch-closefix",
    /* mvfg V0.6 (ban FSR3) */
    "fsr3", "rcas-low", "rcas-med", "rcas-high", "color-subtle", "color-vivid", "color-cinema", "profile-balanced", "profile-fast", "profile-perf",
};
#define K_FG_FLAGS (int)(sizeof(k_fg_flags) / sizeof(k_fg_flags[0]))

static struct {
    bool loaded;    /* FGSTAT tra loi duoc */
    bool running;   /* launcher mvfg dang chay */
    bool elf;       /* co file ELF tren may */
    bool autostart;
    bool flag[K_FG_FLAGS];
} s_fg;

static bool fgf(const char* name) {
    for (int i = 0; i < K_FG_FLAGS; i++)
        if (!strcmp(k_fg_flags[i], name)) return s_fg.flag[i];
    return false;
}

static void fg_refresh() {
    static char buf[2048];
    buf[0] = '\0';
    if (psvh_cheat_call("FGSTAT\n", buf, sizeof(buf)) <= 0 || buf[0] != 'S') {
        s_fg.loaded = false;
        return;
    }
    s_fg.loaded = true;
    s_fg.running = buf[2] == '1';
    s_fg.elf = buf[4] == '1';
    s_fg.autostart = buf[6] == '1';
    for (int i = 0; i < K_FG_FLAGS; i++) {
        char key[40];
        snprintf(key, sizeof(key), "\nF|%s|", k_fg_flags[i]);
        const char* p = strstr(buf, key);
        s_fg.flag[i] = p && p[strlen(key)] == '1';
    }
}

/* Gia tri hien tai cua mot dong — cung cach doc cong tac nhu menu.inc cua
 * mvfg. "O HUD": ban mvfg cua nguoi dung dung huddetect (bat = DO), ban moi
 * dung hudalways (bat = LUON); ghi ca hai cho khop moi ban. */
static int fg_value(int row) {
    switch (row) {
    case FG_AUTOSTART:  return s_fg.autostart ? 1 : 0;
    case FG_GEN:        return fgf("gens0") ? 2 : fgf("gens1") ? 1 : 0;
    case FG_ENGINE:     return fgf("fsr3") ? 2 : fgf("lsfg") ? 1 : 0;
    case FG_RCAS:       return fgf("rcas-high") ? 3 : fgf("rcas-med") ? 2 : fgf("rcas-low") ? 1 : 0;
    case FG_PROFILE:    return fgf("profile-perf") ? 3 : fgf("profile-fast") ? 2
                             : fgf("profile-balanced") ? 1 : 0;
    case FG_COLOR:      return fgf("color-cinema") ? 3 : fgf("color-vivid") ? 2
                             : fgf("color-subtle") ? 1 : 0;
    case FG_HUDBOX:     return (fgf("huddetect") && !fgf("hudalways")) ? 1 : 0;
    case FG_STALE:      return fgf("nostale") ? 1 : 0;
    case FG_CUT:        return fgf("nocut") ? 1 : 0;
    case FG_HUDEDGE:    return fgf("nohudmask") ? 1 : 0;
    case FG_LSFGHDR:    return fgf("lsfg-hdr") ? 1 : 0;
    case FG_FLOW:       return fgf("flow100") ? 3 : fgf("flow75") ? 2 : fgf("flow50") ? 1 : 0;
    case FG_STATS:      return fgf("stats") ? 1 : 0;
    case FG_FPS:        return fgf("patch-fps-unlock") ? 1 : fgf("patch-fps-40") ? 2
                             : fgf("patch-fps-full") ? 3 : 0;
    case FG_120HZ:      return fgf("patch-120hz") ? 1 : 0;
    case FG_BLUR:       return fgf("patch-noblur") ? 1 : 0;
    case FG_FPSCOUNTER: return fgf("patch-fpscounter") ? 1 : 0;
    case FG_GPUMEM:     return fgf("patch-gpumem") ? 1 : 0;
    case FG_SKIPINTRO:  return fgf("patch-skipintro") ? 1 : 0;
    case FG_CLOSEFIX:   return fgf("patch-closefix") ? 1 : 0;
    }
    return 0;
}

static bool fg_set(const char* name, bool on) {
    char cmd[64], reply[128];
    snprintf(cmd, sizeof(cmd), "FGSET %s %d\n", name, on ? 1 : 0);
    return psvh_cheat_call(cmd, reply, sizeof(reply)) > 0 && !strncmp(reply, "OK", 2);
}

/* Ghi gia tri moi cua mot dong — cung cong tac nhu flag_set cua mvfg. */
static bool fg_apply(int row, int v) {
    bool ok = true;
    switch (row) {
    case FG_AUTOSTART: ok = fg_set("psvh-autostart", v == 1); break;
    case FG_GEN:
        ok = fg_set("gens0", v == 2) && fg_set("gens1", v == 1); break;
    case FG_ENGINE:
        ok = fg_set("fsr3", v == 2) && fg_set("lsfg", v == 1) &&
             fg_set("mvfg", v == 0);
        break;
    case FG_RCAS:
        ok = fg_set("rcas-low", v == 1) && fg_set("rcas-med", v == 2) &&
             fg_set("rcas-high", v == 3);
        break;
    case FG_PROFILE:
        ok = fg_set("profile-balanced", v == 1) && fg_set("profile-fast", v == 2) &&
             fg_set("profile-perf", v == 3);
        break;
    case FG_COLOR:
        ok = fg_set("color-subtle", v == 1) && fg_set("color-vivid", v == 2) &&
             fg_set("color-cinema", v == 3);
        break;
    case FG_HUDBOX:
        ok = fg_set("hudalways", v == 0) && fg_set("huddetect", v == 1); break;
    case FG_STALE:   ok = fg_set("nostale", v == 1); break;
    case FG_CUT:     ok = fg_set("nocut", v == 1); break;
    case FG_HUDEDGE: ok = fg_set("nohudmask", v == 1); break;
    case FG_LSFGHDR: ok = fg_set("lsfg-hdr", v == 1); break;
    case FG_FLOW:
        ok = fg_set("flow50", v == 1) && fg_set("flow75", v == 2) &&
             fg_set("flow100", v == 3);
        break;
    case FG_STATS: ok = fg_set("stats", v == 1); break;
    case FG_FPS:
        ok = fg_set("patch-fps-unlock", v == 1) && fg_set("patch-fps-40", v == 2) &&
             fg_set("patch-fps-full", v == 3);
        break;
    case FG_120HZ:      ok = fg_set("patch-120hz", v == 1); break;
    case FG_BLUR:       ok = fg_set("patch-noblur", v == 1); break;
    case FG_FPSCOUNTER: ok = fg_set("patch-fpscounter", v == 1); break;
    case FG_GPUMEM:     ok = fg_set("patch-gpumem", v == 1); break;
    case FG_SKIPINTRO:  ok = fg_set("patch-skipintro", v == 1); break;
    case FG_CLOSEFIX:   ok = fg_set("patch-closefix", v == 1); break;
    }
    return ok;
}

/* ------------------------------------------------------------- widget ------ */

/* Moi DONG chu la mot Panel rieng dat tuyet doi bang X/Y, ben trong chua mot
 * Label. Day la khuon ma HUD dung va chay dung.
 *
 * Lan dau tao nhet het Label vao chung mot Panel roi xep bang MarginTop —
 * ket qua tren TV la moi dong de chong len nhau o cung mot cho. MarginTop
 * trong PUI khong phai toa do tuyet doi; chi X/Y cua Panel moi la. */

enum {
    IDX_TITLE, IDX_SUB, IDX_STATUS, IDX_STATUS2, IDX_HINT1, IDX_TELEM, IDX_PREV, IDX_TABBAR,
    IDX_CREDIT, IDX_NAME0,
    IDX_STATE0 = IDX_NAME0 + PSVH_MENU_ROWS,
    PSVH_MENU_LINES = IDX_STATE0 + PSVH_MENU_ROWS
};

struct MenuUi {
    MonoObject* menu_root;
    MonoObject* card;
    MonoObject* hintbar;
    MonoObject* footer;
    MonoObject* list;
    MonoObject* selrow;
    MonoObject* selbar;
    MonoObject* cells[PSVH_MENU_LINES];
    MonoObject* labels[PSVH_MENU_LINES];
    MonoObject* bar_a[PSVH_MENU_ROWS];
    MonoObject* bar_b[PSVH_MENU_ROWS];
    bool built;
};

static_assert(sizeof(MenuUi) <= sizeof(PsvhCheatMenuRoots),
              "PsvhCheatMenuRoots qua nho cho MenuUi");
static MenuUi* s_ui_p = nullptr;
#define s_ui (*s_ui_p)

void psvh_cheat_menu_bind_roots(PsvhCheatMenuRoots* roots) {
    if (!roots) return;
    memset(roots, 0, sizeof(*roots));
    s_ui_p = reinterpret_cast<MenuUi*>(roots);
}

using tv_style::Rgb;
static constexpr Rgb C_TEXT = tv_style::bright, C_MUTED = tv_style::muted;
static constexpr Rgb C_MASTER = tv_style::gold;
static tv_style::MenuLayout s_layout;
static tv_style::MenuMotion s_motion;
static tv_style::MenuPose s_pose; /* what the widgets show right now */
static bool s_opening, s_half_step;
static int s_shown_ticks, s_config_wait;

/* What each visible line holds, and where its two rectangles are now. */
static struct RowView {
    tv_style::RowKind kind;
    int item;
    float text; /* heading width */
    int tone;
    tv_style::Bar a, b;
} s_row[PSVH_MENU_ROWS];
constexpr int k_name_w = tv_style::width - 2 * tv_style::pad - tv_style::value - 8;

static void put_axis(MonoClass* pc, MonoObject* o, const char* axis, float& now, float next) {
    if (now == next) return;
    now = next;
    Set_Property(pc, o, axis, next);
}

static void put_bar(MonoClass* pc, MonoObject* o, tv_style::Bar& now, const tv_style::Bar& next) {
    put_axis(pc, o, "X", now.x, next.x);
    if (next.x == tv_style::hidden) return;
    put_axis(pc, o, "Y", now.y, next.y);
    put_axis(pc, o, "Width", now.w, next.w);
    put_axis(pc, o, "Height", now.h, next.h);
}

// Move only existing panels, and only the ones whose position changed.
static void apply_pose(MonoClass* pc) {
    using namespace tv_style;
    const MenuPose p = s_motion.pose();
    if (s_pose.info != p.info) {
        s_pose.info = p.info;
        const float hint = p.info + info, end = hint + keys;
        Set_Property(pc, s_ui.cells[IDX_STATUS], "Y", p.info);
        Set_Property(pc, s_ui.cells[IDX_STATUS2], "Y", p.info + 24.0f);
        Set_Property(pc, s_ui.hintbar, "Y", hint);
        Set_Property(pc, s_ui.cells[IDX_HINT1], "Y", hint + 2.0f);
        Set_Property(pc, s_ui.footer, "Y", end);
        Set_Property(pc, s_ui.cells[IDX_CREDIT], "Y", end + 14.0f);
        Set_Property(pc, s_ui.card, "Height", end - top - banner);
    }
    for (int i = 0; i < rows; ++i) {
        RowView& r = s_row[i];
        const bool on = p.name[i] != hidden;
        const float center = r.kind == ROW_HEAD ? (width - k_name_w) / 2.0f - pad : 0;
        put_axis(pc, s_ui.cells[IDX_NAME0 + i], "X", s_pose.name[i], on ? p.name[i] + center : hidden);
        put_axis(pc, s_ui.cells[IDX_STATE0 + i], "X", s_pose.state[i],
                 on ? p.state[i] + state_shift(r.kind) : hidden);
        Bar a, b;
        row_bars(on ? r.kind : ROW_TEXT, i, p.state[i] - (left + width - pad - value), p.level[i], r.text, a, b);
        put_bar(pc, s_ui.bar_a[i], r.a, a);
        put_bar(pc, s_ui.bar_b[i], r.b, b);
    }
    put_axis(pc, s_ui.list, "Y", s_pose.list, p.list);
    put_axis(pc, s_ui.selrow, "Y", s_pose.focus, p.focus);
    put_axis(pc, s_ui.selbar, "Y", s_pose.marker, p.marker);
    /* Last, so the panel never slides in with stale contents. */
    put_axis(pc, s_ui.menu_root, "X", s_pose.x, p.x);
}

/* The payload loop ticks every 32 ms. While something moves it also calls
 * psvh_cheat_menu_animate() halfway, so motion runs near 60 Hz and the pad,
 * repeat and refresh counters keep their old pace. */
static void tick_motion(MonoClass* pc) {
    s_motion.step(s_half_step ? 16 : 32);
    s_half_step = false;
    apply_pose(pc);
}

bool psvh_cheat_menu_animating() {
    return s_ui_p && s_ui.built && s_menu.visible && s_motion.active();
}

void psvh_cheat_menu_animate(MonoClass* panel_class) {
    if (!psvh_cheat_menu_animating()) return;
    psvh_ui([&] {
        s_motion.step(16);
        s_half_step = true;
        apply_pose(panel_class);
    });
}
static char s_text[PSVH_MENU_LINES][400];

/* Tao mot KHUNG dat tuyet doi tai (x, y) — giong create_hud_cell cua HUD. */
static MonoObject* make_cell(MonoDomain* domain, MonoClass* panel_class,
                             MonoObject* root, const char* name, float x,
                             float y, float w, float h) {
    MonoObject* cell = mono_object_new(domain, panel_class);
    if (!cell) return nullptr;
    mono_runtime_object_init(cell);

    Set_Property(panel_class, cell, "Name", mono_string_new(domain, name));
    Set_Property(panel_class, cell, "X", x);
    Set_Property(panel_class, cell, "Y", y);
    Set_Property(panel_class, cell, "Width", w < 200.0f ? 200.0f : w);
    Set_Property(panel_class, cell, "Height", h);
    Set_Property(panel_class, cell, "BackgroundVisibility", false);

    Widget_Append_Child(root, cell);
    return cell;
}

static MonoObject* make_label(MonoDomain* domain, MonoClass* label_class,
                              MonoObject* parent, const char* name, float x,
                              float y, float w, float h, int font_size,
                               Rgb c, int align, bool bold) {
    MonoObject* label = mono_object_new(domain, label_class);
    if (!label) return nullptr;
    mono_runtime_object_init(label);

    Set_Property(label_class, label, "Name", mono_string_new(domain, name));
    Set_Property(label_class, label, "PositionType", 1);
    Set_Property(label_class, label, "MarginLeft", x);
    Set_Property(label_class, label, "MarginTop", y);
    Set_Property(label_class, label, "Width", w < 200.0f ? 200.0f : w);
    Set_Property(label_class, label, "Height", h);
    Set_Property(label_class, label, "Text", mono_string_new(domain, ""));

    MonoObject* font = CreateUIFont(font_size, 0, bold ? 2 : 0);
    if (font) Set_Property_Invoke(label_class, label, "Font", font);

    Set_Property(label_class, label, "HorizontalAlignment", align);
    Set_Property(label_class, label, "VerticalAlignment", 1);
    Set_Property(label_class, label, "FitWidthToText", false);
    Set_Property(label_class, label, "FitHeightToText", true);
    Set_Property(label_class, label, "NumberOfLines", 1);
    Set_Property(label_class, label, "EnableThemedTextShadow", false);

    MonoObject* color = CreateUIColor(c.r, c.g, c.b, 1.0f);
    if (color) Set_Property_Invoke(label_class, label, "TextColor", color);

    Widget_Append_Child(parent, label);
    return label;
}

/* Nho mau dang dat cua tung nhan, de khong tao UIColor moi khi mau khong
 * doi. UIColor la doi tuong Mono; tao thua la nem rac cho bo don rac trong
 * SceShellUI — dung thu da tung lam no sap. */
static int s_name_tone[PSVH_MENU_ROWS];
static int s_state_tone[PSVH_MENU_ROWS];
// Keep UTF-8 text only. Managed labels remain in the rooted menu structure.
static void set_text(MonoClass* lc, int idx, MonoDomain* domain, const char* text) {
    if (!s_ui.labels[idx] || !strcmp(s_text[idx], text)) return;
    auto* value = mono_string_new(domain, text);
    if (!value) return;
    Set_Property(lc, s_ui.labels[idx], "Text", value);
    snprintf(s_text[idx], sizeof(s_text[idx]), "%s", text);
}

/* Doi mau chu cua mot dong. Tao UIColor moi moi lan: da tung thu giu lai va
 * dung lai bon doi tuong mau, ket qua la chu bien mat sau vai phut vi khong
 * co cach ghim chung lai truoc GC cua Mono. */
static void set_color(MonoClass* label_class, MonoObject* label, float r,
                      float g, float b) {
    if (!label) return;
    MonoObject* color = CreateUIColor(r, g, b, 1.0f);
    if (color) Set_Property_Invoke(label_class, label, "TextColor", color);
}

/* Mot tam mau dac. Day la vien gach duy nhat ma PUI cho — ca giao dien duoc
 * dung tu no: nen, dai dau trang, vach mau, khoi sang dong dang chon. */
static void set_fill(MonoClass* pc, MonoObject* o, Rgb c, float alpha) {
    MonoObject* color = o ? CreateUIColor(c.r, c.g, c.b, alpha) : nullptr;
    if (color) Set_Property_Invoke(pc, o, "BackgroundColor", color);
}

static MonoObject* make_rect(MonoDomain* domain, MonoClass* panel_class,
                             MonoObject* root, const char* name, float x,
                             float y, float w, float h, Rgb c, float alpha) {
    MonoObject* p = mono_object_new(domain, panel_class);
    if (!p) return nullptr;
    mono_runtime_object_init(p);

    Set_Property(panel_class, p, "Name", mono_string_new(domain, name));
    Set_Property(panel_class, p, "X", x);
    Set_Property(panel_class, p, "Y", y);
    Set_Property(panel_class, p, "Width", w);
    Set_Property(panel_class, p, "Height", h);
    Set_Property(panel_class, p, "BackgroundVisibility", true);

    MonoObject* col = CreateUIColor(c.r, c.g, c.b, alpha);
    if (col) Set_Property_Invoke(panel_class, p, "BackgroundColor", col);

    Widget_Append_Child(root, p);
    return p;
}

/* An empty full-screen panel: one X or Y write moves everything inside it. */
static MonoObject* make_group(MonoDomain* domain, MonoClass* panel_class,
                              MonoObject* root, const char* name) {
    MonoObject* g = mono_object_new(domain, panel_class);
    if (!g) return nullptr;
    mono_runtime_object_init(g);
    Set_Property(panel_class, g, "Name", mono_string_new(domain, name));
    Set_Property(panel_class, g, "X", 0.0f);
    Set_Property(panel_class, g, "Y", 0.0f);
    Set_Property(panel_class, g, "Width", 1920.0f);
    Set_Property(panel_class, g, "Height", 1080.0f);
    Set_Property(panel_class, g, "BackgroundVisibility", false);
    Widget_Append_Child(root, g);
    return g;
}

static void build_ui(MonoDomain* domain, MonoClass* panel_class,
                     MonoClass* label_class, MonoObject* root) {
    memset(&s_ui, 0, sizeof(s_ui));

    /* Build detached container (parent = nullptr) first so SceShellUI's 60Hz render
     * thread NEVER touches a partially constructed Children list, then attach ONCE! */
    MonoObject* mroot = mono_object_new(domain, panel_class);
    if (!mroot) return;
    s_ui.menu_root = mroot;
    mono_runtime_object_init(mroot);
    Set_Property(panel_class, mroot, "Name", mono_string_new(domain, "psvhMenuRoot"));
    Set_Property(panel_class, mroot, "X", -4000.0f);
    Set_Property(panel_class, mroot, "Y", 0.0f);
    Set_Property(panel_class, mroot, "Width", 1920.0f);
    Set_Property(panel_class, mroot, "Height", 1080.0f);
    Set_Property(panel_class, mroot, "BackgroundVisibility", false);

    using namespace tv_style;
    /* A single side panel leaves the playfield visible, with no full-screen
     * dimmer. Banner and footer are two pictures with rounded outer corners;
     * without them the same panel is drawn from plain rectangles. */
    s_ui.card = make_rect(domain, panel_class, mroot, "psvhPanel", left, top + banner, width,
                          height(rows) - banner - footer, panel, 0.97f);
    const bool art = psvh_image_begin();
    if (!art || !psvh_image_make(domain, mroot, "psvhBanner", PSVH_MENU_BANNER_URI, left, top, width, banner)) {
        make_rect(domain, panel_class, mroot, "psvhBanner", left, top, width, banner, ink, 1.0f);
        constexpr int px = 3, lx = left + (width - 44 * px) / 2, ly = top + (banner - 24 * px) / 2 + 8;
        for (auto r : logo_rects)
            make_rect(domain, panel_class, mroot, "psvhBrand", lx + px * r.x, ly + px * r.y,
                      px * r.w, px * r.h, logo_colors[r.color], 1.0f);
    }
    s_ui.footer = art ? psvh_image_make(domain, mroot, "psvhFooter", PSVH_MENU_FOOTER_URI,
                                        left, info_top(rows) + info + keys, width, footer) : nullptr;
    const bool credit = !s_ui.footer; /* the picture already carries the name */
    if (credit)
        s_ui.footer = make_rect(domain, panel_class, mroot, "psvhFooter", left, info_top(rows) + info + keys,
                                width, footer, ink, 1.0f);
    make_rect(domain, panel_class, mroot, "psvhTrack",
              left, top + header, width, rail, groove, 1.0f);
    s_ui.selrow = make_rect(domain, panel_class, mroot, "psvhFocus",
                            left + 8, hidden, width - 16, row - 2, focus, 1.0f);
    s_ui.selbar = make_rect(domain, panel_class, mroot, "psvhMarker",
                            left + 8, hidden, 4, row - 2, accent, 1.0f);
    s_ui.hintbar = make_rect(domain, panel_class, mroot, "psvhControls",
                             left + pad, info_top(rows) + info, width - 2 * pad, 1, groove, 1.0f);
    s_ui.list = make_group(domain, panel_class, mroot, "psvhList");
    if (!s_ui.list) return;
    for (int i = 0; i < rows; ++i) {
        s_ui.bar_a[i] = make_rect(domain, panel_class, s_ui.list, "psvhTrack", hidden, 0, 1, 1, groove, 1.0f);
        s_ui.bar_b[i] = make_rect(domain, panel_class, s_ui.list, "psvhKnob", hidden, 0, 1, 1, bright, 1.0f);
    }

    constexpr int x = left + pad, w = width - 2 * pad;
    struct Spec { int x, y, w, h, size; Rgb c; int align; bool bold; const char* name; };
    Spec spec[PSVH_MENU_LINES];
    spec[IDX_SUB] = {left + 16, top + 8, 230, 22, 15, bright, 0, false, "psvhGame"};
    spec[IDX_TELEM] = {left + width - 246, top + 8, 230, 22, 15, bright, 2, false, "psvhSystem"};
    spec[IDX_PREV] = {x, top + banner + 4, 200, 32, 17, muted, 0, false, "psvhPrev"};
    spec[IDX_TITLE] = {left + 140, top + banner + 3, width - 280, 34, 22, bright, 1, true, "psvhHeading"};
    spec[IDX_TABBAR] = {x + w - 200, top + banner + 4, 200, 32, 17, muted, 2, false, "psvhPageNumber"};
    spec[IDX_STATUS] = {x, info_top(rows), w, 24, 17, muted, 0, false, "psvhInfo"};
    spec[IDX_STATUS2] = {x, info_top(rows) + 24, w, 24, 17, muted, 0, false, "psvhInfo2"};
    spec[IDX_HINT1] = {x, info_top(rows) + info + 2, w, 28, 16, bright, 0, false, "psvhHint"};
    spec[IDX_CREDIT] = {x, info_top(rows) + info + keys + 14, w, 32, 19, bright, 1, false, "psvhCredit"};
    for (int i = 0; i < rows; ++i) {
        const int y = row_top(i) + 2;
        spec[IDX_NAME0 + i] = {x, y, k_name_w, 32, 20, bright, 0, false, "psvhName"};
        spec[IDX_STATE0 + i] = {x + w - value, y, value, 32, 18, muted, 2, false, "psvhValue"};
    }
    for (int i = 0; i < PSVH_MENU_LINES; ++i) {
        const auto& line = spec[i];
        s_ui.cells[i] = make_cell(domain, panel_class, i >= IDX_NAME0 ? s_ui.list : mroot, line.name, line.x, line.y, line.w, line.h);
        if (!s_ui.cells[i]) continue;
        s_ui.labels[i] = make_label(domain, label_class, s_ui.cells[i], line.name,
                                    0, 0, line.w, line.h, line.size, line.c, line.align, line.bold);
    }
    memset(s_text, 0, sizeof(s_text));
    s_layout = {rows, -1, 0, 5};
    s_motion = {};
    /* Impossible positions: the first apply_pose() then writes every one. */
    memset(&s_pose, 0xff, sizeof(s_pose));
    memset(s_row, 0xff, sizeof(s_row));
    for (auto& r : s_row) {
        r.kind = ROW_TEXT;
        r.item = r.tone = -1;
        r.text = 0;
    }
    if (credit) set_text(label_class, IDX_CREDIT, domain, "Made by thanhsondev");

    /* Single atomic attach to live Game RootWidget! */
    Widget_Append_Child(root, mroot);

    for (int i = 0; i < PSVH_MENU_ROWS; i++) {
        s_name_tone[i] = 0;
        s_state_tone[i] = 0;
    }

    s_ui.built = true;
    LOG_INFO("psvh_cheat_menu: built TV menu (%d lines)", PSVH_MENU_LINES);
}

static void hide_menu_fast(MonoClass* panel_class) {
    if (s_ui_p && s_ui.built && s_ui.menu_root) {
        /* Also invisible: the shell then skips the whole tree while playing. */
        psvh_ui([&] {
            Set_Property(panel_class, s_ui.menu_root, "X", tv_style::hidden);
            Set_Property(panel_class, s_ui.menu_root, "Visible", false);
        });
        s_pose.x = tv_style::hidden;
    }
    s_motion.closing = false;
    s_menu.visible = false;
}

void psvh_cheat_menu_destroy(MonoObject* root_widget, MonoClass* widget_class) {
    (void)root_widget;
    if (!s_ui_p || !s_ui.built) return;
    if (!g_psvh_ui.running()) {
        psvh_ui([&] { psvh_cheat_menu_destroy(root_widget, widget_class); });
        return;
    }

    MonoMethod* remove_from_parent =
        widget_class ? mono_class_get_method_from_name(widget_class, "RemoveFromParent", 0)
                     : nullptr;
    if (remove_from_parent && s_ui.menu_root) {
        MonoObject* exc = nullptr;
        mono_runtime_invoke(remove_from_parent, s_ui.menu_root, nullptr, &exc);
    }

    psvh_image_settled();
    memset(&s_ui, 0, sizeof(s_ui));
    s_motion.closing = false;
    s_menu.visible = false;
}

/* --------------------------------------------------------- doc danh sach --- */

/* Doc dang pipe tu dich vu. Mot dong mot ban ghi; xem build_list_text(). */
static void parse_list(const char* text) {
    s_menu.count = 0;

    const char* p = text;
    while (*p) {
        const char* eol = strchr(p, '\n');
        unsigned len = eol ? (unsigned)(eol - p) : (unsigned)strlen(p);

        if (len > 2 && p[1] == '|') {
            char line[320];
            unsigned n = len < sizeof(line) - 1 ? len : sizeof(line) - 1;
            memcpy(line, p, n);
            line[n] = '\0';

            /* Tach theo '|' tai cho. */
            char* f[6] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
            int nf = 0;
            char* cur = line;
            f[nf++] = cur;
            for (char* q = line; *q && nf < 6; q++) {
                if (*q != '|') continue;
                *q = '\0';
                f[nf++] = q + 1;
            }

            if (line[0] == 'G' && nf >= 6) {
                snprintf(s_menu.game, sizeof(s_menu.game), "%s", f[1]);
                snprintf(s_menu.title_id, sizeof(s_menu.title_id), "%s", f[2]);
                snprintf(s_menu.version, sizeof(s_menu.version), "%s", f[3]);
                s_menu.mismatch = (f[4][0] == '1');
                snprintf(s_menu.note, sizeof(s_menu.note), "%s", f[5]);
            } else if (line[0] == 'C' && nf >= 5 &&
                       s_menu.count < PSVH_MENU_MAX_ITEMS) {
                MenuItem* it = &s_menu.items[s_menu.count++];
                snprintf(it->name, sizeof(it->name), "%s", f[4]);
                it->on = (f[2][0] == '1');
                it->master = (f[3][0] == '1');
            }
        }

        if (!eol) break;
        p = eol + 1;
    }

    if (s_menu.cursor >= s_menu.count) s_menu.cursor = s_menu.count - 1;
    if (s_menu.cursor < 0) s_menu.cursor = 0;
    if (!is_gta6(s_menu.title_id) && s_menu.tab == TAB_FG) s_menu.tab = TAB_CHEAT;
}

static void refresh_list() {
    /* 128 cheat x ~110 byte, cong dong G. */
    static char buf[20 * 1024];
    buf[0] = '\0';

    if (psvh_cheat_call("LIST\n", buf, sizeof(buf)) <= 0) {
        s_menu.count = 0;
        snprintf(s_menu.note, sizeof(s_menu.note),
                 PSVH_T("Không gọi được dịch vụ cheat (cổng %d). Nạp lại file ELF.",
                        "Cannot reach the cheat service (port %d). Run the ELF again."),
                 PSVH_CHEAT_MENU_PORT);
        s_menu.game[0] = '\0';
        return;
    }
    parse_list(buf);
}

/* ------------------------------------------------------------- ve lai ------ */

/* Scroll a long selected label, shorten the others to fit the two columns. */
#define MQ_NAME_MAX   32
#define MQ_STATUS_MAX 62 /* moi dong, co hai dong */
#define MQ_GAP        "        "

static struct {
    char name[400];
    int  name_row;
    char status[400];
    int  off;
    int  wait;
} s_mq = {{0}, -1, {0}, 0, 0};

static int u8_len(const char* s) {
    int n = 0;
    for (; *s; s++)
        if (((unsigned char)*s & 0xC0) != 0x80) n++;
    return n;
}

static const char* u8_skip(const char* s, int n) {
    while (*s && n > 0) {
        s++;
        while (*s && ((unsigned char)*s & 0xC0) == 0x80) s++;
        n--;
    }
    return s;
}

static void u8_take(const char* s, int n, char* out, size_t cap) {
    size_t len = (size_t)(u8_skip(s, n) - s);
    if (len >= cap) len = cap - 1;
    memcpy(out, s, len);
    out[len] = '\0';
}

/* Cua so `max` ky tu cua `text` da cuon toi `off` (vong lai sau MQ_GAP). */
static void mq_window(const char* text, int max, int off, char* out, size_t cap) {
    int n = u8_len(text);
    if (n <= max) {
        snprintf(out, cap, "%s", text);
        return;
    }
    static char loop[900];
    snprintf(loop, sizeof(loop), "%s" MQ_GAP "%s", text, text);
    off %= n + (int)(sizeof(MQ_GAP) - 1);
    u8_take(u8_skip(loop, off), max, out, cap);
}

static void mq_cut(const char* text, int max, char* out, size_t cap) {
    if (u8_len(text) <= max) {
        snprintf(out, cap, "%s", text);
        return;
    }
    char tmp[400];
    u8_take(text, max - 3, tmp, sizeof(tmp));
    snprintf(out, cap, "%s...", tmp);
}

static void put_name(MonoClass* lc, MonoDomain* d, int r, const char* text,
                     bool sel) {
    char out[400];
    if (sel && u8_len(text) > MQ_NAME_MAX) {
        if (s_mq.name_row != r || strcmp(s_mq.name, text)) {
            snprintf(s_mq.name, sizeof(s_mq.name), "%s", text);
            s_mq.name_row = r;
            s_mq.off = 0;
            s_mq.wait = 30;
        }
        mq_window(text, MQ_NAME_MAX, s_mq.off, out, sizeof(out));
    } else {
        if (sel) {
            s_mq.name[0] = '\0';
            s_mq.name_row = -1;
        }
        mq_cut(text, MQ_NAME_MAX, out, sizeof(out));
    }
    set_text(lc, IDX_NAME0 + r, d, out);
}

/* Two lines of help. Text that still does not fit scrolls on the first one. */
static void put_status(MonoClass* lc, MonoDomain* d, const char* text) {
    char out[400];
    const char* second = "";
    if (const char* nl = strchr(text, '\n')) {
        s_mq.status[0] = '\0';
        snprintf(out, sizeof(out), "%.*s", (int)(nl - text), text);
        second = nl + 1;
    } else if (u8_len(text) <= MQ_STATUS_MAX) {
        s_mq.status[0] = '\0';
        snprintf(out, sizeof(out), "%s", text);
    } else {
        const char* cut = u8_skip(text, MQ_STATUS_MAX);
        while (cut > text && *cut != ' ') cut--;
        if (cut > text && u8_len(cut + 1) <= MQ_STATUS_MAX) {
            s_mq.status[0] = '\0';
            size_t n = (size_t)(cut - text);
            if (n >= sizeof(out)) n = sizeof(out) - 1;
            memcpy(out, text, n);
            out[n] = '\0';
            second = cut + 1;
        } else {
            if (strcmp(s_mq.status, text)) {
                snprintf(s_mq.status, sizeof(s_mq.status), "%s", text);
                s_mq.off = 0;
                s_mq.wait = 30;
            }
            mq_window(text, MQ_STATUS_MAX, s_mq.off, out, sizeof(out));
        }
    }
    set_text(lc, IDX_STATUS, d, out);
    set_text(lc, IDX_STATUS2, d, second);
}

/* Moi nhip khi menu dang mo: buoc cuon ke tiep, chi doi nhan dang cuon. */
static void mq_tick(MonoClass* lc, MonoDomain* d) {
    if (!s_mq.name[0] && !s_mq.status[0]) return;
    if (--s_mq.wait > 0) return;
    s_mq.wait = 4;
    s_mq.off++;
    char out[400];
    if (s_mq.name[0] && s_mq.name_row >= 0) {
        mq_window(s_mq.name, MQ_NAME_MAX, s_mq.off, out, sizeof(out));
        set_text(lc, IDX_NAME0 + s_mq.name_row, d, out);
    }
    if (s_mq.status[0]) {
        mq_window(s_mq.status, MQ_STATUS_MAX, s_mq.off, out, sizeof(out));
        set_text(lc, IDX_STATUS, d, out);
    }
}

/* Tieu de, dong phu va gia tri tung dong — theo tab dang mo. */
static int tab_count() {
    if (s_menu.tab == TAB_HUB) return HUB_ROWS;
    if (s_menu.tab == TAB_HUD) return H_ROWS;
    if (s_menu.tab == TAB_TR) return TR_ROWS;
    if (s_menu.tab == TAB_TM) return TM_ROWS;
    return s_menu.tab == TAB_FG ? FG_ROWS : s_menu.count;
}

static tv_style::Sections tab_sections() {
    using tv_style::Section;
    static constexpr Section hub[] = {{HUB_MODE, "Lời thoại trong game", "Game dialogue"},
                                      {HUB_STATS, "Tiện ích", "Extras"}};
    static constexpr Section tr[] = {{TR_ROW_AI, "Bản dịch", "Translation"},
                                     {TR_ROW_COVER, "Phụ đề trên TV", "Subtitles on the TV"}};
    static constexpr Section hud[] = {{H_ENABLE, "Bảng thông số", "Performance bar"}, {H_FAN, "Làm mát", "Cooling"}};
    static constexpr Section fg[] = {{FG_RUN, "Tạo khung hình", "Frame generation"}, {FG_FPS, "Bản vá game", "Game patches"}};
    switch (s_menu.tab) {
    case TAB_HUB: return {hub, 2};
    case TAB_TR:  return {tr, 2};
    case TAB_HUD: return {hud, 2};
    case TAB_FG:  return {fg, 2};
    default:      return {nullptr, 0};
    }
}

/* On/off settings are drawn as switches, percentages and sizes as sliders. */
static tv_style::RowKind row_control(int item, const char* state, float* level) {
    using namespace tv_style;
    *level = 0;
    const bool hub = s_menu.tab == TAB_HUB;
    if (s_menu.tab == TAB_TR && item == TR_ROW_SIZE) *level = sub_size_index() / 5.0f;
    else if (s_menu.tab == TAB_TM && item == TM_ROW_SPEED) *level = (s_tm.speed - 50) / 200.0f;
    else if (s_menu.tab == TAB_TM && item == TM_ROW_VOLUME) *level = s_tm.volume / (float)tm_menu::max_volume;
    else if (s_menu.tab == TAB_HUD && item == H_SIZE) *level = (s_draft.font_size - 10) / 38.0f;
    else if (s_menu.tab == TAB_HUD && item == H_TARGET)
        *level = (float)(s_draft.fan_target - PSVH_FAN_TARGET_MIN) / (PSVH_FAN_TARGET_MAX - PSVH_FAN_TARGET_MIN);
    else {
        if (hub ? item != HUB_STATS : s_menu.tab == TAB_FG && k_fg[item].nvals != 2) return ROW_TEXT;
        const bool on = !strcmp(state, "Bật") || !strcmp(state, "On");
        if (!on && strcmp(state, "Tắt") && strcmp(state, "Off")) return ROW_TEXT;
        *level = on ? 1 : 0;
        return ROW_SWITCH;
    }
    *level = *level < 0 ? 0 : *level > 1 ? 1 : *level;
    return ROW_SLIDER;
}

static void cycle_top_tab(int dir) {
    const bool gta = is_gta6(s_menu.title_id);
    int order[6] = {TAB_HUB, TAB_TR, TAB_TM, TAB_HUD, TAB_CHEAT, TAB_FG};
    int n = gta ? 6 : 5;
    int idx = 0;
    for (int i = 0; i < n; i++) {
        if (order[i] == s_menu.tab) { idx = i; break; }
    }
    int next = order[(idx + dir + n) % n];
    s_menu.tab = next;
    s_menu.status_ticks = 0;
    s_clear_armed = 0;
    if (next == TAB_HUD) s_draft = g_config;
    else if (next == TAB_FG) fg_refresh();
    else if (next == TAB_TR || next == TAB_TM || next == TAB_HUB) tm_tv_refresh();
    else if (next == TAB_CHEAT) refresh_list();
}

/* 1 switch on, 2 switch off, 3 heading, 4 slider. */
static void paint_row(MonoClass* pc, int r, int tone) {
    if (s_row[r].tone == tone) return;
    s_row[r].tone = tone;
    using namespace tv_style;
    set_fill(pc, s_ui.bar_a[r], tone == 1 ? accent : groove, 1.0f);
    set_fill(pc, s_ui.bar_b[r], tone == 1 ? ink : tone == 3 ? groove : tone == 4 ? accent : muted, 1.0f);
}

static void redraw(MonoDomain* domain, MonoClass* panel_class,
                   MonoClass* label_class) {
    extern volatile int g_psvh_cpu_temp;
    extern volatile int g_psvh_soc_temp;
    extern volatile int g_psvh_fan_pct;
    extern char g_psvh_live_ip[24];

    char buf[320];
    const bool hub = s_menu.tab == TAB_HUB;
    const bool hud_tab = s_menu.tab == TAB_HUD;
    const bool tr  = s_menu.tab == TAB_TR;
    const bool tm  = s_menu.tab == TAB_TM;
    const bool fg  = s_menu.tab == TAB_FG;
    const bool gta = is_gta6(s_menu.title_id);
    int zero_scroll = 0;
    int* cursor = hud_tab ? &s_menu.hud_cursor : hub ? &s_menu.hub_cursor : tr ? &s_menu.tr_cursor : tm ? &s_menu.tm_cursor
                : fg  ? &s_menu.fg_cursor  : &s_menu.cursor;
    int* scroll = (hub || hud_tab) ? &zero_scroll       : tr ? &s_menu.tr_scroll : tm ? &s_menu.tm_scroll
                : fg  ? &s_menu.fg_scroll  : &s_menu.scroll;
    const int count = tab_count();

    const char* head = hub ? PSVH_T("Trang chính", "Home")
                     : tr  ? PSVH_T("Bản dịch", "Translation")
                     : tm  ? PSVH_T("Giọng đọc", "Voice")
                     : hud_tab ? PSVH_T("Bảng FPS và quạt", "FPS bar and fan")
                     : fg  ? PSVH_T("Tạo khung hình", "Frame generation")
                           : PSVH_T("Cheat trong game", "Game cheats");
    set_text(label_class, IDX_TITLE, domain, head);
    char game[112];
    mq_cut(s_menu.game[0] ? s_menu.game : s_menu.title_id, 25, game, sizeof(game));
    snprintf(buf, sizeof(buf), "%s", game[0] ? game : "PSVietHoa");
    set_text(label_class, IDX_SUB, domain, buf);
    if (g_psvh_cpu_temp > 0 && g_psvh_soc_temp > 0 && g_psvh_fan_pct >= 0)
        snprintf(buf, sizeof(buf), "CPU %d°  SoC %d°  %s %d%%",
                 (int)g_psvh_cpu_temp, (int)g_psvh_soc_temp, PSVH_T("Quạt", "Fan"), (int)g_psvh_fan_pct);
    else
        snprintf(buf, sizeof(buf), "%s", g_psvh_live_ip[0] && strcmp(g_psvh_live_ip, "127.0.0.1") ?
                 g_psvh_live_ip : "");
    set_text(label_class, IDX_TELEM, domain, buf);
    int page = hub ? 0 : tr ? 1 : tm ? 2 : hud_tab ? 3 : fg ? 5 : 4;
    int pages = gta || fg ? 6 : 5;
    set_text(label_class, IDX_PREV, domain, "‹  L2");
    snprintf(buf, sizeof(buf), "%d / %d      R2  ›", page + 1, pages);
    set_text(label_class, IDX_TABBAR, domain, buf);
    const int old_page = s_layout.tab;
    const bool changed_tab = s_layout.page(page, pages);
    if (changed_tab && !s_opening && page != old_page) {
        const bool wrapped = page - old_page == pages - 1 || old_page - page == pages - 1;
        s_motion.change_page((page > old_page) != wrapped ? 1 : -1);
    }

    /* A refreshed list may have shrunk since the cursor was last moved. */
    if (count <= 0 || *cursor < 0) *cursor = 0;
    else if (*cursor >= count) *cursor = count - 1;
    const auto sections = tab_sections();
    const int lines = sections.lines(count);
    *scroll = count ? sections.scroll_to(*cursor, *scroll, count) : 0;
    static int last_scroll = 0;
    if (*scroll != last_scroll && !changed_tab && !s_opening)
        s_motion.scroll(*scroll > last_scroll ? 1 : -1);
    last_scroll = *scroll;

    for (int r = 0; r < PSVH_MENU_ROWS; r++) {
        const int line = *scroll + r;
        const int i = line < lines ? sections.item_at(line) : count;
        RowView& view = s_row[r];

        if (i < 0 || i >= count) {
            const auto* head = i < 0 ? &sections.list[-i - 1] : nullptr;
            const char* text = head ? PSVH_T(head->vi, head->en) : "";
            if (head && view.kind != tv_style::ROW_HEAD)
                Set_Property(label_class, s_ui.labels[IDX_NAME0 + r], "HorizontalAlignment", 1);
            else if (!head && view.kind == tv_style::ROW_HEAD)
                Set_Property(label_class, s_ui.labels[IDX_NAME0 + r], "HorizontalAlignment", 0);
            view.kind = head ? tv_style::ROW_HEAD : tv_style::ROW_TEXT;
            view.item = -1;
            view.text = u8_len(text) * 10.5f;
            if (head) {
                paint_row(panel_class, r, 3);
                if (s_name_tone[r] != 2) {
                    s_name_tone[r] = 2;
                    set_color(label_class, s_ui.labels[IDX_NAME0 + r], C_MUTED.r, C_MUTED.g, C_MUTED.b);
                }
            }
            set_text(label_class, IDX_NAME0 + r, domain, text);
            set_text(label_class, IDX_STATE0 + r, domain, "");
            continue;
        }

        bool sel = (i == *cursor);
        int tone = 0, stone = 0;
        const char* state = "";

        if (hub) {
            if (i == HUB_MODE) {
                put_name(label_class, domain, r, PSVH_T("Chế độ", "Mode"), sel);
                const auto& name = tm_menu::mode_names[s_tm.mode];
                snprintf(buf, sizeof(buf), "‹ %s ›", PSVH_T(name.vi, name.en));
                state = buf;
                stone = s_tm.mode != tm_menu::MODE_OFF ? 1 : 2;
            } else if (i == HUB_TR) {
                put_name(label_class, domain, r, PSVH_T("Bản dịch và phụ đề", "Translation and subtitles"), sel);
                state = PSVH_T("Tùy chỉnh ›", "Customize ›");
            } else if (i == HUB_TM) {
                put_name(label_class, domain, r, PSVH_T("Giọng đọc", "Voice"), sel);
                snprintf(buf, sizeof(buf), PSVH_T("Âm lượng %d%% ›", "Volume %d%% ›"), s_tm.volume);
                state = buf;
            } else if (i == HUB_AREA) {
                put_name(label_class, domain, r, PSVH_T("Khung đọc chữ", "Reading frame"), sel);
                state = PSVH_T("Chỉnh khung ›", "Adjust ›");
            } else if (i == HUB_CHEAT) {
                put_name(label_class, domain, r,
                         PSVH_T("Cheat", "Cheats"), sel);
                snprintf(buf, sizeof(buf), PSVH_T("%d mã ›", "%d available ›"), s_menu.count);
                state = buf;
                stone = s_menu.count > 0 ? 1 : 0;
            } else if (i == HUB_STATS) {
                put_name(label_class, domain, r,
                         PSVH_T("Bảng FPS / GPU", "FPS / GPU bar"), sel);
                state = g_config.enabled ? PSVH_T("Bật", "On") : PSVH_T("Tắt", "Off");
                stone = g_config.enabled ? 1 : 0;
            } else if (i == HUB_HUD) {
                put_name(label_class, domain, r, PSVH_T("Kiểu bảng, quạt", "Bar style, fan"), sel);
                state = PSVH_T("Tùy chỉnh ›", "Customize ›");
            } else {
                put_name(label_class, domain, r,
                         PSVH_T("Cài đặt bằng điện thoại", "Set up from a phone"), sel);
                state = PSVH_T("Hiện mã QR ›", "Show QR ›");
            }
        } else if (hud_tab) {
            const char* labels[H_ROWS] = {
                PSVH_T("Hiện bảng FPS / GPU", "Show FPS / GPU bar"), PSVH_T("Bố cục", "Layout"),
                PSVH_T("Kiểu chữ FPS", "FPS font"), PSVH_T("Cỡ chữ", "Font size"),
                PSVH_T("Vị trí", "Position"), PSVH_T("Nền HUD", "HUD background"),
                PSVH_T("Điều khiển quạt", "Fan control"), PSVH_T("Ngưỡng CPU", "CPU threshold"),
                PSVH_T("Lưu thay đổi", "Save changes")
            };
            put_name(label_class, domain, r, labels[i], sel);
            state = hud_option(i, buf, sizeof(buf));
            stone = i == H_SAVE || (i == H_FAN && s_draft.fan_auto) ? 1 : 2;
        } else if (tr) {
            if (i == TR_ROW_AI) {
                put_name(label_class, domain, r, PSVH_T("AI dịch câu chưa có sẵn", "AI for other lines"), sel);
                state = s_tm.ai ? PSVH_T("Bật", "On") : PSVH_T("Tắt", "Off");
                stone = s_tm.ai ? 1 : 0;
            } else if (i == TR_ROW_MENU) {
                put_name(label_class, domain, r, PSVH_T("Dịch cả menu của game", "Translate game menus"), sel);
                state = s_tm.menu_tr ? PSVH_T("Bật", "On") : PSVH_T("Tắt", "Off");
                stone = s_tm.menu_tr ? 1 : 0;
            } else if (i == TR_ROW_STYLE) {
                put_name(label_class, domain, r, PSVH_T("Cách xưng hô", "Forms of address"), sel);
                snprintf(buf, sizeof(buf), "‹ %s ›", PSVH_T(k_tr_styles[s_tm.style], k_tr_styles_en[s_tm.style]));
                state = buf;
                stone = 1;
            } else if (i == TR_ROW_SAVED) {
                put_name(label_class, domain, r, PSVH_T("Câu AI đã lưu", "Lines saved by the AI"), sel);
                char n[16];
                tm_menu::count_text(s_tm.saved, g_psvh_lang == PSVH_LANG_VI, n);
                snprintf(buf, sizeof(buf), s_tm.saved ? PSVH_T("%s câu, xóa ›", "%s, delete ›") : PSVH_T("Chưa có", "None"), n);
                state = buf;
                stone = s_tm.saved ? 1 : 0;
            } else if (i == TR_ROW_COVER) {
                put_name(label_class, domain, r, PSVH_T("Vị trí", "Position"), sel);
                const tm_menu::Text& where = tm_menu::place_names[tm_menu::place(s_tm)];
                snprintf(buf, sizeof(buf), "‹ %s ›", PSVH_T(where.vi, where.en));
                state = buf;
                stone = 1;
            } else if (i == TR_ROW_BACK) {
                put_name(label_class, domain, r, PSVH_T("Nền phụ đề", "Background"), sel);
                state = s_tm.sub_match ? PSVH_T("Theo game", "Like the game")
                      : s_tm.sub_bg >= 90 ? PSVH_T("‹ Đen kịt ›", "‹ Solid black ›")
                      : s_tm.sub_bg >= 20 ? PSVH_T("‹ Đen mờ ›", "‹ See-through ›")
                                          : PSVH_T("‹ Không nền ›", "‹ None ›");
                stone = 1;
            } else if (i == TR_ROW_SIZE) {
                put_name(label_class, domain, r, PSVH_T("Cỡ chữ", "Text size"), sel);
                if (s_tm.sub_match) snprintf(buf, sizeof(buf), "%s", PSVH_T("Theo game", "Like the game"));
                else snprintf(buf, sizeof(buf), "‹ %d ›", s_tm.sub_size);
                state = buf;
                stone = 1;
            } else if (i == TR_ROW_SRC) {
                put_name(label_class, domain, r, PSVH_T("Hiện kèm câu gốc", "Show the original too"), sel);
                state = s_tm.sub_src ? PSVH_T("Bật", "On") : PSVH_T("Tắt", "Off");
                stone = s_tm.sub_src ? 1 : 0;
            } else {
                put_name(label_class, domain, r, PSVH_T("Hiện viền khung đọc chữ", "Show the reading frame"), sel);
                state = s_tm.frame ? PSVH_T("Bật", "On") : PSVH_T("Tắt", "Off");
                stone = s_tm.frame ? 1 : 0;
            }
        } else if (tm) {
            if (i == TM_ROW_VOICE) {
                put_name(label_class, domain, r, PSVH_T("Người đọc", "Voice"), sel);
                char who[64];
                mq_cut(s_tm.voice[0] ? s_tm.voice : "--", 15, who, sizeof(who));
                snprintf(buf, sizeof(buf), "‹ %s ›", who);
                state = buf;
                stone = 1;
            } else if (i == TM_ROW_VOLUME) {
                put_name(label_class, domain, r, PSVH_T("Âm lượng", "Volume"), sel);
                snprintf(buf, sizeof(buf), "‹ %d%% ›", s_tm.volume);
                state = buf;
                stone = 1;
            } else if (i == TM_ROW_SPEED) {
                put_name(label_class, domain, r, PSVH_T("Tốc độ đọc", "Speech rate"), sel);
                snprintf(buf, sizeof(buf), "‹ %d%% ›", s_tm.speed);
                state = buf;
                stone = 1;
            } else if (i == TM_ROW_NAMES) {
                put_name(label_class, domain, r, PSVH_T("Đọc cả tên nhân vật", "Read speaker names"), sel);
                state = s_tm.names ? PSVH_T("Bật", "On") : PSVH_T("Tắt", "Off");
                stone = s_tm.names ? 1 : 0;
            } else {
                put_name(label_class, domain, r, PSVH_T("Nghe thử", "Listen"), sel);
                state = PSVH_T("Phát ›", "Play ›");
                stone = 1;
            }
        } else if (fg) {
            const FgRow* row = &k_fg[i];
            /* Tieng Viet kem ten goc tieng Anh trong ngoac — khop voi menu
             * cua chinh mvfg va tai lieu cua no. */
            if (g_psvh_lang == PSVH_LANG_VI)
                snprintf(buf, sizeof(buf), "%s (%s)", row->vi, row->en);
            else
                snprintf(buf, sizeof(buf), "%s", row->en);
            put_name(label_class, domain, r, buf, sel);
            if (i == FG_RUN) {
                if (!s_fg.loaded) {
                    state = "--";
                } else if (s_fg.running) {
                    state = PSVH_T("Đang chạy", "Running");
                    stone = 1;
                } else if (!s_fg.elf) {
                    state = PSVH_T("Thiếu file", "No file");
                    stone = 2;
                } else {
                    state = PSVH_T("Đang dừng", "Stopped");
                }
            } else {
                int v = fg_value(i);
                state = PSVH_T(row->vvi[v], row->ven[v]);
                stone = v != 0 ? 1 : 0;
            }
        } else {
            const MenuItem* it = &s_menu.items[i];
            if (it->master) {
                snprintf(buf, sizeof(buf),
                         PSVH_T("%s   ·  cần bật trước", "%s   ·  turn on first"), it->name);
                put_name(label_class, domain, r, buf, sel);
            } else {
                put_name(label_class, domain, r, it->name, sel);
            }
            /* Dong dang chon luon chu trang: mau ho phach cua mastercode nam
             * tren khoi xanh thi duc, ma dau hieu mastercode da co chu "cần
             * bật trước" gánh roi. Dang chon thi uu tien de doc. */
            tone = (it->master && !sel) ? 1 : 0;
            state = it->on ? PSVH_T("Bật", "On") : PSVH_T("Tắt", "Off");
            stone = it->on ? 1 : 0;
        }

        float level = 0;
        const auto kind = row_control(i, state, &level);
        if (view.kind == tv_style::ROW_HEAD)
            Set_Property(label_class, s_ui.labels[IDX_NAME0 + r], "HorizontalAlignment", 0);
        /* Glide only when this line still shows the same setting. */
        s_motion.set_level(r, level, view.kind == kind && view.item == i && !changed_tab && !s_opening);
        view.kind = kind;
        view.item = i;
        if (kind != tv_style::ROW_TEXT)
            paint_row(panel_class, r, kind == tv_style::ROW_SLIDER ? 4 : level > 0 ? 1 : 2);
        char plain[96];
        if (kind == tv_style::ROW_SLIDER && !strncmp(state, "‹ ", 4)) {
            /* The slider already shows that left and right change the value. */
            snprintf(plain, sizeof(plain), "%s", state + 4);
            if (char* end = strstr(plain, " ›")) *end = '\0';
            state = plain;
        }

        if (s_name_tone[r] != tone) {
            s_name_tone[r] = tone;
            Rgb nc = tone ? C_MASTER : C_TEXT;
            set_color(label_class, s_ui.labels[IDX_NAME0 + r], nc.r, nc.g, nc.b);
        }

        set_text(label_class, IDX_STATE0 + r, domain, state);
        if (s_state_tone[r] != stone) {
            s_state_tone[r] = stone;
            Rgb sc2 = stone == 1 ? C_TEXT : C_MUTED;
            set_color(label_class, s_ui.labels[IDX_STATE0 + r], sc2.r, sc2.g,
                      sc2.b);
        }
    }

    if (s_layout.move(count ? sections.line_of(*cursor) : 0, *scroll, lines) || changed_tab || s_opening)
        s_motion.select(s_layout.selected, !s_opening);
    if (s_layout.resize(lines) && !s_opening) s_motion.resize(lines);
    if (!count) {
        s_mq.name[0] = 0;
        s_mq.name_row = -1;
    }

    if (s_menu.status_ticks > 0) {
        put_status(label_class, domain, s_menu.status);
    } else if (hub) {
        char live[256];
        const auto& mode = tm_menu::mode_help[s_tm.mode];
        const int n = snprintf(live, sizeof(live), "%s\n", PSVH_T(mode.vi, mode.en));
        tm_menu::stage_text(s_tm, g_psvh_lang == PSVH_LANG_VI, live + n, sizeof(live) - n);
        const char* help[HUB_ROWS] = {
            live,
            PSVH_T("Bật AI, chọn xưng hô, cỡ chữ và chỗ đặt phụ đề.", "AI, forms of address, text size and subtitle position."),
            PSVH_T("Chọn người đọc, âm lượng tới 300% và tốc độ.", "Choose the voice, volume up to 300% and speed."),
            PSVH_T("Dịch sai hoặc không ra chữ? Tạm dừng game, kéo khung\nôm sát dòng phụ đề của game.", "Wrong or no text? Pause the game and fit the frame\nclosely around its subtitles."),
            PSVH_T("Hiện hoặc ẩn FPS, CPU, GPU. Áp dụng ngay.", "Show or hide FPS, CPU and GPU. Applies at once."),
            PSVH_T("Chọn kiểu bảng, vị trí và cách chạy quạt.", "Choose the bar style, its position and the fan mode."),
            PSVH_T("Bật mã cheat của game đang chơi.", "Cheats for the current game."),
            PSVH_T("Quét mã QR bằng điện thoại cùng mạng Wi-Fi với PS5.", "Scan the QR code from a phone on the same network.")
        };
        put_status(label_class, domain, help[*cursor]);
    } else if (hud_tab) {
        const char* help[H_ROWS] = {
            PSVH_T("Áp dụng ngay. Tắt bảng vẫn giữ cài đặt quạt.", "Applies at once. Hiding the bar keeps your fan settings."),
            PSVH_T("Thanh sát mép nằm gọn trong góc, nền chỉ vừa phần chữ.", "Edge bar sits in the corner with a background as wide as its text."),
            PSVH_T("Số điện tử chỉ đổi phần số của FPS.", "Digital changes the FPS digits only."),
            PSVH_T("Cỡ chữ áp dụng cho toàn bộ HUD.", "Font size applies to the entire HUD."),
            PSVH_T("Chọn một trong sáu vị trí trên TV.", "Choose one of six positions on the TV."),
            PSVH_T("Chỉnh màu và độ mờ nền trên điện thoại.", "Set background color and opacity on the phone."),
            PSVH_T("Hệ thống dùng điều khiển quạt gốc của PS5.", "System uses the PS5 fan controller."),
            PSVH_T("Trả về hệ thống khi CPU thấp hơn ngưỡng 3°C.", "Return to system control 3°C below target."),
            PSVH_T("Bấm × để lưu. Rời tab để bỏ thay đổi.", "Press × to save. Leave the tab to discard.")
        };
        const char* msg = help[*cursor];
        if (*cursor == H_FAN || *cursor == H_TARGET) {
            switch (psvh_fan_status()) {
            case FAN_SENSOR_ERROR: msg = PSVH_T("Mất tín hiệu cảm biến.", "Sensor unavailable."); break;
            case FAN_WRITE_ERROR: msg = PSVH_T("Chưa xác nhận được mức quạt.", "Fan setting unverified."); break;
            case FAN_RESTORE_ERROR: msg = PSVH_T("Đang thử trả quạt về hệ thống.", "Retrying fan restore."); break;
            case FAN_ACTIVE: msg = PSVH_T("Đang làm mát theo ngưỡng CPU.", "CPU cooling active."); break;
            default: break;
            }
        }
        put_status(label_class, domain, msg);
    } else if (tr) {
        const char* help[TR_ROWS] = {
            PSVH_T("Bật: AI trên PS5 dịch mọi câu, không cần mạng.\nTắt: chỉ hiện những câu đã có sẵn hoặc đã lưu.", "On: the PS5 translates every line, no network needed.\nOff: only built-in and saved lines."),
            PSVH_T("Bật: chữ trong menu, bảng đồ, nhiệm vụ hiện tiếng Việt\nngay tại chỗ. Lần đầu mở mỗi trang cần chờ vài giây.", "On: menus, items and quests turn Vietnamese in place.\nThe first visit of a page takes a few seconds."),
            PSVH_T("Cách các nhân vật gọi nhau trong câu AI dịch.", "How people address each other in AI translations."),
            PSVH_T("AI lưu câu đã dịch để lần sau hiện ngay, kể cả khi\nkhông có mạng. Dịch sai thì bấm × để xóa, AI dịch lại.", "Saved lines appear at once next time, without a network.\nPress × to delete them and translate again."),
            PSVH_T("Như chữ của game: thay đúng chỗ câu gốc, cùng màu và\ncỡ chữ. Hai kiểu kia dùng nền và cỡ chữ bạn chọn.", "Like the game: replaces the line in its place, with its\ncolour and size. The others use your background and size."),
            PSVH_T("Đen kịt che hẳn chữ gốc và dễ đọc nhất.", "Solid black hides the original and reads best."),
            PSVH_T("Bấm ← → để đổi cỡ chữ phụ đề.", "Press ← → to change the subtitle size."),
            PSVH_T("Thêm câu gốc phía trên bản dịch, hợp khi học tiếng.", "Adds the original above the translation, good for learning."),
            PSVH_T("Vẽ viền vùng PS5 đang đọc chữ để bạn kiểm tra.", "Outlines the area that is being read so you can check it.")
        };
        put_status(label_class, domain, help[*cursor]);
    } else if (tm) {
        const char* help[TM_ROWS] = {
            PSVH_T("Bấm ← → để đổi người đọc, rồi bấm Nghe thử.", "Press ← → to change the voice, then Listen."),
            PSVH_T("Tăng lên nếu tiếng game át giọng đọc.", "Raise it if the game drowns out the voice."),
            PSVH_T("Cảnh nói nhanh: thử 125% đến 150%.", "Fast dialogue: try 125% to 150%."),
            PSVH_T("Tắt: \"Geralt: Đi thôi\" chỉ đọc \"Đi thôi\".", "Off: \"Geralt: Let's go\" is read as \"Let's go\"."),
            PSVH_T("Bấm × để nghe một câu với cài đặt hiện tại.", "Press × to hear a line with these settings.")
        };
        const bool silent = s_tm.mode == tm_menu::MODE_OFF || s_tm.mode == tm_menu::MODE_SUBS;
        char note[256];
        snprintf(note, sizeof(note), "%s\n%s", help[*cursor],
                 silent ? PSVH_T("Chế độ đang chọn không đọc thành tiếng.", "The current mode does not read aloud.") : "");
        put_status(label_class, domain, note);
    } else if (fg) {
        const FgRow* row = &k_fg[*cursor];
        put_status(label_class, domain,
                 !s_fg.loaded ? PSVH_T("Không gọi được dịch vụ trong loader", "Cannot reach the loader service")
                              : PSVH_T(row->hvi, row->hen));
    } else if (s_menu.mismatch) {
        put_status(label_class, domain,
                 PSVH_T("File cheat khác phiên bản game — bật sẽ bị từ chối nếu byte không khớp",
                        "Cheat file is for another game version — enabling is refused if bytes don't match"));
    } else if (s_menu.count == 0) {
        put_status(label_class, domain, s_menu.note);
    } else {
        put_status(label_class, domain, "");
    }

    const char* hint = hub
        ? (*cursor == HUB_MODE
           ? PSVH_T("↑↓ Chọn dòng    ← → Đổi chế độ    L2 / R2 Trang    ○ Đóng",
                    "↑↓ Select    ← → Change mode    L2 / R2 Page    ○ Close")
           : PSVH_T("↑↓ Chọn dòng    × Mở    L2 / R2 Trang    ○ Đóng",
                    "↑↓ Select    × Open    L2 / R2 Page    ○ Close"))
        : hud_tab ? PSVH_T("↑↓ Chọn    ← → Đổi    △ Tải lại    ○ Hủy",
                           "↑↓ Select    ← → Change    △ Reload    ○ Cancel")
        : (tr || tm || fg)
        ? PSVH_T("↑↓ Chọn dòng    ← → Đổi    × Chọn    ○ Trang chính",
                 "↑↓ Select    ← → Change    × Confirm    ○ Home page")
        : PSVH_T("↑↓ Chọn    × Bật / Tắt    L1 / R1 Trang    △ Tải lại    ○ Về",
                 "↑↓ Select    × Toggle    L1 / R1 Page    △ Reload    ○ Back");
    set_text(label_class, IDX_HINT1, domain, hint);
    if (!s_opening) apply_pose(panel_class);
}

/* The tick below talks to the services and stays on the overlay thread. Only
 * these two reach the widgets, together with everything else of this pass. */
static void redraw_later(MonoDomain* domain, MonoClass* panel_class, MonoClass* label_class) {
    psvh_ui_later([=] { redraw(domain, panel_class, label_class); });
}

static void mq_tick_later(MonoClass* label_class, MonoDomain* domain) {
    if (s_mq.name[0] || s_mq.status[0]) psvh_ui_later([=] { mq_tick(label_class, domain); });
}

/* ------------------------------------------------------------- moi nhip ---- */

bool psvh_cheat_menu_tick(MonoDomain* domain, MonoClass* widget_class,
                          MonoClass* panel_class, MonoClass* label_class,
                          MonoObject* root_widget) {
    /* Chua co cho chua tren stack thi tuyet doi khong dung widget nao. */
    if (!s_ui_p) return false;

    if (!g_config.cheat_menu_enabled) {
        if (s_menu.visible) psvh_cheat_menu_destroy(root_widget, widget_class);
        return false;
    }
    const bool mode_changed = tm_tv_mode_tick();

    if (!s_menu.pad_ready) {
        /* KHONG duoc dung vao g_config o day.
         *
         * Ban dau cho that bai thi dat g_config.cheat_menu_enabled = false,
         * va thanh ra nguoi dung bat cong tac tren web bao nhieu lan cung vo
         * ich: nhip sau payload lai tat di, nhin nhu "bam khong luu duoc".
         * Cau hinh la cua nguoi dung; mot truc trac luc chay khong duoc phep
         * sua no. Trang thai tay cam giu rieng o day.
         *
         * Va phai THU LAI dinh ky chu khong bo han: o man hinh chinh
         * scePadOpen co the bi tu choi, nhung vao game lai mo duoc. */
        if (s_menu.pad_retry > 0) {
            s_menu.pad_retry--;
            return false;
        }
        s_menu.pad_retry = 60; /* ~3 giay o nhip 50 ms */
        s_menu.pad_ready = psvh_pad_init();
        if (!s_menu.pad_ready) return false;
    }

    PsvhPadState pad;
    if (!psvh_pad_poll(&pad)) {
        /* A lost pad must not freeze the menu half way out. */
        if (!s_motion.closing) return s_menu.visible;
        memset(&pad, 0, sizeof(pad));
    }

    uint32_t combo = psvh_pad_parse_combo(g_config.cheat_combo);
    if (!combo) combo = PSVH_PAD_L1 | PSVH_PAD_R1;

    /* Khong co game thi khong co cho ma ve. */
    if (!root_widget) {
        if (s_ui.built) psvh_cheat_menu_destroy(root_widget, widget_class);
        return false;
    }

    if (!s_menu.visible) {
        if (psvh_tm_overlay_is_open()) return false;
        if (!psvh_pad_combo_fired(combo, g_config.cheat_hold_ms)) return false;

        s_menu.tab = TAB_HUB;
        s_menu.status_ticks = 0;
        s_mq.name[0] = '\0';
        s_mq.status[0] = '\0';
        s_mq.name_row = -1;
        refresh_list();
        tm_tv_refresh();
        psvh_ui([&] {
            if (!s_ui.built) build_ui(domain, panel_class, label_class, root_widget);
            if (!s_ui.built) return;
            s_opening = true;
            redraw(domain, panel_class, label_class);
            s_opening = false;
            s_half_step = false;
            s_motion.open(tab_sections().lines(tab_count()));
            apply_pose(panel_class);
            Set_Property(panel_class, s_ui.menu_root, "Visible", true);
        });
        s_shown_ticks = 0;
        return s_menu.visible = s_ui.built;
    }

    if (s_shown_ticks < 60 && ++s_shown_ticks == 60) psvh_image_settled();
    psvh_ui_later([panel_class] { tick_motion(panel_class); });
    if (s_motion.closing) {
        if (s_motion.enter.active()) return true;
        hide_menu_fast(panel_class);
        return false;
    }
    /* --- menu dang mo: xu ly dieu huong --- */
    bool dirty = mode_changed;
    if (s_clear_armed > 0) {
        --s_clear_armed;
        if (pad.pressed & ~PSVH_PAD_CROSS) {
            s_clear_armed = 0;
            s_menu.status_ticks = 0;
            dirty = true;
        }
    }

    if (pad.pressed & PSVH_PAD_CIRCLE) {
        if (s_menu.tab != TAB_HUB) {
            s_menu.tab = TAB_HUB;
            s_menu.status_ticks = 0;
            redraw_later(domain, panel_class, label_class);
            return true;
        }
        /* Stay "open" while sliding out: the game must not see this ○. */
        s_motion.close();
        return true;
    }

    uint32_t dir = pad.held & (PSVH_PAD_UP | PSVH_PAD_DOWN);
    int step = 0;

    if (dir && (dir == PSVH_PAD_UP || dir == PSVH_PAD_DOWN)) {
        if (dir != s_menu.repeat_mask) {
            s_menu.repeat_mask = dir;
            s_menu.repeat_wait = 10; /* ~330 ms truoc khi bat dau lap (nhip 33ms) */
            step = (dir == PSVH_PAD_DOWN) ? 1 : -1;
        } else if (--s_menu.repeat_wait <= 0) {
            s_menu.repeat_wait = 3; /* ~100 ms moi buoc sau do */
            step = (dir == PSVH_PAD_DOWN) ? 1 : -1;
        }
    } else {
        s_menu.repeat_mask = 0;
        s_menu.repeat_wait = 0;
    }

    /* L2 / R2: chuyen nhanh qua tat ca cac Tab o moi luc! */
    if (pad.pressed & (PSVH_PAD_L2 | PSVH_PAD_R2)) {
        cycle_top_tab((pad.pressed & PSVH_PAD_R2) ? 1 : -1);
        redraw_later(domain, panel_class, label_class);
        return true;
    }

    const bool hub = s_menu.tab == TAB_HUB;
    const bool hud_tab = s_menu.tab == TAB_HUD;
    const bool tr  = s_menu.tab == TAB_TR;
    const bool tm  = s_menu.tab == TAB_TM;
    const bool fg  = s_menu.tab == TAB_FG;
    int* cursor = hud_tab ? &s_menu.hud_cursor : hub ? &s_menu.hub_cursor : tr ? &s_menu.tr_cursor : tm ? &s_menu.tm_cursor
                : fg  ? &s_menu.fg_cursor  : &s_menu.cursor;
    const int count = tab_count();

    if (step && count > 0) {
        *cursor = (*cursor + step + count) % count;
        dirty = true;
    }

    if ((hub || tr || tm) && --s_menu.refresh_countdown <= 0) {
        s_menu.refresh_countdown = 30; // about once a second
        if (tm_tv_refresh()) dirty = true;
    }

    if (hub) {
        if (s_menu.hub_cursor == HUB_MODE && (pad.pressed & (PSVH_PAD_LEFT | PSVH_PAD_RIGHT | PSVH_PAD_CROSS))) {
            s_tm.mode = tm_menu::step(s_tm.mode, (pad.pressed & PSVH_PAD_LEFT) ? -1 : 1);
            s_mode_wait = 24; // apply once the player stops on a mode (~0.8 s)
            s_mode_send = -1;
            s_menu.status_ticks = 0;
            dirty = true;
        } else if (pad.pressed & PSVH_PAD_CROSS) {
            if (s_menu.hub_cursor == HUB_TR) {
                s_menu.tab = TAB_TR;
                tm_tv_refresh();
                dirty = true;
            } else if (s_menu.hub_cursor == HUB_TM) {
                s_menu.tab = TAB_TM;
                tm_tv_refresh();
                dirty = true;
            } else if (s_menu.hub_cursor == HUB_CHEAT) {
                s_menu.tab = TAB_CHEAT;
                refresh_list();
                dirty = true;
            } else if (s_menu.hub_cursor == HUB_AREA) {
                hide_menu_fast(panel_class);
                psvh_tm_overlay_request_editor();
                return false;
            } else if (s_menu.hub_cursor == HUB_STATS) {
                if (hud_toggle() == CONFIG_CONFLICT)
                    set_status(PSVH_T("Cấu hình vừa đổi trên web. Bấm × lần nữa.", "Settings just changed on the web. Press × again."));
                s_config_wait = 4;
                dirty = true;
            } else if (s_menu.hub_cursor == HUB_HUD) {
                s_draft = g_config;
                s_menu.tab = TAB_HUD;
                s_menu.status_ticks = 0;
                dirty = true;
            } else {
                hide_menu_fast(panel_class);
                psvh_tm_overlay_request_qr(30);
                return false;
            }
        }
        /* The main loop picks the new setting up on its next pass. */
        if (s_config_wait > 0 && --s_config_wait == 0) dirty = true;
        if (s_menu.status_ticks > 0 && --s_menu.status_ticks == 0) dirty = true;
        if (dirty) redraw_later(domain, panel_class, label_class);
        mq_tick_later(label_class, domain);
        return true;
    }

    if (hud_tab) {
        if (pad.pressed & PSVH_PAD_TRIANGLE) {
            s_draft = g_config;
            s_menu.status_ticks = 0;
            dirty = true;
        } else if (*cursor == H_SAVE && (pad.pressed & PSVH_PAD_CROSS)) {
            ConfigResult result = config_commit(s_draft);
            if (result != CONFIG_CONFLICT) ++s_draft.revision;
            set_status(result == CONFIG_CONFLICT
                ? PSVH_T("Cấu hình đã đổi. Bấm △ để tải lại.", "Settings changed. Press △ to reload.")
                : result == CONFIG_TEMPORARY
                ? PSVH_T("Đã áp dụng, chưa xác nhận lưu vào máy.", "Applied. Storage not confirmed.")
                : PSVH_T("Đã lưu. Bấm ○ để trở về.", "Saved. Press ○ to go back."));
            dirty = true;
        } else if (*cursor != H_SAVE && (pad.pressed & (PSVH_PAD_LEFT | PSVH_PAD_RIGHT | PSVH_PAD_CROSS))) {
            s_menu.status_ticks = 0;
            if (*cursor == H_ENABLE) {
                if (hud_toggle() == CONFIG_CONFLICT)
                    set_status(PSVH_T("Cấu hình đã đổi. Bấm △ để tải lại.", "Settings changed. Press △ to reload."));
            } else {
                hud_adjust(*cursor, (pad.pressed & PSVH_PAD_LEFT) ? -1 : 1);
            }
            dirty = true;
        }
        if (s_menu.status_ticks > 0 && --s_menu.status_ticks == 0) dirty = true;
        static int next_refresh = 0;
        if (++next_refresh >= 31) { dirty = true; next_refresh = 0; }
        if (dirty) redraw_later(domain, panel_class, label_class);
        mq_tick_later(label_class, domain);
        return true;
    }

    if (tr || tm) {
        const int delta = (pad.pressed & PSVH_PAD_LEFT) ? -1
                        : (pad.pressed & (PSVH_PAD_RIGHT | PSVH_PAD_CROSS)) ? 1 : 0;
        const bool confirm = pad.pressed & PSVH_PAD_CROSS;
        char field[96] = "";
        auto flip = [&](const char* name, bool now) {
            snprintf(field, sizeof(field), "\"%s\":%s", name, now ? "false" : "true");
        };
        if (delta && tr) {
            switch (*cursor) {
            case TR_ROW_AI: flip("ai_on", s_tm.ai); break;
            case TR_ROW_STYLE: snprintf(field, sizeof(field), "\"tr_style\":%d", (s_tm.style + delta + 4) % 4); break;
            case TR_ROW_SAVED: if (confirm) { tm_tv_clear_saved(); dirty = true; } break;
            case TR_ROW_MENU: flip("menu_tr", s_tm.menu_tr); break;
            case TR_ROW_COVER:
                snprintf(field, sizeof(field), "%s",
                         tm_menu::place_fields[(tm_menu::place(s_tm) + delta + tm_menu::PLACES) % tm_menu::PLACES]);
                break;
            case TR_ROW_BACK: {
                if (s_tm.sub_match) break;
                const int now = s_tm.sub_bg >= 90 ? 0 : s_tm.sub_bg >= 20 ? 1 : 2;
                static const int levels[3] = {100, 60, 0};
                snprintf(field, sizeof(field), "\"sub_bg\":%d", levels[(now + delta + 3) % 3]);
                break;
            }
            case TR_ROW_SIZE: {
                if (s_tm.sub_match) break;
                const int at = sub_size_index() + delta;
                if (at >= 0 && at < 6) snprintf(field, sizeof(field), "\"sub_size\":%d", k_sub_sizes[at]);
                break;
            }
            case TR_ROW_SRC: flip("sub_show_src", s_tm.sub_src); break;
            case TR_ROW_FRAME: flip("debug_frames", s_tm.frame); break;
            }
        } else if (delta) {
            auto stepped = [&](int now, int by, int lo, int hi) {
                const int v = now + delta * by;
                return v < lo ? lo : v > hi ? hi : v;
            };
            switch (*cursor) {
            case TM_ROW_VOICE: snprintf(field, sizeof(field), "\"voice_step\":%d", delta); break;
            case TM_ROW_VOLUME:
                snprintf(field, sizeof(field), "\"volume\":%d", stepped(s_tm.volume, 20, 0, tm_menu::max_volume));
                break;
            case TM_ROW_SPEED:
                snprintf(field, sizeof(field), "\"speed\":%.2f", stepped(s_tm.speed, 5, 50, 250) / 100.0);
                break;
            case TM_ROW_NAMES: flip("skip_speaker", !s_tm.names); break;
            case TM_ROW_TRY:
                if (confirm) {
                    char reply[160];
                    const bool ok = tm_http_call("POST", "/api/tm/speak",
                                                 "{\"text\":\"Xin chào, đây là giọng đọc bạn đang chọn.\"}",
                                                 reply, sizeof(reply), 1500) > 0 && strstr(reply, "\"ok\":true");
                    set_status(ok ? PSVH_T("Đang phát câu nghe thử…", "Playing a sample…")
                             : s_tm.wanted ? PSVH_T("Giọng đọc chưa sẵn sàng. Đợi vài giây rồi thử lại.", "The voice is not ready. Try again in a few seconds.")
                             : PSVH_T("Đang tắt. Hãy chọn Chế độ ở trang đầu trước.", "Off. Choose a mode on the first page first."));
                    dirty = true;
                }
                break;
            }
        }
        if (field[0]) {
            tm_tv_send(field);
            dirty = true;
        }
        if (s_menu.status_ticks > 0 && --s_menu.status_ticks == 0) dirty = true;
        if (dirty) redraw_later(domain, panel_class, label_class);
        mq_tick_later(label_class, domain);
        return true;
    }

    if ((pad.pressed & PSVH_PAD_R1) && count > 0) {
        *cursor += PSVH_MENU_ROWS;
        if (*cursor >= count) *cursor = count - 1;
        dirty = true;
    }
    if ((pad.pressed & PSVH_PAD_L1) && count > 0) {
        *cursor -= PSVH_MENU_ROWS;
        if (*cursor < 0) *cursor = 0;
        dirty = true;
    }

    if (fg) {
        if (pad.pressed & PSVH_PAD_TRIANGLE) {
            fg_refresh();
            dirty = true;
        }

        int delta = 0;
        if (pad.pressed & (PSVH_PAD_CROSS | PSVH_PAD_RIGHT)) delta = 1;
        else if (pad.pressed & PSVH_PAD_LEFT) delta = -1;

        if (delta && *cursor == FG_RUN) {
            /* Chi × moi chay/dung — khong de ◀ ▶ vo tinh dung launcher. */
            if (pad.pressed & PSVH_PAD_CROSS) {
                char reply[256];
                const char* cmd = s_fg.running ? "FGSTOP\n" : "FGRUN\n";
                if (psvh_cheat_call(cmd, reply, sizeof(reply)) > 0) {
                    const char* msg = strchr(reply, '|');
                    char clean[200];
                    snprintf(clean, sizeof(clean), "%s", msg ? msg + 1 : reply);
                    for (char* q = clean; *q; q++)
                        if (*q == '\n' || *q == '\r') { *q = '\0'; break; }
                    set_status(clean);
                } else {
                    set_status(PSVH_T("Không gọi được dịch vụ trong loader",
                                      "Cannot reach the loader service"));
                }
                fg_refresh();
                dirty = true;
            }
        } else if (delta && s_fg.loaded) {
            const FgRow* row = &k_fg[*cursor];
            int v = (fg_value(*cursor) + delta + row->nvals) % row->nvals;
            if (!fg_apply(*cursor, v))
                set_status(PSVH_T("Không ghi được cài đặt mvfg", "Cannot save the mvfg setting"));
            fg_refresh();
            dirty = true;
        }

        if (--s_menu.refresh_countdown <= 0) {
            s_menu.refresh_countdown = 40;
            fg_refresh();
            dirty = true;
        }
        if (s_menu.status_ticks > 0) {
            s_menu.status_ticks--;
            if (s_menu.status_ticks == 0) dirty = true;
        }
        if (dirty) redraw_later(domain, panel_class, label_class);
        mq_tick_later(label_class, domain);
        return true;
    }

    if (pad.pressed & PSVH_PAD_TRIANGLE) {
        char reply[256];
        if (psvh_cheat_call("RELOAD\n", reply, sizeof(reply)) > 0)
            set_status(PSVH_T("Đã đọc lại file cheat từ đĩa", "Cheat file reloaded from disk"));
        else
            set_status(PSVH_T("Không gọi được dịch vụ cheat", "Cannot reach the cheat service"));
        refresh_list();
        dirty = true;
    }

    if ((pad.pressed & PSVH_PAD_CROSS) && s_menu.count > 0) {
        char cmd[48];
        char reply[320];
        snprintf(cmd, sizeof(cmd), "LTOGGLE %d\n", s_menu.cursor);

        if (psvh_cheat_call(cmd, reply, sizeof(reply)) > 0) {
            /* Dang tra ve: M|<0|1>|<loi nhan> */
            const char* msg = reply;
            int bars = 0;
            for (const char* q = reply; *q; q++) {
                if (*q != '|') continue;
                if (++bars == 2) {
                    msg = q + 1;
                    break;
                }
            }
            char clean[200];
            snprintf(clean, sizeof(clean), "%s", msg);
            for (char* q = clean; *q; q++)
                if (*q == '\n' || *q == '\r') {
                    *q = '\0';
                    break;
                }
            set_status(clean);
        } else {
            set_status(PSVH_T("Không gọi được dịch vụ cheat", "Cannot reach the cheat service"));
        }

        refresh_list();
        dirty = true;
    }

    if (s_menu.status_ticks > 0) {
        s_menu.status_ticks--;
        if (s_menu.status_ticks == 0) dirty = true;
    }

    /* Lam moi dinh ky de trang thai cheat khop voi web, neu nguoi dung vua
     * bam tren trinh duyet o may khac. 2 giay mot lan la du. */
    if (--s_menu.refresh_countdown <= 0) {
        s_menu.refresh_countdown = 40;
        refresh_list();
        dirty = true;
    }

    if (dirty) redraw_later(domain, panel_class, label_class);
    mq_tick_later(label_class, domain);
    return true;
}
