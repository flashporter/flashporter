# FlashGamesHub/Flash3DS fikirlerinin FlashPorter'a aktarılması

9 Aralık 2026. Kaynak: [dodosiiii/FlashGamesHub-Data](https://github.com/dodosiiii/FlashGamesHub-Data),
`flash3ds/` klasörü (Flash3DS v0.12, AVM1/AS2 yorumlayıcısı + SWF dönüştürücüsü + 3DS oynatıcısı).

Flash3DS bir SWF'yi çalıştırır; FlashPorter AS2 kaynağını C'ye çevirir. Bu yüzden SWF zaman çizelgesi,
F3DT biçimi, BCFNT yazı tipi üretimi gibi parçalar alınmaz. Alınmaya değer fikirler aşağıdaki dört başlıkta
toplandı; her biri bu projedeki karşılığıyla eşlendi.

| Flash3DS'teki fikir | Nerede | FlashPorter'daki karşılığı | Karar |
| --- | --- | --- | --- |
| Statik kontrol analizi: AVM1 eylemlerinden, düğme olaylarından ve görünen metinlerden tuş/fare ihtiyacını çıkarıp 3DS tuş eşlemesi öneren `tools/analyze_controls.py` (JSON rapor, güven düzeyi, gerekçe, toplu mod, `--apply`) | `flash3ds/tools/analyze_controls.py` | `port.json` `"3ds": {"keys"}` bugün elle yazılıyor; oyunun kendi AS2 kaynağı `original_swf/scripts` altında duruyor | **Aynen aktarılır** (AS2 kaynak taraması olarak) |
| Uyumluluk raporu: desteklenmeyen her API çağrısı çalışma anında sayılır, sıklığa göre sıralı bir rapor yazılır (`compat-report.sav`) | `flash3ds/runtime/src/runtime.cpp` `build_compat_report`, `compat_gaps` | `as3_warn` her metni yalnız bir kez basıyor; sayaç ve özet yok | **Uyarlanır**: uyarı sayımı + çıkış özeti |
| Yazı tipi karakter listesini kullanılan metinden çıkarmak: SWF metnindeki kod noktaları + tipografik işaretler `mkbcfnt` listesine girer | `flash3ds/tools/font_whitelist.py` | `tools/port.py convert_font` yalnız ASCII 32..126 üretiyor; `flash/text.c` 127 ve üstünü çizmeden atlıyor | **Aynen aktarılır** (UTF-8 + kod noktası tablosu) |
| Dönüştürücü kabul testleri: desteklenen her opcode için en küçük geçerli operandlarla bir alt test, uzun eylemler için bozuk operand vakaları | `flash3ds/tools/test_swf2f3d.py`, `STATUS.md` | 221 davranış testi var ama her sözdizimi düğümünün/API'nin test edildiğinin garantisi yok | **Uyarlanır**: kapsam matrisi betiği |

## Açık işlerle ilişki

`audit/OPEN_WORK.md`'deki hiçbir madde değiştirilmez, kapatılmış sayılmaz; bu plan yalnız yeni iş ekler.
Hiçbir oyunun kendi kodu değişmez (AGENTS.md kural 1). Değişiklik yalnız `tools/`, `as3/`, `flash/`
ve `platform/` genelinde olur.

---

## Faz 1 - Kontrol analizi (`controls`)

### Amaç

Yeni bir oyun bağlarken `port.json` `"3ds".keys` tablosunu elle tahmin etmek yerine, oyunun kendi
ActionScript kaynağından hangi tuşları ve fare olaylarını kullandığını çıkarıp öneri üretmek;
öneriyi gerekçesi ve güven düzeyiyle birlikte raporlamak ve istenirse `port.json`'a yazmak.

### Yeni dosya: `tools/controls_report.py`

Kendi başına çalışabilen araç (`tools/plays.py` gibi `argparse`lı) ve `port.py`'nin `controls`
alt komutuyla da çağrılır. Kendi kendine yeter: `port.json`'ı okur, kaynak klasörünü çözer;
`port.py`'yi import etmez (döngüsel bağımlılık yok). `port.py controls --apply` ise yazma işini
bu modülün fonksiyonuyla yapar.

```
python tools/port.py --game ../snailiad controls            rapor: <oyun>/build/controls.json + özet
python tools/port.py --game ../snailiad controls --apply    öneri port.json "3ds.keys"e yazılır
python tools/controls_report.py --batch ..                   games.txt'teki her oyun -> out/controls/<ad>.json + index.json
```

### Kaynak çözümü

`port.py` gen_translated ile aynı sıra (tekrar yazılır, küçük):
1. `port.json` `"translated": {"src"}` varsa o,
2. yoksa `original_swf/scripts` varsa o,
3. yoksa `asset_root` (varsayılan `original/src`).

Yalnız `.as` dosyaları taranır. Oyunun kendi klasörü taranır; `translated.libraries` (Flixel vb.)
**taranmaz** çünkü kütüphanenin kendisi her tuşu tanımlar ve sinyali boğar. Bir kütüphane yolu
istenirse `--include-library` ile eklenir.

### Toplanan sinyaller (her biri kaynak dosya + satırla kaydedilir)

Tuş kullanımı:
- `Key.isDown(Key.UP)`, `Key.isDown(38)` - Flash `Key` sabiti veya sayısal kod.
- `Key.getCode() == Key.X` / `== 38`, `keyCode == 13`, `Keyboard.UP` (AS3 biçimi), `Key.X` tek başına.
- Flixel: `FlxG.keys.UP`, `FlxG.keys["UP"]`, `FlxG.keys.pressed("UP")`, `justPressed`, `justReleased`.
- Olay işleyicileri: `onKeyDown`, `onKeyUp`, `KeyboardEvent.KEY_DOWN/KEY_UP`.
- `Key.isDown` içindeki sayısal kodlar: 8, 9, 13, 16, 17, 27, 32, 37-40, 48-57, 65-90.

Fare kullanımı:
- `onPress`, `onRelease`, `onRollOver`, `onMouseDown`, `onMouseUp`, `onMouseMove`,
  `MouseEvent.CLICK/MOUSE_DOWN/MOUSE_UP/MOUSE_MOVE/ROLL_OVER`, `FlxG.mouse.*`, `useHandCursor`,
  `Mouse.hide/show`.

Görünen metin etiketleri:
- Kaynaktaki dizgi sabitlerinden `press`, `click`, `tap`, `space`, `arrow`, `wasd`, `enter`, `esc`,
  `pause`, `select`, `move`, `jump`, `fire` gibi kalıplar (Flash3DS `_keys_from_labels`'in
  uyarlaması: aynı düzenli ifadeler, Flash tuş adları).
- Etiketten çıkan tuşlar ile koddan çıkan tuşlar raporda ayrı tutulur (`label_keys`, `script_keys`).

### Öneri algoritması (`_recommendation`'ın uyarlaması)

- Yön tuşları (ok veya WASD) -> `UP/DOWN/LEFT/RIGHT` 38/40/37/39. FlashPorter'da D-pad ile
  Circle Pad aynı olduğundan ikisi de aynı satırlara gider; WASD yalnızca ok yoksa kullanılır.
- Duraklatma: `ESCAPE` -> `START` 27, `P`/`ENTER` -> `SELECT`/`START` (mevcut `START` satırı korunur).
- Eylem tuşları öncelik sırasıyla (SPACE, Z, X, C, ENTER, V, B, A, SHIFT, CONTROL):
  `A`, `B`, `X`, `Y`, `L`, `R` düğmelerine.
- Fare olayı varsa `touch` önerisi: `{"click_on_release": []}` alan bırakılır (hangi state'te
  olduğu koddan güvenilir çıkarılamaz), gerekçeye "stylus zaten fare" notu düşülür.
- Hiçbir sinyal yoksa `port.json`'daki mevcut tuşlar korunur ve yalnız uyarı yazılır.
- Çıktı: `[düğme, tuş kodu, state, label]` satırları - mevcut `BUTTON_NAMES` ile aynı biçim.
- Güven: `high` (kodda açık `Key`/`FlxG.keys`/fare), `medium` (yalnız etiket), `low` (hiçbiri).

### Rapor biçimi (`schema_version: 1`)

`build/controls.json`:
```
schema_version, game, sources[],
observed: { files, keys{tuş: [yer...]}, flash_key_codes[], mouse_events, keyboard_events,
            labels[], script_keys[], label_keys[] },
recommendation: { keys[[düğme, kod, state, label]], touch{}, confidence, rationale[] },
warnings[]
```
Flash3DS'in raporundaki `confidence`, `rationale`, `warnings`, `ini_snippet` yerine burada
`keys` doğrudan `port.json` biçiminde yazılır.

### `--apply` birleştirmesi

`port.json`'daki `3ds` nesnesinin diğer alanları (`focus`, `touch`, `screens`, `cia`) korunur.
Mevcut `keys` satırlarından önerinin kapsamadığı düğmeler aynen kalır; önerilen düğmeler öne
geçer. `json.dumps(indent=2)` ile yazılır; değişiklik yoksa dosya zaman damgası değişmez.
`--dry-run`: yalnız farkı yazdırır.

### Test

`tools/tests/test_controls_report.py` (stdlib `unittest`, pytest bağımlılığı yok):
- `Key.isDown(Key.UP)` + `FlxG.keys.pressed("X")` içeren geçici bir oyun klasöründe öneri ok/`A` verir.
- `onPress`/`MouseEvent.CLICK` olan girdi `touch` gerekçesi üretir.
- "click to start" etiketi etiket tuşu olarak yakalanır.
- `--apply` diğer `3ds` alanlarını korur ve mevcut kapsam dışı düğme satırını silmez.
- Sinyalsiz oyunda güven `low`, mevcut tuşlar aynen kalır.
Koşum: `python -m unittest discover tools/tests`.

### Dokümantasyon

- `README.md` araç listesine `controls_report.py` eklenir.
- `docs/PORTING_GUIDE.md` bölüm 3'e kısa bir paragraf: rapor nasıl okunur, öneriye neden yine de
  oyun içinde bakılmalı (statik analiz etiketi kaçırabilir).
- `port.py` docstring'indeki komut listesine `controls`.

---

## Faz 2 - Uyarı sayımı ve çıkış özeti (uyumluluk raporu)

### Amaç

Flash3DS'in `compat-report`'u gibi: hangi eksik API/çevrilmemiş nokta kaç kez vuruluyor, sıralı olarak
görmek. Bugün `as3_warn` her metni yalnız bir kez yazar ve sayı vermez; aynı satır 60 kez çalışan bir
`update()` içinde de bir kez görünür, bir kez de olsa çok kez de olsa aynı.

### Değişiklikler

`as3/as3rt.c` `as3_warn`:
- `seen[256]` yanına `counts[256]` (uint32_t) eklenir; aynı metin tekrar geldiğinde sayaç artar,
  ekrana yine yazılmaz.
- Satır sınırı 256 kalır (bellek sınırı); sınır dolunca yeni metin yazılmaz, sayaç yok.
- Yeni `void as3_warn_report(FILE *out)`: kayıtları sayaça göre azalan sırayla
  `sayı \t ne \t ayrıntı` satırları olarak yazar. Hiç uyarı yoksa hiçbir şey yazmaz.
- Bildirim `as3/as3rt.h`'de.

Çağrı yerleri:
- `platform/flash/host_main.c`: çalışmanın sonunda (`ran N frames` satırından önce) `as3_warn_report(stderr)`.
- `platform/flash/main_3ds.c`: kapanışta runtime.log'a (`AsyncLog` açıksa) ve stderr'e. `stderr.txt`
  zaten `PORT_DATA_ROOT` altında.
- `tools/port.py check`: PC koşumunun stderr'i zaten konsola gider; ayrıca okuma dosyası olarak
  `build/translated/out/stderr.txt` yazılırsa `check` sonunda özet bir tablo basar. (Koşum
  `stderr`i yakalıyorsa burada saklamak yeterli; yakalanmıyorsa yalnız konsol özeti.)

### Test

`run_tests.py` çıktı karşılaştırması stdout üzerinden olduğundan yeni bir AS testi gerekmez; davranış
değişmedi (uyarılar yine bir kez, aynı metinle yazılır). Elle doğrulama: bir oyunu `host` ile çalıştır,
özetin en sonda geldiğini ve sayıların arttığını gör. `T_*` testleri zaten `stderr`e karışmaz.

---

## Faz 3 - Test kapsam matrisi

### Amaç

Flash3DS'in "desteklenen her opcode için bir kabul testi" fikrinin kaynak diline uyarlanması:
`as2c`'nin işlediği her sözdizimi düğümü ve her Flash API'si için en az bir test olduğunu ölçmek.

### Yeni dosya: `tools/as2c/tests/coverage.py`

- **Üretilenler**: `tools/as2c/parse.py` ve `emit_*.py` içinden `Node("kind"` ve `node.kind == "kind"`
  kalıpları; API tarafı `tools/api_registry/flash_api.json`'dan (varsa kayıtların adları) veya
  `tools/as2c/lib/**/*.as` sınıf adlarından.
- **Kullanılanlar**: `tests/cases/*.as` dosyaları `as2c`'nin kendi ayrıştırıcısıyla ayrıştırılır,
  düğüm türleri toplanır; API adları metin olarak taranır.
- **Çıktı**: hiçbir testte görülmeyen düğüm türleri ve API'ler, her biri için en yakın mevcut test
  dosyası önerisiyle. `--strict` ile boşluk varsa çıkış kodu 1; normalde yalnız rapor (kabul edilmiş
  boşluklar `coverage_allow.txt`'de gerekçesiyle).
- `run_tests.py`'ye dokunulmaz; `tests.yml`'e ayrı bir adım eklenmez (araç elle koşulur), ya da
  yalnız `coverage.py --strict` hızlıysa eklenir.

### Doğrulama

`python tools/as2c/tests/coverage.py` çalıştırılır; çıkan boşluk listesi elden geçirilir ve gerçekten
eksik olanlar için bu iş kapsamında en az 1-2 yeni test yazılır.

---

## Faz 4 - Yazı tipi karakter listesi ve UTF-8

### Amaç

Flash3DS'in `font_whitelist.py` fikri: hangi glifler üretileceğine sabit aralık değil, oyunun gerçekten
kullandığı metin karar verir. FlashPorter'da bugün 127 ve üstündeki her karakter çizilmeden atlanıyor:
`é`, `ü`, `ñ`, `ı`, `ş`, `©`, `…`, akıllı tırnaklar yok oluyor. Bu faz hem eksik glifleri ekler hem
gereksiz glif üretimini keser.

### Metin havuzu (`tools/port.py`)

Yeni `font_codepoints()`:
- Taban: ASCII 32..126, Latin-1 yazılabilir aralık 160..255, yaygın tipografik işaretler
  (Flash3DS listesinden: `Œ œ – — ' ' " " • … € ™`).
- Ek: oyunun kaynaklarındaki (`src` + `libraries`) `.as` dizgi sabitleri, `port/texts.json`,
  `assets` altındaki `.xml/.json/.txt` metinleri ve gömülü metin dosyaları. Yalnız yazılabilir
  kod noktaları (`unicodedata.category` M/P/S/Z seçicileri Flash3DS'teki gibi).
- Sonuç sıralı `set[int]`.

### `.font` biçimi (sürüm 2, `tools/port.py convert_font`)

Eski biçim: `int32 ascent, descent, lineHeight` + 95 x (5 bayt başlık + alfa).

Yeni biçim (ilk okuma eskiyi de tanır):
```
u32 magic 'FONT' | u32 version=2 | i32 ascent | i32 descent | i32 lineHeight | u32 count
count x { u32 codepoint; u8 advance; u8 w; u8 h; i8 xoff; i8 yoff; u8 alpha[w*h] }
```
Girdiler kod noktasına göre artan sıralıdır (ikili arama). `advance` 255 ile sınırlanır (eski davranış).

### Okuyucu (`flash/text.c`)

- `Font` yapısı: `Glyph *glyphs; int glyphCount;` (her `Glyph` içinde `uint32_t codepoint`).
- `font_read`: ilk 12 baytı okur; `magic` ise sürüm 2 ayrıştırılır, değilse eski 95 ASCII yolu
  (ASCII kodları 32..126 ile doldurulur).
- `font_get` ikili arama kullanır; ASCII hızlı yolu korunur (ilk 95 girdi ASCII ise doğrudan indeks).
- Metin çözümü: bayt bayt değil UTF-8 kod noktası kod çözümü (`TextRender_drawText` döngüsü ve
  `TextRender_advance` çağıran yerler). Geçersiz baytlar tek tek atlanır.
- `TextField.as` içinde metin genişliği/çizim döngüleri de kod noktası bilincine getirilir
  (`TextRender_advance` zaten kod alıyor; çağıranlar UTF-8 baytı yerine kod noktası verir).

### Bayatlık (`tools/port.py Sources.stale`)

`stale()` bir `salt: bytes = b""` parametresi alır; hash'e eklenir. Yazı tipi dönüşümü
`salt = ("v2 " + " ".join(map(str, codepoints))).encode()` ile çağrılır, böylece metin veya biçim
değişince eski `.font` yeniden üretilir (ttf değişmese de).

### Testler

- `run_tests.py` `convert_font(..., codepoints)` çağrısına yeni imzayla uyar.
- Yeni `T_TextChars.as`: `"é ı ş © …"` dizgisinin `width`/`textWidth` değeri glif ilerlemelerinden
  gelir ve `getText` aynı dizgiyi döndürür; eksik glif çizimde çökmemeli.
- Piksel testi (@gfx) zaten varsa aynı vakayla küçük bir kare karşılaştırması eklenir.

### Riskler

- `.font` biçimi ikili: okuyucu ve üretici aynı commit'te değişmeli. Eski biçim okunmaya devam ettiği
  için ara durumda oyun açılır (yalnız ASCII).
- Bellek: kod noktası sayısı sınırlı (taban ~230 + metinde geçenler); `font_get` önbelleği değişmez.
- 3DS test derlemesi (`--3ds-compile`) `text.c`in 32-bit ARM'de de derlendiğini doğrular.

---

## Sıra, doğrulama, teslim

1. Faz 1 (kontrol analizi) -> unittest + gerçek oyunlarda `--batch` denemesi.
2. Faz 2 (uyarı özeti) -> `python tools/as2c/tests/run_tests.py` + bir oyunun host koşumu.
3. Faz 3 (kapsam matrisi) -> betiği çalıştır, gerçek boşluk varsa test ekle.
4. Faz 4 (yazı tipleri) -> `run_tests.py` (PC + `--3ds-compile`) ve bir oyunun `check` koşumu.

Her fazdan sonra AGENTS.md kural 3: `python tools/as2c/tests/run_tests.py` tümü geçmeli.
Oyunlara dokunulmaz; `all_games.py check` en sonda bir kez koşulur (uzun sürer).
Bittiğinde `audit/OPEN_WORK.md`'ye yeni açık maddeler (varsa) ve bu plana bağlantı yazılır.
