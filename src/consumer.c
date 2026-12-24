#define _POSIX_C_SOURCE 200809L

#include "common/utils.h"

#include <stdio.h>

/*
 * ============================================================================
 * Sakarya Üniversitesi - 2026-2027 Güz İşletim Sistemleri Dersi Projesi
 * Kişi 1 (Çekirdek Senkronizasyon ve Tampon Modülü)
 * Dosya: src/consumer.c
 * Açıklama: Lab07 (tuketici sınıfı) ve Lab10 (ThreadDemo1 çift kilit sırası)
 *           yapılarına uygun tüketici iş parçacığı rutini.
 *           - Tekli tüketim (ör. A>C1): buffer_get() ile tampondan alır ve işler.
 *           - Zincirleme akış (ör. B>C3>A): Kaynak tampondan alıp işler,
 *             hedef tampona yeni öğe olarak yazar.
 * ============================================================================
 */

/*
 * Tüketici iş parçacığı ana fonksiyonu.
 * Parametre olarak ConsumerArgs* alır.
 */
void *consumer_thread(void *arg) {
    ConsumerArgs *c = (ConsumerArgs *)arg;
    if (!c || !c->source_buffer || !c->running) {
        return NULL;
    }

    if (c->target_buffer) {
        log_event(c->name, "BASLADI", "Zincir: %s -> %s -> %s, Aralik: %d ms%s",
                  c->source_buffer->name, c->name, c->target_buffer->name,
                  c->interval_ms,
                  c->hold_both_locks
                      ? (c->reverse_lock_order ? " [Cift Kilit: Ters Sira]" : " [Cift Kilit: Duz Sira]")
                      : "");
    } else {
        log_event(c->name, "BASLADI", "Kaynak tampon: %s, Aralik: %d ms",
                  c->source_buffer->name, c->interval_ms);
    }

    while (*(c->running)) {
        if (c->target_buffer) {
            /* Zincirleme akış: source_buffer -> işleme -> target_buffer */
            if (!buffer_transfer(c->source_buffer,
                                 c->target_buffer,
                                 c->name,
                                 c->interval_ms,
                                 c->hold_both_locks,
                                 c->reverse_lock_order,
                                 &c->metrics)) {
                if (!*(c->running) || c->source_buffer->shutdown || c->target_buffer->shutdown) {
                    break;
                }
            }
        } else {
            /* Tekli tüketim (kubDelik.get karşılığı): oku, sil ve işle */
            BufferItem item;
            if (!buffer_get(c->source_buffer, &item, c->name, &c->metrics)) {
                break;
            }

            /* Hesaplama süresini simüle et */
            sleep_ms(c->interval_ms);
        }
    }

    double avg_wait = c->metrics.wait_count > 0
        ? (c->metrics.total_wait_ms / (double)c->metrics.wait_count)
        : 0.0;

    log_event(c->name, "BITTI",
              "Tuketilen: %llu, Uretilen: %llu, Ort.Bekleme: %.2f ms, Toplam Bloke: %.2f ms",
              (unsigned long long)c->metrics.items_consumed,
              (unsigned long long)c->metrics.items_produced,
              avg_wait,
              c->metrics.total_blocked_ms);

    return NULL;
}
