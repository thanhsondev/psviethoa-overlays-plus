// The lock around the kernel functions of the SDK, against a fake kernel that
// is as easy to break as the real one: one shared channel, no lock of its own.
#undef NDEBUG
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <map>
#include <thread>
#include <vector>
#include <errno.h>
#include <pthread.h>
#include <unistd.h>

extern "C" {
#include "../overlay/common/psvh_kernel_guard.h"
#include "../overlay/common/psvh_kernel_guard.c"
}

constexpr intptr_t kBase = (intptr_t)0xffff900000000000ull;
extern "C" const intptr_t KERNEL_ADDRESS_ALLPROC = kBase + 8;
extern "C" const intptr_t KERNEL_OFFSET_PROC_P_PID = 0xbc;

static unsigned char g_kernel[0x8000];
static std::atomic<intptr_t> g_channel;
static std::atomic<int> g_inside, g_mixed, g_outside, g_calls;
static std::map<int, intptr_t> g_remembered;   // the SDK never forgets
static const intptr_t kAuth = kBase + 0x7000;

struct Step {
  Step() { if (g_inside++) g_mixed++; }
  ~Step() { g_inside--; }
};

static int move(intptr_t kaddr, void* data, size_t len, bool in) {
  Step step;
  g_calls++;
  g_channel = kaddr;
  std::this_thread::yield();   // the system call between pointing and moving
  const intptr_t at = g_channel - kBase;
  if (at < 0 || at + (intptr_t)len > (intptr_t)sizeof g_kernel) { g_outside++; return -1; }
  if (in) memcpy(g_kernel + at, data, len); else memcpy(data, g_kernel + at, len);
  return 0;
}

#define SDK(ret, fake, name, params) extern "C" ret fake params __asm__(name); extern "C" ret fake params
SDK(int32_t, sdk_copyin, "kernel_copyin", (const void* d, intptr_t k, size_t n)) { return move(k, (void*)d, n, true); }
SDK(int32_t, sdk_copyout, "kernel_copyout", (intptr_t k, void* d, size_t n)) { return move(k, d, n, false); }
SDK(intptr_t, sdk_get_proc, "kernel_get_proc", (pid_t pid)) {
  auto it = g_remembered.find((int)pid);
  if (it != g_remembered.end()) return it->second;
  intptr_t p = 0;
  sdk_copyout(KERNEL_ADDRESS_ALLPROC, &p, sizeof p);
  while (p) {
    int32_t seen = 0;
    sdk_copyout(p + KERNEL_OFFSET_PROC_P_PID, &seen, sizeof seen);
    if (seen == (int32_t)pid) return g_remembered[(int)pid] = p;
    sdk_copyout(p, &p, sizeof p);
  }
  return 0;
}
SDK(uint64_t, sdk_get_auth, "kernel_get_ucred_authid", (pid_t)) { uint64_t v = 0; sdk_copyout(kAuth, &v, sizeof v); return v; }
SDK(int32_t, sdk_set_auth, "kernel_set_ucred_authid", (pid_t, uint64_t v)) { return sdk_copyin(&v, kAuth, sizeof v); }
SDK(int, sdk_mdbg_out, "mdbg_copyout", (pid_t, intptr_t, void* d, size_t n)) {
  const uint64_t old = sdk_get_auth(0);   // like the SDK: other credentials for one call
  sdk_set_auth(0, 0xdeb);
  memset(d, 7, n);
  sdk_set_auth(0, old);
  return 0;
}
SDK(int, sdk_mdbg_in, "mdbg_copyin", (pid_t, const void*, intptr_t, size_t)) { return 0; }
SDK(uint32_t, sdk_fw, "kernel_get_fw_version", (void)) { return 0x12700000; }
SDK(intptr_t, sdk_ucred, "kernel_get_proc_ucred", (pid_t pid)) { return sdk_get_proc(pid) + 0x40; }
SDK(int, sdk_mprotect, "kernel_mprotect", (pid_t, intptr_t, size_t, int)) { return 0; }
SDK(int, sdk_handle, "kernel_dynlib_handle", (pid_t, const char*, uint32_t* h)) { *h = 3; return 0; }
SDK(int, sdk_obj, "kernel_dynlib_obj", (int, unsigned, void*)) { return 0; }
SDK(intptr_t, sdk_resolve, "kernel_dynlib_resolve", (pid_t, uint32_t, const char*)) { return 0x1000; }
SDK(intptr_t, sdk_mapbase, "kernel_dynlib_mapbase_addr", (pid_t pid, uint32_t)) { return sdk_get_proc(pid) & 0xffff; }
SDK(void*, sdk_dlopen, "dlopen", (const char*, int)) { uint64_t v; sdk_copyout(kAuth, &v, sizeof v); return g_kernel; }
SDK(void*, sdk_dlsym, "dlsym", (void* h, const char*)) { uint64_t v; sdk_copyout(kAuth, &v, sizeof v); return h; }
SDK(int, sdk_dlclose, "dlclose", (void*)) { return 0; }

static void put(intptr_t at, const void* v, size_t n) { memcpy(g_kernel + (at - kBase), v, n); }
static void process(intptr_t at, int32_t pid, intptr_t next) {
  put(at, &next, sizeof next);
  put(at + KERNEL_OFFSET_PROC_P_PID, &pid, sizeof pid);
}

// Two threads with their own cell: each must read back what it wrote.
template <class In, class Out>
static int damage(In in, Out out, int rounds) {
  std::atomic<int> wrong{0};
  std::vector<std::thread> threads;
  for (int t = 0; t < 2; t++)
    threads.emplace_back([&, t] {
      const intptr_t cell = kBase + 0x4000 + t * 64;
      for (uint64_t i = 1; i <= (uint64_t)rounds; i++) {
        const uint64_t v = i * 2 + t;
        uint64_t back = 0;
        in(&v, cell, sizeof v);
        out(cell, &back, sizeof back);
        if (back != v) wrong++;
      }
    });
  for (auto& t : threads) t.join();
  return wrong;
}

static void test_lock() {
  // The fault itself: without the lock the fake kernel gets damaged.
  int wrong = 0;
  for (int i = 0; i < 200 && !wrong; i++) wrong = damage(sdk_copyin, sdk_copyout, 2000);
  assert(wrong && g_mixed);

  g_mixed = g_outside = 0;
  assert(damage(psvh_g_kernel_copyin, psvh_g_kernel_copyout, 20000) == 0);
  assert(!g_mixed && !g_outside);
}

// Voice and picture at the same time, as in the engine.
static void test_credentials() {
  const uint64_t normal = 0x4800000000000010ull, raised = 0x4801000000000013ull;
  put(kAuth, &normal, sizeof normal);
  g_mixed = 0;
  std::atomic<bool> stop{false};
  std::thread picture([&] {
    char b[64];
    while (!stop) assert(mdbg_copyout(5, 0x1000, b, sizeof b) == 0 && b[9] == 7);
  });
  std::thread modules([&] { while (!stop) dlsym(dlopen("x", 0), "y"); });
  for (int i = 0; i < 3000; i++) {
    psvh_kernel_lock();
    const uint64_t old = kernel_get_ucred_authid(1);
    assert(old == normal);
    kernel_set_ucred_authid(1, raised);
    std::this_thread::yield();
    assert(kernel_get_ucred_authid(1) == raised);
    kernel_set_ucred_authid(1, old);
    psvh_kernel_unlock();
  }
  stop = true;
  picture.join();
  modules.join();
  assert(!g_mixed && kernel_get_ucred_authid(1) == normal);
}

static void test_addresses() {
  uint64_t v = 1;
  const int before = g_calls;
  for (uint64_t bad : {0ull, 0x1000ull, 0x7fffffffffffull, 0x800000000000ull, 0xdeadbeefdeadbeefull, 0x7fff900000000000ull}) {
    errno = 0;
    assert(kernel_copyout((intptr_t)bad, &v, 8) == -1 && errno == EFAULT);
    assert(kernel_copyin(&v, (intptr_t)bad, 8) == -1 && kernel_getlong((intptr_t)bad) == 0);
  }
  assert(kernel_copyout(kBase, &v, 0) == -1);
  assert(kernel_copyout((intptr_t)0xfffffffffffffffcull, &v, 8) == -1);   // runs past the end
  assert(g_calls == before);   // none of them reached the kernel

  assert(psvh_phys_ok(0x1000, 4096) && psvh_phys_ok(0x100000000ull, 1 << 20) && psvh_phys_ok(0x47f000000ull, 16384));
  assert(!psvh_phys_ok(0, 4096) && !psvh_phys_ok(0xfdd80000ull, 8) && !psvh_phys_ok(0xefffffffull, 2));
  assert(!psvh_phys_ok(1ull << 36, 1) && !psvh_phys_ok((1ull << 36) - 4, 8) && !psvh_phys_ok(~0ull, 4096));
}

static void test_reused_number() {
  const intptr_t shell = kBase + 0x1000, game = kBase + 0x2000, next_game = kBase + 0x3000;
  const intptr_t first = shell;
  process(shell, 60, game);
  process(game, 231, 0);
  put(KERNEL_ADDRESS_ALLPROC, &first, sizeof first);
  assert(kernel_get_proc(231) == game && kernel_dynlib_mapbase_addr(231, 0) == 0x2000);

  // The game is closed; the next one gets its number, its old place somebody else.
  process(shell, 60, next_game);
  process(next_game, 231, 0);
  process(game, 77, 0);
  assert(sdk_get_proc(231) == game);          // the SDK still says the old place
  assert(kernel_get_proc(231) == next_game);
  assert(kernel_dynlib_mapbase_addr(231, 0) == 0 && kernel_get_proc_ucred(231) == 0 && kernel_mprotect(231, 0, 1, 1) == -1);
  assert(kernel_get_proc(60) == shell && kernel_dynlib_resolve(60, 1, "n") == 0x1000);

  process(shell, 60, 0);
  errno = 0;
  assert(kernel_get_proc(231) == 0 && errno == ESRCH);
  process(shell, 60, shell);                  // a damaged list must not hang
  assert(kernel_get_proc(231) == 0);
}

int main() {
  test_addresses();
  test_lock();
  test_credentials();
  test_reused_number();
  puts("PASS kernel access: one thread at a time, bad addresses and reused process numbers refused");
}
