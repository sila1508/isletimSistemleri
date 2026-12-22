#define _POSIX_C_SOURCE 200809L

#include "common/config_parser.h"
#include "common/deadlock_detector.h"
#include "common/exp3_deadlock.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * ============================================================================
 * Sakarya Üniversitesi - 2026-2027 Güz İşletim Sistemleri Dersi Projesi
 * Kişi 2 — Hafsa (Kilitlenme Tespiti ve Yapılandırma Ayrıştırıcısı)
 * Dosya: src/exp3_runner.c
 * Açıklama: Yapılandırma ayrıştırıcısı ve Deney 3 (Yapay Kilitlenme Senaryosu)
 *           için bağımsız komut satırı çalıştırıcısı.
 *           (Muharrem'in ana src/main.c dosyasıyla çakışmaması için ayrı tutulur.)
 * ============================================================================
 */

static void print_usage(const char *prog) {
    printf("Kullanim:\n");
    printf("  %s --parse <dosya.cfg>             Yapilandirma dosyasini ayristir ve dogrula\n", prog);
    printf("  %s --exp3 [dosya.cfg]              Deney 3 yapay kilitlenme senaryosunu calistir\n", prog);
    printf("  %s --exp3 <dosya.cfg> --full       Deney 3'u t:N suresi boyunca gozlemle\n", prog);
    printf("  %s --log <rapor.log> ...           Kilitlenme rapor dosyasini belirle\n", prog);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        print_usage(argv[0]);
        return 1;
    }

    bool mode_parse = false;
    bool mode_exp3 = false;
    bool full_duration = false;
    const char *cfg_path = "configs/exp3_deadlock.cfg";
    const char *log_path = "logs/exp3_deadlock.log";

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--parse") == 0) {
            mode_parse = true;
            if (i + 1 < argc && argv[i + 1][0] != '-') {
                cfg_path = argv[++i];
            }
        } else if (strcmp(argv[i], "--exp3") == 0) {
            mode_exp3 = true;
            if (i + 1 < argc && argv[i + 1][0] != '-') {
                cfg_path = argv[++i];
            }
        } else if (strcmp(argv[i], "--full") == 0) {
            full_duration = true;
        } else if (strcmp(argv[i], "--log") == 0 && i + 1 < argc) {
            log_path = argv[++i];
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_usage(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "Bilinmeyen arguman: %s\n", argv[i]);
            print_usage(argv[0]);
            return 1;
        }
    }

    if (!mode_parse && !mode_exp3) {
        print_usage(argv[0]);
        return 1;
    }

    SimConfig cfg;
    char err_buf[512];
    if (config_parse_file(cfg_path, &cfg, err_buf, sizeof(err_buf)) != 0) {
        log_event("CONFIG", "HATA", "Yapilandirma hatasi (%s): %s", cfg_path, err_buf);
        return 1;
    }

    log_event("CONFIG", "BASARILI", "Yapilandirma dogrulandi: %s", cfg_path);
    config_print_summary(&cfg);

    if (mode_exp3) {
        int observe_ms = full_duration ? (cfg.duration_sec * 1000) : 4000;
        DeadlockMetrics metrics;
        int rc = run_exp3_deadlock_scenario(&cfg, log_path, observe_ms, &metrics);
        fflush(stdout);
        fflush(stderr);
        /* Gerçek kilitlenmiş iş parçacıkları detach edildiğinden temiz çıkış */
        exit(rc == 0 ? 0 : 1);
    }

    return 0;
}
