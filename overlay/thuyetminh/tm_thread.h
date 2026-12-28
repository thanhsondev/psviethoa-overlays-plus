/* Scheduling for the heavy engine threads.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <pthread.h>
#include <sched.h>
#include <string.h>

/* Payload threads start as SCHED_FIFO 700, the level of many system services.
 * Measured on a PS5: of two FIFO threads of one level on one core, the second
 * gets no time at all until the first one blocks. OCR and speech therefore
 * could hold up the system UI. 256 is the highest level and 767 the lowest, so
 * at 760 every normal thread goes first. Round robin shares between our own.
 *
 * Our own threads are not equal either. While a heavy voice was speaking, a
 * translation of 0.3 s took 5 to 7 s on the console because both took turns.
 * A line is read first, then translated, then spoken. */
#define TM_BACKGROUND_PRIORITY 760
#define TM_TRANSLATE_PRIORITY  757
#define TM_READ_PRIORITY       758
#define TM_VOICE_PRIORITY      759

static inline int tm_thread_priority(int priority) {
#ifdef __PROSPERO__
  struct sched_param sp;
  memset(&sp, 0, sizeof sp);
  sp.sched_priority = priority;
  return pthread_setschedparam(pthread_self(), SCHED_RR, &sp);
#else
  (void)priority;
  return 0;
#endif
}

static inline int tm_thread_background(void) { return tm_thread_priority(TM_BACKGROUND_PRIORITY); }
