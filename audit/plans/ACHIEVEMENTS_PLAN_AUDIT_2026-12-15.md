# FlashPorter başarım (achievement) planı denetimi

**Tarih:** 15 Aralık 2026
**Kapsam:** `flashporter` motoru (`platform/flash/*`, `platform/3ds/*`, `platform/flash/port_hooks.h`, `tools/port.py`), oyun depolarının `port/` klasörü ve `port.json`, `forge.store` kataloğu (`flashporter/make-catalog.py`) ve 3DS arayüzü (`3ds/source/scenes.c`, `catalog.c`).
**Hedef:** Her oyunun kendi reposunda tanımlanan, motorun genel kurallarla değerlendirdiği, yerel-first çalışan ve `forge.store` ile isteğe bağlı senkronize olan bir başarım sistemi.
**Durum:** Plan/denetim. Bu belge yazılırken **kod değiştirilmedi**.
**Dil:** Türkçe (audit kuralı). Teknik adlar İngilizce.

> Telemetri tarafı için [telemetri planı](TELEMETRY_PLAN_AUDIT_2026-12-15.md), PHP uçları için [vanilla PHP arka uç denetimi](TELEMETRY_PHP_BACKEND_AUDIT_2026-12-15.md).

---

## 0. Yönetici özeti

**Karar önerisi:** Başarımlar **oyunun kendi reposunda** `port/achievements.json` içinde tanımlanır; `tools/port.py` bunu doğrulayıp `generated/game/achievements.c` tablosuna çevirir. Motor bu tabloyu ve `port.json` içindeki mevcut hook'ları (`score`, `state`, `stateOf`, `drawBottom`) kullanarak başarımları **genel kurallarla** değerlendirir. Oyun kodu yalnız özel olaylar için `port/` içinden `Achievements_progress()` / `Achievements_unlock()` çağırır. Açılan başarımlar oyunun **kendi veri klasörüne** (`PORT_DATA_ROOT/achievements.json`, ör. `/3ds/anodyne/achievements.json`) yazılır; `forge.store` katalogdaki `dataRoot` üzerinden bunları okur, detay sayfasında ve ana kartta gösterir; kullanıcı izin verirse vanilla PHP ucuna eşitlenir ve topluluk yüzdeleri gelir.

**Temel kurallar:**

1. **Oyun adı motor aracına yazılmaz.** `tools/`, `as3/`, `flash/`, `platform/` içinde `if game == "anodyne"` yok. Oyuna özel koşullar `port/achievements.json` verisinde veya `port/` C dosyasındadır.
2. **Menüler ve düğmeler alt ekranda kalır; başarım toast'ı üst ekranda.** Kullanıcı kararı (15 Aralık 2026): toast alt ekrana konursa dokunmatik düğmelerin üstünü kapatır. Toast üst ekranda, oyunun karesi çizildikten sonra **girdi almayan** kısa bir katman olarak gösterilir (köşede küçük şerit, ~2 saniye); dokunmatik girdi hâlâ alt ekrana gider.
3. **Yerel-first.** Başarım açmak internet gerektirmez; store yoksa bile oyun kendi dosyasına yazar. Store açılınca gösterir.
4. **Hile koruması yok, dürüst istatistik.** Dosya kullanıcının SD kartında; ödül/yarışma olmadığı için istemci tarafı yeterli. Topluluk yüzdeleri "bilgi amaçlı" etiketlenir.
5. **Test modu yazmaz.** `autotest.txt` varken başarım açılmaz, dosyaya yazılmaz.

---

## 1. Mevcut durum ve kanıtlar

| Kaynak | Bugün ne var | Başarım için kullanımı |
| --- | --- | --- |
| `tools/port.py:57` | `DATA_ROOT = CFG.get("data_root", "sdmc:/3ds/" + NAME)` | Oyun veri kökü; başarım dosyası `DATA_ROOT/achievements.json` (oyunun kendi klasörü); store `dataRoot`'u katalogdan okur |
| `port.json` | `hooks`: `state`, `camera`, `mouse`, `stageWidth`, `score` | `score` (ör. Anodyne/Canabalt/Kingdom'da `FlxG.score`) ve `state` sınıfı başarım kurallarında kullanılabilir |
| `platform/flash/port_hooks.h` | `PortHooks_score()`, `PortHooks_state()`, `PortHooks_stateOf()`, `PortHooks_drawBottom()`, `PortHooks_frame` | Başarım değerlendirme için hazır; toast üst ekran katmanına çizilir, alt ekran bitmap'ine dokunmaz |
| `generated/game/gen/PortHooks.c` | `PortHooks_score` üretilmiş kodu `port.json` hook'undan sınıf/üye okur | Yeni motor kodu oyun adı bilmeden skor okuyabilir |
| `tools/port.py:758-790` | `generated/game/flash_game.c` üretimi (`Flash_game`) | Başarım tablosu/ kimlikleri `flash_game.c` yanına üretilebilir |
| Game repo `port/` | Elle yazılabilen tek oyun alanı; `sync-games.yml` motoru güncellerken `port/` korunur | `port/achievements.json` ve gerekirse `port/common/Achievements.c` burada |
| Game repo `generated/`, `engine/`, `assets/` | `port.py` yazar; elle düzenlenmez | Başarım C tablosu `generated/` altında üretilmeli, elle yazılmamalı |
| `flashporter/make-catalog.py` | GitHub organizasyonundan uygulama listesi, release, README özeti | `port/achievements.json` buradan okunup kataloğa eklenebilir |
| `3ds/source/scenes.c` | Detay sekmeleri: Info, Screens, Install, What's new | Başarım özeti Info'ya, liste yeni sekmeye |
| `3ds/source/catalog.c` | `App` yapısı, ikonlar, banner, `shots` | Başarım tanımları/kilit durumu için yeni alanlar |
| Telemetri raporu | oyun klasörü `telemetry/<sid>.jsonl` şeması, tek anahtar, `install_id`, PHP+SQL uçları | Başarım açılışı telemetri `achievement` olayı olarak aynı oturum dosyasına yazılabilir |

### 1.1 Bulgular

| ID | Önem | Bulgu | Sonuç / öneri |
| --- | --- | --- | --- |
| ACH-01 | Yüksek | Tanım yeri net değilse motor aracına oyun adı sızar | Tanım yalnız `port/achievements.json`; `port.py` şema doğrular; motor adı bilmez |
| ACH-02 | Yüksek | Toast alt ekrana konursa dokunmatik düğmelerin üstünü kapatır; oyuncu basamaz | Kullanıcı kararı: toast **üst ekranda**, kısa, girdi almayan katman; alt ekran dokunmatiği serbest kalır |
| ACH-03 | Yüksek | Başarım dosyası her karede yazılırsa SD kartı yorar / kare düşürür | Yalnız kilit açılışında ve ilerleme hedefe ulaştığında yaz; `flock`/geçici dosya; kare başına yazım yok |
| ACH-04 | Yüksek | `autotest` çalışırken başarım açılırsa test verisi kirlenir | `autotest` bayrağında `Achievements_*` yazmaz; testler ayrı klasör kullanır |
| ACH-05 | Orta | Tanım kimliği değişirse eski kayıtlar tanınmaz | ID'ler `[a-z0-9_]{1,24}`, oyun başına en fazla 64; ID'ler sürümler arası sabit; kaldırılan ID'ler yerel dosyada korunur |
| ACH-06 | Orta | Oyun güncellemesi ile eski tanım farklı olabilir | `definitionsHash` (SHA-256) hem C tablosunda hem katalogda; store bilinmeyen ID'yi yok sayar, bilinenleri gösterir |
| ACH-07 | Orta | Skor hook'u olmayan oyunda `score_at_least` kuralı sessizce çalışmaz | `port.py` doğrulaması: `score` kuralı varsa `port.json` `hooks.score` zorunlu; yoksa üretim hatası |
| ACH-08 | Orta | Üst ekran toast'ı oyunun HUD'unu/önemli alanını kapatabilir veya GPU yolunda kaybolabilir | Toast, kare sunumundan sonra üst ekran overlay katmanına çizilir; köşede küçük şerit, ~2 sn, girdi almaz; CPU ve GPU yolu ayrı test edilir; alt ekrana dokunulmaz |
| ACH-09 | Orta | 8 dilde başlık/açıklama kataloğu şişirir | `en` zorunlu; diğer diller isteğe bağlı, yoksa `en`'e düşer; başlık ≤ 40, açıklama ≤ 140 karakter; puan 0–100 |
| ACH-10 | Orta | Store yokken başarım görünmez | Oyun yine de yazar; store kurulunca ilk açılışta okur; oyun içi toast oyun tarafında çalışır |
| ACH-11 | Orta | Küresel yüzdeler istemci dosyasına güveniyor | Hile koruması yok; panelde "topluluk istatistikleri" etiketi; sunucu yalnız tekil `install` sayar, ödül vermez |
| ACH-12 | Düşük | `port/` dosyaları `sync-games.yml` sırasında korunuyor mu? | `AGENTS.md`: `port/` elle yazılır, `engine/` ve `generated/` araç yazar; `port/achievements.json` ve `port/common/*.c` korunur; `port.py verify` sonrası test |
| ACH-13 | Düşük | İkon/art maliyeti | İlk sürümde ayrı ikon yok: oyun ikonu + küçük rozet; özel ikon `port/achievements/icons/` altında sonra eklenebilir |
| ACH-14 | Düşük | `PortHooks_score` her karede okunursa maliyet | Saniyede bir örnekleme; maksimum skor bellekte; kare başına ek iş yok |
| ACH-15 | Düşük | Mağaza dışı (HOME menüsünden açılan) oyunlarda da çalışmalı | Başarım dosyası oyunun kendi veri klasöründe (`PORT_DATA_ROOT/achievements.json`); store kurulu olmasa da oyun yazar; store `dataRoot` ile okur |

---

## 2. Tasarım

### 2.1 Tanım dosyası: `port/achievements.json`

Her oyunun reposunda, `port/` altında (elle yazılabilir alan) tek dosya:

```json
{
  "version": 1,
  "game": "anodyne",
  "achievements": [
    {
      "id": "first_steps",
      "points": 5,
      "hidden": false,
      "title": {"en": "First Steps", "tr": "İlk Adım"},
      "desc": {"en": "Clear the first room.", "tr": "İlk odayı geç."},
      "rule": {"type": "state", "class": "Bedroom"}
    },
    {
      "id": "score_10000",
      "points": 10,
      "title": {"en": "Ten Thousand", "tr": "On Bin"},
      "desc": {"en": "Reach a score of 10,000.", "tr": "10.000 puana ulaş."},
      "rule": {"type": "score_at_least", "value": 10000}
    },
    {
      "id": "marathon",
      "points": 5,
      "title": {"en": "Marathon", "tr": "Maraton"},
      "desc": {"en": "Play for 30 minutes.", "tr": "30 dakika oyna."},
      "rule": {"type": "play_ms", "value": 1800000}
    },
    {
      "id": "boss_down",
      "points": 20,
      "hidden": true,
      "title": {"en": "Hidden", "tr": "Gizli"},
      "desc": {"en": "Defeat the first boss.", "tr": "İlk patronu yen."},
      "rule": {"type": "manual"}
    }
  ]
}
```

**Kurallar (motorun genel değerlendiricisi):**

| `rule.type` | Ne yapar | Kaynak |
| --- | --- | --- |
| `score_at_least` | `PortHooks_score() >= value` | `port.json` `hooks.score` (ör. `FlxG.score`) |
| `state` | `PortHooks_stateOf(&Class_class)` bir kez dolu olduğunda | `port.json` `hooks.state` / oyunun sınıfı |
| `play_ms` | Aktif oyun süresi (HOME/uyku hariç) `value`'ya ulaşınca | Motor sayacı |
| `counter` | `Achievements_progress(id, n) >= target` | Oyunun `port/` kodu |
| `manual` | Yalnız `Achievements_unlock(id)` ile | Oyunun `port/` kodu |

- `rule.type` bilinmeyen/eksikse `port.py` hata verir.
- `state` kuralındaki `class` oyunun kendi sınıf adıdır; yalnız veri dosyasında geçer, motor aracına gömülmez.
- `score_at_least` varsa `port.json` `hooks.score` yoksa `port.py` uyarı değil **hata** verir.
- Oyun başına en fazla 64 başarım, toplam puan en fazla 1000.
- `hidden: true` ise store kilidi açılana kadar başlık/açıklama yerine "Gizli başarım" gösterir.

### 2.2 Üretim: `tools/port.py` + `generated/game/achievements.c`

`port.py` (genel araç, oyun adı bilmez):

1. `port/achievements.json` varsa okur, şemayı doğrular (ID biçimi, tekrar, puan, dil anahtarları, kural türü, `hooks.score` koşulu).
2. Kanonik JSON'dan `definitionsHash = sha256(...)` hesaplar.
3. `generated/game/achievements.c` / `.h` üretir:
   - `static const AchievementDef ACHIEVEMENTS[]` (id, points, target, rule type, class adı, hidden)
   - `Achievements_count`, `Achievements_find(id)`
   - `Achievements_definitionsHash()`
4. `port/achievements.json` yoksa boş tablo üretir; oyun derlemesi değişmez.
5. `generated/` dosyaları elle düzenlenmez; `port.py gen/sync` ile yeniden üretilir.

**Neden C tablosu?** Oyun içinde JSON ayrıştırıcı yok ve eklenmemeli; kimlikler derleme zamanında sabit, küçük ve hızlı. Başlık/açıklama metinleri oyunda gerekmez (toast yalnız ID/başlık göstermeli; başlık için `en` kısa metin tabloya gömülebilir veya toast yalnız "Başarım açıldı" der). Store başlıkları katalogdan okur.

### 2.3 Motor API'si (`platform/flash/achievements.h`)

```c
/* oyun başında: SD'deki açılmışları okur, tabloyu doğrular */
void Achievements_init(const char *gameId, const char *defsHash);
/* saniyede bir: score/state/play_ms kurallarını değerlendirir; toast zamanlayıcısını işler */
void Achievements_tick(double activeMs, double nowMs);
/* oyunun port/ kodu için */
bool Achievements_unlock(const char *id);          /* manual */
bool Achievements_progress(const char *id, int n); /* counter; hedefe ulaşınca açar */
bool Achievements_isUnlocked(const char *id);
int  Achievements_unlockedCount(void);
/* üst ekran karesi sunulduktan sonra çağrılır; toast'ı üst ekran overlay'ine çizer,
   girdi almaz, alt ekran bitmap'ine dokunmaz */
void Achievements_drawToast(double nowMs);
```

- `Achievements_init` yalnız `Flash_game`/üretilen tabloyu kullanır; oyun adı parametre olarak gelir.
- `Achievements_tick` her karede değil, saniyede bir (veya 30 karede bir) çağrılır; `PortHooks_score()` yalnız gerekiyorsa okunur.
- `Achievements_progress` `counter` hedefi aşınca `unlock` yapar; `manual` için `unlock` gerekir.
- `port/common/PortHooks.c` içinden `Achievements_progress("boss_down", 1);` çağrısı yeterli; oyunun kendi mantığı `port/` içinde kalır.
- Toast: **üst ekranda** (400×240) 60 karelik küçük bir şerit (oyun ikonu + "Başarım: <başlık>"); oyunun karesi çizildikten sonra overlay katmanına çizilir, köşede durur, girdi almaz. Alt ekran bitmap'ine ve dokunmatik düğmelere dokunulmaz; oyuncu toast sırasında alt ekrandaki düğmelere basmaya devam eder. GPU ve CPU çizim yollarında ayrı test edilir.

### 2.4 Yerel dosya

`<dataRoot>/achievements.json` (oyunun kendi klasörü; ör. `/3ds/anodyne/achievements.json`; `port.json` `data_root` ile değişebilir):

```json
{"v":1,"game":"anodyne","hash":"<definitionsHash>","unlocked":{"first_steps":1765756800000,"score_10000":1765757400000},"progress":{"marathon":600000}}
```

- Yazan: oyun (kendi `PORT_DATA_ROOT` klasörüne, `.sol` ve `runtime.log` dosyalarının yanına). Okuyan: oyun + store (`dataRoot` üzerinden).
- Neden ayrı klasör yok: oyun verisi zaten oyun başına ayrı bir kökte (`port.json` `data_root`); başarım da oyunun verisidir. Store yalnız `dataRoot`'u bilir; ek bir ortak klasör veya yol kuralı gerekmez. `/3ds/flashporter/` yalnız store'un kendi ayarları/geçici kuyruğu için kalır.
- Yazım: kilit açılışında seyrek; `tmp` dosya + `rename` (FAT32'de `rename` varsa) veya `flock` ile kısa yazma; başarısızsa toast gösterilmez, bir sonraki tetikte tekrar denenir.
- Store aynı dosyayı **yalnız okur**; yazma çakışması olmaz. Store silme/onarım yapmaz; kullanıcı isterse "başarımları sıfırla" store üzerinden ayrı bir işlemle yapılabilir (ileride).
- `hash` farklıysa store yalnız bilinen ID'leri gösterir; bilinmeyenleri yok sayar, silmez.

### 2.5 Store entegrasyonu

1. **Katalog:** `flashporter/make-catalog.py`, her uygulama için `port/achievements.json`'u raw GitHub'dan okur (release'li oyunlarda); katalogda `achievements: {count, points, hash, items: [...]}` tutulur. Metinler 8 dilde değil, `en` + varsa diğerleri; katalog boyutu için üst sınır (oyun başına ≤ 8 KB).
2. **Yerel durum:** `telemetry.c` yanında `achievements.c`, her uygulamanın katalogdaki `dataRoot` klasöründe `achievements.json` dosyasını arar; `App` başına `unlockedCount`, `points`, `lastUnlockedAt`. Katalogda `dataRoot` yoksa varsayılan `/3ds/<app id>/` kullanılır.
3. **Ana ekran:** oyun kartında küçük `3/12` rozeti (yalnız başarımı olan ve en az bir kilit açılmış oyunlarda).
4. **Detay:** yeni **Achievements** sekmesi (mevcut Info/Screens/Install/What's new yanına) veya Info içinde özet kartı + liste: başlık, açıklama, puan, kilit durumu, gizli başarımlar. 400×240 üst ekran, 320×240 alt ekran; liste dokunmatik kaydırma.
5. **Store seviyesi başarımlar:** oyun kodu gerektirmez; store kendi verisinden hesaplar (`first_flash`, `five_games`, `one_hour`, `all_of_game`). Tanımlar `flashporter/brand.json` veya store kataloğunda; yerel dosya store'un kendi klasöründe `/3ds/flashporter/store-achievements.json`.
6. **Küresel yüzdeler (opt-in):** PHP `achievements.php`; istek `{v, install, game, defs, unlocked:[ids], points}`; yanıt `{ok, global:{id:{players, unlocked, pct}}}`. Store bunları detayda "Topluluk: %38" olarak gösterir; internet yoksa yalnız yerel.

### 2.6 İlk oyunlar ve örnek başarımlar

İlk aşamada iki oyun (Anodyne, Canabalt) + store meta başarımları yeterli. Örnekler (ürün kararı ayrıca verilmeli):

| Oyun | Başarım | Kural |
| --- | --- | --- |
| Anodyne | İlk Adım | `state: Bedroom` (veya ilk oda sınıfı) |
| Anodyne | Kart Koleksiyoncusu | `manual` (`port/` hook) |
| Anodyne | Son Kapı | `manual` (oyun sonu) |
| Canabalt | 1000 metre | `score_at_least: 1000` (skor = mesafe ise) |
| Canabalt | 5000 metre | `score_at_least: 5000` |
| Canabalt | Maraton | `play_ms: 1800000` |
| Kingdom | İlk Kule | `manual` / `counter` |
| Snailiad | Haritayı Aç | `manual` / `state` |
| Store | İlk Flash | ilk FlashPorter oyunu açılışı |
| Store | Koleksiyoncu | 5 farklı FlashPorter oyunu oynama |
| Store | Arşivci | 10 oyun yüklü |
| Store | Tamamlayıcı | bir oyunun tüm başarımları |

> Not: Oyunların iç olay adları (oda sınıfı, boss, kart sayacı) oyundan oyuna değişir; bu yüzden bunlar `port/achievements.json` ve `port/` kodunda kalır. `tools/` içinde oyun adı geçmez.

### 2.7 PHP senkronu ve gizlilik

- Aynı `install_id` (rastgele, donanım kimliği değil); yalnız kullanıcı telemetri/başarım paylaşımına izin verdiyse yüklenir.
- Sunucu `install_id`'yi tuzla hash'ler; oyun + başarım bazında tekil oyuncu sayar; yüzde = açan tekil oyuncu / o oyunu eşitleyen tekil oyuncu.
- Sunucu tanımları `games.json` allowlist'inden doğrular; bilinmeyen oyun/ID reddedilir.
- Hile: istemci dosyası düzenlenebilir; sunucu yalnız istatistik toplar, ödül/ liderlik tablosu yok. İleride istenirse "oynama süresi < açılış süresi" gibi tutarlılık kontrolleri eklenebilir; şimdilik önerilmez.
- Gizlilik: başlık/açıklama dışında kullanıcı verisi yok; IP uygulama verisine yazılmaz.

---

## 3. Uygulama aşamaları

| Aşama | İş | Kabul ölçütü |
| --- | --- | --- |
| **0 — Şema + üretim** | `port/achievements.json` şeması; `port.py` doğrulama + `generated/game/achievements.c`; `port.py verify` | Örnek JSON ile üretim; geçersiz ID/kural/puan hata veriyor; oyun adı `tools/` içinde yok |
| **1 — Motor runtime** | `achievements.c/h`; `init/tick/unlock/progress/drawToast`; SD dosyası; `autotest` muafiyeti; `PortHooks_score` örnekleme | Host testleri: kural türleri, tekrar açmama, bozuk dosya, kilit; Azahar'da üst ekran toast'ı ve alt ekran düğmelerinin çalışmaya devam etmesi; FPS düşüşü yok |
| **2 — İlk oyunlar** | Anodyne + Canabalt `port/achievements.json` ve gerekli `port/` hook'ları | İki oyunda da en az 3 başarım; `check` + `build`; `port.py verify`; Azahar kanıtı |
| **3 — Store yerel** | Katalog alanı; `achievements.c` okuyucu; detay sekmesi; kart rozeti; store meta başarımları | Oyun dosyası store'da görünüyor; gizli/bozuk ID davranışı doğru; mağaza açılışı yavaşlamıyor |
| **4 — PHP senkron** | `achievements.php`; opt-in yükleyici; topluluk yüzdeleri; panel tablosu | Geçerli/geçersiz istek testleri; tekil oyuncu sayımı; internet yokken yerel çalışma |
| **5 — Yaygınlaştırma** | Diğer oyunlar, ikonlar, daha fazla kural, dokümantasyon | En az 6 oyun; tanım hash uyumu; gerçek 3DS'te kullanıcı testi |

### Test notları

- `tools/as2c/tests` + `python tools/all_games.py --jobs 1 check build` (motor kuralı); yeni `port.py` doğrulaması için `tools/tests` birim testi.
- `autotest.txt` varken dosya yazılmadığı test edilmeli.
- Üst ekran toast'ı `PortHooks_drawBottom` olan bir oyunda (Anodyne) ve olmayan bir oyunda (Canabalt) denenmeli; toast açıkken alt ekrandaki dokunmatik düğmelerin çalıştığı ayrıca doğrulanmalı.
- Store: eksik dosya, bozuk JSON, bilinmeyen ID, hash uyuşmazlığı; SD dolu senaryosu.
- PHP: `php -l`, `php -S` ile uç testi; `.htaccess` Apache/Nginx testi.
- Gerçek 3DS'te denenmeden "çalışıyor" denmez; Azahar sonucu ayrı raporlanır.

---

## 4. Açık sorular

1. Başarım puanları gösterilsin mi, yoksa yalnız `x/y` sayısı mı? (Öneri: ikisi de; toplam puan oyun başına.)
2. Store meta başarımları ilk sürümde olsun mu? (Öneri: evet, oyun kodu gerektirmeden değer katar.)
3. İlk oyunlarda hangi başarımlar? Oyun içi olay adları (oda sınıfı, boss, kart) için `port/` hook'larını kim yazacak?
4. Gizli başarımların kilidi açılana kadar başlığı "Gizli" mi, yoksa ipucu mu gösterilsin?
5. Küresel yüzdeler yalnız admin panelde mi kalsın, yoksa store detayında oyuncuya da gösterilsin mi? (Öneri: store'da "Topluluk" etiketiyle.)
6. Başarım ikonları ilk sürümde olsun mu? (Öneri: hayır; oyun ikonu + rozet.)
