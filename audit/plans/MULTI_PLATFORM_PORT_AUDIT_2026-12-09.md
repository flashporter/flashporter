# FlashPorter çoklu platform liman denetimi: Wii, PSP, DS/DSi ve GBA

**Tarih:** 9 Aralık 2026
**Kapsam:** `flashporter` motoru (çevirici hariç çalışma zamanı, Flash katmanı, platform katmanı, derleme/paketleme araçları, test altyapısı) ve oyun depolarının bugünkü boyutları.
**Hedefler:** Nintendo Wii (ve aynı mimariden GameCube), Sony PSP, Nintendo DS / DSi ve Game Boy Advance.
**Durum:** Kod incelemesi tamamlandı. Bu denetimde hiçbir hedef platformta **derleme veya koşu yapılmadı**; bulgular kaynak okumasına, depodaki ölçüm kayıtlarına ve doğrulanmış donanım belgelerine dayanır.
**Dil:** Türkçe (audit klasörünün kuralı). Teknik adlar İngilizce bırakılmıştır.

> Bu belgedeki tüm satır numaraları ve dosya yolları 9 Aralık 2026'daki ağaca aittir. Kod değiştikçe yenilenmeleri gerekir.

---

## 0. Yönetici özeti

### 0.1 Hüküm tablosu

| Hedef | Hüküm | Kısa gerekçe |
| --- | --- | --- |
| **Wii** (GameCube ile aynı mimari) | **GO - ilk hedef** | 88 MB RAM, 729 MHz PowerPC, çift duyarlık FPU, olgun `devkitPPC`/`libogc` araç zinciri ve Dolphin emülatörü. Tek büyük teknik borç büyük-endian (big-endian) veridir ve sınırlıdır. |
| **PSP** | **KOŞULLU GO - ikinci hedef** | 333 MHz MIPS, 32 MB (Slim: 64 MB), esnek GU grafik hattı. En büyük risk `Number = double`: Allegrex FPU yalnız tek duyarlık destekler, double yazılımda çalışır. Önce ölçüm gerekir. |
| **DS / DSi** | **YALNIZ ARAŞTIRMA - genel hedef değil** | 4 MB RAM (DSi: 16 MB), FPU yok, 67 MHz (DSi: 133 MHz). UX açısından en iyi eşleşme (iki ekran + dokunmatik) ama yalnız en küçük oyunlar için bir "DS profili" denenebilir. |
| **GBA** | **NO-GO** | 288 KB RAM, 16,78 MHz, FPU yok, işletim sistemi/dosya sistemi/iş parçacığı yok. Tek 240x160 32-bit tampon 153 KB'dir. Bu, ayrı bir "AS3 alt kümesi yorumlayıcısı" projesi olur. |

### 0.2 En önemli on sonuç

1. **Katman ayrımı gerçek ve iyi**: `as3/` ve `flash/`, hiçbir platform başlığını içe aktarmıyor. Platforma bağımlılık yalnız geri çağırma (callback) yüzeyindedir. `platform/flash/flash_port.c` (1 456 satır) PC ve 3DS'te aynı dosyadır ve oyunu tanımaz.
2. **32-bitlik kanıtlanmış**: 3DS derlemesi 32-bit işaretçiyle çalışır. Hedef konsolların hepsi 32-bit olduğu için `size_t`, işaretçi ve `long` boyutu risk değildir.
3. **Büyük-endian hiç denenmemiştir**: PC ve 3DS küçük-endian'dır. Wii büyük-endian'dır. Dil çalışma zamanı büyük ölçüde değer tabanlı olduğu için güvenlidir; ama ikili varlık biçimleri ve PCM16 açıkça küçük-endian yazılıp okunmaktadır.
4. **Varlık biçimleri küçük-endian**: resim/palet/RLE, font, derinlik haritası, ses indeksi `struct.pack("<...")` ile yazılıyor; çalışma zamanı `fread` ile doğrudan `uint32_t`'ye okuyor.
5. **`Number` her yerde `double`**: PSP'de yazılımda, DS/GBA'da FPU olmadan. Bu, PSP'de ölçülmesi gereken, DS/GBA'da belirleyici olan maliyettir.
6. **Bellek ölçeği acımasız**: 3DS'te uygulamaya ~96 MB heap + 24 MB linear heap verilir. DS'in tamamı 4 MB, GBA'nın 288 KB. Ölçülen oyun paketleri 2,5 MB (helloworld) ile 165 MB (anodyne) arasında.
7. **GPU oynatıcı tamamen 3DS'e özgü**: `platform/3ds/gpu.c` 3 060 satır + PICA encoder `pica.h` 405 satır. Ancak CPU referans yolu var (`Flash_gpu = false`); ilk bring-up GPU olmadan yapılabilir.
8. **Ses arka ucu tamamen NDSP/DSP-ADPCM'e özgü**: `platform/3ds/media.c` 855 satır; `.dsp` biçimi 3DS'in DSP-ADPCM'idir. Her platform için yeni arka uç ve varlık dönüşümü gerekir.
2. **Ekran geometrisi derleme zamanında 3DS sabitidir**: `FLASH_SCREEN_W/H 400x240`, `FLASH_BOTTOM_W/H 320x240` (`platform/flash/flash_port.h:23-28`), 31 eşleşme. Parametreleştirme küçük ama zorunlu bir iştir.
10. **Test altyapısı taşınabilir bir hazinedir**: metin tabanlı `script.h` senaryoları, `Flash_stateHash` ve `check` satırları, kaydedilmiş oyunlar. Dolphin/PPSSPP/melonDS/mGBA üzerinde aynı senaryolar deterministik koşabilir.

### 0.3 Karar önerisi

**Wii'yi ilk hedef yap.** Nedeni yalnız donanım gücü değil: Wii portu, platform dikişini gerçekten zorlar (büyük-endian, tek ekran, işaretçi, sabit işlevli GPU, yeni ses, yeni paketleme) ve geri kalan her platformun ihtiyacı olan ortak iş paketlerini üretir. PSP ikinci sıradadır. DS/DSi ancak Wii ve PSP'den sonra, ayrı bir "DS profili" olarak ele alınmalıdır. GBA hedef değildir.

---

## 1. Kapsam, yöntem ve kanıt tabanı

### 1.1 İncelenen belgeler

- `README.md`, `AGENTS.md`, `docs/PORTING_GUIDE.md`, `docs/AS2C_GENERAL_PLAN.md`, `docs/MIMARI_HEDEFLER.md`
- `audit/README.md` ve audit kayıtlarının dizin yapısı
- `flixel-3ds/README.md` (üst proje; el ile port edilen C Flixel tarafı)

### 1.2 İncelenen kaynak

- `as3/` tamamının başlıkları ve kritik gövdeleri (`as3.h`, `as3rt.h`, `as3gc.c`, `as3rt.c`, `bytes.c`, `avm1.h`)
- `flash/` başlıkları ve kritik gövdeleri (`flash.h`, `gpu.h`, `sound_backend.c`, `media.h`, `raster.c` taraması)
- `platform/` tamamı: `platform/3ds/*`, `platform/common/*`, `platform/flash/*`, `platform/host/*`
- `tools/port.py` (derleme, varlık, paketleme, dağıtım, test bölümleri), `tools/game_schema.py`
- `.github/workflows/tests.yml`, `tools/game_repo/workflows/build-3dsx.yml`
- Oyun paketleri: `release/*.3dsx` boyutları (ölçüldü)

### 1.3 Ölçülen şeyler (9 Aralık 2026)

Satır sayıları `Get-ChildItem ... | Measure-Object -Line` ile ölçüldü:

| Katman | Satır |
| --- | ---: |
| `as3/` (12 dosya, .c/.h) | 15 483 |
| `flash/` (15 dosya) | 8 686 |
| `platform/3ds/` | 5 053 |
| `platform/common/` | 945 |
| `platform/flash/` | 3 408 |
| `platform/host/` | 529 |

Oyun paketleri (3DS `.3dsx`, kod + varlıklar):

| Oyun | Boyut |
| --- | ---: |
| helloworld | 2,5 MB |
| mode | 3,2 MB |
| canabalt | 10,6 MB |
| blockscometh | 11,5 MB |
| fearless | 16,8 MB |
| snailiad | 27,0 MB |
| kingdom | 39,7 MB |
| anodyne | 165,0 MB |

(23 oyunun yalnız 8'i bu makinede ölçüldü; diğerleri aynı aralıkta varsayılmalı, ölçülmedi.)

Depodaki mevcut kayıtlar: 9 Aralık 2026 itibarıyla **1128/1128 test geçti** ve 23 oyunun tamamı `check`'ten geçti (`docs/MIMARI_HEDEFLER.md:3`). 3DS'te uygulamaya en çok **96 MB heap** verilir (`docs/PORTING_GUIDE.md:254`); varsayılan **24 MB linear heap** ayrıdır (`platform/flash/main_3ds.c:56-66`).

### 1.4 Doğrulanmayanlar ve sınırlar

- Hiçbir hedef platformta derleme, bağlama veya koşu yapılmadı.
- Hedef donanımda ölçüm yok; tüm performans ifadeleri mimari çıkarımdır.
- Wii/PSP/DS/GBA gerçek cihaz doğrulaması yok.
- Efor tahminleri mühendislik yargısıdır, ölçüm değildir (bkz. bölüm 11).
- 23 oyunun 15'inin paket boyutu bu makinede yoktu.

### 1.5 Şiddet ölçeği

| Kod | Anlam |
| --- | --- |
| **P0** | Hedefte çalışmayı doğrudan engeller; ilk bring-up'tan önce çözülmeli. |
| **P1** | Bir platformun tamamını ciddi biçimde kısıtlar; MVP'den önce ele alınmalı. |
| **P2** | Oyun/fps/UX kalitesini düşürür; planlı iş. |
| **P3** | Fırsat veya düşük risk; sonra ele alınabilir. |

---

## 2. Bugünkü mimari

### 2.1 Katmanlar

```
Oyunun AS3 kaynağı + kendi Flixel'i + AS3 kütüphanesi (tools/as2c/lib)
        │  tools/as2c (parse → AST → C)
        ▼
generated/game/gen/*.c  +  gen.h  +  reflect.c  +  classes.c
        │
        ├── as3/     dil çalışma zamanı + GC (platformdan bağımsız)
        ├── flash/   Flash Player katmanı (BitmapData, display list, metin, ses arka ucu)
        ├── platform/flash/   Flash Player rolü (stage, olaylar, kareler) - PC ve 3DS'te ortak
        ├── platform/<hedef>/  hedefe özgü ekran, GPU oynatıcı, ses, dosya, thread
        └── vendor/  engine adaptörleri (numeric.h)
```

### 2.2 Platform dikiş yüzeyi

Bu tablo, yeni bir platformun gerçekten dokunmak zorunda olduğu sözleşmedir:

| Yüzey | Bildirim | Bugünkü 3DS uygulaması | Yeni platformun sorumluluğu |
| --- | --- | --- | --- |
| Ana döngü / sahne | `platform/flash/flash_port.c` | `main_3ds.c` (1 254 satır) | Kendi `main`'i |
| Ekran sunumu | `main_3ds.c`, `screen3ds.h` | Citro2D, 400x240 + 320x240 |
| GPU oynatıcı | `flash/gpu.h` kancaları, `gpu3ds.h` | PICA/Citro3D (3 060 satır) | GX / GU / DS-2D/3D / GBA bitmap |
| Ses | `flash/media.h` (7 fonksiyon) | NDSP (`media.c` 855 satır) | AX / sceAudio / libnds / libgba |
| Girdi | `platform/common/buttons.h`, `FlashKey` | `hidKeysHeld` | Kendi pad/tuş eşlemesi |
| Saat | `as3_gc_now_ms/us`, `as3_getTimer` | `svcGetSystemTick` | Kendi zamanlayıcısı |
| Heap / GC kökleri | `as3_gc_heap_region`, `as3_gc_add_root`, `as3_gc_set_stack_base` | newlib `sbrk` + `fake_heap_end` | Kendi heap kurulumu |
| Dosya / kayıt | `NativeFile_*`, `PORT_DATA_ROOT` | `sdmc:/3ds/<oyun>` | SD/USB/MS/NitroFS |
| Thread / kilit | `NativeFile_guard/wake`, platform thread'leri | `LightLock`, `threadCreate` | LWP / sceKernel / ARM7 |
| Log | `asynclog.c`, `runtime.log` | SD dosyası | Kendi log çıkışı |
| Paketleme | `tools/port.py build/cia/deploy` | smdh + 3dsxtool + cia + Azahar | dol / EBOOT.PBP / .nds / .gba |
| Test | `.github/workflows/tests.yml`, `tools/azahar` | PC + Azahar | Yeni emülatör koşucuları |

### 2.3 3DS'e özgü kod envanteri

| Dosya | Satır | Görev |
| --- | ---: | --- |
| `platform/3ds/gpu.c` | 3 060 | PICA oynatıcı: dokular, çizim hedefleri, yüzeyler, blend |
| `platform/3ds/pica.h` | 405 | AGAL → PICA komut kodlayıcı (Stage3D planı) |
| `platform/3ds/media.c` | 855 | NDSP ses: DSP-ADPCM, PCM, akış, kanallar |
| `platform/3ds/plays.c` | 248 | Kaydedilmiş oyunlar |
| `platform/3ds/asynclog.c` | 210 | Asenkron log yazıcı |
| `platform/3ds/screen3ds.h` | 159 | Ekran dokusu (Morton düzeni), BMP dökümü |
| `platform/flash/main_3ds.c` | 1 254 | Ana program: heap, thread'ler, dosya, girdi, saat, çökme |
| **Toplam** | **~6 200** | |

Buna `tools/home` (CIA/smdh), `tools/azahar`, `tools/dspadpcm`, `tools/game_repo/workflows/build-3dsx.yml` ve `port.py`'nin 3DS bölümleri (66 "3ds" eşleşmesi) eklenir.

### 2.4 Varlık ve veri yolları

- 3DS'te varlıklar `romfs` içine gömülür; `.3dsx`/`.cia` paketinin büyük kısmı budur.
- Kayıtlar (`*.sol`), `runtime.log`, `autotest.txt` ve kaydedilmiş oyunlar `PORT_DATA_ROOT` altına yazılır (varsayılan `sdmc:/3ds/<oyun>`).
- İkili varlık biçimleri Python araçlarıyla üretilir (`tools/port.py`): resimler (palet/RLE/deflate), fontlar, derinlik haritaları, sesler, ses indeksi.

### 2.5 Derleme ve paketleme

- 3DS derlemesi: `devkitARM` (`-march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft`), `-O2 -g -std=gnu11 -fwrapv`, `libctru` + `citro2d` + `citro3d`.
- Paketleme: `smdhtool` → `3dsxtool` (romfs) → `.3dsx`; `.cia` için `makerom`/`bannertool`.
- Dağıtım: Azahar emülatörünün SD kart klasörüne kopyalama.
- Oyun deposu iş akışı: `build-3dsx.yml` (3DSX + CIA + GitHub Release).
- CI: PC testleri (Windows) + devkitARM derleme kontrolü (Ubuntu, `devkitpro/devkitarm`).

---

## 3. Taşınabilirlik temeli: ne hazır?

### 3.1 Dil çalışma zamanı (`as3/`)

**Hazır:**
- 32-bit hedeflerde çalışacak şekilde yazılmış (3DS kanıtı). `uintptr_t`, `int32_t`, `uint32_t` tutarlı kullanılıyor.
- `Any` değer modeli ve `AnyBox` paketlemesi ham bellek düzeni yerine değer aritmetiği kullanıyor (`as3rt.h:53-114`). Bu, büyük-endian'da doğru kalır.
- `ByteArray` AS3 semantiğini uyguluyor: `bigEndian` varsayılanı, okuma/yazma bayt bayt (`bytes.c:412-427`).
- `try/catch` `setjmp/longjmp` ile; her GCC hedefinde var.
- Thread'ler çekirdekte değil, yalnız kanca olarak: `NativeFile_guard/wake` (`as3rt.h:292-295`). Tek iş parçacıklı hedefte NULL bırakılabilir.

**Platforma bağlı kalanlar:**
- Heap bölgesi: `as3_gc_heap_region` (`as3gc.c:508-533`) isteğe bağlıdır. Çağrılmazsa toplu malloc kullanılır.
- GC kökleri ve stack tabanı: `as3_gc_add_root`, `as3_gc_set_stack_base`. **Yeni platform bunları kurmak zorundadır**, yoksa yerel değişkenler kök sayılmaz.
- Saat: `as3_getTimer` 3DS'te `svcGetSystemTick`, diğerlerinde `clock()` (`as3rt.c:303-310`). Konsollarda `clock()`'un ilerlediği garanti değil; platform saati gerekir.
- `memalign` (yalnız 3DS dalı), `_aligned_malloc` (Windows), `posix_memalign` (diğer): `as3gc.c:496-506`.

### 3.2 Çöp toplayıcı (`as3gc.c`)

**Hazır:**
- Konservatif mark & sweep; büyük-endian'da da doğru çalışan kelime taraması.
- Artımlı işaretleme, nursery, zayıf hücreler, finalizer tablosu.
- Heap bölgesi isteğe bağlı; PC'de de bölge yoktur ve çalışır.

**Hedefe göre ayar gerekir:**

| Parametre | Varsayılan | Küçük bellek hedefinde |
| --- | ---: | --- |
| Toplama eşiği (`as3_gc_threshold`) | 6 MB (`as3gc.c:149`) | DS'te RAM'in altında; ör. 2 MB |
| Nursery (`as3_gc_nurseryBytes`) | 1 MB (`as3gc.c:3019`) | DS'te 128-256 KB |
| Süper blok (`SUPER_BYTES`) | 256 KB (`as3gc_internal.h:86-97`) | GBA'da tek başına RAM'in neredeyse tamamı |
| Blok (`CHUNK_BYTES`) | 16 KB | Aynı |

### 3.3 Flash katmanı (`flash/`)

**Hazır:**
- Pikseller `uint32_t` ARGB değeri olarak tutuluyor; renk aritmetiği değer tabanlı, endian bağımsız.
- GPU komut listesi (`GpuCmd`, `GpuSeg`, `GpuList`) platformdan bağımsız bir ara temsildir (`gpu.h:40-85`).
- CPU referans oynatıcı (`Gpu_playSoftware*`) her platformda çalışan düz C'dir; yeni GPU oynatıcısını doğrulamak için kullanılabilir.
- `BitmapData_fillSpan` ARM'da özel asm kullanır; diğer mimarilerde sade döngüye düşer (`flash.h:228-244`).

**Platforma bağlı:**
- GPU yüzeyleri ve `BitmapData` içindeki GPU alanları (durum tablosunun bir kısmı).
- Ses arka ucu (`sound_backend.c` → `media.h`).
- Metin için platformun font sağlaması.

### 3.4 `platform/flash` ortak katmanı

**Hazır:**
- `Flash_init`, `Flash_input`, `Flash_frame`, `Flash_render`, `Flash_fit`, odak penceresi, alt ekran varsayılanı, script komutları.
- Oyunu tanımıyor: `port_hooks.h` üzerinden per-game kancalarla konuşuyor.

**Parametre gerekir:**
- Ekran boyutları sabit (`400x240` / `320x240`).
- Alt ekran varsayılanı ve dokunmatik kavramı 3DS'e göre.
- Stereo/3D yolları.

### 3.5 Araçlar

- `tools/as2c` ve Python varlık üreticileri platformdan bağımsız.
- `port.py`'nin hedef bölümleri 3DS'e bağlı.
- `tools/home`, `tools/azahar`, `tools/dspadpcm`, oyun deposu iş akışı 3DS'e özgü.

---

## 4. Bulgular

Her bulgu: **şiddet**, **etkilenen platformlar**, **kanıt**, **etki**, **öneri**.

### F-01 - İkili varlık biçimleri küçük-endian, doğrudan `uint32_t` okunuyor
- **Şiddet:** P0
- **Platform:** Wii (ve her büyük-endian hedef)
- **Kanıt:** `tools/port.py:241,263,267,269,299,342-358,1061` (`struct.pack("<...")`); okuyucu `flash/flash.c:1659+` (`fread` doğrudan `uint32_t` bloğa).
- **Etki:** Wii'de her resim başlığı, palet ve piksel kelimesi ters döner; oyunlar bozuk çizer veya çöker.
- **Öneri:** Biçimi tek ve küçük-endian tut; yükleme anında `read_u32le`/takas uygula. Oyun başına ayrı büyük-endian varlık seti üretme. Birim testi: aynı bayt dizisi BE ve LE yapıda aynı ARGB değerini vermeli.

### F-02 - PCM16 ve DSP başlıkları küçük-endian varsayıyor
- **Şiddet:** P0
- **Platform:** Wii
- **Kanıt:** `flash/sound_backend.c:45` ("little-endian, as the machines this runs on"); `platform/host/media.c:52-57` (DSP başlığı bayt bayt küçük-endian okunuyor); `tools/port.py:365` (dönüştürücü açıkça LE PCM yazıyor).
- **Etki:** Tüm 16-bit sesler bozuk çalar.
- **Öneri:** PCM'yi platforma girerken açıkça LE'den çöz; `.dsp` zaten 3DS'in DSP-ADPCM'i olduğu için Wii'de yeniden kodlanmalı (PCM16 veya AX ADPCM).

### F-03 - Ekran geometrisi derleme zamanında 3DS sabiti
- **Şiddet:** P0
- **Platform:** Tümü
- **Kanıt:** `platform/flash/flash_port.h:23-28`; 31 eşleşme (`flash_port.c:648-649,681,763-796,1208-1293`).
- **Etki:** Wii 640x480, PSP 480x272, DS 256x192x2, GBA 240x160 için yanlış ölçek/kırpma.
- **Öneri:** `FLASH_SCREEN_W/H` ve alt ekran boyutlarını platform başlığına taşı; ideal olarak çalışma zamanı değişkeni yap. `Flash_fit` zaten `SHOW_ALL` hesaplıyor.

### F-04 - GPU oynatıcı yalnız 3DS için var
- **Şiddet:** P0
- **Platform:** Tümü
- **Kanıt:** `platform/3ds/gpu.c` 3 060 satır; `pica.h` 405; `gpu3ds.h`; başka hiçbir platformda oynatıcı yok.
- **Etki:** GPU hız yolu olmadan CPU çizimi kalır; PSP/DS'te bu yavaş olur.
- **Öneri:** İlk bring-up'ta `Flash_gpu = false` ile CPU yolu kullan. Sonra `GpuList`'i okuyan minimal bir oynatıcı yaz (önce FILL/IMAGE/normal blend). CPU referans oynatıcıyla piksel karşılaştırması yapılabilir.

### F-05 - Ses arka ucu yalnız NDSP ve 3DS DSP-ADPCM
- **Şiddet:** P0
- **Platform:** Tümü
- **Kanıt:** `platform/3ds/media.c` 855 satır; `flash/media.h:13-24` sözleşmesi; `tools/dspadpcm` 3DS formatı; `tools/port.py:375-404` 3DS DSP notları.
- **Etki:** Wii AX, PSP `sceAudio`, DS 16 kanal ve GBA 4 kanal için hiç uygulama yok; `.dsp` varlıkları başka platformlarda çalınaz.
- **Öneri:** `media.h` sözleşmesini koru, her platform için yeni uygulama yaz. İlk aşamada sessiz bir uygulama (host'taki gibi) yeterlidir; ses sonra eklenir. Varlıkları platformda çözülecek biçimde üret (PCM16 en az ortak payda; AX ADPCM Wii için).

### F-06 - Platform servisleri `main_3ds.c` içinde toplanmış
- **Şiddet:** P1
- **Platform:** Tümü
- **Kanıt:** `platform/flash/main_3ds.c` 1 254 satır: heap, thread, dosya, girdi, saat, çökme, log, klavye.
- **Etki:** Yeni platform için bu dosyanın tamamı yeniden yazılır; bugün ortak bir sözleşme dosyası yok.
- **Öneri:** Faz 0'da `platform/<hedef>/platform.h` sözleşmesini tanımla (ekran, girdi, saat, dosya, log) ve `main_3ds.c`'yi bu sözleşmenin 3DS uygulaması olarak yeniden düzenle. Ortak döngü `platform/flash` içinde kalsın.

### F-07 - Derleme/paketleme/dağıtım boru hattı 3DS'e bağlı
- **Şiddet:** P1
- **Platform:** Tümü
- **Kanıt:** `tools/port.py` 66 "3ds" eşleşmesi; `port.py:1497-1542` (build), `1545-1560` (cia), `1597-1650` (deploy/azahar); `tools/home`; `tools/game_repo/workflows/build-3dsx.yml`.
- **Etki:** Yeni hedef için build/deploy/paketleme yok.
- **Öneri:** `port.py --platform <hedef> build|package|deploy` komut matrisi; `platform/<hedef>/build` kuralları; oyun deposu iş akışı şablonları.

### F-08 - `port.json` şeması yalnız `"3ds"` bölümünü tanıyor
- **Şiddet:** P1
- **Platform:** Tümü
- **Kanıt:** `tools/game_schema.py:7-8` (üst anahtarlar), `:88-125` (3ds bölümü).
- **Etki:** Yeni platformun tuş eşlemesi, dokunmatiği, ekran düzeni yapılandırılamaz.
- **Öneri:** `"wii"`, `"psp"`, `"nds"`, `"gba"` bölümleri; ortak `"input"`/`"screens"` alanları; eski oyunlar uyarısız çalışsın.

### F-09 - `Number = double`; hedef FPU'ları zayıf veya yok
- **Şiddet:** P1
- **Platform:** PSP, DS, GBA (Wii daha az)
- **Kanıt:** `as3/as3.h:23`; PSP Allegrex FPU yalnız tek duyarlık [H1]; DS/GBA'da FPU yok.
- **Etki:** Her sayı işlemi PSP'de libgcc yazılım rutini, DS/GBA'da benzeri olur. Flixel her karede binlerce double işlemi yapar.
- **Öneri:** PSP'de ilk iş bir mikrobenchmark ve oyun profili. Semantiği bozmadan yapılabilecekler: sıcak matris/trigonometri yollarını VFPU ile tek duyarlıkta hızlandırıp sonucu double'a geri döndürmek (yalnız doğruluk kanıtıyla), yoğun döngülerde tamsayı/fixed-point, gereksiz kutu/dönüşümleri azaltmak. DS/GBA'da double maliyeti tasarımı belirler.

### F-10 - Bellek ölçeği DS ve GBA'yı eler
- **Şiddet:** P1
- **Platform:** DS/DSi, GBA
- **Kanıt:** Ölçülen paketler 2,5-165 MB; 3DS heap ~96 MB; DS 4 MB (DSi 16 MB); GBA 288 KB. GC eşiği 6 MB, süper blok 256 KB.
- **Etki:** Yalnız en küçük oyunlar DS'te sınırda; GBA'da hiçbiri.
- **Öneri:** DS için ayrı profil: 16-bit çerçeve tamponu, küçültülmüş GC ayarları, varlık bütçesi, yalnız T0 oyunları. GBA'yı hedef listesinden çıkar.

### F-11 - Büyük-endian hiç denenmemiş
- **Şiddet:** P1
- **Platform:** Wii
- **Kanıt:** PC ve 3DS küçük-endian. `as3gc.c:2095-2101` AnyBox maskelemesi yalnız 64-bit'te; `flash/flash.c` ikili okuma; `main_3ds.c` BMP dökümü.
- **Etki:** F-01/F-02 dışında sürprizler olabilir; GC taraması 32-bit BE'de yanlışlıkla canlı tutma üretebilir.
- **Öneri:** devkitPPC ile derleme + Dolphin koşusu; `AnyBox` ve GC için BE birim testi; tüm ikili okuyucuları gözden geçir. Değer tabanlı kod (ARGB, Any) büyük ölçüde güvenli.

### F-12 - Heap bölgesi, GC kökleri ve stack tabanı her platformda kurulmalı
- **Şiddet:** P2
- **Platform:** Tümü
- **Kanıt:** `as3gc.c:508-533`; `as3.h:203-205`; `main_3ds.c:646,652-665`; `host/gcroots.c`; testlerde `as3_gc_set_stack_base`.
- **Etki:** Kurulmazsa konservatif GC yığındaki işaretçileri görmez; yerel değişkenlerde tutulan nesneler toplanabilir.
- **Öneri:** Platform başlangıç kontrol listesinin zorunlu maddesi. Wii/PSP/DS linker sembolleri (`__data_start`, `_end`, `__bss_start`) ve `main`'in yerel stack tabanı kullanılmalı. Heap bölgesi ilk aşamada çağrılmayabilir.

### F-13 - Thread ve kilit kancaları platforma bağlı
- **Şiddet:** P2
- **Platform:** Tümü
- **Kanıt:** `main_3ds.c:126-173` (kayıt thread'i), `platform/3ds/media.c:87-163` (ses okuyucu), `asynclog.c` (log yazıcı); `NativeFile_guard/wake` kancaları.
- **Etki:** Eşzamansız kayıt/log/ses olmadan oyun donar veya yavaşlar.
- **Öneri:** İlk bring-up tek iş parçacıklı (senkron kayıt/log) çalışsın; sonra her platformun thread API'siyle (libogc LWP, pspkernel, DS ARM7) eşzamansız yap.

### F-14 - Alt ekran, dokunmatik ve 3D UX'i 3DS'e özgü
- **Şiddet:** P2
- **Platform:** Tümü (DS hariç)
- **Kanıt:** `platform/flash/port_hooks.h:22-98` (alt ekran API'si); `flash_port.h:59-68` (`touch`, `tall`, `focus`); `audit/plans/LOWER_SCREENS_AND_3D_PLAN.md` (12 oyun ne alt ekran ne 3D kullanıyor → 11'i kullanıyor); `docs/PORTING_GUIDE.md:160` ("işaretçi sürdürmeyin" kuralı).
- **Etki:** Tek ekranlı platformlarda harita/düğme/menü gibi alt ekran içerikleri görünmez kalır; dokunmatik olmayan platformlarda etkileşim yeniden tasarlanmalı.
- **Öneri:** Varsayılan: alt ekran içeriğini üst ekrana kaplama (overlay) olarak çiz; aç/kapa için bir tuş. Wii'de IR işaretçisi doğal fare; PSP'de nub + ekran üstü imleç. Oyun bazında `port/<platform>/` düzeltmeleri.

### F-15 - Test ve CI yalnız PC + 3DS
- **Şiddet:** P2
- **Platform:** Tümü
- **Kanıt:** `.github/workflows/tests.yml`; `tools/azahar`; `tools/plays.py` PC/Azahar.
- **Etki:** Yeni platformlar regresyonsuz doğrulanamaz.
- **Öneri:** Derleme matrisi (devkitPPC, devkitPSP, devkitARM-NDS, devkitARM-GBA) + emülatör duman testleri (Dolphin, PPSSPP, melonDS, mGBA). Aynı `script.h` senaryoları ve `check` satırları kullanılabilir.

### F-16 - ARM'e özgü hızlı yol diğer mimarilerde yok
- **Şiddet:** P3
- **Platform:** Wii, PSP, DS, GBA
- **Kanıt:** `flash/flash.h:228-244` (`#if defined(__arm__) && !defined(__thumb__)`).
- **Etki:** Piksel doldurma PPC/MIPS'te daha yavaş; ölçülmeden önemli denemez.
- **Öneri:** Önce ölç; sonra PPC `dcbz`/`stfs` veya MIPS `sw` döngüleri ekle. DS/GBA ARM'de aynı asm ARM modunda yeniden kullanılabilir.

### F-17 - `char` işaretliliği, hizalama ve 64-bit yardımcıları derleme matrisiyle doğrulanmalı
- **Şiddet:** P3
- **Platform:** Wii (PPC), PSP (MIPS)
- **Kanıt:** Kod genelde `unsigned char`/`uint8_t` kullanıyor (`bytes.c`, `as3rt.c`), ama `(char)` dönüşümleri var (`bytes.c:363,368,894-897`; `as3rt.c:585-591`). `Any` boyutu `double` hizalamasına bağlı.
- **Etki:** Teorik olarak düşük; sayısal dönüşümlerde ince hatalar olabilir.
- **Öneri:** Her hedefte `-Wall -Wextra` ile derleme, `_Static_assert(sizeof(Any)==16)`, `CHAR_BIT==8`, `sizeof(double)==8`; `-fsigned-char`/`-funsigned-char` farkını test et.

### F-18 - `getTimer` platform saatine bağlı
- **Şiddet:** P2
- **Platform:** Tümü
- **Kanıt:** `as3rt.c:303-310` (`__3DS__` ise `svcGetSystemTick`, değilse `clock()`).
- **Etki:** `clock()` konsolda ilerlemezse oyun kareleri donar (3DS'te tam bu olmuş).
- **Öneri:** Her platform kendi monoton saatini `as3_gc_now_ms/us` ve `as3_getTimer` için sağlamalı.

### F-19 - Stack boyutu hedefe göre ayarlanmalı
- **Şiddet:** P2
- **Platform:** DS, GBA, PSP
- **Kanıt:** `main_3ds.c:55-56` `__stacksize__ = 1 MB`; üretilen kod derin iç içe çağrılar yapar.
- **Etki:** Küçük varsayılan stack'te taşma/çökme.
- **Öneri:** Linker yapılandırmasında en az birkaç yüz KB (PSP/DS), mümkünse 1 MB; GBA'da zaten yer yok.

### F-20 - 64-bit işlem maliyeti (AnyBox) FPU'suz hedeflerde belirgin
- **Şiddet:** P3
- **Platform:** DS, GBA, PSP (kısmen Wii)
- **Kanıt:** `as3rt.h:59-114` her liste erişiminde 64-bit kaydırma/maske; 32-bit hedeflerde GCC bunları çok komutlu dizilere açar.
- **Etki:** Array/Vector yoğun oyunlarda kare maliyeti artar.
- **Öneri:** Ölç; gerekirse 32-bit hedefler için ayrı bir paketleme (ör. iki 32-bit kelime + küçük nesne optimizasyonu) değerlendir. Semantiği bozma.

### 4.1 Olumlu bulgular

| Kod | Bulgu |
| --- | --- |
| P-01 | `as3/` ve `flash/` platform başlığı içermiyor; bağımlılık callback yüzeyinde. |
| P-02 | 32-bit doğruluğu 3DS ile kanıtlı; tüm hedef konsollar 32-bit. |
| P-03 | `AnyBox` ve `ByteArray` endian duyarlılığını doğru yönetiyor. |
| P-04 | Deterministik script/replay ve `Flash_stateHash` altyapısı platformlar arası doğrulamaya hazır. |
| P-05 | CPU referans oynatıcı (`Gpu_playSoftware`) yeni GPU oynatıcıları için hazır referans. |
| P-06 | `port.json` + `port/` override mekanizması platform bazlı düzeltmelere açık. |
| P-07 | PC host derlemesi hem MSVC hem GCC ile çalışıyor; derleyici taşınabilirliği kanıtlı. |

---

## 5. Hedef donanım profilleri

### 5.1 Wii (ve GameCube)

| Özellik | Değer |
| --- | --- |
| CPU | Broadway (PowerPC 750CL), 729 MHz, 32-bit, büyük-endian |
| FPU | 64-bit FPU; çift duyarlık destekli (3 çevrim toplama, 4 çevrim çarpma); paired-single hızlı yol [H2] |
| RAM | 88 MB toplam: 24 MB MEM1 (hızlı) + 64 MB MEM2; homebrew'e kalan kısmı daha az |
| GPU | Hollywood GX: sabit işlevli TEV hattı, dokulama, blend, EFB |
| Video | 640x480 (720x480'e kadar) |
| Ses | DSP + AX; 16-bit PCM/ADPCM, 48 kHz karışım |
| Depolama | SD, USB, DVD |
| Girdi | Wiimote(+Nunchuk), Classic Controller, GameCube kolu |
| Araç zinciri | `devkitPPC` + `libogc` + `libfat` |
| Emülatör | Dolphin |

GameCube aynı mimaridir (Gekko 485 MHz, daha az RAM, SD/USB yok); Wii portu bittikten sonra GameCube uyarlaması küçük bir ek iştir.

### 5.2 PSP

| Özellik | Değer |
| --- | --- |
| CPU | Allegrex (MIPS32), 333 MHz, 32-bit, küçük-endian |
| FPU | Standart FPU yalnız tek duyarlık; VFPU tek duyarlık vektör birimi; 64-bit işlemler yazılımda [H1] |
| RAM | 32 MB (PSP-1000) / 64 MB (2000 ve sonrası) |
| GPU | GU (Graphics Unit): donanım T&L, shader benzeri esneklik, render target |
| Video | 480x272 |
| Ses | `sceAudio` çıkışı; yazılım karışımı |
| Depolama | Memory Stick Pro Duo (`ms0:/`) |
| Girdi | D-pad, analog nub, 4 yüz düğmesi, L/R, select/start |
| Araç zinciri | `devkitPSP` / pspdev |
| Emülatör | PPSSPP |

### 5.3 Nintendo DS / DSi

| Özellik | DS | DSi |
| --- | --- | --- |
| CPU | ARM946E-S 67 MHz + ARM7TDMI 33 MHz | ARM9 133 MHz + ARM7 33 MHz |
| FPU | Yok | Yok |
| RAM | 4 MB ana + 32 KB paylaşılan + 64 KB ARM7 | 16 MB |
| VRAM | 656 KB | 656 KB |
| Ekran | 2 × 256x192, alt ekran dokunmatik | Aynı |
| Ses | 16 kanal (ARM7) | Aynı |
| Depolama | Kartuş; SD yalnız flashcart (DLDI) | SD kart |
| Araç zinciri | `devkitARM` + `libnds` | Aynı |
| Emülatör | melonDS / DeSmuME | melonDS |

### 5.4 Game Boy Advance

| Özellik | Değer |
| --- | --- |
| CPU | ARM7TDMI, 16,78 MHz, 32-bit (Thumb dahil) |
| FPU | Yok |
| RAM | 288 KB (256 KB EWRAM + 32 KB IWRAM) |
| VRAM | 96 KB (+ 1 KB OAM + 1 KB palet) |
| Ekran | 240x160 |
| Ses | 4 GB kanalı + 2 DMA, 8-bit DAC |
| Depolama | Kartuş ROM (32 MB'a kadar); kayıt SRAM/EEPROM/Flash |
| İşletim sistemi | Yok; dosya sistemi yok; iş parçacığı yok |
| Araç zinciri | `devkitARM` + `libgba` |
| Emülatör | mGBA |

### 5.5 Karşılaştırma

| | 3DS (referans) | Wii | PSP | DS | GBA |
| --- | --- | --- | --- | --- | --- |
| CPU MHz | 268 (New: 804) | 729 | 333 | 67 / 133 | 16,78 |
| FPU double | Donanım (VFP) | Donanım (PPC) | Yazılım | Yok | Yok |
| RAM | ~96 MB heap + 24 MB linear | 88 MB | 32/64 MB | 4/16 MB | 288 KB |
| Ekran | 400x240 + 320x240 | 640x480 | 480x272 | 2x256x192 | 240x160 |
| Dokunmatik | Var | Yok (IR işaretçi) | Yok | Var | Yok |
| Endian | Little | **Big** | Little | Little | Little |

---

## 6. Platform bazlı analiz

### 6.1 Wii

#### 6.1.1 Doğrudan taşınan
- `as3/` çalışma zamanı ve GC (32-bit, büyük-endian değer kodu).
- `flash/` CPU yolu, `BitmapData` çekirdeği.
- `platform/flash/flash_port.c` (ekran boyutu parametreleştirildikten sonra).
- `script.c`, `pen.c`, `mapview.c`, `relief.c` (relief 3D olmasa da derlenir).
- `tools/as2c` ve varlık üreticileri (Python, PC'de çalışır).

#### 6.1.2 Yeniden yazılacak
- `platform/wii/main.c`: `VIDEO_Init`, GX init, `WPAD`/`PAD`, `fatInitDefault`, saat (`gettime`/`ticks_to_microsecs`), heap, GC kökleri (`__data_start`..`_end`), stack tabanı, log (`OSReport`/SD), kayıtlar.
- `platform/wii/gpu.c`: GX oynatıcı. Doku yükleme (GX tile düzeni), dörtgen çizimi, TEV ile blend, EFB kopyası ile çizim hedefi (isteğe bağlı).
- `platform/wii/media.c`: AX/DSP arka ucu; PCM16 öncelikli.
- `port.json` "wii" bölümü + `home/wii` + HBC paketleme (`boot.dol/elf`, `meta.xml`, `icon.png`).
- `port.py` Wii build/package/deploy.
- Test: Dolphin otomasyonu.

#### 6.1.3 Bellek bütçesi
- 88 MB: ölçülen tüm oyunlar (anodyne hariç) sığar; anodyne (165 MB paket) SD'den akış gerektirir.
- 3DS'teki 96 MB heap deneyimi burada da geçerli; GC bölgesi MEM2'de kurulabilir.
- GX dokuları ve komut kuyruğu için ayrı bir bütçe yönetilmeli (MEM1/MEM2 yerleşimi ölçülmeli).

#### 6.1.4 Performans
- CPU: 729 MHz PPC + donanım double; 3DS'ten çoğu işte hızlı.
- GPU: GX sabit işlevli TEV, binlerce dörtgeni rahat çizer; ancak modern shader yok. 3DS'te olduğu gibi bazı blend/mod filtreleri yaklaşık olur ve belgelenir.
- En büyük bilinmeyen: GX oynatıcısının verimliliği ve TEV ile renk matrisi/mozaik eşlemesi.

#### 6.1.5 Ses
- AX: donanım karışımı, PCM16 ve ADPCM. `.dsp` varlıkları Wii'de çalınmaz; build sırasında PCM16'ya çöz veya AX ADPCM'e kodla.
- 16-bit PCM belleği 3,5 kat büyütür; büyük sesler SD'den akışla.
- Basit başlangıç: `ASND` ile PCM16 voice'ları.

#### 6.1.6 Ekran, girdi, UX
- Tek ekran 640x480; stage genelde 640x480 veya 400x240 → ölçekle.
- IR işaretçisi fare gibi doğal; Classic/GC kolu analog çubuğu da kullanılabilir.
- Alt ekran içeriği için kaplama (overlay) + bir tuş; dokunmatik butonlar IR ile tıklanabilir hale gelir.
- 3D stereo yok; istenirse anaglif deneysel.

#### 6.1.7 Dosya ve kayıt
- `fatInitDefault`; `sd:/apps/<oyun>/` veya `sd:/data/<oyun>/`.
- Varlıklar SD'de (romfs yerine) durabilir; bu, paketlemeyi basitleştirir ama yükleme süresini artırır.
- Kayıtlar `*.sol` metin olduğu için endian sorunu yok.

#### 6.1.8 Derleme, paketleme, test
- `powerpc-eabi-gcc -mcpu=750 -meabi -mhard-float`; `libogc`, `libfat`.
- HBC uygulama klasörü; istenirse kanal (banner) ayrı iş.
- Dolphin: `.dol`/`.elf` doğrudan açılır; otomatik senaryo için Dolphin'in headless modu veya kayıt/oynatma.

#### 6.1.9 Hüküm
**GO.** Tahmini efor: 14-24 kişi-hafta (tam 23 oyun ve GPU/ses dahil). Minimum oynanabilir Wii (CPU yolu, 3 oyun, ses yok) 4-6 hafta.

---

### 6.2 PSP

#### 6.2.1 Doğrudan taşınan
- Küçük-endian sayesinde varlıklar ve PCM.
- 32-bit çalışma zamanı.
- `platform/flash` döngüsü.
- GU'nun blend esnekliği sayesinde GPU oynatıcısının 3DS'ten daha sadık olma şansı.

#### 6.2.2 Yeniden yazılacak
- `platform/psp/main.c`: GU init, `sceCtrl`, saat (`sceKernelGetSystemTimeWide`), `ms0:/`, heap, GC kökleri.
- `platform/psp/gpu.c`: GU oynatıcı (doku formatları, swizzle, scissor, render target).
- `platform/psp/media.c`: `sceAudio` + yazılım karıştırıcı.
- `port.json` "psp" bölümü; EBOOT.PBP paketleme.
- `port.py` PSP build/package/deploy.

#### 6.2.3 Bellek bütçesi
- 32 MB (1000): yalnız T0/T1 oyunlar; 64 MB (Slim): T2'ler belki.
- Varlıklar Memory Stick'ten akışla; çalışma seti önemli.
- Snailiad'ın ~43 MB canlı kullanımı 32 MB'a sığmaz; 64 MB'ta sınırdadır.

#### 6.2.4 Performans
- En kritik risk: double.
- 333 MHz MIPS + tek duyarlık FPU; double işlemleri libgcc'de.
- Öneri: ilk hafta `Number` işlemlerinin profilini çıkar; hangi Flixel yollarının double yoğun olduğunu ölç. Gerekirse VFPU ile tek duyarlık ara sonuç + double'a dönüş; ama AS3 semantiği (özellikle çarpma/toplama sırası) bozulabilir, dikkatli test.
- GU çizimi CPU'yu rahatlatır; darboğaz büyük olasılıkla oyun mantığı olur.

#### 6.2.5 Ses
- `sceAudio` çıkışı; kanal başına karışım CPU'da.
- 24 voice, 22 kHz mono/stereo; 333 MHz'de birkaç yüzde CPU.
- .dsp → PCM16 dönüşümü build sırasında.

#### 6.2.6 Ekran, girdi, UX
- Tek ekran 480x272; stage ölçeklenir.
- Analog nub fare olarak sınırlı; "işaretçi sürdürmeyin" kuralı gereği dokunmatik UI'ler yeniden tasarlanmalı.
- Alt ekran içeriği kaplama.

#### 6.2.7 Dosya ve kayıt
- `ms0:/PSP/GAME/<oyun>/`; kayıtlar orada veya `SAVEDATA` altında.
- PSP'de SD yok.

#### 6.2.8 Derleme, paketleme, test
- `psp-gcc`, `-lpspgu -lpspgum -lpspctrl -lpspaudio -lpspkernel`.
- EBOOT.PBP (ICON0/PIC1).
- PPSSPP otomasyonu.

#### 6.2.9 Hüküm
**KOŞULLU GO.** Tahmini efor: 14-26 kişi-hafta. Double ölçümü olumsuz çıkarsa kapsam T0/T1 oyunlara iner.

---

### 6.3 DS / DSi

#### 6.3.1 Doğrudan taşınan
- ARM mimarisi (3DS'teki ARM asm hızlı yolu ARM modunda yeniden kullanılabilir).
- İki ekran + dokunmatik: 3DS'in alt ekran UX'i neredeyse birebir karşılanır.
- `platform/flash` ve `as3/` 32-bit.

#### 6.3.2 Yeniden yazılacak
- `platform/nds/main.c` (ARM9), ARM7 ses, 2D/3D oynatıcı, NitroFS/FAT, .nds paketleme.
- 16-bit çerçeve tamponu ve palet yolu.
- GC ayarları: eşik, nursery, süper blok.
- Varlık bütçesi ve kırpma araçları.

#### 6.3.3 Bellek bütçesi
- 4 MB ana RAM. Ekran tamponu 256x192x2 = 96 KB; birkaç tampon + GC + oyun objeleri = hızla dolar.
- 3DS paketleri: helloworld 2,5 MB, mode 3,2 MB. Canlı heap muhtemelen 4 MB'a yakın veya üstünde.
- DSi 16 MB ile mode/canabalt sınıfı gerçekçi olur.

#### 6.3.4 Performans
- FPU yok, 67 MHz ARM9: double işlemleri libgcc'de; Flixel için ağır.
- 3DS'te 268 MHz + VFP ile 30 fps olan bir oyun, DS'te büyük olasılıkla birkaç fps altında kalır.
- Bu yüzden DS ancak "çok basit oyunlar" içindir.

#### 6.3.5 Ses
- 16 kanal, ARM7; `.dsp` çalınmaz; PCM16 en basit.
- Karışım donanımda kısmen var.

#### 6.3.6 Ekran, girdi, UX
- En iyi eşleşme: iki ekran + dokunmatik.
- Üst ekran 256x192'ye ölçek; alt ekran UI.
- Düğmeler yeterli (A/B/X/Y/L/R + D-pad + touch).

#### 6.3.7 Dosya ve kayıt
- Kartuş kaydı veya SD (flashcart/DLDI); NitroFS varlıklar için.

#### 6.3.8 Derleme, paketleme, test
- `devkitARM` + `libnds`; .nds.
- melonDS/DeSmuME otomasyonu.

#### 6.3.9 Hüküm
**YALNIZ ARAŞTIRMA.** Bir "DS profili" (T0 oyunlar, 16-bit, kırpılmış varlık) 20-35 kişi-hafta; 23 oyunun tamamı gerçekçi değil. DSi profili ayrıca değerlendirilmeli.

---

### 6.4 GBA

#### 6.4.1 Neden uygun değil
- 288 KB RAM; GC'nin bir süper bloğu 256 KB.
- FPU yok, 16,78 MHz: double işlemleri çok yavaş.
- İşletim sistemi, dosya sistemi, thread yok; varlıklar ROM'da, kayıt kartuşta.
- Tek 240x160 32-bit tampon 153 KB; 16-bit 77 KB.
- Ses 4 kanal.

#### 6.4.2 Ne olabilir
- Ayrı bir proje: fixed-point sayılar, GC'siz veya çok küçük GC, AS3'ün küçük bir alt kümesi, yalnız basit demo oyunlar.
- Bu, FlashPorter'ın hedefi değil; motorun aynısı kullanılamaz.

#### 6.4.3 Hüküm
**NO-GO.**

---

## 7. Oyun uyumluluğu ve bellek tablosu

### 7.1 Ölçülen paketler

| Oyun | .3dsx | Sınıf | DS 4 MB | DSi 16 MB | PSP 32 MB | PSP 64 MB | Wii 88 MB |
| --- | ---: | --- | --- | --- | --- | --- | --- |
| helloworld | 2,5 MB | T0 | sınırda | evet | evet | evet | evet |
| mode | 3,2 MB | T0 | hayır | evet | evet | evet | evet |
| canabalt | 10,6 MB | T1 | hayır | sınırda | evet | evet | evet |
| blockscometh | 11,5 MB | T1 | hayır | sınırda | evet | evet | evet |
| fearless | 16,8 MB | T1 | hayır | hayır | sınırda | evet | evet |
| snailiad | 27,0 MB | T2 | hayır | hayır | hayır | sınırda | evet |
| kingdom | 39,7 MB | T2 | hayır | hayır | hayır | hayır | evet |
| anodyne | 165,0 MB | T3 | hayır | hayır | hayır | hayır | akışla |

**Uyarı:** Paket boyutu kod + varlıktır, canlı bellek değildir. Ama alt sınırdır ve canlı heap hakkında güçlü fikir verir (Snailiad'ın PC'de canlı kullanımı ~43 MB). Tablo, "hangi oyun hangi platformda denemeye değer" sorusunu kabaca yanıtlar; kesin karar Profil çıkarmadan verilmemeli.

### 7.2 Destek katmanları (öneri)

| Katman | Tanım |
| --- | --- |
| **T0 - desteklenen** | helloworld, mode: tüm hedeflerde (GBA hariç) hedeflenir |
| **T1 - doğrulanmış** | canabalt, blockscometh, fearless: Wii/PSP'de test edilir |
| **T2 - deneysel** | snailiad, kingdom: Wii'de; PSP Slim'de sınırlı |
| **T3 - yalnız Wii** | anodyne: SD akışıyla |

Bu katmanlama, "23 oyunun tamamı her platformda" hedefinin gerçekçi olmadığını açıkça söyler ve test yükünü yönetir.

---

## 8. Ortak iş paketleri

### 8.1 Endianness (Wii)

- İkili okuyucular için tek bir yardımcı katman: `read_u16le`, `read_u32le`, `read_f32le`.
- Varlık biçimlerini küçük-endian tut; yükleme anında takas et.
- PCM16 ve `.dsp` başlığı için aynı kural.
- Test: aynı doğrulama vektörlerini LE ve BE derlemede çalıştır (BE testi PC'de `-DAS3_FORCE_BIG_ENDIAN` ile taklit edilebilir veya Dolphin'de).
- `AnyBox` GC taraması için BE birim testi.

### 8.2 Kayan nokta ve performans

- PSP: double mikrobenchmark + Flixel oyun profili; hedef fps'e göre kapsam belirle.
- DS/GBA: yalnız T0 oyunlar; double maliyeti kabul edilebilir mi ölç.
- Wii: double donanımda; PPC hızlı yolları (fillSpan) ölçüldükten sonra.
- Her platformda `-O2`, `-fwrapv`, `-ffunction-sections` korunmalı.

### 8.3 Bellek ve GC

- Platform başına: stack tabanı, global kök aralığı, heap bölgesi (varsa), `as3_gc_threshold`, nursery, süper blok.
- DS/GBA için küçük ayarlar; Wii/PSP için varsayılanlara yakın.
- `as3_gc_free_kb` ve OOM kancası her platformda sağlanmalı (teşhis).

### 8.4 GPU oynatıcı katmanı

- Arayüz: `GpuList`'i al, hedef yüzeye çiz.
- İlk sürüm: yalnız `GPUCMD_FILL`, `GPUCMD_IMAGE`, normal/multiply/screen blend, kırpma, tint.
- İkinci sürüm: surface/render target, reflect, matrix, mosaic.
- Doğrulama: PC'de CPU referans oynatıcıyla üretilen görüntü ile yeni platformun çıktısını karşılaştır.
- Her platformda yaklaşık kalan blend modları 3DS'teki gibi belgelenmeli (`ADAPTATION:` yorumu).

### 8.5 Ses

- `media.h` sözleşmesi korunur.
- Platform başına: load/fromPcm/play/stop/setTransform/position/finished.
- Ortak varlık: PCM16; DSP-ADPCM yalnız 3DS. Wii AX ADPCM isteğe bağlı.
- İlk aşamada sessiz uygulama; sonra gerçek çıktı.

### 8.6 Ekran, girdi, UX

- Ekran boyutlarını parametreleştir.
- `FlashKey` eşlemesi platform `port.json` bölümünden.
- Alt ekran içeriği için ortak bir "overlay" yardımcısı: alt ekran resmini üst ekrana ölçekli çiz; bir tuşla aç/kapa.
- Dokunmatik olmayan platformlarda IR (Wii) veya analog çubuk (PSP) fare; "işaretçi sürdürme" kuralı platform bazında gözden geçirilmeli.
- 3D stereo yalnız 3DS'te; diğerlerinde no-op.

### 8.7 Dosya, kayıt, thread

- `PORT_DATA_ROOT` platforma göre.
- Tek iş parçacıklı başlangıç; sonra platform thread'leri.
- Kayıtlar metin olduğu için platformlar arası uyumlu.

### 8.8 Derleme, paketleme, CI

- `port.py --platform` komut matrisi.
- `port.json` platform bölümleri.
- `home/<platform>` paketleme varlıkları.
- CI derleme matrisi: devkitARM (3DS), devkitPPC, devkitPSP, devkitARM (NDS), devkitARM (GBA).
- Emülatör duman testleri ayrı iş.

### 8.9 Test ve doğrulama

- PC host testleri değişmeden.
- Her hedef için: derleme → bağlama → helloworld koşusu → ekran görüntüsü → fps log.
- Deterministik senaryolar: `tests/play.txt` + `check` satırları.
- Emülatör otomasyonu: Dolphin, PPSSPP, melonDS, mGBA.
- Gerçek donanım en sonda ve yalnız insan doğrulamasıyla.

### 8.10 RAM azaltma: ne kadar mümkün?

**Kısa yanıt:** Evet, ciddi ölçüde mümkün - ve zaten motorun en güçlü tarafı. Ama her platformda aynı sonucu vermez: PSP'de sınır esner, DS'te belki T0/T1'e iner, GBA'da değişmez.

**Bugüne kadar uygulanmış kazançlar (depodaki kayıtlar):**

| Optimizasyon | Kazanç |
| --- | --- |
| `AnyBox` 8 bayt (her `Any` 16 bayt) | Liste/Vector öğeleri yarıya |
| `GcHeader` 24 → 8 bayt | ~700 000 küçük blokta ~16 MB (Snailiad) |
| Paletli resim paketleme | Palet dosyaları 23,7 → 1,4 MB; dokular 179 → 112 MB (tüm oyunlar) |
| Lazy pixels | Snailiad'ın 44 MB bitmap'inin 21 MB'ı hiç dokunulmadan kaldı |
| COW görünümler (`viewPixels`) | Kopyasız kırpma/ölçekleme |
| Dikdörtgeni öğede tutma | Snailiad'da 248 000 Rectangle = 11 MB |
| DSP-ADPCM ses | romfs ses boyutu büyük ölçüde küçüldü |
| İki uçlu heap, doku sayfalama, nursery/artımlı GC | Parçalanma ve tepe bellek |

Yani "daha iyi optimizasyon" fikri doğru; ama bu kazançların çoğu zaten alınmış.

**Kalan kaldıraçlar ve sınırları:**

| Kaldıraç | Beklenen kazanç | Maliyet / risk | Nerede anlamlı |
| --- | --- | --- | --- |
| Küçük bloklarda header'ı kaldırmak | 3-5 MB (3DS ölçeği) | Yüksek: GC çekirdeği | DS, PSP |
| 1-2 elemanlı Array'i satır içi tutmak | Snailiad sınıfında 5-10 MB | Orta | DS, PSP |
| `FlxAnim`/nesne sıkıştırma | Snailiad'da ~10 MB | Orta; oyun kodu | DS, PSP |
| 16-bit / paletli dokular | Varlıklarda 2-4 kat | Düşük-orta | DS, PSP |
| Platforma özel varlık paketi (kırpma, düşük ses) | Varlıklarda büyük | Orta | DS, PSP |
| Depodan akış (SD/kart/MS) | Çalışma seti | Orta | Wii, PSP, DS |
| Kod boyutu (`-Os`, Thumb, LTO, teşhisleri kapat) | Yüzlerce KB | Düşük | DS, GBA |
| GC ayarları (nursery kapalı, eşik düşük) | 1 MB+ | Düşük | DS |
| DSi modu (16 MB) | 4 kat | Platform | DS ailesi |

**Platform başına taban (floor) tahmini:**

- **DS:** 4 MB ana RAM; 656 KB VRAM ayrıdır (ekran tamponu ana RAM'den yemez, doğru kurulumda). Bir T0 oyunu için çalışma zamanı + kod + nesneler tahminen 2-3,5 MB: sığabilir. Snailiad sınıfı ~43 MB canlı bellek 10 kat küçültme ister; yukarıdaki kaldıraçların toplamı belki 2-3 kat verir. **Sonuç: T0 evet, T1 belki, T2 hayır.**
- **PSP:** 32 MB'de T1 zor, T2 64 MB ister. Optimizasyon sınırı esnetir; ama asıl darboğaz RAM değil, double CPU maliyetidir.
- **GBA:** 288 KB. GC'nin bir süper bloğu 256 KB (küçültülebilir) ve oyun nesneleri + FPU'suz CPU. RAM optimize edilse bile 16 MHz'de gerçek bir Flixel oyunu çalışmaz. **Sonuç değişmez: NO-GO.**
- **Wii:** 88 MB; RAM sorun değil.

**Önemli ayrım - sıkıştırma nerede yapılır?**

- **Varlık dosyaları (build zamanı):** Sıkıştırma PC'de, dosyalar oluşturulurken yapılır; konsol yalnız yükleme anında açar. Bu yüzden burada CPU maliyeti kare başına değil, yükleme başına ödenir ve doğru çözüm platforma özel varlık paketleridir - aynı dosyaları her platformda kullanmak zorunda değiliz. Depo bunu zaten yapıyor (deflate'li resimler, palet, DSP-ADPCM).
- **Çalışma zamanı veri yapıları:** Asıl CPU maliyeti buradadır: header'sız GC blokları, satır içi Array, sıkıştırılmış nesne alanları her erişimde çözülür. DS'te bu ölçülmeden yapılmamalı.
- **RAM'de kalıcı kazanç:** Dosyayı sıkıştırmak tek başına yetmez; açılan hali heap'e girer. Kalıcı kazanç ya kullanılanın temsilini küçültmek (16-bit/palet, daha küçük nesneler) ya da kullanılmayanı boşaltıp gerektiğinde yeniden yüklemek (LRU + depodan akış) ile olur.

**Sonuç:** Varlık sıkıştırma doğru ve ucuz bir kaldıraçtır; ama tek başına DS'in canlı heap'ini 4 MB'a indirmez. Denge emülatörde ölçülmeli.

### 8.11 Varlık biçimleri envanteri ve platforma özel paketleme

Bu bölüm "hangi dosya hangi biçimde, hangi platformda neye dönüşür" sorusunun araştırma sonucudur.

#### 8.11.1 Bugünkü FlashPorter biçimleri

Bütün ikili biçimler **küçük-endian 32-bit kelimeler** kullanır.

**Resim: `<ad>.argb`** (üretici `tools/port.py:244-271`, tüketici `flash/flash.c:1530-1698`)

| Alan | Düzen |
| --- | --- |
| Başlık | `u32 width \| flags`, `u32 height` |
| Flags | `0x80000000` RLE · `0x40000000` PALETTE · `0x20000000` CHECKED · `0x10000000` DEFLATE · genişlik maskesi `0x0FFFFFFF` |
| Paletli gövde | `u32 renk sayısı`, renk sayısı × `ARGB u32`, `w*h` bayt indeks |
| RLE gövde | `u32 token…`: `0x80000000\|n` + bir piksel = n kopya; `n` + n piksel = literal |
| Düz gövde | `w*h` × `ARGB u32` |
| DEFLATE | Gövde yerine `u32 sıkıştırılmış bayt`, `u32 açılmış bayt`, ham deflate |

**Font: `<ad>_<boyut>.font`** (üretici `tools/port.py:335-361`, tüketici `flash/text.c:59-118`)

- Format 2: `u32 "FONT"`, `u32 sürüm=2`, `i32 ascent`, `i32 descent`, `i32 satır yüksekliği`, `u32 glif sayısı`; her glif: `u32 kod noktası`, `u8 advance`, `u8 w`, `u8 h`, `i8 x0`, `i8 y0`, `w*h` bayt 8-bit alfa.
- Format 1 (eski): ascent/descent/satır yüksekliği + 95 ASCII glifi.

**Derinlik: `<ad>.depth`** (üretici `tools/port.py:274-299`, tüketici `platform/common/relief.c:7-9,33-59`)

- `"DPTH"`, `u16 genişlik`, `u16 kare yüksekliği`, `u32 kare sayısı`, `u32 kare başlangıçları…`; her kare, sol/üst komşudan tahmin edilen değere göre farkların ham deflate'i. Boş kare = derinlik haritası yok.

**Ses: `<ad>.dsp`** (üretici `tools/dspadpcm/dspenc.c`, tüketici `platform/3ds/media.c`, `platform/host/media.c`)

| Ofset | Alan |
| --- | --- |
| 0 | `"DSPA"` |
| 4 | `u32 sürüm = 1` |
| 8 | `u32 örnekleme hızı` |
| 12 | `u32 örnek sayısı (kanal başına)` |
| 16 | `u32 kanal (1/2)` |
| 20 | `u32 ctxStep` (64 çerçeve = 896 örnek) |
| 24 | `u32 ctxCount` = ceil(frames/ctxStep), frames = ceil(samples/14) |
| 28 | `u32 dataBytes` = frames × 8 |
| 32 | Kanal başına `s16 coefs[16]` |
| … | Kanal başına `ctxCount × {u16 index, s16 hist0, s16 hist1, u16 0}` |
| … | Kanal başına DSP-ADPCM çerçeveleri (8 bayt = 14 örnek) |

**Ses indeksi: `_made/sounds.idx`** (`tools/port.py:1048-1064`): `"DSPX"`, `u32 dosya sayısı`, her ses için 96 baytlık başlık+katsayı (sıfırla doldurulmuş) ve `UTF-8 ad\0`.

**Gömülü metin:** düz metin; okunurken CR LF → LF (`flash/flash.c:2715-2759`).

**Kayıt: `<ad>.sol`:** metin (ByteArray altıgen olarak). Endian bağımsız.

#### 8.11.2 Hedef platformların yerel biçimleri

**Wii / GameCube - GX** [H3]

- Desteklenen doku biçimleri: I4, I8, IA4, IA8, RGB565, RGB5A3, RGBA8, CI4, CI8, CI14X2, CMPR.
- **Tüm çok baytlı değerler büyük-endian.**
- Döşeme 32 baytlık bloklarla: I4/C4 8x8 · I8/IA4/C8 8x4 · IA8/RGB565/RGB5A3/RGBA8/C14X2 4x4 · CMPR 8x8. RGBA8 karosu 64 bayttır: 32 bayt AR düzlemi + 32 bayt GB düzlemi.
- Palet biçimleri: IA8, RGB565, RGB5A3.
- Ses: DSP-ADPCM donanım çözücüsü (4-bit, 8 baytlık çerçevede 14 örnek), AX ile karışım; başlık büyük-endian [H4].

**PSP - GU** [H5]

- Doku biçimleri: PSM_5650, 5551, 4444, 8888, T4, T8, T16, T32, DXT1, DXT3, DXT5.
- Swizzle isteğe bağlı (`sceGuTexMode`'un son parametresi).
- Küçük-endian.
- Ses: `sceAudio` PCM çıkışı; MP3/AT3 donanımda çözülebilir.

**DS / DSi** [H6]

- 3D doku biçimleri: 4-renk palet (2bpp), 16-renk palet (4bpp), 256-renk palet (8bpp), 4x4 texel sıkıştırma (3bpp), A3I5, A5I3, 16-bit direkt.
- Paletler RGB555. Doku RAM'i 512 KB'a kadar (VRAM bankları).
- 2D: 8x8 döşeme 4/8bpp, 16-bit bitmap, 16/256 renk palet.
- Küçük-endian.
- Ses: 16 kanal; PCM8, PCM16, IMA-ADPCM, PSG [H7].

**GBA** [H8]

- Video modları 0-2 döşemeli (4/8bpp), 3 bitmap 240x160 16-bit, 4 bitmap 8-bit paletli (çift sayfa), 5 bitmap 160x128 16-bit (çift sayfa).
- Palet 512 renk (BGR555). Küçük-endian.
- Ses: 4 GB kanalı + 2 DMA PCM kanalı (8-bit işaretli).

#### 8.11.3 Dönüşüm matrisi

| Kaynak | Wii | PSP | DS | GBA |
| --- | --- | --- | --- | --- |
| 32-bit ARGB | RGB5A3 / RGBA8 + GX döşeme | 8888 / 5551 + swizzle | A1B5G5R5 / paletli | BGR555 / paletli |
| Palet (≤256) | CI8/CI4 + TLUT | T8 | 8bpp + palet | 8bpp + palet |
| RLE | Önce çöz, sonra dönüştür | Aynı | Aynı | Aynı |
| DEFLATE | Önce aç, sonra dönüştür | Aynı | Aynı | Aynı |
| `.dsp` DSP-ADPCM | AX ADPCM (başlık yeniden yazılır) veya PCM16 BE | PCM16 (yazılım) | IMA-ADPCM / PCM8 | PCM8 |
| PCM16 LE | BE'ye çevir | Olduğu gibi | PCM16 / IMA | PCM8 |
| Font (alfa) | Aynı (alfa 8-bit) | Aynı | 4-bit alfa / palet | 4-bit | 
| Derinlik (8-bit) | Aynı | Aynı | Aynı | Aynı |

#### 8.11.4 Endian matrisi

| Veri | Yazıldığı yer | 3DS | Wii | PSP / DS / GBA |
| --- | --- | --- | --- | --- |
| `.argb`, `.font`, `.depth`, `.dsp`, `sounds.idx` | Küçük-endian u32 | Oku | **Takas gerekir** | Oku |
| PCM16 | Küçük-endian | Oku | **Takas gerekir** | Oku |
| `.sol`, `play.txt`, `port.json`, `runtime.log` | Metin | - | - | - |

Wii tek büyük-endian hedeftir; bütün diğer hedefler küçük-endian'dır.

#### 8.11.5 Öneri: tek kanonik kaynak + platform paketleri

1. **Kanonik kaynak bugünkü küçük-endian biçimler olsun** (mevcut varlıklar ve oyun depoları değişmez).
2. **Build zamanında platform paketi üret:** `assets/<platform>/`. Her paket kendi yerel doku/ses biçimini ve kalite ayarını kullanır. Aynı dosyaları her platformda kullanmak zorunda değiliz.
3. **Her dosyaya biçim sürümü ve platform imzası koy** (sihirli sözcük + sürüm + hedef). Böylece yanlış paketi yükleme sessizce bozulmak yerine anlaşılır hata verir.
4. **Takası build'de yap** (Wii için büyük-endian paket). Okuyucuda ayrıca `read_u32le` doğrulaması kalsın; tek kod yolu istenirse yüklemede takas da kabul edilebilir.
5. **Doğrulama:** Her platform paketi çözülüp ARGB'ye geri döndürüldüğünde kaynak PNG ile piksel piksel aynı olmalı (kayıplı biçimlerde toleransla). Bu, dönüşüm hatalarını ve endian hatalarını yakalar.
6. **Ses:** `.dsp` çerçeve verisi ve katsayıları Nintendo DSP-ADPCM ortak ailesindendir; Wii AX başlığı yeniden yazılarak çoğu veri yeniden kullanılabilir - ancak bu doğrulanmalı, varsayılmamalı.

#### 8.11.6 Platform paket içerikleri (öneri)

| Platform | Doku | Palet | Ses |
| --- | --- | --- | --- |
| Wii | GX tiled RGB5A3/RGBA8, 1024'a kadar sayfalar | GX TLUT (RGB5A3) | AX ADPCM veya PCM16 BE |
| PSP | GU PSM_5551/8888/T8, swizzled | RGBA8888/T8 palet | PCM16 LE |
| DS | 16bpp A1B5G5R5 veya 8bpp paletli döşeme | RGB555 | IMA-ADPCM / PCM8 |
| GBA | 8bpp paletli döşeme / 16bpp bitmap | BGR555 | PCM8 |

#### 8.11.7 Biçim riskleri

- **Alfa kaybı:** ARGB8888 → RGB555 (1 bit alfa) veya GBA (alfa yok). Flash'ın 8-bit alfa'sı eşikleme/dither gerektirir; saydamlık testleri (hitTest, blend) etkilenir.
- **Palet sınırı:** 256'dan fazla renkli resimler 16-bit'e düşer; bantlanma görülebilir.
- **Doku belleği:** GX 1024 px sınırı (3DS'te de vardı), DS 512 KB doku RAM'i, GBA 96 KB VRAM.
- **Ses:** AX başlığının büyük-endian olması ve DSP-ADPCM çerçeve uyumu doğrulanmalı.
- **Geri dönüş testi** olmadan hiçbir dönüşüm kabul edilmemeli.

---

### 8.12 DS / DSi için ek çözümler (bellek ve hız)

RAM azaltma fikrinin en çok zorlandığı yer DS olduğu için burada ayrıntılı bir çözüm listesi var. GBA için aynı liste geçerli değildir: CPU duvarı (16,78 MHz, FPU yok) RAM'den önce gelir.

#### 8.12.1 4 MB bütçe hedefi (DS, T0 oyunu)

| Kalem | Hedef |
| --- | ---: |
| ARM9 kodu + salt-okunur veri | 700 KB - 1,2 MB |
| ARM7 kodu + ses | 100-200 KB |
| GC heap (canlı tepe) | 1,5-2,2 MB |
| Stack | 96-128 KB |
| Tablolar / önbellekler | 100-200 KB |
| **Toplam (VRAM hariç)** | **~3,2-3,8 MB** |

656 KB VRAM ayrıdır: çerçeve tamponları, doku ve paletler oradan. Bu bütçe ölçüm değil, hedeftir; melonDS'te gerçek tepe bellek ölçülerek doğrulanmalı.

#### 8.12.2 Kod boyutu

- `-Os` + `-ffunction-sections -fdata-sections -Wl,--gc-sections`.
- Karışık mod: sıcak dosyalar (as3rt, as3gc, flash, GPU oynatıcı) **ARM**; soğuk oyun sınıfları **Thumb**. ARMv5'te Thumb-1 %30'a kadar küçültür ama yavaştır; sıcak kod ARM kalmalı.
- Teşhisleri derlemeden çıkar: census, profiler, heap map, crash stack, replay/playlog, script parser, ayrıntılı runtime.log metinleri (`#if` ile).
- Overlay: sık kullanılmayan oyun sınıflarını kartuş ROM'da tut, gerektiğinde RAM'e yükle (NitroFS + libfilesystem). DS'te tüm ARM9 ikilisi önyüklemede RAM'e alınır; overlay standart çözümdür.
- Kullanılmayan sınıfları hiç bağlama (as2c `keep_used_library` zaten yapıyor).

#### 8.12.3 GC ve nesne modeli

- Header'sız küçük bloklar veya 4 baytlık header (blok başına 4-8 bayt tasarruf; 100 000 blokta 400-800 KB).
- Nursery'yi kapat, artımlı işaretlemeyi kapat: remembered set, kartlar, store buffer belleğini kazan.
- Eşiği 2 MB'a, süper bloğu 64 KB'a indir; parçalanmayı izle.
- 1-2 elemanlı Array'leri satır içi tut; `FlxAnim`, `FlxPoint`, `Rectangle` için sınıf bazlı havuz.
- String interning (tilemap CSV'leri, kısa sayı dizileri).
- Dikdörtgeni öğede tutma zaten var.

#### 8.12.4 Çizim

- **GPU birincil yol olsun:** CPU raster (32-bit ARGB) DS'te umutsuzdur. `GpuList` komutlarını DS 3D motorunda dokulu dörtgenler olarak çiz.
- Ara 400x240 ARGB tamponu yerine doğrudan 256x192 hedefe ölçekleyerek çiz.
- Paletli dokular (4bpp/8bpp) + 16-bit çerçeve; 32-bit yüzey yok.
- 2D motorunu metin/UI için, 3D motorunu sprite'lar için kullan.
- Okuma gerektiren efektler (yansıma, filtre, surface geri okuma) CPU'da küçük bölgelerde veya devre dışı.

#### 8.12.5 CPU

- Double yoğun sıcak yolları ölç ve tamsayıya indirgenebilenleri indir.
- ARM modunda derle (double libgcc çağrıları Thumb'da daha yavaş olabilir).
- En sıcak fonksiyonları ITCM'e (32 KB), sık kullanılan tabloları DTCM'e (16 KB) koy.
- ARM9 DSP uzantılı çarpma/toplama talimatlarını kullan (ARMv5TE).
- Ses, dokunmatik, RTC ve dosya işlerini ARM7'ye bırak.

#### 8.12.6 DSi modu veya flashcart

- DSi modu: 133 MHz, 16 MB RAM, SD kart. Aynı kodla T0/T1 oyunları gerçekçi hale gelir; hâlâ FPU yok.
- Flashcart + DLDI: SD erişimi ve ek RAM (bazı kartlarda) mümkün.
- Karar: DS hedefi denilecekse **DSi tabanı** önerilir; orijinal DS yalnız T0 için bütçe denemesi.

#### 8.12.7 Karar ağacı

1. DSi modu kabul edilebilir mi? → Evet: T0/T1 dene. Hayır: yalnız T0.
2. T0 tepe belleği ≤ 3,5 MB mi? → Hayır: dur, "desteklenmiyor" yaz.
3. T0 ≥ 20 fps mi? → Hayır: dur.
4. T1 için de aynı eşikler tutuluyor mu? → Tutarsa T1'i "doğrulanmış" say, yoksa "deneysel" bırak.

#### 8.12.8 PSP ve Wii notu

- **PSP:** Bellek çözümleri (64 MB Slim, paletli dokular, akış) 32 MB sınırını esnetir; ama önce `double` maliyeti ölçülmeli. VFPU ile yalnız vektör matematiği hızlandırılabilir; AS3 semantiği korunmalı.
- **Wii:** Bellek sorun değil; çözümler zaten 88 MB ve GX'in yerel biçimlerinde. Buradaki iş dönüşümden çok platform katmanının kendisi.

### 8.13 Wii için ek çözümler (platform, GX, ses, UX)

Wii ilk hedef olduğu için burada da uygulama düzeyinde ayrıntı var. Genel analiz §6.1'de; bu bölüm "ne yazılacak" sorusuna odaklanır.

#### 8.13.1 İlk gün: platform iskeleti

`platform/wii/main.c` şu sırayı izlemeli:

1. `VIDEO_Init()` - video modu (PAL/NTSC, 4:3/16:9), XFB.
2. `WPAD_Init()` + `PAD_Init()` - Wiimote/Nunchuk, Classic Controller, GameCube kolu.
3. `fatInitDefault()` - SD (`sd:/`) ve USB (`usb:/`).
4. GX hazırlığı - FIFO, TEV, blend, doku biçimleri.
5. Heap ve GC kurulumu - stack tabanı, global kökler (`__data_start`..`_end`), `as3_gc_now_ms/us`.
6. `Flash_init` + ana döngü: girdi → `Flash_frame` → `Flash_render` → GX sunumu → `VIDEO_WaitVSync`.

Çıkış: `SYS_ResetSystem(SYS_RETURNTOMENU, 0, 0)`; HOME/güç olayları `Flash_active(false/true)`.

#### 8.13.2 Bellek yerleşimi (MEM1 / MEM2)

- Wii'de 24 MB MEM1 (hızlı) + 64 MB MEM2 vardır. GX FIFO, vertex verisi ve sık kullanılan dokular MEM1'de tutulmalı; MEM1 çabuk dolar.
- GC heap'i MEM2'de kur: 88 MB'ın büyük kısmı orada.
- Stack ve küçük tablolar MEM1'de kalabilir.
- `as3_gc_heap_region` ilk sürümde çağrılmayabilir (PC'de de yok). İleride MEM2 için iki uçlu heap istenirse `regionMallocLimit` benzeri bir sınır platform tarafından sağlanmalı.
- Bellek teşhisi: `SYS_GetArena1Lo/Hi`, `SYS_GetArena2Lo/Hi` ve GC'nin `as3_gc_memory_text` çıktısı.

#### 8.13.3 GX oynatıcı

- **Temel kurulum:** `GX_Init` · `GX_SetCopyClear` · `GX_SetViewport` · `GX_SetScissor` · `GX_SetNumTexGens(1)` · `GX_SetTexCoordGen` · `GX_SetTevOp`/TEV aşamaları · `GX_SetBlendMode` · `GX_SetZMode(GX_FALSE, ...)` (2D için derinlik kapalı).
- **Vertex:** 2D dörtgenler için `GX_VTXFMT0`: `GX_POS_XY` (f32 veya s16), `GX_TEX_ST` (f32), `GX_COLOR0A0` (RGBA8). `GX_Begin(GX_QUADS, GX_VTXFMT0, 4)`.
- **Projeksiyon:** ortografik matris (0..640, 0..480). `GX_LoadPosMtxImm` veya 2D için kimlik + piksel koordinatları.
- **Doku:** `GX_InitTexObj` ile RGB5A3/RGBA8/CI8; filtre `GX_NEAR`/`GX_LINEAR`; sarma `GX_CLAMP`. Doku adresi 32 bayta hizalı olmalı. Boyut 2'nin kuvveti değilse 3DS'teki sayfa bölme mantığı uyarlanır.
- **Bellek/cache:** doku yazıldıktan sonra `DCFlushRange`; vertex tamponu için `GX_InvVtxCache`.
- **Blend eşlemesi:**
  - normal alfa: `GX_BM_BLEND`, `GX_BL_SRCALPHA`, `GX_BL_INVSRCALPHA`.
  - multiply / screen: GX blend faktörleriyle (`GX_BL_DSTCLR`, `GX_BL_SRCCLR`) bir kısmı tek geçişte yapılabilir; `overlay`, `difference`, `invert` gibi modlar TEV ile tam olmaz - 3DS'teki gibi `ADAPTATION:` ile belgelenir ve CPU referansa göre ölçülür.
- **Yüzeyler / render target:** İlk sürümde `Gpu_surfaceRoom = NULL`, `Gpu_readSurface = NULL`, `Gpu_playNow = NULL` bırak. `flash/gpu.c` bu durumda CPU bitmap yoluna düşer. EFB kopyası (`GX_CopyTex`) sonraki aşamadır ve maliyetlidir.
- **Sunum:** EFB → XFB (`GX_CopyDisp`), `GX_DrawDone`, `VIDEO_SetNextFramebuffer`, `VIDEO_Flush`, `VIDEO_WaitVSync`.

#### 8.13.4 Ses (AX / ASND)

- `ASND_Init()` + `ASND_Pause(false)`; format `VOICE_MONO_16BIT` / `VOICE_STEREO_16BIT`.
- `.dsp` çerçeveleri DSP-ADPCM'dir ve Wii DSP'sinde donanım çözücüsü vardır; ama başlık büyük-endian ve AX kendi bağlamını ister. En güvenli ilk yol: build sırasında PCM16'ya çöz, `ASND_SetVoice` ile çal.
- Uzun müzikler SD'den iki tamponla akıtılır; kısa efektler MEM1/MEM2'de tutulur.
- Kanal sayısı AX mikrokoduna bağlı (onlarca ses); 3DS'teki 24 ses sınırı aşılabilir.
- Sessiz başlangıç: `platform/host/media.c`'ye benzer bir sessiz arka uçla ilk bring-up yap, sesi sonra ekle.

#### 8.13.5 Girdi ve UX

- Wiimote yatay/dikey, Nunchuk, Classic Controller ve GC kolu tek `PORT_BTN_*` bitmask'ine eşlenir (`platform/common/buttons.h`).
- **IR işaretçisi fare**: `WPAD_IR` konumu sahne koordinatlarına kalibre edilir. Sensor bar yoksa Classic/GC analog çubuğu yedek olur.
- **Dokunmatik yok**: `PORT_BTN_TOUCH` işaretçinin tıklamasına eşlenir; `Pen`'in `clickOnRelease` davranışı IR tetiğine uygulanabilir.
- **Alt ekran**: `port_hooks.h` alt ekran resmi üst ekrana kaplama olarak çizilir; bir tuş aç/kapat yapar. Oyuna özel alt ekranlar için `port/wii/PortHooks.c` override'ları kullanılır.
- **Metin girişi**: 3DS'te yazılım klavyesi var (`main_3ds.c:626-639`). Wii'de ya basit bir ekran klavyesi ya da USB klavye (`usb_kbd`) desteği gerekir; `NativeKeyboard_openHook` buna bağlanır.
- **3D / stereo**: yok; `Stereo_*` çağrıları no-op veya isteğe bağlı anaglif.

#### 8.13.6 Dosya, kayıt, saat, thread

- `PORT_DATA_ROOT` = `sd:/apps/<oyun>` (veya `usb:/...`); kayıtlar `*.sol` metin olduğu için platformlar arası uyumlu.
- Varlıklar SD'de tutulursa DOL küçük kalır; gömülürse HBC paketi şişer. İlk sürüm SD'yi önerir.
- Saat: `gettime()` / `ticks_to_microsecs` veya `osGetTime`; `as3_getTimer` ve `as3_gc_now_ms/us` buna bağlanır.
- Thread: libogc LWP. İlk bring-up tek iş parçacıklı; kayıt/log/ses okuyucu sonra.
- Log: `OSReport` (Dolphin konsolu) + SD'de `runtime.log`.

#### 8.13.7 Paketleme ve dağıtım

- HBC uygulaması: `apps/<oyun>/boot.dol` (veya `boot.elf`), `meta.xml`, `icon.png` (128x48).
- `port.py` Wii hedefi: `powerpc-eabi-gcc`, `-mcpu=750 -meabi -mhard-float`, `-I$DEVKITPRO/libogc/include`, `-L$DEVKITPRO/libogc/lib/wii`, `-logc -lfat -lm`.
- Dağıtım: gerçek SD karta kopyalama veya Dolphin'in sanal SD'si.
- Kanal/WAD paketleme ilk hedef değil.

#### 8.13.8 Test ve kabul

- `autotest.txt` senaryoları ve `Flash_stateHash` `check` satırları PC ile aynı.
- Dolphin'de koş, `runtime.log` ve BMP dökümlerini sanal SD'den al.
- Kabul: T0+T1 oyunlarda deterministik senaryo 600 kare, çökme yok; fps loglanır; kare görüntüsü CPU referansına tanımlı tolerans içinde.
- Bellek: GC tepe belleği ve MEM1 kullanımı her oyun için raporlanır.

#### 8.13.9 GameCube notu

Aynı kod tabanı ve GX; `devkitPPC` GameCube'u da destekler. Farklar: Gekko 485 MHz, 24 MB ana RAM (+16 MB ARAM), SD/USB yok (SD Gecko adaptörü hariç), kayıtlar memory card'a. Wii portu bittikten sonra GameCube çıktısı küçük bir ek iştir; ilk sürümde gerekmez.

#### 8.13.10 Efor kırılımı (Wii, kaba)

| İş | Kişi-hafta |
| --- | ---: |
| Platform iskeleti (video, girdi, dosya, saat, heap, GC kökleri) | 2-3 |
| GX oynatıcı (önce temel blend) | 4-6 |
| Ses (ASND + akış) | 2-3 |
| UX (IR, alt ekran kaplaması, klavye) | 2-4 |
| Paketleme / test / Dolphin otomasyonu | 1-2 |
| Oyun bazlı bring-up (T0+T1) | 3-6 |
| **Toplam** | **14-24** |

Minimum oynanabilir Wii (CPU yolu, ses yok, 3 oyun): 4-6 kişi-hafta.

## 9. Yol haritası

### Faz 0 - Platform dikişi (hedef bağımsız)

**İşler:**
1. `platform/<hedef>/platform.h` sözleşmesi (ekran, girdi, saat, dosya, log, thread).
2. Ekran boyutlarını parametreleştir.
3. Endian-güvenli varlık okuyucuları + test vektörleri.
4. `port.json` platform bölümleri ve şema.
5. `port.py --platform` iskeleti; 3DS yolu bozulmadan.
6. CI'ya yeni hedef derleme kontrolleri.

**Kabul:** 1128/1128 test ve 23 oyun 3DS `check` aynı; yeni hedefler en azından çalışma zamanını nesne dosyası olarak derler.

### Faz 1 - Wii MVP (CPU yolu)

**İşler:**
- `platform/wii/main.c`: video, girdi, saat, SD, heap, GC kökleri.
- CPU çizimi ve basit GX sunumu.
- Ses yok (sessiz arka uç).
- helloworld + canabalt senaryosu.

**Kabul:** Deterministik senaryo 600 kare çalışır; kare görüntüsü PC referansına makul ölçekte benzer; fps loglanır.

### Faz 2 - Wii tam port

**İşler:**
- GX oynatıcı (FILL/IMAGE/normal, sonra diğerleri).
- AX ses.
- IR işaretçi ve alt ekran kaplaması.
- HBC paketleme.
- T0/T1 oyunları; Dolphin otomasyonu.

**Kabul:** T0+T1 oyunlar oynanabilir fps; bilinen yaklaşımlar belgeli; 3DS'te regresyon yok.

### Faz 3 - PSP

**İşler:**
- `platform/psp`: GU, girdi, saat, MS, heap, GC kökleri.
- GU oynatıcı.
- Yazılım ses karıştırıcı.
- Double benchmark ve profil.

**Kabul:** T0 oyunlar oynanabilir; double maliyeti ölçülmüş; 32/64 MB bellek raporu.

### Faz 4 - DS/DSi araştırması

**İşler:**
- 16-bit çizim, küçük GC ayarları, varlık bütçesi.
- Yalnız helloworld ve bir T0 oyun.

**Kabul:** ≤3,5 MB tepe bellek ve oynanabilir fps; aksi halde "desteklenmiyor" kararı belgelenir.

### Faz 5 - GBA kararı

**İşler:** Karar kaydı; istenirse ayrı bir oyuncak deney (bu depoda değil).

**Kabul:** NO-GO kararı gerekçeli.

---

## 10. Risk kaydı

| # | Risk | Olasılık | Etki | Azaltma |
| --- | --- | --- | --- | --- |
| R-01 | Büyük-endian varlık hataları | Yüksek | Yüksek | Endian test vektörleri; küçük-endian biçim + yükleme takası; Dolphin'de erken test |
| R-02 | GX ile blend/filtre eşleşmemesi | Orta | Orta | CPU referans karşılaştırması; 3DS'teki gibi belgelenmiş yaklaşımlar |
| R-03 | PSP'de double performansı | Yüksek | Yüksek | İlk hafta benchmark; kapsamı T0/T1'e indirme; VFPU ile sınırlı optimizasyon |
| R-04 | PSP 32 MB bellek | Orta | Yüksek | Slim 64 MB'ı taban al; akış; T2 dışı |
| R-05 | DS'te bellek/FPU | Çok yüksek | Yüksek | Yalnız T0; 16-bit; "DS profili" |
| R-06 | Alt ekran UX'inin yeniden tasarımı | Yüksek | Orta | Ortak overlay yardımcısı; oyun bazlı `port/` |
| R-07 | Kapsam şişmesi (23 oyun x 4 platform) | Yüksek | Yüksek | Destek katmanları (T0-T3); her platformda sınırlı hedef |
| R-08 | Emülatör otomasyonunun kırılganlığı | Orta | Orta | Deterministik script + kayıt/oynatma; gerçek donanım en sonda |
| R-09 | Platform kodunun çatallanması | Orta | Orta | Ortak çekirdek + ince platform katmanı; 3DS'te regresyon testi |
| R-10 | Efor tahminlerinin tutmaması | Yüksek | Orta | Aşamalı kabul ölçütleri; her fazda dur/ölç |

---

## 11. Efor tahminleri (kaba, kişi-hafta)

Varsayımlar: tek deneyimli mühendis, C ve kod tabanına aşina, araç zincirleri hazır, gerçek donanım doğrulama döngüsü yok, GPU eşleşmesi 3DS seviyesinde.

| İş | Wii | PSP | DS/DSi | GBA |
| --- | ---: | ---: | ---: | ---: |
| Temel platform (main, dosya, girdi, saat, heap, GC kökleri) | 2-3 | 2-3 | 3-4 | 3-5 |
| GPU oynatıcı | 4-6 | 3-5 | 3-5 | 4-6 |
| Ses arka ucu | 2-3 | 2-4 | 2-3 | 2-3 |
| Çift duyarlık / performans işi | 0-1 | 3-6 | 6-10 | 8-12 |
| UX (alt ekran/dokunmatik/3D) | 2-4 | 2-3 | 1-2 | 2-4 |
| Paketleme/CI/test | 1-2 | 1-2 | 1-2 | 1-2 |
| Oyun bazlı bring-up | 3-6 | 3-6 | belirsiz | belirsiz |
| **Toplam** | **14-24** | **14-26** | **20-35** (yalnız T0) | **önerilmez** |

Bu sayılar ölçüm değil, mimari çıkarımdır; Faz 0 ve Faz 1 sonunda yenilenmelidir.

---

## 12. Öneriler

1. **Wii ile başla.** Platform dikişini ve büyük-endian işini ilk onda çöz; PSP ve DS aynı dikişi kullanacak.
2. **Faz 0'ı atlama.** Platform sözleşmesi, ekran parametreleri ve endian yardımcıları olmadan platform kodu yazmak üç kez aynı işi yapmak olur.
3. **3DS yolunu bozma.** Her değişiklikten sonra `run_tests.py` ve 23 oyun `check`.
4. **CPU yoluyla başla.** `Flash_gpu = false` ile oyun mantığını ve GC'yi hedefte çalıştırmadan GPU yazma; GPU oynatıcı sonra gelir.
5. **Destek katmanlarını şimdi tanımla** (T0-T3). Her oyunu her platformda destekleme sözü verme.
6. **PSP'de double'ı ölçmeden vaat verme.** İlk iş benchmark.
7. **DS için ayrı profil kabul et.** Aynı çalışma zamanını 4 MB'a sığdırmaya çalışmak yerine bütçeyi küçült.
8. **GBA'yı hedef listesinden çıkar.** Ayrı bir proje olarak konuşulabilir.
9. **Emülatör + deterministik script ile doğrula.** Gerçek donanımı en sona bırak ve "doğrulanmadı" diye işaretle.
10. **Her platform için ayrı audit kaydı tut.** Bu belge çoklu platform kararının çatısı; Wii/PSP/DS bring-up'ları kendi tarihli kayıtlarını almalı.

---

## 13. Ekler

### A. Dosya envanteri (satır sayıları, 9 Aralık 2026)

`as3/`: allocstats 101 · as3.h 659 · as3gc.c 4187 · as3gc_census.c 218 · as3gc_internal.h 123 · as3rt.c 5077 · as3rt.h 1005 · as3rt_internal.h 24 · as3xml.c 809 · avm1.c 1805 · avm1.h 119 · bytes.c 1356.

`flash/`: filters.c 380 · filters.h 40 · flash.c 2785 · flash.h 461 · geom.c 148 · gpu.c 2289 · gpu.h 209 · media.h 24 · raster.c 738 · sound_backend.c 156 · sound_backend.h 27 · stage3d.h 64 · stage3d_render.c 882 · text.c 432 · text.h 51.

`platform/3ds/`: asynclog.c 210 · asynclog.h 25 · gpu.c 3060 · gpu3ds.h 65 · media.c 855 · pica.h 405 · plays.c 248 · plays.h 26 · screen3ds.h 159.

`platform/common/`: buttons.h 22 · gpuview.h 29 · mapview.c 56 · mapview.h 20 · pen.c 31 · pen.h 19 · playlog.c 136 · playlog.h 22 · relief.c 268 · relief.h 34 · script.c 238 · script.h 70.

`platform/flash/`: flash_port.c 1456 · flash_port.h 130 · host_main.c 473 · main_3ds.c 1254 · port_hooks.h 95.

`platform/host/`: gcroots.c 26 · media.c 184 · sampler.c 319.

### B. 3DS bağımlılığını bulma komutları

```powershell
# platform başlığı kullanan dosyalar
Get-ChildItem -Recurse -Include *.c,*.h | Select-String -Pattern '3ds\.h|citro2d|citro3d'
# varlık biçimlerinde küçük-endian
Select-String -Path tools\port.py -Pattern 'struct\.pack\("<'
# ekran boyutu sabitleri
Select-String -Path platform\flash\*.c,platform\flash\*.h -Pattern 'FLASH_SCREEN_W|FLASH_BOTTOM_W'
```

### C. Donanım kaynakları

- **[H1]** PSP Allegrex FPU'nun yalnız tek duyarlık desteklediği: PPSSPP belgeleri, "Allegrex Overview" (https://www.ppsspp.org/docs/psp-hardware/cpu/allegrex-overview) ve MIPS PSP tartışmaları (VFPU 128 x 32-bit tek duyarlık).
- **[H2]** Wii Broadway FPU: PowerPC 750CL kullanım kılavuzu (https://fail0verflow.com/media/files/ppc_750cl.pdf) - 64-bit FPU, double duyarlık toplama 3 çevrim, çarpma/çarp-topla 4 çevrim; WiiBrew "Hardware/Broadway".
- **[H3]** GX doku biçimleri ve döşeme: Dolphin `TextureDecoder.h`; YAGCD bölüm 17 ("Yet Another Gamecube Documentation", https://hitmen.c02.at/files/yagcd/yagcd/chap17.html); `gctex`/`tex_codec` açıklamaları. Çok baytlı değerler büyük-endian; RGBA8 karosu AR + GB düzlemleri.
- **[H4]** Wii DSP-ADPCM: REFORGE "Nintendo Wii research" (https://www.portthepast.com/reforge/research/wii) - 4-bit, 8 baytlık çerçevede 14 örnek, donanım çözücüsü, AX; Nintendo DSPADPCM geliştirici dokümanları (GameCube ve Revolution sürümleri) - başlık büyük-endian.
- **[H5]** PSP GU doku biçimleri: pspsdk `pspgu.h` (`GU_PSM_5650/5551/4444/8888/T4/T8/T16/T32/DXT1/DXT3/DXT5`) ve `sceGuTexMode(tpsm, maxmips, mc, swizzle)` (https://pspdev.github.io/pspsdk/group__GU.html).
- **[H6]** DS 3D doku biçimleri: GBATEK "DS 3D Texture Attributes" (https://problemkaputt.de/gbatek-ds-3d-texture-attributes.htm); libnds `video.h` VRAM bankaları; NITRO Programlama Kılavuzu.
- **[H7]** DS ses: GBATEK "DS Sound Channels 0..15" (PCM8, PCM16, IMA-ADPCM, PSG); libnds `sound.h` (`SoundFormat_16Bit/8Bit/ADPCM`).
- **[H8]** GBA video modları ve ses: GBATEK GBA bölümleri; HwB "Game Boy Advance" - 240x160, mod 3/4/5 bitmap, 4 GB kanalı + 2 DMA PCM.
- **Wii bellek ve saat:** WiiBrew ve resmi Broadway/750CL belgeleri (88 MB = 24 MB MEM1 + 64 MB MEM2; 729 MHz).
- **PSP bellek:** 32 MB (PSP-1000), 64 MB (PSP-2000 ve sonrası).
- **DS:** Wikipedia / HwB: ARM946E-S 67 MHz, ARM7TDMI 33 MHz, 4 MB ana RAM, 656 KB VRAM, 16 kanal ses (DSi: 133 MHz, 16 MB).
- **GBA:** HwB / Wikipedia: ARM7TDMI 16,78 MHz, 288 KB RAM, 96 KB VRAM, 4 kanal ses.

### D. Sözlük

| Terim | Anlam |
| --- | --- |
| **Platform dikişi (seam)** | Çekirdeğin platforma bağımlılığını toplayan dar arayüz |
| **Bring-up** | Yeni platformda motorun ilk çalışır hale getirilmesi |
| **GPU oynatıcı** | Kaydedilen çizim komutlarını hedefin GPU'sunda oynatan katman |
| **CPU referansı** | Aynı komutları CPU'da piksel piksel çizen doğrulama yolu |
| **Soft-float** | Kayan nokta işlemlerinin donanım yerine yazılımla yapılması |
| **TEV** | Wii/GameCube'un sabit işlevli doku ve renk birleştirme birimi |
| **GU** | PSP'nin grafik birimi |
| **T0-T3** | Destek katmanları (desteklenen → yalnız Wii) |

### E. Hedef platform biçimleri, bit düzeyinde

Bu ek §8.11.2'nin ayrıntısıdır: doku, palet ve ses biçimlerinin bit düzeni ve FlashPorter'ın ARGB8888 kaynağından dönüşüm yolu. Kaynaklar [H3]-[H8].

#### E.1 Ortak ilkeler

- FlashPorter pikseli: `u32 ARGB = (a << 24) | (r << 16) | (g << 8) | b`, düz (straight) alfa.
- 3DS GPU yolu: önden çarpılmış (premultiplied) RGBA8, Morton döşeme (`platform/3ds/gpu.c:506` ve sonrası). Diğer platformlar için dönüştürücü örneği budur.
- 5→8 bit genişletme: tercihen `(v << 3) | (v >> 2)`; DS/GBA'nın 5-bit çıkışında tersi `v >> 3`.
- Dönüşüm **build zamanında**; her platform paketi geri çözülüp ARGB ile karşılaştırılmalı (E.7).

#### E.2 GX - Wii / GameCube

Doku, 32 baytlık karolardan oluşur; karolar resim üzerinde soldan sağa, yukarıdan aşağıya dizilir. **Tüm çok baytlı değerler büyük-endian'dır** (16-bit değerleri donanımın gördüğü gibi veriyorum).

| Biçim | bpp | Karo (w×h) | Bir karo | Bit düzeni / not |
| --- | ---: | --- | --- | --- |
| I4 | 4 | 8×8 | 32 B | Her bayt 2 texel; çift sütun **yüksek** nibble, tek sütun düşük. Değer `v*17` ile 8 bite açılır. |
| I8 | 8 | 8×4 | 32 B | Yoğunluk baytı. |
| IA4 | 8 | 8×4 | 32 B | Bayt: üst nibble **alfa**, alt nibble **yoğunluk** (Dolphin: `a = val>>4, l = val&0xF`). |
| IA8 | 16 | 4×4 | 32 B | u16: yüksek bayt **I**, düşük bayt **A** (Dolphin: `a = val & 0xFF, i = val>>8`). |
| RGB565 | 16 | 4×4 | 32 B | u16: R bit 15-11, G 10-5, B 4-0. |
| RGB5A3 | 16 | 4×4 | 32 B | **bit15=1:** RGB555 opaque (R 14-10, G 9-5, B 4-0, A=255). **bit15=0:** A3R4G4B4 (A 14-12, R 11-8, G 7-4, B 3-0). |
| RGBA8 | 32 | 4×4 | 64 B | İlk 32 B her texel için **[A, R]** çifti, sonraki 32 B **[G, B]** çifti (Dolphin çözücüsü). Düz RGBA kopyası **yanlıştır**. |
| CI4 | 4 | 8×8 | 32 B | 4-bit palet indeksi; TLUT ayrı. |
| CI8 | 8 | 8×4 | 32 B | 8-bit indeks; TLUT ayrı. |
| CI14X2 | 16 | 4×4 | 32 B | u16'nın yalnız 0-13 bitleri indeks; 14-15 yok sayılır (Dolphin `val & 0x3FFF`). |
| CMPR | 4 | 8×8 | 64 B | Dört DXT1 bloğu: **sol-üst, sağ-üst, sol-alt, sağ-alt**. Renk sözcükleri BE, seçiciler MSB'den. `c0 <= c1` ise 3 renk + saydam 4. renk (DXT1'den farkı: 3. renk iki rengin ortalaması, 4. renk aynı ortalama ama alfa 0). |

- **TLUT** girişleri 16-bittir; biçim IA8, RGB565 veya RGB5A3'tür. RGB565/RGB5A3 palet girişleri de büyük-endian'dır (Dolphin takas eder).
- Dönüşüm önerisi: opak/az alfalı resimler → RGB5A3; tam alfalı ve düz çizilecek resimler → RGBA8; ≤256 renkli kaynak → CI8 + TLUT; ≤16 renk → CI4.
- **Ses:** DSP-ADPCM donanım çözücüsü (E.6); AX başlığı büyük-endian.

#### E.3 GU - PSP

| PSM | bpp | Kullanım | Not |
| --- | ---: | --- | --- |
| 5650 | 16 | doku, palet, ekran | R5G6B5 (R en düşük bitlerde: 0-4, G 5-10, B 11-15) |
| 5551 | 16 | doku, palet, ekran | R5G5B5A1 (A bit 15) |
| 4444 | 16 | doku, palet, ekran | R4G4B4A4 (A bit 12-15) |
| 8888 | 32 | doku, palet, ekran | Bellekte bayt sırası **R, G, B, A**; `u32` LE değeri `A<<24 \| B<<16 \| G<<8 \| R` (`GU_ABGR` makrosu) |
| T4 | 4 | yalnız doku | 4-bit indeks, 2 piksel/bayt |
| T8 | 8 | yalnız doku | 8-bit indeks - FlashPorter paletiyle doğal eşleşme |
| T16 / T32 | 16 / 32 | yalnız doku | 16/32-bit palet indeksi |
| DXT1/3/5 | 4 / 8 / 8 | yalnız doku | S3TC |

- `sceGuTexImage`: genişlik ve yükseklik **2'nin kuvveti** olmalı.
- `sceGuClutMode(cpsm, shift, mask, csa)`: indeks = `((pixel >> shift) & mask) \| (csa << 4)`.
- `sceGuClutLoad(num_blocks, ptr)`: blok başına 8 giriş; 32 blok = 256 renk.
- Swizzle isteğe bağlı (`sceGuTexMode` son parametre); ilk sürümde kapalı tutulabilir.
- 16-bit kanal yerleşimi gelenekseldir (R düşük bitlerde); kesin maskeler PPSSPP ile doğrulanmalı.

#### E.4 DS / DSi

3D doku format kodları (GBATEK):

| Kod | Biçim | bpp | Açıklama |
| ---: | --- | ---: | --- |
| 1 | A3I5 | 8 | 32 renk palet; `u8`: bit 0-4 indeks, bit 5-7 alfa (3 bit) |
| 2 | 4-renk palet | 2 | 16 renk palet |
| 3 | 16-renk palet | 4 | 16 renk palet |
| 4 | 256-renk palet | 8 | 256 renk palet |
| 5 | 4×4 texel sıkıştırma | 3 | Her 4×4 blok sıkıştırılır |
| 6 | A5I3 | 8 | 8 renk palet; `u8`: bit 0-2 indeks, bit 3-7 alfa (5 bit) |
| 7 | 16-bit direkt | 16 | A1B5G5R5: bit 15 A, 14-10 B, 9-5 G, 4-0 R |

- Palet girişleri **RGB555** (bit 15 kullanılmaz).
- Doku boyutu 8..1024 arası 2'nin kuvveti; VRAM bankaları A-I arasında doku yuvası/palet yuvası olarak eşlenir; 3D doku RAM'i 512 KB'a kadar.
- 2D döşeme 8×8: 4bpp 32 bayt, 8bpp 64 bayt. Ekran girişi (16-bit): bit 0-9 karo, 10 yatay çevir, 11 dikey çevir, 12-15 palet bankası.
- **Ses:** 16 kanal; PCM8, PCM16, IMA-ADPCM (4-bit), PSG.

#### E.5 GBA

- Bitmap modları: 3 (240×160, 16-bit), 4 (240×160, 8-bit palet, çift sayfa), 5 (160×128, 16-bit, çift sayfa).
- Renk **BGR555**: bit 0-4 R, 5-9 G, 10-14 B, 15 boş. Alfa yoktur.
- Döşeme 8×8: 4bpp 32 bayt, 8bpp 64 bayt. Ekran girişi: bit 0-9 karo, 10 yatay çevir, 11 dikey çevir, 12-15 palet bankası.
- OBJ: 128 sprite, satır başına en çok 32, 4/8bpp, affine.
- **Ses:** 4 GB kanalı (2 kare, 1 dalga (32 × 4-bit), 1 gürültü) + 2 DMA PCM kanalı (8-bit işaretli).

#### E.6 Ses biçimleri bit düzeyinde

- **DSP-ADPCM çerçevesi (3DS `.dsp`, Wii/GC AX):** 8 bayt = 1 başlık + 7 veri = 14 örnek (4-bit).
  - Başlık: üst nibble **katsayı indeksi** (0-7), alt nibble **ölçek** (0-12).
  - Çözme: `örnek = (nibble << ölçek) + (geçmiş0 * coef0 + geçmiş1 * coef1)` (11 bit ölçekli tarihçe; ayrıntı `tools/dspadpcm/grok.c`).
  - Katsayılar akışta değil, başlıkta/örnek başlığındadır (Wii AX bunu böyle ister).
  - 3DS `.dsp` başlığı küçük-endian; Wii/GC DSPADPCM başlığı **büyük-endian** [H4].
- **DS:** IMA-ADPCM (4-bit, standart IMA), PCM8 (işaretli), PCM16.
- **GBA:** PCM8 (işaretli) DMA; dalga kanalı 32 × 4-bit.
- **Örnek hızları:** kaynak çoğunlukla 22050 Hz. Wii DSP çıkışı 48 kHz ailesi, DS donanımı 32768 Hz, GBA 32768 Hz (PCM DMA ~18157 Hz sınıfı). Yeniden örnekleme build zamanında yapılmalı.

#### E.7 Dönüşüm testi önerisi

1. Kaynak PNG → platform paketi → geri çöz → ARGB.
2. Boyutlar: 1×1, 8×8, 17×13, 128×128, 1024×1024.
3. Renk sayıları: 1, 2, 4, 8, 16, 32, 64, 128, 256, 257.
4. Alfa değerleri: 0, 1, 127, 128, 254, 255.
5. Ses: kodla-çöz, örnek farkı/SNR; 14 örneklik çerçeve sınırları ve son kısmi çerçeve.
6. Sonuç kaynakla piksel piksel aynı olmalı (kayıplı biçimlerde tanımlı toleransla).

#### E.8 Bu dönüşümler işe yarar mı?

Teknik olarak evet - bunlar her konsol portunda yapılan standart dönüşümlerdir ve 3DS yolu (ARGB → önden çarpılmış RGBA8 + Morton döşeme) kavramın bu projede zaten çalıştığını gösterir. Ancak kazanç platforma göre çok farklıdır:

| Platform | Dönüşüm zorunlu mu? | Kayıp | Ne kazandırır | Ne kazandırmaz |
| --- | --- | --- | --- | --- |
| **Wii** | Evet (GX döşeme + BE) | RGBA8 ile **yok**; RGB5A3 ile 3-bit alfa | GX uyumu, doku belleği | CPU/bellek sorunlarını değil |
| **PSP** | Evet (GU doku) | 8888 ile yok; 5551/4444/T8 ile renk/alfa | VRAM/RAM ve bant genişliği | `double` CPU maliyetini |
| **DS** | Evet | Palet/16-bit; alfa 1-3 bit | ARGB'ye göre 2-4 kat doku belleği | 4 MB RAM ve FPU yokluğunu |
| **GBA** | Evet | Ağır: alfa yok, 8-bit palet | VRAM'e sığma | 16 MHz CPU duvarını |

Kritik nokta: **doku biçimi ile blend modeli birlikte kararlaştırılmalı.** 3DS yolu önden çarpılmış alfa kullanıyor; GX/GU sabit işlevli karışım düz alfa ile daha doğal çalışabilir. Renkleri dönüştürüp karışım denklemini eski varsayımla bırakmak, doğru piksel yerine yanlış alfa üretir.

Özet: dönüşümler gerekli ve doğrulanabilir; Wii/PSP'de büyük ölçüde kayıpsız, DS/GBA'da zorunlu ama tek başına yetersizdir. Darboğazı değiştirmezler - bunu yalnız bellek temsili ve CPU optimizasyonu değiştirir.

---

**Sonuç:** FlashPorter'ın çekirdeği çoklu platform için gerçekten uygun bir dikişe sahip; ama bugünkü hali tek hedefli bir limandır. Wii yapılabilir ve ilk sırada; PSP koşullu; DS yalnız küçük oyunlar için araştırma; GBA hedef değil.
