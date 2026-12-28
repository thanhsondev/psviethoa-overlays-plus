// Fixed-shape OPUS-MT en->vi inference. The packed file is produced by
// tools/build_local_mt.py. All execution stays in the translation worker.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "tm_local_mt.h"
#include "tm_service.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <vector>
#ifdef __AVX2__
#include <immintrin.h>
#endif

namespace {
constexpr int dim = 512, hidden = 2048, layers = 6, head = 64;
constexpr int vocab = 53685, pad = vocab - 1, limit = 96;
constexpr size_t pack_bytes = 73722944;
using Vec = std::array<float, dim>;
using Sequence = std::vector<Vec>;

uint32_t checksum(const unsigned char* p, size_t size) {
  uint32_t table[256];
  for (uint32_t i = 0; i < 256; ++i) {
    uint32_t x = i;
    for (int bit = 0; bit < 8; ++bit) x = (x >> 1) ^ ((x & 1) ? 0xedb88320u : 0);
    table[i] = x;
  }
  uint32_t crc = ~0u;
  while (size--) crc = table[(crc ^ *p++) & 255] ^ (crc >> 8);
  return ~crc;
}

struct Reader {
  const unsigned char* p;
  size_t left;

  const unsigned char* take(size_t n) {
    if (n > left) throw std::runtime_error("Tệp OPUS-MT bị thiếu dữ liệu");
    auto* start = p;
    p += n;
    left -= n;
    return start;
  }

  const float* floats(size_t n) {
    return reinterpret_cast<const float*>(take(n * sizeof(float)));
  }
};

// Signed 8-bit input and weight rows, quantized symmetrically to [-127,127].
// With abs(x) * sign(w,x) each adjacent pair fits in a signed 16-bit lane.
inline int dot8(const int8_t* x, const int8_t* w, int n) {
#ifdef __AVX2__
  __m256i acc = _mm256_setzero_si256();
  const __m256i ones = _mm256_set1_epi16(1);
  for (int i = 0; i < n; i += 32) {
    __m256i a = _mm256_loadu_si256((const __m256i*)(x + i));
    __m256i b = _mm256_loadu_si256((const __m256i*)(w + i));
    auto prod = _mm256_maddubs_epi16(_mm256_abs_epi8(a), _mm256_sign_epi8(b, a));
    acc = _mm256_add_epi32(acc, _mm256_madd_epi16(prod, ones));
  }
  __m128i sum = _mm_add_epi32(_mm256_castsi256_si128(acc), _mm256_extracti128_si256(acc, 1));
  sum = _mm_hadd_epi32(sum, sum);
  return _mm_cvtsi128_si32(_mm_hadd_epi32(sum, sum));
#else
  int sum = 0;
  for (int i = 0; i < n; ++i) sum += x[i] * w[i];
  return sum;
#endif
}

struct Linear {
  int rows, cols;
  const float *scale, *bias;
  const int8_t* weights;

  void load(Reader& r, int out, int in, bool with_bias = true) {
    rows = out;
    cols = in;
    scale = r.floats(rows);
    weights = reinterpret_cast<const int8_t*>(r.take(rows * cols));
    bias = with_bias ? r.floats(rows) : nullptr;
  }

  void run(const float* x, float* y) const {
    float peak = 1e-9f;
    for (int i = 0; i < cols; ++i) peak = std::max(peak, std::fabs(x[i]));
    const float factor = 127.f / peak;
    int8_t q[hidden];
    for (int i = 0; i < cols; ++i) q[i] = (int8_t)std::nearbyint(x[i] * factor);
    const float step = peak / 127.f;
    for (int i = 0; i < rows; ++i)
      y[i] = bias[i] + step * scale[i] * dot8(q, weights + i * cols, cols);
  }
};

struct Norm {
  const float *weight, *bias;

  void load(Reader& r) {
    weight = r.floats(dim);
    bias = r.floats(dim);
  }

  void residual(Vec& x, const Vec& z) const {
    float mean = 0, var = 0;
    for (int i = 0; i < dim; ++i) mean += (x[i] += z[i]);
    mean /= dim;
    for (float& v : x) {
      v -= mean;
      var += v * v;
    }
    float inv = 1.f / std::sqrt(var / dim + 1.e-5f);
    for (int i = 0; i < dim; ++i) x[i] = x[i] * inv * weight[i] + bias[i];
  }
};

struct Attention {
  Linear q, k, v, out;
  Norm norm;
  Sequence keys, values;

  void load(Reader& r) {
    for (auto* m : {&q, &k, &v, &out}) m->load(r, dim, dim);
    norm.load(r);
  }

  void prepare(const Sequence& input) {
    keys.resize(input.size());
    values.resize(input.size());
    for (size_t i = 0; i < input.size(); ++i) {
      k.run(input[i].data(), keys[i].data());
      v.run(input[i].data(), values[i].data());
    }
  }

  void run(Vec& x, bool append = false) {
    if (append) {
      k.run(x.data(), keys.emplace_back().data());
      v.run(x.data(), values.emplace_back().data());
    }
    Vec query, context{}, result;
    q.run(x.data(), query.data());
    for (int h = 0; h < dim; h += head) {
      float scores[limit], peak = -1.e30f, total = 0;
      for (size_t i = 0; i < keys.size(); ++i) {
        float score = 0;
        for (int j = h; j < h + head; ++j) score += query[j] * keys[i][j];
        scores[i] = score * .125f;
        peak = std::max(peak, scores[i]);
      }
      for (size_t i = 0; i < keys.size(); ++i)
        total += (scores[i] = std::exp(scores[i] - peak));
      for (size_t i = 0; i < keys.size(); ++i) {
        float weight = scores[i] / total;
        for (int j = h; j < h + head; ++j) context[j] += weight * values[i][j];
      }
    }
    out.run(context.data(), result.data());
    norm.residual(x, result);
  }
};

struct Layer {
  Attention self, cross;
  Linear up, down;
  Norm norm;

  void load(Reader& r, bool decoder) {
    self.load(r);
    if (decoder) cross.load(r);
    up.load(r, hidden, dim);
    down.load(r, dim, hidden);
    norm.load(r);
  }

  void feed_forward(Vec& x) const {
    float f[hidden];
    Vec result;
    up.run(x.data(), f);
    for (float& v : f) v /= 1.f + std::exp(-v);
    down.run(f, result.data());
    norm.residual(x, result);
  }
};

struct Model {
  std::unique_ptr<unsigned char[]> data;
  std::vector<std::string_view> pieces;
  struct Token { int id; float score; };
  std::unordered_map<std::string_view, Token> source;
  size_t longest = 0;
  Linear shared;
  const float *enc_pos, *dec_pos;
  Layer encoder[layers], decoder[layers];
  std::vector<float> logits;

  void load(const char* path) {
    std::unique_ptr<FILE, decltype(&fclose)> f(fopen(path, "rb"), fclose);
    if (!f) throw std::runtime_error("Thiếu models/mt/opus-en-vi.bin");
    struct Header { char magic[8]; uint32_t size, crc; } hdr;
    if (fread(&hdr, 1, sizeof hdr, f.get()) != sizeof hdr ||
        memcmp(hdr.magic, "TMOPUS01", 8) || hdr.size != pack_bytes - sizeof hdr)
      throw std::runtime_error("Sai phiên bản OPUS-MT");
    data.reset(new unsigned char[hdr.size]);
    if (fread(data.get(), 1, hdr.size, f.get()) != hdr.size || fgetc(f.get()) != EOF ||
        checksum(data.get(), hdr.size) != hdr.crc)
      throw std::runtime_error("Tệp OPUS-MT bị hỏng");
    Reader r{data.get(), hdr.size};
    pieces.reserve(vocab);
    source.reserve(32000);
    for (int id = 0; id < vocab; ++id) {
      float score;
      memcpy(&score, r.take(4), 4); // Variable-length records are unaligned.
      size_t n = *r.take(1);
      auto piece = pieces.emplace_back(reinterpret_cast<const char*>(r.take(n)), n);
      if (score < 0 && n) {
        source.emplace(piece, Token{id, score});
        longest = std::max(longest, n);
      }
    }
    r.take(r.left % 4);
    shared.load(r, vocab, dim, false);
    enc_pos = r.floats(limit * dim);
    for (auto& layer : encoder) layer.load(r, false);
    shared.bias = r.floats(vocab);
    dec_pos = r.floats(limit * dim);
    for (auto& layer : decoder) layer.load(r, true);
    if (r.left || pieces[3] != ">>vie<<" || pieces[pad] != "<pad>")
      throw std::runtime_error("Sai cấu trúc OPUS-MT");
    logits.resize(vocab);
  }

  // SentencePiece unigram Viterbi. Use Marian's joint vocabulary IDs, not
  // SentencePiece IDs. Normalize whitespace and common OCR punctuation.
  std::vector<int> encode(std::string_view line) const {
    constexpr std::string_view marker = "▁";
    std::string s;
    bool space = true;
    while (!line.empty()) {
      unsigned char c = line.front();
      if (c <= ' ') { space = true; line.remove_prefix(1); continue; }
      if (space) s += marker;
      space = false;
      if (line.starts_with("’") || line.starts_with("‘")) {
        s += '\'';
        line.remove_prefix(3);
      } else if (line.starts_with("“") || line.starts_with("”")) {
        s += '"';
        line.remove_prefix(3);
      } else {
        s += (char)c;
        line.remove_prefix(1);
      }
    }
    if (s.empty()) throw std::runtime_error("Không có chữ để dịch");
    struct Step { float score = -1.e30f; size_t prev = 0; int id = -1; };
    std::vector<Step> best(s.size() + 1);
    best[0].score = 0;
    for (size_t i = 0; i < s.size(); ++i) {
      if (i && best[i].id < 0) continue;
      size_t next = i + 1;
      while (next < s.size() && (s[next] & 0xc0) == 0x80) ++next;
      bool single = false;
      for (size_t j = next; j <= std::min(s.size(), i + longest); ++j) {
        auto it = source.find(std::string_view(s).substr(i, j - i));
        if (it == source.end()) continue;
        if (j == next) single = true;
        const auto& tok = it->second;
        float score = best[i].score + tok.score;
        if (score > best[j].score) best[j] = {score, i, tok.id};
      }
      if (!single && best[i].score - 30 > best[next].score)
        best[next] = {best[i].score - 30, i, 1};
    }
    std::vector<int> ids{0}; // EOS
    for (size_t i = s.size(); i; i = best[i].prev) {
      if (ids.size() >= limit - 1 || best[i].id < 0)
        throw std::runtime_error("Phụ đề vượt quá 94 token nguồn");
      ids.push_back(best[i].id);
    }
    ids.push_back(3); // >>vie<<
    std::reverse(ids.begin(), ids.end());
    return ids;
  }

  Vec embed(int id, const float* pos) const {
    Vec x;
    const float scale = shared.scale[id] * std::sqrt((float)dim);
    for (int i = 0; i < dim; ++i) x[i] = pos[i] + scale * shared.weights[id * dim + i];
    return x;
  }

  std::string translate(std::string_view line) {
    auto ids = encode(line);
    Sequence encoded;
    encoded.reserve(ids.size());
    for (size_t i = 0; i < ids.size(); ++i) encoded.push_back(embed(ids[i], enc_pos + i * dim));
    for (auto& layer : encoder) {
      layer.self.prepare(encoded);
      for (auto& x : encoded) {
        layer.self.run(x);
        layer.feed_forward(x);
      }
    }
    for (auto& layer : decoder) {
      layer.self.keys.clear();
      layer.self.values.clear();
      layer.cross.prepare(encoded);
    }
    int id = pad;
    std::string result;
    const int budget = std::min(limit, 12 + (int)ids.size() * 2);
    for (int step = 0; step < budget; ++step) {
      Vec x = embed(id, dec_pos + step * dim);
      for (auto& layer : decoder) {
        layer.self.run(x, true);
        layer.cross.run(x);
        layer.feed_forward(x);
      }
      shared.run(x.data(), logits.data());
      id = int(std::max_element(logits.begin(), logits.begin() + pad) - logits.begin());
      if (id == 0) {
        if (result.empty()) break;
        return result;
      }
      if (id == 1 || id == 3) break;
      auto piece = pieces[id];
      if (piece.starts_with("▁")) {
        if (!result.empty()) result += ' ';
        piece.remove_prefix(3);
      }
      result += piece;
    }
    throw std::runtime_error("OPUS-MT chưa dịch trọn câu");
  }
};

// The HTTP test route and live OCR share a single decoder. mt_lock is held for
// a whole translation, so state polling only ever takes info_lock.
std::mutex mt_lock;
std::unique_ptr<Model> model;
std::atomic<bool> loaded{false}, loading{false}, load_failed{false};

std::mutex info_lock;
std::string model_path = TM_MT_MODEL_PATH;
std::string model_error;

std::string current_path() {
  std::lock_guard<std::mutex> guard(info_lock);
  return model_path;
}

std::string last_error() {
  std::lock_guard<std::mutex> guard(info_lock);
  return model_error;
}

void set_error(const std::string& text) {
  std::lock_guard<std::mutex> guard(info_lock);
  model_error = text;
}

double now_ms() {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Needs mt_lock. Reads one byte of every page, 1 ms when all of them are in memory.
double touch_model_locked() {
  const double start = now_ms();
  const volatile unsigned char* p = model->data.get();
  for (size_t i = 0; i < pack_bytes; i += 4096) (void)p[i];
  return now_ms() - start;
}

double next_touch = 0;

// Needs mt_lock. Throws when the file is missing or damaged.
void load_model_locked() {
  if (model) return;
  struct Flag {
    Flag() { loading = true; }
    ~Flag() { loading = false; }
  } flag;
  auto next = std::make_unique<Model>();
  next->load(current_path().c_str());
  model = std::move(next);
  loaded = true;
  set_error("");
}
}  // namespace

bool tm_mt_loaded() { return loaded.load(); }
bool tm_mt_loading() { return loading.load(); }

// The first line of a game must not wait for the 70 MiB file.
void tm_mt_preload() {
  std::lock_guard<std::mutex> guard(mt_lock);
  if (load_failed) return;
  try {
    load_model_locked();
  } catch (const std::exception& e) {
    set_error(e.what());
    load_failed = true;
  }
}

// A big game needs the memory: pages nobody has used for some seconds are taken
// away, and the next line then waited 5 to 7 s for these 70 MB (The Witcher 3 on
// a PS5). Used every few seconds they stay. When they do not, the game is short of
// memory and reading them again and again would only make that worse.
void tm_mt_keep_warm() {
  std::unique_lock<std::mutex> guard(mt_lock, std::try_to_lock);
  if (!guard || !model || now_ms() < next_touch) return;
  const double took = touch_model_locked();
  next_touch = now_ms() + (took > 400 ? 20000 : 2500);
  if (took > 100) tm_log("AI dịch bị đẩy khỏi bộ nhớ, lấy lại trong %.0f ms (đang rảnh)", took);
}

void tm_mt_release() {
  std::lock_guard<std::mutex> guard(mt_lock);
  model.reset();
  loaded = false;
  load_failed = false;
  set_error("");
}

void tm_mt_set_model_path(const char* path) {
  if (!path || !path[0]) return;
  std::lock_guard<std::mutex> guard(mt_lock);
  if (current_path() == path) return;
  model.reset();
  loaded = false;
  load_failed = false;
  std::lock_guard<std::mutex> info(info_lock);
  model_path = path;
  model_error.clear();
}

bool tm_mt_load_failed() { return load_failed.load(); }

bool tm_mt_model_exists() {
  struct stat st{};
  return stat(current_path().c_str(), &st) == 0 && S_ISREG(st.st_mode) && st.st_size >= 64;
}

std::string tm_mt_status() {
  if (loaded.load()) return "sẵn sàng";
  if (loading.load()) return "đang nạp";
  const std::string error = last_error();
  if (!error.empty()) return error;
  if (!tm_mt_model_exists()) return "Thiếu models/mt/opus-en-vi.bin";
  return "chưa nạp (sẽ nạp khi có câu mới)";
}


bool tm_mt_translate(const std::string& src, std::string& text, std::string& error) {
  std::lock_guard<std::mutex> guard(mt_lock);
  text.clear();
  error.clear();
  if (src.empty() || src.size() > 512) {
    error = "Phụ đề trống hoặc quá dài";
    return false;
  }
  // Avoid re-reading a corrupt 70 MiB file for every subtitle. A release
  // (toggle scanning or switch mode) explicitly allows a retry.
  if (load_failed) {
    error = last_error();
    return false;
  }
  try {
    load_model_locked();
    const double back = touch_model_locked();
    if (back > 100) tm_log("AI dịch bị đẩy khỏi bộ nhớ, câu này phải chờ %.0f ms", back);
    text = model->translate(src);
    next_touch = now_ms() + 2500;
    return true;
  } catch (const std::exception& e) {
    error = e.what();
    if (!model) {
      set_error(error);
      load_failed = true;
    }
    return false;
  }
}
