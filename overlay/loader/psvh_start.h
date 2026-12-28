/* The first minutes after loading, see ../common/psvh_start_guard.h.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#define PSVH_REPORT_FILE "/data/PSVIETHOA/bao-loi.txt"

/* Looks at the notes of the last run. When the console went down in it: writes
 * the report file, leaves translation off and tells the player. Call it before
 * anything that touches another process. */
void psvh_start_begin(void);

/* 1 when the last run took the console down: start as little as possible. */
int psvh_start_careful(void);

void psvh_start_stage(const char *stage);  /* what comes next */
void psvh_start_tick(void);                /* once a second while running */
void psvh_start_stop(void);                /* leaving in good order */
