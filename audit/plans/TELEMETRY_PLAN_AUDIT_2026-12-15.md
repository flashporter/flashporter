# FlashPorter telemetri planı denetimi

**Tarih:** 15 Aralık 2026
**Kapsam:** `flashporter` motoru (`platform/flash/main_3ds.c`, `platform/3ds/plays.c`, `platform/3ds/asynclog.*`, `tools/port.py`), oyun veri klasörleri ve `forge.store` (3DS mağazası + katalog).
**Hedef:** Oyun oturumlarını ve dağıtım sağlığını **yerel-first** toplamak; tek "Tanılama verilerini paylaş" anahtarıyla **vanilla PHP + SQL (SQLite/MySQL)** arka ucuna göndermek; panel **vanilla JS**.
**Durum:** Plan/denetim. Bu belge yazılırken **kod değiştirilmedi, sunucu kurulmadı, hiçbir veri toplanmadı**.
**Dil:** Türkçe (audit kuralı). Teknik adlar İngilizce.

> Satır numaraları ve dosya yolları 15 Aralık 2026 ağacına aittir. Ayrıntılı PHP uçları ve depolama için [vanilla PHP arka uç denetimi](TELEMETRY_PHP_BACKEND_AUDIT_2026-12-15.md) raporuna bakın.

---

## 0. Yönetici özeti

**Karar önerisi:** Telemetriyi oyun içinden internetten göndermek yerine **oyun SD karta yazar, `forge.store` toplar, gösterir ve kullanıcı izin verdiyse toplu olarak PHP ucuna gönderir.**

Bunun nedenleri:

1. Oyun motoru (`platform/3ds`) ağ yığını taşımıyor; ağ, TLS ve indirme kuyruğu zaten `forge.store` içinde (`network.c`, `http_cache.c`, `install.c`).
2. Oyun sırasında Wi-Fi/TLS açmak 3DS'te bellek ve kare süresi riski; store arka planda düşük öncelikle çalışabilir.
3. Oyun çökmeleri ve ani kapanmalar (HOME menüsünden kapatma, pil bitmesi) ancak **oturum başlangıcı + checkpoint** ile güvenilir biçimde yakalanır.
4. Toplanan veri miktarı küçük tutulursa (`session_start`, 60 saniyede bir `checkpoint`, `session_end`, `problem`) SD yazımı ve sunucu yükü önemsiz kalır.

**Ne toplanır (varsayılan paket):** oyun kimliği, oyun/motor sürümü, oturum süresi, FPS özeti (ortalama + düşük FPS sayısı), boş bellek en düşük değeri, çökme/hata türü, başarım kimliği (başarım raporunda), cihaz modeli (Old/New 3DS).

**Genişletilmiş tanılama paketi (tek anahtar):** `runtime.log`, `stderr.txt`, `crash.txt`, `problem.txt`, `play.txt` ve `plays/` içindeki `.sol` kayıt dosyaları. Bunlar gerçek 3DS hatalarını yeniden üretmek ve performansı ölçmek için en değerli verilerdir; ölçülen boyutlar küçüktür (aşağıda 2.6). Kullanıcı (15 Aralık 2026 kararı) ayrı ayrı gizlilik onayları istemiyor: **tek bir "Tanılama verilerini paylaş" anahtarı** vardır; ilk açılışta bir kez bilgilendirme gösterilir, varsayılan açıktır ve Ayarlar'dan kapatılabilir. Kapatılınca ne metrik ne log/play yüklenir.

**Hiçbir koşulda gönderilmez:** ekran görüntüsü, MAC/konsol kimliği, IP (uygulama verisinde), kullanıcı adı, `plays/` ve güncel loglar dışındaki oyun dosyaları. Log/play/save dosyaları metrik JSON partisine karışmaz; ayrı `upload.php` blob ucuna gider.

---

## 1. Mevcut durum ve kanıtlar

### 1.1 Oyun tarafında zaten olanlar

| Kaynak | Bugün ne yapıyor | Telemetri için değeri | Risk |
| --- | --- | --- | --- |
| `platform/flash/main_3ds.c` | `PORT_DATA_ROOT` altında `.sol`, `runtime.log`, `crash.txt`, `stderr.txt`, `autotest.txt` | Hız/memory satırları ve çökme kaydı hazır | Log ham ve kişisel olabilir; olduğu gibi yüklenmemeli |
| `runtime.log` | 600 karede bir hız satırı (kişi oynarken); `flash fps`, `screen fps`, `game avg/max ms`, `render+upload`, `gpu play`, `free KB`, `linear`, `lowest`, GC sayaçları | FPS/bellek özeti için doğrudan kaynak | 64 KB tampon, döngüsel/async; oyun metni içerebilir |
| `crash.txt` | Başlangıçta `FSFILE_SetSize(0)` ile sıfırlanır; çökmede PC/LR/SP/FAR/FSR + stack adresleri yazılır | Çökme türü ve adres özeti | **Her oyun açılışında önceki çökme silinir**; store açılmadan oyun tekrar açılırsa kayıt kaybolur |
| `plays/<n>/play.txt` | Kişi her oynadığında tuş/dokunma kaydı; son 5 oyun, 10 problemli oyun saklanır (`PLAYS_KEPT`, `PROBLEMS_KEPT`) | Yerel hata ayıklama | **Asla yüklenmemeli**: girdi kaydı + oyun kayıtları (`.sol`) içerir |
| `problem()` / `Plays_problem` | `crash`, `error`, `memory`, `stuck`, `marked` (L+R+SELECT) | Çökme/hata olayı | `marked` oyuncunun kendi işareti; telemetride ayrı tutulmalı |
| `apt_hook` | HOME/uyku sırasında `PlayLog_flush`, `AsyncLog_sync`, `NativeFile_settle`; süre `awayTicks` ile ölçülüyor | HOME/uyku süresini oturum süresinden çıkarmak | — |
| `START+SELECT` | Yaklaşık 1 saniye basılı tutunca temiz çıkış | `session_end` için güvenilir çıkış yolu | HOME'den zorla kapatma bu yolu atlar |
| `AsyncLog_*` | Ayrı iş parçacığında 64 KB tamponla SD yazımı; oyun döngüsünü bekletmiyor | Telemetri dosyası için yeniden kullanılabilir | Ayrı yazıcı; çökme anında `AsyncLog_crash` |
| `PORT_DATA_ROOT` | Varsayılan `sdmc:/3ds/<oyun>` (`port.json` `data_root` ile değiştirilebilir) | Oyun verisi zaten oyun başına ayrı | Store'un oyun veri kökünü bilmesi gerekmiyor; ortak klasör daha basit |

### 1.2 Store tarafında zaten olanlar

- `3ds/source/network.c`, `http_cache.c`: TLS/mbedTLS, curl, koşullu istekler, sınırlı yanıt.
- `catalog.c`, `catalog_sync.c`, `catalog_remote.c`: `forge-store/1` kataloğu; uygulama listesi, sürümler, kurulum planları.
- `install.c`: kurulum/indirme kuyruğu; hata ve aşama durumları.
- `scenes.c`, `panels.inc`: ana ekran, detay, indirmeler, ayarlar, GitHub okuyucu.
- `flashporter/make-catalog.py`: GitHub organizasyonundan katalog üretimi; başarım tanımları buraya eklenebilir.

**Mevcut açık:** Uzak katalog adresi `flashporter/forge.store`; bu depo henüz yok (önceki denetimde 404). Telemetri ucu katalogdan bağımsız olmalı; katalog gelmese de store açılmalı ve yerel veriyi göstermeli.

### 1.3 Bulgular

| ID | Önem | Bulgu | Kanıt / sonuç | Öneri |
| --- | --- | --- | --- | --- |
| TEL-01 | Yüksek | `plays/*/play.txt` tüm girdiyi, `.sol` dosyaları kayıtları içerir | `platform/3ds/plays.c`, `platform/3ds/plays.h` | Tek "Tanılama verilerini paylaş" anahtarı açıksa `plays/` paketi (play.txt + .sol + loglar) yüklenir; kapalıysa hiçbiri yüklenmez. Metrik partisine karışmaz |
| TEL-02 | Yüksek | `crash.txt` her oyun başlangıcında sıfırlanıyor | `crash_file_open()` `FSFILE_SetSize(0)` | Oyun açılışında önceki `crash.txt` boş değilse `plays/` klasörüne taşı veya store her açılışta okumayı garanti etmiyor; tanılama paketi `plays/` klasörünü de tarar |
| TEL-03 | Orta | `runtime.log` ve `stderr.txt` ham metin; oyun içi metin/iz içerebilir | `runtime.log` hız satırları + `Flash_game` çıktıları | Ham log yalnız **tanılama anahtarı** açıkken, gzip'li blob olarak yüklenir; metrik partisine girmez; 90 gün saklanır |
| TEL-04 | Orta | 3DS RTC saati yanlış olabilir | `As3_dateStart`, `osGetTime()` | Süreler monotonic tick ile; mutlak zamanı store yükleme zamanıyla damgalasın |
| TEL-05 | Orta | HOME/uyku süresi oyun süresine karışabilir | `apt_hook`, `awayTicks`, `PlayLog_away` | Oturum süresi yalnız oyunun çalıştığı kareler/aktif süre; `apt_hook` ile ayrılan süre çıkarılsın |
| TEL-06 | Orta | Oyun iş parçacığında SD yazımı kare düşürür | `platform/3ds/asynclog.h` yorumu (kart 12,6 s dondu örneği) | Telemetri için `AsyncLog` veya 60 s'de bir buffered yazım; kare başına yazım yok |
| TEL-07 | Orta | Otomatik testler (`autotest.txt`) gerçek oyuncu verisiyle karışır | `autotest` bayrağı `main_3ds.c` içinde | `autotest` çalışırken telemetri ve başarım yazımı kapalı; CI verisi istemciye gitmesin |
| TEL-08 | Orta | Oyun motorunda ağ yok; doğrudan yükleme ek maliyet | `platform/3ds` ağ çağrısı içermiyor | Yükleme yalnız store'da; oyun yalnız SD'ye yazsın |
| TEL-09 | Orta | Store'un kendi uzak kataloğu şu an 404 | `catalog_remote.c`, `store_update.c`, önceki denetim | Telemetri ucu ayrı yapılandırılsın; katalog/telemetri hataları UI'ı bloklamasın |
| TEL-10 | Orta | PHP tarafında eşzamanlı yazım bozulması | Yeni SQL deposu | PDO prepared statement + transaction; SQLite'ta WAL + busy_timeout; MySQL'de InnoDB; ayrıntı PHP raporunda |
| TEL-11 | Orta | Açık yazma ucu kötüye kullanılabilir | Yeni PHP uçları | Şema allowlist, gövde/boyut sınırı, IP hash ile hız sınırı; ayrıntı PHP raporunda |
| TEL-12 | Düşük | Anonim kimlik donanım kimliğine dönüşebilir | `osGetTime`, MAC vb. | Store rastgele 128-bit `install_id` üretsin; MAC/konsol ID asla kullanılmasın |
| TEL-13 | Düşük | Bellek darlığı (özellikle Old 3DS) | Store'da ~8 MB boş linear; oyunlarda ayrı heap | Telemetri tamponu oyunda ≤ 2 KB, store'da ≤ 64 KB olsun |
| TEL-14 | Düşük | Kullanıcı bilgisi olmadan veri toplanması | Yok | Tek anahtar, ilk açılışta bir kez bilgilendirme, **varsayılan açık**, Ayarlar'dan kapatılabilir; kapatınca store hiçbir şey yüklemez; oyunların yerel dosyaları SD'de kalır (store isterse temizler) |
| TEL-15 | Düşük | Silme/şeffaflık | Yok | Ayarlar'da "gönderilecek veriyi önizle" ve "yerel telemetriyi sil"; sunucuda saklama süresi belgesi |
| TEL-16 | Orta | Tanılama dosyaları (log + play + kayıt) JSON metrik partisine karışırsa boyut sınırları aşılır | Tek `ingest.php` 64 KB / 50 olay sınırına sığmaz | Ayrı `upload.php` blob ucu, tek tanılama anahtarı; ayrıntı 2.6 ve PHP raporu |
| TEL-17 | Orta | Store oyunun veri kökünü bilmiyor olabilir | `port.json` `data_root` varsayılanı `sdmc:/3ds/<name>`; katalogdaki `folder` 3DSX için `/3ds/<Title>/` ve farklı olabilir (`tools/port.py:57`) | Katalog üretimi `port.json`'dan `dataRoot` alanını ekler (yoksa `/3ds/<app id>/`); store oyunun `telemetry/`, `achievements.json`, `plays/` ve güncel loglarını bu klasörden okur. Ayrı ortak oyun klasörü yok |
| TEL-18 | Orta | Büyük log/play dosyası veya tekrar yükleme | Ölçüm: `runtime.log` 5–32 KB, `play.txt` 1–50 KB, `.sol` 0–11 KB (Azahar SD); daha uzun oturumlarda büyür | Gzip yükleme; sıkıştırılmış dosya ≤ 256 KB, açılmış ≤ 1 MB; dosya başına SHA-256 + boyut state'te; aynı dosya ikinci kez yüklenmez |
| TEL-19 | Orta | `plays/` yalnız son 5 oyunu tutar; güncel kök logları sonraki açılışta `plays/`e taşınır | `PLAYS_KEPT 5`, `PROBLEMS_KEPT 10`, `Plays_begin` | Store her açılışta hem güncel kökü hem `plays/` klasörünü tarar; kullanıcı oyunu tekrar açmadan önce yükleme fırsatı; kuyruk sınırı ayrı |
| TEL-20 | Orta | Tanılama blob'ları sunucuda büyür / sızabilir | Yeni `blobs` tablosu + disk | Install başına günlük kota (10 MB), toptan disk sınırı, 90 gün saklama, yalnız admin indirmesi, `data/` web'den kapalı |
| TEL-21 | Düşük | `play.txt` içinde oyunun build tarihi, `date`, `random`, `slider`, input ve state check satırları var | Örnek `play.txt` çıktısı | Metrik değil, tanılama; oyun metni yok ama oynanış deseni var; tek anahtar ve "son 5 oyun" saklama notu |

---

## 2. Tasarım

### 2.1 Veri akışı

```
FlashPorter oyunu (kendi PORT_DATA_ROOT klasörü, ör. /3ds/anodyne/)
  ├─ telemetry/<sid>.jsonl           oturum başına metrik (60 sn'de bir checkpoint)
  ├─ achievements.json               açılan başarımlar (başarım raporu)
  ├─ runtime.log, stderr.txt, crash.txt, problem.txt   (motor zaten yazar)
  └─ plays/<n>/                      play.txt, .sol, önceki oturumun logları
                │
forge.store (3DS)
  ├─ katalogdaki dataRoot ile oyun klasörlerini tarar (oyun başına)
  ├─ yerel Stats ekranında gösterir (ağ gerekmez)
  └─ tek anahtar açıksa: ingest.php (metrik) + upload.php (log/play/save blob)
                │
PHP + SQL (SQLite veya MySQL) + diskte blob'lar
  ├─ doğrular, hız sınırı, transaction ile tablolara yazar
  └─ admin panel (vanilla JS) → stats.php + blob.php
```

### 2.2 SD kart yerleşimi

**Oyunun kendi klasörü** (`PORT_DATA_ROOT`, katalogda `dataRoot`; varsayılan `sdmc:/3ds/<oyun>/`):

| Yol | Yazan | İçerik |
| --- | --- | --- |
| `telemetry/<sid>.jsonl` | Oyun | Oturum başına metrik dosyası (oturum başına tek dosya; append yok, çakışma yok). Store okur, yükledikten sonra siler |
| `achievements.json` | Oyun | Açılan başarımlar; ayrıntı başarım raporunda. Store yalnız okur |
| `runtime.log`, `stderr.txt`, `crash.txt`, `problem.txt` | Motor | Güncel/önceki oturumun tanılama dosyaları |
| `plays/<n>/` | Motor | `play.txt`, `.sol`, önceki loglar; son 5 oyun (`PLAYS_KEPT`) |
| `.sol` (kök) | Oyun | Kayıt dosyaları (motorun `SharedObject` yolu) |

**Store'un kendi klasörü** (`sdmc:/3ds/flashporter/`):

| Yol | Yazan | İçerik |
| --- | --- | --- |
| `telemetry-id` | Store | 32 hex rastgele `install_id`; donanım kimliği değil |
| `telemetry-state.json` | Store | Yüklenen dosyaların `path → {size, mtime, sha256}` kaydı, son yükleme, hata sayaçları |
| `telemetry-sent/` | Store | Son gönderilen metrik dosyalarının kısa geçmişi (isteğe bağlı, ≤ 100 KB) |
| `store-events.jsonl` | Store | Store'un kendi dağıtım olayları (`install_fail`, `download_fail`...) |
| `store-achievements.json` | Store | Store seviyesi başarımlar (`first_flash`, `five_games`...) |
| Store ayarları | Store | Tek "Tanılama verilerini paylaş" anahtarı (mevcut ayar dosyasında) |

**Neden oyun klasörü?** Oyun verisi zaten oyun başına ayrı bir kökte (`port.json` `data_root`); başarım, metrik ve oynatma kayıtları oyunun kendi verisidir. Store `dataRoot`'u katalogdan bilir (TEL-17); ek bir ortak klasör veya `/3ds/flashporter/achievements/...` gibi yapay bir yol yoktur. `/3ds/flashporter/` yalnız store'un kendi ayarları ve geçici kuyruğu içindir.

### 2.3 Olay biçimi (JSONL, `v=1`)

Her satır tek bir JSON nesnesi; yalnız ASCII kimlikler ve sayılar; oyun içi metin yok.

```json
{"v":1,"t":"session_start","game":"anodyne","gv":"latest","ev":"1.6.4","sid":"a1b2c3d4e5f60718","model":"n3ds"}
{"v":1,"t":"checkpoint","game":"anodyne","sid":"a1b2c3d4e5f60718","ms":60000,"frames":3598,"fps":59.7,"slow":2,"game_ms":4.2,"mem":8124,"lin":14200}
{"v":1,"t":"problem","game":"anodyne","sid":"a1b2c3d4e5f60718","kind":"memory","at_ms":182000}
{"v":1,"t":"achievement","game":"anodyne","sid":"a1b2c3d4e5f60718","id":"first_steps"}
{"v":1,"t":"session_end","game":"anodyne","sid":"a1b2c3d4e5f60718","ms":600000,"frames":35980,"fps":59.8,"slow":7,"game_ms":4.1,"mem":8124,"lin":13980,"exit":"user"}
```

Alanlar:

| Alan | Anlamı | Sınır |
| --- | --- | --- |
| `t` | Olay türü: `session_start`, `checkpoint`, `problem`, `achievement`, `session_end` | Enum |
| `game` | Katalog kimliği (`anodyne`, `canabalt`...) | `[a-z0-9_]{1,24}`, sunucu allowlist |
| `gv` | Oyun sürümü (`flashporter.lock` / release etiketi) | 1–24 karakter |
| `ev` | FlashPorter motoru sürümü | 1–24 karakter |
| `sid` | Oturum kimliği, rastgele 16 hex | 16 hex |
| `ms` | Aktif oyun süresi (HOME/uyku hariç), ms | 0–86 400 000 |
| `frames` | İşlenen oyun karesi | 0–2 000 000 |
| `fps` | Ortalama Flash FPS | 0–120 |
| `slow` | Eşiğin altındaki kare sayısı (ör. < 30 FPS) | 0–2 000 000 |
| `game_ms` | Ortalama oyun adımı ms | 0–1000 |
| `mem` / `lin` | En düşük boş heap / linear KB | 0–262 144 |
| `kind` | `problem()` türü: `crash`, `error`, `memory`, `stuck`, `marked` | Enum |
| `exit` | `user`, `home`, `crash`, `unknown` | Enum |

**Çökme yakalama:** `session_start` yazılır; `checkpoint`'ler periyodik. `session_end` gelmezse store bir sonraki açılışta bunu `exit:"crash"`/`unknown` olarak sayar. `crash.txt` varsa TEL-02'deki gibi önce kalıcı hale getirilir; `crash` olayı ayrıca `problem` olarak yazılır. Çökme işleyicisinde `stdio`/ayırma yapılmaz; mevcut `FSFILE_Write` tabanlı yol kullanılır.

**Otomatik testler:** `autotest.txt` varsa (`autotest` bayrağı) ne telemetri ne başarım yazılır. `FORGE_DEBUG`/test derlemeleri de sunucuya `test:1` göndermez; store telemetry/ tanılama dosyalarını test modunda yüklemez.

### 2.4 Store tarafı

1. **Yeni modül `telemetry.c` (öneri):** her uygulamanın `dataRoot` klasöründeki `telemetry/*.jsonl` dosyalarını ve tanılama dosyalarını tarar, satırları doğrular, `telemetry-id` ve `telemetry-state.json`'u yönetir. Ağ çağrısı yapmaz; yalnız dosya.
2. **`stats.c` / `Stats` ekranı:** yerel istatistikler: oyun başına toplam süre, oturum, son oynama, ortalama FPS, çökme sayısı, açılan başarımlar. Başlangıçta ağ gerekmez.
3. **Yükleyici:** mevcut `network.c`/`http_cache.c` altyapısıyla, yalnız tanılama anahtarı açıksa ve kuyruk boş değilse, düşük öncelikli iş olarak toplu POST (`ingest.php`) + blob yükleme (`upload.php`). Başarısızlıkta geri çekilme (5 dk → 30 dk → 2 sa) ve UI'da sessizlik. 2xx'ten sonra `sent/`'e taşı; 4xx'te geçersiz satırı karantinaya al, tüm kuyruğu kilitleme.
4. **Ayarlar:** tek anahtar **"Tanılama verilerini paylaş"** (ilk açılışta bilgilendirme, varsayılan açık), "Gönderilecek dosyaları göster" (ad + boyut), "Yerel kopyaları sil".
5. **Dağıtım telemetrisi (aynı uç):** store kendi olaylarını da yazar: `install_fail`, `download_fail`, `catalog_sync`, `update_check`, `store_crash`. Bunlar oyun telemetrisinden ayrı `source:"store"` ile gider; dağıtım sağlığı panelde görünür.

### 2.5 Gizlilik (sade)

- **Tek anahtar:** ilk açılışta bir kez "Tanılama verileri paylaşılsın mı?" bilgilendirmesi; varsayılan açık; Ayarlar'dan kapatılınca store hiçbir şey yüklemez (oyunların yerel dosyaları SD'de kalır; store isterse temizler).
- Metrik partisinde `plays/`, `.sol`, ham loglar, ekran görüntüsü, MAC/konsol kimliği, IP yoktur. Log/play/save dosyaları aynı anahtarla **ayrı blob ucundan** gider; metrik JSON'una karışmaz.
- `install_id` rastgele; donanım kimliği değil. Sunucu ham IP'yi veritabanına yazmaz; hız sınırı için tuzlu hash kullanır (hosting erişim logları ayrıca saklanabilir).
- Saklama: metrik olayları ve tanılama blob'ları **90 gün**; toplu istatistikler süresiz; başarım eşlemesi 180 gün. "Yerel kopyaları sil" kullanıcıya yeterlidir; sunucuda kişi eşlemesi yoktur.

### 2.6 Genişletilmiş tanılama: konsol logları ve oynatma kayıtları

Kullanıcı kararı (15 Aralık 2026): **console log ve play kayıtları da toplanacak.** Bu, gerçek 3DS'te yalnız oyuncunun görebildiği çökme, takılma ve FPS sorunlarını yeniden üretmenin tek yolu. `play.txt`, `tools/plays.py` ile birebir oynatılabildiği için hata raporu + tekrar oynatma kaydı aynı pakette gelir.

#### 2.6.1 Toplanacak dosyalar ve ölçülen boyutlar

Azahar SD'sindeki gerçek oyun klasörlerinden 15 Aralık 2026'da ölçüldü (`%APPDATA%/Azahar/sdmc/3ds/*`):

| Dosya | İçerik | Ölçülen | Hassasiyet | Öneri |
| --- | --- | --- | --- | --- |
| `runtime.log` | Açılış bilgisi, 600 karede bir hız/memory satırı, `PROBLEM`/`CRASH`, `marking`, `the game was left` | 5–32 KB (anodyne 27,6; fearless 31,7; canabalt 14,3) | Düşük–orta: oyun başlığı/sürümü, sayılar; AS3 hata metni oyun metni içerebilir | Tanılama anahtarı açıkken, gzip; 90 gün |
| `stderr.txt` | Yakalanmamış AS3 hatası, eksik dosya | 0–0,4 KB | Orta: hata metni | Tanılama anahtarı açıkken, gzip |
| `crash.txt` | `CRASH type ... pc/lr/sp/address/fsr` + stack adresleri | 0 KB (çökme yoksa) / küçük | Düşük | Tanılama anahtarı açıkken; TEL-02 kalıcılaştırma |
| `problem.txt` | `frame N: tür: açıklama` (`stuck`, `memory`, `crash`, `marked`...) | 0–0,2 KB | Düşük | Tanılama anahtarı açıkken |
| `play.txt` | `random`, `date`, `slider`, build tarihi, `check` hash'leri, `steps` (60 karelik tuş/dokunma akışı), `# end` | 1–50 KB (canabalt 0,9 KB; nayasquest 50,3 KB; snailiad 50 KB+) | **Orta–yüksek:** tüm girdi zaman çizelgesi, oynanış deseni; oyun metni yok | Tanılama anahtarı açıkken; gzip; 90 gün; son 5 oyun |
| `plays/<n>/*.sol` | SharedObject kayıtları | 0–11 KB (snailiad 9–11 KB; bazıları 0 KB) | **Yüksek:** oyuncu ilerlemesi, adlar, oyun içi metinler olabilir | Aynı `plays/` paketinde, tanılama anahtarı açıkken; gzip; 90 gün; önizlemede dosya adları gösterilir |
| `plays/<n>/runtime.log`, `stderr.txt`, `crash.txt`, `problem.txt` | Önceki oturumun logları (`Plays_begin` tarafından buraya taşınır) | üstteki aralıklarla | üstteki gibi | `plays/` taranırken loglarla birlikte alınır; güncel kökteki kopyayla tekilleştirilir |

**Ne olur? (maliyet/fayda)**

- **Disk/bandwidth:** Tipik bir oturumun tanılama paketi (runtime.log + stderr + crash/problem + play.txt) ham 20–80 KB; gzip ile 5–20 KB'a düşer. 1.000 oturum ≈ 5–20 MB; `.sol` dahil oturum başına +0–15 KB. PHP hostingde kota/disk açısından küçüktür; yine de install başına günlük kota (10 MB) ve toptan disk sınırı gerekir.
- **Gizlilik (sade):** Ayrı ayrı onay kutuları yok. Tek "Tanılama verilerini paylaş" anahtarı açıkken `plays/` paketi (play.txt + .sol + loglar) yüklenir; kapalıyken hiçbiri yüklenmez. İlk açılışta bir kez bilgilendirme gösterilir; "gönderilecek dosyaları göster" listesi vardır; sunucuda yalnız admin indirir; 90 gün sonra silinir.
- **Sunucu:** `ingest.php`'ye (64 KB JSON) sığmaz; ayrı `upload.php` blob ucu, gzip gövde, sıkıştırılmış ≤ 256 KB / açılmış ≤ 1 MB, install başına kota, `data/blobs/` altında hash'li adlar, metadata SQL `blobs` tablosunda. Ayrıntı PHP raporunda.
- **Store:** oyunun `dataRoot` klasörünü katalogdan bilir; hem güncel kökü hem `plays/` klasörünü tarar. Güncel kökteki `runtime.log`/`crash.txt` bir sonraki oyun açılışında `plays/`e taşınacağı için store açılışta ikisini birlikte tarar; aynı içerik hash ile tekilleştirilir.

#### 2.6.2 Kullanıcıya sunulan tek anahtar

Ayarlar → "Tanılama ve gizlilik" altında **tek anahtar**:

- **Tanılama verilerini paylaş** (varsayılan açık; ilk açılışta bir kez bilgilendirme): sayısal metrikler (`ingest.php`) + `runtime.log`, `stderr.txt`, `crash.txt`, `problem.txt`, `play.txt` ve `.sol` kayıtları (`upload.php`).
- Yanında "Gönderilecek dosyaları göster" (ad + boyut) ve "Yerel kopyaları sil" düğmeleri.
- Anahtar kapatılınca store hiçbir metrik veya blob yüklemez; açıkken tüm paket otomatik gider. Oyunlar yerel olarak yazmaya devam eder (küçük dosyalar; başarımlar zaten yerel çalışır).

#### 2.6.3 Blob paketi ve yükleme

- Store her dosyayı ayrı ayrı gzip'ler (`zlib`, store'da zaten bağlı) ve `upload.php`'ye `Content-Type: application/octet-stream` + `X-FP-*` başlıklarıyla gönderir:
  `X-FP-Install`, `X-FP-Game`, `X-FP-Session`, `X-FP-Kind` (`runtime|stderr|crash|problem|play|save`), `X-FP-Name`, `X-FP-Sha256`. (Ayrı `X-FP-Consent` başlığı yok; tek anahtar store tarafında.)
- Alternatif: oturum başına tek `.tar.gz` (manifest + dosyalar). İlk sürümde tek dosya yükleme daha basit ve hata toleranslı; yarım kalan oturumda diğer dosyalar yine gider.
- Aynı dosya ikinci kez yüklenmez: `telemetry-state.json` içinde `path → {size, mtime, sha256}`; `plays/` döngüsü 5 klasörle sınırlı olduğu için eski dosyalar kendiliğinden düşer. Metrik dosyası (`telemetry/<sid>.jsonl`) 2xx sonrası store tarafından silinir.
- Kuyruk sınırı: store yükleme sırasında bellekte en fazla 20 MB / 100 dosya; taşarsa en eski tanılama dosyası atlanır, metrikler önce gider.

#### 2.6.4 Sunucu tarafı özeti

- `data/blobs/YYYY/MM/<installHash>/<game>/<session>/<kind>.gz` + SQL `blobs` tablosu (id, install_id, oyun, oturum, tür, ad, boyut, sha256, yol, alınma zamanı). JSON index dosyası yok.
- Yükleme başına en fazla 256 KB sıkıştırılmış; açılmış boyut `gzdecode` ile 1 MB'ı geçerse reddedilir (gzip bombası).
- Install başına günlük kota: tüm blob'lar 10 MB; toplam disk %80 dolunca yeni blob kabul edilmez (503), metrikler etkilenmez.
- Admin panelde "Tanılama" listesi: oyun, oturum, tür, boyut, tarih; indirme yalnız `admin_key` ile (`blob.php?id=...`); tarayıcıda inline gösterilmez, `Content-Disposition: attachment`.
- 90 gün sonra tüm tanılama blob'ları `prune.php` ile silinir.

---

## 3. Uygulama aşamaları

| Aşama | İş | Kabul ölçütü |
| --- | --- | --- |
| **0 — Şema ve yerel okuyucu** | Bu raporun şeması; store'da `telemetry.c` + oyun klasörü (`telemetry/`, loglar, `plays/`) tarama; ağ yok | Elle konmuş örnek dosya Stats ekranında görünüyor; bozuk satır atlanıyor; SD kullanımı ≤ 100 KB |
| **1 — Motor yazıcısı** | `main_3ds.c`'de sayaçlar + `AsyncLog` ile `dataRoot/telemetry/<sid>.jsonl` yazımı; `autotest` muafiyeti; `session_start/checkpoint/session_end` | Anodyne/Canabalt Azahar'da 60 sn oynanınca 1 checkpoint + 1 session_end; FPS düşüşü yok (ölçüm); HOME/uyku süresi dahil değil |
| **2 — Yerel Stats** | Store'da oyun başına süre/FPS/çökme; Ayarlar'da izin + önizleme + silme | İzin kapalıyken hiçbir dosya yazılmıyor; açıkken yerel ekran doğru; silme çalışıyor |
| **2b — Tanılama toplayıcı** | Katalogda `dataRoot`; store `plays/` + güncel kök taraması; gzip; blob kuyruğu; tek anahtar + dosya listesi | `runtime.log` + `play.txt` + `.sol` gzip ile `upload.php`'ye gidiyor; aynı dosya ikinci kez gitmiyor; anahtar kapalıyken hiçbiri yüklenmiyor; `autotest` muaf |
| **3 — PHP uç + yükleyici** | `ingest.php`, `upload.php`, `health.php`, kuyruk, tekrar, `sent/`; PHP raporundaki güvenlik kontrolleri | Yerel PHP sunucusunda geçerli/geçersiz/iri gövde testleri; 2xx sonrası kuyruk boşalıyor; ağ yokken store çalışmaya devam ediyor |
| **4 — Panel + saklama** | `stats.php` + `blob.php` + vanilla JS panel; tanılama listesi/indirme; budama; dokümantasyon | Panelde oyun başına oturum/FPS/çökme + tanılama dosyaları; 90 gün metrik/blob budaması; admin anahtarı olmadan erişim yok |

### Test notları

- Motor tarafı: `tools/as2c/tests` ve `tools/all_games.py --jobs 1 check build` (motor değişikliği kuralı); en az bir oyunda `check` + Azahar; `autotest` sırasında `telemetry/` dosyası yazılmadığı doğrulanmalı.
- Store tarafı: bozuk/eksik JSONL, 0 bayt dosya, 512 KB üstü kuyruk, anahtar kapalı, `autotest` bayrağı; tanılama tarafında: `dataRoot` yok, `plays/` boş, 5'ten eski klasör, aynı dosya iki kez, gzip'li boyut 256 KB üstü.
- PHP: `php -l`, `php -S` ile uç testleri; Apache/Nginx'te `api/data` erişim reddi; `.htaccess` testi (PHP dahili sunucusu `.htaccess` okumaz); gzip bombası (açılmış > 1 MB) reddi; kota aşımı 429/503.
- Gerçek 3DS'te denenmeden "çalışıyor" denmez; Azahar sonucu ayrı raporlanır.

---

## 4. Açık sorular

1. Tek anahtar ilk açılışta gösterilsin mi? (Karar: varsayılan açık, ilk açılışta bir kez bilgilendirme; Ayarlar'dan kapatılabilir.)
2. Uç adresi ve barındırma: mevcut PHP hosting üzerinde `https://.../flashporter/api/` mi, ayrı alt alan adı mı?
3. Saklama süreleri (90/180 gün) ve panelin kimlere açık olacağı.
4. İlk aşamada hangi oyunlar? (Öneri: Anodyne + Canabalt; ikisinde de `hooks.score` var.)
5. Store'un kendi dağıtım olayları da aynı uca gitsin mi? (Öneri: evet, aynı `install_id` ile ama ayrı `source:"store"` alanıyla.)
6. Tanılama paketi `.sol` kayıtlarını da içersin mi? (Karar: tek anahtar altında `plays/` klasörünün tamamı — play.txt + .sol + loglar; kullanıcı isterse kapatır.)
7. `play.txt` yüklemesi "son 5 oyun" ile mi sınırlı kalsın, yoksa store yeni oyunları hemen alıp `sent/`'e mi taşısın? (Öneri: store her açılışta alır; oyunun 5 klasör sınırı yeterli.)
