/* Kernel memory, one thread at a time.
 *
 * The SDK reads and writes kernel memory through one pipe and one socket pair
 * per process: a call first points the pipe at an address, then moves the data.
 * Two threads doing that at once swap addresses, and a write lands somewhere
 * else in the kernel. mdbg_copyout() is hit as well, it changes the credentials
 * of the process through the same pipe on every call.
 *
 * Both build scripts include this file before everything else, so the names
 * below always mean the locked versions, and refuse an object that still calls
 * the SDK directly. A new kernel call needs one line here and one in the .c.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stdint.h>

#define kernel_copyin              psvh_g_kernel_copyin
#define kernel_copyout             psvh_g_kernel_copyout
#define kernel_getlong             psvh_g_kernel_getlong
#define kernel_get_proc            psvh_g_kernel_get_proc
#define kernel_get_proc_ucred      psvh_g_kernel_get_proc_ucred
#define kernel_get_ucred_authid    psvh_g_kernel_get_ucred_authid
#define kernel_set_ucred_authid    psvh_g_kernel_set_ucred_authid
#define kernel_get_fw_version      psvh_g_kernel_get_fw_version
#define kernel_mprotect            psvh_g_kernel_mprotect
#define kernel_dynlib_handle       psvh_g_kernel_dynlib_handle
#define kernel_dynlib_obj          psvh_g_kernel_dynlib_obj
#define kernel_dynlib_resolve      psvh_g_kernel_dynlib_resolve
#define kernel_dynlib_mapbase_addr psvh_g_kernel_dynlib_mapbase_addr
#define mdbg_copyin                psvh_g_mdbg_copyin
#define mdbg_copyout               psvh_g_mdbg_copyout
#define dlopen                     psvh_g_dlopen
#define dlsym                      psvh_g_dlsym
#define dlclose                    psvh_g_dlclose

#ifdef __cplusplus
extern "C" {
#endif

/* Hold these around a change of credentials and the work that needs it, so no
 * other thread saves or restores the wrong ones. The same thread may nest. */
void psvh_kernel_lock(void);
void psvh_kernel_unlock(void);

#ifdef __cplusplus
}
#endif

/* The whole range lies in the kernel half. Anything else panics the console. */
static inline int psvh_kptr_ok(uint64_t addr, uint64_t len) {
  return len && len < (1ull << 40) && (addr >> 47) == 0x1ffffull &&
         ((addr + len - 1) >> 47) == 0x1ffffull;
}

/* Physical memory that can hold a picture or a page table: below 64 GB, and not
 * the device registers under 4 GB, where even a read can stop the console. */
static inline int psvh_phys_ok(uint64_t addr, uint64_t len) {
  const uint64_t top = 1ull << 36, dev = 0xf0000000ull, dev_end = 0x100000000ull;
  if (!addr || !len || len > top || addr > top - len) return 0;
  return addr + len <= dev || addr >= dev_end;
}
