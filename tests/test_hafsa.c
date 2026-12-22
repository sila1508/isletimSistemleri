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
 * ============================================================================
 * Sakarya Üniversitesi - 2026-2027 Güz İşletim Sistemleri Dersi Projesi
 * Kişi 2 — Hafsa (Kilitlenme Tespiti ve Yapılandırma Ayrıştırıcısı)
 * Dosya: tests/test_hafsa.c
 * Açıklama: Yapılandırma ayrıştırıcısı, RAG/WFG kilitlenme tespiti,
 *           bloke/çekişme analizi ve Sıla'nın modülleriyle entegre Deney 3
 *           için otomatik birim ve entegrasyon test paketi.
 * ============================================================================
 */

static int g_passed = 0;
static int g_failed = 0;

#define ASSERT_TRUE(cond, msg) do {                                     \
    if (cond) {                                                         \
        printf("  [BASARILI] %s\n", msg);                               \
        g_passed++;                                                     \
    } else {                                                            \
        printf("  [BASARISIZ] %s (satir %d)\n", msg, __LINE__);         \
        g_failed++;                                                     \
    }                                                                   \
} while (0)

static void test_config_valid_and_chained(void) {
    printf("\n[Test 1] Gecerli yapilandirma ve zincirleme akis (B>C3>A)\n");
    const char *text =
        "# Proje ornek yapilandirmasi\n"
        "A[22] B[12]\n"
        "t:60\n"
        "P1>A\n"
        "B>C3>A\n"
        "A>C1\n"
        "P1:2\n"
        "C1:2\n"
        "C3:5\n";

    SimConfig cfg;
    char err[256];
    int rc = config_parse_string(text, &cfg, err, sizeof(err));
    ASSERT_TRUE(rc == 0, "Gecerli yapilandirma hatasiz ayristirildi");
    ASSERT_TRUE(cfg.duration_sec == 60, "Simulasyon suresi t:60 dogru okundu");
    ASSERT_TRUE(cfg.buffer_count == 2 &&
                cfg.buffers[0].capacity == 22 &&
                cfg.buffers[1].capacity == 12,
                "Tampon boyutlari A[22] ve B[12] dogru okundu");
    ASSERT_TRUE(cfg.thread_count == 3, "En az 3 is parcacigi kurali saglandi");

    int c3 = config_find_thread(&cfg, "C3");
    ASSERT_TRUE(c3 >= 0 &&
                cfg.threads[c3].role == THREAD_ROLE_CHAINED &&
                strcmp(cfg.threads[c3].source_buffer, "B") == 0 &&
                strcmp(cfg.threads[c3].target_buffer, "A") == 0 &&
                cfg.threads[c3].interval_ms == 5,
                "Zincirleme akis B>C3>A ve C3:5 (5 ms) dogru cozuldu");
}

static void test_config_order_independent_and_spaces(void) {
    printf("\n[Test 2] Sira bagimsiz ve bosluklu sozdizimi\n");
    const char *text =
        "P1 : 3, C1 : 2, C2 : 4 // araliklar akislardan once geldi\n"
        "P1 > A\n"
        "A > C1\n"
        "A > C2\n"
        "A [ 15 ]\n"
        "t : 20\n";

    SimConfig cfg;
    char err[256];
    int rc = config_parse_string(text, &cfg, err, sizeof(err));
    ASSERT_TRUE(rc == 0, "Sira bagimsiz ve bosluklu yapilandirma okundu");
    ASSERT_TRUE(cfg.duration_sec == 20, "Sure t:20 dogru okundu");
    int p1 = config_find_thread(&cfg, "P1");
    ASSERT_TRUE(p1 >= 0 && cfg.threads[p1].interval_ms == 3, "P1:3 (3 ms) dogru eslendi");
}

static void test_config_validation_rules(void) {
    printf("\n[Test 3] Yapilandirma kural ihlalleri\n");
    SimConfig cfg;
    char err[256];

    const char *two_threads = "A[10]\nt:20\nP1>A\nA>C1\nP1:2\nC1:2\n";
    int rc = config_parse_string(two_threads, &cfg, err, sizeof(err));
    ASSERT_TRUE(rc != 0 && strstr(err, "En az 3") != NULL,
                "En az 3 is parcacigi kurali ihlali reddedildi");

    const char *zero_cap = "A[0]\nt:20\nP1>A\nA>C1\nA>C2\n";
    rc = config_parse_string(zero_cap, &cfg, err, sizeof(err));
    ASSERT_TRUE(rc != 0, "Sifir kapasiteli tampon A[0] reddedildi");

    const char *undef_buf = "A[10]\nt:20\nP1>Z\nA>C1\nA>C2\n";
    rc = config_parse_string(undef_buf, &cfg, err, sizeof(err));
    ASSERT_TRUE(rc != 0, "Tanimsiz tampona akis (P1>Z) reddedildi");

    const char *no_time = "A[10]\nP1>A\nA>C1\nA>C2\n";
    rc = config_parse_string(no_time, &cfg, err, sizeof(err));
    ASSERT_TRUE(rc != 0, "Sure (t) eksik yapilandirma reddedildi");
}

static void test_deadlock_cycles_and_no_false_positive(void) {
    printf("\n[Test 4] 2'li / 3'lu dongusel bekleme ve yanlis pozitif testi\n");
    DeadlockDetector dd;
    dd_init(&dd, 1000);

    /* Doğrusal bekleme: T1 -> T2 -> T3 (çevrim yok) */
    dd_record_wait_start(&dd, "T3", "C", "Tampon Kilidi");
    dd_record_acquired(&dd, "T3", "C");

    dd_record_wait_start(&dd, "T2", "B", "Tampon Kilidi");
    dd_record_acquired(&dd, "T2", "B");
    dd_record_wait_start(&dd, "T2", "C", "Tampon Kilidi");

    dd_record_wait_start(&dd, "T1", "A", "Tampon Kilidi");
    dd_record_acquired(&dd, "T1", "A");
    dd_record_wait_start(&dd, "T1", "B", "Tampon Kilidi");

    DeadlockReport rep;
    bool found = dd_check_now(&dd, &rep, false);
    ASSERT_TRUE(!found, "Dogrusal beklemede (T1->T2->T3) yanlis pozitif yok");

    /* T3, A'yı isteyince 3'lü çevrim tamamlanır: T1 -> T2 -> T3 -> T1 */
    dd_record_wait_start(&dd, "T3", "A", "Tampon Kilidi");
    found = dd_check_now(&dd, &rep, false);
    ASSERT_TRUE(found && rep.deadlock_detected && rep.cycle.length == 3,
                "3'lu dongusel bekleme (T1->T2->T3->T1) tespit edildi");

    /* 2'li çevrim: T1 <-> T2 */
    dd_record_wait_cancel(&dd, "T3", "A");
    dd_record_wait_cancel(&dd, "T2", "C");
    dd_record_wait_start(&dd, "T2", "A", "Tampon Kilidi");
    found = dd_check_now(&dd, &rep, false);
    ASSERT_TRUE(found && rep.deadlock_detected && rep.cycle.length == 2,
                "2'li dongusel bekleme (T1<->T2) tespit edildi");

    dd_destroy(&dd);
}

static void test_blocked_and_contention_via_utils_hook(void) {
    printf("\n[Test 5] utils.c DeadlockHookFn uzerinden bloke ve cekisme tespiti\n");
    DeadlockDetector dd;
    dd_init(&dd, 150);
    dd_attach_to_utils(&dd);

    /* Sıla'nın notify_lock_event API'si üzerinden olay akışını doğrula */
    notify_lock_event("P1", "A", LOCK_EVENT_WAIT_START);
    notify_lock_event("P1", "A", LOCK_EVENT_ACQUIRED);
    notify_lock_event("C1", "A", LOCK_EVENT_WAIT_START);
    notify_lock_event("C2", "A", LOCK_EVENT_WAIT_START);

    sleep_ms(200);

    DeadlockReport rep;
    bool found = dd_check_now(&dd, &rep, false);
    ASSERT_TRUE(!found, "Kilitlenme yokken deadlock=false");
    ASSERT_TRUE(rep.blocked_count == 2, "Esigi asan 2 bloke is parcacigi (C1, C2) tespit edildi");
    ASSERT_TRUE(rep.contention_count == 1 && rep.contentions[0].current_waiters == 2,
                "Tampon A uzerinde yuksek kaynak cekismesi (2 bekleyen) tespit edildi");

    dd_detach_from_utils();
    dd_destroy(&dd);
}

static void test_exp3_real_integration_with_sila(void) {
    printf("\n[Test 6] Sila'nin BoundedBuffer/buffer_transfer'i ile gercek Deney 3 testi\n");
    SimConfig cfg;
    char err[256];
    int rc = config_parse_file("configs/exp3_deadlock.cfg", &cfg, err, sizeof(err));
    ASSERT_TRUE(rc == 0, "configs/exp3_deadlock.cfg basariyla okundu");

    if (rc == 0) {
        cfg.check_interval_ms = 200;
        cfg.blocked_threshold_ms = 450;

        /*
         * Gerçek POSIX kilitlenmesi oluştuğundan Deney 3 izole alt süreçte (fork)
         * koşturularak hem gerçek kilitlenme hem de temiz çıkış doğrulanır.
         */
        fflush(stdout);
        pid_t pid = fork();
        if (pid == 0) {
            DeadlockMetrics metrics;
            int exp_rc = run_exp3_deadlock_scenario(&cfg, "logs/test_exp3.log", 3500, &metrics);
            bool ok = (exp_rc == 0 &&
                       metrics.deadlocks_detected >= 1 &&
                       metrics.total_blocked_events >= 1 &&
                       metrics.total_contentions >= 1);
            _exit(ok ? 0 : 1);
        } else if (pid > 0) {
            int status = 0;
            waitpid(pid, &status, 0);
            bool child_ok = (WIFEXITED(status) && WEXITSTATUS(status) == 0);
            ASSERT_TRUE(child_ok,
                        "Deney 3: Sila'nin buffer_transfer() ile gercek deadlock + bloke + cekisme dogrulandi");
        } else {
            ASSERT_TRUE(false, "fork() basarisiz oldu");
        }
    }
}

int main(void) {
    printf("=============================================================\n");
    printf("  HAFSA (KISI 2) — ENTEGRE BIRIM VE ENTEGRASYON TEST PAKETI\n");
    printf("=============================================================\n");

    test_config_valid_and_chained();
    test_config_order_independent_and_spaces();
    test_config_validation_rules();
    test_deadlock_cycles_and_no_false_positive();
    test_blocked_and_contention_via_utils_hook();
    test_exp3_real_integration_with_sila();

    printf("\n=============================================================\n");
    printf("  TEST SONUCU: %d BASARILI, %d BASARISIZ\n", g_passed, g_failed);
    printf("=============================================================\n");

    return (g_failed == 0) ? 0 : 1;
}
