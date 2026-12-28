#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include "../overlay/payload/psvh_hud.hpp"
#include "../overlay/payload/config.cpp"

PayloadBootstrapArgs g_bargs = {};
extern "C" void overlay_log(const char*, const char*, ...) {}
extern "C" long __syscall(long, ...) { return -1; } // no real config files
static char ini[4096];
static bool acknowledge = true;
long psvh_cheat_call(const char* cmd, char* out, unsigned n, int) {
    assert(!strncmp(cmd, "CFGPUT ", 7));
    const char* text = strchr(cmd, '\n') + 1;
    assert(strlen(text) < sizeof(ini));
    strcpy(ini, text);
    return snprintf(out, n, "%s", acknowledge ? "OK" : "ERR");
}

static void check_geometry(OverlayConfig c) {
    for (int i = 0; i < METRIC_COUNT; ++i) c.metrics[i].enabled = true;
    int cases = 0;
    for (int mode = 0; mode < HUD_LAYOUTS; ++mode)
    for (int pos = 0; pos < 6; ++pos)
    for (int fs = 10; fs <= 48; ++fs)
    for (int edge = 0; edge < 4; ++edge) {
        c.hud_layout = mode;
        c.position_vertical = pos / 3;
        c.position_horizontal = pos % 3;
        c.font_size = fs;
        c.bar_height = edge & 1 ? 80 : 20;
        c.offset_x = edge & 2 ? 400 : 0;
        c.offset_y = edge & 2 ? 200 : 0;
        auto p = hud::arrange(c);
        assert(p.count == (mode == HUD_FPS ? 1 : METRIC_COUNT));
        if (mode == HUD_EDGE) {
            assert(p.row_height < fs * 1.29f);
            assert(c.position_vertical ? p.y + p.h > 1079.9 : p.y == 0);
            if (c.position_horizontal == 0) assert(p.x == hud::edge_pad);
            if (c.position_horizontal == 2) assert(p.x + p.w + hud::edge_pad > 1919.9);
        } else assert(p.row_height >= c.bar_height);
        for (int i = 0; i < p.count; ++i) {
            const auto& a = p.items[i];
            assert(a.x >= -0.01 && a.x + a.title + a.value <= 1920.01);
            assert(a.y >= -0.01 && a.y + fs*1.28 <= 1080.01);
            if (!i) continue;
            const auto& prev = p.items[i-1];
            if (a.row == prev.row) assert(a.x > prev.x + prev.title + prev.value);
            else assert(a.y >= prev.y + fs*1.28 - 0.01);
        }
        ++cases;
    }
    printf("PASS %d HUD layout cases, six anchors and sizes 10..48\n", cases);
}

int main() {
    config_set_defaults(&g_config);
    config_init_snapshot();
    check_geometry(g_config);
    auto c = g_config;
    assert(hud::arrange(c).count == 4 && !c.fan_auto);
    const auto edge = hud::arrange(c);
    assert(c.hud_layout == HUD_EDGE && edge.y == 0 && edge.h < c.font_size * 1.29f);
    assert(edge.x * 2 + edge.w > 1919.99 && edge.x * 2 + edge.w < 1920.01);
    assert(edge.items[0].type == METRIC_FPS && edge.items[3].type == METRIC_FAN);
    c.enabled = false;
    assert(!hud::arrange(c).count);
    c.enabled = true;
    c.metrics[METRIC_FPS].enabled = false;
    c.hud_layout = HUD_FPS;
    c.hud_font = FONT_DIGITAL;
    c.fan_auto = true;
    c.fan_target = 74;
    assert(hud::arrange(c).count == 1 && hud::arrange(c).items[0].type == METRIC_FPS);
    assert(config_commit(c) == CONFIG_SAVED && config_commit(c) == CONFIG_CONFLICT);
    bool rebuild = false;
    assert(config_refresh(&rebuild) && rebuild && !config_refresh());
    assert(g_config.revision == 2 && g_config.fan_target == 74);
    OverlayConfig restored;
    config_set_defaults(&restored);
    config_parse_text(&restored, ini);
    assert(restored.hud_layout == HUD_FPS && restored.hud_font == FONT_DIGITAL);
    assert(restored.fan_auto && restored.fan_target == 74 && !restored.metrics[METRIC_FPS].enabled);
    char legacy[] = "[overlay]\nlayout = doc\nfan_target = 99\nhud_font = invalid\n[ram]\nenabled = yes\n";
    config_parse_text(&restored, legacy);
    assert(restored.hud_layout == HUD_VERTICAL && restored.hud_font == FONT_DIGITAL);
    assert(restored.metrics[METRIC_RAM].enabled && restored.fan_target == 74);
    acknowledge = false;
    c = g_config;
    c.fan_target = 68;
    assert(config_commit(c) == CONFIG_TEMPORARY);
    assert(config_refresh(&rebuild) && !rebuild && g_config.revision == 3 && g_config.fan_target == 68);
    hud::FrameCounter f = {};
    assert(!f.sample(1, 1000000000));
    assert(f.sample(31, 1500000000) == 60);
    assert(f.sample(91, 2000000000) == 120);
    assert(!f.sample(91, 2500000000)); // paused
    assert(!f.sample(5, 3000000000));  // reset
    assert(!f.sample(300, 3500000000)); // implausible
    assert(!f.sample(600, 8500000000)); // scene gap
    assert(f.sample(615, 9000000000) == 30);
    assert(!f.sample(615, 1000)); // clock reset
    assert(hud::fresh(97, 100) && !hud::fresh(96, 100) && !hud::fresh(102, 100));
    assert(hud::read_text(" 59.94\n") > 59.93f);
    assert(!hud::read_text("59.9.4") && !hud::read_text("-1") && !hud::read_text("246"));
    unsigned char raw[32] = {};
    uint32_t magic = 0x4F465053u;
    float fps = 120;
    memcpy(raw, &magic, 4);
    memcpy(raw+16, &fps, 4);
    assert(!hud::read_sample(raw, 32));
    raw[12] = 1;
    assert(!hud::read_sample(raw, 31) && hud::read_sample(raw, 32) == 120);
    assert(hud::digits("120") == (6u | 91u<<7 | 63u<<14));
    assert(hud::digits("--") == (64u | 64u<<7));
    hud::Value v{};
    assert(v.changed("60"));
    v.remember("60");
    assert(!v.changed("60") && v.changed("30"));
    puts("PASS FPS sources, digital digits, cache, INI round trip and stale edit conflict");
}
