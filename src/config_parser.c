#define _POSIX_C_SOURCE 200809L

#include "common/config_parser.h"

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * ============================================================================
 * Sakarya Üniversitesi - 2026-2027 Güz İşletim Sistemleri Dersi Projesi
 * Kişi 2 — Hafsa (Kilitlenme Tespiti ve Yapılandırma Ayrıştırıcısı)
 * Dosya: src/config_parser.c
 * Açıklama: Yapılandırma dosyalarını (A[22], B[12], t:20/t:60, P1>A, A>C1,
 *           B>C3>A, P1:2, C1:2 vb.) iki geçişli olarak ayrıştırır ve en az
 *           3 iş parçacığı kuralı dahil tüm anlamsal doğrulamaları yürütür.
 * ============================================================================
 */

#define DEFAULT_CHECK_INTERVAL_MS    250
#define DEFAULT_BLOCKED_THRESHOLD_MS 800
#define DEFAULT_THREAD_INTERVAL_MS   10

/* Hata tamponuna güvenli biçimde Türkçe hata mesajı yazar. */
static void set_error(char *err_buf, size_t err_buf_size, const char *fmt, ...) {
    if (!err_buf || err_buf_size == 0) {
        return;
    }
    va_list args;
    va_start(args, fmt);
    vsnprintf(err_buf, err_buf_size, fmt, args);
    va_end(args);
}

/* Geçerli tanımlayıcı (harf/alt çizgi ile başlayan alfasayısal ad ve uzunluk) kontrolü. */
static bool is_valid_identifier(const char *s) {
    if (!s || s[0] == '\0') {
        return false;
    }
    size_t len = strlen(s);
    if (len >= MAX_THREAD_NAME || len >= MAX_BUFFER_NAME) {
        return false;
    }
    if (!isalpha((unsigned char)s[0]) && s[0] != '_') {
        return false;
    }
    for (size_t i = 1; i < len; i++) {
        if (!isalnum((unsigned char)s[i]) && s[i] != '_' && s[i] != '-') {
            return false;
        }
    }
    return true;
}

/* Pozitif tamsayı ayrıştırıcı. */
static bool parse_positive_int(const char *s, int *out) {
    if (!s || s[0] == '\0') {
        return false;
    }
    char *endptr = NULL;
    errno = 0;
    long val = strtol(s, &endptr, 10);
    if (errno != 0 || endptr == s || *endptr != '\0' || val <= 0 || val > 1000000) {
        return false;
    }
    *out = (int)val;
    return true;
}

void config_init(SimConfig *cfg) {
    if (!cfg) {
        return;
    }
    memset(cfg, 0, sizeof(*cfg));
    cfg->duration_sec = 0;
    cfg->deadlock_mode = false;
    cfg->check_interval_ms = DEFAULT_CHECK_INTERVAL_MS;
    cfg->blocked_threshold_ms = DEFAULT_BLOCKED_THRESHOLD_MS;
}

int config_find_buffer(const SimConfig *cfg, const char *name) {
    if (!cfg || !name) {
        return -1;
    }
    for (int i = 0; i < cfg->buffer_count; i++) {
        if (strcmp(cfg->buffers[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

int config_find_thread(const SimConfig *cfg, const char *name) {
    if (!cfg || !name) {
        return -1;
    }
    for (int i = 0; i < cfg->thread_count; i++) {
        if (strcmp(cfg->threads[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

/* İş parçacığı kayıtlıysa indeksini döndürür, yoksa yeni kayıt ekler. */
static int get_or_add_thread(SimConfig *cfg, const char *name,
                             int line_no, char *err_buf, size_t err_buf_size) {
    int idx = config_find_thread(cfg, name);
    if (idx >= 0) {
        return idx;
    }
    if (cfg->thread_count >= CONFIG_MAX_THREADS) {
        set_error(err_buf, err_buf_size,
                  "Satir %d: Maksimum is parcacigi siniri (%d) asildi.",
                  line_no, CONFIG_MAX_THREADS);
        return -1;
    }
    idx = cfg->thread_count++;
    ThreadConfig *t = &cfg->threads[idx];
    memset(t, 0, sizeof(*t));
    snprintf(t->name, sizeof(t->name), "%.*s", (int)(sizeof(t->name) - 1), name);
    t->role = THREAD_ROLE_UNKNOWN;
    t->interval_ms = DEFAULT_THREAD_INTERVAL_MS;
    t->has_flow = false;
    t->has_interval = false;
    return idx;
}

/*
 * Satırdaki yorumları ('#' veya '//') temizler ve '>', ':', '[' ayırıcıları
 * etrafındaki gereksiz boşlukları kaldırır.
 * NOT: ']' sonrası boşluk korunur; böylece "A[22] B[12]" iki ayrı belirteç kalır.
 */
static void normalize_line(const char *src, char *dst, size_t dst_size) {
    char clean[1024];
    size_t len = 0;

    for (size_t i = 0; src[i] != '\0' && len < sizeof(clean) - 1; i++) {
        if (src[i] == '#') {
            break;
        }
        if (src[i] == '/' && src[i + 1] == '/') {
            break;
        }
        clean[len++] = src[i];
    }
    clean[len] = '\0';

    size_t out = 0;
    for (size_t i = 0; i < len && out < dst_size - 1; i++) {
        char c = clean[i];
        if (c == '>' || c == ':' || c == '[') {
            while (out > 0 && isspace((unsigned char)dst[out - 1])) {
                out--;
            }
            dst[out++] = c;
            while (i + 1 < len && isspace((unsigned char)clean[i + 1])) {
                i++;
            }
        } else if (c == ']') {
            while (out > 0 && isspace((unsigned char)dst[out - 1])) {
                out--;
            }
            dst[out++] = c;
        } else {
            dst[out++] = c;
        }
    }
    dst[out] = '\0';
}

/* İkinci geçişte tamponlara bağlanmak üzere ham akış kayıtları */
typedef struct {
    char parts[3][MAX_THREAD_NAME];
    int part_count;
    int line_no;
} RawFlow;

/* Tek bir yapılandırma belirtecini ayrıştırır. */
static int parse_token(const char *token, int line_no, SimConfig *cfg,
                       RawFlow *raw_flows, int *raw_flow_count, int max_raw_flows,
                       char *err_buf, size_t err_buf_size) {
    /* 1) Tampon tanımı: A[22], B[12] */
    const char *lbr = strchr(token, '[');
    if (lbr != NULL) {
        const char *rbr = strchr(lbr, ']');
        if (!rbr || rbr[1] != '\0') {
            set_error(err_buf, err_buf_size,
                      "Satir %d: Gecersiz tampon sozdizimi '%s' (beklenen: AD[KAPASITE]).",
                      line_no, token);
            return -1;
        }

        size_t name_len = (size_t)(lbr - token);
        if (name_len == 0 || name_len >= MAX_BUFFER_NAME) {
            set_error(err_buf, err_buf_size,
                      "Satir %d: Gecersiz tampon adi '%s'.", line_no, token);
            return -1;
        }

        char buf_name[MAX_BUFFER_NAME];
        memcpy(buf_name, token, name_len);
        buf_name[name_len] = '\0';

        if (!is_valid_identifier(buf_name)) {
            set_error(err_buf, err_buf_size,
                      "Satir %d: Gecersiz tampon tanimlayicisi '%s'.", line_no, buf_name);
            return -1;
        }

        char cap_str[32];
        size_t cap_len = (size_t)(rbr - lbr - 1);
        if (cap_len == 0 || cap_len >= sizeof(cap_str)) {
            set_error(err_buf, err_buf_size,
                      "Satir %d: Tampon '%s' icin kapasite belirtilmemis.", line_no, buf_name);
            return -1;
        }
        memcpy(cap_str, lbr + 1, cap_len);
        cap_str[cap_len] = '\0';

        int capacity = 0;
        if (!parse_positive_int(cap_str, &capacity)) {
            set_error(err_buf, err_buf_size,
                      "Satir %d: Tampon '%s' kapasitesi pozitif tam sayi olmalidir ('%s').",
                      line_no, buf_name, cap_str);
            return -1;
        }

        if (config_find_buffer(cfg, buf_name) >= 0) {
            set_error(err_buf, err_buf_size,
                      "Satir %d: Tampon '%s' birden fazla kez tanimlanmis.", line_no, buf_name);
            return -1;
        }
        if (cfg->buffer_count >= MAX_BUFFERS) {
            set_error(err_buf, err_buf_size,
                      "Satir %d: Maksimum tampon siniri (%d) asildi.", line_no, MAX_BUFFERS);
            return -1;
        }

        BufferConfig *b = &cfg->buffers[cfg->buffer_count++];
        snprintf(b->name, sizeof(b->name), "%.*s", (int)(sizeof(b->name) - 1), buf_name);
        b->capacity = capacity;
        return 0;
    }

    /* 2) Akış tanımı: P1>A, A>C1 veya B>C3>A */
    if (strchr(token, '>') != NULL) {
        if (*raw_flow_count >= max_raw_flows) {
            set_error(err_buf, err_buf_size,
                      "Satir %d: Maksimum akis sayisi asildi.", line_no);
            return -1;
        }

        RawFlow *rf = &raw_flows[*raw_flow_count];
        memset(rf, 0, sizeof(*rf));
        rf->line_no = line_no;

        char copy[128];
        snprintf(copy, sizeof(copy), "%.*s", (int)(sizeof(copy) - 1), token);

        char *p = copy;
        while (p != NULL) {
            if (rf->part_count >= 3) {
                set_error(err_buf, err_buf_size,
                          "Satir %d: Cok fazla '>' ayiricisi iceren akis '%s'.",
                          line_no, token);
                return -1;
            }
            char *gt = strchr(p, '>');
            if (gt != NULL) {
                *gt = '\0';
            }
            if (!is_valid_identifier(p)) {
                set_error(err_buf, err_buf_size,
                          "Satir %d: Akis ifadesinde gecersiz ad '%s' ('%s').",
                          line_no, p, token);
                return -1;
            }
            snprintf(rf->parts[rf->part_count], MAX_THREAD_NAME, "%.*s", MAX_THREAD_NAME - 1, p);
            rf->part_count++;
            p = (gt != NULL) ? (gt + 1) : NULL;
        }

        if (rf->part_count < 2 || rf->part_count > 3) {
            set_error(err_buf, err_buf_size,
                      "Satir %d: Gecersiz akis formati '%s' (ornek: P1>A, A>C1 veya B>C3>A).",
                      line_no, token);
            return -1;
        }
        (*raw_flow_count)++;
        return 0;
    }

    /* 3) Anahtar:Değer ifadesi: t:20, t:60, P1:2, C1:2, deadlock:1, check_ms:250, block_ms:800 */
    const char *colon = strchr(token, ':');
    if (colon != NULL) {
        if (strchr(colon + 1, ':') != NULL) {
            set_error(err_buf, err_buf_size,
                      "Satir %d: Gecersiz anahtar:deger ifadesi '%s'.", line_no, token);
            return -1;
        }

        size_t key_len = (size_t)(colon - token);
        if (key_len == 0 || key_len >= MAX_THREAD_NAME) {
            set_error(err_buf, err_buf_size,
                      "Satir %d: Gecersiz anahtar '%s'.", line_no, token);
            return -1;
        }

        char key[MAX_THREAD_NAME];
        memcpy(key, token, key_len);
        key[key_len] = '\0';
        const char *val = colon + 1;

        /* Süre: t:20 veya t:60 */
        if (strcmp(key, "t") == 0 || strcmp(key, "T") == 0) {
            int sec = 0;
            if (!parse_positive_int(val, &sec)) {
                set_error(err_buf, err_buf_size,
                          "Satir %d: Simulasyon suresi pozitif tam sayi olmalidir ('%s').",
                          line_no, token);
                return -1;
            }
            cfg->duration_sec = sec;
            return 0;
        }

        /* İsteğe bağlı Deney 3 kilitlenme modu: deadlock:1 veya deadlock:0 */
        if (strcmp(key, "deadlock") == 0) {
            if (strcmp(val, "1") == 0 || strcmp(val, "true") == 0 || strcmp(val, "evet") == 0) {
                cfg->deadlock_mode = true;
                return 0;
            }
            if (strcmp(val, "0") == 0 || strcmp(val, "false") == 0 || strcmp(val, "hayir") == 0) {
                cfg->deadlock_mode = false;
                return 0;
            }
            set_error(err_buf, err_buf_size,
                      "Satir %d: 'deadlock' alani 0 veya 1 olmalidir ('%s').", line_no, token);
            return -1;
        }

        /* İsteğe bağlı izleyici kontrol aralığı: check_ms:250 */
        if (strcmp(key, "check_ms") == 0) {
            int ms = 0;
            if (!parse_positive_int(val, &ms)) {
                set_error(err_buf, err_buf_size,
                          "Satir %d: 'check_ms' pozitif tam sayi olmalidir ('%s').", line_no, token);
                return -1;
            }
            cfg->check_interval_ms = ms;
            return 0;
        }

        /* İsteğe bağlı bloke eşik süresi: block_ms:800 */
        if (strcmp(key, "block_ms") == 0) {
            int ms = 0;
            if (!parse_positive_int(val, &ms)) {
                set_error(err_buf, err_buf_size,
                          "Satir %d: 'block_ms' pozitif tam sayi olmalidir ('%s').", line_no, token);
                return -1;
            }
            cfg->blocked_threshold_ms = ms;
            return 0;
        }

        /* İş parçacığı aralığı (ms): P1:2, C1:2, C3:5 */
        if (!is_valid_identifier(key)) {
            set_error(err_buf, err_buf_size,
                      "Satir %d: Gecersiz is parcacigi adi '%s'.", line_no, key);
            return -1;
        }

        int interval_ms = 0;
        if (!parse_positive_int(val, &interval_ms)) {
            set_error(err_buf, err_buf_size,
                      "Satir %d: '%s' is parcaciginin araligi (ms) pozitif tam sayi olmalidir ('%s').",
                      line_no, key, val);
            return -1;
        }

        int tidx = get_or_add_thread(cfg, key, line_no, err_buf, err_buf_size);
        if (tidx < 0) {
            return -1;
        }
        cfg->threads[tidx].interval_ms = interval_ms;
        cfg->threads[tidx].has_interval = true;
        return 0;
    }

    set_error(err_buf, err_buf_size,
              "Satir %d: Taninmayan yapilandirma ifadesi '%s'.", line_no, token);
    return -1;
}

/* İkinci geçiş: Akış tanımlarını tanımlı tamponlara ve iş parçacığı rollerine bağlar. */
static int resolve_flows(SimConfig *cfg, const RawFlow *raw_flows, int raw_flow_count,
                         char *err_buf, size_t err_buf_size) {
    for (int i = 0; i < raw_flow_count; i++) {
        const RawFlow *rf = &raw_flows[i];

        if (rf->part_count == 3) {
            /* Zincirleme akış: SRC_BUF > THREAD > DST_BUF (ör. B>C3>A) */
            const char *src_buf = rf->parts[0];
            const char *t_name  = rf->parts[1];
            const char *dst_buf = rf->parts[2];

            if (config_find_buffer(cfg, src_buf) < 0) {
                set_error(err_buf, err_buf_size,
                          "Satir %d: Zincirleme akistaki kaynak tampon '%s' tanimli degil.",
                          rf->line_no, src_buf);
                return -1;
            }
            if (config_find_buffer(cfg, dst_buf) < 0) {
                set_error(err_buf, err_buf_size,
                          "Satir %d: Zincirleme akistaki hedef tampon '%s' tanimli degil.",
                          rf->line_no, dst_buf);
                return -1;
            }
            if (config_find_buffer(cfg, t_name) >= 0) {
                set_error(err_buf, err_buf_size,
                          "Satir %d: '%s' bir tampon adi oldugu icin is parcacigi olamaz.",
                          rf->line_no, t_name);
                return -1;
            }

            int tidx = get_or_add_thread(cfg, t_name, rf->line_no, err_buf, err_buf_size);
            if (tidx < 0) {
                return -1;
            }
            ThreadConfig *t = &cfg->threads[tidx];
            if (t->has_flow) {
                set_error(err_buf, err_buf_size,
                          "Satir %d: '%s' is parcacigi icin akis birden fazla kez tanimlanmis.",
                          rf->line_no, t_name);
                return -1;
            }
            t->role = THREAD_ROLE_CHAINED;
            snprintf(t->source_buffer, sizeof(t->source_buffer), "%.*s",
                     (int)(sizeof(t->source_buffer) - 1), src_buf);
            snprintf(t->target_buffer, sizeof(t->target_buffer), "%.*s",
                     (int)(sizeof(t->target_buffer) - 1), dst_buf);
            t->has_flow = true;
        } else {
            /* İkili akış: P1>A (Üretici) veya A>C1 (Tüketici) */
            const char *left  = rf->parts[0];
            const char *right = rf->parts[1];
            bool left_is_buf  = (config_find_buffer(cfg, left) >= 0);
            bool right_is_buf = (config_find_buffer(cfg, right) >= 0);

            if (left_is_buf && right_is_buf) {
                set_error(err_buf, err_buf_size,
                          "Satir %d: '%s>%s' akisinda iki taraf da tampon olamaz (ara is parcacigi eksik).",
                          rf->line_no, left, right);
                return -1;
            }
            if (!left_is_buf && !right_is_buf) {
                set_error(err_buf, err_buf_size,
                          "Satir %d: '%s>%s' akisinda tanimli bir tampon bulunamadi.",
                          rf->line_no, left, right);
                return -1;
            }

            if (right_is_buf) {
                /* Üretici akışı: P1>A */
                int tidx = get_or_add_thread(cfg, left, rf->line_no, err_buf, err_buf_size);
                if (tidx < 0) {
                    return -1;
                }
                ThreadConfig *t = &cfg->threads[tidx];
                if (t->has_flow) {
                    if (t->role == THREAD_ROLE_CONSUMER && t->target_buffer[0] == '\0') {
                        t->role = THREAD_ROLE_CHAINED;
                        snprintf(t->target_buffer, sizeof(t->target_buffer), "%.*s",
                                 (int)(sizeof(t->target_buffer) - 1), right);
                    } else {
                        set_error(err_buf, err_buf_size,
                                  "Satir %d: '%s' is parcacigi icin cikis akisi zaten tanimli.",
                                  rf->line_no, left);
                        return -1;
                    }
                } else {
                    t->role = THREAD_ROLE_PRODUCER;
                    snprintf(t->target_buffer, sizeof(t->target_buffer), "%.*s",
                             (int)(sizeof(t->target_buffer) - 1), right);
                    t->has_flow = true;
                }
            } else {
                /* Tüketici akışı: A>C1 */
                int tidx = get_or_add_thread(cfg, right, rf->line_no, err_buf, err_buf_size);
                if (tidx < 0) {
                    return -1;
                }
                ThreadConfig *t = &cfg->threads[tidx];
                if (t->has_flow) {
                    if (t->role == THREAD_ROLE_PRODUCER && t->source_buffer[0] == '\0') {
                        t->role = THREAD_ROLE_CHAINED;
                        snprintf(t->source_buffer, sizeof(t->source_buffer), "%.*s",
                                 (int)(sizeof(t->source_buffer) - 1), left);
                    } else {
                        set_error(err_buf, err_buf_size,
                                  "Satir %d: '%s' is parcacigi icin giris akisi zaten tanimli.",
                                  rf->line_no, right);
                        return -1;
                    }
                } else {
                    t->role = THREAD_ROLE_CONSUMER;
                    snprintf(t->source_buffer, sizeof(t->source_buffer), "%.*s",
                             (int)(sizeof(t->source_buffer) - 1), left);
                    t->has_flow = true;
                }
            }
        }
    }
    return 0;
}

int config_validate(const SimConfig *cfg, char *err_buf, size_t err_buf_size) {
    if (!cfg) {
        set_error(err_buf, err_buf_size, "Gecersiz yapilandirma isaretcisi (NULL).");
        return -1;
    }
    if (cfg->duration_sec <= 0) {
        set_error(err_buf, err_buf_size,
                  "Kural ihlali: Simulasyon suresi tanimlanmali ve pozitif olmalidir (ornek: t:20 veya t:60).");
        return -1;
    }
    if (cfg->buffer_count <= 0) {
        set_error(err_buf, err_buf_size,
                  "Kural ihlali: En az bir sinirli tampon tanimlanmalidir (ornek: A[22]).");
        return -1;
    }
    for (int i = 0; i < cfg->buffer_count; i++) {
        if (cfg->buffers[i].capacity <= 0) {
            set_error(err_buf, err_buf_size,
                      "Kural ihlali: '%s' tamponunun kapasitesi pozitif olmalidir.",
                      cfg->buffers[i].name);
            return -1;
        }
    }
    /* Proje zorunlu kuralı: en az 3 iş parçacığı */
    if (cfg->thread_count < CONFIG_MIN_THREADS) {
        set_error(err_buf, err_buf_size,
                  "Kural ihlali: En az %d is parcacigi tanimlanmalidir (bulunan: %d).",
                  CONFIG_MIN_THREADS, cfg->thread_count);
        return -1;
    }
    for (int i = 0; i < cfg->thread_count; i++) {
        const ThreadConfig *t = &cfg->threads[i];
        if (!t->has_flow || t->role == THREAD_ROLE_UNKNOWN) {
            set_error(err_buf, err_buf_size,
                      "Kural ihlali: '%s' is parcaciginin akis tanimi eksik (ornek: %s>A veya A>%s).",
                      t->name, t->name, t->name);
            return -1;
        }
        if (t->interval_ms <= 0) {
            set_error(err_buf, err_buf_size,
                      "Kural ihlali: '%s' is parcaciginin araligi (ms) pozitif olmalidir.", t->name);
            return -1;
        }
    }
    return 0;
}

int config_parse_string(const char *content, SimConfig *cfg,
                        char *err_buf, size_t err_buf_size) {
    if (!content || !cfg) {
        set_error(err_buf, err_buf_size, "Gecersiz parametre (NULL).");
        return -1;
    }

    config_init(cfg);

    RawFlow raw_flows[CONFIG_MAX_THREADS * 2];
    int raw_flow_count = 0;

    int line_no = 0;
    const char *cursor = content;

    while (*cursor != '\0') {
        line_no++;
        const char *nl = strchr(cursor, '\n');
        size_t line_len = (nl != NULL) ? (size_t)(nl - cursor) : strlen(cursor);

        char raw_line[1024];
        if (line_len >= sizeof(raw_line)) {
            line_len = sizeof(raw_line) - 1;
        }
        memcpy(raw_line, cursor, line_len);
        raw_line[line_len] = '\0';

        char norm[1024];
        normalize_line(raw_line, norm, sizeof(norm));

        char *saveptr = NULL;
        char *tok = strtok_r(norm, " \t\r,;", &saveptr);
        while (tok != NULL) {
            if (parse_token(tok, line_no, cfg, raw_flows, &raw_flow_count,
                            (int)(sizeof(raw_flows) / sizeof(raw_flows[0])),
                            err_buf, err_buf_size) != 0) {
                return -1;
            }
            tok = strtok_r(NULL, " \t\r,;", &saveptr);
        }

        if (!nl) {
            break;
        }
        cursor = nl + 1;
    }

    if (resolve_flows(cfg, raw_flows, raw_flow_count, err_buf, err_buf_size) != 0) {
        return -1;
    }

    return config_validate(cfg, err_buf, err_buf_size);
}

int config_parse_file(const char *filepath, SimConfig *cfg,
                      char *err_buf, size_t err_buf_size) {
    if (!filepath || !cfg) {
        set_error(err_buf, err_buf_size, "Gecersiz dosya yolu veya yapilandirma isaretcisi.");
        return -1;
    }

    FILE *fp = fopen(filepath, "r");
    if (!fp) {
        set_error(err_buf, err_buf_size,
                  "Yapilandirma dosyasi acilamadi: '%s' (%s).", filepath, strerror(errno));
        return -1;
    }

    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        set_error(err_buf, err_buf_size, "Dosya boyutu okunamadi: '%s'.", filepath);
        return -1;
    }
    long fsize = ftell(fp);
    if (fsize < 0 || fsize > 1024 * 1024) {
        fclose(fp);
        set_error(err_buf, err_buf_size, "Gecersiz veya cok buyuk yapilandirma dosyasi: '%s'.", filepath);
        return -1;
    }
    rewind(fp);

    char *buffer = (char *)malloc((size_t)fsize + 1);
    if (!buffer) {
        fclose(fp);
        set_error(err_buf, err_buf_size, "Bellek ayrilamadi.");
        return -1;
    }

    size_t read_bytes = fread(buffer, 1, (size_t)fsize, fp);
    buffer[read_bytes] = '\0';
    fclose(fp);

    int rc = config_parse_string(buffer, cfg, err_buf, err_buf_size);
    free(buffer);
    return rc;
}

const char *config_role_to_str(ThreadRole role) {
    switch (role) {
        case THREAD_ROLE_PRODUCER: return "Uretici";
        case THREAD_ROLE_CONSUMER: return "Tuketici";
        case THREAD_ROLE_CHAINED:  return "Zincirleme (Tuket->Uret)";
        default:                   return "Bilinmiyor";
    }
}

void config_print_summary(const SimConfig *cfg) {
    if (!cfg) {
        return;
    }

    printf("\n==================== YAPILANDIRMA OZETI ====================\n");
    printf("  Simulasyon Suresi      : %d saniye\n", cfg->duration_sec);
    printf("  Yapay Kilitlenme Modu  : %s\n", cfg->deadlock_mode ? "ACIK (Deney 3)" : "KAPALI");
    printf("  Izleme Araligi         : %d ms\n", cfg->check_interval_ms);
    printf("  Bloke Esik Suresi      : %d ms\n", cfg->blocked_threshold_ms);

    printf("\n  [Tamponlar (%d adet)]\n", cfg->buffer_count);
    for (int i = 0; i < cfg->buffer_count; i++) {
        printf("    - %-10s : kapasite = %d\n",
               cfg->buffers[i].name, cfg->buffers[i].capacity);
    }

    printf("\n  [Is Parcaciklari (%d adet - Kural: >= %d)]\n",
           cfg->thread_count, CONFIG_MIN_THREADS);
    for (int i = 0; i < cfg->thread_count; i++) {
        const ThreadConfig *t = &cfg->threads[i];
        char flow[128];
        if (t->role == THREAD_ROLE_PRODUCER) {
            snprintf(flow, sizeof(flow), "%s > %s", t->name, t->target_buffer);
        } else if (t->role == THREAD_ROLE_CONSUMER) {
            snprintf(flow, sizeof(flow), "%s > %s", t->source_buffer, t->name);
        } else {
            snprintf(flow, sizeof(flow), "%s > %s > %s",
                     t->source_buffer, t->name, t->target_buffer);
        }
        printf("    - %-8s | %-24s | Akis: %-14s | Aralik: %d ms%s\n",
               t->name,
               config_role_to_str(t->role),
               flow,
               t->interval_ms,
               t->has_interval ? "" : " (varsayilan)");
    }
    printf("============================================================\n\n");
    fflush(stdout);
}
