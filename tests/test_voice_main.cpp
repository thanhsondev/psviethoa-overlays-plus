/* SPDX-License-Identifier: GPL-3.0-or-later */
#undef NDEBUG
#include "../overlay/thuyetminh/tm_voice.hpp"
#include <cassert>
#include <chrono>
#include <cstdio>

int main() {
  using namespace tm_voice;
  const std::string phrase = "đi ngay, đừng quay lại. tôi sẽ chờ ở bên kia cầu. hãy nhớ mang theo chiếc chìa khóa nhé!";
  for (int mode = 0; mode < 3; ++mode) {
    auto parts = normalize_and_chunk(phrase, mode);
    std::string joined;
    for (auto& part : parts) {
      if (!joined.empty()) joined += ' ';
      joined += part;
    }
    assert(joined == phrase && parts.size() > 1);
    assert(normalize_and_chunk("ĐI!", mode).front() == "đi!");
  }
  assert(split_point("một hai ba") == std::string("một").size());
  assert(split_point("đđđ") == 2);
  assert(normalize_and_chunk("Chạy-ngay\tđi!", 0).front() == "chạy ngay đi!");
  std::string long_text;
  for (int i = 0; i < 200; ++i) long_text += "mau lên nào. ";
  auto chunks = normalize_and_chunk(long_text, 0);
  std::string rebuilt;
  for (const auto& chunk : chunks) {
    assert(chunk.size() <= 128);
    rebuilt += chunk + " ";
  }
  assert(rebuilt == long_text);
  std::puts("PASS phrase order, UTF-8, short commands");
  int errors = 0;
  auto start = std::chrono::steady_clock::now();
  for (int sr : {22050, 24000}) {
    std::vector<float> input(sr * 3 + 77, 0);
    for (size_t i = 0; i < input.size(); ++i)
      input[i] = .4f * std::sin(6.2831853 * 210 * i / sr);
    input.front() = .75f;
    input.back() = -.75f;
    for (float rate : {.5f, .75f, 1.f, 1.25f, 1.5f, 1.75f, 2.f, 2.5f}) {
      auto out = pstranslate_time_stretch(input, rate, sr);
      if (out.size() != (size_t)std::llround(input.size() / (double)rate) ||
          out.front() != input.front() || out.back() != input.back()) ++errors;
      int rising = 0;
      for (size_t i = 1; i < out.size(); ++i) {
        assert(std::isfinite(out[i]) && std::abs(out[i]) <= .76f);
        rising += out[i-1] < 0 && out[i] >= 0;
      }
      assert(std::abs((double)rising * sr / out.size() - 210) < 8);
    }
    for (int n : {0, 1, 3, 30, 100, 500, 1100, 1500, 2021, 8000}) {
      for (float rate : {.5f, 1.25f, 2.5f}) {
        auto out = pstranslate_time_stretch(std::vector<float>(n), rate, sr);
        for (auto x : out) assert(x == 0.f);
      }
    }
  }
  {
    // Syllables with sharp onsets, pauses in between, at the level of a quiet and a loud voice.
    auto speech = [](int sr, float level) {
      std::vector<float> wav(sr * 4);
      for (size_t i = 0; i < wav.size(); ++i) {
        const double t = (double)i / sr, syllable = std::fmod(t, .25);
        if (std::fmod(t, 1.5) > 1.2) continue;
        double v = 0;
        for (int h = 1; h <= 12; ++h) v += std::cos(6.283185307 * 170 * h * t) / h;
        wav[i] = (float)(level * v * std::exp(-syllable * 14));
      }
      return wav;
    };
    for (int sr : {22050, 24000}) {
      float last = 0;
      for (int volume : {0, 40, 100, 200, 300, 900}) {
        for (float level : {.03f, .2f}) {
          auto wav = speech(sr, level);
          const auto loud = tm_voice::set_loudness(wav, sr, volume);
          for (float x : wav) assert(std::isfinite(x) && std::fabs(x) < 1.f);
          for (size_t i = (size_t)(1.21 * sr); i < (size_t)(1.49 * sr); ++i) assert(wav[i] == 0.f);
          if (level == .2f) {
            assert(volume == 900 ? loud.after == last : loud.after > last || volume == 0);
            last = loud.after;
          }
          if (volume == 100) assert(loud.after > .17f && loud.after < .25f);
          if (sr == 24000) std::printf("  volume %3d: %.3f -> %.3f\n", volume, loud.before, loud.after);
        }
      }
    }
    for (size_t n : {0, 1, 7, 61, 500}) {
      std::vector<float> wav(n, .9f), quiet(n, 0.f);
      tm_voice::set_loudness(wav, 24000, 300);
      tm_voice::set_loudness(quiet, 24000, 300);
      for (float x : wav) assert(std::fabs(x) < 1.f);
      for (float x : quiet) assert(x == 0.f);
    }
    std::puts("PASS voice loudness, peaks, pauses and volume range");
  }
  double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  std::printf("WSOLA: %d/16 length or edge errors, %.1f ms total\n", errors, ms);
  return errors ? 1 : 0;
}
