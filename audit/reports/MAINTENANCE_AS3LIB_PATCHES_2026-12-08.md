# AS3 Kütüphanesi Bakım Yamaları (2026-12-08)

**Depo:** `C:\Users\furka\Documents\GitHub\flashporter` (HEAD `02cb918` + çalışma ağacı)
**Kaynak rapor:** `audit/reports/QUALITY_AS3LIB_2026-12-08.md`
**Kapsam:** `tools/as2c/lib/` altındaki AS3 Flash kütüphanesi
**Durum:** Bu belge dışında hiçbir dosya oluşturulmadı veya değiştirilmedi; yamalar uygulanmadı.

> **2026-12-13 Durum:** P1–P8 yamalarının tamamı mevcut çalışma ağacında uygulanmış olarak doğrulandı (tekrar uygulanmamalı); durum `QUALITY_AS3LIB_2026-12-08.md` güncel durum tablosuna da işlendi.

**Yöntem:** Kalite raporundaki aday maddeler mevcut kaynakta yeniden okundu ve `grep` ile
doğrulandı. Aşağıdaki sekiz yama yalnız şu dört türdendir: (a) eksik `ADAPTATION:` yorumu,
(b) kesinlikle ölü özel alan, (c) kanıtlanabilir biçimde aynı küçük mantık, (d) kodla çelişen yorum
düzeltmesi. Dev sınıf bölmeleri, matris tekilleştirmesi ve paylaşılan değiştirilebilir statikler
bilinçli olarak dışarıda bırakıldı: bunlar yama değil tasarım gerektirir.

**Uygulama notu:** Yamalar depo kökünden `git apply` ile uygulanır. Sekiz hedef dosyanın hepsi LF
satır sonludur. `DisplayObject.as` ve `DisplayObjectContainer.as` çalışma ağacında başka
değişiklikler de taşıyor; yamalar mevcut hâle göre yazıldı. Uygulamadan sonra
`python tools/as2c/tests/run_tests.py` çalıştırılmalıdır (AGENTS.md:23).

---

## Özet

| # | Yama | Dosya:satır | Tür |
| --- | --- | --- | --- |
| P1 | `SoundChannel.leftPeak/rightPeak` | `flash/media/SoundChannel.as:19-20` | `ADAPTATION:` |
| P2 | `Timer` başlığı | `flash/utils/Timer.as:1-3` | Yorum düzeltmesi |
| P3 | `registerClassAlias` yorumu | `flash/net/registerClassAlias.as:1-2` | Yorum düzeltmesi |
| P4 | `getObjectsUnderPoint` yorumu | `flash/display/DisplayObjectContainer.as:80-81` | Yorum düzeltmesi |
| P5 | `Capabilities` başlığı | `flash/system/Capabilities.as:1-3` | Yorum düzeltmesi |
| P6 | `DisplayObject._blendShader` | `flash/display/DisplayObject.as:177-179` | Ölü özel alan |
| P7 | `Video` boyut alanları | `flash/media/Video.as:10-22` | Ölü özel alan + `ADAPTATION:` |
| P8 | `Loader` iki `IOError` bloğu | `flash/display/Loader.as:72-89` | Tekrarlanan mantık |

Seçilen maddelerin hiçbiri mevcut ağaçta düzeltilmiş değildi; hepsi aşağıda yeniden doğrulandı.

---

## P1 - `SoundChannel.leftPeak` / `rightPeak`: eksik `ADAPTATION:`

**Yer:** `tools/as2c/lib/flash/media/SoundChannel.as:19-20`
**Tür:** Eksik `ADAPTATION:` yorumu (AGENTS.md:25)

**Bulgu (mevcut kodda doğrulandı):** İki alan yalnız burada tanımlıdır. Bütün depoda tek okuyucu
Flixel'dir (`tools/flixel_src/2.55/org/flixel/FlxSound.as:231-232`, `amplitudeLeft/Right`); yazan
hiçbir kod yoktur. Ses backend'i tepe değer üretmediği için değerler hep `0` kalır; Flixel'in ses
genliği de hep 0 olur. Sapma hiçbir yorumla açıklanmamış.

**Yama:**

```diff
--- a/tools/as2c/lib/flash/media/SoundChannel.as
+++ b/tools/as2c/lib/flash/media/SoundChannel.as
@@ -15,8 +15,9 @@
 		// what the backend was given last (volume with the master's, pan): the same again is not sent
 		// (Flixel sets it every frame: 27 906 of 27 963 were repeats; audit CALLBACK_CARPISMA_FONT_SES)
 		private var _sentVolume:Number = -1;
 		private var _sentPan:Number = 0;
+		// ADAPTATION: the sound backend gives no peak level: both stay 0 (FlxSound's amplitude is 0).
 		public var leftPeak:Number = 0;
 		public var rightPeak:Number = 0;
 
 		public function SoundChannel()
```

**Doğrulama:** `python tools/as2c/tests/run_tests.py` ve FlxSound genliği okuyan bir sahne:
`leftPeak`/`rightPeak` hâlâ `0` dönmeli (kod değişmedi, yalnız yorum eklendi).

---

## P2 - `Timer` başlığı var olmayan bir doğrulamayı anlatıyor

**Yer:** `tools/as2c/lib/flash/utils/Timer.as:1-3`
**Tür:** Kodla çelişen yorum

**Bulgu (mevcut kodda doğrulandı):** Başlık "#2007 negative repeatCount (RangeError)" diyor. Oysa
kurucu (`:16-23`) ve `repeatCount` setter'ı (`:39-44`) yalnız `delay` için #2066 atar; `repeatCount`
hiç kontrol edilmez. `fire()` (`:76`) `_repeatCount > 0` koşuluna baktığı için negatif değer `0` gibi
sonsuz tekrara yol açar. Bu bir davranış eksiğidir; bu yama yalnız yorumu gerçeğe getirir ve sapmayı
`ADAPTATION:` ile belgeler (kontrolü eklemek ayrı bir davranış düzeltmesidir).

**Yama:**

```diff
--- a/tools/as2c/lib/flash/utils/Timer.as
+++ b/tools/as2c/lib/flash/utils/Timer.as
@@ -1,4 +1,5 @@
 // flash.utils.Timer: TimerEvent.TIMER every `delay` ms (through TimerQueue, one per frame at most),
-// TIMER_COMPLETE after repeatCount timers (0: forever). Errors: #2066 negative / infinite delay,
-// #2007 negative repeatCount (RangeError).
+// TIMER_COMPLETE after repeatCount timers (0: forever). Error: #2066 negative / infinite delay.
+// ADAPTATION: repeatCount is not range-checked: a negative value repeats forever like 0 (Flash
+// throws RangeError #2007).
 package flash.utils
```

**Doğrulama:** `T_AuditLoaderTimer` testini çalıştır; negatif `repeatCount` ile Timer hâlâ hata
atmadan TIMER göndermeye devam etmeli (yorum artık gerçek davranışı yazıyor).

---

## P3 - `registerClassAlias` var olmayan bir metoda atıf yapıyor

**Yer:** `tools/as2c/lib/flash/net/registerClassAlias.as:1-2`
**Tür:** Kodla çelişen yorum

**Bulgu (mevcut kodda doğrulandı):** Yorum "the alias is remembered for getClassByAlias" diyor;
`getClassByAlias` depoda yalnız bu yorumda geçer, hiçbir tanımı yoktur. `SharedObject.aliases`
haritası da yalnız `registerClassAlias` içinde yazılır, hiçbir yerde okunmaz. `SharedObject.as:7`
zaten "typed object comes back as a plain Object" sapmasını kabul ediyor; eksik olan, bu fonksiyonun
yanındaki açıklamadır.

**Yama:**

```diff
--- a/tools/as2c/lib/flash/net/registerClassAlias.as
+++ b/tools/as2c/lib/flash/net/registerClassAlias.as
@@ -1,3 +1,4 @@
-// flash.net.registerClassAlias: SharedObject keeps the plain data of objects (SharedObject.as); the
-// alias is remembered for getClassByAlias.
+// flash.net.registerClassAlias: the alias is stored in SharedObject.aliases, but nothing reads it
+// back: a saved typed object comes back as a plain Object (SharedObject.as).
+// ADAPTATION: getClassByAlias and the alias restore of saved objects are not implemented.
 package flash.net
```

**Doğrulama:** `T_AuditSave` / `T_SharedObjectBytes`: alias kaydedilmiş bir nesne okunduğunda yine
düz `Object` dönmeli; yama yalnız yorumu düzeltir.

---

## P4 - `getObjectsUnderPoint` yorumu kodun tersini söylüyor

**Yer:** `tools/as2c/lib/flash/display/DisplayObjectContainer.as:80-81`
**Tür:** Kodla çelişen yorum

**Bulgu (mevcut kodda doğrulandı):** Yorum "the deepest first under each child" diyor. Kod ise
(`:85-91`) her çocuk için önce `out.push(c)` yapar, sonra çocuğun içine iner: yani ebeveyn, kendi
çocuklarından önce gelir. Ayrıca `hitTestPoint` (`DisplayObject.as:524-528`) yalnız sınır kutusuna
bakar; görünürlük ve maske denetlenmez, bu yüzden "picture covers" yerine "hit box covers" doğrudur.

**Yama:**

```diff
--- a/tools/as2c/lib/flash/display/DisplayObjectContainer.as
+++ b/tools/as2c/lib/flash/display/DisplayObjectContainer.as
@@ -79,4 +79,5 @@
 
-		// flash.display.DisplayObjectContainer.getObjectsUnderPoint: every object whose picture covers
-		// the stage point, the deepest first under each child, in drawing order
+		// flash.display.DisplayObjectContainer.getObjectsUnderPoint: every object whose hit box covers
+		// the stage point (visible and mask are not checked), in drawing order; a child comes before
+		// the objects inside it
 		public function getObjectsUnderPoint(point:Point):Array
```

**Doğrulama:** `T_Display`: iç içe iki container'da dönüş dizisi önce dış, sonra iç container'ı
içermeli (kod değişmedi).

---

## P5 - `Capabilities` başlığı PC derlemesini vaat ediyor, sabitler 3DS

**Yer:** `tools/as2c/lib/flash/system/Capabilities.as:1-3`
**Tür:** Kodla çelişen yorum

**Bulgu (mevcut kodda doğrulandı):** Başlık "3DS / PC build" diyor; dosyadaki bütün sabitler 3DS
değerleridir (`os = "3DS"`, `cpuArchitecture = "ARM"`, `manufacturer = "as2c 3DS"`, 400×240) ve
hiçbir koşullu derleme yoktur. Depoda tek bir `Capabilities.as` vardır; PC koşucusu
(`platform/host`) da aynı sınıfı kullanır, yani PC'de de 3DS değerleri raporlanır. Değerleri
platforma bağlamak ayrı bir iştir; bu yama yalnız başlığı düzeltir ve sapmayı belgeler.

**Yama:**

```diff
--- a/tools/as2c/lib/flash/system/Capabilities.as
+++ b/tools/as2c/lib/flash/system/Capabilities.as
@@ -1,4 +1,5 @@
-// flash.system.Capabilities on the 3DS / PC build: a stand-alone player (playerType "StandAlone"),
-// no debugger; version in the Flash form "<platform> <major>,<minor>,<build>,<internal>" so code
-// that splits it keeps working; the screen is the 3DS top screen.
+// flash.system.Capabilities on the 3DS: a stand-alone player (playerType "StandAlone"), no debugger;
+// version in the Flash form "<platform> <major>,<minor>,<build>,<internal>" so code that splits it
+// keeps working; the screen is the 3DS top screen.
+// ADAPTATION: the values are fixed to the 3DS (os "3DS", ARM, 400x240); the PC build reports them too.
 package flash.system
```

**Doğrulama:** `T_FlashLib`: `Capabilities.os` hâlâ `"3DS"` ve `version` bölünmesi aynı olmalı; yalnız
başlık yorumu değişir.

---

## P6 - `DisplayObject._blendShader` yalnız yazılan ölü özel alan

**Yer:** `tools/as2c/lib/flash/display/DisplayObject.as:177-179`
**Tür:** Ölü özel alan

**Bulgu (mevcut kodda doğrulandı):** `_blendShader` bütün depoda yalnız iki yerde geçer: tanımı
(`:177`) ve setter'daki yazma (`:179`). Okuyan yoktur; getter de yoktur. Alan, Shader referansını
tutmanın dışında hiçbir iş yapmaz. Setter'ın `blendMode = "shader"` davranışı korunur, böylece
gözlemlenebilir davranış değişmez.

**Yama:**

```diff
--- a/tools/as2c/lib/flash/display/DisplayObject.as
+++ b/tools/as2c/lib/flash/display/DisplayObject.as
@@ -176,5 +176,5 @@
 		public var blendMode:String = "normal";
-		private var _blendShader:Shader;
-		/* a Shader as the blend mode (Pixel Bender): kept; drawn as BlendMode.NORMAL */
-		public function set blendShader(value:Shader):void { _blendShader = value; blendMode = "shader"; }
+		// ADAPTATION: a Shader as the blend mode (Pixel Bender) is not run on the console and there is
+		// no blendShader getter: the value is dropped; it draws as BlendMode.NORMAL.
+		public function set blendShader(value:Shader):void { blendMode = "shader"; }
 		public var filters:Array = [];
```

**Doğrulama:** `T_Display`: `blendShader = s` sonrası `blendMode == "shader"` ve çizim çıktısı aynı
olmalı; alan zaten hiç okunmuyordu.

---

## P7 - `Video`: etkisiz boyut API'si ve ölü `w`/`h` alanları

**Yer:** `tools/as2c/lib/flash/media/Video.as:10-22`
**Tür:** Ölü özel alan + eksik `ADAPTATION:`

**Bulgu (mevcut kodda doğrulandı):** `w`/`h` yalnız kurucuda yazılır (`:20-21`), hiç okunmaz.
`videoWidth`/`videoHeight` hiç güncellenmez; `deblocking`/`smoothing` yalnız deklarasyondur. Konsolda
video çözücü ve kamera yoktur; `Video` hiçbir şey çizmediği için `DisplayObject`'ten gelen
`width`/`height` de 0'dır. Yani `new Video(320, 240)` çağıran oyun 320×240 beklerken 0×0 bulur.

**Yama:**

```diff
--- a/tools/as2c/lib/flash/media/Video.as
+++ b/tools/as2c/lib/flash/media/Video.as
@@ -10,13 +10,11 @@
+		// ADAPTATION: the console plays no video (no NetStream decoder, no camera): these four are kept
+		// for the API shape but do nothing (videoWidth/videoHeight stay 0); width/height are ignored.
 		public var deblocking:int = 0;
 		public var smoothing:Boolean = false;
 		public var videoWidth:int = 0;
 		public var videoHeight:int = 0;
-		private var w:Number;
-		private var h:Number;
 
 		public function Video(width:int = 320, height:int = 240)
 		{
 			super();
-			w = width;
-			h = height;
 		}
```

**Doğrulama:** `T_Display`: `new Video(320, 240).width == 0` (bugünkü davranış) ve derleme hatasız
olmalı; yalnız yazılıp okunmayan alanlar silinir.

---

## P8 - `Loader.load` içindeki iki özdeş `IOErrorEvent #2035` bloğu

**Yer:** `tools/as2c/lib/flash/display/Loader.as:72-89`
**Tür:** Kanıtlanabilir biçimde aynı küçük mantık

**Bulgu (mevcut kodda doğrulandı):** İki blok satır satır aynıdır; tek fark yakalanan yerel değişkenin
adıdır (`self` / `me`):

```
73-77 (self): var self:Loader = this; _pending = TimerQueue.add(function():void { self._pending = 0; self._info.dispatchEvent(new IOErrorEvent(IOErrorEvent.IO_ERROR, false, false, "Error #2035: URL Not Found. URL: " + url, 2035)); }, 0, [], false);
83-87 (me):   var me:Loader   = this; _pending = TimerQueue.add(function():void { me._pending   = 0; me._info.dispatchEvent  (new IOErrorEvent(IOErrorEvent.IO_ERROR, false, false, "Error #2035: URL Not Found. URL: " + url, 2035)); }, 0, [], false);
```

İkisi de `_pending = 0` yapar, aynı hata kimliği ve metniyle aynı olayı gönderir ve
`TimerQueue.add(..., 0, [], false)` ile aynı gecikmeyle planlanır. Tek yardımcı metoda almak
davranışı birebir korur.

**Yama:**

```diff
--- a/tools/as2c/lib/flash/display/Loader.as
+++ b/tools/as2c/lib/flash/display/Loader.as
@@ -58,6 +58,16 @@
 		private static function endsWith(u:String, x:String):Boolean
 		{
 			return u.length >= x.length && u.lastIndexOf(x) == u.length - x.length;
 		}
+
+		// the IOErrorEvent #2035 of a URL that cannot be loaded, once after the current frame
+		private function failSoon(url:String):void
+		{
+			var self:Loader = this;
+			_pending = TimerQueue.add(function():void {
+				self._pending = 0;
+				self._info.dispatchEvent(new IOErrorEvent(IOErrorEvent.IO_ERROR, false, false, "Error #2035: URL Not Found. URL: " + url, 2035));
+			}, 0, [], false);
+		}
 
 		public function load(request:URLRequest, context:Object = null):void
@@ -72,18 +82,10 @@
 			if (url != null && url.indexOf("://") > 0) {
-				var self:Loader = this;
-				_pending = TimerQueue.add(function():void {
-					self._pending = 0;
-					self._info.dispatchEvent(new IOErrorEvent(IOErrorEvent.IO_ERROR, false, false, "Error #2035: URL Not Found. URL: " + url, 2035));
-				}, 0, [], false);
+				failSoon(url);
 				return;
 			}
 			if (isPicture(url) && !NativePicture.exists(url)) {
 				// a picture that is not in the game's files: Flash's IOErrorEvent #2035, as for a URL. It
 				// completed with an empty Bitmap (code scan KS-68)
-				var me:Loader = this;
-				_pending = TimerQueue.add(function():void {
-					me._pending = 0;
-					me._info.dispatchEvent(new IOErrorEvent(IOErrorEvent.IO_ERROR, false, false, "Error #2035: URL Not Found. URL: " + url, 2035));
-				}, 0, [], false);
+				failSoon(url);
 				return;
 			}
```

**Doğrulama:** `T_AuditLoaderTimer`: `http://...` URL'si ve dosyada olmayan resim için aynı
`IOErrorEvent #2035` metni bir sonraki karede gelmeli.

---

## Kapsam dışı bırakılanlar

- **Dev sınıf bölmeleri** (`TextField`, `DisplayObject`, `RegExp`, `Loader`, `Graphics`,
  `SharedObject`, `Context3D`): görev tanımı gereği yama değil tasarım işi.
- **Matris tekilleştirmesi** (`DisplayObject` DR1) ve **paylaşılan değiştirilebilir statikler**
  (`IDENTITY_CT`, `layerTarget`, `Graphics.boundsShared()`, `MovieClip._moving`): tasarım
  gerektirir; bu yama setine alınmadı.
- **`JSONParser` ölü `return`'leri (OK3):** Sonsuz döngüden sonraki `return`'ler derleyiciyi
  tatmin ediyor olabilir; silmek derlemeyi bozma riski taşıdığı için alınmadı.
- **Doğrulanan ama daha düşük değerli takip maddeleri:** `RegExp.as:576` ölü üçlü operatör,
  `URICodec.as:2` (BMP) yorumu, `QName.as:1-2` (null uri) yorumu, `NativeFile.as:2-3` (kullanım
  alanı dar) yorumu. Hepsi aynı yöntemle güvenle yamanabilir; bu set yüksek değerli sekiz maddeye
  odaklandı.

---

## Yama listesi (öncelik sırası)

1. **P1** - `SoundChannel.leftPeak/rightPeak` için `ADAPTATION:` (`flash/media/SoundChannel.as:19-20`)
2. **P2** - `Timer` başlığını gerçek davranışa getir (`flash/utils/Timer.as:1-3`)
3. **P3** - `registerClassAlias` yorumunu düzelt (`flash/net/registerClassAlias.as:1-2`)
4. **P4** - `getObjectsUnderPoint` yorumunu kodun sırasına göre düzelt (`flash/display/DisplayObjectContainer.as:80-81`)
5. **P5** - `Capabilities` başlığını 3DS gerçeğine göre düzelt (`flash/system/Capabilities.as:1-3`)
6. **P6** - `DisplayObject._blendShader` ölü özel alanını kaldır (`flash/display/DisplayObject.as:177-179`)
7. **P7** - `Video` etkisiz boyut API'sini belgele ve `w`/`h` ölü alanlarını kaldır (`flash/media/Video.as:10-22`)
8. **P8** - `Loader`'daki iki özdeş `IOErrorEvent` bloğunu `failSoon(url)` altında birleştir (`flash/display/Loader.as:72-89`)
