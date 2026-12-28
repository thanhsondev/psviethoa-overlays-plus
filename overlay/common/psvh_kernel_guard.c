/* See psvh_kernel_guard.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include "psvh_kernel_guard.h"

#include <ps5/kernel.h>
#include <ps5/mdbg.h>

#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stddef.h>
#include <sys/types.h>
#include <unistd.h>

static pthread_mutex_t s_mu;
static pthread_once_t s_once = PTHREAD_ONCE_INIT;

static void init(void) {
  pthread_mutexattr_t a;
  pthread_mutexattr_init(&a);
  pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
#ifdef PTHREAD_PRIO_INHERIT
  /* The voice must not wait behind a background thread that gets no CPU. */
  pthread_mutexattr_setprotocol(&a, PTHREAD_PRIO_INHERIT);
#endif
  if (pthread_mutex_init(&s_mu, &a) != 0) {
    pthread_mutexattr_t plain;
    pthread_mutexattr_init(&plain);
    pthread_mutexattr_settype(&plain, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&s_mu, &plain);
    pthread_mutexattr_destroy(&plain);
  }
  pthread_mutexattr_destroy(&a);
}

void psvh_kernel_lock(void) {
  pthread_once(&s_once, init);
  pthread_mutex_lock(&s_mu);
}

void psvh_kernel_unlock(void) { pthread_mutex_unlock(&s_mu); }

/* The functions of the SDK under their own names. */
#define RAW(ret, name, params) extern ret name params
RAW(int32_t, raw_copyin, (const void *, intptr_t, size_t)) __asm__("kernel_copyin");
RAW(int32_t, raw_copyout, (intptr_t, void *, size_t)) __asm__("kernel_copyout");
RAW(intptr_t, raw_get_proc, (pid_t)) __asm__("kernel_get_proc");

int32_t kernel_copyin(const void *data, intptr_t kaddr, size_t len) {
  if (!psvh_kptr_ok((uint64_t)kaddr, len)) {
    errno = EFAULT;
    return -1;
  }
  psvh_kernel_lock();
  int32_t rc = raw_copyin(data, kaddr, len);
  psvh_kernel_unlock();
  return rc;
}

int32_t kernel_copyout(intptr_t kaddr, void *data, size_t len) {
  if (!psvh_kptr_ok((uint64_t)kaddr, len)) {
    errno = EFAULT;
    return -1;
  }
  psvh_kernel_lock();
  int32_t rc = raw_copyout(kaddr, data, len);
  psvh_kernel_unlock();
  return rc;
}

uint64_t kernel_getlong(intptr_t kaddr) {
  uint64_t value = 0;
  return kernel_copyout(kaddr, &value, sizeof value) ? 0 : value;
}

/* The SDK remembers where a process was and never looks again. The number of a
 * closed game is given to the next one, so the remembered place can belong to
 * something else by then. */
static int is_proc(intptr_t proc, pid_t pid) {
  int32_t seen = -1;
  return proc && kernel_copyout(proc + KERNEL_OFFSET_PROC_P_PID, &seen, sizeof seen) == 0 &&
         seen == (int32_t)pid;
}

intptr_t kernel_get_proc(pid_t pid) {
  if (pid <= 0) pid = getpid();
  psvh_kernel_lock();
  intptr_t proc = raw_get_proc(pid);
  if (proc && !is_proc(proc, pid)) {
    proc = 0;
    intptr_t next = 0;
    if (kernel_copyout(KERNEL_ADDRESS_ALLPROC, &next, sizeof next) != 0) next = 0;
    for (int i = 0; next && i < 4096; i++) {
      if (is_proc(next, pid)) {
        proc = next;
        break;
      }
      if (kernel_copyout(next, &next, sizeof next) != 0) break;
    }
    if (!proc) errno = ESRCH;
  }
  psvh_kernel_unlock();
  return proc;
}

/* For the SDK functions that look the process up themselves. */
static int remembered_right(pid_t pid) {
  if (pid <= 0 || pid == getpid()) return 1;
  const intptr_t proc = raw_get_proc(pid);
  return !proc || is_proc(proc, pid);
}

/* `name` must not be renamed twice, hence only # and ## on it. */
#define LOCKED(ret, name, params, args)                    \
  extern ret raw_##name params __asm__(#name);             \
  ret psvh_g_##name params {                               \
    psvh_kernel_lock();                                    \
    ret r = raw_##name args;                               \
    psvh_kernel_unlock();                                  \
    return r;                                              \
  }
#define LOCKED_PID(ret, name, params, args, bad)           \
  extern ret raw_##name params __asm__(#name);             \
  ret psvh_g_##name params {                               \
    psvh_kernel_lock();                                    \
    ret r = remembered_right(pid) ? raw_##name args : bad; \
    psvh_kernel_unlock();                                  \
    return r;                                              \
  }

extern int kernel_dynlib_obj(int pid, unsigned int handle, void *obj);

LOCKED(uint32_t, kernel_get_fw_version, (void), ())
LOCKED_PID(intptr_t, kernel_get_proc_ucred, (pid_t pid), (pid), 0)
LOCKED_PID(uint64_t, kernel_get_ucred_authid, (pid_t pid), (pid), 0)
LOCKED_PID(int32_t, kernel_set_ucred_authid, (pid_t pid, uint64_t id), (pid, id), -1)
LOCKED_PID(int, kernel_mprotect, (pid_t pid, intptr_t addr, size_t len, int prot), (pid, addr, len, prot), -1)
LOCKED_PID(int, kernel_dynlib_handle, (pid_t pid, const char *name, uint32_t *handle), (pid, name, handle), -1)
LOCKED_PID(int, kernel_dynlib_obj, (int pid, unsigned int handle, void *obj), (pid, handle, obj), -1)
LOCKED_PID(intptr_t, kernel_dynlib_resolve, (pid_t pid, uint32_t handle, const char *nid), (pid, handle, nid), 0)
LOCKED_PID(intptr_t, kernel_dynlib_mapbase_addr, (pid_t pid, uint32_t handle), (pid, handle), 0)
LOCKED(int, mdbg_copyin, (pid_t pid, const void *buf, intptr_t addr, size_t len), (pid, buf, addr, len))
LOCKED(int, mdbg_copyout, (pid_t pid, intptr_t addr, void *buf, size_t len), (pid, addr, buf, len))
LOCKED(void *, dlopen, (const char *path, int mode), (path, mode))
LOCKED(void *, dlsym, (void *handle, const char *name), (handle, name))
LOCKED(int, dlclose, (void *handle), (handle))
