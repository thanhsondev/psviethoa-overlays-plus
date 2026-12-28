/* Every PUI widget call of the overlay runs on SceShellUI's own UI thread.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "psvh_ui_queue.hpp"

/* PUI is not thread safe. A write from another thread while the shell walks the
 * widget tree breaks its traverse counter ("Invalid traverse counter: -1") and
 * the shell then ends itself, with this payload inside it. */
extern psvh::UiQueue g_psvh_ui;

/* Borrow the frame callbacks of the running PUI Application. False when they
 * cannot be verified: then nothing may be drawn. Overlay thread only. */
bool psvh_ui_install();
void psvh_ui_remove();

struct PsvhUiStats {
    bool ready;
    unsigned frames;   /* frames seen since the overlay loaded */
    unsigned batches;  /* batches of drawing work */
    unsigned last_us, worst_us;
};
PsvhUiStats psvh_ui_stats();

/* No sockets, files or sleeps inside a job: the whole shell waits for it. */
template <class F> void psvh_ui(F&& job) { g_psvh_ui.now(job); }
template <class F> void psvh_ui_later(F job) { g_psvh_ui.later(job); }
inline void psvh_ui_flush() { g_psvh_ui.flush(); }
