#define _POSIX_C_SOURCE 200809L

#include "common/deadlock_detector.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

/*
 * ============================================================================
 * Sakarya Üniversitesi - 2026-2027 Güz İşletim Sistemleri Dersi Projesi
 * Kişi 2 — Hafsa (Kilitlenme Tespiti ve Yapılandırma Ayrıştırıcısı)
 * Dosya: src/deadlock_detector.c
 * Açıklama: Kaynak Tahsis Grafiği (RAG) ve Bekleme Grafiği (WFG) üzerinde
 *           gerçek zamanlı döngüsel bekleme (circular wait), bloke olmuş
 *           iş parçacıkları ve kaynak çekişmesi tespiti.
 * ============================================================================
 */

#define ANSI_RESET   "\033[0m"
#define ANSI_BOLDRED "\033[1;31m"
#define ANSI_YELLOW  "\033[33m"
#define ANSI_CYAN    "\033[36m"

/* Monotonik milisaniye zaman damgası döndürür. */
static uint64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000ULL);
}

/* Hem terminale hem de açık rapor dosyasına biçimli metin yazar. */
static void report_write(FILE *fp, const char *ansi_color, bool use_color, const char *fmt, ...) {
    char buf[4096];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    if (use_color && ansi_color != NULL) {
        fprintf(stdout, "%s%s%s", ansi_color, buf, ANSI_RESET);
    } else {
        fputs(buf, stdout);
    }
    fflush(stdout);

    if (fp != NULL) {
        fputs(buf, fp);
        fflush(fp);
    }
}

/* İsimle iş parçacığı bulur veya yoksa otomatik ekler (dd->lock tutulurken çağrılır). */
static int find_or_add_thread_locked(DeadlockDetector *dd, const char *name) {
    if (!name || name[0] == '\0') {
        return -1;
    }
    for (int i = 0; i < dd->thread_count; i++) {
        if (strcmp(dd->threads[i].name, name) == 0) {
            dd->threads[i].active = true;
            return i;
        }
    }
    if (dd->thread_count >= DD_MAX_THREADS) {
        return -1;
    }
    int id = dd->thread_count++;
    DDThreadNode *t = &dd->threads[id];
    memset(t, 0, sizeof(*t));
    t->id = id;
    snprintf(t->name, sizeof(t->name), "%.*s", (int)(sizeof(t->name) - 1), name);
    t->active = true;
    t->waiting_resource = -1;
    return id;
}

/* İsimle kaynak bulur veya yoksa otomatik ekler (dd->lock tutulurken çağrılır). */
static int find_or_add_resource_locked(DeadlockDetector *dd, const char *name) {
    if (!name || name[0] == '\0') {
        return -1;
    }
    for (int i = 0; i < dd->resource_count; i++) {
        if (strcmp(dd->resources[i].name, name) == 0) {
            dd->resources[i].active = true;
            return i;
        }
    }
    if (dd->resource_count >= DD_MAX_RESOURCES) {
        return -1;
    }
    int id = dd->resource_count++;
    DDResourceNode *r = &dd->resources[id];
    memset(r, 0, sizeof(*r));
    r->id = id;
    snprintf(r->name, sizeof(r->name), "%.*s", (int)(sizeof(r->name) - 1), name);
    r->active = true;
    r->owner_thread = -1;
    return id;
}

int dd_init(DeadlockDetector *dd, int blocked_threshold_ms) {
    if (!dd) {
        return -1;
    }
    memset(dd, 0, sizeof(*dd));

    if (pthread_mutex_init(&dd->lock, NULL) != 0) {
        return -1;
    }
    if (pthread_cond_init(&dd->monitor_cond, NULL) != 0) {
        pthread_mutex_destroy(&dd->lock);
        return -1;
    }

    dd->blocked_threshold_ms = (blocked_threshold_ms > 0) ? blocked_threshold_ms : 800;
    dd->contention_ratio_threshold = 0.30; /* %30 üzeri bekleme: yüksek çekişme */
    dd->monitor_interval_ms = 250;
    dd->use_ansi_color = true;
    return 0;
}

void dd_destroy(DeadlockDetector *dd) {
    if (!dd) {
        return;
    }
    dd_stop_monitor(dd);

    pthread_mutex_lock(&dd->lock);
    if (dd->report_file != NULL) {
        fflush(dd->report_file);
        fclose(dd->report_file);
        dd->report_file = NULL;
    }
    pthread_mutex_unlock(&dd->lock);

    pthread_cond_destroy(&dd->monitor_cond);
    pthread_mutex_destroy(&dd->lock);
}

int dd_set_report_file(DeadlockDetector *dd, const char *filepath, bool use_ansi_color) {
    if (!dd) {
        return -1;
    }
    pthread_mutex_lock(&dd->lock);
    dd->use_ansi_color = use_ansi_color;

    if (dd->report_file != NULL) {
        fclose(dd->report_file);
        dd->report_file = NULL;
    }

    int rc = 0;
    if (filepath != NULL && filepath[0] != '\0') {
        dd->report_file = fopen(filepath, "w");
        if (!dd->report_file) {
            rc = -1;
        }
    }
    pthread_mutex_unlock(&dd->lock);
    return rc;
}

int dd_register_thread(DeadlockDetector *dd, const char *name) {
    if (!dd || !name) {
        return -1;
    }
    pthread_mutex_lock(&dd->lock);
    int id = find_or_add_thread_locked(dd, name);
    pthread_mutex_unlock(&dd->lock);
    return id;
}

int dd_register_resource(DeadlockDetector *dd, const char *name) {
    if (!dd || !name) {
        return -1;
    }
    pthread_mutex_lock(&dd->lock);
    int id = find_or_add_resource_locked(dd, name);
    pthread_mutex_unlock(&dd->lock);
    return id;
}

void dd_record_wait_start(DeadlockDetector *dd, const char *thread_name,
                          const char *resource_name, const char *reason) {
    if (!dd || !thread_name || !resource_name) {
        return;
    }
    pthread_mutex_lock(&dd->lock);

    int tid = find_or_add_thread_locked(dd, thread_name);
    int rid = find_or_add_resource_locked(dd, resource_name);
    if (tid >= 0 && rid >= 0) {
        DDThreadNode *t = &dd->threads[tid];
        DDResourceNode *r = &dd->resources[rid];

        /* Aynı iş parçacığı daha önce başka bir kaynak bekliyorsa sayacı düzelt */
        if (t->waiting_resource >= 0 && t->waiting_resource != rid) {
            DDResourceNode *prev = &dd->resources[t->waiting_resource];
            if (prev->current_waiters > 0) {
                prev->current_waiters--;
            }
        }

        if (t->waiting_resource != rid) {
            r->current_waiters++;
            if (r->current_waiters > r->max_concurrent_waiters) {
                r->max_concurrent_waiters = r->current_waiters;
            }
        }

        t->waiting_resource = rid;
        t->wait_start_ms = now_ms();
        t->flagged_blocked = false;
        snprintf(t->wait_reason, sizeof(t->wait_reason), "%.*s",
                 (int)(sizeof(t->wait_reason) - 1),
                 (reason && reason[0] != '\0') ? reason : "Tampon Kilidi");

        /* Kaynak başka bir iş parçacığında ise çekişme (contention) sayacını artır */
        if (r->owner_thread >= 0 && r->owner_thread != tid) {
            r->contention_count++;
        }
    }

    pthread_mutex_unlock(&dd->lock);
}

void dd_record_acquired(DeadlockDetector *dd, const char *thread_name,
                        const char *resource_name) {
    if (!dd || !thread_name || !resource_name) {
        return;
    }
    pthread_mutex_lock(&dd->lock);

    int tid = find_or_add_thread_locked(dd, thread_name);
    int rid = find_or_add_resource_locked(dd, resource_name);
    if (tid >= 0 && rid >= 0) {
        DDThreadNode *t = &dd->threads[tid];
        DDResourceNode *r = &dd->resources[rid];

        uint64_t elapsed = 0;
        if (t->waiting_resource == rid && t->wait_start_ms > 0) {
            uint64_t cur = now_ms();
            elapsed = (cur >= t->wait_start_ms) ? (cur - t->wait_start_ms) : 0;
            if (r->current_waiters > 0) {
                r->current_waiters--;
            }
            if (t->flagged_blocked) {
                t->total_blocked_ms += elapsed;
            }
        }

        t->waiting_resource = -1;
        t->wait_start_ms = 0;
        t->flagged_blocked = false;
        t->wait_reason[0] = '\0';

        r->owner_thread = tid;
        r->lock_count++;
        r->wait_samples++;
        r->total_wait_ms += elapsed;
        if (elapsed > r->max_wait_ms) {
            r->max_wait_ms = elapsed;
        }
    }

    pthread_mutex_unlock(&dd->lock);
}

void dd_record_released(DeadlockDetector *dd, const char *thread_name,
                        const char *resource_name) {
    if (!dd || !thread_name || !resource_name) {
        return;
    }
    pthread_mutex_lock(&dd->lock);

    int tid = find_or_add_thread_locked(dd, thread_name);
    int rid = find_or_add_resource_locked(dd, resource_name);
    if (tid >= 0 && rid >= 0) {
        DDResourceNode *r = &dd->resources[rid];
        /*
         * Yarış koruması: Sıla'nın unlock_buffer_with_tracking() fonksiyonu
         * pthread_mutex_unlock sonrasında LOCK_EVENT_RELEASED gönderdiği için,
         * başka bir iş parçacığı kilidi çoktan devraldıysa onun sahipliğini silme.
         */
        if (r->owner_thread == tid) {
            r->owner_thread = -1;
        }
    }

    pthread_mutex_unlock(&dd->lock);
}

void dd_record_wait_cancel(DeadlockDetector *dd, const char *thread_name,
                           const char *resource_name) {
    if (!dd || !thread_name || !resource_name) {
        return;
    }
    pthread_mutex_lock(&dd->lock);

    int tid = find_or_add_thread_locked(dd, thread_name);
    int rid = find_or_add_resource_locked(dd, resource_name);
    if (tid >= 0 && rid >= 0) {
        DDThreadNode *t = &dd->threads[tid];
        DDResourceNode *r = &dd->resources[rid];

        if (t->waiting_resource == rid) {
            uint64_t cur = now_ms();
            uint64_t elapsed = (t->wait_start_ms > 0 && cur >= t->wait_start_ms)
                                   ? (cur - t->wait_start_ms)
                                   : 0;
            if (r->current_waiters > 0) {
                r->current_waiters--;
            }
            r->wait_samples++;
            r->total_wait_ms += elapsed;
            if (elapsed > r->max_wait_ms) {
                r->max_wait_ms = elapsed;
            }
            if (t->flagged_blocked) {
                t->total_blocked_ms += elapsed;
            }
            t->waiting_resource = -1;
            t->wait_start_ms = 0;
            t->flagged_blocked = false;
            t->wait_reason[0] = '\0';
        }
    }

    pthread_mutex_unlock(&dd->lock);
}

/* Sıla'nın (Kişi 1) utils.c kilit bildirimlerine bağlanan geri çağırım fonksiyonu */
void deadlock_detector_hook(
    const char *thread_name,
    const char *resource_name,
    LockEventType event_type,
    void *user_data
) {
    DeadlockDetector *dd = (DeadlockDetector *)user_data;
    if (!dd || !thread_name || !resource_name) {
        return;
    }

    switch (event_type) {
        case LOCK_EVENT_WAIT_START:
            dd_record_wait_start(dd, thread_name, resource_name, "Tampon Kilidi");
            break;
        case LOCK_EVENT_ACQUIRED:
            dd_record_acquired(dd, thread_name, resource_name);
            break;
        case LOCK_EVENT_RELEASED:
            dd_record_released(dd, thread_name, resource_name);
            break;
    }
}

void dd_attach_to_utils(DeadlockDetector *dd) {
    register_deadlock_hook(deadlock_detector_hook, dd);
}

void dd_detach_from_utils(void) {
    register_deadlock_hook(NULL, NULL);
}

/*
 * Bekleme Grafiği (WFG) üzerinde 3 renkli DFS ile döngüsel bekleme çevrimi arar.
 * 0: Beyaz (ziyaret edilmedi), 1: Gri (aktif yığında), 2: Siyah (tamamlandı).
 * NOT: Çağrılırken dd->lock tutuluyor olmalıdır.
 */
static bool detect_circular_wait_locked(const DeadlockDetector *dd, DDCycle *cycle_out) {
    int n = dd->thread_count;
    int color[DD_MAX_THREADS];
    int path_threads[DD_MAX_THREADS];
    int path_res[DD_MAX_THREADS];

    memset(color, 0, sizeof(color));

    for (int start = 0; start < n; start++) {
        if (!dd->threads[start].active || color[start] != 0) {
            continue;
        }

        int cur = start;
        int depth = 0;

        while (cur >= 0 && cur < n && dd->threads[cur].active) {
            if (color[cur] == 2) {
                break; /* Önceden çevrimsiz olarak işaretlenmiş düğüm */
            }
            if (color[cur] == 1) {
                /* Döngüsel bekleme tespit edildi! Çevrim zincirini çıkar */
                int cycle_start = -1;
                for (int k = 0; k < depth; k++) {
                    if (path_threads[k] == cur) {
                        cycle_start = k;
                        break;
                    }
                }
                if (cycle_start >= 0 && cycle_out != NULL) {
                    int len = 0;
                    for (int k = cycle_start; k < depth && len < DD_MAX_CYCLE_LEN; k++) {
                        cycle_out->thread_ids[len] = path_threads[k];
                        cycle_out->resource_ids[len] = path_res[k];
                        len++;
                    }
                    cycle_out->length = len;
                }
                return true;
            }

            color[cur] = 1; /* Gri */
            int waited_res = dd->threads[cur].waiting_resource;
            if (waited_res < 0 || waited_res >= dd->resource_count) {
                break;
            }

            int next_thread = dd->resources[waited_res].owner_thread;
            if (next_thread < 0 || next_thread >= n || !dd->threads[next_thread].active) {
                break;
            }

            path_threads[depth] = cur;
            path_res[depth] = waited_res;
            depth++;
            cur = next_thread;
        }

        for (int k = 0; k < depth; k++) {
            color[path_threads[k]] = 2; /* Siyah */
        }
        if (cur >= 0 && cur < n && color[cur] == 1) {
            color[cur] = 2;
        }
    }

    return false;
}

/* Tespit sonuçlarını kullanıcıya açık ve okunaklı biçimde raporlar. */
static void log_report_details(const DeadlockReport *rep,
                               FILE *report_file,
                               bool use_color,
                               char thread_names[DD_MAX_THREADS][MAX_THREAD_NAME],
                               char res_names[DD_MAX_RESOURCES][MAX_BUFFER_NAME],
                               int res_owners[DD_MAX_RESOURCES],
                               int thread_waits[DD_MAX_THREADS],
                               int t_count,
                               int r_count) {
    /* 1) Döngüsel bekleme (Deadlock) bildirimi */
    if (rep->deadlock_detected && rep->cycle.length > 0) {
        log_event("IZLEYICI", "KILITLENME",
                  "DONGUSEL BEKLEME (CIRCULAR WAIT) TESPIT EDILDI! Cevrim uzunlugu: %d is parcacigi",
                  rep->cycle.length);

        char block[2048];
        int pos = 0;
        pos += snprintf(block + pos, sizeof(block) - (size_t)pos,
                        "\n!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!\n"
                        "!!!           KRITIK UYARI: KILITLENME (DEADLOCK)              !!!\n"
                        "!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!\n"
                        "  Tespit Turu   : Dongusel Bekleme (Circular Wait)\n"
                        "  Bekleme Grafigi (WFG) Cevrimi:\n    ");

        for (int i = 0; i < rep->cycle.length && pos < (int)sizeof(block) - 128; i++) {
            int tid = rep->cycle.thread_ids[i];
            int rid = rep->cycle.resource_ids[i];
            pos += snprintf(block + pos, sizeof(block) - (size_t)pos,
                            "[%s] --(bekliyor: Tampon %s)--> ",
                            thread_names[tid], res_names[rid]);
        }
        pos += snprintf(block + pos, sizeof(block) - (size_t)pos,
                        "[%s]\n\n  Kaynak Tahsis Grafigi (RAG) Anlik Durumu:\n",
                        thread_names[rep->cycle.thread_ids[0]]);

        for (int r = 0; r < r_count && pos < (int)sizeof(block) - 128; r++) {
            if (res_owners[r] >= 0) {
                pos += snprintf(block + pos, sizeof(block) - (size_t)pos,
                                "    Tahsis (R -> T) : Tampon %-8s ==> %s\n",
                                res_names[r], thread_names[res_owners[r]]);
            }
        }
        for (int t = 0; t < t_count && pos < (int)sizeof(block) - 128; t++) {
            if (thread_waits[t] >= 0) {
                pos += snprintf(block + pos, sizeof(block) - (size_t)pos,
                                "    Istek  (T -> R) : %-15s --> Tampon %s\n",
                                thread_names[t], res_names[thread_waits[t]]);
            }
        }
        if (pos > 0 && pos < (int)sizeof(block) - 1) {
            int w = snprintf(block + pos, sizeof(block) - (size_t)pos,
                             "!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!\n\n");
            if (w > 0) {
                pos += w;
            }
        }

        report_write(report_file, ANSI_BOLDRED, use_color, "%s", block);
    }

    /* 2) Bloke olmuş iş parçacıkları bildirimi */
    for (int i = 0; i < rep->blocked_count; i++) {
        const DDBlockedEntry *b = &rep->blocked[i];
        const char *res_str = (b->resource_id >= 0 && b->resource_id < r_count)
                                  ? res_names[b->resource_id]
                                  : "Bilinmiyor";
        const char *owner_str = (b->owner_thread_id >= 0 && b->owner_thread_id < t_count)
                                    ? thread_names[b->owner_thread_id]
                                    : "Yok";

        log_event("IZLEYICI", "BLOKE",
                  "Is parcacigi '%s' %llu ms suredir bloke! Beklenen: Tampon %s | Tutan: %s | Neden: %s",
                  thread_names[b->thread_id],
                  (unsigned long long)b->elapsed_ms,
                  res_str,
                  owner_str,
                  b->reason);

        if (report_file != NULL) {
            fprintf(report_file,
                    "[BLOKE   ] Is parcacigi '%s' %llu ms suredir bloke! Beklenen: Tampon %s | Tutan: %s\n",
                    thread_names[b->thread_id],
                    (unsigned long long)b->elapsed_ms,
                    res_str,
                    owner_str);
            fflush(report_file);
        }
    }

    /* 3) Yüksek kaynak çekişmesi bildirimi */
    for (int i = 0; i < rep->contention_count; i++) {
        const DDContentionEntry *c = &rep->contentions[i];
        uint64_t total_attempts = c->lock_count + (uint64_t)c->current_waiters;

        log_event("IZLEYICI", "CEKISME",
                  "Tampon '%s' uzerinde yuksek kaynak cekismesi! Anlik bekleyen: %d | Cekisme: %llu/%llu (%%%.1f)",
                  res_names[c->resource_id],
                  c->current_waiters,
                  (unsigned long long)c->contention_count,
                  (unsigned long long)total_attempts,
                  c->contention_ratio * 100.0);

        if (report_file != NULL) {
            fprintf(report_file,
                    "[CEKISME ] Tampon '%s' yuksek cekisme! Anlik bekleyen: %d | Cekisme: %llu/%llu (%%%.1f)\n",
                    res_names[c->resource_id],
                    c->current_waiters,
                    (unsigned long long)c->contention_count,
                    (unsigned long long)total_attempts,
                    c->contention_ratio * 100.0);
            fflush(report_file);
        }
    }
}

bool dd_check_now(DeadlockDetector *dd, DeadlockReport *report_out, bool log_output) {
    if (!dd) {
        return false;
    }

    DeadlockReport rep;
    memset(&rep, 0, sizeof(rep));

    char thread_names[DD_MAX_THREADS][MAX_THREAD_NAME];
    char res_names[DD_MAX_RESOURCES][MAX_BUFFER_NAME];
    int res_owners[DD_MAX_RESOURCES];
    int thread_waits[DD_MAX_THREADS];
    int t_count = 0;
    int r_count = 0;
    FILE *report_fp = NULL;
    bool use_color = true;

    pthread_mutex_lock(&dd->lock);

    dd->total_checks++;
    uint64_t cur = now_ms();
    t_count = dd->thread_count;
    r_count = dd->resource_count;
    report_fp = dd->report_file;
    use_color = dd->use_ansi_color;

    /* 1) Döngüsel bekleme (Circular Wait) kontrolü */
    if (detect_circular_wait_locked(dd, &rep.cycle)) {
        rep.deadlock_detected = true;
        dd->deadlocks_detected++;
        dd->deadlock_ever_detected = true;
    }

    /* 2) Bloke olmuş iş parçacıkları kontrolü */
    for (int i = 0; i < t_count; i++) {
        DDThreadNode *t = &dd->threads[i];
        snprintf(thread_names[i], MAX_THREAD_NAME, "%.*s", MAX_THREAD_NAME - 1, t->name);
        thread_waits[i] = t->active ? t->waiting_resource : -1;

        if (!t->active || t->waiting_resource < 0 || t->wait_start_ms == 0) {
            continue;
        }
        uint64_t elapsed = (cur >= t->wait_start_ms) ? (cur - t->wait_start_ms) : 0;
        if (elapsed >= (uint64_t)dd->blocked_threshold_ms) {
            if (!t->flagged_blocked) {
                t->flagged_blocked = true;
                t->blocked_events++;
            }
            DDBlockedEntry *b = &rep.blocked[rep.blocked_count++];
            b->thread_id = t->id;
            b->resource_id = t->waiting_resource;
            b->owner_thread_id = (t->waiting_resource >= 0 && t->waiting_resource < r_count)
                                     ? dd->resources[t->waiting_resource].owner_thread
                                     : -1;
            b->elapsed_ms = elapsed;
            snprintf(b->reason, sizeof(b->reason), "%.*s",
                     (int)(sizeof(b->reason) - 1), t->wait_reason);
        }
    }

    /* 3) Kaynak çekişmesi (Resource Contention) kontrolü */
    for (int r = 0; r < r_count; r++) {
        const DDResourceNode *res = &dd->resources[r];
        snprintf(res_names[r], MAX_BUFFER_NAME, "%.*s", MAX_BUFFER_NAME - 1, res->name);
        res_owners[r] = res->owner_thread;

        if (!res->active) {
            continue;
        }
        uint64_t total_attempts = res->lock_count + (uint64_t)res->current_waiters;
        double ratio = (total_attempts > 0)
                           ? ((double)res->contention_count / (double)total_attempts)
                           : 0.0;
        double avg_wait = (res->wait_samples > 0)
                              ? ((double)res->total_wait_ms / (double)res->wait_samples)
                              : 0.0;

        bool high_contention =
            (res->current_waiters >= 2) ||
            (res->contention_count >= 2 && ratio >= dd->contention_ratio_threshold) ||
            (res->max_wait_ms >= (uint64_t)(dd->blocked_threshold_ms / 2));

        if (high_contention) {
            DDContentionEntry *ce = &rep.contentions[rep.contention_count++];
            ce->resource_id = r;
            ce->lock_count = res->lock_count;
            ce->contention_count = res->contention_count;
            ce->current_waiters = res->current_waiters;
            ce->contention_ratio = ratio;
            ce->avg_wait_ms = avg_wait;
            ce->max_wait_ms = res->max_wait_ms;
        }
    }

    pthread_mutex_unlock(&dd->lock);

    if (log_output && (rep.deadlock_detected || rep.blocked_count > 0 || rep.contention_count > 0)) {
        log_report_details(&rep, report_fp, use_color,
                           thread_names, res_names, res_owners, thread_waits,
                           t_count, r_count);
    }

    if (report_out != NULL) {
        *report_out = rep;
    }

    return rep.deadlock_detected;
}

/* Arka plan izleyici (monitor) iş parçacığı gövdesi */
static void *monitor_thread_main(void *arg) {
    DeadlockDetector *dd = (DeadlockDetector *)arg;

    log_event("IZLEYICI", "BASLADI",
              "Kilitlenme izleyici aktif (periyot: %d ms, bloke esigi: %d ms)",
              dd->monitor_interval_ms, dd->blocked_threshold_ms);

    while (true) {
        pthread_mutex_lock(&dd->lock);
        if (!dd->monitor_running) {
            pthread_mutex_unlock(&dd->lock);
            break;
        }

        struct timeval tv;
        gettimeofday(&tv, NULL);
        struct timespec ts;
        uint64_t target_us = (uint64_t)tv.tv_sec * 1000000ULL +
                             (uint64_t)tv.tv_usec +
                             (uint64_t)dd->monitor_interval_ms * 1000ULL;
        ts.tv_sec = (time_t)(target_us / 1000000ULL);
        ts.tv_nsec = (long)((target_us % 1000000ULL) * 1000ULL);

        pthread_cond_timedwait(&dd->monitor_cond, &dd->lock, &ts);
        bool keep_running = dd->monitor_running;
        DeadlockCallback cb = dd->on_deadlock;
        void *cb_ctx = dd->callback_ctx;
        pthread_mutex_unlock(&dd->lock);

        if (!keep_running) {
            break;
        }

        DeadlockReport rep;
        bool found = dd_check_now(dd, &rep, true);
        if (found && cb != NULL) {
            cb(&rep, cb_ctx);
        }
    }

    log_event("IZLEYICI", "BITTI", "Kilitlenme izleyici durduruldu");
    return NULL;
}

int dd_start_monitor(DeadlockDetector *dd, int interval_ms,
                     DeadlockCallback on_deadlock, void *user_ctx) {
    if (!dd) {
        return -1;
    }
    pthread_mutex_lock(&dd->lock);
    if (dd->monitor_running) {
        pthread_mutex_unlock(&dd->lock);
        return 0;
    }
    dd->monitor_interval_ms = (interval_ms > 0) ? interval_ms : 250;
    dd->on_deadlock = on_deadlock;
    dd->callback_ctx = user_ctx;
    dd->monitor_running = true;

    if (pthread_create(&dd->monitor_thread, NULL, monitor_thread_main, dd) != 0) {
        dd->monitor_running = false;
        pthread_mutex_unlock(&dd->lock);
        return -1;
    }
    pthread_mutex_unlock(&dd->lock);
    return 0;
}

void dd_stop_monitor(DeadlockDetector *dd) {
    if (!dd) {
        return;
    }
    pthread_mutex_lock(&dd->lock);
    if (!dd->monitor_running) {
        pthread_mutex_unlock(&dd->lock);
        return;
    }
    dd->monitor_running = false;
    pthread_cond_broadcast(&dd->monitor_cond);
    pthread_mutex_unlock(&dd->lock);

    pthread_join(dd->monitor_thread, NULL);
}

bool dd_was_deadlock_detected(DeadlockDetector *dd) {
    if (!dd) {
        return false;
    }
    pthread_mutex_lock(&dd->lock);
    bool val = dd->deadlock_ever_detected;
    pthread_mutex_unlock(&dd->lock);
    return val;
}

void dd_print_graph(DeadlockDetector *dd) {
    if (!dd) {
        return;
    }
    pthread_mutex_lock(&dd->lock);

    report_write(dd->report_file, ANSI_CYAN, dd->use_ansi_color,
                 "\n--- KAYNAK TAHSIS (RAG) VE BEKLEME GRAFIGI (WFG) ---\n");
    report_write(dd->report_file, NULL, false, "  [Kaynak Sahipligi (R -> T)]\n");

    bool any_owner = false;
    for (int r = 0; r < dd->resource_count; r++) {
        if (dd->resources[r].owner_thread >= 0) {
            int tid = dd->resources[r].owner_thread;
            report_write(dd->report_file, NULL, false,
                         "    Tampon %-10s ==> %s\n",
                         dd->resources[r].name, dd->threads[tid].name);
            any_owner = true;
        }
    }
    if (!any_owner) {
        report_write(dd->report_file, NULL, false, "    (Su an tutulan kaynak yok)\n");
    }

    report_write(dd->report_file, NULL, false, "  [Bekleme Kenarlari (T -> R -> Sahip)]\n");
    bool any_wait = false;
    uint64_t cur = now_ms();
    for (int t = 0; t < dd->thread_count; t++) {
        const DDThreadNode *ti = &dd->threads[t];
        if (ti->active && ti->waiting_resource >= 0) {
            const DDResourceNode *ri = &dd->resources[ti->waiting_resource];
            const char *owner = (ri->owner_thread >= 0) ? dd->threads[ri->owner_thread].name : "YOK";
            uint64_t elapsed = (ti->wait_start_ms > 0 && cur >= ti->wait_start_ms)
                                   ? (cur - ti->wait_start_ms)
                                   : 0;
            report_write(dd->report_file, NULL, false,
                         "    %-14s --(Tampon %s, %llu ms)--> %s\n",
                         ti->name, ri->name, (unsigned long long)elapsed, owner);
            any_wait = true;
        }
    }
    if (!any_wait) {
        report_write(dd->report_file, NULL, false, "    (Su an bekleyen is parcacigi yok)\n");
    }
    report_write(dd->report_file, ANSI_CYAN, dd->use_ansi_color,
                 "----------------------------------------------------\n\n");

    pthread_mutex_unlock(&dd->lock);
}

void dd_get_metrics(DeadlockDetector *dd, DeadlockMetrics *out) {
    if (!dd || !out) {
        return;
    }
    memset(out, 0, sizeof(*out));

    pthread_mutex_lock(&dd->lock);

    out->total_checks = dd->total_checks;
    out->deadlocks_detected = dd->deadlocks_detected;

    uint64_t cur = now_ms();
    uint64_t sum_wait_ms = 0;
    uint64_t sum_samples = 0;

    for (int r = 0; r < dd->resource_count; r++) {
        const DDResourceNode *res = &dd->resources[r];
        out->total_lock_acquisitions += res->lock_count;
        out->total_contentions += res->contention_count;
        sum_wait_ms += res->total_wait_ms;
        sum_samples += res->wait_samples;
        if (res->max_wait_ms > out->max_wait_ms) {
            out->max_wait_ms = res->max_wait_ms;
        }
    }

    /* Hâlâ bloke/beklemede olan iş parçacıklarının anlık bekleme süresini de dahil et */
    for (int t = 0; t < dd->thread_count; t++) {
        const DDThreadNode *ti = &dd->threads[t];
        out->total_blocked_events += ti->blocked_events;
        out->total_blocked_ms += ti->total_blocked_ms;
        if (ti->active && ti->waiting_resource >= 0 && ti->wait_start_ms > 0 && cur >= ti->wait_start_ms) {
            uint64_t active_wait = cur - ti->wait_start_ms;
            sum_wait_ms += active_wait;
            sum_samples++;
            if (active_wait > out->max_wait_ms) {
                out->max_wait_ms = active_wait;
            }
            if (ti->flagged_blocked) {
                out->total_blocked_ms += active_wait;
            }
        }
    }

    if (sum_samples > 0) {
        out->avg_wait_ms = (double)sum_wait_ms / (double)sum_samples;
    }

    pthread_mutex_unlock(&dd->lock);
}

void dd_print_summary(DeadlockDetector *dd) {
    if (!dd) {
        return;
    }

    DeadlockMetrics m;
    dd_get_metrics(dd, &m);

    pthread_mutex_lock(&dd->lock);

    report_write(dd->report_file, ANSI_YELLOW, dd->use_ansi_color,
                 "\n================ KILITLENME VE CEKISME OZETI ================\n");
    report_write(dd->report_file, NULL, false,
                 "  Toplam Grafik Kontrolu     : %llu\n"
                 "  Tespit Edilen Kilitlenme   : %llu\n"
                 "  Bloke Olma Olay Sayisi     : %llu (Toplam bloke: %llu ms)\n"
                 "  Toplam Kilit Alma          : %llu\n"
                 "  Toplam Kaynak Cekismesi    : %llu\n"
                 "  Ortalama Bekleme Suresi    : %.2f ms\n"
                 "  Maksimum Bekleme Suresi    : %llu ms\n\n"
                 "  [Tampon Bazli Cekisme Tablosu]\n"
                 "  %-12s | %-8s | %-8s | %-10s | %-10s\n"
                 "  -------------+----------+----------+------------+-----------\n",
                 (unsigned long long)m.total_checks,
                 (unsigned long long)m.deadlocks_detected,
                 (unsigned long long)m.total_blocked_events,
                 (unsigned long long)m.total_blocked_ms,
                 (unsigned long long)m.total_lock_acquisitions,
                 (unsigned long long)m.total_contentions,
                 m.avg_wait_ms,
                 (unsigned long long)m.max_wait_ms,
                 "Tampon", "Kilit", "Cekisme", "MaxBekle", "MaxKuyruk");

    uint64_t cur = now_ms();
    for (int r = 0; r < dd->resource_count; r++) {
        const DDResourceNode *res = &dd->resources[r];
        uint64_t effective_max_wait = res->max_wait_ms;
        for (int t = 0; t < dd->thread_count; t++) {
            const DDThreadNode *ti = &dd->threads[t];
            if (ti->active && ti->waiting_resource == r &&
                ti->wait_start_ms > 0 && cur >= ti->wait_start_ms) {
                uint64_t active_wait = cur - ti->wait_start_ms;
                if (active_wait > effective_max_wait) {
                    effective_max_wait = active_wait;
                }
            }
        }
        report_write(dd->report_file, NULL, false,
                     "  %-12s | %-8llu | %-8llu | %7llu ms | %-10d\n",
                     res->name,
                     (unsigned long long)res->lock_count,
                     (unsigned long long)res->contention_count,
                     (unsigned long long)effective_max_wait,
                     res->max_concurrent_waiters);
    }

    report_write(dd->report_file, ANSI_YELLOW, dd->use_ansi_color,
                 "=============================================================\n\n");

    pthread_mutex_unlock(&dd->lock);
}
