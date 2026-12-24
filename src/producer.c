#define _POSIX_C_SOURCE 200809L

#include "common/utils.h"

#include <stdio.h>
#include <string.h>

/*
 * ============================================================================
 * Sakarya Üniversitesi - 2026-2027 Güz İşletim Sistemleri Dersi Projesi
 * Kişi 1 (Çekirdek Senkronizasyon ve Tampon Modülü)
 * Dosya: src/producer.c
 * Açıklama: Lab07 (uretici sınıfı) yapısına uygun üretici iş parçacığı rutini.
 *           Belirtilen aralıklarla tamsayı üretir ve buffer_put() üzerinden
 *           paylaşılan sınırlı tampona ekler.
 * ============================================================================
 */

/*
 * Üretici iş parçacığı ana fonksiyonu.
 * Parametre olarak ProducerArgs* alır.
 */
void *producer_thread(void *arg) {
    ProducerArgs *p = (ProducerArgs *)arg;
    if (!p || !p->target_buffer || !p->running) {
        return NULL;
    }

    log_event(p->name, "BASLADI", "Hedef tampon: %s, Aralik: %d ms",
              p->target_buffer->name, p->interval_ms);

    while (*(p->running)) {
        /* Üretim aralığı kadar bekle (zamanlama simülasyonu) */
        sleep_ms(p->interval_ms);

        if (!*(p->running)) {
            break;
        }

        /* Yeni tamsayı öğesini hazırla */
        BufferItem item;
        item.value = next_item_value();
        snprintf(item.producer_name, MAX_THREAD_NAME, "%s", p->name);
        clock_gettime(CLOCK_MONOTONIC, &item.created_at);

        /* Hedef tampona (kubDelik.put karşılığı) güvenli şekilde ekle */
        if (!buffer_put(p->target_buffer, item, p->name, &p->metrics)) {
            break;
        }
    }

    double avg_wait = p->metrics.wait_count > 0
        ? (p->metrics.total_wait_ms / (double)p->metrics.wait_count)
        : 0.0;

    log_event(p->name, "BITTI",
              "Uretilen: %llu, Ort.Bekleme: %.2f ms, Toplam Bloke: %.2f ms",
              (unsigned long long)p->metrics.items_produced,
              avg_wait,
              p->metrics.total_blocked_ms);

    return NULL;
}
