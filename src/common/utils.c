#define _POSIX_C_SOURCE 200809L

#include "common/utils.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * ============================================================================
 * Sakarya Üniversitesi - 2026-2027 Güz İşletim Sistemleri Dersi Projesi
 * Kişi 1 (Çekirdek Senkronizasyon ve Tampon Modülü)
 * Dosya: src/common/utils.c
 * Açıklama: Lab07 (kubDelik put/get + while bekleme + broadcast),
 *           Lab08 (Kritik Bölge kilitleme disiplini) ve Lab10 (çift kilit
 *           sıralaması ile kilitlenme) yapılarıyla uyumlu C / pthread
 *           gerçekleştirimi.
 * ============================================================================
 */

static pthread_mutex_t g_log_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_id_mutex = PTHREAD_MUTEX_INITIALIZER;
static int g_item_counter = 0;

static DeadlockHookFn g_deadlock_hook = NULL;
static void *g_deadlock_hook_data = NULL;
static pthread_mutex_t g_hook_mutex = PTHREAD_MUTEX_INITIALIZER;

/* --- Zaman ve Sayaç Yardımcıları --- */

double timespec_diff_ms(const struct timespec *start, const struct timespec *end) {
    if (!start || !end) {
        return 0.0;
    }
    double sec_diff = (double)(end->tv_sec - start->tv_sec);
    double nsec_diff = (double)(end->tv_nsec - start->tv_nsec);
    return (sec_diff * 1000.0) + (nsec_diff / 1000000.0);
}

void sleep_ms(int ms) {
    if (ms <= 0) {
        return;
    }
    struct timespec req;
    req.tv_sec = ms / 1000;
    req.tv_nsec = (long)(ms % 1000) * 1000000L;

    /* Milisaniye hassasiyetinde uyuma; kesinti olursa kalan süreyi tamamla */
    while (nanosleep(&req, &req) == -1) {
        continue;
    }
}

int next_item_value(void) {
    pthread_mutex_lock(&g_id_mutex);
    int val = ++g_item_counter;
    pthread_mutex_unlock(&g_id_mutex);
    return val;
}

/* --- Loglama ve Kilitlenme Bildirim Sistemi --- */

void logger_init(void) {
    /* Statik mutex ilklendirmesi kullanıldığı için ek işlem gerekmez */
}

void logger_destroy(void) {
    pthread_mutex_lock(&g_log_mutex);
    fflush(stdout);
    pthread_mutex_unlock(&g_log_mutex);
}

void log_event(const char *thread_name, const char *event_type, const char *fmt, ...) {
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);

    struct tm tm_info;
#ifdef _WIN32
    localtime_s(&tm_info, &now.tv_sec);
#else
    localtime_r(&now.tv_sec, &tm_info);
#endif

    char time_buf[32];
    snprintf(
        time_buf,
        sizeof(time_buf),
        "%02d:%02d:%02d.%03ld",
        tm_info.tm_hour,
        tm_info.tm_min,
        tm_info.tm_sec,
        now.tv_nsec / 1000000L
    );

    pthread_mutex_lock(&g_log_mutex);
    printf("[%s] [%-6s] [%-12s] ",
           time_buf,
           thread_name ? thread_name : "SISTEM",
           event_type ? event_type : "BILGI");

    va_list args;
    va_start(args, fmt);
    vprintf(fmt, args);
    va_end(args);

    printf("\n");
    fflush(stdout);
    pthread_mutex_unlock(&g_log_mutex);
}

void register_deadlock_hook(DeadlockHookFn hook, void *user_data) {
    pthread_mutex_lock(&g_hook_mutex);
    g_deadlock_hook = hook;
    g_deadlock_hook_data = user_data;
    pthread_mutex_unlock(&g_hook_mutex);
}

void notify_lock_event(const char *thread_name, const char *resource_name, LockEventType type) {
    pthread_mutex_lock(&g_hook_mutex);
    DeadlockHookFn hook = g_deadlock_hook;
    void *data = g_deadlock_hook_data;
    pthread_mutex_unlock(&g_hook_mutex);

    if (hook) {
        hook(thread_name, resource_name, type, data);
    }

    const char *tname = thread_name ? thread_name : "Bilinmeyen";
    const char *rname = resource_name ? resource_name : "Bilinmeyen";

    switch (type) {
        case LOCK_EVENT_WAIT_START:
            log_event(tname, "SENKRON", "Is parcacigi %s, %s kilidini bekliyor", tname, rname);
            break;
        case LOCK_EVENT_ACQUIRED:
            log_event(tname, "SENKRON", "Is parcacigi %s, %s kilidini aldi", tname, rname);
            break;
        case LOCK_EVENT_RELEASED:
            log_event(tname, "SENKRON", "Is parcacigi %s, %s kilidini birakti", tname, rname);
            break;
    }
}

/* --- Dahili Kilit Alma/Bırakma Yardımcıları (Lab08 kilit disiplini) --- */

static void lock_buffer_with_tracking(
    BoundedBuffer *buf,
    const char *thread_name,
    ThreadMetrics *metrics
) {
    struct timespec t_start, t_end;
    clock_gettime(CLOCK_MONOTONIC, &t_start);

    notify_lock_event(thread_name, buf->name, LOCK_EVENT_WAIT_START);
    pthread_mutex_lock(&buf->mutex);

    clock_gettime(CLOCK_MONOTONIC, &t_end);
    if (metrics) {
        metrics->block_count++;
        metrics->total_blocked_ms += timespec_diff_ms(&t_start, &t_end);
    }
    notify_lock_event(thread_name, buf->name, LOCK_EVENT_ACQUIRED);
}

static void unlock_buffer_with_tracking(BoundedBuffer *buf, const char *thread_name) {
    pthread_mutex_unlock(&buf->mutex);
    notify_lock_event(thread_name, buf->name, LOCK_EVENT_RELEASED);
}

/* --- Sınırlı Tampon (Bounded Buffer) Yönetimi --- */

BoundedBuffer *buffer_create(const char *name, int capacity) {
    if (!name || capacity <= 0) {
        return NULL;
    }

    BoundedBuffer *buf = (BoundedBuffer *)calloc(1, sizeof(BoundedBuffer));
    if (!buf) {
        return NULL;
    }

    buf->items = (BufferItem *)calloc((size_t)capacity, sizeof(BufferItem));
    if (!buf->items) {
        free(buf);
        return NULL;
    }

    snprintf(buf->name, MAX_BUFFER_NAME, "%s", name);
    buf->capacity = capacity;
    buf->count = 0;
    buf->head = 0;
    buf->tail = 0;
    buf->shutdown = false;

    pthread_mutex_init(&buf->mutex, NULL);
    pthread_cond_init(&buf->not_full, NULL);
    pthread_cond_init(&buf->not_empty, NULL);

    return buf;
}

void buffer_destroy(BoundedBuffer *buf) {
    if (!buf) {
        return;
    }
    pthread_cond_destroy(&buf->not_empty);
    pthread_cond_destroy(&buf->not_full);
    pthread_mutex_destroy(&buf->mutex);
    free(buf->items);
    free(buf);
}

bool buffer_is_full(BoundedBuffer *buf) {
    if (!buf) {
        return false;
    }
    pthread_mutex_lock(&buf->mutex);
    bool full = (buf->count == buf->capacity);
    pthread_mutex_unlock(&buf->mutex);
    return full;
}

bool buffer_is_empty(BoundedBuffer *buf) {
    if (!buf) {
        return true;
    }
    pthread_mutex_lock(&buf->mutex);
    bool empty = (buf->count == 0);
    pthread_mutex_unlock(&buf->mutex);
    return empty;
}

void buffer_signal_shutdown(BoundedBuffer *buf) {
    if (!buf) {
        return;
    }
    pthread_mutex_lock(&buf->mutex);
    buf->shutdown = true;
    /* Lab07 notifyAll() karşılığı: bekleyen tüm iş parçacıklarını uyandır */
    pthread_cond_broadcast(&buf->not_full);
    pthread_cond_broadcast(&buf->not_empty);
    pthread_mutex_unlock(&buf->mutex);
}

bool buffer_push(
    BoundedBuffer *buf,
    BufferItem item,
    const char *thread_name,
    ThreadMetrics *metrics
) {
    if (!buf) {
        return false;
    }

    lock_buffer_with_tracking(buf, thread_name, metrics);

    /*
     * ******** Kritik Bolge Baslangici (Lab07 kubDelik.put + Lab08) **********
     */
    while (buf->count == buf->capacity && !buf->shutdown) {
        struct timespec w_start, w_end;
        clock_gettime(CLOCK_MONOTONIC, &w_start);

        log_event(thread_name, "BEKLEME", "Tampon %s dolu (%d/%d), yer bekleniyor",
                  buf->name, buf->count, buf->capacity);
        pthread_cond_wait(&buf->not_full, &buf->mutex);

        clock_gettime(CLOCK_MONOTONIC, &w_end);
        if (metrics) {
            metrics->wait_count++;
            metrics->total_wait_ms += timespec_diff_ms(&w_start, &w_end);
        }
    }

    if (buf->shutdown) {
        unlock_buffer_with_tracking(buf, thread_name);
        return false;
    }

    /* Öğeyi dairesel tamponun sonuna ekle */
    buf->items[buf->tail] = item;
    buf->tail = (buf->tail + 1) % buf->capacity;
    buf->count++;

    if (metrics) {
        metrics->items_produced++;
    }

    log_event(thread_name, "URETIM", "Deger %d -> Tampon %s (Doluluk: %d/%d)",
              item.value, buf->name, buf->count, buf->capacity);

    /* Lab07 notifyAll() mantığıyla bekleyen tüketicileri uyandır */
    pthread_cond_broadcast(&buf->not_empty);
    /*
     * ******** Kritik Bolge Bitisi *******************************************
     */

    unlock_buffer_with_tracking(buf, thread_name);
    return true;
}

bool buffer_pop(
    BoundedBuffer *buf,
    BufferItem *out_item,
    const char *thread_name,
    ThreadMetrics *metrics
) {
    if (!buf || !out_item) {
        return false;
    }

    lock_buffer_with_tracking(buf, thread_name, metrics);

    /*
     * ******** Kritik Bolge Baslangici (Lab07 kubDelik.get + Lab08) **********
     */
    while (buf->count == 0 && !buf->shutdown) {
        struct timespec w_start, w_end;
        clock_gettime(CLOCK_MONOTONIC, &w_start);

        log_event(thread_name, "BEKLEME", "Tampon %s bos (0/%d), veri bekleniyor",
                  buf->name, buf->capacity);
        pthread_cond_wait(&buf->not_empty, &buf->mutex);

        clock_gettime(CLOCK_MONOTONIC, &w_end);
        if (metrics) {
            metrics->wait_count++;
            metrics->total_wait_ms += timespec_diff_ms(&w_start, &w_end);
        }
    }

    if (buf->shutdown && buf->count == 0) {
        unlock_buffer_with_tracking(buf, thread_name);
        return false;
    }

    /* Öğeyi dairesel tamponun başından al ve tampondan sil */
    *out_item = buf->items[buf->head];
    buf->head = (buf->head + 1) % buf->capacity;
    buf->count--;

    if (metrics) {
        metrics->items_consumed++;
    }

    log_event(thread_name, "TUKETIM", "Deger %d <- Tampon %s (Doluluk: %d/%d)",
              out_item->value, buf->name, buf->count, buf->capacity);

    /* Lab07 notifyAll() mantığıyla bekleyen üreticileri uyandır */
    pthread_cond_broadcast(&buf->not_full);
    /*
     * ******** Kritik Bolge Bitisi *******************************************
     */

    unlock_buffer_with_tracking(buf, thread_name);
    return true;
}

bool buffer_transfer(
    BoundedBuffer *src,
    BoundedBuffer *dst,
    const char *thread_name,
    int process_ms,
    bool hold_both_locks,
    bool reverse_lock_order,
    ThreadMetrics *metrics
) {
    if (!src || !dst) {
        return false;
    }

    /*
     * Normal zincirleme akış (ör. B>C3>A):
     * Kaynak tampondan get (buffer_pop) ile öğeyi alır, işleme süresini
     * sleep_ms() ile bekler ve hedef tampona put (buffer_push) ile yazar.
     */
    if (!hold_both_locks) {
        BufferItem item;
        if (!buffer_pop(src, &item, thread_name, metrics)) {
            return false;
        }

        sleep_ms(process_ms);

        snprintf(item.producer_name, MAX_THREAD_NAME, "%s", thread_name);
        return buffer_push(dst, item, thread_name, metrics);
    }

    /*
     * Deney 3 (Kilitlenme Senaryosu — Lab10 ThreadDemo1 kilit sırası yapısı):
     * Bir grup önce first (src) kilidini tutup second (dst) kilidini beklerken,
     * diğer grup (reverse_lock_order == true) önce dst kilidini tutup src
     * kilidini bekler. İki kilit arasında sleep_ms() ile döngüsel bekleme oluşur.
     */
    BoundedBuffer *first = reverse_lock_order ? dst : src;
    BoundedBuffer *second = reverse_lock_order ? src : dst;

    lock_buffer_with_tracking(first, thread_name, metrics);
    log_event(thread_name, "KILIT_SIRASI",
              "%s kilidini tutuyor, %s kilidini bekliyor...",
              first->name, second->name);

    sleep_ms(process_ms > 0 ? process_ms : 1);

    lock_buffer_with_tracking(second, thread_name, metrics);
    log_event(thread_name, "KILIT_SIRASI",
              "%s ve %s kilitleri birlikte tutuldu",
              first->name, second->name);

    /*
     * ******** Kritik Bolge Baslangici ***************************************
     */
    bool ok = false;
    if (!src->shutdown && !dst->shutdown && src->count > 0 && dst->count < dst->capacity) {
        BufferItem item = src->items[src->head];
        src->head = (src->head + 1) % src->capacity;
        src->count--;

        snprintf(item.producer_name, MAX_THREAD_NAME, "%s", thread_name);
        dst->items[dst->tail] = item;
        dst->tail = (dst->tail + 1) % dst->capacity;
        dst->count++;

        if (metrics) {
            metrics->items_consumed++;
            metrics->items_produced++;
        }

        log_event(thread_name, "ZINCIR", "Deger %d: %s -> %s (Doluluk %s:%d/%d, %s:%d/%d)",
                  item.value, src->name, dst->name,
                  src->name, src->count, src->capacity,
                  dst->name, dst->count, dst->capacity);

        pthread_cond_broadcast(&src->not_full);
        pthread_cond_broadcast(&dst->not_empty);
        ok = true;
    }
    /*
     * ******** Kritik Bolge Bitisi *******************************************
     */

    unlock_buffer_with_tracking(second, thread_name);
    unlock_buffer_with_tracking(first, thread_name);
    return ok;
}
