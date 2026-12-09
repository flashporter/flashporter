# Flash kütüphanesi incelemesi: display / text / events / geom / filters / lib_native (8 Aralık 2026)

**İncelenen:** `tools/as2c/lib/flash/{display,text,events,geom,filters}/**` ve `tools/as2c/lib_native/**`
(113 dosya; tam liste sonda).
**Referans:** Adobe AS3 Reference, Ruffle master kaynakları (`display_object*.rs`, `edit_text.rs`,
`events.rs`, `Matrix3D.as`, `Vector3D.as`, `Utils3D.as`, `IOErrorEvent.as`, `MouseEvent.as`),
`as3/as3rt.h`, `flash/{flash,text,filters,sound_backend,gpu}.h`.
**Sınır:** Statik inceleme; kod çalıştırılmadı ve hiçbir kaynak dosya değiştirilmedi.

Önceki denetimlerle örtüşen maddeler (RF-*, KS-*, GAP-*, TEXTFIELD_AUDIT) tekrar yazılmadı; durumları
"Bilinen açık maddeler" bölümünde.

## Özet

| # | Önem | Bulgu | Yer |
| --- | --- | --- | --- |
| E1 | Orta | `stage.focus` ataması hiçbir odak olayı göndermiyor | `Stage.as:19`, `TextField.as:624` |
| T1 | Orta | `TextBlock.createTextLine` tüm kalan metni tek satıra koyuyor | `TextBlock.as:25-26` |
| L1 | Düşük | `Loader.load` `Event.OPEN`'ı işin sonunda (ve hata yolunda hiç) göndermiyor | `Loader.as:63-94, 282-310` |
| L2 | Düşük | Sorgu dizgeli yerel resim: `isPicture` sorguyu atıyor, `NativePicture` atmıyor | `Loader.as:50-54, 80-91` |
| D1 | Düşük | `addChildAt` / `setChildIndex` mevcut çocuk için `index == numChildren`'ı reddediyor | `DisplayObjectContainer.as:119-125, 211-218` |
| D2 | Düşük | `addChild(stage)` engellenmiyor (Flash #3783) | `DisplayObjectContainer.as:110-138` |
| D3 | Düşük | `width` / `height` negatif değeri kabul ediyor (Flash yok sayar) | `DisplayObject.as:504-521` |
| V1 | Düşük | `IOErrorEvent` `ErrorEvent` yerine `Event`'ten türüyor | `IOErrorEvent.as:4` |
| T2 | Düşük | Kendi kendine eklenen iç dinleyiciler `hasEventListener`'ı değiştiriyor | `TextField.as:72-75` |
| G1 | Düşük | `Matrix3D` doğrulamaları ve API yarısı eksik | `Matrix3D.as:28-32, 55-64, 118-123` |
| G2 | Düşük (şüpheli) | `PerspectiveProjection.focalLength` sabit 250 kullanıyor | `PerspectiveProjection.as:12-20` |
| F1 | Düşük (şüpheli) | `ConvolutionFilter` matris uzunluğunu doğrulamıyor | `ConvolutionFilter.as:19-31, 57` |
| F2 | Düşük | `Graphics.drawPath` `winding` parametresini yok sayıyor | `Graphics.as:213-238` |

---

## flash.display

### D1 - `addChildAt` / `setChildIndex` üst sınırı bir eksik [Düşük]
`DisplayObjectContainer.as:119-125` ve `:211-218`: çocuk zaten bu konteynerdeyse `index >= _children.length`
RangeError #2006 atıyor. Ruffle `display_object_container.rs` `validate_add_operation` yalnızca
`index > numChildren` durumunda hata verir; yani `addChildAt(c, numChildren)` ve
`setChildIndex(c, numChildren)` Flash'ta geçerlidir ve çocuğu en üste taşır (dahili `insert_at_id`
döndürmeyi bu durum için de işler). Mevcut kodda bu iki yaygın çağrı hata verir.
**Öneri:** mevcut çocuk yolunda `index > _children.length` kontrolü; `setChildIndex` için de aynı.

### D2 - `addChild(stage)` reddedilmiyor [Düşük]
`DisplayObjectContainer.as:110-138`: yalnızca `child == this` (#2024) ve ata döngüsü (#2150) kontrol ediliyor.
Flash Stage'i çocuk olarak eklemeyi #3783 ArgumentError ile reddeder (Ruffle `validate_add_operation`
`DisplayObject::Stage` kontrolü). Kabul edilirse Stage'in `_parent`'ı bir konteynere bağlanır ve tüm ağaçta
`stage` / `root` yanlış olur.
```as3
if (child is Stage)
    throw new ArgumentError("Error #3783: Stage cannot be added as a child.", 3783);
```

### D3 - `width` / `height` negatif değeri kabul ediyor [Düşük]
`DisplayObject.as:504-521`: `scaleX = value / (w / scaleX)` sonucu negatif ölçek (aynalama) olur. Flash
(`display_object.rs` AVM2 `set_width/set_height`) yalnızca `new_width >= 0.0` ise uygular.
**Öneri:** `if (value >= 0 && w != 0 && scaleX != 0) ...`.

### E1 - `stage.focus` odak olaylarını göndermiyor [Orta]
`Stage.as:19` `focus` düz bir alan; `TextField.as:624` (ve testler) doğrudan atıyor. Repoda
`FocusEvent` hiçbir yerde üretilmiyor (yalnız sabitleri var). Flash'ta `stage.focus = x` eski odağa
`FOCUS_OUT`, yeni odağa `FOCUS_IN` gönderir; fare/klavye ile odak değişiminde önce
`MOUSE_FOCUS_CHANGE` / `KEY_FOCUS_CHANGE` gönderilir ve `preventDefault()` ile iptal edilebilir.
**Etki:** `FOCUS_IN` ile klavye açan, imleci yöneten, oyunu duraklatan kod hiç çalışmaz.
**Öneri:** `focus` için getter/setter; setter eski/yeni nesneye olayları göndersin.

### Bilinen açık maddeler (bu incelemede kodu aynı kaldı)
- **RF-27:** `Sprite.hitArea` kullanılmıyor, `startDrag/stopDrag` boş (`Sprite.as:7, 44-45`).
- **RF-29:** `getObjectsUnderPoint` görünmez/maskeli nesneleri döndürür (`DisplayObjectContainer.as:82-93`).
  Dönüş sırası hâlâ doğrulanmadı (Ruffle üstten alta; bazı kaynaklar alttan üste).
- **RF-09:** `removeChildren` varsayılan `endIndex` özel durumu ve dinleyici mutasyonu (`:176-186`).
- **RF-15 / RF-41:** `Graphics.copyFrom` durumu kopyalamıyor; gradyan `spreadMethod`,
  `interpolationMethod`, `focalPointRatio` ve `lineGradientStyle` renkleri yok sayılıyor
  (`Graphics.as:74-81, 109-115, 267-273`).
- **RF-44:** `MovieClip` son karede duruyor, Flash gibi döngü yapmıyor (`MovieClip.as:68-81`) - tasarım gereği.
- **GAP-04:** `SimpleButton` durumlarını çizmiyor ve isabet almıyor (`SimpleButton.as`).
- **KS-70 (kısmen):** `DisplayObject._broadcast` güçlü dinleyicili nesneleri sürekli tutuyor; zayıf
  dinleyiciler için `_broadcastWeak` eklendi (`DisplayObject.as:94-158`).

## flash.text

Not: Metin alanının genel boşlukları (htmlText getter, scrollV sıfırlanması, textColor, letterSpacing
çizimi, seçim/caret vb.) `audit/reports/TEXTFIELD_AUDIT_2026-12-08.md` içinde; burada yalnız yeni olan.

### T1 - `TextBlock.createTextLine` tek satır üretiyor [Orta]
`text/engine/TextBlock.as:25-26`:
```as3
var line:TextLine = new TextLine(content.text.substr(at), content.elementFormat, width);
at += line.rawTextLength;
```
`TextLine.rawTextLength` kalan metnin tamamı olduğu için ikinci çağrı hep `null` döner; `width`,
`lineOffset`, `fitSomething` ve `previousLine` zinciri yok sayılır. Flash'ta her çağrı `width`e sığan
(veya satır sonuna kadar olan) bir sonraki satırı üretir.
**Etki:** FTE (`TextBlock`/`TextLine`) ile çok satırlı metin oluşturan kod tek satır görür; "\r" ve
kelime sarma çalışmaz.
**Öneri:** satırı `width` ve "\r"/"\n"e göre kes; `rawTextLength`'ı tüketilen parçanın uzunluğu yap.

### T2 - TextField'ın kendi iç dinleyicileri gözlemlenebilir [Düşük]
`TextField.as:72-75`: her alan kendine `KEY_DOWN`, `MOUSE_DOWN/MOVE/UP` dinleyicisi ekliyor. Flash'ta
bu işler motorun içindedir; `tf.hasEventListener(KeyboardEvent.KEY_DOWN)` Flash'ta `false`, burada
`true` döner ve `willTrigger` da yanlış cevap verir.
**Öneri:** olayları dinleyici olarak eklemek yerine alanın kendi isabet/klavye yollarına bağla; ya da
dinleyici listesini dışarıya görünmez tut.

## flash.events

### V1 - `IOErrorEvent` yanlış hiyerarşide [Düşük]
`events/IOErrorEvent.as:4`: `extends Event` (kendi `text` / `errorID` alanlarıyla). Flash'ta
`IOErrorEvent extends ErrorEvent extends TextEvent` (Ruffle `IOErrorEvent.as`). Aynı hata
`SecurityErrorEvent`'te doğru yapılmış.
**Etki:** `e is ErrorEvent`, `e is TextEvent`, `catch (e:ErrorEvent)` ve `ErrorEvent` dinleyicileri
IO hatalarını görmez; `ErrorEvent`'in ortak davranışı yok.
**Öneri:** `public class IOErrorEvent extends ErrorEvent` ve `super(type, bubbles, cancelable, text, id)`.

## flash.geom

### G1 - `Matrix3D` doğrulamaları ve API'si eksik [Düşük]
`Matrix3D.as`:
- `:28-32` `rawData` setter'ı 16'dan kısa vektörde eksik elemanları okumaya çalışır (bu runtime'da vektör
  sınırı dışı okuma #1125 RangeError); Ruffle/Flash 16 değilse matrisi değiştirmeden yok sayar.
- `:120-121` `appendScale` / `prependScale` sıfır ölçekte #2183 ArgumentError atmalı (Ruffle
  `make_error_2183`).
- `:55-59` `copyRawDataFrom` kaynak `index + 16`'dan kısayken #2004 atmalı; burada sınır dışı okuma
  #1125 RangeError verir.
- `:60-64` `copyRawDataTo` hedef vektörü gerektiğinde büyütmeli (Ruffle `storage.resize`); burada
  vektör sonunu aşan yazım #1125/#1126 RangeError verir.
- Sınıfta `decompose`, `recompose`, `interpolate`, `interpolateTo`, `pointAt`, `copyRowFrom/To`,
  `copyColumnFrom/To`, `copyToMatrix3D` yok. Oyun bunlardan birini kullanırsa derleme/çalışma zamanı
  boşluğu oluşur.
`append`/`prepend` yönü doğru (`this = lhs * this` / `this = this * rhs`, Adobe belgeleriyle aynı).

### G2 - `PerspectiveProjection` sabit 250 kullanıyor [Düşük, şüpheli]
`PerspectiveProjection.as:12-20`: `focalLength = 250 / tan(fov/2)`. Ruffle `focal_length(width)` =
`(width / 2) / tan(fov/2)` (ekran nesnesinin genişliği). Ayrıca varsayılan `projectionCenter`
burada `(250, 200)`, Ruffle'da `(250, 250)`; Flash'ın varsayılanı sahne boyutuna göre ayarlanıyor
olabilir. 3B çizilmediği için etki yalnız `focalLength` okuyan/yazan kodda; tam Flash formülü
doğrulanamadı.

## flash.filters

### F1 - `ConvolutionFilter` matris uzunluğunu doğrulamıyor [Düşük, şüpheli]
`ConvolutionFilter.as:19-31, 57`: `matrix` kısa bırakılırsa `Number(undefined)` = NaN ile tüm çıktı
bozulur. Flash'ın matrisi `matrixX * matrixY`'ye 0 ile doldurduğu sanılıyor (kesin doğrulanamadı);
`matrix` getter'ı da Flash'ta kopya döndürür, burada alan doğrudan açık.
**Öneri:** constructor/setter'da `matrixX*matrixY` uzunluğuna 0 ile pad et, fazlasını kes ve kopya sakla.

## flash.display.Graphics

### F2 - `drawPath` `winding` parametresini yok sayıyor [Düşük]
`Graphics.as:213-238`: `winding` ("evenOdd" | "nonZero") alınıyor ama doldurma her zaman even-odd
(`GraphicsRaster.fillPolygon`). İç içe halkalarda `nonZero` isteyen çizim Flash'tan farklı dolar.
(RF-15/41'in devamı.)

---

## lib_native (motor bildirimleri)

`lib_native` altındaki 14 dosyanın tamamı `as3/as3rt.h` ve `flash/*.h` ile karşılaştırıldı; **ad veya
imza uyuşmazlığı bulunmadı**. Özellikle zor olanlar:

| AS3 bildirimi | C bildirimi | Durum |
| --- | --- | --- |
| `NativeFile.readBytes(path):ByteArray` | `As3Bytes *NativeFile_readBytes(const char *)` (`as3rt.h:760`) | uyumlu |
| `NativeFile.hexOf(bytes:*)` / `bytesOfHex(s, at, count):*` | `Any NativeFile_hexOf(Any)` / `Any NativeFile_bytesOfHex(const char *, int32_t, int32_t)` | uyumlu |
| `NativeText.screen(text):String` | `const char *NativeText_screen(const char *)` (`as3rt.h:276`) | uyumlu |
| `TextRender.drawText(...)` (21 parametre) | `TextRender_drawText(...)` (`text.h:53-55`) | uyumlu |
| `SoundBackend.*` | `sound_backend.h:10-27` | uyumlu |
| `FilterNative.colorMatrix/displacement` | `filters.h:37-41` | uyumlu |
| `GraphicsRaster.fillPolygon/stageBitmap/recordable` | `filters.h:9-12` | uyumlu |
| `NativePicture.load/exists/recorded/gen` | `flash.h:435-442` | uyumlu |

---

## Kapsam (incelenen dosyalar)

**lib/flash/display (40):** Bitmap, BitmapDataChannel, BlendMode, CapsStyle, DisplayObject,
DisplayObjectContainer, GradientType, Graphics, GraphicsPath, GraphicsPathCommand, GraphicsSolidFill,
GraphicsStroke, GraphicsTrianglePath, IGraphicsData, IGraphicsFill, InteractiveObject,
InterpolationMethod, JointStyle, KongregateOffline, KongregateOfflinePart, LineScaleMode, Loader,
LoaderInfo, MovieClip, PixelSnapping, Shader, ShaderData, ShaderInput, ShaderJob, ShaderParameter,
Shape, SimpleButton, SpreadMethod, Sprite, Stage, StageAlign, StageDisplayState, StageOrientation,
StageQuality, StageScaleMode.

**lib/flash/text (19):** AntiAliasType, Font, FontStyle, FontType, GridFitType, TextField,
TextFieldAutoSize, TextFieldType, TextFormat, TextFormatAlign, TextLineMetrics; engine: ElementFormat,
FontDescription, FontLookup, FontPosture, FontWeight, TextBlock, TextElement, TextLine.

**lib/flash/events (24):** AsyncErrorEvent, ContextMenuEvent, ErrorEvent, Event, EventDispatcher,
EventPhase, FocusEvent, HTTPStatusEvent, IEventDispatcher, IOErrorEvent, KeyboardEvent, ListenerEntry,
MouseEvent, NativeProcessExitEvent, NetStatusEvent, ProgressEvent, SampleDataEvent, SecurityErrorEvent,
StageOrientationEvent, StatusEvent, TextEvent, TimerEvent, TouchEvent, TransformGestureEvent.

**lib/flash/geom (5):** Matrix3D, PerspectiveProjection, Transform, Utils3D, Vector3D.

**lib/flash/filters (11):** BevelFilter, BitmapFilter, BitmapFilterQuality, BitmapFilterType, BlurFilter,
ColorMatrixFilter, ConvolutionFilter, DisplacementMapFilter, DropShadowFilter, GlowFilter, ShaderFilter.

**lib_native (14):** NativeClasses, NativeClock, NativeError, NativeFile, NativeGc, NativeKeyboard,
NativeReflect, NativeText, NativeWeak; flash/display/GraphicsRaster, flash/display/NativePicture;
flash/filters/FilterNative; flash/media/SoundBackend; flash/text/TextRender.
