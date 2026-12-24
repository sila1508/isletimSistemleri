#ifndef CONFIG_PARSER_H
#define CONFIG_PARSER_H

#include "common/utils.h"

#include <stdbool.h>
#include <stddef.h>

/*
 * Sakarya Universitesi - Isletim Sistemleri Projesi
 * Kisi 2 (Hafsa) - Yapilandirma Dosyasi Ayristiricisi
 *
 * Desteklenen formatlar:
 *   A[22], B[12]      -> Tampon adi ve kapasitesi
 *   t:20, t:60        -> Simulasyon suresi (saniye)
 *   P1>A, A>C1        -> Uretici / Tuketici akisi
 *   B>C3>A            -> Zincirleme boru hatti akisi
 *   P1:2, C1:2        -> Islem araligi (ms)
 *   deadlock:1        -> Deney 3 yapay kilitlenme modu
 */

#define CONFIG_MAX_THREADS 64
#define CONFIG_MIN_THREADS 3

typedef enum {
    THREAD_ROLE_UNKNOWN = 0,
    THREAD_ROLE_PRODUCER,
    THREAD_ROLE_CONSUMER,
    THREAD_ROLE_CHAINED
} ThreadRole;

typedef struct {
    char name[MAX_BUFFER_NAME];
    int capacity;
} BufferConfig;

typedef struct {
    char name[MAX_THREAD_NAME];
    ThreadRole role;
    char source_buffer[MAX_BUFFER_NAME];
    char target_buffer[MAX_BUFFER_NAME];
    int interval_ms;
    bool has_flow;
    bool has_interval;
} ThreadConfig;

typedef struct {
    BufferConfig buffers[MAX_BUFFERS];
    int buffer_count;

    ThreadConfig threads[CONFIG_MAX_THREADS];
    int thread_count;

    int duration_sec;
    bool deadlock_mode;
    int check_interval_ms;
    int blocked_threshold_ms;
} SimConfig;

void config_init(SimConfig *cfg);
int config_parse_file(const char *filepath, SimConfig *cfg, char *err_buf, size_t err_size);
int config_parse_string(const char *content, SimConfig *cfg, char *err_buf, size_t err_size);
int config_validate(const SimConfig *cfg, char *err_buf, size_t err_size);
int config_find_buffer(const SimConfig *cfg, const char *name);
int config_find_thread(const SimConfig *cfg, const char *name);
const char *config_role_to_str(ThreadRole role);
void config_print_summary(const SimConfig *cfg);

#endif
