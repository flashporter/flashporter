# Kod İncelemesi: flash/ ve platform/ katmanları (2026-12-08)

- **Depo:** `C:\Users\furka\Documents\GitHub\flashporter`
- **Kapsam:** `flash/` (13 dosya) ve `platform/` (`3ds`, `flash`, `common`, `host`: 28 dosya) - toplam 41 `.c`/`.h` dosyası, hepsi baştan sona okundu.
- **Yöntem:** Bellek güvenliği (sınırlar, taşma, use-after-free, GPU tampon sınırları, doku/yüzey ömürleri), NULL denetimleri, tamsayı taşması, kaynak sızıntıları (ses, doku, yüzey), 3DS'e özgü konular (önbellek, VRAM/linear bellek, iş parçacıkları, asynclog), Flash davranışından ayrılan yerler ve yanıltıcı/ölü kod arandı.
- **Kod değiştirilmedi.** Bu rapor dışında hiçbir dosya yazılmadı.

**Genel sonuç:** Yüksek dereceli bulgu yok. En önemlileri üç **Orta** bulgu: ADPCM bağlam dizisinin sınır denetimi (`platform/3ds/media.c`), BitmapData boyut çarpımının 32 bit'te taşması (`flash/flash.c`) ve aynı dokunun bir karede iki farklı texel formuyla ezilmesi (`platform/3ds/gpu.c`). "Emin değilim" diye işaretlenenler GC stress testiyle doğrulanmadı.

---

## flash/

### flash/flash.c
- **Orta** - `flash/flash.c:467` (ayrıca `:510`, `:529-531`, `:576`): `BitmapData_new`/`BitmapData_ctor` genişlik ve yüksekliğe hiçbir sınır koymuyor (Flash: kenar başına 8191, en çok 16 777 215 piksel). `(size_t)width * height * 4` 32 bit'te (3DS) taşar: 65536x65536 için 0 baytlık blok ayrılır, `int32_t` çarpımı da taştığı için dolgu döngüsü hiç dönmez, ama sonraki `setPixel32(0,0,...)` bu bloğun dışına yazar - sessiz heap bozulması.
  Düzeltme (en azından taşma denetimi):
  ```c
  /* BitmapData_ctor başında */
  if (width < 0) width = 0;
  if (height < 0) height = 0;
  if (width > 8191 || height > 8191 || (int64_t)width * height > 16777215) {
      width = height = 0; /* Flash burada RangeError #2015 verir */
  }
  ```
- **Düşük** - `flash/flash.c:1212` ve `flash/flash.c:1278`: `malloc` sonuçları denetlenmeden yazılıyor (`fxs[x - c.x0]`, `cols[x - c.x0]`). as3_* ayırmalarından farklı olarak bunlar düz `malloc`: OOM'da NULL deref.

### flash/text.c
- **Düşük** - `flash/text.c:44-66`: `font_read` dosya açıldıysa her durumda `true` dönüyor; başlık ya da bir glif okunamazsa yarısı doldurulmuş bir Font kabul edilir ve `font_load` (`:139`) yedek fontları hiç denemez. Kesik bir `.font` dosyası sıfır metriklerle (görünmez metin) veya eksik gliflerle çizilir. `fread` başarısızsa `false` dönmeli.
- **Düşük** - `flash/text.c:209-212`: CRLF'de ('\r\n') '\r'den sonra bir de boş satır yerleşiyor; Flash iki karakteri tek satır sonu sayar. '\r' sonrası '\n' atlanmalı.

### flash/filters.c
- **Düşük** - `flash/filters.c:234`: `BitmapData_getPixel32(f->mapBitmap, ...)` `mapBitmap == NULL` iken NULL deref eder (`BITMAP_READ` makrosu `bd->gpuAuto` okuyor). AS3 sarmalayıcısı (`DisplacementMapFilter.applyTo`) null'u eliyor, ama C fonksiyonu `BitmapData_applyDisplacementFilter` doğrudan çağrılırsa korumasız; başta `if (f->mapBitmap == NULL) ...` gerekir.

### flash/raster.c
- **Düşük** - `flash/raster.c:548`: `malloc(sizeof(Number) * (count + 1))` - `count` `uint32_t`; `count == UINT32_MAX` ise `count + 1` sıfıra döner, hemen ardından `count` eleman yazılır (heap taşması). Pratikte ulaşılamaz, ama `if (count >= SIZE_MAX / sizeof(Number) - 1) return false;` ucuz bir önlem.

### flash/gpu.c
- **Düşük** - `flash/gpu.c:189-196`: `push()`'un OOM dalı ölü kod: `as3_realloc` OOM'da NULL değil, programı bitiriyor (as3gc.c `out_of_memory`). Yorum "overwrite the last command" diyor ama kod paylaşılan bir `static GpuCmd overflow` döndürüyor. Eğer bu dal bir gün çalışırsa, sonradan `Gpu_list.count--` yapan çağıranlar (`:691`, `:703`, `:1310`, `:1974`) hiç eklenmemiş bir komutu geri alır: gerçek bir komut kaybolur. Dal kaldırılmalı ya da `push()` NULL döndürüp çağıranlar denetlemeli.
- **Düşük** - `flash/gpu.c:286-287`: `Gpu_beginFrame` eski komutların `view`, `target`, `src` işaretçilerini temizliyor, ama `right` alanını temizlemiyor; amaç "geçen karenin komutları bitmap'lerini artık canlı tutmasın" olduğundan bu bir eksik - sağ göz resmi bir kare daha (dizi küçülünce daha uzun) canlı kalıyor. Aynı şekilde `lastCopy` (`:601`) hiç temizlenmiyor ve bir bitmap'i sürekli kök olarak tutuyor.
- **Düşük (emin değilim)** - `flash/gpu.c:1430`: `self->gpuAlias = source;` bir BitmapData alanına (eski blok olabilir) genç bir bloğu bariyersiz yazıyor; aynı desen `Gpu_settleTint` (`:1403`, `c->right = tinted`) ve `Gpu_sourceWritten` (`:175`, `c->src = snap`) için de var. `as3.h:186-188` "eski bir bloğa yazılan her işaretçi bariyerden geçmeli" diyor; `flash.c` de `pixels`/`viewOf`/`cpuPatch` için `as3_store_ptr` kullanıyor. `alias_of` (`:1449-1458`) bir sonraki karede `gpuAlias`'ı dereference ettiği için, minor collection genç kaynağı toplarsa use-after-free olur. `AS3_STORE_WB` ile düzeltilmeli.

### flash/geom.c, flash/sound_backend.c
- Bulgu yok. (`sound_backend.c`'de `crc_of` her çağrıda CRC tablosunu yeniden kuruyor: yalnızca performans notu.)

### Başlıklar: flash.h, gpu.h, media.h, text.h, filters.h, sound_backend.h
- Bulgu yok (bildirim/yorum).

---

## platform/3ds

### platform/3ds/gpu.c
- **Orta** - `platform/3ds/gpu.c:796-800`: bir bitmap farklı bir blend moduyla (ör. NORMAL sonra OVERLAY/DARKEN/INVERT) çizilince `t->form` değişiyor ve **aynı `C3D_Tex`** yeniden yükleniyor. GPU komut listesi kayıt bittikten sonra çalıştığı için karedeki önceki çizimler de en son yüklenen texel'leri okur (normal çizim overlay texel'leriyle). Boyut/dar doku değişiminde (`:713`) yapıldığı gibi form değişiminde de dokuyu emekliye ayırıp yeniden oluşturmak gerekir.
- **Düşük** - `platform/3ds/gpu.c:2112-2114`: yorum "`small` is made once at start-up (Gpu3ds_init)" diyor; `Gpu3ds_init` (`:1467`) onu özellikle yapmıyor, `Gpu3ds_prepare` (`:2678-2684`) ilk MOSAIC komutunda yapıyor. Yanıltıcı yorum.
- **Düşük** - `platform/3ds/gpu.c:2650-2675` (`Gpu3ds_prepare`): `target_make` gerektiğinde eski sahne render target'ını `C3D_RenderTargetDelete` ile siliyor. Yorum (`:2656-2658`) silmenin `C3D_FrameBegin`'den önce olmasını "GPU hâlâ kullanıyor olabilir" gerekçesiyle açıklıyor, ama silme `C3D_FrameBegin`'den **önce**, yani önceki karenin GPU işi sürerken olabiliyor; gerçek garanti `C3D_FrameBegin`'in beklemesi. Pratikte arada tüm bir oyun karesi geçtiği için risk düşük, ama gerekçe doğru değil.
- **Düşük** - `platform/3ds/gpu.c:104` ve `:180-207`: sayfa başlangıçları `int16_t` (`colX`, `rowY`, `starts`). 32767 pikselden geniş/yüksek bir BitmapData'da değerler taşıp negatife döner, doku geometrisi bozulur; `BitmapData` tarafında üst sınır olmadığı için erişilebilir. `int32_t` kullanmak ya da boyutu 8191 ile sınırlamak gerekir.

### platform/3ds/media.c
- **Orta** - `platform/3ds/media.c:243` ve `:574`: `.dsp` başlığındaki `ctxCount`, `ctxStep`, `dataBytes` birbirine karşı doğrulanmıyor. `queue_slot` `s->ctx[c] + (frame / s->ctxStep) * 4` ile bağlam dizisini okuyor; bozuk/kısaltılmış bir dosyada `frame / ctxStep >= ctxCount` olursa ayrılan bağlam bloğunun dışına okunur. `dataOffset = 32 + 32*channels + 8*ctxCount*channels` de `uint32_t` taşabilir.
  `load_dsp` içinde:
  ```c
  uint32_t frames = (s->samples + 13) / 14;
  if (s->ctxStep == 0 || s->ctxCount < (frames + s->ctxStep - 1) / s->ctxStep) return false;
  if (s->channels == 0 || s->dataBytes > (0xFFFFFFFFu - 32 - 32 * s->channels) / s->channels) return false;
  ```
- **Düşük** - `platform/3ds/media.c:88` ve `:175`: `static Voice voices[MAX_VOICES];` aynı çeviri biriminde iki kez (tentative definition; C'de geçerli, tek nesne). Kafa karıştırıcı; `:88` silinmeli.
- **Düşük** - `platform/3ds/media.c:437-505`: `FlashMediaBackend_fromPcm` `channels` değerini doğrulamıyor. `channels > 2` olursa `FlashMediaBackend_play` içindeki `chn[2]`, `wbuf[2][2]`, `buf[2][2]` dizileri taşar. Bugün tek çağıran (`flash/sound_backend.c:55`) 1..2 denetliyor, ama katmanın sözleşmesini kendisi korumalı.
- **Düşük** - `platform/3ds/media.c:126`: okuyucu iş parçacığı `vo->io[i] = READ_DONE;` yazımını `__dmb()` olmadan yapıyor; aynı dosyadaki `ahead` yolu (`:134-135`) bariyeri bilerek kullanıyor. Zayıf sıralı ARM'da tüketici bayrağı görüp tamponu eski haliyle okuyabilir.
- **Düşük** - `platform/3ds/media.c:379-392`: indeksten gelen başlıkla `load_dsp` yarı yolda başarısız olursa ve `.dsp` dosyası yoksa (`f == NULL`) `LoadedSound`'un kısmi alanları (rate, samples, channels...) sıfırlanmıyor; sonuç `samples != 0` ama `adpcm == false` ve veri yok olan bozuk bir kayıt olabiliyor.
- **Düşük** - `platform/3ds/media.c:373`: müzik tespiti yalnızca `"/music/"` arıyor; `flash/media.h:8-9` sözleşmesi "adında /music/ ya da music olan" diyor. "songs/music1.mp3" gibi bir dosya Music ayarından etkilenmez; yorum ya da kod düzeltilmeli.

### platform/3ds/asynclog.c
- **Düşük** - `platform/3ds/asynclog.c:118-127` ve `:158-179`: halka tampon `head & (size - 1)` ile indekslendiği için `bytes` 2'nin kuvveti olmalı; `AsyncLog_open` bunu denetlemiyor. `bytes == 0` ise `stream_write` sonsuz döngüye girer (`room` hep 0). Ayrıca `streams[slot] = s;` `ioLock` alınmadan yayınlanıyor, oysa yazıcı iş parçacığı aynı diziyi kilit altında okuyor. `if (bytes == 0 || (bytes & (bytes - 1)) != 0) return NULL;` ve atamanın kilit altına alınması yeterli.

### platform/3ds/plays.c
- **Düşük** - `platform/3ds/plays.c:230-235`: `numbers[0] + 1` `int32` taşabilir (klasör adı 2147483647 ise); `!new_folder(folder)` dalındaki `rmdir(folder)` var olan boş bir oyun klasörünü de silebilir. `atoi` taşan adlarda tanımsız davranış. `strtol` + aralık denetimi ve `rmdir` yalnızca klasör gerçekten bu çağrıda oluşturulduysa.

### platform/3ds/screen3ds.h
- **Düşük** - `platform/3ds/screen3ds.h:23-29` ve `:47`: `screen3ds_pow2` 2^30'dan büyük değerde taşıp sonsuz döngüye girer; 1024 denetimi `Screen3ds_fit` içinde, `pow2` çağrıldıktan **sonra** yapılıyor. Bugünkü çağıran yalnızca 400x240 ekran resmini veriyor, ama başlık yeniden kullanılabilir.

### platform/3ds/gpu3ds.h, platform/3ds/plays.h, platform/3ds/asynclog.h
- Bulgu yok.

---

## platform/flash

### platform/flash/main_3ds.c
- **Düşük** - `platform/flash/main_3ds.c:547-563`: `end_frame`'i anlatan uzun yorum, ilgisiz `state_text` fonksiyonunun üstünde duruyor. Ayrıca `end_frame(u32 begunAt)` parametresi artık kullanılmıyor (`(void)begunAt`); yorumun anlattığı "begunAt oyun güncellemesinden sonra alınıyordu" mantığı koddan kalkmış. Yorum `end_frame`'in üstüne taşınmalı, parametre silinmeli.
- **Düşük** - `platform/flash/main_3ds.c:1059` ile `:1077`: yorum "en çok 6 satır" diyor, kod `slowLines < 20` ile 20 satıra izin veriyor.

### platform/flash/flash_port.c
- **Düşük** - `platform/flash/flash_port.c:18` ve `:513`: `lastButtons` yalnızca yazılıyor, hiç okunmuyor (ölü değişken).
- **Düşük** - `platform/flash/flash_port.c:1490-1493`: `dump()` sınıf adını yazdırırken `k ? k->name : "?"` ile NULL'u ele alıyor, ama hemen sonraki `strcmp(k->name, "Bitmap")` NULL'da çöker.

### platform/flash/host_main.c, platform/flash/flash_port.h, platform/flash/port_hooks.h
- Bulgu yok.

---

## platform/common

### platform/common/relief.c
- **Düşük** - `platform/common/relief.c:280-284`: `Relief_stand`'ta `rise <= 0` iken `top = (feet - nearest) / rise` sonsuz olur ve `(uint32_t)(top * 16.0f)` tanımsız dönüşüme girer. `if (!(rise > 0)) return;` eklenmeli.
- **Düşük** - `platform/common/relief.c:137` ve `:202-233`: `Relief_draw` `r->sheet == NULL` veya `r->tileW == 0` durumunu denetlemiyor; `compose` içinde `r->sheet->width / r->tileW` NULL deref / sıfıra bölme olur. Port API'si olduğu için başta bir denetim gerekir.
- **Düşük** - `platform/common/relief.c:43` ve `:131` (ayrıca `:173-174`): kare sayısı `frames & 0xFFFF` ile 16 bite kırpılıp anahtara 16 bit olarak paketleniyor; 65 535'ten çok kareli bir derinlik dosyası yanlış eşleşir. Döşeme indeksleri de `int16_t` (`now[i]`, `Block.tiles`): 32 767'den çok döşemeli bir sheet yanlış çizilir.

### platform/common/script.c
- **Düşük** - `platform/common/script.c:102` ve `:151-155`: `steps` satırı 1000 karakterden uzunsa `fgets` onu böler; devamı "steps" anahtarı olmadan yeni bir satır gibi yorumlanır (`%u %15s ...` ile sahte olaylar). Yazan taraf satırları kısa tutuyor (60 adım), ama elle yazılmış/eski kayıtlar bozulabilir. Satır tamponu büyütülmeli ya da uzun satır açıkça reddedilmeli.

### platform/common/mapview.c, platform/common/pen.c, platform/common/playlog.c
- Bulgu yok.

### platform/common/relief.h, script.h, playlog.h, pen.h, mapview.h, gpuview.h, buttons.h
- Bulgu yok.

---

## platform/host

### platform/host/sampler.c
- **Düşük** - `platform/host/sampler.c:108-112`: `fns = realloc(fns, ...)` sonucu denetlenmiyor; NULL'da `&fns[fnCount++]` çöker (yalnızca profil modunda, OOM'da).

### platform/host/media.c
- **Düşük** - `platform/host/media.c:86-104`: `(made)` yuvası yeniden kullanılırken `plays[id]` sıfırlanmıyor; `HostMedia_plays(part)` eski sesin çalma sayısını yeni sese yazıyor (yalnızca tanılama).

### platform/host/gcroots.c
- Bulgu yok.

---

## Kapsam listesi

| Dosya | Bulgu |
|---|---|
| flash/filters.c | Düşük 1 |
| flash/filters.h | - |
| flash/flash.c | Orta 1, Düşük 1 |
| flash/flash.h | - |
| flash/geom.c | - |
| flash/gpu.c | Düşük 4 |
| flash/gpu.h | - |
| flash/media.h | - |
| flash/raster.c | Düşük 1 |
| flash/sound_backend.c | - |
| flash/sound_backend.h | - |
| flash/text.c | Düşük 2 |
| flash/text.h | - |
| platform/3ds/asynclog.c | Düşük 1 |
| platform/3ds/asynclog.h | - |
| platform/3ds/gpu.c | Orta 1, Düşük 3 |
| platform/3ds/gpu3ds.h | - |
| platform/3ds/media.c | Orta 1, Düşük 5 |
| platform/3ds/plays.c | Düşük 1 |
| platform/3ds/plays.h | - |
| platform/3ds/screen3ds.h | Düşük 1 |
| platform/common/buttons.h | - |
| platform/common/gpuview.h | - |
| platform/common/mapview.c | - |
| platform/common/mapview.h | - |
| platform/common/pen.c | - |
| platform/common/pen.h | - |
| platform/common/playlog.c | - |
| platform/common/playlog.h | - |
| platform/common/relief.c | Düşük 3 |
| platform/common/relief.h | - |
| platform/common/script.c | Düşük 1 |
| platform/common/script.h | - |
| platform/flash/flash_port.c | Düşük 2 |
| platform/flash/flash_port.h | - |
| platform/flash/host_main.c | - |
| platform/flash/main_3ds.c | Düşük 2 |
| platform/flash/port_hooks.h | - |
| platform/host/gcroots.c | - |
| platform/host/media.c | Düşük 1 |
| platform/host/sampler.c | Düşük 1 |

**Toplam:** 41 dosya; 3 Orta, 30 Düşük; 25 dosyada bulgu yok (başlıkların hepsi ve 10 kaynak dosya).
