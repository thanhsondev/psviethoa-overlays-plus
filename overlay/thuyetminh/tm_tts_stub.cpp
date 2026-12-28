/* Placeholder until the VieNeu port lands: reports "no voice".
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "tm_tts.h"

extern "C" {
int tm_tts_init(const char*, int) { return -1; }
void tm_tts_prepare(const char*) {}
int tm_tts_loading(void) { return 0; }
void tm_tts_release(void) {}
int tm_tts_ready(void) { return 0; }
const char* tm_tts_status(void) { return "chưa có bộ giọng đọc (đang làm VieNeu)"; }
int tm_tts_voice_count(void) { return 0; }
int tm_tts_voice_find(const char*) { return -1; }
const char* tm_tts_voice_id(int) { return ""; }
const char* tm_tts_voice_name(int) { return ""; }
int tm_tts_say(const char*, const char*, float, int, int) { return -1; }
int tm_tts_start_ms(void) { return -1; }
unsigned tm_tts_overflow(void) { return 0; }
int tm_tts_busy(void) { return 0; }
}
