# FlashPorter mimari hedefleri ve planı

**Tarih:** 7 Aralık 2026 · **Güncelleme:** 9 Aralık 2026 (son doğrulama: **1128/1128 test geçti**, Canabalt check ok; 8 Aralık: baseline 0/13 fark, 23 oyun check 0 hata) · **Durum:** P1 (CI iş akışı, strict mod, `As3Array` sertleştirmesi) uygulandı ve
doğrulandı. P2'den API uyumluluk raporu (`tools/api_report.py`), `port.json` şema denetimi
(`tools/game_schema.py`) ve `all_games.py`'de Flixel otomatik algılamasının kaldırılması uygulandı.
P3'ten `wb_assign` semantikleştirmesi uygulandı (üretilen C Canabalt'ta birebir aynı; o gün 1034/1034 test).
Ortam zinciri (`_penv->x`, `_penv->up->x`) de kapsandı: Fearless ve Kingdom yeniden üretimde commit'lenmiş C ile aynı.
P3'ten GC/runtime katman ayrımının ilk dilimi uygulandı: `as3/` Flash kaynakları olmadan derlenip
bağlanıp çalışıyor ("standalone" kontrolü).
P2'den Flixel durum tutkalı ilk dilimi uygulandı: `PORT_STATE` artık `FlxG` anmıyor; `PortHooks_state`
varsayılanı oyunun `port.json` "hooks"undan üretiliyor (23 oyun geçirildi).
P3'ten `add_c_headers` sertleştirmesi uygulandı: C derleyicisini hakem alan "headers" kontrolü ve
onun bulduğu ayrıştırıcı düzeltmeleri.
P2'den BitmapData durum tablosu, debug invariant'ları (`BitmapData_check`, `-DFLASH_BITMAP_CHECK`) ve
kombinasyon matrisi (`@bitmap_matrix`, 9 vaka; CPU yolu = kayıtlı GPU listesi) uygulandı.
**Kaynak:** üç mimari raporun birleştirilmiş, düzeltilmiş ve koda karşı doğrulanmış hali.

**Durum işaretleri:** **[var]** zaten mevcut · **[eksik]** doğrulandı, eksik/yanlış ·
**[çözüldü]** kodda yapıldı ve doğrulandı · **[hedef]** henüz doğrulanmadı · **[doğrulanamadı]** kanıt yok

**Kanıt tabanı [ölçüldü, 9 Aralık 2026]:** `python tools/as2c/tests/run_tests.py` → **1128/1128
test koşusu geçti** (ana ağacın `build/` dizini başka bir koşu tarafından kilitli olduğu için ayrı
bir kopyada). `T_Embeds`, `T_JooIs`, `T_RegExp`, `T_ApplicationDomain`, `T_BitmapFill`,
`T_FieldWrite`, `T_TextField`, `T_Spectrum`, `T_TextChars`, `tools`, `api`, `standalone`,
`3ds compile` ve `canabalt check` geçiyor.

---

# Bölüm I - Bugünkü mimari (kod düzeyinde)

Satır numaraları ve dosya boyutları 9 Aralık 2026'daki ağaçtan ölçüldü; kod değiştikçe yenilenmeleri gerekir.

## 1. Genel akış

```
oyunun AS3 kaynağı + kendi Flixel'i + AS3 kütüphanesi (tools/as2c/lib)
        │  parse.py (tokenizer + parser)
        ▼
   AST (Node)  ──  model.py: World / ClassInfo / Member (C header'larından motor tipleri)
        │  emit.py: her ifade → E(C metni, AS3 tipi, C tipi) → C
        ▼
generated/game/gen/*.c + gen.h + reflect.c + classes.c + gen_report.txt
        │  port.py build (devkitARM / host derleyici)
        ▼
build/translated/{3ds,host}/... → .3dsx / .cia  ──  platform/flash + platform/3ds
                                                  (Flash Player rolü + GPU oynatıcı)
```

Ölçek [ölçüldü, 9 Aralık 2026]:

| Parça | Büyüklük |
| --- | --- |
| `tools/as2c` çevirici | 17 Python dosyası (9 Aralık 2026; bölünme sürüyor) |
| `as3/` çalışma zamanı + GC | 12 dosya (.c/.h), 15 394 satır |
| `flash/` Flash katmanı | 15 dosya (.c/.h), 8 952 satır |
| `platform/` | 3ds 4 649 + common 1 005 + flash 3 549 + host 554 satır |
| `tools/as2c/lib` (AS3 ile yazılmış Flash parçaları) | 207 dosya, 10 386 satır |
| Test senaryoları | 223 `T_*.as`, toplam 14 351 satır |
| 23 oyunun üretilmiş C'si | ≈ 1,34 milyon satır (`generated/game/gen/*.c`; en küçük helloworld 36 658; en büyük snailiad 236 059) |

## 2. Çevirici: `tools/as2c`

**Dosyalar ve sorumlulukları:**

| Dosya | Ne yapar |
| --- | --- |
| `as2c.py` | Komut; dünya kurulumu, sıra, rapor (`gen_report.txt`) |
| `parse.py` | Tokenizer (yorum, XML literal, regex literal) + recursive descent parser |
| `model.py` | `World`/`ClassInfo`/`Member`; AS3 tarafı ve C tarafı (`add_c_headers`) |
| `names.py` | Sınıfları tam paket adıyla çözme |
| `emit.py` | AST → C: ifade/çağrı; `Emitter` grupları `emit_*.py` dosyalarında |
| `emit_classes.py` | Sınıf üretimi: alanlar, static'ler, sanal tablo (GVT), arayüz kontrolleri |
| `emit_types.py` | Tip sistemi: AS3 tipi → C tipi, dönüşümler (`E` ikisini taşır) |
| `emit_stmt.py` | Deyimler (`s_*`): blok, döngü, switch, try/catch, etiket |
| `emit_opt.py` | Üretilen C'nin optimizasyonları (site cache'leri, XML listeleri, sayı bölme...) |
| `emit_base.py` | Grupların paylaştığı `E`, C kontrol yığını, küçük yardımcılar |
| `emit_config.py` | `CONFIG::name` derleme sabitleri (`port.json` "config") |
| `flash_api.py` | Flash API kaydı (`tools/api_registry/flash_api.json`) ve raporlar |
| `reflect.py` | Ada göre erişim tabloları (`reflect.c`), sınıf listesi (`classes.c`) |
| `texts.py` | `port/texts.json` oyun metinlerini değiştirme |
| `players.py` | Oyun kodu içindeki swf oynatıcı çözümü |
| `emit_calls.py` | Çağrılar: bağımsız değişken sırası ve dönüşümleri, metot çözümü, callback'ler, varsayılan bağımsız değişkenler |
| `emit_expressions.py` | İfadeler (`x_*`): bir AS3 ifade düğümünden `E` (C metni, AS3 tipi, C tipi) |

**Komut satırı** (`as2c.py:157-187`): `--src`, `--library` (**zorunlu**, `:160`; tekrarlanabilir; eski
ad `--flixel` gizli takma ad olarak kabul edilir), `--out`, `--skip`,
`--roots`, `--only`, `--trace`, `--texts`, `--engine`, `--strict`. `port.py`, as2c'yi her zaman
`--strict` ile çağırıyor (port.py `cmd_gen`, `:699`).

**Kurulum sırası** (as2c.py): dil yerleşikleri → C header'ları (`as3.h`, `flash/*.h`,
`as3rt.h`) → Flixel kaynak ağacı → AS3 kütüphanesi (`lib`) → native bildirimler (`lib_native`) →
oyun kaynağı → metin tablosu → oyuncular → `keep_linked` (`--roots` varsa) veya `keep_used_library`
→ bağlama (kalıtım, sanal tablolar).

**Sınıf üretimi** (as2c.py): her sınıf için `emit_class`; `gen.h` (typedef'ler, GVT
başlığı, `#define`'lar, arayüz kontrolleri), `reflect.c`, `classes.c`. Bir sınıf çökerse raporlanır
ve devam edilir.

**`E` modeli** (`emit_base.py`): `c` (C metni), `t` (AS3 tipi), `ct` (C tipi), `kind`
(`class`/`method`/`super`/`assign`/`setter`), `val`.

**`emit.py` ve gruplarının sorumluluk haritası** (`emit_types.py`, `emit_stmt.py`, `emit_opt.py`,
`emit_base.py`; ana gruplar):

| Grup | Temsilci fonksiyonlar |
| --- | --- |
| Tip sistemi ve dönüşüm (`emit_types.py`) | `ctype`, `is_ptr`, `to_elem`, `default_value`, `conv`, `box_fn`, `as_bool` |
| Ad çözümleme / üyeler | `name`, `lookup_local`, `static_member`, `member_of`, `null_checked`, `class_value` |
| İfadeler | `expr` + `x_*` (Num, Str, Regex, Array, Object, XmlLit, FunctionExpr, Cond, Unary, Binary, Member, Attr, Descend, Filter, Index, Assign, Call, New...) |
| Çağrı çözme | `call_args`, `callback_fits`, `callback`, `resolve_method`, `method_call`, `global_call`, `builtin_method_call` |
| Optimizasyon geçişleri (`emit_opt.py`) | `site_caches`, `push_rect`, `xml_lists`, `bool_sites`, `ffdec_flag_ternary`, `stable_target`, `hoist_vars`, `split_numbers` |
| Deyimler (`emit_stmt.py`) | `stmt` + `s_*` (Block, If, While, DoWhile, For, ForIn, Switch, Return, Labelled, Break, Continue, Throw, Try, LocalFunction, VarDecl) |
| Try / etiket yönetimi | `try_leaves`, `leave_tries`, `begin_label`, `end_label` |
| Kapanışlar | `nested_functions`, `setup_env`, `emit_nested`, `arguments_lines`, `owned_string` |
| Sınıf/üye üretimi | `emit_class`, `emit_function`, `field_inits`, `emit_statics`, `static_is_const`, `gvt_init`, `field_thunk`, `emit_gvt_header/dispatch`, `emit_interface_checks` |
| Bellek bariyeri | `wb_assign` |

## 3. Çalışma zamanı: `as3/as3rt.c` (5 405 satır)

Bölümler: teşhis (49) · sayılar ve string'ler (313) · `Any` (1362) · Array (1623) ·
Vector sınırları (1708) · Object-as-dictionary (2682) · Function değerleri (2904) ·
NativeWeak (3443) · Math fonksiyonları değer olarak (3633) · XML/E4X (`as3xml.c`; işaretçisi 3692) ·
ByteArray (`bytes.c`; işaretçisi 3694) · reflection (3696) · sınıf nesneleri ve prototipler (4045) ·
çevrilmiş kod için küçük yardımcılar (5283) · `Math.random` (5377).

**Temel temsiller** (`as3rt.h`):

- `Any`: 16 bayt - `tag` (undef/null/bool/num/str/obj/class/point/rect/raw), 7 bayt pad, 8 baytlık union.
- `AnyBox`: listede bir öğe 8 bayt. Number bitleri `ANYBOX_FLIP` ile XOR'lanır; diğer değerler
  `(tag << 47) | pointer`. 3DS'te işaretçiler 32-bit, PC'de kullanıcı alanı 2^47'nin altında.
- `As3List`, `As3Dict` (ekleme sırası korunur), `As3Xml`, `As3Closure` (nesne, metot).
- Dinamik erişim `dyn_get`/`dyn_set`/`dyn_callv`; çağrı yerleri son sınıf/alanı hatırlar (`As3DynSite`).
- String'ler UTF-8, konumlar UTF-16 birimi sayar; yalnız kalmış surrogate WTF-8 olarak korunur.

## 4. Çöp toplayıcı: `as3/as3gc.c` (4 372 satır)

Bölümler: küçük blok havuzu (386) · işaretleme (1890) · bir toplama: mark_begin, kökler, işaretleme
(2152) · nursery (3000) · teşhis (3801) · census (`as3gc_census.c`: 10).

Mekanizmalar [var]:

- 8 baytlık `GcHeader` (boyut + bayraklar); büyük bloklarda ayrıca `GcBig` (finalizer, magic).
- Havuz: boyut sınıfları, 8 baytlık header, lazy sweep; büyük bloklar malloc'tan.
- İki uçlu heap: havuz süper blokları heap'in tepesinden, malloc aşağıdan (3DS'te sbrk sınırı).
- Konservatif mark & sweep; kökler global veri + yığın.
- Artımlı işaretleme: dilimler halinde, yazı bariyeri (`as3_gc_shade`), store buffer, kartlar.
- Nursery/nesilsel: genç bloklar, minor toplama, remembered set.
- Zayıf hücreler (`AS3_GC_WEAK`), finalizer tablosu, OOM kurtarma, `AS3_GC_VERIFY` ile tam işaretleme karşılaştırması.
- Teşhis: `FLASH_CENSUS`, `as3_gc_why_alive`, `referrers`, `root_path`.

## 5. Flash katmanı

**`flash/flash.c` (2 927):** Matrix (7) · BitmapData (56) · PACKED pixels (137) · gömülü resimler
(1402) · stereo ayna (1795) · gömülü metin dosyaları (2715) · değer yapılarının metni (2890).
`Math.random` `as3rt.c`'ye taşındı (5 340). `BITMAPDATA_FIELDS` 67 alan (ayrıntı: plan 2.4).

**`flash/gpu.c` (2 403):** kamera tamponuna yazılan çizimleri komut olarak kaydeder:
`GpuCmd` (`gpu.h:40-62`) - op (FILL/IMAGE/REFLECT/MOSAIC/MATRIX), blend, hedef, kaynak, kırpma,
dönüşüm matrisi, tint, renk, bölgeler (`GpuSeg` parçaları: DisplacementMapFilter için şeritler),
sağ göz resmi. `GpuList` ayrıca `filterAt` (ColorMatrix sınırı) ve 8 adet 4x5 matris tutar.
Dosyanın sonunda CPU referans oynatıcı (2030) - PC resimleri için.

**Diğer:** `raster.c` (766), `filters.c` (409), `text.c` (348), `geom.c` (174), `sound_backend.c` (175).

## 6. Platform katmanı

- `platform/3ds/gpu.c` (2 997): Citro2D/Citro3D oynatıcı - profil (32), texture sayfaları (82;
  GPU limiti 1024 px), render hedefleri (921: göz başına sahne + GPU surface'ları), tek komut çizimi
  (1478), okunurken birleştirilen yüzeyler (2300).
- `platform/3ds/`: `media.c` (892, ses), `plays.c` (263, kayıt/oynatma), `asynclog.c` (226), ekran.
- `platform/flash/main_3ds.c` (1 307): 3DS programı - üst ekran sahne (400x240 SHOW_ALL veya odak
  penceresi), alt ekran 4/5 ölçek fare, tuş eşleme, SD dosyaları (`*.sol`, `runtime.log`, `autotest.txt`).
- `platform/flash/flash_port.c` (1 520): Flash Player rolü - stage, olaylar, kareler, üst ekran
  odak penceresi (601), `Flash_command` testleri (1288).
- `platform/flash/host_main.c` (485): PC koşucusu.

## 7. Oyunlar ve portlama

23 oyun (bkz. `games.txt`); her biri kendi deposunda: `original` (AS3 kaynak + asset), `generated/`,
`port/` (elle yazılmış C override'ları), `engine/` (motor kopyası), `flashporter.lock`, `home/`
(simge/banner), `release/*.cia`, `tests/play.txt`.

Üretilmiş C boyutları (`generated/game/gen/*.c`): helloworld 36 658 satır/124 dosya · canabalt 52 725/250 ·
kingdom 57 656/228 · fearless 92 895/373 · levelup 101 294/494 · anodyne 114 784/304 ·
snailiad 236 059/855.

`port/` dosya sayısı: anodyne 47, snailiad 24, levelup 15, kingdom 9, fearless 7,
robotwantskitty 7, blockscometh 5, canabalt 4, mode 4; diğerlerinde 1-2.

## 8. Test altyapısı

221 `T_*.as` senaryosu. Kapsam grupları: dil (Arrays, Closures, Classes, Control, Equality, Errors,
IntMath, Labels, Vector, Utf16...), Flash API (Display, Events, Text, Xml, ByteArray, Sound,
SharedObject, Loader...), GC (GcMove, Nursery*, BlockSizes, WeakListeners, Holes...), oyun
(Flixel, Game, Kingdom), fuzz (Fuzz1-24, FuzzStr1-12), tarama (Scan*), Jangaroo dil testleri (Joo*).

Her senaryo şu varyantlarla koşar: normal · [collector stress] · [incremental] · [nursery] ·
[nursery+marking]; ayrıca sanitizersız `pool` derlemesi ve C senaryoları (dspadpcm, relief,
override, headers...). 3DS koşusu `--3ds` ile Azahar'da.

---

# Bölüm II - Plan

## 0. Sorun envanteri

| # | Sorun | Kanıt (dosya:satır) | Şiddet |
| --- | --- | --- | --- |
| 1 | CI'da otomatik test yok | (eklendi) `.github/workflows/tests.yml` | P1 |
| 2 | Strict mod çevrilemeyen ifadeyi hata saymıyor | (çözüldü) `as2c.py --strict`: `AS2C_TODO` ve `missing_c` de hata (`--allow-todo` eski davranış) | P1 |
| 3 | `As3Array` büyümesi 32-bit'te taşıyor | (çözüldü) `as3/as3.h:404-425` (`as3_size_mul` 65); yol `as3/as3rt.c:1883` | P1 |
| 4 | Flixel tutkalı çekirdekte | `port_hooks.h`, `flash_port.c`, `all_games.py`, `as2c.py` (`--library`) | P2 |
| 5 | `port.json` şemasız, sürümsüz | (kısmen) `tools/game_schema.py` var; sürüm alanı yok | P2 |
| 6 | API envanteri dağınık; uyumluluk raporu yok | `missing_flash_api.csv` (74 kayıt), `gen_report.txt` | P2 |
| 7 | BitmapData durum makinesinin invariant'ları yok | `flash/flash.h:148-212, 251-302` | P2 |
| 8 | Yazı bariyeri kararı C metninden | (çözüldü) `tools/as2c/emit.py:700` (`wb_assign` `into_block` alıyor) | P3 |
| 9 | C header analizi regex tabanlı | `tools/as2c/model.py:353` (`PROTO_RE` 66, `FIELD_RE` 69) | P3 |
| 10 | GC/runtime Flash sınıflarını tanıyor | (büyük ölçüde çözüldü) `as3gc.c:2484`, `as3rt.c:5369` | P3 |
| 11-12 | `emit.py` 1932, `as3rt.c` 5405, `as3gc.c` 4372 satır | - | P4 |
| 13-16 | `floor` makrosu, bayat yorum, ölü `splice1`, sınırlı `As3String_match` | `as3.h:661-695` (`floor` ve `splice1` kaldırıldı) | hızlı |
| 17 | ByteArray UAF iddiası | audit kayıtlarında bulgu yok | doğrulanamadı |

## 1. P1 - Hemen yapılacaklar

### 1.1 CI test iş akışı

**Sorun [eksik]:** 1113 testlik paket push'ta çalışmıyor. `run_tests.py` (3 650 satır) argümanları
`sys.argv` ile okuyor: `--3ds`, `--no-asan`, test adı. Paralellik `PORT_JOBS` ile (`:2548`).

**Nasıl yapılır:**

1. `.github/workflows/tests.yml`: `pc` işi (`windows-latest`) - checkout, Python, `run_tests.py`;
   `3ds` işi (`ubuntu-latest`, devkitPro) - yalnız 3DS derleme kontrolü için bir bayrak ekle
   (bugün bu adım varsayılan koşunun parçası).
2. `actions/cache` ile `tools/as2c/tests/build` (anahtar: kaynak + derleyici sürümü).
3. Başarısızlıkta çıktıyı artifact yükle.

**Kabul:** Her push/PR 1113 testi çalıştırır; bilerek bozulan test kırmızı olur.
**Risk:** İlk derleme süresi uzun; cache ile azaltılır. devkitARM'nin CI kurulumu ayrı karar.

### 1.2 Strict modun eksikleri hata sayması

**Sorun [çözüldü]:** `as2c.py:393` artık `w.errors`, `w.source_errors`, `failed` ile birlikte
`em.todos` ve `em.missing_c` üzerine de duruyor (`--allow-todo` eski davranışı verir). `port.py:699`
as2c'yi her zaman `--strict` ile çağırıyor.

**Ölçüm [8 Aralık, o gün]:** 23 oyunun tamamında `AS2C_TODO: 0`, `missing_c: 0`, çöken sınıf 0, parse
hatası 0 → düzeltme hiçbir oyunu kırmadı.

**Yapılan:** koşula `em.todos or em.missing_c` eklendi; hata mesajında dosya/satır/sınıf/metot ve
AS3 ifadesi var (`emit.py` tuple tutuyor); `--allow-todo` bayrağı; `run_tests.py`
"tools" kontrolünde TODO'lu küçük bir örnek.

**Kabul:** Strict'te TODO'lu çeviri exit 1; TODO'suz çeviri değişmemiş.

### 1.3 `As3Array` büyümesinin 32-bit'te taşması

**Sorun [çözüldü] - bu planın kendi bulgusu:** `as3/as3.h:404-425` artık sarmayı denetliyor:

```c
uint32_t capacity = a->capacity ? a->capacity : 8;
while (capacity < length) {
    if (capacity > UINT32_MAX / 2) { /* doubling would wrap (a length over 2^31): the exact length is the last try */
        capacity = length;
        break;
    }
    capacity *= 2;
}
size_t bytes;
if (!as3_size_mul(capacity, sizeof(void *), &bytes)) {
    as3_gc_no_room(capacity); /* the 32-bit size_t cannot hold it (a length over 2^29 items) */
}
```

3DS'te `size_t` 32-bit: `capacity = 0x40000000` için `capacity * 4` sıfıra sarardı → 0 baytlık blok
tahsis edilip ~4 GB `memset` → heap bozulması. PC'de (64-bit) 16 GB tahsis başarısız olup `abort()`
ederdi - hata yalnız konsolda görünürdü.

**Erişim yolu [doğrulandı]:** `as3rt.c:1883` `list_sync()`: `As3Array_set_length(a, l->length)`;
`l` AS3 listesidir, uzunluğu AS3 kodundan gelir.

**Yapılan:** `as3_size_mul` yardımcısı (`as3.h:65`); döngüde sarma kontrolü; tahsis boyutu yardımcıyla;
başarısızsa mevcut OOM yolu. `Array` listeleri de yardımcıyı kullanıyor (`as3rt.c:1665, 1689`); `Vector`
ve `ByteArray` büyüme noktaları ayrıca denetlenmeli. Test: C senaryosu `@array_grow`
(`run_tests.py:491-506`): `as3_size_mul` taşması ve `As3Array_set_length` sarma yapmadan büyüyor.

**Kabul:** Aşırı uzunluk isteği heap bozmadan temiz hata verir; test paketi değişmemiş.

## 2. P2 - Framework bağımsızlığı, yapılandırma, API uyumluluğu

### 2.1 Flixel tutkalını çekirdekten çıkarmak

**Sorun [eksik] (doğrulandı):**

| Yer | Ne yapıyor |
| --- | --- |
| `port_hooks.h:35-51` | `PORT_STATE(T)` artık `PortHooks_stateOf`/`PortHooks_state` üzerinden gider (varsayılanı port.json "hooks"undan üretilir); doğrudan `FlxG__game` erişimi yok |
| `flash_port.c:601` | odak penceresi `Flash_game.focus` ile; `Flash_flixelState()` kaldırıldı |
| platformda `FlxG` | 13 eşleşme (`flash_port.c` 5, `flash_port.h` 5, `port_hooks.h` 2, `script.h` 1); `FlxG__game` sembolü artık anılmıyor |
| `all_games.py:29-34` | `games.txt` okunur, `port.json`'u olan klasör oyundur; `has_actionscript()` kaldırıldı |
| `port_override.py` `FLIXEL25` | (kaldırıldı) `PortHooks_layer` sarmalayıcıları artık `port.json` `"layers"` |
| `flixel25/` | (kaldırıldı, 8 Aralık) yerine `port.json` `"layers"` + `tools/port_layers.py` |
| `as2c.py:160` | `--flixel` zorunluydu → artık `--library` (tekrarlanabilir; eski ad takma ad) |

**Nasıl yapılır:**

1. `port.json` şeması (2.2) ile `libraries`, `documentClass`, `assets`, `platform` alanları;
   `--flixel` yerine tekrarlanabilir `--library <dizin>` (yapıldı: 7 Aralık, eski ad gizli takma ad).
2. `all_games.py`'deki metin araması silinir - `port.json`'u olan klasör oyundur.
3. `port_hooks.h`'ye genel kancalar: `PortHooks_state()`, `PortHooks_focus()`,
   `PortHooks_buttonPoint(...)`, `PortHooks_cursorHide(...)`, `PortHooks_traceRow(...)`.
   Platform `FlxG` adını anmaz.
4. Flixel bilgisi (FlxG'den durum) opsiyonel AS3 kütüphanesinde (`glue/flixel/`) yaşar - sıradan
   çevrilen AS3; `port.json`'da listelenirse bağlanır, yoksa hiç derlenmez. Çekirdek onu tanımaz.
5. (yapıldı) `port_override.py`'deki `FLIXEL25` kontrolü kalktı; "layer" bildirimi genel oldu
   (sarmalanacak fonksiyon + taban adı).
6. (yapıldı) `flixel25/` kaldırıldı; katman sarmalayıcıları `port.json` `"layers"` ve `tools/port_layers.py` ile üretiliyor.

**Kabul:** Çekirdekte `Flx` içeren tek isim yok (`grep -r Flx`); Flixel harici kütüphane olarak
listelenince özel muamele olmadan derlenir.
**Risk:** Alt ekran menüleri, odak, tuş eşleme - görsel (PC + Azahar) karşılaştırma olmadan kabul edilmemeli.

**Kalan Flixel kalıntıları (7 Aralık değerlendirmesi; sonra ele alınacak):**

| Yer | Ne |
| --- | --- |
| `flash_port.c` `find_button` | Flixel düğme ağacını dolaşıyor (`label.text`, `members`) |
| `flash_port.c` `cursor_hide` | `FlxG.mouse` imlecinin iç alanları (`_cursor`, `ImgDefaultCursor`, `alpha`) |
| `port.json` `"layers"` + `port_layers.py` | (8 Aralık: `flixel25/` ve `FLIXEL25` kaldırıldı) çizim fonksiyonlarını saran genel katman mekanizması, oyunun yapılandırmasıyla |
| `port.py` `tr_sources()` | kütüphane belirtilmemişse `FlxG.as` arıyor, yoksa standart Flixel 2.55 (uyumluluk varsayılanı) |
| `texts.py` yardım metni | (kaldırıldı) "the game's and its Flixel's code" ifadesi |

Değerlendirme: hepsi kaldırılabilir. `find_button` ve `cursor_hide` Flixel'in UI/imleç iç yapısını
bildikleri için en doğal olarak oyunun `port/` kodunda ya da yapılandırmada yaşar. Oyunların kendi
kaynakları Flixel kullanmaya devam eder - bu bir bağımlılık değil, oyunun kendisidir; hedef motorun
hiçbir framework'ü tanımamasıdır.

### 2.2 `port.json` şeması

**Sorun [eksik]:** `port.py:50-51` serbest JSON okuyor. Fiilen kullanılan anahtarlar: `translated`
(`src`, `flixel`, `skip`, `trace`, `document.class/width/height/color/frameRate`, `keep`),
`3ds` (`keys`, `touch`, `screens`, `focus`), `azahar_sdmc`, `asset_root`.

**Nasıl yapılır:** `tools/game_schema.py` ile şema (`schemaVersion`, `libraries`, `documentClass`,
`sourceRoots`, `assets`, `platforms`, `input`, `focus`, `texts`, `dataRoot`); eski alanlar geriye
dönük okunur; `port.py doctor` uyarır; şema sürümü `flashporter.lock`'a girer; 23 oyun tek
script ile dönüştürülür (gözden geçirilebilir diff).
(Yapıldı, 7 Aralık: doğrulayıcı `tools/game_schema.py`; 23 oyunun `port.json`'u doğrulandı. Hiçbirinde
`translated.flixel` yoktu - çerçeve kaynakları varsayılan keşifle bulunuyor - ve `translated.libraries`
desteği hazır duruyor. `font_sizes`, `hooks`, `layers` ve bilgilendirici `original_commit` şemaya
tanındı. `port.json`'da bir `schema` sürüm alanı yok; Lock'a şema sürümü yazma henüz yapılmadı.)

**Kabul:** Yeni oyun yalnız `port.json` ile yapılandırılır; eski oyunlar uyarısız çalışır.

### 2.3 API Registry ve uyumluluk raporu

**Sorun [eksik]:** Envanter dağınık:

- `tools/api_registry/missing_flash_api.csv`: **74 kayıt**; sütunlar `class,priority,status,used_by_games,notes`.
  Örnekler: `flash.utils.Proxy` (High, 11 oyun), `SimpleButton` (5 oyun), `StyleSheet`, `TextRenderer`,
  `TextSnapshot`, `GraphicsPath`, `GraphicsBitmapFill`. (Eski belgelerdeki 219 sayısı bu dosyayla uyuşmuyor.)
- `gen_report.txt`: bağlanmayan sınıflar, dinamik sınıf aramaları, tanımsız adlar, TODO, eksik motor
  fonksiyonları, dinamik üye adları (canabalt 50 ... snailiad 597).
- `AS2C_TODO` nedenleri.

**Nasıl yapılır:**

1. `tools/api_registry/flash_api.json`: sınıf, paket, üye, tür, imza (parametre + varsayılanlar,
   dönüş), kalıtım, `since`, `status` (implemented/partial/stub/unsupported/platform-limited),
   `platforms`, `note`, `tests`. (Yapıldı, 7 Aralık: `build.py` üretiyor; üye düzeyi ve imzalar
   henüz yok - durum sınıf düzeyinde, şema genişlemeye açık.)
2. Başlangıç verisi: mevcut CSV + `lib` AS3 kaynakları + `gen_report` otomatik içe aktarılır.
   (Yapıldı: sınıflar `lib`/`lib_native`/`flash/*.c`'den, eksikler CSV'den, oyun kullanımı her oyunun
   `gen_report.txt`'sinden, test referansları `T_*.as` kaynaklarından.)
3. `run_tests.py` "api" kontrolü: her `implemented` üyenin geçen testi olmalı.
   (Yapıldı: kontrol beş durumdan her birinin kanıtını ve envanter kapsamını denetliyor. Bugünkü
   durum: 170 implemented (1734 üye), 39 partial - kaynak tanımlıyor ama envanter "eksik" diyor,
   çözülmedi - 29 unsupported.)
4. `model.py` kayıtlı olmayan üyeyi tanıdık sanmasın; `AS2C_MISSING_API(...)` üretsin
   (strict'te hata, permissive'de uyarı).
5. Dinamik yollarda çözülemeyen ad `as3_api_unsupported(name)`'e: bir kez uyar (kayıt tablosu),
   sonra `undefined` veya kontrollü `Error` - sessiz no-op yok.
6. `gen_report.txt`'ye API kullanım bölümü; `tools/api_report.py` bütün oyunları birleştirip
   etki sıralaması yazsın.
7. Placeholder'lar yalnız başvurulunca derlensin (as2c zaten kullanılan lib sınıflarını bağlıyor).
8. Stub → implemented ancak test yeşil olunca.

**Kabul:** Oyun başına tek bakışta uyumluluk raporu; eksik API'lerin oyun etkisi sıralı.

### 2.4 BitmapData durum tablosu, invariant'lar, kombinasyon testleri

**Sorun [eksik]:** `BITMAPDATA_FIELDS` (`flash.h:148-212`) 67 alanı tek durum makinesinde tutuyor:

| Grup | Alanlar (örnek) | Yöneten |
| --- | --- | --- |
| Kimlik/kopya izi | `serial`, `copyFrom`, `copyFromGen`, `copyGen`, `copyKey[6]` | `flash.c` copyPixels |
| Çekirdek | `width`, `height`, `transparent`, `disposed` | ctor / dispose |
| Piksel depolama | `pixels`, `gen`, `lazyColor`, `packed`, `packSlot/packGen/packIdle/packSeen/packAgain/packNever`, `packedOld/packedOldGen`, `solid/solidColor/rowsGen` | `BITMAP_PIXELS`, `BitmapData_packIdle` |
| Görünüm (COW) | `viewPixels`, `viewStride/viewX/viewY`, `pixelsShared`, `viewUnshares`, `viewSlot`, `viewOf`, `viewPacked` | `BitmapData_unshare`, `BITMAP_OWN` |
| GPU kaynağı | `gpu`, `gpuGen`, `gpuLost`, `gpuSurface`, `gpuView`, `gpuSparse`, `gpuSeed`, `gpuAuto`, `gpuNoAuto`, `gpuEarly`, `stageCanvas`, `gpuWhole`, `gpuLostTimes` | `platform/3ds/gpu.c` |
| Gösterim izleme | `shownGen`, `shownChanged`, `shownFrame`, `changedFrame`, `backTimes`, `backQuiet`, `backFrame` | `flash/gpu.c` |
| Render cache/alias | `recGen`, `shownRec`, `gpuAlias`, `aliasFrame`, `aliasAt`, `aliasEpoch` | `flash/gpu.c` |
| CPU/GPU eşitleme | `cpuState` (0 eski, 1 surface resmi, 2 daha yeni), `cpuEpoch`, `cpuPatch`, `gpuReadFrame` | `BITMAP_READ`, `BITMAP_WRITTEN` |
| Ertelenmiş CT | `ctPending`, `ctMul[4]`, `ctFrame` | `BITMAP_SETTLE` |
| Stereo | `stereoTwin` | `platform/3ds` |

**Kullanım [ölçüldü, 9 Aralık]:** SETTLE 33, PIXELS 47, WRITTEN 30, OWN 7, READ 5 (`flash/`, `platform/`, `as3/` kaynaklarında).

**Durum kuralları (koddan çıkarıldı, 7 Aralık; `BitmapData_check` bunları denetler):**

- `pixels`, `viewPixels`, `packed`: `pixels` doluysa diğer ikisi boş; `viewPixels` ile `packed` aynı anda dolu olamaz (bir görünüm asla paketlenmez, `packIdle` görünümleri atlar).
- `viewPacked` yalnız `viewPixels` varken anlamlıdır; `viewOf` ile `viewPixels` birlikte oluşturulur ve birlikte temizlenir (`flash.c:236-241, 511, 557, 606, 1622`).
- `packSlot` / `viewSlot`: listenin indeksi + 1; liste swap-with-last tutuyor, yani `packList[slot-1] == bd` her zaman doğru (`flash.c:145-217, 240`).
- `gpuAuto` ise `cpuState` ∈ {0 eski, 1 surface resmi, 2 daha yeni}.
- `disposed` hiçbir şeyi garanti etmez: `dispose()` GPU listesi bitene kadar erteleyebilir; `dispose_now` pikseli NULL'lamaz, 1 piksellik blok koyup boyutu sıfırlar (`flash.c:591-616`).
- `rowsGen == gen + 1` ise her satır tek renk bilinir (`BitmapData_rowsUniform`).

**Nasıl yapılır:**

1. Envanteri tamamla: her alanın değer kümesi + kim değiştiriyor. (Yapıldı: yukarıdaki durum kuralları.)
2. `BitmapData_check(bd, "yer")` (yalnız debug/ASAN): `gpuAlias`, `ctPending`↔`gen`,
   `pixelsShared`↔`pixels/viewPixels`, `gpuAuto`↔`cpuState/cpuEpoch`, `disposed` kuralları;
   makro sınırlarında çağır. (Yapıldı: `flash/flash.c`, `-DFLASH_BITMAP_CHECK`; `@bitmap_check`
   negatif testi imkânsız bir durumun yakalandığını kanıtlar. `disposed` kuralı bilerek yok:
   `dispose_now` pikseli NULL'lamaz.)
3. Kombinasyon matrisi: oluştur / GPU'ya çiz / geri oku / kopyala / dispose / pack / paylaş;
   CPU yolu (referans) ile GPU yolu aynı pikseli vermeli. (Yapıldı: `@bitmap_matrix`, 9 vaka - düz yazım,
   tam kopya, view + COW, ölçekli çizim, renk dönüşümü, karışım modu, paketlenmiş kaynak, mergeAlpha,
   kaynağın bekleyen komut varken dispose edilmesi; CPU resmi ile kaydedilmiş GPU listesinin oynatımı
   piksel piksel aynı.)
4. Merkezî erişim yalnız tablo gerçek çelişki gösterirse; makrolar hız için kalır.

**Korunacak [var]:** lazy allocation, palette packing, COW, GPU batching, otomatik surface,
deferred CT, texture cache, GPU alias, stereo.
**Kabul:** Geçersiz durum debug'da yakalanır; yeni API için tablo yeterli.

## 3. P3 - Derleyici ve katman sağlamlaştırması

### 3.1 `wb_assign` kararının semantikleştirilmesi

**Sorun [çözüldü]:** `emit.py:700` `wb_assign(target_c, ct, value_c, into_block)` barrier kararını artık
C metninde `"->"` aramadan değil, çağıranın AST'den türettiği `into_block` ile veriyor. Çağrı yerleri:
`emit_classes.py:145, 160, 456`, `emit_expressions.py:706, 732`, `emit_stmt.py:170`; nesne alanı,
kapanış ortamı ve liste öğesi `True`, yerel/global hedef `False`.

**Kabul:** Karar semantik özelliğe dayanır; test paketi + 23 oyun geçer. (`T_GCBarrier` eklenmedi.)

### 3.2 `add_c_headers` sağlamlaştırması

**Sorun [eksik]:** `model.py:353` C header'larını regex ile ayrıştırıyor: `PROTO_RE`
(`:66`, prototipler), `FIELD_RE` (`:69`, struct alanları), `split_params` (parantez derinliği), `parse_param`
(`(*fn)(...)` fonksiyon işaretçisi), `norm_ctype`, `_FIELDS` makroları, typedef struct/enum/union.
Yeni bir C biçimi sessizce kaçabilir (yanlış parametre sayısı → yanlış C çağrısı).

**Nasıl yapılır:** desteklenen C alt kümesi belgelenir; `run_tests.py` "headers" kontrolü her
başlığın ayrıştırılabildiğini ve her prototipin yakalandığını doğrular; regex'ler kademeli olarak
küçük bir bildirim ayrıştırıcısıyla değişir; `sizeof`/offset doğrulama testleri eklenir.
(Yapıldı, 7 Aralık: "headers" kontrolü C derleyicisini hakem olarak kullanıyor - ayrıştırılan her
prototip için o tipte bir fonksiyon işaretçisi ataması, her alan için `offsetof`; her `*_FIELDS`
makrosu ve typedef struct'ın okunduğu da denetleniyor. Kontrolün bulduğu ve düzeltilenler:
dizi parametresi `T ad[N]` artık `T *, ad`; `typedef struct` gövdesi süslü parantez dengesiyle
bulunuyor (iç içe `union` yüzünden `Any`'nin alanları kayboluyordu); iç içe birleşim üyeleri dış
yapının alanı sayılmıyor; ölü bir döngü kaldırıldı. Regex'ler korundu, artık kontrolün altında.)

### 3.3 GC ve runtime'ın Flash sınıflarından ayrılması

**Sorun [büyük ölçüde çözüldü]:** `as3gc.c:2484` `young_kind()` teşhis sınıflandırması artık
`as3_gc_register_kind` kayıtlarını kullanıyor; `as3rt.c:5369` `Embed_object()` gövdesi Flash
katmanında (`as3_embed_object`). Eski hali: `As3List/Dict/Xml/Closure/Bytes` ve
`NativeBitmap/BitmapData/Point/Rectangle` sınıflarını tanıyordu; `NativeBitmap.bitmapData` özel
erişimi vardı; `Embed_object()` `Embed_bitmapData`/`NativeBitmap_new`, `Bitmap` ↔
`NativeBitmap_class` biliyordu.

**Nasıl yapılır:**

1. Teşhis sınıflandırması için kayıt tablosu: Flash katmanı kendi sınıflarını kaydetsin; GC `flash.h`
   görmeden çalışsın. (Yapıldı: `as3_gc_register_kind`; `BitmapData_ctor` ve `NativeBitmap_new` kaydediyor.
   Not: `Point`/`Rectangle` kaydı gerekmiyor - nesneleri değer yapısıdır, ilk kelimeleri sınıf işaretçisi değildir.)
2. `NativeBitmap.bitmapData` erişimini normal metadata'ya çevir. (Yapıldı: `as3_native_class` kaydı +
   `native_bitmap_get`; `plain_instance` da kayıt tablosunu kullanıyor.)
3. `Embed_object`'i Flash katmanına taşı. (Yapıldı: `as3_embed_object` işaretçisi; gövde
   `Flash_embed_object` olarak `flash/flash.c`'de. `Embed_string` de `as3_embed_string` işaretçisiyle.)
4. Bağımsızlık testi. (Yapıldı: `tools/as2c/tests/runtime_standalone.c` + `run_tests.py` "standalone"
   kontrolü: `as3/` yalnız kendisiyle derlenir, bağlanır ve çalışır.)
5. `as3rt.c`'de kalan Flash parçalarını listele. (Yapıldı: `Math_random` AS3 semantiği olduğu için
   `as3rt.c`'ye taşındı; `Embed_root`, `As3_classTable` ve `As3_engineReflectTable` programın sağladığı
   köklerdir - standalone stub'ı bunları tanımlar, bir oyununki `classes.c`/platformdan gelir.)

**Kabul:** `as3/` Flash kaynakları olmadan derlenip temel testi çalıştırır; GC sınıf adı bilmez.
**Sınır:** "as3rt tamamen Flash'sız" değil - Any/XML dil semantiğidir; hedef GC ve AS3 çekirdeği.

## 4. P4 - Yapısal iyileştirmeler (ölçümle gerekçelendirilecek)

### 4.1 Tip taşıyan temsile (Typed IR) kademeli geçiş

**Sorun [hedef]:** `E` bugün C metni + tipleri birlikte taşıyor; kararlar emitter içinde metinle iç içe.

**Nasıl yapılır (davranış değişmeden):**

1. Baseline: 23 oyunun üretilmiş C hash'leri.
2. Adım A: `E` değişmez veri sınıfı; `.c` alanı son aşamada üretilen temsil.
3. Adım B: tip çözümleme/dönüşümler ayrı geçişe (`types.py`).
4. Adım C: C metnine bakan optimizasyonlar (`site_caches`, `push_rect`, `xml_lists`, `bool_sites`,
   `is_lvalue`) yapısal düğüm eşleştirmesine, her biri kendi testiyle.
   (İlk deneme, 8 Aralık: `push_rect` yapısal hale getirilmedi - değerlendirme sırası yüzünden metin
   geçişinin ürettiği C birebir üretilemiyor; Level Up! canary'si 1 → 0 verdi. Plan kuralı gereği geri
   alındı, metin geçişi kaldı. Yapısal sürüm için önce `ordered` benzeri sıralama altyapısı gerekir.)
   (`site_caches`/`bool_sites` incelemesi, 8 Aralık: `dyn_get_site` üretimi `emit_expressions.py:457,499`
   ve `x_Assign`/`x_Call` onu artık C metnine bakmadan `E.kind == "dyn_get"` ile tanıyor (`717, 845`).
   Fonksiyon başına site listesinin (iç içe fonksiyonlar dahil) yönetimi ayrı bir Typed IR dilimi olarak duruyor.)
   (`bool_sites` ölçümü, 8 Aralık: yapısal `conv` dönüşümü uygulandı ama 5 vakadan yalnız 1'ini kapsıyor;
   metin geçişi kaldırılınca `dyn_bool_site` 5 → 1 düştü, bu yüzden geçiş geri kondu. `conv`'un kaynak bilgisini koruması da denendi (8 Aralık): T_NullAsLocal'i kırdı, geri alındı - `bool_sites` metin geçişi kalıcı. `dyn_get_site`
   üretimi ve x_Assign/x_Call tespiti artık yapısal ve doğrulandı: o gün 1037/1037 test, Canabalt ok,
   Canabalt çıktısı baseline ile 0/13 fark.)
   (`xml_lists`, 8 Aralık: `xml_first()` yardımcısı eklendi (`Xml_first(Xml_child(...))` → `Xml_childAt(..., 0)`);
   desen üretilen C'de hiç bulunmadığı için sayı değişmedi (Xml_childAt 24). Kalan 9 vaka başka
   varyantlardan (children().length(), sıralı temporaries) geliyor. `List_seek_in` de aynı sınıfta:
   `name_search` çok satırlı C desenini tanıyıp döngüyü yeniden yazıyor; yapısal hale getirmek döngü
   tanımayı AST düzeyine taşımak demek. Üç geçiş de şimdilik metin geçişi olarak kalıyor.)
5. Adım D: emitter sorumluluk dosyalarına (expression, statement, types, classes, calls, closures,
   memory) - bağımlılıklar gerçekten azalınca.

**Kural:** LLVM/SSA yok; tokenizer/parser/AST/model korunur; her adımda `run_tests.py` + oyun anlık görüntüsü.
**Neden P4:** Bugün ölçülmüş bir tıkanıklık yok - yalnız bakım kolaylığı.

### 4.2 Modülerlik (dosya bölme)

- `as3rt.c` (5 405): Bölüm I'deki 13 bölümün sorumluluklarına göre.
- `as3gc.c` (4 372): allocation, pool, mark, sweep, nursery, barrier, roots, debug, metadata.
- `emit.py` (1 932) ve grupları (`emit_types.py`, `emit_stmt.py`, `emit_opt.py`, `emit_base.py`): Bölüm I'deki grup tablosuna göre.
- `run_tests.py` (3 648): büyük C şablonları ayrı dosyalara.

Kural: bölme ancak bağımlılık azaldığında değerli. Format araçları (clang-format, Ruff) yalnız yeni dosyalarda.

## 5. Hızlı düzeltmeler

1. (yapıldı) `floor` makrosu kaldırıldı; `as3_floor` doğrudan çağrılıyor (`as3.h:84`).
2. (yapıldı) `Math_random` artık `as3rt.c:5396`'te ve `as3.h:78-80` yorumu güncel.
3. (yapıldı) `As3Array_splice1` kaldırıldı.
4. `As3String_match` (`as3.h:661-695`) tanımadığı desende uyarı üretsin.
5. Uyarı bayrakları: bugün `port.py:1228-1229` `-Wall -Wno-unused-parameter -Werror=misleading-indentation
   -Wno-override-init`; `-Wextra`/`-Wshadow` aşamalı; `-Wconversion` yalnız yeni dosyalarda.
6. ByteArray UAF iddiası: reproducer olmadan iş sayılmaz.

## 6. Kabul kriterleri

- Yeni bir AS3 oyunu desteklenen dil/API'lerle yalnız kaynak, asset ve yapılandırma eklenerek derlenebilir.
- Çekirdekte hiçbir oyuna veya framework'e özel implementasyon yok.
- Semantik, optimizasyon ve bellek güvenliği kararları C metninin biçimine bağlı değil.
- AS3 çekirdeği ve GC, Flash API olmadan derlenip çalışabilir.
- BitmapData'da yeni API makro içi durumları bilmeyi gerektirmez; optimizasyonlar korunur.
- Performans, RAM, VRAM, binary boyutu her adımda ölçülür; regresyon gizlenmez.

## 7. Uygulama kuralları

- Önce kaynak kodu incele; rapordaki maddeyi doğrulanmış hata sanma.
- Çalışan sistemi baştan yazma; gereksiz abstraction yok.
- Çalışan optimizasyonu gerekçesiz kaldırma; oyuna/framework'e özel hack ekleme.
- Bir problemi başka katmana taşıyarak çözülmüş sayma; özellik silerek bağımsızlık sağlama.
- Eksik API'yi sahte implementasyonla tamamlama; AS3 semantiğini değiştirme.
- Her değişiklikten sonra `run_tests.py`; oyun değişikliklerinde `all_games.py check sync build`.
- Aşama sonunda rapor: sorunlar, kök nedenler, değişen dosyalar, test sonuçları,
  performans/bellek karşılaştırması, riskler.

## 8. Açık sorular

- Flixel dışı bir oyun bugün gerçekten portlanabilir mi? Elde böyle bir oyun yok.
- ByteArray use-after-free iddiası yeniden üretilebilir mi? Audit kayıtlarında bulgu yok.
- Performans iddialarının hiçbiri bu çalışmada ölçülmedi.
- BitmapData'nın geçerli/geçersiz durum tablosu 2.4'te çıkarıldı (CPU yolu testlerle doğrulandı).
- Alt ekran ve 3D görünümü gerçek donanımda doğrulanmadı.
