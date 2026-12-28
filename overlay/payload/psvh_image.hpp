/* PNG artwork through the PUI ImageBox. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "mono_runtime.hpp"

/* Written by the loader before it injects the overlay. */
#define PSVH_MENU_BANNER_URI "file:///user/data/PSVIETHOA/menu_banner.png"
#define PSVH_MENU_FOOTER_URI "file:///user/data/PSVIETHOA/menu_footer.png"

/* Call before the first image. False: use plain rectangles instead. A marker
 * file stays behind if the shell dies while pictures load, and later launches
 * skip them. Delete /data/PSVIETHOA/menu_art.lock to try the pictures again. */
bool psvh_image_begin();

/* Call once the pictures have been on screen for a while without trouble. */
void psvh_image_settled();

/* A picture stretched to w x h inside `parent`, or nullptr. */
MonoObject* psvh_image_make(MonoDomain* domain, MonoObject* parent, const char* name,
                            const char* uri, float x, float y, float w, float h);
