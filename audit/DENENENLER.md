# Denenenler — yeni bir bellek ya da hız fikrinden önce buraya bak

Bir deneme bitince **sonucu ne olursa olsun** buraya bir satır yazılır: ne denendi, ne ölçüldü, kaldı mı geri mi alındı.

"Rehber" = [PORTING_GUIDE](../docs/PORTING_GUIDE.md) bölüm 8, "plan" = [AS2C_GENERAL_PLAN](../docs/AS2C_GENERAL_PLAN.md).

## Bellek

### Yapıldı, kullanılıyor (yeniden önerme)

| Ne | Nerede | Kayıt |
| --- | --- | --- |
| Hiç kullanılmayan bitmap'in pikseli yapılmaz; tek renkliyse renk olarak kalır | `BitmapData_lazyPixels`, `BITMAP_PIXELS` (flash.h) | plan, 22 Kasım |
| ≤256 renkli bitmap boştayken paketlenir (palet + piksel başına 1 bayt) | `BitmapData_packIdle` | rehber hata 65 |
| Gömülü ≤256 renkli resim baştan paketli okunur, sonra dosyadan yeniden okunabilir | `embed_packed`, `Embed_bitmapData` | plan, 23 Kasım |
| Paketli kaynaktan yalnız istenen parça açılır; GPU dokusu paletten yüklenir | `BitmapData_copyPixels`, gpu.c | test `@pack_part` (19 Aralık) |
| Kare kopyası büyük resme bakan bir görünümdür; ilk küçük parça kopyalanır | `copy_as_view` | test `@pack_view`, `@view_temp` |
| Dizi öğesi 16 yerine 8 bayt; küçük Rectangle öğenin içinde; küçük tam sayı dizileri int16 | `AnyBox`, `ANYBOX_T_RECT_IN` | plan, 22–23 Kasım |
| Blok başlığı 24 yerine 8 bayt | as3gc.c | plan, 22 Kasım |
| İki uçlu heap: havuz yukarıdan, malloc aşağıdan | `as3_gc_heap_region` | rehber hata 22 |
| 512 KB'tan büyük ByteArray 256 KB'lık sayfalarda | `reserve_pages` (as3/bytes.c) | rehber hata 53 |
| Kare içinde tek parça yer azalınca toplama | `burst_without_room` | rehber hata 51 |
| Linear bellek dolunca boştaki doku ve sesler bırakılır, delikler birleştirilir | `linear_give`, `linear_compact` | rehber hata 24 |
| 64 MB'ta linear heap 12 MB, resim önbelleği 2 MB | `PORT_SMALL_LINEAR_HEAP_KB` (main_3ds.c) | rehber hata 81 |
| Zamanı geçen SWF resimleri bırakılır: bellek azken 4 s gösterilmeyen gider | `SwfCharacter.sweep` | SM63 64 MB'ta bölüme girebildi (22 Aralık) |
| Bellek azken genç nesne önce havuzun boş gözünü alır, yeni öbek açılmaz | `poolTight` (as3gc.c), test `@gc_tight` | 1258 KB yerine 156 KB yeni göz (PC); öbek araması atlanmazsa kare 20 → 33 ms |
| AVM1 `arguments.callee` listenin alanıdır, ortak tabloya yazılmaz | `As3List.callee`, test `@avm1_extra` | çağrı başına 496 → 216 bayt; tablo 256 KB'lık iki blok istiyordu, SM63 64 MB'ta orada bitiyordu |
| Kullanılmayan gömülü resmin adı da pikseli de bırakılır, SWF'nin aynı bloğu bir kez tutulur | `Embed_forget`, `Embed_kept`, test `@embed_forget` | 22 Aralık |
| Yer kalmayınca büyük yüzey yerine başka hedefin üstü kullanılır | `platform/common/overtarget.h` | Growcube 64 MB'ta 2472. karede bitiyordu; yeniden koşulmadı |
| Stage3D dokusu ETC1 olarak kalır, kademeleriyle GPU'ya sıkıştırılmış gider | `BitmapData.etc`, `tools/atf`, test `@etc1_pica` | 1024x1024: 4 MB yerine 0,7–1,4 MB |
| GPU'daki Stage3D dokusu iki kare çizilmeyince yer gerekiyorsa bırakılır; ETC1 yer bulamazsa küçük kademesi gider | `s3d_tex_room` | Önce hiç bırakılmıyordu: Samorost 64 MB'ta dördüncü sahneden sonra bitti (Azahar) |
| Zamanı geçen SWF resimleri, 1 MB'lık tek parça yer kalmayınca da bırakılır | `memory_low` (flash_port.c) | Lume 64 MB'ta 9,9 MB boşken 337 KB bulamadı (Azahar, 5880. kare) |
| Sıkıştırılmış resim 16 KB'lık parçalarla okunur; büyük ve çok renkli olanda tekrar kodu yoktur | `as3_inflate_read`, `ARGB_DIRECT`, testler `@inflate`, `test_argb_direct.py` | Okurken iki ek blok gerekmiyor; Lume'da resimler 18 MB boşken bile yarım kalıyordu |
| Kapanan videonun bitmap'i aynı boydaki sonraki videoya kalır | `spare` (flash/video_decode.c) | Lume 64 MB'ta 5880. karede 337 KB bulamıyordu |
| Videonun yeri zaman çizgisi okunurken alınır; gösterilmeyen video yerini aynı boydakine bırakır | `NativePicture_videoRoom`, `room_from_others`, test `@video` | Lume 64 MB'ta 12600. karede 337 KB bulamıyordu |
| Alanı 65536 pikseli geçen SWF resmi de 256'lık parçalara bölünür (`compact`) | `TILE_AREA` (export_timeline.py) | Sınır 131072 iken 10440. karede 440 KB'lık yer yoktu, 12 MB boştu |
| Yer kalmayınca, "bellek bitti" demeden önce bu karede çizilmeyen SWF resimleri bırakılır; yetmezse dosyadaki gibi duran bütün gömülü resimlerin pikselleri aynı anda gider, istenen blok alınır, resimler büyükten küçüğe geri okunur | `as3_gc_last_hook`, `SwfCharacter.urgent`, `Embed_letGo` / `Embed_readBack`; testler `@gc_huge`, `@embed_again`, T_SwfTiles | Lume 64 MB, 16200 kare: önce 10440–14040'ta bitiyordu; iki koşumdan biri sona vardı (%94 hız), biri 10500'de yine bitti (Azahar, 22 Aralık). Aşağıdaki 11 Aralık denemesinden farkı: yalnız son çare, hepsi bir arada gittiği için delikler birleşiyor |
| Aynı son çarede nesnelerin sakladığı ara resimler (maske, filtre, metin, `SwfClip` koşumu) ve zaman çizgisi dosyasının baytları da bırakılır; okunmamış semboller dosyadan tek tek okunur | `DisplayObject.urgent`, `SwfTimeline.urgent`, testler T_LayersLetGo, T_SwfFilters | Lume 64 MB'ta biterken 89 ara resim 6,8 MB, dosya 4,7 MB tutuyordu (`Bitmap_report`) |
| Videonun pikselleri paketlenmez | `pack.keep`, test `@video` | Sıradaki kare aynı 337 KB'ı yeniden istiyordu |
| PNG satırları tek, tam boy bir bloğa açılır | `NativePicture_pngDeflated`, test T_LoadPng | 1024x1024: 8 + 4 MB'lık iki geçici blok yerine 4 MB; satırlar C'de 9,9 s → 1,15 s (Azahar) |
| Resim okurken geçici blok bulunamazsa toplayıcınınki kullanılır | `embed_scratch` (flash.c), test `@embed_again` | Önce saniyede bir toplayıp vazgeçiyordu: Lume 64 MB'ta 14180. karede bir resim boş kaldı |
| Parçalanmanın cevabı: heap'in dağınık deliklerindeki sayfalar sisteme verilir, aynı sayıda sayfa tek parça olarak başka bir adreste alınır | `platform/common/joined.h`, `as3_gc_joined_alloc`, test `@joined` | SM63 64 MB'ta 4117. karede bitiyordu, 6000'e kadar gitti; blok başına 0,1–0,4 ms (Azahar; konsolda denenmedi) |
| Bellek bitince programın az önce çizdiği, o an üzerinde çalışılmayan büyük resimler paketlenir; 16x16'lık karelerle, tek renkli kare iki sözcük, 16 renge kadar yarım bayt (`PACKED_FINE`) | `BitmapData_packUrgent`, `flash/packed_fine.h`, test `@pack_urgent` | Hack Slash Crawl'ın 960x960'lık 31 sayfası: ham 112 MB, 12,6 MB [ölçüldü]. Eski pikseller hemen geri verilir, paketlemek için 512 KB yedek tutulur. Konsolun doku yüklemesi bu biçimi önce tanımıyordu (adres 0'dan okudu, resim boş kaldı): `Packed_onePalette` |
| Bellek bir kez bittikten sonra 1 MB'tan büyük, pikselsiz bir resme yapılan küçük çizimler ona piksel yaptırmaz; yalnız değişen kareler yazılır, her kare satırı kendi bloğunda | `flash/bitmap_sheet.h`, test `@sheets`, PC'de `FLASH_SHEETS=1` | Hack Slash Crawl, Azahar, 64 MB: yüklemede OUT OF MEMORY yerine zindana giriyor, 2400 kare [ölçüldü]. Satır bloğunda pay bırakmak 3 MB'a mal oldu, kaldırıldı; tek büyük blok da denendi, 1,5 MB'lık delik bulunamadı |
| Harflerin pikselleri toplayıcıya "içinde işaretçi yok" diye verilir | `glyph_read` (text.c), test `@font_pixels` | Açık tonlar bir adrese benzeyince ölü resimler bellekte kalıyordu. Hack Slash Crawl (70 font dosyası), Azahar, 64 MB, 900 kare: "yer yok" 4 kez → 0 [ölçüldü, birer koşu] |
| Küçük blok (havuz) için yer kalmayınca da, büyük bloktaki gibi, önce resimler bırakılır | `pool_last` (as3gc.c), test `@gc_pool_last` | Önce program, geri okunabilecek MB'larca resim dururken bitiyordu |
| 64 MB'ta büyük, paketli resim dokuya 254'lük kareler halinde gider; bütün dokusuna yer bulunamayan resim de çizilmemek yerine karelere bölünür | `squares_wanted`, `texture_upload_now` (gpu.c) | Hack Slash Crawl'da oyuncu ve düşmanlar görünmüyordu (960x960, 3,9 MB'lık tek doku); şimdi normal bellekteki gibi (Azahar) |
| Bellek bitince, o an dosyadan okunan resmin bloğu bırakılmaz | `EmbedImage.reading`, test `@embed_reading` | Okuma sürerken blok serbest kalıyordu: "truncated embedded image", çökme |
| 65536 pikselden büyük SWF resmi, ekranın gösterebildiği ayrıntıyla saklanır: en büyük yerleşim ölçüsü × sahne ekranı doldurduğundaki oran | `screen_scale` (export_timeline.py), test `test_large_picture_has_the_screens_detail` | Açılmış toplam [hesap]: Alter 1543 → 589 MB, Icarus Needs 459 → 181, Happy Wheels 319 → 94, Battle Panic 176 → 41 |
| Programın yaptığı dev resim yarım boyda tutulur; sayfaya bölünmüş resmin zaten o renkte olan yerini doldurmak yazma sayılmaz | `GraphicsRaster.smallOf`, `sheet_plain` (bitmap_sheet.h), testler `@sheet_small`, `@changed_box` | Hack Slash Crawl zindana giriş 489 → 277 ms/kare (Azahar, 64 MB, 3D) |
| Linear bellek azalınca duran dokular iki kare arasında video belleğine taşınır | `textures_sink` (platform/3ds/gpu.c), `PORT_CFLAGS=-DSINK_TEST` hepsini taşır | Alter 64 MB'ta öndeki yaprakları çizemiyordu, 4,8 MB video belleği boştu. Bozuk resim çıkardı, nedeni: dokunun yalnız dolu satırları ayrılıyordu ve Azahar dokuyu bildirilen boyda sayıp arkasındaki dokuyla karıştırıyor. Bildirilen boyun tamamı ayrılınca 6 koşunun 6'sı doğru. Kopya DMA iledir: `C3D_SyncTextureCopy` eski bir olayla erken dönebilir. Gerçek konsolda denenmedi |
| Sayfa sonundan taşan tek komutluk erişim: bizim kodda 4 bayt, C kütüphanesinde açık dosyaların 64 bitlik konumu (kalanı bir alt satırda) | `as3/words.h`, `platform/common/handles.h`, testler `@joined`, `@file_records` | Azahar taşan erişimin ikinci yarısını fiziksel komşu sayfaya yazıyor. Dosya "bitmiş" görünüyor (resim boş çıkıyor), ilgisiz bir bloğun ilk 4 baytı siliniyordu. Battle Panic, 64 MB: düzeltmeden sonra 24 koşuda boş resim ve çökme 0 [ölçüldü, Azahar]. `Joined_probe` artık kullanılmıyor (yalnız testte): Azahar'da birleşik blokları kapatıyor, oyun 7 MB boşken bitiyordu. Konsolda denenmedi |
| `malloc`'un verdiği bloğun ilk 64 baytı hep tek sayfadadır, kütüphanelerinkiler de | `platform/common/onepage.h`, `platform/3ds/onepage.c` (`--wrap=malloc`), test `@one_page` | libctru `linearMemAlign` adres ile boyutu kaydının 12. baytına tek komutla yazıyor (`_Balloc`, `__i2b` de öyle). Boyut başka bir bloğun ilk sözüne düştü, toplayıcı onu işlev sanıp çağırdı: Battle Panic, Azahar, 64 MB, 192 koşuda 1 çökme [ölçüldü]; neden makine kodundan okundu |
| İşaretleme listesine yer yoksa taşanlar düşürülür, sonra işaretli bloklar yeniden taranarak bulunur | `put_aside`, `todo_again` (as3gc.c), test `@mark_lost` | Yedek yer yalnız kare arasında geri alınıyor; Battle Panic savaşı tek karede kuruyor: "marking list could not grow to 3 KB", 192 koşuda 3 [ölçüldü, Azahar, 64 MB]. Toplayıcının öteki listeleri (hayatta kalanlar, not defteri) hâlâ yer bulmak zorunda |
| Her karede yeniden yapılan tuval, parçalı çizimden önce GPU'ya sorulur | `Gpu_canvasFirst`, `BitmapData_inParts`, test `@gfx_canvas_series` (640x480 de) | "Hiç gösterilmemiş büyük resim parçalı çizilir" kuralı Death vs Monstars'ın 680x550'lik tuvalini GPU'dan almıştı: hız %83 → %29 [ölçüldü, Azahar, 64 MB]; düzeltmeden sonra %85 [ölçüldü] |
| Kullanılırken başkasına yerini veren doku, 300 kare içinde yine istenirse küçük karolara ve 16 bit piksele iner; ikinci kez olursa en büyük bütün doku da karolara bölünür. Yer açılınca tam hâline döner | `TileTexels_pushed`, `TileTexels_thrifty`, `gpuGiven`, `largest_smaller`, `coarse_again` (platform/3ds/gpu.c), test `@tile_thrift` | Alter'de 7 karelik canlandırma her karede yeniden yükleniyordu: 46–58 ms → 5–7 ms. Yalnız 16 bit yetmedi (512 KB'lık bütün doku kaldı), yalnız büyük karo da (delikler 62 KB) |
| Maskeli resim, sahne ekrandan büyükse ekranın gösterdiği boyda tek parça kurulur; yüzey yoksa işlemcide de bu boyda | `clipAsShown` (DisplayObject.as), `Gpu_shownScale`, test `@mask_shown` | Happy Wheels 64 MB: menü geçişi 10 kare × 1,1 sn → en uzunu 0,14 sn [ölçüldü]. Alt ekranda büyüteç açıkken eskisi gibi |
| Yalnız saati soran döngü (`while (getTimer() - t < 31)`) AVM1'de tanınır: saat kendiliğinden ilerler, sonraki kare o kadar geç başlar | `as3_getTimerPolled`, `as3_waitedTake`, test `@wait_loop` | You Only Live Once hızını 32 kareye böyle sınırlıyor (dosyada 50 yazar): betiğin %93'ü bu döngüydü, kare işi 34,5 → 7,7 ms [ölçüldü, Azahar, 64 MB]. Hız tablosu 50'ye böldüğü için oyunu yavaş gösterir |
| 16 bite inerken titretme (dithering, Bayer 4x4): zaten var. LastElevator3DS'in yolu (renk titrer, saydamlık yuvarlanır) ve karışımı denendi | Alınmadı: 113 saydam resimde uzaktan fark bizimki 0,70, onunki 0,79, karışım 0,84, düz yuvarlama 2,66; 66 opak resimde 0,30 / 0,70 / – / 1,32 [ölçüldü, PC'de hesapla] | `TileTexels_pack` |
| 16 bitlik karoya da yer yoksa karo yarı en ve boyda yapılır | `TileTexels_halve`, `page_small`, test `@tile_halve` | Alter'in önündeki çalılar çizilmiyordu |
| Küçültme kuralı karelere bölünmüş dokulara da işler; bir resim çizilemediyse hemen 2 MB'lık yer açılana kadar | `tex_thriftless`, `largest_smaller` (platform/3ds/gpu.c); kendi testi yok | Alter'in son bölümü 10 → 17–20 kare, ortalama %74 → %83 (Azahar, 64 MB) [ölçüldü] |
| Programın yaptığı büyük resim 64 MB'ta hep 254'lük karelerle yüklenir; 30 karedir yazılmamışsa ve yer darsa küçük karolarla. Son çare olarak önceki karenin dokusu verilir | `squares_wanted`, `sparse_upload`, `give_last_frames` (platform/3ds/gpu.c); kendi testi yok, `runtime.log`'da "pictures not drawn" satırı sayar, çiftlik tablosu gösterir | Hack Slash Crawl'ın envanterinde üç koşunun birinde panel eksikti. Koşu başına yüzlerce eksik parça → üç koşuda toplam 23 (Azahar, 64 MB) [ölçüldü] |
| Kapsayıcının dış çizgisinde kıpırdamayan çocukların payı ayrı saklanır; içte kalan noktalar sıralamadan önce atılır | `DisplayObjectContainer.findStill`, `hull_inner` (flash/raster.c), testler `T_HitBoxKept`, `T_Outline`, `@few_points` | Alter 64 MB: kare işi 97 → 45 ms, hız %46 → %75 [ölçüldü] |
| Hiç ölçülmemiş resmin bırakılması görüntü ağacında değişiklik sayılmaz | `measured` (flash.h), `BitmapData_dispose`, test `T_HitBoxKept` | Her karede bırakılan ara resimler bütün saklanan ölçüleri eskitiyordu |
| 64 elemana kadar dolu Array'in `for..in` anahtarları ortak listeden verilir | `places_shared` (as3rt.c), test `T_ForInShared` | Alter'in parçacıkları her karede yüzlerce liste kuruyordu |
| Gömülü resmin ikinci kopyası, ilk kopyanın bloğunu yeni resim yapılmadan önce alır; üzerinde çalışılan resim dosyasına geri verilmez | `embed_packed`, `Embed_rest`, test `@embed_second` | Yer kalmayınca resimler boş çıkıyordu |
| Resimleri bırakan son çarenin kendi listesi küçük parçalarda, "dene" ile istenir | `Embed_letGo`, `as3_gc_tryAs`, test `@let_go_pieces` | 157–275 KB'lık tek tablo, yer açması gereken adımda oyunu bitiriyordu |
| Birleşik blok, malloc'a 16 tane 8 KB'lık delik bırakır | `JOINED_KEEP`, test `@joined` | Toplayıcının 3 KB'lık listesi yer bulamıyordu (24 koşuda 1) |
| Zayıf işaret listesi büyüyemezse işaret sıradan (güçlü) blok olur ve bu küçük toplamaya da bildirilir | `weak_add` (as3gc.c), test `@weak_full_young` | `Embed_letGo` silinmiş pikselleri geri alıyordu. Battle Panic, Azahar, 64 MB: 192 koşunun 7'sinde silinmiş piksel [ölçüldü] |
| "Bu blok yaşıyor mu" sorusu bloğun kendisini okumaz, toplayıcının listelerine bakar; son bulunan yerler hatırlanır | `as3_gc_is_live`, test `@gc_live_gone` | Geri verilmiş sayfayı okuyordu. Hatırlamadan `@gfx_canvas_faults` 120 saniyeyi aşıyordu (piksel başına soruluyor) |
| Linear belleğin dörtte birinden azı boşken yeni yapılan duran doku hemen video belleğine taşınır | `sink_new` (platform/3ds/gpu.c) | Bir karenin bütün dokuları önce 12 MB'a sığmak zorundaydı. Hack Slash Crawl'ın envanteri artık tam çiziliyor, hız %70 → %74 (Azahar, 64 MB) [ölçüldü, birer koşu]. Kendi testi yok |
| Paketli resmin parçası, 96 KB'ı aşıp tek seferde yer bulamazsa şeritlerle kopyalanır | `BitmapData_copyPixels`, test `@pack_part` | 165x650'lik, 21 KB'lık resim 419 KB istedi, savaş açılışında oyun bitti (16 koşuda 1) |
| Yer darlığını PC'de denemek: `AS3_HEAP_KB=<KB>` ile aynı senaryo, sınırsız koşunun resimleriyle karşılaştırılır | battle_panic host | Bir deneme 14 saniye sürüyor; `Embed_letGo` tablosunun oyunu bitirdiği böyle bulundu |
| Zaman çizelgesi her oyunda ilk gerektiğinde okunur; bellek azalınca oynatılmayanların kareleri bırakılır, istenince yeniden okunur | `SwfTimeline.open`, `SwfCharacter.rest`, test `T_SwfTimeline` | Önceden yalnız AVM1 oyunları böyleydi. Battle Panic: 68 638 yerleşim nesnesi 30 098'e indi, canlı bellek 69,2 → 66,4 MB (PC), resimler aynı |
| İşaretçi tutmayan büyük sabit tablolar toplayıcının görmediği ayrı bir bölümdedir | `AS3_PLAIN` (as3/plain.h); derleme sonunda `tools/scanned_globals.py` hâlâ taranan büyükleri adıyla yazar | Her kısa toplamada tarama 6,0 → 2,05 ms (Death vs Monstars, Azahar, 64 MB, birer koşu). `AS3_SKIP_ROOT_ONCE` yetmiyordu: tabloyu kullanan işlev hiç çalışmadıysa tablo hep taranıyordu |
| Büyük tuval için video belleğinde yer açmak: sahneler ve tuvaller B bankasına, yetmezse A'ya taşınır; öbür bankada yer bulamayan kendi bankasının başına kayar (Waterlollies: 2,4 MB boşken 1,7 MB'lık tuval sahne boyunca işlemcide kaldı, 21 → 5 kare/sn) | `VramShift_run` (platform/common/vramroom.h), `targets_shift` (platform/3ds/gpu.c), `@vram_shift`, `PORT_CFLAGS=-DSHIFT_TEST` hepsini taşır | 4,9 MB boşken 2,2 MB'lık tuval reddediliyordu: 1024x1024'lük dokunun tamamı bellek sınırı içinde kalmak zorunda. Tek başına işe yaramadı (21 → 11 kare), alttaki satırla birlikte yaradı |
| Karede çizilecek büyük tuvalin yeri dokular taşınmadan önce ayrılır | `surfaces_promised` (platform/3ds/gpu.c); kendi testi yok | Relic of War'ın 720x480 tuvaline yer bulunuyor, tuval ilk çiziminde yapılana kadar yeri dokular kapıyordu. İki bankaya taşımayla birlikte 53 → 95 % (Azahar, 64 MB) [ölçüldü] |
| Dokulardan sonra video belleğinde 1 MB kalsın kuralı: tek parça değil, toplam | `VramSink_may` (platform/common/vramroom.h), `@vram_shift` | En büyük parça 930 KB'a inince hiçbir doku taşınamıyor, 2,5 MB boş duruyordu; Hack Slash Crawl karede 300 KB'ı yeniden yüklüyordu. Yalnız bununla ortalama 67 → 70 % (Azahar, 64 MB) [ölçüldü] |
| Oyunun kendi bitmap'ine çizilen süzgeçli parça kendi boyunda bir ara resim kullanır | `renderFiltered` (DisplayObject.as), `T_FilterLoose` | Hack Slash Crawl'da 64x58'lik parça 600x119'luk katmanda, ekran kartından geri okunarak süzülüyordu: karede 11 → 2,6 ms (Azahar) [ölçüldü] |
| Her karede yeni yapılan resim (`new BitmapData`), eskisinin GPU yüzeyini devralır; oyun önce eskisini `dispose` etse de | `CanvasSeries`, `Gpu_seriesNext` (flash/gpu.c), test `@gfx_canvas_series` | Death vs Monstars savaşta 21 → 60 kare/sn (Azahar, 64 MB, 3D açık, birer koşu) |
| Bellek bitince programın yaptığı küçük resimler de paketlenir, büyük kalmadıysa | `BitmapData_packUrgent`, test `@pack_urgent` | Battle Panic: 439 resmin 438'i 256 KB'tan küçüktü, hiçbiri paketlenmiyordu. Oyunda sonucu henüz ölçülmedi |
| Programın yaptığı resimler bellek bitince SD karta gider (`pictures.tmp`), istenince geri okunur; büyüğü yer yoksa satır satır | `flash/bitmap_store.h`, testler `@bitmap_store`, `@view_store`, `@store_many`, `@store_rows` | Battle Panic: 936 görünüm, silinmiş büyük resimlerin 7 MB'ını tutuyordu |
| Zaman çizgisinin kareleri nesne listesi yerine bayt olarak durur | `SwfFrames.as`, test `T_SwfTimeline` | Battle Panic (PC): 100 bin liste → 9–16 bin |
| Havuz bloğu için yer yoksa küçük bloklar heap'in deliklerinden alınır; toplayıcının kendi listeleri, dizini ve bitiricileri küçük parçalardadır | as3gc.c, `flash/pieces.h`, testler `@gc_pool_holes`, `@gc_block_pieces`, `@final_many` | İkiye katlanan tek tablo, bellek azken büyüyemiyordu; ölü resimler listede kalıyordu |
| Çok boşluklu dizi (`a[100000] = x`) yalnız dolu yerlerini tutar | `as3/list_far.h`, testler `T_ArrayFar`, `@list_far` | — |
| Üzerinde çalışılan resim paketlenmez, dosyasına verilmez; art arda 8 resim boşuna denenince adım bırakılır | `as3_gc_on_stack`, testler `@embed_in_work`, `@pack_in_vain` | Battle Panic: 1187 resim her adımda boşuna deneniyordu, bir kare 30 s (Azahar) |
| `dispose` edilen resmin pikselleri toplama beklenmeden geri verilir | `dispose_now`, test `@dispose_at_once` | — |
| Bulanıklık ikinci bir tam resim istemez, yalnız penceresinin satırlarını tutar | `blur_by_rows`, test `@blur_rows` | Bellek kazandırır; Happy Wheels'ı hızlandırmadı |
| Yer arama turu (toplama + bütün adımlar) hiçbir şey bulamadıysa sonraki 1 MB boyunca bloklar doğrudan son yere gider | `last_place`, test `@gc_dry` | Battle Panic'te 25 KB'lık her resim için bir toplama yapılıyordu ("0 KB yeni, 1 KB boşaldı", 140 ms) |

### Denendi, geri alındı ya da işe yaramadı

| Ne | Sonuç |
| --- | --- |
| Boştaki gömülü resmin piksellerini atıp dosyadan yeniden okumak (11 Aralık) | PC'de yalnız 0,1–1,7 MB kazanç (sayfalara bakan görünümler engelliyor). Azahar'da 64 MB ile Snailiad'ın 0906 kaydı 2354. karede durdu: 2960 KB tek parça yer yoktu. Parçalanmanın cevabı artık var (`joined.h`), bu fikir onunla yeniden denenmedi. |
| Normal bölgede linear heap'i 16 MB'ın altına indirmek | 10 MB ile Snailiad menüsünde 2,5 MB kaldı; 16'ya dönüldü, sonra Fear Less! yüzünden 24 MB oldu (rehber hata 40). |
| Parçalanmayı nursery ile çözmek | Çözmez: hiçbir blok taşınmaz, yalnız genç bloklar erken boşalır (rehber hata 22). |

### Başlanmadı (denenmiş sayma)

| Ne | Beklenen | Kayıt |
| --- | --- | --- |
| Küçük blokların başlığını kaldırmak | 3–5 MB [tahmin]; toplayıcının çekirdeği değişir | plan "Open" 1 |
| Tek renkli / gri resim için A8 / LA8 doku | yalnız GPU belleği: 1411 resmin 325'i tek renk, 115'i gri; RGB565 / RGBA4 yalnız 6 resimde kayıpsız | plan "Open" 16, 20 |
| Büyük, yalnız okunan resim piksellerini ByteArray gibi sayfalarda tutmak | tek parça yer ihtiyacı kalkar, toplam aynı kalır; piksellere doğrudan bakan her yol değişir | 19 Aralık'ta konuşuldu |

Neyin büyük olduğu oyun oyun ölçülür: AGENTS.md 6.2 adım 9, sonuçlar rehber hata 82.

## Hız ve GPU

| Ne | Sonuç | Kayıt |
| --- | --- | --- |
| Doğrusal ve video belleğinin hiç tam dolmaması (açılışta 16 bayt alınıp geri verilmez) | Tuttu: libctru boş yer listesi boşalınca belleği yeniden kuruyor, tutulan yerleri ikinci kez veriyordu; Waterlollies rastgele karelerde bozuluyordu. Bozulan bloğun kendisi değil, sistemin boş yer listesi gezilince bulundu | `@never_full` |
| "hardlight"i iki çizimle, "overlay"i alttaki resmin kopyası üstünden tam yapmak (gpu.c `overlay_now`) | Tuttu: Anodyne'ın 1253 odasında PC ile fark GO 27,6 → 1,4, REDSEA 6,2 → 1,0, CLIFF 3,7 → 1,2, WINDMILL 2,6 → 1,2; hız aynı (ortalama %92,8 ve %92,5; Azahar, 3D, dokuz pencere) | Döndürülmüş ve şerit çizimler eski yaklaşık yolda |
| Küçük dokulu karenin 256 KB'lık geçici tamponu (gpu.c `page_small`): önce `malloc`, yoksa doğrusal bellekten ödünç, o da yoksa tam doku | Tuttu: Naya's Quest'in denetim ekranındaki oklar Azahar'da (64 MB) her karede eksikti, günlük nedenini yazmıyordu; heap'te 256 KB'lık delik yoktu, doğrusal bellekte 3,7 MB boştu. Test: `test_gpu_frame_start` SmallTexels |
| `_xscale` yüzdesini yalnız geri okununca değişen değerlerde klipte tutmak (avm1.c `scale_keep`) | Hız kazancı görülmedi (SM63 kare işi 16,5 ve 16,4 ms, Azahar 64 MB); klip başına bir ad eksik, kaldı. Test: `@avm1_scale_kept` |
| Her GPU karesinin başında bağlı dokuyu bırakmak (`frame_start`) | Tutuldu: citro2d ve citro3d geri verilmiş dokunun adresini hatırlıyordu. Çökmenin asıl nedeni bu değildi | `test_gpu_frame_start.py` |
| Tuvalin bulanıklığını GPU'da karo karo yapmak (512x128, kenar paylı, üç filtre katmanı) | Tuttu: Waterlollies'te bulanıklık başına ≈120 ms işlemci işi ve her karede geri okuma gitti; dört bulanıklıktan sonra fark en çok 20/255 | `@gfx_canvas_blur` |
| Tuval bulanıklığında üç 512x128 karoya yer yoksa 256x128, 256x64, 128x64 denemek | Tuttu (`@gfx_canvas_blur`, `room`): yer yokken 720x576'nın bulanıklığı işlemcide 290–340 ms sürüyordu, tek oynayışta 40'a yakın kez; sonraki oynayışta böyle kare kalmadı (Waterlollies, Azahar, 64 MB) [ölçüldü]. |
| Bırakılan dokuları sonraki GPU karesinin başında silmek (`free_retired`) | Tuttu: iki kare bekletilince sahne değişiminde 8 MB eski doku duruyordu. Prowlies'te çizilemeyen resim 26 -> 0 (Azahar, 64 MB). |
| Tek renge boyanan büyük resmin beyaz kopyasını yapmamak, rengi komutla vermek | Tuttu (`@gfx_one_colour`): Waterlollies'in 1700. karesinde 29 kopya x 256 KB vardı, çizilemeyen resim 98–477 -> 0. 128x128'e kadar olanlar kopyayla kalır: aynı yığında çizilirler. |
| Sahnede çok büyütülen küçük şeklin resmini o büyüklükte yapmak (`closeup_scale`) | Tuttu: Prowlies 8300'de Flash'tan fark %8,4 -> %1,9, dosyalar büyümedi. Biçim değiştiren şekiller (morph) dışında. |
| Kayan süzgeç resmini (`bigBlur`) ancak 8 kare aynı kalınca saklamak | Tuttu (`@gfx_filter_still`): çizgi filmler iki karede bir değişir, saklanan resim her ikinci karede işlemcide yeniden yapılıyordu (littleFoot 218 ms, Waterlollies ≈710 ms) [ölçüldü]. |
| Büyük resimlere, sahne ekrana sığdırıldığında gösterildiği kadar piksel vermek (`export_timeline.py` `fit`) | Sahne ekranı doldurur gibi hesaplanıyordu (720x595'te ≈1,9 kat piksel). Waterlollies'in resimleri 66 MB'tan 56 MB'a indi; Flash'a göre fark ortada %1,9'dan %2,6'ya çıktı, kenarlarda [ölçüldü]. |
| Yarım boy resmi çeviricide hazırlamak | Yazılmadı: gönderilen dokunun yalnız %15–25'i yarı boydan küçük gösteriliyor (Waterlollies, Dashkin) [ölçüldü]. |
| Aynı bulanıklığı koşan ortalamayla yapmak | Geri alındı: yuvarlamadan kesen çizicide fark 20 yerine 48 | — |
| Bulanıklık ve gölge için iki ara tampon yerine kendi resminde çalışmak (bellek yoksa) | Tuttu: tampon alınamayınca resim sessizce keskin kalıyordu (Dashkin, 64 MB) | `@filter_no_room` |
| Yer bulamayan tuvali her kopyada yeniden yüzey yapmak | Kaldırıldı: birbirine çizilen iki 720x576 tuvalden biri sığmıyor, her karede kaybedilip 1,9 MB gönderiliyordu; üçüncüden sonra ikisi de işlemcide, gittikçe seyrek yeniden denenir | `@gfx_canvas_pair` |
| `SwfClip` için 4'lük ya da 16'lık koşum; resmi yapmadan önce 10+ kare beklemek | Daha kötü: 4'lük çok GPU komutu, 16'lık tek tuğla için hepsini yeniden yapıyor, beklerken taramak pişirmekten pahalı. 8'lik koşum + 4 kare kaldı. | rehber hata 76 |
| Her GPU yüzeyi için komut listesini baştan taramak | Tek geçişte hepsine cevap: SM63 dosya menüsü 314 → 64 ms (Azahar, 3D) | test `@shifted_all` |
| Hareketsiz filtreli nesneyi bir kez pişirmek | 1948 → 484 komut, dosya menüsü 3 → 32 fps (Azahar, 3D) | test `@gfx_filter_still` |
| Aynı filtre yüzeyini birkaç nesnede kullanmak | Sağ göz ve alt ekran için komutlar sırayla yeniden oynatılmalı; yoksa her düğmede aynı resim çıkar | test `@surface_reused` |
| 3D'yi ilk derinlikte açmak | Video belleği o ana dek doluyor, sağ göz hiç açılmıyor: `Stereo_wanted` baştan verilir | — |
| Yarı saydam şeklin satırlarını saklamak (son 16 şekil) | Aynı kare iki kez, durağan şekil her kare hesaplıyordu; SM63 şekil çizimi 0,8–0,9 → 0,1 ms/kare (Azahar) | test `@gfx_stroke_tiles` |
| Çizimleri rastgele sırayla bir kaydederek, bir düz işlemcide yapıp resimleri karşılaştırmak | Tuttu: iki kez uygulanan renk (0,8 x 0,8), kopyaya geçen renk, kaybolan çizim, geç okunan kopya bulundu ve merkezden kapandı; 12.000 sıra temiz (PC). Testin kendisi yüzey kopyalarını (takma ad) kapatıyordu, o sınıfı gizledi: açılınca 1.500 sırada 5 hata (kopyanın rengi kayboluyor, eski pikselleri okunuyor; Anodyne'ın ilk tapınağı PC'de karanlıktı); hepsi `alias_own`'da kapandı, 100.000'den fazla sıra temiz | `@draw_orders`, `@alias_late`, `settle_sources`, `Gpu_canRead` |
| Konsolun renk matrisinde alfa satırı | Atılıyordu: Anodyne tapınakta ve çıkışta simsiyahtı; yalnız çarpan ise tek dolgu oldu (Azahar) | `Gpu_matrixScale`, `@matrix_scale` |
| Stage3D'nin arka tamponunu gösterildiği boyda çizmek; derinlik tamponunu yalnız kullanan hedefe vermek | Samorost 950x750 yerine 304x240: kazancı ayrı ölçülmedi | `s3d_update_backbuffer` |
| Bütün sahneyi tek Stage3D resmi yapan oyunda sağ gözü yeniden çizmek yerine sol resmi derinlik haritasıyla eğmek | Kaldı: sağ göz bir ızgara çizimine indi, GPU işi 3D açıkken kare başına ~1,1 ms (Azahar) | `PortHooks_stage3dShape`, `Stereo_field` |
| Bir karede birkaç kez doldurulan tepe tamponunu iki kopyayla idare etmek | Yanlış resim: çizim kare sonunda, üçüncü doldurma birinciyi eziyordu (Samorost'un arka planı yoktu). Her doldurmanın yeri ayrı | `s3d_get_vbo` |
| Zaman çizgisinin gelecek resimlerini önceden okumak | Lume 64 MB: kare 747 868 → 189 ms (Azahar) | test `@embed_soon`, `@avm1_ahead` |
| Ekran kartı yüzeyinden (512x256) büyük maskeli resmi parçalarla birleştirmek | Bloons 64 MB: oyun kısmı 186 → 3,4 ms, hız %34 → %98 (Azahar, 3D) | `clipOnGpu` (DisplayObject.as), test `@mask_still` |
| SWF resimlerini NumPy ile çizmek (dönüştürücü) | Bloons zaman çizgisi ~530 s → 82 s, pikseller aynı | `test_raster_numpy.py` |
| SWF resim parçalarında, son iki karede çizileni atmamak (48 parça sınırı yalnız ekranda olmayana) | Lume'da 48'den çok parçalı oda her karede hepsini yeniden okuyordu: 1,2 s/kare (Azahar) | test T_SwfTiles |
| Dokuyu yükleme sırası gelmeden bırakılan resimden kopyalamak | Bırakılmış belleği okuyordu: yükleme artık hemen (`texture_upload_now`). Otomatik testi yok; `PORT_CFLAGS=-DPORT_LINEAR_CHECK` bozulan linear bloğu gösterir | `linearcheck.c` |
| Birkaç kare değişmeyen maskeli ya da filtreli resmi saklamak, değişeni ekran kartında birleştirmek | Kaldı: CPU'da her kare iki katman ve çarpımı yapılıyordu | testler `@mask_still`, `@gfx_filter_still` |
| SM63'te sabit yüksek ayrıntı / çok büyük sayfa bütçesi | ~4 FPS'ten 2,9'a düştü; kırpılmış sayfalar + 12 MiB bütçe seçildi | Codex `SM63.md`, koşum 19–20 |
| Kingdom suyunda her şeridin ilk satırını örneklemek | Reddedildi (hata arttı); orta satır seçildi | Codex `FlashPorter.md` |
| Kingdom'da bir GPU yüzeyini tekrar tekrar CPU çizimine düşüren VRAM denemesi | Reddedildi; VRAM bankası sınırını aşmayan ayırma kullanılıyor | Codex `FlashPorter.md` |
| `-O3 -flto=4 -fno-math-errno` | Yalnız Kingdom'da yerel deneme; başka oyunda doğrulanmadığı için varsayılan değil | Codex `FlashPorter.md` |
| `C3D_FrameBegin`'i oyunun güncellemesinden önceye almak | Yapılamadı: güncellemede GC render hedeflerini bırakıyor, citro3d kare içinde buna izin vermiyor | plan, "Moving C3D_FrameBegin" |
| Farklı renk tonlarını tek GPU koşumunda birleştirmek (Kingdom, 10 Aralık) | Kazanç yok, geri alındı | — |
| citro3d'nin hedef değişiminde önbellek boşaltma bayrakları | Dokunulmadı: kaynağı olmadan doğrulanamadı. Konsolda sorun çıkarsa `PORT_CFLAGS=-DPORT_SPLIT_TARGETS` | rehber hata 29 |
| Her biçimdeki şekli (çok köşeli, delikli, resim ya da renk geçişi dolgulu, opak çizgili) üçgenlere bölüp ekran kartına çizdirmek | Tuttu; oyun kendisi seçer, ayar yok. Azahar, 64 MB, 3D: Shopping Cart Hero 3 72 → 10,8 ms, Drop Dead ekran kartı 26–28 ms'den oyun boyu 60 fps'ye, Doodle God 41 → 2,5 ms, How to Raise a Dragon 86–91 → 20,9 ms. Yarı saydam çizgi ve çok fazla üçgen CPU'da kalır; log satırı "SHAPES PAINTED BY THE CPU" nedenini sayar | `flash/raster_polygons.h`, `@gfx_polygons` |
| `o["ad" + sayı]` için metni kurmadan alanı bulmak | Tuttu: zindana giriş 277 → 262 ms/kare (Azahar) | `dyn_index_joined`, test `T_IndexJoined` |
| Nesnenin tıklama kutusunu, değişen nesneler yazıldıkça silinen bir kayıtla saklamak | Tuttu: Alter 122 → 60 ms/kare (Azahar, 64 MB). Ağacın 64'ten çok yeri değişen karede yeniden ölçülür | `as3_shown`, `FLASH_NO_HITBOX=1`, test `T_HitBoxKept` |
| Her kapsayıcının, içindekilerin köşelerini kendi uzayında saklaması; kendisi taşınınca yalnız bu birkaç nokta dönüştürülür | Yazıldı, 25 değişiklikte ölçülenle aynı; Azahar'da hızı henüz ölçülmedi | `DisplayObjectContainer.outline`, test `T_Outline` |
| Azahar resmi bozuksa: ekran kartı mı bizim mi? | `azahar_farm.py --picture software` CPU'da, bayt bayt çizer: orada da bozuksa hata bizimdir | Demons vs Fairyland'de ikisini ayırdı |
| Yandan görünen oyunlara tek resimden derinlik haritası | 12 oyunda denendi; katmanların ötesinde bir şey vermiyor | rehber 7.3 |

Codex kayıtları: `C:\Users\furka\Documents\Codex\2026-12-12\c-users-furka-documents-github\outputs\`.

Darboğaz olmadığı ölçülenler (24 Kasım, eski kopyada): PF-04 (`end_frame` bekleme), PF-17 (`SYNCDRAW` ~1 ms), PF-18 (doku
yükleme tek başına), PF-20 (ses ve `Gpu3ds_prepare`).
| Resimle doldurulmuş ve yarı saydam dikdörtgeni ekran kartına çizdirme | Tuttu: Time 4 Cat ortalama 219 → 25,8 ms (Azahar; yarı saydam olan sonra eklendi, ölçülmedi) | `flash/raster.c` `bitmap_rect`, `blended_rect`; `@gfx_bitmap_rect` |
| Çöp toplayıcının sınırını, işaretleme sürerken yapılanlar olmadan hesaplama | Tuttu ama tek başına yetmedi: Hack Slash Crawl yine büyüyordu | `paceLiveKB`; `@gc_float` |
| Sahnede olmayan klip, toplayıcı ona ulaşana kadar bekler | Tuttu: oynatılması onu ve çocuklarını canlı sayıyordu. Hack Slash Crawl 787. karede 403 MB → 1500 kare boyunca 28–36 MB (PC) | `MovieClip.advanceAll`; `T_ClipOffStageDead` |

| Ekran kartındaki tuvalin pikselleri tek büyük blok yerine parça parça okunur, blok saklanır | Tuttu: Hack Slash'in 600x450 ana resmi 64 MB'ta artık CPU'ya düşmüyor; ortalama hız %84 (Azahar) | `canvas_write` (platform/3ds/gpu.c) |
| 64 MB'ta büyük resmin karelerinden boş olanı dokuya gitmez, yarısı boş olan küçük dokuya gider; hiç değişmeyen küçük resim ortak sayfaya konur | Tuttu: Battle Panic savaşı 15 → 30 kare/sn (Azahar, 64 MB) | `TileSide`, `square_side`, testler `@tile_side`, `@still_picture` |
| Dönmüş resmi CPU'da çizerken kenar denetimini satırın içinde yapmamak; `getColorBoundsRect`'i satır satır aramak; ölçeklenen harfi tam sayıyla adımlamak | Tuttu, pikseller aynı | testler `@draw_turned`, `@colour_bounds`, `@font_small` |
| Toplayıcının, resim nesnesinde yalnız işaretçi olan alanlara bakması | Tuttu: Battle Panic'te duraklama 105–170 → 32–68 ms (Azahar) | `bitmapRefs`, `tools/tests/test_bitmap_refs.py` |
| `getObjectsUnderPoint`'in ağacı yukarıdan inmesi: kutusu noktayı içermeyen dalın içine bakılmaz | Tuttu | test `T_UnderPoint` |
| Eğrinin parça sayısını bükümünden bulmak (24 Aralık, PR 334); yarı saydam çizginin kendi üstüne iki kat binmemesi (PR 325) | Alındı, hızı Azahar'da ayrıca ölçülmedi | `T_CurveSteps`, `@gfx_polygons` |
| Yaklaşık bulanıklık: geniş olanı küçültülmüş resimde yapmak, CPU'da ve ekran kartında (PR 333, 339) | Alınmadı: PR 303 bulanıklığı Flash Player 32'nin piksellerine getirdi, bunlar yine uzaklaştırır; kazancı ölçülmemişti | — |
| Toplayıcının yazma engelini ve süpürmesini hızlandırmak (PR 335, 336) | Alınmadı: kazanç küçük, 64 MB'ta seyrek kaybolan sayfalar bulunmadan toplayıcı değişmesin | sonra bakılabilir |
| Büyük maskeyi CPU'da parça parça kesmek; süzgeci şeritlerin içinde uygulamak | Tuttu: tek parça büyük katman istemez | testler `T_MaskPieces`, `T_BigShadow` |
| AIR'de kaydedilmiş 116 programla karşılaştırmak (PR 294) | Alındı, oyunların kullandığı 78'i: `threshold` maskesi, `noise`, `dropTarget`, sahnede olmayan şeklin ve kabın `hitTestPoint`'i, boş nesnenin genişliği, dönmüş yazının ölçüsü Flash Player 32'ye göre düzeltildi | `tools/as2c/tests/flash_traces`; testler `T_ThresholdMask`, `T_HitOffStage`, `T_SizeOfEmpty`, `T_TextTurnedSize`, `T_DropTarget` |
| Yumuşatılan, ölçekli çizimde aynı renkli koşuyu bir kez hesaplamak | Happy Wheels bölüm başı 11,0 → 8,7 sn (Azahar, 64 MB); bakılan nokta 351.685 → 81.038, resim aynı | `@smooth_same` |
| Aynı `perlinNoise`'u ikinci kez hesaplamamak | Happy Wheels menüsü 3,4 → 2,2 sn (Azahar) | `@noise_again` |
| Sahnenin yanında erken oynatılan tuval komutları | Yalnız yüzeylerin komutları oynatılır (`play_now`); tek başına Hack Slash Crawl'u yavaşlattı, `canvas_leaves` ile düzeldi | — |
| Filtre sınırından (163.840 piksel) büyük nesneyi bulanıklaştırmak: küçük resimde yapıp büyüterek çizmek; renk matrisini tam boyda uygulamak | Tuttu: önceden filtresiz çiziliyordu. The YuYu 400–800: Flash'tan fark %22 → %0,3 (PC). İnce bulanıklık (küçük resmin 4 pikselinden az) alınmaz | `T_BigBlur` |
| Zaman çizelgesinin kaldırdığı klibin, toplayıcı karar vermeden başa sarmaması (en çok 60 kare bekler) | Tuttu: Waterlollies'te ölü sahneler başa sarıp yeni parçacık sürüsü kuruyor, onların `Timer`'ı film boyunca her karede ≈45 ms yiyordu | `T_ClipLetGo` |
| Aynı klibin toplama istemesi (20 kareden sonra), 600 kare beklemesi | Yetmedi: Azahar'da sahne on toplamadan sonra da tutuluyordu (kimin tuttuğu bilinmiyor), yine başa sardı ve karede 67 ms'lik iki `Timer` bıraktı. |
| Kaldırılan klibin kendi kare betiği varsa sahneye dönmeden başa sarmaması | `T_ClipLetGo`. Betiği olmayan klip eskisi gibi toplamayı bekler. |
| Bildirilmemiş bir ada (`n = leafs[i]`) her karede kendi çocuğunu yazan sahnenin o adını bir toplama boyunca saymamak | Tuttu (`NativeWeak.globalAside`, `T_ClipLetGo`): sahneyi yalnız bu ad tutuyordu, Waterlollies yedi oynatışın ikisinde 25'ten 2 kareye düşüyordu; sonra altıda altı temiz, toplama 25 ms. Bir kez yazılıp bırakılan ada dokunulmaz. |
| Bitki sahnesini (Growth) ekrandan kalkınca toplatmak | Yapılmadı: filmin bildirilmemiş `n` değişkeni genel nesneye yazılıyor ve onu tutuyor; Flash'ta da öyle. |
| `enterFrame` dinleyen, sahneden ayrılmış ve kimsenin tutmadığı nesneyi listede zayıf tutmak | Tuttu: Waterlollies'in yükleme ekranındaki bitki film boyunca iki 720x576 resme çiziyordu; 64 MB'ta 6600. karede bellek bitiyordu. Sahneye hiç çıkmamış nesne yine tutulur. Sahneden ayrıldıktan sonra yeniden dinlemeye başlayan ve sahneye hiç çıkmamış bir kabın içindeki de zayıf tutulur | `T_FrameListenerOffStage` |
| Saklanan büyük filtre resminin ölçeğini her karede yeniden seçmek | Yanlış: bellek azalıp çoğalınca saklanan resim öbür ölçekle çiziliyordu (The Last of the Dashkin 2600, sahne yarım boy). Ölçek resimle saklanır | `@kept_filter` |
| Yer kalmayınca renkle paketli resmi açmadan ince karelere çevirmek | Tuttu (C testinde): Battle Panic 864. karede 1,9 MB'lık tek blok istiyordu | `@sheet_format` |
| Büyük resmin karolarını dönmüş çizerken kenarda soldurmamak | Tuttu: karoların arasından arkadaki renk çizgi olarak görünüyordu (yalnız CPU çizimi) | `@draw_pieces` |
| Yoğun resim yaprağını sayısıyla değil işiyle seçmek (`@sheet_busy`) | Tuttu: Waterlollies'te 57 → 38 ms [ölçüldü, Azahar 64 MB] |
| Tuvalleri piksel başına üç baytla, ekranları VRAM'in ikinci yarısının sonunda tutmak (`@surface_px`) | Tuttu: aynı sahnede %38 → %70 hız [ölçüldü, Azahar 64 MB] |
| Bulanıklık ağırlıklarının toplamını tam 255 yapmak (`@gfx_blur_weights`) | Tuttu: üst üste bulanıklaşan tuval gittikçe parlıyordu |
| Kopyanın yalnız değişen parçasını almak (`@copy_box`) ve büyük dokunun yalnız değişen 8x8 karolarını yazmak (`@tiles_touched`) | Tuttu: Waterlollies ilk 1860 kare %70 → %78 [ölçüldü, Azahar 64 MB] |
| Şerit şerit çizilen büyük resimde bulanık nesneyi bir kez, küçültülmüş olarak bulanıklaştırıp bütün şeritlerde kullanmak (`@blur_strips`) | Tuttu: Happy Wheels'ın bölüm kuran karesinde filtre ≈6000 → 1426 ms [ölçüldü, Azahar 64 MB]. Eski motor bu bulanıklıkları bellek yetmeyince sessizce atlıyordu, hızlı görünmesi bundandı |
| Sıkıştırılmış pikselleri tek tek yerine koşu koşu okumak (`Packed_read`) | Tek başına bir şey değiştirmedi (%78 → %78) ama profilde %31'den %5'e indi; kaldı |

## Kendi işimizin hızı

Hepsi ölçüldü; Relic of War (1396 dosya), başka oyun yazılmadıysa.

| Ne | Sonuç | Kayıt |
| --- | --- | --- |
| Hataları oyunu derlemeden bulmak: çevirici kendi yazdığı C'den ve tiplerden söyler, ayrı araç yok | Oyun başına 5–25 s; betik yükü sırası ölçülen sürelerle 0,54 uyumlu (15 oyun) | `tools/as2c/faults.py` |
| Çizim yükünü (filtre, maske, dış çizgi) SWF'den okumak | Yavaş oyunların kodda görünmeyen nedenini adıyla buldu (You Only Live Once, Happy Wheels, SM63); 128 zip'te 31 oyunda ağır çizim, 24'ünde her kare yenilenen filtre | `tools/as2c/fault_drawing.py` |
| Ortak başlık önceden derlenir; dosya yalnız okuduğu bir başlık değişince derlenir | PC baştan 78 → 28 s, değişiklik yokken 27 → 2,5 s | `port.py` `compile_changed`, `test_port_headers.py` |
| `gen`'in hızlandırılması | 47 → 23 s | — |
| Test havuzunun denetimleri aynı anda | 3–5 dk → ~60 s | `run_tests.py pool` |
| Motor testleri: testlerin kendi tamponları ve ASAN'ın tablosu her toplamada taranmaz, `as3gc.c` testte `/O2`, uzunlar önce, öbür denetimler yanda | Tam koşu ~9 dk 20 s → 3 dk 43 s [ölçüldü, 10 iş]; derleme yalnız 19 s, nesne önbelleği gereksiz | `@test_roots`, `out/test_times.json` |
| SWF zaman çizgisi süreçlere bölünür, değişmemişse hiç yapılmaz | Burrito Bison `assets` 239–281 → 28,8 s, değişiklik yokken 4,7 s; dosyalar aynı | `export_timeline.export_once` |

## Çevirici

| Ne | Sonuç | Kayıt |
| --- | --- | --- |
| `push_rect`'i yapısal yapmak | Üretilen C birebir çıkmadı (Level Up! 1 → 0); geri alındı | [MIMARI_HEDEFLER](../docs/MIMARI_HEDEFLER.md), "Adım C" |
| `bool_sites`'ı yapısal `conv` ile değiştirmek | 5 yerden 1'ini yakaladı; metin geçişi geri kondu | aynı |
| `conv`'un kaynak bilgisini koruması | T_NullAsLocal bozuldu; geri alındı | aynı |
| `x_Binary`'de metin / türsüz işlenen için geçici değişken | Metin zincirlerini, T_Date, T_DictKeys ve T_Globals'ı bozdu; yalnız sayılar için açık | plan, "the temporary in x_Binary" |
| `xml_first()` yardımcısı | Aranan desen üretilen C'de hiç yok; sayı değişmedi | aynı |
| ffdec gibi `coerce_s`'yi `String(x)` diye yazmak | Yanlış: `String(null)` "null" olur, Relic of War'un müziği hiç bulunmadı. Yalnız sayı ve Boolean için yazılır | test TestCoerceString |
| Yeni yapılan klibi ilk karesinin betiği çalışmadan ilerletmek | Yanlış: 1. karenin düğmesi betik onu ararken kalkmış oluyordu (Alter, ImmorTall, Relic of War). Klip, bekleyen betiği çalışana dek karesinde kalır | test T_SwfTimeline |
| Kütüphane sınıfının `private` üyesini oyuna göstermek | Yanlış: `clip.moving = true` bir işleve atama diye çevrildi (Every Day the Same Dream); oyun için o ad yoktur | test T_PrivateByName |
| Karıştırılmış SWF'nin hata ayıklama adlarını hep kullanmak | Yanlış: yerel değişken, gövdenin aradığı sınıfla aynı adı taşıyabiliyor (Battle Panic); o ad yerine `_locN_` | test DebugNamesTest |
| AVM1: bir derinlikte değiştirilen şekle eskisinin konumunu, rengini, filtresini, karışımını ve maskesini dönüştürücüde vermek | Tuttu: renk ve filtre düşüyordu; The YuYu en kötü kare %41,1 → %7,8 (PC). Çalışırken devralmak yetmez: ileri atlama aradaki yerleştirmeyi görmez | `ReplacedKeeps` |
| AVM1: derlenmiş `substring` ve metinlerde `>` | Yorumlayıcıdan farklıydı (bir harf kayık; metin sayı gibi): iki film "çalıntı kopya" ekranına düşüyordu | `@avm1_places` |
| Filmi Flash kaydıyla kare kare karşılaştırmak: komşu karede en benzerini aramak | Yetmedi: bir kez şaşınca toparlamıyor. Bütün filmin sırayı koruyan en iyi eşleşmesi tuttu: Prowlies ortanca %78,7 → %1,6 | `compare_pictures.py film`, `Follow` |
| Bilinmeyen adı her zaman `#1065` saymak | Yanlış: atanan ad genel nesnenin özelliği olur; `dynamic` sınıfta önce nesnenin kendi özelliğine bakılır (Demons vs Fairyland) | test T_UndefinedCall |
| `QUALITY_C`'nin iki önerisi (`media.c` ve `as3rt.h`) | Derlemeyi bozuyor; uygulama | `voices` ileri bildirimi ve `as3_null_error` bildirimi gerekli |

- Değişkende tutulan bir Class çağrılınca dönüştürür (`T_CallClassValue`); `arguments.callee` çağrılan işlevin kendisidir (`T_ArgumentsCallee`).
- `try` içinde `*` değerin Array ya da sınıf değişkenine konması konsolda da denetlenir (`T_CastInTry`).
- Türü bilinmeyen kaynakla `BitmapData.draw` (`T_DrawUntyped`) ve türsüz Point/Rectangle yöntemleri (`T_DynGeom`) çalışırken çözülür.
- Şekilde çizgiler kendi biçim katmanında kalır (`StateNewStyles`); hepsi en üste konunca beyaz yazılar siyah oluyordu (swfdraw testi).
- Port derinliği maskeli ya da süzgeçli nesneye `drawContent`'ten ulaşmaz: port.json "layers"a `DisplayObject_renderClipped` ve `DisplayObject_renderFiltered` da yazılır (Every Day).
- Dik ve düz dolu maske (ve `scrollRect`) katmansız çizilir, komutlara kırpma yazılır (`NativePicture_clipBegin`, `@mask_rect`): Every Day 289 ms → 1,5 ms. Maskenin saydamlığı Flash'taki gibi sayılmaz (ikisi de `cacheAsBitmap` değilse).
- Saydamlığı 0 olan çizgi, dolu dikdörtgeni işlemciye düşürmez (`Graphics.recordableOn`, `@mask_rect`).
- Maskeli nesnede önce maskeye bakılır, ekranda görünmeyen hemen bırakılır; hep sayıdan oluşan dizi değişmezi tek blok olur (`LIST_NUMS`): Icarus Needs 12,7 → 8,2 ms.
- Sınıfta olmayan ad hatırlanır (`FIND_NO_READ`, `FIND_NO_WRITE`): `klip.çocuk` okuması altı arama yerine bir arama; Icarus Needs 8,2 → 6,4 ms (Azahar).
- Dokunun boş kalan alt satırlarına bellek verilmez (`tex_init`); 64 MB'de, grafik belleğinin yarısı doluyken büyük dosya resimleri karelere bölünür (`SPARSE_TIGHT_BYTES`).
- Paletli resim dokuya 8x8 parça parça yazılır, tek renk parça bir kerede (`tiletexels.h`): Icarus'un geçişinde 100 → 17-25 ms (Azahar).
- `PortHooks_view` sahnenin parçasını gösterirken sahne 512'den genişse yalnız o parça çizilir (`view_beyond`). Bütün sahne video belleğine
  sığmayınca üst ekran duruyor, oyun ve hız sayıları sürüyordu; `azahar_farm.py` artık bu satırı hata sayar.
- 64 MB'de dosyadan gelen resmin dokusu, onu taşıyan en küçük biçimde yapılır (A8, LA8, RGB565, RGBA4; `TileTexels_kind`, `@tile_texels`): Lume'de
  doku belleği yetmediği için kaybolan oda ve harita geldi, bütün dokuları toplama takılması (400 ms) bitti (Azahar).
- Görünmeyen resmin pikselleri bırakılır, dokusu kalır (`Embed_rest`); kayıtlı çizim pikselleri geri istemez (`source->away`). İlk hali her
  çizimde dosyayı yeniden okuyordu: 5,5 s'lik kare, sonra bellek bitti (Azahar).
- Gömülü videonun çözücüsü tek parçada 389 KB ister; 64 MB'de sonradan bulunmuyor, video hiç yazmadan kayboluyordu (Lume'nin köyü ve kapanış
  filmi). Yer başta ayrılır, videodan videoya geçer, yoksa linear bellek; bulunamazsa yazılır (`@video`).
- Küçültülen sahnenin boyu yuvarlanır, yukarı tamamlanmaz (`shown_pixels`): 360,2 için 361. sütun sahnenin rengini ince çizgi yapıyordu.
- `azahar_farm.py --every N`: iki ekranın resmi N karede bir, hepsi `sheet_*.png`'de. Hız satırı kaybolan resmi göstermez, bu resimler gösterir.
- Yığında delik kalmayınca her boyda blok linear belleğe gider (`@gc_huge`). 64 KB alt sınırı varken SM63, orada 5 MB boşken 58 KB
  bulamayıp kapandı; öncesinde 100 kez 160 ms'lik boş toplama yaptı (kullanıcının 6572 karelik oynayışı, Azahar).
- Süzülemeyecek kadar büyük nesnenin gölgesi küçük boyda bir kez yapılır, keskin nesnenin altına çizilir (`T_BigShadow`).
- Şekil vuruşunda (`hitTestPoint(x, y, true)`) maskenin kestiği yer sayılmaz, maskenin kendisi de (`T_HitMasked`): SM63 Mario havada yüzüyordu.
  AS2 değişkenini kare kare görmek: PC programında `FLASH_WATCH=Course.Char.Water,Course.Char._y`.
- Kişinin oynayışı kendi kaydıyla çiftlikte oynar: `azahar_farm.py --script <plays/numara>/play.txt` yanındaki `.sol` dosyalarını da alır.
- Aynı adlı fontlardan ad en çok harfi olana gider (`fonts_by_name`); klasördeki ilk dosya alınınca harfler kutu çıkıyordu (8 oyun).
- Zaman çizelgesindeki bir ad, üyeye `names.json`'daki yeni adıyla bağlanır (`export_timeline.field_name`): Demons vs Fairyland'in START düğmesinin adı tek bir boşluktu.
- SWF'nin kendi fontu, kaynaklarda TTF kopyası (`<numara>_<ad>.ttf`) olsa da SWF'den yapılır (`from_the_swf`): kopyadan alınınca satırlar kısa, harfler düzleştirilmemiş çıkıyordu (20 oyun).
- Aynı kısa adlı sınıflar tam adla bulunur (`As3Class.package`): Doodle God'ın yüzden fazla resminin hepsi `png` adlı, hepsi uçak çiziyordu.
- Fare önce etkileşimli çocuklara, sonra şekillere sorulur (`mouseTargetAt`, Ruffle'ın `mouse_pick_avm2`'si): düğmenin üstündeki süs resmi tıklamayı almaz. ActionScript 1'de yalnız derinlik sayılır.
- Dolgu sürerken değişen çizgi biçimi dolguyu bölmez (`T_LineStyleInFill`).
- `for..in` sürerken silinen anahtar bir daha gelmez (`T_ForInRemoved`); Array'in sayı olmayan adları da gezilir (`T_ForArrayNames`).
- Bağlantılı düğme, kökün dışında yapılsa da kendi resimlerini bulur (`test_linked_button_outside_root`): Burrito Bison'ın NEW GAME'i.
- Ekran klavyesinin OK'i yazıyı koyar ve ENTER gönderir (`T_TextField`).
- `"3ds": {"clock": "frames"}`: `getTimer` her karede bir karelik ilerler; süreyi kendi ölçen oyun yavaş karede sıçramaz (Infectonator).

- `blendMode = "layer"` olan nesne, "erase" ya da "alpha" çocuğu varsa kendi resminde birleşir; yalnız kesilen bölge için yüzey ayrılır (`T_LayerErase`,
  `@layer_group`). Demons vs Fairyland'de kulenin menzili haritadan kesiliyor, siyah görünüyordu.
- `x += f()` önce `x`'i okur, sonra `f`'yi çağırır (`T_CompoundOrder`): `f` de `x`'i değiştiriyorsa sonuç Flash'takinden farklı çıkıyordu.
- Maske ya hep ya hiçtir (Flash Player 32'ye soruldu): dolgunun ve nesnenin saydamlığı, görünmez çocuk sayılmaz; çizgi kesmez; resim bütün kutusudur. Yalnız ikisi de `cacheAsBitmap` ise saydamlık sayılır (`T_MaskAllOrNothing`, `T_SwfHitCache`): You Only Live Once'ın zemini yoktu.
- AVM1: klibin ilk karesi, başlangıç nesnesinden ve `onClipEvent(load)`'dan önce yerleşir (`@avm1_init_size`): "boş nesneye verilen boy ölçeği 0 yapar" kuralıyla You Only Live Once'ın bölümü ekranın altında kalıyordu.
- Kayıt oynatılırken sesin yeri ve bitişi konsolda da oyunun saatinden gelir (`SoundBackend_byGameClock`, `@sound_clock`): müziği bitince rastgele sayı çeken ImmorTall her koşumda başka yola gidiyordu.
- Kapanışın kullandığı `catch` değişkeni ve iç işlevler toplayıcıya haber verilerek yazılır (`T_ScanLang`): genç `Error` nesnesi kayboluyordu.
- Filtrenin boyadığı yer çocukların filtrelerini de sayar (`T_FilterReach`); boyayacak yeri olmayan ay ve güneş ışığı kesik çıkıyordu.
- AS2 ve AS3 filmlerinin filtreleri aynı yoldan okunur (`filter_list`) ve kurulur (`SwfFilter`). Ayrıyken AS2'de renk geçişli parlama ve eğim ile
  evrişim hiç yoktu, eğimin türü düşüyordu (littleFoot'un gece tepesi simsiyahtı).
- Renk geçişli parlama/eğim ile dış, tam ve oyuk eğim C'de (`FilterNative_gradient`), Flash 32'nin verdiği piksellere göre: AS3'teki eskisi hem
  yavaştı hem iç parlamanın renklerini ters, dış eğimin ışığını yanlış yana koyuyordu (littleFoot'un tepesi 1 → 10–19 kare/sn).
- Doku, ekranda göründüğünden ince tutulmaz: yarım yetmezse çeyrek (`TileTexels_folds`). Yer kalmayınca son karede çizilenlerden en SON çizilen gider
  (`TileTexels_goesFirst`); en eskisi gidince her kare hepsi baştan yapılıyordu (ikisi birlikte Prowlies %85 → %89, 5580–5940 arası 5 kare/sn → tam hız).
- GPU'da yer bulamayan maske sonraki karede yeniden denenir, olmazsa aralık ikiye katlanır (en çok 120 kare); kullanılmayan maske katmanları yer açmak
  için bırakılır. Her seferinde 120 kare beklemek Prowlies'de kare başına 80–100 ms işlemci çizimiydi (kazanç ÖLÇÜLMEDİ).
- Düz dikdörtgen maske şeklinden bilinir (`box_of`), resminin piksellerinden değil: kameraya göre büyütülen çerçevenin çizgi köşesi yuvarlak
  çıkınca maske katmanlarla kesildi (Prowlies 30 → 2 kare/sn).
- Film karşılaştırması her filmde Flash'ın atladığı kareleri izler (`follow`): bir karelik kayma Waterlollies'te %93 fark gösteriyordu.
- Filtrelenemeyecek kadar büyük nesne: filtrenin eklediği şey küçük resimde bir kez yapılır; altına, üstüne ya da ("knockout") nesnenin yerine çizilir
  (`T_BigShadow`). littleFoot'un gece tepesi simsiyahtı. Bulanıklık yarı boyda 3'ten başlar, küçük resim tam pikselden başlar (`T_BigBlur`).
- Filtre önbelleğinin anahtarı filtrenin bütün ayarlarını söyler; söylemeyen filtre saklanmaz (`BitmapFilter.filterKey` NaN, `T_BigShadow`).
- Kamera klibi (`_parent`i kendisine göre büyüten görünmez klip) varken resimler onun yaklaştığı kadar büyük yapılır (`test_a_camera_clip_makes_the_others_larger`).
- SWF'nin harfsiz fontu yalnız bir addır: `_sans`, `_serif`, `_typewriter` bilgisayarın Arial, Times, Courier'inden yapılır (`test_a_font_without_letters_is_the_systems`).
- Flash kaydının sahnesi filmden 16 satır yüksektir (`flash_frames.py`, sayaç çizgileri): sahne boyunu soran kamera klibi kayıtta 496/480 uzar ya da 8 satır
  aşağı iner; `compare_pictures.as_recorded` bunu bilir, bizim hatamız değildir. Sahnenin ilk karesi kayıtta kameradan önce çekilir (littleFoot 10500, Dashkin 2500).

## Hata değil, değiştirme

Ruffle ve ES3'e göre bilerek böyle:

- `Dictionary`'de `d[1]` ile `d["1"]` aynı kayıttır; Array üzerinde `for..in` anahtarı sayıdır.
- Global `match` boş eşleşmeleri de sayar; `"ab".split(/a*/)` ve `"".split(/.*/)` ES3 gibi davranır. Ruffle burada farklıdır.
- 24 Aralık'ta PR'ların tartışmalı davranışları Adobe'nin Flash Player 32'sine soruldu: `hitTestPoint(x, y, true)` tam piksele yuvarlar, sağ ve üst
  kenar içeride, sol ve alt dışarıdadır (`T_HitHoleEdge`); `new MovieClip()` `gotoAndStop`'tan sonra da 0. karededir; `copyColumnFrom` satır yazar
  (Flash'ın kendi hatası); `appendText` imleci sona alır; `Color.setRGB`'den sonra klip zaman çizelgesinin yerlerini de izlemez (`@avm1_by_script`);
  `defaultObjectEncoding` 3'tür; `getStackTrace()` eski SWF'lerde null'dur (bu yüzden PR 319 ve 322 alınmadı).
- `RegExp`'in `\d \w \s`, açgözlü ve tembel tekrar, `$1 $& $$`, `i` katlaması (tam Unicode) `T_RegExp` ile sınandı.
- Konsolda saat dilimi yoktur: yerel saat UTC'dir (`Date.as`).
- 120 FPS isteyen oyun ekran turu başına bir kare çalışır; Flixel'in geçen süresi oyun hızını korur.
- Klip, kendi kare betiği içinde `goto` ile gönderilirse betik bitince gider ve durumunu `goto` belirler; arkasından gelen `stop()` / `play()`
  sayılmaz, o ana dek betik eski kareyi görür (`T_FrameScriptGoto`). Adobe'nin Flash Player 32'sinde denendi. Demons vs Fairyland'in perdesi
  açılmıyordu. Gerçek oynatıcı: `C:/Flashpoint/FPSoftware/Flash/flashplayer_32_sa.exe`; küçük bir SWF yapıp penceresine bakmak tahminden kısa sürer.
- Sitenin kendi SWF'si (`http://...swf`) port.json "movies" ile verilebilir (`T_LoaderSiteMovie`): Armor Games'in `AGI.swf`'si, Flashpoint paketlerinde var.
- Aynı adlı font oyunun birkaç SWF'sinde varsa en çok harfi olan alınır, ölçüler birleşir (`test_font_lines`): önyükleyicinin 8 harfli fontu oyununkinin yerine geçiyordu.
- `FF D9 FF D8` ile başlayan eski JPEG'i bütün araçlar açar (`fix_jpeg`, tools/avm1/swf.py, `test_jpeg_erroneous_header`): swfdraw açamıyor, o resimle boyalı bütün şekiller sessizce düşüyordu (Bitey of Brackenwood'un zeminleri).
- Resim yapılırken bellek yetmezse o resim tek başına yeniden yapılır (`test_no_memory_is_not_left_out`); çizilemeyecek kadar büyük olan küçültülür (`drawable`).
- Zaman çizelgesinin maske katmanı clipDepth'e kadar bütün nesneleri keser, `mask` özelliği yalnız birini (`T_LayerMask`).
- Filmler gerçek Flash Player'la kare kare karşılaştırılır: `tools/pictures/flash_frames.py`, sonra `compare_pictures.py film`. Oyuncu HTTP isteği göndermiyor, pencere okunuyor; pencere görünmez. Tıklama iletileri tek seferde gönderilmezse Flash gerçek fareye bakıp unutuyor.
- `as3export`: `convertb; dup; convertb; iftrue` de `a || b`'dir (`test_or_of_calls_made_boolean_first`); süzgecin düğümü geri okunmuşsa da `x.(koşul)` yazılır.
- `as3export`: `else { if (c) { return; } kalan; }` ayraçlarını yitirmez (`test_the_rest_stays_in_the_else`). `else if` diye yazılınca kalan satır iki yolda da çalışıyordu: Demons vs Fairyland savaşı açmıyordu; on üç oyunun sınıfları yenilendi.
- `getQualifiedClassName` her sınıfta `paket::Ad` verir, `describeType(x).@name` / `@base` de var (`T_QualifiedName`).
- `Point` / `Rectangle` / `ColorTransform` türeten sınıfın nesnesi bu türde bir parametreye, değişkene ya da Flash işlevine verilince içindeki yapı verilir (`T_PointSubclass`). Nesnenin başı veriliyordu: Demons vs Fairyland'in düşmanları yoldan çıkıyordu.
