/* Thuyet Minh: speech output (ONNX Runtime + sceAudioOut).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* List the voices in `dir` (e.g. /data/thuyetminh/models/tts). Models load on
 * demand, one engine at a time. */
int tm_tts_init(const char *dir, int threads);

/* Load the engine of `voice` in the background so its first line is quick. */
void tm_tts_prepare(const char *voice);
int tm_tts_loading(void); /* 1 while that is going on */

/* Free the loaded engine once the queue is empty. */
void tm_tts_release(void);
int tm_tts_ready(void);
const char *tm_tts_status(void);

int tm_tts_voice_count(void);
int tm_tts_voice_find(const char *id); /* the default voice when unknown, -1 when none */
const char *tm_tts_voice_id(int i);
const char *tm_tts_voice_name(int i);
const char *tm_tts_voice_gender(int i);
const char *tm_tts_voice_desc(int i);

/* Queue `text` (UTF-8).
 *   interrupt=0: append to queue
 *   interrupt=1: stop current audio + clear queue (for manual test/preview)
 *   interrupt=2: live subtitles, same FIFO ordering as 0
 * Returns 0 when queued, -1 if unavailable, -2 if full. */
int tm_tts_say(const char *text, const char *voice, float speed, int volume, int interrupt);

/* Stop current speech and clear the queue. */
void tm_tts_stop(void);

/* 1 while audio is playing or queued. */
int tm_tts_busy(void);

/* Last first-chunk dispatch latency (-1 before playback), cumulative overflows. */
int tm_tts_start_ms(void);
unsigned tm_tts_overflow(void);

/* 1 while neural synthesis is actively running on ORT (so OCR yields CPU). */
int tm_tts_synthesizing(void);

/* Run hardware/ORT microbenchmark and return JSON summary in `out`. */
int tm_tts_bench(char *out, int out_sz);

#ifdef __cplusplus
}
#endif
