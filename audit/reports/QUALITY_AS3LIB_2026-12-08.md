# AS3 Kütüphanesi Kod Kalitesi Denetimi (`tools/as2c/lib` + `lib_native`)

**Depo:** `C:\Users\furka\Documents\GitHub\flashporter`
**Tarih / anlık görüntü:** 2026-12-08 ~22:35, HEAD `02cb918` + çalışma ağacı.
**Kapsam:** `tools/as2c/lib/` ve `tools/as2c/lib_native/` altındaki bütün `.as` dosyaları
(inceleme anında 206 `lib` + 15 `lib_native`; `lib` yaklaşık 10 300 satır). İnceleme sırasında
başka bir oturum 3B altyapıyı (`flash/display3D`, `Stage3D`, `lib_native/flash/display3D/Stage3DRender`)
ekledi; bunlar da okundu. Satır numaraları bu anlık görüntüye aittir, sonraki düzenlemelerde kayabilir.
**Yöntem:** Her dosya baştan sona okundu; iddialar `grep` ve C başlıklarıyla karşılaştırıldı. Kod
çalıştırılmadı, hiçbir kaynak dosya değiştirilmedi; yalnız bu rapor yazıldı.
**Önem ölçeği:** `YÜKSEK` = çekirdek sınıf/ sistem genelinde sözleşme bozukluğu; `ORTA` = bir sınıf
ailesi veya bir alt sistem; `DÜŞÜK` = tek dosya/üslup.

Bu rapor hata avı değil, **bakım maliyeti** raporudur. Davranış hataları
`CODE_REVIEW_LIB_DISPLAY_2026-12-08.md`, `CODE_REVIEW_LIB_OTHER_2026-12-08.md`,
`TEXTFIELD_AUDIT_2026-12-08.md`, `REGEXP_AUDIT_2026-12-08.md`, `DATE_AUDIT_2026-12-08.md` ve
`XML_AUDIT_2026-12-08.md` içinde izleniyor; burada yalnızca aynı maddelerin **kalite/bakım**
yönü yeniden ele alındı ve yeni kalite bulguları numaralandırıldı.

---

## 2026-12-13 Güncel Durum Özeti (Koda Karşı Doğrulandı)

| Madde | Güncel Durum | Doğrulama Notu |
|---|---|---|
| `API5` — `IOErrorEvent` kalıtımı | **KAPANDI** | `tools/as2c/lib/flash/events/IOErrorEvent.as:4` zaten `extends ErrorEvent`. |
| `AsyncErrorEvent.clone` alan kaybı | **KAPANDI** | `AsyncErrorEvent.as:15-17` `new AsyncErrorEvent(type, bubbles, cancelable, text, error)` döndürüyor. |
| `SharedObject` `registerClassAlias` / alias | **KAPANDI** | `SharedObject.as` içinde `aliases` bağlı (`4` referans). |
| `MAINTENANCE_AS3LIB_PATCHES_2026-12-08.md` P1–P8 | **KAPANDI** | Tümü canlı kodda doğrulandı (`SoundChannel.leftPeak/rightPeak` `ADAPTATION:`, `Timer.as` başlık/`ADAPTATION:`, `registerClassAlias.as`, `DisplayObjectContainer.getObjectsUnderPoint`, `Capabilities.as`, `DisplayObject._blendShader` silindi, `Video.as` `ADAPTATION:`, `Loader.as` çift `IOErrorEvent` birleştirildi). |
| `SwfClip` koşum boyu (4 / 16 / wait 10) | **DENENDİ / GERİ ALINDI (DOKUNMA)** | `docs/PORTING_GUIDE.md:967-969`: alternatif koşum boyları daha kötü çıktı; 8'lik koşumlar korunmalı. |
| `DisplayObject` matris matematiği tekrarı | **AÇIK** | `DisplayObject.as` içinde `Math.cos` tabanlı 4 ayrı kopya sürüyor. |
| `EventDispatcher._listeners` prototip çakışması | **AÇIK** | `EventDispatcher.as:14` hâlâ `{}` (`Object`); `Dictionary` yerine konabilir. |
| `TextField.as` eksik `Point` importu | **KAPANDI (2026-12-13)** | `TextField.as` içine `import flash.geom.Point;` eklendi. |
| `JSONParser.as` `ST4` boş satır sekmeleri | **KAPANDI (2026-12-13)** | `JSONParser.as` içindeki boş satır sekmeleri temizlendi. |
| `TextField` / `RegExp` / `Loader` bölme, `Color32.over`, `lib_native` otomatik imza denetimi | **AÇIK** | 26 oyunun `port/` override'ları ile uyumluluk korunarak ele alınmalı. |

---

## 0. Genel değerlendirme

Kütüphane olağandışı iyi yorumlanmış: hemen her sihirli sabitin yanında performans gerekçesi, her
uyarlamanın yanında `ADAPTATION:` açıklaması ve çoğu düzeltmede bir denetim kimliği var. Asıl kalite
borcu beş yerde birikiyor:

1. **Dev sınıflar.** `TextField` (834 satır), `DisplayObject` (814), `RegExp` (682) ve `Graphics`
   (437) tek başına kütüphanenin yaklaşık dörtte birini oluşturuyor ve her biri 4-7 sorumluluk
   taşıyor.
2. **Kopyalanmış matematik.** Aynı 2B dönüşüm/ters matris `DisplayObject` içinde dört kez, aynı
   source-over renk formülü üç ayrı sınıfta.
3. **Açık ve değiştirilebilir iç durum.** Adobe'de salt-okunur olan onlarca üye `public var`;
   `IDENTITY_CT`, `layerTarget`, `Graphics.boundsShared()` gibi paylaşılan diziler dışarıya açık.
4. **Sessizce yok sayılan API.** Onlarca alan ilan edilmiş ama ne AS3 ne C tarafında okunuyor;
   AGENTS.md:25'teki "sapma için `ADAPTATION:` yorumu" kuralı bunların çoğunda uygulanmamış.
5. **Elle senkron tutulan yüzey.** `lib_native` bildirimleri C başlıklarının kopyası; iç yardımcı
   sınıflar (`TimerQueue`, `JSONParser`, `SwfSound`, `KongregateOffline`...) `flash.*` ad alanında
   ve API kaydında gerçek Flash API'si gibi görünüyor.

---

## 1. Stil tutarlılığı

### ST1 - Aynı dosyada iki parantez stili [ORTA]
**Yer:** `flash/display/DisplayObject.as:69` (`if (...) {`) vs `:108` (alt satır); `flash/text/TextField.as:88` vs `:132`; `RegExp.as:56` vs `:83`.
**Sorun:** Baskın stil Allman (süslü parantez alt satırda): bütün kütüphanede 829 alt-satır parantezine karşı 261 aynı-satır parantezi var ve 32 dosya ikisini birden kullanıyor.
**Neden önemli:** Her diff'te biçim gürültüsü üretir; gözden geçiren gerçek değişikliği ayırt etmekte zorlanır.
**Öneri:** Baskın stili (Allman, sekme girinti) tek kural yap; yeni dosyalar için küçük bir stil testi veya biçimlendirici ekle.

### ST2 - Tek satırda çok ifadeli bloklar ve tek satırlık metotlar [DÜŞÜK]
**Yer:** `RegExp.as:56-64`, `:108-119`; `Date.as:35-40`, `:50-51`, `:69-74`, `:171-192`, `:246-278`; `flash/net/SharedObject.as:70-78`.
**Sorun:** `if (c == "\\") { out += c + src.charAt(i + 1); i++; continue; }` gibi satırlar hem dallanma hem birden çok ifade içeriyor; `Date`'in yarısı tek satırlık erişimciler.
**Neden önemli:** Hata ayıklarken satır içi kesme noktası konamaz; kapsama ölçümü ve diff anlamlı olmaz.
**Öneri:** Tek satırlık `if` yalnız tek ifade için; geri kalanı normal blok. Erişimciler gruplanacaksa bile çok satır yaz.

### ST3 - Virgüllü çoklu değişken ve atama zincirleri [DÜŞÜK]
**Yer:** `DisplayObject.as:254`, `:297`, `:303`, `:315`, `:317`, `:331`, `:394`, `:440`; `Date.as:119`, `:141`; `RegExp.as:369`.
**Sorun:** `var a:Number = 0, b:Number = 0, c:Number = 0, d:Number = 0, tx:Number = -cX, ty:Number = -cY;` ve `lA = scaleX, lB = 0, lC = 0, lD = scaleY;` gibi virgül operatörü zincirleri.
**Neden önemli:** Tek satırda birden çok atama, hata mesajında satırı belirsizleştirir ve okunabilirliği düşürür; virgül operatörü AS3'te köşeli parantez içinde gizli sıra bağımlılığı yaratır.
**Öneri:** Her değişken ayrı `var`; ardışık atamaları ayrı satırlara böl.

### ST4 - Boş satırlarda sondaki sekmeler [DÜŞÜK]
**Yer:** `JSONParser.as:8, 13, 18, 28, 56, 85, 106, 147`.
**Sorun:** Yalnız sekme içeren satırlar; depodaki tek sondaki-boşluk dosyası.
**Neden önemli:** `git diff --check` kirlenir, bazı editörlerde yanlış girinti sanılır.
**Öneri:** Boş satırları tamamen boşalt; kaydetmede trim yapan bir ayar/script.

### ST5 - Dosya başlığı yorumu kullanımı tutarsız [DÜŞÜK]
**Yer:** `Sprite.as:1`, `Vector3D.as:1`, `MouseEvent.as:1`, `KeyboardEvent.as:1` gibi 221 dosyanın 107'sinde hiç başlık yok; `DisplayObject.as:1-13`'te 13 satırlık kural listesi var.
**Sorun:** Kimi dosya Flash sözleşmesini madde madde anlatıyor, kimi hiçbir amaç satırı taşımıyor.
**Neden önemli:** Yeni okuyan kişi hangi sınıfın neyi uyarladığını yalnız koddan çıkarmak zorunda kalıyor; bakımı kolay dosyalarla zor dosyalar arasındaki fark rastgele.
**Öneri:** Her dosyada en az bir "ne işe yarar + en önemli sapma" satırı; uzun kural listeleri yalnız gerçekten karmaşık sınıflarda.

### ST6 - `final` kullanımı tutarsız [DÜŞÜK]
**Yer:** `flash/filters/BlurFilter.as:7` `final`, `ConvolutionFilter.as:7` ve `ShaderFilter.as:10` değil; `StageQuality.as:3` `final`, `FileMode.as:3`, `SystemIdleMode.as:4`, `AudioPlaybackMode.as:3` değil.
**Sorun:** Aynı rol (sabit tutucu / yaprak filtre) kimi yerde `final`, kimi yerde açık.
**Neden önemli:** Alt sınıflama serbestliği kazara oluşur; optimizasyon ve API sözleşmesi dosyaya göre değişir.
**Öneri:** Sabit tutucuları `final` yap; filtrelerde bilinçli bir karar ver (hepsi final ya da hepsi açık).

### ST7 - Kurucu yeri ve hizalama [DÜŞÜK]
**Yer:** `flash/display/Sprite.as:47-50` kurucu en sonda; `Shape.as:8-11` başta. `GraphicsStroke.as:16-18`, `SimpleButton.as:36`, `GraphicsTrianglePath.as:12` sekme+boşluk karışık hizalama. `Context3D.as:128-139` `case`'ler `switch` ile aynı girintide.
**Sorun:** Aynı tür dosyada farklı düzen; `case` girintisi AS3 topluluğunda oybirliğiyle kullanılan bir stil değil.
**Öneri:** Kurucu her zaman alanlardan sonra ilk metot; hizalama yerine tek sekme; `switch` gövdesinde `case`'i bir seviye içeri al.

**Olumlu not:** Noktalı virgüllerde eksik bulunmadı; asıl stil sorunu parantez yerleşimi ve tek satırlık bloklar.

---

## 2. Tekrarlanan mantık

### DR1 - `DisplayObject` içinde 2B matris matematiği dört kez [YÜKSEK]
**Yer:** `localMatrix()` `DisplayObject.as:235-243`; `localNow()` `:294-304`; `addBoundsAsChild()` `:408-421`; `addBoundsLocal()` `:424-434`. Ayrıca `invertMatrix()` `:269-279` ile `globalToLocal()` `:326-341` aynı ters matrisi iki kez yazıyor.
**Sorun:** `cos/sin * scale` formülü dört yerde, ters matris determinantı iki yerde; iki yol `Array` ayırıyor, ikisi ayırmıyor.
**Neden önemli:** Dönüşümle ilgili bir düzeltme (negatif ölçek, 3B alanlar, yuvarlama) dört kopyanın hepsine aynı anda yapılmalı; bir tanesi unutulursa `width`, `hitTest`, maske ve çizim farklı sonuç verir.
**Öneri:** Tek bir `localABCD():void` (veya altı sayıyı döndüren tek fonksiyon) yaz; `localMatrix`, `matrixIn`, bounds yolları onu kullansın. Ters matris için tek `invertInto(a, b, c, d, tx, ty)`.

### DR2 - Source-over renk formülü üç kez [ORTA]
**Yer:** `flash/filters/BitmapFilter.as:83-93` (`over`), `flash/text/TextField.as:821-832` (`blend`), `flash/display/Graphics.as:380-398` (`plot`).
**Sorun:** Aynı alfa birleştirme ve yuvarlama üç kopya; kenar durumları (`oa <= 0`) aynı ama bakımı ayrı.
**Neden önemli:** GPU ile CPU yolları arasında bir yuvarlama düzeltmesi yapıldığında üçünün ayrışması çizim ile metni farklı renklendirir.
**Öneri:** `Color32.over(src:uint, dst:uint):uint` tek sınıf; üçü de onu çağırsın.

### DR3 - On yedi hata sınıfı aynı iskelet [ORTA]
**Yer:** `ArgumentError.as:1-11`, `RangeError.as:1-11`, `TypeError.as:1-11`, `URIError.as:1-11` ve `flash/errors/IOError.as:1-11`, `EOFError.as:1-11`, `IllegalOperationError.as:1-11`...
**Sorun:** Her sınıf yalnız `name` dizesi için 9 satırlık gövdeyi kopyalıyor.
**Neden önemli:** `getStackTrace`/`errorID` davranışı değişince 17 dosya güncellenmeli; biri unutulur.
**Öneri:** `name` parametresi alan tek bir taban sınıf ya da bu dosyaları üreten küçük bir generator.

### DR4 - Event `clone()` iskeleti on dokuz kez ve alan kaybediyor [ORTA]
**Yer:** `AsyncErrorEvent.as:15-18` (`errorID` kaybolur), `HTTPStatusEvent.as:20-23` (`responseURL`/`responseHeaders`), `ContextMenuEvent.as:22-25` (`isMouseTargetInaccessible`), `TransformGestureEvent.as:37-40` (`velocity`), `MouseEvent.as:41-44` (`stageX`/`stageY`).
**Sorun:** Her olay sınıfı kurucu argümanlarını clone'da elle tekrar ediyor; yeni alan eklenince clone güncellenmiyor.
**Neden önemli:** `EventDispatcher.dispatchEvent` hedefi olan olayı klonladığı için (`EventDispatcher.as:137-138`) clone'daki kayıp gerçek veri kaybıdır.
**Öneri:** Her olay için "kurucu alanları == clone alanları" testi (`T_EventClone.as`) veya alan listesinden clone üreten ortak bir yardımcı.

### DR5 - SWF başlığı ve CWS açma iki kez [ORTA]
**Yer:** `flash/display/Loader.as:254-280` (`swfFrames`), `flash/media/SwfSound.as:54-70` (`read`) ve `:72-77` (`tags` başlangıcı).
**Sorun:** İmza kontrolü, `CWS` gövdesini `uncompress`, RECT boyutundan sonraki konum hesabı iki kopya.
**Neden önemli:** SWF başlık kurallarındaki bir düzeltme (ör. sıkıştırma türü, uzunluk sınırı) iki yerde yapılmalı; biri `Loader`'ı biri sesi bozar.
**Öneri:** `SwfHeader` yardımcı sınıfı: `signature`, `frameCount`, `body`, `firstTagOffset`.

### DR6 - `Graphics` nokta dönüşümü iki kez [ORTA]
**Yer:** `Graphics.as:337-344` (`recordableOn`) ile `:356-363` (`render`).
**Sorun:** `m[0]*x + m[2]*y + m[4]` dönüşümü ve `NaN` alt yol ayırma mantığı iki kopya.
**Neden önemli:** Alt yol (subpath) işaretleme kuralı birinde değişirse GPU'nun "çizilebilir" kararı ile CPU çizimi farklı noktaları işler.
**Öneri:** `transformedPoints(path:Array, m:Array):Array` tek yerde; ikisi de onu kullansın.

### DR7 - `Date`'te UTC/yerel üç katman [DÜŞÜK]
**Yer:** `Date.as:182-189` (getUTC* -> get*), `:237-243` (setUTC* -> set*), `:264-278` (fullYearUTC gibi özellikler -> erişimciler).
**Sorun:** Aynı işlem üç ad üzerinden üç kez bağlanıyor; saat dilimi hep 0 olduğu için hepsi aynı.
**Neden önemli:** Bir gün gerçek saat dilimi desteği gelirse üç katmanın hepsi birden değişmeli; şimdi bile hangi katmanın doğru kaynak olduğu belirsiz.
**Öneri:** Tek bir `offsetMinutes` alanı (şimdi 0) ve `local = utc + offset`; UTC/yerel adları ince bir yönlendirme olarak kalsın.

### DR8 - `TextField`'ta satır arama ve doğrulama tekrarı [ORTA]
**Yer:** `TextField.as:412-442` (dört metot aynı `layout()` + aralık kontrolünü tekrar ediyor); `:558-580`, `:583-595`, `:598-617` (satır/row bulma üç kez).
**Sorun:** `if (lineIndex < 0 || lineIndex >= lines.length) throw ...` dört kez; row yalnız `lines[i] == line` kimlik karşılaştırmasıyla üç yerde aranıyor.
**Neden önemli:** `indexAt` bu tekrarda `_scrollV`'yi hesaba katmayı unutmuş (`:604`); kopyalar zaten ayrışmış durumda.
**Öneri:** `private function lineAt(index:int):Array` ve `private function rowOf(line:Array):int`; dördü de bunları kullansın.

### DR9 - `EventDispatcher` içinde `fireListeners` / `fireOne` [ORTA]
**Yer:** `EventDispatcher.as:77-112` ile `:115-131`.
**Sorun:** Tek dinleyici hızlı yolu, çok dinleyici yolunun gövdesini (weak fn çözümü, try/catch, NativeError) kopyalıyor.
**Neden önemli:** Hata yalıtımı veya weak temizliği birinde değişirse iki yol farklı davranır; tek dinleyicili olaylar çoğunlukta olduğu için fark sessiz kalır.
**Öneri:** Tek `invoke(entry, event):void`; `fireListeners` ister kopya ister tek eleman üzerinde onu çağırsın.

### DR10 - Dizin doğrulaması ve hata metni tekrarı [DÜŞÜK]
**Yer:** `DisplayObjectContainer.as:121, 127, 163, 183, 191, 215, 223` (yedi kez #2006); `TextField.as:416, 427, 440`; #2007 metni beş dosyada (`DisplayObjectContainer.as:113`, `EventDispatcher.as:26,136`, `TextField.as:133`, `File.as:89`).
**Sorun:** Aynı mesaj + aynı hata kimliği elle birçok yerde.
**Neden önemli:** Mesaj ile kimlik bir gün ayrışırsa testler/hata yakalayan kod yanılır; parametre adı değişince birkaç metin güncellenmeli.
**Öneri:** `Errors.indexOutOfBounds()`, `Errors.notNull("child")` gibi küçük yardımcılar; tek `checkIndex(index, max)`.

### DR11 - `Loader`'da iki özdeş `IOError` bloğu [DÜŞÜK]
**Yer:** `Loader.as:72-79` ile `:80-89`.
**Sorun:** Aynı `TimerQueue.add(function ... IOErrorEvent #2035 ...)` gövdesi iki kez, yalnız yakalanan `url` değişkeni farklı.
**Neden önemli:** Hata metnindeki hata numarası veya zamanlama değişince iki yerde değiştirilmeli.
**Öneri:** `private function failSoon(url:String):void`.

### DR12 - Yayın dinleyici defteri iki paralel yapı [ORTA]
**Yer:** `DisplayObject.as:94-97`, `:105-142`, `:145-158`.
**Sorun:** Güçlü dinleyiciler `_broadcast[type]` dizisinde, zayıflar `_broadcastWeak[type]` sözlüğünde tutuluyor. Bir nesne önce güçlü sonra zayıf dinleyici eklerse listeden çıkarılmıyor (`:119-130` yalnız zayıf kaydı ekler); `broadcast` iki kaynağı birleştirdiği için (`:145-158`) nesne aynı olayı iki kez alır. Ters sırada eklenince zayıf kayıt silinip tek kayıt kalıyor.
**Neden önemli:** `ENTER_FRAME` gibi bir olayın iki kez gitmesi kare başına iki kez iş demek; Flixel çok sayıda dinleyici ekliyor. Ayrıca nesnesi toplanmış zayıf kayıt temizlenene kadar `hasEventListener` yanlışlıkla `true` dönüyor (`:161-165`).
**Öneri:** Tek defter kullan (`Dictionary`: nesne -> `{count, weak}`) ya da ekleme/silmede iki yapıyı birbirine karşı senkron tut.

### DR13 - `SharedObject` serileştiricisi, mevcut AMF3 yeteneğini yeniden yazıyor [ORTA]
**Yer:** `SharedObject.as:146-233`; C tarafta `ByteArray.writeObject/readObject` (AMF3) `as3/bytes.c:602+`, `as3/as3rt.h:762-763`.
**Sorun:** El yazımı metin formatı, AMF3'ün (Date, XML, ByteArray, nesne dahil) bir alt kümesini yeniden uyguluyor; sınır kontrolü yok (`:186-233`) ve tip bilgisi kaybı Flash'tan farklı.
**Neden önemli:** İki ayrı serileştirme yolu bakımı ikiye katlar; biri güvenlik açığı (bozuk dosya) diğeri test edilmiş.
**Öneri:** Mümkünse `ByteArray.writeObject/readObject` kullan; metin formatı geriye uyum için şartsa bunu `ADAPTATION:` ile gerekçelendir ve `decode`'a sınır kontrolü ekle.

---

## 3. Ölü kod, ulaşılamaz kod, kullanılmayan özel alanlar

**Olumlu not:** Kullanılmayan `import` bulunmadı; her import en az bir kez kullanılıyor. Aşağıdakiler ölü kod, ulaşılamaz dal ve hiç okunmayan alanlar.

### OK1 - `RegExp.exec`'te ölü üçlü operatör [DÜŞÜK]
**Yer:** `RegExp.as:576` - `lastIndex = m[1] == m[0] && m[1] == from ? m[1] : m[1];`
**Sorun:** İki dal da aynı değeri veriyor.
**Neden önemli:** Okuyan kişi burada özel bir boş-eşleşme kuralı olduğunu sanıyor; aslında yok.
**Öneri:** `if (global) lastIndex = m[1];` (ve boş eşleşme kuralı gerekiyorsa `m[1] + 1` olarak açıkça yaz).

### OK2 - `RegExp.escapeCode`'un `x`/`u` dalları ulaşılamaz [DÜŞÜK]
**Yer:** `RegExp.as:188-189`; `\x`/`\u` zaten `parseEscape` içinde `:221-235`'te ele alınıyor.
**Sorun:** Ölü iki dal, eksik hex durumunda farklı davranışa sahip.
**Neden önemli:** Gelecekte `parseEscape`'in bir dalı kaldırılırsa sessizce eski/yanlış davranış devreye girer.
**Öneri:** Dalfarı sil; `escapeCode` yalnız kalan tek karakter kaçışlarını yapsın.

### OK3 - `JSONParser`'da `while (true)` sonrası `return`'ler [DÜŞÜK]
**Yer:** `JSONParser.as:83-84`, `:104-105`, `:145-146`.
**Sorun:** Sonsuz döngüden sonra gelen `return`'ler derleyiciyi tatmin ediyor ama hiç çalışmıyor.
**Neden önemli:** `fail()` sonrası dönüş beklentisi okuyanı yanıltır; ileride döngü koşulu değişirse yanlış değer dönebilir.
**Öneri:** Döngüyü `while` ile bitir ya da `throw fail()` döndürmeyecek şekilde yaz; ölü `return`'leri kaldır.

### OK4 - `Video`'nun `w`/`h` alanları ve etkisiz boyut API'si [ORTA]
**Yer:** `flash/media/Video.as:14-15`, `:20-21`; `videoWidth`/`videoHeight` `:12-13` hiç güncellenmiyor.
**Sorun:** Kurucu argümanlar özel alanlara yazılıyor, hiçbir yerde okunmuyor; `width`/`height` `DisplayObject`'ten 0 dönüyor.
**Neden önemli:** `new Video(320, 240)` çağıran oyun 320×240 bekler, 0×0 bulur; `deblocking`/`smoothing` de etkisiz.
**Öneri:** `contentBox()`'ı `w`/`h` (veya `videoWidth/Height`) ile gerçekle; ya da argümanları kaldırıp hepsini `ADAPTATION:` ile belgele.

### OK5 - `DisplayObject._blendShader` yalnız yazılıyor [DÜŞÜK]
**Yer:** `DisplayObject.as:177-179`.
**Sorun:** Setter alanı saklıyor, hiçbir çizim yolu okumuyor; Adobe'de `blendShader` get/set çiftidir.
**Neden önemli:** Oyun `blendShader` atar, geri okumak isterse getter bulamaz; alan bellek tutar ama iş yapmaz.
**Öneri:** Getter ekle ya da alanı kaldırıp setter'ı `ADAPTATION:` ile açıkla.

### OK6 - `MovieClip.enabled` okunmuyor [DÜŞÜK]
**Yer:** `MovieClip.as:13`.
**Sorun:** Adobe'de `enabled=false` fare olaylarını kapatır; burada alan yalnız var.
**Neden önemli:** Buton/kapatma mantığı kuran oyun sessizce çalışmaya devam eder.
**Öneri:** `mouseTargetAt`/`mouseHitTest` yolunda kullan ya da `ADAPTATION:`.

### OK7 - `SharedObject`'nin ölü alanları ve alias haritası [ORTA]
**Yer:** `SharedObject.as:15-23` (`aliases`, `defaultObjectEncoding`, `objectEncoding`, `client`, `fps`); `registerClassAlias.as:7` alias'ı yazar, hiçbir okuyucu yoktur.
**Sorun:** Beş alan hiç okunmuyor; `registerClassAlias` işlevsiz.
**Neden önemli:** `objectEncoding` okuyan oyun AMF0/AMF3 seçtiğini sanır; alias ile sınıf geri yükleme bekleyen kod sessizce `Object` alır.
**Öneri:** Ölü alanları sil; alias desteği ya uygulan ya da `registerClassAlias` içinde `ADAPTATION:` ile açıklan.

### OK8 - `SoundChannel` tepe alanları hiç güncellenmiyor [DÜŞÜK]
**Yer:** `flash/media/SoundChannel.as:19-20`.
**Sorun:** `leftPeak`/`rightPeak` hep 0; backend'de okunacak tepe yok.
**Neden önemli:** Ses çubuğu/VU metre çizen oyun hep sıfır gösterir.
**Öneri:** `ADAPTATION:` yorumu ekle ya da backend'den gerçek tepe değeri al.

### OK9 - `Shader._byteCode` yalnız yazılıyor; `ShaderData` argümanı atıyor [DÜŞÜK]
**Yer:** `flash/display/Shader.as:12`, `:20-24`; `ShaderData.as:8-11`.
**Sorun:** Bytecode saklanıyor ama getter yok; `ShaderData` kurucu parametresini hiç kullanmıyor.
**Neden önemli:** `shader.byteCode` okuyan kod derlenmez; `ShaderData`'nın gerçekten bytecode'dan input/parametre üretmesi beklenir.
**Öneri:** Getter ekle; `ShaderData`'da ya parametreyi işle ya da kaldırıp `ADAPTATION:` yaz.

### OK10 - `URLStream.endian` / `objectEncoding` hiç uygulanmıyor [ORTA]
**Yer:** `flash/net/URLStream.as:14-15`.
**Sorun:** `endian` alanı `_bytes`'e aktarılmıyor, `objectEncoding` hiç okunmuyor.
**Neden önemli:** Oyun `stream.endian = "littleEndian"` yapar, `readInt()` yine büyük-endian okur.
**Öneri:** `_bytes.endian = endian` okuma öncesi; `objectEncoding` için `readObject` gelene kadar `ADAPTATION:`.

### OK11 - `MovieClip._moving` güçlü referans tutuyor [ORTA]
**Yer:** `flash/display/MovieClip.as:19`, `:39-49`, `:68-81`.
**Sorun:** Çalan her klip statik dizide tutuluyor; sahneden kaldırılsa bile son kareye gelene veya `stop()` çağrılana kadar bırakılmıyor.
**Neden önemli:** 3DS'te bellek sınırlı; kapanmış menülerin animasyonları birikir (`DisplayObject` yayın listesi için bilinen KS-70'in benzeri).
**Öneri:** `REMOVED_FROM_STAGE`'da listeden çıkar veya zayıf liste kullan; `stopAllMovieClips` ile birlikte temizle.

### OK12 - Üretim kütüphanesinde test kancaları [DÜŞÜK]
**Yer:** `SoftKeyboard.as:9` (`answer:Function`), `NativeGc.as:9`, `NativeWeak.as:7-9`.
**Sorun:** Testlerin davranışı değiştirmesine yarayan public kancalar oyun koduna da açık.
**Neden önemli:** Bir oyun aynı adı kullanırsa testler ile üretim karışır; API yüzeyi büyür.
**Öneri:** Kancaları yalnız test derlemesinde tanımla ya da `internal` yap; en azından yorumla işaretle (NativeGc'de var, SoftKeyboard'da var).

---

## 4. Yanlış veya kodla çelişen yorumlar

### YM1 - `Timer` başlığı var olmayan doğrulamayı anlatıyor [ORTA]
**Yer:** `flash/utils/Timer.as:3` ("#2007 negative repeatCount (RangeError)") vs `:16-23`, `:39-44`.
**Sorun:** Ne kurucu ne setter negatif `repeatCount`'u kontrol ediyor; `fire()` `_repeatCount > 0` olduğu için negatif değer sonsuz tekrar gibi davranır.
**Neden önemli:** Yorum, test yazan kişiye hatanın atıldığını söyler; oysa sessiz davranış farkı vardır.
**Öneri:** Kontrolü ekle ya da yorumu gerçek davranışa göre düzelt.

### YM2 - `registerClassAlias` var olmayan bir metoda atıf yapıyor [ORTA]
**Yer:** `flash/net/registerClassAlias.as:2` ("the alias is remembered for getClassByAlias").
**Sorun:** `getClassByAlias` bu depoda hiç yok (yalnız bu yorumda geçiyor); `SharedObject.aliases` da hiçbir yerde okunmuyor.
**Neden önemli:** Okuyan kişi alias'ların geri yüklendiğini sanır; kaydedilip açılan bir oyun sınıf kaybeder.
**Öneri:** Yorumu gerçeğe çevir ("saklanır, geri yükleme desteklenmez - ADAPTATION") ya da geri yüklemeyi uygula.

### YM3 - `getObjectsUnderPoint` yorumu kodun tersini söylüyor [ORTA]
**Yer:** `DisplayObjectContainer.as:80-81` ("the deepest first under each child, in drawing order") vs `:85-91`.
**Sorun:** Kod önce ebeveyni `out.push(c)`, sonra çocukları ekliyor; ayrıca görünmeyen ve maskelenmiş nesneleri de döndürüyor (bilinen RF-29).
**Neden önemli:** "En derin önce" bekleyen çağıran yanlış nesneyi seçer; yorum ile davranış iki ayrı sözleşme.
**Öneri:** Yorumu gerçek sıraya göre düzelt veya listeyi en derinden yukarıya olacak şekilde ters çevir; görünürlük/maske filtresini ekle.

### YM4 - `addFrameScript` yorumu çalışma zamanını yanlış anlatıyor [ORTA]
**Yer:** `flash/display/MovieClip.as:83-84` ("when the clip enters it (the next frame)") vs `:85-91`.
**Sorun:** Frame 0 betiği `addFrameScript` çağrıldığı anda `TimerQueue`'ya ekleniyor; klip durmuş olsa da çalışır, aynı çağrı tekrarlanırsa betik birden çok kez eklenir, 0 dışındaki kareler (yüklenen SWF'de `_frames > 1` olsa bile) yok sayılır.
**Neden önemli:** "Bir sonraki karede bir kez" garantisi veren yorum, oyunun kare betiğine güvenen akışını yanıltır.
**Öneri:** Betikleri kare ilerlemesine bağla (`advanceAll`/`gotoAndStop` içinde bir kez), çift eklemeyi engelle; yorumu buna göre yaz.

### YM5 - `Capabilities` yorumu PC derlemesini vaat ediyor, sabitler 3DS [ORTA]
**Yer:** `flash/system/Capabilities.as:1-3` vs `:8-30`.
**Sorun:** Başlık "3DS / PC build" diyor; `os = "3DS"`, `cpuArchitecture = "ARM"`, `manufacturer = "as2c 3DS"`, ekran 400×240. PC koşucusunda bunlar yanlış.
**Neden önemli:** Oyun platforma göre dal açıyorsa PC testinde 3DS dalı çalışır; yanlış teşhis.
**Öneri:** Değerleri platformdan (`PortHooks_*`/derleme sabiti) al veya yorumu "3DS" olarak düzelt.

### YM6 - `Multitouch` yorumu ile varsayılan alan çelişiyor [DÜŞÜK]
**Yer:** `flash/ui/Multitouch.as:1-2` ("touch input comes as MouseEvent") vs `:7` (`inputMode = "gesture"`) ve `:9` (`supportsGestureEvents = false`).
**Sorun:** Alan hiçbir yerde okunmuyor; varsayılan değer desteklenmeyen modu seçiyor.
**Neden önemli:** Oyun varsayılanı okuyup gestiür dinleyicisi eklerse hiç olay gelmez.
**Öneri:** Varsayılanı `"none"` veya `"touchPoint"` yap; alanı gerçekten kullan ya da kaldır.

### YM7 - `URICodec` "BMP" diyor, kod vekil çiftleri işliyor [DÜŞÜK]
**Yer:** `URICodec.as:2` vs `:80-88`.
**Sorun:** Yorum "Strings are code points (BMP)" diyor; kod `0xD800-0xDFFF` çiftini tek kod noktasına çeviriyor.
**Neden önemli:** Okuyan kişi astral karakterlerin desteklenmediğini sanır.
**Öneri:** Yorumu "BMP + vekil çiftleri" olarak düzelt.

### YM8 - `NativeFile` başlığı kullanım alanını daraltıyor [DÜŞÜK]
**Yer:** `lib_native/NativeFile.as:1-3`.
**Sorun:** `readData`/`writeData` "the game's saved data (SharedObject)" diye anlatılıyor; oysa `flash/filesystem/File.as:56,90,95` ve `FileStream.as:25,43` de aynı fonksiyonları kullanıyor.
**Neden önemli:** Dosya sistemi davranışını değiştiren kişi yalnız SharedObject'e bakacağını sanır.
**Öneri:** Yorumu "SharedObject, File ve FileStream'in veri klasörü erişimi" olarak genişlet.

### YM9 - `QName.toString` açıklaması null uri durumunu atlıyor [DÜŞÜK]
**Yer:** `QName.as:1-2` vs `:22-25`.
**Sorun:** Yorum "uri::localName veya uri boşsa localName" diyor; kod ayrıca `uri == null` için `*::localName` üretiyor.
**Neden önemli:** Null uri yalnız iki argümanlı kurucudan gelebiliyor (`:17`); davranış gizli.
**Öneri:** Yorumu üç durumlu yaz; `uri`'yi tutarlı biçimde `""` veya `null` yap.

---

## 5. Aşırı büyük sınıflar ve sorumluluk karışımı

### SM1 - `TextField` 834 satır, 6-7 sorumluluk [YÜKSEK]
**Yer:** `flash/text/TextField.as` (tamamı): metin deposu, format, satır düzeni (`:331-382`), HTML ayrıştırma (`:189-223`), seçim/imleç (`:480-617`), klavye/fare girdisi (`:494-661`), `restrict` (`:719-751`), çizim (`:763-832`).
**Sorun:** Tek sınıf hem model hem denetleyici hem renderer.
**Neden önemli:** Her değişiklik tüm sorumlulukları etkiler; test etmek için tüm bağlamı kurmak gerekir. Zaten birçok kopya bu yüzden oluşmuş (`indexAt` scroll'u unutmuş, `appendText` null kontrolünü kaçırmış).
**Öneri:** `TextLayout` (satırlar/genişlik), `TextSelection` (imleç/seçim), `HtmlTextParser`, `TextRenderer`; `TextField` yalnız Adobe yüzeyini birleştirsin.

### SM2 - `DisplayObject` 814 satır, 5 sorumluluk [YÜKSEK]
**Yer:** `flash/display/DisplayObject.as`: dönüşüm/matris (`:219-341`), sınır ölçümü (`:343-477`), yayın olayları (`:93-158`), maske/scrollRect çizimi (`:538-610`), katman havuzu/önbellek (`:612-732`), renk dönüşümü (`:734-784`).
**Sorun:** Çekirdek veri modeli ile çizim motoru aynı sınıfta; statik geçici alanlar (`:292-293`, `:356-358`, `:437`) yeniden girişe duyarlı.
**Neden önemli:** Kütüphanedeki her şey bu sınıfa bağlı; küçük bir değişiklik tüm çizimi etkiler ve statik scratch'ler iç içe çağrılarda bozulabilir.
**Öneri:** `Transform2D` (matris/ters), `Bounds` (ölçüm), `RenderLayerCache` (havuz/önbellek), `BroadcastEvents`; `DisplayObject` veri + Adobe API kalsın.

### SM3 - `RegExp` 682 satır, 4 sorumluluk [YÜKSEK]
**Yer:** `RegExp.as`: alanlar (`:22-26`), parser (`:76-300`), Unicode katlama tablosu (`:303-385`), geri izlemeli eşleştirici (`:426-565`), AS3 API (`:567-583`), `String` yardımcıları (`:585-680`).
**Sorun:** `_s` alanı hem desen (parser) hem konu metni (matcher) olarak kullanılıyor (`:67`, `:541`); büyük FOLD verisi sınıfın içinde.
**Neden önemli:** Parser'ın bıraktığı durum matcher'ın başlangıç varsayımı olur; eşleştiriciye dokunan kişi parser durumunu da düşünmek zorunda. Özyineleme derinliği de bu sınıfta sınırsız (bilinen LIB-05).
**Öneri:** `RegExpParser` (kendi `_pattern`, `_p` durumu), `RegExpMatcher` (`_subject`, `_caps`), `UnicodeFold` (FOLD), `RegExpStringOps` (match/replace/search/split). `RegExp` ince bir cephe olsun.

### SM4 - `Loader` 327 satır, 3 sorumluluk [ORTA]
**Yer:** `flash/display/Loader.as`: yükleme/URL/olaylar (`:63-109`, `:282-325`), PNG çözücü (`:113-249`), SWF kare sayacı (`:254-280`).
**Sorun:** Bir `DisplayObject` sınıfı içinde tam bir resim kodeği ve SWF başlık ayrıştırıcısı.
**Neden önemli:** PNG düzeltmesi için Loader testi gerekir; iki farklı uzmanlık aynı dosyada.
**Öneri:** `PngImageDecoder` ve `SwfHeader` yardımcı sınıfları; `Loader` yalnız yükleme akışı ve olaylar.

### SM5 - `Graphics` 437 satır, 4 sorumluluk [ORTA]
**Yer:** `flash/display/Graphics.as`: komut kaydı (`:44-278`), sınır/önbellek (`:280-321`), GPU sınıflandırma (`:323-349`), CPU çizimi (`:351-435`).
**Sorun:** Çizim komutlarını tutan sınıf aynı zamanda çizgi rasterleştiricisi ve GPU kararı veriyor.
**Neden önemli:** CPU çizim yolu ile C raster yolu (`GraphicsRaster`) iki ayrı yerde; tutarlılık yalnız dikkatle korunuyor.
**Öneri:** `strokePolygon`/`plot` C'ye (`GraphicsRaster`) taşınsın; `Graphics` komut kaydı + `bounds` kalsın.

### SM6 - `SharedObject` 235 satır, 4 sorumluluk [ORTA]
**Yer:** `flash/net/SharedObject.as`: dosya adı kaçış/ hash (`:39-78`), yükleme/ kaydetme (`:80-127`), API iskeleti (`:129-143`), serileştirme (`:146-233`).
**Sorun:** Depolama, adlandırma ve format aynı sınıfta; `decode` sınır kontrolü yok.
**Neden önemli:** Adlandırma kuralı değişince eski kayıtlar okunamaz; format değişince depolama etkilenir. İkisi ayrı test edilmeli.
**Öneri:** `SavePath` (kaçış/hash/eski ad) ve `SharedObjectCodec`; `SharedObject` ikisini kullansın.

### SM7 - `BitmapFilter` taban sınıfı genel resim yardımcılarını taşıyor [ORTA]
**Yer:** `flash/filters/BitmapFilter.as`: `clone`/`applyTo` (`:12-21`) + `boxBlur`, `blurLine`, `read`, `write`, `over`, `shadow` (`:25-126`).
**Sorun:** Base sınıf aynı zamanda yardımcı fonksiyon çantası; yardımcılar `public static`.
**Neden önemli:** Adobe API'sinde olmayan altı public üye `BitmapFilter` üzerinden tüm oyunlara açık; başka bir filtre bunları kullanınca bağımlılık gizlenir.
**Öneri:** Yardımcıları `BitmapFilterUtils` sınıfına (veya `internal`) taşı; base yalnız `clone`/`applyTo` kalsın.

### SM8 - `Context3D` 227 satır, durum + fabrika + çizim [ORTA]
**Yer:** `flash/display3D/Context3D.as`: durum (`:15-28`), yapılandırma (`:35-52`), kaynak fabrikaları (`:54-73`), sabitler (`:80-103`), çizim (`:160-180`), render hedefi (`:182-197`).
**Sorun:** Aynı sınıf hem durum makinesi hem kaynak üreticisi hem sürücü.
**Neden önemli:** 3B altyapı henüz "milestone 1"; sorumluluklar büyüdükçe durum ve kaynak yaşam döngüsü karışacak.
**Öneri:** Kaynak fabrikalarını `Context3DResources` gibi ayrı bir yere al (veya en azından bölümleri net ayır); kaynak sınıflarının alanlarını private yap.

---

## 6. Null kontrolü tutarsızlıkları

### NK1 - Aynı "zorunlu parametre" kuralı sınıfa göre değişiyor [ORTA]
**Yer ve durum:**
| Yer | Null davranışı |
| --- | --- |
| `DisplayObjectContainer.as:113` | `addChildAt(null)` -> TypeError #2007 (doğru) |
| `DisplayObjectContainer.as:152-158` | `removeChild(null)` -> ArgumentError #2025 |
| `TextField.as:130-133` | `text = null` -> TypeError #2007 |
| `TextField.as:152-158`, `:175-181` | `appendText(null)`, `replaceText(..., null)` -> #1009 |
| `Loader.as:63` | `load(null)` -> sessizce boş MovieClip |
| `URLLoader.as:38`, `URLStream.as:25`, `Sound.as:52`, `FileStream.as:25` | null -> #1009 (`request.url`, `stream.url`, `file.nativePath`) |
| `File.as:89` | `copyTo(null)` -> ArgumentError ama mesaj #2007 |
**Sorun:** Flash'ın #2007 sözleşmesi bazı sınıflarda doğru, bazılarında farklı hata türü, bazılarında hiç yok.
**Neden önemli:** Oyunlar hatayı türüne göre yakalıyor; #1009 ile #2007 farklı yollara gider, hata mesajı da teşhisi zorlaştırır.
**Öneri:** Tüm giriş noktalarında `if (x == null) throw new TypeError("Error #2007: Parameter x must be non-null.", 2007);` (veya as2c tip dönüşümünde merkezi kontrol).

### NK2 - `RegExp` bayrak null'ı [ORTA]
**Yer:** `RegExp.as:28-35`, `:42-49`.
**Sorun:** `new RegExp(/a/, null)` -> `flags != ""` doğru -> `init(..., null)` -> `flags.indexOf` #1009. `new RegExp(null)` ise `/null/` üretir.
**Neden önemli:** Aynı parametrenin null'ı iki yolda iki farklı sonuç/hata veriyor.
**Öneri:** `flags = flags == null ? "" : flags;` ve RegExp'ten kopyalamada `arguments.length` ile ayırt et (bilinen LIB-07 ile birlikte).

### NK3 - `TextFormat.mergeFrom(null)` / `defaultTextFormat = null` [DÜŞÜK]
**Yer:** `flash/text/TextFormat.as:46-66`; çağıran `TextField.as:84-93`.
**Sorun:** Null, #1009 ile patlar.
**Neden önemli:** Flash #2007 atar; oyun formatı temizlemek için null atarsa farklı hata alır.
**Öneri:** `if (f == null) throw new TypeError(...2007);` ya da null'ı "hiçbir şeyi değiştirme" olarak kabul et (Flash davranışı doğrulanmalı).

### NK4 - Ses API'sinde null dönüşümü [DÜŞÜK]
**Yer:** `SoundMixer.as:18-21`, `SoundChannel.as:50-58`.
**Sorun:** `soundTransform = null` -> #1009.
**Neden önemli:** Flash #2007 verir; ses kodunda tek bir hata türü beklenmeli.
**Öneri:** Null kontrolü ekle; `SoundMixer.soundTransform` getter'ı iç nesneyi döndürdüğü için ayrıca kopya döndür (bkz. API6).

### NK5 - Kapatılmış `FileStream` üzerinde işlem [ORTA]
**Yer:** `flash/filesystem/FileStream.as:48-66`.
**Sorun:** `close()` sonrası `bytes = null`; `read*`/`write*`/`truncate` -> #1009. AIR `IOError #2030` atar.
**Neden önemli:** Kaydetme hatası yakalayan kod yanlış hata türü görür; ayrıca `close()` yazma başarısızlığını yok sayar (`:43`).
**Öneri:** Her metotta `if (bytes == null) throw new IOError("Error #2030: End of file was encountered.", 2030);` ve `close()`'ta `NativeFile.writeData` sonucunu kontrol et (`SharedObject.as:118-119` gibi).

### NK6 - `Context3D` / `Texture` sessiz no-op [DÜŞÜK]
**Yer:** `Context3D.as:160-164` (back buffer yoksa `drawTriangles` sessiz dönüş), `Texture.as:23-27` (`uploadFromBitmapData(null)` sessiz).
**Sorun:** Geçersiz durum hata vermiyor, sessizce hiçbir şey yapmıyor.
**Neden önemli:** Yanlış sırada kurulum yapan oyun boş ekranla kalır, hata mesajı görmez.
**Öneri:** En azından `ADAPTATION:` yorumu; mümkünse Flash'ın hata kimliğiyle (`#3698` vb.) fırlat.

### NK7 - `QName` iki argümanda `undefined` [DÜŞÜK]
**Yer:** `QName.as:12-19`.
**Sorun:** `b === undefined` kontrolü tek argümanlı yola düşürür; `new QName("ns", undefined)` ilk argümanı kaybeder. `uri` null da olabiliyor.
**Neden önemli:** `arguments.length` ile ayırt etmemek sessiz veri kaybı.
**Öneri:** `arguments.length < 2` kullan; `uri` için null/"" kararını tek noktaya yaz.

### NK8 - `SharedObject` public kurucu, `_name` null [DÜŞÜK]
**Yer:** `SharedObject.as:26-29`, `:114-121`.
**Sorun:** `new SharedObject()` doğrudan kurulabiliyor; `flush()` `_name = null` ile C'ye gidiyor ve C adı "" sayıp `.sol` dosyasına yazıyor.
**Neden önemli:** Flash'ta bu kurucu erişilebilir değil; yanlış kullanım sessizce tuhaf bir dosya yaratır.
**Öneri:** Kurucuyu `internal`/`private` yap veya `flush` başında `_name == null` kontrolü.

### NK9 - `TimerQueue` NaN/Infinity gecikmeyi kabul ediyor [ORTA]
**Yer:** `TimerQueue.as:12-17`; `Timer.as:19-20` ise aynı değerleri reddediyor.
**Sorun:** `Math.max(NaN, 1)` = NaN; kayıt hiç ateşlenmez ve silinmez (bilinen LIB-11). `Timer` aynı değeri RangeError ile reddediyor.
**Neden önemli:** İki zamanlayıcı yolu aynı parametreye farklı davranıyor; sızıntı sessiz.
**Öneri:** `isFinite(delay) && delay > 1 ? delay : 1`; tek bir doğrulama yardımcısı.

---

## 7. Adobe AS3 API uyumu

### API0 - Salt-okunur Flash üyeleri `public var` olarak açık [YÜKSEK]
**Yer (örnekler):**
- `flash/events/Event.as:45-47` `target`, `currentTarget`, `eventPhase`
- `flash/display/Stage.as:11-12` `stageWidth`, `stageHeight`
- `flash/display/LoaderInfo.as:15-28` `width`, `height`, `content`, `loader`, `applicationDomain`, `bytes`...
- `flash/events/MouseEvent.as:16-17` `stageX`, `stageY`
- `flash/display/MovieClip.as:93-96` `currentLabel`, `currentFrameLabel`, `currentScene`, `scenes`
- `flash/media/SoundChannel.as:19-20` `leftPeak`, `rightPeak`
- `flash/media/Video.as:10-13` `deblocking`, `smoothing`, `videoWidth`, `videoHeight`
- `flash/display/Stage3D.as:12-15` `context3D`, `x`, `y`, `visible`
- `flash/display3D/textures/Texture.as:11-14` `bitmapData`, `width`, `height`, `format`
- `flash/display3D/Program3D.as:9-10`, `IndexBuffer3D.as:9`, `VertexBuffer3D.as:10` ham veri alanları
**Sorun:** Adobe'de getter (çoğu setter'sız) olan üyeler değiştirilebilir alan.
**Neden önemli:** Oyun kodu yazar, motor durumu ile alan ayrışır (ör. `stage.stageWidth = 100` hiçbir şeyi yeniden boyutlandırmaz); `Event.target` değiştirilirse dispatch yolu bozulur. API kaydı da bunları `"field"` olarak sayıyor.
**Öneri:** Özel geri alan + getter; setter yalnız Adobe'de varsa. Motor erişimi için `internal` metot veya C `dyn_set`.

### API1 - İlan edilmiş ama hiçbir yerde uygulanmayan alanlar [YÜKSEK]
**Yer (gruplar):**
- `Stage.as:13-35` - `frameRate` dışında hepsi etkisiz (C yalnız `frameRate`'i okuyor): `scaleMode`, `align`, `quality`, `displayState`, `stageFocusRect`, `fullScreen*`, `mouseChildrenEnabled`, `showDefaultContextMenu`, `allowsFullScreen*`, `contentsScaleFactor`, `orientation`, `deviceOrientation`, `autoOrients`, `softKeyboardRect`, `wmodeGPU`, `colorCorrection*`, `color`.
- `TextField.as:26-45` - `antiAliasType`, `gridFitType`, `sharpness`, `thickness`, `embedFonts`, `condenseWhite`, `mouseWheelEnabled`, `alwaysShowSelection`, `useRichTextClipboard`, `styleSheet`.
- `DisplayObject.as:180-189` - `filters` (yalnız `BitmapFilter.as:2-3`'te genel olarak belgelenmiş), `cacheAsBitmap`, `opaqueBackground`, `accessibilityProperties`, `z`, `scaleZ`, `rotationX/Y/Z`, `scale9Grid`.
- `Sprite.as:5-8`, `SimpleButton.as:26-28`, `InteractiveObject.as:6-12` - `buttonMode`, `useHandCursor`, `hitArea`, `soundTransform`, `doubleClickEnabled`, `tab*`, `focusRect`, `contextMenu`, `needsSoftKeyboard`.
- `SoundTransform.as:7-10` - `leftToLeft`, `leftToRight`, `rightToLeft`, `rightToRight` (backend yalnız `volume`/`pan` okuyor).
- Dağınık: `Sound.as:32-34` (`isBuffering`, `isURLInaccessible`), `SoundMixer.as:9-11`, `Video.as:10-11`, `ShaderFilter.as:13-16`, `HTTPStatusEvent.as:9-10`, `TransformGestureEvent.as:21`, `TouchEvent.as:18-19`.
**Sorun:** Alanlar derleniyor, atanıyor, çoğu zaman okunmuyor; motor tarafında karşılığı yok.
**Neden önemli:** AGENTS.md:25 sapmaların `ADAPTATION:` yorumu istediğini söylüyor; burada ne yorum ne davranış var. Oyun "ayarladım" sanıyor, hiçbir şey değişmiyor.
**Öneri:** Ya uygula ya her alanın yanına tek satır `// ADAPTATION: <sebep>`; API kaydında `"inert"` durumu.

### API2 - Adobe imzası yerine `Object` / `*` [ORTA]
| Yer | Şimdi | Adobe |
| --- | --- | --- |
| `Loader.as:63` | `context:Object` | `LoaderContext` |
| `Loader.as:96` | `bytes:Object`, `context:Object` | `ByteArray`, `LoaderContext` |
| `LoaderInfo.as:21,23,28` | `loader:Object`, `applicationDomain:Object`, `bytes:Object` | `Loader`, `ApplicationDomain`, `ByteArray` |
| `ApplicationDomain.as:47` | `domainMemory:Object` | `ByteArray` |
| `LoaderContext.as:7,11` | `securityDomain:Object`, `requestedContentParent:Object` | `SecurityDomain`, `DisplayObject` |
| `Stage.as:23,32` | `fullScreenSourceRect:Object`, `softKeyboardRect:Object` | `Rectangle` |
| `TextField.as:44` | `styleSheet:Object` | `StyleSheet` |
| `InteractiveObject.as:11` | `contextMenu:Object` | `ContextMenu` |
| `Sprite.as:8`, `SimpleButton.as:28` | `soundTransform:Object` | `SoundTransform` |
| `FileReference.as:17` | `data:Object` | `ByteArray` |
| `Sound.as:34,149` | `id3:Object`, `extract(target:Object...)` | `ID3Info`, `ByteArray` |
| `ExtensionContext.as:21` | `getExtensionDirectory():Object` | `File` |
| `NativeFile.as:22-23` | `hexOf(bytes:*):String`, `bytesOfHex(...):*` | C: `Any`/`const char*` (bkz. Bölüm 8) |
**Sorun:** Derleyici tip denetimi kayboluyor.
**Neden önemli:** Yanlış tip çalışma anında #1009'a dönüşür; IDE tamamlama/otomatik yeniden adlandırma çalışmaz.
**Öneri:** Adobe imzasını birebir kullan; eksik sınıf (`ID3Info`, `StyleSheet`) için en azından yorum ekle.

### API3 - Eksik üyeler: en büyük boşluklar [ORTA]
| Sınıf | En önemli eksikler | Not |
| --- | --- | --- |
| `TextField` | `getCharIndexAtPoint`, `getCharBoundaries`, `getLineIndexAtPoint`, `getParagraphLength`, `getFirstCharInParagraph`, `replaceSelectedText`, statik `isFontCompatible` | `htmlText` getter'ı düz metin döndürüyor (`:183-186`); `setTextFormat` aralığı yok sayıyor (belgelenmiş) |
| `DisplayObject` | `blendShader` getter, `cacheAsBitmapMatrix` (mobil), `metaData` (AIR) | `getRect` = `getBounds` (`:494-497`), Flash'ta çizgileri dışlar; `hitTestPoint` `shapeFlag`'i yok sayıyor (`:523-528`) |
| `DisplayObjectContainer` | `stopAllMovieClips()` | tek büyük eksik |
| `MovieClip` | `currentLabels`, gerçek `addFrameScript`, `stopAllMovieClips` | `enabled` etkisiz |
| `Sprite` | `dropTarget`, `startTouchDrag`/`stopTouchDrag` | `startDrag`/`stopDrag` boş (`:44-45`) |
| `Stage` | `assignFocus`, `setAspectRatio`, `setOrientation`, `nativeWindow`/`stageVideos` (AIR) | `focus` düz alan, olay göndermiyor (bilinen E1) |
| `Event` | `formatToString`, `copyFrom`, çok sayıda sabit | `CONTEXT3D_CREATE` yok; `Stage3D.as:30` düz `"context3DCreate"` string'i kullanıyor |
| `MouseEvent` | `updateAfterEvent`, `isRelatedObjectInaccessible`, gerçek `stageX/stageY` | `stageX/Y` hiç hesaplanmıyor (`:16-17`) |
| `KeyboardEvent` | `updateAfterEvent`, `KEY_LOCATION_*` sabitleri | |
| `LoaderInfo` | `COMPLETE/INIT/OPEN/PROGRESS/UNLOAD/HTTP_STATUS/IO_ERROR/SECURITY_ERROR` sabitleri, `uncaughtErrorEvents` | bütün sabitler yok |
| `Graphics` | `drawTriangles`, `beginShaderFill`; `GraphicsGradientFill`/`GraphicsShaderFill` sınıfları yok | `drawPath` `winding`'i yok sayıyor (`:213-238`) |
| `Matrix3D` | `decompose`, `recompose`, `interpolate`, `interpolateTo`, `pointAt`, `copyColumnFrom/To`, `copyRowFrom/To`, `copyToMatrix3D` | 10 metot |
| `Utils3D` | `pointTowards` gerçek hesap | `:27-30` sadece `mat.clone()` döndürüyor |
| `Transform` | `matrix3D`/`perspectiveProjection` varsayılanları; `getRelativeMatrix3D` argümanı | `:21-25`, `:12-13` null döndürüyor |
| `Sound` | `loadCompressedDataFromByteArray`, gerçek `extract` | `extract` `:149-153` yalnız statik alanı kuruyor |
| `URLStream` | `readBoolean/Byte/Double/Float/MultiByte/Object/Short/UnsignedInt/UnsignedShort/UTF` | `readUTFBytes` ve birkaç sayı okuyucusu var |
| `XMLNode` | `cloneNode`, `insertBefore`, `removeNode`, `previousSibling`/`nextSibling`, `localName`, `namespaceURI`, `prefix`, `getNamespaceForPrefix`, `getPrefixForNamespace` | `XMLDocument` sınıfı da yok |
| `TextBlock` / `TextLine` / `ElementFormat` / `TextElement` / `FontDescription` | FTE'nin büyük kısmı | `TextBlock.createTextLine` tüm kalan metni tek satıra koyuyor (bilinen T1); `releaseLines` argümanları yok sayıyor (`:33-37`) |
| `Context3D` | `backBufferWidth/Height`, `maxBackBufferWidth/Height`, `createCubeTexture`, `setColorMask`, `setProgramConstantsFromByteArray` | kaynak sınıflarının kurucuları da public olmamalı |
| `SharedObject` | `getRemote` gerçek, `send`/`connect`/`close`/`setDirty`, alias geri yükleme | `:109-138` iskelet |
| `File` / `FileStream` | async API'ler, `getDirectoryListing`, `readObject`/`writeObject`, çoğu sayısal okuyucu/yazıcı | bilinen LIB-17 |
| `Keyboard` | `UNDO`, `REDO`, `FIND`, `HELP`, `MODIFIER` | |
| `GameInput` | `getDeviceAt`, `getDevices` | |

**Neden önemli:** Kütüphane bilinçli olarak kısmi (yalnız oyunun adlandırdığı sınıflar çevriliyor). Ama eksik üye, oyun onu kullandığında derleme anında görünür olmalı; sessiz yanlış sonuçtan iyidir.
**Öneri:** Eksikleri `missing_flash_api.csv` ile tutarlı işaretle; "var ama etkisiz" olanları (API1) öncelikle düzelt.

### API4 - İç yardımcılar Flash ad alanında ve API kaydında [ORTA]
**Yer:** `JSONParser.as:3-4` (varsayılan paket), `URICodec.as:3-5`, `flash/utils/TimerQueue.as:4-6`, `flash/events/ListenerEntry.as:1-5`, `flash/media/SwfSound.as:5-9`, `flash/display/KongregateOffline.as:7-9`, `KongregateOfflinePart.as:3-8`, `SoftKeyboard.as:4-6`.
**Kanıt:** `tools/api_registry/build.py:48-58` her public sınıfı kaydediyor; `tools/api_registry/flash_api.json:369` (`JSONParser`), `:1045` (`URICodec`), `:2047` (`KongregateOffline`), `:3779` (`ListenerEntry`), `:5702` (`SwfSound`), `:8181` (`TimerQueue`); `Loader` üyeleri arasında `decodePng`/`isPicture`/`swfFrames` `:2202-2213`.
**Sorun:** İç yardımcılar genel `flash.*` ad alanında ve "implemented Flash API" gibi kayıtlı. README.md:313-318 "oyunun aynı adlı sınıfı kazanır" diyor.
**Neden önemli:** Oyun `flash.utils.TimerQueue` adında kendi sınıfını tanımlarsa motorun zamanlayıcısı bozulabilir; API raporu Flash yüzeyini olduğundan geniş gösterir.
**Öneri:** Yardımcıları `flashporter.internal` gibi bir pakete taşı ya da `internal` yap; registry'de `"internal": true` ayrımı.

### API5 - Event ailesi [ORTA]
**Yer:** `flash/events/Event.as:7-40` (yaklaşık 34 sabit), `:42-50` (public hedef alanları), `:59-62`, `:86-89`.
**Sorun:** Adobe'deki onlarca sabit yok (ör. `CONTEXT3D_CREATE`, `COPY`, `CUT`, `PASTE`, `SELECT_ALL`, `FRAME_LABEL`, `TAB_*`, `VIDEO_FRAME`, `WORKER_STATE`, `DRM_*`, `MEDIA_*`, `MICROPHONE_*`, `MONITORING_*`); `formatToString`/`copyFrom` yok; alt sınıflar `toString`'i ezmiyor; `IOErrorEvent.as:4` `ErrorEvent` yerine `Event`'ten türüyor.
**Neden önemli:** `Stage3D.as:30` bile sabiti bulamadığı için düz string kullanıyor; `is ErrorEvent` kontrolü IO hatalarında yanlış.
**Öneri:** Event'i Adobe imzasına göre tamamla; sabitleri kullan; `IOErrorEvent extends ErrorEvent` (bilinen V1).

### API6 - Tek tük API tutarsızlıkları [DÜŞÜK]
- `Sound.as:92-93`: `bytesLoaded:uint` ama `bytesTotal:int`.
- `TextField.as:45` `scrollH` düz alan, `scrollV` (`:458-461`) sınırlıyor.
- `flash/display/Bitmap.as:11,21-22`: `bitmapData` public alan; yeni bitmapData GPU'ya `stageBitmap` ile kaydedilmiyor.
- `flash/display/Shader.as:12,20-24`: `byteCode` getter yok.
- `flash/text/Font.as:29`: `hasGlyphs` her zaman `true`.
- `flash/text/engine/FontDescription.as:24`: `isDeviceFontCompatible` her zaman `true`.
- `flash/geom/PerspectiveProjection.as:6,12-20`: `projectionCenter` düz alan, `focalLength` accessor ve sabit 250 kullanıyor.
- `flash/geom/Transform.as:12-13,21-25`: `matrix3D`/`perspectiveProjection` varsayılan null (Flash'ta asla null değil).
- `flash/geom/Vector3D.as:30,58`: `crossProduct` `w=1` üretirken diğer işlemler `w`'yi yok sayıyor; `project()` `w=0` kontrolsüz.
- `Date.as:173,315`: geçersiz tarihte `getTimezoneOffset` 0, `toLocaleTimeString` "NaN:NaN:NaN"; `toJSON` yok (bilinen D-07).
- `flash/net/SharedObject.as:123-127`: `clear()` diske hemen yazıyor (Flash'ta `flush` beklenir), `CLEAR` olayı yok.
- `flash/net/FileReference.as:31,36`: `browse` true dönüp `CANCEL` planlıyor; `cancel()` boş, planlanan olayı iptal edemiyor.
- `flash/filesystem/File.as:54-57`: `exists` yalnız varlığı sınamak için dosyanın tamamını `NativeFile.readData` ile okuyor; büyük kayıtta her çağrı SD kartı yoruyor. `NativeFile.exists` (C) ekle.

---

## 8. `lib_native` bildirimleri ve C başlıkları

### LN1 - İmza uyuşmazlığı bulunmadı, ama senkron elle [ORTA]
**Yer:** `lib_native` altındaki 15 dosyanın tamamı; karşılaştırılan başlıklar `as3/as3rt.h` (ör. `NativeFile_*` `:283-300`, `NativeReflect_publicVars` `:594`, `NativeWeak_*` `:595-597`, `NativeClasses_names` `:774`), `flash/flash.h:435-442`, `flash/filters.h:9-12,37-41`, `flash/text.h:47-55`, `flash/sound_backend.h:10-27`, `flash/stage3d.h:15-31`.
**Sorun:** Her bildirim C imzasının elle kopyası; `NativeFile.readBytes`, `hexOf`, `bytesOfHex`, `NativePicture.*`, `SoundBackend.*`, `TextRender.drawText` (21 parametre), `FilterNative.*`, `GraphicsRaster.*` ve `Stage3DRender.*` dahil hepsi eşleşiyor.
**Neden önemli:** C tarafında bir parametre `int32_t`'den `Number`'a dönerse sembol adı aynı kaldığı için link aşaması hata vermez; AS3 bildirimi eski tipte kalır ve değer sessizce kesilir. Bu yüzden uyuşmazlığın elle değil otomatik yakalanması gerekir.
**Öneri:** `lib_native` bildirimlerini C başlıklarından üreten küçük bir script ya da `run_tests.py` içinde imza karşılaştırması (isim, parametre sayısı, temel tip sınıfı).

### LN2 - Aşırı gevşek dönüş tipleri [DÜŞÜK]
**Yer:** `NativeFile.as:22` `hexOf(bytes:*):String` (C `const char *`, ByteArray değilse `NULL` dönebilir), `:23` `bytesOfHex(...):*` (C `Any`, normalde ByteArray veya null).
**Sorun:** Parametre `*`, dönüş `*`/dar `String`.
**Neden önemli:** `hexOf`'a String geçirilirse C null döner ve AS3 tarafı bunu `String` sanır; `bytesOfHex` sonucu `ByteArray` bekleyen koda tip denetimsiz girer.
**Öneri:** `hexOf(bytes:ByteArray):String`, `bytesOfHex(...):ByteArray` ve null durumunu yorumla belirt.

### LN3 - Bildirimler beş ayrı C başlığına dağılmış [DÜŞÜK]
**Yer:** `GraphicsRaster.as` -> `flash/filters.h:9-12` (çizim olmasına rağmen filtre başlığında); `NativePicture.as` -> `flash/flash.h:435-442`; `SoundBackend.as` -> `flash/sound_backend.h`; `TextRender.as` -> `flash/text.h`; `Stage3DRender.as` -> `flash/stage3d.h`.
**Sorun:** AS3 dosyasından C tanımına tek bakışta gidilemiyor; `GraphicsRaster`'ın yeri özellikle yanıltıcı.
**Öneri:** Her `lib_native` dosyasının başlığına "C: <dosya>:<satır aralığı>" yaz; `GraphicsRaster`'ı `flash/raster.h`'a taşı (C tarafı işi).

### LN4 - C'de olup AS3'te bildirilmeyen fonksiyonlar [DÜŞÜK]
**Yer:** `as3rt.h:295-297` (`NativeFile_writeWaiting`, `settle`, `unsaved`), `:277` (`NativeText_setScreen`), `sound_backend.h:18` (`SoundBackend_skipSong`), `as3rt.h:293-294` (`NativeFile_wake`/`guard`).
**Sorun:** Bilinçli olarak AS3'e açılmayan C fonksiyonları var; hangilerinin açık, hangilerinin motor içi olduğunun kaydı yok.
**Neden önemli:** Yeni bir AS3 bildirimi ekleyen kişi aynı işi ikinci kez yazabilir veya motor içi bir fonksiyonu yanlışlıkla oyun API'si yapabilir.
**Öneri:** `lib_native/README` veya her dosyanın başlığında "yalnız C" listesi; mümkünse bunları `as3rt_internal.h`'a taşı.

### LN5 - Stub gövdeleri makul varsayılan döndürüyor [DÜŞÜK]
**Yer:** `NativeClock.as:6` (`return 0`), `SoundBackend.as:8-17` (`-1`, `false`, `0`, `true`), `TextRender.as:10-17`, `Stage3DRender.as:10-18` (boş gövdeler).
**Sorun:** Bu gövdeler çevrilmiş kodda çalışmıyor (çağrılar C fonksiyonuna yönlendiriliyor); ama bir gün yönlendirme kaçarsa sessizce yanlış değer döner.
**Neden önemli:** `exists` false, `finished` true, `length` 0 gibi "makul" yalanlar hatayı gizler; `throw` ise hemen görünür.
**Öneri:** Gövdelere `throw new Error("native declaration called");` koy (veya en azından `ADAPTATION:` yorumu); gerçek yönlendirmenin testi zaten var.

---

## 9. Doğrulanmayanlar / kapsam notları

- `TextField.as`'ın eksik `Point` importuyla gerçekten derlenip derlenmediği denenmedi; `as2c` genel ad çözümü kabul ediyor olabilir. Adobe ASC/mxmlc bu dosyayı reddeder.
- Birkaç null sözleşmesi (ör. `EventDispatcher.removeEventListener(null)`, `TextFormat.mergeFrom(null)`) için Flash Player'ın tam davranışı kaynaklardan doğrulanmadı; öneriler "Flash büyük olasılıkla #2007 atar" varsayımına dayanıyor.
- `for each` üzerinde `null` (Loader.as:297) davranışı bu çalışma ortamında test edilmedi.
- `RegExp` ve `SharedObject.decode` özyineleme derinliği bilinen raporlarda (LIB-04, LIB-05) ayrıntılı; burada yalnız yapısal etkisi ele alındı.
- 3B altyapı (`flash/display3D`, `Stage3D`, `Stage3DRender`) inceleme sırasında eklendi ve "milestone 1" durumunda; oradaki boşluklar bilinçli iskelet olabilir, bu rapor yalnız yapısal kaliteyi (public alanlar, sessiz parametre atma) işaret ediyor.

---

## 10. En önemli 10 düzeltme

1. **`TextField`'i böl** (`TextField.as`, 834 satır) - layout / seçim-imleç / HTML / çizim ayrı sınıflara; eksik `flash.geom.Point` importunu ekle (`:518`, `:583`, `:594`).
2. **`DisplayObject`'te matris ve sınır matematiğini tekilleştir** - `localMatrix`/`localNow`/`addBoundsAsChild`/`addBoundsLocal` tek kaynağa (`DisplayObject.as:235-243, 294-304, 408-434`); `globalToLocal` ters matrisi `invertMatrix` ile paylaşsın; statik scratch alanlarını kaldır (`:292-293`, `:356-358`, `:437`).
3. **Source-over formülünü tek yere indir** - `BitmapFilter.as:83-93`, `TextField.as:821-832`, `Graphics.as:380-398` -> tek `Color32.over`.
4. **`RegExp`'i böl ve `_s`'nin çift rolünü kaldır** (`RegExp.as:22-26, 307-362, 426-680`) - `RegExpParser`, `RegExpMatcher`, `UnicodeFold`, `RegExpStringOps`; ölü üçlü operatörü (`:576`) ve ulaşılamaz `escapeCode` dallarını (`:188-189`) sil.
5. **`EventDispatcher`'da `_listeners` için `Dictionary` kullan** (`EventDispatcher.as:14,27`) - `"constructor"` gibi bir olay tipi prototip üyesini dinleyici listesi sanıp çöküyor; `fireListeners`/`fireOne` tek `invoke`'a insin (`:77-131`).
6. **Event API'sini Adobe'ye göre kapat** - `formatToString`, `copyFrom`, eksik sabitler (`Event.as:7-40`), `target/currentTarget/eventPhase` salt-okunur (`:45-47`), alt sınıf `clone`'larında alan kaybını düzelt (`AsyncErrorEvent.as:15-18` vb.), `IOErrorEvent extends ErrorEvent` (`IOErrorEvent.as:4`).
7. **Etkisiz alanlar için tek politika uygula** - ya gerçekleştir ya `ADAPTATION:` yaz (AGENTS.md:25): `Stage.as:13-35`, `TextField.as:26-45`, `DisplayObject.as:180-189`, `Sprite.as:5-8`, `InteractiveObject.as:6-12`, `SoundTransform.as:7-10`.
8. **`SharedObject`'yi sadeleştir** - ölü alanları (`:15-23`) ve işlevsiz `registerClassAlias`'ı kaldır/düzelt; serileştirmeyi ayır ve `decode`'a sınır kontrolü ekle (`:186-233`); `fileName/encode/decode` gibi iç yardımcıları `internal` yap (`:39,146,186`).
9. **`Loader`'dan PNG ve SWF ayrıştırmayı çıkar** - `PngImageDecoder`, `SwfHeader`; `load`/`loadBytes` `context` parametresini uygula ya da belgele (`Loader.as:63,96`); iki `IOError` bloğunu birleştir (`:72-89`).
10. **`lib_native` senkronunu otomatikleştir ve iç yardımcıları Flash ad alanından çıkar** - C başlıklarından üretilen/karşılaştırılan imzalar (Bölüm 8); `TimerQueue`, `JSONParser`, `SwfSound`, `KongregateOffline`, `ListenerEntry` gibi sınıfları `flashporter.internal`'a taşı ve API kaydında `internal` işaretle (`tools/api_registry/build.py:48-58`).
