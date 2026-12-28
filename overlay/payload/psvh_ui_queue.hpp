/* Hands drawing work from the overlay thread to the shell's UI thread.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <atomic>
#include <new>
#include <type_traits>

namespace psvh {

/* One producer (the overlay thread) and one consumer (the UI thread). The
 * producer waits while its jobs run, so both may use the same plain state. */
class UiQueue {
public:
    explicit constexpr UiQueue(void (*pause)()) : pause_(pause) {}

    /* Off: jobs are dropped, so nothing can wait for a UI thread that never comes. */
    void enable(bool on) { enabled_ = on; count_ = 0; }

    /* True inside a job. */
    bool running() const { return state_.load(std::memory_order_relaxed) == Running; }
    bool pending() const { return state_.load(std::memory_order_relaxed) == Pending; }

    /* Run with the next flush(). Capture by value: the caller's frame is gone by then. */
    template <class F> void later(F job) {
        static_assert(sizeof(F) <= sizeof(Job::data) && alignof(F) <= 16);
        static_assert(std::is_trivially_copyable_v<F> && std::is_trivially_destructible_v<F>);
        if (running()) { job(); return; }
        if (!enabled_) return;
        if (count_ == kJobs) flush();
        Job& slot = jobs_[count_++];
        ::new (slot.data) F(job);
        slot.call = [](void* data) { (*static_cast<F*>(data))(); };
    }

    /* Run in order after everything queued so far, and wait for it. */
    template <class F> void now(F&& job) {
        if (running()) { job(); return; }
        auto* p = &job;
        later([p] { (*p)(); });
        flush();
    }

    void flush() {
        if (!count_ || running()) return;
        state_.store(Pending, std::memory_order_release);
        while (state_.load(std::memory_order_acquire) != Idle) pause_();
    }

    /* UI thread only. Returns true if it did any work. */
    bool pump() {
        int expected = Pending;
        if (!state_.compare_exchange_strong(expected, Running, std::memory_order_acquire)) return false;
        for (int i = 0; i < count_; ++i) jobs_[i].call(jobs_[i].data);
        count_ = 0;
        state_.store(Idle, std::memory_order_release);
        return true;
    }

private:
    enum { Idle, Pending, Running };
    static constexpr int kJobs = 32;
    struct Job {
        void (*call)(void*);
        alignas(16) unsigned char data[96];
    };
    Job jobs_[kJobs] = {};
    int count_ = 0;
    bool enabled_ = false;
    std::atomic<int> state_{Idle};
    void (*pause_)();
};

}  // namespace psvh
