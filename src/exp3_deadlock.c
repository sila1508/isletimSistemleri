#define _POSIX_C_SOURCE 200809L

#include "common/exp3_deadlock.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * ============================================================================
 * Sakarya Üniversitesi - 2026-2027 Güz İşletim Sistemleri Dersi Projesi
 * Kişi 2 — Hafsa (Kilitlenme Tespiti ve Yapılandırma Ayrıştırıcısı)
 * Dosya: src/exp3_deadlock.c
 * Açıklama: Deney 3 — Zıt Sırada Kilit Alma (Opposite Lock Ordering) ile
 *           gerçek çoklu iş parçacıklı kilitlenme senaryosu.
 *
 *           Entegrasyon:
 *            - Sıla'nın (Kişi 1) src/common/utils.c içindeki buffer_transfer()
 *              fonksiyonunda hold_both_locks=true ile iki zincirleme iş parçacığı:
 *                1) reverse_lock_order = false (Önce B kilidi -> Sonra A kilidi)
 *                2) reverse_lock_order = true  (Önce A kilidi -> Sonra B kilidi)
 *            - Üçüncü iş parçacığı olarak gerçek producer_thread() (P1 > A)
 *              çalıştırılır; kilitlenme sonrası A üzerinde ek çekişme ve bloke
 *              durumu üretir.
 *            - Tüm kilit olayları register_deadlock_hook() üzerinden
 *              DeadlockDetector'a akar ve arka plan izleyicisi tarafından yakalanır.
 * ============================================================================
 */

/* Sıla'nın src/producer.c ve src/consumer.c dosyalarındaki iş parçacığı girişleri */
extern void *producer_thread(void *arg);
extern void *consumer_thread(void *arg);

typedef struct {
    volatile bool deadlock_caught;
} Exp3CallbackState;

static void on_exp3_deadlock_found(const DeadlockReport *report, void *user_ctx) {
    Exp3CallbackState *st = (Exp3CallbackState *)user_ctx;
    if (report && report->deadlock_detected && !st->deadlock_caught) {
        st->deadlock_caught = true;
        log_event("EXP3", "DOGRULAMA",
                  "Deney 3 basarili: Zit sirada kilit alma kaynakli gercek kilitlenme yakalandi!");
    }
}

int run_exp3_deadlock_scenario(const SimConfig *cfg,
                               const char *report_log_path,
                               int observe_ms,
                               DeadlockMetrics *metrics_out) {
    if (!cfg || cfg->buffer_count < 2 || cfg->thread_count < CONFIG_MIN_THREADS) {
        log_event("EXP3", "HATA",
                  "Deney 3 icin en az 2 tampon ve %d is parcacigi gereklidir",
                  CONFIG_MIN_THREADS);
        return -1;
    }

    printf("\n******************************************************************\n");
    printf("*      DENEY 3: YAPAY KILITLENME SENARYOSU (ZIT SIRADA KILIT)    *\n");
    printf("*      (Sila'nin BoundedBuffer + Hafsa'nin DeadlockDetector'u)   *\n");
    printf("******************************************************************\n\n");
    fflush(stdout);

    logger_init();

    /* Yapılandırmadaki ilk iki tamponu oluştur (ör. A ve B) */
    BoundedBuffer *buf_a = buffer_create(cfg->buffers[0].name, cfg->buffers[0].capacity);
    BoundedBuffer *buf_b = buffer_create(cfg->buffers[1].name, cfg->buffers[1].capacity);
    if (!buf_a || !buf_b) {
        log_event("EXP3", "HATA", "Tamponlar olusturulamadi");
        buffer_destroy(buf_a);
        buffer_destroy(buf_b);
        return -1;
    }

    /* Kilitlenme tespit motorunu başlat ve Sıla'nın utils.c kancasına bağla */
    DeadlockDetector dd;
    if (dd_init(&dd, cfg->blocked_threshold_ms) != 0) {
        log_event("EXP3", "HATA", "DeadlockDetector baslatilamadi");
        buffer_destroy(buf_a);
        buffer_destroy(buf_b);
        return -1;
    }
    if (report_log_path && report_log_path[0] != '\0') {
        dd_set_report_file(&dd, report_log_path, true);
    }

    dd_attach_to_utils(&dd);

    /* Transfer işlemlerinin hemen başlayabilmesi için B tamponuna başlangıç öğeleri koy */
    for (int i = 0; i < 4 && i < buf_b->capacity; i++) {
        BufferItem seed;
        seed.value = next_item_value();
        snprintf(seed.producer_name, MAX_THREAD_NAME, "INIT");
        clock_gettime(CLOCK_MONOTONIC, &seed.created_at);
        buffer_push(buf_b, seed, "INIT", NULL);
    }

    Exp3CallbackState cb_state;
    cb_state.deadlock_caught = false;

    dd_start_monitor(&dd, cfg->check_interval_ms, on_exp3_deadlock_found, &cb_state);

    /*
     * Yapılandırmadan en az 3 iş parçacığı rolünü eşle:
     *  - c1_args: Düz kilit sırası  (B -> A), hold_both_locks = true, reverse_lock_order = false
     *  - c2_args: Ters kilit sırası (A -> B), hold_both_locks = true, reverse_lock_order = true
     *  - p1_args: Üretici           (P1 > A), kilitlenme sırasında A üzerinde ek çekişme oluşturur
     *
     * Gerçek kilitlenme sonrasında iş parçacıkları detach edileceği için
     * argüman yapıları yığın yerine heap üzerinde ayrılır.
     */
    volatile bool *running = (volatile bool *)calloc(1, sizeof(bool));
    ConsumerArgs *c1_args = (ConsumerArgs *)calloc(1, sizeof(ConsumerArgs));
    ConsumerArgs *c2_args = (ConsumerArgs *)calloc(1, sizeof(ConsumerArgs));
    ProducerArgs *p1_args = (ProducerArgs *)calloc(1, sizeof(ProducerArgs));
    if (!running || !c1_args || !c2_args || !p1_args) {
        log_event("EXP3", "HATA", "Bellek ayrilamadi");
        dd_stop_monitor(&dd);
        dd_detach_from_utils();
        dd_destroy(&dd);
        return -1;
    }
    *running = true;

    const char *p1_name = "P1";
    const char *c1_name = "C1";
    const char *c2_name = "C2";
    int p1_ms = 30;
    int c1_ms = 60;
    int c2_ms = 60;

    int chained_assigned = 0;
    bool prod_assigned = false;
    for (int i = 0; i < cfg->thread_count; i++) {
        const ThreadConfig *t = &cfg->threads[i];
        if (t->role == THREAD_ROLE_PRODUCER && !prod_assigned) {
            p1_name = t->name;
            p1_ms = (t->interval_ms >= 10) ? t->interval_ms : 25;
            prod_assigned = true;
        } else if (chained_assigned == 0) {
            c1_name = t->name;
            c1_ms = (t->interval_ms >= 20) ? t->interval_ms : 60;
            chained_assigned++;
        } else if (chained_assigned == 1) {
            c2_name = t->name;
            c2_ms = (t->interval_ms >= 20) ? t->interval_ms : 60;
            chained_assigned++;
        }
    }

    snprintf(c1_args->name, MAX_THREAD_NAME, "%.*s", MAX_THREAD_NAME - 1, c1_name);
    c1_args->source_buffer = buf_b;
    c1_args->target_buffer = buf_a;
    c1_args->interval_ms = c1_ms;
    c1_args->hold_both_locks = true;
    c1_args->reverse_lock_order = false; /* Düz sıra: B -> A */
    c1_args->running = running;

    snprintf(c2_args->name, MAX_THREAD_NAME, "%.*s", MAX_THREAD_NAME - 1, c2_name);
    c2_args->source_buffer = buf_b;
    c2_args->target_buffer = buf_a;
    c2_args->interval_ms = c2_ms;
    c2_args->hold_both_locks = true;
    c2_args->reverse_lock_order = true;  /* Zıt sıra: A -> B */
    c2_args->running = running;

    snprintf(p1_args->name, MAX_THREAD_NAME, "%.*s", MAX_THREAD_NAME - 1, p1_name);
    p1_args->target_buffer = buf_a;
    p1_args->interval_ms = p1_ms;
    p1_args->running = running;

    pthread_t th_c1, th_c2, th_p1;
    if (pthread_create(&th_c1, NULL, consumer_thread, c1_args) != 0 ||
        pthread_create(&th_c2, NULL, consumer_thread, c2_args) != 0 ||
        pthread_create(&th_p1, NULL, producer_thread, p1_args) != 0) {
        log_event("EXP3", "HATA", "Deney 3 is parcaciklari baslatilamadi");
        dd_stop_monitor(&dd);
        dd_detach_from_utils();
        dd_destroy(&dd);
        return -1;
    }

    /*
     * Kilitlenmenin oluşması, bloke eşiğinin aşılması ve kaynak çekişmesinin
     * gözlemlenmesi için bekle.
     */
    int max_wait_ms = (observe_ms > 0) ? observe_ms : 4000;
    int post_detect_hold_ms = cfg->blocked_threshold_ms + cfg->check_interval_ms + 200;
    int waited_ms = 0;
    int after_detect_ms = 0;

    while (waited_ms < max_wait_ms) {
        sleep_ms(50);
        waited_ms += 50;

        if (cb_state.deadlock_caught) {
            after_detect_ms += 50;
            if (after_detect_ms >= post_detect_hold_ms) {
                break;
            }
        }
    }

    /* Anlık RAG/WFG grafiği ve final özet tablosunu yazdır */
    dd_print_graph(&dd);
    dd_print_summary(&dd);

    bool detected = dd_was_deadlock_detected(&dd);
    if (metrics_out != NULL) {
        dd_get_metrics(&dd, metrics_out);
    }

    /* İzleyiciyi temizle ve hook'u ayır */
    *running = false;
    dd_stop_monitor(&dd);
    dd_detach_from_utils();

    /*
     * NOT: Gerçek POSIX pthread_mutex_lock kilitlenmesi oluştuğu için kilitlenmiş
     * iş parçacıkları pthread_join ile beklenmez (aksi halde süreç sonsuza kadar
     * askıda kalır). İş parçacıkları detach edilerek raporlama sonrası temiz çıkış
     * sağlanır.
     */
    pthread_detach(th_c1);
    pthread_detach(th_c2);
    pthread_detach(th_p1);

    if (detected) {
        log_event("EXP3", "TAMAMLANDI",
                  "Gercek kilitlenme tespit edildi ve raporlandi. Program askida kalmadan sonlandiriliyor.");
    } else {
        log_event("EXP3", "UYARI", "Belirtilen sure icinde kilitlenme gozlemlenemedi.");
    }

    dd_destroy(&dd);
    logger_destroy();
    return detected ? 0 : -1;
}
