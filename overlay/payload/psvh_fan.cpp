/* PSVIETHOA: ghi de nhiet do muc tieu cua quat PS5. Xem psvh_fan.hpp.
 *
 * Cong thuc ioctl lay tu src/sm_fan.c cua ShadowMount+ (chay that tren may
 * nay nhieu thang):
 *
 *   mo    : open("/dev/icc_fan", O_RDWR)
 *   doc   : ioctl(fd, 0xC01C8F08, cfg)   cfg = 28 byte, cfg[2] = 0 (selector)
 *   ghi   : ioctl(fd, 0xC01C8F07, cfg)   nhiet do muc tieu nam o cfg[5]
 *   kiem  : doc lai, so cfg[5] co dung khong — khong tin lenh ghi suong
 */
#include "psvh_fan.hpp"
#include "../common/log.h"

#include <stdio.h>
#include <string.h>

extern "C" long __syscall(long n, ...);

#define FAN_DEVICE "/dev/icc_fan"
#define FAN_GET_AUTOSERVO 0xC01C8F08UL
#define FAN_SET_AUTOSERVO 0xC01C8F07UL
#define FAN_CONFIG_SIZE 28u
#define FAN_SELECTOR_OFFSET 2u
#define FAN_TARGET_OFFSET 5u

static int s_applied_target = 0;  // Last confirmed override. Zero means no verified override.
static int s_system_target = 0;
static bool s_restore_pending = false; // Includes SET succeeded but readback failed.
static bool s_engaged = false;
static int s_retry = 0;
static FanStatus s_status = FAN_SYSTEM;

/* Muc tieu GOC cua he thong phai song qua cac lan nap chong overlay: ban
 * moi nap len doc phan cung se thay muc tieu ban cu de lai (vd 71) va tuong
 * nham do la muc goc (that ra 87). Nen ghi muc goc vao /system_tmp — thu muc
 * nay tu xoa khi khoi dong lai, dung luc phan cung cung ve muc goc. */
#define FAN_SYS_FILE "/system_tmp/psvh_fan_system_target"

static void sys_target_load(void) {
    if (s_system_target != 0) return;
    long fd = __syscall(5 /* SYS_open */, FAN_SYS_FILE, 0 /* O_RDONLY */, 0);
    if (fd < 0) return;
    char buf[8] = {0};
    long n = __syscall(3 /* SYS_read */, fd, buf, sizeof(buf) - 1);
    __syscall(6 /* SYS_close */, fd);
    int v = 0;
    for (long i = 0; i < n && buf[i] >= '0' && buf[i] <= '9'; i++) v = v * 10 + (buf[i] - '0');
    if (v >= 50 && v <= 99 && n >= 2 && n <= 3 && (n == 2 || buf[2] == '\n')) {
        s_system_target = v;
        LOG_INFO("[FAN] muc tieu goc lay tu %s: %d C", FAN_SYS_FILE, v);
    }
}

static bool sys_target_store(int v) {
    long fd = __syscall(5, FAN_SYS_FILE, 0x0001 | 0x0200 | 0x0400 /* WRONLY|CREAT|TRUNC */, 0666);
    if (fd < 0) return false;
    char buf[8];
    int n = snprintf(buf, sizeof(buf), "%d\n", v);
    bool ok = __syscall(4 /* SYS_write */, fd, buf, (long)n) == n;
    __syscall(6, fd);
    if (!ok) __syscall(10 /* SYS_unlink */, FAN_SYS_FILE);
    return ok;
}

static int fan_read_target(int fd, unsigned char* config_out) {
    memset(config_out, 0, FAN_CONFIG_SIZE);
    config_out[FAN_SELECTOR_OFFSET] = 0;
    if (__syscall(54 /* SYS_ioctl */, fd, FAN_GET_AUTOSERVO, config_out) != 0)
        return -1;
    return (int)config_out[FAN_TARGET_OFFSET];
}

// Save a valid factory setting before the first override. Never raise it.
static bool fan_write_target(int target_c) {
    long fd = __syscall(5, FAN_DEVICE, 2 /* O_RDWR */, 0);
    if (fd < 0) return false;
    unsigned char config[FAN_CONFIG_SIZE];
    int current = fan_read_target((int)fd, config);
    bool ok = current >= 50 && current <= 99;
    if (ok && !s_system_target) {
        sys_target_load();
        if (!s_system_target) {
            ok = sys_target_store(current);
            if (ok) s_system_target = current;
        }
    }
    if (ok) {
        if (target_c > s_system_target) target_c = s_system_target;
        if (current != target_c) {
            config[FAN_TARGET_OFFSET] = (unsigned char)target_c;
            ok = __syscall(54, (int)fd, FAN_SET_AUTOSERVO, config) == 0;
            if (ok) {
                s_restore_pending = true;
                ok = fan_read_target((int)fd, config) == target_c;
                if (!ok) s_applied_target = 0;
            }
        }
        if (ok) {
            s_restore_pending = target_c != s_system_target;
            s_applied_target = s_restore_pending ? target_c : 0;
        }
    }
    __syscall(6, fd);
    return ok;
}

/* Do tren may that 2026-11-22 (Ghost of Yotei):
 *  - Bo autoservo do cam bien SoC, HUD hien CPU; CPU nong hon SoC 4..16 C tuy
 *    tai, nen tru mot do lech co dinh luon sai luc tai doi.
 *  - Autoservo gan nhu bat/tat: SoC vuot muc tieu -> quat 100% sau ~5 s; SoC
 *    xuong duoi -> van giu 100% them ~10 s roi ve 19-33%.
 *  - Muc tieu 50 bi may phot lo (SoC 70, quat dung 33%); 59-60 thi an.
 * Nen bam thang theo CPU: CPU >= muc tieu -> ep quat (muc tieu SoC = SoC - 3,
 * bam theo SoC de quat khong tu nha giua chung); CPU <= muc tieu - 3 -> tra
 * muc tieu goc ngay de quat nha som. Giua hai nguong thi giu trang thai cu. */
#define FAN_SERVO_FLOOR 58        /* muc tieu SoC thap nhat dam ghi (50 bi bo qua) */
#define FAN_RELEASE_BAND 3        /* CPU xuong duoi muc tieu bay nhieu thi nha */
#define FAN_TRAIL_BELOW 3         /* luc ep: muc tieu SoC = SoC - 3 */
#define FAN_TRAIL_TICKS 3         /* luc ep: chinh lai toi da 3 s mot lan */

static bool fan_release() {
    s_engaged = false;
    if (!s_restore_pending) return true;
    if (s_system_target && fan_write_target(s_system_target)) {
        LOG_INFO("[FAN] restored system target %d C", s_system_target);
        return true;
    }
    if (s_status != FAN_RESTORE_ERROR) LOG_WARN("[FAN] restore failed, will retry");
    return false;
}

void psvh_fan_tick(bool enabled, int target_c, int cpu_c, int soc_c) {
    const bool valid = psvh_fan_sensor_valid(cpu_c) && psvh_fan_sensor_valid(soc_c)
        && target_c >= PSVH_FAN_TARGET_MIN && target_c <= PSVH_FAN_TARGET_MAX;
    if (s_retry > 0) --s_retry;
    if (!enabled || !valid || cpu_c <= target_c - FAN_RELEASE_BAND ||
        s_status == FAN_RESTORE_ERROR || (s_status == FAN_WRITE_ERROR && s_restore_pending)) {
        if (s_status == FAN_RESTORE_ERROR && s_retry) return;
        if (!fan_release()) {
            s_status = FAN_RESTORE_ERROR;
            s_retry = FAN_TRAIL_TICKS;
            return;
        }
        s_status = !enabled ? FAN_SYSTEM : !valid ? FAN_SENSOR_ERROR : FAN_WAIT;
        return;
    }
    if (cpu_c >= target_c) s_engaged = true;
    if (!s_engaged) {
        s_status = FAN_WAIT;
        return;
    }
    if (s_retry) return;
    int want = soc_c - FAN_TRAIL_BELOW;
    if (want < FAN_SERVO_FLOOR) want = FAN_SERVO_FLOOR;
    if (s_system_target && want > s_system_target) want = s_system_target;
    s_retry = FAN_TRAIL_TICKS;
    int diff = want - s_applied_target;
    if (s_status == FAN_ACTIVE && want != s_system_target && diff > -2 && diff < 2) return;
    if (s_status == FAN_LIMIT && want == s_system_target) return;
    if (!fan_write_target(want)) {
        if (s_status != FAN_WRITE_ERROR) LOG_WARN("[FAN] could not verify target %d C", want);
        s_status = FAN_WRITE_ERROR;
        return;
    }
    s_status = s_restore_pending ? FAN_ACTIVE : FAN_LIMIT;
}

void psvh_fan_shutdown(void) {
    for (int i = 0; i < 3; ++i) {
        if (fan_release()) {
            s_status = FAN_SYSTEM;
            return;
        }
        s_status = FAN_RESTORE_ERROR;
    }
}

int psvh_fan_current_target(void) { return s_applied_target; }
int psvh_fan_system_target(void) { return s_system_target; }
FanStatus psvh_fan_status(void) { return s_status; }
