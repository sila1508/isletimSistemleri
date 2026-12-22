#ifndef DEADLOCK_DETECTOR_H
#define DEADLOCK_DETECTOR_H

#include "common/utils.h"

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

/*
 * ============================================================================
 * Sakarya Üniversitesi - 2026-2027 Güz İşletim Sistemleri Dersi Projesi
 * Kişi 2 — Hafsa (Kilitlenme Tespiti ve Yapılandırma Ayrıştırıcısı)
 * Dosya: src/common/deadlock_detector.h
 * Açıklama: Kaynak Tahsis Grafiği (RAG) ve Bekleme Grafiği (WFG) tabanlı
 *           kilitlenme (deadlock) tespit modülü.
 *           - Döngüsel bekleme (Circular Wait) tespiti (3 renkli DFS)
 *           - Bloke olmuş iş parçacıkları tespiti (eşik süresi tabanlı)
 *           - Kaynak çekişmesi (Resource Contention) analizi
 *           Sıla'nın (Kişi 1) src/common/utils.h dosyasındaki DeadlockHookFn
 *           ve register_deadlock_hook() arayüzüne doğrudan bağlanır.
 * ============================================================================
 */

#define DD_MAX_THREADS   64
#define DD_MAX_RESOURCES 32
#define DD_MAX_CYCLE_LEN 64
#define DD_REASON_LEN    64

/* İzlenen iş parçacığı düğümü */
typedef struct {
    int id;
    char name[MAX_THREAD_NAME];
    bool active;

    int waiting_resource;             /* Beklediği kaynak ID'si (-1 ise beklemiyor) */
    uint64_t wait_start_ms;           /* Beklemeye başladığı monotonik zaman (ms) */
    char wait_reason[DD_REASON_LEN];  /* Bekleme nedeni ("Tampon Kilidi" vb.) */
    bool flagged_blocked;             /* Mevcut bekleme süresinde bloke sayıldı mı? */

    uint64_t blocked_events;          /* Toplam bloke olma olay sayısı */
    uint64_t total_blocked_ms;        /* Bloke kalınan toplam süre (ms) */
} DDThreadNode;

/* İzlenen kaynak (tampon kilidi) düğümü */
typedef struct {
    int id;
    char name[MAX_BUFFER_NAME];
    bool active;

    int owner_thread;                 /* Kaynağı şu an tutan iş parçacığı (-1: boş) */
    uint64_t lock_count;              /* Başarılı kilitleme sayısı */
    uint64_t wait_samples;            /* Bekleme süresi ölçülen toplam istek sayısı */
    uint64_t contention_count;        /* Kaynak doluyken bekleme yaşanan istek sayısı */
    int current_waiters;              /* Anlık olarak kaynağı bekleyen sayısı */
    int max_concurrent_waiters;       /* Gözlenen en yüksek eş zamanlı bekleyen */
    uint64_t total_wait_ms;           /* Toplam bekleme süresi (ms) */
    uint64_t max_wait_ms;             /* Gözlenen en uzun bekleme süresi (ms) */
} DDResourceNode;

/* Tespit edilen döngüsel bekleme çevrimi */
typedef struct {
    int length;
    int thread_ids[DD_MAX_CYCLE_LEN];
    int resource_ids[DD_MAX_CYCLE_LEN];
} DDCycle;

/* Tespit edilen bloke iş parçacığı kaydı */
typedef struct {
    int thread_id;
    int resource_id;
    int owner_thread_id;
    uint64_t elapsed_ms;
    char reason[DD_REASON_LEN];
} DDBlockedEntry;

/* Yüksek çekişmeli kaynak kaydı */
typedef struct {
    int resource_id;
    uint64_t lock_count;
    uint64_t contention_count;
    int current_waiters;
    double contention_ratio;
    double avg_wait_ms;
    uint64_t max_wait_ms;
} DDContentionEntry;

/* Anlık analiz raporu */
typedef struct {
    bool deadlock_detected;
    DDCycle cycle;

    int blocked_count;
    DDBlockedEntry blocked[DD_MAX_THREADS];

    int contention_count;
    DDContentionEntry contentions[DD_MAX_RESOURCES];
} DeadlockReport;

/* Deney performans tabloları için özet metrikler */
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

/* Kilitlenme tespit edildiğinde çağrılan isteğe bağlı geri çağırım */
typedef void (*DeadlockCallback)(const DeadlockReport *report, void *user_ctx);

/* Kilitlenme tespit motoru ana yapısı */
typedef struct {
    pthread_mutex_t lock;          /* Dahili grafik kilidi (harici kilit çağrısı yapmaz) */
    pthread_cond_t monitor_cond;   /* Arka plan izleyici bekleme/uyandırma koşulu */

    DDThreadNode threads[DD_MAX_THREADS];
    int thread_count;

    DDResourceNode resources[DD_MAX_RESOURCES];
    int resource_count;

    int blocked_threshold_ms;
    double contention_ratio_threshold;

    uint64_t total_checks;
    uint64_t deadlocks_detected;
    bool deadlock_ever_detected;

    /* Rapor çıktısının ayrıca yazılacağı isteğe bağlı dosya */
    FILE *report_file;
    bool use_ansi_color;

    /* Arka plan izleyici iş parçacığı */
    pthread_t monitor_thread;
    bool monitor_running;
    int monitor_interval_ms;
    DeadlockCallback on_deadlock;
    void *callback_ctx;
} DeadlockDetector;

/* Tespit motorunu başlatır (blocked_threshold_ms: bloke sayılma eşiği). */
int dd_init(DeadlockDetector *dd, int blocked_threshold_ms);

/* Tespit motorunu durdurur ve tüm kaynakları temizler. */
void dd_destroy(DeadlockDetector *dd);

/* Kilitlenme/bloke/çekişme raporlarının ayrıca kaydedileceği log dosyasını açar. */
int dd_set_report_file(DeadlockDetector *dd, const char *filepath, bool use_ansi_color);

/*
 * Sıla'nın (Kişi 1) register_deadlock_hook() arayüzüyle birebir uyumlu geri çağırım.
 * dd_attach_to_utils() çağrıldığında tüm tampon kilit olayları otomatik izlenir.
 */
void deadlock_detector_hook(
    const char *thread_name,
    const char *resource_name,
    LockEventType event_type,
    void *user_data
);

/* Tespit motorunu src/common/utils.c kilit olaylarına bağlar / ayırır. */
void dd_attach_to_utils(DeadlockDetector *dd);
void dd_detach_from_utils(void);

/* Manuel kayıt ve olay bildirimi (birim testleri ve özel senaryolar için). */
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

/* Anlık döngüsel bekleme, bloke iş parçacığı ve kaynak çekişmesi kontrolü yapar. */
bool dd_check_now(DeadlockDetector *dd, DeadlockReport *report_out, bool log_output);

/* Arka plan periyodik izleyici iş parçacığını başlatır / durdurur. */
int dd_start_monitor(DeadlockDetector *dd, int interval_ms,
                     DeadlockCallback on_deadlock, void *user_ctx);
void dd_stop_monitor(DeadlockDetector *dd);

/* En az bir kez kilitlenme yakalanıp yakalanmadığını döndürür. */
bool dd_was_deadlock_detected(DeadlockDetector *dd);

/* Mevcut RAG/WFG grafiğini ve özet metrik tablosunu terminale + rapor dosyasına yazar. */
void dd_print_graph(DeadlockDetector *dd);
void dd_print_summary(DeadlockDetector *dd);
void dd_get_metrics(DeadlockDetector *dd, DeadlockMetrics *out);

#endif /* DEADLOCK_DETECTOR_H */
