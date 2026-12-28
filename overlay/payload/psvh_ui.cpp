/* Runs drawing jobs from the frame callbacks of the PUI Application.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "psvh_ui.hpp"
#include "mono_runtime.hpp"
#include "../common/bootstrap.h"
#include "../common/log.h"
#include <unistd.h>

extern PayloadBootstrapArgs g_bargs;

static void short_pause() { usleep(1000); }
[[clang::require_constant_initialization]] psvh::UiQueue g_psvh_ui{short_pause};

namespace {

typedef void (*FrameCallback)(MonoObject*);

enum { HOOK_INPUT, HOOK_RENDER, HOOK_COUNT };
const char* const k_field[HOOK_COUNT] = {"onUpdateInputCallback", "onRenderCallback"};

FrameCallback s_original[HOOK_COUNT];
volatile unsigned s_hits[HOOK_COUNT];
volatile long s_render_tid;
volatile unsigned s_batches, s_last_us, s_worst_us;
unsigned s_code_offset, s_target_offset;
bool s_ready;

long thread_id() {
    long tid = 0;
    __syscall(432 /* thr_self */, &tid);
    return tid;
}

unsigned long now_us() {
    struct { long sec, nsec; } ts{};
    __syscall(232 /* clock_gettime */, 4 /* CLOCK_MONOTONIC */, &ts);
    return (unsigned long)ts.sec * 1000000ul + (unsigned long)ts.nsec / 1000ul;
}

/* Input comes first in a frame and is where the shell changes its own widgets.
 * Rendering is known to walk the tree, so only its thread may run jobs. */
void on_frame(int which) {
    s_hits[which] = s_hits[which] + 1;
    if (which == HOOK_RENDER && !s_render_tid) s_render_tid = thread_id();
    if (!g_psvh_ui.pending()) return;
    if (which != HOOK_RENDER && thread_id() != s_render_tid) return;
    const unsigned long start = now_us();
    if (!g_psvh_ui.pump()) return;
    const unsigned spent = (unsigned)(now_us() - start);
    s_last_us = spent;
    if (spent > s_worst_us) s_worst_us = spent;
    s_batches = s_batches + 1;
}

/* A tail call: this frame is gone when the shell's own code runs, so its
 * exceptions unwind exactly as before. */
template <int Which> void hook(MonoObject* self) {
    on_frame(Which);
    [[clang::musttail]] return s_original[Which](self);
}
const FrameCallback k_hook[HOOK_COUNT] = {hook<HOOK_INPUT>, hook<HOOK_RENDER>};

typedef void* (*GetField)(MonoClass*, const char*);
typedef unsigned (*GetOffset)(void*);
typedef MonoClass* (*GetClass)(MonoObject*);

/* Offset of a field inside the object, or 0. */
unsigned field_offset(MonoClass* klass, const char* name) {
    auto get_field = (GetField)g_bargs.mono_class_get_field_from_name;
    auto get_offset = (GetOffset)g_bargs.mono_field_get_offset;
    void* field = klass ? get_field(klass, name) : nullptr;
    return field ? get_offset(field) : 0;
}

template <class T> T& at(MonoObject* object, unsigned offset) {
    return *reinterpret_cast<T*>(reinterpret_cast<char*>(object) + offset);
}

/* Looked up every time: the garbage collector may move both objects. */
MonoObject* find_callback(int which, MonoObject** app_out) {
    MonoClass* klass = mono_class_from_name(pui_img, "Sce.PlayStation.PUI", "Application");
    MonoProperty* prop = klass ? mono_class_get_property_from_name(klass, "Instance") : nullptr;
    MonoMethod* get = prop ? mono_property_get_get_method(prop) : nullptr;
    MonoObject* exc = nullptr;
    MonoObject* app = get ? mono_runtime_invoke(get, nullptr, nullptr, &exc) : nullptr;
    const unsigned offset = field_offset(klass, k_field[which]);
    if (!app || exc || !offset) return nullptr;
    *app_out = app;
    return at<MonoObject*>(app, offset);
}

}  // namespace

bool psvh_ui_install() {
    if (s_ready) return true;
    auto get_class = (GetClass)g_bargs.mono_object_get_class;
    if (!g_bargs.mono_class_get_field_from_name || !g_bargs.mono_field_get_offset || !get_class) {
        LOG_ERROR("psvh_ui: Mono field functions are missing");
        return false;
    }
    for (int i = 0; i < HOOK_COUNT; ++i) {
        MonoObject* app = nullptr;
        MonoObject* callback = find_callback(i, &app);
        if (!callback) {
            LOG_ERROR("psvh_ui: Application.%s not found", k_field[i]);
            psvh_ui_remove();
            return false;
        }
        MonoClass* klass = get_class(callback);
        s_code_offset = field_offset(klass, "method_ptr");
        s_target_offset = field_offset(klass, "m_target");
        void* code = s_code_offset ? at<void*>(callback, s_code_offset) : nullptr;
        MonoObject* target = s_target_offset ? at<MonoObject*>(callback, s_target_offset) : nullptr;
        LOG_INFO("psvh_ui: %s=%p code=%p(+%u) target=%p(+%u) app=%p", k_field[i], (void*)callback, code,
                 s_code_offset, (void*)target, s_target_offset, (void*)app);
        if (!code || target != app) {
            LOG_ERROR("psvh_ui: unexpected delegate layout");
            psvh_ui_remove();
            return false;
        }
        s_original[i] = (FrameCallback)code;
        __atomic_store_n(&at<void*>(callback, s_code_offset), (void*)k_hook[i], __ATOMIC_RELEASE);
    }
    for (int i = 0; i < 300 && s_hits[HOOK_RENDER] < 3; ++i) usleep(10000);
    LOG_INFO("psvh_ui: input %u, render %u calls, UI thread %ld, overlay thread %ld",
             s_hits[HOOK_INPUT], s_hits[HOOK_RENDER], (long)s_render_tid, thread_id());
    if (s_hits[HOOK_RENDER] < 3) {
        LOG_ERROR("psvh_ui: the shell does not call the frame hook");
        psvh_ui_remove();
        return false;
    }
    s_ready = true;
    g_psvh_ui.enable(true);
    return true;
}

void psvh_ui_remove() {
    s_ready = false;
    g_psvh_ui.enable(false);
    for (int i = 0; i < HOOK_COUNT; ++i) {
        if (!s_original[i]) continue;
        MonoObject* app = nullptr;
        MonoObject* callback = find_callback(i, &app);
        if (callback && at<void*>(callback, s_code_offset) == (void*)k_hook[i])
            __atomic_store_n(&at<void*>(callback, s_code_offset), (void*)s_original[i], __ATOMIC_RELEASE);
    }
    usleep(100000); /* let a frame that is already inside the hook finish */
}

PsvhUiStats psvh_ui_stats() {
    return {s_ready, s_hits[HOOK_RENDER], s_batches, s_last_us, s_worst_us};
}
