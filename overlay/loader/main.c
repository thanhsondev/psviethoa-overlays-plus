#include "proc.h"
#include "psvh_cheat_daemon.h"
#include "psvh_tile.h"
#include "psvh_tm_launch.h"
#include "ucred.h"
#include "injector.h"
#include "notify.h"
#include "psvh_lang_loader.h"
#include "psvh_dns.h"
#include "psvh_mvfg.h"
#include "psvh_start.h"
#include "../common/log.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <stdint.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <sys/time.h>
#include <unistd.h>

/* PSVIETHOA: thong bao va tile chay o luong RIENG.
 *
 * Ca hai deu la loi goi IPC sang dich vu he thong, va ca hai da tung LAM
 * TREO loader o nhung lan nap khac nhau — mot lan dung o notify, mot lan
 * dung o sceAppInstUtilAppInstallTitleDir. Chung chi la trang tri, khong
 * duoc phep chan duong cua dich vu cheat. De o luong rieng thi chung co
 * dung ca ngay cung khong anh huong gi. */
static volatile int g_cosmetics_done = 0;

/* Re-running the ELF while the previous payload is still inside SceShellUI
 * is unsafe.  Check the ready marker and one of the overlay HTTP ports before
 * ptrace/inject so a second loader only refreshes the companion services. */
static int overlay_http_alive(int port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return 0;
    struct timeval tv = {0, 300000};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int ok = 0;
    if (connect(fd, (struct sockaddr *)&a, sizeof(a)) == 0) {
        static const char req[] = "GET /api/netinfo HTTP/1.0\r\n\r\n";
        if (send(fd, req, sizeof(req) - 1, 0) > 0) {
            char b[32] = {0};
            ssize_t n = recv(fd, b, sizeof(b) - 1, 0);
            ok = n >= 12 && strncmp(b, "HTTP/1.", 7) == 0;
        }
    }
    close(fd);
    return ok;
}

/* The voice bridge of the overlay listens on loopback only, so it survives a
 * lost network that takes the web port down. */
static int overlay_bridge_alive(void) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return 0;
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(8391);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int ok = connect(fd, (struct sockaddr *)&a, sizeof(a)) == 0;
    close(fd);
    return ok;
}

/* 1 = running, 0 = not there, -1 = there but its web port does not answer. */
static int overlay_already_running(pid_t shellui_pid) {
    int fd = open("/system_tmp/ps5_overlay_ready", O_RDONLY);
    if (fd < 0) return 0;
    char b[32] = {0};
    ssize_t n = read(fd, b, sizeof(b) - 1);
    close(fd);
    if (n <= 0 || atoi(b) != (int)shellui_pid) return 0;
    const int ports[] = {8386, 8585, 8282, 8989};
    /* It opens a lost port again by itself; give it a few seconds. */
    for (int round = 0; round < 8; round++) {
        for (size_t i = 0; i < sizeof(ports) / sizeof(ports[0]); i++)
            if (overlay_http_alive(ports[i])) return 1;
        if (!overlay_bridge_alive()) break;
        usleep(500000);
    }
    if (overlay_bridge_alive()) return -1;
    /* A stale marker after a crash must not block recovery. */
    unlink("/system_tmp/ps5_overlay_ready");
    return 0;
}

static void *cosmetics_thread(void *arg) {
    (void)arg;

    /* Cho luong cua SceShellUI on dinh sau khi ptrace detach roi moi gui IPC. */
    usleep(300000);

    notify_send(PSVH_T(
        "PSVietHoa đã sẵn sàng.\nVào game, cách mở menu sẽ hiện trên màn hình.",
        "PSVietHoa is ready.\nStart a game and the screen shows how to open the menu."));
    LOG_INFO("Da gui thong bao");

    char tile_msg[160] = {0};
    int tile_rc = psvh_tile_install(tile_msg, sizeof(tile_msg));
    if (tile_rc == 0) LOG_INFO("Tile PSVIETHOA OVERLAYS 2.0: %s", tile_msg);
    else LOG_WARN("Tile PSVIETHOA OVERLAYS 2.0 chua tao duoc (%d): %s", tile_rc, tile_msg);

    g_cosmetics_done = 1;
    return NULL;
}

extern uint8_t overlay_payload_start[];
extern uint32_t overlay_payload_size;

int main(int argc, char const* argv[]) {
    (void)argc;
    (void)argv;

    overlay_log_init();
    LOG_INFO("==================================================");
    LOG_INFO("PS5 Overlay Loader Started");
    LOG_INFO("==================================================");
    LOG_INFO("Embedded payload size: %u bytes", overlay_payload_size);

    pid_t self = getpid();
    LOG_INFO("Current loader PID: %d. Escalating privileges...", self);

    jailbreak_process(self);
    LOG_INFO("jailbreak_process completed for PID: %d", self);

    /* Chon ngon ngu (tieng Viet neu may de tieng Viet, con lai tieng Anh)
     * truoc moi thong bao. Phai sau jailbreak de doc duoc /data. */
    psvh_lang_init();
    psvh_start_begin();

    uint64_t orig_authid = set_ucred_to_ptrace();
    LOG_INFO("set_ucred_to_ptrace original_authid: 0x%lx", (unsigned long)orig_authid);

    LOG_INFO("Searching for SceShellUI process...");
    pid_t shellui_pid = find_process_by_name("SceShellUI");
    if (shellui_pid <= 0) {
        LOG_ERROR("Could not find SceShellUI process!");
        restore_authid(orig_authid);
        notify_send(PSVH_T("PSVietHoa: không tìm thấy giao diện PS5 (SceShellUI).\nKhởi động lại PS5 rồi nạp lại.",
                           "PSVietHoa: SceShellUI not found.\nRestart the PS5, then load it again."));
        return -1;
    }

    int overlay_running = overlay_already_running(shellui_pid);
    if (overlay_running < 0) {
        /* A second copy in the same process crashes the console. */
        LOG_ERROR("An older overlay is still in SceShellUI PID %d without its web port; not injecting", shellui_pid);
        restore_authid(orig_authid);
        notify_send(PSVH_T("PSVietHoa: bản cũ còn trong máy và đã mất kết nối.\nKhởi động lại PS5 rồi nạp lại.",
                           "PSVietHoa: the old copy is still loaded and lost its connection.\nRestart the PS5, then load it again."));
        return -1;
    }
    if (overlay_running) {
        LOG_INFO("Overlay payload already running in SceShellUI PID %d; skip duplicate injection", shellui_pid);
    } else {
        LOG_INFO("Found SceShellUI PID: %d. Injecting overlay payload...", shellui_pid);
    }
    psvh_start_stage("nạp overlay");
    if (!overlay_running && psvh_menu_art_install() != 0)
        LOG_WARN("Khong ghi duoc anh menu, dung khung mau");
    if (!overlay_running && !inject_elf_into_pid(shellui_pid, overlay_payload_start)) {
        LOG_ERROR("Failed to inject overlay payload into SceShellUI!");
        psvh_start_stop();
        restore_authid(orig_authid);
        notify_send(PSVH_T("PSVietHoa: chưa nạp được. Hãy nạp lại một lần nữa.",
                           "PSVietHoa: loading failed. Please load it again."));
        return -1;
    }

    LOG_INFO("Overlay payload ready in SceShellUI (injected=%s)", overlay_running ? "no, already present" : "yes");

    /* PSVIETHOA: BAT DICH VU CHEAT TRUOC MOI THU KHAC.
     *
     * Truoc do no nam cuoi, sau notify va tile, va ket qua la khong bao gio
     * chay: klog cho thay loader im bat ngay sau dong "injected" o tren,
     * khong mot dong nao nua, khong dau vet sap — tuc la no DUNG LAI chu
     * khong chet, o buoc gui thong bao IPC sang SceShellUI vua bi ptrace
     * detach xong.
     *
     * Dua len day thi thu tu uu tien dung voi muc do quan trong: dich vu
     * cheat la thu that, thong bao va tile chi la trang tri. Cac luong cua
     * dich vu la detached, nen du main() co treo o notify ben duoi thi tien
     * trinh van song va cong 8387 van phuc vu. */
    psvh_start_stage("chạy dịch vụ nền");
    psvh_cheat_daemon_ask_old_to_quit();
    LOG_INFO("Da yeu cau dich vu cheat cu (neu co) tu tat");

    int cheat_ok = (psvh_cheat_daemon_start() == 0);
    LOG_INFO("Dich vu cheat: %s (cong %d)",
             cheat_ok ? "DANG CHAY" : "KHONG BAT DUOC", PSVH_CHEAT_PORT);

    /* Thong bao + tile chay o luong rieng; xem chu thich o cosmetics_thread.
     * Chung can authid cao (tile) nen main doi toi 5 giay cho xong roi moi
     * tra authid ve — doi CO HAN, treo bao lau cung khong giu chan main. */
    {
        pthread_t t;
        if (pthread_create(&t, NULL, cosmetics_thread, NULL) == 0) {
            pthread_detach(t);
            for (int i = 0; i < 50 && !g_cosmetics_done; i++) usleep(100000);
            LOG_INFO("Thong bao/tile: %s",
                     g_cosmetics_done ? "xong" : "chua xong, khong cho nua");
        } else {
            LOG_WARN("Khong tao duoc luong thong bao/tile");
        }
    }

    /* PSVIETHOA Thuyet Minh: kiem tra /data/thuyetminh va bat engine (gui
     * tm_engine.elf cho elfldr). Luong rieng, khong chan gi. */
    psvh_tm_autostart();

    /* Tra authid ve truoc khi chay lau dai: duong DMAP chi can kernel R/W,
     * khong can quyen ptrace. Giu quyen cao suot phien la rui ro khong can. */
    restore_authid(orig_authid);

    if (!cheat_ok) {
        LOG_WARN("Khong co dich vu cheat — loader thoat, overlay van chay");
        psvh_start_stop();
        return 0;
    }

    /* Loader o lai lam dich vu cheat: ghi bo nho game can kernel R/W, ma
     * payload trong SceShellUI khong co (no chi nhan PayloadBootstrapArgs).
     * Cac luong cua dich vu la detached nen main() phai chan lai o day,
     * khong thi ca tien trinh chet theo. */
    LOG_INFO("Loader o lai lam dich vu cheat (cong %d)", PSVH_CHEAT_PORT);

    /* PSVIETHOA: chan DNS chay o luong rieng trong tien trinh nay. Bat SAU
     * khi tra authid: luong DNS chi nang authid tam luc bind cong 53. */
    psvh_dns_init();

    /* PSVIETHOA: "tu chay mvfg cung overlay" (menu cheat, tab GTA VI). */
    if (!psvh_start_careful()) psvh_mvfg_autostart();
    while (psvh_cheat_daemon_alive()) {
        sleep(1);
        psvh_start_tick();
    }
    psvh_start_stop();

    LOG_INFO("Dich vu cheat da tat, loader thoat");
    return 0;
}
