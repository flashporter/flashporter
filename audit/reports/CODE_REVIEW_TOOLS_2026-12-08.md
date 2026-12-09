# FlashPorter – çevirici ve derleme araçları incelemesi (2026-12-08)

**Kapsam:** `tools/*.py` (10 dosya) ve `tools/as2c/*.py` (18 dosya). Testler, `tools/as2c/lib/` AS3 kütüphanesi ve diğer alt araçlar kapsam dışı.
**Yöntem:** Her dosya baştan sona okundu. Ek olarak yalnız-okunur deneyler yapıldı (hiçbir çıktı dosyası yazılmadı): 23 oyunun tüm `.as` kaynakları bellekte ayrıştırıldı, 23 oyunun tüm sınıfları bellekte C'ye çevrildi, şüpheli kalıplar küçük örneklerle denendi.
**Not:** İnceleme sırasında çalışma ağacı başka bir oturum tarafından değiştirildi (ör. `emit_config.py` bu sırada `Emitter`'a bağlandı). Satır numaraları inceleme anındaki hâle göredir; bulguların çoğu mantık düzeyinde olduğundan kaymalardan etkilenmez.

## Özet

| Önem | Sayı |
| --- | ---: |
| Yüksek | 1 |
| Orta | 11 |
| Düşük | 17 |

23 oyunun yaklaşık 7000 sınıfı bellekte hatasız çevrildi; aşağıdaki bulgular çoğunlukla bu oyunların henüz tetiklemediği yollar.

---

## Yüksek

### Y1 – `else if` koşulunun ürettiği yan etkiler kayboluyor
`tools/as2c/emit_stmt.py:188` (`s_If`)

`self.pre` boş değilse kod `self.stmt(other, ...)` çağırıyor; `stmt` girişte `self.pre = []` yapıyor. Koşul ikinci kez çevrildiğinde `expr` memo'dan döndüğü için `pre` satırları yeniden üretilmiyor.

**Neden önemli:** E4X filtresi gibi `pre` üreten bir koşulda geçici değişken atanmadan kullanılıyor. Gerçek örnek çıktısı:

```c
As3List *_t4;
...
} else {
    if ((int32_t)AS3_NN(As3List *, _t4)->length > 0) {   /* _t4 hiç atanmadı */
```

Bu C derlenir ama çalışma anında çöp işaretçi okur. Geçerli AS3'ü sessizce yanlış koda çeviren tek bulgu.

**Düzeltme (öneri):** yeniden çevirme; hesaplanmış `c` ve `pre`'yi kullan:
```python
if self.pre:
    out.append(ind + "} else {")
    out += [ind + "\t" + p for p in self.pre]
    out.append(ind + "\tif (%s) {" % c)
    self.scopes.append({})
    out += self.block_lines(other.then, ind + "\t\t")
    self.scopes.pop()
    out.append(ind + "\t}")
    if other.other is not None:
        out += self.stmt(other.other, ind)
    break
```

---

## Orta

### O1 – Çok satırlı blok yorumdan sonra `nl` işaretlenmiyor
`tools/as2c/parse.py:122-124`

`lc`/`bc` yorumlarında `line` güncelleniyor ama `nl` yalnızca gerçek `\n` token'ında True oluyor. Yorum satır sonu içeriyorsa sonraki token "yeni satırda" sayılmıyor.

**Neden önemli:** Noktalı virgülsüz geçerli AS3 ayrıştırılamıyor. Doğrulandı:
`var x = 1 /* a\nb */ var y = 2;` → `ParseError: expected ';', found 'var'`.

**Düzeltme:**
```python
elif k in ("lc", "bc"):
    comments.append((line, text, nl))
    nl = nl or "\n" in text
    line += text.count("\n")
```

### O2 – `public::setStyle` gibi anahtar sözcüklü namespace adları ayrıştırılamıyor
`tools/as2c/parse.py:880` (`primary`)

`ns::name` yalnızca `t.t == "id"` iken ele alınıyor. AS3'te `public::`, `private::`, `internal::`, `protected::` de geçerlidir.

**Neden önemli:** LevelUp kaynaklarında gerçek hata: `mx/styles/CSSStyleDeclaration.as:169: public::setStyle(param1,undefined);` → `unexpected 'public' in an expression`. `--strict` bu dosya yüzünden oyunun üretimini durdurur.

**Düzeltme:** ilgili dalı `if t.t in ("id", "kw"):` yapıp `CONFIG` özel durumunu `t.v == "CONFIG"` ile korumak (veya `call_member`'da `::` işlemini genel bir `expr::name` kuralına bağlamak).

### O3 – Argümansız `String()`, `Number()`, `int()` ... çöküyor
`tools/as2c/emit_calls.py:290-328` (`global_call`)

`int`, `uint`, `Number`, `String`, `Boolean`, `parseInt`, `parseFloat`, `isNaN`, `isFinite`, `XML` dalları koşulsuz `args[0]` okuyor. AS3'te `String()` („"), `Number()` (0), `Boolean()` (false), `int()` (0), `XML()` (boş XML) geçerli.

**Neden önemli:** Geçerli çağrı sınıfı çevirici çökertiyor (`IndexError`), `--strict` ile üretim durur. Doğrulandı: `return String();` → `IndexError: list index out of range`.

**Düzeltme (String örneği):**
```python
if name == "String":
    if not args:
        return E('""', "String")
    ...
```
`int`/`uint`/`Number` için `E("0", ...)`, `Boolean` için `E("false", ...)`, `XML` için boş XML üretilmeli.

### O4 – Statik metotta `this` → tanımsız `self`
`tools/as2c/emit_expressions.py:72-75` (`x_This`)

`x_This` her zaman `self` üretiyor; `fn_signature` statik metotlara `self` parametresi koymuyor.

**Neden önemli:** `static function f():void { trace(this); }` çıktısı `void Main_f(void) { ... as3_obj_str(self) ... }` – C derlenmez. Doğrulandı.

**Düzeltme:** statik bağlamda sınıf nesnesini ver, ör. `return E("&%s_class" % self.cls.name, "Class", "const void *", kind="class")`.

### O5 – Yerleşik `Array` ebeveynine `super(args)` atılıyor
`tools/as2c/emit_expressions.py:809-815` (`x_Call_inner`, super)

`parent == "Array"` (builtin) dalı `(void)0` döndürüyor: ne argümanlar değerlendiriliyor ne de `Array(n)` uzunluğu kuruluyor. Doğrulandı: `class MyArr extends Array { function MyArr(n:int) { super(n); } }` → `/* super() */ (void)0;`, `new MyArr(5).length` 0 olur.

**Neden önemli:** `Array` (ve benzeri yerleşik) alt sınıflarında sessiz yanlış davranış; argümanların yan etkileri de kayboluyor.

**Düzeltme:** en azından argümanları değerlendir ve `As3List` başlangıcını yap (ör. `As3List_init((As3List *)self, ...)` benzeri bir yardımcı); yalnızca gerçekten anlamsız `super()` için `(void)0` kullan.

### O6 – `replay --azahar` AttributeError ile çöküyor
`tools/plays.py:145` + `tools/port.py:1500`

`run_azahar` bir `argparse.Namespace` kuruyor ama içinde `cxi` yok; `cmd_azahar` `if a.cxi:` okuyor.

**Neden önemli:** Docstring'de belgelenen komut (`python tools/plays.py --game ../snailiad replay 12 --azahar`) her zaman çöker.

**Düzeltme:** `argparse.Namespace(..., cxi=False)`.

### O7 – `3ds.document.color` sayı/önek durumları yanlış
`tools/port.py:706`

`int(str(d.get("color", "000000")), 16)`: sayısal renk (`16777215`) onaltılık sanılıyor (`0x16777215`); `"#FFFFFF"` ise `ValueError` veriyor. Oysa `game_schema.py` bu alan için sayı veya string kabul ediyor.

**Neden önemli:** Yanlış renk sessizce kabul edilir; `#RRGGBB` biçimi çeviriciyi çökertir.

**Düzeltme:**
```python
c = d.get("color", "000000")
c = int(c) if isinstance(c, (int, float)) and not isinstance(c, bool) else int(str(c).lstrip("#").replace("0x", ""), 16)
doc = (d["class"], int(d["width"]), int(d["height"]), c, float(d.get("frameRate", 30)))
```
`swf_document` (satır ~531) de ondalık yazılmış `backgroundColor`'ı onaltılık okur; aynı normalizasyon orada da gerekir.

### O8 – Bozuk `port.json` daha `doctor` çalışmadan çöküyor
`tools/port.py:49` (ve 69)

Modül yüklenirken `json.loads` korumasız; `set_game` de aynı şekilde. `doctor`'ın satır 163-165'teki nazik "port.json is JSON" denetimi bu yüzden hiçbir zaman çalışamıyor.

**Neden önemli:** Kullanıcı `FAILED: ...` yerine Python traceback'i görüyor.

**Düzeltme:** modül düzeyinde `try: CFG = json.loads(...) except ValueError: CFG = {}` ve `set_game`'de hatayı `fail()` ile bildir; `doctor` ayrıştırma hatasını yine kendisi göstersin.

### O9 – `_params` adlandırılmış parametreleri kaybediyor
`tools/port_layers.py:27-32`

Son sözcük regex'i `]` veya `)` ile biten adlandırılmış parametrelerde eşleşmiyor; isimsiz `int` parametresinde ise tip adını parametre adı sanıyor. Doğrulandı:
`void f(int a[4]) -> ['a0']`, `void f(void (*cb)(int)) -> ['a0']`, `void f(int) -> ['int']`, `void f(unsigned int) -> ['int']`.

**Neden önemli:** Üretilen sarmalayıcı `f__base(a0)` / `f__base(int)` yazar – C derlenmez. Docstring „adsız olan aN alır" diyor; uygulama bunu yalnızca işaretçilerde yapıyor.

**Düzeltme:** dizi/fonksiyon işaretçisi soneklerini ayıklayıp adı öyle ara; kalan tek sözcük bir C tipi/anahtar sözcüğü ise adı `aN` yap (ör. `C_KEYWORDS` benzeri bir küme).

### O10 – Aynı üretilmiş dosyaya iki layer: biri sessizce kayboluyor
`tools/port_layers.py:79-81`

`path = d / layer["file"]` her layer'da aynı dosyanın üzerine yazıyor ve `out[Path(...).stem] = path` aynı anahtarı tekrar kullanıyor. `merge` de `files.setdefault(stem, {})["engine"] = path` ile sonuncuyu tutuyor.

**Neden önemli:** `port.json "layers"` aynı `file` için iki `function` adlandırırsa ilk fonksiyonun stereo/derinlik sarmalayıcısı hiç üretilmez; hata da verilmez. Şu anki oyunlarda yinelenen dosya yok, latent.

**Düzeltme:** dosya başına biriktir (aynı `path` için gövdeleri topla) veya anahtarı `stem + "_" + fn` yap.

### O11 – `config` şemada yok; hooks yazım hataları sessiz
`tools/game_schema.py:7-8` (ayrıca 38-47)

`_TOP` kümesinde `config` yok, oysa `tools/port.py:681` `CFG["config"]`'i okuyor ve as2c `--config` bunu kullanıyor. Ayrıca `hooks` altındaki her ad `{class, member}` olarak kabul ediliyor: `state/camera/mouse/stageWidth/score` dışında bir ad (ör. `camra`) hiçbir uyarı vermeden yok sayılıyor. `3ds` ve `translated` içindeki bilinmeyen anahtarlar da denetlenmiyor.

**Neden önemli:** Modülün amacı yazım hatalarını yakalamak; şu an hem yanlış pozitif (`config` uyarısı) hem de sessiz yanlış negatif (hooks yazım hatası → varsayılan davranış) var.

**Düzeltme:** `_TOP`'a `"config"` ekle; hooks anahtarlarını bilinen küme ile denetle; iç sözlüklerde bilinmeyen anahtarı uyarı olarak bildir.

---

## Düşük

### D1 – Yanıltıcı hata mesajı: `romfs/` ama klasör `assets/`
`tools/port.py:1372` – `set_translated()` sonrası `ROMFS = ROOT/"assets"`; mesaj „romfs/ is missing" diyor.

### D2 – Eksik/yanlış komut listesi
`tools/port.py:1632` – oyunun kendi `engine/` kopyasında izin verilenler arasında `doctor`, `azahar` ve `debug` de var; mesaj bunları saymıyor. Modül docstring'inde (1-27) `publish` komutu hiç geçmiyor ve „Everything is written in ..." ifadesi `icon` (home/3ds/icon.png), `sync` (engine/, README, BUILD.cmd) ve `publish` için yanlış.

### D3 – TODO sayısı yanlış hesaplanıyor
`tools/api_report.py:80` – `todo_count` gen_report'taki `[N] sebep` grup başlıklarını sayıyor, `AS2C_TODO` yerlerini değil (bir grupta 12 yer varsa sonuç 1). Satır 63'te ayrıştırılan gerçek sayı kullanılmıyor. `parse_report` docstring'i „sayı satırları listelerle karşılaştırılır" diyor ama hiçbir karşılaştırma yapılmıyor.

### D4 – Ölü koşul ve erken `continue`
`tools/port_override.py:424` – `(last_pp < 0 and k == -1)` asla doğru olamaz (`k` döngüde 0..n-1). `:469` – bir dosyada sorun çıkınca sonraki dosyaların birleştirme/raporu atlanıyor; sonuçta hata zaten atıldığı için davranış değişmiyor, yalnızca teşhis eksiliyor.

### D5 – `joins` dalı ulaşılamaz
`tools/braces.py:154-155` – `at` ile `else` sonu arasında her zaman `else` sözcüğü bulunur; `text[at:t[n][1]].strip()` hiçbir zaman boş olamaz. `--fix`'in „} else aynı satırda" birleştirmesi ölü kod. (Test edildi: dal hiç tetiklenmiyor.)

### D6 – `sync`'in yazdığı `BUILD.cmd` `publish` tarafından commit edilmiyor
`tools/game_sync.py:120-123` ve `:136-138` – `sync`, yoksa `BUILD.cmd` yazıyor; `written_paths()` onu dışladığı için `publish` asla commit etmiyor. Dosya izlenmemiş kalıyor ve sonraki `publish` çıktısında „oyunun kendi değişikliği" gibi listeleniyor.

### D7 – README'de sabit SD yolu
`tools/game_sync.py:88-89` – „Saves go to `SD:/3ds/<name>/`" yazıyor; `port.json` `data_root` farklıysa yanlış.

### D8 – Yinelenen import
`tools/as2c/emit_classes.py:3-4` – `import copy` iki kez.

### D9 – Ölü kod
`tools/as2c/emit.py:511` – `has_writes` hiçbir yerde kullanılmıyor. `:100` – `if self.fn_rct in VALUE_STRUCTS` dalı ulaşılamaz: `fn_rct` her zaman `ctype()` çıktısıdır (ya primitif ya da sonu `*`).

### D10 – Eski/yüklü yorum
`tools/as2c/emit.py:21-25` – „int64_t: ... (and * by a small constant)" diyor; çarpım `emit_expressions.x_Binary` içinde her zaman `Number`/double olarak yapılıyor.

### D11 – Ölü dallar
`tools/as2c/emit_expressions.py:682-684` – arka arkaya iki `listify`; ikincisi tetiklenemez (ilki ByteArray alt sınıfını `As3Bytes *` yapar, `is_array_sub` yerleşik `ByteArray` için False döner). `:494-495` – `if ...: pass` ölü dal.

### D12 – Aynı ses iki kez paralel işlenebiliyor (yarış)
`tools/port.py:765-786` / `:824-837` – kütüphane `src` altındaysa aynı dosya hem `src` hem kütüphane taramasında aynı `rel` ile `sound_jobs`'a iki kez giriyor; iki iş aynı `*.raw` ve `*.dsp` dosyasına paralel yazıyor. Koşul: kütüphane `src` altında ve mp3/wav içeriyor. Şu anki oyunlarda tetiklenmiyor.

### D13 – `compile_changed` oyunun `port/` başlıklarını izlemiyor
`tools/port.py:1048-1049` – başlık kümesi `as3`, `flash`, `platform`, `vendor` ve `generated/` ile sınırlı; port override'ının include ettiği `port/**.h/.inc` değişince eski `.o` kullanılır. Şu an Anodyne'ın `port/common/tr_dialogue.h`'ini include eden bir .c yok, latent.

### D14 – `numpy` denetlenmiyor, belgelenmemiş
`tools/port.py:276` (`depth_file`) numpy istiyor; `doctor` yalnızca Pillow'u denetliyor, README/PORTING_GUIDE numpy'den söz etmiyor. 23 oyundan 7'sinde `port/depth` var; eksikse temiz `FAILED` yerine `ImportError` traceback'i görünür.

### D15 – Ses havuzundaki hata ham traceback olarak kaçıyor
`tools/port.py:835-837` – `convert_audio_dsp` (ffmpeg/dspenc `check=True`) bir işte fırlarsa `pool.map` istisnayı yukarı taşır; ardındaki `bad` denetimi hiç çalışmaz ve kullanıcı `FAILED:` mesajı yerine `CalledProcessError` görür. İşleri sarmalayıp hataları toplamak gerekir.

### D16 – `as2c.py` docstring'i seçenekleri eksik anlatıyor
`tools/as2c/as2c.py:3-10` – kullanımda `--roots`, `--texts`, `--config`, `--trace`, `--strict`, `--allow-todo` yok; `--out` açıklaması `classes.c`, `reflect.c` ve `players.txt` çıktılarını saymıyor.

### D17 – `plays.run_azahar` resim yolunu koşulsuz döndürüyor
`tools/plays.py:158` – `"picture": port.OUT / "azahar_screen_top.png"` varlığı denetlenmeden veriliyor; `run_pc` ise dosya yoksa `None` veriyor. Emülatör görüntü yazmazsa `cmd_replay` var olmayan bir yolu „son karenin resmi" diye yazdırır.

---

## Kapsam

İncelenen bütün dosyalar (hepsi baştan sona okundu):

| Dosya | Yaklaşık satır | Sonuç |
| --- | ---: | --- |
| `tools/port.py` | ~1640 | O7, O8, D1, D2, D12, D13, D14, D15 |
| `tools/port_override.py` | ~530 | D4 |
| `tools/port_hooks_gen.py` | ~50 | Temiz (hook adları O11'de) |
| `tools/port_layers.py` | ~82 | O9, O10 |
| `tools/game_sync.py` | ~197 | D6, D7 |
| `tools/game_schema.py` | ~124 | O11 |
| `tools/all_games.py` | ~94 | Temiz |
| `tools/plays.py` | ~270 | O6, D17 |
| `tools/braces.py` | ~195 | D5 |
| `tools/api_report.py` | ~158 | D3 |
| `tools/as2c/as2c.py` | ~390 | D16 |
| `tools/as2c/parse.py` | ~1055 | O1, O2 |
| `tools/as2c/model.py` | ~534 | Temiz |
| `tools/as2c/names.py` | ~355 | Temiz |
| `tools/as2c/emit.py` | ~1930 | D9, D10 |
| `tools/as2c/emit_base.py` | ~96 | Temiz |
| `tools/as2c/emit_calls.py` | ~536 | O3 |
| `tools/as2c/emit_classes.py` | ~536 | D8 |
| `tools/as2c/emit_config.py` | ~20 | Temiz |
| `tools/as2c/emit_expressions.py` | ~867 | O4, O5, D11 |
| `tools/as2c/emit_opt.py` | ~112 | Temiz |
| `tools/as2c/emit_stmt.py` | ~524 | Y1 |
| `tools/as2c/emit_types.py` | ~259 | Temiz |
| `tools/as2c/reflect.py` | ~227 | Temiz |
| `tools/as2c/texts.py` | ~137 | Temiz |
| `tools/as2c/players.py` | ~60 | Temiz |
| `tools/as2c/flash_api.py` | ~23 | Temiz |

„Temiz": bu incelemede gerçek bir kusur bulunmadı; bu, kodun her girdide doğru olduğu iddiası değildir.
