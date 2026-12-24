#ifndef DEADLOCK_DETECTOR_H
#define DEADLOCK_DETECTOR_H

#include "common/utils.h"

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

/*
 * Sakarya Universitesi - Isletim Sistemleri Projesi
 * Kisi 2 (Hafsa) - Kilitlenme (Deadlock) Tespit Modulu
 *
 * Lab08 (Kritik Bolge kilitleme), Lab10 (zit kilit sirasi ile kilitlenme)
 * ve Lab11 (Kaynak Tahsis / guvenli-guvensiz durum matrisi) yapilariyla
 * uyumlu olarak:
 *  - Dongusel bekleme (Circular Wait / WFG cevrimi),
 *  - Bloke olmus is parcaciklari,
 *  - Kaynak cekismesi (Resource Contention)
 * tespiti yapar ve utils.c kilit kancasina (DeadlockHookFn) baglanir.
 */

#define DD_MAX_THREADS   64
#define DD_MAX_RESOURCES 32
#define DD_MAX_CYCLE_LEN 64
#define DD_REASON_LEN    64

typedef struct {
    int id;
    char name[MAX_THREAD_NAME];
    bool active;
    int waiting_resource;
    uint64_t wait_start_ms;
    char wait_reason[DD_REASON_LEN];
    bool flagged_blocked;
    uint64_t blocked_events;
    uint64_t total_blocked_ms;
} DDThreadNode;

typedef struct {
    int id;
    char name[MAX_BUFFER_NAME];
    bool active;
    int owner_thread;
    uint64_t lock_count;
    uint64_t wait_samples;
    uint64_t contention_count;
    int current_waiters;
    int max_concurrent_waiters;
    uint64_t total_wait_ms;
    uint64_t max_wait_ms;
} DDResourceNode;

typedef struct {
    int length;
    int thread_ids[DD_MAX_CYCLE_LEN];
    int resource_ids[DD_MAX_CYCLE_LEN];
} DDCycle;

typedef struct {
    int thread_id;
    int resource_id;
    int owner_thread_id;
    uint64_t elapsed_ms;
    char reason[DD_REASON_LEN];
} DDBlockedEntry;

typedef struct {
    int resource_id;
    uint64_t lock_count;
    uint64_t contention_count;
    int current_waiters;
    double contention_ratio;
    double avg_wait_ms;
    uint64_t max_wait_ms;
} DDContentionEntry;

typedef struct {
    bool deadlock_detected;
    bool system_unsafe;             /* Lab11 isSafe() mantigi ile guvensiz durum bayragi */
    DDCycle cycle;

    int blocked_count;
    DDBlockedEntry blocked[DD_MAX_THREADS];

    int contention_count;
    DDContentionEntry contentions[DD_MAX_RESOURCES];
} DeadlockReport;

typedef struct {
    uint64_t total_checks;
    uint64_t deadlocks_detected;
    uint64_t total_blocked_events;
    uint64_t total_lock_acquisitions;
    uint64_t total_contentions;
    double avg_wait_ms;
    uint64_t max_wait_ms;
    uint64_t total_blocked_ms;
} DeadlockMetrics;

typedef void (*DeadlockCallback)(const DeadlockReport *report, void *user_ctx);

typedef struct {
    pthread_mutex_t lock;           /* Grafik verilerini koruyan kritik bolge kilidi */
    pthread_cond_t monitor_cond;

    DDThreadNode threads[DD_MAX_THREADS];
    int thread_count;

    DDResourceNode resources[DD_MAX_RESOURCES];
    int resource_count;

    /* Lab11 matris yapisi: alloc[t][r] (tahsis), request[t][r] (istek), avail[r] (bosta) */
    int alloc[DD_MAX_THREADS][DD_MAX_RESOURCES];
    int request[DD_MAX_THREADS][DD_MAX_RESOURCES];
    int avail[DD_MAX_RESOURCES];

    int blocked_threshold_ms;
    double contention_ratio_threshold;

    uint64_t total_checks;
    uint64_t deadlocks_detected;
    bool deadlock_ever_detected;

    FILE *report_file;

    pthread_t monitor_thread;
    bool monitor_running;
    int monitor_interval_ms;
    DeadlockCallback on_deadlock;
    void *callback_ctx;
} DeadlockDetector;

int dd_init(DeadlockDetector *dd, int blocked_threshold_ms);
void dd_destroy(DeadlockDetector *dd);
int dd_set_report_file(DeadlockDetector *dd, const char *filepath, bool unused_color);

/* Sila'nin utils.c register_deadlock_hook() arayuzune baglanan kanca */
void deadlock_detector_hook(const char *thread_name, const char *resource_name,
                            LockEventType event_type, void *user_data);
void dd_attach_to_utils(DeadlockDetector *dd);
void dd_detach_from_utils(void);

int dd_register_thread(DeadlockDetector *dd, const char *name);
int dd_register_resource(DeadlockDetector *dd, const char *name);
void dd_record_wait_start(DeadlockDetector *dd, const char *thread_name,
                          const char *resource_name, const char *reason);
void dd_record_acquired(DeadlockDetector *dd, const char *thread_name,
                        const char *resource_name);
void dd_record_released(DeadlockDetector *dd, const char *thread_name,
                        const char *resource_name);
void dd_record_wait_cancel(DeadlockDetector *dd, const char *thread_name,
                           const char *resource_name);

bool dd_check_now(DeadlockDetector *dd, DeadlockReport *report_out, bool log_output);
int dd_start_monitor(DeadlockDetector *dd, int interval_ms,
                     DeadlockCallback on_deadlock, void *user_ctx);
void dd_stop_monitor(DeadlockDetector *dd);
bool dd_was_deadlock_detected(DeadlockDetector *dd);

void dd_print_graph(DeadlockDetector *dd);
void dd_print_summary(DeadlockDetector *dd);
void dd_get_metrics(DeadlockDetector *dd, DeadlockMetrics *out);

#endif
