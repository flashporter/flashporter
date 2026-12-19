# runtime.log'u doğru okumak

İstatistikleri `platform/flash/main_3ds.c` yazar; özetini `tools/runtime_log.py` çıkarır. Nasıl ölçüleceği: rehber bölüm 5.

| Alan | Anlamı |
| --- | --- |
| `flash fps` | Penceredeki Flash karesi / geçen süre. Oyunun hızı budur. |
| `screen fps` | Ekrana sunulan kare / geçen süre (oyun karesi çalışmasa da sunulur) |
| `game avg / max` | Oyunun kendi işi: `Flash_input` + `Flash_frame` |
| `render+upload` | Yalnız CPU ile çizim yolunda; GPU yolunda 0 |
| `gpu play` | Hazırlık + bekleme + çizim komutları + sunum |
| `wait` | Ekranı ve önceki karenin GPU işini bekleme; maliyet değildir |
| `render` | Çizim komutlarını yazma, doku yükleme, hedef değiştirme (CPU işi) |
| `target switches` | Karedeki çizim hedefi değişimi |
| `commands` | Son karenin komut sayısı, ortalama değil |
| `gc runs / last` | Toplama sayısı ve son toplamanın en uzun duruşu |

## Yanıltan dört şey

1. **Test betiğinde `flash fps` oyunun hızı değildir (PF-01).** Her ekran döngüsü bir oyun karesi çalıştırır: 24 fps'lik oyun
   "59.8 (of 24)" gösterir. Gerçek hız için betiğe `realtime 1` yazılır.
2. **`screen fps` 60, `flash fps` 30 normaldir (PF-02).** Oyun 30 karedir, ekran aynı sahneyi iki kez sunar.
3. **Yükleme kareleri ortalamayı bozar (PF-10).** Açılış ve bölüm geçişi pencereleri (300–3800 ms'lik tek kare) oyun içi hız
   sayılmaz. Aynı kareleri karşılaştır.
4. **Kare hızı düşünce Flixel oyunu yavaşlar (PF-11).** Flixel'in biriken süresi iki adımla sınırlı: 60 fps'lik bir oyun
   27 fps'te gerçek zamanın ~%86'sı, 20 fps'te ~%64'ü hızda akar [hesap]. "Yavaş çekim" şikâyeti bir fps sorunudur.
