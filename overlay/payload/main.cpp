#include "mono_runtime.hpp"
#include "../common/log.h"
#include "../common/bootstrap.h"
#include "config.hpp"
#include "psvh_cheat_menu.hpp"
#include "psvh_tm_overlay.hpp"
#include "psvh_pad.hpp"
#include "web_server.hpp"
#include "psvh_fan.hpp"
#include "psvh_hud.hpp"
#include "psvh_ui.hpp"

/* PSVIETHOA: nhiet do vua doc, cho trang web lay qua /api/telemetry.
 * Chi la hai so nguyen ghi/doc nguyen tu tren x86 nen khong can khoa. */
volatile int g_psvh_cpu_temp = 0;
volatile int g_psvh_soc_temp = 0;
volatile int g_psvh_fan_pct = -1;   /* % quat that, -1 = khong doc duoc */
char g_psvh_live_ip[24] = "127.0.0.1";

/* PSVIETHOA: so lieu THO cua tung mien bo nho, de soi qua /api/telemetry.
 * Phai doc tu TRONG SceShellUI moi dung — payload chay rieng mot tien trinh
 * thi get_page_table_stats cho con so khac han. */
char g_psvh_model[64] = "(chua doc duoc)";
volatile int g_psvh_ram_gb = 0;
volatile unsigned long long g_psvh_physmem = 0;
volatile int g_psvh_mem_used[2][3] = {{0, 0, 0}, {0, 0, 0}};
volatile int g_psvh_mem_total[2][3] = {{0, 0, 0}, {0, 0, 0}};
#include <unistd.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>

#include "telemetry.h"

/* Can cho cach do tai CPU toan may o sample_cpu_load() */
#include <sys/types.h>
#include <sys/sysctl.h>
#include <sys/user.h>
#include <sys/stat.h>
#include <dlfcn.h>

extern "C" {
    int (*sceKernelMprotect)(void *addr, size_t len, int prot) = nullptr;
    int (*sceKernelGetSocSensorTemperature)(int sensorId, int* soctime) = nullptr;
    int (*get_page_table_stats)(int vm, int type, int* total, int* free) = nullptr;
    int (*sceKernelGetCpuUsage)(void* out, int32_t* size) = nullptr;
    int (*sceKernelGetThreadName)(uint32_t id, char* out) = nullptr;
    int (*sceKernelGetCpuTemperature)(int* cputemp) = nullptr;
    /* PSVIETHOA: de phan biet PS5 Pro (18 GB) voi ban thuong (16 GB). */
    int (*sceKernelGetHwModelName)(char* out) = nullptr;
    int (*sceKernelClockGettime)(int clockId, void* tp) = nullptr;
    int (*sceKernelGetCurrentFanDuty)(uint16_t* duty, uint64_t* chassis) = nullptr;
    int (*sceNetCtlGetInfo)(int code, void* info) = nullptr;
    int (*sys_ioctl)(int fd, unsigned long req, ...) = nullptr;
    int (*sceKernelGetSocClock)(uint32_t* out_raw_domains) = nullptr;
    int (*sceKernelGetSocPowerConsumption)(void* out_raw) = nullptr;
    int (*sceKernelGetCpuCoreClock)(int* out_mhz_per_core) = nullptr;
    long (*sceKernelGetCpuFrequency)(void) = nullptr;
}

__attribute__((section(".data"))) PayloadBootstrapArgs g_bargs = {0};
bool has_hv_bypass = false;

static bool resolve_telemetry_symbols(pid_t pid, int libkernelsys, uintptr_t libkernelsys_mb) {
    LOG_INFO("Resolving telemetry symbols...");
    if (g_bargs.sceKernelGetCpuTemperature) {
        *(void**)&sceKernelGetCpuTemperature = (void*)g_bargs.sceKernelGetCpuTemperature;
    } else if (libkernelsys > 0) {
        *(void**)&sceKernelGetCpuTemperature = resolve_symbol(libkernelsys, libkernelsys_mb, "sceKernelGetCpuTemperature");
    }

    if (g_bargs.sceKernelGetSocSensorTemperature) {
        *(void**)&sceKernelGetSocSensorTemperature = (void*)g_bargs.sceKernelGetSocSensorTemperature;
    } else if (libkernelsys > 0) {
        *(void**)&sceKernelGetSocSensorTemperature = resolve_symbol(libkernelsys, libkernelsys_mb, "sceKernelGetSocSensorTemperature");
    }

    if (g_bargs.get_page_table_stats) {
        *(void**)&get_page_table_stats = (void*)g_bargs.get_page_table_stats;
    } else if (libkernelsys > 0) {
        *(void**)&get_page_table_stats = resolve_symbol(libkernelsys, libkernelsys_mb, "get_page_table_stats");
    }

    if (g_bargs.sceKernelGetCpuUsage) {
        *(void**)&sceKernelGetCpuUsage = (void*)g_bargs.sceKernelGetCpuUsage;
    } else if (libkernelsys > 0) {
        *(void**)&sceKernelGetCpuUsage = resolve_symbol(libkernelsys, libkernelsys_mb, "sceKernelGetCpuUsage");
    }

    if (g_bargs.sceKernelGetThreadName) {
        *(void**)&sceKernelGetThreadName = (void*)g_bargs.sceKernelGetThreadName;
    } else if (libkernelsys > 0) {
        *(void**)&sceKernelGetThreadName = resolve_symbol(libkernelsys, libkernelsys_mb, "sceKernelGetThreadName");
    }

    if (g_bargs.sceKernelClockGettime) {
        *(void**)&sceKernelClockGettime = (void*)g_bargs.sceKernelClockGettime;
    } else if (libkernelsys > 0) {
        *(void**)&sceKernelClockGettime = resolve_symbol(libkernelsys, libkernelsys_mb, "sceKernelClockGettime");
    }

    if (g_bargs.sceKernelGetCurrentFanDuty) {
        *(void**)&sceKernelGetCurrentFanDuty = (void*)g_bargs.sceKernelGetCurrentFanDuty;
    } else if (libkernelsys > 0) {
        *(void**)&sceKernelGetCurrentFanDuty = resolve_symbol(libkernelsys, libkernelsys_mb, "sceKernelGetCurrentFanDuty");
    }

    if (g_bargs.sceNetCtlGetInfo) {
        *(void**)&sceNetCtlGetInfo = (void*)g_bargs.sceNetCtlGetInfo;
    } else {
        uintptr_t libnetctl_mb = 0;
        int libnetctl = get_module_handle(pid, "libSceNetCtl.sprx", &libnetctl_mb);
        if (libnetctl > 0) {
            *(void**)&sceNetCtlGetInfo = resolve_symbol(libnetctl, libnetctl_mb, "sceNetCtlGetInfo");
        }
    }

    if (libkernelsys > 0) {
        *(void**)&sys_ioctl = resolve_symbol(libkernelsys, libkernelsys_mb, "ioctl");
        if (!sys_ioctl) {
            *(void**)&sys_ioctl = resolve_symbol(libkernelsys, libkernelsys_mb, "_ioctl");
        }
    }

    if (g_bargs.sceKernelGetSocClock) {
        *(void**)&sceKernelGetSocClock = (void*)g_bargs.sceKernelGetSocClock;
    } else if (libkernelsys > 0) {
        *(void**)&sceKernelGetSocClock = resolve_symbol(libkernelsys, libkernelsys_mb, "sceKernelGetSocClock");
    }

    if (g_bargs.sceKernelGetSocPowerConsumption) {
        *(void**)&sceKernelGetSocPowerConsumption = (void*)g_bargs.sceKernelGetSocPowerConsumption;
    } else if (libkernelsys > 0) {
        *(void**)&sceKernelGetSocPowerConsumption = resolve_symbol(libkernelsys, libkernelsys_mb, "sceKernelGetSocPowerConsumption");
    }

    if (g_bargs.sceKernelGetCpuCoreClock) {
        *(void**)&sceKernelGetCpuCoreClock = (void*)g_bargs.sceKernelGetCpuCoreClock;
    } else if (libkernelsys > 0) {
        *(void**)&sceKernelGetCpuCoreClock = resolve_symbol(libkernelsys, libkernelsys_mb, "sceKernelGetCpuCoreClock");
    }

    /* Ham nay khong chac nam o libkernel_sys — thu ca libkernel. */
    if (!sceKernelGetHwModelName && g_bargs.libkernel_handle) {
        *(void**)&sceKernelGetHwModelName =
            resolve_symbol((int)g_bargs.libkernel_handle,
                           (uintptr_t)g_bargs.libkernel_mapbase,
                           "sceKernelGetHwModelName");
    }
    if (!sceKernelGetHwModelName && libkernelsys > 0) {
        *(void**)&sceKernelGetHwModelName =
            resolve_symbol(libkernelsys, libkernelsys_mb, "sceKernelGetHwModelName");
    }

    if (g_bargs.sceKernelGetCpuFrequency) {
        *(void**)&sceKernelGetCpuFrequency = (void*)g_bargs.sceKernelGetCpuFrequency;
    } else if (libkernelsys > 0) {
        *(void**)&sceKernelGetCpuFrequency = resolve_symbol(libkernelsys, libkernelsys_mb, "sceKernelGetCpuFrequency");
    }

    LOG_INFO("Telemetry resolved: cpu_temp=%p, soc_temp=%p, pt_stats=%p, fan=%p, ioctl=%p, soc_clk=%p, soc_pwr=%p, cpu_clk=%p, cpu_freq=%p",
             (void*)sceKernelGetCpuTemperature, (void*)sceKernelGetSocSensorTemperature,
             (void*)get_page_table_stats, (void*)sceKernelGetCurrentFanDuty, (void*)sys_ioctl,
             (void*)sceKernelGetSocClock, (void*)sceKernelGetSocPowerConsumption,
             (void*)sceKernelGetCpuCoreClock, (void*)sceKernelGetCpuFrequency);

    return true;
}


/* PSVIETHOA: chon dung mien bo nho dang duoc dung.
 *
 * `get_page_table_stats(vm, type, &total, &free)` co nhieu MIEN. Do tren
 * may that luc mot game PS4 (che do tuong thich) dang chay:
 *
 *     vm=0 type=1  tong 9216  dung 5096 MB   <- game PS4 nam o day
 *     vm=0 type=2  tong 9216  dung  336 MB
 *     vm=1 type=1  tong 6144  dung 1818 MB
 *     vm=1 type=2  tong 10240 dung    3 MB
 *
 * Ban goc hoi cung vm=1, nen game PS4 ra VRAM 0.0 GB va RAM thieu mot nua.
 * Game PS5 thi vm=1 moi la mien dung. Khong co co nao bao "dang chay game
 * PS4 hay PS5", nen lay mien nao DANG DUNG NHIEU HON — tu dung cho ca hai.
 */
extern volatile int g_psvh_mem_used[2][3];
extern volatile int g_psvh_mem_total[2][3];


/* PSVIETHOA: tong RAM tuy doi may.
 *
 * PS5 Pro co 18 GB (16 GB GDDR6 + 2 GB DDR5), ban thuong va ban slim co
 * 16 GB. Ban goc ghi cung "/16 GB" nen tren Pro la sai.
 *
 * Khong lay tu get_page_table_stats duoc: ham do tra ve tung MIEN rieng
 * (do that tren may Pro: mien 0 = 9216 MB, mien 1 = 6144 MB), khong phai
 * tong RAM cua may. Nen suy tu ten may: CFI-7xxx la Pro.
 * Vi du chuoi that doc duoc tren may nay: "CFI-7000 B01".
 */
static int psvh_total_ram_gb(void) {
    static int cached = 0;
    if (cached) return cached;
    cached = 16;
    extern char g_psvh_model[64];
    extern volatile int g_psvh_ram_gb;

    /* Da loai 3 huong, ghi lai de khong ai thu lai:
     *   - resolve_symbol(libkernel*, "sceKernelGetHwModelName") -> nullptr
     *   - sysctl hw.physmem / hw.realmem / hw.memsize          -> errno 2
     *   - sceKernelIsTrinityMode()  -> tra ve 0 NGAY TREN MAY PRO
     *     (do la co cua tien trinh, khong phai co phan cung), IsNeoMode cung 0
     *
     * Con lai hai duong deu da thu chay tren may Pro CFI-7000:
     *   1. dlopen("libkernel.sprx") + dlsym -> sceKernelGetHwModelName()
     *      tra ve "CFI-7000 B01".
     *   2. sysctl "hw.model" -> "100-000000735", ma linh kien APU.
     *
     * Uu tien (1) vi ten may ro rang; (2) de du phong neu tien trinh bi
     * tiem khong dlopen duoc. */
    void* handle = dlopen("libkernel.sprx", 2 /* RTLD_NOW */);
    if (handle) {
        int (*get_model)(char*) = (int (*)(char*))dlsym(handle, "sceKernelGetHwModelName");
        if (get_model) {
            char model[256];
            memset(model, 0, sizeof(model));
            if (get_model(model) == 0 && model[0]) {
                snprintf(g_psvh_model, sizeof(g_psvh_model), "%s", model);
                const char* c = strstr(model, "CFI-");
                if (c && c[4] == '7') cached = 18;   /* CFI-7xxx = Pro */
                g_psvh_ram_gb = cached;
                return cached;
            }
        }
    }

    /* Du phong: ma APU. Chi nhan dien bang danh sach da do tan tay — may nao
     * khong co trong danh sach thi coi la ban thuong 16 GB, tha bao thieu
     * con hon bao bua. */
    char hw[80];
    size_t size = sizeof(hw);
    memset(hw, 0, sizeof(hw));
    int mib_ok = sysctlbyname("hw.model", hw, &size, (void*)0, 0) == 0;
    if (mib_ok && hw[0]) {
        snprintf(g_psvh_model, sizeof(g_psvh_model), "APU %s", hw);
        if (strstr(hw, "100-000000735")) cached = 18;   /* PS5 Pro */
    }
    g_psvh_ram_gb = cached;
    return cached;
}

static bool read_memory_domain(int type, int* total_out, int* used_out) {
    if (!get_page_table_stats) return false;
    int best_total = 0, best_used = -1;
    for (int vm = 0; vm <= 1; ++vm) {
        int total = 0, freemb = 0;
        if (get_page_table_stats(vm, type, &total, &freemb) != 0) continue;
        if (total <= 0) continue;
        int used = total - freemb;
        if (type >= 1 && type <= 2) {
            g_psvh_mem_total[vm][type] = total;
            g_psvh_mem_used[vm][type] = used;
        }
        if (used > best_used) { best_used = used; best_total = total; }
    }
    if (best_used < 0) return false;
    *total_out = best_total;
    *used_out = best_used;
    return true;
}

struct OverlayHudContext {
    MonoObject* hud_root = nullptr;
    MonoObject* bg_panel = nullptr;
    MonoObject* title_cells[METRIC_COUNT] = {nullptr};
    MonoObject* metric_cells[METRIC_COUNT] = {nullptr};
    MonoObject* metric_val_labels[METRIC_COUNT] = {nullptr};
    MonoObject* segments[21] = {};
    unsigned mask = 0;
    hud::Value cache[METRIC_COUNT] = {};
    bool hidden = false;
};

static MonoObject* create_hud_cell(MonoDomain* domain, MonoClass* panel_class,
                                   MonoObject* root, const char* name,
                                   float x, float y, float w, float h) {
    MonoObject* cell = mono_object_new(domain, panel_class);
    if (!cell) return nullptr;
    mono_runtime_object_init(cell);

    float safe_w = (w < 200.0f) ? 200.0f : w;
    Set_Property(panel_class, cell, "Name", mono_string_new(domain, name));
    Set_Property(panel_class, cell, "X", x);
    Set_Property(panel_class, cell, "Y", y);
    Set_Property(panel_class, cell, "Width", safe_w);
    Set_Property(panel_class, cell, "Height", h);
    Set_Property(panel_class, cell, "BackgroundVisibility", false);
    Widget_Append_Child(root, cell);
    return cell;
}

static MonoObject* create_hud_label(MonoDomain* domain, MonoClass* label_class,
                                    MonoObject* parent, const char* name,
                                    float x, float y, float w, float h,
                                    const char* text, MonoObject* font,
                                    float r, float g, float b, float a = 1.0f) {
    MonoObject* label = mono_object_new(domain, label_class);
    if (!label) return nullptr;
    mono_runtime_object_init(label);

    float safe_w = (w < 200.0f) ? 200.0f : w;
    Set_Property(label_class, label, "Name", mono_string_new(domain, name));
    Set_Property(label_class, label, "PositionType", 1);
    Set_Property(label_class, label, "MarginLeft", x);
    Set_Property(label_class, label, "MarginTop", y);
    Set_Property(label_class, label, "Width", safe_w);
    Set_Property(label_class, label, "Height", h);
    Set_Property(label_class, label, "Text", mono_string_new(domain, text));
    if (font) {
        Set_Property_Invoke(label_class, label, "Font", font);
    }
    Set_Property(label_class, label, "HorizontalAlignment", 0);
    Set_Property(label_class, label, "VerticalAlignment", 0);
    Set_Property(label_class, label, "FitWidthToText", false);
    Set_Property(label_class, label, "FitHeightToText", true);
    Set_Property(label_class, label, "NumberOfLines", 1);
    Set_Property(label_class, label, "EnableThemedTextShadow", true);

    MonoObject* text_color = CreateUIColor(r, g, b, a);
    if (text_color) {
        Set_Property_Invoke(label_class, label, "TextColor", text_color);
    }

    Widget_Append_Child(parent, label);
    return label;
}

// Level zero is the configured value color, also used when a sensor is unavailable.
struct LevelColor { float r, g, b; };
static const LevelColor k_level_colors[] = {
    {0.486f, 0.933f, 0.804f}, {1.0f, 0.820f, 0.494f},
    {1.0f, 0.592f, 0.267f}, {1.0f, 0.337f, 0.337f}
};

static void set_value(OverlayHudContext& ctx, MetricType mt, MonoClass* lc,
                      const char* text, float reading = -1) {
    if (!ctx.metric_val_labels[mt]) return;
    const bool temp = mt != METRIC_CPU_LOAD;
    const int level = reading < 0 ? 0 : reading < (temp ? 60 : 40) ? 1 :
                      reading < 70 ? 2 : reading < (temp ? 80 : 90) ? 3 : 4;
    const bool recolor = g_config.metrics[mt].val_auto && level != ctx.cache[mt].level;
    if (!recolor && !ctx.cache[mt].changed(text)) return;
    struct { char text[32]; } copy;
    snprintf(copy.text, sizeof(copy.text), "%s", text);
    psvh_ui_later([ctx = &ctx, mt, lc, copy, level, recolor] {
        auto& cached = ctx->cache[mt];
        auto* label = ctx->metric_val_labels[mt];
        if (cached.changed(copy.text)) {
            auto* str = mono_string_new(Root_Domain, copy.text);
            if (!str) return;
            Set_Property(lc, label, "Text", str);
            cached.remember(copy.text);
        }
        if (!recolor) return;
        const auto& m = g_config.metrics[mt];
        const LevelColor color = level ? k_level_colors[level - 1] : LevelColor{m.vr, m.vg, m.vb};
        if (auto* c = CreateUIColor(color.r, color.g, color.b, 1.0f)) {
            Set_Property_Invoke(lc, label, "TextColor", c);
            cached.level = level;
        }
    });
}

static void set_digits(OverlayHudContext& ctx, MonoClass* pc, const char* text) {
    const unsigned bits = hud::digits(text);
    const unsigned changed = bits ^ ctx.mask;
    if (!changed) return;
    psvh_ui_later([ctx = &ctx, pc, bits, changed] {
        for (int i = 0; i < 21; ++i) {
            if ((changed & (1u << i)) && ctx->segments[i])
                Set_Property(pc, ctx->segments[i], "BackgroundVisibility", (bits & (1u << i)) != 0);
        }
        ctx->mask = bits;
    });
}

static void destroy_hud(MonoObject* root_widget, OverlayHudContext* ctx, MonoClass* widget_class) {
    (void)root_widget;
    if (!ctx) return;
    MonoMethod* remove_from_parent = widget_class ? mono_class_get_method_from_name(widget_class, "RemoveFromParent", 0) : nullptr;
    if (!remove_from_parent) {
        LOG_WARN("Widget.RemoveFromParent method not found!");
        return;
    }

    /* Single atomic RemoveFromParent on hud_root instead of 36 concurrent
     * mutations on live root_widget.m_children (prevents SceShellUI race crash). */
    MonoObject* exc = nullptr;
    if (ctx->hud_root) {
        mono_runtime_invoke(remove_from_parent, ctx->hud_root, nullptr, &exc);
        ctx->hud_root = nullptr;
    }
    *ctx = OverlayHudContext{};
}

static MonoObject* hud_rect(MonoDomain* domain, MonoClass* pc, MonoObject* parent,
                            const char* name, float x, float y, float w, float h,
                            float r, float g, float b, float a, bool visible) {
    auto* panel = mono_object_new(domain, pc);
    if (!panel) return nullptr;
    mono_runtime_object_init(panel);
    Set_Property(pc, panel, "Name", mono_string_new(domain, name));
    Set_Property(pc, panel, "X", x);
    Set_Property(pc, panel, "Y", y);
    Set_Property(pc, panel, "Width", w);
    Set_Property(pc, panel, "Height", h);
    if (auto* color = CreateUIColor(r, g, b, a))
        Set_Property_Invoke(pc, panel, "BackgroundColor", color);
    Set_Property(pc, panel, "BackgroundOpacity", 1.0f);
    Set_Property(pc, panel, "BackgroundStyle", 1);
    Set_Property(pc, panel, "BackgroundVisibility", visible);
    Widget_Append_Child(parent, panel);
    return panel;
}

static void build_hud(MonoDomain* domain, MonoClass* pc, MonoClass* lc,
                      MonoObject* root, OverlayHudContext* ctx) {
    *ctx = OverlayHudContext{};
    const auto& c = g_config;
    auto p = hud::arrange(c);
    if (!p.count || !domain || !root || !pc || !lc) return;

    // Assemble off-screen and attach the whole HUD in a single operation.
    auto* panel = mono_object_new(domain, pc);
    if (!panel) return;
    ctx->hud_root = panel;
    mono_runtime_object_init(panel);
    Set_Property(pc, panel, "Name", mono_string_new(domain, "id_psvh_hud_root"));
    Set_Property(pc, panel, "X", 0.0f);
    Set_Property(pc, panel, "Y", 0.0f);
    Set_Property(pc, panel, "Width", 1920.0f);
    Set_Property(pc, panel, "Height", 1080.0f);
    Set_Property(pc, panel, "BackgroundVisibility", false);

    const bool edge = c.hud_layout == HUD_EDGE;
    if (c.bg_visible && edge) {
        ctx->bg_panel = hud_rect(domain, pc, panel, "psvhHudBg", p.x - hud::edge_pad, p.y, p.w + 2 * hud::edge_pad, p.h,
            c.bg_r, c.bg_g, c.bg_b, c.bg_opacity, true);
    } else if (c.bg_visible) {
        float x = hud::maxf(0, p.x - 12), y = hud::maxf(0, p.y - 6);
        ctx->bg_panel = hud_rect(domain, pc, panel, "psvhHudBg", x, y,
            hud::limit(p.x + p.w + 12, 1920) - x, hud::limit(p.y + p.h + 6, 1080) - y,
            c.bg_r, c.bg_g, c.bg_b, c.bg_opacity, true);
    }
    const bool classic = c.hud_font == FONT_CLASSIC;
    auto* font = CreateUIFont(c.font_size, classic ? 1 : 0,
                             classic ? 900 : c.hud_font == FONT_REGULAR ? 0 : 2);
    const float fs = (float)c.font_size, h = fs * 1.28f;
    char name[48];
    for (int i = 0; i < p.count; ++i) {
        const auto& it = p.items[i];
        const auto mt = it.type;
        const auto& m = c.metrics[mt];
        const auto& def = hud::metrics[mt];
        if (edge && i && p.items[i - 1].row == it.row) {
            hud_rect(domain, pc, panel, "psvhHudDivider", it.x - fs * hud::gutter_em / 2,
                it.y + (h - fs * .72f) / 2, 1.0f, fs * .72f, 1, 1, 1, .43f, true);
        }
        const char* key = metric_type_to_str(mt);
        snprintf(name, sizeof(name), "id_%s_tcell", key);
        auto* title = create_hud_cell(domain, pc, panel, name, it.x, it.y, it.title, h);
        ctx->title_cells[mt] = title;
        if (title) {
            snprintf(name, sizeof(name), "id_%s_lbl", key);
            create_hud_label(domain, lc, title, name, 0, 0, it.title, h, def.name, font, m.r, m.g, m.b);
        }
        float vx = it.x + it.title;
        if (mt == METRIC_FPS && c.hud_font == FONT_DIGITAL) {
            // One fixed set of 3 x 7 bars. Only switch segments that changed.
            const float unit = fs * 0.085f;
            bool complete = true;
            for (int k = 0; k < 21; ++k) {
                const auto& seg = hud::segments[k % 7];
                snprintf(name, sizeof(name), "psvhDigit%d", k);
                ctx->segments[k] = hud_rect(domain, pc, panel, name,
                    vx + (8 * (k / 7) + seg.x) * unit, it.y + (h - 11 * unit) / 2 + seg.y * unit,
                    seg.w * unit, seg.h * unit, m.vr, m.vg, m.vb, 1, false);
                if (!ctx->segments[k]) complete = false;
            }
            if (complete) {
                set_digits(*ctx, pc, "--");
                continue;
            }
            ctx->segments[0] = nullptr; // Fall back to native text on allocation failure.
        }
        snprintf(name, sizeof(name), "id_%s_vcell", key);
        auto* value = create_hud_cell(domain, pc, panel, name, vx, it.y, it.value, h);
        ctx->metric_cells[mt] = value;
        if (value) {
            snprintf(name, sizeof(name), "id_%s_val", key);
            ctx->metric_val_labels[mt] = create_hud_label(domain, lc, value, name, 0, 0,
                it.value, h, def.placeholder, font, m.vr, m.vg, m.vb);
            ctx->cache[mt].remember(def.placeholder);
        }
    }
    Widget_Append_Child(root, panel);
}

struct OrbisKernelTimespec {
    int64_t tv_sec;
    int64_t tv_nsec;
};

struct Proc_Stats {
    int32_t lo_data;
    uint32_t td_tid;
    OrbisKernelTimespec user_cpu_usage_time;
    OrbisKernelTimespec system_cpu_usage_time;
};

struct thread_usages {
    OrbisKernelTimespec current_time;
    int Thread_Count;
    char padding0[0x4];
    Proc_Stats Threads[3072];
};

static float s_cpu_usage_pct = 0.0f;

static float sample_cpu_load(void) {
    /* Do tai CPU TOAN MAY, khong phai cua rieng SceShellUI.
     *
     * Cach cu dung sceKernelGetCpuUsage: goi tu trong SceShellUI thi ham do
     * CHI tra ve thread cua chinh tien trinh do, nen game chay o tien trinh
     * khac la LOAD ra 0%. `kern.cp_time` thi PS5 khong co (errno 2).
     *
     * Cach nay: sysctl KERN_PROC_PROC lay moi tien trinh, cong `ki_runtime`.
     * Do tren may that cho thay tong luon dung bang so CPU (16.03 loi tren
     * 16 CPU), va rieng tien trinh ten "idle" chiem phan nhan roi
     * (13.79 loi). Nen:
     *
     *     tai = (1 - d_idle / d_tong) x 100
     *
     * Lay ti le nen khong can biet so CPU, va khong bao gio vuot 100%.
     *
     * Luu y: phai nhay buoc bang `ki_structsize` o dau moi ban ghi, KHONG
     * dung sizeof(struct kinfo_proc) — kich thuoc trong header SDK (1088)
     * khong chac bang cai kernel tra ve, dung sai la doc ra rong het.
     */
    static unsigned char s_proc_buffer[320 * 1024];
    static unsigned long long s_prev_total = 0, s_prev_idle = 0;
    static bool s_have_prev = false;

    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0};
    size_t size = sizeof(s_proc_buffer);
    if (__syscall(202 /* SYS___sysctl */, mib, 4, s_proc_buffer, &size,
                  (void *)0, (size_t)0) != 0) {
        return s_cpu_usage_pct;
    }

    unsigned long long total = 0, idle = 0;
    size_t offset = 0;
    while (offset + sizeof(int) <= size) {
        const unsigned char *record = s_proc_buffer + offset;
        int structsize = 0;
        memcpy(&structsize, record, sizeof(structsize));
        if (structsize <= 0 || offset + (size_t)structsize > size) break;

        const struct kinfo_proc *proc = (const struct kinfo_proc *)record;
        unsigned long long runtime = (unsigned long long)proc->ki_runtime;
        total += runtime;
        if (strcmp(proc->ki_comm, "idle") == 0) idle += runtime;

        offset += (size_t)structsize;
    }

    if (total == 0) return s_cpu_usage_pct;

    if (!s_have_prev) {
        s_prev_total = total;
        s_prev_idle = idle;
        s_have_prev = true;
        return s_cpu_usage_pct;
    }

    unsigned long long d_total = total > s_prev_total ? total - s_prev_total : 0;
    unsigned long long d_idle = idle > s_prev_idle ? idle - s_prev_idle : 0;
    s_prev_total = total;
    s_prev_idle = idle;

    /* Khoang qua ngan thi ti le nhieu nhieu, giu lai gia tri cu. */
    if (d_total < 50000ULL) return s_cpu_usage_pct;
    if (d_idle > d_total) d_idle = d_total;

    double load = (1.0 - (double)d_idle / (double)d_total) * 100.0;
    if (load < 0.0) load = 0.0;
    if (load > 100.0) load = 100.0;
    s_cpu_usage_pct = (float)load;
    return s_cpu_usage_pct;
}

struct DceIoctlArg {
    uint64_t selector;
    uint64_t mask;
    uint64_t output;
    uint64_t reserved[3];
};

static int s_dce_fd = -1;
static hud::FrameCounter s_counter;
static int s_dce_retry = 0;
static int s_path = -1, s_probe = 0;
static int s_fps_now = 0, s_fps_source = 0;

static HudReadings s_readings = {0, 0, -1};
static bool s_readings_busy;
bool psvh_readings(HudReadings* out) {
    if (__atomic_test_and_set(&s_readings_busy, __ATOMIC_ACQUIRE)) return false;
    *out = s_readings;
    __atomic_clear(&s_readings_busy, __ATOMIC_RELEASE);
    return true;
}

static void publish_readings() {
    if (__atomic_test_and_set(&s_readings_busy, __ATOMIC_ACQUIRE)) return;
    s_readings = {g_psvh_cpu_temp, g_psvh_soc_temp, g_psvh_fan_pct,
                  psvh_fan_current_target(), psvh_fan_system_target(), g_config.fan_target,
                  s_fps_now, s_fps_source, psvh_fan_status(), g_config.fan_auto};
    __atomic_clear(&s_readings_busy, __ATOMIC_RELEASE);
}

static void reset_fps() {
    if (s_dce_fd >= 0) __syscall(6, s_dce_fd);
    s_dce_fd = -1;
    s_counter = {};
    s_path = -1;
    s_probe = s_dce_retry = s_fps_now = s_fps_source = 0;
}

static uint64_t sample_clock(int id) {
    OrbisKernelTimespec ts = {};
    if (!sceKernelClockGettime || sceKernelClockGettime(id, &ts) != 0) {
        if (__syscall(232 /* clock_gettime */, id, &ts) != 0) return 0;
    }
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static bool s_dce_logged_ioctl = false;

static float sample_dce_hardware_fps(void) {
    if (!ptr_syscall) return 0.0f;
    if (s_dce_retry > 0) { --s_dce_retry; return 0; }
    if (s_dce_fd < 0) {
        s_dce_fd = (int)__syscall(5 /* SYS_open */, "/dev/dce", 2 /* O_RDWR */, 0);
        if (s_dce_fd < 0) {
            s_dce_fd = (int)__syscall(5 /* SYS_open */, "/dev/dce", 0 /* O_RDONLY */, 0);
        }
    }
    if (s_dce_fd >= 0) {
        uint8_t out[0x60];
        memset(out, 0, sizeof(out));

        DceIoctlArg arg;
        memset(&arg, 0, sizeof(arg));
        arg.selector = 0x10000000AULL;
        arg.mask = 0x8000000000ULL;
        arg.output = (uint64_t)out;

        int rc = -1;
        if (sys_ioctl) {
            rc = sys_ioctl(s_dce_fd, 0x80308217UL, &arg);
            if (rc != 0) {
                rc = sys_ioctl(s_dce_fd, (unsigned long)0xFFFFFFFF80308217ULL, &arg);
            }
        }
        if (rc != 0) {
            long sys_rc = __syscall(54 /* SYS_ioctl */, s_dce_fd, 0x80308217UL, &arg);
            if (sys_rc != 0) {
                sys_rc = __syscall(54 /* SYS_ioctl */, s_dce_fd, 0xFFFFFFFF80308217UL, &arg);
            }
            if (sys_rc == 0) rc = 0;
        }

        uint64_t flips = 0;
        memcpy(&flips, out + 8, sizeof(flips));
        if (!s_dce_logged_ioctl) {
            LOG_INFO("DCE: sample rc=%d, initial flip_count=%llu", rc, (unsigned long long)flips);
            s_dce_logged_ioctl = true;
        }
        if (rc == 0) return s_counter.sample(flips, sample_clock(4 /* CLOCK_MONOTONIC */));
        __syscall(6, s_dce_fd);
        s_dce_fd = -1;
    }
    s_counter = {};
    s_dce_retry = 9; // retry in about 5 seconds, including transient open failures
    return 0;
}

static float get_fps_reading() {
    static const char* const paths[] = {
        "/system_tmp/onionhen/fps_sample", "/system_tmp/fps_sample",
        "/system_tmp/ps5_fps.txt", "/system_tmp/fps.txt", "/data/overlay/fps.txt"
    };
    s_fps_source = 0;
    if (!ptr_syscall) return 0;
    // Probe absent files every other second, sample an active producer twice per second.
    bool probe = s_probe == 0;
    s_probe = probe ? 3 : s_probe - 1;
    if (probe || s_path >= 0) {
        const int64_t now = sample_clock(0 /* CLOCK_REALTIME */) / 1000000000ULL;
        for (int i = 0; i < (int)(sizeof(paths) / sizeof(*paths)); ++i) {
            if (!probe && s_path != i) continue;
            long fd = __syscall(5, paths[i], 0, 0);
            if (fd < 0) continue;
            struct stat st = {};
            unsigned char data[129] = {};
            long n = 0;
            if (__syscall(189 /* fstat */, fd, &st) == 0 && hud::fresh(st.st_mtime, now))
                n = __syscall(3, fd, data, sizeof(data) - 1);
            __syscall(6, fd);
            if (n <= 0) continue;
            float f = i < 2 ? hud::read_sample(data, (size_t)n) : hud::read_text((const char*)data);
            if (f > 0) {
                s_path = i;
                s_fps_source = i < 2 ? 1 : 2;
                s_counter = {};
                return f;
            }
        }
        if (s_path >= 0) s_probe = 0;
        s_path = -1;
    }
    float f = sample_dce_hardware_fps();
    if (f > 0) s_fps_source = 3; // Display flips can differ from game-rendered FPS.
    return f;
}

static void* payload_thread_main(void* arg) {
    (void)arg;
    // Allow SceShellUI threads to settle after ptrace detach before touching internal Mono state
    usleep(300000); // 300ms safety stabilization delay

    const pid_t pid = getpid();
    LOG_INFO("PS5 Overlay Payload thread started in SceShellUI (PID: %d)", pid);

    uintptr_t libkernelsys_mb = 0;
    LOG_INFO("Getting module handle for libkernel_sys.sprx...");
    int libkernelsys = get_module_handle(pid, "libkernel_sys.sprx", &libkernelsys_mb);
    if (libkernelsys <= 0) {
        LOG_ERROR("Failed to get module handle for libkernel_sys.sprx");
        return nullptr;
    }
    LOG_INFO("libkernel_sys.sprx: handle=%d, mapbase=0x%lx", libkernelsys, (unsigned long)libkernelsys_mb);

    if (g_bargs.mprotect_addr) {
        sceKernelMprotect = (int(*)(void*, size_t, int))g_bargs.mprotect_addr;
    } else {
        *(void**)&sceKernelMprotect = resolve_symbol(libkernelsys, libkernelsys_mb, "sceKernelMprotect");
    }
    LOG_INFO("sceKernelMprotect resolved: %p", (void*)sceKernelMprotect);

    char probe[100];
    has_hv_bypass = (sceKernelMprotect && sceKernelMprotect(probe, sizeof(probe), 7) == 0);
    LOG_INFO("sceKernelMprotect test: has_hv_bypass=%d", has_hv_bypass ? 1 : 0);

    LOG_INFO("Resolving telemetry symbols...");
    resolve_telemetry_symbols(pid, libkernelsys, libkernelsys_mb);

    uintptr_t libmono_mb = 0;
    LOG_INFO("Getting module handle for libmonosgen-2.0.sprx...");
    int libmono = get_module_handle(pid, "libmonosgen-2.0.sprx", &libmono_mb);
    if (libmono <= 0 && libmono_mb == 0) {
        LOG_ERROR("Failed to get module handle for libmonosgen-2.0.sprx");
        return nullptr;
    }
    LOG_INFO("libmonosgen-2.0.sprx: handle=%d, mapbase=0x%lx", libmono, (unsigned long)libmono_mb);
    g_libmono_mapbase = libmono_mb;

    LOG_INFO("Resolving mono symbols...");
    if (!resolve_mono_symbols(libmono, libmono_mb)) {
        LOG_ERROR("Failed to resolve mono symbols");
        return nullptr;
    }
    LOG_INFO("Mono symbols resolved successfully");

    // Critical: Attach native worker pthread to Mono runtime before calling Mono functions
    if (!Root_Domain) {
        Root_Domain = mono_get_root_domain();
    }
    if (!Root_Domain) {
        LOG_ERROR("Root domain is NULL!");
        return nullptr;
    }
    LOG_INFO("Root Domain: %p. Attaching worker pthread...", Root_Domain);
    void* attached_mono_thread = mono_thread_attach(Root_Domain);
    auto detach_mono_worker = [&]() {
        void* mt = attached_mono_thread;
        if (!mt && mono_thread_current) mt = mono_thread_current();
        if (mono_thread_detach && mt) {
            LOG_INFO("Detaching worker pthread (%p) from Mono SGen GC...", mt);
            mono_thread_detach(mt);
            attached_mono_thread = nullptr;
        }
    };
    LOG_INFO("Attached worker pthread (%p) to Mono Root Domain (%p)", attached_mono_thread, Root_Domain);

    // The shell's own main-thread check stays active: nothing is drawn from here.
    LOG_INFO("Loading Sce.PlayStation.Core.dll...");
    Core_img = getDLLimage("Sce.PlayStation.Core.dll");
    if (!Core_img) {
        LOG_ERROR("Failed to load Sce.PlayStation.Core.dll");
        detach_mono_worker();
        return nullptr;
    }

    LOG_INFO("Loading PUI and AppSystem assemblies...");
    for (int retry = 0; retry < 15 && (!pui_img || !AppSystem_img); retry++) {
        if (!pui_img) pui_img = getDLLimage("Sce.PlayStation.PUI.dll");
        if (!AppSystem_img) AppSystem_img = getDLLimage("Sce.Vsh.ShellUI.AppSystem.dll");
        if (!pui_img || !AppSystem_img) {
            LOG_INFO("Waiting for PUI / AppSystem assemblies (%d/15)...", retry + 1);
            sleep(1);
        }
    }

    if (!pui_img || !AppSystem_img) {
        LOG_ERROR("Failed to load required Mono assemblies (pui=%p, AppSystem=%p)", pui_img, AppSystem_img);
        detach_mono_worker();
        return nullptr;
    }
    LOG_INFO("Assemblies loaded: pui=%p, AppSystem=%p", pui_img, AppSystem_img);

    MonoClass* layer_mgr_class = mono_class_from_name(AppSystem_img, "Sce.Vsh.ShellUI.AppSystem", "LayerManager");
    MonoClass* scene_class = mono_class_from_name(pui_img, "Sce.PlayStation.PUI.UI2", "Scene");
    MonoClass* widget_class = mono_class_from_name(pui_img, "Sce.PlayStation.PUI.UI2", "Widget");
    MonoClass* panel_class = mono_class_from_name(pui_img, "Sce.PlayStation.PUI.UI2", "Panel");
    MonoClass* label_class = mono_class_from_name(pui_img, "Sce.PlayStation.PUI.UI2", "Label");

    if (!layer_mgr_class || !scene_class || !widget_class || !panel_class || !label_class) {
        LOG_ERROR("Required PUI classes not found in assemblies!");
        detach_mono_worker();
        return nullptr;
    }

    MonoMethod* find_scene = mono_class_get_method_from_name(layer_mgr_class, "FindContainerSceneByPath", 1);
    MonoProperty* root_prop = mono_class_get_property_from_name(scene_class, "RootWidget");
    MonoMethod* get_root = root_prop ? mono_property_get_get_method(root_prop) : nullptr;

    if (!find_scene || !get_root) {
        LOG_ERROR("FindContainerSceneByPath or RootWidget property getter not found!");
        detach_mono_worker();
        return nullptr;
    }

    // Signal readiness via /system_tmp/ps5_overlay_ready
    long rfd = __syscall(5, "/system_tmp/ps5_overlay_ready", 0x0209 /* O_WRONLY|O_CREAT|O_TRUNC */, 0666);
    if (rfd >= 0) {
        char pid_str[16];
        int plen = snprintf(pid_str, sizeof(pid_str), "%d\n", pid);
        if (plen > 0) __syscall(4, rfd, pid_str, plen);
        __syscall(6, rfd);
    }

    // Doc cau hinh tu /data/PSVIETHOA/config.ini (chua co thi tao mac dinh)
    config_load(&g_config, PSVH_CONFIG_PATH);
    config_init_snapshot();
    psvh_lang_refresh(); /* tieng Viet neu may de tieng Viet, con lai tieng Anh */

    // Launch embedded HTTP web server on non-standard port (default 8386, configurable in config.ini)
    int web_port = (g_config.web_port >= 1024 && g_config.web_port <= 65535) ? g_config.web_port : 8386;
    if (g_bargs.pthread_create_addr) {
        LOG_INFO("Starting embedded HTTP web settings server on port %d...", web_port);
        web_server_start(web_port, g_bargs.pthread_create_addr);
    } else {
        LOG_WARN("pthread_create_addr is null; cannot start web server");
    }

    /* Without the UI thread nothing is drawn. The web page and voice still work. */
    const bool can_draw = psvh_ui_install();
    if (!can_draw) LOG_ERROR("No access to the UI thread: menu, HUD and subtitles stay off");

    LOG_INFO("Overlay ready! Entering continuous game monitoring loop in SceShellUI...");

    OverlayHudContext hud_ctx;
    /* PSVIETHOA: con tro widget cua menu cheat cung phai nam tren stack nhu
     * hud_ctx — GC cua Mono chi ghim doi tuong ma no thay tro tu stack cua
     * luong da attach. De trong bien static thi bi doi cho -> SIGSEGV. */
    PsvhCheatMenuRoots cheat_menu_roots;
    psvh_cheat_menu_bind_roots(&cheat_menu_roots);
    /* PSVIETHOA Thuyet Minh: khung vung + trinh chinh vung, cung ly do GC. */
    PsvhTmRoots tm_roots;
    psvh_tm_overlay_bind_roots(&tm_roots);
    /* Cung ly do: chuoi "Game" dung lai moi nhip phai song tren stack. */
    MonoString* game_str = mono_string_new(Root_Domain, "Game");
    /* PSVIETHOA: nhip thich ung (32 ms khi mo Menu/Editor, 80 ms khi choi game)
     * va chi do nhiet/kiem tra Scene moi ~1 giay de nhe va muot tren Slim & Pro. */
    int metric_accum_ms = 1000; /* trigger immediate sample & scene check on tick 0 */
    int fps_accum_ms = 500;
    bool attached_to_game = false;
    MonoObject* last_attached_scene = nullptr;
    MonoObject* root_widget = nullptr;
    char live_ip[24] = "127.0.0.1";
    uint64_t last_pass = sample_clock(4 /* CLOCK_MONOTONIC */);

    while (true) {
        if (g_should_unload) {
            LOG_INFO("Unload requested via Web UI! Cleaning up HUD and exiting payload thread...");
            if (attached_to_game && root_widget) {
                psvh_ui([&] {
                    psvh_cheat_menu_destroy(root_widget, widget_class);
                    psvh_tm_overlay_destroy(widget_class);
                    destroy_hud(root_widget, &hud_ctx, widget_class);
                });
            }
            psvh_ui_remove();
            memset(&hud_ctx, 0, sizeof(hud_ctx));
            memset(&cheat_menu_roots, 0, sizeof(cheat_menu_roots));
            memset(&tm_roots, 0, sizeof(tm_roots));
            game_str = nullptr;
            last_attached_scene = nullptr;
            root_widget = nullptr;
            reset_fps();
            web_server_stop();
            /* PSVIETHOA: tra tay cam lai — de handle mo thi payload nap sau
             * khong mo duoc tay cam loai thuong nua. */
            psvh_pad_shutdown();
            psvh_fan_shutdown();
            __syscall(10 /* SYS_unlink */, "/system_tmp/ps5_overlay_ready");
            /* CRITICAL: Detach pthread khoi Mono SGen GC truoc khi thoat de lan
             * inject sau vao cung SceShellUI PID khong bi crash khi GC stop-world! */
            detach_mono_worker();
            usleep(300000);
            LOG_INFO("PS5 Overlay payload thread exiting cleanly.");
            return nullptr;
        }

        const bool one_sec = (metric_accum_ms >= 1000);
        if (one_sec) metric_accum_ms %= 1000;
        bool rebuild = false;
        if (config_refresh(&rebuild)) psvh_lang_refresh();
        bool built = false;

        /* Chi goi FindContainerSceneByPath("Game") moi ~1 giay thay vi 20 lan/giay
         * de giam >90% chi phi mono_runtime_invoke tren ca PS5 Slim & PS5 Pro. */
        if (one_sec && can_draw) psvh_ui([&] {
            void* scene_args[1] = { game_str };
            MonoObject* exc = nullptr;
            MonoObject* game_scene = mono_runtime_invoke(find_scene, nullptr, scene_args, &exc);

            if (game_scene && game_scene != last_attached_scene) {
                LOG_INFO("Found active Game container scene: %p", game_scene);
                if (attached_to_game && root_widget) {
                    psvh_cheat_menu_destroy(root_widget, widget_class);
                    psvh_tm_overlay_destroy(widget_class);
                    destroy_hud(root_widget, &hud_ctx, widget_class);
                }
                attached_to_game = false;
                last_attached_scene = nullptr;
                reset_fps();
                root_widget = mono_runtime_invoke(get_root, game_scene, nullptr, &exc);

                if (root_widget) {
                    LOG_INFO("Game RootWidget: %p. Building dynamic HUD...", root_widget);
                    build_hud(Root_Domain, panel_class, label_class, root_widget, &hud_ctx);
                    last_attached_scene = game_scene;
                    attached_to_game = true;
                    built = true;
                    LOG_INFO("HUD attached to Game Scene RootWidget successfully!");
                }
            } else if (!game_scene && attached_to_game) {
                /* Game closed */
                LOG_INFO("Game closed, cleaning up HUD...");
                reset_fps();
                if (root_widget) {
                    psvh_cheat_menu_destroy(root_widget, widget_class);
                    psvh_tm_overlay_destroy(widget_class);
                    destroy_hud(root_widget, &hud_ctx, widget_class);
                }
                attached_to_game = false;
                last_attached_scene = nullptr;
                root_widget = nullptr;
            }
        });

        /* Check for live configuration changes requested via Web Settings */
        if (attached_to_game && rebuild && !built && root_widget) {
            LOG_INFO("Dynamic configuration change detected! Rebuilding HUD...");
            psvh_ui([&] {
                destroy_hud(root_widget, &hud_ctx, widget_class);
                build_hud(Root_Domain, panel_class, label_class, root_widget, &hud_ctx);
            });
            built = true;
            LOG_INFO("Dynamic HUD rebuild completed");
        }

        /* PSVIETHOA: nhiet + quat moi giay, KE CA ngoai game va khi tat HUD —
         * truoc day quat chi duoc chinh luc dang trong game va HUD bat. */
        if (one_sec) {
            int cpu_now = 0;
            if (!sceKernelGetCpuTemperature || sceKernelGetCpuTemperature(&cpu_now) != 0 ||
                !psvh_fan_sensor_valid(cpu_now)) cpu_now = 0;
            g_psvh_cpu_temp = cpu_now;
            int soc_now = 0;
            if (!sceKernelGetSocSensorTemperature || sceKernelGetSocSensorTemperature(0, &soc_now) != 0 ||
                !psvh_fan_sensor_valid(soc_now)) soc_now = 0;
            g_psvh_soc_temp = soc_now;
            int duty_pct = -1;
            if (sceKernelGetCurrentFanDuty) {
                uint16_t duty = 0;
                uint64_t chassis = 0;
                if (sceKernelGetCurrentFanDuty(&duty, &chassis) == 0)
                    duty_pct = psvh_fan_percent(duty);
            }
            g_psvh_fan_pct = duty_pct;

            psvh_fan_tick(g_config.fan_auto, g_config.fan_target,
                          cpu_now, soc_now);

            /* Cap nhat IP LAN moi giay ke ca khi o Home hoac tat HUD de QR luon dung */
            {
                union {
                    char ip_address[16];
                    char buffer[256];
                } net_info;
                memset(&net_info, 0, sizeof(net_info));
                if (sceNetCtlGetInfo &&
                    sceNetCtlGetInfo(14 /* SCE_NET_CTL_INFO_IP_ADDRESS */, &net_info) == 0 &&
                    net_info.ip_address[0] != '\0') {
                    net_info.ip_address[15] = '\0';
                    snprintf(live_ip, sizeof(live_ip), "%s", net_info.ip_address);
                    snprintf(g_psvh_live_ip, sizeof(g_psvh_live_ip), "%s", net_info.ip_address);
                } else {
                    strcpy(live_ip, "127.0.0.1");
                    strcpy(g_psvh_live_ip, "127.0.0.1");
                }
            }
        }

        if (built && !hud_ctx.metric_val_labels[METRIC_FPS] && !hud_ctx.segments[0]) reset_fps();
        const bool sample_frames = fps_accum_ms >= 500 || built;
        if (sample_frames) {
            fps_accum_ms = built ? 0 : fps_accum_ms % 500;
            if (attached_to_game && (hud_ctx.metric_val_labels[METRIC_FPS] || hud_ctx.segments[0])) {
                float fps = get_fps_reading();
                s_fps_now = (int)(fps + 0.5f);
                char value[8] = "--";
                if (s_fps_now) snprintf(value, sizeof(value), "%d", s_fps_now);
                if (hud_ctx.segments[0]) set_digits(hud_ctx, panel_class, value);
                else set_value(hud_ctx, METRIC_FPS, label_class, value);
            }
        }

        if (sample_frames || one_sec) publish_readings();
        if (attached_to_game && g_config.enabled && (one_sec || built)) {
            char buf[32];

            /* PSVIETHOA: nhiet CPU vua doc o khoi quat ben tren. */
            const int cpu_temp = g_psvh_cpu_temp;

            // CPU
            if (hud_ctx.metric_val_labels[METRIC_CPU]) {
                if (cpu_temp) snprintf(buf, sizeof(buf), "%d°C", cpu_temp);
                else strcpy(buf, "--°C");
                set_value(hud_ctx, METRIC_CPU, label_class, buf, cpu_temp ? cpu_temp : -1);
            }

            // CPU Load %
            if (hud_ctx.metric_val_labels[METRIC_CPU_LOAD]) {
                float load = sample_cpu_load();
                snprintf(buf, sizeof(buf), "%.0f%%", load);
                set_value(hud_ctx, METRIC_CPU_LOAD, label_class, buf, load);
            }

            // CPU Clock (CCLK)
            if (hud_ctx.metric_val_labels[METRIC_CPU_CLK]) {
                int cpu_mhz = 0;
                int core_clocks[16] = {0};
                if (sceKernelGetCpuCoreClock && sceKernelGetCpuCoreClock(core_clocks) == 0) {
                    for (int c = 0; c < 16; c++) {
                        if (core_clocks[c] > cpu_mhz) cpu_mhz = core_clocks[c];
                    }
                }
                if (cpu_mhz <= 0 && sceKernelGetCpuFrequency) {
                    long hz = sceKernelGetCpuFrequency();
                    if (hz > 0) cpu_mhz = (int)(hz / 1000000L);
                }
                if (cpu_mhz > 0) {
                    snprintf(buf, sizeof(buf), "%d MHz", cpu_mhz);
                } else {
                    snprintf(buf, sizeof(buf), "-- MHz");
                }
                set_value(hud_ctx, METRIC_CPU_CLK, label_class, buf);
            }

            // GPU
            if (hud_ctx.metric_val_labels[METRIC_GPU]) {
                int gpu_temp = g_psvh_soc_temp;
                if (gpu_temp) snprintf(buf, sizeof(buf), "%d°C", gpu_temp);
                else strcpy(buf, "--°C");
                set_value(hud_ctx, METRIC_GPU, label_class, buf, gpu_temp ? gpu_temp : -1);
            }

            // GPU Clock (GCLK)
            if (hud_ctx.metric_val_labels[METRIC_GPU_CLK]) {
                uint32_t gpu_mhz = 0;
                if (sceKernelGetSocClock) {
                    uint32_t soc_clocks[32] = {0};
                    if (sceKernelGetSocClock(soc_clocks) == 0) {
                        gpu_mhz = soc_clocks[20]; // GFXCLK
                    }
                }
                if (gpu_mhz > 0) {
                    snprintf(buf, sizeof(buf), "%u MHz", gpu_mhz);
                } else {
                    snprintf(buf, sizeof(buf), "-- MHz");
                }
                set_value(hud_ctx, METRIC_GPU_CLK, label_class, buf);
            }

            // RAM
            if (hud_ctx.metric_val_labels[METRIC_RAM]) {
                int ram_total = 0, used_mb = 0;
                if (read_memory_domain(1, &ram_total, &used_mb)) {
                    snprintf(buf, sizeof(buf), "%.1f/%d GB",
                             (float)used_mb / 1024.0f, psvh_total_ram_gb());
                } else {
                    snprintf(buf, sizeof(buf), "N/A");
                }
                set_value(hud_ctx, METRIC_RAM, label_class, buf);
            }

            // VRAM
            if (hud_ctx.metric_val_labels[METRIC_VRAM]) {
                int vram_total = 0, used_mb = 0;
                if (read_memory_domain(2, &vram_total, &used_mb)) {
                    snprintf(buf, sizeof(buf), "%.1f GB", (float)used_mb / 1024.0f);
                } else {
                    snprintf(buf, sizeof(buf), "N/A");
                }
                set_value(hud_ctx, METRIC_VRAM, label_class, buf);
            }

            // SSD (M.2 NVMe Temp via SoC Sensor 2)
            if (hud_ctx.metric_val_labels[METRIC_SSD]) {
                int ssd_temp = 0;
                if (sceKernelGetSocSensorTemperature &&
                    sceKernelGetSocSensorTemperature(2, &ssd_temp) == 0 &&
                    ssd_temp >= 20 && ssd_temp <= 130) {
                    snprintf(buf, sizeof(buf), "%d°C", ssd_temp);
                } else {
                    ssd_temp = -1;
                    strcpy(buf, "--°C");
                }
                set_value(hud_ctx, METRIC_SSD, label_class, buf, ssd_temp);
            }

            if (hud_ctx.metric_val_labels[METRIC_FAN]) {
                const int pct = g_psvh_fan_pct;
                if (pct >= 0) snprintf(buf, sizeof(buf), "%d%%", pct);
                else strcpy(buf, "--%");
                set_value(hud_ctx, METRIC_FAN, label_class, buf);
            }

            // POWER (SoC Power in Watts)
            if (hud_ctx.metric_val_labels[METRIC_POWER]) {
                float power_w = 0.0f;
                if (sceKernelGetSocPowerConsumption) {
                    struct {
                        uint32_t u32[28];
                    } sample;
                    memset(&sample, 0, sizeof(sample));
                    if (sceKernelGetSocPowerConsumption(&sample) == 0) {
                        uint32_t total_mw = 0;
                        for (int lane = 0; lane < 8; ++lane) {
                            total_mw += sample.u32[lane * 3];
                        }
                        if (total_mw > 0) {
                            power_w = (float)total_mw / 1000.0f;
                        }
                    }
                }
                if (power_w > 0.1f) {
                    snprintf(buf, sizeof(buf), "%.0f W", power_w);
                } else {
                    snprintf(buf, sizeof(buf), "-- W");
                }
                set_value(hud_ctx, METRIC_POWER, label_class, buf);
            }

            // IP
            if (hud_ctx.metric_val_labels[METRIC_IP]) {
                if (live_ip[0] && strcmp(live_ip, "127.0.0.1") != 0) {
                    snprintf(buf, sizeof(buf), "%s", live_ip);
                } else {
                    snprintf(buf, sizeof(buf), "Offline");
                }
                set_value(hud_ctx, METRIC_IP, label_class, buf);
            }
        }

        /* PSVIETHOA: menu cheat. Chay cung luong nay vi no tao doi tuong
         * Mono, ma luong nay la luong da mono_thread_attach. root_widget la
         * nullptr khi khong co game -> menu tu don sach. */
        bool menu_open = psvh_cheat_menu_tick(Root_Domain, widget_class, panel_class,
                             label_class,
                             attached_to_game ? root_widget : nullptr);

        /* PSVIETHOA Thuyet Minh & Dich Game: the ket noi, phu de Tieng Viet tren TV,
         * khung vung debug va trinh chinh vung tren TV. */
        bool tm_open = psvh_tm_overlay_tick(Root_Domain, widget_class, panel_class, label_class,
                             attached_to_game ? root_widget : nullptr, menu_open,
                             live_ip, web_server_get_port(), attached_to_game);

        // Keep the menu and region editor readable even after a live rebuild.
        bool hide = menu_open || tm_open;
        if (hud_ctx.hud_root && hud_ctx.hidden != hide) {
            psvh_ui_later([hud = hud_ctx.hud_root, panel_class, hide] {
                Set_Property(panel_class, hud, "X", hide ? -4000.0f : 0.0f);
            });
            hud_ctx.hidden = hide;
        }
        psvh_pad_set_game_block(menu_open || tm_open);

        /* Adaptive cadence: ~31 FPS (32ms) when Menu/Editor is open for instant DualSense
         * response, and 12.5 Hz (80ms) during normal gameplay for near-zero CPU overhead. */
        const int step_ms = (menu_open || tm_open) ? 32 : 80;
        psvh_ui_flush(); // everything drawn in this pass lands in one frame
        if (menu_open && psvh_cheat_menu_animating()) {
            /* Each half waits for the next UI frame, so motion follows the display. */
            usleep(6000);
            psvh_cheat_menu_animate(panel_class);
            usleep(6000);
        } else {
            const int spent = (int)((sample_clock(4) - last_pass) / 1000000);
            usleep((unsigned)(spent < step_ms - 4 ? step_ms - spent : 4) * 1000);
        }
        const uint64_t pass = sample_clock(4);
        const int pass_ms = pass > last_pass && pass - last_pass < 5000000000ULL
            ? (int)((pass - last_pass) / 1000000) : step_ms;
        last_pass = pass;
        metric_accum_ms += pass_ms;
        fps_accum_ms += pass_ms;
    }

    return nullptr;
}

// ---------------------------------------------------------------------------
// Standalone built-in memory and string primitives
// ---------------------------------------------------------------------------

extern "C" {
__attribute__((visibility("default"), noinline))
void* memset(void* dest, int c, size_t n) {
    volatile unsigned char* d = (volatile unsigned char*)dest;
    while (n--) *d++ = (unsigned char)c;
    return dest;
}

__attribute__((visibility("default"), noinline))
void* memcpy(void* dest, const void* src, size_t n) {
    volatile unsigned char* d = (volatile unsigned char*)dest;
    const volatile unsigned char* s = (const volatile unsigned char*)src;
    while (n--) *d++ = *s++;
    return dest;
}

__attribute__((visibility("default"), noinline))
void* memmove(void* dest, const void* src, size_t n) {
    unsigned char* d = (unsigned char*)dest;
    const unsigned char* s = (const unsigned char*)src;
    if (d < s) {
        while (n--) *d++ = *s++;
    } else if (d > s) {
        d += n;
        s += n;
        while (n--) *--d = *--s;
    }
    return dest;
}

__attribute__((visibility("default"), noinline))
int memcmp(const void* s1, const void* s2, size_t n) {
    const unsigned char* p1 = (const unsigned char*)s1;
    const unsigned char* p2 = (const unsigned char*)s2;
    while (n--) {
        if (*p1 != *p2) return (int)*p1 - (int)*p2;
        p1++; p2++;
    }
    return 0;
}

__attribute__((visibility("default"), noinline))
size_t strlen(const char* s) {
    size_t len = 0;
    while (s[len]) len++;
    return len;
}

__attribute__((visibility("default"), noinline))
int strcmp(const char* s1, const char* s2) {
    while (*s1 && (*s1 == *s2)) {
        s1++; s2++;
    }
    return (int)(unsigned char)*s1 - (int)(unsigned char)*s2;
}

__attribute__((visibility("default"), noinline))
int strncmp(const char* s1, const char* s2, size_t n) {
    while (n && *s1 && (*s1 == *s2)) {
        s1++; s2++; n--;
    }
    if (n == 0) return 0;
    return (int)(unsigned char)*s1 - (int)(unsigned char)*s2;
}

__attribute__((visibility("default"), noinline))
char* strncpy(char* dest, const char* src, size_t n) {
    size_t i = 0;
    for (; i < n && src[i] != '\0'; i++) {
        dest[i] = src[i];
    }
    for (; i < n; i++) {
        dest[i] = '\0';
    }
    return dest;
}

__attribute__((visibility("default"), noinline))
char* strchr(const char* s, int c) {
    while (*s != (char)c) {
        if (!*s++) return nullptr;
    }
    return (char*)s;
}

__attribute__((visibility("default"), noinline))
char* strstr(const char* haystack, const char* needle) {
    if (!*needle) return (char*)haystack;
    for (; *haystack; haystack++) {
        if (*haystack == *needle) {
            const char* h = haystack;
            const char* n = needle;
            while (*h && *n && *h == *n) {
                h++; n++;
            }
            if (!*n) return (char*)haystack;
        }
    }
    return nullptr;
}

__attribute__((visibility("default"), noinline))
int kernel_mprotect(pid_t pid, intptr_t addr, size_t size, int prot) {
    (void)pid;
    if (sceKernelMprotect) {
        return sceKernelMprotect((void*)addr, size, prot);
    }
    return 0;
}
}

// ---------------------------------------------------------------------------
// Standalone ELF entry point (replaces SDK crt1.o)
// ---------------------------------------------------------------------------

extern "C" {
    extern unsigned char __bss_start[] __attribute__((weak));
    extern unsigned char __bss_end[] __attribute__((weak));

    typedef void (*init_fn)(void);
    extern init_fn __init_array_start[] __attribute__((weak));
    extern init_fn __init_array_end[] __attribute__((weak));

    void* _start(void* arg) {
        // 1. Initialize syscall gadget & dynamic linker pointer from bootstrap args first
        PayloadBootstrapArgs* bargs = (PayloadBootstrapArgs*)arg;
        if (bargs) {
            memcpy(&g_bargs, bargs, sizeof(PayloadBootstrapArgs));
            if (bargs->getpid_addr) {
                ptr_syscall = bargs->getpid_addr + 0x0A;
            }
            if (bargs->dlsym_addr) {
                p_sceKernelDlsym = (sceKernelDlsym_t)bargs->dlsym_addr;
            }
        }

        overlay_log_init();
        LOG_INFO("==================================================");
        LOG_INFO("PS5 Overlay Payload _start entered (arg=%p)", arg);
        LOG_INFO("==================================================");
        LOG_INFO("ptr_syscall=0x%lx, p_sceKernelDlsym=%p",
                 (unsigned long)ptr_syscall, (void*)p_sceKernelDlsym);

        // 3. Run C++ global constructors (.init_array)
        if (__init_array_start && __init_array_end) {
            LOG_INFO("Running .init_array constructors...");
            for (init_fn* fn = __init_array_start; fn < __init_array_end; fn++) {
                if (*fn) (*fn)();
            }
            LOG_INFO(".init_array constructors executed");
        }

        // 4. Run main payload thread logic
        LOG_INFO("Launching payload_thread_main...");
        payload_thread_main(arg);

        // 5. Clean exit when unload is signaled
        LOG_INFO("payload_thread_main completed. Exiting injected thread cleanly.");
        return nullptr;
    }
}

