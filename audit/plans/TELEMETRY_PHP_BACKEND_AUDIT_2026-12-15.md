# FlashPorter telemetri ve başarım arka ucu: vanilla PHP + SQL (MySQL/SQLite) + vanilla JS panel denetimi

**Tarih:** 15 Aralık 2026
**Kapsam:** FlashPorter oyun telemetrisi, `forge.store` dağıtım olayları, tanılama dosyaları (console log + oynatma kayıtları) ve başarım eşitlemesi için sunucu tarafı.
**Kısıt (kullanıcı kararı):** **Vanilla PHP** (framework yok, Composer yok), **SQL** (MySQL/MariaDB veya SQLite; PDO), **vanilla JS** panel (framework/build yok). Gizlilik için ayrı ayrı onay kutuları yok: tek "Tanılama verilerini paylaş" anahtarı, varsayılan açık.
**Durum:** Tasarım/denetim. Bu belge yazılırken **sunucu kurulmadı, kod yazılmadı, veri toplanmadı**.
**Dil:** Türkçe (audit kuralı). Teknik adlar İngilizce.

> İlgili raporlar: [telemetri planı](TELEMETRY_PLAN_AUDIT_2026-12-15.md), [başarım planı](ACHIEVEMENTS_PLAN_AUDIT_2026-12-15.md).
> Kullanıcı kararı (15 Aralık 2026): "PHP ile SQL de olsun, MySQL/SQLite; gizlilik için bu kadar şeye gerek yok." Bu rapor önceki JSON dosyası + çoklu onay tasarımının yerine SQL + tek anahtar tasarımını anlatır.

---

## 0. Yönetici özeti

**Öneri:** Tek bir `api/` klasörü, PDO ile SQLite veya MySQL, blob dosyaları için `api/data/blobs/`, tek statik `admin/` paneli. PHP 7.4+ (tercihen 8.x); gerekli eklentiler `pdo`, `pdo_sqlite` veya `pdo_mysql`, `json`, `zlib`. Composer, framework, Node, build adımı yok.

```
api/
  config.example.php   örnek yapılandırma; config.php repoya girmez
  _common.php          JSON yanıt, gövde okuma, doğrulama, hız sınırı, admin anahtarı
  _db.php              PDO bağlantısı (SQLite/MySQL), şema sürümü, ortak sorgular
  schema.sqlite.sql    SQLite şeması
  schema.mysql.sql     MySQL/MariaDB şeması
  ingest.php           POST  metrik partisi (JSON, <= 64 KB)
  upload.php           POST  tanılama blob'u (gzip: runtime.log, play.txt, .sol ...)
  blob.php             GET   admin anahtarıyla blob indirme (attachment)
  achievements.php     POST  başarım eşitleme; GET topluluk yüzdeleri
  stats.php            GET   panel verisi (admin anahtarı, SQL toplamları)
  prune.php            POST  süreli silme (cron veya istek içi)
  health.php           GET   DB bağlantısı / yazılabilirlik / sürüm
  .htaccess            Options -Indexes, data koruması, config koruması
  data/                web'den kapalı, yazılabilir
    .htaccess
    flashporter.sqlite (+ -wal, -shm)   SQLite seçiliyse
    blobs/YYYY/MM/<installHash>/<game>/<session>/<kind>.gz
admin/
  index.html           vanilla HTML
  app.js               vanilla JS (fetch + DOM + canvas/CSS)
  style.css            FlashPorter renkleri; harici CDN/font yok
```

**Veri akışı:** Oyun SD'ye yazar → `forge.store` opt-in ise `ingest.php` (metrik) ve `upload.php` (log/play/save blob) uçlarına gönderir → PHP doğrular, SQL'e yazar, blob'u diske koyar → `admin/` paneli `stats.php` + `blob.php` ile okur.

---

## 1. Vanilla tanımı ve sınırlar

| Katman | Kullanılan | Kullanılmayan |
| --- | --- | --- |
| Dil | PHP 7.4+ (`declare(strict_types=1)`) | Laravel, Symfony, Slim, Composer paketleri |
| Veritabanı | PDO + SQLite **veya** MySQL/MariaDB | ORM, migration aracı |
| Blob | Gzip dosyaları `data/blobs/` altında, metadata SQL `blobs` tablosunda | S3/object storage zorunluluğu |
| Panel | HTML + CSS + ES6 `fetch`, `canvas`/DOM | React/Vue, bundler, npm, CDN |
| Panel yetkisi | `config.php` içindeki `admin_key` + `hash_equals` | Üyelik sistemi, oturum tablosu |
| Yazma ucu | Herkese açık + allowlist + hız sınırı + boyut sınırı | Kullanıcı hesabı |
| Zamanlayıcı | `prune.php`; cron yoksa istek içinde günde bir kez | Zorunlu cron |

**SQLite mı MySQL mi?** Kod aynı; yalnız DSN ve birkaç SQL sözdizimi farkı var (`AUTOINCREMENT` / `AUTO_INCREMENT`, upsert). İki şema dosyası tutulur, `_db.php` sürücüye göre doğru sorguyu seçer. Küçük kurulum/tek sunucu için SQLite (tek dosya, sıfır kurulum); paylaşımlı hostingde MySQL daha rahat olabilir. İkisi de desteklenir.

---

## 2. SQL şeması

Ortak tablolar (iki şemada da aynı adlar; tip farkları `schema.*.sql` içinde):

```sql
CREATE TABLE installs (
  install_id   CHAR(32) PRIMARY KEY,      -- rastgele; donanım kimliği değil
  first_seen   INTEGER NOT NULL,          -- Unix zaman
  last_seen    INTEGER NOT NULL,
  app_version  TEXT,
  model        TEXT                       -- 'o3ds' / 'n3ds' (varsa)
);

CREATE TABLE sessions (
  id            INTEGER PRIMARY KEY,      -- SQLite: AUTOINCREMENT, MySQL: AUTO_INCREMENT
  install_id    CHAR(32) NOT NULL,
  source        TEXT NOT NULL DEFAULT 'game',  -- 'game' | 'store'
  game          TEXT NOT NULL,            -- katalog kimliği; store olaylarında 'store'
  sid           CHAR(16) NOT NULL,        -- oturum kimliği
  game_version  TEXT,
  engine_version TEXT,
  model         TEXT,
  started_at    INTEGER,                  -- ilk görülme (store alım zamanı)
  ended_at      INTEGER,
  duration_ms   INTEGER DEFAULT 0,
  frames        INTEGER DEFAULT 0,
  fps_avg       REAL,
  slow_frames   INTEGER DEFAULT 0,
  game_ms_avg   REAL,
  mem_min_kb    INTEGER,
  lin_min_kb    INTEGER,
  exit_reason   TEXT,                     -- user | home | crash | unknown
  crash         INTEGER NOT NULL DEFAULT 0,
  updated_at    INTEGER NOT NULL,
  UNIQUE (install_id, source, game, sid)
);

CREATE TABLE problems (
  id          INTEGER PRIMARY KEY,
  install_id  CHAR(32) NOT NULL,
  game        TEXT NOT NULL,
  sid         CHAR(16),
  kind        TEXT NOT NULL,              -- crash | error | memory | stuck | marked | store_error...
  at_ms       INTEGER,
  created_at  INTEGER NOT NULL
);

CREATE TABLE store_events (
  id          INTEGER PRIMARY KEY,
  install_id  CHAR(32) NOT NULL,
  kind        TEXT NOT NULL,              -- install_fail | download_fail | catalog_sync | update_check ...
  game        TEXT,
  detail      TEXT,                       -- kısa neden kodu (serbest metin değil)
  created_at  INTEGER NOT NULL
);

CREATE TABLE achievement_unlocks (
  install_id  CHAR(32) NOT NULL,
  game        TEXT NOT NULL,
  ach_id      TEXT NOT NULL,
  unlocked_at INTEGER,                    -- oyunun bildirdiği zaman (yoksa NULL)
  synced_at   INTEGER NOT NULL,
  PRIMARY KEY (install_id, game, ach_id)
);

CREATE TABLE games (
  game_id     TEXT PRIMARY KEY,
  data_root   TEXT,                       -- '/3ds/anodyne/' gibi; katalogdan
  defs_hash   TEXT,                       -- başarım tanım hash'i (varsa)
  active      INTEGER NOT NULL DEFAULT 1
);

CREATE TABLE blobs (
  id          CHAR(32) PRIMARY KEY,
  install_id  CHAR(32) NOT NULL,
  game        TEXT NOT NULL,
  sid         CHAR(16) NOT NULL,
  kind        TEXT NOT NULL,              -- runtime | stderr | crash | problem | play | save
  name        TEXT NOT NULL,
  bytes       INTEGER NOT NULL,           -- sıkıştırılmış boyut
  sha256      CHAR(64) NOT NULL,
  path        TEXT NOT NULL,              -- data/blobs/... göreli yol
  received_at INTEGER NOT NULL
);

CREATE TABLE rate_limits (
  bucket      TEXT NOT NULL,              -- 'ingest' | 'upload' | 'admin' ...
  ip_hash     CHAR(64) NOT NULL,
  window_start INTEGER NOT NULL,
  count       INTEGER NOT NULL DEFAULT 0,
  PRIMARY KEY (bucket, ip_hash, window_start)
);

CREATE TABLE meta (
  key         TEXT PRIMARY KEY,
  value       TEXT NOT NULL               -- schema_version, prune_day ...
);
```

**İndeksler:** `sessions(game, ended_at)`, `sessions(install_id, game)`, `problems(game, created_at)`, `blobs(game, received_at)`, `blobs(install_id, received_at)`, `achievement_unlocks(game, ach_id)`, `rate_limits(window_start)`.

**Neden bu tablolar?**
- Oturum metrikleri `sessions` içinde tek satırda toplanır (`session_start` → satır; `checkpoint`/`session_end` → aynı satır `UPDATE`); ham olay yığını yok, panel sorguları doğrudan `SUM/AVG/COUNT`.
- `problems` ve `store_events` küçük, indeksli; son N kayıt hızlı.
- Başarımlar `achievement_unlocks`; tekil oyuncu `COUNT(DISTINCT install_id)`, açan sayısı `COUNT(*)`.
- Blob içerikleri diskte; SQL yalnız metadata ve yetki/indirme yolu.
- `rate_limits` SQL'de; ayrı dosya yok.

**Upsert:** `ingest.php` içinde sürücüye göre:
- SQLite: `INSERT INTO sessions (...) VALUES (...) ON CONFLICT(install_id, source, game, sid) DO UPDATE SET ...`
- MySQL: `INSERT INTO sessions (...) VALUES (...) ON DUPLICATE KEY UPDATE ...`
Her ikisi de PDO prepared statement ile; değerler bağlanır, SQL birleştirilmez.

**Sürücü farkları:** `_db.php` SQLite'ta `PRAGMA journal_mode=WAL; PRAGMA busy_timeout=5000; PRAGMA foreign_keys=ON;` çalıştırır; MySQL'de DSN `charset=utf8mb4`, tablolar `InnoDB`. Tarih/sayı üretimi PHP tarafında `time()` ile yapılır; SQL'e özgü tarih fonksiyonu kullanılmaz.

---

## 3. Uçlar

### 3.1 `POST /api/ingest.php` — metrik partisi

**İstek (JSON, ≤ 64 KB, ≤ 50 olay):**

```json
{
  "v": 1,
  "install": "0123456789abcdef0123456789abcdef",
  "app": "1.6.4",
  "source": "game",
  "events": [
    {"t":"session_start","game":"anodyne","gv":"latest","ev":"1.6.4","sid":"a1b2c3d4e5f60718","model":"n3ds"},
    {"t":"checkpoint","game":"anodyne","sid":"a1b2c3d4e5f60718","ms":60000,"frames":3598,"fps":59.7,"slow":2,"game_ms":4.2,"mem":8124,"lin":14200},
    {"t":"session_end","game":"anodyne","sid":"a1b2c3d4e5f60718","ms":600000,"frames":35980,"fps":59.8,"slow":7,"game_ms":4.1,"mem":8124,"lin":13980,"exit":"user"}
  ]
}
```

- `source`: `game` veya `store`. `store` olayları: `t` yerine `kind` (`install_fail`, `download_fail`, `catalog_sync`, `update_check`, `store_crash`), `game` = ilgili oyun veya `store`; `store_events` tablosuna yazılır.
- `install` 32 hex; `game` `games` tablosunda aktif olmalı; `sid` 16 hex; sayısal alanlar aralık kontrolünde; fazladan alan reddedilir.
- İşlem tek transaction: `installs` upsert, `sessions` upsert (`session_start/checkpoint/session_end` aynı satırı günceller; `session_end` `ended_at`, `exit_reason` yazar; `exit=crash` veya `session_end` gelmeyen oturumlar panelde "kapanmamış" sayılır), `problems` insert.
- Yanıt: `{"ok":true,"accepted":n}`; hata: 400/413/422/429/503 (disk).

### 3.2 `POST /api/upload.php` — tanılama blob'u (log / play / save)

**İstek:** gövde = **gzip'lenmiş ham dosya** (`Content-Type: application/octet-stream`, `Content-Encoding: gzip`); JSON değil. Başlıklar:

| Başlık | Değer | Doğrulama |
| --- | --- | --- |
| `X-FP-Install` | 32 hex | Zorunlu |
| `X-FP-Game` | katalog kimliği | `games` tablosunda aktif |
| `X-FP-Session` | 16 hex | Oturum kimliği |
| `X-FP-Kind` | `runtime`, `stderr`, `crash`, `problem`, `play`, `save` | Enum |
| `X-FP-Name` | ör. `runtime.log`, `play.txt`, `_002f__Snailiad.sol` | 1–80 karakter; yol ayırıcı yok; yalnız metadata |
| `X-FP-Sha256` | 64 hex | Sıkıştırılmış gövdenin SHA-256'sı; eşleşmezse 422 |
| `Content-Length` | bayt | Zorunlu; ≤ 262 144 (256 KB) |

Ayrı onay başlığı yoktur; store tek anahtar açıkken yükler.

**Sunucu ne yapar:**
1. `php://input` ile ham gövdeyi okur; 256 KB üstü 413.
2. Gzip sihri (`\x1f\x8b`) ve `X-FP-Sha256` doğrular; gzip bombasına karşı `gzdecode` ile açılmış boyutun ≤ 1 MB olduğunu kontrol eder (açılmış içerik diske yazılmaz).
3. `kind`/oyun/oturum allowlist'ini doğrular.
4. Install günlük blob kotasını (`SUM(bytes)` o gün için `blobs` tablosundan) ve toplam disk eşiğini kontrol eder: 10 MB/gün; disk %80 üstünde 503.
5. `data/blobs/YYYY/MM/<installHash>/<game>/<session>/<kind>.gz` dosyasına yazar (aynı yol + aynı SHA → 200 `duplicate`; farklı SHA → `-2` eki); `blobs` tablosuna satır ekler.
6. Yanıt: `{"ok":true,"stored":true,"id":"<blobId>"}`; kota `429`, disk `503`, doğrulama `422`.

**`GET /api/blob.php?id=<blobId>`:** yalnız admin anahtarı (`X-Admin-Key`); `blobs` tablosundan yolu bulur; `Content-Type: application/octet-stream`, `Content-Disposition: attachment; filename="<game>-<session>-<kind>.gz"`, `X-Content-Type-Options: nosniff`; tarayıcıda inline gösterilmez. Blob'lar **asla** doğrudan URL ile sunulmaz.

**Neden ayrı uç?** `ingest.php` 64 KB / 50 olay sınırına log/play sığmaz; blob'lar için farklı boyut, kota, saklama ve admin indirme akışı gerekir. Metrikler ile tanılama birbirinin hata ve yükünü etkilemez.

### 3.3 `POST /api/achievements.php` — eşitleme

**İstek:**

```json
{"v":1,"install":"0123...","game":"anodyne","defs":"<definitionsHash>","unlocked":["first_steps","score_10000"],"points":15}
```

- Oyun `games` tablosunda olmalı; `defs` `games.defs_hash` ile karşılaştırılır; farklıysa bilinen ID'ler işlenir, yanıt `hashMismatch:true` döner.
- `achievement_unlocks` içine `INSERT ... ON CONFLICT/ON DUPLICATE KEY UPDATE` (tekil); `synced_at` güncellenir.
- Yanıt: `{"ok":true,"global":{"first_steps":{"players":120,"unlocked":45,"pct":37.5}, ...}}`.
- `players`: o oyun için en az bir başarım eşitlemiş tekil `install_id`; `unlocked`: o başarımı açan tekil `install_id`; `pct = 100*unlocked/players`.
- `GET /api/achievements.php?game=anodyne` → yalnız topluluk yüzdeleri; kişisel veri yok.

### 3.4 `GET /api/stats.php` — panel verisi

- Yetki: `X-Admin-Key` (tercih) veya `?key=`; `hash_equals($config['admin_key'], $key)`; yanlış/eksik → 401 (gecikmeli), denemeler `rate_limits` ile sınırlı.
- Parametre: `range=7|14|30|90`, `game=<id>` (isteğe bağlı).
- SQL toplamları:
  - `totals`: tekil install, oturum, toplam süre, çökme sayısı/oranı, açılan başarım.
  - `games`: oyun başına oyuncu (`COUNT(DISTINCT install_id)`), oturum, ortalama süre, ortalama FPS, yavaş kare oranı, çökme oranı, sürüm dağılımı (`GROUP BY game_version`), başarım yüzdeleri.
  - `daily`: son `range` gün, tarih → oturum/çökme (`strftime`/`DATE(FROM_UNIXTIME(...))` yerine PHP tarafında gün kovaları; iki sürücüde aynı sonuç).
  - `problems`: son 50 problem (oyun, tür, zaman).
  - `store_events`: son 50 mağaza olayı.
  - `blobs`: oyun/tür başına adet ve MB; son 100 blob (oyun, oturum, tür, boyut, tarih, `id`).
- Ham `install_id`, IP ve blob içeriği panel yanıtında yoktur; blob'a yalnız `blob.php?id=` bağlantısı verilir.

### 3.5 `GET /api/health.php`

```json
{"ok":true,"service":"flashporter-telemetry","version":1,"php":"8.2.x","driver":"sqlite","db":true,"writable":true,"games":24,"time":1765756800}
```

DB bağlantısı, blob dizini yazılabilirliği, şema sürümü; anahtar/yol sızdırmaz.

### 3.6 `POST /api/prune.php`

- Admin anahtarlı; `sessions`, `problems`, `store_events` 90 günden eskiyse silinir; `blobs` 90 günden eskiyse önce dosya silinir, sonra satır; `installs` 180 günden eskiyse (ve başka kaydı yoksa) silinir; `rate_limits` eski pencereler temizlenir.
- Cron yoksa `ingest.php`/`stats.php` içinde günde bir kez (`meta.prune_day`) çalışır.

---

## 4. Yapılandırma ve kurulum

`api/config.example.php`:

```php
<?php
return [
    // SQLite:
    'dsn'  => 'sqlite:' . __DIR__ . '/data/flashporter.sqlite',
    // MySQL/MariaDB için:
    // 'dsn' => 'mysql:host=localhost;dbname=flashporter;charset=utf8mb4',
    'user' => null,
    'pass' => null,
    'admin_key' => 'BURAYA_RASTGELE_64_HEX',
    'blob_dir' => __DIR__ . '/data/blobs',
    'max_blob_bytes' => 262144,          // 256 KB sıkıştırılmış
    'max_blob_plain' => 1048576,         // 1 MB açılmış
    'daily_blob_quota' => 10485760,      // 10 MB / install / gün
    'retention_days' => 90,
];
```

`config.php` repoya girmez (`.gitignore`); mümkünse web kökü dışında tutulur veya `.htaccess` ile `config.php` dosyası da kapatılır. `data/` yazılabilir (0755/0775); SQLite seçiliyse `data/` hem DB hem WAL dosyaları için yazılabilir olmalı.

Kurulum: `schema.sqlite.sql` veya `schema.mysql.sql` uygulanır (phpMyAdmin/`sqlite3` veya `health.php` ilk çalıştırmada şemayı kurar); `games` tablosu katalogdan (`make-catalog.py` çıktısı) doldurulur; `admin_key` değiştirilir; `health.php` `db:true, writable:true` olmalı.

---

## 5. Güvenlik denetimi

| ID | Risk | Önlem |
| --- | --- | --- |
| PHP-01 | Açık yazma ucu spam/şişirme | Gövde ≤ 64 KB / 50 olay; `rate_limits` tablosu: IP hash başına dakikada 60 istek / 1 MB; 429 + `Retry-After` |
| PHP-02 | Şema dışı alan/çok büyük değer | `json_decode($raw, true, 8)`; alan allowlist; `is_int/is_float/is_string`; aralık; enum; bilinmeyen alan reddi |
| PHP-03 | SQL enjeksiyonu | Yalnız PDO prepared statement; tablo/kolon adları girdiden gelmez; `range`/`game` whitelist; hata mesajı sızdırmaz |
| PHP-04 | Kişi takibi | `install_id` rastgele 32 hex; MAC/konsol kimliği yok; IP `rate_limits`'te yalnız tuzlu hash; ham IP DB'de yok |
| PHP-05 | Admin anahtarı sızıntısı | `config.php` repoda yok; panelde `sessionStorage`; `hash_equals`; başarısız denemede gecikme + hız sınırı |
| PHP-06 | `data/` veya `config.php` web'den okunması | `.htaccess` deny + `Options -Indexes`; Nginx örneği; SQLite dosyası ve blob'lar asla doğrudan URL değil |
| PHP-07 | XSS / başlık enjeksiyonu | Panelde `textContent` (innerHTML yok); JSON `Content-Type`; `X-Content-Type-Options: nosniff`; `Cache-Control: no-store` |
| PHP-08 | Hata ile bilgi sızması | Üretimde `display_errors=0`; genel `{"ok":false,"error":"invalid_request"}`; ayrıntı sunucu logunda |
| PHP-09 | CORS | 3DS native istemci CORS istemez; panel aynı köken; `Access-Control-Allow-Origin: *` yok |
| PHP-10 | Büyük blob / gzip bombası | Sıkıştırılmış ≤ 256 KB; açılmış `gzdecode` ≤ 1 MB; SHA-256 eşleşmesi; tür allowlist |
| PHP-11 | Eşzamanlı yazım | Transaction; SQLite WAL + `busy_timeout=5000`; MySQL InnoDB; `rate_limits` PK çakışmasında `INSERT ... ON CONFLICT` / `ON DUPLICATE KEY UPDATE` |
| PHP-12 | Disk dolması | Blob kotası (10 MB/gün/install); toplam disk %80'de blob reddi (503); prune; panelde disk uyarısı |
| PHP-13 | Blob'ların yetkisiz indirilmesi | Yalnız `blob.php` + admin anahtarı; `Content-Disposition: attachment`; `data/blobs/` web'den kapalı |
| PHP-14 | Şema/kod uyumsuzluğu | `meta.schema_version` + `health.php`; `schema.sqlite.sql` / `schema.mysql.sql` sürümlü |
| PHP-15 | `games` allowlist'i eskimesi | Katalog üreticisi `games` tablosunu günceller; bilinmeyen oyun 422; başarım hash'i eşleşmezse uyarı |

**Yapılmayacaklar:** `eval`, dinamik `include`, kullanıcı verisini dosya yolunda kullanmak, `serialize/unserialize`, admin anahtarını JS'e gömmek, `data/` altına URL ile erişmek, hata ayrıntısı döndürmek, `Access-Control-Allow-Origin: *`.

---

## 6. Vanilla JS panel (`admin/`)

- **Tek sayfa:** `index.html` + `style.css` + `app.js`; harici CDN, font, ikon paketi, framework yok; build yok.
- **Giriş:** Admin anahtarı `sessionStorage`'da; `fetch('api/stats.php', {headers:{'X-Admin-Key':key}})`; 401'de anahtar istenir; anahtar URL'ye yazılmaz.
- **Görünüm:** FlashPorter renkleri (turuncu #f47c22, koyu lacivert, açık tema), kartlar, mobilde tek sütun.
- **Bölümler:**
  1. Özet kartları: toplam oyuncu, oturum, oynama süresi, çökme oranı, açılan başarım, blob MB.
  2. Oyun tablosu: oyun, oyuncu, oturum, ort. süre, ort. FPS, yavaş kare %, çökme %, sürümler, başarım `x/y`.
  3. Başarımlar: oyun/başarım başına oyuncu, açan, %.
  4. Günlük grafik: son 7/14/30/90 gün oturum ve çökme; `<canvas>` veya CSS çubukları.
  5. Problemler + mağaza olayları: son kayıtlar (oyun, tür, zaman).
  6. Tanılama: son blob'lar (oyun, oturum, tür, ad, boyut, tarih); "İndir" düğmesi `fetch('api/blob.php?id=...', {headers:{'X-Admin-Key':key}})` → `Blob` → geçici `<a download>`; içerik sayfada gösterilmez.
- **Filtreler:** oyun, 7/14/30/90 gün; yenile; son güncelleme.
- **Erişilebilirlik/CSP:** `textContent`, `aria-label`, klavye odağı; satır içi `onclick` yok; `Content-Security-Policy: default-src 'self'; img-src 'self' data:`.

---

## 7. Gizlilik (sade)

- Tek anahtar: **"Tanılama verilerini paylaş"**; ilk açılışta bir kez bilgilendirme; varsayılan açık; Ayarlar'dan kapatılınca store hiçbir şey yüklemez.
- Giden veri: rastgele `install_id`, oyun/motor sürümü, oturum/FPS/çökme özeti, `runtime.log`, `stderr.txt`, `crash.txt`, `problem.txt`, `play.txt`, `plays/` içindeki `.sol` kayıtları. MAC/konsol kimliği, kullanıcı adı, ekran görüntüsü yok.
- Sunucuda ham IP yok (yalnız hız sınırı için tuzlu hash); blob'lar yalnız admin anahtarıyla inilir; 90 gün sonra silinir.
- Kullanıcı yerel kopyaları store'dan silebilir; "gönderilecek dosyaları göster" listesi vardır.

---

## 8. Ölçek ve bakım

| Durum | Öneri |
| --- | --- |
| MVP / ilk aylar | SQLite tek dosya veya MySQL; blobs diskte; panel. Kurulum sıfır bağımlılık. |
| Trafik artışı | MySQL/MariaDB + InnoDB; indeksler; `sessions` satır başına güncelleme; `stats.php` yalnız toplam sorguları. |
| Blob birikimi | 10 MB/gün/install kota; 90 gün prune; disk %80 uyarısı; gerekirse `data/blobs` ayrı diske/alta birime taşınır. |
| Yedek | SQLite dosyası (ve WAL) + `data/blobs/`; MySQL `mysqldump`; yedek web kökü dışında. |
| Bakım | `prune.php` (cron veya istek içi); `health.php`; bozuk blob satırı `blob.php` 404 + admin uyarısı. |

---

## 9. Uygulama aşamaları

| Aşama | İş | Kabul ölçütü |
| --- | --- | --- |
| **0 — İskelet** | `config.example.php`, `_db.php`, `schema.sqlite.sql`, `schema.mysql.sql`, `health.php`, `.htaccess`, `data/` | `health.php` `db:true, writable:true`; `data/` web'den 403/404; `php -l` temiz; SQLite ve MySQL'de şema kuruluyor |
| **1 — Ingest** | `ingest.php`: doğrulama, hız sınırı, transaction, `sessions`/`problems`/`store_events` | Geçerli parti 202; geçersiz alan 422; iri gövde 413; 61. istek 429; aynı oturum güncelleniyor; `store` olayları ayrı tabloda |
| **2 — Blob** | `upload.php` + `blob.php` + kota + disk kontrolü + `blobs` tablosu | Gzip'li `runtime.log`/`play.txt`/`.sol` yükleniyor; aynı SHA duplicate; 256 KB üstü 413; gzip bombası 422; admin indiriyor |
| **3 — Başarımlar** | `achievements.php` + `achievement_unlocks` + topluluk yüzdeleri | Aynı install iki kez sayılmıyor; yeni ID ekleniyor; hash uyuşmazlığı raporlanıyor |
| **4 — Panel** | `stats.php` + `admin/` vanilla JS + tanılama indirme | Anahtarsız 401; panelde oyun/başarım/günlük seri/blob listesi; harici istek yok |
| **5 — Store/oyun bağlantısı** | Store yükleyici + oyun `telemetry/<sid>.jsonl` yazımı + `dataRoot` taraması (telemetri raporu) | Yerel PHP'de uçtan uca: oyun yazar → store gönderir → panelde görünür; anahtar kapalıyken hiçbir istek yok |
| **6 — Sertleştirme** | `prune.php`, disk uyarısı, yedek talimatı, Nginx örneği, MySQL canlı test | 90 gün budama; disk dolu senaryosu; yedekten geri yükleme |

### Test listesi (özet)

- `php -l`; SQLite ve MySQL ile ayrı `health.php`/`ingest.php`/`upload.php` testleri; `php -S` (not: `.htaccess` okumaz; Apache/Nginx'te ayrıca test).
- İstek: boş gövde, bozuk JSON, 65 KB gövde, 51 olay, bilinmeyen oyun/alan, negatif/çok büyük sayı, yanlış `install`/`sid` biçimi.
- Hız sınırı: aynı IP'den 61 istek → 429; farklı IP → geçer.
- Admin: anahtarsız/yanlış → 401; doğru → 200; 10 yanlış denemeden sonra gecikme.
- Eşzamanlılık: iki paralel `ingest` → kayıp yok; iki paralel `achievements` → tekil oyuncu şişmiyor; SQLite `database is locked` yok (WAL + busy_timeout).
- Blob: aynı dosya iki kez → duplicate; farklı dosya → yeni satır; kota aşımı 429; disk %80 → 503.
- Budama: 91 günlük oturum/blob silinir; 89 günlük kalır; `installs` 180 gün.
- Gizlilik: DB'de ham IP yok; panel yanıtında `install_id` yok; blob doğrudan URL'den 403/404.

---

## 10. Açık sorular

1. Varsayılan DB: SQLite mı, MySQL mi? (Öneri: kod ikisini de destekler; hostingde MySQL varsa MySQL, yoksa SQLite.)
2. Uç adresi: mevcut PHP hostingde `/flashporter/api/` mi, ayrı alt alan adı mı?
3. `data/` web kökü dışına alınabiliyor mu? Alınamıyorsa yalnız `.htaccess` + yedek.
4. Admin paneli tek anahtar mı, yoksa salt-okunur genel özet sayfası da olacak mı? (Öneri: yalnız admin.)
5. Saklama: metrik + blob 90 gün, install eşlemesi 180 gün onaylanıyor mu?
6. İlk sürümde store da kendi dağıtım olaylarını göndersin mi? (Öneri: evet, `source:"store"`.)
