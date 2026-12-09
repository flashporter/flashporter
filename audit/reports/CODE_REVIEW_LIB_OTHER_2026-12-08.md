# tools/as2c/lib Kod İncelemesi — 2026-12-08

**Kapsam:** `tools/as2c/lib/` altındaki her dosya; `flash/display`, `flash/text`, `flash/events`,
`flash/geom`, `flash/filters` ve `lib_native` hariç (başka gözden geçirenin kapsamı).
Görev listesinde sayılan `Object.as`, `Array.as`, `String.as`, `Number.as`, `Math.as`, `XML.as`,
`XMLList.as`, `Function.as`, `Boolean.as`, `int.as`, `uint.as` bu klasörde yok: bunlar AVM2
yerleşikleri ve `as3/` C runtime'ında yaşıyor. Bu yüzden burada yalnızca `lib` altında gerçekten
bulunan dosyalar incelendi.

**Yöntem:** Dosya dosya statik okuma. Flash semantiği için Adobe AS3 referansı ve Ruffle kaynakları
(`RegExp.as`, `Date.as`, `reg_exp.rs`, `date.rs`, `q_name.rs`, `sound_mixer.rs`, `SoundMixer.as`,
`XMLNode.as`, `URLVariables.as`, `Timer.as`) karşılaştırıldı. Kod çalıştırılmadı; gerçek Flash
Player'da doğrulanmayan maddeler belirtildi.

**Not:** İnceleme sırasında çalışma ağacındaki bazı dosyalar (`Date.as`, `RegExp.as`,
`SoundMixer.as`, `URLStream.as`, `ApplicationDomain.as`) başka bir oturum tarafından değiştirildi.
Bulgular 2026-12-08 21:30 civarındaki içeriğe göredir (HEAD 55bb967 + working tree).

## Özet

- **Orta:** `RegExp` adlı grupta sonsuz özyineleme (LIB-01), `computeSpectrum`'un yanlış uzunluğu
  (LIB-02), `Date.toJSON` eksikliği (LIB-03), bozuk kayıt dosyasında `SharedObject.decode` çökmesi
  (LIB-04), `RegExp` matcher'ında derin özyineleme (LIB-05).
- **Düşük:** yakalama gruplarının geri alınmaması, `RegExp` kurucu/ayrıştırıcı farkları, UTF-8
  doğrulaması, ham kontrol karakterleri, NaN gecikmeli timer sızıntısı, `URLStream` iptali,
  `URLLoader` bayt sayıları, `Date.parse` GMT ofseti, `ExternalInterface`, `QName`,
  `File`/`FileStream` iskeleti, `XMLNode`, `URLVariables`, negatif `repeatCount`, `Error` ve null
  parametreler.

---

## Bulgular

### LIB-01 (Orta) `RegExp.as:153-156` — `(?<` / `(?P` sonunda `>` yoksa sonsuz özyineleme

`gt = _s.indexOf(">", _p)` `-1` dönerse `_p = gt + 1` konumu **0** yapar ve `parseAlternatives()`
deseni baştan okur; aynı `(` yine aynı dala girer. Sonuç: `StackOverflowError` veya kilitlenme.

Örnek: `new RegExp("(?<a)")`. Desen çalışma anında üretilebildiği (oyuncu girdisi, kayıt, yerelleştirme)
için çökme kaçınılmaz değil ama yakalanabilir bir `SyntaxError` olmalı.

**Düzeltme:**
```as3
else if (_s.substr(_p, 2) == "?P" || _s.substr(_p, 2) == "?<") {
    var gt:int = _s.indexOf(">", _p);
    if (gt < 0)
        throw new SyntaxError("Error #1103: Invalid regular expression.", 1103);
    _p = gt + 1;
    capture = ++_groups;
}
```

### LIB-02 (Orta) `SoundMixer.as:39-45` (+ `tests/cases/T_Spectrum.as:13`) — `computeSpectrum` 1024 float yazıyor

Flash `SoundMixer.computeSpectrum` çıktısı **512 float = 2048 bayt**tır: ilk 256 değer sol kanal,
sonraki 256 sağ kanal (Adobe AS3 referansı: "fixed to 512 floating-point values"). Kod 1024 float
(4096 bayt) yazıyor ve `T_Spectrum.as:13` yanlışlıkla `ba.length == 4096` bekliyor; yani test hatayı
kilitliyor.

Önemi: ekolayzer/spectrum görselleştirmesi yapan oyunlar `ba.length` kontrol eder ya da 256+256
kanal düzeni okur; fazladan 2048 bayt sıfır yanlış düzendir. Ses şu an hep sıfır olsa da sözleşme
yanlış. Ayrıca `outputArray` null/yanlış tipte iken Flash `TypeError #2007` atar; burada sessizce
dönülüyor.

**Düzeltme:**
```as3
ba.length = 0;
ba.position = 0;
for (var i:int = 0; i < 512; i++)   // 256 sol + 256 sağ
    ba.writeFloat(0);
ba.position = 0;
```
ve testte `ba.length == 2048`.

### LIB-03 (Orta) `Date.as:305-315` — `Date.prototype.toJSON` yok

Ruffle'nin `Date.as`'ı `prototype.toJSON` tanımlar (toString'i döndürür). Bizde `toJSON` olmadığı
için `JSON.stringify(new Date())` "{}" üretir: Date'in numaralanabilir özelliği yoktur ve
`JSON.as:80-81` yalnızca `toJSON` üzerinden özel değer alır. JSON ile kaydedilen/iletilen tarihler
sessizce kaybolur.

Aynı dosyada: `toLocaleTimeString()` geçersiz tarihte "NaN:NaN:NaN" döner (diğer `to*String`
metotlarında `isNaN(_t)` koruması var, bunda yok); `getTimezoneOffset()` de geçersiz tarihte 0 döner,
Ruffle `NaN` verir.

**Düzeltme:**
```as3
public function toJSON(k:String = null):String { return toString(); }

public function getTimezoneOffset():Number { return isNaN(_t) ? NaN : 0; }

public function toLocaleTimeString():String
{
    if (isNaN(_t))
        return "Invalid Date";
    return two(getHours()) + ":" + two(getMinutes()) + ":" + two(getSeconds());
}
```
Not: `JSON.as:80` `toJSON`'u `hasOwnProperty` ile arıyor; ES5 normal `[[Get]]` (prototip zinciri)
ister. Bu runtime'ın `hasOwnProperty`'si metotları da saydığı için şimdilik çalışır, ama bu
davranışa güvenmek kırılgandır.

### LIB-04 (Orta) `SharedObject.as:186-233` — bozuk kayıtta `decode` sonsuz özyineleme/çökme

`decode`, serileştirilmiş uzunluklara güveniyor. Kesik dosyada `s.indexOf(":")` `-1` döner,
`int(s.substring(...))` 0 olur ve `at[0] = end + 1` imleci **0**'a geri sarar (satır 202; sayı kolu
197). Örneğin `"a2:"` içeriği: dizi 2 eleman ister, ikinci eleman aynı `"a2:"` başını yeniden çözer →
özyineleme → `StackOverflowError`. Büyük sahte bir sayaç (`"a1000000000:"`) ise donmaya yakın uzun
bir iş üretir.

Önemi: elektrik kesintisi/bozuk SD kartı yüzünden kesilmiş bir kayıt dosyası oyunun açılmasını
engeller; `getLocal` `decode`'u try/catch içinde çağırmıyor.

**Düzeltme (kısa):**
```as3
end = s.indexOf(":", at[0]);
if (end < 0)
    return null;
var n:int = int(s.substring(at[0], end));
if (n < 0 || n > s.length - end - 1)
    return null;
at[0] = end + 1;
```
Ayrıca `getLocal`'de çözme işlemini `try { ... } catch (e:Error) { }` ile sarıp bozuk dosyada boş
veriyle başlamak gerekir.

### LIB-05 (Orta) `RegExp.as:507-527` — matcher her karakter için özyineliyor

`matchRepeat` bir karakter eşleştikçe `matchRepeat → matchSeq → matchRepeat` olarak özyineliyor
(aynı şey `matchSeq`'in düğüm başına özyinelemesi için de geçerli). `.*`, `a+` gibi bir deseni on
binlerce karakterlik bir metne uygulamak on binlerce C çerçevesi demektir; 3DS'te bu yığın taşması
(sert çökme) yapar. Oyunlar uzun metin/XML'i regex ile ayrıştırabiliyor.

**Düzeltme:** Tam çözüm matcher'ı açık bir geri izleme yığınıyla yinelemesiz yazmak. Kısa vadede
`matchRepeat`'e derinlik sayacı koyup makul bir limitte kontrollü hata vermek.

### LIB-06 (Düşük) `RegExp.as:476-491` ve `507-527` — başarısız yoldan kalan yakalama grupları geri alınmıyor

Olumlu lookahead başarılı olup devamı (`next`) başarısız olursa `_caps` geri yüklenmiyor (satır 489
yalnızca lookahead'in kendisi başarısızken yüklüyor); tekrarlarda da benzer şekilde geri izleme
sırasında eski yakalamalar kalıyor.

Örnek: `/(?=(a))b|a/.exec("a")` bizde grup 1 = "a" verir; ECMAScript'te ilk alternatif başarısız
olduğu için grup 1 `undefined` olmalı. Nadir ama gerçek bir eşleşme hatası.

**Düzeltme:** Lookahead dalında `var e:int = next(pos); if (look == 1 && e < 0) _caps = saved; return e;`
ve `matchRepeat` girişinde yakalamaları kaydedip başarısızlıkta geri yüklemek.

### LIB-07 (Düşük) `RegExp.as:28-35` — `new RegExp(/a/g, "i")` hata atmalı

Flash (Ruffle `reg_exp.rs`): bir RegExp'ten yeni RegExp yapılırken ikinci argüman verilmişse
`Error #1100: Cannot supply flags when constructing one RegExp from another.` atar. Burada flags
uygulanıyor; ayrıca açıkça verilen `""` ile hiç verilmeyen ayırt edilemiyor (`arguments.length`).

**Düzeltme:**
```as3
if (re is RegExp) {
    if (arguments.length > 1)
        throw new Error("Error #1100: Cannot supply flags when constructing one RegExp from another.", 1100);
    var r:RegExp = re as RegExp;
    init(r.source, r.flagText());
}
```

### LIB-08 (Düşük) `RegExp.as:80-100, 141-164` — geçersiz desenler `SyntaxError` yerine kabul

Flash'ın reddettiği desenler kabul ediliyor: sonda eşleşmeyen `)`, atomdan önce gelen `* + ?`,
bilinmeyen `(?i)` gibi grup değiştiricileri. `parseSequence` `)` gördüğünde durur, `parseAtom` ise
niceleyicileri düz karakter olarak okur. `new RegExp(kullaniciGirdisi)` çağırıp `catch (e:SyntaxError)`
yapan kod hata almaz, yanlış eşleşme alır.

**Düzeltme:** `init` sonunda `if (!atEnd()) throw new SyntaxError("Error #1103: Invalid regular expression.", 1103);`
ve `parseSequence` başında gelen karakter `* + ?` ise aynı hata.

### LIB-09 (Düşük) `URICodec.as:107-124` — geçersiz UTF-8 kabul ediliyor

`decode` yalnızca ilk bayttan uzunluk türetiyor; tek başına continuation baytı (`%80`), overlong
diziler (`%C0%AF`), vekil (surrogate) kodlamaları ve `> U+10FFFF` reddedilmiyor. ECMA-262 15.1.3.2
bunlar için `URIError` ister. Örnek: `decodeURIComponent("%80%80")` bizde `"\u0000"`, Flash'te hata.

**Düzeltme:**
```as3
if (b >= 0x80 && (b < 0xC2 || b > 0xF4))
    throw new URIError("Error #1052: Invalid URI passed to decodeURI function.", 1052);
// ... baytları topladıktan sonra:
if ((n == 1 && c < 0x80) || (n == 2 && c < 0x800) || (n == 3 && c < 0x10000)
    || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF))
    throw new URIError("Error #1052: Invalid URI passed to decodeURI function.", 1052);
```

### LIB-10 (Düşük) `JSONParser.as:111-118` — string içinde ham kontrol karakteri

Ters bölüyle kaçırılmamış U+0000–U+001F karakterleri (ham satır sonu, sekme) kabul ediliyor. JSON
grameri bunları yasaklar; Flash'ın `JSON.parse`'ı `SyntaxError #1132` atar. Bir kayıt/veri dosyasındaki
kaçırılmamış satır sonu sessizce farklı bir string üretir.

**Düzeltme:**
```as3
if (c != "\\") {
    if (c.charCodeAt(0) < 0x20)
        fail();
    out += c;
    continue;
}
```

### LIB-11 (Düşük) `TimerQueue.as:15` — NaN gecikme hiç ateşlenmeyen ve silinmeyen kayıt bırakır

`Math.max(NaN, 1)` = NaN; `e[4]` NaN olur, `e[4] <= now` hep false kalır. Kayıt hiç çalışmaz ve
tekrar eden de olmadığı için silinmez. `setTimeout(fn)` (gecikme verilmez → `undefined` → NaN) veya
`setTimeout(fn, NaN)` her çağrıda kalıcı bir sızıntı bırakır. Flash `undefined` gecikmeyi 0 sayar.

**Düzeltme:**
```as3
var d:Number = isFinite(delay) && delay > 1 ? delay : 1;
_entries.push([id, fn, args, d, getTimer() + d, repeats]);
```

### LIB-12 (Düşük) `URLStream.as:22-38, 45` — `close()` ve ikinci `load()` bekleyen yüklemeyi iptal etmiyor

Zamanlayıcı geri çağrısı yakalanan `data` ile koşuyor; `close()` yalnızca `connected = false` yapıyor.
Kapanmış stream'de yine `OPEN`/`COMPLETE` olayları gelir ve `_bytes` değişir. İki `load()` çağrılırsa
eski yüklemenin olayları da gelir. `URLLoader.as` bunu `_loading` sayacıyla doğru yapıyor.

**Düzeltme:**
```as3
private var _loading:int = 0;
// load():
var id:int = ++_loading;
TimerQueue.add(function():void {
    if (id != self._loading)
        return;
    // ... mevcut gövde
}, 0, [], false);
// close():
public function close():void { _loading++; connected = false; _bytes = new ByteArray(); }
```

### LIB-13 (Düşük) `URLLoader.as:51-52` — `bytesLoaded/bytesTotal` UTF-16 karakter sayısı

`text.length` UTF-16 code unit sayısıdır; Flash ise indirilen **bayt** sayısını verir. UTF-8 dosyada
çok baytlı karakterler (`ü` = 2 bayt, 1 birim) eksik sayılır; `ProgressEvent` de aynı yanlış değerleri
taşır. Ön yükleme oranı hesaplayan oyunlar yanılır.

**Düzeltme:** Dosyayı `NativeFile.readBytes(url)` ile okuyup bayt uzunluğunu ondan almak (metni yine
mevcut yolla çözmek):
```as3
var raw:ByteArray = NativeFile.readBytes(url);
// ...
self.bytesLoaded = self.bytesTotal = raw != null ? raw.length : 0;
```

### LIB-14 (Düşük) `Date.as:114-169` — metin `Date.parse` "GMT+0100" ofsetini yok sayıyor

Sözcük döngüsü yalnızca ay adı, `/` ve `:` formlarını anlıyor; `GMT+0100` / `UTC-0500` sözcüğü
`Number(...)` NaN olduğu için atlanıyor. Ruffle bu ofseti uygular. Örnek
`Date.parse("Jan 1 2026 00:00:00 GMT+0100")`: Flash 2025-12-31 23:00 UTC, biz 2026-01-01 00:00 UTC
(1 saat kayma). Ayrıca çelişkili/tekrar eden alanlar sessizce kabul edilir (Ruffle NaN verir).

**Düzeltme (özet):** döngüye `else if (w.substr(0, 3) == "GMT" || w.substr(0, 3) == "UTC") { if (w.length >= 8) zone = (Number(w.substr(4, 2)) * 60 + Number(w.substr(6, 2))) * (w.charAt(3) == "-" ? -1 : 1); }`
ekleyip sonda `... - zone * 60000` uygulanmalı.

### LIB-15 (Düşük) `ExternalInterface.as:11-16` — `available == false` iken sessiz no-op

Flash/Ruffle (`external_interface.rs`, `check_available`) `call()` ve `addCallback()` çağrıldığında
`Error #2067: The ExternalInterface is not available in this container...` atar. Burada `call` null
döner, `addCallback` hiçbir şey yapmaz. Hatayı yakalayarak akış yönlendiren kod farklı davranır.

**Düzeltme:**
```as3
public static function call(functionName:String, ...args):*
{
    if (!available)
        throw new Error("Error #2067: The ExternalInterface is not available in this container.", 2067);
    return null;
}
public static function addCallback(functionName:String, closure:Function):void
{
    if (!available)
        throw new Error("Error #2067: The ExternalInterface is not available in this container.", 2067);
}
```

### LIB-16 (Düşük) `QName.as:17` — QName'in null uri'si "null" stringine dönüşüyor

`String(a is QName ? QName(a).uri : a)` ifadesi uri `null` ise `"null"` üretir. Flash `new QName(ns, "x")`
ile uri'yi null bırakır (`toString()` sonra `*::x` verir, bizim `toString`'imiz de bunu bekliyor).
Ayrıca iki argümanlı çağrıda `localName` açıkça `undefined` ise `b === undefined` dalı tek argümanlı
yola girer ve ilk argüman (`uri`) kaybolur; Flash localName'i "" yapar.

**Düzeltme:**
```as3
if (arguments.length < 2) {
    var q:QName = a as QName;
    uri = q != null ? q.uri : "";
    localName = q != null ? q.localName : (a === undefined ? "" : String(a));
} else {
    uri = a == null ? null : (a is QName ? (a as QName).uri : String(a));
    localName = b is QName ? (b as QName).localName : (b === undefined ? "" : String(b));
}
```

### LIB-17 (Düşük) `File.as:111-128`, `FileStream.as:34-47` — dosya sistemi API'si iskelet

- `getDirectoryListing()` her zaman `[]`; `createDirectory()` var olan yolda bile başarılı;
  `deleteDirectory()` içerikleri ve `deleteDirectoryContents` bayrağını yok sayıyor (AIR boş
  olmayan dizinde `IOError #3004` atar).
- `FileStream.openAsync()` senkron çalışıp hiç `OPEN_COMPLETE`/`IO_ERROR` olayı yaymıyor; eksik
  dosyada `IOError` senkron fırlatılıyor.
- Açılmamış `FileStream`'de `read*`/`write*`/`truncate` `NullPointerError (#1009)` veriyor; AIR
  `IOError #2030` (stream açık değil) atar. Geçersiz `fileMode` sessizce UPDATE gibi davranır.

Önemi: AIR oyunları seviye listeleme, klasör silme veya async akış kullanırsa sessizce boş sonuç
alır ya da çöker. Gerçek düzeltme platform deposunun genişletilmesini gerektirir; en azından Flash'ın
hata ve olay sözleşmesi uygulanmalı.

### LIB-18 (Düşük) `XMLNode.as:26-31` — `appendChild` çift ekleme/döngü koruması yok

`node.parentNode === this` kontrolü yok (Ruffle'da var): aynı düğüm iki kez eklenince `childNodes`
ve `toString` çıktısı çiftlenir. Bir ata düğüm eklenirse `toString()` sonsuz özyinelemeye girer.
`previousSibling`/`nextSibling` ve `cloneNode`/`removeNode`/`insertBefore` API'leri de yok; AS2
dönemi XML kodu bunları sık kullanır.

**Düzeltme:**
```as3
public function appendChild(node:XMLNode):void
{
    if (node == null || node.parentNode === this)
        return;
    for (var p:XMLNode = this; p != null; p = p.parentNode)
        if (p === node)
            throw new ArgumentError("Error #2004: cyclic XML node.");
    node.parentNode = this;
    childNodes.push(node);
}
```

### LIB-19 (Düşük) `URLVariables.as:24-25` — bozuk `%` dizisi URIError fırlatıyor

`decodeURIComponent` hatalı kaçışta `URIError #1052` atar. Flash'ın `URLVariables`'ı Ruffle'da
`unescapeMultiByte` kullanır; bu bozuk dizileri olduğu gibi bırakır. `"a=100%"` gibi yaygın bir sorgu
dizesi burada çökertir.

**Düzeltme:** Hata atmayan bir yüzde çözücü kullanmak (veya `decodeURIComponent`'i `try/catch` ile
sarıp ham metni korumak). Tam Flash kodlaması doğrulanmadı.

### LIB-20 (Düşük, şüpheli) `Timer.as:69-80` — negatif `repeatCount` sonsuz tekrar ediyor

Dosyanın 3. satırındaki yorum negatif `repeatCount` için `RangeError #2007` diyor, ama ne kurucu ne
setter kontrol ediyor. `fire()` koşulu `_repeatCount > 0` olduğu için negatif değer 0 gibi sonsuz
tekrar eder. Ruffle'nin `Timer.as`'ı `repeatCount != 0 && currentCount >= repeatCount` ile ilk
tikten sonra bitirir. Gerçek Flash davranışı doğrulanmadı; iki taraftan biri yanlış.

**Düzeltme (Ruffle doğruysa):**
```as3
if (_id != 0 && _repeatCount != 0 && _currentCount >= _repeatCount) { ... }
```
ve yanlış yorum güncellenmeli.

### LIB-21 (Düşük) `Error.as:24-27` — `getStackTrace` hep null, `Error.throwError` yok

`getStackTrace()` her zaman `null` döner; Flash mevcut olduğunda yığın izini string olarak verir.
Ayrıca `Error.throwError(type, index, ...)` ve `getErrorMessage` yok; AS3 kütüphane kodu bunları
kullanır (`Error.throwError(RangeError, 2066)`). Yığın izi tutulmuyorsa bu bir `ADAPTATION:` yorumuyla
belgelenmeli; `throwError` ise kolayca eklenebilir.

### LIB-22 (Düşük) null parametrelerde Flash `TypeError #2007` yerine `NullPointerError #1009`

Şu satırlar null argümanı doğrudan kullanıyor: `Sound.as:52` (`stream.url`), `URLLoader.as:38`
(`request.url`), `URLStream.as:25`, `SoundMixer.as:20` (`t.volume`), `SoundChannel.as:52`,
`FileStream.as:25` (`file.nativePath`). Flash ilgili parametre için
`TypeError #2007: Parameter ... must be non-null.` atar. Oyunlar hatayı türüne göre yakalayabilir;
burada farklı hata kimliği/stack olur.

**Düzeltme:** Her girişte `if (x == null) throw new TypeError("Error #2007: Parameter x must be non-null.", 2007);`
veya as2c'nin tip dönüşümünde null kontrolü.

---

## Kapsam (incelenen dosyalar)

`tools/as2c/lib` altında, hariç tutulan klasörler dışında kalan 92 dosya:

**Kök:** ArgumentError.as, Date.as, decodeURI.as, decodeURIComponent.as, DefinitionError.as,
encodeURI.as, encodeURIComponent.as, Error.as, escape.as, EvalError.as, JSON.as, JSONParser.as,
QName.as, RangeError.as, ReferenceError.as, RegExp.as, SecurityError.as, SoftKeyboard.as,
SyntaxError.as, TypeError.as, unescape.as, URICodec.as, URIError.as, VerifyError.as

**avm2:** avm2/intrinsics/memory.as

**flash/accessibility:** Accessibility.as, AccessibilityProperties.as

**flash/desktop:** NativeApplication.as, NativeProcess.as, NativeProcessStartupInfo.as, SystemIdleMode.as

**flash/errors:** EOFError.as, IllegalOperationError.as, InvalidSWFError.as, IOError.as, MemoryError.as,
ScriptTimeoutError.as, StackOverflowError.as

**flash/external:** ExtensionContext.as, ExternalInterface.as

**flash/filesystem:** File.as, FileMode.as, FileStream.as

**flash/media:** AudioPlaybackMode.as, Sound.as, SoundChannel.as, SoundLoaderContext.as, SoundMixer.as,
SoundTransform.as, SwfSound.as, Video.as

**flash/net:** DatagramSocket.as, FileFilter.as, FileReference.as, LocalConnection.as, navigateToURL.as,
ObjectEncoding.as, registerClassAlias.as, sendToURL.as, SharedObject.as, SharedObjectFlushStatus.as,
URLLoader.as, URLLoaderDataFormat.as, URLRequest.as, URLRequestHeader.as, URLRequestMethod.as,
URLStream.as, URLVariables.as

**flash/system:** ApplicationDomain.as, Capabilities.as, LoaderContext.as, Security.as,
SecurityDomain.as, System.as

**flash/ui:** ContextMenu.as, ContextMenuBuiltInItems.as, ContextMenuItem.as, GameInput.as,
Keyboard.as, Mouse.as, MouseCursor.as, MouseCursorData.as, Multitouch.as, MultitouchInputMode.as

**flash/utils:** clearInterval.as, clearTimeout.as, Endian.as, setInterval.as, setTimeout.as, Timer.as,
TimerQueue.as

**flash/xml:** XMLNode.as
