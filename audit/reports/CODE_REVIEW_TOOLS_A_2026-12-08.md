# Kod İncelemesi A: tools/ (port, override, hooks, layers, sync, schema)

**Tarih:** 2026-12-08 · **Kapsam:** `tools/port.py`, `tools/port_override.py`, `tools/port_hooks_gen.py`,
`tools/port_layers.py`, `tools/game_sync.py`, `tools/game_schema.py`

**Önem:** Yüksek = yapıyı/veriyi bozar · Orta = makul bir yapılandırmada yanlış davranış · Düşük = uç durum,
sağlamlık veya yanıltıcı belge.

**Not:** İnceleme sırasında `port.py` başka bir oturum tarafından değiştirildi (22:37, `TR_GAME_H`'a
`flash/stage3d.h` eklendi). Satırlar 22:46'daki sürüme aittir; sürümler dosya sonundaki SHA-256'lardan
doğrulanabilir. Toplam 27 bulgu (9 Orta, 18 Düşük); Yüksek yok.

---

## tools/port.py

### [Orta] port.py:707 – Sayısal `color` yanlış çevriliyor, `"#RRGGBB"` çöküyor
`game_schema.py:79-81` `translated.document.color` için hem sayı hem metin kabul ediyor; `port.py` ise
`int(str(d.get("color", "000000")), 16)` yapıyor. `0xFFFFFF` (16777215) → `"16777215"` → `0x16777215`
(başka renk). `"#FFFFFF"` ise `ValueError` verir. `swf_document` (port.py:530) `#` ve `0x` öneklerini
siliyor, yapılandırma yolu silmiyor.
**Düzeltme:**
```python
c = d.get("color", 0)
color = int(str(c).replace("#", "").replace("0x", "").replace("0X", ""), 16) if isinstance(c, str) else int(c)
```

### [Orta] port.py:765/782 – Veri dosyaları sessizce atlanabiliyor; eşleşme alt dize
`code` yalnızca `generated/game/gen/*.c` varsa dolu; `port.py assets` tek başına çalıştırıldığında dosyalar
`f.name in code` yüzünden hepsi sessizce atlanır (hata yok, oyun eksik veriyle çalışır). Ayrıca eşleşme
tam yol değil, yalnızca dosya adı: kısa bir ad (`data`, `map`) ilgisiz bir sembol/yorum içinde geçince
gereksiz dosya kopyalanır. `_up/...` bölümü (port.py:790-820) da aynı şekilde boş kalır.
**Düzeltme:** `gen` yoksa `fail(...)`; eşleşmeyi tam göreli yolla yap: `if '"%s"' % rel in code:`.

### [Orta] port.py:1225 – `layers` yalnızca `port/*/*.c` varsa denetleniyor
`check`, `merge`'i yalnızca `if has_overrides():` içinde çağırıyor ve `layer_wrappers()` orada üretiliyor
(port.py:486). `port.json`'da `layers` olup `port/` klasörü olmayan bir oyunda katman sarmalayıcıları
hiç doğrulanmaz; hatalı `file`/`function` ancak 3DS derlemesinde ortaya çıkar.
**Düzeltme:**
```python
wrappers = layer_wrappers()
if has_overrides() or wrappers:
    for plat in ("3ds", "pc"):
        ... merge(..., engine_layers=wrappers) ...
```

### [Orta] port.py:912 – `players.txt`'deki `source` yanlış köke göre çözülüyor
`players.txt` satırları `class method source` biçiminde ve `source`, dosyanın kendi kaynak ağacına göre
göreli yoldur (`as2c/model.py:157`, `as2c/as2c.py:204`: kütüphane dışarıdaysa `package_base(library)`).
`module_songs` her zaman `src / source` kullanıyor: oyuncu sınıfı `src` dışındaki bir kütüphanedeyse yanlış
dosya hash'lenir ya da `FileNotFoundError` ile çöker. (Belirsiz: oyuncu her zaman oyunun kendi kaynağında
ise hata görülmez.) `src.rglob` ayrıca modülleri yalnızca `src` altında arıyor.
**Düzeltme:** `module_songs`'a `libraries` de ver; `p = next((r / source for r in [src, *libraries] if (r / source).is_file()), None)`
ve `p is None` ise açık hata; `made.stale(dst, f, p, encoder)`.

### [Düşük] port.py:62-77 – `port.json` yalnızca `doctor`'da doğrulanıyor
`set_game` yalnızca `name`/`title` tipini koruyor; `data_root`, `translated`, `3ds`, `hooks`, `layers`
tipleri olduğu gibi kullanılıyor. Şema hatası `build`/`gen`/`sync`'te derin bir yerde `AttributeError`/
`KeyError` üretir: ör. `"data_root": 5` → port.py:1499 `DATA_ROOT.split`; `"hooks": []` → `port_state_c`
`(hooks or {}).get` (`list` truthy). Tasarım tercihi olabilir; yine de `set_game` içinde
`game_schema.validate` çağırıp hatalarda `fail` etmek mesajı ilk adıma taşır.

### [Düşük] port.py:827 – Ses bayatlık anahtarı `grok.c`'yi içermiyor
`encoder = tools/dspadpcm/dspenc.c` yalnızca tek dosya; `dspenc_tool` (port.py:357) ise `grok.c` + `dspenc.c`
derliyor. `grok.c` değişince eski `.dsp` dosyaları "güncel" sayılır.
**Düzeltme:** `encoder = (ENG/"tools/dspadpcm/dspenc.c", ENG/"tools/dspadpcm/grok.c")` ve
`made.stale(dst, f, *encoder)`.

### [Düşük] port.py:882-885 – `LICENSE.txt` manifest dışında
Kopyalama `made.save()` (880) sonrası ve koşulsuz. Oyunun lisansı kaldırılsa da `assets/LICENSE.txt`
kalır (hiç silinmez); her çalıştırmada `copy2` mtime'ı tazeler.
**Düzeltme:** kopyalamayı `made.save()` öncesine al, `dst = ROMFS/"LICENSE.txt"; if made.stale(dst, lic): ...`.

### [Düşük] port.py:279-280 – `@<height>` görsel yüksekliğe bölünmüyor
`high` doğrulanmıyor: yükseklik `high`'ın katı değilse son kare kısa olur ama başlıkta her kare için
`high` yazılır; `relief.c:61` `w*h` boyutuna şişirmeye çalışır → son kare sessizce bozuk/eksik olur.
`<name>@abc.png` ayrıca `ValueError` verir.
**Düzeltme:** `high > 0` ve `a.shape[0] % high == 0` kontrolü, değilse dosya adıyla `fail`.

### [Düşük] port.py:1470 – `%APPDATA%` yalnızca Windows'ta genişliyor
`deploy` Windows'a bağlı değil; POSIX'te `%APPDATA%` literal kalır ve `deploy` göreli bir klasör
`%APPDATA%/Azahar/sdmc/3ds` açar. `azahar` komutu zaten Windows dışında reddediyor (port.py:1494).
**Düzeltme:** Windows dışında `--sd-root` yoksa açık hata ver; ya da `~/.local/share/Azahar/sdmc` kullan.

### [Düşük] port.py:358-373 – `dspenc` önbelleği mtime'a dayalı, `cc` boş olabilir
Projenin geri kalanı içerik hash'i kullanıyor ("eski dosya üzerine kopyalanınca mtime yanıltır"), burada
`exe.mtime >= src.mtime` var; bir checkout eski kaynağı yeni mtime'sız bırakırsa eski ikili kullanılır.
`cc = which("cc") or ...` hiçbiri yoksa `subprocess.run([None, ...])` → `TypeError`. Hata mesajı gcc
yolunda da `dspenc_build.log`'a yönlendiriyor (o dosya yalnızca MSVC dalında yazılır).
**Düzeltme:** içerik hash'i (veya exe yoksa derle), `cc is None` için net mesaj, log mesajını dala göre ayır.

### [Düşük] port.py:1373 – Mesaj yanlış: "romfs/ is missing"
Translated modda `ROMFS = ROOT/assets` (port.py:83). Kullanıcı `romfs/` arıyor; doğrusu
`assets/ is missing: run ... assets`.
**Düzeltme:** mesajı `"%s is missing" % ROMFS` yap.

### [Düşük] port.py:649-652 ve port_hooks_gen.py:20/31 – `port.json` metinleri C'ye kaçışsız gömülüyor
`title` yalnızca `"` → `'` çevriliyor; `doc`, `focus.state/object`, `clickOnRelease` ve hook
`class`/`member` adları doğrudan string literal'e giriyor. `\`, `"` veya satır sonu üretilen C'yi bozar
ya da string'i sessizce değiştirir. `flash_game_c`'nin kendi `cstr`/`c_text` yardımcıları doğru.
**Düzeltme:** tüm değerler için tek bir `c_quote(s)` kullan (ters bölü ve çift tırnak kaçışı).

### [Düşük] port.py:176 ve 184-185 – `doctor` eksik/fazla denetliyor
`ffprobe` denetlenmiyor ama `assets` onsuz sesleri çeviremiyor (port.py:832). Azahar SD klasörü `ok`
sayacına giriyor; Azahar yalnızca `deploy`/`azahar` için gerekli olduğundan, emülatörsüz bir geliştirici
`doctor`'ı asla geçemez (belirsiz: bilerek zorunlu tutulmuş olabilir).
**Düzeltme:** `ffprobe` satırı ekle; Azahar'ı bilgi satırı yap (ya da yalnızca ilgili komut istesin).

---

## tools/game_schema.py

### [Orta] game_schema.py:7-8 (+33-113) – Şema, port.py'nin okuduğu anahtarların bir kısmını bilmiyor
- `_TOP`'ta `config` yok; oysa `port.py:682` `CFG["config"]` okuyor ve as2c'ye `--config` olarak veriyor →
  `doctor` geçerli bir anahtar için "unknown key 'config'" uyarısı basar.
- `3ds.cia` (`unique_id`, `product_code`; PORTING_GUIDE:134, `port.py:1427`, `home/cia.py:44-55`) hiç
  denetlenmiyor.
- `translated.libraries` denetlenmiyor; `port.py:472-480` onu liste gibi dolaşıyor. Bir string verilirse
  karakter karakter yollar üretilir (`ROOT/"o"`, ...) ve as2c anlaşılmaz bir hata verir. `describe()`
  (satır 122) bu anahtarı "destekleniyor" gibi anlatıyor.
- `translated.like_native` (`port.py:1320`) de denetlenmiyor.

Yalnızca `doctor` doğruladığı için bu boşluklar doğrudan `gen`/`build`/`sync` çökmelerine dönüşebilir.
**Düzeltme:** `_TOP`'a `"config"`; `config` sözlük, `libraries` string listesi, `like_native` bool,
`3ds.cia` `{unique_id: int|hex string, product_code: string}` olarak denetlensin.

### [Orta] game_schema.py:92-94 – `3ds.keys` satırının 3./4. öğeleri denetlenmiyor
Şema yalnızca `row[0]` str ve `row[1]` int istiyor; `row[2]` (state) / `row[3]` (label) her tip olabilir.
`port.py:618-624` bunlara `cstr` uyguluyor: `cstr` `s.replace(...)` çağırdığından `["A", 0, 5]` →
`AttributeError: 'int' object has no attribute 'replace'`.
**Düzeltme:** `len(row) < 3 or row[2] is None or isinstance(row[2], str)` (aynısı `row[3]` için).

### [Düşük] game_schema.py:110-112 – `3ds.focus.dy` denetlenmiyor
`dy` her tip olabilir; `port.py:629` `int(focus.get("dy", 0))` yapıyor → `"dy": "x"` `ValueError`.
**Düzeltme:** `"dy" in f and not _is_num(f["dy"])` ise hata.

### [Düşük] game_schema.py:43-47 ve 116-124 – Bilinmeyen hook adı sessizce yok sayılıyor; `describe()` ölü
`hooks` altında her ad `{class, member}` olarak kabul ediliyor. `port_state_c` yalnızca `state`,
`port_hooks_gen.extra` yalnızca `camera/mouse/stageWidth/score` okuyor: `"camra"` yazım hatası ne uyarı
ne hata verir, yalnızca hiçbir şey yapmaz. `describe()` hiçbir yerden çağrılmıyor (ölü kod) ve zaten
`validate` ile çelişiyor (`libraries`).
**Düzeltme:** bilinen ad kümesini denetle (`state, camera, mouse, stageWidth, score`); `describe()`'ı ya
kullandır ya da kaldır.

---

## tools/game_sync.py

### [Düşük] game_sync.py:89 – README, SD yolunu sabit yazıyor
"`Saves go to SD:/3ds/<name>/`" her zaman `/3ds/` diyor; kayıtlar ve `runtime.log` aslında `data_root`'a
gider (`port.py:54/72`, `-DPORT_DATA_ROOT`). Özel `data_root` kullanan oyunda README yanlış.
**Düzeltme:** `readme()`'a `data_root` geçir ve metinde onu kullan.

### [Düşük] game_sync.py:72-81 – `git status` başarısızsa "temiz" sayılıyor
`git(...)` hata durumunda `None` döndürüyor; `bool(commit is None or None)` → `False`. Böylece lock
`uncommitted_changes: false` yazabilir ve `publish` değişiklikleri görmeyip devam edebilir.
**Düzeltme:**
```python
st = git("status", "--porcelain")
return commit or "", commit is None or st is None or bool(st)
```

---

## tools/port_override.py

### [Orta] port_override.py:469 – Paylaşılan `problems` listesi yüzünden bir hata sonraki dosyaları da atlatıyor
`problems` tüm dosyalar için ortak; bir dosyada sorun çıkınca sonraki tüm stem'ler `continue` ile
birleştirilmez ve raporlanmaz. `out_dir` verilmişse hatadan önceki dosyalar diske yazılmış olur, sonra
`merge` yine de hata verir (kısmi çıktı + eksik rapor).
**Düzeltme:** her dosyanın başında `before = len(problems)`; sonunda `if len(problems) > before: continue`.

### [Düşük] port_override.py:209 – `base_hash` string literal içindeki boşlukları da sıkıştırıyor
`re.sub(r"\s+", " ", item.text)` yorum ve string'ler dahil her yerde. Doğrulandı:
`"a  b"` ile `"a b"` içeren iki farklı fonksiyon aynı hash'i veriyor → override değişmiş koda karşı kabul
edilebilir ve eski davranışı geri getirir. Tersi de var: yalnızca yorum değişince hash değişir (gereksiz
hata). Etkisi çok nadir ama güvenlik kontrolünü zayıflatıyor.
**Düzeltme:** yorumları ayıkla ve normalizasyonu yalnızca literal dışında yap (veya token akışını hash'le).

### [Düşük] port_override.py:268 ve 309 – Fonksiyon işaretçisi bildirimi yanlış ad üretiyor
Doğrulandı: `_decl_names("extern int (*fp)(void);")` → `["int"]`. `_gen_names` tüm tanımlayıcıları
(anahtar sözcükler dahil) topladığı için `"int"` mutlaka çakışır → `fp` yerine anlamsız
"int is a name of the generated program" hatası. `typedef void (*Callback)(int);` de aynı.
**Düzeltme:** önce `\(\s*\*\s*([A-Za-z_]\w*)\s*\)` desenini dene, yoksa mevcut sondaki-ad kuralını.

### [Düşük] port_override.py:424 – Ölü koşul
`(last_pp < 0 and k == -1)`: döngüde `k` hiçbir zaman `-1` olmaz. Bu durum zaten 427-429'da ele alınıyor.
**Düzeltme:** koşulu `if k == last_pp:` yap.

### [Düşük] port_override.py:388-392 – Yardımcı çakışması yalnızca fonksiyonlar için denetleniyor
Aynı adlı `static` değişken `port/common` ve `port/3ds`'te tanımlanırsa ikisi de birleşik dosyaya yazılır
→ çift tanım derleme hatası; dostça mesaj yok. (Fonksiyonlar için kontrol var.)
**Düzeltme:** `helpers` için tüm adları (`func` ve `decl`) izle.

---

## tools/port_layers.py

### [Orta] port_layers.py:13-32 ve 60 – Parametre adları hatalı çıkarılıyor
Doğrulandı: `_params("void Foo_draw(void)")` → `["void"]` → sarmalayıcı `PortHooks_layer(void, &depth)`
üretir; bu C derlemez. Adlı fonksiyon işaretçisi parametresi (`void (*cb)(int, int)`) → `a0` olur ve
tanımsız `a0` çağrılır; dizi parametresi (`int a[]`) de `aN` üretir. Ayrıca ilk parametrenin işaretçi
olduğu varsayılıyor: `int x` ilk parametreyse `PortHooks_layer(x, ...)` sessizce sahte bir işaretçi geçirir
(uyarı ile derlenir), `float` ise derlemez.
**Düzeltme:** `parts == ["void"]` ise parametre yok say; `(*name)` desenini çıkar; ilk parametre
işaretçi değilse açık hata ver.

### [Orta] port_layers.py:43-47 ve 79-81 – `layer["file"]` yol olarak doğrulanmıyor; stem çakışması
Aynı değer hem `gen_dir / file` okuması hem `build_dir/layers / file` yazması için kullanılıyor:
`"../x.c"` çıktı klasörünün dışına yazar, mutlak yol herhangi bir dosyanın üzerine yazabilir, alt klasör
yolu (`"a/X.c"`) ebeveyn oluşturulmadığı için `FileNotFoundError` verir. `out[stem]` sözlüğü yüzünden iki
farklı dosya aynı stem'e sahipse biri sessizce kaybolur.
**Düzeltme:**
```python
rel = Path(layer["file"])
if rel.is_absolute() or ".." in rel.parts:
    fail("port.json layers: bad file %r" % layer["file"])
if rel.stem in out:
    fail("port.json layers: two files named %s" % rel.stem)
...
path = d / rel
path.parent.mkdir(parents=True, exist_ok=True)
```

### [Düşük] port_layers.py:57 – Dönüş tipi kontrolü yalnızca ilk sözcüğe bakıyor
`head.split()[0] != "void"` yüzünden `void *Foo_draw(...)` kabul edilir; sarmalayıcı gövdesi `return;`
ile biter → void olmayan fonksiyonda tanımsız davranış/uyarı. `static void f(...)` ise yanlışlıkla reddedilir.
**Düzeltme:** adı çıkardıktan sonra dönüş tipini tam karşılaştır: `head[:-len(fn)].strip() == "void"`.

---

## tools/port_hooks_gen.py

Ayrı bulgu yok: üretilen C'deki parametre varsayımı ve string kaçışı yukarıdaki
`port.py:649-652` ile `port.py:62-77` bulgularında kapsanıyor. `extra()` docstring'i (port.py'nin
`PortHooks.c`'ye eklemesi) kodla uyumlu; `_getter`'ın "bir kez bak" önbelleği tasarımla tutarlı.

---

## Kapsam (incelenen dosyalar)

| Dosya | Satır | SHA-256 (2026-12-08 22:46) |
|---|---|---|
| tools/port.py | 1640 | `6fa1db54e6bd4d79f292c2e0e4ab22a31f7463e1c88368e9b9e585a538b6d406` |
| tools/port_override.py | 530 | `99df268d0ff2a56a0d987c865b03dc30fc7beb78594d7db83c794e277fb2e84a` |
| tools/port_hooks_gen.py | 50 | `dff79cbed6e242293eadc680b718321ce6b27f0ed7dc820ce14a65cd8dde7e7c` |
| tools/port_layers.py | 82 | `3e5904b1ab570fd2eb8fd7c41fbf7d7cdefd7d0deb484b74aa3abb114956f87d` |
| tools/game_sync.py | 197 | `b055bd9e754dad41973edbbb8cf45500505b171e8de2ff8e756cdbf1561f8b39` |
| tools/game_schema.py | 124 | `718057e685b08677f62e38c707e204519bb4e79dbd429aa31592e3bc9b8a4907` |

Altı dosyanın tamamı satır satır okundu; hiçbir kod dosyası değiştirilmedi.
