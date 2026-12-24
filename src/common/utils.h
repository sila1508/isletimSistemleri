#ifndef UTILS_H
#define UTILS_H

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <time.h>

/*
 * ============================================================================
 * Sakarya Üniversitesi - 2026-2027 Güz İşletim Sistemleri Dersi Projesi
 * Kişi 1 (Çekirdek Senkronizasyon ve Tampon Modülü)
 * Dosya: src/common/utils.h
 * Açıklama: Lab07 (ureticiTuketici / kubDelik put-get), Lab08 (Kritik Bölge
 *           senkronizasyonu), Lab09 (Semafor disiplini) ve Lab10 (Deadlock
 *           kilit sıralaması) yapıları esas alınarak C / pthread ile
 *           gerçekleştirilmiş sınırlı tampon, metrik, loglama ve kilitlenme
 *           bildirim arayüzlerini tanımlar.
 * ============================================================================
 */

#define MAX_BUFFER_NAME 32
#define MAX_THREAD_NAME 32
#define MAX_BUFFERS 16

/*
 * Tamponda taşınacak veri birimi:
 * Ödev gereksinimine göre üreticiler tamsayı (value) üretir;
 * izlenebilirlik için üretici adı ve zaman damgası da tutulur.
 */
typedef struct {
    int value;                      /* Üretilen tamsayı veri */
    char producer_name[MAX_THREAD_NAME]; /* Öğeyi üreten iş parçacığının adı */
    struct timespec created_at;     /* Öğenin oluşturulma zamanı */
} BufferItem;

/*
 * Sınırlı Tampon (Bounded Buffer) Yapısı (Lab07 kubDelik yapısının çoklu-öğe C karşılığı):
 * Dairesel dizi (circular buffer) mantığıyla çalışır.
 * pthread_mutex_t ile karşılıklı dışlama (mutual exclusion),
 * pthread_cond_t ile while(...) wait / notifyAll() senkronizasyonu sağlar.
 */
typedef struct {
    char name[MAX_BUFFER_NAME];     /* Tampon adı (ör. "A", "B") */
    BufferItem *items;              /* Dinamik olarak ayrılan veri dizisi */
    int capacity;                   /* Tamponun maksimum kapasitesi */
    int count;                      /* Tampondaki mevcut öğe sayısı */
    int head;                       /* Okuma (tüketme) indeksi */
    int tail;                       /* Yazma (üretme) indeksi */

    pthread_mutex_t mutex;          /* Kritik bölge kilidi (Lab08 lockObject karşılığı) */
    pthread_cond_t not_full;        /* Tamponda boş yer açıldığında uyandırma */
    pthread_cond_t not_empty;       /* Tampona yeni veri eklendiğinde uyandırma */

    bool shutdown;                  /* Süre dolduğunda bekleyenleri uyandırmak için */
} BoundedBuffer;

/*
 * Kilitlenme (Deadlock) Tespit Modülü Bildirim Arayüzü:
 * Kişi 2'nin geliştireceği kilitlenme tespit modülüne kilit alma,
 * bekleme ve bırakma olaylarını bildirmek için kullanılır.
 */
typedef enum {
    LOCK_EVENT_WAIT_START = 0,      /* İş parçacığı kilidi beklemeye başladı */
    LOCK_EVENT_ACQUIRED,            /* İş parçacığı kilidi aldı */
    LOCK_EVENT_RELEASED             /* İş parçacığı kilidi bıraktı */
} LockEventType;

typedef void (*DeadlockHookFn)(
    const char *thread_name,
    const char *resource_name,
    LockEventType event_type,
    void *user_data
);

/*
 * İş Parçacığı Performans Metrikleri:
 * Verim (throughput), ortalama bekleme süresi ve bloke olma süresi
 * hesaplamaları için kullanılır.
 */
typedef struct {
    uint64_t items_produced;        /* Üretilen toplam öğe sayısı */
    uint64_t items_consumed;        /* Tüketilen toplam öğe sayısı */
    uint64_t wait_count;            /* Tampon (dolu/boş) bekleme sayısı */
    double total_wait_ms;           /* Toplam tampon bekleme süresi (ms) */
    uint64_t block_count;           /* Mutex kilidi bekleme sayısı */
    double total_blocked_ms;        /* Mutex kilidinde bloke kalınan toplam süre (ms) */
} ThreadMetrics;

/*
 * Üretici (Producer) İş Parçacığı Konfigürasyonu (Lab07 uretici sınıfı karşılığı):
 * Örnek kural: P1>A, aralık: P1:2 (2 ms)
 */
typedef struct {
    char name[MAX_THREAD_NAME];     /* İş parçacığı adı (ör. "P1") */
    BoundedBuffer *target_buffer;   /* Veri yazılacak hedef tampon (ör. A) */
    int interval_ms;                /* Üretim aralığı (milisaniye) */
    volatile bool *running;         /* Genel çalışma bayrağı */
    ThreadMetrics metrics;          /* Bu iş parçacığına ait metrikler */
} ProducerArgs;

/*
 * Tüketici (Consumer) İş Parçacığı Konfigürasyonu (Lab07 tuketici sınıfı karşılığı):
 * - Tekli tüketim (ör. A>C1): target_buffer == NULL
 * - Zincirleme tüketim-üretim (ör. B>C3>A): target_buffer != NULL
 * - Deney 3 (Kilitlenme, Lab10 ThreadDemo1 yapısı): hold_both_locks == true iken
 *   reverse_lock_order değeri ile iki tamponun kilitleri düz (src->dst) veya
 *   zıt sırada (dst->src) alınarak döngüsel bekleme oluşturulur.
 */
typedef struct {
    char name[MAX_THREAD_NAME];     /* İş parçacığı adı (ör. "C1", "C3") */
    BoundedBuffer *source_buffer;   /* Veri okunacak kaynak tampon (ör. B) */
    BoundedBuffer *target_buffer;   /* Zincirleme akışta hedef tampon (ör. A veya NULL) */
    int interval_ms;                /* Tüketme/işleme süresi (milisaniye) */
    bool hold_both_locks;           /* İki tampon kilidini aynı anda tutma (Deney 3) */
    bool reverse_lock_order;        /* Kilit alma sırasını ters çevir (dst -> src) */
    volatile bool *running;         /* Genel çalışma bayrağı */
    ThreadMetrics metrics;          /* Bu iş parçacığına ait metrikler */
} ConsumerArgs;

/* --- Tampon Yönetimi ve Dolu/Boş Kontrol Fonksiyonları --- */

/* Belirtilen isim ve kapasitede yeni bir sınırlı tampon oluşturur. */
BoundedBuffer *buffer_create(const char *name, int capacity);

/* Tampon kaynaklarını (bellek, mutex, koşul değişkenleri) serbest bırakır. */
void buffer_destroy(BoundedBuffer *buf);

/* Tamponun dolu olup olmadığını iş parçacığı güvenli şekilde kontrol eder. */
bool buffer_is_full(BoundedBuffer *buf);

/* Tamponun boş olup olmadığını iş parçacığı güvenli şekilde kontrol eder. */
bool buffer_is_empty(BoundedBuffer *buf);

/* Kapanış sinyali göndererek tampondaki tüm bekleyen iş parçacıklarını uyandırır. */
void buffer_signal_shutdown(BoundedBuffer *buf);

/*
 * Tampona tamsayı öğe ekler (Lab07 kubDelik.put() karşılığı).
 * Tampon doluysa yer açılana kadar veya shutdown gelene kadar bekler.
 */
bool buffer_push(
    BoundedBuffer *buf,
    BufferItem item,
    const char *thread_name,
    ThreadMetrics *metrics
);

/*
 * Tampondan öğe çıkarır (Lab07 kubDelik.get() karşılığı).
 * Tampon boşsa veri gelene kadar veya shutdown gelene kadar bekler.
 */
bool buffer_pop(
    BoundedBuffer *buf,
    BufferItem *out_item,
    const char *thread_name,
    ThreadMetrics *metrics
);

/* Lab07 (put/get) isimlendirmesi ile birebir uyumlu sarmalayıcılar */
static inline bool buffer_put(
    BoundedBuffer *buf,
    BufferItem item,
    const char *thread_name,
    ThreadMetrics *metrics
) {
    return buffer_push(buf, item, thread_name, metrics);
}

static inline bool buffer_get(
    BoundedBuffer *buf,
    BufferItem *out_item,
    const char *thread_name,
    ThreadMetrics *metrics
) {
    return buffer_pop(buf, out_item, thread_name, metrics);
}

/*
 * Zincirleme tüketim-üretim (B>C3>A) ve Deney 3 kilitlenme senaryosu için
 * kaynak tampondan okuyup hedef tampona aktarım yapar.
 */
bool buffer_transfer(
    BoundedBuffer *src,
    BoundedBuffer *dst,
    const char *thread_name,
    int process_ms,
    bool hold_both_locks,
    bool reverse_lock_order,
    ThreadMetrics *metrics
);

/* --- Loglama, Zamanlama ve Kilitlenme Bildirim Yardımcıları --- */

void logger_init(void);
void logger_destroy(void);

/* Standart formatlı olay logu yazar. */
void log_event(const char *thread_name, const char *event_type, const char *fmt, ...);

/* Kilitlenme tespit modülü için geri çağırım (hook) kaydeder. */
void register_deadlock_hook(DeadlockHookFn hook, void *user_data);

/* Kilit alma/bekleme/bırakma olayını kilitlenme modülüne ve loglara bildirir. */
void notify_lock_event(const char *thread_name, const char *resource_name, LockEventType type);

/* Milisaniye cinsinden uyuma yardımcısı (zamanlama simülasyonu). */
void sleep_ms(int ms);

/* İki timespec arasındaki farkı milisaniye cinsinden hesaplar. */
double timespec_diff_ms(const struct timespec *start, const struct timespec *end);

/* Üretilecek bir sonraki benzersiz tamsayı değerini döndürür. */
int next_item_value(void);

#endif /* UTILS_H */
