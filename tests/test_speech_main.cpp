/* SPDX-License-Identifier: GPL-3.0-or-later */
#undef NDEBUG
#include "../overlay/thuyetminh/tm_speech.hpp"
#include <cassert>
#include <cstdio>
#include <thread>

int main() {
  using namespace tm_speech;
  std::deque<int> lines;
  for (int i = 0; i < 32; ++i) assert(enqueue(lines, i));
  assert(!enqueue(lines, 32));
  for (int i = 0; i < 32; ++i) {
    assert(lines.front() == i);
    lines.pop_front();
  }
  std::puts("PASS FIFO bursts and explicit overflow");
  assert(live_speed(.75f, 8, 3000) == .75f);
  assert(live_speed(1.5f, 0, 100) == 1.5f);
  assert(live_speed(1.5f, 0, 850) > 1.5f);
  assert(live_speed(1.f, 4, 0) == 1.25f);
  assert(live_speed(2.4f, 1, 0) == 2.5f);
  std::puts("PASS speed limits and catch-up");
  int64_t now = 0;
  for (int64_t i = 0; i < 48000 * 60; i += 1024) {
    now += wait_us(i, now);
    assert((i + 1024) * 1000000 / 48000 - now <= 64001);
  }
  assert(wait_us(1024, 500000) == 0);
  std::puts("PASS 60s simulated PCM clock");

  ClipCache cache;
  std::vector<float> out, samples(48000, .25f);
  cache.remember("voice1", "đi!", 2.f, true, samples);
  assert(cache.find("voice1", "đi!", 2.f, true, out) && out == samples);
  assert(!cache.find("voice2", "đi!", 2.f, true, out));
  assert(!cache.find("voice1", "đi!", 1.f, true, out));
  assert(!cache.find("voice1", "đi!", 2.f, false, out));
  assert(!cache.find("voice1", "dừng!", 2.f, true, out));
  for (int i = 0; i < 5; ++i) cache.remember("voice1", std::to_string(i), 2.f, true, samples);
  assert(!cache.find("voice1", "đi!", 2.f, true, out));
  assert(cache.find("voice1", "4", 2.f, true, out));
  std::puts("PASS clip cache keys and memory bound");

  struct Clip { uint32_t gen; int64_t first_queued_us; int index; };
  Playback<Clip> p;
  auto clock = [] { return 500000; };
  assert(p.publish({1, 120000, 0}));
  assert(p.take(clock).index == 0 && p.start_ms == 380);
  assert(p.publish({1, 0, 1}));
  assert(!p.publish({1, 0, 2}));
  std::thread synth([&] { assert(!p.wait_for_slot(1)); });
  p.cancel();
  synth.join();
  assert(!p.busy && p.start_ms == -1 && p.generation != 1);
  assert(!p.publish({1, 0, 3}));
  assert(p.publish({2, 10000, 4}));
  assert(p.take(clock).index == 4 && p.start_ms == 490);
  std::puts("PASS stop during playback, blocked producer, stale result, restart");
  std::thread producer([&] {
    for (int i = 0; i < 1000; ++i) {
      assert(p.wait_for_slot(2));
      assert(p.publish({2, 0, i}));
    }
  });
  for (int i = 0; i < 1000; ++i) assert(p.take(clock).index == i);
  producer.join();
  std::puts("PASS 1000 concurrent handoffs in order");
}
