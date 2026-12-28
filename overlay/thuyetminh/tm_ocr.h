/* Thuyet Minh: text detection + recognition (PP-OCRv5 det + VieSVTR rec).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct tm_ocr_line {
  int   x0, y0, x1, y1;   /* box in the input image */
  float det;              /* detection score */
  float conf;             /* recognition confidence */
  char  text[512];        /* UTF-8 */
} tm_ocr_line_t;

typedef struct tm_ocr_timing {
  float det_ms;
  float rec_ms;
} tm_ocr_timing_t;

/* Load det.ort + rec.ort from `dir`.  0 on success. */
int tm_ocr_init(const char *dir, int threads);
int tm_ocr_ready(void);
const char *tm_ocr_status(void);

/* OCR a grayscale image (`pitch` bytes per row).  Lines come back sorted
 * top-to-bottom then left-to-right.  Returns the number of lines (<= max),
 * or -1.  Thread-safe (serialised). */
int tm_ocr_run(const uint8_t *gray, int w, int h, int pitch,
               tm_ocr_line_t *out, int max, tm_ocr_timing_t *timing);

/* Only find text: boxes as x0, y0, x1, y1.  The picture is searched at `limit`
 * pixels on its longer side, small lettering needs more.  Number or -1. */
int tm_ocr_find(const uint8_t *gray, int w, int h, int pitch, int limit, int (*out)[4], int max);

/* Read the text in a picture that holds one line.  Returns the confidence. */
float tm_ocr_read(const uint8_t *gray, int w, int h, int pitch, char *out, int cap);

#ifdef __cplusplus
}

#include <vector>
namespace tm_screen { struct Line; }
/* Read one box.  Texts that stand apart come back as separate lines. */
std::vector<tm_screen::Line> tm_ocr_read_box(const uint8_t *gray, int pitch, int x0, int y0, int x1, int y1);
#endif
