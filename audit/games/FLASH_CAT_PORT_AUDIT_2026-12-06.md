# Flash Cat — FlashPorter teknik ön inceleme

**Karar:** Bu SWF mevcut FlashPorter hattıyla doğrudan çevrilemiyor. Dosyanın dış kabuğu AS3, gerçek oyun ise gömülü, ActionScript 2 ve timeline ağırlıklı ayrı bir SWF. FlashPorter `as2c` yalnız AS3 → C çeviriyor. Gerçek oyun kaynaklarını `as2c --strict` ile denediğimde araç 46 parse hatası ve 226 çevrilmemiş yer üretti; işlem geçersiz çıktı nedeniyle durdu. Bu, oyunun kodunda 46 hata olduğu anlamına gelmiyor.

## Kaynak ve FFDec yöntemi

- Girdi: `Flash_Cat.swf`, 1.947.220 bayt; SHA-256 `EE0EFC8E4E7B7C70E5F1FF8C62789CFF76BE28B2F6D4D6BB342DFE93ED2F431B`.
- FFDec 26.3.0 kullanıldı. Hem dış SWF hem de iç SWF şu ayarlarla dışa aktarıldı: `-config autoDeobfuscate=1 -exportembed -export script,binaryData,image,sound,font,symbolClass,text`.
- Dış export `211/211` script ve tek `Main_GameFile` binary asset’i ile `OK` tamamlandı. Bu 1.669.092 baytlık asset doğrudan FFDec’e ikinci girdi yapıldığında geçerli, ZLIB sıkıştırılmış CWS SWF olarak okundu; ayrı FFDec export’u `174/174` script ile `OK` tamamlandı. Kaynak SWF’ler değiştirilmedi; ad normalizasyonu gerekmedi.
- FFDec her komutta kullanıcı profili log kilidi için `AccessDeniedException` uyarısı bastı; export komutları yine de exit 0 ve `OK` ile tamamlandı.

## SWF katmanları ve envanter

| Katman | Başlık / kod | FFDec bulgusu |
|---|---|---|
| Dış kabuk | SWF v10; 550×400; 30 FPS; 2 kare | `Main` sınıfı, 211 AS3 script. `Main.init` içindeki `Loader.loadBytes()` gömülü oyunu başlatıyor (`Main.as:142–146`). |
| Gerçek oyun | SWF v8; 550×400; 30 FPS; 140 ana timeline karesi | AS2 sınıf dosyaları, timeline/button action’ları ve gömülü seviye verileri. Flixel sınıfı yok; oyun `com.slide` ve Nitrome’un AS2 sınıflarını kullanıyor. |

İç SWF’nin FFDec içerik export’unda 207 bitmap, 17 ses dosyası, 20 font ve 101 text export’u çıktı. 17 ses dosyasından `-1.wav` 44 baytlık boş placeholder; diğer dosyalar arasında `683_game_music.mp3` ve `684_menu_music.mp3` bulunuyor. Raw tag dump exit 0 ile 7.577 satır verdi: 162 `DefineSprite`, 8 `DefineButton2`, 290 shape, 207 bitmap, 16 `DefineSound`, 121 `SoundStreamHead2`, 68 `FrameLabel`, 100 `DoAction`, 69 `DoInitAction` ve iç içe timeline’larla toplam 3.223 `ShowFrame`. Bu sayımların tamamı alt timeline’ları da içerir; yalnız ana timeline’ın frame sayısı 140’tır.

`-export all` ayrıca denendi. Varsayılan 1 GB Java heap, frame önizlemesi üretirken `OutOfMemoryError: Java heap space` ile durdu. FFDec’in `FFDEC_MEMORY` önerisiyle 2 GB denemesi başladı ve 1.534 sprite frame rasterize edeceğini gösterdi; uzun PNG önizleme işi 232/1.534 karede durduruldu. Bu, SWF sembolü veya script’in kayıp olduğu bulgusu değildir: seçili içerik export’u ve raw tag dump tamamdır. Tüm sprite frame önizlemeleri üretilmiş gibi raporlanmıyor.

## Kod akışı ve işlevler

1. **AS3 kabuk:** `Main.as:127–146` Brass Monkey uygulamasını ve `FCController` arayüzünü kurup `Main_GameFile` baytlarını `Loader` ile yüklüyor. `Main.as:220–226` ivmeölçer açısını hesaplayıp AS2 köprüsüne gönderiyor. `Main.as:178` site kilidi `http://nitrome.com/` ve alt alan adlarını kabul edecek şekilde ayarlı.
2. **Seviye seçimi/yükleme:** ana timeline `frame_115/DoAction.as:1–7` seviye kimliğini ve MD5’li dosya adını hesaplayıp `startGame()` çağırıyor. Seviye verisi uzaktan istenmiyor: `com/slide/LevelData.as:1491,1494` içinde 18 eşleşen hash/XML seviye paketi var; `LevelData.getdata` bunları seçiyor (`:1471`). `SlideGameController.loadLevel/decodeXML` bu XML’i ızgara/genişlik, yol bölünmeleri, konum ve nesne dizilerine dönüştürüyor (`com/slide/SlideGameController.as:75–104`). `frame_115` içindeki `levels/` path değişkeni tek başına dış ağdan XML alındığını göstermiyor.
3. **Oyun döngüsü ve fizik:** `SlideGameController.startGame` `SlideWorld`, `Level` ve `Character` nesnelerini kuruyor (`:139`); `gameLoop` zaman, hareket, fren, zıplama ve silah/ammo durumlarını güncelliyor (`:209`, özellikle `:260–330`). Karakter hareketi/freni/zıplaması/yerçekimi `Character.as:266–547`; perspektif çizimi ve nesne çarpışmaları `Level.as:1261,1438`. `SlideBitmapCacher.cacheTiles` sembolleri `attachMovie` ile sahneye alıp `BitmapData.draw` ile cache’liyor (`:14`); bu yol 3DS performans incelemesi gerektirir.
4. **Kontroller:** sol/sağ ok veya A/D yön; aşağı ok veya S fren; yukarı ok veya W zıplama; Space veya köprüdeki `CHANGE` mevcut silahı/özel hareketi tetikliyor (`SlideGameController.as:260–324`). `Main.key_Up/key_Down/key_Special` bu değerleri köprüden yollar (`Main.as:245–257`). `_global.touchy` açıkken yönlendirme klavye yerine `Character.turnChar()` ve ekran rotasyonuna geçiyor (`SlideGameController.as:268–272`). Port için 3DS tuş eşlemesi ve isteğe bağlı gyro davranışı ayrıca tanımlanmalı.
5. **Kayıt ve çevrimiçi skor:** açılmış seviyeler, ses tercihleri ve skorlar `SharedObject.getLocal` ile saklanıyor (`NitromeGame.as:91,137,375,404` ve devamı). Küresel skor listesi/submit kodu `HiscoreBoard.as:22–41` ve `SubmitButton.as:23–45` içinde `LoadVars.sendAndLoad(...,"POST")` kullanıyor; URL’ler `NitromeGame.as:12–13` üzerinde sabit Nitrome HTTP endpoint’leri. Yerel/3DS port için yerel ilerleme kaydı ve skor ekranı kararı gerekir; web leaderboard bağlantısı bu haliyle taşınamaz.

## Çevirici denemesi

Ham iç SWF’den FFDec’in çıkardığı AS2 script klasörünü `as2c.py --strict` girdisi yaptım; çıktıyı yalnız tanı klasörüne yazdım:

```text
classes written: 143
parse errors: 46
crashed: 0
AS2C_TODO: 226
dynamic names: 198
```

Örnek kök hata `com/slide/SlideGameController.as:1` ve benzer AS2 sınıflarında `expected '{', found '.'`; AS2 sınıf bildirimi `class com.slide...` biçiminde, oysa `as2c` AS3 `package`/class biçimini bekliyor. Beş button action’ında da `on(release)` sözdizimi AS3 sınıf sözdizimi değil. TODO’lar `_root`, `_global`, `_url`, `Key.isDown` ve dinamik MovieClip üye erişimlerini kapsıyor. 143 dosyanın kısmi C çıktısı geçerli port değildir; strict adım başarısız oldu.

Dış AS3 kabuğu ayrı tanı girdisi yapıldığında `345` sınıf üretildi; parse hatası `0`, TODO `7`, dinamik üye sayısı `333` oldu. Bu sonuç oyunun çevrildiğini göstermez: oynanış ve `com.slide` kodu `Loader.loadBytes()` ile getirilen AS2 SWF’de kalır. `port.py gen/check`, PC ekranı/FPS, Azahar veya 3DS/CIA bu denemede çalıştırılmadı.

## Port için gereken kapsam

- FlashPorter’a AS2 sınıf/action ayrıştırma ve AS2 çalışma zamanı eklenmesi; özellikle `_root`/`_global`, `Key`, `MovieClip` timeline/instance/linkage, `attachMovie`, `BitmapData.draw`, `Sound`, timer, `SharedObject`, dinamik property ve eski `LoadVars` çağrıları.
- İç SWF’nin 162 sprite, 8 buton, ana timeline ve frame/action etiketleri için çalıştırılabilir sembol/çocuk eşlemesi. FFDec bu tag’leri görüyor; mevcut AS3 çevirici bunları AS2 oyun mantığına bağlayamıyor.
- 550×400 sahnenin 400×240 üst ekrana nasıl kırpılacağına dair `focus` seçimi; 3DS tuşları ve menü dokunma akışı; 30 FPS hedefi ve bitmap cache/projeksiyon maliyeti için PC/3DS hız ve görüntü doğrulaması.
- Web skor gönderimi/listeleme davranışı için yerel karşılık veya port kapsamı kararı.

FlashPorter yönergesi oyun kodunu yeniden yazmak yerine oyunun kendi ActionScript’ini çevirmeyi şart koşuyor. Bu nedenle Flash Cat için küçük bir `port/` istisnası yeterli değil; AS2 desteği ortak çevirici/runtime kapsamına eklenmeden bu projede dürüst bir çalışan port üretilemiyor.

## Doğrulama sınırı

Bu çalışma FFDec kaynak/asset/timeline analizi ve `as2c` tanı denemesidir. Orijinal SWF Flash Player/Ruffle içinde oynatılmadı; oyun içi ekran, ses davranışı, hız, PC runner, Azahar, 3DS donanımı ve CIA doğrulanmadı.
