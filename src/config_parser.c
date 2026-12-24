#define _POSIX_C_SOURCE 200809L

#include "common/config_parser.h"

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * Sakarya Universitesi - Isletim Sistemleri Projesi
 * Kisi 2 (Hafsa) - Yapilandirma Dosyasi Ayristiricisi
 */

typedef struct {
    char parts[3][MAX_THREAD_NAME];
    int count;
    int line;
} RawFlow;

static void write_err(char *buf, size_t size, const char *fmt, ...) {
    if (!buf || size == 0) return;
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, size, fmt, args);
    va_end(args);
}

static bool valid_name(const char *s) {
    if (!s || s[0] == '\0') return false;
    size_t len = strlen(s);
    if (len >= MAX_THREAD_NAME || len >= MAX_BUFFER_NAME) return false;
    if (!isalpha((unsigned char)s[0]) && s[0] != '_') return false;
    for (size_t i = 1; i < len; i++) {
        if (!isalnum((unsigned char)s[i]) && s[i] != '_' && s[i] != '-') {
            return false;
        }
    }
    return true;
}

static bool parse_pos_int(const char *s, int *out) {
    if (!s || s[0] == '\0') return false;
    char *end = NULL;
    errno = 0;
    long v = strtol(s, &end, 10);
    if (errno != 0 || end == s || *end != '\0' || v <= 0 || v > 1000000) {
        return false;
    }
    *out = (int)v;
    return true;
}

void config_init(SimConfig *cfg) {
    if (!cfg) return;
    memset(cfg, 0, sizeof(*cfg));
    cfg->check_interval_ms = 250;
    cfg->blocked_threshold_ms = 800;
}

int config_find_buffer(const SimConfig *cfg, const char *name) {
    if (!cfg || !name) return -1;
    for (int i = 0; i < cfg->buffer_count; i++) {
        if (strcmp(cfg->buffers[i].name, name) == 0) return i;
    }
    return -1;
}

int config_find_thread(const SimConfig *cfg, const char *name) {
    if (!cfg || !name) return -1;
    for (int i = 0; i < cfg->thread_count; i++) {
        if (strcmp(cfg->threads[i].name, name) == 0) return i;
    }
    return -1;
}

static int find_or_add_thread(SimConfig *cfg, const char *name, int line,
                              char *err, size_t err_size) {
    int idx = config_find_thread(cfg, name);
    if (idx >= 0) return idx;

    if (cfg->thread_count >= CONFIG_MAX_THREADS) {
        write_err(err, err_size, "Satir %d: Maksimum is parcacigi sayisi asildi.", line);
        return -1;
    }

    idx = cfg->thread_count++;
    ThreadConfig *t = &cfg->threads[idx];
    memset(t, 0, sizeof(*t));
    snprintf(t->name, sizeof(t->name), "%.*s", (int)(sizeof(t->name) - 1), name);
    t->interval_ms = 10;
    return idx;
}

/* Yorumlari temizler ve '>', ':', '[' etrafindaki bosluklari duzenler. */
static void clean_line(const char *src, char *dst, size_t dst_size) {
    char tmp[1024];
    size_t len = 0;

    for (size_t i = 0; src[i] != '\0' && len < sizeof(tmp) - 1; i++) {
        if (src[i] == '#' || (src[i] == '/' && src[i + 1] == '/')) break;
        tmp[len++] = src[i];
    }
    tmp[len] = '\0';

    size_t out = 0;
    for (size_t i = 0; i < len && out < dst_size - 1; i++) {
        char c = tmp[i];
        if (c == '>' || c == ':' || c == '[') {
            while (out > 0 && isspace((unsigned char)dst[out - 1])) out--;
            dst[out++] = c;
            while (i + 1 < len && isspace((unsigned char)tmp[i + 1])) i++;
        } else if (c == ']') {
            /* ']' sonrasindaki bosluk korunur (ornek: "A[22] B[12]") */
            while (out > 0 && isspace((unsigned char)dst[out - 1])) out--;
            dst[out++] = c;
        } else {
            dst[out++] = c;
        }
    }
    dst[out] = '\0';
}

static int parse_token(const char *tok, int line, SimConfig *cfg,
                       RawFlow *flows, int *flow_count, int max_flows,
                       char *err, size_t err_size) {
    /* Tampon tanimi: A[22] */
    const char *lbr = strchr(tok, '[');
    if (lbr) {
        const char *rbr = strchr(lbr, ']');
        if (!rbr || rbr[1] != '\0') {
            write_err(err, err_size, "Satir %d: Hatali tampon formati '%s'.", line, tok);
            return -1;
        }

        size_t nlen = (size_t)(lbr - tok);
        if (nlen == 0 || nlen >= MAX_BUFFER_NAME) {
            write_err(err, err_size, "Satir %d: Gecersiz tampon adi '%s'.", line, tok);
            return -1;
        }

        char bname[MAX_BUFFER_NAME];
        memcpy(bname, tok, nlen);
        bname[nlen] = '\0';

        char cstr[32];
        size_t clen = (size_t)(rbr - lbr - 1);
        if (clen == 0 || clen >= sizeof(cstr)) {
            write_err(err, err_size, "Satir %d: '%s' tamponu icin kapasite eksik.", line, bname);
            return -1;
        }
        memcpy(cstr, lbr + 1, clen);
        cstr[clen] = '\0';

        int cap = 0;
        if (!valid_name(bname) || !parse_pos_int(cstr, &cap)) {
            write_err(err, err_size, "Satir %d: Gecersiz tampon tanimi '%s'.", line, tok);
            return -1;
        }
        if (config_find_buffer(cfg, bname) >= 0) {
            write_err(err, err_size, "Satir %d: Tampon '%s' tekrar tanimlanmis.", line, bname);
            return -1;
        }
        if (cfg->buffer_count >= MAX_BUFFERS) {
            write_err(err, err_size, "Satir %d: Tampon siniri (%d) asildi.", line, MAX_BUFFERS);
            return -1;
        }

        BufferConfig *b = &cfg->buffers[cfg->buffer_count++];
        snprintf(b->name, sizeof(b->name), "%.*s", (int)(sizeof(b->name) - 1), bname);
        b->capacity = cap;
        return 0;
    }

    /* Akis tanimi: P1>A, A>C1 veya B>C3>A */
    if (strchr(tok, '>')) {
        if (*flow_count >= max_flows) {
            write_err(err, err_size, "Satir %d: Akis sayisi siniri asildi.", line);
            return -1;
        }

        RawFlow *rf = &flows[*flow_count];
        memset(rf, 0, sizeof(*rf));
        rf->line = line;

        char copy[128];
        snprintf(copy, sizeof(copy), "%.*s", (int)(sizeof(copy) - 1), tok);

        char *p = copy;
        while (p) {
            if (rf->count >= 3) {
                write_err(err, err_size, "Satir %d: Hatali akis '%s'.", line, tok);
                return -1;
            }
            char *gt = strchr(p, '>');
            if (gt) *gt = '\0';
            if (!valid_name(p)) {
                write_err(err, err_size, "Satir %d: Akista gecersiz ad '%s'.", line, p);
                return -1;
            }
            snprintf(rf->parts[rf->count], MAX_THREAD_NAME, "%.*s", MAX_THREAD_NAME - 1, p);
            rf->count++;
            p = gt ? (gt + 1) : NULL;
        }

        if (rf->count < 2) {
            write_err(err, err_size, "Satir %d: Hatali akis '%s'.", line, tok);
            return -1;
        }
        (*flow_count)++;
        return 0;
    }

    /* Anahtar:Deger (t:60, P1:2, deadlock:1, check_ms:250, block_ms:600) */
    const char *colon = strchr(tok, ':');
    if (colon && !strchr(colon + 1, ':')) {
        size_t klen = (size_t)(colon - tok);
        if (klen == 0 || klen >= MAX_THREAD_NAME) {
            write_err(err, err_size, "Satir %d: Gecersiz ifade '%s'.", line, tok);
            return -1;
        }

        char key[MAX_THREAD_NAME];
        memcpy(key, tok, klen);
        key[klen] = '\0';
        const char *val = colon + 1;

        if (strcmp(key, "t") == 0 || strcmp(key, "T") == 0) {
            if (!parse_pos_int(val, &cfg->duration_sec)) {
                write_err(err, err_size, "Satir %d: Sure pozitif tam sayi olmali ('%s').", line, tok);
                return -1;
            }
            return 0;
        }
        if (strcmp(key, "deadlock") == 0) {
            if (strcmp(val, "1") == 0 || strcmp(val, "true") == 0) {
                cfg->deadlock_mode = true;
                return 0;
            }
            if (strcmp(val, "0") == 0 || strcmp(val, "false") == 0) {
                cfg->deadlock_mode = false;
                return 0;
            }
            write_err(err, err_size, "Satir %d: deadlock degeri 0 veya 1 olmali.", line);
            return -1;
        }
        if (strcmp(key, "check_ms") == 0) {
            if (!parse_pos_int(val, &cfg->check_interval_ms)) {
                write_err(err, err_size, "Satir %d: check_ms pozitif olmali.", line);
                return -1;
            }
            return 0;
        }
        if (strcmp(key, "block_ms") == 0) {
            if (!parse_pos_int(val, &cfg->blocked_threshold_ms)) {
                write_err(err, err_size, "Satir %d: block_ms pozitif olmali.", line);
                return -1;
            }
            return 0;
        }

        int ms = 0;
        if (!valid_name(key) || !parse_pos_int(val, &ms)) {
            write_err(err, err_size, "Satir %d: Gecersiz aralik tanimi '%s'.", line, tok);
            return -1;
        }
        int tidx = find_or_add_thread(cfg, key, line, err, err_size);
        if (tidx < 0) return -1;
        cfg->threads[tidx].interval_ms = ms;
        cfg->threads[tidx].has_interval = true;
        return 0;
    }

    write_err(err, err_size, "Satir %d: Taninmayan ifade '%s'.", line, tok);
    return -1;
}

/* Ham akislari tanimli tamponlara baglar (dosya sirasindan bagimsiz). */
static int link_flows(SimConfig *cfg, const RawFlow *flows, int count,
                      char *err, size_t err_size) {
    for (int i = 0; i < count; i++) {
        const RawFlow *rf = &flows[i];

        if (rf->count == 3) {
            /* Zincirleme: B>C3>A */
            if (config_find_buffer(cfg, rf->parts[0]) < 0 ||
                config_find_buffer(cfg, rf->parts[2]) < 0) {
                write_err(err, err_size, "Satir %d: Zincirleme akista tanimsiz tampon.", rf->line);
                return -1;
            }
            if (config_find_buffer(cfg, rf->parts[1]) >= 0) {
                write_err(err, err_size, "Satir %d: '%s' tampon adidir, is parcacigi olamaz.",
                          rf->line, rf->parts[1]);
                return -1;
            }
            int tidx = find_or_add_thread(cfg, rf->parts[1], rf->line, err, err_size);
            if (tidx < 0) return -1;

            ThreadConfig *t = &cfg->threads[tidx];
            if (t->has_flow) {
                write_err(err, err_size, "Satir %d: '%s' icin akis zaten tanimli.", rf->line, t->name);
                return -1;
            }
            t->role = THREAD_ROLE_CHAINED;
            snprintf(t->source_buffer, sizeof(t->source_buffer), "%.*s",
                     (int)(sizeof(t->source_buffer) - 1), rf->parts[0]);
            snprintf(t->target_buffer, sizeof(t->target_buffer), "%.*s",
                     (int)(sizeof(t->target_buffer) - 1), rf->parts[2]);
            t->has_flow = true;
        } else {
            bool left_buf = config_find_buffer(cfg, rf->parts[0]) >= 0;
            bool right_buf = config_find_buffer(cfg, rf->parts[1]) >= 0;

            if (left_buf == right_buf) {
                write_err(err, err_size, "Satir %d: '%s>%s' akisinda tam bir tampon bulunmali.",
                          rf->line, rf->parts[0], rf->parts[1]);
                return -1;
            }

            if (right_buf) {
                /* Uretici: P1>A */
                int tidx = find_or_add_thread(cfg, rf->parts[0], rf->line, err, err_size);
                if (tidx < 0) return -1;
                ThreadConfig *t = &cfg->threads[tidx];

                if (t->has_flow) {
                    if (t->role == THREAD_ROLE_CONSUMER && t->target_buffer[0] == '\0') {
                        t->role = THREAD_ROLE_CHAINED;
                    } else {
                        write_err(err, err_size, "Satir %d: '%s' cikis akisi tekrar tanimli.",
                                  rf->line, t->name);
                        return -1;
                    }
                } else {
                    t->role = THREAD_ROLE_PRODUCER;
                    t->has_flow = true;
                }
                snprintf(t->target_buffer, sizeof(t->target_buffer), "%.*s",
                         (int)(sizeof(t->target_buffer) - 1), rf->parts[1]);
            } else {
                /* Tuketici: A>C1 */
                int tidx = find_or_add_thread(cfg, rf->parts[1], rf->line, err, err_size);
                if (tidx < 0) return -1;
                ThreadConfig *t = &cfg->threads[tidx];

                if (t->has_flow) {
                    if (t->role == THREAD_ROLE_PRODUCER && t->source_buffer[0] == '\0') {
                        t->role = THREAD_ROLE_CHAINED;
                    } else {
                        write_err(err, err_size, "Satir %d: '%s' giris akisi tekrar tanimli.",
                                  rf->line, t->name);
                        return -1;
                    }
                } else {
                    t->role = THREAD_ROLE_CONSUMER;
                    t->has_flow = true;
                }
                snprintf(t->source_buffer, sizeof(t->source_buffer), "%.*s",
                         (int)(sizeof(t->source_buffer) - 1), rf->parts[0]);
            }
        }
    }
    return 0;
}

int config_validate(const SimConfig *cfg, char *err_buf, size_t err_size) {
    if (!cfg) {
        write_err(err_buf, err_size, "Yapilandirma NULL olamaz.");
        return -1;
    }
    if (cfg->duration_sec <= 0) {
        write_err(err_buf, err_size, "Simulasyon suresi (t:...) belirtilmelidir.");
        return -1;
    }
    if (cfg->buffer_count <= 0) {
        write_err(err_buf, err_size, "En az bir tampon tanimlanmalidir.");
        return -1;
    }
    if (cfg->thread_count < CONFIG_MIN_THREADS) {
        write_err(err_buf, err_size, "En az %d is parcacigi tanimlanmalidir (bulunan: %d).",
                  CONFIG_MIN_THREADS, cfg->thread_count);
        return -1;
    }
    for (int i = 0; i < cfg->thread_count; i++) {
        if (!cfg->threads[i].has_flow) {
            write_err(err_buf, err_size, "'%s' is parcaciginin akis tanimi eksik.",
                      cfg->threads[i].name);
            return -1;
        }
        if (cfg->threads[i].interval_ms <= 0) {
            write_err(err_buf, err_size, "'%s' araligi pozitif olmalidir.",
                      cfg->threads[i].name);
            return -1;
        }
    }
    return 0;
}

int config_parse_string(const char *content, SimConfig *cfg, char *err_buf, size_t err_size) {
    if (!content || !cfg) {
        write_err(err_buf, err_size, "Gecersiz parametre.");
        return -1;
    }

    config_init(cfg);

    RawFlow flows[CONFIG_MAX_THREADS * 2];
    int flow_count = 0;
    int line = 0;
    const char *p = content;

    while (*p != '\0') {
        line++;
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (len >= 1024) len = 1023;

        char raw[1024], norm[1024];
        memcpy(raw, p, len);
        raw[len] = '\0';
        clean_line(raw, norm, sizeof(norm));

        char *saveptr = NULL;
        char *tok = strtok_r(norm, " \t\r,;", &saveptr);
        while (tok) {
            if (parse_token(tok, line, cfg, flows, &flow_count,
                            CONFIG_MAX_THREADS * 2, err_buf, err_size) != 0) {
                return -1;
            }
            tok = strtok_r(NULL, " \t\r,;", &saveptr);
        }

        if (!nl) break;
        p = nl + 1;
    }

    if (link_flows(cfg, flows, flow_count, err_buf, err_size) != 0) {
        return -1;
    }
    return config_validate(cfg, err_buf, err_size);
}

int config_parse_file(const char *filepath, SimConfig *cfg, char *err_buf, size_t err_size) {
    if (!filepath || !cfg) {
        write_err(err_buf, err_size, "Dosya yolu gecersiz.");
        return -1;
    }

    FILE *fp = fopen(filepath, "r");
    if (!fp) {
        write_err(err_buf, err_size, "Dosya acilamadi: %s", filepath);
        return -1;
    }

    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    rewind(fp);
    if (sz < 0 || sz > 1024 * 1024) {
        fclose(fp);
        write_err(err_buf, err_size, "Dosya boyutu gecersiz: %s", filepath);
        return -1;
    }

    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) {
        fclose(fp);
        write_err(err_buf, err_size, "Bellek ayrilamadi.");
        return -1;
    }

    size_t n = fread(buf, 1, (size_t)sz, fp);
    buf[n] = '\0';
    fclose(fp);

    int rc = config_parse_string(buf, cfg, err_buf, err_size);
    free(buf);
    return rc;
}

const char *config_role_to_str(ThreadRole role) {
    switch (role) {
        case THREAD_ROLE_PRODUCER: return "Uretici";
        case THREAD_ROLE_CONSUMER: return "Tuketici";
        case THREAD_ROLE_CHAINED:  return "Zincirleme";
        default:                   return "Bilinmiyor";
    }
}

void config_print_summary(const SimConfig *cfg) {
    if (!cfg) return;

    printf("\n--- Yapilandirma Ozeti ---\n");
    printf("Sure: %d sn | Deadlock modu: %s | Kontrol: %d ms | Bloke esigi: %d ms\n",
           cfg->duration_sec,
           cfg->deadlock_mode ? "Acik" : "Kapali",
           cfg->check_interval_ms,
           cfg->blocked_threshold_ms);

    printf("Tamponlar (%d): ", cfg->buffer_count);
    for (int i = 0; i < cfg->buffer_count; i++) {
        printf("%s[%d]%s", cfg->buffers[i].name, cfg->buffers[i].capacity,
               (i + 1 < cfg->buffer_count) ? ", " : "\n");
    }

    printf("Is parcaciklari (%d):\n", cfg->thread_count);
    for (int i = 0; i < cfg->thread_count; i++) {
        const ThreadConfig *t = &cfg->threads[i];
        char flow[128];
        if (t->role == THREAD_ROLE_PRODUCER) {
            snprintf(flow, sizeof(flow), "%s>%s", t->name, t->target_buffer);
        } else if (t->role == THREAD_ROLE_CONSUMER) {
            snprintf(flow, sizeof(flow), "%s>%s", t->source_buffer, t->name);
        } else {
            snprintf(flow, sizeof(flow), "%s>%s>%s",
                     t->source_buffer, t->name, t->target_buffer);
        }
        printf("  %-6s %-11s akis=%-12s aralik=%d ms\n",
               t->name, config_role_to_str(t->role), flow, t->interval_ms);
    }
    printf("--------------------------\n\n");
    fflush(stdout);
}
