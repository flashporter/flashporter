# Flash online (ağ) özellikleri — audit raporu

**Tarih:** 2026-12-02. **Kapsam:** Flash/AS3 online (ağ) özellikleri ve 3DS portu için eksikler.

## 1. Flash online özellikleri neler?

| Özellik | Flash API | Ne yapar | 3DS'te durum |
|---|---|---|---|
| HTTP istekleri | `URLLoader`, `URLRequest`, `URLVariables` | GET/POST, dosya yükleme | ⚠️ Kısmen (sadece yerel dosyalar) |
| TCP soket | `Socket`, `XMLSocket` | Ham TCP bağlantısı | ❌ Yok |
| Streaming video | `NetConnection`, `NetStream`, `Video` | RTMP/HTTP video | ❌ Yok |
| Uzak paylaşımlı nesneler | `SharedObject.getRemote()` | Sunucu tarafı veri | ❌ Yok |
| AMF remoting | `NetConnection.call()` | Sunucu fonksiyon çağrısı | ❌ Yok |
| P2P | `NetConnection` + RTMFP | Peer-to-peer | ❌ Yok |
| Dosya yükleme/indirme | `FileReference`, `FileReferenceList` | Upload/download | ⚠️ Stub (hiçbir şey yapmıyor) |
| JavaScript köprüsü | `ExternalInterface` | SWF↔JS iletişim | ❌ 3DS'te anlamsız |
| SWF'ler arası iletişim | `LocalConnection` | Aynı makinedeki SWF'ler | ❌ 3DS'te anlamsız |

## 2. Mevcut oyunlarda kullanım analizi

23 Flixel oyunu üzerinde analiz yapıldı. Sonuçlar:

| Özellik | Kullanan oyunlar | Gerçek kullanım | 3DS'te durum |
|---|---|---|---|
| URLLoader/URLRequest (ağ) | blockscometh, zfstarlingtd, anodyne, kingdom | Online skor tablosu, leaderboard, reklam, mağaza linki | ❌ Yok (sadece yerel dosyalar) |
| SharedObject.getLocal | 18+ oyun | Yerel kayıt (save) | ✅ Destekleniyor |
| SharedObject.getRemote | Hiçbir oyun | Uzak kayıt | ❌ Kullanılmıyor |
| FileReference | blockscometh, snailiad | Dosya açma/kaydetme dialogu (ağ değil) | ⚠️ Stub |
| LocalConnection | blockscometh, snailiad | SWF'ler arası iletişim (oyun ↔ skor modülü) | ❌ 3DS'te anlamsız |
| ExternalInterface | blockscometh, snailiad, fearless | JS köprüsü (import edilmiş ama instantiate edilmemiş) | ❌ 3DS'te anlamsız |
| NetConnection/NetStream | zfstarlingtd (sadece import) | Video streaming (instantiate edilmemiş) | ❌ Kullanılmıyor |
| Socket/XMLSocket | Hiçbir oyun | Ham TCP | ❌ Kullanılmıyor |

### Ağ URL'leri (gerçek kullanım)
- **blockscometh**: swfstats.com (leaderboards/getfb.aspx, leaderboards/save.aspx, leaderboards/get.aspx), gamesbutler.com (HighScoreModule), halfbot.com (scoreUpload)
- **zfstarlingtd**: http://test/ok, http://test/fail (test endpoint'leri)
- **anodyne**: https://store.steampowered.com/app/877810 (Steam store link)
- **kingdom**: http://link.mochiads.com/linkping.swf (Mochi ads)

## 3. 3DS'te yapılabilir mi?

### 3DS network altyapısı
- **libctru** (devkitPro): `socInit`, `socket`, `connect`, `send`, `recv`, `httpcOpenContext`, `gethostbyname`, `threadCreate`
- **Ad-hoc WiFi**: İki 3DS doğrudan bağlanır (router gerekmez)
- **Local wireless**: Nintendo'nun yerel kablosuz protokolü
- **HTTPS**: `sslcInit` ile TLS (sınırlı)

### Çözüm planı

| Özellik | Zorluk | Öncelik | Çözüm |
|---|---|---|---|
| HTTP (URLLoader) | Düşük | P2 | 3DS HTTP servisi (`httpc`) ile GET/POST |
| FileReference (dosya dialogu) | Orta | P3 | SD kart dosya seçici |
| Socket/XMLSocket | Orta | P3 | 3DS BSD soketleri |
| NetConnection/NetStream/Video | Çok zor | P4/kapsam dışı | RTMP implementasyonu + MVD |
| SharedObject (remote) | Zor | P4 | WebSocket/long-polling |
| ExternalInterface | Anlamsız | Kapsam dışı | — |
| LocalConnection | Anlamsız | Kapsam dışı | — |

### Somut ilk adım (HTTP)
1. **C tarafı**: `platform/3ds/http.c` — `httpc` ile GET/POST fonksiyonu
2. **Native binding**: `lib_native/NativeHttp.as` — AS3 deklarasyonu
3. **URLLoader.as güncelleme**: ağ URL'si kontrolü + NativeHttp çağrısı
4. **Test**: blockscometh'in leaderboard URL'lerini test et

### Zorluklar
- 3DS `httpc` servisi homebrew'de kullanılabilir ama SSL (https) desteği sınırlı
- Ağ gecikmesi: 3DS WiFi yavaş, timeout gerekir
- Thread: HTTP isteği ana thread'de yapılırsa oyun donar → ayrı thread veya async
- Response format: XML veya JSON parsing (as3-js playerglobal'da var ama bizde eksik)

## 4. Online skor tablosu / leaderboard

### Mevcut kullanım
- **blockscometh**: swfstats.com (leaderboards/getfb.aspx, leaderboards/save.aspx, leaderboards/get.aspx), gamesbutler.com (HighScoreModule), halfbot.com (scoreUpload)
- **zfstarlingtd**: test endpoint'leri (http://test/ok, http://test/fail)
- **anodyne**: Steam store link
- **kingdom**: Mochi ads link

### 3DS'te yapılabilir mi?
**Evet**, HTTP GET/POST ile. 3DS `httpc` servisi ile:
1. `URLLoader.load()` → 3DS HTTP GET/POST
2. Response body → `data` property (text veya ByteArray)
3. `Event.COMPLETE` / `IOErrorEvent.IO_ERROR` dispatch

### Somut plan
1. `platform/3ds/http.c` — httpc GET/POST
2. `platform/host/http.c` — host stub (offline) veya libcurl
3. `flash/http.c` + `flash/http.h` — SoundBackend pattern'i
4. `lib_native/NativeHttp.as` — AS3 deklarasyonu
5. `URLLoader.as` güncelleme — ağ URL kontrolü
6. `model.py` — NativeHttp builtin class
7. `port.py` — http.c build listesine ekleme
8. Test: blockscometh leaderboard

### Öncelik
- **P2**: HTTP (URLLoader) — en kolay ve en faydalı
- **P3**: FileReference (dosya dialogu) — SD kart ile
- **Kapsam dışı**: LocalConnection, ExternalInterface, NetConnection/NetStream, Socket (3DS'te anlamsız veya kullanılmıyor)

## 5. Split-screen için gerçek zamanlı multiplayer

### Mevcut durum
`splitscreen-3ds` zaten var. Flixel birden fazla kamera destekliyor. Tek cihaz, iki oyuncu, iki view.

### Gerçek zamanlı multiplayer (iki cihaz)
- **Mümkün ama çok zor**: UDP/TCP ile state sync, latency compensation, rollback netcode
- **3DS homebrew'de örnekler var**: 3DSnake, Smash Bros. style, libts3ds (Tailscale VPN)
- **libctru** soket API'si: `socInit`, `socket`, `connect`, `send`, `recv`, `httpc`, `threadCreate`
- **Zorluklar**: matchmaking yok, test etmek zor (iki cihaz), oyun mantığı değişikliği gerekir

### Önerilen yaklaşım
1. **Split-screen** (mevcut, çalışıyor) — port/ override ile genişletilebilir
2. **Asenkron multiplayer (skor tablosu)** — HTTP ile (P2)
3. **Gerçek zamanlı multiplayer** — UDP + ad-hoc WiFi (P3, basit oyunlarla başlanabilir)

### Somut ilk adım (gerçek zamanlı)
1. Network runtime katmanı (`platform/3ds/net.c`): UDP soketleri, paket serileştirme, thread yönetimi
2. Port/ override'lar: input handling, frame update, draw fonksiyonları
3. Test: iki Azahar instance veya iki 3DS cihazı

## 6. Basit PHP + SQL leaderboard sistemi (onerilen cozum)

### Mimari

```
3DS Oyun (blockscometh)
  URLLoader.load("http://server/score.php")
        |
        v
PHP Backend (Apache/Nginx + PHP)
  - score.php (skor gonder/al)
  - leaderboard.php (skor tablosu)
        |
        v
SQLite veya MySQL
  - scores tablosu
```

### SQL semasi (SQLite - en basit)

```sql
CREATE TABLE IF NOT EXISTS scores (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    game TEXT NOT NULL,
    player TEXT NOT NULL,
    score INTEGER NOT NULL,
    date TEXT DEFAULT (datetime('now'))
);
CREATE INDEX idx_game_score ON scores(game, score DESC);
```

### PHP backend (score.php)

```php
<?php
header('Content-Type: text/plain; charset=utf-8');
header('Access-Control-Allow-Origin: *');
$db = new PDO('sqlite:' . __DIR__ . '/scores.db');
$db->setAttribute(PDO::ATTR_ERRMODE, PDO::ERRMODE_EXCEPTION);
$db->exec('CREATE TABLE IF NOT EXISTS scores (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    game TEXT NOT NULL,
    player TEXT NOT NULL,
    score INTEGER NOT NULL,
    date TEXT DEFAULT (datetime(\'now\'))
)');
$action = $_GET['action'] ?? 'get';
$game = $_GET['game'] ?? '';
if ($action === 'submit') {
    $player = $_GET['player'] ?? 'anonymous';
    $score = (int)($_GET['score'] ?? 0);
    if ($score < 0 || $score > 999999999) { echo 'ERROR: invalid score'; exit; }
    $stmt = $db->prepare('SELECT date FROM scores WHERE game=? AND player=? ORDER BY id DESC LIMIT 1');
    $stmt->execute([$game, $player]);
    $last = $stmt->fetchColumn();
    if ($last && (time() - strtotime($last)) < 10) { echo 'ERROR: rate limited'; exit; }
    $stmt = $db->prepare('INSERT INTO scores (game, player, score) VALUES (?,?,?)');
    $stmt->execute([$game, $player, $score]);
    echo 'OK';
} elseif ($action === 'get') {
    $limit = min((int)($_GET['limit'] ?? 10), 100);
    $stmt = $db->prepare('SELECT player, score, date FROM scores WHERE game=? ORDER BY score DESC LIMIT ?');
    $stmt->execute([$game, $limit]);
    $rows = $stmt->fetchAll(PDO::FETCH_ASSOC);
    foreach ($rows as $i => $r) {
        echo ($i+1) . '|' . $r['player'] . '|' . $r['score'] . '|' . $r['date'] . "\n";
    }
} else {
    echo 'ERROR: unknown action';
}
?>
```

### AS3/Flash tarafı (URLLoader)

```actionscript
// Skor gonderme
var req:URLRequest = new URLRequest("http://server/score.php?action=submit&game=blockscometh&player=player1&score=12345");
var loader:URLLoader = new URLLoader();
loader.load(req);

// Skor tablosu okuma
var req2:URLRequest = new URLRequest("http://server/score.php?action=get&game=blockscometh&limit=10");
var loader2:URLLoader = new URLLoader();
loader2.load(req2);
loader2.addEventListener(Event.COMPLETE, function(e:Event):void {
    var lines:Array = String(loader2.data).split("\n");
    for each (var line:String in lines) {
        var parts:Array = line.split("|");
        if (parts.length >= 3) {
            trace(parts[0] + ". " + parts[1] + " - " + parts[2]);
        }
    }
});
```

### Avantajlari (GitHub'a gore)

| Ozellik | PHP+SQL | GitHub |
|---|---|---|
| Kurulum | Cok basit (shared hosting) | GitHub Actions + Pages |
| Maliyet | Ucretsiz (shared hosting) veya cok ucuz | Ucretsiz (sinirli) |
| Gecikme | Dusuk (dogrudan DB) | Yuksek (GitHub Actions tetiklenme) |
| Eszamanlilik | MySQL/SQLite ile guvenli | Git push conflict riski |
| Anti-cheat | Sunucu tarafinda dogrulama | GitHub Action'da dogrulama |
| Rate limiting | Kolay (PHP'de) | GitHub Actions rate limit |
| Bakim | Basit (tek PHP dosyasi) | Karmasik (YAML + script) |

### Somut plan

1. Sunucu: Basit bir PHP hosting (shared hosting, ~$3/ay) + SQLite
2. Backend: score.php (tek dosya, GET/POST)
3. 3DS tarafı: HTTP support (httpc) implementasyonu
4. Oyun entegrasyonu: blockscometh'in swfstats.com URL'lerini kendi sunucuya yonlendir (port/ override ile URL degistirme)
5. Test: blockscometh'in leaderboard'unu test et

### 3DS HTTP support (gereken implementasyon)

- platform/3ds/http.c - httpc GET/POST
- platform/host/http.c - host stub (offline) veya libcurl
- flash/http.c + flash/http.h - SoundBackend pattern'i
- lib_native/NativeHttp.as - AS3 deklarasyonu
- URLLoader.as guncelleme - ag URL kontrolu
- model.py - NativeHttp builtin class
- port.py - http.c build listesine ekleme

## 7. Özet

- HTTP (URLLoader): P2 öncelik, en kolay ve en faydalı. 3DS httpc servisi ile yapılabilir.
- FileReference: P3, SD kart dosya seçici ile.
- Socket/XMLSocket: P3, 3DS BSD soketleri ile.
- NetConnection/NetStream/Video: P4/kapsam dışı (RTMP çok karmaşık).
- SharedObject (remote): P4 (WebSocket/long-polling).
- ExternalInterface, LocalConnection: kapsam dışı.
- Split-screen: zaten var, Flixel destekliyor.
- Gerçek zamanlı multiplayer: P3, UDP + ad-hoc WiFi + port/ overrides.

| Özellik | 3DS'te yapılabilir mi? | Öncelik | Çözüm |
|---|---|---|---|
| HTTP (URLLoader) | ✅ Evet | P2 | 3DS HTTP servisi (httpc) |
| FileReference (dosya dialogu) | ✅ Evet | P3 | SD kart dosya seçici |
| Socket/XMLSocket | ⚠️ Kısmen | P3 | 3DS BSD soketleri |
| NetConnection/NetStream/Video | ❌ Çok zor | P4/kapsam dışı | RTMP implementasyonu + MVD |
| SharedObject (remote) | ❌ Zor | P4 | WebSocket/long-polling |
| ExternalInterface | ❌ Hayır | Kapsam dışı | — |
| LocalConnection | ❌ Hayır | Kapsam dışı | — |
| Split-screen | ✅ Zaten var | — | Flixel birden fazla kamera |
| Gerçek zamanlı multiplayer | ⚠️ Zor ama mümkün | P3 | UDP + ad-hoc WiFi + port/ overrides |

**Sonuç:** 3DS'te online özellikler **kısmen** yapılabilir. HTTP en kolay ve en faydalı (P2).
Gerçek zamanlı multiplayer basit oyunlarla başlanabilir (P3). Çoğu Flash oyunu kendi dosyalarını
okuyor; online özellikler nadir ama blockscometh gibi oyunlar leaderboard kullanıyor. Gelecekte çok
oyunculu oyunları dönüştürmek için HTTP + UDP + socket desteği eklenebilir.
