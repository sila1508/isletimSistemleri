#ifndef EXP3_DEADLOCK_H
#define EXP3_DEADLOCK_H

#include "common/config_parser.h"
#include "common/deadlock_detector.h"

/*
 * Sakarya Universitesi - Isletim Sistemleri Projesi
 * Kisi 2 (Hafsa) - Deney 3: Zit Sirada Kilit Alma (Lab10 ThreadDemo1 yapisi)
 */

int run_exp3_deadlock_scenario(const SimConfig *cfg,
                               const char *report_log_path,
                               int observe_ms,
                               DeadlockMetrics *metrics_out);

#endif
