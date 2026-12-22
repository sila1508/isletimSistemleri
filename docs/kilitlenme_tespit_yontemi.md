# Kilitlenme Tespit Yöntemi ve Yapılandırma Ayrıştırma Tasarımı

> **Not:** Bu doküman, teknik raporun (`REPORT.pdf`) **Kişi 2 (Hafsa)** sorumluluğundaki *"Kilitlenme Tespit Yöntemi"* bölümü için hazırlanmıştır. Proje teslim kuralları gereği **kaynak kodu içermez**.

---

## 1. Kapsam ve Modüller Arası Entegrasyon

Çoklu iş parçacıklı üretici–tüketici ve zincirleme boru hattı sisteminde paylaşılan sınırlı tamponlara erişim karşılıklı dışlama kilitleriyle (mutex) yönetilir. Bu bölüm kapsamında iki temel bileşen geliştirilmiş ve çekirdek senkronizasyon katmanıyla (Kişi 1) doğrudan entegre edilmiştir:

1. **Yapılandırma Dosyası Ayrıştırıcısı:** Tampon boyutları (`A[22]`, `B[12]`), çalışma süresi (`t:20`, `t:60`), akış tanımları (`P1>A`, `A>C1`, `B>C3>A`) ve milisaniye cinsinden işlem aralıklarını (`P1:2`, `C1:2`) metin dosyasından okuyup doğrulayan modül.
2. **Kilitlenme (Deadlock) Tespit Modülü:** Çekirdek tampon katmanının ürettiği kilit bekleme, kilit alma ve kilit bırakma bildirimlerini geri çağırım (hook) arayüzü üzerinden dinleyerek döngüsel bekleme, bloke iş parçacıkları ve kaynak çekişmesi analizlerini gerçekleştiren modül.

---

## 2. Yapılandırma Dosyası Ayrıştırma ve Doğrulama

Ayrıştırıcı, yapılandırma dosyasındaki satır sırasından bağımsız çalışabilmek için iki geçişli bir tasarım kullanır:

1. **Birinci Geçiş (Normalizasyon ve Belirteçleme):** Yorum satırları temizlenir, ayırıcı karakterler etrafındaki gereksiz boşluklar giderilir; tampon tanımları, süre bilgisi, iş parçacığı aralıkları (ms) ve ham akış ifadeleri ayrıştırılır.
2. **İkinci Geçiş (Bağlama ve Kural Denetimi):** Akış ifadelerindeki tampon adları birinci geçişte okunan tampon listesiyle eşleştirilir ve iş parçacığı rolleri (*Üretici*, *Tüketici*, *Zincirleme*) belirlenir.

Uygulanan zorunlu doğrulama kuralları şunlardır:
- **En Az 3 İş Parçacığı Kuralı:** Sistemde toplam iş parçacığı sayısı 3'ten az ise yapılandırma açıklayıcı hata ile reddedilir.
- **Pozitif Değer Kontrolü:** Tüm tampon kapasiteleri, simülasyon süresi ve işlem aralıkları sıfırdan büyük tamsayı olmalıdır.
- **Referans Tutarlılığı:** Akış tanımlarında kullanılan tüm tamponlar dosyada açıkça tanımlanmış olmalıdır.

---

## 3. Kaynak Tahsis Grafiği (RAG) ve Bekleme Grafiği (WFG) Modeli

Kilitlenme tespiti, çalışma zamanında dinamik olarak güncellenen yönlü grafik modeline dayanır:

- **Kaynak Tahsis Grafiği (RAG):** $G_{\text{RAG}} = (T \cup R, E)$ yapısında $T$ etkin iş parçacıklarını, $R$ ise paylaşılan tampon kilitlerini temsil eder. Bir iş parçacığı kilit talep ettiğinde $T_i \to R_k$ **istek kenarı** eklenir; kilit edinildiğinde bu kenar $R_k \to T_i$ **tahsis kenarına** dönüşür; kilit bırakıldığında tahsis kenarı kaldırılır.
- **Bekleme Grafiği (WFG):** Her tampon kilidi tek örnekli (single-instance) bir kaynak olduğundan RAG doğrudan yalnızca iş parçacıklarından oluşan $G_{\text{WFG}} = (T, E_W)$ grafiğine indirgenir:

$$ (T_i, T_j) \in E_W \iff \exists R_k \in R : (T_i \to R_k) \in E \ \land \ (R_k \to T_j) \in E $$

Tek örnekli kaynaklarda $G_{\text{WFG}}$ içinde yönlü bir çevrimin bulunması, kilitlenme (deadlock) için **gerek ve yeter koşuldur**. Grafik yapısı tek bir iç kilitle korunur ve bu kilit tutulurken harici kilit çağrısı yapılmadığından tespit modülünün kendisi kilitlenmeye neden olmaz. Ayrıca kilit serbest bırakma bildiriminin yeni sahiplik bildiriminden sonra gelmesi ihtimaline karşı, serbest bırakma işlemi yalnızca mevcut sahip ilgili iş parçacığıyla eşleşiyorsa uygulanır.

```mermaid
graph LR
    subgraph RAG ["Deney 3 Anlık Kaynak Tahsis Grafiği"]
        C1((C1)) -- "İstek (Bekliyor)" --> A[Tampon A Kilidi]
        A == "Tahsis (Sahibi)" ==> C2((C2))
        C2 -- "İstek (Bekliyor)" --> B[Tampon B Kilidi]
        B == "Tahsis (Sahibi)" ==> C1
        P1((P1)) -- "İstek (Çekişme)" --> A
    end
```

---

## 4. Gerçek Zamanlı Analiz Algoritmaları

Bağımsız bir arka plan izleyici iş parçacığı (monitor thread), yapılandırılabilir sabit aralıklarla (ör. 250 ms) grafik durumunu denetler ve üç ayrı analiz yürütür:

### 4.1. Döngüsel Bekleme (Circular Wait) Tespiti
Bekleme Grafiği üzerinde **üç renkli Derinlik Öncelikli Arama (DFS)** uygulanır (*Beyaz*: ziyaret edilmemiş, *Gri*: aktif arama yığınında, *Siyah*: çevrimsiz olarak tamamlanmış). Yürüyüş sırasında *Gri* bir düğüme tekrar ulaşılması döngüsel beklemeyi kanıtlar ve çevrime katılan tüm iş parçacıkları ile beklenen tampon kilitleri sıralı zincir biçiminde çıkarılır. Her iş parçacığının en fazla bir çıkış kenarı olduğundan algoritmanın zaman ve bellek karmaşıklığı $O(|T|)$ düzeyindedir. Çevrim içermeyen doğrusal beklemelerde ($T_1 \to T_2 \to T_3$) yanlış pozitif üretilmez.

### 4.2. Bloke Olmuş İş Parçacıkları Tespiti
Her kilit beklemesinin başlangıcında monotonik saat ile zaman damgası alınır. Bekleme süresi belirlenen eşik süresini ($t_{\text{eşik}}$) aştığında iş parçacığı bloke olarak işaretlenir; beklediği tampon, kilidi tutan iş parçacığı ve geçen süre milisaniye cinsinden raporlanır.

### 4.3. Kaynak Çekişmesi (Resource Contention) Analizi
Bir tampon kilidi başka bir iş parçacığı tarafından tutulurken yeni bir istek geldiğinde çekişme sayacı ve anlık bekleyen kuyruğu artırılır. Kaynak bazlı çekişme oranı:

$$ \text{Çekişme Oranı} = \frac{\text{Çekişmeli İstek Sayısı}}{\text{Başarılı Kilit Alma + Anlık Bekleyen Sayısı}} $$

Aynı anda 2 veya daha fazla iş parçacığının beklemesi, çekişme oranının eşiği (%30) aşması veya maksimum bekleme süresinin eşik değerin yarısını geçmesi hâlinde ilgili tampon için yüksek çekişme uyarısı üretilir ve performans özet tablosuna yansıtılır.

---

## 5. Çıktı, Loglama ve Deney 3 Doğrulaması

Tespit edilen tüm olaylar zaman damgalı standart formatta terminale basılır ve eş zamanlı olarak temiz metin biçiminde log dosyasına kaydedilir. Kilitlenme anında uyarı çerçevesi içinde **WFG bekleme çevrimi** ve **RAG tahsis/istek kenarları** açıkça gösterilir; deney sonunda toplam kontrol sayısı, kilitlenme sıklığı, bloke olma süresi, ortalama/maksimum bekleme süresi ve tampon bazlı çekişme tablosu özetlenir.

**Deney 3 (Yapay Kilitlenme — Zıt Sırada Kilit Alma)** senaryosu, çekirdek tampon modülündeki çift kilitli aktarım mekanizması kullanılarak kurgulanmıştır:
- `C1` iş parçacığı kilitleri **düz sırada** (`Tampon B -> Tampon A`),
- `C2` iş parçacığı kilitleri **zıt sırada** (`Tampon A -> Tampon B`) alarak deterministik döngüsel bekleme oluşturur.
- `P1` üretici iş parçacığı ise `Tampon A` üzerinde veri üretmeye çalışarak aynı kaynakta 2 eş zamanlı bekleyen (`C1` ve `P1`) ve ek bloklanma yaratır.

### Doğrulama Özeti

| Test / Senaryo | Beklenen Davranış | Sonuç |
| :--- | :--- | :--- |
| Geçerli ve zincirleme yapılandırma (`B>C3>A`) | Hatasız ayrıştırma, ms aralık eşleme | Doğrulandı |
| 2 iş parçacıklı geçersiz yapılandırma | En az 3 iş parçacığı kuralı hatası | Doğrulandı |
| Doğrusal bekleme (`T1 -> T2 -> T3`) | Yanlış pozitif olmamalı | Doğrulandı (0 yanlış pozitif) |
| 2'li ve 3'lü döngüsel bekleme | Tam çevrim zinciri tespiti | Doğrulandı |
| Deney 3 (Sıla'nın tampon + Hafsa'nın tespitçisi) | Gerçek deadlock + 3 bloke + Tampon A çekişmesi | Doğrulandı |
