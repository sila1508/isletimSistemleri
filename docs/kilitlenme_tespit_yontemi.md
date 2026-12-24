# Kilitlenme Tespit Yöntemi ve Yapılandırma Ayrıştırma

> Bu bölüm teknik raporun (`REPORT.pdf`) Kişi 2 (Hafsa) kısmı için hazırlanmıştır ve kaynak kodu içermez.

## 1. Yapılandırma Dosyası Ayrıştırıcısı

Deney parametrelerini kod değiştirmeden verebilmek için metin tabanlı bir ayrıştırıcı yazılmıştır. Dosya iki geçişte okunur:

1. İlk geçişte yorumlar temizlenir; tampon boyutları (`A[22]`, `B[12]`), simülasyon süresi (`t:20`, `t:60`), iş parçacığı aralıkları (`P1:2`, `C1:2`) ve ham akış ifadeleri (`P1>A`, `A>C1`, `B>C3>A`) ayrılır.
2. İkinci geçişte akışlardaki tampon adları tanımlı tamponlarla eşleştirilir ve iş parçacıklarının rolleri (üretici, tüketici, zincirleme) belirlenir. Bu sayede satır sırasına bağımlılık kalmaz.

Doğrulama aşamasında en az 3 iş parçacığı bulunması, tampon kapasitelerinin, sürenin ve aralıkların pozitif olması ile akışlarda yalnızca tanımlı tamponların kullanılması zorunlu tutulur.

## 2. Kilitlenme Tespit Modeli (WFG ve Tahsis Matrisi)

Kilitlenme tespiti, çekirdek tampon modülündeki kilit bekleme, kilit alma ve kilit bırakma olaylarını geri çağırım (hook) üzerinden dinleyerek çalışır. Grafik verileri kritik bölge kilidiyle korunur ve bu kilit tutulurken harici kilit çağrısı yapılmaz.

Sistemin anlık durumu iki tamamlayıcı yapıyla izlenir:
- **Kaynak Tahsis / Bekleme Grafiği (RAG / WFG):** Bir iş parçacığı bir tampon kilidini istediğinde istek kenarı ($T_i \to R_k$), kilidi aldığında tahsis kenarı ($R_k \to T_i$) kaydedilir. $T_i$ iş parçacığı $T_j$'nin tuttuğu bir kilidi bekliyorsa Bekleme Grafiği'nde $T_i \to T_j$ kenarı oluşur.
- **Tahsis ve İstek Matrisleri (Lab 11 yaklaşımı):** Her iş parçacığı ve tampon için tahsis (`alloc`), istek (`request`) ve boşta kaynak (`avail`) dizileri tutulur.

## 3. Tespit Algoritmaları

Arka planda çalışan izleyici iş parçacığı sabit aralıklarla üç kontrol yürütür:

1. **Döngüsel Bekleme (Circular Wait) ve Güvensiz Durum:** Bekleme Grafiği üzerinde üç durumlu derinlik öncelikli arama (DFS) ile yönlü çevrim aranır ve çevrime giren iş parçacıkları sırayla çıkarılır. Eş zamanlı olarak `work` ve `visited` dizileriyle tüm iş parçacıklarının tamamlanıp tamamlanamayacağı kontrol edilerek sistemin güvenli veya güvensiz durumda olduğu doğrulanır. Doğrusal beklemelerde ($T_1 \to T_2 \to T_3$) yanlış pozitif üretilmez.
2. **Bloke Olmuş İş Parçacıkları:** Her bekleme başlangıcında zaman damgası tutulur. Bekleme süresi belirlenen eşik süresini aştığında ilgili iş parçacığı, beklediği tampon ve kilidi tutan iş parçacığı loglanır.
3. **Kaynak Çekişmesi (Resource Contention):** Kilit başka bir iş parçacığında iken gelen her istek çekişme sayacını ve anlık bekleyen kuyruğunu artırır. Aynı tamponda birden fazla bekleyen birikmesi veya çekişme oranının eşiği aşması durumunda kaynak yüksek çekişmeli olarak raporlanır.

## 4. Deney 3: Zıt Sırada Kilit Alma Senaryosu

Lab 10'daki çift kilitli kilitlenme yapısına paralel olarak Deney 3'te iki zincirleme iş parçacığı iki tamponun kilitlerini zıt sırada (`C1`: önce `B` sonra `A`, `C2`: önce `A` sonra `B`) alır. Üçüncü iş parçacığı (`P1`) ise `A` tamponuna üretim yapmaya çalışarak aynı kaynak üzerinde birden fazla bekleyen ve ek bloklanma oluşturur.

Deney çalıştırıldığında izleyici iş parçacığı `C1 --(Tampon A)--> C2 --(Tampon B)--> C1` döngüsel beklemesini, sistemin güvensiz duruma geçtiğini, eşiği aşan 3 bloke iş parçacığını ve `Tampon A` üzerindeki yüksek çekişmeyi tespit edip hem terminale hem de log dosyasına yazdırır.

| Kontrol | Beklenen | Gözlenen |
| :--- | :--- | :--- |
| Geçerli / zincirleme yapılandırma (`B>C3>A`) | Hatasız ayrıştırma | Doğrulandı |
| 2 iş parçacıklı yapılandırma | Kural ihlali hatası | Doğrulandı |
| Doğrusal bekleme (`T1 -> T2 -> T3`) | Kilitlenme yok (güvenli) | Doğrulandı |
| 2'li ve 3'lü döngüsel bekleme | Çevrim tespiti (güvensiz) | Doğrulandı |
| Deney 3 (zıt sırada kilit alma) | Deadlock + 3 bloke + çekişme | Doğrulandı |
