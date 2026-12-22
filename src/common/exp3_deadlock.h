#ifndef EXP3_DEADLOCK_H
#define EXP3_DEADLOCK_H

#include "common/config_parser.h"
#include "common/deadlock_detector.h"

/*
 * ============================================================================
 * Sakarya Üniversitesi - 2026-2027 Güz İşletim Sistemleri Dersi Projesi
 * Kişi 2 — Hafsa (Kilitlenme Tespiti ve Yapılandırma Ayrıştırıcısı)
 * Dosya: src/common/exp3_deadlock.h
 * Açıklama: Deney 3 — Yapay Kilitlenme Senaryosu (Zıt Sırada Kilit Alma).
 *           Sıla'nın (Kişi 1) gerçek BoundedBuffer, producer_thread,
 *           consumer_thread ve buffer_transfer(hold_both_locks=true,
 *           reverse_lock_order=false/true) mekanizmalarını kullanarak
 *           gerçek POSIX kilitlenmesi oluşturur ve Kilitlenme Tespit Modülü
 *           ile yakalayıp raporlar.
 * ============================================================================
 */

/*
 * Deney 3 yapay kilitlenme senaryosunu çalıştırır.
 *
 * @param cfg             Ayrıştırılmış yapılandırma (en az 2 tampon, 3 iş parçacığı).
 * @param report_log_path Kilitlenme özet raporunun yazılacağı dosya yolu (NULL olabilir).
 * @param observe_ms      Kilitlenme tespiti sonrası gözlem süresi (ms); <= 0 ise varsayılan kullanılır.
 * @param metrics_out     Deney sonunda elde edilen kilitlenme/çekişme metrikleri (NULL olabilir).
 * @return 0 kilitlenme başarıyla oluşturuldu ve tespit edildi, -1 hata.
 */
int run_exp3_deadlock_scenario(const SimConfig *cfg,
                               const char *report_log_path,
                               int observe_ms,
                               DeadlockMetrics *metrics_out);

#endif /* EXP3_DEADLOCK_H */
