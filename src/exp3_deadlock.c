#define _POSIX_C_SOURCE 200809L

#include "common/exp3_deadlock.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * Sakarya Universitesi - Isletim Sistemleri Projesi
 * Kisi 2 (Hafsa) - Deney 3: Yapay Kilitlenme Senaryosu
 *
 * Lab10 (ThreadDemo1 / ThreadDemo2) mantigiyla iki is parcacigi iki tampon
 * kilidini zit sirada (B->A ve A->B) alir; ucuncu is parcacigi (P1) A uzerinde
 * ek cekisme olusturur. Sila'nin buffer_put, consumer_thread ve producer_thread
 * fonksiyonlari ile dogrudan calisir.
 */

extern void *producer_thread(void *arg);
extern void *consumer_thread(void *arg);

typedef struct {
    volatile bool caught;
} Exp3State;

static void on_deadlock_detected(const DeadlockReport *rep, void *ctx) {
    Exp3State *st = (Exp3State *)ctx;
    if (rep && rep->deadlock_detected && !st->caught) {
        st->caught = true;
        log_event("EXP3", "BILGI", "Zit sirada kilit alma kaynakli kilitlenme yakalandi");
    }
}

int run_exp3_deadlock_scenario(const SimConfig *cfg,
                               const char *report_log_path,
                               int observe_ms,
                               DeadlockMetrics *metrics_out) {
    if (!cfg || cfg->buffer_count < 2 || cfg->thread_count < CONFIG_MIN_THREADS) {
        log_event("EXP3", "HATA", "Deney 3 icin en az 2 tampon ve 3 is parcacigi gerekli");
        return -1;
    }

    printf("\n=== Deney 3: Zit Sirada Kilit Alma (Lab10 Yapisi) ===\n");
    fflush(stdout);

    logger_init();

    BoundedBuffer *buf_a = buffer_create(cfg->buffers[0].name, cfg->buffers[0].capacity);
    BoundedBuffer *buf_b = buffer_create(cfg->buffers[1].name, cfg->buffers[1].capacity);
    if (!buf_a || !buf_b) {
        buffer_destroy(buf_a);
        buffer_destroy(buf_b);
        return -1;
    }

    DeadlockDetector dd;
    if (dd_init(&dd, cfg->blocked_threshold_ms) != 0) {
        buffer_destroy(buf_a);
        buffer_destroy(buf_b);
        return -1;
    }
    if (report_log_path && report_log_path[0] != '\0') {
        dd_set_report_file(&dd, report_log_path, false);
    }

    dd_attach_to_utils(&dd);

    /* Lab07 put() karsiligi: transfer hemen baslasin diye B tamponuna baslangic verisi koy */
    for (int i = 0; i < 4 && i < buf_b->capacity; i++) {
        BufferItem item;
        item.value = next_item_value();
        snprintf(item.producer_name, MAX_THREAD_NAME, "INIT");
        clock_gettime(CLOCK_MONOTONIC, &item.created_at);
        buffer_put(buf_b, item, "INIT", NULL);
    }

    Exp3State st = { false };
    dd_start_monitor(&dd, cfg->check_interval_ms, on_deadlock_detected, &st);

    /* Gercek kilitlenme sonrasi detach edilecegi icin argumanlar heap'te tutulur */
    volatile bool *running = (volatile bool *)calloc(1, sizeof(bool));
    ConsumerArgs *c1 = (ConsumerArgs *)calloc(1, sizeof(ConsumerArgs));
    ConsumerArgs *c2 = (ConsumerArgs *)calloc(1, sizeof(ConsumerArgs));
    ProducerArgs *p1 = (ProducerArgs *)calloc(1, sizeof(ProducerArgs));
    if (!running || !c1 || !c2 || !p1) {
        dd_stop_monitor(&dd);
        dd_detach_from_utils();
        dd_destroy(&dd);
        return -1;
    }
    *running = true;

    const char *p1_name = "P1", *c1_name = "C1", *c2_name = "C2";
    int p1_ms = 25, c1_ms = 60, c2_ms = 60;
    int c_idx = 0;
    bool p_set = false;

    for (int i = 0; i < cfg->thread_count; i++) {
        const ThreadConfig *t = &cfg->threads[i];
        if (t->role == THREAD_ROLE_PRODUCER && !p_set) {
            p1_name = t->name;
            p1_ms = (t->interval_ms >= 10) ? t->interval_ms : 25;
            p_set = true;
        } else if (c_idx == 0) {
            c1_name = t->name;
            c1_ms = (t->interval_ms >= 20) ? t->interval_ms : 60;
            c_idx++;
        } else if (c_idx == 1) {
            c2_name = t->name;
            c2_ms = (t->interval_ms >= 20) ? t->interval_ms : 60;
            c_idx++;
        }
    }

    /* ThreadDemo1 benzeri: once B, sonra A */
    snprintf(c1->name, MAX_THREAD_NAME, "%.*s", MAX_THREAD_NAME - 1, c1_name);
    c1->source_buffer = buf_b;
    c1->target_buffer = buf_a;
    c1->interval_ms = c1_ms;
    c1->hold_both_locks = true;
    c1->reverse_lock_order = false;
    c1->running = running;

    /* ThreadDemo2 benzeri: once A, sonra B (zit sira) */
    snprintf(c2->name, MAX_THREAD_NAME, "%.*s", MAX_THREAD_NAME - 1, c2_name);
    c2->source_buffer = buf_b;
    c2->target_buffer = buf_a;
    c2->interval_ms = c2_ms;
    c2->hold_both_locks = true;
    c2->reverse_lock_order = true;
    c2->running = running;

    /* Ucuncu is parcacigi: A tamponuna uretim dener, cekisme olusturur */
    snprintf(p1->name, MAX_THREAD_NAME, "%.*s", MAX_THREAD_NAME - 1, p1_name);
    p1->target_buffer = buf_a;
    p1->interval_ms = p1_ms;
    p1->running = running;

    pthread_t th1, th2, th3;
    if (pthread_create(&th1, NULL, consumer_thread, c1) != 0 ||
        pthread_create(&th2, NULL, consumer_thread, c2) != 0 ||
        pthread_create(&th3, NULL, producer_thread, p1) != 0) {
        dd_stop_monitor(&dd);
        dd_detach_from_utils();
        dd_destroy(&dd);
        return -1;
    }

    int limit_ms = (observe_ms > 0) ? observe_ms : 4000;
    int hold_ms = cfg->blocked_threshold_ms + cfg->check_interval_ms + 200;
    int elapsed = 0, after = 0;

    while (elapsed < limit_ms) {
        sleep_ms(50);
        elapsed += 50;
        if (st.caught) {
            after += 50;
            if (after >= hold_ms) break;
        }
    }

    dd_print_graph(&dd);
    dd_print_summary(&dd);

    bool detected = dd_was_deadlock_detected(&dd);
    if (metrics_out) dd_get_metrics(&dd, metrics_out);

    *running = false;
    dd_stop_monitor(&dd);
    dd_detach_from_utils();

    /* Kilitlenen threadler join edilmez, program askida kalmasin diye detach edilir */
    pthread_detach(th1);
    pthread_detach(th2);
    pthread_detach(th3);

    dd_destroy(&dd);
    logger_destroy();
    return detected ? 0 : -1;
}
