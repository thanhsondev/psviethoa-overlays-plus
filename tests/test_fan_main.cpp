#undef NDEBUG
// Exercise the production controller against a simulated fan and temporary file.
#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include "../overlay/payload/psvh_fan.cpp"

extern "C" void overlay_log(const char*, const char*, ...) {}
static int servo = 87, writes, fail_set, fail_read;
static bool fail_verify, fail_store;
static char saved[8];

extern "C" long __syscall(long op, ...) {
    va_list args;
    va_start(args, op);
    long rc = 0;
    if (op == 5) {
        const char* path = va_arg(args, const char*);
        rc = !strcmp(path, FAN_DEVICE) ? 1 : 2;
    } else if (op == 3 || op == 4) {
        (void)va_arg(args, long);
        char* buf = va_arg(args, char*);
        if (op == 3) {
            strcpy(buf, saved);
            rc = (long)strlen(buf);
        } else if (fail_store) rc = -1;
        else {
            strcpy(saved, buf);
            rc = (long)strlen(saved);
        }
    } else if (op == 54) {
        (void)va_arg(args, int);
        unsigned long cmd = va_arg(args, unsigned long);
        auto* cfg = va_arg(args, unsigned char*);
        if (cmd == FAN_GET_AUTOSERVO) {
            if (fail_read) { --fail_read; rc = -1; }
            else cfg[FAN_TARGET_OFFSET] = (unsigned char)servo;
        } else {
            assert(cmd == FAN_SET_AUTOSERVO);
            ++writes;
            if (fail_set) { --fail_set; rc = -1; }
            else {
                servo = cfg[FAN_TARGET_OFFSET];
                assert(servo <= 87 && servo >= FAN_SERVO_FLOOR);
                if (fail_verify) { fail_read = 1; fail_verify = false; }
            }
        }
    }
    va_end(args);
    return rc;
}

static void tick(int cpu, int soc, int n = 1, bool on = true) {
    while (n--) psvh_fan_tick(on, 70, cpu, soc);
}

int main() {
    assert(psvh_fan_percent(0) == 0 && psvh_fan_percent(512) == 50);
    assert(psvh_fan_percent(1024) == 100 && psvh_fan_percent(1025) == -1);
    tick(75, 65, 10, false);
    tick(69, 62);
    assert(writes == 0 && psvh_fan_status() == FAN_WAIT);
    servo = 0;
    tick(71, 62);
    assert(writes == 0 && psvh_fan_status() == FAN_WRITE_ERROR);
    servo = 87;
    fail_store = true;
    tick(71, 62, 3);
    assert(writes == 0 && !psvh_fan_system_target());
    fail_store = false;
    tick(70, 65, 3);
    assert(servo == 62 && psvh_fan_current_target() == 62 && writes == 1);
    assert(psvh_fan_system_target() == 87 && psvh_fan_status() == FAN_ACTIVE);
    tick(68, 66, 10);
    assert(writes == 1);
    tick(72, 60, 3);
    assert(servo == 58 && writes == 2);
    tick(67, 60);
    assert(servo == 87 && psvh_fan_current_target() == 0);
    tick(75, 65, 3);
    tick(75, 0);
    assert(servo == 87 && psvh_fan_status() == FAN_SENSOR_ERROR);
    tick(75, 65, 3);
    fail_set = 1;
    tick(75, 65, 1, false);
    assert(psvh_fan_current_target() == 62 && psvh_fan_status() == FAN_RESTORE_ERROR);
    tick(75, 65, 3, false);
    assert(servo == 87 && psvh_fan_status() == FAN_SYSTEM);
    fail_verify = true;
    tick(75, 65);
    assert(servo == 62 && psvh_fan_status() == FAN_WRITE_ERROR && !psvh_fan_current_target());
    tick(75, 65);
    assert(servo == 87);
    tick(110, 100, 3);
    assert(servo == 87 && psvh_fan_status() == FAN_LIMIT);
    tick(72, 63, 3);
    fail_set = 2;
    psvh_fan_shutdown();
    assert(servo == 87 && psvh_fan_status() == FAN_SYSTEM);
    puts("PASS fan control, limits, readback, retries and sensor loss (mock)");
}
