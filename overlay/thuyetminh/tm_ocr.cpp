/* Thuyet Minh: OCR on the PS5 with ONNX Runtime (minimal build, .ort models).
 *
 * Mirrors tools/ocr_ref.py step for step:
 *   detection   PP-OCRv5 mobile det (Apache-2.0, PaddlePaddle)
 *   recognition VieSVTR v7 (CC BY-NC 4.0, MLCV lab UIT) — 229 Vietnamese chars
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "tm_ocr.h"
#include "tm_screen.hpp"
#include "tm_thread.h"

#include <onnxruntime_cxx_api.h>
#include <pthread.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace {

constexpr int   kDetLimit  = 640;
constexpr float kDetThresh = 0.3f;
constexpr float kBoxThresh = 0.55f;
constexpr float kUnclip    = 1.6f;
constexpr int   kMinSide   = 3;
constexpr int   kRecH      = 64;
constexpr int   kRecMaxW   = 1600;

/* VietOCR charset, index i+1 in the model output (0 = CTC blank). */
const char kVocab[] =
    "aAàÀảẢãÃáÁạẠăĂằẰẳẲẵẴắẮặẶâÂầẦẩẨẫẪấẤậẬbBcCdDđĐeEèÈẻẺẽẼéÉẹẸêÊềỀểỂễỄếẾệỆ"
    "fFgGhHiIìÌỉỈĩĨíÍịỊjJkKlLmMnNoOòÒỏỎõÕóÓọỌôÔồỒổỔỗỖốỐộỘơƠờỜởỞỡỠớỚợỢpPqQrR"
    "sStTuUùÙủỦũŨúÚụỤưƯừỪửỬữỮứỨựỰvVwWxXyYỳỲỷỶỹỸýÝỵỴzZ0123456789"
    "!\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~ ";

struct State {
  std::unique_ptr<Ort::Env> env;
  std::unique_ptr<Ort::Session> det;
  std::unique_ptr<Ort::Session> rec;
  std::vector<std::string> vocab;
  std::mutex lock;
  bool ready = false;
  char status[256] = "chưa nạp model OCR";
};

State& st() {
  static State s;
  return s;
}

void split_utf8(const char* s, std::vector<std::string>& out) {
  out.clear();
  while (*s) {
    unsigned char c = (unsigned char)*s;
    int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : 4;
    out.emplace_back(s, (size_t)n);
    s += n;
  }
}

double now_ms() {
  using namespace std::chrono;
  return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

/* Bilinear resize of a gray crop into a float CHW tensor (3 equal channels),
 * value = (pix/255 - mean[c]) / std[c]. */
void resize_norm(const uint8_t* src, int sw, int sh, int pitch, int dw, int dh,
                 const float mean[3], const float stdv[3], float* dst) {
  const float sx = (float)sw / (float)dw, sy = (float)sh / (float)dh;
  const size_t plane = (size_t)dw * dh;
  for (int y = 0; y < dh; y++) {
    float fy = ((float)y + 0.5f) * sy - 0.5f;
    if (fy < 0) fy = 0;
    int y0 = (int)fy;
    int y1 = y0 + 1 < sh ? y0 + 1 : sh - 1;
    float wy = fy - (float)y0;
    const uint8_t* r0 = src + (size_t)y0 * pitch;
    const uint8_t* r1 = src + (size_t)y1 * pitch;
    for (int x = 0; x < dw; x++) {
      float fx = ((float)x + 0.5f) * sx - 0.5f;
      if (fx < 0) fx = 0;
      int x0 = (int)fx;
      int x1 = x0 + 1 < sw ? x0 + 1 : sw - 1;
      float wx = fx - (float)x0;
      float top = r0[x0] + (r0[x1] - r0[x0]) * wx;
      float bot = r1[x0] + (r1[x1] - r1[x0]) * wx;
      float v = (top + (bot - top) * wy) / 255.0f;
      size_t i = (size_t)y * dw + x;
      dst[i] = (v - mean[0]) / stdv[0];
      dst[plane + i] = (v - mean[1]) / stdv[1];
      dst[2 * plane + i] = (v - mean[2]) / stdv[2];
    }
  }
}

struct Box {
  int x0, y0, x1, y1;
  float score;
};

std::vector<Box> detect(State& s, const uint8_t* gray, int w, int h, int pitch, int limit = kDetLimit) {
  float r = std::min(1.0f, (float)limit / (float)std::max(w, h));
  int nh = std::max(32, (int)std::lround(h * r / 32.0f) * 32);
  int nw = std::max(32, (int)std::lround(w * r / 32.0f) * 32);

  static const float mean[3] = {0.485f, 0.456f, 0.406f};
  static const float stdv[3] = {0.229f, 0.224f, 0.225f};
  std::vector<float> input((size_t)3 * nw * nh);
  resize_norm(gray, w, h, pitch, nw, nh, mean, stdv, input.data());

  Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
  const int64_t shape[4] = {1, 3, nh, nw};
  Ort::Value x = Ort::Value::CreateTensor<float>(mem, input.data(), input.size(), shape, 4);
  const char* in_names[] = {"x"};
  Ort::AllocatedStringPtr out_name = s.det->GetOutputNameAllocated(0, Ort::AllocatorWithDefaultOptions());
  const char* out_names[] = {out_name.get()};
  Ort::RunOptions run;
  /* The large search needs four times the memory of a subtitle: give it back. */
  if (limit > 1000) run.AddConfigEntry("memory.enable_memory_arena_shrinkage", "cpu:0");
  auto outs = s.det->Run(run, in_names, &x, 1, out_names, 1);
  const float* prob = outs[0].GetTensorData<float>();

  /* 4-connected components of prob > thresh */
  std::vector<int> label((size_t)nw * nh, 0);
  std::vector<int> stack;
  std::vector<Box> boxes;
  const float sxf = (float)w / nw, syf = (float)h / nh;
  int next = 0;
  for (int y = 0; y < nh; y++) {
    for (int x0 = 0; x0 < nw; x0++) {
      size_t i0 = (size_t)y * nw + x0;
      if (label[i0] || prob[i0] <= kDetThresh) continue;
      ++next;
      int bx0 = x0, bx1 = x0, by0 = y, by1 = y;
      double sum = 0;
      int cnt = 0;
      stack.clear();
      stack.push_back((int)i0);
      label[i0] = next;
      while (!stack.empty()) {
        int i = stack.back();
        stack.pop_back();
        int cx = i % nw, cy = i / nw;
        sum += prob[i];
        cnt++;
        bx0 = std::min(bx0, cx); bx1 = std::max(bx1, cx);
        by0 = std::min(by0, cy); by1 = std::max(by1, cy);
        const int nb[4][2] = {{cx - 1, cy}, {cx + 1, cy}, {cx, cy - 1}, {cx, cy + 1}};
        for (auto& p : nb) {
          if (p[0] < 0 || p[0] >= nw || p[1] < 0 || p[1] >= nh) continue;
          size_t j = (size_t)p[1] * nw + p[0];
          if (label[j] || prob[j] <= kDetThresh) continue;
          label[j] = next;
          stack.push_back((int)j);
        }
      }
      int bw = bx1 - bx0 + 1, bh = by1 - by0 + 1;
      if (std::min(bw, bh) < kMinSide) continue;
      float score = (float)(sum / cnt);
      if (score < kBoxThresh) continue;
      float d = (float)bw * bh * kUnclip / (2.0f * (bw + bh));
      Box b;
      b.x0 = std::max(0, (int)((bx0 - d) * sxf));
      b.y0 = std::max(0, (int)((by0 - d) * syf));
      b.x1 = std::min(w, (int)std::ceil((bx1 + 1 + d) * sxf));
      b.y1 = std::min(h, (int)std::ceil((by1 + 1 + d) * syf));
      b.score = score;
      if (b.x1 - b.x0 >= 6 && b.y1 - b.y0 >= 6) boxes.push_back(b);
    }
  }
  std::sort(boxes.begin(), boxes.end(), [](const Box& a, const Box& b) {
    int ra = (int)std::lround(a.y0 / 16.0), rb = (int)std::lround(b.y0 / 16.0);
    return ra != rb ? ra < rb : a.x0 < b.x0;
  });
  return boxes;
}

/* The column near the middle where cutting a long line hurts least: a gap
 * between words has the fewest edges. */
int quiet_column(const uint8_t* gray, int w, int h, int pitch) {
  const int a = w * 35 / 100, b = w * 65 / 100, half = std::max(2, h / 12);
  std::vector<int> edge((size_t)w, 0);
  for (int y = h / 8; y < h - h / 8; ++y) {
    const uint8_t* row = gray + (size_t)y * pitch;
    for (int x = std::max(1, a - half); x < std::min(w, b + half + 1); ++x) edge[x] += std::abs(row[x] - row[x - 1]);
  }
  int at = w / 2;
  long least = -1;
  for (int x = a; x < b; ++x) {
    long sum = 0;
    for (int k = -half; k <= half; ++k) sum += edge[x + k];
    if (least < 0 || sum < least) { least = sum; at = x; }
  }
  return at;
}

float read_piece(State& s, const uint8_t* gray, int w, int h, int pitch, std::vector<tm_screen::Glyph>& out) {
  int tw = (int)std::ceil((double)kRecH * w / h / 4.0) * 4;
  tw = std::max(32, std::min(tw, kRecMaxW));
  static const float mean[3] = {0.5f, 0.5f, 0.5f};
  static const float stdv[3] = {0.5f, 0.5f, 0.5f};
  std::vector<float> input((size_t)3 * tw * kRecH);
  resize_norm(gray, w, h, pitch, tw, kRecH, mean, stdv, input.data());

  Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
  const int64_t shape[4] = {1, 3, kRecH, tw};
  Ort::Value x = Ort::Value::CreateTensor<float>(mem, input.data(), input.size(), shape, 4);
  const char* in_names[] = {"image"};
  const char* out_names[] = {"logits"};
  auto outs = s.rec->Run(Ort::RunOptions{nullptr}, in_names, &x, 1, out_names, 1);
  auto info = outs[0].GetTensorTypeAndShapeInfo();
  auto dims = info.GetShape();
  const int steps = (int)dims[1], ncls = (int)dims[2];
  const float* lg = outs[0].GetTensorData<float>();

  const size_t first = out.size();
  double conf_sum = 0;
  int conf_n = 0, prev = -1;
  for (int t = 0; t < steps; t++) {
    const float* row = lg + (size_t)t * ncls;
    int best = 0;
    float mx = row[0];
    for (int c = 1; c < ncls; c++)
      if (row[c] > mx) { mx = row[c]; best = c; }
    if (best != 0) {
      double z = 0;
      for (int c = 0; c < ncls; c++) z += std::exp((double)(row[c] - mx));
      conf_sum += 1.0 / z;
      conf_n++;
      const float x = ((float)t + .5f) * (float)w / (float)steps;
      if (best != prev && best - 1 < (int)s.vocab.size()) {
        out.push_back({s.vocab[best - 1], x, (float)(1.0 / z)});
      } else if (best == prev && out.size() > first) {
        out.back().x += (x - out.back().x) * .5f;
      }
    }
    prev = best;
  }
  return conf_n ? (float)(conf_sum / conf_n) : 0.0f;
}

float recognize(State& s, const uint8_t* gray, int w, int h, int pitch, std::string& text,
                std::vector<tm_screen::Glyph>* where = nullptr) {
  std::vector<tm_screen::Glyph> all;
  float conf;
  if ((long)w * kRecH > (long)h * kRecMaxW * 11 / 10) {
    /* Squeezed into the model's width the letters would touch: read two halves. */
    const int cut = quiet_column(gray, w, h, pitch);
    const float a = read_piece(s, gray, cut, h, pitch, all);
    const size_t left = all.size();
    if (left && all.back().c != " ") all.push_back({" ", (float)cut, 1});
    const size_t from = all.size();
    const float b = read_piece(s, gray + cut, w - cut, h, pitch, all);
    for (size_t i = from; i < all.size(); ++i) all[i].x += (float)cut;
    if (from < all.size() && all[from].c == " ") all.erase(all.begin() + from);
    const size_t right = all.size() - std::min(from, all.size());
    conf = left + right ? (a * left + b * right) / (left + right) : 0.0f;
  } else {
    conf = read_piece(s, gray, w, h, pitch, all);
  }
  /* The alphabet has no (R) sign: "PlayStation@5". */
  auto letter = [](const std::string& c) { return c.size() > 1 || std::isalpha((unsigned char)c[0]); };
  for (size_t i = 1; i < all.size(); ++i)
    if (all[i].c == "@" && letter(all[i - 1].c) && (i + 1 == all.size() || !letter(all[i + 1].c))) all[i].c = "\u00AE";
  text.clear();
  for (const auto& g : all) text += g.c;
  if (where) *where = std::move(all);
  return conf;
}

}  // namespace

struct OcrThreadArg {
  OrtThreadWorkerFn fn;
  void* param;
  int priority;
};

static void* ocr_ort_thread_trampoline(void* p) {
  auto* arg = static_cast<OcrThreadArg*>(p);
  OrtThreadWorkerFn fn = arg->fn;
  void* param = arg->param;
  const int priority = arg->priority;
  delete arg;
  tm_thread_priority(priority);
  fn(param);
  return nullptr;
}

/* `priority` points to one of the two levels below. */
static const int k_voice_level = TM_VOICE_PRIORITY, k_read_level = TM_READ_PRIORITY;

static OrtCustomThreadHandle ocr_ort_create_thread(void* priority, OrtThreadWorkerFn fn, void* param) {
  pthread_t t{};
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setstacksize(&at, 2 * 1024 * 1024);
  auto* arg = new OcrThreadArg{fn, param, *static_cast<const int*>(priority)};
  if (pthread_create(&t, &at, ocr_ort_thread_trampoline, arg) != 0) {
    delete arg;
    pthread_attr_destroy(&at);
    return nullptr;
  }
  pthread_attr_destroy(&at);
  return reinterpret_cast<OrtCustomThreadHandle>(t);
}

static void ocr_ort_join_thread(OrtCustomThreadHandle h) {
  if (!h) return;
  pthread_join(reinterpret_cast<pthread_t>(const_cast<OrtCustomHandleType*>(h)), nullptr);
}

extern "C" int tm_ocr_init(const char* dir, int threads) {
  State& s = st();
  std::lock_guard<std::mutex> g(s.lock);
  if (s.ready) return 0;
  try {
    split_utf8(kVocab, s.vocab);
    int nthr = threads > 0 ? threads : 3;
    if (!s.env) {
      if (nthr > 1) {
        Ort::ThreadingOptions to;
        to.SetGlobalIntraOpNumThreads(nthr);
        to.SetGlobalInterOpNumThreads(1);
        to.SetGlobalSpinControl(0);
        to.SetGlobalCustomCreateThreadFn(ocr_ort_create_thread);
        to.SetGlobalCustomThreadCreationOptions(const_cast<int*>(&k_voice_level));
        to.SetGlobalCustomJoinThreadFn(ocr_ort_join_thread);
        s.env.reset(new Ort::Env(to, ORT_LOGGING_LEVEL_WARNING, "thuyetminh"));
      } else {
        s.env.reset(new Ort::Env(ORT_LOGGING_LEVEL_WARNING, "thuyetminh"));
      }
    }
    Ort::SessionOptions so;
    /* Threads of its own: in the shared pool, which the voices use, a line
     * waited for the sentence being spoken and took twice as long to read. */
    so.SetIntraOpNumThreads(nthr);
    so.SetInterOpNumThreads(1);
    so.SetCustomCreateThreadFn(ocr_ort_create_thread);
    so.SetCustomThreadCreationOptions(const_cast<int*>(&k_read_level));
    so.SetCustomJoinThreadFn(ocr_ort_join_thread);
    so.AddConfigEntry("session.load_model_format", "ORT");
    so.AddConfigEntry("session.intra_op.allow_spinning", "0");
    std::string d(dir);
    std::string det = d + "/det.ort", rec = d + "/rec.ort";
    s.det.reset(new Ort::Session(*s.env, det.c_str(), so));
    s.rec.reset(new Ort::Session(*s.env, rec.c_str(), so));
    s.ready = true;
    snprintf(s.status, sizeof s.status, "OCR sẵn sàng (%zu ký tự, %d luồng)", s.vocab.size(),
             threads);
    return 0;
  } catch (const std::exception& e) {
    snprintf(s.status, sizeof s.status, "nạp model OCR lỗi: %s", e.what());
  } catch (...) {
    snprintf(s.status, sizeof s.status, "nạp model OCR lỗi (không rõ)");
  }
  s.det.reset();
  s.rec.reset();
  return -1;
}

extern "C" int tm_ocr_ready(void) { return st().ready ? 1 : 0; }
extern "C" const char* tm_ocr_status(void) { return st().status; }

extern "C" int tm_ocr_run(const uint8_t* gray, int w, int h, int pitch, tm_ocr_line_t* out,
                          int max, tm_ocr_timing_t* timing) {
  State& s = st();
  std::lock_guard<std::mutex> g(s.lock);
  if (!s.ready || w < 8 || h < 8) return -1;
  try {
    double t0 = now_ms();
    std::vector<Box> boxes = detect(s, gray, w, h, pitch);
    double t1 = now_ms();
    int n = 0;
    std::string text;
    for (const Box& b : boxes) {
      if (n >= max) break;
      float conf = recognize(s, gray + (size_t)b.y0 * pitch + b.x0, b.x1 - b.x0, b.y1 - b.y0,
                             pitch, text);
      tm_ocr_line_t& L = out[n++];
      L.x0 = b.x0; L.y0 = b.y0; L.x1 = b.x1; L.y1 = b.y1;
      L.det = b.score;
      L.conf = conf;
      snprintf(L.text, sizeof L.text, "%s", text.c_str());
    }
    double t2 = now_ms();
    if (timing) {
      timing->det_ms = (float)(t1 - t0);
      timing->rec_ms = (float)(t2 - t1);
    }
    return n;
  } catch (const std::exception& e) {
    snprintf(s.status, sizeof s.status, "OCR lỗi: %s", e.what());
  } catch (...) {
    snprintf(s.status, sizeof s.status, "OCR lỗi (không rõ)");
  }
  return -1;
}

extern "C" int tm_ocr_find(const uint8_t* gray, int w, int h, int pitch, int limit, int (*out)[4], int max) {
  State& s = st();
  std::lock_guard<std::mutex> g(s.lock);
  if (!s.ready || w < 8 || h < 8) return -1;
  try {
    int n = 0;
    for (const Box& b : detect(s, gray, w, h, pitch, limit)) {
      if (n >= max) break;
      out[n][0] = b.x0; out[n][1] = b.y0; out[n][2] = b.x1; out[n][3] = b.y1;
      ++n;
    }
    return n;
  } catch (...) {
    return -1;
  }
}

extern "C" float tm_ocr_read(const uint8_t* gray, int w, int h, int pitch, char* out, int cap) {
  State& s = st();
  std::lock_guard<std::mutex> g(s.lock);
  out[0] = 0;
  if (!s.ready || w < 8 || h < 8) return 0;
  try {
    std::string text;
    const float conf = recognize(s, gray, w, h, pitch, text);
    snprintf(out, (size_t)cap, "%s", text.c_str());
    return conf;
  } catch (...) {
    return 0;
  }
}

std::vector<tm_screen::Line> tm_ocr_read_box(const uint8_t* gray, int pitch, int x0, int y0, int x1, int y1) {
  State& s = st();
  std::lock_guard<std::mutex> g(s.lock);
  if (!s.ready || x1 - x0 < 8 || y1 - y0 < 8) return {};
  try {
    std::string text;
    std::vector<tm_screen::Glyph> where;
    recognize(s, gray + (size_t)y0 * pitch + x0, x1 - x0, y1 - y0, pitch, text, &where);
    for (auto& c : where) c.x += (float)x0;
    return tm_screen::cut_line(where, x0, y0, x1, y1);
  } catch (...) {
    return {};
  }
}
