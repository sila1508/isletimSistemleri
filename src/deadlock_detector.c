#define _POSIX_C_SOURCE 200809L

#include "common/deadlock_detector.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

/*
 * Sakarya Universitesi - Isletim Sistemleri Projesi
 * Kisi 2 (Hafsa) - Kilitlenme (Deadlock) Tespit Modulu
 *
 * WFG (Bekleme Grafigi) uzerinde dongusel bekleme arama ve
 * Lab11 (alloc / request / avail / work / visited) tabanli
 * guvensiz durum kontrolu ile kilitlenme tespiti yapar.
 */

static uint64_t get_time_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000ULL);
}

static void write_both(FILE *fp, const char *fmt, ...) {
    char buf[2048];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    fputs(buf, stdout);
    fflush(stdout);
    if (fp) {
        fputs(buf, fp);
        fflush(fp);
    }
}

static int find_or_add_thread(DeadlockDetector *dd, const char *name) {
    if (!name || name[0] == '\0') return -1;
    for (int i = 0; i < dd->thread_count; i++) {
        if (strcmp(dd->threads[i].name, name) == 0) {
            dd->threads[i].active = true;
            return i;
        }
    }
    if (dd->thread_count >= DD_MAX_THREADS) return -1;

    int id = dd->thread_count++;
    DDThreadNode *t = &dd->threads[id];
    memset(t, 0, sizeof(*t));
    t->id = id;
    snprintf(t->name, sizeof(t->name), "%.*s", (int)(sizeof(t->name) - 1), name);
    t->active = true;
    t->waiting_resource = -1;
    return id;
}

static int find_or_add_resource(DeadlockDetector *dd, const char *name) {
    if (!name || name[0] == '\0') return -1;
    for (int i = 0; i < dd->resource_count; i++) {
        if (strcmp(dd->resources[i].name, name) == 0) {
            dd->resources[i].active = true;
            return i;
        }
    }
    if (dd->resource_count >= DD_MAX_RESOURCES) return -1;

    int id = dd->resource_count++;
    DDResourceNode *r = &dd->resources[id];
    memset(r, 0, sizeof(*r));
    r->id = id;
    snprintf(r->name, sizeof(r->name), "%.*s", (int)(sizeof(r->name) - 1), name);
    r->active = true;
    r->owner_thread = -1;
    dd->avail[id] = 1; /* Tek ornekli mutex baslangicta musait (1) */
    return id;
}

int dd_init(DeadlockDetector *dd, int blocked_threshold_ms) {
    if (!dd) return -1;
    memset(dd, 0, sizeof(*dd));

    if (pthread_mutex_init(&dd->lock, NULL) != 0) return -1;
    if (pthread_cond_init(&dd->monitor_cond, NULL) != 0) {
        pthread_mutex_destroy(&dd->lock);
        return -1;
    }

    dd->blocked_threshold_ms = (blocked_threshold_ms > 0) ? blocked_threshold_ms : 800;
    dd->contention_ratio_threshold = 0.30;
    dd->monitor_interval_ms = 250;
    return 0;
}

void dd_destroy(DeadlockDetector *dd) {
    if (!dd) return;
    dd_stop_monitor(dd);

    pthread_mutex_lock(&dd->lock);
    if (dd->report_file) {
        fclose(dd->report_file);
        dd->report_file = NULL;
    }
    pthread_mutex_unlock(&dd->lock);

    pthread_cond_destroy(&dd->monitor_cond);
    pthread_mutex_destroy(&dd->lock);
}

int dd_set_report_file(DeadlockDetector *dd, const char *filepath, bool unused_color) {
    (void)unused_color;
    if (!dd) return -1;

    pthread_mutex_lock(&dd->lock);
    if (dd->report_file) {
        fclose(dd->report_file);
        dd->report_file = NULL;
    }
    int rc = 0;
    if (filepath && filepath[0] != '\0') {
        dd->report_file = fopen(filepath, "w");
        if (!dd->report_file) rc = -1;
    }
    pthread_mutex_unlock(&dd->lock);
    return rc;
}

int dd_register_thread(DeadlockDetector *dd, const char *name) {
    if (!dd || !name) return -1;
    pthread_mutex_lock(&dd->lock);
    int id = find_or_add_thread(dd, name);
    pthread_mutex_unlock(&dd->lock);
    return id;
}

int dd_register_resource(DeadlockDetector *dd, const char *name) {
    if (!dd || !name) return -1;
    pthread_mutex_lock(&dd->lock);
    int id = find_or_add_resource(dd, name);
    pthread_mutex_unlock(&dd->lock);
    return id;
}

void dd_record_wait_start(DeadlockDetector *dd, const char *thread_name,
                          const char *resource_name, const char *reason) {
    if (!dd || !thread_name || !resource_name) return;

    pthread_mutex_lock(&dd->lock);
    /* ******** Kritik Bolge Baslangici (Lab08) ****************** */
    int tid = find_or_add_thread(dd, thread_name);
    int rid = find_or_add_resource(dd, resource_name);
    if (tid >= 0 && rid >= 0) {
        DDThreadNode *t = &dd->threads[tid];
        DDResourceNode *r = &dd->resources[rid];

        if (t->waiting_resource >= 0 && t->waiting_resource != rid) {
            int old = t->waiting_resource;
            dd->request[tid][old] = 0;
            if (dd->resources[old].current_waiters > 0) {
                dd->resources[old].current_waiters--;
            }
        }
        if (t->waiting_resource != rid) {
            r->current_waiters++;
            if (r->current_waiters > r->max_concurrent_waiters) {
                r->max_concurrent_waiters = r->current_waiters;
            }
        }

        t->waiting_resource = rid;
        t->wait_start_ms = get_time_ms();
        t->flagged_blocked = false;
        snprintf(t->wait_reason, sizeof(t->wait_reason), "%.*s",
                 (int)(sizeof(t->wait_reason) - 1),
                 (reason && reason[0] != '\0') ? reason : "Tampon Kilidi");
        dd->request[tid][rid] = 1;

        if (r->owner_thread >= 0 && r->owner_thread != tid) {
            r->contention_count++;
        }
    }
    /* ******** Kritik Bolge Bitisi ****************************** */
    pthread_mutex_unlock(&dd->lock);
}

void dd_record_acquired(DeadlockDetector *dd, const char *thread_name,
                        const char *resource_name) {
    if (!dd || !thread_name || !resource_name) return;

    pthread_mutex_lock(&dd->lock);
    /* ******** Kritik Bolge Baslangici (Lab08) ****************** */
    int tid = find_or_add_thread(dd, thread_name);
    int rid = find_or_add_resource(dd, resource_name);
    if (tid >= 0 && rid >= 0) {
        DDThreadNode *t = &dd->threads[tid];
        DDResourceNode *r = &dd->resources[rid];

        uint64_t elapsed = 0;
        if (t->waiting_resource == rid && t->wait_start_ms > 0) {
            uint64_t cur = get_time_ms();
            elapsed = (cur >= t->wait_start_ms) ? (cur - t->wait_start_ms) : 0;
            if (r->current_waiters > 0) r->current_waiters--;
            if (t->flagged_blocked) t->total_blocked_ms += elapsed;
        }

        /* Onceki sahip varsa matris kaydini temizle */
        if (r->owner_thread >= 0 && r->owner_thread != tid) {
            dd->alloc[r->owner_thread][rid] = 0;
        }

        t->waiting_resource = -1;
        t->wait_start_ms = 0;
        t->flagged_blocked = false;
        t->wait_reason[0] = '\0';

        dd->request[tid][rid] = 0;
        dd->alloc[tid][rid] = 1;
        dd->avail[rid] = 0;

        r->owner_thread = tid;
        r->lock_count++;
        r->wait_samples++;
        r->total_wait_ms += elapsed;
        if (elapsed > r->max_wait_ms) r->max_wait_ms = elapsed;
    }
    /* ******** Kritik Bolge Bitisi ****************************** */
    pthread_mutex_unlock(&dd->lock);
}

void dd_record_released(DeadlockDetector *dd, const char *thread_name,
                        const char *resource_name) {
    if (!dd || !thread_name || !resource_name) return;

    pthread_mutex_lock(&dd->lock);
    int tid = find_or_add_thread(dd, thread_name);
    int rid = find_or_add_resource(dd, resource_name);
    if (tid >= 0 && rid >= 0) {
        DDResourceNode *r = &dd->resources[rid];
        /* Kilit baska bir is parcacigina gecmediyse bosa cikar */
        if (r->owner_thread == tid) {
            r->owner_thread = -1;
            dd->alloc[tid][rid] = 0;
            dd->avail[rid] = 1;
        }
    }
    pthread_mutex_unlock(&dd->lock);
}

void dd_record_wait_cancel(DeadlockDetector *dd, const char *thread_name,
                           const char *resource_name) {
    if (!dd || !thread_name || !resource_name) return;

    pthread_mutex_lock(&dd->lock);
    int tid = find_or_add_thread(dd, thread_name);
    int rid = find_or_add_resource(dd, resource_name);
    if (tid >= 0 && rid >= 0) {
        DDThreadNode *t = &dd->threads[tid];
        DDResourceNode *r = &dd->resources[rid];
        if (t->waiting_resource == rid) {
            uint64_t cur = get_time_ms();
            uint64_t elapsed = (t->wait_start_ms > 0 && cur >= t->wait_start_ms)
                                   ? (cur - t->wait_start_ms) : 0;
            if (r->current_waiters > 0) r->current_waiters--;
            r->wait_samples++;
            r->total_wait_ms += elapsed;
            if (elapsed > r->max_wait_ms) r->max_wait_ms = elapsed;
            if (t->flagged_blocked) t->total_blocked_ms += elapsed;

            dd->request[tid][rid] = 0;
            t->waiting_resource = -1;
            t->wait_start_ms = 0;
            t->flagged_blocked = false;
            t->wait_reason[0] = '\0';
        }
    }
    pthread_mutex_unlock(&dd->lock);
}

void deadlock_detector_hook(const char *thread_name, const char *resource_name,
                            LockEventType event_type, void *user_data) {
    DeadlockDetector *dd = (DeadlockDetector *)user_data;
    if (!dd || !thread_name || !resource_name) return;

    if (event_type == LOCK_EVENT_WAIT_START) {
        dd_record_wait_start(dd, thread_name, resource_name, "Tampon Kilidi");
    } else if (event_type == LOCK_EVENT_ACQUIRED) {
        dd_record_acquired(dd, thread_name, resource_name);
    } else if (event_type == LOCK_EVENT_RELEASED) {
        dd_record_released(dd, thread_name, resource_name);
    }
}

void dd_attach_to_utils(DeadlockDetector *dd) {
    register_deadlock_hook(deadlock_detector_hook, dd);
}

void dd_detach_from_utils(void) {
    register_deadlock_hook(NULL, NULL);
}

/*
 * Lab11 (GfGBankers isSafe mantigi):
 * avail[], alloc[][] ve request[][] matrisleriyle tum is parcaciklarinin
 * tamamlanip tamamlanamayacagini kontrol eder. Tamamlanamayan varsa true (guvensiz) doner.
 */
static bool check_unsafe_matrix(const DeadlockDetector *dd) {
    int n = dd->thread_count;
    int m = dd->resource_count;
    if (n <= 0 || m <= 0) return false;

    bool visited[DD_MAX_THREADS];
    int work[DD_MAX_RESOURCES];

    for (int i = 0; i < n; i++) visited[i] = !dd->threads[i].active;
    for (int j = 0; j < m; j++) work[j] = dd->avail[j];

    int done = 0;
    for (int i = 0; i < n; i++) {
        if (visited[i]) done++;
    }

    while (done < n) {
        bool progress = false;
        for (int i = 0; i < n; i++) {
            if (visited[i]) continue;

            int j;
            for (j = 0; j < m; j++) {
                if (dd->request[i][j] > work[j]) break;
            }
            if (j == m) {
                visited[i] = true;
                done++;
                progress = true;
                for (j = 0; j < m; j++) {
                    work[j] += dd->alloc[i][j];
                }
            }
        }
        if (!progress) break;
    }

    return (done < n);
}

/* Bekleme Grafigi (WFG) uzerinde 3 renkli DFS ile dongusel bekleme arar. */
static bool find_circular_wait(const DeadlockDetector *dd, DDCycle *cycle) {
    int n = dd->thread_count;
    int state[DD_MAX_THREADS]; /* 0: ziyaret edilmedi, 1: yiginda, 2: tamamlandi */
    int path_t[DD_MAX_THREADS];
    int path_r[DD_MAX_THREADS];

    memset(state, 0, sizeof(state));

    for (int start = 0; start < n; start++) {
        if (!dd->threads[start].active || state[start] != 0) continue;

        int cur = start;
        int depth = 0;

        while (cur >= 0 && cur < n && dd->threads[cur].active) {
            if (state[cur] == 2) break;
            if (state[cur] == 1) {
                int idx = -1;
                for (int k = 0; k < depth; k++) {
                    if (path_t[k] == cur) {
                        idx = k;
                        break;
                    }
                }
                if (idx >= 0 && cycle) {
                    int len = 0;
                    for (int k = idx; k < depth && len < DD_MAX_CYCLE_LEN; k++) {
                        cycle->thread_ids[len] = path_t[k];
                        cycle->resource_ids[len] = path_r[k];
                        len++;
                    }
                    cycle->length = len;
                }
                return true;
            }

            state[cur] = 1;
            int rid = dd->threads[cur].waiting_resource;
            if (rid < 0 || rid >= dd->resource_count) break;

            int owner = dd->resources[rid].owner_thread;
            if (owner < 0 || owner >= n || !dd->threads[owner].active) break;

            path_t[depth] = cur;
            path_r[depth] = rid;
            depth++;
            cur = owner;
        }

        for (int k = 0; k < depth; k++) state[path_t[k]] = 2;
        if (cur >= 0 && cur < n && state[cur] == 1) state[cur] = 2;
    }

    return false;
}

static void log_findings(const DeadlockReport *rep, FILE *fp,
                         char tnames[DD_MAX_THREADS][MAX_THREAD_NAME],
                         char rnames[DD_MAX_RESOURCES][MAX_BUFFER_NAME],
                         int owners[DD_MAX_RESOURCES], int waits[DD_MAX_THREADS],
                         int t_count, int r_count) {
    if (rep->deadlock_detected && rep->cycle.length > 0) {
        log_event("IZLEYICI", "KILITLENME",
                  "Dongusel bekleme tespit edildi (cevrim=%d, sistem=%s)",
                  rep->cycle.length, rep->system_unsafe ? "Guvensiz" : "Guvenli");

        write_both(fp, "\n[KILITLENME TESPITI] Dongusel bekleme zinciri (WFG):\n  ");
        for (int i = 0; i < rep->cycle.length; i++) {
            write_both(fp, "%s --(Tampon %s)--> ",
                       tnames[rep->cycle.thread_ids[i]],
                       rnames[rep->cycle.resource_ids[i]]);
        }
        write_both(fp, "%s\n", tnames[rep->cycle.thread_ids[0]]);

        write_both(fp, "  Kaynak Tahsis Grafigi (RAG):\n");
        for (int r = 0; r < r_count; r++) {
            if (owners[r] >= 0) {
                write_both(fp, "    Tahsis: Tampon %s -> %s\n", rnames[r], tnames[owners[r]]);
            }
        }
        for (int t = 0; t < t_count; t++) {
            if (waits[t] >= 0) {
                write_both(fp, "    Istek : %s -> Tampon %s\n", tnames[t], rnames[waits[t]]);
            }
        }
        write_both(fp, "\n");
    }

    for (int i = 0; i < rep->blocked_count; i++) {
        const DDBlockedEntry *b = &rep->blocked[i];
        const char *rname = (b->resource_id >= 0) ? rnames[b->resource_id] : "?";
        const char *oname = (b->owner_thread_id >= 0) ? tnames[b->owner_thread_id] : "Yok";

        log_event("IZLEYICI", "BLOKE",
                  "%s %llu ms bloke (beklenen: Tampon %s, tutan: %s)",
                  tnames[b->thread_id], (unsigned long long)b->elapsed_ms, rname, oname);
        if (fp) {
            fprintf(fp, "[BLOKE] %s %llu ms bloke (Tampon %s, tutan: %s)\n",
                    tnames[b->thread_id], (unsigned long long)b->elapsed_ms, rname, oname);
            fflush(fp);
        }
    }

    for (int i = 0; i < rep->contention_count; i++) {
        const DDContentionEntry *c = &rep->contentions[i];
        uint64_t attempts = c->lock_count + (uint64_t)c->current_waiters;

        log_event("IZLEYICI", "CEKISME",
                  "Tampon %s yuksek cekisme: bekleyen=%d, oran=%llu/%llu (%%%.1f)",
                  rnames[c->resource_id], c->current_waiters,
                  (unsigned long long)c->contention_count,
                  (unsigned long long)attempts,
                  c->contention_ratio * 100.0);
        if (fp) {
            fprintf(fp, "[CEKISME] Tampon %s: bekleyen=%d, oran=%llu/%llu (%%%.1f)\n",
                    rnames[c->resource_id], c->current_waiters,
                    (unsigned long long)c->contention_count,
                    (unsigned long long)attempts,
                    c->contention_ratio * 100.0);
            fflush(fp);
        }
    }
}

bool dd_check_now(DeadlockDetector *dd, DeadlockReport *report_out, bool log_output) {
    if (!dd) return false;

    DeadlockReport rep;
    memset(&rep, 0, sizeof(rep));

    char tnames[DD_MAX_THREADS][MAX_THREAD_NAME];
    char rnames[DD_MAX_RESOURCES][MAX_BUFFER_NAME];
    int owners[DD_MAX_RESOURCES];
    int waits[DD_MAX_THREADS];
    int t_count = 0, r_count = 0;
    FILE *fp = NULL;

    pthread_mutex_lock(&dd->lock);
    dd->total_checks++;
    uint64_t cur = get_time_ms();
    t_count = dd->thread_count;
    r_count = dd->resource_count;
    fp = dd->report_file;

    /* 1) WFG dongusel bekleme + Lab11 guvensiz durum kontrolu */
    rep.system_unsafe = check_unsafe_matrix(dd);
    if (find_circular_wait(dd, &rep.cycle)) {
        rep.deadlock_detected = true;
        dd->deadlocks_detected++;
        dd->deadlock_ever_detected = true;
    }

    /* 2) Bloke olmus is parcaciklari */
    for (int i = 0; i < t_count; i++) {
        DDThreadNode *t = &dd->threads[i];
        snprintf(tnames[i], MAX_THREAD_NAME, "%.*s", MAX_THREAD_NAME - 1, t->name);
        waits[i] = t->active ? t->waiting_resource : -1;

        if (!t->active || t->waiting_resource < 0 || t->wait_start_ms == 0) continue;

        uint64_t elapsed = (cur >= t->wait_start_ms) ? (cur - t->wait_start_ms) : 0;
        if (elapsed >= (uint64_t)dd->blocked_threshold_ms) {
            if (!t->flagged_blocked) {
                t->flagged_blocked = true;
                t->blocked_events++;
            }
            DDBlockedEntry *b = &rep.blocked[rep.blocked_count++];
            b->thread_id = t->id;
            b->resource_id = t->waiting_resource;
            b->owner_thread_id = dd->resources[t->waiting_resource].owner_thread;
            b->elapsed_ms = elapsed;
            snprintf(b->reason, sizeof(b->reason), "%.*s",
                     (int)(sizeof(b->reason) - 1), t->wait_reason);
        }
    }

    /* 3) Kaynak cekismesi (Resource Contention) */
    for (int r = 0; r < r_count; r++) {
        const DDResourceNode *res = &dd->resources[r];
        snprintf(rnames[r], MAX_BUFFER_NAME, "%.*s", MAX_BUFFER_NAME - 1, res->name);
        owners[r] = res->owner_thread;
        if (!res->active) continue;

        uint64_t attempts = res->lock_count + (uint64_t)res->current_waiters;
        double ratio = attempts ? ((double)res->contention_count / (double)attempts) : 0.0;
        double avg_w = res->wait_samples ? ((double)res->total_wait_ms / (double)res->wait_samples) : 0.0;

        if (res->current_waiters >= 2 ||
            (res->contention_count >= 2 && ratio >= dd->contention_ratio_threshold) ||
            res->max_wait_ms >= (uint64_t)(dd->blocked_threshold_ms / 2)) {
            DDContentionEntry *ce = &rep.contentions[rep.contention_count++];
            ce->resource_id = r;
            ce->lock_count = res->lock_count;
            ce->contention_count = res->contention_count;
            ce->current_waiters = res->current_waiters;
            ce->contention_ratio = ratio;
            ce->avg_wait_ms = avg_w;
            ce->max_wait_ms = res->max_wait_ms;
        }
    }
    pthread_mutex_unlock(&dd->lock);

    if (log_output && (rep.deadlock_detected || rep.blocked_count > 0 || rep.contention_count > 0)) {
        log_findings(&rep, fp, tnames, rnames, owners, waits, t_count, r_count);
    }

    if (report_out) *report_out = rep;
    return rep.deadlock_detected;
}

static void *monitor_loop(void *arg) {
    DeadlockDetector *dd = (DeadlockDetector *)arg;
    log_event("IZLEYICI", "BASLADI", "Kontrol araligi: %d ms, bloke esigi: %d ms",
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
        uint64_t us = (uint64_t)tv.tv_sec * 1000000ULL + (uint64_t)tv.tv_usec +
                      (uint64_t)dd->monitor_interval_ms * 1000ULL;
        ts.tv_sec = (time_t)(us / 1000000ULL);
        ts.tv_nsec = (long)((us % 1000000ULL) * 1000ULL);

        pthread_cond_timedwait(&dd->monitor_cond, &dd->lock, &ts);
        bool active = dd->monitor_running;
        DeadlockCallback cb = dd->on_deadlock;
        void *ctx = dd->callback_ctx;
        pthread_mutex_unlock(&dd->lock);

        if (!active) break;

        DeadlockReport rep;
        if (dd_check_now(dd, &rep, true) && cb) {
            cb(&rep, ctx);
        }
    }

    log_event("IZLEYICI", "BITTI", "Izleyici durduruldu");
    return NULL;
}

int dd_start_monitor(DeadlockDetector *dd, int interval_ms,
                     DeadlockCallback on_deadlock, void *user_ctx) {
    if (!dd) return -1;
    pthread_mutex_lock(&dd->lock);
    if (dd->monitor_running) {
        pthread_mutex_unlock(&dd->lock);
        return 0;
    }
    dd->monitor_interval_ms = (interval_ms > 0) ? interval_ms : 250;
    dd->on_deadlock = on_deadlock;
    dd->callback_ctx = user_ctx;
    dd->monitor_running = true;

    if (pthread_create(&dd->monitor_thread, NULL, monitor_loop, dd) != 0) {
        dd->monitor_running = false;
        pthread_mutex_unlock(&dd->lock);
        return -1;
    }
    pthread_mutex_unlock(&dd->lock);
    return 0;
}

void dd_stop_monitor(DeadlockDetector *dd) {
    if (!dd) return;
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
    if (!dd) return false;
    pthread_mutex_lock(&dd->lock);
    bool val = dd->deadlock_ever_detected;
    pthread_mutex_unlock(&dd->lock);
    return val;
}

void dd_print_graph(DeadlockDetector *dd) {
    if (!dd) return;
    pthread_mutex_lock(&dd->lock);

    write_both(dd->report_file, "\n--- RAG / WFG Anlik Durumu ---\n");
    for (int r = 0; r < dd->resource_count; r++) {
        if (dd->resources[r].owner_thread >= 0) {
            write_both(dd->report_file, "  Tahsis : Tampon %s -> %s\n",
                       dd->resources[r].name,
                       dd->threads[dd->resources[r].owner_thread].name);
        }
    }
    uint64_t cur = get_time_ms();
    for (int t = 0; t < dd->thread_count; t++) {
        const DDThreadNode *ti = &dd->threads[t];
        if (ti->active && ti->waiting_resource >= 0) {
            const DDResourceNode *ri = &dd->resources[ti->waiting_resource];
            const char *owner = (ri->owner_thread >= 0) ? dd->threads[ri->owner_thread].name : "Yok";
            uint64_t ms = (ti->wait_start_ms > 0 && cur >= ti->wait_start_ms)
                              ? (cur - ti->wait_start_ms) : 0;
            write_both(dd->report_file, "  Bekleme: %s --(Tampon %s, %llu ms)--> %s\n",
                       ti->name, ri->name, (unsigned long long)ms, owner);
        }
    }
    write_both(dd->report_file, "------------------------------\n");

    pthread_mutex_unlock(&dd->lock);
}

void dd_get_metrics(DeadlockDetector *dd, DeadlockMetrics *out) {
    if (!dd || !out) return;
    memset(out, 0, sizeof(*out));

    pthread_mutex_lock(&dd->lock);
    out->total_checks = dd->total_checks;
    out->deadlocks_detected = dd->deadlocks_detected;

    uint64_t cur = get_time_ms();
    uint64_t sum_wait = 0, samples = 0;

    for (int r = 0; r < dd->resource_count; r++) {
        const DDResourceNode *res = &dd->resources[r];
        out->total_lock_acquisitions += res->lock_count;
        out->total_contentions += res->contention_count;
        sum_wait += res->total_wait_ms;
        samples += res->wait_samples;
        if (res->max_wait_ms > out->max_wait_ms) out->max_wait_ms = res->max_wait_ms;
    }

    for (int t = 0; t < dd->thread_count; t++) {
        const DDThreadNode *ti = &dd->threads[t];
        out->total_blocked_events += ti->blocked_events;
        out->total_blocked_ms += ti->total_blocked_ms;
        if (ti->active && ti->waiting_resource >= 0 &&
            ti->wait_start_ms > 0 && cur >= ti->wait_start_ms) {
            uint64_t w = cur - ti->wait_start_ms;
            sum_wait += w;
            samples++;
            if (w > out->max_wait_ms) out->max_wait_ms = w;
            if (ti->flagged_blocked) out->total_blocked_ms += w;
        }
    }

    if (samples > 0) out->avg_wait_ms = (double)sum_wait / (double)samples;
    pthread_mutex_unlock(&dd->lock);
}

void dd_print_summary(DeadlockDetector *dd) {
    if (!dd) return;

    DeadlockMetrics m;
    dd_get_metrics(dd, &m);

    pthread_mutex_lock(&dd->lock);
    write_both(dd->report_file,
               "\n--- Kilitlenme ve Cekisme Ozeti ---\n"
               "Kontrol sayisi    : %llu\n"
               "Kilitlenme sayisi : %llu\n"
               "Bloke olayi       : %llu (toplam %llu ms)\n"
               "Kilit alma        : %llu | Cekisme: %llu\n"
               "Ort / Max bekleme : %.2f ms / %llu ms\n"
               "Tampon   Kilit  Cekisme  MaxBekle   MaxKuyruk\n",
               (unsigned long long)m.total_checks,
               (unsigned long long)m.deadlocks_detected,
               (unsigned long long)m.total_blocked_events,
               (unsigned long long)m.total_blocked_ms,
               (unsigned long long)m.total_lock_acquisitions,
               (unsigned long long)m.total_contentions,
               m.avg_wait_ms,
               (unsigned long long)m.max_wait_ms);

    uint64_t cur = get_time_ms();
    for (int r = 0; r < dd->resource_count; r++) {
        const DDResourceNode *res = &dd->resources[r];
        uint64_t max_w = res->max_wait_ms;
        for (int t = 0; t < dd->thread_count; t++) {
            const DDThreadNode *ti = &dd->threads[t];
            if (ti->active && ti->waiting_resource == r &&
                ti->wait_start_ms > 0 && cur >= ti->wait_start_ms) {
                uint64_t w = cur - ti->wait_start_ms;
                if (w > max_w) max_w = w;
            }
        }
        write_both(dd->report_file, "%-8s %-6llu %-8llu %6llu ms  %d\n",
                   res->name,
                   (unsigned long long)res->lock_count,
                   (unsigned long long)res->contention_count,
                   (unsigned long long)max_w,
                   res->max_concurrent_waiters);
    }
    write_both(dd->report_file, "-----------------------------------\n\n");
    pthread_mutex_unlock(&dd->lock);
}
