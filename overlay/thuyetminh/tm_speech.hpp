/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <optional>
#include <deque>
#include <string>
#include <utility>
#include <vector>

namespace tm_speech {

// Only buffer text. Never evict the beginning of a conversation on bursts.
constexpr size_t max_pending = 32;

template<class T>
bool enqueue(std::deque<T>& pending, T job) {
  if (pending.size() >= max_pending) return false;
  pending.push_back(std::move(job));
  return true;
}

inline float live_speed(float selected, size_t waiting, double age_ms) {
  // Respect slower accessibility settings and avoid large jumps between voices.
  float factor = 1.0f;
  if (selected >= 1.0f) {
    if (waiting >= 3 || age_ms >= 1800) factor = 1.25f;
    else if (waiting || age_ms >= 650) factor = 1.12f;
  }
  return std::clamp(selected * factor, .5f, 2.5f);
}

// Worker-local cache for repeated commands. Store unscaled mono samples so
// volume changes still take effect. Only the worker accesses these entries.
class ClipCache {
  struct Clip {
    std::string voice, text;
    float speed;
    bool final;
    std::vector<float> samples;
  };
  std::deque<Clip> clips;
  size_t used = 0;
  static constexpr size_t capacity = (1024 * 1024) / sizeof(float);

 public:
  bool find(const std::string& voice, const std::string& text, float speed,
            bool final, std::vector<float>& wav) const {
    if (text.size() > 64) return false;
    for (auto it = clips.rbegin(); it != clips.rend(); ++it) {
      if (it->speed == speed && it->final == final && it->voice == voice && it->text == text) {
        wav = it->samples;
        return true;
      }
    }
    return false;
  }

  void remember(const std::string& voice, const std::string& text, float speed,
                bool final, const std::vector<float>& wav) {
    if (text.size() > 64 || wav.empty() || wav.size() > 48000) return;
    while (used + wav.size() > capacity || clips.size() >= 16) {
      used -= clips.front().samples.size();
      clips.pop_front();
    }
    clips.push_back({voice, text, speed, final, wav});
    used += wav.size();
  }
};

// One producer and one player. Cancellation invalidates audio already in
// synthesis as well as the waiting chunk and any in-progress playback.
template<class Item>
class Playback {
  std::mutex mu;
  std::condition_variable cv;
  std::optional<Item> next;

 public:
  std::atomic<uint32_t> generation{1};
  std::atomic<bool> busy{false};
  std::atomic<int> start_ms{-1};

  bool wait_for_slot(uint32_t gen) {
    std::unique_lock<std::mutex> lock(mu);
    cv.wait(lock, [&] { return gen != generation || !next; });
    return gen == generation;
  }

  bool publish(Item item) {
    std::lock_guard<std::mutex> lock(mu);
    if (item.gen != generation || next) return false;
    next = std::move(item);
    busy = true;
    cv.notify_all();
    return true;
  }

  template<class Clock>
  Item take(Clock now) {
    std::unique_lock<std::mutex> lock(mu);
    if (!next) busy = false;
    cv.wait(lock, [&] { return next.has_value(); });
    Item item = std::move(*next);
    next.reset();
    if (item.first_queued_us) start_ms = (int)((now() - item.first_queued_us) / 1000);
    cv.notify_all();
    return item;
  }

  void cancel() {
    std::lock_guard<std::mutex> lock(mu);
    ++generation;
    next.reset();
    start_ms = -1;
    busy = false;
    cv.notify_all();
  }
};

// Keep at most three 1024-frame blocks ahead of the output clock. Otherwise
// several seconds of sound can sit in TCP buffers after Stop or a game change.
inline int64_t wait_us(int64_t frames, int64_t elapsed_us) {
  return std::max<int64_t>(0, (frames - 2 * 1024) * 1000000 / 48000 - elapsed_us);
}

}  // namespace tm_speech
