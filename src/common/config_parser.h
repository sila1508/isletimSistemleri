#ifndef CONFIG_PARSER_H
#define CONFIG_PARSER_H

#include "common/utils.h"

#include <stdbool.h>
#include <stddef.h>

/*
 * ============================================================================
 * Sakarya Üniversitesi - 2026-2027 Güz İşletim Sistemleri Dersi Projesi
 * Kişi 2 — Hafsa (Kilitlenme Tespiti ve Yapılandırma Ayrıştırıcısı)
 * Dosya: src/common/config_parser.h
 * Açıklama: Yapılandırma dosyası ayrıştırıcı (Config Parser) tanımları.
 *           Desteklenen formatlar:
 *             - Tampon tanımları:          A[22], B[12]
 *             - Simülasyon süresi (sn):    t:20, t:60
 *             - Üretici akışı:             P1>A
 *             - Tüketici akışı:            A>C1
 *             - Zincirleme boru hattı:     B>C3>A
 *             - İş parçacığı aralığı (ms): P1:2, C1:2, C3:5
 *             - Deney 3 / izleyici ayarı:  deadlock:1, check_ms:300, block_ms:1000
 *           Zorunlu kural: En az 3 iş parçacığı tanımlı olmalıdır.
 * ============================================================================
 */

#define CONFIG_MAX_THREADS 64
#define CONFIG_MIN_THREADS 3 /* Proje kuralı: en az 3 iş parçacığı */

/* İş parçacığı rol türleri */
typedef enum {
    THREAD_ROLE_UNKNOWN = 0,
    THREAD_ROLE_PRODUCER,   /* Yalnızca tampona veri üretir (ör. P1>A) */
    THREAD_ROLE_CONSUMER,   /* Yalnızca tampondan veri tüketir (ör. A>C1) */
    THREAD_ROLE_CHAINED     /* Kaynak tampondan tüketip hedefe üretir (ör. B>C3>A) */
} ThreadRole;

/* Sınırlı tampon yapılandırma kaydı */
typedef struct {
    char name[MAX_BUFFER_NAME]; /* Tampon adı (ör. "A", "B") */
    int capacity;               /* Tampon kapasitesi (ör. 22, 12) */
} BufferConfig;

/* İş parçacığı yapılandırma kaydı (ProducerArgs / ConsumerArgs ile birebir uyumlu) */
typedef struct {
    char name[MAX_THREAD_NAME];         /* İş parçacığı adı (ör. "P1", "C1", "C3") */
    ThreadRole role;                    /* Üretici / Tüketici / Zincirleme */
    char source_buffer[MAX_BUFFER_NAME];/* Okuma yapılan tampon (Tüketici / Zincirleme) */
    char target_buffer[MAX_BUFFER_NAME];/* Yazma yapılan tampon (Üretici / Zincirleme) */
    int interval_ms;                    /* Üretim/tüketim aralığı (ms, ör. P1:2 -> 2 ms) */
    bool has_flow;                      /* Akış kuralı tanımlı mı? */
    bool has_interval;                  /* Aralık değeri tanımlı mı? */
} ThreadConfig;

/* Ayrıştırılmış tüm simülasyon yapılandırması */
typedef struct {
    BufferConfig buffers[MAX_BUFFERS];
    int buffer_count;

    ThreadConfig threads[CONFIG_MAX_THREADS];
    int thread_count;

    int duration_sec;           /* Simülasyon süresi (saniye, ör. t:20 veya t:60) */
    bool deadlock_mode;         /* Deney 3 yapay kilitlenme modu (deadlock:1) */
    int check_interval_ms;      /* Kilitlenme izleyici kontrol periyodu (ms) */
    int blocked_threshold_ms;   /* Bloke iş parçacığı eşik süresi (ms) */
} SimConfig;

/* Yapılandırma yapısını varsayılan değerlerle ilklendirir. */
void config_init(SimConfig *cfg);

/* Yapılandırma dosyasını okur, ayrıştırır ve proje kurallarına göre doğrular. */
int config_parse_file(const char *filepath, SimConfig *cfg,
                      char *err_buf, size_t err_buf_size);

/* Bellek içi metinden yapılandırma ayrıştırır ve doğrular (birim testleri için). */
int config_parse_string(const char *content, SimConfig *cfg,
                        char *err_buf, size_t err_buf_size);

/* Ayrıştırılmış yapılandırmayı tüm kurallara (en az 3 iş parçacığı vb.) göre doğrular. */
int config_validate(const SimConfig *cfg, char *err_buf, size_t err_buf_size);

/* İsimle tampon indeksini bulur; bulunamazsa -1 döndürür. */
int config_find_buffer(const SimConfig *cfg, const char *name);

/* İsimle iş parçacığı indeksini bulur; bulunamazsa -1 döndürür. */
int config_find_thread(const SimConfig *cfg, const char *name);

/* İş parçacığı rolünü Türkçe metne çevirir. */
const char *config_role_to_str(ThreadRole role);

/* Ayrıştırılan yapılandırma özetini okunaklı tablo biçiminde yazdırır. */
void config_print_summary(const SimConfig *cfg);

#endif /* CONFIG_PARSER_H */
