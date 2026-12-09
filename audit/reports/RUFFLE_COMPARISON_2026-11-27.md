# Ruffle karşılaştırması — 2026-11-27

Bu rapor, FlashPorter'ın AS3 runtime ve Flash kütüphanesi davranışlarını
[Ruffle](https://github.com/ruffle-rs/ruffle) kaynağıyla karşılaştırır. Ruffle
`710759d63b5c4a9ab1d996408b70c458dcf3fbb4` (2026-11-26) commit'inden yalnızca ilgili modüller
çekildi.

**Önemli:** Ruffle, Flash Player'ın birebir aynısı değildir; buradaki farklar "Ruffle referansı"dır.
Kesin Flash davranışı gereken yerlerde ayrıca Flash Player'da doğrulama gerekir. Buna rağmen özellikle
*uygulama boşluğu* ve *çevirici çökmesi* olan maddeler Ruffle'dan bağımsız olarak da kesindir.

**Doğrulama düzeyi:** Bu raporun 46 maddesi aynı güven düzeyinde değildir. Yalnızca birkaç madde
çalıştırma/derleme ile; çoğu FlashPorter kod yolunun okunması veya Ruffle/doküman karşılaştırmasıyla
doğrulandı. Tek tek durum **bölüm 8**'dedir. `[Kesin]` etiketi "FlashPorter'ın bu kod yolu kesin
böyle davranıyor" anlamına gelir; gerçek Flash Player'da çalıştırıldığı anlamına gelmez.

Karşılaştırılan Ruffle dosyaları:

- `core/src/avm2/array.rs`, `core/src/avm2/globals/array.rs`
- `core/src/avm2/object/dictionary_object.rs`, `core/src/avm2/script_object.rs`
- `core/src/avm2/globals/string.rs`, `core/src/avm2/globals/String.as`
- `core/src/avm2/globals/json.rs`
- `core/src/avm2/events.rs`, `core/src/avm2/globals/flash/events/EventDispatcher.as`
- `core/src/avm2/globals/flash/display/display_object.rs`, `display_object_container.rs`,
  `movie_clip.rs`, `simple_button.rs`, `graphics.rs`, `bitmap_data.rs`
- `core/src/avm2/globals/flash/text.rs`, `core/src/display_object/edit_text.rs`,
  `core/src/avm2/globals/flash/utils/*`, `core/src/avm2/globals/flash/net/*`,
  `core/src/avm2/globals/flash/media/*`
- `core/src/avm2/globals/flash/geom/*`, `core/src/avm2/globals/xml.rs`,
  `core/src/avm2/globals/xml_list.rs`, `core/src/avm2/e4x.rs`
- `core/src/avm2/globals/number.rs`, `date.rs`, `reg_exp.rs`, `core/src/avm2/regexp.rs`,
  `core/src/avm2/globals/json.rs`

## Kısa sonuç

- **3 yeni çevirici/derleme hatası:** argümansız `Array.indexOf/lastIndexOf/splice` (RF-01),
  argümansız `String.indexOf/lastIndexOf/replace/search/match` (RF-02) ve
  `Rectangle.size/topLeft/bottomRight` yazımının ürettiği geçersiz C (RF-23).
- **6 ilk tur anlam farkı:** JSON'da public değişkenler, broadcast event'in capture fazı,
  `String.match` null yerine boş dizi, `String.replace` fonksiyon/`$` desteği, `String.search`
  regexp'i, Unicode büyük/küçük harf.
- **İkinci turda 20'den fazla yeni fark/boşluk:** Array'in `forEach/map/filter/every/some`
  metotları (RF-21), `UNIQUESORT` (RF-22), `width/height` (RF-24), `hitTestPoint`/fare seçimi
  (RF-25), `MOUSE_OVER/OUT/ROLL` (RF-26), `startDrag`/`hitArea` (RF-27), `blendMode` (RF-28),
  `Loader` hata yolu (RF-30), `LoaderInfo` ölçüleri (RF-31), `URLLoader/URLStream` (RF-32),
  metin girişi (RF-33), XMLList/XML düğüm modeli (RF-34–RF-37), `RegExp.exec` (RF-38),
  `String.replace` slash tuzağı (RF-39), `Date` (RF-40), gradyanlar (RF-41), `Stage.color`
  (RF-42), ses/çıkış (RF-43), MovieClip döngüsü (RF-44) ve kalan görsel/API yüzeyi (RF-45–RF-46).
- **Eski iki şüpheli doğrulandı:** KS-29 (`Dictionary`'de `d[1]`/`d["1"]`) ve KS-36 (`for..in` Array
  anahtarları) Ruffle ile **uyumlu**; hata değiller. Bunlar değiştirilmemeli.
- **28.11.2026 güncellemesi:** KS tarafındaki Loader düzeltmeleri RF-30'u kapattı; RF-31'in
  `width/height` yarısı, RF-32'nin `URLLoader` yarısı ve RF-40'ın `toString`/`toUTCString`
  invalid-date kontrolü kapandı. RF-21–29, RF-31'in bytes tarafı, RF-32'nin URLStream tarafı,
  RF-33–39 ve RF-41–46 hâlâ açık; bunlar KS listesinden ayrı bir **Ruffle uyumluluk backlog'u**dur.
  Ayrıntı: bölüm 10.

---

## 1. Yeni çevirici hataları

### RF-01 — Argümansız `Array.indexOf/lastIndexOf/splice` as2c'yi çökertiyor [Ç]

**FlashPorter:** `tools/as2c/emit.py:2515`:

```python
return E("List_%s(%s, %s)" % (name, obj.c, self.conv(self.expr(n.args[0]), "*", "Any")), "int")
```

`a.indexOf()` gibi argümansız bir çağrıda `n.args[0]` yoktur. Deneme:

```as3
var a:Array = [1, 2];
a.indexOf();
```

Sonuç: `classes written: 0`, `classes that crashed the tool: 1`,
`ArrDefaultsProbe.as: list index out of range`. `--strict` olmadan çıkış kodu 0'dır; sınıf sessizce
üretilmez, `classes.c`/`reflect.c` yine de onu referans edebilir.

**Ruffle:** `core/src/avm2/globals/Array.as:182/192/222` — `indexOf(searchVal:*, from:*=0)`,
`lastIndexOf(searchVal:*, from:*=2147483647)`, `splice(...rest)`; argümansız çağrı geçerlidir
(`undefined` araması / no-op).

**Öneri:** `builtin_method_call` içinde `indexOf/lastIndexOf/splice` için `n.args` boşsa
`ANY_UNDEF` / `0` / boş liste kullan; ayrıca `Table` testi ekle (`T_ScanDefaults`).

### RF-02 — Argümansız `String` metotları geçersiz C üretiyor [Ç]

**FlashPorter:** aynı güncel çeviriciyle:

```as3
var s:String = "aundefinedb";
s.indexOf();      // as3_str_indexOf(s, 0)          -> 2 argüman, imza 3
s.lastIndexOf();  // as3_str_lastIndexOf(s, 0x7fffffff) -> 2 argüman, imza 3
s.replace();      // as3_str_replace(s)             -> 1 argüman, imza 3
s.search();       // as3_str_search(s)              -> 1 argüman, imza 2
s.match();        // as3_str_match(s)               -> 1 argüman, imza 2
```

Bu C derlenmez (çok az argüman). `s.split()` düzeltilmiş (`as3_str_split1`), ama diğerleri değil.

**Ruffle:** `core/src/avm2/globals/String.as:158-178`:

```as3
indexOf(str:String = "undefined", index:Number = 0)
lastIndexOf(str:String = "undefined", index:Number = 2147483647)
replace(pattern:* = void 0, replace:* = void 0)
search(pattern:* = void 0)
match(pattern:* = void 0)
```

Yani `s.indexOf()` "undefined" arar; `replace()`/`search()`/`match()` deseni `undefined`'dır.

**Öneri:** `model.py` String imzalarına varsayılanları ekle; `simple_args` eksik zorunlu parametreleri
de doldursun; çevirici testine argümansız String metotlarını ekle.

---

## 2. Yeni anlam farkları

### RF-03 — `JSON.stringify` typed nesnenin public alanlarını yazmıyor [Ruffle]

**Ruffle:** `core/src/avm2/globals/json.rs:184` civarı, nesne özelliklerini
`public_vtable_properties` ile topluyor; yani `public var x:int` de JSON'a giriyor.
**FlashPorter:** `tools/as2c/lib/JSON.as:122-127` yalnızca:

```as3
for (var k:String in value)
    names.push(k);
```

Bu, public alanları değil yalnızca dinamik özellikleri verir. Örnek:

```as3
class C { public var x:int = 1; }
JSON.stringify(new C())   // Ruffle: {"x":1}; FlashPorter: {}
```

SharedObject tarafında `NativeReflect.publicVars` kullanılıyor; JSON'da kullanılmıyor.
**Etki:** JSON ile kayıt/ayar yazan typed nesneler boş kaydedilir. Flash Player'da public alanların
JSON'a girip girmediği ayrıca doğrulanmalı; Ruffle referansı "girer" diyor.

**Öneri:** JSON `writeObject` içinde `NativeReflect.publicVars(value)` + dinamik anahtarlar
(SharedObject'teki sıra) kullan.

### RF-04 — Broadcast event'ler capture fazından geçiyor [Ruffle]

**Ruffle:** `core/src/avm2/events.rs:492-507` `broadcast_event`: yalnızca `AtTarget` fazında,
capture/bubble yok.
**FlashPorter:** `tools/as2c/lib/flash/display/DisplayObject.as:145-158` `broadcast`, her nesne için
`dispatchEvent(new Event(type))` çağırıyor. `EventDispatcher.dispatchEvent` ise önce ataların capture
dinleyicilerini çalıştırıyor (`EventDispatcher.as:145-150`).

**Etki:** Bir ebeveyne `addEventListener(ENTER_FRAME, h, true)` eklendiğinde, alt nesnelerin her
`ENTER_FRAME` broadcast'i ebeveynin capture dinleyicisini de çağırır; Flash'ta broadcast yalnızca
hedefe gider. `EXIT_FRAME`, `RENDER`, `ACTIVATE`, `DEACTIVATE` için de aynı.

**Öneri:** `broadcast` için capture/bubble atlamayan ayrı bir yol (Ruffle'daki `broadcast_event`
gibi) veya `dispatchEvent` çağrısına `broadcast=true` parametresi.

### RF-05 — `String.match` eşleşme yoksa boş dizi dönüyor [Ruffle]

**Ruffle:** `core/src/avm2/globals/string.rs:290-295` — eşleşme yoksa `null`.
**FlashPorter:** `as3/as3rt.c:881-903` `as3_str_match` her durumda bir `As3List` döndürüyor; eşleşme
yoksa boş dizi. (RegExp kütüphanesi bağlıysa `RegExp.stringMatch` null dönüyor; fark, String desenli
veya kütüphanesiz yolda.)

```as3
"abc".match("x")   // Flash/Ruffle: null; FlashPorter: []
if (s.match("x") == null) ...   // farklı dal
```

**Ek:** String deseni RegExp'e çevrilmiyor; `as3_str_match` yalnızca literal karakterler ve
`(\d)`/`(\d+)` gruplarını bilir (`as3.h:As3String_match`). `"a1".match("\\d")` Flash'ta `["1"]`,
burada eşleşme yoktur. String desenli `match` için de RegExp'e çevirme gerekir.

**Öneri:** `as3_str_match` eşleşme yoksa `ANY_NULL`/null döndürsün; çağıranlar `null` kontrol etsin.
String desenini RegExp'e çevir (veya genel RegExp motoruna yönlendir).

### RF-06 — `String.replace` String desenli fonksiyon/`$` desteklemiyor [Ruffle]

**Ruffle:** `core/src/avm2/globals/string.rs:326-343` — String desenli `replace`'te replacement bir
fonksiyonsa `(pattern, position, string)` ile çağırır; RegExp yolunda `$&`, `$1` genişletmesi vardır.
**FlashPorter:** `as3/as3rt.c:830-878` `as3_str_replace` replacement'ı yalnızca metin olarak ekler;
fonksiyonu çağırmaz, `$&`/`$1` genişletmez. (RegExp yolu `RegExp.stringReplace` ayrı.)

```as3
"abc".replace("b", function(m:String, i:int, s:String):String { return "["+m+"]"; })
// Ruffle: "a[b]c"; FlashPorter: "afunction Function() { ... }c" (veya benzeri)
```

**Öneri:** `as3_str_replace` replacement bir closure ise `any_callv` ile çağır; `$` genişletmesini
RegExp yardımcısıyla ortaklaştır.

### RF-07 — `String.search` String desenini RegExp gibi yorumlamıyor [Ruffle]

**Ruffle:** `core/src/avm2/globals/string.rs:352-367` — String deseni RegExp'e çevirir.
**FlashPorter:** `as3/as3rt.c:905-908`:

```c
return as3_str_indexOf(s, any_to_str(pattern), 0);
```

Yani `"a1b".search("\\d")` Flash'ta `1`, burada `-1` (literal `\d` aranır).

**Öneri:** String desenli `search`/`match` için `RegExp` kütüphanesini kullan veya basit desenleri
RegExp'e çevir.

### RF-08 — `toLowerCase`/`toUpperCase` yalnızca ASCII [Ruffle]

**Ruffle:** `core/src/avm2/globals/string.rs:532-543` `swf_to_lowercase`/`swf_to_uppercase`
(WString üzerinde, ASCII dışı eşlemeler dahil).
**FlashPorter:** `as3/as3rt.c:767-780` her baytı C `tolower`/`toupper` ile değiştiriyor:

```c
for (char *q = p; *q; q++)
    *q = (char)tolower((unsigned char)*q);
```

UTF-8'de `Ä` (C3 84) baytları 128'den büyük; C locale'de değişmez. `"Ä".toLowerCase()` Flash'ta
`"ä"`, burada `"Ä"` kalır. Türkçe/Unicode metinlerde görünür.

**Öneri:** UTF-8 kod noktalarını çözüp Unicode/SWF case tablosu uygula; en az Latin-1 aralığını kapsa.

### RF-09 — `removeChildren` varsayılan `endIndex` ve mutasyon sırası [Ruffle]

**Ruffle:** `core/src/avm2/globals/flash/display/display_object_container.rs:343-385`:
- `to == i32::MAX` ise `from` aralık dışında olsa bile **hata atmaz** (hiçbir şey silmez).
- Silinecek çocuklar **önce** toplanır; her biri o anki ebeveyninden silinir; dinleyiciler listeyi
  değiştirse bile hedefler sabittir.

**FlashPorter:** `tools/as2c/lib/flash/display/DisplayObjectContainer.as:168-178`:

```as3
if (endIndex == 2147483647)
    endIndex = _children.length - 1;
if (beginIndex < 0 || endIndex < beginIndex || endIndex >= _children.length)
    throw new RangeError(...);
for (var i:int = endIndex; i >= beginIndex; i--)
    removeChildAt(i);
```

`removeChildren(5)` (3 çocuklu container) → `endIndex = 2`, `beginIndex = 5` → RangeError #2006;
Flash/Ruffle hiçbir şey yapmadan döner. Ayrıca `removeChildAt(i)` döngüsü dinleyici listeyi değiştirirse
yanlış çocukları silebilir.

**Öneri:** `beginIndex >= length && endIndex == max` durumunda no-op; silinecek çocukları önce topla,
sonra her birini kendi ebeveyninden sil.

### RF-10 — Array hole/sparse davranışı [Ruffle]

**Ruffle:** `core/src/avm2/array.rs:7-28,80-92` — dense ve sparse (`BTreeMap`) iki depolama; hole'lar
korunur; `concat` `ArrayStorage::append` ile hole'ları taşır (`globals/array.rs:74-98`).
**FlashPorter:** `As3List` hole'ları **temsil eder** (`list_put_hole`, `list_has_item`), ancak
`List_slice`/`List_concat`/`List_splice` `LIST_AT` ile hole'ları explicit `undefined`a çevirir
(`as3rt.c:1563-1572`, `1612-1621`). Ayrıca `LIST_LENGTH_MAX = 1<<27` (`as3rt.c:26`), üstü RangeError
(KS-04'te belgelenmiş ADAPTATION).

**Etki:**
- `var a:Array=[]; a[100000000]=1;` Flash/Ruffle sparse kabul eder; FlashPorter'da 100M elemanlık
  dense liste veya `LIST_LENGTH_MAX` hatası.
- `var a:Array=[1,,3]; var b:Array=a.concat([4]);` FlashPorter'da hole, `undefined` öğe olur;
  `for..in`/`hasOwnProperty` farkı.

**Not:** Bu, 3DS belleği için bilinçli bir dense-array tercihi olabilir; "hata" değil, **uyumluluk
sınırı** olarak kayda geçmeli. Oyun sparse dizi kullanıyorsa fark görülür.

### RF-11 — `getBounds(null)` ve `getRect` (Ruffle doğruladı) [Ruffle]

Bu, eski raporda KS-66 olarak vardı; Ruffle kaynağı da doğruluyor:

- **Ruffle:** `core/src/avm2/globals/flash/display/display_object.rs:1042-1058` — `target` argümanı
  null ise `target = dobj` (nesnenin kendisi); `get_dobj_bounds` aynı nesnede dönüşüm yapmaz.
- **FlashPorter:** `DisplayObject.as:479-488` — null hedefte `concatenatedMatrix()` (sahne uzayı)
  kullanılıyor.
- **Ruffle `getRect`:** `BoundsMode::ScriptWithoutStrokes`; FlashPorter `getRect` doğrudan
  `getBounds` dönüyor (`DisplayObject.as:490-493`), yani stroke'ları da sayıyor.

### RF-12 — Eski KS-29 / KS-36: Ruffle ile uyumlu, hata değil [Ruffle]

- **KS-29 `Dictionary`:** Ruffle `object/dictionary_object.rs` yalnızca **nesne** anahtarlarını ayrı
  "object space"e koyar; ilkel anahtarlar normal property map'ine gider. `script_object.rs:85-93`
  `maybe_int_property` "1" dizesini `Uint(1)` yapar. Yani `d[1]` ile `d["1"]` aynı kayıttır;
  FlashPorter'ın tek kayıt sonucu **doğru**.
- **KS-36 Array `for..in`:** Ruffle `object/script_object.rs:313-317` `get_enumerant_name` bir
  `DynamicKey::Uint` için `Value::Number` döndürür; Array indeksleri Uint olarak saklanır. Yani
  `for (var k:* in array)` anahtarı sayı olabilir; FlashPorter'ın sayı üretmesi **doğru**.
- Bu iki madde raporda "şüpheli" değil, **Ruffle ile uyumlu** olarak işaretlenmeli; değiştirilmemeli.

---

## 3. API kapsamı boşlukları (Ruffle'da var, FlashPorter'da yok)

Bunlar "yanlış sonuç" değil, **çağrı sessizce yok sayılıyor** (dyn_callv → "no such method" uyarısı,
`undefined`) veya modelde hiç yok. Oyunlar bu API'leri kullanıyorsa oyun tarafında eksik çalışır.

### RF-13 — BitmapData metotları

Ruffle `core/src/avm2/globals/flash/display/bitmap_data.rs` geniş yüzeyi uygular. FlashPorter'da
`flash/flash.h`, `flash/flash.c` ve `model.py:461-462` ile **var olanlar**: `getPixel`, `getPixel32`,
`setPixel`, `setPixel32`, `fillRect`, `copyPixels` (alpha bitmap dahil), `colorTransform`, `draw`,
`noise`, `hitTest`, `clone`, `dispose`, `rect`, `lock`/`unlock` ve `applyFilter` (yalnızca AS3
`BitmapFilter` alt sınıfları için).

**Eksik olanlar:** `getPixels`, `setPixels`, `getVector`, `setVector`, `copyChannel`, `floodFill`,
`getColorBoundsRect`, `paletteMap`, `threshold`, `compare`, `pixelDissolve`, `merge`, `encode`,
`scroll`, `drawWithQuality`, `perlinNoise`. Çağrılar `dyn_callv` ile "no such method" uyarısına
düşer ve `undefined` döner:

```as3
bd.getPixels(rect)   // -> dyn_callv("getPixels") -> uyarı, undefined
```

**Etki:** Piksel okuma/yazma, palet, eşik, karşılaştırma, prosedürel doku kullanan oyunlar sessizce
bozulur. `getPixels`/`setPixels` özellikle yaygın.

### RF-14 — TextField alanları/metotları

Ruffle `core/src/avm2/globals/flash/text.rs` ve `display_object/edit_text.rs` metin düzeninin ve
girişin önemli bir bölümünü uygular. FlashPorter `TextField.as`'ta şunlar eksik/etkisiz:

- `type="input"`: metin girişi yolu **hiç yok**; `FocusEvent`, `TextEvent.TEXT_INPUT`, klavye
  odağı ve `Stage.focus` işlenmiyor. `maxChars`/`restrict` Flash'ta yalnızca kullanıcı girişini
  sınırlar; burada giriş olmadığı için alanlar tamamen etkisizdir (metin setter'ında uygulanmaması
  tek başına hata değildir).
- `htmlText` (yalnızca düz metin; `<font color>`, `<b>`, `<i>`, `<a>`, `<img>` gibi rich-text
  formatları ve `styleSheet` kaybolur),
- `setSelection` / `selectionBeginIndex` / `selectionEndIndex` / `caretIndex` (no-op/0),
- `getCharIndexAtPoint`, `getLineIndexAtPoint`, `getFirstCharInParagraph`, `getParagraphLength`,
- aralık bazlı `setTextFormat` (tek format).

**Etki:** Giriş alanı, şifre alanı, zengin metin, seçim kullanan oyunlarda fark. `type="input"`
kullanan bir oyun hiç yazı alamaz; `htmlText` ile renkli/bağlantılı metin gösteren oyun düz metin
görür.

### RF-15 — Graphics.copyFrom / drawPath / drawGraphicsData

- **Ruffle:** `graphics.rs:977-999` `copy_from` tüm drawing durumunu (komutlar + mevcut stil/konum)
  kopyalar; `drawPath`/`drawGraphicsData` vardır.
- **FlashPorter:** `Graphics.as:212-218` `copyFrom` `clear()` sonrası yalnızca `_paths` kopyalar;
  `_fill`, `_line`, `_x`, `_y`, `_points` sıfırlanır. `drawPath`/`drawGraphicsData` yoktur.

**Etki:** `copyFrom` sonrası çizime devam eden kod yanlış stilden/konumdan başlar; `drawPath` kullanan
vektör oyunları çalışmaz.

### RF-16 — MovieClip frame label/scene/frame script

Ruffle `core/src/avm2/globals/flash/display/movie_clip.rs` etiketleri, sahneleri ve frame
script'lerini yönetir. FlashPorter `MovieClip.as`:

- `frameOf(String)` her etiketi 1. kare sayar (`:53`),
- `scenes` boş, `currentLabel` yok,
- `addFrameScript` yalnızca 0. kareyi zamanlar (`:85-90`),
- yüklenen SWF'de yalnızca frame sayısı vardır; frame script/grafik yok (sınıf yorumunda ADAPTATION).

**Etki:** Loader ile SWF intro yükleyen, etiketle `gotoAndPlay("...")` yapan veya frame script bekleyen
oyunlar farklı davranır. Oynatma döngüsünün son karede takılması ayrıca RF-44'tedir. 23 oyunun
çoğu için bilinçli sınır; yeni oyunlarda tuzak.

### RF-17 — Number `toPrecision` / `toExponential`

Ruffle `number.rs` bu iki metodu uygular. FlashPorter `model.py` yalnızca `toFixed`/`toString` bilir;
`toPrecision`/`toExponential` çağrıları dyn çağrıya düşer, Number'da metot yoktur.

### RF-18 — Date `parse` saat dilimi ve invalid-date setter'ları

Ruffle `date.rs:1147-1236` `YYYY/MM/DD`, `MM/DD/YYYY`, `Mon/DD/YYYY`, `HH:MM:SS` ve
`GMT+HHMM`/`UTC+HHMM` saat dilimlerini okur; saat dilimini sonuca uygular. FlashPorter
`Date.as:112-142` aynı tarih biçimlerini bilir, ancak `GMT`/`UTC` belirtecini yok sayar (yerel = UTC
adaptasyonu); `"1 Jan 2026 12:00:00 GMT+0300"` farklı anlama gelir. Ayrıca `setMonth`/`setDate`
invalid tarihte (`NaN`) ECMA'daki gibi 1970'e dönmez (`Date.as:180-188`); `setFullYear`'da `NaN`
özel olarak 0 yapılıyor, diğerlerinde yapılmıyor. (Ruffle'ın ISO `T` biçimini desteklediği
varsayılmamalı; bu madde yalnızca saat dilimi/setter farkıdır.)

### RF-19 — XML entity/flags

Ruffle `e4x` sayısal entity'leri (`&#65;`, `&#x41;`) ve `XML.ignoreWhitespace`,
`XML.prettyPrinting`, `XML.ignoreComments` ayarlarını uygular. FlashPorter `xml_unescape`
(`as3rt.c:2703-2725`) yalnızca `lt/gt/amp/quot/apos` bilir; sayısal entity'ler metin olarak kalır.
XML çıktısı her zaman 2 boşluk girintili; `prettyPrinting=false` etkisiz. Ayrıntı ve düğüm modeli
farkı: RF-35–RF-37.

### RF-20 — String `localeCompare` ve Unicode case

`localeCompare` FlashPorter'da yok (dyn çağrı uyarısı). `toLowerCase`/`toUpperCase` ASCII (RF-08).

---

## 3.5 İkinci tur — display list, metin, XML ve ağ (RF-21–RF-46)

Bu bölüm ikinci taramada eklendi. Ruffle kaynağı yine `710759d` (2026-11-26); FlashPorter satırları
bu tarihteki ağaçtandır. Ruffle'ın Flash Player olmadığı kuralı burada da geçerli: özellikle
`[Ruffle]` işaretli maddelerde kesin Flash davranışı ayrıca doğrulanmalı.

### A. Çevirici ve derleme

### RF-21 — `Array.forEach/map/filter/every/some` yok [API]

**Ruffle:** `core/src/avm2/globals/Array.as:176,178,180,201,216` bu beş metodu
`AS3 native function ...(callback:Function, receiver:* = null)` olarak tanımlar.

**FlashPorter:** `model.py` Array metot listesinde yoklar; çalışma zamanında da
`as3rt.c:3625-3626` `ARRAY_METHODS` ve `as3rt.c:4007-4068` liste dalı bunları bilmez. Deneme:

```as3
var a:Array = [1, 2, 3];
var b:Array = a.map(function(v:*, i:int, arr:Array):* { return v * 2; });
```

Üretilen C:

```c
b = ((As3List *)any_to_obj(dyn_callv_site(&_ds2, NULL, any_obj(a), "map", 1,
    (Any[]){any_fn4(_env, (void *)ArrFuncProbe_fn2, ArrFuncProbe_fn2_thunk, 3)})));
```

`dyn_callv_in` liste dalında `map` yoktur; "no such method" uyarısı verilir ve `undefined` döner.
`forEach`, `filter`, `every`, `some` için de aynı. `ARRAY_METHODS` ayrıca `sort`/`sortOn` içermez;
`Array.prototype.sort` bir değer olarak alınırsa o da kaybolur (statik `arr.sort()` yolu çalışır).

**Etki:** AS3'te yaygın olan fonksiyonel dizi kodu sessizce çalışmaz; `map` sonucu `null`,
`filter` sonucu `null`, `every`/`some` sonucu `false` olur.

**Öneri:** Bu beş metodu `dyn_callv_in` ve `List_*` yardımcılarına ekle; callback'i
`(element, index, array)` ile çağır, `receiver` verilmişse `this` yap. `Vector` için de aynı yolu
kontrol et.

### RF-22 — `Array.sort(UNIQUESORT)` eşitlikte `0` yerine `null` dönüyor [Ruffle]

**Ruffle:** `core/src/avm2/globals/array.rs:739-743` eşit öğe görülünce sıralamayı iptal eder ve
`0` döndürür.

**FlashPorter:** `as3rt.c:1781-1783`:

```c
if ((sortOptions & 4) && sortEqualSeen) {
    result = NULL; /* UNIQUESORT with equal items: AS3 returns 0 (here null) */
```

`List_sort`/`List_sortOn` dönüş tipi `As3List *` olduğu için `null` C pointer'ı AS3 `null` olur;
Flash'ta dönüş `0` sayısıdır.

**Etki:** `if (a.sort(Array.UNIQUESORT) === 0)` gibi bir kontrol Flash'ta doğru, burada yanlış
çalışır. Aynı durum `sortOn(..., Array.UNIQUESORT)` için de geçerli.

**Öneri:** `sort`/`sortOn` yolunu `Any` döndürecek şekilde ayır; eşitlikte `any_num(0)` üret.
`RETURNINDEXEDARRAY` sonucunu bozmadan yap.

### RF-23 — `Rectangle.size/topLeft/bottomRight` setter'ı geçersiz C üretiyor [Ç]

**FlashPorter:** `model.py:430` `Rectangle` alanlarını `left/right/top/bottom/topLeft/bottomRight/size`
diye listeler; `flash/flash.h:109-120` yalnızca **getter**'ları ve `left/right/top/bottom` setter'larını
tanımlar. `tools/as2c/emit.py:1610-1617` setter ararken `Rectangle_set_size` bulamayınca getter
ifadesine atama üretir:

```c
Rectangle_get_size(r) = (*Point_alloc(2, 2));
Rectangle_get_topLeft(r) = (*Point_alloc(5, 6));
Rectangle_get_bottomRight(r) = (*Point_alloc(7, 8));
```

Bu üç satır C'de geçersizdir. Aynı `Rectangle_get_size(r) = ...` ifadesini içeren minimal dosya
`arm-none-eabi-gcc -c` ile derlenince:

```
error: lvalue required as left operand of assignment
```

**Etki:** `rect.size = ...`, `rect.topLeft = ...`, `rect.bottomRight = ...` kullanan oyun/kütüphane
derlenmez; hata çevirici raporunda görünmez, C derlemesinde çıkar.

**Öneri:** `Rectangle_set_size`, `Rectangle_set_topLeft`, `Rectangle_set_bottomRight` C
yardımcılarını ekle (veya setter'ı `Rectangle_setTo`/`offset` ile üret); `x_Assign`'da builtin
getter'a atama yolunu hata olarak raporla.

### B. Display list ve fare

### RF-24 — `width`/`height` setter'ı `scaleX`/`scaleY` 0 iken hiçbir şey yapmıyor [Ruffle]

**FlashPorter:** `DisplayObject.as:500-517`:

```as3
var w:Number = width;
if (w != 0 && scaleX != 0)
    scaleX = value / (w / scaleX);
```

`scaleX == 0` iken `width` getter'ı 0 döner, dolayısıyla koşul false olur ve atama yok sayılır.
`scaleX = 0; obj.width = 100;` sonrasında nesne 0 genişlikte kalır.

**Ruffle:** `display_object.rs` `set_width`/`set_height`, mevcut ölçeği değil nesnenin **içkin
sınırlarını** (`bounds(BoundsMode::Script)`) kullanır; `object_width != 0` olduğu sürece yeni ölçeği
uygular. Yani 0'dan açma çalışır.

**Etki:** `scaleX = 0` ile başlayıp `width`/`height` ile açılan pop-in animasyonları ve UI
yerleşimleri 0'da kalır.

**Öneri:** İçkin genişliği ölçekten bağımsız hesapla (`boundsMeasure` benzeri bir yol) ve
`scaleX == 0` olsa bile `scaleX = value / intrinsicWidth` yap.

### RF-25 — `hitTestPoint(shapeFlag=true)` ve fare seçimi sınır kutusuyla yapılıyor [Ruffle]

**FlashPorter:** `DisplayObject.as:519-524`:

```as3
// shapeFlag is taken as false: the bounding box decides
public function hitTestPoint(x:Number, y:Number, shapeFlag:Boolean = false):Boolean
{
    var b:Array = boundsThrough(concatenatedMatrix());
    return b != null && x >= b[0] && x < b[2] && y >= b[1] && y < b[3];
}
```

`DisplayObjectContainer.mouseTargetAt` (`DisplayObjectContainer.as:37-69`) da `hitTestPoint(x, y)`
çağırır; yani fare hedefi de sınır kutusudur.

**Ruffle:** `display_object.rs:719-761` `shapeFlag` için `hit_test_shape(... AVM_HIT_TEST)` kullanır;
`display_object_container.rs:530-579` `getObjectsUnderPoint` de `hit_test_shape` ve
`SKIP_MASK | SKIP_INVISIBLE` kullanır.

**Etki:** Saydam PNG kenarları, daire/üçgen şekillerin boş köşeleri tıklamayı yakalar; alttaki
buton/nesne tıklanamaz. `hitTestPoint(x, y, true)` saydam alanda da `true` döner.

**Öneri:** En azından bitmap alpha ve Graphics dolgusu için şekil testi ekle; `shapeFlag`'i
`hitTestPoint`'te uygula; `mouseTargetAt` şekil testini kullansın.

### RF-26 — `MOUSE_OVER/OUT/ROLL_OVER/ROLL_OUT`, çift tıklama, tekerlek ve sağ/orta tık hiç gönderilmiyor [Kesin]

**FlashPorter:** `platform/flash/flash_port.c:120-130` tek bir `mouse_event` fonksiyonu yalnızca
verilen türü gönderir. Çağrı yerleri `306-316`:

```c
mouse_event(downTarget, "mouseDown", sx, sy, true);
mouse_event(mouse_target(sx, sy), "mouseMove", sx, sy, true);
mouse_event(up, "mouseUp", lastX, lastY, false);
mouse_event(up, "click", lastX, lastY, false);
```

Depoda `mouseOver`, `mouseOut`, `rollOver`, `rollOut`, `doubleClick`, `mouseWheel` gönderen başka
bir yol yok; `MouseEvent` sabitleri yalnızca tanımlı.

**Etki:** Hover ile renk/ölçek değiştiren menüler, tooltip'ler, `ROLL_OVER` ile açılan alt menüler,
çift tıklama ve tekerlek ile zoom yapan oyunlar çalışmaz.

**Öneri:** `mouseTargetAt` sonucunu her karede önceki hedefle karşılaştır; hedef değişince
`rollOut`/`rollOver` (non-bubbling) ve `mouseOut`/`mouseOver` (bubbling, `relatedObject` ile)
gönder. Çift tıklama zaman penceresi, tekerlek delta'sı ve sağ/orta tuşları ekle.

### RF-27 — `Sprite.hitArea` ve `startDrag`/`stopDrag` etkisiz [Kesin]

**FlashPorter:** `Sprite.as:7` `public var hitArea:Sprite;`, `Sprite.as:44-45`:

```as3
public function startDrag(lockCenter:Boolean = false, bounds:Object = null):void {}
public function stopDrag():void {}
```

Depoda `hitArea` yalnızca bu tanımda geçer; `startDrag`/`stopDrag` başka yerde uygulanmaz.

**Etki:** Özel tıklama alanı (`hitArea`) kullanan butonlar ve sürükle-bırak (puzzle, kart, harita
kaydırma) çalışmaz; `startDrag` çağrısı sessizce hiçbir şey yapmaz.

**Öneri:** `mouseTargetAt`/`hitTestPoint` içinde `hitArea`'yı kullan; sürüklemede hedef nesneyi ve
`lockCenter`/`bounds`'u sakla, `mouseMove` ile `x/y` güncelle, `stopDrag` ile bırak. `MovieClip.enabled`
de fare hedeflemesinde dikkate alınmalı.

### RF-28 — `DisplayObject.blendMode` yalnızca `Bitmap` için uygulanıyor [Ruffle]

**FlashPorter:** `DisplayObject.as:176` alanı tanımlar; `DisplayObjectContainer.as:234-245`
`renderTree` çocukları çizerken `blendMode`'u geçirmez; `Graphics.render` normal karışım kullanır.
Yalnızca `Bitmap.as:47` kendi `blendMode`'unu `BitmapData.draw`'a verir.

**Etki:** `sprite.blendMode = BlendMode.ADD` veya bir `MovieClip`/`Shape` üzerinde `multiply`,
`screen`, `overlay` görsel olarak hiçbir şey değiştirmez; yalnızca doğrudan `Bitmap` nesnesinde
çalışır. Toplu blend (container'ın tüm çocuklarına uygulanması) da yoktur.

**Öneri:** Her `DisplayObject` için içeriği bir layer'a çizip `blendMode` ile hedefe aktar; en az
`Bitmap`, `Shape`/`Sprite` Graphics ve container yollarını kapsa. (Not: `BitmapData.draw`'ın
`blendMode=null` ile kaynağın kendi blendMode'unu kullanmaması Flash'a uygundur; bu ayrı bir hata
değildir.)

### RF-29 — `getObjectsUnderPoint` görünmezleri ve saydam alanları döndürüyor [Ruffle]

**FlashPorter:** `DisplayObjectContainer.as:74-85` her çocuk için `c.hitTestPoint(point.x, point.y)`
çağırır; bu sınır kutusu testidir (RF-25) ve `visible` kontrolü yoktur. Bu yüzden görünmez çocuklar
da listeye girer, saydam alanlar eşleşir.

**Ruffle:** `display_object_container.rs:530-579` `SKIP_MASK | SKIP_INVISIBLE` ve `hit_test_shape`
kullanır.

**Etki:** Görünmez katmanlar ve saydam PNG alanları "altındaki nesne" listesine girer; tıklama
hedefi ve hata ayıklama araçları yanlış nesneyi seçer.

**Not:** Dönüş sırası için Ruffle üstten alta döndürür; bazı Flash kaynakları alttan üste olduğunu
söylüyor. Bu nedenle **sırayı hata olarak yazmıyorum**; yalnızca şekil/görünürlük farkı kesin.
Flash Player'da sıra ayrıca doğrulanmalı.

### C. Metin, Loader ve ağ

### RF-30 — Eksik yerel resim `IOErrorEvent` yerine 1×1 magenta bitmap ve `COMPLETE` üretiyor [Kesin — 28.11.2026 kapandı]

**FlashPorter:** `Loader.as:60-81` bir resim URL'sinde her zaman:

```as3
if (isPicture(url))
    finish(new Bitmap(NativePicture.load(url)));
```

`NativePicture_load` = `Embed_bitmapData` (`flash/flash.h:339`); `flash.c:1489-1492` gömülü kayıt
yoksa **1×1 saydam magenta** bitmap döndürür. Eski `Loader.finish` (`Loader.as:279-304`) OPEN,
PROGRESS, INIT ve COMPLETE gönderiyordu; hata yolu yoktu.

**Flash:** yerel dosya yoksa `IOErrorEvent.IO_ERROR` (#2035/#2032) gönderir; `COMPLETE` gelmez ve
`content` oluşmaz.

**Etki:** `loader.contentLoaderInfo.addEventListener(IOErrorEvent.IO_ERROR, ...)` ile opsiyonel
dosya yükleyen oyunlar hatayı hiç görmez; ekranda magenta kare belirir.

**Öneri:** `NativePicture`'a "var mı" sorgusu ekle veya `Embed_bitmapData`'nın `missing` bilgisini
döndür; `Loader.load` bu durumda `IOErrorEvent` göndersin ve `finish` çağırmasın.

**28.11.2026 durumu:** Kapandı. `Loader.as:77-86` artık `NativePicture.exists(url)` false ise
`TimerQueue` üzerinden `IOErrorEvent` (#2035) gönderiyor; `flash/flash.h` `Embed_exists` eklendi.
`T_ScanLib` bu yolu (`picture ... 2035`) test ediyor.

### RF-31 — `LoaderInfo.width/height/bytesLoaded/bytesTotal` güncellenmiyor [Kesin — 28.11.2026 kısmi]

**FlashPorter:** `LoaderInfo.as:11-16` varsayılanları `bytesLoaded=1`, `bytesTotal=1`, `width=0`,
`height=0`; eski `Loader.finish` yalnızca `content`, `loadedBy` ve `url` atıyordu (`Loader.as:279-304`).
Yüklenen resim/SWF'nin boyutu ve byte sayısı hiç yazılmıyordu.

**Flash:** COMPLETE sırasında `contentLoaderInfo.width/height` içerik boyutu, `bytesLoaded`/
`bytesTotal` dosya boyutudur. Ruffle `loader_info.rs:81-120,200-214,379-393` bu değerleri içerikten
ve byte sayacından okur.

**Etki:** `loader.contentLoaderInfo.width` ile yerleşim yapan, `bytesTotal` ile ilerleme çubuğu
çizen yükleyiciler 0/1 görür.

**Öneri:** `finish` içinde BitmapData boyutunu veya SWF genişlik/yükseklik başlığını, byte sayısını
`_info`'ya yaz; ilerleme olaylarını gerçek değerlerle gönder.

**28.11.2026 durumu:** Kısmi. `Loader.as:288-292` yüklenen `Bitmap`'in `width/height` değerlerini
artık `_info`'ya yazıyor (`T_ScanLib` 320×200 bekliyor). `bytesLoaded`/`bytesTotal` hâlâ 1; SWF ve
diğer içeriklerin boyutu yok. `LoaderInfo.bytes` de doldurulmuyor.

### RF-32 — `URLLoader.close` ve `URLStream` iptali/ikili verisi [Kesin — 28.11.2026 kısmi]

**URLLoader:** Eski kod `TimerQueue.add` id'sini saklamıyordu; `close()` boştu. `load`
tamamlanmadan `close()` çağrılırsa bekleyen callback yine çalışır ve OPEN/PROGRESS/COMPLETE veya
IO_ERROR gönderir; ikinci bir `load` da öncekini iptal etmiyordu.

**28.11.2026 durumu:** `URLLoader.as:20-65` artık `_loading` sayacı tutuyor; `close()` ve yeni
`load()` eski callback'i `id != self._loading` ile geçersiz kılıyor. Bu yarı kapandı.

**URLStream:** `URLStream.as:22-45` dosyayı `NativeFile.read` ile **metin** olarak okur ve
`writeUTFBytes(text)` ile ByteArray'e yazar. `writeUTFBytes` `strlen` kullanır; ikili dosyada ilk
NUL'da kesilir. Ayrıca `close()` yalnızca `connected=false` yapar, bekleyen callback'i durdurmaz.
`URLStream` yalnızca `readBytes`, `readUTFBytes`, `readUnsignedByte` ve `readInt` sunar; Flash'ın
`readShort`, `readFloat`, `readDouble`, `readBoolean`, `readUTF` gibi metotları yoktur.

**Etki:** İptal edilen yükleme sonradan olay gönderir; URLStream ile indirilen ikili dosya (resim,
ses, SWF) bozulur. `URLLoader.dataFormat = BINARY` de aynı metin yolundan geçer (RF-32/URLLoader
yorumunda ADAPTATION).

**Öneri:** `_pending`/`_generation` alanları ekle, `close()` ve yeni `load()` eski callback'i
geçersiz kılsın. URLStream/URLLoader BINARY için byte tabanlı okuma ve `ByteArray.writeBytes`
kullan.

### RF-33 — `TextField` girişi, odağı ve seçimi yok [API]

**FlashPorter:** `TextField.as:28` `type` alanı, `:460-466` `setSelection` boş ve
`selectionBeginIndex/selectionEndIndex/caretIndex` sabit 0. `flash_port.c` klavye olaylarını
doğrudan sahneye gönderir; `FocusEvent`, `TextEvent.TEXT_INPUT`, `Stage.focus` veya bir metin
girişi yolu yoktur. `maxChars`/`restrict` yalnızca kullanıcı girişini sınırlayan Flash alanlarıdır;
burada giriş olmadığı için etkisizdir.

**Etki:** `type = TextFieldType.INPUT` alanına yazı yazılamaz; şifre alanı, isim girişi, arama
kutusu, `setSelection`/caret kullanan editörler çalışmaz. `FocusEvent.FOCUS_IN/OUT` dinleyen kod
hiç çağrılmaz.

**Öneri:** En azından tek satırlık bir giriş yolu (3DS yazılım klavyesi veya PC klavyesi), odak
hedefi, `TextEvent.TEXT_INPUT`/`KEY_DOWN`, `maxChars`/`restrict` ve `setSelection` ekle. Giriş
yoksa alanları "sessiz no-op" yerine belgeleyip oyunun `hasIME` kontrolüne bırak.

### D. XML / E4X

### RF-34 — `XMLList.toString()` virgüllü liste veya markup dönüyor [Ruffle]

**FlashPorter:** `as3rt.c:4023` liste `toString` çağrısını `List_toString(l)` ile yapıyor; XML
öğeleri için bu `"1,2"` üretir. `XmlList_toString` (`as3rt.c:3221-3226`) tanımlı ama **hiç
kullanılmıyor**; ayrıca birden fazla öğede `XmlList_toXMLString` çağırdığı için doğru metni değil
markup'ı üretir.

**Ruffle:** `core/src/avm2/globals/xml_list.rs` `to_string`: içerik basitse
`simple_content_to_string` (metinlerin birleşimi), değilse XML string. `xml.b.toString()` iki
`<b>1</b><b>2</b>` için `"12"` olmalı; FlashPorter `"1,2"` verir.

**Etki:** `xml.items.toString()` ile kayıt/karşılaştırma yapan kod yanlış metin alır; `XMLList`
üzerinden `String(...)` da aynı yolu kullanır (KS-35'in `Any` tarafı).

**Öneri:** XMLList `toString`'i `XmlList_toString`'e yönlendir; çok öğeli durumda her öğenin
`Xml_toString` sonucunu ayraçsız birleştir, yalnızca karmaşık içerikte `toXMLString` kullan.

### RF-35 — XML metin/düğüm modeli: sıra, `children()`, `text()`, `attributes()` [Kesin]

**FlashPorter:** `as3rt.c:2808-2837` bir elemanın doğrudan metnini çocuklarından bağımsız olarak
`x->text` içinde toplar; `3144-3157` yazarken **tüm metni çocuklardan önce** yazar. Örnek:

```xml
<a>Hello <b>x</b> world</a>
```

`<b>` çocuk listesinde, `"Hello "` ve `" world"` tek `text` alanında olduğu için çıktı
`<a>Hello  world\n  <b>x</b>\n</a>` olur; `world` yanlış yere taşınır.

Ayrıca:
- `Xml_children` (`:2875-2879`) yalnızca element çocuklarını döndürür; Flash `children()` metin,
  yorum ve processing-instruction düğümlerini de sırayla döndürür.
- `Xml_text` (`:2940-2946`) tek bir metin parçası döndürür; Flash `text()` birden çok metin
  düğümünü XMLList olarak döndürür (`text1`, `<hr/>`, `text2` örneğinde iki öğe).
- `Xml_attributes` (`:2932-2938`) yalnızca değerleri döndürür; Flash `attributes()` attribute
  düğümleri döndürür (`xml.attributes()[0].name()` çalışır).
- `xml.@id` / `xml.attribute("id")` düz String döndürür (`Xml_attr`, `as3rt.c:2852-2858`);
  Flash'ta XMLList/attribute düğümüdür. `xml.@id.length()` burada string uzunluğu, Flash'ta
  XMLList uzunluğu (1) verir.

**Ruffle:** `e4x.rs` ve `e4x` düğüm modeli metin/attribute/comment/PI düğümlerini ayrı tutar;
`xml_list.rs` `children`/`text`/`attributes` bunları sırayla döndürür.

**Etki:** Karışık içerikli XML kayıtları bozulur; `xml.children().length()` ve `xml.text()[1]`
yanlış; attribute adına ihtiyaç duyan E4X kodu çalışmaz.

**Öneri:** Düğüm modelini sıralı bir çocuk listesi (element + text + comment + PI + attribute)
olarak genişlet veya en azından metin düğümlerini çocuk sırasında temsil et; `children`, `text`,
`attributes` ve yazıcıyı buna göre düzelt.

### RF-36 — XML sayısal entity'leri ve attribute kontrol karakterleri [Kesin]

**FlashPorter:** `xml_unescape` (`as3rt.c:2703-2725`) yalnızca `&lt; &gt; &amp; &quot; &apos;`
bilir; `&#65;`, `&#x41;` gibi sayısal karakter referansları metin olarak kalır. `xml_escape_into`
(`:3105-3119`) attribute değerlerinde yalnızca `< > & "` kaçırır; `\n`, `\r`, `\t` ham yazılır.

**XML/Flash:** sayısal karakter referansları (`&#...;`, `&#x...;`) XML standardının zorunlu
parçasıdır ve Flash XML'de çözülür. **Ruffle:** `e4x.rs:1476-1495` `escape_attribute_value`
`\n -> &#xA;`, `\r -> &#xD;`, `\t -> &#x9;`, `\0 -> &#x0;` yapar.

**Etki:** `new XML("<a>&#65;</a>").a` `"A"` yerine `"&#65;"`; `toXMLString()` sonrası yeniden
parse edilen attribute'daki satır sonu boşluğa dönüşür.

**Öneri:** `xml_unescape`'e ondalık/onaltılık `&#...;` çözümü, `xml_escape_into`'ya attribute
kontrol karakteri kaçışı ekle.

### RF-37 — XML ayarları, namespace/QName ve eksik metotlar [API]

**FlashPorter:** XML ayarları yoktur:
- `XML.ignoreWhitespace`, `XML.prettyPrinting`, `XML.prettyIndent`, `XML.ignoreComments`,
  `XML.ignoreProcessingInstructions` alanları/ayarları yok; parser her zaman yalnızca boşluk olan
  metni atar, yorum/PI'yi siler; yazıcı her zaman 2 boşluk girintiler (`as3rt.c:3128-3160`).
- Eleman/attribute adları ham `"ns:tag"` dizesidir; `Xml_name` düz String döndürür. `QName.uri/
  localName`, `Namespace`, `xml.namespace()`, `namespaceDeclarations()`, `@ns::attr` yoktur.
- `comments()`, `processingInstructions()`, `normalize()`, `contains()`, `hasComplexContent()`,
  `hasSimpleContent()`, `nodeKind()`, `prependChild()`, `insertChildBefore/After()`, `replace()`,
  `setChildren()`, `toJSON()` gibi E4X metotları yoktur.

**Ruffle:** `e4x.rs` namespace'leri, QName'leri ve XML ayarlarını uygular; `globals/xml.rs` ve
`xml_list.rs` bu metotları sağlar.

**Etki:** Namespace'li XML (SOAP/RSS/oyun verisi), `xml.name().localName`, yorum/PI koruma ve
`XML.prettyPrinting=false` kullanan kod çalışmaz; `xml.@ns::id` yanlış ada bakar.

**Öneri:** Öncelik sırası: ayarlar (ignoreWhitespace/prettyPrinting/ignoreComments), QName/namespace
çözümü, ardından eksik metotlar. Namespace desteği olmadan E4X'i "tam" saymamalı.

### E. RegExp, String ve Date

### RF-38 — `RegExp.exec` sonucunda `index` ve `input` yok [Ruffle]

**FlashPorter:** `RegExp.as:417-437` `result()` yalnızca `[match, group1, ...]` dizisi döndürür;
`exec` bu diziyi olduğu gibi verir.

**Ruffle:** `reg_exp.rs:205-249` sonuç dizisine `index` (eşleşme başlangıcı) ve `input` (aranan
string) dinamik özelliklerini ekler. Flash belgesi de bu iki özelliği garanti eder.

**Etki:** `var m:Object = re.exec(s); m.index` → `undefined`; konum tabanlı ayrıştırma, vurgulama
ve `m.input` kullanan kod bozulur. Global olmayan `String.match` de aynı diziyi döndürür.

**Öneri:** `result()` içinde `out.index = m[0]; out.input = s;` ata (Array dinamik özellikleri
destekliyor); `String.match` non-global yolu da aynı nesneyi kullansın.

### RF-39 — String deseni `/.../` ise `replace` onu RegExp sanıyor [Kesin]

**FlashPorter:** `as3rt.c:830-879` `as3_str_replace` her string deseni için:

```c
if (pat[0] == '/' && strrchr(pat + 1, '/') != NULL) {
    ...
    pat = bytes_dup(pat + 1, ...); /* "/b/" -> "b" */
}
```

Bu, gerçek bir RegExp nesnesiyle karıştırılıyor. Örnek:

```as3
"a/b/c".replace("/b/", "X")
// Flash: "a/X/c"; FlashPorter: "aXc"
```

Aynı sorun dinamik (`*`) bir değerde taşınan RegExp için de var: `as3_str_replace`, `as3_str_match`,
`as3_str_search` ve `as3_str_split` yalnızca sınırlı bir metin yorumu yapar; gerçek RegExp motoru
yalnızca statik tipte `RegExp` argümanıyla devreye girer.

**Ruffle:** `core/src/avm2/globals/string.rs:326-343` String deseni **literal** kabul eder; yalnızca
RegExp nesnesi regexp yolunu kullanır.

**Etki:** Dosya yolu, URL, `/` içeren etiketlerde yanlış değiştirme; `*` ile taşınan RegExp'lerde
sessiz yanlış sonuç.

**Öneri:** Slash sezgisini kaldır; yalnızca gerçek `RegExp` sınıfı için `RegExp.stringReplace`/
`stringMatch`/`stringSearch`/`stringSplit` çağır. Dinamik değerlerde çalışma zamanı sınıf kontrolü
yap.

### RF-40 — Date: invalid string'ler, `toJSON` ve setter'lar [Ruffle — 28.11.2026 kısmi]

**FlashPorter:** `Date.as:255-278` `toDateString`/`toTimeString`/`toLocaleDateString`/
`toLocaleTimeString` `isNaN(_t)` kontrolü yapmadan `DAYS[getDay()]`/`MONTHS[getMonth()]` indeksler;
invalid tarihte `"undefined undefined NaN"` gibi metin üretir. `Date.toJSON` yoktur; Flash'ta
`Date.toJSON` `Date.toString()` sonucunu döndürür (Ruffle `Date.as:45-48`), bu yüzden
`JSON.stringify(new Date(...))` burada Date'in public alanlarını/boş nesneyi yazar. RF-18'deki
`GMT/UTC` saat dilimi ve invalid tarihte `setMonth`/`setDate`/`setHours` farkı da burada geçerli.

**Etki:** Hatalı tarih gösterimi; `JSON.stringify(new Date(...))` yanlış/boş; invalid tarihte
setter'lar `NaN` döndürür.

**Öneri:** Tüm metin metotlarında `isNaN(_t)` için `"Invalid Date"` döndür; `toJSON` ekle ve
`toString()` döndür; tüm setter'larda `var t:Number = isNaN(_t) ? 0 : _t;` kullan; `parse`'ta
`GMT`/`UTC` ofsetini uygula.

**28.11.2026 durumu:** Kısmi. `Date.toString` ve `toUTCString` artık `isNaN(_t)` için
`"Invalid Date"` döndürüyor; `toDateString`, `toTimeString`, `toLocale*`, `toJSON` ve `GMT/UTC`
parse hâlâ açık.

### F. Grafik, sahne, ses ve kalan yüzey

### RF-41 — Grafik gradyanları: çizgi gradyanı ilk renge düşüyor, spread/focal yok [Kesin]

**FlashPorter:** `Graphics.as:109-115` `lineGradientStyle`:

```as3
if (_line != null && colors.length > 0)
    _line = [_line[0], uint(colors[0]) & 0xFFFFFF, Number(alphas[0])];
```

Yani gradyan çizgi tamamen ilk rengin düz çizgisi olur. `beginGradientFill` (`:74-81`) yalnızca
tür/renk/alpha/ratio/matrix saklar; `spreadMethod` (`pad/reflect/repeat`), `interpolationMethod`
(`rgb/linearRGB`) ve `focalPointRatio` yok sayılır.

**Ruffle:** `graphics.rs` gradyan çizgilerini ve bu parametreleri uygular.

**Etki:** Gradyan çizgili UI/vektör sanat düz renge döner; radial gradyanın odak noktası ve
repeat/reflect dolguları yanlış görünür.

**Öneri:** `_line` içinde gradyan dizisini sakla ve `strokePolygon`'da gradyan örnekle; fill
dizisine spread/interpolation/focal ekle ve raster tarafında uygula.

### RF-42 — `Stage.color` değişiklikleri ve sahne modları uygulanmıyor [Kesin]

**FlashPorter:** `Stage.as:11-35` `color`, `scaleMode`, `align`, `displayState`, `quality` alanları
vardır. `platform/flash/flash_port.c:15,65,394,515,526` `stageColor` yalnızca `Flash_init`'te
ayarlanır ve her karede bu statik değer kullanılır; `stage.color` sonradan okunmaz. `scaleMode`/
`align`/`displayState`/`quality` platformda hiç okunmaz; `Event.RESIZE` de gönderilmez.

**Etki:** `stage.color = 0x000000` arka planı değiştirmez; `StageScaleMode.NO_SCALE`/fullscreen
ayarları etkisizdir; pencere yeniden boyutlanınca sahne/ölçek güncellenmez.

**Öneri:** Her karede `stage.color`'ı okuyup `stageColor`'ı güncelle; ölçek/align/displayState'i
platform penceresine uygula; boyut değişiminde `RESIZE` gönder.

### RF-43 — Ses master pan, kanal peak'leri ve `System.exit` [API]

- `Sound.as:81` `SoundMixer.soundTransform.volume` ile çarpar ama **`SoundMixer.soundTransform.pan`**
  değerini hiç kullanmaz; master pan tüm kanallara uygulanmaz.
- `SoundChannel.as:19-20` `leftPeak`/`rightPeak` alanları tanımlıdır ama hiçbir yerde atanmaz;
  görselleştirici/peak metre kullanan oyunlar 0 görür.
- `System.as:17` `System.exit(code)` boştur; oyunun "çık" çağrısı hiçbir şey yapmaz (3DS'te HOME'a
  dönüş veya PC'de kapanış beklenir).

**Öneri:** Master pan'i kanal pan'iyle birleştir; backend'den peak değerlerini oku; `System.exit`'i
platform çıkışına bağla (en azından ana döngüyü durdur).

### RF-44 — `MovieClip.play()` son karede başa dönmüyor [Ruffle]

**FlashPorter:** `MovieClip.as:68-80` `advanceAll` yalnızca `_frame < _frames` iken ilerler; son
kareye gelince `_playing=false`, listeden çıkarır. `play()` yalnızca `_playing=true` yapar; son
karede tekrar `advanceAll` çalışsa bile `_frame < _frames` false olduğu için 1'e dönmez.

**Flash/Ruffle:** `play()` son karede bir sonraki karede 1. kareye döner (son karede `stop()` frame
script'i yoksa). FlashPorter yüklenen SWF'lerde frame script çalıştırmadığı için son karede hep
durur.

**Etki:** `currentFrame` döngüsünü bekleyen intro/transition mantığı son karede takılır; `play()`
çağrısı görsel olarak da bir şey yapmaz.

**Öneri:** `advanceAll`'da `_playing` ve `_frame >= _frames` ise `_frame = 1` yap; son karede
`stop()` çağrısını frame script'i temsil eden ayrı bir mekanizma olarak ele al.

### RF-45 — DisplayObject görsel alanları: `scale9Grid`, `cacheAsBitmap`, `filters`, `pixelSnapping` [API/ADAPTATION]

**FlashPorter:** `DisplayObject.as:36,176-189` alanları tanımlar; `filters` hiçbir yerde okunmaz
(`BitmapFilter.as:1-3` yorumu bunu "filters are not drawn: ADAPTATION" diye belgeler). `scale9Grid`,
`cacheAsBitmap`, `opaqueBackground` ve `Bitmap.pixelSnapping` (`Bitmap.as:13`) render yolunda
kullanılmaz. `rotationX/Y/Z`, `z`, `scaleZ` yalnızca alan olarak durur; display list 2D çizer.

**Etki:** 9-slice buton/panel ölçeklemesi bozulur; `cacheAsBitmap` performansı değiştirmez;
`filters` (glow, blur, drop shadow) hiç görünmez; bitmap hizalaması pixel snapping yapmaz.
`filters` belgelenmiş bir adaptasyon; diğerleri sessiz eksik.

**Öneri:** En azından `scale9Grid` ve `pixelSnapping` uygula; `filters` için desteklenenleri
(`GlowFilter`, `DropShadowFilter`, `BlurFilter`, `ColorMatrixFilter`) layer üzerinden uygula veya
"desteklenmiyor" uyarısını oyun başında ver.

### RF-46 — Kalan API yüzeyi (özet) [API]

Ruffle'da olup FlashPorter'da hiç olmayan veya hiç gönderilmeyen başlıca yüzey:

- `flash.display.SimpleButton` (up/over/down/hitTestState) — dosya/model yok.
- `flash.text.StyleSheet` — yok; `TextField.styleSheet` yalnızca alan.
- `flash.display.GraphicsPath` ve `Graphics.drawTriangles`/`drawGraphicsData` — yok (RF-15).
- `flash.events.TouchEvent` — sınıf var ama hiç dispatch edilmiyor; 3DS stylus'u bilinçli olarak
  `MouseEvent`'e eşleniyor (`Multitouch.supportsTouchEvents=false`).
- `FocusEvent`/`TextEvent` — sınıf var, dispatch yok (RF-33).
- `flash.net.NetConnection`, `NetStream`, `Socket`, `XMLSocket` — yok; ağ/video 3DS'te yok.
- `flash.media.Camera`, `Microphone` — yok.
- `flash.system.System.exit` — boş (RF-43).

**Etki:** Bu sınıfları kullanan oyunlar derleme/çalışma zamanında eksik kalır. 23 Flixel oyununun
kaynak ağacında bu adların bir kısmı geçiyor (ör. `SimpleButton` Fearless/Blocks/LevelUp/Snailiad
ağaçlarında, `startDrag` Blocks Cometh `Window` ve Flex `IContainer` içinde, `filters` Anodyne/
Blocks/Fearless kaynaklarında). Ancak bunların çoğu Flex/Newgrounds/plugin kütüphanesinde ve aktif
oyun yolunda olup olmadığı ayrıca doğrulanmadı; bu yüzden "23 oyunun hiçbiri kullanmıyor" denemez.

---

## 4. Ruffle'ın doğruladığı eski bulgular

- **KS-66 `getBounds(null)`** (RF-11): doğru.
- **KS-65 `scrollRect` hit test**: Ruffle `scrollRect`'i ayrı bir "internal" rect olarak tutar;
  FlashPorter'ın `scrollRect.x/y`'yi yok sayması hâlâ açık.
- **KS-70 broadcast dinleyicilerinin güçlü tutulması**: Ruffle `useWeakReference`'i henüz
  uygulamıyor (TODO); FlashPorter'ın weak desteği Ruffle'dan ileri. Bu bir hata değil.
- **KS-29/KS-36**: Ruffle ile uyumlu; hata değil (RF-12).

---

## 5. Yeniden üretim

### RF-01

```
python tools/as2c/as2c.py --src <tmp> --flixel <tmp> --out <tmp>/out --only ArrDefaultsProbe
```
`gen_report.txt`: `classes that crashed the tool: 1`, `list index out of range`;
traceback `emit.py:2515`.

### RF-02

Yukarıdaki `StrDefaultsProbe` çevirisi:

```c
as3_str_indexOf(AS3_NN(const char *, s), 0)
as3_str_lastIndexOf(AS3_NN(const char *, s), 0x7fffffff)
as3_str_replace(AS3_NN(const char *, s))
as3_str_search(AS3_NN(const char *, s))
as3_str_match(AS3_NN(const char *, s))
```

### RF-03…RF-46

Kod karşılaştırması; Ruffle satırları yukarıda. Kesin olmayan maddeler `[Ruffle]` işaretli ve
Flash Player'da ayrıca doğrulanmalı.

### RF-21

```
python tools/as2c/as2c.py --src <tmp> --flixel <tmp> --out <tmp>/out --only ArrFuncProbe
```

`ArrFuncProbe.c`: `a.map(...)` / `forEach` / `filter` / `every` / `some` çağrıları
`dyn_callv_site(..., "map", ...)` olarak üretilir; `as3rt.c:4007-4068` liste dalında bu adlar yoktur.
`gen_report.txt`: `dynamic names: 5`.

### RF-23

`RectProbe.as` / `RectProbe2.as` çevirisi:

```c
Rectangle_get_size(r) = (*Point_alloc(2, 2));
Rectangle_get_topLeft(r) = (*Point_alloc(5, 6));
Rectangle_get_bottomRight(r) = (*Point_alloc(7, 8));
```

`devkitARM` GCC ile:

```
$ arm-none-eabi-gcc -c rect_lvalue.c
error: lvalue required as left operand of assignment
```

---

## 6. Öneri sırası

1. **RF-23, RF-01, RF-02:** doğrudan derlemeyi kıran/çökerten çevirici hataları.
2. **RF-31 (kalan bytes):** LoaderInfo `bytesLoaded`/`bytesTotal`/`bytes` hâlâ 1/boş; RF-30
   (eksik resim IOError) 28.11'de kapandı.
3. **RF-21, RF-22:** Array fonksiyonel metotları ve `UNIQUESORT`.
4. **RF-25, RF-26, RF-27:** fare hedefi, hover/roll ve sürükleme; menü/buton oyunlarını doğrudan
   etkiler.
5. **RF-24, RF-28, RF-29:** width/height, blendMode, getObjectsUnderPoint.
6. **RF-32 (URLStream kalanı), RF-33:** ikili veri/iptal ve metin girişi; `URLLoader.close`
   28.11'de kapandı.
7. **RF-34–RF-37:** XMLList/XML düğüm modeli, entity, namespace.
8. **RF-38–RF-40:** RegExp `index/input`, String slash tuzağı, Date.
9. **RF-41–RF-44:** gradyan, Stage, ses/çıkış, MovieClip döngüsü.
10. **RF-45–RF-46:** görsel alanlar ve kalan API yüzeyi; gerçek oyun ihtiyacına göre.

Bu maddelerden özellikle RF-21…RF-29 ve RF-34…RF-39 için önce başarısız test yazılmalı.
RF-13+ API'leri için oyunların gerçekten hangilerini kullandığı `all_games.py`/kod taramasıyla
belirlenmeli; Ruffle'ın kendisi Flash Player olmadığı için `[Ruffle]` maddelerinde Flash'ta
doğrulama yapılmadan üretim kodu değiştirilmemeli.

---

## 7. Kapsam / doğrulama

- Ruffle commit `710759d` (2026-11-26); ikinci turda `core/src/avm2/globals/flash/display`,
  `text`, `events`, `geom`, `net`, `media`, `utils`, `xml`, `xml_list`, `e4x`, `array`, `string`,
  `reg_exp`, `date`, `json` ve ilgili `display_object`/`edit_text` modülleri incelendi.
- Flash Player'ın kendisi çalıştırılmadı; Ruffle referanstır. `[Kesin]` yalnızca kodun kendisiyle
  kanıtlanan (çevirici/derleme veya hiç dispatch edilmeyen olay) maddeler içindir.
- FlashPorter tarafında 28.11.2026 koşusu **807/807** geçti (ASan + collector stress + incremental +
  nursery + marking + 3DS sözdizimi). `T_ScanLib` RF-30'u ve RF-31'in `width/height` tarafını kapsıyor;
  RF-31'in byte alanları ve diğer RF maddeleri için test yok.
- Ek denemeler: `fp_probe9` (Rectangle setter, derleme hatası), `fp_probe10` (Array fonksiyonel
  metotları, `dyn_callv`), `fp_probe6` (BitmapData eksik metotları), `fp_probe7/8` (argümansız
  String/Array metotları).
- Kod değiştirilmedi; bu bir karşılaştırma raporudur.

---

## 8. Tek tek doğrulama durumu

`Kod yolu`: FlashPorter kaynağındaki davranış okunarak kanıtlandı; gerçek Flash Player çalıştırılmadı.
`Ruffle`: beklenen Flash davranışı Ruffle kaynağına dayanıyor; Flash Player'da ayrıca doğrulanmalı.
`Prob`: as2c/derleme/çalıştırma denemesi yapıldı.

| RF | Doğrulama | Sonuç / sınır |
|---|---|---|
| RF-01 | `ArrDefaultsProbe` as2c çalıştırması | Kanıtlandı: `list index out of range`, sınıf üretilmiyor |
| RF-02 | `StrDefaultsProbe` üretilen C + `as3rt` imzaları | Üretilen C'de eksik argüman; derleme hatası beklenir |
| RF-03 | `JSON.as` ile `NativeReflect.publicVars` kod karşılaştırması | Kod kanıtı; Flash runtime'da ayrıca doğrulanmalı |
| RF-04 | `DisplayObject.broadcast` → `dispatchEvent` → capture kod yolu | Kod kanıtı |
| RF-05 | `as3_str_match` her yolda liste döndürüyor | Kod kanıtı; Ruffle null davranışı referans |
| RF-06 | `as3_str_replace` replacement'ı yalnızca metin olarak ekliyor | Kod kanıtı |
| RF-07 | `as3_str_search` doğrudan `as3_str_indexOf` | Kod kanıtı |
| RF-08 | `as3_str_toLowerCase/UpperCase` bayt bazlı C `tolower/toupper` | Kod kanıtı |
| RF-09 | `removeChildren` varsayılan `endIndex` ve döngü | Kod kanıtı; `removeChildren(5)` RangeError |
| RF-10 | `List_slice/concat/splice` hole'ları `LIST_AT` ile okuyor | Kod kanıtı; `LIST_LENGTH_MAX` sınırı |
| RF-11 | `getBounds(null)` ve `getRect` kod yolu; Ruffle karşılaştırması | Kod + Ruffle; Flash Player'da doğrulanmalı |
| RF-12 | Ruffle `Dictionary`/`script_object` kaynakları | Ruffle ile uyumlu; hata değil |
| RF-13 | Eksik metot adları + `BDProbe` üretilen `dyn_callv` | Kod + üretim; runtime uyarısı ayrıca görülmedi |
| RF-14 | `TextField.as` alan/metot listesi | Kod kanıtı; HTML/giriş davranışı Flash dokümanına dayalı |
| RF-15 | `Graphics.copyFrom`, `drawPath` yokluğu | Kod kanıtı |
| RF-16 | `MovieClip` frame/label metotları | Kod kanıtı |
| RF-17 | `model.py` Number metotları | Kod kanıtı |
| RF-18 | `Date.as` parse/setter kodu + Ruffle `date.rs` | Kod + Ruffle; Flash Player'da doğrulanmalı |
| RF-19 | `xml_unescape` ve `xml_write` kodu | Kod kanıtı |
| RF-20 | `String` modelinde `localeCompare` yok | Kod kanıtı |
| RF-21 | `ArrFuncProbe` as2c çalıştırması | Kanıtlandı: `dyn_callv(..., "map", ...)`; runtime'da metot yok |
| RF-22 | `List_sort` UNIQUESORT dalı + Ruffle `array.rs` | Kod + Ruffle; Flash 0 dönüşü dokümanla uyumlu |
| RF-23 | `RectProbe`/`RectProbe2` + arm-none-eabi-gcc | Kanıtlandı: lvalue derleme hatası |
| RF-24 | `DisplayObject.width/height` setter kodu + Ruffle `set_width` | Kod + Ruffle; Flash Player'da doğrulanmalı |
| RF-25 | `hitTestPoint` ve `mouseTargetAt` kod yolu + Ruffle `hit_test_shape` | Kod + Ruffle |
| RF-26 | `flash_port.c` tüm `mouse_event` çağrıları tarandı | Kanıtlandı: over/out/roll/wheel/double yok |
| RF-27 | `Sprite.as` boş `startDrag/stopDrag` + `hitArea` kullanımı yok | Kanıtlandı |
| RF-28 | `renderTree`, `Graphics.render`, `Bitmap.renderContent` kod yolu | Kod kanıtı |
| RF-29 | `getObjectsUnderPoint` + `hitTestPoint` kod yolu | Kod kanıtı; sıra için Flash doğrulaması gerekli |
| RF-30 | `Loader.load` + `Embed_bitmapData` eksik dalı | Kod kanıtı; 28.11 fix: `NativePicture.exists` + IOError |
| RF-31 | `LoaderInfo` alanları ve `Loader.finish` | Kod kanıtı; 28.11: width/height kapandı, bytes açık |
| RF-32 | `URLLoader`/`URLStream` kod yolu | Kod kanıtı; 28.11: URLLoader kapandı, URLStream açık |
| RF-33 | `TextField` input/focus/seçim kodu | Kod kanıtı |
| RF-34 | `as3rt.c` liste `toString` ve `XmlList_toString` | Kod kanıtı; Ruffle `xml_list.rs` referans |
| RF-35 | XML parser/yazıcı ve `Xml_children/text/attributes` | Kod kanıtı; XML dokümanlarıyla karşılaştırıldı |
| RF-36 | `xml_unescape`/`xml_escape_into` + Ruffle escape | Kod + Ruffle |
| RF-37 | `XML` settings/QName/API araması | Kod kanıtı (alan/metot yok) |
| RF-38 | `RegExp.result` ve `exec` | Kod kanıtı; Ruffle `index/input` referans |
| RF-39 | `as3_str_replace` slash dalı | Kod kanıtı |
| RF-40 | `Date` metin metotları, `toJSON` yokluğu, setter'lar | Kod kanıtı; 28.11: `toString`/`toUTCString` guard kapandı, diğerleri açık |
| RF-41 | `Graphics.lineGradientStyle` ve `beginGradientFill` | Kod kanıtı |
| RF-42 | `flash_port.c` `stageColor` kullanımı + Stage alanları | Kod kanıtı |
| RF-43 | `Sound.as`, `SoundChannel.as`, `System.as` | Kod kanıtı |
| RF-44 | `MovieClip.advanceAll` kod yolu + Ruffle/Flash timeline | Kod + Ruffle; Flash Player'da doğrulanmalı |
| RF-45 | `filters`, `scale9Grid`, `cacheAsBitmap`, `pixelSnapping` araması | Kod kanıtı; `filters` yorumda ADAPTATION |
| RF-46 | `SimpleButton`, `StyleSheet`, `GraphicsPath`, ağ sınıfları araması | Kod kanıtı (sınıf/metot yok) |

**Özet:** RF-01, RF-21 ve RF-23 çalıştırma/derleme ile; RF-02 üretilen C ile; kalanların çoğu kod
yolu veya Ruffle/doküman karşılaştırmasıyla doğrulandı. Hiçbir madde gerçek Flash Player'da
çalıştırılmadı; `[Ruffle]` ve Flash davranışı gerektiren maddeler bu yüzden kesin Flash sonucu
sayılmamalı.

## 9. 23 oyun kaynağında kaba kullanım taraması

`tools/all_games.py`'nin seçtiği 23 Flixel oyununun `original/` ağacındaki `*.as` dosyaları tarandı.
Bu bir **kullanım taramasıdır**, aktif oyun yolu testi değildir: eşleşmelerin çoğu Flixel/Flex/
Newgrounds/plugin kütüphanelerinde olabilir. Yine de öncelik için faydalı:

- `Array.forEach/map/filter/every/some`: aktif oyun kodunda yalnızca Anodyne `ANEFix.as`'ta
  görüldü; diğer eşleşmeler kütüphane/plugin katmanında.
- `MouseEvent.MOUSE_OVER/OUT/ROLL_OVER/ROLL_OUT`: Snailiad `FlxGame.as` (stage cursor
  dinleyicileri), Blocks Cometh `PushButton.as`, Fearless `FlxGame.as`, Kingdomgen ve LevelUp
  kaynaklarında geçiyor; çoğu Flixel/Flex altyapısı.
- `startDrag/stopDrag`: Blocks Cometh `com/bit101/components/Window.as` (oyun `new Window(...)`
  kullanıyor), Anodyne `FlxExtendedSprite.as`, LevelUp/Snailiad Flex `IContainer`.
- `SimpleButton`: Fearless `Timeline_27.as`/`ScoreBrowser.as`, Blocks Cometh Newgrounds reklam
  sınıfları, LevelUp API ve Snailiad Newgrounds reklam sınıflarında; hangilerinin aktif olduğu
  doğrulanmadı.
- `blendMode`/`filters`: Blocks Cometh `FlxInputText`, Kingdomgen `FlxPreloader`, Snailiad
  `Group`/Flex bileşenleri, Fearless filtre plugin'leri; Anodyne `PlayState` filtre satırı yorumlu.
- `contentLoaderInfo.width/height/bytes*`: Blocks Cometh `Medal.as`, Kingdomgen `MochiAd.as`,
  LevelUp/Snailiad `ModuleManager`; çoğu Newgrounds/Mochi/ağ yolu.
- `TextFieldType.INPUT`: Blocks Cometh `FlxInputText`, Snailiad `UITextField`, Anodyne
  `WatchEntry`; 3DS'te metin girişi beklenen yerler.
- `htmlText`: Snailiad `UITextField` ve Flex metin bileşenleri.
- `URLLoader/URLStream`: Blocks Cometh `HighScores`, Fearless `LoaderItem`/API, LevelUp
  `ModPlayer`, Snailiad `SmartURLLoader`, Robot Wants Kitty `GameShedAchievement`; ağ yolları
  çoğunlukla çevrimdışı.

Bu tarama, RF-46'daki "hiçbiri kullanmıyor" ifadesini doğrulamıyor; tam tersine birkaç API'nin
kaynak ağacında geçtiğini gösteriyor. Aktiflik için oyun başına `port.py` çıktısı ve çalışma zamanı
gerekir.

---

## 10. Düzeltme sonrası RF durumu (28.11.2026)

Kod ağacındaki KS düzeltmeleri RF raporunun birkaç maddesini de etkiledi. Bu bölüm **RF** durumunu
günceller; KS listesinin kapalı olması RF listesinin kapandığı anlamına gelmez.

| RF | Durum | Kanıt / kalan |
|---|---|---|
| RF-30 | **Kapalı** | `Loader.as:77-86` `NativePicture.exists` ile eksik resimde `IOErrorEvent` gönderiyor; `flash/flash.h` `Embed_exists` |
| RF-31 | **Kısmi** | `Loader.as:288-292` `_info.width/height` yüklenen resimden atanıyor; `bytesLoaded`/`bytesTotal` hâlâ 1 ve SWF boyutu yazılmıyor |
| RF-32 | **Kısmi** | `URLLoader.close()` artık `_loading` sayacıyla iptal ediyor; `URLStream` hâlâ ikili dosyayı `writeUTFBytes` ile yazıyor ve `close()` bekleyen callback'i durdurmuyor |
| RF-40 | **Kısmi** | `Date.toString`/`toUTCString` invalid tarihte `"Invalid Date"` döndürüyor; `toDateString`/`toTimeString` ve `Date.toJSON` ile `GMT/UTC` parse eksikliği sürüyor |
| RF-21–29, RF-33–39, RF-41–46 | **Açık** | Bu turda bu maddelere dokunulmadı; öncelikler bölüm 6'da |

**Önemli:** RF-30'un kapanması KS-68'in kapanmasıyla aynıdır; RF-31/32/40'taki kısmi düzeltmeler
de KS-69, KS-67 ve Date metin yoluyla kesişir. Bunlar “Ruffle karşılaştırması tamamen kapandı”
demek değildir. RF-10 (sparse/hole), RF-13 (BitmapData yüzeyi), RF-14/33 (TextField giriş/HTML),
RF-23 (Rectangle setter), RF-26/27 (fare/sürükleme), RF-34–37 (XML) ve RF-41–46 hâlâ ayrı iş
kalemleridir.
