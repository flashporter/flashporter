# Büyük projeler planı — eksik API'ler, AS2 desteği, online

**Tarih:** 8 Aralık 2026. Bu, üç büyük açık alanın tek sıraya konmuş planıdır; ayrıntılı
kaynaklar: [AS2 vs AS3](../topics/AS2_VS_AS3.md), [online audit](../topics/FLASH_ONLINE_FEATURES_AUDIT.md),
[API kaydı](../../tools/api_registry/flash_api.json), [eksik API envanteri](../converters/missing_flash_api.csv),
[as2c eksikleri](../converters/AS2C_GAP_REPORT.md), [Stage3D planı](STAGE3D_PLAN.md).

Kural: her aşama bir kabul ölçütüyle kapanır. Bir oyunun kodu değiştirilmez; eksik bir davranış
çeviricide, runtime'da veya Flash katmanında genel bir değişiklikle kapanır. Sayılar bir tahmindir,
iş yapıldıkça bu belgede güncellenir.

## 0. Öncelik

| Proje | Bugünkü durum | Öncelik | İlk adım |
| --- | --- | --- | --- |
| Online: HTTP | `URLLoader` yalnız yerel dosya okuyor | **P2** | `platform/3ds/http.c` + `host/http.c` + `URLLoader` ağ yolu |
| Eksik API'ler | 217 sınıf: 149 implemented, 31 partial, 37 unsupported | **P2** (triyaj), sonra kullanıma göre | 76 sınıflık envanteri gerçek kullanıma göre ayır |
| AS2 / AVM1 | Yok (`AS2_API_GAPS`), kayıt: `AS2_VS_AS3.md` | **P4** (önce karar denemesi) | Flash Cat gibi bir AS2 SWF üzerinde A/B denemesi |
| Online: soket / multiplayer | Yok | **P3** | HTTP bittikten sonra `Socket`/`XMLSocket` |
| Online: remote SharedObject / NetConnection | Yok | **P4 / kapsam dışı** | ancak gerçek bir oyun isterse |
| Metin girişi (TextField) | Yazma yolu yok; `maxChars`/`restrict` uygulanmıyor | **P3** | 3DS `swkbd` + girdi yolu (bölüm 4) |

Sıra: HTTP → API triyajı → FileReference/soket → AS2 kararı → multiplayer. AS2 ve multiplayer büyük
işlerdir; 23 oyunun mevcut hattını bozmadan yapılmalıdır.

## 1. Eksik Flash API'leri

### Bugünkü durum

- API kaydı 217 sınıf: **149 implemented, 31 partial, 37 unsupported** (`api` testi).
- [missing_flash_api.csv](../converters/missing_flash_api.csv): **76 sınıf** (20 High, 44 Medium, 12 Low);
  her satırda onu kullanan oyunlar var.
- Unsupported'lar arasında `flash.utils.Proxy` (12 oyunun kaynağında görünüyor), `SimpleButton` (5),
  `StyleSheet`, `GraphicsPath`, gradient dolgular, `Socket`/`XMLSocket`, `Stage3D`, `Camera`,
  `Microphone`, `PrintJob`, `TextSnapshot`, `TextRenderer`, `UncaughtErrorEvent` var.
- Partial'lar arasında `ExternalInterface`, `URLStream`, `URLVariables`, `Timer`, `Sound`/`Video`,
  filtreler, `Matrix3D`, `Capabilities`, `Security`, `XMLNode` var.

8 Aralık triyajı: envanterdeki yüksek öncelikli sınıflar 23 oyunun üretilen C'sine **bağlanmıyor** -
`SimpleButton`, `Proxy`, `StyleSheet`, `TextSnapshot`, `GraphicsSolidFill`, `GraphicsStroke` için
`_class` sembolü 0 oyunda var; bu adlar yalnız oyunların özgün kaynaklarında import olarak geçiyor.
Yani bugünkü oyunlar bunları çalıştırmıyor; gerçek ihtiyaç yeni oyunlardan (özellikle AS2/Starling
hattından) gelir. `missing_flash_api.csv` "used_by_games" sütunu bu yüzden "kullanan" değil
"kaynağında geçen" diye okunmalı.

### Aşamalar

1. **Triyaj (küçük):** her sınıf için üç soruyu yanıtla: oyunlar onu gerçekten çağırıyor mu (yalnız
   `import` mı), eksik üye hangisi (`gen_report.txt`, `api_report.py`), eksikse oyun ne görüyor
   (`AS2C_MISSING_API` mı, sessiz stub mı). Sonuç: `used`, `import-only`, `unused` listeleri.
2. **Yüksek kullanımlı sınıflar:** `Proxy`, `SimpleButton`, `StyleSheet`, `GraphicsPath` ve gradient
   dolgular. Her biri için karar: AS3 kütüphanesinde gerçek uygulama, C'de uygulama ya da açıkça
   "desteklenmiyor" hatası. Sessiz boş stub bırakılmaz.
3. **Partial'ları kapat:** `URLStream` (ikili okuma), `URLVariables`, `Timer`, `Matrix3D` gibi
   sınıflarda eksik üyeleri ya tamamla ya `unsupported` olarak işaretle.
4. **Platforma bağlı olanlar:** `Camera`, `Microphone`, `PrintJob`, `StageVideo` gibi 3DS'te anlamı
   olmayanlar için Flash'ın kendi davranışı: anlamlı hata ya da no-op.
5. **Stage3D/Starling:** ayrı plan ([STAGE3D_PLAN.md](STAGE3D_PLAN.md)); buraya dahil değil.

### Kabul ölçütü

- `api` testi: her `implemented` üyenin geçen bir testi var; her `partial`/`unsupported` sınıfın neden
  böyle olduğu kayıtta yazılı.
- `missing_flash_api.csv`'deki her sınıfın durumu belli (uygulandı / açıkça desteklenmiyor / kapsam dışı).
- Bir oyun eksik API'ye çarptığında sessizce yanlış çalışmıyor: `AS2C_MISSING_API` ile adı ve nedeni
  görünüyor.

### Riskler

- 76 sınıfın hepsi gerçekten gerekli değil; kullanım triyajı yapılmadan hepsini uygulamak boşa iş.
- `Proxy` gibi bazıları dil düzeyinde davranış ister (dinamik dispatch), tek sınıf eklemekle olmaz.

## 2. AS2 / AVM1 desteği

### Bugünkü durum

FlashPorter AS3/AVM2 hedefliyor; AS2/AVM1 desteği yok. AS2 oyunları Flash Player'da AVM1'de, AS3 oyunları
AVM2'de çalışır; iki dil, iki API, iki display modeli. Ayrıntılı karşılaştırma:
[AS2 vs AS3](../topics/AS2_VS_AS3.md).

### Üç yol

- **Yol A:** AS2 kaynağını AS3'e çevir, sonra mevcut as2c ile çevir. Avantaj: mevcut altyapı.
  Dezavantaj: prototype tabanlı nesneler, `_root`/`_parent`, onPress olayları ve AS2 XML'i AS3'e çevirmek
  anlamsal farklar yüzünden zor.
- **Yol B:** as2c'ye AS2/AVM1 desteği ekle: AVM1 bytecode çözücü + AVM1 runtime + AS2 API kütüphanesi.
  En doğru yol ama yeni bir altyapı.
- **Yol C:** FFDec ile AS2'yi AS3'e decompile etmek: mümkün değil (FFDec AS2'yi AS2 olarak decompile eder,
  AVM1 bytecode'u AVM2'ye çevirmez).

**Düzeltme (12 Aralık 2026): Yol B'nin mimarisi ince adaptör.** Ayrı bir AS2 runtime'ı yerine mevcut
runtime üzerinde çift API yüzeyi: property alias'ları, tek listener listesi, tek XML ağacı, tek Sound
struct'ı ([AS2 vs AS3](../topics/AS2_VS_AS3.md) §6). Seçilme gerekçesi **bakımın daha kolay olmasıdır**:
her özellik tek kez uygulanır, iki API yüzeyi aynı veriye erişir ve iki runtime'ı senkron tutma yükü
doğmaz. Ayrıntı: [AS2_PLAN.md](AS2_PLAN.md) §2.

### Öneri ve karar denemesi

Önce **Yol A vs Yol B karar denemesi** (zaman kutusu: birkaç gün). Denemede:

1. Gerçek bir AS2 SWF seç (aday: Flash Cat'in gömülü v8/AS2 SWF'i ya da basit bir AS2 demo).
2. SWF'i FFDec ile AS2 kaynağına aç; kaç sınıf, kaç frame script, hangi AS2 API'leri kullanılıyor say.
3. Yol A için: kaç dosyanın elle/otomatik dönüştürülmesi gerektiğini ölç.
4. Yol B için: AVM1 opcode histogramını çıkar; kaç opcode, kaç API.
5. Karar: en az bir oyunu PC'de çalıştırabilen yol kazanır.

### Yol B'nin aşamaları (önerilen yol)

1. **AVM1 çözücü:** SWF etiketlerinden bytecode, sabit havuzlar, frame scriptleri.
2. **AVM1 runtime:** yığın makinesi, prototype tabanlı nesneler, `_root`/`_parent`/`_level`, `onEnterFrame`,
   `onPress` gibi olaylar.
3. **AS2 API alt kümesi:** `MovieClip`, `TextField`, `Sound`, `Key`, `Mouse`, `Stage`, `XML`, `LoadVars`,
   `SharedObject` (yerel), `LocalConnection` (gerekirse).
4. **Display list / timeline:** MovieClip merkezli zaman çizelgesi, mevcut Flash katmanına bağlanır.
5. **Bir oyunu uçtan uca çalıştır**, testleri yaz (AS2 dil testleri + oyun senaryosu).

### Kabul ölçütü

- Bir AS2 oyunu PC'de ve Azahar'da açılış ekranından oynanışa geçiyor.
- AS2 test seti (dil ve API davranışları) geçiyor.
- AS3 oyunlarının testleri değişmemiş şekilde geçiyor (iki hat yan yana).

### Riskler

- İnce adaptör bakım yükünü azaltır (gerekçe: bakım kolaylığı), ama AVM1 semantiği ve geniş AS2 API
  yüzeyi ayrı bir uzmanlık ister; iki test dünyası ayrı kalır.
- AS2 API'si geniş ve oyunlar eski; bir oyunun çalışması diğerini göstermez.
- Yol A'nın otomatik çevirisi ne kadar iyi olursa olsun elle düzeltme ister.

Ayrıntılı mühendislik planı (mimari, aşamalar, testler): [AS2_PLAN.md](AS2_PLAN.md).

## 3. Online (ağ) özellikleri

### Bugünkü durum

- `URLLoader`/`URLRequest` yalnız yerel dosyaları okuyor; ağ URL'si yok.
- `SharedObject` yerel kayıt çalışıyor; uzak kayıt yok.
- `Socket`, `XMLSocket`, `NetConnection`, `NetStream` yok.
- Oyunlarda gerçek kullanım: blockscometh (leaderboard URL'leri), zfstarlingtd (test uçları),
  anodyne (Steam mağaza linki), kingdom (Mochi reklam linki).
- Ayrıntılı analiz ve örnek PHP+SQL leaderboard: [online audit](../topics/FLASH_ONLINE_FEATURES_AUDIT.md).

### Aşamalar

1. **HTTP (P2, ilk iş):**
   - `platform/3ds/http.c`: `httpc` ile GET/POST; timeout, iptal, ana iş parçacığını bloklamama.
   - `platform/host/http.c`: PC'de aynı arayüz (libcurl ya da test sunucusu için basit soket).
   - `flash/http.c` + `flash/http.h`: `sound_backend` deseninin aynısı.
   - `tools/as2c/lib_native/NativeHttp.as`: AS3 bildirimi.
   - `URLLoader.as`: ağ URL'sini yerelden ayır, `COMPLETE`/`IOErrorEvent` gönder, `data` metin/ByteArray.
   - `model.py` kaydı ve `port.py` derleme listesi.
   - Test: PC'de yerel bir HTTP sunucusu (GET/POST, 404, timeout) + blockscometh leaderboard.
2. **FileReference (P3):** SD kart dosya seçici; dosya aç/kaydet.
3. **Socket / XMLSocket (P3):** BSD soketleri; önce basit bir echo testi.
4. **Gerçek zamanlı multiplayer (P3, sonra):** UDP + ad-hoc WiFi; input/state senkronu ve
   gecikme telafisi oyunun kodunu değiştirmeden zor; önce basit bir iki oyunculu deneme.
5. **Remote SharedObject / NetConnection / video (P4):** ancak gerçek bir oyun isterse.

### Kabul ölçütü

- `URLLoader` GET/POST'u PC'de ve Azahar'da yerel sunucuya karşı çalışıyor; hata yolları
  (`404`, zaman aşımı, bağlantı yok) doğru olayı gönderiyor.
- blockscometh skor gönder/oku akışı yerel sunucuda çalışıyor.
- HTTP sırasında oyun karesi durmuyor (ayrı iş parçacığı ya da asenkron servis).
- `Socket` için en az bir echo testi PC'de geçiyor.

### Riskler

- 3DS'te TLS sınırlı; `https` isteyen oyunlar (anodyne'in mağaza linki) açıkça başarısız olmalı.
- Ağ gecikmesi ve SD kart yavaşlığı; timeout ve iptal şart.
- Sunucu tarafı (leaderboard) ayrı bir iş: PHP+SQL örneği online auditinde.

## 4. Metin girişi (TextField)

### Bugünkü durum

- `TextField` üzerinde yazma yolu yok: `TextFieldType.INPUT` alanları veri kabul etmiyor; `maxChars`,
  `restrict`, odak, `TEXT_INPUT`/`CHANGE` olayları uygulanmıyor.
- Kullananlar: blockscometh ve kingdom `FlxInputText`, anodyne/fearless/kingdom debug `WatchEntry`,
  snailiad'ın `IUITextField` arayüzü.
- 3DS'te fiziksel klavye yok; D-pad ile harf seçmek pratik değil. Doğru yol 3DS yazılım klavyesi
  (libctru `swkbd`).

### Aşamalar

1. **Girdi yolu (çekirdek):** odaklanan `TextField`'i belirle, tuş/`TEXT_INPUT` üret, `text` ve
   `selection` güncelle, `maxChars`/`restrict` uygula.
2. **3DS klavyesi:** `type == INPUT` ve odaklanınca `swkbd` aç, sonucu girdi yoluna ver. PC'de test
   için basit bir metin kaynağı (test betiği).
3. **Olaylar ve seçim:** `CHANGE`/`TEXT_INPUT`, `setSelection`, `replaceText` ile bütünlük.
4. **Oyun testleri:** blockscometh/kingdom isim girişi, debug konsolu.

### Kabul ölçütü

- `FlxInputText` ile bir isim yazılıp okunabiliyor; `maxChars` ile kesiliyor, `restrict` yalnız izinli
  karakterleri alıyor.
- PC ve Azahar'da aynı sonuç.

### Riskler

- 3DS yazılım klavyesi Azahar'da desteklenmiyor olabilir; gerçek cihaz gerekebilir.
- Oyunların metin alanını yeniden çizmesi gerekir (genişlik/selection değişince).

## 5. Karar bekleyenler

### 5.1 Unicode `i` katlaması (RegExp)

Bugün `RegExp.as` `fold()` yalnız ASCII + Latin-1'i katlıyor; `String.toLowerCase`/`toUpperCase`
de yalnız ASCII (RF-08).

- **A. Şimdiki (Latin-1):** ek maliyet yok. Türkçe `ç ö ü` gibi Latin-1 harfleri çalışır;
  `ğ ş ı İ` (Latin Extended-A) çalışmaz.
- **B. Latin Extended-A tablosu ekle (önerilen):** U+0100–017F eşlemeleri (~128 giriş, küçük bir
  tablo). Türkçe harflerin tamamı kapsanır; `i`/`İ` ve `ı`/`I` davranışı Unicode basit katlamasına
  göre yazılır ve `T_RegExp` ile sınanır. **(Uygulandı, 8 Aralık: `RegExp.as` `FOLD_EXT`, `unicodedata`
  ile üretildi; ğ/Ğ ve ş/Ş eşleşiyor, ı/I Unicode varsayılanına göre eşleşmiyor.)**
- **C. Tam Unicode basit katlama:** Unicode CaseFolding verisinden üretilen tablo (birkaç yüz
  aralık). En doğru, en büyük; `toLowerCase`/`toUpperCase` de bundan yararlanır. **(Uygulandı,
  8 Aralık: `RegExp.as` `FOLD`, 189 aralık; yalnız RegExp'te - `toLowerCase/toUpperCase` hâlâ ASCII.)**

Karar: B ile başla, C yalnız gerçek bir oyun ihtiyaç duyarsa. Veri elle değil, `tools/` altında
bir üreticiyle (Python `unicodedata`) yapılmalı.

### 5.2 computeSpectrum

Bugün no-op; ses backend'i PCM vermiyor (3DS DSP donanımı çözüyor).

- **A. Yazılım karıştırıcı:** her sesin çözülmüş PCM'ini tut, karede karıştır, FFT yap. Doğru
  sonuç; bellek/CPU maliyeti ve ses mimarisinde büyük değişiklik.
- **B. Yalnız "ses yokken sıfır" davranışı:** Flash ses çalmıyorken ByteArray'i sıfırlarla
  doldurur. Küçük ve doğru bir kısım; çalan sesin spektrumu yine yanlış olur. **(Uygulandı, 8 Aralık:
  `SoundMixer.as` 1024 float sıfır yazıyor; `T_Spectrum`.)**
- **C. Ertelenmiş bırak:** şimdiki durum.

Karar: oyunlardan biri gerçek bir spektrum istemedikçe C; istenirse önce B, gerçek görselleştirme
gerekirse A.

## 6. Bağımlılıklar ve önerilen sıra

1. HTTP (online) — en küçük ve en çok işe yarayan parça.
2. API triyajı + yüksek kullanımlı sınıflar (HTTP'nin `URLRequest`/`URLLoader` yolunu da sağlamlaştırır).
3. FileReference / Socket / multiplayer (istek olursa).
4. AS2 karar denemesi ve ardından gelen hat (uzun vadeli).

Her aşamadan sonra: `python tools/as2c/tests/run_tests.py` ve `python tools/all_games.py check`.
