# Açık işler

27 Kasım 2026 temeli; **8 Aralık 2026'da koda karşı gözden geçirildi**: kapanan ve yanlış çıkan bulgular açık
listeden çıkarıldı. Kapananların ayrıntılı geçmişi
[flixel-3ds'teki eski audit kopyasında](../../flixel-3ds/audit/AUDIT_VERDICT.md) ve
[genel planda](../docs/AS2C_GENERAL_PLAN.md) durur.

Kural: oyunların kendi kodu (çevrilen Flixel dahil) değiştirilmez. Oyun koduna ait bir maliyet ancak
çevirici, runtime veya platformdaki genel bir değişiklikle azaltılabilir.

## 13 Aralık 2026 güncellemesi

- **AVM1 B2 bütün-gövde AOT tamamlandı (Faz 1):** `tools/as2c/emit_avm1_body.py` + `emit_avm1.py`, `as3/avm1.c` hızlı yardımcıları ve `FLASH_AVM1_PROF=1` / `FLASH_AVM1_INTERP=1` doğrulandı (`1238/1238` motor testi, `26 games, 0 failures` `all_games.py check build`, SM63 PC `2520.72 ms -> 509.32 ms`, Azahar 1. oda `9.15 -> 17.03 FPS`). Ayrıntılar [AVM1 AOT karar kaydında](plans/AVM1_AOT_2026-12-13.md).
- **Kapanan / eski referans temizliği:** `flixel/*.c` el portu dosyaları artık depoda yok; `PF-09` büyük ölçüde kapandı (`SPLIT_BUDGET`). `gpu.c blend(100)`, `flash.h getTimer`, `IOErrorEvent`, `AsyncErrorEvent.clone`, `SharedObject` alias ve küçük Python temizlikleri zaten kapatılmış durumda.
- **Doğrulanan tamamlanan hedefler (13 Aralık 2026 — Faz 2 & Faz 3):**
  - AVM1 Faz 2: etkin olmayan alt ağaçları `Avm1Clip_advance`'ta atlama, çarpışma matris önbelleği + `.mask` ön-üretimi, dinamik `Graphics` poligon `hitTestPoint`, AVM1 ses backend bağlama + SWF ADPCM/PCM `.wav`, eğme/karıştırma/`clipDepth` ve eksik AVM1 GC yazma bariyerleri tamamlandı (`10/10` `@avm1`/`@avm1_places` 5 GC modu, SM63 PC `1154/1154` 0-diff PNG, SM63 Azahar ses/görsel temiz).
  - Tüm oyunlar Faz 3: `AS3_GC_OBJ` kesin alan taraması (`As3GcRef` / `scan_obj`), `PF-14` (`3600` normal / `600` autotest+prof), `PF-12` (`emptyRun` geri çekilmesi) ve kısa ömürlü dizgi/`Point`/`Rectangle` nursery tahsisi (`as3_alloc_atomic_young`) uygulandı (`1258/1258` motor testi, SM63 PC `677.15 -> 534.92 ms`, `kingdom` Azahar `60.1 FPS`, `snailiad` `check`+`build` temiz).
- **Denendi / işe yaramadı / geri alındı (tekrarlama):**
  - `SwfClip` 4/16 koşum boyu ve 10+ kare bekleme (`docs/PORTING_GUIDE.md:967-969`), SM63 koşum 19–20 sabit/aşırı büyük sayfa bütçesi (`Codex/outputs/SM63.md:34-35`), Kingdom ilk-satır su örneklemesi ve GPU surface'i CPU'ya düşüren VRAM tahsis deneyi (`Codex/outputs/FlashPorter.md:57,61`), `C3D_FrameBegin`'i güncelleme öncesine alma (`docs/AS2C_GENERAL_PLAN.md:1229-1230`), linear heap'i 16 MB altına düşürme (`docs/AS2C_GENERAL_PLAN.md:870`), nursery ile heap parçalanmasını çözme (`docs/PORTING_GUIDE.md:760-761`), yan görünüm tek-görüntü derinlik haritaları (`docs/PORTING_GUIDE.md:590`), AS2C `push_rect`/`bool_sites`/`conv` kaynak koruma/`xml_first()`/`x_Binary` string-untyped geçici değişkeni (`docs/MIMARI_HEDEFLER.md:505-519`, `docs/AS2C_GENERAL_PLAN.md:514-516`) ve derlemeyi bozan `QUALITY_C` önerileri (`media.c:88`, `as3rt.h:450`). Ayrıntılar [PERFORMANS_BULGULARI](PERFORMANCE_FINDINGS.md) ve güncellenmiş `QUALITY_*` raporlarında.

## FlashGamesHub fikirlerinden aktarılanlar (9 Aralık 2026)

[Flash3DS](https://github.com/dodosiiii/FlashGamesHub-Data) (AVM1/AS2 yorumlayıcısı) incelendi; FlashPorter'a
uygun dört fikir aktarıldı. Plan: [plans/FLASHGAMESHUB_IDEAS_PLAN.md](plans/FLASHGAMESHUB_IDEAS_PLAN.md).

- **Kontrol raporu:** `python tools/port.py --game ../<name> controls` oyunun kaynaklarındaki
  `Key.isDown`, `FlxG.keys`, tuş sabitleri (JUMP_KEY = DEFAULT_JUMP_KEY = "Z" gibi), fare olayları ve
  görünen metinlerden 3DS tuş eşlemesi önerir (`build/controls.json`; `--apply` port.json'a yazar,
  state satırları korunur). `tools/controls_report.py`; testler `tools/tests/test_controls_report.py`
  (`python -m unittest discover tools/tests`); 23 oyunda toplu mod hatasız çalıştı.
- **Uyarı sayımı:** `as3_warn` her metni yine bir kez yazar ama artık sayar; koşumun sonunda
  `as3_warn_report` sayıya göre sıralı özet yazar (PC: stderr; 3DS: runtime.log + stderr.txt).
- **Kapsam matrisi:** `tools/as2c/tests/coverage.py` ayrıştırıcının ürettiği her düğüm türünün bir testte
  görülüp görülmediğini ölçer ve kayıt defterindeki testi olmayan API'leri listeler. Kabul edilen
  boşluklar gerekçesiyle `tools/as2c/tests/coverage_allow.txt`'de (2026-12-10: boş; CONFIG:: düğümlerini artık T_Config sınıyor).
- **Yazı tipi karakter listesi:** `.font` biçim 2, glifleri sabit ASCII aralığı yerine oyunun gerçek
  metninden çıkan kod noktaları için üretir ve `flash/text.c` metni UTF-8 kod noktası olarak okur
  (é, ©, … gibi ASCII dışı karakterler eskiden hiç çizilmiyordu). Eski biçim 1 dosyalar okunmaya devam
  eder; test `T_TextChars`.

Doğrulama: as2c test paketi 1123/1128 (tek hata T_TextChars beklentisiydi; düzeltmeden sonra 8/8),
`python tools/all_games.py check`: **23 oyun, 0 hata** (9 Aralık 2026).

Açık kalan: `coverage.py` kayıt defterinde "implemented" olup hiç test listelenmemiş API sınıflarını
gösteriyor (sayı kayıtla değişir). CONFIG:: değer ve blokları çevrilir (`emit_config.py`), T_Config sınıyor.

## 8 Aralık 2026'da kapananlar

Kodda karşılığı bulunan ve artık açık iş olmayan maddeler (kayıt için):

- **PF-19 kayıt yazımı:** kayıtlar ayrı bir yazma iş parçacığında (`NativeFile_wake`: `as3/as3rt.h`,
  `platform/flash/main_3ds.c`, `host_main.c`).
- **PF-09 hedef değişimi:** her hedef değişimi komut listesini bitirmiyor; `restart_queue` yalnız tampon
  dolmak üzereyken çalışıyor.
- **`getPixel32` bekleyen tint:** piksel okunmadan önce tint uygulanıyor (`flash/flash.c`).
- **`Loader` genişlik/yükseklik ve eksik dosya:** atanıyor; eksik dosya `IOErrorEvent #2035`
  (`tools/as2c/lib/flash/display/Loader.as`).
- **`URLLoader.close`:** uygulandı.
- **AMF okuma derinlik sınırı:** `AMF_MAX_DEPTH 200` (`as3/bytes.c`).
- **`gpuSparse` yorumu:** kod tutarlıydı; `flash/flash.h` yorumu düzeltildi.
- **A-01 `class_extra` sınırı:** sabit 128 sınırı kaldırıldı; tablo gerektikçe büyüyor (GC kökü artık tablo işaretçisi).
  200 sınıfla ve iki koleksiyonla test edildi (`@class_extra`).
- **A-02 XML derinliği:** `XML_MAX_DEPTH 256` eklendi; 100.000 iç içe öğe artık yığını taşırmıyor (`@xml_deep`).
- **`as2c --only`:** yalnız yazılan `.c` dosyalarını filtrelemek yerine seçilen sınıflar ve ulaştıkları her şey çevriliyor (tıpkı `--roots` gibi); çıktı derlenip bağlanıyor ve çalışıyor (`only` testi).
- **`Gpu_draw` döndürülmüş matriste kırpma:** `GpuCmd` artık kırpma dikdörtgeni taşıyor (`clipped`, `clipX/Y/W/H`); PC oynatıcısı ve 3DS oynatıcısı (`C3D_SetScissor`) uyguluyor; `@gfx_turned_clip` CPU referansıyla piksel piksel karşılaştırıyor.
- **`field_write` sınıf kontrolü:** struct/pointer alanlarına yazarken alanın AS3 tipi denetleniyor; yanlış tipte Flash gibi `TypeError #1034`. `As3FieldInfo.as3type` reflect tablosundan geliyor; test `T_FieldWrite`.
- **RegExp köşeleri:** `[]` boş sınıf, sınıf içinde `[\b]` = backspace, `\s` tüm Unicode Zs aralıkları, `\cA` kontrol karakteri (`\c` harfsizken ters bölü + c), eksik haneli `\x`/`\u` kimlik kaçışları, `\012` octal kaçışı, `i` bayrağında tam BMP basit katlaması (Latin-1, Latin Extended-A, Yunan, Kiril...; `FOLD` tablosu `unicodedata`dan üretildi); ayrıca `exec` sonucunda `index`/`input` (RF-38) ve String desenli `replace`'te `/.../` sezgisinin kaldırılması (RF-39) (`tools/as2c/lib/RegExp.as`, `as3/as3rt.c`); test `T_RegExp`. RegExp'in her oyuna bağlanması ve son RegExp değişiklikleri 23 oyunda `all_games.py check` ile doğrulandı (8 Aralık: 23 oyun, 0 hata).
- **String desenleri:** `match`/`search` artık String desenini de `RegExp.as` motoruna çeviriyor (RF-07), eşleşme yoksa `null` dönüyor (RF-05) ve `replace` düz metin desende fonksiyon replacement'ını çağırıyor (RF-06). `RegExp` her oyuna bağlanıyor; `split` Flash gibi literal kalıyor. Test `T_RegExp`.
- **`trace(null Array)`:** `List_toString(NULL)` artık Flash gibi `"null"` (`as3/as3rt.c`); `T_RegExp` ilk satırı.
- **URLStream ikili okuma:** dosya artık `NativeFile.readBytes` ile ikili `ByteArray` olarak okunuyor (NUL baytı ve UTF-8 olmayan baytlar korunur); C senaryosu `@file_bytes`.
- **ApplicationDomain.getQualifiedDefinitionNames:** sınıf ve arayüz adlarını C tablolarından döndürüyor (`NativeClasses.names`, `as3/as3rt.c`); test `T_ApplicationDomain`.
- **Bitmap dolgusu `repeat=false`:** raster artık repeat bilgisini okuyor; bitmap dışında kalan pikseller şeffaf (`flash/raster.c`); test `T_BitmapFill`.
- **`displayAsPassword` çizimi:** zaten uygulanmıştı (eski bulgu yanlıştı); maskelemenin uzunluğa bağlı olduğu `T_TextField` ile doğrulandı.
- **`null` Array okuması:** `List_get(NULL)` artık `TypeError #1009` fırlatıyor (Flash gibi); `T_NullAsLocal`'a vaka eklendi.
- **Date metin metotları:** geçersiz tarihte `toDateString`/`toTimeString` de `"Invalid Date"` döndürüyor (`toString`/`toUTCString` gibi); `Date.parse` ISO 8601'i de okuyor (`YYYY-MM-DDThh:mm:ssZ`, `+hh:mm` dilimleri); `T_Date`'e vakalar eklendi.
- **String.toLowerCase/toUpperCase:** ASCII dışında BMP Unicode eşlemeleri (`as3/as3rt.c` üretilmiş aralık tabloları, UTF-8 kod çözme/kodlama); test `T_Strings`.
- **`copyPixelsMasked` GPU kaydı:** zaten düzeltilmiş (KS-57): maskeli parça CPU'da bir bitmap'te hazırlanıp `Gpu_copyPixels` ile kaydediliyor (`flash/flash.c`); test `@gfx_copymask`.
- **TextField girdisi ve etkileşimi:** odak (`stage.focus`), yazma/silme, seçim (tıklama + sürükleme), `maxChars`, `restrict`, `TEXT_INPUT` iptali, `CHANGE`, 3DS yazılım klavyesi (`swkbd`), `displayAsPassword`, çok satırlıda ENTER/HOME/END/UP/DOWN, dikey ve yatay kaydırma takibi (`TextField.as`); test `T_TextField` (21 satır).

## 9 Aralık 2026'da kapananlar

- **RegExp:** global `match` eşleşmezse boş dizi (Flash; `null` değil), `new RegExp(re, flags)` Error #1100,
  nicelenmiş grupta capture sıfırlama (ECMA-262 15.10.2.5 örneği). Test `T_RegExp`.
- **TextField:** metin atanınca `scrollV`/`scrollH` sıfırlanıyor; `createTextField` + TextField metotları
  (`getTextFormat`, `setTextFormat`...) ve seçim getter'ları (`getBeginIndex`/`getEndIndex`/`getCaretIndex`).
  Test `T_TextField` ve `@avm1`.
- **XML:** `x.attributes.id = ...` düğüme yazıyor (`Xml_setAttr`); `createElement`, `appendChild`;
  `cloneNode` derin kopyası - eski "boşluk" bulgusu bir test hatasıydı (değer `y`'ye yazılıp `x`'ten
  okunuyordu).
- **Date:** eksik `*UTC` property setter'ları (`fullYearUTC`, `monthUTC`...).
- **AVM1 VM:** dinamik klipler, buton kayıtları, TextField, `getDepth`/`_target`/`_level0`,
  Array metotları, `_global`/`Object.prototype`, Key/Mouse/Sound, XML DOM, yerleşim matrisi ve
  Lume'un ilk karesinin çalıştırılması - ayrıntı [AS2_PLAN](plans/AS2_PLAN.md). Test `@avm1`.

## Performans (açık)

| İş | Durum ve ölçüm |
| --- | --- |
| Snailiad'ın dünya kurulum karesi (2833) | Azahar'da 15,5 s → 13,4 s → **10,0 s** (genel dizgi, `split`, sayı ve `indexOf` yolları). Kalan iki kaynak: mini haritanın `FlxSprite.play` isim araması (türsüz dizide dinamik `.name` okuması, karesel) ve dünya haritasının 954.512 sayılık CSV'si. Genel yön: çeviricinin türsüz dizinin eleman türünü çıkarıp dinamik okumayı doğrudan alan okumasına çevirmesi. |
| Major işaretleme sürerken düşen kareler | Nursery'den sonra Snailiad ortalaması 57 FPS. İşaretleme sürerken 60 karelik pencereler 46–51 FPS'e düşüyor, oyun karesi 11,7'den ~13,9 ms'ye çıkıyor. Bunun bariyerden mi yoksa adımdan mı geldiği henüz ayrılmadı. |
| Runtime bloklarının genç olmaması | **KAPANDI (13 Aralık 2026 — Faz 4):** `As3List`, küçük `items`/`shorts` (`<= 4096 B`), `As3Dict` (`Dict_new`, küçük `keys`/`values`/`keyObjects`/`buckets`) ve `As3Closure` (`any_fn4`) artık nursery'den (`as3_alloc_obj` / `as3_alloc_atomic_young`) tahsis ediliyor (`as3/as3rt.c`). Doğrulama: `54/54` GC/motor testi, SM63 `pool old 43.9 -> 0.3 KB/kare` (`-99.3%`), `minor GC 215 -> 94`, `kingdom` `pool old 3.1 -> 0.5 KB/kare`. |
| Snailiad kare 4369 | 607 ms, oyunun kendi kodunda (toplayıcı değil). |
| Üretilen nesnelerin yalnız referans alanlarını taramak | Başlanmadı: üretilen nesnelerde GC'nin yalnız referans alanlarını taraması. 8 Aralık: `scan_block` hâlâ bloğun tamamını kelime kelime tarıyor; `scan_anys` yalnız Any kutulu bloklar için var. |
| citro3d'nin her hedef değişiminde veri önbelleğini boşaltması | Snailiad profilinde ~%7. Bayrakları citro3d kaynağı olmadan doğrulanamadığı için değiştirilmedi. |
| Fear Less! Azahar zirvesi | 600–659 penceresinde 130 ms güncelleme; aynı kayıt PC'de en çok 1,33 ms. Kaynağı bulunmadı. |
| Diğer ölçüm ve iş yükü kayıtları | PF-05, PF-10, PF-11, PF-12, PF-14, PF-21: [performans bulguları](PERFORMANCE_FINDINGS.md). |

## Oyunların kendi kodundaki maliyetler

Hepsi ölçülmüş, hiçbiri oyunda değiştirilmeyecek. Genel bir hızlandırma bunları dolaylı olarak düşürür.

- **Snailiad:** her `collide`/`overlap` kendi quadtree'sini kuruyor (karede 20 çağrı, ~2.400 ağaç ve liste düğümü); bir tarafı boş sorgular, aynı karede yeniden reddedilen çiftler, her katı karo için yeni `FlxPoint` (`preCollide`), mini haritanın isim araması, menüde ikinci `loadAll`, kullanılmadan önce hazırlanan dünya karoları.
- **SaveDemo:** düğme aynı kareyi her güncellemede yeniden kirletiyor.
- **MODE:** gruba eklemede iki tarama; döndürülmüş bitmap önbellek kontrolünden önce hazırlanıyor.
- **Anodyne:** her çizimde `sortables` sıralaması (TG-08) ve tam ekran efektleri (TG-09).
- **Kingdom, Blocks Cometh, ReplayDemo:** TG-01–04, TG-06, TG-11 ([oyun bulguları](TRANSLATED_GAMES.md)).
- **120 FPS isteği:** ekran turu başına bir Flash karesi çalışıyor; Flixel'in geçen süre hesabı oyun hızını koruyor. Bilinçli karar.

## Doğruluk (açık)

8 Aralık 2026'da kodda hâlâ görülen maddeler:

- **Runtime:** süpürme sırasında tahsis yapan bir finalizer (bugün yok, risk). 8 Aralık: finalizer içinden yeni bir koleksiyon başlaması engellendi (`@final_reenter`); tahsis yasağı hâlâ bir kural.
- **RegExp kalanları:** tam Unicode `i` katlaması ve uç desenler; seçenekler ve öneri [büyük projeler planında](plans/BIG_PROJECTS_PLAN.md) §5.1.
- **`SoundMixer.computeSpectrum`:** ses çalmıyorken ByteArray Flash gibi 512 float sıfırla dolduruluyor (256 değer × 2 kanal, 2048 bayt; `T_Spectrum`). Gerçek spektrum için yazılım karıştırıcı gerekir ([plan](plans/BIG_PROJECTS_PLAN.md) §5.2-A); şimdilik ertelendi.

## Yeni bulgular (8 Aralık 2026)

### A-01 — `class_extra` dolunca NULL dönüyordu, iki çağrı hemen okuyordu (çökme)

**Durum: düzeltildi (8 Aralık 2026).** Eski kod: `as3/as3rt.c` `MAX_CLASS_EXTRA 128`; sınır dolunca
`class_extra(k, true)` `NULL` dönüyordu ve `Class.prototype` (`:3816`) ile sınıf nesnesine dinamik yazma
(`:3918`) sonucu denetlemeden okuyordu. Şimdi tablo gerektikçe büyüyor (`as3_realloc`; GC kökü tablo
işaretçisidir) ve iki çağrı da `NULL`'u denetliyor. Test: `@class_extra` (200 sınıf, iki koleksiyon).

### A-02 — XML ayrıştırıcısı sınırsız özyinelemeliydi (yığın taşması)

**Durum: düzeltildi (8 Aralık 2026).** `as3/as3xml.c` `xml_element` derinlik sınırı olmadan kendini
çağırıyordu. Şimdi `XML_MAX_DEPTH 256`: daha derin içerik biçimsiz girdi gibi kesiliyor (ADAPTATION).
Test: `@xml_deep` (100.000 iç içe öğe; sonuç derinlik 256).

## Çevirici kapsamı

`Proxy`, aynı adlı iki custom namespace, AS3 `include` ve eksik Flash API'leri (`SimpleButton`, `StyleSheet`, `GraphicsPath`, gradient filtreleri, soketler, `UncaughtErrorEvent` ve diğerleri). Bugünkü 23 oyunda bunlar `AS2C_TODO` olarak görünmüyor (gen_report: 0 TODO); API kaydı `Proxy`'yi 12 oyunun kaynağında "kullanılan" olarak listeliyor - gerçek çağrı mı yalnız import mu, [büyük projeler planının](plans/BIG_PROJECTS_PLAN.md) triyaj maddesi. [Ayrıntılı rapor](converters/AS2C_GAP_REPORT.md) · [Karşılaştırma](converters/CONVERTER_GAPS.md)

## Düzeltildi, gerçek cihazda veya hedef senaryoda denenmedi

Kod değişti ve derleniyor; bu yollar 3DS'te ya da kendi hata senaryosunda çalıştırılmadı. Ayrıntılar eski
kopyadaki raporlarda.

- 3DS girdisi ve replay: iki oyun karesi arasındaki tuş geçişleri, `.sol.old` başlangıç kaydı, eski `.sol.start` dosyaları (DS-03/04, EKT-02/03). [Rapor](../../flixel-3ds/audit/history/AS2C_3DS_DUZELTME_SONRASI_AUDIT_2026-11-26.md)
- Ses ve sistem: ses konumu, akış tamponu hataları, HOME menüsü ve uyku (OT-06, OT-08, OT-09). [Rapor](../../flixel-3ds/audit/history/AS2C_3DS_UZUN_OTURUM_AUDIT_2026-11-25.md)
- Ekran: doku ayrılamazsa ne olduğu (F3DS-09/OF-03), stereo sağ gözün güncel kareyi okuması (OF-05), GFX-02'nin 3DS backend'i.
- GC: zayıf dinleyici ve zayıf Dictionary anahtarının toplama sonrası bırakılması (OT-01, LSCAN-08), `realloc` hatasında havuz tablosu (AUD-037).
- Varlık ve ses hata yolları, gerçek saatli timer (EKT-04–06, OT-05). [Rapor](../../flixel-3ds/audit/history/AS2C_3DS_EK_TARAMA_2026-11-25.md)
- Derleme ve test araçları: bozuk metadata, artımlı derleme, eski görüntü, emülatör süreç sahipliği, kayıt geri yükleme, özel SD yolu (F3DS-03, DER-01–10). [Rapor](../../flixel-3ds/audit/history/AS2C_3DS_DERLEME_TEST_AUDIT_2026-11-25.md)
- Kenar durumları: eşleme tablosu değişirken tuş bırakma; ses bitiş callback'inde kanal ekleme/silme; aynı ses seviyesi atlanırken ana ses değişimi; hazır bitmap değiştirilince üst kapsayıcının sınırı.
- Nursery: Azahar'da ölçüldü, gerçek New/Old 3DS'te ölçülmedi. Old 3DS için daha küçük nursery denenmedi.
