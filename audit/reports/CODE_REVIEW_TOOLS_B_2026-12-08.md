# Kod İncelemesi B: tools/as2c (as2c, parse, model, names, texts, players, flash_api)

**Tarih:** 2026-12-08 · **Kapsam:** `tools/as2c/as2c.py`, `tools/as2c/parse.py`, `tools/as2c/model.py`,
`tools/as2c/names.py`, `tools/as2c/texts.py`, `tools/as2c/players.py`, `tools/as2c/flash_api.py`

**Önem:** Yüksek = yapıyı/veriyi bozar · Orta = makul bir yapılandırmada yanlış davranış · Düşük = uç durum,
sağlamlık veya yanıltıcı belge.

**Not:** Hiçbir kod dosyası değiştirilmedi. Şüpheli noktalar dosya oluşturmadan `python -c` ile bellekte
denendi (doğrulananlar aşağıda "doğrulandı" ile işaretli). Toplam 28 bulgu: 6 Orta, 22 Düşük; Yüksek yok.

---

## tools/as2c/parse.py

### [Orta] parse.py:578-679 – `with` deyimi hiç ayrıştırılmıyor
`KEYWORDS` (`parse.py:32`) `with` içeriyor, ama `statement()` içinde bir dalı yok. `with (o) { x = 1; }`
ifadesi `unexpected 'with' in an expression` ile ParseError veriyor (doğrulandı). `with` AS3'te geçerli bir
deyim olduğu için böyle bir dosya bütünüyle çevrilemez.
**Düzeltme:**
```python
if v == "with":
    self.p += 1
    self.expect("(")
    obj = self.expression()
    self.expect(")")
    return Node("With", line, object=obj, body=self.statement())
```
(`emit` tarafına da bir `With` karşılığı eklenmeli.)

### [Orta] parse.py:218-229 (+ 317-318) – include edilen metnin satır numaraları ve yorumları kayıp
`with_includes` included dosyanın token'larını olduğu gibi ekliyor; token'lar o dosyanın 1'den başlayan satır
numaralarını taşıyor. `tests/cases/package2/TestInclude.as` ile doğrulandı: dış dosyada 23. ve 29. satırlarda
include edilen iki `const` da `line=16` görünüyor. Ayrıca `inner, comments = tokenize(src)` ile dönen yorumlar
atılıyor; `f.comments` yalnızca dış dosyanınki (doğrulandı). Sonuç: gen_report/istisna satırları yanlış yeri
gösterir, included dosyaların yorumları C çıktısına gitmez. `inner[0].nl = True` zorlaması da include bir
ifadenin ortasındaysa (`return include "x"`) ASI anlamını değiştirebilir.
**Düzeltme:** token'lara dosya/satır başlangıcı ekleyip included satırları dış dosyaya göre kaydır; yorumları
`self.comments`'e taşı; `nl`'i bağlama bırak.

### [Orta] parse.py:168 – Tokenizer hatası dosya adını taşımıyor
`tokenize` `ParseError("line %d: unexpected character ...")` atıyor; `Parser.fail`'in aksine dosya adı yok
(include edilen dosyada da yok). `as2c.error_stem` bu metinden `line N` kökünü çıkarıyor (`as2c.py:239, 259`);
`--roots` modunda hata hiçbir sınıfa bağlanamıyor, `w.errors`'dan çıkarılıp `not_linked`'e taşınıyor ve
`--strict` geçebiliyor. Yani bozuk bir dosya sessizce eksik C üretebiliyor.
**Düzeltme:** `def tokenize(src, filename="?")` ve `raise ParseError("%s: line %d: unexpected character %r" % (filename, line, src[i]))`;
`Parser.__init__` kendi adını, `with_includes` included dosyanın yolunu geçirsin.

### [Düşük] parse.py:122-124 – Blok yorumundaki satır sonu `nl`'i ayarlamıyor
`/* ... \n ... */` sonrasındaki token `nl=False` kalıyor; `return /*\n*/ 1;` ifadesi `return 1` olarak
ayrıştırılıyor (doğrulandı). AS3/ECMAScript, satır sonu içeren yorumu satır sonu saydığı için `return` değersiz
olmalıydı. (AS3'ün bu ECMA notunu izlediği varsayımıyla; tam emin değilim.)
**Düzeltme:**
```python
elif k in ("lc", "bc"):
    comments.append((line, text, nl))
    if "\n" in text:
        nl = True
    line += text.count("\n")
```

### [Düşük] parse.py:332-336 ve 434-445 – `use` işlemesi: NAMESPACES kirleniyor, eksik `;` kodu yutuyor
`skip_namespace_decl` `namespace ns = "uri";` için yazılmış, ama `use namespace foo;` için de çağrılıyor
(`parse.py:345-346, 469-470`). `toks[1]` "namespace" olduğu için `NAMESPACES["namespace"] = ""` kaydediliyor,
gerçek `foo` kaydedilmiyor (doğrulandı). Ayrıca `use` dalı `;` görene kadar ilerliyor: noktalı virgül
eksikse sonraki deyimler atlanıyor, dosya sonundaysa `self.tok` IndexError veriyor (yakalanmıyor).
**Düzeltme:** `use` için ayrı bir "satır sonuna/`;`ye kadar atla" kullan; döngüye `self.tok.t != "eof"` ve
`not self.tok.nl` koşullarını ekle, EOF'ta `self.fail`.

### [Düşük] parse.py:1001-1002 – XML metin boşlukları korunmuyor
`Tok.ws` yalnızca bir mantık değeri olduğundan çoklu boşluk tek boşluğa iniyor, etiketler arasındaki boşluk
metin düğümleri tamamen düşüyor (doğrulandı): `<a>Hello  world</a>` → `<a>Hello world</a>`,
`<a> <b/> </a>` → `<a><b/></a>`. Yorum "text between tags keeps its spaces" diyor ama yalnız kelime arası tek
boşluk için doğru. XML içeriği veri olduğu için bu sessiz bir anlam değişikliği.
**Düzeltme:** Token'a gerçek boşluk metnini sakla (veya kaynak aralıklarından kes); en azından yorumu ve
docstring'i gerçek davranışa göre düzelt.

### [Düşük] parse.py:377-389 – Metadata argümanları kayboluyor
Konumsal argümanlarda `args.setdefault("", ...)` ikinci ve sonraki konumsal değerleri sessizce atıyor;
`= -1` gibi bir değerde `"-"` kaydedilip `"1"` ayrı bir konumsal argüman oluyor.
**Düzeltme:** Konumsalları listeye al; `=` sonrası işaret + tek tokenden oluşan değeri birlikte oku.

---

## tools/as2c/model.py

### [Orta] model.py:282-289, 327-333, 335-350 – Private alt sınıf üyesi override sayılıyor
`Base.f` public, `Child extends Base`, `Child.f` private olsun. Bellekte doğrulandı:
`root_owner("Child","f")` → `Base`, `overridden_below("Base","f")` → `True`,
`find_instance("Child","f")` → private `Child.f`. `emit_classes.gvt_init` bu yüzden Base'in sanal slotunu
`Child_f` ile doldurur; `Base` tipli bir çağrı `V_f(base)` üzerinden Child'ın private metoduna gider. AS3'te
private üye `private$Child` ad alanındadır ve Base.f'i override etmez; imzalar farklıysa C düzeyinde UB bile
olur. Mevcut `T_PrivateMethod` testi ters yönü (base private) kapsıyor, bunu yakalamıyor.
**Düzeltme:** `gvt_init` private üyeyi slota koymasın (`m.access == "'p'" and m.owner.name != root` → atla);
`overridden_below` alt sınıf üyesi için `access != "'p'"` istesin. Tam çözüm çağrı bağlamını (sınıf içi/dışı)
bilmeyi gerektirdiği için bunlar zorunlu ama yeterli olmayabilir.

### [Düşük] model.py:73-78 ve 411-433 – C alan bildirimleri dar ayrıştırılıyor
`field_names` yalnızca son `[...]` ekini atıyor: `Number matrices[GPU_MATRICES][20];` hiç alan olmuyor
(doğrulandı: `cfields["GpuList"]`'de `matrices` yok), tek boyutlu diziler skaler tipe iniyor
(`float tint[4]` → `float`, `NativeTextLine lines[N]` → `NativeTextLine`). Fonksiyon işaretçisi alanları
(`As3Class.construct`, `StereoDepth.values`) ve `unsigned long` gibi çok kelimeli tipler de
`FIELD_RE`/`NAME_RE`'ye takılıp düşüyor. Bu alanlara AS3'ten erişen kod yanlış C tipiyle üretilir;
`count_field` sayacı bulamaz. Aynı dar bakış `ctypedefs` taramasında da var: `typedef struct { ... union { ... } u; } Name;`
deseni `u`'yu typedef sanabilir (bugünkü başlıklarda tetiklenmiyor).
**Düzeltme:** Tüm `[...]` boyutlarını ayır, fonksiyon işaretçisi alanlarını `\(\*\s*(\w+)\s*\)` ile ada göre
kaydet, çok kelimeli tiplerde adı son belirteç olarak al.

### [Düşük / latent] model.py:99-112 ve 469-477 – İsimsiz parametre ve Number/Point dizisi sayacı
`parse_param("int")` → `("", "int")`, `parse_param("struct Foo")` → `("struct", "Foo")`: isimsiz C
parametresinde tip boş, ad tip sözcüğü oluyor. Bugünkü başlıklarda isimsiz parametre yok (kontrol edildi),
ama yeni bir başlıkta yanlış C imzası/argüman tipi üretir. `count_field` ayrıca `Number *` / `Point *`
dizilerini (`C_ARRAYS`'te var) reddediyor; böyle bir alanın yanındaki sayı bulunamaz.
**Düzeltme (parse_param):**
```python
if not m:
    return (norm_ctype(p), "")
typ, name = m.group(1).strip(), m.group(2)
if not typ or typ in ("struct", "union", "enum", "const", "unsigned", "signed", "long", "short"):
    return (norm_ctype(p), "")
return (norm_ctype(typ), name)
```
`count_field`'da tip ölçütü olarak `C_ARRAYS` kullanılmalı.

### [Düşük] model.py:176 – `decompiled` sezgisi ham metne bakıyor
`\bparam\d+\b` yorumda veya string içinde geçen zararsız bir adı (ör. `param1`) da FFDec çıktısı sayar.
`emit.ffdec_flag_ternary` yalnızca "decompiled" dosyalarda bir atama üçlüsünü baytkod anlamıyla yeniden
yorumladığı için el yazımı bir dosyada semantiği sessizce değiştirebilir (yalnızca o şekil de varsa).
**Düzeltme:** Yorumları/string'leri temizledikten sonra ara veya `_loc\d+_` / `param\d+` adlarını tam ad
olarak eşle (`(?<![\w$])param\d+(?![\w$])`).

### [Düşük] model.py:149 – Yanlış yorum
`self.files` için "`(File node, path)` of game sources" yazıyor; kod `File` düğümlerini tek başına ekliyor
ve `--library` ile `tools/as2c/lib` dosyalarını da içeriyor.
**Düzeltme:** `self.files = []  # the File nodes kept in the output (game, --library, tools/as2c/lib)`.

### [Düşük] model.py:319-325 – `all_subclasses` döngüye karşı korumasız
`chain` 50 derinlik sınırıyla döngüyü kesiyor, `all_subclasses` ise ziyaret kümesi tutmuyor. Bozuk bir
kaynakta `A extends B`, `B extends A` sonsuz döngü yapar (geçersiz AS3, ama decompile çıktısı olabilir).
**Düzeltme:** `seen` kümesi ekle.

---

## tools/as2c/names.py

### [Orta] names.py:65, 119-120, 281-282 – Aynı adlı paket fonksiyonları yanlış çözülüyor
`package_functions`, `packages` sözlüğünü yalnızca fonksiyon adıyla anahtarlıyor; aynı ad iki pakette
tanımlıysa sonuncusu kalıyor. Bu yüzden `a.foo()` çağrısı yeniden yazılmıyor; ardından `collapse` baş kısmı
bir paket olduğu için `a.foo`'yu çıplak `foo` adına indiriyor (doğrulandı: sonuç `Name('foo')`). Bu ad bir
sınıf anahtarı olmadığı için emit onu çözemez: doğru fonksiyon yerine ReferenceError.
**Düzeltme:** Paketi `(paket, ad)` çiftiyle izle ve her nitelikli kullanımı doğru sentetik sınıfa yaz; ya da
`collapse`'ta ad başka bir paketin bilinen üyesiyse niteliği hiç indirme.

### [Düşük] names.py:354-355 – Ölü döngü
`package_functions` her dosyada `f.functions = []` yaptığı için `for fn in f.functions: walk(fn)` her zaman
boş. **Düzeltme:** Kaldır (veya `f.functions`'ı temizlemeyi bırak).

### [Düşük] names.py:67-74; model.py:182-189 – Sınıfsız dosyadaki script kodu sessizce kayboluyor
`parse.py:363-364` paket dışındaki üst düzey deyimleri `f.script`'e koyuyor. `package_functions` script'i
yalnızca `if script and f.classes:` olduğunda bir sınıfa bağlıyor; dosyada class/var/function yoksa script
boş kalıyor. `register_sources` yalnızca `f.classes`'ı kaydediyor ve `f.script` başka hiçbir yerde okunmuyor
(grep): sınıfsız bir script dosyasının kodu sessizce atılıyor, `--strict` de görmüyor.
**Düzeltme:** Script'i paket düzeyinde sentetik bir sınıfa (ör. `pkgscript_<dosya>`) bağla; sınıfsız ve
desteklenmiyorsa açık hata ver.

---

## tools/as2c/texts.py

### [Orta] texts.py:124-126 – `apply` yalnızca sınıfları tarıyor
as2c `texts.apply`'i `names.package_functions` çalışmadan önce çağırıyor; o anda paket düzeyindeki
`f.vars`, `f.functions` ve `f.script` ayrı listelerde. `apply` yalnızca `f.classes` üzerinde yürüdüğü için
buradaki metinler değişmiyor, "NOWHERE" olarak dönüyor ve as2c `sys.exit` ile duruyor. Geçerli bir oyun
kaynağı çevrilemez.
**Düzeltme:** `f.vars`, `f.functions` ve `f.script` üzerinde de yürü (sınıf bağlamı yoksa `cls=None`
geçir, yalnızca genel "was" girişleri eşleşsin):
```python
for f in files:
    for c in f.classes:
        walk(c, c.name, f)
    for x in list(getattr(f, "vars", ())) + list(getattr(f, "functions", ())) + list(getattr(f, "script", ())):
        walk(x, None, f)
```

### [Düşük] texts.py:97-101 – Genel giriş, sınıfa özel girişi gölgeliyor
Aynı "was" için genel (`"in"` yok) ve sınıfa özel iki giriş yüklenebiliyor; `entry()` listede ilkini
döndürdüğü için sınıfa özel giriş hiç kullanılmıyor, `apply` onu "NOWHERE" sayıyor ve as2c duruyor
(doğrulandı). **Düzeltme:** Önce `cls` eşleşen özel girişleri dene, sonra genel:
```python
def entry(text, cls):
    cand = by_text.get(text, ())
    for e in cand:
        if e["in"] is not None and cls in e["in"]:
            return e
    for e in cand:
        if e["in"] is None:
            return e
    return None
```

### [Düşük] texts.py:5-8 ile 103-116 çelişiyor
Docstring "yalnızca TAM metin değişir, daha uzun metnin parçası asla" diyor; ama `"A" + "B"` gibi tamamen
literal bir birleşimde tabloda yalnızca "A" varsa `walk` alt düğüme inip parçayı değiştiriyor
(doğrulandı: `"A"+"B"` → `"X"+"B"`). Davranış isteniyorsa docstring yanlış; istenmiyorsa kod yanlış.
**Düzeltme (docstring'e göre):** `literal_text(x)` dolu ama eşleşme yoksa `Binary`'nin çocuklarına inme.

### [Düşük] texts.py:38 ve 66 – Bozuk JSON şekli TypeError veriyor
`{"code": null}` → `enumerate(None)`, `{"screen": null}` → aynı; `TextTableError` beklenirken yakalanmayan
TypeError. **Düzeltme:** `code = data.get("code") or []` ve `isinstance(code, list)` kontrolü.

---

## tools/as2c/as2c.py

### [Düşük] as2c.py:251-261 – `--only` yolu `--roots` ile tutarsız
- `keep_linked`'in döndürdüğü `not_linked` rapora eklenmiyor.
- `w.errors` `--roots` dalındaki gibi filtrelenmiyor; ilgisiz bir dosyanın parse hatası yüzünden
  `--strict` başarısız oluyor.
- `known` motor/yerleşik sınıfları da içeriyor; kaynakta karşılığı olmayan bir ad (`--only Sprite`) kabul edilir, hiçbir dosya bağlanmaz ve boş çıktı üretilir (hata yok).
**Düzeltme:** `--roots` dalındaki hata filtrelemesini ve `not_linked` birleştirmesini uygula;
`known = {ci.name for ci in w.classes.values() if not ci.engine and not ci.builtin}`.

### [Düşük] as2c.py:235-241 – `--roots` adları doğrulanmıyor
Yanlış yazılmış bir kök adında her şey "not linked" olur, çıktı neredeyse boş kalır ve as2c 0 ile çıkar
(`--only` ise bilinmeyen adda hata veriyor). port.py kökleri çoğunlukla otomatik üretse de belge sınıfı
port.json'dan gelebiliyor. **Düzeltme:** `keep_linked`'in anahtar kümesine göre doğrula; hiçbiri yoksa
`sys.exit`.

### [Düşük] as2c.py:186-188 – `--config NAME=` "true" oluyor
`partition` sonrası boş değer "true" yapılıyor; `NAME=` (boş metin) ile `NAME` (değer yok) ayırt edilemiyor.
`emit_config` boş metni false blok ve `""` ifadesi olarak yorumlardı.
**Düzeltme:**
```python
k, eq, val = kv.partition("=")
w.config[k] = val if eq else "true"
```

### [Düşük] as2c.py:201-217 ve 219 – Verilen yollar doğrulanmıyor
`--src` yoksa `rglob` boş döner; as2c sessizce boş bir port üretip 0 ile çıkar (`--library` için benzer
durum açıkça hata veriyor). `--texts` verilen dosya yoksa `texts.load` OSError'ı yutup `[]` döndürür; metin
değişiklikleri sessizce uygulanmaz.
**Düzeltme:** `if not src.is_dir(): sys.exit(...)`; `if a.texts and not pathlib.Path(a.texts).is_file(): sys.exit(...)`
(veya `texts.load`'a zorunluluk bayrağı). `--skip` desenleri de ham regex: geçersiz desen `re.error` ile
çöker; kütüphane yolundan üretilen desen (`as2c.py:207`) `re.escape` edilmiyor.

### [Düşük] as2c.py:128-132 – Hesaplanan lookup satırı yanlış
`_CODE_ONLY` blok yorumunu tek bir boşlukla değiştirdiği için yorumun içindeki satır sonları kayboluyor;
`m.start()` yanlış satıra düşüyor. Gerçek örnek: `FlxPreloader.as:154` için rapor `:126` diyor (doğrulandı).
**Düzeltme:** Yorumu satır sonlarını koruyarak değiştir (uzunluk da korunur):
```python
code = _CODE_ONLY.sub(lambda m: m.group(1) or re.sub(r"[^\n]", " ", m.group(0)), text)
```

---

## tools/as2c/flash_api.py

### [Düşük] flash_api.py:20-22 – Yanlış JSON şekli yakalanmıyor
`json.loads(...)["classes"]` geçerli ama sözlük olmayan JSON'da (`[]`, `"x"`, `{"classes": []}`)
TypeError/AttributeError üretir; `except` yalnızca OSError/ValueError/KeyError yakalıyor. `emit.missing_api`
`reg.get(...)` çağırdığı için çöker.
**Düzeltme:**
```python
try:
    data = json.loads(_PATH.read_text(encoding="utf-8"))
    _registry = data["classes"] if isinstance(data, dict) and isinstance(data.get("classes"), dict) else None
except (OSError, ValueError, TypeError):
    _registry = None
```

---

## tools/as2c/players.py

### [Düşük / latent] players.py:52-57 – Erişimci/static ayrımı ve tekrar enjeksiyon yok
`members` sözlüğü aynı adlı get/set çiftini tek üyeye indiriyor; `fn.kind != "Function"` kontrolü
accessor'ları geçiriyor (onların da kind'ı "Function"). `playBytes` bir setter ise hazır şarkı kodu setter'ın
içine eklenir; `use_prepared` iki kez çağrılırsa kod iki kez eklenir.
**Düzeltme:** `fn.accessor is None and "static" not in fn.mods` kontrolü ve gövdede enjeksiyon işareti arama.
(PLAYERS tablosundaki ModPlayer için bugün tetiklenmiyor.)

---

## Belge ve yorum kayması

### [Düşük] as2c.py:1-13, 80-86; parse.py:302 – Belge ve yorumlar kodla uyuşmuyor
- `as2c.py` modül docstring'i yalnızca eski seçenekleri listeliyor; `--roots`, `--texts`, `--config`,
  `--trace`, `--strict`, `--allow-todo` yok.
- `as2c.py:80-86` yorumları FFDec adlarını `0A_png$...` / `1_png$..._497...` diye anıyor; `section_name`
  (`parse.py:66-72`) baştaki rakam için `_` ekliyor: `_0A_png$...`, `_1_png$..._497...`.
- `parse.py:302` `parse_file` docstring'i `File`'ın yalnızca bir kısmını sayıyor; `vars`, `script`,
  `filename`, `comments`, `included` alanları eksik.
**Düzeltme:** Metinleri güncelle (davranış değil, belge).

---

## Kapsam (incelenen dosyalar)

| Dosya | Satır | SHA-256 (2026-12-08) |
|---|---|---|
| tools/as2c/as2c.py | 390 | `4db6a91aad26732f6d4494703b9eead52bb08dd5b307710b25e16d539ebb4b75` |
| tools/as2c/parse.py | 1063 | `c401aff822c592e909743a99067e5334966eef784a2e2e0c22493375baaa4738` |
| tools/as2c/model.py | 534 | `4ec30d4a60d2b328665778eaec5aa15fd4f19ced90bb1fd2158210faa05d4df7` |
| tools/as2c/names.py | 355 | `9f624fd98a5028bab81658a4efc8b0618b8ff2444a2c065e65f4c40087f52346` |
| tools/as2c/texts.py | 137 | `ab9bce669df5fc75e804ce0a88cdab52cd421d96dd75a88c93c315931d364d82` |
| tools/as2c/players.py | 60 | `e18458cae61189b3d36f66a8d976c3d106861093d4b2e4a4695538d9792e07f3` |
| tools/as2c/flash_api.py | 23 | `fa8a8ec7e713e7700453a58823549129c97e7caae8de71e3db46a8ebca6a5996` |

Yedi dosyanın tamamı satır satır okundu; hiçbir kod dosyası değiştirilmedi. Kapsam dışındaki dosyalar
(emit*, reflect, port.py, başlıklar, testler) yalnızca bağlam için okundu.
