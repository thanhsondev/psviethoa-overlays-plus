/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "../overlay/payload/psvh_ui_queue.hpp"
#include <cassert>
#include <cstdio>
#include <thread>
#include <vector>

static void pause_worker() { std::this_thread::yield(); }
static psvh::UiQueue ui{pause_worker};

int main() {
    std::atomic<bool> stop{false};
    std::atomic<int> walking{0};  // like PUI's traverse counter: must never see a writer
    int tree = 0, broken = 0;     // plain on purpose, guarded by the queue alone
    std::thread::id shell_id;
    std::thread shell([&] {
        shell_id = std::this_thread::get_id();
        while (!stop) {
            ui.pump();
            walking = 1;
            const int before = tree;
            for (volatile int i = 0; i < 200; i = i + 1) {}
            if (tree != before) ++broken;
            walking = 0;
        }
    });

    bool dropped = true;
    ui.now([&] { dropped = false; });  // no UI thread yet: skipped, not stuck
    assert(dropped);
    ui.enable(true);

    std::vector<int> order;
    bool wrong_thread = false, overlapped = false;
    for (int round = 0; round < 3000; ++round) {
        order.clear();
        for (int i = 0; i < 40; ++i)  // more than the queue holds: flushes by itself
            ui.later([&order, &tree, i] { order.push_back(i); ++tree; });
        int result = 0;
        ui.now([&] {
            wrong_thread |= std::this_thread::get_id() != shell_id;
            overlapped |= walking != 0;
            ui.now([&] { ui.later([&result] { result = 7; }); });  // nested calls run at once
            assert(result == 7 && ui.running());
            order.push_back(40);
        });
        assert(result == 7 && !ui.running() && order.size() == 41);
        for (int i = 0; i <= 40; ++i) assert(order[i] == i);
    }
    ui.flush();  // nothing queued: returns without waiting for a frame
    stop = true;
    shell.join();
    ui.flush();
    assert(!wrong_thread && !overlapped && !broken && tree == 3000 * 40);
    std::puts("PASS widget work runs in order, on the UI thread, never during a tree walk");
}
