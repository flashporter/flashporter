# Lume 3DS ve Samorost 1 3DS → FlashPorter dönüştürülebilirlik auditi

**Tarih:** 8 Aralık 2026  
**Kapsam:** `flashporter`, `lume-3ds`, `samorost1-3ds` — statik inceleme + gerçek deneme çevirileri  
**Durum:** İlk audit. Hiçbir depoda kod değiştirilmedi; deneme çıktıları geçici klasörlerde.

Bu rapor üç projeyi özellik özellik karşılaştırır ve şu soruya cevap verir: **Lume 3DS ve
Samorost 1 3DS, FlashPorter ile dönüştürülebilir hale nasıl getirilir, hangi eksikler vardır ve
hangi yol en doğrudur?**

---

## 0. Yönetici özeti

| Proje | Orijinal teknoloji | FlashPorter'ın bugünkü durumu | Hüküm | Mesafe |
|---|---|---|---|---|
| **Lume 3DS** | Flash 9, **ActionScript 2 / AVM1**, 800×533 @ 25 fps, 282 frame script | **AVM1 desteği yok**; gerçek MovieClip timeline'ı yok; SWF varlık hattı yok; video yok | Bugün dönüştürülemez. AVM1 alt kümesi + timeline + SWF varlıkları + video gerekir | **XL** |
| **Samorost 1 3DS** | AIR, **ActionScript 3 / AVM2 + Starling 1.6 / Stage3D**, 950×750 @ 60 fps | AS3 çevirisi var; **Stage3D/Starling yok**; AIR dosya sistemi kısmi; ATF dokuları yok | as2c kod tarafını neredeyse tamamen çeviriyor; gerçek engel **Stage3D arka ucu ve AIR API'leri** | **L–XL** |

**En önemli üç bulgu:**

1. **Lume AS2/AVM1'dir, AS3 değildir.** `Lume.swf` FWS v9'dur, `DoABC` etiketi yoktur; 282
   `DoAction` scripti vardır. FlashPorter'ın `as2c`'si yalnız AVM2 hedefler. Buna rağmen Lume'nin
   AVM1 kullanımı çok dardır: **282 scriptte yalnız 41 farklı AVM1 opcode'u** geçer ve 2.368 satır
   AS2 kodun tamamı tek tek sayıldı (Ek B). Bu, genel bir AVM1 runtime'ından çok daha küçük bir iştir.
2. **Samorost, as2c'nin gerçekten çevirebildiği bir programdır.** FFDec ile açılan 160 script /
   30.442 satırlık kaynakta, iki decompiler artefaktı düzeltildikten sonra as2c **0 parse hatası**
   ve **225 `AS2C_TODO`** üretti; bunların **178'i yalnız `avm2.intrinsics.memory`**
   (`li8/li16/li32/lf32/si32/sf32`) çağrısıdır. Stage3D çağrıları çevrilir ama çalışma zamanında
   karşılığı yoktur.
3. **İki oyun deposu da aynı ortak motoru taşır.** `source/engine/source-manifest.json` iki depoda
   **bayt bayt aynıdır** (SHA-256 `023ea606…654b`). Yani iki proje zaten ortak bir native Flash-benzeri
   runtime geliştirmiştir; FlashPorter'a aktarılabilecek en değerli kısım budur.

---

## 1. Yöntem ve kanıt

### 1.1 İncelenen depolar ve kesin sürümler

| Depo | Yol | HEAD commit |
|---|---|---|
| FlashPorter | `C:\Users\furka\Documents\GitHub\flashporter` | `02cb918` |
| Lume 3DS | `C:\Users\furka\Documents\GitHub\lume-3ds` | `3c7e529` |
| Samorost 1 3DS | `C:\Users\furka\Documents\GitHub\samorost1-3ds` | `a6aa371` |

### 1.2 Kullanıcının bilgisayarındaki orijinal oyun kopyaları

İstenen oyunlar bilgisayarda bulundu ve **desteklenen sürümlerle bayt bayt eşleşiyor**:

| Dosya | Yol | SHA-256 | Nerede doğrulanıyor |
|---|---|---|---|
| `Lume.exe` | `C:\Program Files (x86)\Steam\steamapps\common\Lume\Lume.exe` | `ba7a947b…0089` | `lume-3ds/docs/BUILDING.md` |
| `Lume.swf` | `lume-3ds/tools/detail/Lume.swf` (yerel, Git dışı) | `b09230e5…9bd4` | `lume-3ds/docs/actionscript-mapping.json` |
| `Main.swf` | `C:\Program Files (x86)\Steam\steamapps\common\Samorost 1\Data\Main.swf` | `0ba23a7c…5b03` | `samorost1-3ds/scripts/prepare.py` |

### 1.3 Yapılan gerçek ölçümler

| Ölçüm | Yöntem | Sonuç |
|---|---|---|
| Lume SWF etiket envanteri | SWF başlığı + tag tarayıcı (Python) | Ek A |
| Lume AVM1 opcode histogramı | `lume-3ds/scripts/exe/recover.py` ile SWF söküldü, 282 script ayrıştırıldı | Ek B |
| Lume AS2 API kullanımı | FFDec 26.3.0 ile 282 script dışa aktarıldı, metin sayımı | Ek C |
| Samorost AS3 envanteri | FFDec 26.3.0 ile 160 script dışa aktarıldı | §5.1 |
| **Samorost as2c denemesi** | `as2c.py --src <FFDec çıktısı> --roots Main` | **172 sınıf, 2 parse hatası, 544 TODO** |
| **Samorost as2c denemesi (temiz)** | Yalnız 2 decompiler artefaktı düzeltilmiş geçici kopya | **220 sınıf, 0 parse hatası, 225 TODO** |
| **Lume as2c denemesi** | 282 AS2 script doğrudan as2c'ye verildi | **66 sözde sınıf, 14 parse hatası** (`and`/`or`), anlamlı program çıkmaz |
| Satır sayıları | Tüm `.c/.h/.as/.py` dosyaları | §2 |

### 1.4 Sınırlar (bu raporda doğrulanmayanlar)

- Hiçbir oyun 3DS'te veya Azahar'da yeniden derlenip çalıştırılmadı; bu bir **statik ve deneme
  çevirisi** auditidir.
- Gerçek donanımda hız, bellek ve stereo konfor ölçülmedi. İki oyun deposunun kendi loglarındaki
  ölçümler yeniden üretilmedi, yalnız projelerin kendi beyanı olarak aktarıldı.
- Samorost as2c denemesi geçici bir kopyada yapıldı; iki FFDec artefaktı (`.trace(` ve bozuk
  `��push`) elle düzeltildi. Bu, gerçek bir port çalışmasının başlangıcı değildir.
- Video kod çözme, ATF/JPEG-XR çözme ve AGAL yürütme bu raporda çalıştırılmadı; yalnız kodda
  var/yok olarak incelendi.

---

## 2. Üç projenin künyesi

### 2.1 FlashPorter (`flashporter`)

- **Amaç:** Flash (AS3) oyunlarını Nintendo 3DS'te çalıştırmak. Yöntem **yeniden yazmak değil,
  çevirmek**: oyunun kendi ActionScript'i ve kendi Flixel'i `tools/as2c` ile satır satır C'ye
  çevrilir; `flash.*` katmanı AS3 (`tools/as2c/lib`) + C (`flash/`) olarak sağlanır.
- **Ölçek:** 23 oyun (`games.txt`), 459 test dosyası (`tools/as2c/tests/cases`).
- **Kod büyüklüğü (testler ve oyunlar hariç):**

| Bileşen | Dosya | Satır |
|---|---:|---:|
| `as3/` dil runtime'ı + GC | 8 | 13.063 |
| `flash/` Flash API C katmanı | 13 | 7.562 |
| `platform/` (PC + 3DS) | 28 | 9.253 |
| `tools/as2c/` çevirici + AS3 kütüphanesi | 194 | 15.177 |
| **Toplam** | **243** | **45.055** |

- **Flash API envanteri:** 217 sınıf: **149 implemented, 31 partial, 37 unsupported**.
  Ayrıntılı eksik envanteri 76 sınıf: 20 High, 44 Medium, 12 Low.
- **3DS sınırları:** ~100 MB heap, 16 MB linear heap (GPU), 6 MB VRAM; üst ekran 400×240,
  alt ekran 320×240.
- **Bugünkü kesin sınırlar (bu audit için kritik olanlar):**

| Sınır | Kanıt | Lume | Samorost |
|---|---|---|---|
| Yalnız AS3/AVM2; AS2/AVM1 yok | `audit/topics/AS2_VS_AS3.md`, `audit/plans/BIG_PROJECTS_PLAN.md` §2 | **engel** | etkisiz |
| Stage3D / `flash.display3D.*` yok | `tools/api_registry/flash_api.json` (`unsupported`), `audit/plans/STAGE3D_PLAN.md` | etkisiz | **engel** |
| Yüklenen SWF'in frame script'leri çalışmaz; MovieClip yalnız kare sayısını bilir | `tools/as2c/lib/flash/display/MovieClip.as:1-6,64-91` | **engel** | etkisiz |
| Video yok (`Video` hiçbir şey çizmez, `NetStream` yok) | `tools/as2c/lib/flash/media/Video.as`, API kaydı | **engel** | etkisiz |
| ATF/DXT/JPEG-XR doku yolu yok | `flash/` ve `tools/as2c/lib` içinde arama: eşleşme yok | etkisiz | **engel** |
| `FileStream` kısmi | API kaydı: `partial` | etkisiz | **engel** |
| SWF sembollerinden varlık çıkarma yok; `[Embed(source=...)]` dosya tabanlı | `docs/PORTING_GUIDE.md` §2 | **engel** | kısmen (gömülü PNG sınıfları var) |

### 2.2 Lume 3DS (`lume-3ds`)

- **Orijinal oyun:** Lume, Flash 9 SWF'i olarak dağıtılmış bir point-and-click/puzzle oyunu.
  SWF **800×533, 25 fps, ana timeline 1 kare**, 266 `DefineSprite`, 282 `DoAction`,
  218 `FrameLabel`. Orijinali **AVM1/AS2**'dir.
- **Depo mimarisi:** `source/engine` (Samorost ile aynı ortak runtime) + `source/game/lume`
  (Lume'ye özgü oyun kodu) + `source/main.c` (entegrasyon) + `scripts/exe` (üretim hattı) +
  `romfs/` (dönüştürülmüş oyun verisi).
- **Ölçek:**

| Ölçüm | Değer |
|---|---:|
| Uygulama kaynağı (`source/`, engine hariç) | 46 dosya, **14.012 satır** C/H |
| `romfs/` üretilmiş oyun verisi | 1.424 dosya, **204.569.732 bayt** |
| `player/lume.3dsx` | 1.088.164 bayt |
| Orijinal SWF | 20.560.255 bayt |
| FFDec ile açılan AS2 scriptleri | **282 dosya, 2.368 satır** |
| AS script eşleme belgesi | 282 script, **20 bağ**: 11 `rule`, 6 `adapted`, 2 `different`, 1 `partial` |
| Oyun modeli | 7 sahne, 7 eşya, 38 eylem (`source/game/lume/game.h`) |

- **Nasıl çalışıyor:** SWF'ten timeline'lar, resimler, sesler ve videolar çıkarılır; timeline'lar
  kendi `LAN`/`TSF` biçimlerine paketlenir; `source/engine/adapters/flash/timeline.c` bu
  timeline'ları **yorumlar ama AVM1 çalıştırmaz** (`engine_template/USAGE.md`: "it does not execute
  AVM1"). Oyun mantığı (bulmacalar, envanter, menü, okuma ekranları) C ile elle yazılmıştır.
- **Varlık hattı** (`scripts/exe/pipeline.py`): SWF geri kazanımı (`recover.py`,
  `original_swf.py`) → Java ile orijinal sanat ihracı → ses (`ffmpeg`, MP3/PCM) → `LAN` sıkıştırma
  (`lan_codec.py`) → video (FLV → `LVM1`: MPEG-1 renk akışı + disparity, `pl_mpeg`) → romfs derleme.
- **Ekran/3D:** Üst ekran stereo derinlik haritalarıyla, alt ekran etkileşimli yakınlaştırma/kaydırma;
  stereo alanları ve SDF derinlik dosyaları (`*.rgb.sdf`) romfs'tedir.
- **Ses:** MP3 müzik akışı (mpg123), PCM efektler; 3DS NDSP akış tamponları.
- **Test/altyapı:** `BUILD.cmd`, `PRODUCE.cmd`, `SETUP.cmd`, GitHub Actions, host testleri
  (`release/tests`, `scripts/tests`) ve `source/engine/tests`.

### 2.3 Samorost 1 3DS (`samorost1-3ds`)

- **Orijinal oyun:** Samorost 1'in AIR sürümü; **AS3/AVM2 + Starling 1.6 + Stage3D**.
  `Main.swf` 950×750 @ 60 fps bildirir (`Main.as` içindeki `[SWF(...)]`). Oyun verisi dış
  `Data/*.lvl` dosyalarından `FileStream` ile okunur; dokular ATF (DXT5) ve JPEG-XR'dir.
- **Depo mimarisi:** `source/engine` (aynı ortak runtime) + `source/game.cpp`, `rules.inc`,
  `scene_loader.c`, `canvas.c`, `audio.c` (Samorost entegrasyonu) + `scripts/` (LVL/ATF/dönüşüm)
  + `maps/` (derinlik haritaları).
- **Ölçek:**

| Ölçüm | Değer |
|---|---:|
| Uygulama kaynağı (`source/`, engine hariç) | 15 dosya, **851 satır** C/C++ + `rules.inc` **2.006 satır** (ayrıca `depth_builtin.inc` 10.120 bayt, `layer_profiles.inc` 11.564 bayt) |
| FFDec ile açılan scriptler | **160 dosya, 30.442 satır** |
| Bunların Starling 1.6 kütüphanesi | 64 dosya, 13.760 satır |
| Oyunun kendi kodu (Starling hariç) | ~14.600 satır |
| Gömülü PNG sınıfları | 54 dosya, 810 satır |
| `out/3ds/samorost1` üretilmiş veri | 490 dosya, **159.599.139 bayt** |

- **Nasıl çalışıyor:** orijinal `Data/*.lvl` dosyaları `scripts/lvl.py` ile ayrıştırılır;
  dokular ATF/JXR'den `STX1`'e, ses `PCM1`'e, animasyonlar `LBK`'ya çevrilir; timeline opcode'ları
  `source/engine/adapters/sprite_timeline/timeline.c` içindeki **native VM** tarafından yürütülür;
  sahne handler ActionScript'i `scripts/port_rules.py` ile dar bir regex çeviriciyle C++'a
  (`rules.inc`) dönüştürülür; çizim Citro2D/Citro3D ile yapılır.
- **Kendi audit rakamları** (`docs/ARCHITECTURE.md`'den): 2.946 image tanımı, 459 timeline,
  1.455 vector tanımı, 21.155 authored frame kaydı, 107 sahne-içi nesne adı, 31 yapılandırılmış
  birleşim, 175 ulaşılamayan tanım.
- **Test/altyapı:** `BUILD.cmd`, `SETUP.cmd`, `BAKE_ANIMATIONS.cmd`, `DEPTH.cmd`, GitHub Actions,
  `tests/` altında host C/C++ testleri (native smoke, game smoke, stereo audit, layer check).

---

## 3. Özellik özellik karşılaştırma

### 3.1 Kimlik ve çalıştırma modeli

| Boyut | FlashPorter | Lume 3DS | Samorost 1 3DS |
|---|---|---|---|
| Yaklaşım | AS3 → C **satır satır çeviri** | Native C yeniden uygulama + timeline yorumlayıcı + elle oyun mantığı | Native C/C++ yeniden uygulama + dar AS3→C++ kural çevirici |
| Orijinal kod çalışıyor mu? | Evet (çevrilmiş) | Hayır: AVM1 yürütülmez; timeline opcode'ları yorumlanır | Kısmen: yalnız sahne handler'ları çevrilir; timeline native VM'de |
| VM | AVM2 (AS3) | AVM1 (AS2) | AVM2 (AS3) |
| Kod modeli | Sınıf tabanlı | Frame script tabanlı | Sınıf tabanlı + özel timeline sınıfları |
| Orijinal sahne | oyuna göre | 800×533 @ 25 fps | 950×750 @ 60 fps |
| Kaynak | oyunun AS3 kaynağı + Flixel | `Lume.swf` (20,5 MB) | `Main.swf` (251 KB) + `Data/*.lvl` |
| Kaynak sahibi | kullanıcı | kullanıcı | kullanıcı |
| Lisans | Depoda kök LICENSE yok | GPL-3.0-only | GPL-3.0-only |

### 3.2 Görüntü, sahne ve 3D

| Boyut | FlashPorter | Lume 3DS | Samorost 1 3DS |
|---|---|---|---|
| Gösterim modeli | Flash display list → GPU komut listesi | Kendi LAN/TSF timeline'ı + RGB blitter + GPU video katmanı | `sprite_timeline` VM + Starling-benzeri `Movie` cephesi + Citro2D |
| Timeline / frame script | MovieClip yalnız kare sayısı; frame script yok | Timeline opcode'ları yorumlanır; AVM1 yok | Kendi TimelineMovie sınıfı AS3'te; native VM aynı veriyi yorumlar |
| Çizim arka ucu | 3DS PICA (kendi GPU komut listesi) | Citro2D + CPU RGB blit + video katmanı | Citro2D/Citro3D |
| Ekran kullanımı | Üst 400×240 sahne; alt ekran mouse/menü; `tall` modu 400×480 | Üst stereo, alt etkileşimli zoom/pan görünümü | Üst 304×240 sabit stereo bakış; alt etkileşimli görünüm |
| Stereo 3D | Var: katman derinliği, relief, `Relief_picture`, SDF derinlik | Var: stereo alanlar, SDF derinlik, derinlik bağlantıları | Var: SMD derinlik ızgaraları, katman profilleri, relief |
| 3D kaynağı | Elle/otomatik derinlik haritaları (`tools/pictures`) | SDF + stereo üretim araçları (`scripts/iw3_profile`) | `maps/depth/*.smd` + iw3 modeli |
| Ölçekleme | Sahne sığdırılır veya 1:1 pencere | Kendi viewport'u | Kendi viewport'u |

### 3.3 Varlıklar, metin, ses, video

| Boyut | FlashPorter | Lume 3DS | Samorost 1 3DS |
|---|---|---|---|
| Varlık kaynağı | `[Embed(source=...)]` dosyaları | SWF etiketleri (resim/ses/font/video) | LVL paketleri + gömülü PNG sınıfları + ATF/JXR |
| Resim | PNG/JPG → paketlenmiş palet/GPU dokusu | 94 resim SWF'ten çıkarıldı | Atlas + ATF (DXT5) + JPEG-XR |
| Ses | DSP-ADPCM `.dsp` (32.728 Hz, stereo korunur) | 38 ses: MP3 müzik akışı + PCM efekt | PCM akışı (32 kHz stereo), 2 müzik + 6 efekt kanalı |
| Video | **Yok** | **4 video**: 800×533 → 320×240, 25 fps; FLV → `LVM1` (MPEG-1 renk akışı + ayrı disparity) | Yok |
| Font | TTF gömme + boyut listesi; SWF font etiketi yok | SWF'te 27 `DefineFont3` | Starling BitmapFont / MiniBitmapFont sınıfları |
| Metin | TextField/TextFormat C'de | Metinler resim olarak ve native okuyucuda | Starling TextField sınıfı çevrilebilir |
| XML/E4X | Var | Kullanılmıyor | Var (12 kullanım; Starling/yardımcı) |
| Save | `SharedObject` yerel dosya | `SharedObject` + kendi persistence katmanı | `SharedObject` + kendi save (`save.txt`) |

### 3.4 Girdi, platform ve mühendislik

| Boyut | FlashPorter | Lume 3DS | Samorost 1 3DS |
|---|---|---|---|
| Girdi | Konsol tuşları + alt ekran dokunmatik = mouse | Dokunmatik + tuşlar + zoom/pan | Dokunmatik + D-pad/Circle Pad zoom/pan |
| AIR masaüstü API'leri | Kısmi/no-op | Kullanılmıyor | `NativeWindow`, `DatagramSocket`, `GameInput`, `MouseCursorData`, `Multitouch` |
| Dosya sistemi | `URLLoader` yerel; `FileStream` kısmi | Yok (SWF'ten) | `File`/`FileStream` ile `Data/*.lvl` okuma |
| Stage3D | **Yok** | Kullanılmıyor | **Şart** (Starling 1.6) |
| Bellek modeli | AS3 GC, artımlı toplama; ~100 MB heap | Statik tamponlar + bellek bütçeleri + akış | Node havuzları (2048 node) + bellek bütçeleri + sahne yükleme iş parçacığı |
| Derleme | `port.py` + devkitARM, PC runner | `BUILD.cmd --sdk`, `PRODUCE.cmd`, `SETUP.cmd` | `BUILD.cmd`, `SETUP.cmd`, `BAKE_ANIMATIONS.cmd` |
| Test | 459 AS3 test dosyası; 23 oyun; PC + Azahar | Host testleri + CI + oyun içi senaryolar | Host C/C++ testleri + CI + stereo audit |
| Dokümantasyon | `docs/`, `audit/` (Türkçe) | `docs/BUILDING.md`, `actionscript-mapping.json` | `docs/ARCHITECTURE.md`, `LAYER_REVIEW.md`, `STEREO_COMFORT.md` |
| Dağıtım | `.3dsx` + `.cia` | `.3dsx` + kullanıcının kendi oyun verisi | `.3dsx` + kullanıcının kendi oyun verisi |

---

## 4. Lume 3DS → FlashPorter dönüştürülebilirliği

### 4.1 Orijinal oyunun teknik gerçekleri

`Lume.swf` üzerinde yapılan ölçümler:

- **SWF:** `FWS`, sürüm 9, 20.560.255 bayt, 800×533, 25 fps.
- **AVM1 kanıtı:** `DoABC` etiketi **yok**; 282 `DoAction` scripti var; `recover.py` AVM1
  opcode'larını ayrıştırdı (Ek B).
- **Sahne yapısı:** 266 `DefineSprite`, 218 `FrameLabel`, 70.255 `PlaceObject2`, 553
  `PlaceObject3`, 13.636 `ShowFrame`.
- **Varlıklar:** 94 resim, 38 ses, 27 font, **4 video** (175/740/940/945; 800×533;
  `DefineVideoStream` bildirimlerine göre toplam 2.410 kare; SWF'te 2.513 `VideoFrame` paketi,
  yani bazı paketler mükerrer).
- **AS2 kodu:** 282 script, 2.368 satır. En büyük script 387 satır (`DefineSprite_1037`),
  sonra 202 satır (`DefineSprite_988/frame_701`) ve 167 satır (`DefineSprite_515`).
- **Kullanılan AS2 API'leri (metin sayımı, Ek C):** `_parent` 438, `gotoAndStop` 169,
  `stop()` 160, `onRelease` 85, `gotoAndPlay` 77, `play()` 74, `_visible` 41, `Sound` 35,
  `onPress` 26, `onEnterFrame` 11, `eval` 9, `hitTest` 8, `delete` 7, `onRollOver` 6,
  `_currentframe` 6, `_xmouse`/`_ymouse` 5+5, `SharedObject` 2, `fscommand` 2,
  `curveTo`/`lineStyle` 2+2, `attachMovie` 3, `attachSound` 3, `removeMovieClip` 4,
  `createEmptyMovieClip` 2.

**Yorum:** Lume'nin AS2 profili, genel AS2'den çok daha dardır: `#initclip`, `Object.registerClass`,
`prototype`, `with`, `setInterval`, `XML`, `LoadVars`, `TextField`, `Key`, `Stage` kullanımı
**yoktur**. Buna karşılık MovieClip timeline'ı ve `_parent` zinciri her yerdedir. `eval` kullanımı
9 yerde dinamik isim çözümüdür (piano tuşları, tel düğümleri, item seçimi) ve bir AVM1 yorumlayıcısı
bunu doğal olarak destekler.

### 4.2 Yerel `lume-3ds` portu ne yapmış?

- SWF'ten timeline'ları çıkarıp kendi `LAN` biçimine paketlemiş, `adapters/flash/timeline.c` ile
  yorumlamış, oyun mantığını C'ye yazmıştır (14.012 satır).
- `docs/actionscript-mapping.json` yalnız **20** önemli AS2 davranışını native koda
  bağlar: 11 kural, 6 uyarlanmış, 2 farklı, 1 kısmi. Geri kalan yüzlerce script davranışı
  timeline + C oyun kodu içinde yeniden üretilmiştir.
- Yani bugünkü port, AS2 semantiğinin tamamını değil, oyunun gözlenen davranışını uygular.
  Bu, çalışan bir oyun verir; fakat orijinal kodun kaynağı artık tek doğru değildir.

### 4.3 Eksikler (Lume tarafı)

Her eksik: kimlik, kanıt, önem, ne gerektiği.

| # | Eksik | Kanıt | Önem | Gereken |
|---|---|---|---|---|
| **G-L1** | AVM1 yürütücüsü yok | `AS2_VS_AS3.md` §1; `BIG_PROJECTS_PLAN.md` §2 | **Kritik** | AVM1 yığın makinesi, prototype nesne modeli, `_root/_parent/_level`, `eval` |
| **G-L2** | Gerçek MovieClip timeline'ı yok | `MovieClip.as` yalnız kare sayısı tutuyor | **Kritik** | Derinlik tablosu, frame script çalıştırma, label'lar, `attachMovie`, `duplicate/removeMovieClip`, buton olayları, ses cue'ları |
| **G-L3** | SWF varlık hattı yok | `flash/` ve `tools/as2c/lib` içinde SWF sembol okuyucu yok | **Kritik** | SWF etiketlerinden resim/ses/font/video çıkarma |
| **G-L4** | AS2 API alt kümesi yok | Ek C | Yüksek | MovieClip, Sound, SharedObject, Mouse, fscommand |
| **G-L5** | Video yok | `Video.as` çizmiyor | Yüksek | MPEG-1/pl_mpeg yolu (Lume portundaki gibi) |
| **G-L6** | SWF fontları yok | 27 `DefineFont3`; FlashPorter TTF gömüyor | Orta | Fontları TTF'e çevirme (FFDec) veya vektör metin |
| **G-L7** | Sahne ölçeği/yerleşimi | 800×533 → 400×240 | Orta | FlashPorter'ın sığdırma/pencere yolu yeterli; Lume'nin zoom/pan UI'ı uyarlanmalı |
| **G-L8** | Bellek | 20,5 MB SWF, 94 resim, 70 bin placement | Yüksek | GC nesne grafiği yerine timeline için hafif nesne modeli; akış |
| **G-L9** | `eval` ile dinamik isimler | 9 kullanım | Orta | Dinamik isim çözümü AVM1'de doğal; yansıma tablosu gerekmez |
| **G-L10** | Orijinal davranış referansı | Native port semantik farklar içerebilir | Orta | AVM1 çıktısını yerel portla A/B karşılaştırma (durum, kare, ses olayı) |

### 4.4 Yollar

| Yol | Tanım | Artı | Eksi | Değerlendirme |
|---|---|---|---|---|
| **L-A** | FlashPorter'a **AVM1 alt kümesi** ekle: SWF sökücü + AVM1 yorumlayıcı + MovieClip timeline + AS2 API | En yüksek sadakat; orijinal bytecode tek doğru; mevcut `recover.py`/timeline adapter referans | Yeni bir runtime hattı; AVM1 semantiği ve timeline büyük iş | **Önerilen**, ama karar deneyiyle |
| **L-B** | AS2 kaynağını AS3'e elle çevir, mevcut as2c ile portla | Mevcut altyapı | Timeline yine gerekir; `_parent`/prototip/`eval` yeniden yazılır; sadakat düşer | Timeline olmadan çalışmaz; zayıf |
| **L-C** | Yerel `lume-3ds` portunu koru | Bugün çalışıyor | FlashPorter ile dönüştürmez | Durum quo |

**Öneri:** L-A. Gerekçe: Lume'nin toplam AS2 kodu yalnız 2.368 satır ve 41 opcode; buna karşılık
timeline ve MovieClip modeli her iki yolda da gerekli. AVM1 bytecode'u doğrudan yorumlamak, kaynağı
yeniden yazmaktan daha sadık ve daha az elle karar gerektirir. Ancak bu, FlashPorter'ın AS3 hattından
ayrı bir VM hattı demektir; `BIG_PROJECTS_PLAN.md`'nin P4 dediği bilinçli karar korunmalı.

### 4.5 Karar deneyi (önerilen ilk iş)

Amaç: birkaç gün içinde "AVM1 alt kümesi Lume'yi başlık ekranından oynanışa götürüyor mu?"
sorusunu ölçmek.

1. `Lume.swf`'i `recover.py` ile çöz (zaten 0 hata verdi); 282 scripti ve 41 opcode'u al.
2. PC'de bir AVM1 yorumlayıcısı yaz: yalnız Ek B'deki opcode'lar; değerler `undefined`, `null`,
   boolean, number, string, MovieClip, Object, Function.
3. MovieClip timeline'ını kur: `PlaceObject2/3`, `RemoveObject2`, `ShowFrame`, `FrameLabel`,
   `StartSound`, `DoAction`, buton koşulları.
4. Ek C'deki AS2 API'lerini bağla (MovieClip, Sound, SharedObject, Mouse, fscommand).
5. Kabul ölçütü: Lume açılır, başlık ekranı görünür, ilk sahneye girilir, kayıt yüklenir/yazılır;
   yerel portla aynı kare numaralarında aynı sahne ve ses olayları görülür.
6. Ölç: FPS, bellek, AVM1 opcode başına maliyet. Başarısızsa L-C'de kal.

---

## 5. Samorost 1 3DS → FlashPorter dönüştürülebilirliği

### 5.1 Orijinal oyunun teknik gerçekleri

`Main.swf` FFDec 26.3.0 ile açıldı:

- **160 script / 30.442 satır.**
- **Starling 1.6** (`starling/core/Starling.as` sürüm sabiti), 64 dosya / 13.760 satır.
- Oyunun kendi kodu ~14.600 satır: `Main.as` 585, `Samorost1.as` 309, `core/Global.as` 2.387,
  `core/Assets.as` 2.165, `display/TimelineMovie.as` 1.403, `display/TimelineSprite.as` 261,
  `display/TimelineObject.as` 192, `display/TimelineShape2.as` 157, `display/Hvezdy.as` 258,
  `display/TextureAnim.as` 375, `scenes/Scene.as` 1.453 ve 7 sahne sınıfı (~3.400),
  `gui/Menu.as` 931.
- **Gömülü PNG sınıfları:** 54 dosya / 810 satır.
- **Ek kütüphaneler:** `com.adobe.utils.AGALMiniAssembler` (908 satır), `com.hurlant.crypto.*`
  (326 satır; RC4 rastgele üretici).
- **Stage3D kullanımı (metin sayımı):** `Stage3D` 30, `Context3D` 24, `setVertexBufferAt` 22,
  `setProgram` 13, `Program3D` 20, `VertexBuffer3D` 14, `IndexBuffer3D` 14, `setBlendFactors` 7,
  `setTextureAt` 6, `createTexture` 5, `drawTriangles` 5, `setProgramConstantsFromVector` 5,
  `setProgramConstantsFromMatrix` 4, `configureBackBuffer` 4, `setScissorRectangle` 2,
  `setRenderToTexture` 2, `present` 2, `AGALMiniAssembler` 14.
- **AGAL programları:** Starling'in quad batch gölgelendiricileri, `ColorMatrixFilter`,
  `FragmentFilter`, `Hvezdy` ve `TimelineShape2`. Gölgelendiriciler çalışma anında
  `AGALMiniAssembler` ile üretilir; yani program bytecode'u runtime'da oluşur.
- **Dış veri:** `flash.filesystem.File` 9, `FileStream` 16 kullanım. `Assets.as` LVL komutlarını
  (`cmdUseLevel`, `cmdTextureData`, `cmdTimelineData`, ...) kendisi ayrıştırır.
- **AVM2 intrinsics:** `avm2.intrinsics.memory` (`li8/li16/li32/lf32/si32/sf32`)
  `Assets.as` ve `Global.as` içinde yoğun kullanılır.
- **Decompiler artefaktları:** `Assets.as:1800` ve `Global.as:805` FFDec'in bozuk çıktısı
  (`.trace(...)`, `��push(...)`); `§` içeren gömülü sınıf adları (`§0A_png$…§`).

### 5.2 as2c deneme çevirisinin sonuçları

| Deneme | Sınıf | Parse hatası | TODO | Dinamik ad |
|---|---:|---:|---:|---:|
| Ham FFDec çıktısı, `--roots Main` | 172 | **2** | **544** | 244 |
| Yalnız 2 artefakt düzeltilmiş geçici kopya | **220** | **0** | **225** | 188 |

Temiz denemedeki 225 TODO'nun dağılımı:

| TODO | Sayı | Yorum |
|---|---:|---|
| `avm2.intrinsics.memory` (`lf32/li8/li16/li32/sf32/si32`) | **178** | as2c'nin AS3 kütüphanesine 6 küçük intrinsic eklenir |
| Gömülü PNG sınıf adları (`§...§` / `-` ↔ `_`) | 10 | FFDec adlandırma artefaktı; sınıf adı eşlemesi düzeltilir |
| `new MouseCursorData` | 8 | API eksik veya no-op uyarlama |
| `as Vector.<Touch>` / `as Vector.<Function>` | 3 + 3 | as2c'nin bilinen genel eksiği |
| `GameInput` | 2 | AIR masaüstü API'si; 3DS'te no-op |
| `DatagramSocket` | 1 | AIR ağ API'si; kullanılmıyorsa no-op |
| `as Program3D` | 1 | Stage3D tipi |
| `Context3DTextureFormat` | 1 | Stage3D sabiti |
| `trace` + geçici `_locN_` / `_temp_N` + `findproperty` | 18 | Decompiler kaynaklı geçici adlar / eksik tanımlar |

**Yorum:** as2c, Samorost'un tüm sınıflarını (Starling dahil) sözdizimsel olarak çevirebiliyor.
Kalan 225 TODO'nun %79'u tek bir intrinsic ailesidir. Gerçek mimari engel çevirici değil,
**Stage3D arka ucudur**: üretilen C'de `configureBackBuffer`, `drawTriangles` gibi çağrılar
`dyn_get_site`/dinamik çağrıya dönüşür; FlashPorter'ın `flash.display3D` katmanı olmadığı için
çalışma zamanında karşılık bulamazlar.

### 5.3 Yerel `samorost1-3ds` portu ne yapmış?

- LVL paketleyicisini ve timeline opcode'larını yeniden uygulamış (`sprite_timeline` VM: 2.048 node,
  8.192 ID, 64 çocuk, 8 doku, 32 mesh).
- Starling cephesini `source/game.cpp` içinde küçük bir `Movie` sınıfı ve `GlobalFacade`
  ile taklit etmiş.
- Sahne handler'larını `port_rules.py` ile regex dönüştürerek 2.006 satırlık `rules.inc` üretmiş.
  Çevirici "Unsupported decompiler expressions stop generation" der; iki malformed ifade ve
  Starling tween'leri elle değiştirilmiştir.
- ATF/JXR dokularını host'ta çözmüş (`atf.py`, `decode_jxr.ps1`), sesi PCM'e çevirmiş,
  animasyonları önceden pişirmiş (`LBK`).
- Derinlik haritaları ve katman profilleriyle stereo 3D eklemiş.

Yani Samorost portu, orijinal AIR/Starling uygulamasının **davranışsal bir alt kümesini** yeniden
uygular; orijinal kodu çalıştırmaz.

### 5.4 Eksikler (Samorost tarafı)

| # | Eksik | Kanıt | Önem | Gereken |
|---|---|---|---|---|
| **G-S1** | Stage3D/`Context3D` yok | API kaydı `unsupported`; `STAGE3D_PLAN.md` | **Kritik** | `Context3D`, `Program3D`, `VertexBuffer3D`, `IndexBuffer3D`, `Texture`/`RectangleTexture`, `Stage.stage3Ds` |
| **G-S2** | AGAL yürütme yok | 14 assembler kullanımı; programlar runtime'da üretilir | **Kritik** | PC'de yazılım rasterizer + 3DS'te PICA eşlemesi veya bilinen desen kütüphanesi |
| **G-S3** | ATF/DXT5/JPEG-XR doku yok | `flash/` içinde ATF araması eşleşmedi; `atf.py` native projede | Yüksek | Host ön dönüşümü veya C çözücü (DXT5 kolay, JXR zor) |
| **G-S4** | `FileStream`/`File` kısmi | API kaydı `partial`; `Assets.as` 16 `FileStream` | Yüksek | Dosya okuma, seek, async olaylar |
| **G-S5** | `avm2.intrinsics.memory` yok | 178 TODO | Yüksek | as2c AS3 kütüphanesinde 6 intrinsic |
| **G-S6** | `as Vector.<T>` genel eksiği | 6 TODO | Orta | as2c'de tür dönüşümü |
| **G-S7** | AIR masaüstü API'leri | `NativeWindow`, `DatagramSocket`, `GameInput`, `MouseCursorData`, `Multitouch` | Orta | 3DS'te no-op/uyarlama; oyunun gerçekten kullandığı yerleri ayıklamak |
| **G-S8** | `ANESteam` native extension | `import com.amanitadesign.ANESteam` | Orta | Stub; Steam özellikleri 3DS'te yok |
| **G-S9** | Decompiler artefaktları | 2 parse hatası; `§` adları; `��push` | Orta | FFDec çıktısını temizleme veya as2c'de normalizasyon |
| **G-S10** | `trace` / geçici adlar | 18 TODO | Düşük | as2c tarafında çözülür |
| **G-S11** | 950×750 sahne | `Main.as` `[SWF]` | Orta | FlashPorter'ın ölçekleme/pencere yolu; UI için `focus` |
| **G-S12** | Starling metin/font | `BitmapFont`, `MiniBitmapFont`, `TextField` | Orta | Sınıflar çevrilebilir; `Texture`/`BitmapData` yolu Stage3D'ye bağlı |

### 5.5 Yollar

| Yol | Tanım | Artı | Eksi | Değerlendirme |
|---|---|---|---|---|
| **S-A** | **Tam Stage3D yolu:** Starling 1.6 + oyun as2c ile çevrilir; FlashPorter'a Stage3D API'si ve AGAL arka ucu eklenir | En sadık ve en genel; 11 Starling projesine de yol açar | Büyük iş: AGAL, PICA eşlemesi, ATF, AIR API'leri | **Stratejik hedef** |
| **S-B** | **Hibrit:** Yerel `sprite_timeline` VM ve Citro2D çizimi kalır; yalnız oyunun Scene/handler sınıfları as2c ile çevrilir, `lib_native` olarak mevcut `Movie` cephesi bildirilir | Stage3D gerekmez; `port_rules.py`'nin kırılgan regex çeviricisini as2c ile değiştirir; hızlı değer | Tam "FlashPorter dönüşümü" değildir; native VM'e bağlı kalır | **İlk kilometre taşı** |
| **S-C** | Yerel portu koru | Bugün çalışıyor | Dönüştürmez | Durum quo |

**Öneri:** Önce S-B ile as2c'nin oyun mantığını gerçekten çevirebildiğini kanıtla; sonra S-A'ya
yatırım yap. S-B, mevcut çalışan portu bozmadan yapılabilir: yeni bir `port/` benzeri katman,
`rules.inc`'in yerini alabilir.

### 5.6 Karar deneyi (önerilen ilk iş)

1. `lib_native` bildirimleri yaz: `Movie`, `TouchEvent`, `GlobalFacade`, `TimelineMovie` için
   yalnız `rules.inc`'in kullandığı üyeler (as2c'nin `lib_native` modeliyle).
2. Samorost'un FFDec çıktısını temizle (2 artefakt + `§` adları) ve as2c'yi yalnız
   `scenes.*` + `Game` sınıflarıyla çalıştır (`--only`).
3. Üretilen C'yi mevcut native motorla bağla; `rules.inc`'i çıkar; host testleri ve sahne geçişlerini
   çalıştır.
4. Kabul ölçütü: 7 sahne çıkışı + outro, mevcut native portla aynı davranış; `rules.inc`'e elle
   dokunulmadan.
5. Sonra S-A için: Stage3D API'si + AGAL + ATF; Starling 1.6 tam çeviri; PC'de çalıştır.

---

## 6. İki projenin FlashPorter'a geri kazandırdıkları

Bu bölüm kaynağı değil, **hangi parçanın genel motora alınmaya değer olduğunu** listeler.

| Katkı | Nerede | Neden genel işe yarar |
|---|---|---|
| SWF tag/AVM1 sökücü | `lume-3ds/scripts/exe/recover.py` | AVM1 hattının ilk yarısı; 0 hata ile 282 script çıkardı |
| SWF display-list yeniden kurma | `lume-3ds/scripts/exe/original_swf.py` | Timeline ve sembol graftı için referans |
| Timeline yorumlayıcı | `lume-3ds/source/engine/adapters/flash/timeline.c` | FlashPorter'ın MovieClip timeline eksiği için tasarım kaynağı |
| Sprite timeline VM | `samorost1-3ds/source/engine/adapters/sprite_timeline/timeline.c` | PlaceObject/RemoveObject/ShowFrame/etiket/ses olayları; seek ve nesil güvenliği |
| LVL/paket formatları | `samorost1-3ds/scripts/lvl.py`, `prepare.py` | Flash'ın gömülü varlık paketleri için örnek |
| ATF/JXR çözücü | `samorost1-3ds/scripts/atf.py`, `decode_jxr.ps1` | Stage3D doku hattı için host referansı |
| Video yolu | `lume-3ds/scripts/exe/mpeg_video.py` + `codecs/movie.c` | Video eksiği için çalışan bir MPEG-1/pl_mpeg tasarımı |
| Ses akışı | iki projenin `audio*.c` + `NDSP` tamponları | FlashPorter'ın DSP-ADPCM'i yanında akış |
| Stereo derinlik | iki projenin SDF/SMD/relief hatları | FlashPorter'ın `Relief_picture` yoluna ek teknikler |
| Bellek bütçeleri ve lease'ler | `source/engine/core/*` | GC yanında üst sınır koyma |
| Viewport kontrolleri | `source/engine/features/zoom/*` | 400×240 dışı sahneler için hazır çözüm |

**Lisans notu:** İki oyun deposu **GPL-3.0-only**'dir. FlashPorter'ın kökünde bu kontrolde bir
LICENSE dosyası yoktur (yalnız `tools/dspadpcm/LICENSE`). Aynı hak sahibi kodları yeniden
lisanslayabilir; yine de bu yönde bir aktarım yapılmadan önce lisans kararı açıkça verilmelidir.

---

## 7. Riskler

| Risk | Olasılık | Etki | Azaltma |
|---|---|---|---|
| AVM1 runtime'ı AS3 hattından ayrı bir bakım dünyası olur | Yüksek | Yüksek | Lume'nin 41 opcode'luk alt kümesiyle sınırla; AS3 hattına dokunma; ayrı test seti |
| AVM1 semantiği (prototip, `eval`, string/number) yanlış uygulanır | Orta | Yüksek | Yerel portla A/B karşılaştırma; küçük AS2 testleri |
| Timeline'ın AS3 GC ile bellek tüketimi 3DS'te yetmez | Orta | Yüksek | Timeline için GC dışı hafif nesneler; Lume portunun bütçeleri |
| Stage3D/AGAL arka ucu 3DS'in PICA'sına sığmaz | Orta | Yüksek | PC yazılım rasterizer'ı doğruluk referansı; AGAL desen eşlemesi; bilinmeyen programı logla |
| ATF/JPEG-XR cihazda çözülemez | Orta | Orta | Host'ta ön dönüşüm (mevcut `atf.py` gibi) |
| FFDec çıktısı güvenilmez | Yüksek | Orta | Bytecode'u doğru kabul et; kaynağı temizle; as2c'ye normalizasyon ekle |
| İki oyunun native portu ile çevrilmiş sürüm birbirinden ayrışır | Orta | Orta | Tek bir referans: native portun test senaryoları; kare kare karşılaştırma |
| Kapsam büyür (Lume + Samorost + Stage3D + AVM1) | Yüksek | Yüksek | Karar deneyleri; her aşamada kabul ölçütü; başarısızsa durum quo'da kal |

---

## 8. Önerilen sıra

1. **Samorost as2c temizliği (S):** decompiler artefaktları, `§` adları, `avm2.intrinsics.memory`,
   `Vector.<T>` dönüşümleri, `trace`. Bunlar 225 TODO'nun çoğunu kapatır ve mevcut 23 oyunu etkilemez.
2. **Samorost hibrit denemesi (M):** `lib_native` + `--only scenes.*` + native VM; `rules.inc`'i
   as2c çıktısıyla değiştir. Kabul: 7 sahne + outro.
3. **Lume AVM1 karar deneyi (M–L):** 41 opcode + timeline + AS2 alt kümesi; başlık ekranı ve ilk
   sahne. Kabul edilirse L-A'ya devam.
4. **Stage3D temeli (L):** PC yazılım rasterizer + AGAL; Samorost'un Starling'ini çalıştır.
5. **3DS Stage3D arka ucu (L):** PICA eşlemesi, doku yükleme, bellek.
6. **AVM1 tamamlanması (L):** video, fontlar, kayıt, performans; Lume uçtan uca.
7. Her adımda: mevcut 23 oyunun testleri + `run_tests.py` + yeni oyunun senaryosu.

---

## Ek A. Lume SWF etiket histogramı

`recover.py` ile yapılan tam tarama (iç içe sprite'lar dahil; 0 hata):

| Sayı | Etiket | Sayı | Etiket |
|---:|---|---:|---|
| 70.255 | `PlaceObject2` (26) | 553 | `PlaceObject3` (70) |
| 13.636 | `ShowFrame` (1) | 282 | `DoAction` (12) |
| 6.931 | `RemoveObject2` (28) | 267 | `End` (0) |
| 2.513 | `VideoFrame` (61) | 266 | `DefineSprite` (39) |
| 266 | `SoundStreamBlock` (45) | 218 | `FrameLabel` (43) |
| 217 | `DefineShape` (2) | 217 | `StartSound` (15) |
| 194 | `DefineText` (11) | 156 | `SoundStreamHead` (19) |
| 83 | `DefineShape4` (83) | 58 | `DefineBitsJPEG3` (35) |
| 63 | `DefineShape3` (32) | 38 | `DefineSound` (14) |
| 38 | `DefineEditText` (37) | 27 | `DefineFont3` (75) |
| 26 | `DefineBitsJPEG2` (21) | 11 | `DefineMorphShape` (46) |
| 4 | `DefineVideoStream` (60) | 3 | `DefineBitsLossless2` (36) |

SWF başlığı: `FWS`, sürüm 9, 800×533, 25 fps, ana timeline 1 kare. Video akışları:
175 (1.650 kare), 740 (150), 940 (200), 945 (410); hepsi 800×533.

---

## Ek B. Lume AVM1 opcode histogramı

282 scriptin tamamı üzerinden (`recover.py`, iç içe `DefineFunction`/`DefineFunction2` gövdeleri
dahil). **Toplam 41 farklı opcode.**

| Opcode | Sayı | Opcode | Sayı |
|---|---:|---|---:|
| `Push` | 2.787 | `Less2` | 10 |
| `GetVariable` | 908 | `GetProperty` | 10 |
| `GetMember` | 734 | `Or` | 8 |
| `SetVariable` | 382 | `Greater` | 8 |
| `Pop` | 357 | `RandomNumber` | 7 |
| `SetMember` | 298 | `Delete` | 7 |
| `End` | 282 | `InitArray` | 6 |
| `CallMethod` | 270 | `GotoFrame2` | 4 |
| `Equals2` | 235 | `Decrement` | 4 |
| `Not` | 207 | `GotoFrame` | 4 |
| `If` | 182 | `RemoveSprite` | 4 |
| `Stop` | 159 | `GetURL2` | 2 |
| `DefineFunction` | 93 | `StopSounds` | 1 |
| `CallFunction` | 90 | `DefineLocal` | 1 |
| `DefineFunction2` | 82 | | |
| `Add2` | 75 | | |
| `Play` | 74 | | |
| `And` | 71 | | |
| `Jump` | 66 | | |
| `ConstantPool` | 56 | | |
| `GotoLabel` | 53 | | |
| `Trace` | 49 | | |
| `Increment` | 32 | | |
| `Subtract` | 22 | | |
| `Multiply` | 12 | | |
| `NewObject` | 12 | | |
| `Divide` | 11 | | |

**Not:** `With`, `Enumerate`, `StoreRegister`, `NewMethod`, `InstanceOf`, `Extends`, `CastOp`,
`Try`, `Throw`, `GetURL` gibi opcode'lar hiç geçmiyor. Bu, Lume için AVM1 alt kümesinin sınırını
kesin olarak çizer.

---

## Ek C. Lume AS2 API kullanımı

FFDec çıktısındaki 282 scriptte metin sayımı (kesin çağrı sayısı değil, kullanım göstergesi):

| Aile | Kullanım |
|---|---|
| MovieClip zinciri | `_parent` 438, `gotoAndStop` 169, `stop()` 160, `gotoAndPlay` 77, `play()` 74, `_visible` 41, `onPress` 26, `onEnterFrame` 11, `hitTest` 8, `onRollOver` 6, `onRollOut` 4, `_currentframe` 6, `_xmouse` 5, `_ymouse` 5, `nextFrame` 4, `prevFrame` 2, `_rotation` 4, `_width` 1, `_height` 1, `attachMovie` 3, `removeMovieClip` 4, `createEmptyMovieClip` 2 |
| Olay handler'ları | `onRelease` 85, `onPress` 26, `onRollOver` 6, `onRollOut` 4 |
| Ses | `Sound` 35, `attachSound` 3, `start(` 3, `setVolume` 4 |
| Diğer | `eval` 9, `delete` 7, `SharedObject` 2, `fscommand` 2, `Mouse.hide` 2, `curveTo` 2, `lineStyle` 2 |

Kullanılmayanlar (önemli): `#initclip`, `Object.registerClass`, `prototype`, `with`, `setInterval`,
`XML`, `LoadVars`, `TextField`, `Key`, `Stage`, `Color`, `MovieClipLoader`, `loadMovie`.

---

## Ek D. Samorost sınıf grupları ve as2c TODO dağılımı

| Grup | Dosya | Satır |
|---|---:|---:|
| `starling/` (1.6) | 64 | 13.760 |
| Oyun: `scenes/` | 8 | 4.848 |
| Oyun: `core/` (Assets/Global) | 4 | 4.670 |
| Oyun: `display/` (timeline) | 11 | 2.896 |
| Oyun: `gui/` | 4 | 1.125 |
| Oyun: kök (`Main`, `Samorost1`, …) | 5 | 1.009 |
| Oyun: `states/` | 3 | 90 |
| Gömülü PNG sınıfları | 54 | 810 |
| `com.adobe` (AGAL) | 1 | 908 |
| `com.hurlant` (crypto) | 6 | 326 |
| **Toplam** | **160** | **30.442** |

Temiz as2c denemesi: 220 sınıf, 0 parse hatası, 225 TODO, 188 dinamik ad.

---

## Ek E. Doğrulanan SHA-256 özetleri

| Dosya | SHA-256 |
|---|---|
| `Lume.exe` (Steam) | `ba7a947b9a501a1723508e388764113e27b85db7bc14f52b613473373cad0089` |
| `Lume.swf` | `b09230e556b7b101170c168e18d4e86c8b5219e4daeb0c34a94acd98b3ae9bd4` |
| `Main.swf` (Samorost 1) | `0ba23a7ca9c0d401a7439188c2407be5953e12a0c3ecbca5b792846aa0ff5b03` |
| `source/engine/source-manifest.json` (iki depoda aynı) | `023ea606828e46004bf0afff3989d4e7c762f2dc43eb8cf89d4acf0ada74654b` |

---

## Ek F. Komutlar (yeniden üretmek için)

```powershell
# Lume SWF etiket ve AVM1 opcode taraması
python lume-3ds\scripts\exe\recover.py ...   # Recovery sınıfı; bu raporda avm1_histogram.py ile

# FFDec ile script dışa aktarma
ffdec-cli.cmd -export script <çıktı> "lume-3ds\tools\detail\Lume.swf"
ffdec-cli.cmd -export script <çıktı> "C:\Program Files (x86)\Steam\steamapps\common\Samorost 1\Data\Main.swf"

# Samorost as2c denemesi
python flashporter\tools\as2c\as2c.py --src <FFDec scripts> --out <çıktı> --roots Main

# Samorost as2c denemesi (2 artefakt temizlenmiş kopya)
#   Assets.as:1800  ".trace(" -> "trace("
#   Global.as:805  "��push(" -> "§§push("
```

---

## Ek G. Depo envanteri (üst düzey)

| Depo | Ana klasörler |
|---|---|
| `flashporter` | `as3/`, `flash/`, `platform/`, `tools/`, `docs/`, `audit/`, `vendor/`, `build/`, `out/` |
| `lume-3ds` | `source/` (engine + game), `scripts/` (exe, java, tests, iw3_profile), `romfs/`, `player/`, `out/`, `resources/`, `third_party/`, `docs/` |
| `samorost1-3ds` | `source/` (engine + game), `scripts/`, `maps/`, `out/`, `resources/`, `tests/`, `docs/`, `third_party/` |
---

---

## 9. Uygulama ilerlemesi (8 Aralık 2026, aynı gün)

Bu bölüm auditin ilk halinden sonra yapılan genel düzeltmeleri ve doğrulanmış sonuçları kaydeder.
Yukarıdaki bölümler ilk durumun kaydıdır; bu bölüm onların yerini alır.

### 9.1 Yapılan genel değişiklikler

| Değişiklik | Dosya | Ne yapar |
|---|---|---|
| `avm2.intrinsics.memory` | `tools/as2c/lib/avm2/intrinsics/memory.as` | `li8/li16/li32/lf32/lf64/si8/si16/si32/sf32/sf64/sxi1/sxi8/sxi16/casi32/mfence`; `domainMemory` üzerinde, her zaman little-endian, pozisyonu değiştirmeden |
| Bellek testi | `tools/as2c/tests/cases/T_Avm2Memory.as` + `.expected` | 6 satır: bayt düzeni, işaretli okuma, float round-trip, endian bağımsızlığı, pozisyon koruma |
| `Vector.<T>` cast | `as3/as3rt.c` (`as3_is_vector`, `as3_as_vector`), `tools/as2c/emit_expressions.py` | `x is/as Vector.<T>` artık TODO değil; ADAPTATION: runtime öğe tipini saklamaz, her Vector geçer |
| Vektör testi | `T_Vector.as` + `.expected` | `as` başarılı, Array ve null için null |
| `§...§` ad kuralı | `tools/as2c/parse.py` (`section_name`), `tools/as2c/as2c.py` (`keep_linked`) | Rakamla başlayan ad `_` ile başlar (C sembolü geçerli olur); bağlayıcı aynı kuralı kullanır |
| Bağlayıcı testi | `T_LinkName.as` + `§0Lead§.as` + `.expected` | `§0Lead§` bağlanır ve `_0Lead` olarak derlenir |

### 9.2 Doğrulama

- Hedefli testler: **18/18 geçti** (T_Avm2Memory, T_LinkName, T_Vector; PC ASAN, collector stress,
  incremental, nursery, nursery+marking, 3DS derleme, braces).
- Tam `T_` test seti: `run_tests.py T_` → **EXIT=0**, logda **0 FAIL**
  (`%TEMP%\opencode\audit\as2c-full-T.log`).
- Paylaşılan `tools/as2c/tests/build` başka bir çalışan oturum tarafından kilitli olduğu için testler
  `%TEMP%\opencode\audit\flashporter-test` altındaki izole kopyada koştu.

### 9.3 Samorost deneme çevirisi, son durum

| Aşama | Sınıf | Parse hatası | TODO |
|---|---:|---:|---:|
| Ham FFDec çıktısı | 172 | 2 | 544 |
| 2 artefakt temizlenmiş | 220 | 0 | 225 |
| + memory intrinsics + Vector (8 Aralık) | 238 | 0 | 41 |
| + `§...§` adları ve bağlayıcı (8 Aralık) | **248** | **0** | **31** |
| + AIR stub'ları (`MouseCursorData`, `GameInput`, `DatagramSocket`) + `.trace` normalizasyonu | **251** | **0** | **20** |

Kalan 20 TODO: 2 `§§findproperty`, 1 `trace` (fonksiyon değeri olarak), 1 `Program3D`, 1 `Context3DTextureFormat` ve ~15 geçici `_locN_`/`_temp_N` (FFDec decompiler artefaktları). Yani çeviri tarafında kalan her şey ya **Stage3D katmanı** ya da **decompiler çıktısı**dır.

### 9.5 Hibrit `lib_native` denemesi (ilk iki iterasyon)

8 sahne sınıfı (`Scene`, `Start`, `Lyzar`, `Rybar`, `Vcely`, `Strom`, `Vodarna`, `Strojovna`) izole bir çalışma alanına alındı; bağımlılıkları (Starling, `display.*`, `core.*`, `gui.*`) için bildirim dosyaları yazıldı ve as2c `--only` ile çalıştırıldı:

| İterasyon | Sınıf | Parse hatası | TODO |
|---|---:|---:|---:|
| Boş bildirimler | 62 | 0 | 12 |
| Bildirimler tamamlandı | 64 | 0 | 5 |
| + `log.as` ve `Debug` stub'ı | 66 | 0 | **3** |

Kalan 3: `_loc4_` (FFDec'in bildirmediği geçici değişken), `trace` (fonksiyon değeri olarak) ve
`§§findproperty` (decompiler pseudo-op'u). Bu, sahne mantığının as2c ile çevrilebilir olduğunu
gösterir; sonraki adım bu sembolleri `sprite_timeline` VM'ine bağlayan C adaptörüdür.

**Adaptör (aynı gün, ikinci adım):** `NativeHybrid` sınıfı `lib_native` bildirimi ve
`flash/hybrid.h` C başlığıyla tanımlandı; `hybrid_bridge.c` bunu gerçek `SmVm`'e bağlar
(`DisplayObject.nativeId` = VM düğüm kimliği). `hybrid_main.c` gerçek `out/3ds/samorost1`
verisinden `Univerzal.spk` + `Start.spk` yükler, VM kökünü kurar ve as2c'nin ürettiği
`Scene_onInit`'i çağırır. Sonuç:

- 66 çevrilmiş sınıf + FlashPorter AS3/Flash runtime'ı + `sprite_timeline` VM'i MSVC ile
  **derlendi ve bağlandı** (0 derleme hatası).
- `Scene_onInit` çalıştı ve `initFocus` içinde **Scene.as satır 999'a kadar** izlendi
  (`As3_stepHook` ile satır satır doğrulandı).
- Orada durdu: FFDec `if(§§pop().mX != ...)` yazmış; eşleşen `§§push` olmadığı için
  `§§pop()` `undefined` döndürüyor (`as3: member read on null/undefined: undefined.mX`).
  Bu bir adaptör hatası değil, **decompiler artefaktı**dır; native projede de benzer ifadeler
  elle değiştirilmiştir (`port_rules.py`: "Two malformed Vodarna child-reordering expressions").

**Düzeltme tablosu ve kabul:** 67 `§§pop()` için açık bir tablo üretildi
(`hybrid/corrections.json`; önce eşleşen `§§push`, yoksa en yakın `_locN_ = _tempM` ataması) ve
kaynağın bir kopyasına uygulandı. Sonuç:

- `PASS Scene_onInit: listeners=3 stage=400x240 minScale=0.16 nativeId=0 vmRoot=0`
- `PASS Start_onTouchSensor: sensor enabled=0` — touch yolu "Domek" sensörünü bulup devre dışı
  bıraktı ve `_layerScene.play()` adaptörden geçerek `sm_play` ile gerçek VM düğümünü oynattı.

**Yedi sahne döngüsü:** her sahne ayrı süreçte, gerçek SPK'sıyla VM'e yüklenip `Scene_onInit` +
sahnenin kendi `onTouchSensor`'ı ile çalıştırıldı: **7/7 PASS** (exit=0):
`Start Lyzar Rybar Vcely Strom Vodarna Strojovna`, hepsinde `listeners=3 minScale=0.16`;
Start'ta sensör `enabled=0`, diğerlerinde `1` (o sahnelerde "Domek" dalı yok).

**Outro (8 Aralık, son tur): PASS.** `Start_onInit`'in `SceneOutro` dalı `lastScenePosition = "Strojovna"` ile çalıştırıldı; harness **8/8** verdi:
`Start Lyzar Rybar Vcely Strom Vodarna Strojovna Outro`, hepsi `exit=0`. Çökme zinciri sırayla
`dyn_get(Global_main_,"stage")` → `Scene__layerBoky->visible` → `zoomEnabled` setter'ının
`Starling.juggler.remove(...)` çağrısı olarak daraltıldı ve her biri stub'larla kapatıldı.
`rules.inc` hâlâ as2c çıktısıyla değiştirilmedi ve native testlerle karşılaştırılmadı.

Tam `T_` test seti son değişikliklerden sonra yeniden koştu: **EXIT=0** (`as2c-full-T2.log`).

### 9.4 Sıradaki iş

1. `§§findproperty` ve `.trace` artefaktlarının kararı (normalizasyon mu, kaynak temizliği mi).
2. Hibrit deneme: `lib_native` bildirimleri + `--only scenes.*` + mevcut `sprite_timeline` VM;
   `rules.inc`'in as2c çıktısıyla değiştirilmesi.
3. Stage3D/AIR katmanı (S-A yolu).