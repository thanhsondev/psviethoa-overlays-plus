#include "config.hpp"
#include "../common/log.h"
#include <cstdio>
#include <cstring>
#include <unistd.h>

extern "C" {
    long __syscall(long sysno, ...);
}

/* Khai bao thang thay vi #include psvh_cheat_menu.hpp: header do keo theo ca
 * mono_runtime.hpp, ma file nay khong dinh gi toi Mono. */
long psvh_cheat_call(const char* cmd, char* out, unsigned out_size, int wait_s = 1);

#define SYS_read   3
#define SYS_write  4
#define SYS_open   5
#define SYS_close  6
#define SYS_chmod  15
#define SYS_fsync  95
#define SYS_mkdir  136

#define O_RDONLY   0x0000
#define O_WRONLY   0x0001
#define O_CREAT    0x0200
#define O_TRUNC    0x0400

OverlayConfig g_config;
// The UI thread owns g_config. The server reads and publishes complete copies.
// Neither the render loop nor a second editor waits on a disk or network write.
static OverlayConfig s_latest;
static bool s_busy;
static int s_revision;

void config_init_snapshot() {
    g_config.revision = 1;
    s_latest = g_config;
    __atomic_store_n(&s_revision, 1, __ATOMIC_RELEASE);
}

bool config_snapshot(OverlayConfig* out) {
    if (__atomic_test_and_set(&s_busy, __ATOMIC_ACQUIRE)) return false;
    *out = s_latest;
    __atomic_clear(&s_busy, __ATOMIC_RELEASE);
    return true;
}

ConfigResult config_commit(OverlayConfig next) {
    if (__atomic_test_and_set(&s_busy, __ATOMIC_ACQUIRE)) return CONFIG_CONFLICT;
    ConfigResult result = CONFIG_CONFLICT;
    if (next.revision == s_latest.revision) {
        result = config_save(&next, PSVH_CONFIG_PATH) ? CONFIG_SAVED : CONFIG_TEMPORARY;
        ++next.revision;
        s_latest = next;
        __atomic_store_n(&s_revision, next.revision, __ATOMIC_RELEASE);
    }
    __atomic_clear(&s_busy, __ATOMIC_RELEASE);
    return result;
}

static bool same_hud(const OverlayConfig& a, const OverlayConfig& b) {
    if (a.enabled != b.enabled) return false;
    if (!a.enabled) return true;
    return a.font_size == b.font_size && a.hud_font == b.hud_font && a.hud_layout == b.hud_layout &&
        a.bar_height == b.bar_height && a.position_horizontal == b.position_horizontal &&
        a.position_vertical == b.position_vertical && a.offset_x == b.offset_x && a.offset_y == b.offset_y &&
        a.bg_visible == b.bg_visible && a.bg_opacity == b.bg_opacity && !strcmp(a.bg_hex_color, b.bg_hex_color) &&
        !memcmp(a.order, b.order, sizeof(a.order)) && !memcmp(a.metrics, b.metrics, sizeof(a.metrics));
}

bool config_refresh(bool* hud_changed) {
    if (hud_changed) *hud_changed = false;
    if (g_config.revision == __atomic_load_n(&s_revision, __ATOMIC_ACQUIRE)) return false;
    OverlayConfig next;
    if (!config_snapshot(&next)) return false;
    if (hud_changed) *hud_changed = !same_hud(g_config, next);
    g_config = next;
    return true;
}

static const char* const k_layouts[] = {"vertical", "horizontal", "grid", "fps", "edge"};
static const char* const k_fonts[] = {"regular", "bold", "classic", "digital"};

static bool ci_streq(const char* a, const char* b) {
    if (!a || !b) return false;
    while (*a && *b) {
        char ca = (*a >= 'A' && *a <= 'Z') ? (*a + 32) : *a;
        char cb = (*b >= 'A' && *b <= 'Z') ? (*b + 32) : *b;
        if (ca != cb) return false;
        a++; b++;
    }
    return (*a == '\0' && *b == '\0');
}

const char* metric_type_to_str(MetricType type) {
    switch (type) {
        case METRIC_FPS: return "fps";
        case METRIC_CPU: return "cpu";
        case METRIC_CPU_LOAD: return "load";
        case METRIC_CPU_CLK: return "cclk";
        case METRIC_GPU: return "gpu";
        case METRIC_GPU_CLK: return "gclk";
        case METRIC_RAM: return "ram";
        case METRIC_VRAM: return "vram";
        case METRIC_SSD: return "ssd";
        case METRIC_FAN: return "fan";
        case METRIC_POWER: return "pwr";
        case METRIC_IP: return "ip";
        default: return "unknown";
    }
}

MetricType str_to_metric_type(const char* str) {
    if (!str) return METRIC_FPS;
    if (ci_streq(str, "fps")) return METRIC_FPS;
    if (ci_streq(str, "cpu")) return METRIC_CPU;
    if (ci_streq(str, "load") || ci_streq(str, "cpu_load") || ci_streq(str, "cpuload")) return METRIC_CPU_LOAD;
    if (ci_streq(str, "cclk") || ci_streq(str, "cpu_clk") || ci_streq(str, "cpuclk")) return METRIC_CPU_CLK;
    if (ci_streq(str, "gpu")) return METRIC_GPU;
    if (ci_streq(str, "gclk") || ci_streq(str, "gpu_clk") || ci_streq(str, "gpuclk")) return METRIC_GPU_CLK;
    if (ci_streq(str, "ram")) return METRIC_RAM;
    if (ci_streq(str, "vram")) return METRIC_VRAM;
    if (ci_streq(str, "ssd") || ci_streq(str, "m2") || ci_streq(str, "nvme")) return METRIC_SSD;
    if (ci_streq(str, "fan")) return METRIC_FAN;
    if (ci_streq(str, "pwr") || ci_streq(str, "power") || ci_streq(str, "soc_power")) return METRIC_POWER;
    if (ci_streq(str, "ip")) return METRIC_IP;
    return METRIC_FPS;
}

static int hex_char_to_int(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return 0;
}

void hex_to_rgb(const char* hex, float* r, float* g, float* b) {
    if (!hex || hex[0] != '#' || strlen(hex) < 7) {
        if (r) *r = 1.0f; if (g) *g = 1.0f; if (b) *b = 1.0f;
        return;
    }
    int ri = (hex_char_to_int(hex[1]) << 4) | hex_char_to_int(hex[2]);
    int gi = (hex_char_to_int(hex[3]) << 4) | hex_char_to_int(hex[4]);
    int bi = (hex_char_to_int(hex[5]) << 4) | hex_char_to_int(hex[6]);
    if (r) *r = (float)ri / 255.0f;
    if (g) *g = (float)gi / 255.0f;
    if (b) *b = (float)bi / 255.0f;
}

/* PSVIETHOA: ngon ngu dang dung cua payload (menu cheat + trang web). */
#include "../common/psvh_lang.h"
#include "../common/bootstrap.h"
extern PayloadBootstrapArgs g_bargs;
int g_psvh_lang = PSVH_LANG_VI;

void psvh_lang_refresh(void) {
    g_psvh_lang = psvh_lang_pick(g_config.language, g_bargs.psvh_sys_lang);
    LOG_INFO("lang: cai dat '%s', ma he thong %d -> %s", g_config.language,
             (int)g_bargs.psvh_sys_lang,
             g_psvh_lang == PSVH_LANG_VI ? "tieng Viet" : "English");
}

void config_set_defaults(OverlayConfig* cfg) {
    if (!cfg) return;
    memset(cfg, 0, sizeof(OverlayConfig));
    cfg->enabled = true;
    cfg->position_vertical = 0;   // Top
    cfg->position_horizontal = 1; // Center the strip along the top edge.
    cfg->offset_x = 12.0f;
    cfg->offset_y = 0.0f;
    cfg->font_size = 20;
    cfg->bar_height = 28.0f;
    cfg->hud_layout = HUD_EDGE;
    cfg->hud_font = FONT_REGULAR;
    cfg->bg_visible = true;
    cfg->fan_auto = false;    // dong vao phan cung -> phai tu bat
    cfg->fan_target = 70;     // can bang
    cfg->cheat_menu_enabled = true;
    strncpy(cfg->cheat_combo, "L1+R1", sizeof(cfg->cheat_combo));
    cfg->cheat_hold_ms = 800; // giu gan mot giay, de khong bung giua tran
    strncpy(cfg->edit_combo, "OFF", sizeof(cfg->edit_combo));
    cfg->edit_hold_ms = 1000;
    strncpy(cfg->language, "auto", sizeof(cfg->language) - 1);
    strncpy(cfg->bg_hex_color, "#000000", sizeof(cfg->bg_hex_color));
    cfg->bg_r = 0.0f;
    cfg->bg_g = 0.0f;
    cfg->bg_b = 0.0f;
    cfg->bg_opacity = 0.55f;
    cfg->web_port = 8386;

    for (int i = 0; i < METRIC_COUNT; i++) {
        cfg->order[i] = i;
        auto& m = cfg->metrics[i];
        m.type = (MetricType)i;
        m.enabled = i == METRIC_FPS || i == METRIC_CPU || i == METRIC_GPU || i == METRIC_FAN;
        const char* color = i == METRIC_CPU ? "#9FE390" : i == METRIC_GPU ? "#CAB2FF" :
                            i == METRIC_FAN ? "#FFC578" : "#68D4FF";
        strcpy(m.hex_color, color);
        strcpy(m.val_hex, i == METRIC_FPS ? "#7CEECF" : "#F4F9FF");
        hex_to_rgb(m.hex_color, &m.r, &m.g, &m.b);
        hex_to_rgb(m.val_hex, &m.vr, &m.vg, &m.vb);
        m.val_auto = true;
    }
}

static char* trim_str(char* str) {
    while (*str == ' ' || *str == '\t' || *str == '\r' || *str == '\n') str++;
    if (*str == 0) return str;
    char* end = str + strlen(str) - 1;
    while (end > str && (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n')) end--;
    end[1] = '\0';
    return str;
}

static bool parse_bool(const char* val, bool def) {
    if (!val) return def;
    if (ci_streq(val, "true") || ci_streq(val, "1") || ci_streq(val, "yes") || ci_streq(val, "on")) return true;
    if (ci_streq(val, "false") || ci_streq(val, "0") || ci_streq(val, "no") || ci_streq(val, "off")) return false;
    return def;
}

static int parse_int(const char* s, int def) {
    if (!s) return def;
    while (*s == ' ' || *s == '\t') s++;
    if (!*s) return def;
    bool neg = false;
    if (*s == '-') { neg = true; s++; }
    if (*s < '0' || *s > '9') return def;
    int res = 0;
    while (*s >= '0' && *s <= '9') {
        if (res > 100000000) return def;
        res = res * 10 + (*s - '0');
        s++;
    }
    return neg ? -res : res;
}

static float parse_float(const char* s, float def) {
    if (!s) return def;
    while (*s == ' ' || *s == '\t') s++;
    if (!*s) return def;
    bool neg = false;
    if (*s == '-') { neg = true; s++; }
    float res = 0.0f;
    float fact = 1.0f;
    bool point = false;
    while (*s) {
        if (*s == '.') {
            point = true;
            s++;
            continue;
        }
        if (*s >= '0' && *s <= '9') {
            if (point) fact /= 10.0f;
            res = res * 10.0f + (float)(*s - '0');
            s++;
        } else {
            break;
        }
    }
    res *= fact;
    return neg ? -res : res;
}

static void config_parse_text(OverlayConfig* cfg, char* buf) {
    char section[64] = "";
    char* cur = buf;

    while (*cur) {
        char* line_start = cur;
        while (*cur && *cur != '\r' && *cur != '\n') cur++;
        if (*cur) {
            *cur = '\0';
            cur++;
            while (*cur == '\r' || *cur == '\n') cur++;
        }

        char* tr = trim_str(line_start);
        if (tr[0] == '\0' || tr[0] == '#' || tr[0] == ';') continue;

        if (tr[0] == '[') {
            char* end = strchr(tr, ']');
            if (end) {
                *end = '\0';
                strncpy(section, tr + 1, sizeof(section) - 1);
            }
            continue;
        }

        char* eq = strchr(tr, '=');
        if (!eq) continue;
        *eq = '\0';
        char* key = trim_str(tr);
        char* val = trim_str(eq + 1);

        if (strcmp(section, "overlay") == 0 || section[0] == '\0') {
            if (ci_streq(key, "enabled")) cfg->enabled = parse_bool(val, cfg->enabled);
            else if (ci_streq(key, "pos_v")) {
                cfg->position_vertical = (ci_streq(val, "bottom") || strcmp(val, "1") == 0) ? 1 : 0;
            } else if (ci_streq(key, "pos_h")) {
                if (ci_streq(val, "center") || strcmp(val, "1") == 0) cfg->position_horizontal = 1;
                else if (ci_streq(val, "right") || strcmp(val, "2") == 0) cfg->position_horizontal = 2;
                else cfg->position_horizontal = 0;
            } else if (ci_streq(key, "offset_x")) {
                cfg->offset_x = parse_float(val, cfg->offset_x);
            } else if (ci_streq(key, "offset_y")) {
                cfg->offset_y = parse_float(val, cfg->offset_y);
            } else if (ci_streq(key, "font_size")) {
                int fs = parse_int(val, cfg->font_size);
                if (fs >= 10 && fs <= 48) cfg->font_size = fs;
            } else if (ci_streq(key, "bar_height")) {
                float bh = parse_float(val, cfg->bar_height);
                if (bh >= 20.0f && bh <= 80.0f) cfg->bar_height = bh;
            } else if (ci_streq(key, "layout")) {
                if (ci_streq(val, "ngang")) cfg->hud_layout = HUD_HORIZONTAL;
                if (ci_streq(val, "doc")) cfg->hud_layout = HUD_VERTICAL;
                for (int i = 0; i < HUD_LAYOUTS; ++i)
                    if (ci_streq(val, k_layouts[i]) || (val[0] == '0' + i && !val[1]))
                        cfg->hud_layout = i;
            } else if (ci_streq(key, "hud_font")) {
                for (int i = 0; i < HUD_FONTS; ++i)
                    if (ci_streq(val, k_fonts[i]) || (val[0] == '0' + i && !val[1]))
                        cfg->hud_font = i;
            } else if (ci_streq(key, "fan_auto")) {
                cfg->fan_auto = parse_bool(val, cfg->fan_auto);
            } else if (ci_streq(key, "cheat_menu")) {
                cfg->cheat_menu_enabled = parse_bool(val, cfg->cheat_menu_enabled);
            } else if (ci_streq(key, "cheat_combo")) {
                if (val && val[0]) {
                    strncpy(cfg->cheat_combo, val, sizeof(cfg->cheat_combo) - 1);
                    cfg->cheat_combo[sizeof(cfg->cheat_combo) - 1] = 0;
                }
            } else if (ci_streq(key, "cheat_hold_ms")) {
                int v = (int)parse_float(val, (float)cfg->cheat_hold_ms);
                if (v >= 0 && v <= 5000) cfg->cheat_hold_ms = v;
            } else if (ci_streq(key, "edit_combo")) {
                if (val && val[0]) {
                    strncpy(cfg->edit_combo, val, sizeof(cfg->edit_combo) - 1);
                    cfg->edit_combo[sizeof(cfg->edit_combo) - 1] = 0;
                }
            } else if (ci_streq(key, "edit_hold_ms")) {
                int v = (int)parse_float(val, (float)cfg->edit_hold_ms);
                if (v >= 0 && v <= 5000) cfg->edit_hold_ms = v;
            } else if (ci_streq(key, "language")) {
                if (val && (ci_streq(val, "auto") || ci_streq(val, "vi") ||
                            ci_streq(val, "en"))) {
                    strncpy(cfg->language, val, sizeof(cfg->language) - 1);
                    cfg->language[sizeof(cfg->language) - 1] = 0;
                }
            } else if (ci_streq(key, "fan_target")) {
                int v = parse_int(val, cfg->fan_target);
                if (v >= 50 && v <= 91) cfg->fan_target = v;
            } else if (ci_streq(key, "bg_visible")) {
                cfg->bg_visible = parse_bool(val, cfg->bg_visible);
            } else if (ci_streq(key, "bg_color")) {
                if (val[0] == '#' && strlen(val) >= 7) {
                    strncpy(cfg->bg_hex_color, val, 7);
                    cfg->bg_hex_color[7] = '\0';
                    hex_to_rgb(cfg->bg_hex_color, &cfg->bg_r, &cfg->bg_g, &cfg->bg_b);
                }
            } else if (ci_streq(key, "bg_opacity")) {
                float op = parse_float(val, cfg->bg_opacity);
                if (op > 1.0f) op /= 100.0f;
                if (op >= 0.0f && op <= 1.0f) cfg->bg_opacity = op;
            } else if (ci_streq(key, "port") || ci_streq(key, "web_port")) {
                int p = parse_int(val, cfg->web_port);
                if (p >= 1024 && p <= 65535) cfg->web_port = p;
            }
        } else if (strcmp(section, "metrics") == 0) {
            if (ci_streq(key, "order")) {
                int o_idx = 0;
                char* token = val;
                bool seen[METRIC_COUNT] = {false};
                while (*token && o_idx < METRIC_COUNT) {
                    while (*token == ' ' || *token == '\t' || *token == ',') token++;
                    if (!*token) break;
                    char* tok_end = token;
                    while (*tok_end && *tok_end != ',' && *tok_end != ' ' && *tok_end != '\t') tok_end++;
                    char save = *tok_end;
                    *tok_end = '\0';
                    MetricType mt = str_to_metric_type(token);
                    if (!seen[mt]) {
                        cfg->order[o_idx++] = (int)mt;
                        seen[mt] = true;
                    }
                    if (!save) break;
                    token = tok_end + 1;
                }
                // Automatically append any missing metrics (e.g. from older 5-item configs)
                for (int m = 0; m < METRIC_COUNT && o_idx < METRIC_COUNT; m++) {
                    if (!seen[m]) {
                        cfg->order[o_idx++] = m;
                        seen[m] = true;
                    }
                }
            }
        } else {
            MetricType mt = str_to_metric_type(section);
            if (ci_streq(key, "enabled")) {
                cfg->metrics[mt].enabled = parse_bool(val, cfg->metrics[mt].enabled);
            } else if (ci_streq(key, "color")) {
                if (val[0] == '#' && strlen(val) >= 7) {
                    strncpy(cfg->metrics[mt].hex_color, val, 7);
                    cfg->metrics[mt].hex_color[7] = '\0';
                    hex_to_rgb(cfg->metrics[mt].hex_color, &cfg->metrics[mt].r, &cfg->metrics[mt].g, &cfg->metrics[mt].b);
                }
            } else if (ci_streq(key, "value_color")) {
                if (val[0] == '#' && strlen(val) >= 7) {
                    strncpy(cfg->metrics[mt].val_hex, val, 7);
                    cfg->metrics[mt].val_hex[7] = '\0';
                    hex_to_rgb(cfg->metrics[mt].val_hex, &cfg->metrics[mt].vr, &cfg->metrics[mt].vg, &cfg->metrics[mt].vb);
                }
            } else if (ci_streq(key, "value_auto")) {
                cfg->metrics[mt].val_auto = parse_bool(val, cfg->metrics[mt].val_auto);
            }
        }
    }

    // Safety validation pass: ensure all 0..METRIC_COUNT-1 are unique and valid
    {
        bool seen[METRIC_COUNT] = {false};
        bool valid = true;
        for (int i = 0; i < METRIC_COUNT; i++) {
            int m = cfg->order[i];
            if (m < 0 || m >= METRIC_COUNT || seen[m]) {
                valid = false;
                break;
            }
            seen[m] = true;
        }
        if (!valid) {
            LOG_WARN("Config order had duplicate or invalid entries; repairing...");
            int idx = 0;
            bool fixed[METRIC_COUNT] = {false};
            for (int i = 0; i < METRIC_COUNT; i++) {
                int m = cfg->order[i];
                if (m >= 0 && m < METRIC_COUNT && !fixed[m]) {
                    cfg->order[idx++] = m;
                    fixed[m] = true;
                }
            }
            for (int m = 0; m < METRIC_COUNT && idx < METRIC_COUNT; m++) {
                if (!fixed[m]) {
                    cfg->order[idx++] = m;
                    fixed[m] = true;
                }
            }
        }
    }
}

/* Phan tich noi dung file ini da nam san trong bo nho. Tach rieng ra de dung
 * duoc cho ca hai duong: doc tu dia, va doc qua dich vu trong loader. */

bool config_load(OverlayConfig* cfg, const char* path) {
    config_set_defaults(cfg);
    if (!path) return false;

    /* DUONG CHINH: xin file cau hinh tu dich vu trong loader.
     *
     * Payload nam trong SceShellUI va /data no thay KHONG phai /data that —
     * file no tu ghi ra thi FTP khong nhin thay, nen khong sua tay duoc.
     * Loader chay ngoai sandbox nen giu ho o /data/PSVIETHOA/config.ini,
     * dung canh thu muc cheat. Dich vu chua len kip thi roi xuong doc dia
     * nhu cu, khong mat gi. */
    /* KHONG BAO GIO tu ghi de config that luc khoi dong (bug 2026-11-22: nap
     * chong ELF -> dich vu chua tra loi kip -> roi xuong nhanh "khong thay
     * file" -> config_save(mac dinh) -> CFGPUT de mat config cua nguoi dung).
     * Chi tao file mac dinh khi dich vu KHANG DINH la chua co file (#NOFILE).
     * Dich vu im lang thi thu lai ~6 s; van im thi dung mac dinh trong bo nho,
     * khong ghi gi ra dia. */
    {
        static char net_buf[8192];
        for (int attempt = 0; attempt < 24; attempt++) {
            net_buf[0] = '\0';
            long got = psvh_cheat_call("CFGGET\n", net_buf, sizeof(net_buf));
            if (got > 16 && strstr(net_buf, "[overlay]")) {
                config_parse_text(cfg, net_buf);
                LOG_INFO("Config doc tu dich vu loader (%ld byte)", got);
                return true;
            }
            if (got > 0 && !strncmp(net_buf, "#NOFILE", 7)) {
                LOG_INFO("Chua co config.ini, tao file mac dinh qua dich vu loader");
                config_save(cfg, path);
                return false;
            }
            usleep(250000);
        }
        LOG_WARN("Dich vu loader khong tra config; dung mac dinh, KHONG ghi de file");
    }

    long fd = __syscall(SYS_open, path, O_RDONLY, 0);
    const char* loaded_path = path;
    if (fd < 0) {
        /* Chuyen tiep tu cho cu: ai da chinh o /data/overlay/config.ini thi
         * van giu nguyen thiet lap, lan luu dau tien se ghi sang cho moi. */
        fd = __syscall(SYS_open, PSVH_CONFIG_PATH_OLD, O_RDONLY, 0);
        if (fd >= 0) {
            loaded_path = PSVH_CONFIG_PATH_OLD;
        }
    }
    if (fd < 0) {
        fd = __syscall(SYS_open, "/data/ps5_overlay.ini", O_RDONLY, 0);
        if (fd >= 0) {
            loaded_path = "/data/ps5_overlay.ini";
        }
    }
    if (fd < 0) {
        fd = __syscall(SYS_open, "/user/data/overlay/config.ini", O_RDONLY, 0);
        if (fd >= 0) {
            loaded_path = "/user/data/overlay/config.ini";
        }
    }
    if (fd < 0) {
        /* Day la /data trong sandbox cua SceShellUI, khong phai file that:
         * khong thay file o day khong co nghia la nguoi dung chua co config,
         * nen tuyet doi khong config_save() (no se CFGPUT de file that). */
        LOG_INFO("Khong doc duoc config; dung mac dinh trong bo nho");
        return false;
    }

    char buf[4096];
    memset(buf, 0, sizeof(buf));
    long n = __syscall(SYS_read, fd, buf, sizeof(buf) - 1);
    __syscall(SYS_close, fd);

    if (n <= 0) return false;
    buf[n] = '\0';

    config_parse_text(cfg, buf);
    LOG_INFO("Config loaded successfully from %s", loaded_path);
    return true;
}

bool config_save(const OverlayConfig* cfg, const char* path) {
    if (!cfg || !path) return false;

    // Ensure all target directories exist
    __syscall(SYS_mkdir, "/data", 0777);
    __syscall(SYS_mkdir, "/data/PSVIETHOA", 0777);
    __syscall(SYS_chmod, "/data/PSVIETHOA", 0777);
    __syscall(SYS_mkdir, "/data/overlay", 0777);
    __syscall(SYS_chmod, "/data/overlay", 0777);
    __syscall(SYS_mkdir, "/user/data", 0777);
    __syscall(SYS_mkdir, "/user/data/overlay", 0777);
    __syscall(SYS_chmod, "/user/data/overlay", 0777);

    char buf[3072];
    int len = 0;
    len += snprintf(buf + len, sizeof(buf) - len,
        "[overlay]\n"
        "enabled = %s\n"
        "pos_v = %s\n"
        "pos_h = %s\n"
        "offset_x = %.0f\n"
        "offset_y = %.0f\n"
        "font_size = %d\n"
        "bar_height = %.0f\n"
        "layout = %s\n"
        "hud_font = %s\n"
        "fan_auto = %s\n"
        "fan_target = %d\n"
        "cheat_menu = %s\n"
        "cheat_combo = %s\n"
        "cheat_hold_ms = %d\n"
        "edit_combo = %s\n"
        "edit_hold_ms = %d\n"
        "language = %s\n"
        "bg_visible = %s\n"
        "bg_color = %s\n"
        "bg_opacity = %.2f\n"
        "port = %d\n\n"
        "[metrics]\n"
        "order = ",
        cfg->enabled ? "true" : "false",
        cfg->position_vertical == 1 ? "bottom" : "top",
        cfg->position_horizontal == 1 ? "center" : (cfg->position_horizontal == 2 ? "right" : "left"),
        cfg->offset_x,
        cfg->offset_y,
        cfg->font_size,
        cfg->bar_height,
        k_layouts[cfg->hud_layout],
        k_fonts[cfg->hud_font],
        cfg->fan_auto ? "true" : "false",
        cfg->fan_target,
        cfg->cheat_menu_enabled ? "true" : "false",
        cfg->cheat_combo,
        cfg->cheat_hold_ms,
        cfg->edit_combo,
        cfg->edit_hold_ms,
        cfg->language[0] ? cfg->language : "auto",
        cfg->bg_visible ? "true" : "false",
        cfg->bg_hex_color,
        cfg->bg_opacity,
        cfg->web_port
    );

    for (int i = 0; i < METRIC_COUNT; i++) {
        MetricType mt = (MetricType)cfg->order[i];
        if (mt < 0 || mt >= METRIC_COUNT) continue;
        len += snprintf(buf + len, sizeof(buf) - len, "%s%s", (i > 0) ? "," : "", metric_type_to_str(mt));
    }
    len += snprintf(buf + len, sizeof(buf) - len, "\n\n");

    for (int i = 0; i < METRIC_COUNT; i++) {
        MetricType mt = (MetricType)i;
        len += snprintf(buf + len, sizeof(buf) - len,
            "[%s]\n"
            "enabled = %s\n"
            "color = %s\n"
            "value_color = %s\n"
            "value_auto = %s\n\n",
            metric_type_to_str(mt),
            cfg->metrics[mt].enabled ? "true" : "false",
            cfg->metrics[mt].hex_color,
            cfg->metrics[mt].val_hex,
            cfg->metrics[mt].val_auto ? "true" : "false"
        );
    }

    long fd = __syscall(SYS_open, path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0) {
        __syscall(SYS_write, fd, buf, len);
        __syscall(SYS_fsync, fd);
        __syscall(SYS_close, fd);
        LOG_INFO("Config saved successfully to %s", path);
    } else {
        LOG_ERROR("Failed to open %s for writing (fd=%ld)", path, fd);
    }

    bool confirmed = false;
    /* Gui sang dich vu trong loader de no ghi ra /data/PSVIETHOA/config.ini.
     * Day la cho DUY NHAT sua tay duoc: /data ma payload thay khong phai
     * /data that, file no tu ghi thi FTP khong nhin thay. */
    {
        static char req[4096];
        int hlen = snprintf(req, sizeof(req), "CFGPUT %d\n", len);
        if (hlen > 0 && (size_t)(hlen + len + 1) < sizeof(req)) {
            memcpy(req + hlen, buf, (size_t)len);
            req[hlen + len] = '\0';
            char ack[64] = {0};
            if (psvh_cheat_call(req, ack, sizeof(ack)) > 0 && !strncmp(ack, "OK", 2)) {
                confirmed = true;
                LOG_INFO("Config da luu ra /data/PSVIETHOA/config.ini");
            } else {
                LOG_WARN("Khong gui duoc config sang dich vu loader");
            }
        }
    }

    // Mirror to /data/ps5_overlay.ini as a guaranteed root fallback
    if (strcmp(path, "/data/ps5_overlay.ini") != 0) {
        long mfd = __syscall(SYS_open, "/data/ps5_overlay.ini", O_WRONLY | O_CREAT | O_TRUNC, 0666);
        if (mfd >= 0) {
            __syscall(SYS_write, mfd, buf, len);
            __syscall(SYS_fsync, mfd);
            __syscall(SYS_close, mfd);
            LOG_INFO("Config mirror backup saved to /data/ps5_overlay.ini");
        }
    }

    return confirmed;
}
