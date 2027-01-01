# Açık işler

Yalnız açık olanlar; biten satır silinir. Yeni bir fikirden önce: [DENENENLER.md](DENENENLER.md).
**[çalıştırıldı]** 19 Aralık 2026'da küçük bir sınamayla görüldü, **[kodda]** kod okunarak görüldü, **[eski]** 8–13 Aralık
kaydı, yeniden bakılmadı.

Kural: oyunların kendi kodu (çevrilen Flixel dahil) değiştirilmez; düzeltme motorda ya da çeviricide, her oyun için yapılır.

## 1. Çöktürenler ve konsolda açılmayanlar

| İş | Bilinen |
| --- | --- |
| **Fear Less!, FlxTeroids: LINEAR MEMORY FULL** (64 MB) | Koşum başına 8 kez (1 ve 4 MB'lık doku); oyun sürüyor, o doku çizilmiyor. FlxTeroids'in üç döndürülmüş sayfası 3,6'şar MB. |
| **`reflect.c` derlenmeyen C üretebiliyor** | Ada göre çağrılan bir işlevin varsayılan değeri geçici değişken isterse (`f(x:int = S + int(g()))`) `_t1` bildirilmiyor [çalıştırıldı]. Bugünkü oyunlarda yok. |

## 2. Bellek ve hız

| İş | Bilinen |
| --- | --- |
| Küçük blokların 8 baytlık başlığı | 3–5 MB [tahmin]; toplayıcının çekirdeği değişir. |
| Kingdom gerçek konsolda 30 fps | Karesi ~16,5 ms'ydi; motor kazançlarından sonra ölçülmedi. Önce gerçek 3DS kaydı gerekir. |
| Snailiad dünya kurulumu (kare 2833) | Azahar'da 10,0 s [eski]. Kalan: mini haritada ada göre arama (türsüz dizi), 954.512 sayılık CSV. Yön: çevirici dizinin eleman türünü çıkarsın. |
| SM63 bölümde kare işi 17–21 ms | Azahar, 3D açık: 32/32 fps, ama 8 ms hedefinin üstünde. 23 Aralık sürümünden ~1 ms uzun (15,5 → 16,4; hız %91 → %96), tek nedeni yok. Dağınık: betik ~15,6 ms (en büyük tek işlev %6). Tek seferlik uzun kareler: dosya menüsü 0,9 s, bölüm girişi 0,43 + 0,32 s, 870. karedeki ilk CPU filtresi 0,33 s. |
| Bloons'un ortalama kare işi 25 Aralık sürümünden ~1,3 ms uzun | 4,6 → 5,9 ms, AS1/2 yazıcısından önceki aynı motorla (Azahar, 64 MB, iki koşu). Nedeni bilinmiyor |
| Alter, Hack Slash Crawl, Happy Wheels: kalan yavaşlık | Azahar, 64 MB. Alter: %83, sokağın sonunda kare işi 47 ms (bütçe 41,7), düz dağılmış: adla alan okuma, zaman çizgisi okuma; bölüm açılışı 4,4 sn. Hack Slash Crawl: yalnız karakter seçme ekranı 57 ms (resim ve yazılar her karede yeniden). Happy Wheels: bölüm kurulumu 8,7 sn (zemin tek dev resme çizilir: 7052 çizim, 16,7 milyon nokta), menü bulutları 2,2 sn. |
| Hack Slash Crawl'da kare işi ~29 ms | Azahar, 64 MB: dövüşte ~18 ms oyun + ~11 ms ekran kartı, hız %84; bölüm başında 400–440. kareler ~290 ms. |
| Tuvale yazarken bütün tuval okunup yükleniyor | `canvas_write`: yalnız değişen kutu yetmeli; ~9 ms [tahmin]. |
| Lume'da bulmaca ilk açılırken duraksama | 0,75–0,9 s, neredeyse hepsi 40–70 resim dosyasının açılması; anahtar bulmacası 1,8 s, 1,2 s'si işlemcide maskeli ve süzgeçli resim (Azahar, 64 MB). |
| Big Pixel Racing başlığı ~6,5 fps, rakipli yarış 18–20 fps | Azahar, 64 MB; boş yolda 27 fps. Rakiplerle betik ~17 ms, ekran kartı ~17 ms; yarışın ilk saniyelerinde bellek yetmediği için bazı resimler çizilmiyor. |
| Snailiad kare 4369 | 607 ms, oyunun kendi kodunda [eski]. |
| Toplayıcının işaretlemesi sürerken düşen kareler | Snailiad ortalama 57, o sırada 46–51 fps [eski]. Nedeni ayrılmadı: bariyer mi, adım mı. |
| Fear Less! tek kare 130 ms | Azahar'da 600–659. kareler, PC'de 1,33 ms [eski]. Kaynağı bulunmadı. |
| Away3D Sponza ve AWD animasyonu: `enterFrame` 25–27 ms | Stage3D ajanının ölçümü; yük betikte ve sahne grafiğinde, ekran kartında değil. İşlev düzeyinde profil çıkarılmadı. |
| Away3D, 64 MB'ta (Azahar) belleği yetmeyen demolar: Globe, Onkba AWD, Monster Head, Perelith Knight, Realtime EnvMap açılışta; Sponza ~180., Polar Bear ~120. karede | 30–31 Aralık 2026 uzun kayıtları. Gerçek New 3DS'te (Dev Loop, ~80 MB boş) yalnız Onkba düştü (~240. kare) |
| Away3D, gerçek New 3DS'te yavaş olanlar: Perelith Knight %18, Monster Head %28, Realtime EnvMap %39, Sponza %45, Shallow Water %48, Planar Reflections %52 (Azahar'da %100), Mouse Interaction %72 | Aynı kayıtlar; Mouse Interaction'ın son karesi konsolda ve Azahar'da siyah: kamera mı döndü, resim mi yok, bakılmadı |
| Oyuncuyu her karede dinleyen oyunlar kuyruktan yararlanmaz | Kuyruk yalnız filmde ve programın hiçbir girişi fark edemeyeceği karelerde açılır. Ara sahne bile dinleyici bıraktıysa kapalı kalır; `FLASH_HEARS=1` (PC) hangi dinleyicinin tuttuğunu yazar. |
| Kuyruğun paketi boyanmış sahnede büyük | Kare başına ~250 KB, 10 MB'a ~30–40 kare. Yön: bir önceki resme bakan kodlayıcı; aynı karelerde boyut ve süre ölçülmeli. |
| Önceden okunan büyük resme tek parça yer yok | İşçi 200–350 KB bulamayınca (`unpack: no_room`) resim sıkışık kalır, gösterilirken oyunun iş parçacığında açılır (14–27 ms). Yarı boy kopyası olan resimde görülmüyor. Yön: işçiye ayrılmış yer |
| İç parlama ve iç gölge, çerçevesini tam dolduran nesnenin kenarında yok | GPU yolunda süzgeç katmanı tam nesne kadar; dışarıda boş piksel olmadığı için kenar parlamıyor (`GlowFilter.padX`: iç süzgeçte 0). Düz dikdörtgenle görüldü (`@glow_shown`, tür 3), Flash ile karşılaştırılmadı |
| Sahne kurulumu, oyunun kendi kodu | Dosya payı gitti (`flash/foresee.h`), kalan kod: LevelUp 1016 ~1,8 s, Anodyne 11 ~630 ms (174 ses nesnesi, 4,5 MB), Snailiad 163/713 300–390 ms (Azahar, %100 hız). Yön: PC örnekleyicisiyle hangi işlevler |
| SM63 410: 124 dosya hâlâ sahnede okunuyor, 193 ms | 3 MB boş bellek; önceden okunana yer kalmıyor [ölçüldü, Azahar] |
| Bitey ve Waterlollies: PC ile konsol resmi bir piksel kayık | Bütün resim kayık: Bitey'de (1,1), Waterlollies'te yalnız yatay [ölçüldü, Azahar]. Kuyrukla ve kuyruksuz aynı. Nedeni bilinmiyor. |
| citro3d'nin hedef değişiminde önbellek boşaltması | Snailiad profilinde ~%7 [eski]; kaynağı olmadan değiştirilmez. |

Oyunların kendi maliyeti (değiştirilmez, genel hızlanma düşürür): Snailiad karede 20 çarpışma ağacı kurar; Kingdom karede
18 çarpışma çağrısı ve tam ekran renk filtresi yapar; Anodyne her karede `sortables`'ı sıralar ve tam ekran efekt uygular; MODE
menüde 650 parçacık ayırır.

- **Vektörden önceden çizilen çok renkli resimler sıkıştırılmıyor.** Battle Panic'te 12.622 resim, 219 MB; paletli paketleme (≤256 renk) toplamı ancak ~%80'e indirir, 4096 pikselden küçüklere de hiç bakılmaz. zlib düzey 1 aynı pikselleri %14–29'a indiriyor (PC'de ölçüldü). Yapılacak: hızlı açılan bir LZ paketi; bellek azken beklemeden paketleme; önce Azahar'da açma süresi.
- **Sayfa yığını gerçek 3DS'te denenmedi** (`platform/common/pages.h`): çekirdeğin bellek bloğu sınırı ve sistem çağrısının süresi bilinmiyor; program kapanırken belleğin geri konması da (`Pages_end`).
- **Battle Panic'te kalan süre** (Azahar, 64 MB, 2027-01-01): oyunun İLK açılışı hâlâ yavaş (ilk yükleme ~100 s): resimlerin sınırları o sırada öğrenilip `bounds.bin`'e yazılıyor; sonraki açılışlarda 12–13 s. Böyle kalacak (kullanıcı, 2027-01-01): dosya oyunla birlikte verilmez. Her açılışta kalan uzun kareler: savaşa giriş (714) 5,6–6,1 s, ikinci bölüm (4424) 3,6–4,1 s; yarısı toplama ve oyunun kendi kodu. 512x512'den büyük resim, yazı ve gradyan süzgeci tarif olmuyor.
- **Battle Panic'in çizim süresi: nedeni ölçülecek** (ertelendi, kullanıcı, 2027-01-02; önce yeni oyunlar çevrilecek). Uzun duraklamalar kısaldı ama oynanış boyunca hız %75–78'de kaldı.
  - Bilinen [ölçüldü, Azahar, 64 MB, bütün kayıt]: yavaş karelerin 417–471 s'sinin 183–221 s'si `gpu play`. 200 ms'den kısa 4.948 yavaş karede ortalama 44 ms; bunun 20 ms'si `gpu play`, karede ~171 komut ve ~111 KB doku yüklemesi.
  - Bilinmeyen: bu 20 ms'nin komut hazırlama mı, doku yükleme mi, ekran kartını bekleme mi olduğu; kalan 24 ms'nin ne kadarının oyunun kendi kodu olduğu.
  - Yapılacak: savaş içinden bir aralıkta (yükleme değil; ör. 8500–8600. kareler) `gpu play`'i komut türüne göre ayır: [kare izi](../docs/FRAME_TRACE.md) ve `tools/azahar/azahar_profile.py --frames`. Azahar ekran kartının süresini göstermez: konsol için `PORT_GPU_COST` ile bir koşu. Ölçüm tek başına ve en az iki koşu.
- **Ölü klibi yığındaki eski bir kelime yaşatabiliyor** (Hack Slash Crawl, 204. kare): sahne dışındaki klip birkaç kare fazla oynayıp bir `Math.random` istiyor, kaydın rastgele akışı kayıyor (51 denetimin 47'si). Flash'ta da ölü klip toplanana dek oynar; ama kayıtlar derlemeden derlemeye ayrılıyor. Yapılacak: kare arasındaki toplamada yığını taramamak ya da temizlemek. Kim tutuyor: `as3_gc_root_path`.
- **Hack Slash Crawl'da karakterin ayağında siyah leke** (2000. ve 2400. kare, Azahar; 1 Ocak'ın eski derlemesinde de var): Flash'ta da böyle mi, bakılmadı.
- **Bütün animasyon karelerini tek olayda resme çeviren oyun, bellek doluyken uzun donuyor.** Battle Panic savaşa girerken 21,9 s (kare 864, 272 MB resim, 64 MB, Azahar, 2026-12-25); profil dağınık: sıkıştırma/açma ~%22, dosya ~%14, çizim ve bulanıklık ~%15, toplama ~%9. Toplamaları seyreltmek tek başına yetmez: PC'de (AS3_HEAP_KB=50000) 135 toplamanın yalnız 34'ü az buldu. Yapılacak: aynı resmin karede kaç kez boşaltılıp geri okunduğunu say; biten resmi yapılır yapılmaz sıkıştırmayı dene. FLASH_GC_LOG=1 artık kare içindeki her toplamayı da yazar. 2027-01-01 sayımı (PC, 1000 kare): 9.950 resim, 202,5 MB piksel; hepsi çiz + sınırını ölç + kes kalıbı; dosyadan gelen kaynakları 28 MB, 5.687'si iki çizim. Oyun ayrıca 800x600'lük yedi tuvalini (13 MB) piksel olarak tutuyor.
- **Sahnesi ekrandan büyük oyunlarda doku ve tuval yükü** (720x480 sahne ekranda 360x240). Waterlollies profili: 1790–1850'de zamanın yarısından çoğu resim açma, küçültme ve dokuya yazma; 3000'de dört 720x480 tuval 4,6 MB doku tutuyor, 600 karede 175 kez video belleği bulunamadı (Azahar, 64 MB) [ölçüldü]. Denenecek sıra: (2) sahne ≤ 0,5 gösterilirken programın okumadığı tuvali yarım çözünürlükte tutmak; (3) `SCREEN_AREA` sınırını (256x256) düşürmek, önce Flash'la karşılaştırarak; (4) sonraki sahnenin dokularını boş zamanda hazırlamak. Kazançlar ÖLÇÜLMEDİ.

## 3. Flash'tan farklı davrananlar

Hepsi [çalıştırıldı], ayrıca işaretli olanlar dışında. Bugünkü oyunlarda görünen bir soruna bağlanmadı.

| Yer | Fark |
| --- | --- |
| `BitmapData.scroll`, aynı karede gösterilmiş ve üstüne çizilmiş GPU yüzeyinde | Önceki gösterim kaymış resmi alabiliyor (rastgele sıralarda seyrek, oranı ölçülmedi); kare ortasında yüzey okunamıyor. `@draw_orders` kaydırmayı bu yüzden denemiyor. |
| Aynı karede gösterilen, sonra üstüne çizilen, sonra okunan GPU yüzeyi | Okuyan, çizimden önceki resmi alıyor; bir kez, sonra o bitmap işlemcide kalır (`Gpu_readsLost`; 100.000 rastgele sırada 2) [çalıştırıldı]. |
| Saydam GPU yüzeyine renk kaydırması (ColorTransform offset) | Konsolda alfa ile çarpılmıyor [kodda]; PC oynatıcısı doğru hesaplıyor. |
| SM63 yükleme ekranı | Sayaç Flash'ta kalın, bizde ince. |
| `RegExp` | Desen içindeki `(?i)` bayrağı desteklenmiyor. (`split(/(\d)/, 2)` Flash'ta da böyle.) |
| `Date` | `new Date(null)` şimdiyi veriyor (0 olmalı). `new Date(2000, NaN)` geçerli çıkıyor. Geçersiz tarihte `getTimezoneOffset()` 0. `2000-13-45T99:00` kabul ediliyor. |
| `XML` | `XML.ignoreWhitespace` gibi ayarlar yok. `x.b[0] = "9"` ağacı değiştirmiyor. Çok öğeli liste XML'e sessizce çevriliyor. `contains`, `insertChildAfter`, `replace`, `descendants` yok ya da işe yaramıyor. |
| `TextField` | `textColor` sonraki `text` atamasında siliniyor. `setTextFormat` aralık dışında hata vermiyor. `scrollH` sınırlanmıyor. `htmlText` okununca düz metin. `&#65;` gibi karakterler çözülmüyor. `replaceText(3, 1)` metni çoğaltıyor. `selectedText`, `getCharBoundaries` yok. Kalın, eğik ve altı çizili yazı düz çiziliyor [kodda]. |
| `JSON.parse` | Metin içinde ham satır sonunu kabul ediyor. |
| `DisplayObject.width` | Negatif değer kabul ediliyor (Flash yok sayar). |
| `stage.focus` | Atama odak olaylarını göndermiyor [kodda: düz bir alan]. |
| `TextBlock.createTextLine` | Kalan metnin tamamı tek satıra [kodda]. |
| `EventDispatcher` | Dinleyici tablosu `Object`: `toString` adlı bir olay çakışabilir [eski]. |
| `SoundMixer.computeSpectrum` | Hep sıfır; [tasarım](plans/AUDIO_SPECTRUM.md) hazır. |

**Eksik API.** Güncel liste `tools/api_registry/flash_api.json` (290 var, 59 kısmi, 7 yok); oyun başına
`tools/api_report.py`. Ayrıca `BitmapData`:
`pixelDissolve` [kodda: flash.h'de yok]. 128 HoF oyununda sorulan, motorda olmayan adlar [çalıştırıldı,
`tools/as2c/faults.py --table`]: `TextField.getXMLText`, `XML.settings`, `MouseEvent.movementX/Y` (Globe Demo). Çevirici: aynı adlı iki özel namespace [eski].

- `any.draw(...)`: türü bilinmeyen bir BitmapData'nın `draw`'ı ada göre çağrılınca bulunmuyor (`bitmapDataMethods`).
- Çevirici: `<>a<b/></>` iki değil bir öğe sayılıyor; `ñ` gibi harfli adlar, `ad::["x"]`, `(ifade)::ad`, `*::ad`, `.(@ad::x == y)`, `.(@["x"])` ve `[Ad(a=B.C)]` ayrıştırmayı durduruyor [çalıştırıldı].
- AVM1: `loadBitmap` (yalnız ödül simgeleri) yok; 127 oyunun 4'ü adını anıyor.
- AVM1: `Selection.setFocus` ve `getFocus` bir şey yapmıyor (263 filmin 39'u `setFocus`'u anıyor); odak verilirse düğmelerin harfleri alana yazılır, önce o düşünülmeli. `onScroller`, `onMouseWheel`, `__resolve` de yok.
- Death in Sakkara: bütün bölümlerin panelleri PC'de açıldı (oyunun kendi nextCell'iyle atlanarak, baştan sona oynanarak değil); kasa ve yıldız haritası sonuna kadar, kovalamaca, tünel ve konuşma kısmen oynandı (PC ve Azahar 64 MB). Kalan: kovalamacanın ve tünelin sonu; yıldız haritası açılırken tek karede 2,5 s donma, kovalamaca açılırken 0,8 s (Azahar).
- `ImportAssets` ile başka SWF'ten alınan sprite'lar bağlanmıyor (yalnız yazı tipleri): Gateway'in `r*.swf` odaları `shared_assets.swf`'ten, Bubble Struggle igrica.swf'ten alıyor [SWF'lerden okundu].
- AS2 `XMLNode.prototype` yok: oyunun oraya eklediği işlevler kaybolur (`TextField` ve `Button`da vardı, `@avm1_text_class`) [koddan okundu].
- AVM1: `tabEnabled`, `tabIndex` ve `trackAsMenu` okunmuyor [koddan okundu].
- `Sprite.hitArea`: etkileşimli çocuklar farelerini korur sayıldı, Flash kaydı yok (`T_HitArea`).
- AVM1: `Object.watch` ile izlenen üyeyi `for (in)` ve `hasOwnProperty` görmüyor.
- `flash_traces` kayıtlarının gösterdiği, henüz yapılmayanlar: `transform.matrix3D` hep null, `local3DToGlobal`, `pointAt`; AMF0; `BitmapData.encode`;
  `SharedObject.size`; `Graphics.readGraphicsData`; süzgeç değerlerinin sınırları (blur 0–255, quality 0–15); `scrollRect`'in `width`'i değiştirmesi;
  `drawTriangles`'ta elenen üçgenin sınıra sayılması; eski XML'in hata kodları [çalıştırıldı].
- `getQualifiedClassName`: Matrix ve ColorTransform için "Object", Vector için "Array" diyor (değerin sınıfı saklanmıyor).

## 4. Araçlar

| Yer | Sorun |
| --- | --- |
| `port_layers._params` | Dizi, işlev işaretçisi ve adsız `int` parametrede yanlış ad çıkarıyor, sarmalayıcı derlenmez [çalıştırıldı]. |
| `port.py` veri dosyaları | Dosya yalnız adı üretilen C'de geçiyorsa kopyalanıyor (`f.name in code`): `gen` yapılmadan `assets` sessizce eksik kalır, kısa adlar yanlış eşleşir [kodda]. |
| `port.py module_songs` | Müzik çalar sınıfı `src` dışındaki bir kütüphanedeyse yanlış yolu arar [kodda]. |
| `port.py` açılışı | Bozuk `port.json` okunur bir hata yerine Python dökümü verir [kodda]. |
| `lang.py apply` | Yalnız sınıfları gezer: paket düzeyindeki metin çevrilemez [kodda]. |
| Yapı | `emit.py`, `port.py`, `gpu.c`, `as3rt.c` çok uzun; `BitmapData` yapısı çok iş görüyor; `DisplayObject`'te aynı matris hesabı dört kez [eski]. Bölünürken oyunların `port/` dosyaları bozulmamalı. |

## 5. Yazıldı, gerçek 3DS'te ya da kendi hata durumunda denenmedi

- HOME menüsü ve uyku sırasında ses; ses akışı tamponu hataları.
- Biten karelerin kuyruğu (`framelead.h`): gerçek New ve Old 3DS'te hiç çalıştırılmadı. Bakılacaklar: filmin hızı, sesle resmin birlikteliği (kulakla),
  HOME menüsü ve uykudan dönüş, 3D açıkken üç takımla hız. Old 3DS'te gösteren iş parçacığı oyunla aynı çekirdektedir, paketleme oyunun süresinden gider.
- İki oyun karesi arasına düşen tuş basışları; tuş eşlemesi değişirken bırakılan tuş.
- Doku ayrılamayınca ne olduğu; 3D'de sağ gözün güncel kareyi görmesi.
- Nursery'nin (genç nesne alanı) New ve Old 3DS'teki hızı; Old 3DS için daha küçüğü.
- 19 Aralık'taki 64 MB düzeltmeleri (resimden yalnız gereken parçayı açma).

8 Aralık incelemelerindeki "Düşük" bulgulara yeniden bakılmadı; gerekirse
`git show 9fc4ba8:audit/reports/CODE_REVIEW_AS3_2026-12-08.md` ve aynı klasördeki öteki raporlar.
