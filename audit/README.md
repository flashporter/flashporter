# FlashPorter audit

19 Aralık 2026'da baştan yazıldı: 62 dosya 13 belgeye indi. Silinen raporlar git geçmişindedir:
`git show 9fc4ba8:audit/<eski yol>`; listesi `git ls-tree -r --name-only 9fc4ba8 audit`.

| Soru | Belge |
| --- | --- |
| Ne açık? Bilinen hatalar ve eksikler neler? | [OPEN_WORK.md](OPEN_WORK.md) |
| Bu fikir daha önce denendi mi? Bu davranış hata mı, bilerek mi? | [DENENENLER.md](DENENENLER.md) |
| `runtime.log` nasıl okunur, sayılar nerede yanıltır? | [RUNTIME_LOG.md](RUNTIME_LOG.md) |
| Sıradaki oyun ne olabilir, önündeki engel ne? | [OYUN_ADAYLARI.md](OYUN_ADAYLARI.md) |
| Başımıza gelmiş hatalar ve çözümleri | [Port rehberi](../docs/PORTING_GUIDE.md) bölüm 8 |

## Yapılmamış büyük işler (`plans/`)

| Plan | Durum |
| --- | --- |
| [AS2 / AVM1](plans/AVM1.md) | Motor çalışıyor; hız hedefi ve ilk oyun açık |
| [Flashpoint Hall of Fame](plans/HALL_OF_FAME.md) | 516 oyunluk liste; her oyunun oynanış, alt ekran ve 3D bölümü oyun çevrilip oynandıktan sonra yazılır |
| [Online: HTTP, skor tablosu](plans/ONLINE.md) | Başlanmadı |
| [Stage3D ve Starling](plans/STAGE3D.md) | Stage3D çalışıyor (28/28 Away3D Azahar'da); PICA200 görsel doğruluk ve 5 demo 60 FPS açık |
| [Başka konsollar](plans/PLATFORMS.md) | Yalnız inceleme |
| [Ses spektrumu](plans/AUDIO_SPECTRUM.md) | Tasarım hazır, kod yok |
| [Telemetri](plans/TELEMETRY.md), [PHP arka ucu](plans/TELEMETRY_PHP.md), [başarımlar](plans/ACHIEVEMENTS.md) | Tasarım hazır, kod yok |

## Kurallar

1. **Yeni rapor dosyası açılmaz.** Bulgu OPEN_WORK'e, deneme DENENENLER'e tek satır olarak girer. Yalnız henüz yapılmamış
   büyük bir işin tasarımı `plans/` altında kendi dosyasını alır.
2. Bir bulgu yazılmadan önce çalıştırılır ya da kodda görülür; nasıl görüldüğü yazılır.
3. İş bitince satırı **silinir**, "kapandı" diye işaretlenmez. Plan bitince dosyası silinir. Geçmiş git'tedir.
4. Başka bir dosyaya satır numarasıyla gönderme yapılmaz; başlık, hata numarası ya da işlev adı yazılır.

`tools/tests/test_audit_index.py` dizinde olmayan dosyayı, kırık bağlantıyı ve satır numarasını yakalar.
