/* What psvh_kernel_guard.c needs of the PS5 SDK, for the test on the PC. */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
extern const intptr_t KERNEL_ADDRESS_ALLPROC;
extern const intptr_t KERNEL_OFFSET_PROC_P_PID;
uint32_t kernel_get_fw_version(void);
int32_t kernel_copyin(const void *data, intptr_t kaddr, size_t len);
int32_t kernel_copyout(intptr_t kaddr, void *data, size_t len);
uint64_t kernel_getlong(intptr_t kaddr);
intptr_t kernel_get_proc(pid_t pid);
intptr_t kernel_get_proc_ucred(pid_t pid);
uint64_t kernel_get_ucred_authid(pid_t pid);
int32_t kernel_set_ucred_authid(pid_t pid, uint64_t id);
int kernel_mprotect(pid_t pid, intptr_t addr, size_t len, int prot);
int kernel_dynlib_handle(pid_t pid, const char *name, uint32_t *handle);
intptr_t kernel_dynlib_resolve(pid_t pid, uint32_t handle, const char *nid);
intptr_t kernel_dynlib_mapbase_addr(pid_t pid, uint32_t handle);
