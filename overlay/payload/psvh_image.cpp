/* PNG artwork through the PUI ImageBox. SPDX-License-Identifier: GPL-3.0-or-later */
#include "psvh_image.hpp"
#include "../common/bootstrap.h"
#include "../common/log.h"
#include <fcntl.h>
#include <sys/syscall.h>

extern PayloadBootstrapArgs g_bargs;

static const char* const k_marker = "/user/data/PSVIETHOA/menu_art.lock";
static MonoClass *s_box, *s_asset;
static MonoMethod *s_ctor, *s_width;
static int s_state; /* 0 not tried, 1 usable, -1 off */
static bool s_marked;

bool psvh_image_begin() {
    if (s_state) return s_state > 0;
    s_state = -1;
    long fd = __syscall(SYS_open, k_marker, O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (fd < 0) {
        LOG_WARN("psvh_image: %s exists or cannot be created, using plain rectangles", k_marker);
        return false;
    }
    __syscall(SYS_close, fd);
    s_marked = true;

    /* ImageAsset has several one-argument constructors, so match the type. */
    typedef void* (*DescNew)(const char*, int);
    typedef MonoMethod* (*DescSearch)(void*, MonoClass*);
    /* Looking these up from inside SceShellUI fails, so the loader does it. */
    auto desc_new = (DescNew)g_bargs.mono_method_desc_new;
    auto search = (DescSearch)g_bargs.mono_method_desc_search_in_class;
    s_asset = mono_class_from_name(pui_img, "Sce.PlayStation.PUI", "ImageAsset");
    s_box = mono_class_from_name(pui_img, "Sce.PlayStation.PUI.UI2", "ImageBox");
    if (desc_new && search && s_asset && s_box) {
        void* desc = desc_new(":.ctor(string)", 0); /* kept: used once per launch */
        if (desc) s_ctor = search(desc, s_asset);
        MonoProperty* width = mono_class_get_property_from_name(s_asset, "Width");
        if (width) s_width = mono_property_get_get_method(width);
    }
    if (s_ctor && s_width) s_state = 1;
    else {
        LOG_WARN("psvh_image: missing API (desc=%p search=%p asset=%p box=%p ctor=%p)",
                 (void*)desc_new, (void*)search, (void*)s_asset, (void*)s_box, (void*)s_ctor);
        psvh_image_settled();
    }
    return s_state > 0;
}

void psvh_image_settled() {
    if (!s_marked) return;
    s_marked = false;
    __syscall(SYS_unlink, k_marker);
}

MonoObject* psvh_image_make(MonoDomain* domain, MonoObject* parent, const char* name,
                            const char* uri, float x, float y, float w, float h) {
    if (s_state <= 0) return nullptr;
    MonoObject* exc = nullptr;
    MonoObject* asset = mono_object_new(domain, s_asset);
    void* args[1] = {mono_string_new(domain, uri)};
    if (!asset || !args[0]) return nullptr;
    mono_runtime_invoke(s_ctor, asset, args, &exc);
    MonoObject* boxed = exc ? nullptr : mono_runtime_invoke(s_width, asset, nullptr, &exc);
    const int pixels = boxed && !exc ? *(int*)mono_object_unbox(boxed) : 0;
    LOG_INFO("psvh_image: %s width=%d%s", uri, pixels, exc ? " (exception)" : "");
    if (exc || pixels <= 0) return nullptr;

    MonoObject* box = mono_object_new(domain, s_box);
    if (!box) return nullptr;
    mono_runtime_object_init(box);
    Set_Property(s_box, box, "Name", mono_string_new(domain, name));
    Set_Property(s_box, box, "X", x);
    Set_Property(s_box, box, "Y", y);
    Set_Property(s_box, box, "Width", w);
    Set_Property(s_box, box, "Height", h);
    Set_Property(s_box, box, "ImageScaleType", 1); /* Stretch */
    Set_Property_Invoke(s_box, box, "Image", asset);
    Widget_Append_Child(parent, box);
    return box;
}
