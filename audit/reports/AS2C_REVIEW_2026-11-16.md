# as2c İnceleme Raporu

**Tarih:** 2026-11-16  
**Kapsam:** `C:\Users\furka\Documents\GitHub\flixel-3ds\tools\as2c`  
**İnceleme türü:** Kod incelemesi + PC test çalıştırması  
**Sonuç:** Flixel 2.55 oyunları için olgun ve kullanılabilir; genel Flash/SWF dönüşümü için hâlâ ayrı bir frontend/runtime katmanı gerekiyor.

> **Status 2026-11-23 (this review is a snapshot of 2026-11-16):** P1 `finally` on return / break /
> continue: fixed (T_Finally). P2 package names: classes are found by full name (names.py). P2 the tie
> to Flixel: the translated mode translates each game's own Flixel. P1 `--only` and reflect.c /
> classes.c, P2 `x_Filter`, P3 items: not checked again. The current open list:
> docs/AS2C_GENERAL_PLAN.md.
>
> **2026-11-27:** as2c was split out of flixel-3ds and has the translated mode only: the native mode,
> its Flixel rules (C_CLASS, VT_SLOTS, READ_HOOKS, FlixelExt...) and the paths below that point into
> `flixel-3ds` (`flixel/`, `game/port.c`) are not in as2c any more.

---

## 1. Yönetici özeti

`as2c`, ilk sürümüne göre ciddi biçimde gelişmiş. Artık yalnızca basit sınıfları çeviren bir prototip değil;

- `try/catch/finally`,
- arayüzler,
- etiketli `break`/`continue`,
- E4X filtreleri,
- reflection (`dyn_get`, `describeType`),
- garbage collector entegrasyonu,
- oyunun kendi Flixel sürümüne eklediği alan/metotlar,
- `FlxGame` document class desteği,
- callback trampolinleri,
- embed/asset ve büyük/küçük harf düzeltmeleri

gibi gerçek oyunlarda karşılaşılan sorunları çözen bir AS3→C aracına dönüşmüş.

Özellikle test altyapısı güçlü: 20 test sınıfı, PC tarafında hem normal hem collector-stress modunda, address sanitizer açıkken çalıştırılıyor. Bu incelemede **40/40 PC test koşusu geçti**.

Ancak iki önemli bulgu var:

1. **`try` içinden `return` / `break` / `continue` ile çıkınca `finally` çalışmıyor.** Bu, AS3 semantiğine aykırı ve mevcut testlerde yakalanmıyor.
2. **`--only` seçeneği reflect.c ile tutarsız.** `reflect.c` tüm sınıflar için thunk üretirken `classes.c` yalnızca seçilen sınıfı içeriyor; sonuçta tanımsız fonksiyon referansları oluşabiliyor.

Bunların dışında kalan konular çoğunlukla genel Flash'a genişleme, kod temizliği ve performans başlıkları.

---

## 2. Doğrulama

### Çalıştırılan komutlar

```bat
python -m py_compile tools\as2c\as2c.py tools\as2c\parse.py tools\as2c\model.py ^
    tools\as2c\emit.py tools\as2c\reflect.py tools\as2c\compare.py ^
    tools\as2c\tests\run_tests.py

python tools\as2c\tests\run_tests.py
python tools\as2c\tests\run_tests.py T_Arrays
```

### Sonuçlar

- Python sözdizimi: **temiz**
- PC testleri: **40/40 koşu geçti**
  - 20 test sınıfı
  - her test normal + collector stress modunda
  - address sanitizer açık
- `T_Arrays`: normal + collector stress, **geçti**
- 3DS/Azahar testleri: **bu incelemede çalıştırılmadı**

### Test edilen sınıflar

`T_Arrays`, `T_Bytes`, `T_Callbacks`, `T_ClassBody`, `T_Classes`, `T_Control`, `T_Embeds`, `T_Flixel`, `T_Game`, `T_Interfaces`, `T_Kingdom`, `T_Labels`, `T_Numbers`, `T_Objects`, `T_Path`, `T_Pixels`, `T_Strings`, `T_Try`, `T_Xml`, `T_Xml2`

---

## 3. Ölçüler

| Dosya | Satır | Görev |
|---|---:|---|
| `parse.py` | 836 | AS3 tokenizer + parser |
| `model.py` | 394 | Sınıf tablosu, C header tarama, built-in tipler |
| `emit.py` | 2469 | AST → C üretimi |
| `reflect.py` | 201 | Reflection, class table, `$new` thunk'ları |
| `as2c.py` | 136 | Komut satırı ve çıktı yönetimi |
| `compare.py` | 104 | Elle çeviri ile karşılaştırma |
| **Toplam** | **~4140** | |

Önceki incelemede toplam yaklaşık 2 900 satırdı; araç %40'tan fazla büyümüş.

### Üretilen dosyalar

- `Sınıf.c` — sınıf başına C
- `gen.h` — sınıf tanımları, VT'ler, interface kontrolleri
- `reflect.c` — `dyn_get`/`dyn_set`/`dyn_call` ve `describeType` tabloları
- `classes.c` — class table ve GC static root'ları
- `FlixelExt.c` — oyunun kendi Flixel'ine eklediği metotlar/alanlar
- `flixel_ext.h` — Flixel struct'larına eklenecek alanlar
- `gen_report.txt` — çevrilemeyen yerler, eksik C fonksiyonları, dinamik isimler

### Gerçek oyun durumu

- **Anodyne:** 129 sınıf, 0 parse hatası, 0 çökme. Mevcut `gen_report.txt` içinde 567 `AS2C_TODO` var; büyük kısmı `BitmapDataChannel`, `BlendMode`, `KeyboardEvent`, `File`, `FRESteamWorks` gibi Flash/platform isimleri.
- **Kingdom:** README'ye göre 0 parse hatası, 0 derleme hatası, 15 çevrilemeyen yer, elle çeviriyle ortalama %86,5 benzerlik. Bu rakamlar bu incelemede ayrıca doğrulanmadı.

---

## 4. Öne çıkan gelişmeler

### 4.1 Parser

- Sınıf gövdesindeki static statement'lar (`Reed;Castle;...`) artık `$static` bloğuna toplanıyor.
- `Vector.<Vector.<Number>>` gibi iç içe kapanışlarda `>>` / `>>>` doğru bölünüyor (`close_angle`).
- E4X filtreleri, XML literal'ları ve `@attribute` desteği genişlemiş.
- Etiketli döngüler korunuyor.

### 4.2 Model

- Arayüzler (`implements`, `implementers`, `is_subclass`) eklendi.
- C header'lardan `#define`, enum ve `extern` isimleri toplanıyor.
- `derive_builtin_methods`: `BitmapData`, `Matrix`, `ColorTransform`, `Point`, `Rectangle` gibi flash sınıflarının metotları C prototiplerinden türetiliyor.
- `count_field`: `T **dizi` + yanındaki count alanı otomatik bulunuyor.
- Oyunun kendi Flixel'ine eklediği sınıflar `--game-flixel` ile oyun sınıfı gibi çevrilebiliyor.

### 4.3 Emitter

- `try/catch/finally` setjmp/longjmp ile üretiliyor.
- Interface `is`/`as` kontrolleri (`as3_is_I`, `as3_as_I`) üretiliyor.
- Etiketli `break`/`continue` için `goto` + continue/end label'ları üretiliyor.
- E4X filtresi döngü olarak üretiliyor.
- `stable_target`: `arr[i++] += 5`, `next().x += 1` gibi yan etkili hedefler önce geçici değişkene alınıyor.
- `expr()` memoization: aynı AST düğümü iki kez çevrilmiyor; yan etkilerin tekrarlanması engelleniyor.
- Callback'ler için `callback_fits` + trampolin (`as3_to_callback`) mantığı.
- `describeType`, `getDefinitionByName`, `getQualifiedClassName` destekleniyor.
- Reflection tabloları `dyn_get/dyn_set/dyn_call` için otomatik üretiliyor.
- `[Embed]` dosyaları için gerçek harf durumu (`real_case`) düzeltiliyor; 3DS dosya sistemi büyük/küçük harfe duyarlı.
- Uzun string literal'leri MSVC sınırı için parçalanıyor.
- `FlxGroup_setAll/callAll` gibi string tabanlı API'ler `*ByName` yardımcılarına yönlendiriliyor.
- Oyunun kendi Flixel'ine eklediği metotlar `FlixelExt.c` içine çevriliyor.
- `FlxGame` document class'ı `FlxGame_new(...)` biçimine özel olarak çevriliyor.

### 4.4 Runtime / reflection / GC

- `reflect.c`: alanlar, metotlar, `$new` thunk'ları, static root'lar.
- `classes.c`: class table ve `Game_static_init`.
- `FlixelExt.c` / `flixel_ext.h`: motor struct'larına oyunun eklediği alanlar.
- GC stress testleri: collector'ın görmediği malloc pointer'larını yakalıyor.
- `as3_gc_why_alive`, `AS3_ALLOC_STATS` gibi teşhis araçları README'de belgelenmiş.

### 4.5 Test ve kalite

- `tests/run_tests.py`: ASAN, collector stress, 3DS/Azahar, çıktı karşılaştırması.
- `compare.py`: elle çevrilmiş oyunla fonksiyon bazında benzerlik.
- README'de gerçek hataların kök nedenleri ve düzeltmeleri kayıtlı.
- Bu, aracın en değerli parçalarından biri: regresyon hafızası.

---

## 5. Bulgular

### P1 — `finally`, `return`/`break`/`continue` çıkışlarında atlanıyor

**Durum:** Doğrulandı.

Şu AS3:

```as3
public static function f():int
{
    try {
        return 7;
    } finally {
        trace("finally");
    }
}
```

için üretilen C:

```c
if (setjmp(_try1.jb) == 0) {
    { int32_t _ret = 7;
      as3_try_leave();
      return _ret; }   /* <-- finally'den önce dönüş */
    as3_try_leave();
}
...
/* finally */ {
    As3_traceOn ? as3_trace("finally") : (void)0;
}
```

`as3_try_leave()` yalnızca `as3_tryTop` zincirini geri alıyor; `finally` bloğunu çalıştırmıyor. Bu nedenle:

- `try` içinden `return`,
- `try` içinden `break`,
- `try` içinden `continue`,
- `catch` içinden `return`

durumlarında `finally` atlanıyor. AS3'te `finally` bu çıkışlarda da çalışmalıdır.

**Neden test yakalamıyor:** `T_Try` içinde `return` var ama `finally` ile birlikte değil. `T_Try` yalnızca normal/catch/finally akışını ve iç içe try'ları test ediyor.

**Öneri:**

1. `T_Finally.as` testi ekle:
   - `try { return ... } finally { ... }`
   - `try { break } finally { ... }`
   - `try { continue } finally { ... }`
   - `catch { return } finally { ... }`
2. `self.ctl` girdilerini `"try"` yerine `{kind: "try", finally: Node|None}` yap.
3. `try_leaves()` / `try_leaves_to()` çıkıştan önce ilgili `finally` bloklarını üretsin; sonra `as3_try_leave()` çağırsın.
4. Normal çıkışta `finally`'nin iki kez çalışmamasına dikkat et.
5. `finally` içinde `return`/`throw` varsa AS3'nin "finally'nin değeri/istisnası öncekini ezer" kuralını ayrıca test et.

**Etki:** Orta. Çoğu Flixel oyunu `finally` kullanmaz; kullanan oyunda kaynak sızıntısı veya yanlış durum temizliği olabilir.

---

### P1 — `--only` ile `reflect.c` / `classes.c` tutarsız

**Durum:** Doğrulandı.

Şu komut:

```bat
python tools\as2c\as2c.py --src tools\as2c\tests\cases ^
  --flixel tools\as2c\tests\cases\org\flixel ^
  --out %TEMP%\as2c_only --engine . --only T_Arrays
```

şu sonucu veriyor:

- `classes.c` yalnızca `T_Arrays_class` içeriyor.
- `reflect.c` ise `T_Bytes_new`, `T_Callbacks_new`, `T_Classes_new` gibi **tüm test sınıfları** için `$new` thunk'ları üretiyor.

Bu durumda yalnızca `T_Arrays.c` derlenirse, `reflect.c` içindeki diğer sınıf fonksiyonlarına referanslar tanımsız kalır ve link hatası oluşur.

**Öneri:**

- `emit_reflect()` ve gerekirse `emit_gvt_header()`/`emit_gvt_dispatch()` seçilen sınıf kümesini alsın.
- `as2c.py` içinde `selected = {ci.name ...}` hesaplanıp `emit_reflect(em, selected)` şeklinde geçirilsin.
- Ya da `--only` "sadece inceleme içindir, derlenebilir çıktı üretmez" olarak belgelenmeli.

**Etki:** Orta. Normal tam çeviride sorun yok; `--only` ile hata ayıklayan geliştiriciyi yanıltıyor.

---

### P2 — Paket adları hâlâ atılıyor

`parse.py`:

```python
t = name[-1]  # the package part is dropped: class names are unique in a game
```

`World.classes` da sınıf adıyla anahtarlanıyor. Flixel oyunlarında sınıf adları genellikle benzersiz olduğu için bu pratik bir karar. Ancak genel Flash'ta:

- `com.foo.Player` ile `com.bar.Player` çakışır.
- `import` çözümlemesi ve namespace'ler tam değil.
- Aynı isimli sınıflarda "sonuncusu kazanır" davranışı oluşur.

**Etki:** Genel Flash/SWF hedefi için yüksek; Flixel için düşük.

**Öneri:** `File.package` + tam nitelikli isim (`com.foo.Player`) modeli; `import` ve aynı paket çözümlemesi. Bu, genel bir AS3 derleyicisine geçişin ön koşullarından biri.

---

### P2 — Flixel'e sıkı bağlılık

`emit.py` içinde hâlâ sabit Flixel bilgileri var:

- `VT_SLOTS` (Flixel'in sabit sanal slotları)
- `C_CLASS` / `C_STRUCT` (`Input` → `FlxKeyboard`, `FlxG` → `FlxG_t`)
- `FlxG`, `FlxGame`, `FlxBasic`, `FlxSprite`
- `FLIXEL_OWN_NAMES`
- `EXT_INIT_CLASSES`
- `ARRAY_RESULT_COUNT` (`FlxTilemap_getData`)
- `FLXSPRITE_FIELDS` gibi motor makroları

Flixel oyunları için bu doğru ve hızlı. Başka bir motor (FlashPunk, Citrus, özel motor) için `EngineProfile` soyutlaması gerekir:

```python
class EngineProfile:
    vt_slots: set[str]
    c_class_names: dict[str, str]
    c_struct_names: dict[str, str]
    root_class: str
    class_object: str
    alloc_function: str
    super_macro: str
    call_macros: tuple[str, str]
    static_singletons: dict[str, str]
    ...
```

**Etki:** Flixel dışı hedefler için yüksek; mevcut hedef için düşük.

---

### P2 — `x_Filter` döngü koşulunda bayat liste üretebilir

`x_Filter`, filtreyi ifade eden döngüyü `self.pre` içine koyuyor. Bu, filtre bir `while`/`for` koşulunun içinde kullanılırsa listenin yalnızca bir kez hesaplanmasına yol açar; AS3'te koşul her yinelemede yeniden değerlendirilir. Kodun kendi yorumu da bunu kabul ediyor:

> "it must not be inside a loop condition: then the list would be stale"

**Etki:** Düşük/orta. E4X filtreleri Flixel oyunlarında yaygın değil.

**Öneri:** Böyle bir kullanımda `AS2C_TODO` üret veya filtreyi bir yardımcı fonksiyona çevir.

---

### P3 — Ölü kod ve temizlik

Bunlar davranışı bozmuyor ama bakımı zorlaştırıyor:

- `emit.py`:
  - `if root.engine or True:` (satır ~2337)
  - `fallback = ... if True else ""` (satır ~2458; hemen sonra üzerine yazılıyor)
  - `if typ == "*" and False: pass` (satır ~1673)
  - `bodies = []` (`as2c.py`, kullanılmıyor)
- `model.py`:
  - `for m in re.finditer(...): pass` (satır ~266-267, no-op FIELDS taraması)
- `model.py` `c_arity = True` işaretleniyor ama `call_args`/`simple_args` tarafından okunmuyor.
- `as2c.py` `FlixelExt.c` üç kez yazılıyor (satır 89, 96, 98); son yazım doğru ama gereksiz I/O.

**Öneri:** Küçük bir temizlik turu; davranış değişikliği yok.

---

### P3 — `as2c.py` docstring'i güncel değil

Modül docstring'i hâlâ yalnızca:

- `--src`, `--flixel`, `--skip`, `--out`, `--engine`
- "one .c per class, gen.h, gen_report.txt"

diyor. Oysa artık:

- `--hand`
- `--trace`
- `--game-flixel`
- `reflect.c`
- `classes.c`
- `FlixelExt.c`
- `flixel_ext.h`

var. README güncel; modül docstring'i değil.

---

### P3 — Bilinen sınırlar (README'den)

- `with`
- anonymous function
- local function
- field olarak override edilen getter'lar
- UTF-8 string'ler (BMP dışı karakterler tek sayılıyor)
- `BitmapData.copyPixels` alpha maske argümanlarının yok sayılması
- GC'nin 3DS'te 250–600 ms sürmesi
- `dyn_get`'in string araması nedeniyle sıcak döngülerde yavaş olması

Bunlar Flixel oyunları için çoğunlukla kabul edilebilir; genel Flash için kapatılması gereken boşluklar.

---

## 6. Öncelik tablosu

| Öncelik | Bulgu | Etki | Öneri |
|---|---|---|---|
| P1 | `finally` erken çıkışlarda atlanıyor | Orta | Test + `ctl` yapısını genişlet |
| P1 | `--only` reflect/classes tutarsızlığı | Orta | Seçili sınıf kümesini reflect'e geçir |
| P2 | Paket adlarının atılması | Genel Flash için yüksek | Tam nitelikli isim modeli |
| P2 | Flixel'e sıkı bağlılık | Diğer motorlar için yüksek | `EngineProfile` |
| P2 | E4X filtre döngü koşulu | Düşük/orta | `AS2C_TODO` veya yardımcı fonksiyon |
| P3 | Ölü kod / kullanılmayan alanlar | Düşük | Temizlik |
| P3 | Docstring güncel değil | Düşük | README ile hizala |
| P3 | GC performansı | Orta (3DS) | Daha seyrek/toplu toplama |

---

## 7. Önerilen yol haritası

### Hemen (P1)

1. `T_Finally.as` testini ekle.
2. `finally` çıkış semantiğini düzelt.
3. `--only` için reflect filtresini ekle.
4. Testleri tekrar çalıştır: `python tools/as2c/tests/run_tests.py`.

### Kısa vade (P2)

1. `EngineProfile` soyutlamasını başlat:
   - `VT_SLOTS`, `C_CLASS`, `C_STRUCT`, `FlxG`, `FlxGame`, `FLIXEL_OWN_NAMES`, `ARRAY_RESULT_COUNT` profile taşınsın.
2. Paket/namespace farkındalığı ekle.
3. `as2c.py` docstring'ini ve çıktı listesini güncelle.
4. Ölü kodu temizle.
5. Farklı Flixel oyunlarının `gen_report.txt`'lerini birleştirip ortak TODO kategorilerini kapat.

### Orta vade

1. Flixel dışı bir motor için ikinci bir profil/dikey dilim.
2. `flash.display` / `flash.events` gibi eksik Flash API'lerini gerçek oyun ihtiyacına göre genişlet.
3. SWF hedefi için ayrı bir yol belirle:
   - SWF → FFDec → AS3 → `as2c`, veya
   - SWF/ABC → AVM2 yorumlayıcı.
4. GC performansını ölç ve iyileştir.

### Uzun vade

- Genel AS3 runtime (`As3Value`, `As3String`, `As3Object`, `As3Function`, exception, GC).
- Flash API katmanı.
- ABC VM veya AOT yolunun değerlendirilmesi.

---

## 8. Genel değerlendirme

**Güçlü yanlar:**

- Gerçek oyunlarla test edilmiş olması.
- Test altyapısının ciddiyeti (ASAN + collector stress + 3DS).
- Refleksiyon, GC ve motor uzantılarının entegre edilmiş olması.
- Hata kayıtlarının README'de tutulması.
- Flixel 2.55 oyunları için pratik ve üretken bir araç olması.

**Zayıf yanlar:**

- `finally` gibi birkaç AS3 semantiği kenar durumu.
- `--only` gibi araç seçeneklerinde tutarsızlık.
- Flixel'e bağlı mimari.
- Genel Flash/SWF için frontend eksikliği.

**Sonuç:** Bu haliyle `as2c`, Flixel oyunları için "gerçekten kullanılabilir" seviyeye gelmiş. Genel Flash hedefi için ise `as2c`'yi temel almak yerine, onun runtime/reflection/GC ve emitter deneyimini yeniden kullanmak daha doğru.

---

## 9. Ek: yeniden üretme komutları

```bat
cd C:\Users\furka\Documents\GitHub\flixel-3ds

python -m py_compile tools\as2c\*.py

python tools\as2c\tests\run_tests.py
python tools\as2c\tests\run_tests.py T_Arrays
python tools\as2c\tests\run_tests.py --no-asan

REM --only tutarsızlığını görmek için:
python tools\as2c\as2c.py --src tools\as2c\tests\cases ^
  --flixel tools\as2c\tests\cases\org\flixel ^
  --out %TEMP%\as2c_only --engine . --only T_Arrays
findstr /C:"T_Bytes_new" %TEMP%\as2c_only\reflect.c
```

---

## 10. Diğer AS3 çeviricileriyle karşılaştırma

İncelenen iki açık kaynak proje:

- **innogames/ax3** — AS3 → Haxe (`70f0ae5`, 2021-06-14)
- **johnbrandle/as3-js** — AS3 → JavaScript (`91467fd`, 2023-03-14)

İkisi de **AS3 kaynak kodunu** girdi olarak alır; SWF/ABC okumaz. Yani `as2c` gibi bunlar da doğrudan SWF dönüştürücüsü değildir.

### 10.1 Kısa karşılaştırma

| Boyut | `as2c` | `ax3` | `as3-js` |
|---|---|---|---|
| Çıktı | C (Flixel/3DS motoru) | Haxe | JavaScript |
| Ana hedef | Flixel 2.55 oyunlarını 3DS'e port etmek | AS3 kod tabanını Haxe'e taşımak | AS3'i browser/Node'da çalıştırmak |
| Girdi | AS3 kaynak | AS3 kaynak + SWC | AS3 kaynak + SWC |
| Frontend | Tokenizer + parser + basit model | Parser + ParseTree + TypedTree + type resolver | Lexer + parser + Analyzer (namespace/type) |
| Tip sistemi | Pragmatik; C header + dinamik fallback | Güçlü; SWC tabanlı tipler | Güçlü; namespace/type analizi |
| Ara temsil | Doğrudan AST → C (`E` stringleri) | Tipli ağaç + 53 filtre | Construct ağacı → JS |
| Runtime | Flixel C + minimal `as3`/`flash` + GC | Haxe/ASCompat katmanı | JS runtime + `flash.*` + playerglobal/builtin SWC |
| Flash API kapsamı | Flixel'in ihtiyacı kadar | Haxe hedefinin sağladığı kadar | Geniş `flash.*` API |
| Test altyapısı | 20 test sınıfı, 40 PC koşusu, ASAN + GC stress + gerçek oyunlar | `compat-test` (5 dosya) | Public repoda tek `StaticTest.as` |
| Aktivite | Aktif geliştiriliyor | Son commit 2021; bakım yok | Son commit 2023 |
| Lisans | Repo kökünde ayrı LICENSE yok | MIT | MIT (NOTICE) |
| Kod büyüklüğü | ~4.100 satır Python | ~13.600 satır Haxe + ~1.300 satır compat | ~10.800 satır AS3 + üretilmiş JS |
| SWF desteği | Yok | Yok | Yok |
| 3DS/C entegrasyonu | Var | Yok | Yok |

### 10.2 `ax3`

**Nasıl çalışıyor:**

1. AS3 kaynağını `ParseTree`'ye çeviriyor.
2. SWC kütüphanelerinden dış tipleri ve imzaları yüklüyor.
3. `TypedTree` kurup importları, tipleri ve ifadeleri çözüyor.
4. 53 ayrı "filter" ile kodu Haxe'e uygun hale getiriyor:
   - `RewriteE4X`, `RewriteForIn`, `RewriteSwitch`, `RewriteCasts`
   - `NumberToInt`, `CoerceToBool`, `UintComparison`
   - `ArrayApi`, `StringApi`, `MathApi`, `DateApi`
   - `HandleProtectedOverrides`, `AddSuperCtorCall`, `RestArgs`
5. Haxe modülleri üretiyor.

**Güçlü yanları:**

- Gerçek bir **tipli ön uç**: parser + type resolver + typed tree.
- SWC'den dış tip bilgisi alması, `as2c`'nin C header regex'inden çok daha sağlam bir model.
- Filtre mimarisi: her semantik dönüşüm ayrı, test edilebilir bir adım.
- `ASCompat`, `ASAny`, `ASObject`, `ASDictionary`, `XML` gibi uyumluluk sınıflarıyla AS3'ün dinamik yanını Haxe'te modellemeye çalışması.
- Java hedefi sayesinde büyük kod tabanlarında çalışabilecek şekilde tasarlanmış.

**Zayıf yanları:**

- **Haxe hedefli**; C/3DS hedefi yok. Haxe'in C++ backend'i 3DS'i resmi olarak desteklemiyor.
- Bakımı durmuş; README'de açıkça "resmi destek yok" deniyor.
- ASI (noktalı virgülsüz AS3) desteği yok.
- E4X'in yalnızca küçük bir alt kümesi destekleniyor.
- Flash runtime'ı kendi içinde değil; Haxe/OpenFL tarafına bırakıyor.

`as2c` için en değerli fikirler: **tipli ara temsil**, **SWC'den tip okuma**, **filtre hattı** ve **ASCompat benzeri dinamik semantik katmanı**.

### 10.3 `as3-js`

**Nasıl çalışıyor:**

- Derleyicinin kendisi AS3 ile yazılmış (`sweetrush/`), sonra JS'e derlenmiş; yani **self-hosted** bir derleyici.
- `Lexer` → `Parser` → `Analyzer` → `Translator` hattı var.
- `Analyzer` namespace, identifier, type ve return type çözümlemesi yapıyor.
- `TranslatorProto` / `TranslatorPrototype` JS üretiyor.
- `flash.*` API'nin JS implementasyonu, `playerglobal` ve `builtin` SWC'leriyle birlikte geliyor.
- Browser, Node.js ve "player" platformlarını destekliyor.
- Runtime compilation yapabiliyor: AS3 metnini çalışma anında JS'e çevirip `eval` edebiliyor.

**Güçlü yanları:**

- AS3 dilinin neredeyse tamamını hedefliyor.
- XML, XMLList, Proxy, Dictionary, E4X desteği var.
- SWC dosyalarını okuyabiliyor.
- `flash.*` API'yi JS tarafında gerçekten çalıştırıyor.
- Kendi kendini derleyebilen bir proje olması etkileyici.

**Zayıf yanları:**

- Çıktı JavaScript; JS'in prototip tabanlı nesne modeli, dinamik özellikleri ve GC'si AS3 semantiğini büyük ölçüde "bedava" getiriyor. C'de bunların hepsi ayrıca yazılmalı.
- Üretilen runtime büyük: ~0,8–2 MB JS + 0,6–25 MB SWC.
- `with`, package-level static initializer, lazy field initialization, weak references, koşullu named closure'lar ve benzersiz olmayan custom namespace'ler desteklenmiyor.
- Public repoda ciddi bir test korpusu görünmüyor.
- Dokümantasyon ince; "valid AS3 varsayar" deniyor.

`as2c` için en değerli fikirler: **namespace/type analyzer**, **SWC okuma**, **Flash API'yi runtime'da modelleme** ve **E4X/Proxy/Dictionary** davranışları.

### 10.4 `as2c` nerede önde, nerede geride?

**Önde:**

- Tek gerçek hedefi olan C/3DS/Flixel çıktısı.
- Gerçek oyunlarla (Anodyne, Kingdom) test edilmiş olması.
- ASAN + collector stress + 3DS/Azahar test altyapısı.
- GC, reflection, FlixelExt ve class table gibi 3DS'te çalışan somut runtime parçaları.
- Küçük ve okunabilir kod tabanı.
- SWF değil ama Flixel kaynakları için doğrudan kullanılabilir.

**Geride:**

- Tipli ön uç / type checker yok; `ax3` ve `as3-js` burada belirgin şekilde daha güçlü.
- SWC okuma yok; Flash API tipleri elle built-in listesine ekleniyor.
- Paket/namespace çözümlemesi yok.
- Flixel'e sıkı bağlı.
- `finally` gibi semantik kenar durumları var.

### 10.5 SWF hedefi açısından

Üç araç da **SWF/ABC yüklemez**:

- `as2c`: AS3 kaynak → C
- `ax3`: AS3 kaynak → Haxe
- `as3-js`: AS3 kaynak → JS

SWF'den gitmek için yine iki yol var:

1. **SWF → AS3 kaynağı (FFDec) → `as2c`/`ax3`/`as3-js`**
2. **SWF → ABC bytecode → VM**

`as3-js`'in runtime'ı ve `flash.*` implementasyonu, genel Flash semantiği için iyi bir referans; ama JS'te çalıştığı için C/3DS'e doğrudan taşınamaz. `ax3`'ün tipli ön ucu ise `as2c`'ye ilham verebilir.

### 10.6 Sonuç

- **`as2c`'yi bırakıp `ax3` veya `as3-js`'e geçmek**, 3DS/Flixel hedefi için geriye gitmek olur. İkisi de C/3DS üretmiyor.
- **Genel AS3 doğruluğu** açısından `ax3` ve `as3-js` daha olgun ön uçlara sahip.
- **Genel Flash API** açısından `as3-js` en yakın proje; ama JS runtime'ı C'ye taşımak ayrı bir proje.
- **En verimli yol:** `as2c`'yi C/3DS hedefi olarak tutmak; `ax3`'ten tipli IR/SWC/filtre fikirlerini, `as3-js`'ten namespace/analyzer ve Flash API semantiği fikirlerini almak.

Yani `as2c` bu iki projeyle kıyaslandığında "daha küçük ve daha özel" bir araç; ama kendi hedefinde **daha çok gerçek oyunla test edilmiş** durumda. Genel AS3 derleyicisi olarak ise `ax3` ve `as3-js` daha ileri; ancak ikisi de senin 3DS/C ihtiyacını çözmüyor.

---

## 11. Statik özellik farkları: onlar çeviriyor, biz çevirmiyor muyuz?

Bu bölüm yalnızca **kaynak kodu incelemesi** sonucudur; `ax3` ve `as3-js` çalıştırılmadı. Amaç, `as2c`'nin eksik olduğu dil/derleyici özelliklerini somut olarak görmek.

İnceleme yöntemi:

- `ax3`: `src/ax3` altındaki parser, `TypedTree`, `ExprTyper`, filtreler ve `compat` sınıfları.
- `as3-js`: `sweetrush/core` altındaki `Lexer`, `Parser`, `Analyzer`, `TranslatorProto`, `TranslatorPrototype`.
- `as2c`: `parse.py`, `model.py`, `emit.py` ve küçük geçici AS3 denemeleri.

### 11.1 Özet tablo

| Özellik | `ax3` | `as3-js` | `as2c` | Not |
|---|---|---|---|---|
| Özel namespace tanımı / `use namespace` / `ns::üye` | Var | Var | **Yok** | `as2c` parser'ı `namespace` görünce parse hatası veriyor; `use` satırlarını yalnızca atlıyor |
| `CONFIG::` koşullu derleme | Var (`TECondComp*`) | Var (compile constants) | **Yok** | `as2c`: `expected ';', found '::'` |
| Paket seviyesinde fonksiyon/değişken | Var (`WrapModuleLevelDecls`) | Var (`packageConstruct.methodConstruct`) | **Yok** | `as2c` bunları parse ediyor ama `as2c.py` yalnızca `f.classes` üzerinde dönüyor; sessizce atılıyor |
| `arguments` nesnesi | Var (`TEBuiltin("arguments")`) | Var | **Yok** | Geçici testte `AS2C_TODO("unknown name arguments")` üretildi |
| Yerel fonksiyonlar | Var (`TELocalFunction`) | Var | **Yok** | `emit.py s_LocalFunction` TODO |
| Anonim fonksiyon ifadeleri | Var (`EFunction` / local function) | Var (`FunctionExpression`) | **Yok** | `emit.py x_FunctionExpr` TODO |
| SWC / playerglobal tipleri | Var (`SWCLoader`) | Var (`SwcUtil`) | **Yok** | `as2c` C header'ları ve elle built-in listesiyle sınırlı |
| Tam tip denetimi / type checker | Var (`TypedTree`, `Typer`) | Var (`Analyzer`) | **Yok** | `as2c` pragmatik `E` tipi + C prototipleri kullanıyor |
| Geniş E4X / XMLList | Kısmi (`RewriteE4X`) | Geniş (`playerglobal/XML`) | **Kısmi** | `as2c` temel XML literal, `@attr`, `child`, `descendants`, filtre destekliyor |
| `JSON` | Var (`RewriteJSON`) | Var (global `JSON`) | **Yok** | `as2c` built-in listesinde JSON yok |
| `Date` API | Var (`DateApi`) | Var | **Neredeyse yok** | `as2c` yalnızca boş `Date` built-in'i tanımlıyor |
| `RegExp` nesnesi/metotları | Kısmi | Var | **Kısmi** | `as2c` regex literal ve `String.match` tarafını destekliyor; `RegExp` sınıfı yok |
| `Proxy` / dinamik sınıf davranışı | Yok | Var (playerglobal `Proxy`) | **Yok** | `as2c` `dynamic` modifier'ını modellemiyor |
| Genel `flash.*` API | OpenFL üzerinden | Geniş playerglobal | **Çok sınırlı** | `as2c flash/` yalnızca Flixel'in ihtiyacı olan geom/BitmapData/filtre/metin/medya |
| `Vector.<T>` tip/fixed semantiği | Var (`RewriteVectorDecl`) | Var | **Kısmi** | `as2c` `Vector.<T>`'yi `As3List *` olarak tutuyor; tip/fixed zorlaması yok |
| `Function.call/apply` | Var (`FunctionApply`) | Var | **Dinamik** | `as2c` `dyn_callv` üretiyor; çalışma zamanına bırakıyor |
| `protected`/`private`/`internal` semantiği | Var (`HandleProtectedOverrides`, görünürlük filtreleri) | Var | **Yok** | `as2c` erişim belirleyicilerini çeviriyor ama C'de uygulamıyor |
| Metadata (`[Embed]` dışında) | Var (`RewriteMeta`) | Var (parser metadata) | **Sadece `[Embed]`** | `as2c` diğer metadata'yı çoğunlukla yok sayıyor |

### 11.2 `as2c` için en önemli somut eksikler

#### 1. `namespace` / `use namespace`

`as2c` parser'ının `KEYWORDS` kümesinde `namespace` yok. Geçici bir testte:

```text
T_NS.as:3: unexpected 'namespace' at file level
```

`use namespace myns;` satırları ise `block_items` içinde yalnızca atlanıyor; erişim/çözümleme etkisi yok. `ns::member` sözdizimi de parser tarafından desteklenmiyor.

**Etki:** Flixel oyunlarında nadir; genel Flash kütüphanelerinde ve büyük kod tabanlarında yaygın.

#### 2. `CONFIG::` koşullu derleme

Geçici testte:

```text
T_CC.as:5: expected ';', found '::'
```

`ax3` `TECondCompValue` / `TECondCompBlock`, `as3-js` ise `compileConstants` ile bunu destekliyor.

**Etki:** Platforma/derleme sabitine göre kod seçen Flash projelerinde önemli.

#### 3. Paket seviyesinde fonksiyon/değişken

`parse.py` dosya seviyesindeki fonksiyonları `f.functions` listesine ekliyor, değişkenleri ise "not supported, skipped" diyerek atlıyor. `as2c.py` ise yalnızca:

```python
for f in w.files:
    for cnode in f.classes:
        ...
```

döngüsünü kullanıyor. Yani paket seviyesindeki fonksiyonlar **sessizce kayboluyor**; çağrıldıklarında `unknown name` TODO'su oluşuyor.

Geçici test:

```as3
package {
    public function helper(x:int):int { return x + 1; }
    public class T_Top { public static function run():void { trace(helper(1)); } }
}
```

sonucu:

```c
any_callv(AS2C_TODO("unknown name helper"), ...)
```

`ax3` bunu `WrapModuleLevelDecls` ile statik alana çeviriyor; `as3-js` paket seviyesindeki fonksiyonları destekliyor.

#### 4. `arguments`

`as2c` `...rest` parametrelerini `As3List *` olarak destekliyor; ancak `arguments` nesnesi yok. Geçici testte:

```text
T_Args.as:8 unknown name arguments
...
dyn_get(AS2C_TODO("unknown name arguments"), "length")
```

`ax3` `ExprTyper.hx` içinde `"arguments"` için `TEBuiltin` üretiyor; `as3-js` translator'ında `arguments` kullanımı var.

#### 5. Yerel ve anonim fonksiyonlar

`as2c`:

```python
def x_FunctionExpr(self, n):
    return E(self.todo(n, "anonymous function"), "Function", "Any")

def s_LocalFunction(self, n, ind):
    return [ind + self.todo(n, "local function %s" % n.function.name) + ";"]
```

`ax3` `TELocalFunction` ve `EFunction` ile, `as3-js` `FunctionExpression` ile bunları çeviriyor. Bu, closure kullanan genel Flash kodunda önemli.

#### 6. SWC / dış tip bilgisi

`as2c` yalnızca C header'larını ve `add_language_builtins` listesini okuyor. `ax3` `SWCLoader` ile, `as3-js` `SwcUtil` ile SWC okuyor. Bu, `flash.*` API'lerinin imzalarını ve tiplerini otomatik çözmek için kritik.

#### 7. Genel `flash.*` API

`as2c`'nin `flash/` katmanı Flixel'in ihtiyacı kadar: `Point`, `Rectangle`, `Matrix`, `ColorTransform`, `BitmapData`, filtreler, metin, medya. `flash.display` display list, `flash.events`, `flash.net`, `flash.system`, `flash.utils.Proxy` gibi katmanlar yok.

`as3-js` geniş bir playerglobal implementasyonu içeriyor; `ax3` ise Haxe/OpenFL tarafına bırakıyor. Genel Flash oyunu hedefi için bu en büyük fark.

### 11.3 Ama bunların kaçı Flixel için gerçekten gerekli?

Flixel 2.55 oyunları genellikle:

- paket seviyesinde fonksiyon/değişken kullanmaz,
- custom namespace kullanmaz,
- `CONFIG::` kullanmaz,
- `arguments` ve closure'ları nadiren kullanır,
- `flash.*`'ın geniş bir kısmını doğrudan çağırmaz.

Bu yüzden bu eksikler **Flixel hedefi için düşük öncelikli**, **genel Flash/SWF hedefi için yüksek öncelikli**.

### 11.4 `as2c`'ye eklenme sırası

Genel Flash'a doğru ilerlemek isterseniz öncelik sırası:

1. **Paket seviyesindeki fonksiyon/değişkenleri** modele ekle (en düşük maliyet, sessiz veri kaybını önler).
2. **`arguments`** nesnesini ekle (rest parametre altyapısı zaten var).
3. **Yerel/anonim fonksiyonlar** için closure ortamı oluştur.
4. **Namespace + `use namespace`** çözümlemesi ekle.
5. **`CONFIG::`** koşullu derleme ekle.
6. **SWC okuyucu** ekle; `playerglobal` tiplerini otomatik al.
7. **JSON/Date/RegExp/Proxy** gibi eksik runtime parçalarını tamamla.
8. **Genel `flash.*` API** katmanını, gerçek oyun ihtiyacına göre genişlet.

Bunlardan 1–3, mevcut `as2c` mimarisine görece küçük eklemelerle yapılabilir. 4–6 ise `ax3`'ün tipli ön ucuna benzer daha büyük bir dönüşüm gerektirir. 7–8 zaten ayrı bir runtime projesidir.

---

## 12. Daha derin statik farklar (ikinci geçiş)

İlk listeye ek olarak, `ax3` filtrelerini ve `as3-js` çeviricisini tek tek taradım. Aşağıdakiler önceki listede yoktu veya yeterince ayrıntılı değildi.

### 12.1 Ek dil ve derleyici farkları

| Konu | `ax3` | `as3-js` | `as2c` | Açıklama |
|---|---|---|---|---|
| Tip hatalarını raporlama | `CheckExpectedTypes` | `Analyzer` | **Yok** | `as2c` yanlış tipi `conv` ile zorlar veya `AS2C_TODO` üretir; derleme zamanı tip hatası vermez |
| Untyped metot çağrısı uyarısı | `CheckUntypedMethodCalls` | Analyzer uyarıları | **Yok** | `as2c` `dyn_callv` üretir, nedeni raporda görünür ama tip denetimi yok |
| `private` alan/metot yeniden tanımı | `RewriteRedefinedPrivate` | Analyzer | **Yok** | Alt sınıfta aynı isimli private üye, C'de yanlışlıkla override gibi davranabilir |
| `protected` override | `HandleProtectedOverrides` | Destekli | **Kısmi** | `as2c` erişim belirleyicilerini C'de uygulamıyor; isimle dispatch yapıyor |
| Görünürlük/access modifier kuralları | `HandleVisibilityModifiers` | Analyzer | **Yok** | `public/private/protected/internal` çevriliyor ama anlamsal olarak uygulanmıyor |
| Modül seviyesi `extern` / import çözümleme | `ExternModuleLevelImports`, `FixImports` | Analyzer/imports | **Yok** | `as2c` paket adını atıyor, importları çözümlemiyor |
| Metadata (`[Embed]` dışında) | `RewriteMeta` | Parser metadata | **Sadece `[Embed]`** | `[Bindable]`, `[Inject]`, `[PostConstruct]` gibi metadata'lar yok sayılıyor |
| `use namespace` / custom namespace | `TEUseNamespace`, `NamespacedToPublic` | Analyzer namespace'leri | **Yok** | `as2c` `use` satırını atlıyor; `namespace` tanımı parse hatası |
| `CONFIG::` | `TECondCompValue/Block` | `compileConstants` | **Yok** | `as2c` `::` görünce parse hatası veriyor |
| Paket seviyesi fonksiyon/değişken | `WrapModuleLevelDecls` | Paket construct'ları | **Yok** | `as2c` parse ediyor ama üretmiyor; çağrı `unknown name` oluyor |
| `arguments` | `TEBuiltin("arguments")` | Translator'da var | **Yok** | `...rest` var, `arguments` yok |
| Yerel/anonim fonksiyonlar | `TELocalFunction` / `EFunction` | `FunctionExpression` | **Yok** | `as2c` ikisini de `AS2C_TODO` yapıyor |
| SWC/playerglobal | `SWCLoader` | `SwcUtil` | **Yok** | `as2c` yalnızca C header + elle built-in listesi |
| `Vector.<T>` fixed/type semantiği | `RewriteVectorDecl` | Destekli | **Kısmi** | `as2c` `As3List *` kullanıyor; `fixed` ve tip zorlaması yok |
| `Function.call/apply` | `FunctionApply` | Translator | **Dinamik** | `as2c` `dyn_callv` üretiyor; ax3 `Reflect.callMethod`'a çeviriyor |
| `Array.length` ataması | `ArrayApi` | Destekli | **Yok** | `as2c` `arr->length = n` üretir; diziyi yeniden boyutlandırmaz |
| `Array.concat(a, b, ...)` | `ArrayApi` | Destekli | **Kısmi** | `as2c` `List_concat` yalnızca tek argüman alıyor |
| `String.replace` RegExp/fonksiyon | `StringApi` | Destekli | **Kısmi** | `as2c` yalnızca ilk string eşleşmesini değiştiriyor |
| `String.match/search/split` RegExp | `StringApi` | Destekli | **Kısmi** | `as2c` RegExp nesnesini tam modellemiyor |
| `String.localeCompare` / `toLocale*` | `StringApi` | Destekli | **Yok** | `as2c` String built-in listesinde yok |
| `Number.toExponential/toPrecision` | `NumberApi` | Destekli | **Yok** | `as2c` yalnızca `toFixed` / `toString` |
| `Date` API | `DateApi` | playerglobal | **Yok** | `as2c` yalnızca boş `Date` built-in'i |
| `JSON` | `RewriteJSON` | Global `JSON` | **Yok** | `as2c` built-in listesinde JSON yok |
| `Proxy` / dinamik sınıf | **Yok** | playerglobal `Proxy` | **Yok** | `as2c` `dynamic` sınıfları modellemiyor |
| Geniş `flash.*` | OpenFL | 372 flash sınıfı | **Çok sınırlı** | `as2c` flash katmanı Flixel'in ihtiyacı kadar |

### 12.2 Sayısal karşılaştırma

| Ölçü | `as2c` | `ax3` | `as3-js` |
|---|---:|---:|---:|
| Ana kaynak satırı | ~4.100 Python | ~13.600 Haxe | ~10.800 AS3 |
| Parser/analyzer satırı | ~836 | ~3.900 (`Parser` + `TypedTree` + `Typer`/`ExprTyper`) | ~4.400 (`Parser` + `Analyzer`) |
| Kod üretici satırı | ~2.469 | ~1.169 `GenHaxe` + 53 filtre | ~4.535 iki translator |
| Flash sınıfı sayısı | 24 built-in | OpenFL'e bağlı | 372 playerglobal `.as` |
| `UNIMPLEMENTED` geçişi | — | — | 665 |
| Test sınıfı | 20 | 5 compat testi | 1 `StaticTest.as` |

`as3-js`'teki 372 flash sınıfının tamamı tam çalışmıyor; 665 `UNIMPLEMENTED` geçişi var. Yine de **API yüzeyi** olarak `as2c`'den çok daha geniş.

### 12.3 `ax3` filtrelerinin `as2c` karşılığı

| `ax3` filtresi | `as2c` durumu |
|---|---|
| `AddSuperCtorCall` | Var (otomatik `SUPER(...)`) |
| `ArrayApi` | Kısmi (`length` ataması, çoklu `concat`) |
| `CheckExpectedTypes` | Yok |
| `CheckUntypedMethodCalls` | Yok |
| `CoerceToBool` | Var (`as_bool`) |
| `DateApi` | Yok |
| `ExternModuleLevelImports` | Yok |
| `FixImports` | Yok (paket adı atılıyor) |
| `FixNonInlineableDefaultArgs` | Var (`default_expr`) |
| `FunctionApply` | Dinamik (`dyn_callv`) |
| `HandleBasicValueDictionaryLookups` | Kısmi (`Dict_*`) |
| `HandleNew` | Var (`as3_newv` / `Class_new`) |
| `HandleProtectedOverrides` | Kısmi |
| `HandleVisibilityModifiers` | Yok (anlamsal) |
| `HaxeProperties` | Var (get/set) |
| `InlineStaticConsts` | Kısmi (statik alanlar inline değil) |
| `MathApi` | Var |
| `NamespacedToPublic` | Yok |
| `NumberApi` | Kısmi (`toFixed`, `toString`) |
| `NumberToInt` | Var (`AS3_INT`) |
| `RestArgs` | Var (`As3List *`) |
| `RewriteArrayAccess` | Kısmi (`dyn_index`) |
| `RewriteAs` | Var (`AS3_AS`) |
| `RewriteAssignOps` | Var (`stable_target`) |
| `RewriteBlockBinops` | Var |
| `RewriteCasts` | Var (`conv`) |
| `RewriteCFor` | Var |
| `RewriteDelete` | Kısmi (`dyn_delete`) |
| `RewriteE4X` | Kısmi |
| `RewriteForIn` | Var |
| `RewriteHasOwnProperty` | Var (`dyn_has`) |
| `RewriteIs` | Var (`as3_is`) |
| `RewriteJSON` | Yok |
| `RewriteMeta` | Sadece `[Embed]` |
| `RewriteNewArray` | Var |
| `RewriteNonBoolOr` | Var |
| `RewriteRedefinedPrivate` | Yok |
| `RewriteRegexLiterals` | Var (literal) |
| `RewriteSwitch` | Var (genel fallback) |
| `RewriteVectorDecl` | Kısmi (liste) |
| `StringApi` | Kısmi (RegExp/locale eksik) |
| `ToString` | Var (`any_to_str` / `as3_obj_str`) |
| `UintComparison` | Var |
| `UnqualifiedSuperStatics` | Muhtemelen Var (zincir çözümleme) |
| `UtilFunctions` | Var (`getDefinitionByName`, `describeType`, `getTimer`) |
| `VarInits` | Var (`hoist_vars` + default) |
| `WrapModuleLevelDecls` | Yok |

### 12.4 Onların da desteklemediği şeyler

Her farkı kapatmaya çalışmak gerekmiyor; üç araçta da olmayan veya kısmi olan şeyler var:

- `with`: `as3-js` README'de açıkça yok; `ax3` parser'ında da `with` yok; `as2c` zaten desteklemiyor.
- Paket seviyesi static initializer: `as3-js` desteklemiyor.
- Lazy field initialization order: `as3-js` desteklemiyor.
- Weak references: `as3-js` desteklemiyor.
- Koşullu named closure'lar: `as3-js` desteklemiyor.
- Benzersiz olmayan custom namespace kimlikleri: `as3-js` desteklemiyor.
- `ax3` ASI (noktalı virgülsüz AS3) desteklemiyor; `as2c` burada daha iyi.
- `ax3` E4X'in yalnızca küçük bir alt kümesini destekliyor.

Yani "onlarda var, bizde yok" listesini kapatırken bu maddeleri hedeflemek gereksiz olabilir.

### 12.5 Öncelik: Flixel mi, genel Flash mı?

**Flixel 2.55 için:**

- Paket seviyesi fonksiyonlar ve `arguments` dışındakiler nadir.
- `Array.length` ataması, `String.replace` regex, `Date`/`JSON` gibi şeyler Flixel oyunlarında genellikle engine içinde kalır.
- Bu yüzden mevcut `as2c` Flixel için hâlâ doğru araç.

**Genel Flash/SWF için:**

- En büyük fark **flash API yüzeyi**: 372 sınıf vs 24 built-in.
- İkinci büyük fark **tipli ön uç + SWC**: `as2c`'nin C header regex'i ve elle built-in listesi ölçeklenmez.
- Üçüncü fark **dil özellikleri**: namespace, `CONFIG::`, paket seviyesi, `arguments`, closure'lar.
- Dördüncü fark **runtime semantiği**: `Array.length`, RegExp, Date, JSON, Proxy, Vector fixed, `finally`.

**Sonuç:** İlk listede söylediğimden daha fazla fark var; özellikle `as3-js`'in flash API yüzeyi ve `ax3`'ün filtre/type-check katmanı `as2c`'nin çok ötesinde. Ama bu farkların çoğu **Flixel hedefi için gereksiz**, **genel Flash hedefi için gerekli**. `as2c`'yi genel Flash'a taşımak, tek tek özellik eklemekten çok, `ax3` benzeri tipli bir ön uç + SWC + daha geniş runtime işidir.
