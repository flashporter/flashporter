# RegExp Motoru Denetimi (Flash → 3DS)

**Tarih:** 2026-12-08
**Kapsam:** `tools/as2c/lib/RegExp.as`, `as3/as3rt.c` (`as3_str_match` / `as3_str_search` / `as3_str_replace` / `as3_str_split` ve RegExp köprüleri), `tools/as2c/tests/cases/T_RegExp.as`, `T_AuditArgs.as`
**Referans:** Ruffle `master` (`core/src/avm2/regexp.rs`, `core/src/avm2/globals/reg_exp.rs`, `core/src/avm2/globals/string.rs`) ve regras3 (`src/parse.rs`, `src/classicalbacktrack.rs`, `src/emit.rs`, `src/unicode.rs`). Not: regras3'ün varsayılan dalı **main**; "master" dalı yok.
**Durum:** `T_RegExp` ve `T_AuditArgs` bugün geçiyor (önceden derlenmiş `as2c_tests.exe` ile çalıştırıldı).

## Özet

| Önem | Adet | Başlıklar |
|---|---|---|
| **Yüksek** | 3 | named backref'te sonsuz özyineleme; geçersiz desenlerin sessizce kabulü; döngü capture sıfırlaması |
| **Orta** | 11 | named grup özellikleri; octal/backref; sınıf aralığı; `(?#)`; `new RegExp()` source; `RegExp(re, flags)`; split limit; `i` katlaması; global match null; dinamik split; lastIndex |
| **Düşük** | 3 | `$01` / boş desen + fonksiyon; astral karakterler; replace fonksiyonunda eşleşmemiş grup |

## Bulgu Dizini

| ID | Önem | Konu | Flash (referans) | Port |
|---|---|---|---|---|
| F-01 | Yüksek | `(?P=name)` / bozuk named grup | Flash testi PASSED; regras3 `\k<name>` | `RegExp.as:153-156` |
| F-02 | Yüksek | Geçersiz desen kabulü | regress `parse.rs` hata yolları | `RegExp.as:102-164, 252-283` |
| F-03 | Yüksek | Döngüde capture sıfırlama | regras3 `emit.rs:227-241`, `classicalbacktrack.rs:742-750` | `RegExp.as:476-527` |
| F-04 | Orta | Named grup sonuç özellikleri | Ruffle `reg_exp.rs:231-241` | `RegExp.as:552-563` |
| F-05 | Orta | Octal escape / backref ayrımı | regras3 `parse.rs:1548-1562, 1429-1461` | `RegExp.as:243-247` |
| F-06 | Orta | `[a-\d]` ve ters aralık | regras3 `parse.rs:762-785` | `RegExp.as:274-278` |
| F-07 | Orta | `(?#...)` yorumu | regras3 `parse.rs:598-608` | `RegExp.as:148-160` |
| F-08 | Orta | `new RegExp()` source / toString | Ruffle `reg_exp.rs:26-27` | `RegExp.as:34` |
| F-09 | Orta | `new RegExp(re, flags)` hatası | Ruffle `reg_exp.rs:28-31` | `RegExp.as:30-32` |
| F-10 | Orta | split limit + capture | Ruffle `regexp.rs:329-377` | `RegExp.as:665-676` |
| F-11 | Orta | `i` katlaması (casefold/uppercase) | regras3 `unicode.rs:143-148` | `RegExp.as:305-383` |
| F-12 | Orta | Global match eşleşmezse `null` | Ruffle `string.rs:247-263` | `RegExp.as:599` |
| F-13 | Orta | Dinamik RegExp ayırıcılı split | Ruffle `string.rs:432-438` | `as3rt.c:4629-4631` |
| F-14 | Orta | lastIndex yan etkileri | Ruffle `regexp.rs:135-152, 402-410` | `RegExp.as:570-574, 598, 631` |
| F-15 | Düşük | `$01`, boş desen + fonksiyon | Ruffle `regexp.rs:158-226`, `string.rs:328-338` | `RegExp.as:646-651`, `as3rt.c:1225-1226` |
| F-16 | Düşük | Astral karakterler (UTF-16 birimi) | Ruffle `regexp.rs` UTF-8/UTF-16 eşlemesi | `RegExp.as:305-360, 425-436` |
| F-17 | Düşük | replace fonksiyonuna eşleşmemiş grup | Ruffle `regexp.rs:228-253` | `RegExp.as:620-623` |

---

## F-01 · Yüksek · Named backref / bozuk named grup → sonsuz özyineleme

- **Flash:** `(?P=name)` named backreference çalışır (`from_avmplus/as3/RegExp/replace/output.txt:6-7` PASSED). regras3 bu sözdizimini değil `\k<name>` biçimini destekler (`src/parse.rs:1564-1581`).
- **Port:** `parseAtom` `(?P` veya `(?<` görünce `>` arar ve `_p = gt + 1` yapar (`RegExp.as:153-156`). `>` yoksa `_p = 0` olur ve aynı konum yeniden ayrıştırılır; `(?P=name)`, `(?<name` gibi desenlerde stack overflow / kilitlenme oluşur.

```as3
var r:RegExp = /(?P<g>a)(?P=g)/;
trace(r.test("aa"));   // Flash: true; port: stack overflow / hang
```

## F-02 · Yüksek · Geçersiz desenler sessizce kabul ediliyor

- **Flash/Ruffle:** regress ayrıştırıcısı hata verir: baştaki `* + ?` (`parse.rs:671-678`), `{n,m}` n>m (`702-704`), eşleşmeyen parantez (`638-640`, `450-454`), kapanmayan `[` (`730-733`).
- **Port:** Hata yolu yok. `* + ?` atom olarak literal eşleşir (`RegExp.as:141-164`), fazla `)` ve kalan metin yok sayılır (`90-100`), `[` sonda kapatılır (`252-283`), `min > max` kabul edilip asla eşleşmez (`102-126`, `515-516`).

```as3
trace(new RegExp("(").test(""));      // Ruffle/Flash: hata veya false; port: true
trace(new RegExp("*").test("*"));     // Ruffle/Flash: hata veya false; port: true
trace(new RegExp("a)b").test("a"));   // Ruffle/Flash: hata veya false; port: true
trace(new RegExp("[z-a]").test("z")); // Ruffle/Flash: hata; port: false (sessiz)
```

## F-03 · Yüksek · Döngü yinelemeleri arasında capture sıfırlama yok

- **Flash/Ruffle:** Her loop yinelemesinde içindeki capture grupları `ResetCaptureGroup` ile temizlenir (`regras3/emit.rs:227-241`; yürütme `classicalbacktrack.rs:742-750`). Pozitif lookaround'un capture'ları geri dönüşte `SetCaptureGroup` ile geri alınır (`classicalbacktrack.rs:355-394`).
- **Port:** `matchRepeat` yineleme başında `_caps` temizlemez (`RegExp.as:507-527`); `matchGroup` yalnız kendi capture'ını geri alır (`476-505`). Önceki yinelemenin veya başarılı bir lookahead'in capture'ı sonraki başarısız yolda kalır.

```as3
var m:Array = /(?:(a)|(b))*/.exec("ab");
trace(m[1], m[2]);   // Flash: undefined b; port: a b

m = /(?=(a))b|a/.exec("a");
trace(m[1]);        // Flash: undefined; port: a
```

## F-04 · Orta · Named grup özellikleri sonuç dizisinde yok

- **Flash:** `exec` sonucu named grup için dinamik özellik taşır (`match["protocol"]`), eşleşmeyen named grup `""` olur (Ruffle `reg_exp.rs:231-241`; Flash `regexp_extended/output.txt:13-17`).
- **Port:** `result()` yalnız sayısal indisleri, `index` ve `input`'u ekler (`RegExp.as:552-563`); isim kaydedilmez (`153-156`).

```as3
var m:Array = /(?P<x>a)/.exec("a");
trace(m["x"]);   // Flash: a; port: undefined
```

## F-05 · Orta · Octal escape / backref ayrımı

- **Flash/regress:** Grup sayısı yetmezse `\1..\7` legacy octal'dir; `\8 \9` identity escape'tir (`parse.rs:1548-1562`, `1429-1461`). Örnek: `\123` = `'S'`, 1 grupta `\12` = LF, `\8` = `"8"`.
- **Port:** `\1..\9` her zaman `BACKREF` olur (`RegExp.as:243-247`); eşleşmemiş backref boş eşleşir (`461-468`). `\0` dışında octal yok (`212-218`).

```as3
trace(/\123/.test("S"));      // Flash: true; port: false
trace(/\123/.test("23"));     // Flash: false; port: true
trace(/\8/.test("x"));        // Flash: false; port: true
trace(/[\1]/.test("\u0001")); // Flash: true; port: false
```

## F-06 · Orta · Sınıf aralığının ucu class escape ise bozuk

- **Flash/regress:** `[a-\d]` aralık değil birleşimdir: `{a, -, 0-9}` (`parse.rs:778-785`). Ters aralık `[z-a]` hata verir (`762-769`).
- **Port:** Aralık sonu `parseEscape(true)[1]` bir dizi olur (`RegExp.as:274-278`); karşılaştırma sayıya çevrilemez ve aralık hiç eşleşmez. Ters aralık da sessizce asla eşleşmez.

```as3
trace("5".match(/[a-\d]/) != null); // Flash: true; port: false
trace("-".match(/[a-\d]/) != null); // Flash: true; port: false
```

## F-07 · Orta · `(?#...)` PCRE yorumu yakalayan grup sanılıyor

- **Flash:** `(?#comment)` yorumdur; `regexp_extended` testindeki desen bunu kullanır (`regexp_extended/Test.as:10`) ve regress bunu ayrı işler (`parse.rs:598-608`).
- **Port:** `(?` sonrası `?:`, `?=`, `?!`, `?P`, `?<` dışında bir şey tanınmaz ve normal yakalayan grup açılır (`RegExp.as:148-160`); `#comment` desen metni olur, grup numaraları kayar.

```as3
trace("ab".match(/a(?#x)b/) != null); // Flash: true; port: false
```

## F-08 · Orta · `new RegExp()` source ve toString

- **Flash:** `source == ""`, `toString() == "//"`; `new RegExp(undefined)` de aynı (`reg_exp.rs:26-27`; `regexp_constr/output.txt:1-8, 100-107`).
- **Port:** `undefined` özel olarak `"(?:)"` yapılır (`RegExp.as:34`); `toString()` `"/(?:)/"` olur.

```as3
trace(new RegExp(), new RegExp().source == "");
// Flash: // true ; port: /(?:)/ false
```

## F-09 · Orta · `new RegExp(re, flags)` hata vermeli

- **Flash:** İlk argüman RegExp ise ikinci argüman verilmişse (boş `""` dahil) `TypeError: Error #1100` atılır (`reg_exp.rs:28-31`; `regexp_constr/output.txt:145-148`; `Error1100RegExpFlagsArg` testi).
- **Port:** `RegExp.as:30-32` sessizce yeni bayrakları kullanır (`"i"`) veya eskisini korur (`""`); hata yok.

```as3
try { new RegExp(/a/g, ""); trace("no error"); }
catch (e:Error) { trace(e.errorID); }   // Flash: 1100; port: no error
```

## F-10 · Orta · split limit'i capture parçalarında uygulanıyor

- **Flash:** Limit aşılsa da capture parçaları eklenir; `"aąbbaabbabbabbabbabba".split(/(b(b))/, 5)` 6 parça verir (Ruffle `regexp.rs:329-377`, "Intentional bug to match Flash"; `string_split/output.txt:29`).
- **Port:** `stringSplit` capture döngüsünde de `out.length < limit` kontrolü var (`RegExp.as:665-676`); sonuç 5 parçada kesilir.

```as3
trace("aąbbaabbabbabbabbabba".split(/(b(b))/, 5).length); // Flash: 6; port: 5
```

## F-11 · Orta · `i` katlaması: casefold yerine Flash'ın uppercase'i

- **Flash/Ruffle:** Non-unicode modda `Canonicalize` basit **uppercase**'tir (`unicode.rs:143-148`; tablo `gen-unicode/src/uppercase.rs:7-15`). CaseFolding yalnız unicode modunda kullanılır (`gen-unicode/src/case_folding.rs:8-15`).
- **Port:** CaseFolding tablosu kullanılıyor (`RegExp.as:305-383`, `394-410`). Sonuç: `ı/I`, `İ/i`, `µ/Μ` çiftlerinde ters davranış. `T_RegExp:39` (`ı/I` false) hiç Flash'ta doğrulanmadı; Ruffle'a göre bu satır yanlış olabilir.

```as3
trace("ı".match(/I/i) != null, "İ".match(/i/i) != null);
// Ruffle (uppercase): true false ; port (casefold): false true
```

## F-12 · Orta · Global match eşleşmezse `null` yerine boş dizi

- **Flash:** Global `/g` match'te eşleşme yoksa boş Array döner, `null` değil (`string_match/output.txt:19-20`; `bug_513020` testi "not null" bekliyor ve PASSED).
- **Port:** `all.length == 0 ? null : all` (`RegExp.as:599`).

```as3
trace("aaa".match(/bbb/g)); // Flash: [] (boş satır); port: null
```

## F-13 · Orta · Dinamik RegExp ayırıcı String.split'te metne dönüşüyor

- **Flash/Ruffle:** RegExp nesnesi `String.split`'te regex olarak kullanılır (`string.rs:432-438`).
- **Port:** Yalnız statik tipi RegExp olan argüman motora yönlenir (`emit_expressions.py:777-779`); `*` tipinde RegExp `as3rt.c:4629-4631` üzerinden `any_to_str` ile `"/\d/"` metnine dönüşür.

```as3
var sep:* = /\d/;
trace("a1b".split(sep).join("|")); // Flash: a|b; port: a1b
```

## F-14 · Orta · lastIndex yan etkileri

- **Flash/Ruffle:** `exec`/`test` başarısızken lastIndex korunur (`regexp.rs:402-410`, `135-152`); global `String.match` sonrası eski değer 0 ise lastIndex `1` olur (`string_match/output.txt:45-51`); `String.replace` lastIndex'e dokunmaz (`string_replace/output.txt:15-17`).
- **Port:** Başarısızlıkta/taşmada 0'a çekilir (`RegExp.as:570-574`); match sonunda 0 (`598`); replace sonunda 0 (`631`).

```as3
var r:RegExp = /a/g;
r.lastIndex = 2; r.exec("bbb"); trace(r.lastIndex);   // Flash: 2; port: 0
r = /a/g; "a".match(r); trace(r.lastIndex);           // Flash: 1; port: 0
r = /a/g; r.lastIndex = 1; "aaaa".replace(r, "x"); trace(r.lastIndex); // Flash: 1; port: 0
```

## F-15 · Düşük · `$01` ve boş String deseni + fonksiyon

- **Flash:** Baştaki sıfırlı iki haneli grupta ikinci hane metne eklenir: `<b1>` (`regexp.rs:158-226`; `string_replace/output.txt:33`, ayrıca avmplus testinde `$02-$01` → `two2-one1`). Boş String deseni + fonksiyon replacement'ta fonksiyon çağrılır (`string.rs:328-338`).
- **Port:** `$01` normal iki haneli sayı gibi işlenir, ek hane yok (`RegExp.as:646-651`). Boş desende `as3rt.c:1225-1226` fonksiyonu çağırmadan `"null" + s` döner.

```as3
trace("abc".replace(/(b)/, "<$01>")); // Flash: <b1>; port: <b>
trace("abc".replace("", function(m:String, i:int, s:String):String { return "[" + i + "]"; }));
// Flash: [0]abc; port: nullabc
```

## F-16 · Düşük · Astral karakterler: UTF-16 birimi vs Unicode code point

- **Flash/Ruffle:** regress Rust `char` (Unicode scalar) üzerinde çalışır; UTF-16 indeksleri `regexp.rs` `CachedText` ile eşlenir. `.`, sınıf ve `{n}` bir code point sayar.
- **Port:** `single()` `charCodeAt` ile bir UTF-16 birimi tüketir (`RegExp.as:425-436`); `FOLD` yalnız BMP'dir (`305-360`). Alt/üst surrogate ayrı ayrı eşleşir; Deseret gibi astral harfler katlanmaz.

```as3
trace("😀".match(/^.$/) != null, "😀".match(/^..$/) != null);
// Ruffle: true false ; port: false true
```

## F-17 · Düşük · replace fonksiyonuna eşleşmemiş grup `undefined` gidiyor

- **Flash/Ruffle:** Eşleşmemiş capture fonksiyona `""` olarak verilir (`regexp.rs:228-253`).
- **Port:** `r.slice()` doğrudan geçirilir; eşleşmemiş grup `undefined` olur (`RegExp.as:620-623`).
- Not: Flash test çıktısı bunu ayırt etmiyor (`Array.toString` ikisini de boş yazar); dayanak Ruffle kodudur.

```as3
trace("a".replace(/(a)(b)?/, function(m:String, g1:String, g2:*):String { return String(g2 === undefined); }));
// Ruffle: false ; port: true
```

---

## Zaten Doğru / Test Edilmiş (yeniden denetlenmesin)

| Alan | Durum | Kanıt |
|---|---|---|
| `T_RegExp` ve `T_AuditArgs` | Geçiyor | Önceden derlenmiş `as2c_tests.exe`, 2026-12-08 |
| Literal eşleşme, birleştirme, alternation, yakalayan/yakalamayan gruplar | Doğru | `T_RegExp`; temel matcher `RegExp.as:439-505` |
| Greedy/lazy `* + ? {n} {n,} {n,m}` (normal atomlarda) | Doğru | `matchRepeat` `RegExp.as:507-527` |
| `^ $` + `m`, `\b \B`, `.` + `s` | Doğru | Ruffle `regexp_test/output.txt:13-20`; `RegExp.as:449-460` |
| `\d \D \w \W \s \S` kümeleri (`\s`: tüm Zs + BOM + satır sonları) | Doğru | `T_RegExp:17-18`; regras3 `charclasses.rs` ile aynı |
| `[]`, `[^]`, `[\b]`, `\cA`, `\012`, `\0`, eksik `\x`/`\u` | Doğru | `T_RegExp:9-15,30-35,47-48` |
| `\xHH` (BMP) | Doğru | `T_RegExp:47` (`\x41`); `\uHHHH` aynı yolu kullanır |
| `i` katlaması: test edilen çiftler (ğ/Ğ, ş/Ş, é/É, σ/Σ, ж/Ж, backref) | Doğru | `T_RegExp:33,39-45`; tablo kaynağı F-11'de tartışılıyor |
| Bayrak ayrıştırma: `g i m s x`, tekrar/büyük harf/geçersiz yok sayılır; toString sırası `gimsx` | Doğru | Flash `regexp_constr/output.txt:64-98` |
| `new RegExp()` / `new RegExp(undefined)` source `""`; `new RegExp(null)` → `/null/` | Doğru | Flash `regexp_constr/output.txt:1-8,100-116` |
| `exec` sonucu: sayısal dizi, eşleşmemiş grup `undefined`, `index`/`input` | Doğru | `T_RegExp:25-27`; Ruffle `reg_exp.rs:220-249` |
| Non-global `exec`/`match` lastIndex'e dokunmaz; başarılı global `exec`/`test` lastIndex = eşleşme sonu | Doğru | Flash `regexp_exec`/`regexp_test` çıktıları; `regexp.rs:402-410` |
| `String.search` lastIndex'i korur | Doğru | Flash `string_search/output.txt:5-12` |
| String deseni: match/search → RegExp, replace/split literal; null → `"null"`; replace fonksiyonu `(match, index, string)` alır | Doğru | `T_RegExp:19-24,36-37`; `T_AuditArgs`; Flash `string_replace/output.txt:49` |
| `$$ $& $` $'` ve normal `$n`, `$10` (10 grupla) | Doğru | `T_RegExp:36-37`; Flash `string_replace/output.txt:21-25,41` |
| Global replace'te boş eşleşme ilerlemesi (`"aaa".replace(/(?:)/g,"x")` → `xaxaxax`) | Doğru | Flash `string_replace/output.txt:13-14` |
| RegExp split: normal ayırıcılar, capture'sız limit, boş source → karakterlere bölme | Doğru | Ruffle `esplit_003/output.txt`; `RegExp.as:658-678` |

## Ruffle / ES3 Çelişkisi: Port ES3'e Uyuyor (yeniden açılmasın)

| Konu | Neden port doğru |
|---|---|
| Global match'te boş eşleşmeler | ES3 algoritması boş eşleşmeyi ekleyip lastIndex'i 1 artırır (avmplus `ematch_001/Test.as` yorumu); Ruffle `regexp.rs` erken `break` ediyor. Port `RegExp.as:592-597` ES3 gibi ilerliyor. |
| Zero-width `split` (`"aął".split(/(?:)/)`, `"ab".split(/a*/)`) | ES3 `SplitMatch` q'yu ilerletir; Ruffle `regexp.rs:329-377` ilk boş eşleşmede durur. Flash test çıktıları (virgülle birleşik) iki davranışı ayırt etmiyor; port ES3 algoritmasına uyuyor. |
| `"".split(/.*/)` | ES3 referans algoritması boş dizi döner (`s == 0` ve match varsa `A` boş); Ruffle `[""]` verir. Port `RegExp.as:661-662` ES3 gibi boş dizi verir. |
| `[^]]` | PCRE/C++ tarafı ilk `]`'i sınıf üyesi sayabilir; ES5/regress sınıfı kapatır ve `]` literal olur. Port regress ile aynı. Flash'ta ayrıca doğrulanmalı. |

## Düşük Güven Notları

- **`\x` eksik hane:** regress `\x1` deseninde takip eden `1`'i tüketir (`parse.rs:1406-1416`, muhtemelen regress hatası); port `x` identity + `1` bırakır (`RegExp.as:219-234`). Flash'ta hangisinin doğru olduğu bilinmiyor.
- **`\u{...}`:** regress destekler (`parse.rs:1603-1634`), port desteklemez. Flash AS3'ün bunu desteklediğine dair kanıt yok.
- **Split'te eşleşmemiş capture:** Ruffle `Option::as_ref` ile atlar (`regexp.rs:355-359`), port `undefined` ekler (`RegExp.as:670-671`); Flash çıktısı yok.
- **`RegExp("a")` (new olmadan):** Flash'ta çağrılabilir (Ruffle `reg_exp.rs:67-80`; `string_replace/Test.as:72`). Portun `RegExp.as` sınıfında call handler yok.
