#define _POSIX_C_SOURCE 200809L

#include "common/config_parser.h"
#include "common/deadlock_detector.h"
#include "common/exp3_deadlock.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * Sakarya Universitesi - Isletim Sistemleri Projesi
 * Kisi 2 (Hafsa) - Yapilandirma ve Deney 3 calistiricisi
 */

static void usage(const char *prog) {
    printf("Kullanim:\n");
    printf("  %s --parse <dosya.cfg>\n", prog);
    printf("  %s --exp3 [dosya.cfg] [--full] [--log <dosya.log>]\n", prog);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        usage(argv[0]);
        return 1;
    }

    bool do_parse = false, do_exp3 = false, full = false;
    const char *cfg_path = "configs/exp3_deadlock.cfg";
    const char *log_path = "logs/exp3_deadlock.log";

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--parse") == 0) {
            do_parse = true;
            if (i + 1 < argc && argv[i + 1][0] != '-') cfg_path = argv[++i];
        } else if (strcmp(argv[i], "--exp3") == 0) {
            do_exp3 = true;
            if (i + 1 < argc && argv[i + 1][0] != '-') cfg_path = argv[++i];
        } else if (strcmp(argv[i], "--full") == 0) {
            full = true;
        } else if (strcmp(argv[i], "--log") == 0 && i + 1 < argc) {
            log_path = argv[++i];
        } else {
            usage(argv[0]);
            return 1;
        }
    }

    SimConfig cfg;
    char err[256];
    if (config_parse_file(cfg_path, &cfg, err, sizeof(err)) != 0) {
        log_event("CONFIG", "HATA", "%s: %s", cfg_path, err);
        return 1;
    }

    config_print_summary(&cfg);

    if (do_exp3) {
        int ms = full ? (cfg.duration_sec * 1000) : 4000;
        int rc = run_exp3_deadlock_scenario(&cfg, log_path, ms, NULL);
        fflush(stdout);
        exit(rc == 0 ? 0 : 1);
    }

    return do_parse ? 0 : 1;
}
