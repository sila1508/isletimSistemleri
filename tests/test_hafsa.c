#define _POSIX_C_SOURCE 200809L

#include "common/config_parser.h"
#include "common/deadlock_detector.h"
#include "common/exp3_deadlock.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

/*
 * Kisi 2 (Hafsa) - Birim ve entegrasyon testleri
 */

static int passed = 0;
static int failed = 0;

static void check(bool cond, const char *name) {
    if (cond) {
        printf("[OK]   %s\n", name);
        passed++;
    } else {
        printf("[HATA] %s\n", name);
        failed++;
    }
}

static void test_parser(void) {
    SimConfig cfg;
    char err[256];

    const char *valid =
        "A[22] B[12]\n"
        "t:60\n"
        "P1>A\n"
        "B>C3>A\n"
        "A>C1\n"
        "P1:2\n"
        "C1:2\n"
        "C3:5\n";

    check(config_parse_string(valid, &cfg, err, sizeof(err)) == 0, "Gecerli config okundu");
    check(cfg.duration_sec == 60 && cfg.buffer_count == 2 && cfg.thread_count == 3,
          "Sure, tampon ve 3 is parcacigi dogru");

    int c3 = config_find_thread(&cfg, "C3");
    check(c3 >= 0 && cfg.threads[c3].role == THREAD_ROLE_CHAINED &&
          strcmp(cfg.threads[c3].source_buffer, "B") == 0 &&
          strcmp(cfg.threads[c3].target_buffer, "A") == 0 &&
          cfg.threads[c3].interval_ms == 5,
          "Zincirleme akis B>C3>A dogru");

    const char *few = "A[10]\nt:20\nP1>A\nA>C1\nP1:2\nC1:2\n";
    check(config_parse_string(few, &cfg, err, sizeof(err)) != 0,
          "2 is parcacigi kural ihlali reddedildi");

    const char *bad_cap = "A[0]\nt:20\nP1>A\nA>C1\nA>C2\n";
    check(config_parse_string(bad_cap, &cfg, err, sizeof(err)) != 0,
          "Sifir kapasiteli tampon reddedildi");

    const char *bad_buf = "A[10]\nt:20\nP1>Z\nA>C1\nA>C2\n";
    check(config_parse_string(bad_buf, &cfg, err, sizeof(err)) != 0,
          "Tanimsiz tampon akisi reddedildi");
}

static void test_detector(void) {
    DeadlockDetector dd;
    DeadlockReport rep;
    dd_init(&dd, 150);

    /* Dogrusal bekleme: T1 -> T2 -> T3 (cevrim yok) */
    dd_record_wait_start(&dd, "T3", "C", "Tampon Kilidi");
    dd_record_acquired(&dd, "T3", "C");
    dd_record_wait_start(&dd, "T2", "B", "Tampon Kilidi");
    dd_record_acquired(&dd, "T2", "B");
    dd_record_wait_start(&dd, "T2", "C", "Tampon Kilidi");
    dd_record_wait_start(&dd, "T1", "A", "Tampon Kilidi");
    dd_record_acquired(&dd, "T1", "A");
    dd_record_wait_start(&dd, "T1", "B", "Tampon Kilidi");

    check(!dd_check_now(&dd, &rep, false) && !rep.system_unsafe,
          "Dogrusal beklemede kilitlenme yok (sistem guvenli)");

    /* 3'lu cevrim: T1 -> T2 -> T3 -> T1 */
    dd_record_wait_start(&dd, "T3", "A", "Tampon Kilidi");
    check(dd_check_now(&dd, &rep, false) && rep.cycle.length == 3 && rep.system_unsafe,
          "3'lu dongusel bekleme ve guvensiz durum tespit edildi");

    /* 2'li cevrim: T1 <-> T2 */
    dd_record_wait_cancel(&dd, "T3", "A");
    dd_record_wait_cancel(&dd, "T2", "C");
    dd_record_wait_start(&dd, "T2", "A", "Tampon Kilidi");
    check(dd_check_now(&dd, &rep, false) && rep.cycle.length == 2 && rep.system_unsafe,
          "2'li dongusel bekleme tespit edildi");

    dd_destroy(&dd);
}

static void test_hook_blocked_contention(void) {
    DeadlockDetector dd;
    DeadlockReport rep;
    dd_init(&dd, 150);
    dd_attach_to_utils(&dd);

    notify_lock_event("P1", "A", LOCK_EVENT_WAIT_START);
    notify_lock_event("P1", "A", LOCK_EVENT_ACQUIRED);
    notify_lock_event("C1", "A", LOCK_EVENT_WAIT_START);
    notify_lock_event("C2", "A", LOCK_EVENT_WAIT_START);
    sleep_ms(200);

    bool dl = dd_check_now(&dd, &rep, false);
    check(!dl && rep.blocked_count == 2 && rep.contention_count == 1,
          "Hook uzerinden bloke (2) ve cekisme (Tampon A) tespit edildi");

    dd_detach_from_utils();
    dd_destroy(&dd);
}

static void test_exp3_live(void) {
    SimConfig cfg;
    char err[256];
    if (config_parse_file("configs/exp3_deadlock.cfg", &cfg, err, sizeof(err)) != 0) {
        check(false, "exp3_deadlock.cfg okunamadi");
        return;
    }

    cfg.check_interval_ms = 200;
    cfg.blocked_threshold_ms = 450;

    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0) {
        DeadlockMetrics m;
        int rc = run_exp3_deadlock_scenario(&cfg, "logs/test_exp3.log", 3500, &m);
        bool ok = (rc == 0 && m.deadlocks_detected >= 1 &&
                   m.total_blocked_events >= 1 && m.total_contentions >= 1);
        _exit(ok ? 0 : 1);
    } else if (pid > 0) {
        int status = 0;
        waitpid(pid, &status, 0);
        check(WIFEXITED(status) && WEXITSTATUS(status) == 0,
              "Deney 3 canli kilitlenme, bloke ve cekisme dogrulandi");
    }
}

int main(void) {
    test_parser();
    test_detector();
    test_hook_blocked_contention();
    test_exp3_live();

    printf("\nSonuc: %d basarili, %d basarisiz\n", passed, failed);
    return (failed == 0) ? 0 : 1;
}
