# tools/ Kod Kalitesi Raporu (2026-12-08)

**Kapsam:** `tools/` altındaki her `.py` (41 dosya, ~13.600 satır): `port.py`, `plays.py`, `all_games.py`, `api_report.py`, `braces.py`, `game_schema.py`, `game_sync.py`, `port_hooks_gen.py`, `port_layers.py`, `port_override.py`, `api_registry/`, `avm1/`, `as2c/*.py` (testleri hariç), `azahar/`, `dspadpcm/`, `home/`, `pictures/`.
**Bakış açısı:** hata avı değil; bakım maliyeti, tekrar, tutarlılık, ölü kod, dokümantasyon kayması.

**Özet:** 66 bulgu - **13 Yüksek**, **35 Orta**, **18 Düşük**. Ana temalar: (1) `Emitter`'ın dev bir sınıf ve gizli durum yığını olması, (2) aynı AST/dize tarama işini yapan onlarca el yazımı döngü, (3) `gen_report.txt` gibi metin biçimlerinin birden çok yerde bağımsız ayrıştırılması, (4) `port.py`'nin modül düzeyi global durumu, (5) 100+ satırlık fonksiyonların yoğunluğu.

---

## 2026-12-13 Güncel Durum Özeti (Koda Karşı Doğrulandı)

| Madde | Güncel Durum | Doğrulama Notu |
|---|---|---|
| `emit_config.py` BOM / `emit_classes.py` çift `import copy` / `emit_calls.py` `import re` / `all_games.py` `.mode` | **KAPANDI** | Doğrulandı: BOM `False`, tek `import copy` (`emit_classes.py:3`), `emit_calls.py` `re` yok, `all_games.py` `.mode` yok. |
| `MAINTENANCE_TOOLS_PATCHES_2026-12-08.md` P1–P8 & `port_override.py` `k == -1` | **KAPANDI (2026-12-13)** | P1–P8 canlı kodda doğrulandı; `tools/as2c/port_override.py` içindeki ölü `k == -1` dalı kaldırıldı. |
| `push_rect` / `bool_sites` yapısal dönüşüm ve `conv` kaynak koruma | **DENENDİ / GERİ ALINDI (DOKUNMA)** | `docs/MIMARI_HEDEFLER.md:505-519`: yapısal rewrite `Level Up!` / `T_NullAsLocal` regresyonuna yol açtı; mevcut metin geçişleri kalıcı. |
| `emit_expressions.py` `x_Binary` geçici değişkeni (string / untyped) | **DENENDİ / KAPATILDI (DOKUNMA)** | `docs/AS2C_GENERAL_PLAN.md:514-516`, `emit_expressions.py:270-272`: string zincirlerini ve `T_Date`/`T_DictKeys`/`T_Globals`'ı kırdı; yalnız sayısal sol operand (`NUM_CT`) için açık. |
| `xml_lists` `xml_first()` yapısal dönüşümü + `name_search` | **DENENDİ / KAZANÇ YOK (METİN GEÇİŞİ KALICI)** | `docs/MIMARI_HEDEFLER.md:515-519`: üretilen C'de hiç eşleşmedi, `Xml_childAt` 24 kaldı; üç geçiş de metin geçişi olarak kalıyor. |
| `tools/pictures/` yan-görünüm derinlik haritaları | **DENENDİ / İŞE YARAMADI** | `docs/PORTING_GUIDE.md:590`: 12 oyunda (2026-12-04) denendi, yan görünümde işe yaramadı. |
| `F03` — `def walk(` döngüleri | **KAPANDI (2026-12-13)** | `tools/as2c/emit_base.py` içinde `walk_nodes` çıkarıldı ve `emit.py` / ilgili yerlerde kullanıldı. |
| `swf.py:96` `Bits.read` sınır kontrolü | **KAPANDI (2026-12-13)** | `tools/avm1/swf.py` `Bits.read` EOF sınır koruması eklendi ve `test_avm1_native.py` (`test_bits_read_eof`) ile doğrulandı. |
| `F01`, `F02`, `F04`, `F09`, `F10`, `F11`–`F13`, `F18`, `F63` | **AÇIK** | `emit.py:1640` `CTX`, `assemble.py:23` `OPS`, `port.py` global durumu ve uzun fonksiyonlar açık. |

---

## 1. Yapı ve mimari

**F01 · Yüksek · `tools/as2c/emit.py:32` (dosya: 1.933 satır)**
- **Sorun:** `Emitter` yedi ayrı mixin'den (`EmitOptimize`, `EmitStatements`, `EmitTypes`, `EmitClasses`, `EmitExpressions`, `EmitCalls`, `EmitConfig`) oluşan tek bir "god class"; mixin dosyalarıyla birlikte ~4.900 satır ve tüm metodlar `self` üzerinden aynı durumu paylaşıyor.
- **Neden önemli:** Bir davranışı değiştirmek için hangi dosyadaki hangi metodun aynı alanları yazdığını bilmek gerekiyor; mixin'ler arası sınırlar yalnızca yorumlarda var. Yeni bir özellik her dosyaya dokunabiliyor.
- **Öneri:** `Emitter`'ı açıkça sınırlı alt nesnelere ayırın (ör. `TypeSystem`, `Calls`, `Statements` motoru) ve ortak durumu tek bir `EmitContext` dataclass'ında tutun; mixin'leri kalıtım yerine kompozisyona çevirin.
- **Önem:** Yüksek

**F02 · Yüksek · `tools/as2c/emit.py:1576` (+ `emit.py:61`, `tools/as2c/as2c.py:308-311`)**
- **Sorun:** `CTX` 20 alan adının elle yazılmış bir demetiyle `emit_nested()` içinde state kaydet/geri yükle yapıyor. `Emitter`'ın birçok alanı `__init__`'te tanımlı değil (`undefined`, `trace`, `unparsed`, `dyn_seq`, `dyn_decls`, `comments`, `nested_uid`...); bazıları dışarıdan atanıyor (`em.undefined = []`, `em.trace = set(...)`).
- **Neden önemli:** Yeni bir çevirmen alanı eklendiğinde `CTX`'e eklenmesi unutulursa iç içe fonksiyon çevirisi dışarıdaki durumu sızdırır - sessiz ve zor bulunur bir hata sınıfı. `undefined = None` sınıf alanına yanlışlıkla append edilirse `AttributeError` verir.
- **Öneri:** Tüm çalışma alanlarını tek bir `@dataclass` içinde toplayın; `emit_nested` onu `dataclasses.replace`/kopya ile kaydet-geri yüklesin. `__init__` her alanı tanımlasın; dışarıdan atama yerine kurucu parametresi kullanın.
- **Önem:** Yüksek

**F03 · Yüksek · `tools/as2c/emit.py:515, 537, 1047, 1114, 1258, 1311, 1403, 1425, 1445, 1540, 1560, 1600, 1635, 1873`, `tools/as2c/names.py:123, 285`, `tools/as2c/texts.py:103`**
- **Sorun:** 17 ayrı yerde neredeyse aynı `def walk(n): ... isinstance(n, Node) ... for v in n.__dict__.values() ... list/tuple` döngüsü var; her biri `FunctionExpr`/`LocalFunction`/`Function` düğümlerini farklı kurallarla atlıyor. `has_writes` (510) ile `has_effects` (532) neredeyse aynı fonksiyon.
- **Neden önemli:** Bir düğüm türü eklendiğinde 17 yerde ayrı ayrı güncellemek gerekir; biri unutulursa `has_try`, `captured_map` veya çöp toplayıcı analizi o fonksiyonda sessizce yanlış cevap verir. Bu, kod tabanının en büyük bakım riski.
- **Öneri:** `walk_nodes(root, *, enter=None, stop=None)` gibi tek bir yardımcı yazın; tüm aramalar onu kullansın (`has_try`, `uses_own`, `nested_functions`, `catch_vars`, `is_local_function`, `calls_super`, `_declared_in`, `type_*_locals`...). `has_writes`/`has_effects` tek bir "etkili düğüm türleri" tablosuna indirensin.
- **Önem:** Yüksek

**F04 · Yüksek · `tools/port.py:40-85`**
- **Sorun:** `ROOT`, `CFG`, `NAME`, `ROMFS`, `BUILD`, `OUT`, `DATA_ROOT`, `TITLE`, `TR`, `TCFG`, `PCFG`, `TEXTS` modül düzeyinde global; `set_game()` ve `set_translated()` bunları `global` ile yeniden atıyor. `BASE_ONLY` da (113) aynı şekilde global.
- **Neden önemli:** `import port` eden her araç (plays.py, test_dspenc.py) içe aktarma anındaki klasöre göre yan etkili bir yapılandırma alıyor; iki oyunu aynı süreçte işlemek veya fonksiyonları test etmek imkânsızlaşıyor. `a.run_started = ...` (1167) gibi argparse Namespace'ine alan iliştirme de aynı düzenin parçası.
- **Öneri:** Bir `Game`/`Settings` dataclass'ı yapın (`root`, `cfg`, `name`, `romfs`, `build`, `out`...), fonksiyonlara parametre olarak geçirin; en azından global atamaları tek bir `configure()` içinde toplayıp `run_started`'ı açık bir parametre yapın.
- **Önem:** Yüksek

**F05 · Orta · `tools/port_override.py:54`, `tools/plays.py:28`, `tools/as2c/as2c.py:19`, `tools/avm1/{swf_survey,avm1_disasm,assemble}.py`, `tools/dspadpcm/test_dspenc.py:18`, `tools/api_registry/build.py:65`, `tools/port.py:664`, `tools/pictures/iw3_depth.py:14`**
- **Sorun:** `tools/` bir Python paketi değil; 10 yerde `sys.path.insert(...)` ile kardeş modüller (`port`, `model`, `texts`, `braces`...) içe aktarılıyor. `iw3_depth.py` ise `os.getcwd()`'yi path'e ekliyor.
- **Neden önemli:** İçe aktarmaların başarısı çağrıldıkları klasöre ve `sys.path` sırasına bağlı; aynı isimli bir modül (ör. bir oyunun `port.py`'si) yanlışlıkla seçilebilir. Testlerden bir modülü tek başına import etmek kırılgan.
- **Öneri:** `tools/`'u gerçek bir paket yapın (`tools/__init__.py`, göreli içe aktarmalar) veya tek bir `tools/_bootstrap.py` üzerinden giriş noktalarını `python -m tools.port` biçimine taşıyın; `getcwd()`'ye dayanan yolu kaldırın.
- **Önem:** Orta

**F06 · Orta · `tools/port.py:133-145` ve `tools/game_sync.py:25-27`**
- **Sorun:** `sources()` platform C dosyalarını (`flash_port.c`, `script.c`, `pen.c`...) elle listeliyor; `game_sync.ENGINE_TOOLS` de senkronlanacak araçları elle sayıyor. Yeni bir `.c`/`.py` eklendiğinde iki liste de güncellenmezse dosya sessizce derlemeye/senkrona girmez.
- **Neden önemli:** Bu tam olarak "gelecekte bir hata sınıfı": yeni dosya yerelde çalışır (çünkü elle eklenmiştir) ama başka bir oyunda eksik kalır; hata ancak çalışma anında görülür.
- **Öneri:** `platform/<hedef>/*.c` dosyalarını glob'layın (gerekirse bir `EXCLUDE` kümesiyle) ve `ENGINE_TOOLS` için `tools/*.py` + açıkça istisna tutulanları tarayın; listeyi tek bir sabitte toplayıp iki taraftan da onu kullanın.
- **Önem:** Orta

**F07 · Orta · `tools/as2c/as2c.py:202-226`**
- **Sorun:** `first_library`, `first_lib`, `first_game` gibi `len(w.files)` anlık görüntüleri alınıp sonra `w.files[a:b]` dilimleriyle kütüphane/oyun dosyaları ayrılıyor. `World.add_source_tree()` ne eklendiğini döndürmüyor.
- **Neden önemli:** Araya bir `add_source_tree` çağrısı eklenirse dilimler kayar ve yanlış dosya grubu (ör. kütüphane yerine oyun) metin değişimi/linkleme görür - sessiz bozulma.
- **Öneri:** `add_source_tree()` eklediği dosyaların listesini döndürsün; `as2c.py` bu dönüşleri kullansın, indeks dilimlerini kaldırsın.
- **Önem:** Orta

**F08 · Orta · `tools/plays.py:32-35, 145`**
- **Sorun:** `use(module)` global `port` modülünü çalışma anında değiştiriyor; `run_azahar` ayrıca elle bir `argparse.Namespace(...)` kurup `port.cmd_azahar(a)`'ya veriyor.
- **Neden önemli:** Namespace alanları (`script`, `wait`, `freeze`, `stall`, `stereo`, `out`, `keep_saves`) `port.py`'deki argparse tanımıyla elle senkron; port.py'de bir seçenek yeniden adlandırılırsa plays.py çalışma anında `AttributeError` verir. Global modül değişimi de iki modülün aynı nesne üzerinde yarışmasına açık.
- **Öneri:** `cmd_azahar`'ı argparse'tan bağımsız, açık argümanlı bir fonksiyona ayırın (`run_azahar(script=..., wait=..., ...)`) ve `use()` yerine port fonksiyonlarını parametre olarak alın.
- **Önem:** Orta

---

## 2. Uzun fonksiyonlar

En uzun fonksiyonlar (AST ile ölçüldü; 60+ satır):

| Bulgu | Konum | Satır | Önem |
| --- | --- | ---: | --- |
| F09 | `tools/as2c/as2c.py:152` `main` | 235 | Yüksek |
| F10 | `tools/as2c/emit_types.py:69` `conv` | 173 | Yüksek |
| F11 | `tools/as2c/emit_expressions.py:576` `x_Assign` | 159 | Yüksek |
| F12 | `tools/as2c/emit_classes.py:257` `emit_class` | 153 | Yüksek |
| F13 | `tools/as2c/emit_calls.py:374` `builtin_method_call` | 152 | Yüksek |
| F14 | `tools/port.py:750` `assets_translated` | 137 | Yüksek |
| F15 | `tools/as2c/emit_calls.py:16` `call_args` | 115 | Yüksek |
| F16 | aşağıdaki tablo | 100-139 | Orta |

**F09 · Yüksek · `tools/as2c/as2c.py:152`**
- **Sorun:** `main()` 235 satır: argümanlar, dünya kurma, kütüphane/lib filtreleri, linkleme, isim çakışmaları, sınıf üretimi, rapor yazımı ve `--strict` çıkışı tek gövdede.
- **Neden önemli:** Her yeni CLI seçeneği aynı dev gövdede yeni dallanma demek; `--only`/`--roots` akışlarındaki ince sıralama hataları (ör. 2026-12-08 tarihli `--only` düzeltmesi) bu yüzden oluşuyor.
- **Öneri:** Yardımcı fonksiyonlara bölün: `parse_args()`, `load_world(a)`, `filter_classes(a, w)`, `fix_names(w)`, `emit_all(em, out)`, `write_report(...)`. `error_stem` gibi lambdalar da modül düzeyine taşınsın (F19).
- **Önem:** Yüksek

**F10 · Yüksek · `tools/as2c/emit_types.py:69`**
- **Sorun:** `conv()` 173 satır, onlarca `if` dalı: AS3 tipinden C tipine dönüşüm, kutu (box) dönüşümleri, XML/Array/struct özel durumları, callback'ler hep iç içe.
- **Neden önemli:** Tip dönüşümü çeviricinin kalbi; dal eklemek mevcut dalların sırasını bozabiliyor (ör. `sct == ct` kontrolünün yeri). Tek tek test etmek zor.
- **Öneri:** Dönüşümü "kaynak tip → hedef tip" için küçük, adlandırılmış stratejilere ayırın (`_any_to_num`, `_num_to_str`...), tabloya kaydedin ve her stratejiyi izole test edin (`T_` vakaları zaten var).
- **Önem:** Yüksek

**F11 · Yüksek · `tools/as2c/emit_expressions.py:576`**
- **Sorun:** `x_Assign` 159 satır: `op=`, Rectangle slot optimizasyonu, Index/Member atamaları, ByteArray/List/Dict, E4X, engine setter'ları, sanal çağrılar ve write barrier'lar tek fonksiyonda.
- **Neden önemli:** E4X veya Rectangle özel dalındaki bir düzenleme genel atama yolunu bozabiliyor; iç içe dallar yüzünden okunması ve gözden geçirilmesi zor.
- **Öneri:** Atama hedefi türüne göre ayırın: `_assign_index`, `_assign_member`, `_assign_e4x`, `_assign_setter`, `_assign_plain`; ortak kısım (hedefi bir kez hesaplama) tek yerde kalsın.
- **Önem:** Yüksek

**F12 · Yüksek · `tools/as2c/emit_classes.py:257`**
- **Sorun:** `emit_class` 153 satır: embed'ler, struct alanları, statikler, prototipler, class nesnesi, GVT tablosu, `_new`, tüm metodların üretimi, statik init parçaları ve nested tanımlar tek fonksiyonda. Ayrıca `emit_function` (48) 71 satır.
- **Neden önemli:** Fonksiyonun ortasında onlarca `self.*` alanı yazılıyor; bir bölümün hatası diğerlerinin çıktısını etkiliyor. `emit_statics` içinde durum sıfırlanırken `comments`/`cpos` gibi alanlar sıfırlanmıyor.
- **Öneri:** Sıralı adımlara ayırın: `_emit_embeds`, `_emit_struct`, `_emit_statics`, `_emit_prototypes`, `_emit_class_object`, `_emit_new`, `_emit_methods`, `_emit_static_init`; her adım önce/sonrası durumu açıkça alsın.
- **Önem:** Yüksek

**F13 · Yüksek · `tools/as2c/emit_calls.py:374`**
- **Sorun:** `builtin_method_call` 152 satırlık bir if/elif zinciri: Math, String, Array, XML, XMLList, ByteArray, sayı metotları ve her biri kendi C metnini üretiyor.
- **Neden önemli:** Yeni bir yerleşik metot eklemek dev bir dallanmaya dokunmak demek; sıra bağımlılıkları (`XMLList` kontrolünden önce `As3List` kontrolü vb.) kolayca bozulur.
- **Öneri:** `(C tipi, metot adı) -> üretici` tablosuna ayırın; her üretici küçük bir fonksiyon olsun. Tablo anahtarları `model.add_language_builtins`'daki tanımlarla hizalansın.
- **Önem:** Yüksek

**F14 · Yüksek · `tools/port.py:750`**
- **Sorun:** `assets_translated` 137 satır: manifest, görseller, sesler, `_up` dosyaları, fontlar, şarkılar, lisans ve ses indeksi tek gövdede; aynı görsel dönüştürme bloğu iki kez (773-777 ile 806-810) yazılmış.
- **Neden önemli:** Varlık üretimi zaten hata yapmaya açık; iki benzer dal arasında birinde yapılan düzeltmenin diğerinde unutulması (ör. `is_current_argb` kontrolü) doğrudan sessiz yanlış çıktı demek.
- **Öneri:** `collect_sources()`, `convert_images()`, `convert_sounds()`, `convert_fonts()`, `finish_manifest()` adımlarına ayırın; görsel/ses dönüştürme mantığını tek yardımcıda toplayın.
- **Önem:** Yüksek

**F15 · Yüksek · `tools/as2c/emit_calls.py:16`**
- **Sorun:** `call_args` 115 satır: rest parametreleri, C'de fazla/eksik parametre, varsayılanlar, C dizisi + sayı dönüşümleri, callback'ler ve AS3 soldan-sağa değerlendirme sırası için geçici değişkenler tek gövdede.
- **Neden önemli:** Değerlendirme sırası hataları (yorumlarda adı geçen MSVC/GCC farkları) tam bu fonksiyonda düzeltilmiş; yeni bir parametre türü eklendiğinde sıralama mantığını bozma riski yüksek.
- **Öneri:** `_rest_args`, `_missing_c_args`, `_default_args`, `_array_to_c` ve `_order_args` adımlarına bölün; her adım tek bir parametre grubunu ele alsın.
- **Önem:** Yüksek

**F16 · Orta · 100-139 satırlık diğerleri**
- `tools/as2c/emit.py:1100` `type_value_locals` (139), `emit.py:1705` `emit_nested` (102): durum kaydet/geri yükle ve üç ayrı analiz iç içe.
- `tools/as2c/emit_expressions.py:289` `x_Binary_inner` (134): operatör semantiği tek dallanmada.
- `tools/azahar/azahar_profile.py:88` `main` (121): argparse, GDB bağlantısı, örnekleme, rapor aynı gövdede.
- `tools/as2c/reflect.py:78` `emit_reflect` (119): tablo üretimi ve thunk'lar iç içe.
- `tools/as2c/names.py:34` `package_functions` (115): dört iç içe fonksiyonlu isim yeniden yazımı.
- `tools/as2c/parse.py:578` `statement` (102): dev if zinciri.
- `tools/avm1/bytecode.py:158` `_parse` (100): opcode'a göre yük ayrıştırma.
- **Öneri:** Her biri için "bir adım = bir fonksiyon" kuralı uygulansın; özellikle `azahar_profile.main` GDB/örnekleme/rapor olarak üçe ayrılsın.
- **Önem:** Orta

---

## 3. Kopyalanmış mantık

**F17 · Yüksek · `tools/api_report.py:24-81` ve `tools/api_registry/build.py:79-97`**
- **Sorun:** `gen_report.txt` iki ayrı yerde bağımsız ayrıştırılıyor: api_report `parse_report()` ile satır satır regex eşliyor; api_registry `game_usage()` "classes not linked" bloğunu kendi döngüsüyle okuyor.
- **Neden önemli:** as2c rapor biçimini değiştirdiğinde iki tüketici sessizce boş/yeniden yanlış veri okur; `api_report` ve `flash_api.json` birbirinden habersiz yanlışlanır.
- **Öneri:** `gen_report.txt` için tek bir ayrıştırıcı modül yazın (`gen_report.py`: `classes_not_linked`, `todos`, `dyn_names`, `missing_c`...), iki araç da onu kullansın; biçim as2c tarafında tek bir sabitte tanımlansın.
- **Önem:** Yüksek

**F18 · Yüksek · `tools/avm1/assemble.py:23-33` ve `tools/avm1/bytecode.py:22-46`**
- **Sorun:** AVM1 opcode adları iki elle tutulan tabloda: assembler `OPS` (ad → kod) ve decoder `NAMES` (kod → ad).
- **Neden önemli:** Yeni bir opcode yalnızca birine eklenirse assembler üretir ama disassembler "Unknown" der (ya da tersi); ikisi de sessiz.
- **Öneri:** Tek kaynak: `NAMES`'tan türetilen `{name: code for code, name in NAMES.items()}`; assembler onu kullansın. Aynı dosyada `jump`/`if_` gibi opak sarmalayıcılar da `op("jump")` biçimine dönsün.
- **Önem:** Yüksek

**F19 · Orta · `tools/as2c/as2c.py:239, 259, 309`**
- **Sorun:** Aynı `error_stem` lambdası (Windows sürücü harfi özel durumuyla) üç kez kopyalanmış; ikisi `# noqa: E731`.
- **Neden önemli:** `w.errors` metin biçimi değişirse üç yerde ayrı ayrı düzeltmek gerekir; biri unutulursa yanlış dosya "did not parse" sayılır.
- **Öneri:** Modül düzeyinde tek `def error_stem(e)` (veya `World`'de bir yardımcı) yazın ve üç yerde onu çağırın.
- **Önem:** Orta

**F20 · Orta · `tools/as2c/as2c.py:136-149` ve `tools/port.py:489-499`**
- **Sorun:** `package_base(folder)` neredeyse birebir iki kez yazılmış; port.py'nin docstring'i bile "as tools/as2c/as2c.py package_base" diyor. port.py ayrıca fonksiyon içinde `import re` yapıyor (üstte zaten var).
- **Neden önemli:** Paket tabanı kuralı (bir `..` bir üst klasör) iki yerde ayrıca bakım ister; biri değişirse `[Embed]` yolları ile `--library` yolları farklı çözülür.
- **Öneri:** Tek bir paylaşılan modüle (ör. `tools/as2c/paths.py`) taşıyın; port.py oradan içe aktarsın.
- **Önem:** Orta

**F21 · Orta · `tools/port.py:990`, `tools/azahar/azahar_profile.py:115`, `tools/pictures/compare_pictures.py:46`, `tools/azahar/soak_script.py:40`**
- **Sorun:** "Oyunun senaryosu" arama kuralı (`tests/play_translated.txt`, yoksa `tests/play.txt`) dört dosyada ayrı ayrı yazılmış.
- **Neden önemli:** Yeni bir senaryo adı (ör. `play_3d.txt`) eklendiğinde dört yeri güncellemek gerekir; biri unutulursa o araç sessizce eski senaryoyu çalıştırır.
- **Öneri:** `port.default_script()` benzeri tek bir yardımcı (ya da `tests/scripts.py`) tanımlayın; dördü de onu kullansın.
- **Önem:** Orta

**F22 · Orta · `tools/port.py:502-515` ve `518-532`**
- **Sorun:** `swf_roots` ve `swf_document` aynı `[SWF(...)]`, `class X`, `[Frame(factoryClass=...)]` regex'lerini ve aynı dosya taramasını tekrar ediyor; ikisi de ayrı ayrı her `.as` dosyasını okuyor.
- **Neden önemli:** İki fonksiyon aynı meta veriyi farklı yorumlayabilir (biri bulur, diğeri bulamaz) ve dosyalar iki kez okunur.
- **Öneri:** Tek bir `read_document(src) -> (class, factory, width, height, color, fps) | None` yapın; `swf_roots` ondan türesin.
- **Önem:** Orta

**F23 · Orta · `tools/port.py:773-777` ve `806-810`**
- **Sorun:** Görsel dönüştürme bloğu (`made.stale` + `is_current_argb` + `convert_png`) iki yerde kopya.
- **Neden önemli:** Yukarıdaki dosyalar için yapılan bir düzeltme (bayrak, palet, deflate) normal kaynaklarda unutulabilir; bir grup görsel eski biçimde kalır.
- **Öneri:** `convert_image(src, rel)` yardımcısına çıkarın; iki dal da onu çağırsın.
- **Önem:** Orta

**F24 · Orta · `tools/plays.py:100-108` ve `126-133`**
- **Sorun:** `run_pc` ve `run_azahar` aynı hazırlığı (play.txt oku, `frames_of`, `until`, klasör oluştur, script yaz) ayrı ayrı yapıyor.
- **Neden önemli:** `--until` sınırlama mantığı iki yerde farklı ifadelerle (`min(frames, frame_limit + 1)` / `min(frame_limit + 1, frames_of(text))`) yazılmış; biri değişirse PC ve emülatör farklı kareleri oynatır.
- **Öneri:** Ortak `_prepare_play(folder, frame_limit) -> (text, frames)` yardımcısı yazın.
- **Önem:** Orta

**F25 · Orta · `tools/as2c/emit_opt.py:90-112` vs `24-42`**
- **Sorun:** `bool_sites` kendi parantez/quote derinlik tarayıcısını yeniden yazıyor; aynı dosyadaki `closing()` tam bunu yapıyor.
- **Neden önemli:** Kaçış (escape) veya köşeli parantez davranışı birinde düzeltilip diğerinde unutulursa optimizasyon sessizce yanlış metni dönüştürür.
- **Öneri:** `bool_sites` de `closing()` kullansın; tarayıcı tek yerde kalsın.
- **Önem:** Orta

**F26 · Orta · `tools/port_layers.py:13-32` ve `tools/as2c/model.py:82-96`**
- **Sorun:** C parametre listesini virgüllerden ayırma ve isim çıkarma işi iki ayrı yerde (ayrıca `port_override._decl_names` de benzer işi yapıyor).
- **Neden önemli:** `Vector.<A, B>` / fonksiyon işaretçisi / dizi parametresi gibi köşe durumları birinde doğru, diğerinde yanlış olabilir.
- **Öneri:** Tek bir `c_params(signature)` yardımcısına taşıyın (as2c tarafında), port_layers onu içe aktarsın.
- **Önem:** Orta

**F27 · Orta · `tools/as2c/emit_config.py:8 ve 13`**
- **Sorun:** "Yanlış" değerler listesi iki yerde tekrar ediyor: `s_ConfigBlock` `("false", "", "0", "NaN")`, `x_Config` `("true", "false")` + `float(v)`. `CONFIG::X { ... }` ile `CONFIG::X` ifadesi "NaN" için çelişiyor: blok atlanır, ifade `NaN` üretir; `"nan"` ise blokta yanlış sayılmaz ama `float()` ile NaN olur.
- **Neden önemli:** Aynı compile sabitinin iki yorumu olması, `port.json`'daki bir değerin bir yerde doğru bir yerde yanlış davranması demek.
- **Öneri:** Tek bir `config_value(name) -> (kind, value)` fonksiyonu yazın; iki kullanım da ondan karar versin.
- **Önem:** Orta

**F28 · Orta · `tools/braces.py:16-22`, `tools/port_override.py:92-109`, `tools/as2c/emit.py:146-177`, `tools/as2c/emit_stmt.py:110-140`, `tools/as2c/emit_opt.py:24-42`**
- **Sorun:** C metnini yorum/dize/parantez farkındalığıyla tarayan beş ayrı el yazımı uygulama var (tokenizer, yorum silici, `List_get` ayrıştırıcısı, argüman bölücü, kapanış parantezi bulucu).
- **Neden önemli:** Her biri kaçış dizileri ve iç içe parantezler için kendi kurallarını taşıyor; birinde bulunan bir hata diğerlerinde sessizce kalır. `braces` gerçek C'yi çok daha eksiksiz tararken diğerleri basit yaklaşımlar.
- **Öneri:** Tek bir küçük C tarama yardımcısı (`cscan.py`: yorumları/dizeleri atla, dengeli parça al, üst düzey virgülden böl) yazın; beş kullanım onu kullansın.
- **Önem:** Orta

**F29 · Düşük · Küçük tekrarlar**
- `emit_classes.py:182` `CONST_TEXT` regex'i 238'de tekrar yazılmış: `self.CONST_TEXT.match(...)` kullanılmalı.
- `as2c.py:240, 250, 260`: aynı `always=("Stage", "KeyboardEvent", ...)` demeti üç kez; bir sabite çıkarılmalı.
- `as2c.py:38, 53, 70, 231`: `getattr(c, "fn_name", None) or getattr(c, "simple", None) or c.name` dört kez; `class_key(c)` yardımcısı.
- `port.py:1498, 1515` ve `plays.py:263`: `DATA_ROOT.split("/")[-1]` üç kez; `sd_game_folder()` yardımcısı.
- `azahar_profile.py:145-146` ve `173-174`: `reg(k)` iç fonksiyonu iki kez tanımlı; bir kez yazıp kullanın.
- **Önem:** Düşük

**F30 · Düşük · `tools/as2c/texts.py:26-53` ve `56-74`**
- **Sorun:** `load()` ile `screen_texts()` aynı dosya açma/JSON hatası işleme bloğunu tekrar ediyor.
- **Neden önemli:** Hata mesajı biçimi veya kodlama düzeltmesi iki yerde ayrıca yapılmalı.
- **Öneri:** Ortak `_read_json(path)` yardımcısı; iki fonksiyon yalnızca doğrulama kısmını yazsın.
- **Önem:** Düşük

---

## 4. CLI argümanları ve hata mesajları

**F31 · Orta · araçlar arası CLI tutarsızlığı**
- **Yerler:** argparse kullananlar: `port.py:1585`, `plays.py:244`, `all_games.py:40`, `api_report.py:97`, `api_registry/build.py:155`, `home_art.py:192`, `compare_pictures.py:214`, `azahar_profile.py:88`; ham `sys.argv` kullananlar: `braces.py:182`, `avm1/swf_survey.py:61`, `avm1/avm1_disasm.py:49`, `avm1/assemble.py:156`, `azahar/soak_script.py:36`, `pictures/relief.py:493`, `pictures/iw3_depth.py:20`; hiç argümanı olmayan: `dspadpcm/test_dspenc.py`.
- **Sorun:** Aynı depoda üç farklı CLI kültürü var; bazıları `--help` bile vermiyor, bazıları yanlış argümanda `__doc__` yazdırıp 2 dönüyor.
- **Neden önemli:** Yeni bir araç yazan kişi hangi kalıbı izleyeceğini bilemez; kabuk betikleri ve otomasyon her araç için farklı davranış beklemek zorunda.
- **Öneri:** Tüm araçları argparse'a taşıyın (en azından `--help` ve 2 çıkış kodu), `main(argv=None)` imzasını standartlaştırın.
- **Önem:** Orta

**F32 · Orta · Hata gösterme biçimleri**
- **Yerler:** `port.py:91` (`fail()`: `FAILED: ...` + stdout + `sys.exit(1)`), `as2c.py:200` (`sys.exit("as2c: ...")`), `relief.py:45`, `port_override.py:61` (`OverrideError`), `home/cia.py:25` (`CiaError`), `texts.py:22` (`TextTableError`), `avm1/test` ve `dspadpcm` (`assert`).
- **Sorun:** Aynı "kullanıcı hatası" farklı kanallarda (stdout/stderr), farklı öneklerle (`FAILED:`, `as2c:`, `ERROR`) ve farklı çıkış kodlarıyla raporlanıyor; bazı yerlerde düz traceback çıkıyor.
- **Neden önemli:** all_games.py gibi bir orkestratör yalnızca `returncode`'a bakabiliyor; mesaj biçimi değişince insan/araç ayrımı zorlaşıyor.
- **Öneri:** Ortak bir `ToolsError` ve `main()` sarmalayıcısı: yakala, `tool: message` yaz (stderr), 1 dön. `assert` yerine `ToolsError`/test çerçevesi.
- **Önem:** Orta

**F33 · Orta · `tools/port.py:346, 370, 396, 406`, `tools/dspadpcm/test_dspenc.py:87`**
- **Sorun:** `subprocess.run(..., check=True)` doğrudan kullanılıyor; ffmpeg/dspenc başarısız olursa `CalledProcessError` traceback'i çıkıyor.
- **Neden önemli:** Kullanıcıya hangi aracın hangi dosyada düştüğü söylenmiyor; `fail()` ile diğer hatalar düzgün raporlanırken burada tutarsızlık var.
- **Öneri:** `run()` yardımcısını (komutu yazdır, hatayı yakala, `fail("ffmpeg failed for X: ...")`) veya `check=False` + açık mesaj kullanın.
- **Önem:** Orta

**F34 · Orta · `tools/all_games.py:42 ve 71`**
- **Sorun:** `--mode` argümanı tanımlı ve "tek mod" açıklaması var, ama `one()` port.py'yi çağırırken `"--mode", "translated"` sabitini kullanıyor; `a.mode` hiç okunmuyor.
- **Neden önemli:** İkinci bir mod eklendiğinde `--mode` sessizce yok sayılır; kullanıcı istediği modun çalıştığını sanır.
- **Öneri:** Ya `a.mode`'u iletin ya da argümanı tamamen kaldırın; "ileride" için tutulan ölü seçenek bırakmayın.
- **Önem:** Orta

**F35 · Orta · `tools/braces.py:178 vs 187`**
- **Sorun:** Kontrol yolu `read_text(encoding="utf-8", errors="replace")` ile bozuk baytları değiştirirken `--fix` yolu `read_bytes().decode("utf-8")` ile aynı dosyada `UnicodeDecodeError` verebilir.
- **Neden önemli:** Kontrol "sorun yok" derken düzeltme çöker veya tersi; ayrıca `replace` edilen metin yazılırsa özgün baytlar bozulur.
- **Öneri:** İkisi de aynı kod çözücüyü kullansın (tercihen `errors="surrogateescape"` + aynı kodlayıcı ile geri yazma).
- **Önem:** Orta

**F36 · Orta · `tools/api_report.py:86-87`**
- **Sorun:** `missing_flash_api.csv` yoksa `missing_api()` sessizce `[]` dönüyor; rapor "eksik API yok" gibi görünüyor.
- **Neden önemli:** Envanter dosyasının yolu/kaldırılması fark edilmeden boş bir bölüm yayınlanır.
- **Öneri:** En azından stderr'e "inventory not found: ..." yazın ve Markdown'a "(envanter dosyası yok)" satırı koyun.
- **Önem:** Orta

**F37 · Düşük · `tools/plays.py:253` vs `tools/port.py:1612`**
- **Sorun:** Aynı Azahar bekleme kavramı için varsayılanlar farklı: plays `--wait 600`, port `--wait 20`.
- **Neden önemli:** Aynı komutun iki giriş noktası farklı sürelerde davranır; hangisinin doğru olduğu belirsiz.
- **Öneri:** Tek bir varsayılan sabit tanımlayın (ör. `AZAHAR_WAIT = "600"`) ve ikisi de onu kullansın.

**F38 · Düşük · `tools/avm1/avm1_disasm.py:64-66`, `tools/avm1/swf_survey.py:54-55`**
- **Sorun:** Disassembler `movie.errors`'ı yazdırıyor ama çıkış koduna katmıyor (yalnız `errors` sayılıyor); survey hata listesini 8'de kesiyor.
- **Neden önemli:** Bozuk bir SWF "başarılı" sayılabilir; kısaltılan liste hataların çoğunu gizler.
- **Öneri:** `return 1 if errors or movie.errors else 0`; kesme yerine "... N more" yazdırın.

**F39 · Düşük · `tools/api_registry/build.py:161`**
- **Sorun:** `--check` modunda `OUT.read_text(...)` dosya yoksa `FileNotFoundError` veriyor.
- **Neden önemli:** İlk kurulumda `--check`, anlaşılır "run build.py first" mesajı yerine traceback gösterir.
- **Öneri:** `if not OUT.exists(): print("run build.py", file=sys.stderr); return 1`.

---

## 5. Docstring'ler ve yorumlar

**F40 · Orta · `tools/as2c/model.py:27` vs `223`**
- **Sorun:** `Member.params` yorumu `[(name, type, default_node_or_text)]` (3'lü) diyor; kod `(p.name, p.type, p.default, p.rest)` (4'lü) saklıyor.
- **Neden önemli:** Bu tuple'ı tüketen herkes (emit_calls, reflect, port_override) yanlış varsayımla indeksleme yapabilir.
- **Öneri:** Yorumu `[(name, type, default, rest)]` olarak düzeltin; tercihen `Member.params` için küçük bir `Param` dataclass'ı kullanın.
- **Önem:** Orta

**F41 · Orta · `tools/avm1/bytecode.py:5-6`**
- **Sorun:** Modül docstring'i `from bytecode import decode` ve `actions, errors = decode(block_bytes)` diyor; gerçek API `decode_block(data, at, end, depth)`.
- **Neden önemli:** Yeni kullanan kişi `decode` arar, bulamaz; hata ayıklarken yanlış imzayı denemek zaman kaybı.
- **Öneri:** Docstring'i gerçek imza ve dönüş değeriyle güncelleyin.

**F42 · Orta · `tools/game_schema.py:122` vs `63`**
- **Sorun:** `describe()` "translated: src, libraries (or the old flixel)" diyor; `validate()` yalnızca `("src", "flixel")` anahtarlarını kontrol ediyor, `libraries` için hiç kural yok.
- **Neden önemli:** `describe` kullanıcıya vaat edilen şemayı anlatıyor; `validate` onu doğrulamıyor. Yanlış tipte `libraries` (ör. string) yalnızca port.py'de geç bir yerde patlar.
- **Öneri:** `libraries` için `_str_list` kontrolü ekleyin ve `describe`/`validate` alan listelerini tek bir sabitten üretin.

**F43 · Orta · `tools/api_report.py:25-26`**
- **Sorun:** Docstring "sayı satırları listelerle karşılaştırılır (classes not linked, names no source defines)" diyor; kod sayaçları okuyor ama hiç karşılaştırmıyor.
- **Neden önemli:** Okuyan kişi tutarlılık kontrolünün yapıldığını sanır; aslında rapor sayıları ile listeler çelişirse kimse fark etmez.
- **Öneri:** Ya her liste için `len(liste) == sayı` kontrolü ekleyip uyarı üretin ya da docstring'den bu iddiayı kaldırın.

**F44 · Orta · `tools/avm1/swf.py:11-12` vs `173-243`**
- **Sorun:** Docstring "okunamayan bir tag `movie.errors`'a yazılır ve okuma sürer" diyor; `_timeline` içinde PlaceObject/CLIPACTIONS ayrıştırması `try` içinde değil - `Reader`'ın `DecodeError`'ı `read()`'ten dışarı çıkar (yalnız ExportAssets yakalanıyor).
- **Neden önemli:** Bozuk bir SWF tüm survey'i durdurur; üstelik bunun olmayacağı söylenmiş.
- **Öneri:** Tag bazlı ayrıştırmayı `try/except DecodeError: movie.errors.append((place, e))` içine alın; docstring ile davranışı eşleyin.

**F45 · Düşük · `tools/port_override.py:32`**
- **Sorun:** Örnek `Stereo_enter(self, 0.5f)` yazıyor; port_layers.py:68'de üretilen kod `Stereo_enter(depth)` kullanıyor (imza değişmiş).
- **Neden önemli:** Docstring'deki örneği kopyalayan geliştirici derlemeyen kod yazar.
- **Öneri:** Güncel üretilmiş örneği docstring'e koyun veya `tools/port.py`'nin ürettiği gerçek çıktıya atıf yapın.

**F46 · Düşük · `tools/as2c/emit_stmt.py:516-524`**
- **Sorun:** Dosya, closure'ları anlatan 9 satırlık bir yorum bloğuyla bitiyor; ardından kod yok (closure kodu emit.py'de).
- **Neden önemli:** Okuyan kişi burada bir eksik kod olduğunu sanır; yorum koddan koptuğu için zamanla yanlış bilgi verir.
- **Öneri:** Yorumu ilgili kodun (emit.py `setup_env`/`emit_nested`) başına taşıyın veya silin.

**F47 · Düşük · `tools/pictures/iw3_depth.py:2`**
- **Sorun:** Docstring iki argüman tarif ediyor; kod `sys.argv[3]` ile isteğe bağlı model adı da alıyor.
- **Neden önemli:** Kullanıcı model seçeneğini fark etmez.
- **Öneri:** Docstring'e `[model]` ekleyin ve eksik argümanı düzgün hata mesajıyla kontrol edin.

**F48 · Düşük · Biçim tutarsızlıkları**
- `tools/as2c/emit_base.py`: sınıf ve fonksiyonlar arasında boş satır yok (8-10, 15-17, 26-30...), PEP 8'in tersi; diğer modüller boşluklu.
- `tools/as2c/emit_config.py:1`: dosya BOM (`U+FEFF`) ile başlıyor; depodaki tek BOM'lu dosya.
- Karışık satır sonları: `as2c.py`, `emit*.py`, `model.py`, `parse.py`, `port.py`, `port_override.py` CRLF; kalan dosyalar LF. `game_sync` metin dosyalarını LF'e normalize ediyor, yani depo kendi içinde tutarsız.
- **Neden önemli:** Diff gürültüsü, araç davranışı (BOM'lu dosyayı bazı araçlar ilk satır sanır) ve `git` istatistikleri etkilenir.
- **Öneri:** `.editorconfig` + tek seferlik normalizasyon; BOM'u kaldırın.

---

## 6. Ölü kod ve kullanılmayan import'lar

**F49 · Düşük · `tools/as2c/emit_classes.py:3-4`** - `import copy` iki kez.
**F50 · Düşük · `tools/as2c/emit_calls.py:3`** - `import re` kullanılmıyor (dosyada `re.` yok).
**F51 · Düşük · `tools/game_sync.py:18`** - `import shutil` kullanılmıyor.
**F52 · Düşük · `tools/as2c/emit.py:19`** - `CtlTry`, `C_KEYWORDS`, `GENERATED_NAME` bu dosyada kullanılmıyor (ilgili mixin'ler kendi modüllerinde içe aktarıyor).
**F53 · Düşük · `tools/as2c/reflect.py:85`** - `if True:` koşulu; gövde her zaman çalışır, niyet gizlenmiş.
- **Neden önemli:** Otomatik araçlar gerçek kullanımı göremez; okuyan kişi "acaba bir koşul mu vardı" diye durur.
- **Öneri:** Hepsini silin; `if True:` bloğunu düz kod yapın.
- **Önem:** Düşük

**F54 · Orta · `tools/as2c/emit_expressions.py:494-495`**
- **Sorun:** `if not self.w.classes[t].builtin or t in ("Object",): pass` - hiçbir şey yapmayan bir koşul.
- **Neden önemli:** Bu satırın bir zamanlar bir işi vardı; silinmesi mi unutuldu, yoksa koşulun gövdesi başka yere mi taşındı belli değil. Gelecekte "burada bir şey yapılmalı" yanılgısı yaratır.
- **Öneri:** Silin; gerçekten bir davranış gerekiyorsa adlandırılmış bir yardımcıda açıkça yazın.

**F55 · Düşük · Küçük ölü parçalar**
- `emit_expressions.py:708` `owner = owner` (kendine atama).
- `emit_calls.py:205` `owner, _, mname = fn.partition("_")`: `mname` hiç kullanılmıyor, `owner` 210'da hemen eziliyor.
- `emit_classes.py:369` `for nm, variants in ...`: `nm` kullanılmıyor; `249-250` `elif ct == "Any": pass`.
- `port_override.py:424` `(last_pp < 0 and k == -1)`: `enumerate` hiç `-1` üretmez, dal ölü.
- `emit.py:798` `import copy` (modül başında zaten var); `port.py:491, 504, 520, 789, 1266` yerel `import re` (üstte var).
- **Öneri:** Silin; yerel importları kaldırın.

---

## 7. Sihirli sabitler, isimlendirme ve dayanıklılık

**F56 · Orta · `tools/as2c/emit_calls.py:478, 482 vs 491`**
- **Sorun:** "En büyük indeks" için bir yerde `16777215` (2^24-1), başka yerde `0x7fffffff` (2^31-1); `model.py:497-504`'te String metotları `0x7fffffff`, Array `16777215` kullanıyor.
- **Neden önemli:** İkisi farklı sayı; hangisinin kasıtlı olduğu koddan anlaşılmıyor. 16 milyondan uzun bir Array'de `slice/splice` varsayılanı beklenmedik şekilde kesebilir.
- **Öneri:** Tek bir `AS3_INT_MAX` (2^31-1) veya amaç adı (`MAX_INDEX`) sabiti tanımlayın; farklı olması gerekiyorsa nedenini yorumlayın.
- **Önem:** Orta

**F57 · Orta · `tools/avm1/bytecode.py:190, 199, 216, 234`**
- **Sorun:** `parsed` sözlüğünün anahtarları karışık: `pushIncomplete`, `registerCount`, `catchVar`, `setPlaying` (camelCase) yanında `values`, `truncated`, `trailing` (snake_case). Diğer tüm as2c kodu snake_case.
- **Neden önemli:** Tüketen kod (`avm1_disasm.detail`, `swf_survey`) anahtarları string olarak arıyor; bir yazım hatası sessizce hiçbir şey göstermez.
- **Öneri:** Anahtarları `push_incomplete`, `register_count`, `catch_var`, `set_playing` olarak standartlaştırın; ideal olarak `parsed` için küçük bir dataclass/şema kullanın.

**F58 · Orta · `tools/pictures/relief.py:384`**
- **Sorun:** `room_heights(...)` 13 parametre alıyor (`h, tiles, layers, flat, below, over, doors, rise, wall, still, waves, painted, walls`); `solve()` de anlamı yorumla taşınan 3'lü demetler döndürüyor.
- **Neden önemli:** Çağıran taraf hangi argümanın hangisi olduğunu karıştırır (hepsi sayı ya da dizi); yeni bir ayar eklemek imzayı daha da şişirir.
- **Öneri:** `RoomSettings` dataclass'ı ve adlandırılmış dönüş tipi (`SolveResult`) kullanın; `rise/wall/still/waves` gibi ayarlar tek yerde toplansın.
- **Önem:** Orta

**F59 · Orta · Windows varsayımları**
- **Yerler:** `port.py:965` (sabit `C:\Program Files (x86)\...\vswhere.exe`), `port.py:1497-1498` (PowerShell `.ps1`), `azahar_profile.py:27` (`arm-none-eabi-nm.exe` sabit), `compare_pictures.py:35` (`_host.exe`), `home/cia.py:37` (`%LOCALAPPDATA%`).
- **Sorun:** Araçların bir kısmı Windows'a koşulsuz bağlı; `os.name` kontrolü yalnızca bazı yerlerde.
- **Neden önemli:** Depoya dokümanlarda "PC" deniyor; Linux/macOS'ta çalışması beklenirse sessizce yanlış yol aranır. Ayrıca test edilebilirlik düşer.
- **Öneri:** Platforma özgü yolları tek bir `platform_paths` modülünde toplayın (ortam değişkeni → varsayılan), `.exe` sonekini `os.name`'e bağlayın.
- **Önem:** Orta

**F60 · Orta · `tools/dspadpcm/test_dspenc.py:56, 113, 120, 122`**
- **Sorun:** Test doğrulamaları `assert` ile; `python -O` ile çalıştırılırsa tüm kontroller kaybolur ve test "ok" yazdırır.
- **Neden önemli:** Bu dosya `run_tests.py` içinden çalışıyor; optimize modda sessizce hiçbir şey test etmeyen bir test olur.
- **Öneri:** `if not ...: raise SystemExit("FAIL ...")` veya test çerçevesinin `check(...)` yardımcısı; ayrıca `sys.path.insert` yerine paket yolu (F05).
- **Önem:** Orta

**F61 · Orta · `tools/pictures/iw3_depth.py:35`**
- **Sorun:** Dosya `main()` çağrısıyla bitiyor; `if __name__ == "__main__":` koruması yok. Modül import edilirse model yüklenip tüm klasör işlenir.
- **Neden önemli:** Başka bir araçtan import etmek (ör. fonksiyonlarını test etmek) yan etkili çalıştırma demek. Aynı sorun gelecekteki kopyala-yapıştırlara örnek olur.
- **Öneri:** `if __name__ == "__main__": main()` ekleyin ve `main()` içinde eksik argüman kontrolü yapın.
- **Önem:** Orta

**F62 · Orta · `tools/as2c/parse.py:63`**
- **Sorun:** `NAMESPACES` modül düzeyinde global, değiştirilebilir bir sözlük; her `Parser` onu dolduruyor, `emit.py` de okuyor.
- **Neden önemli:** İki farklı kaynak aynı isimde farklı URI ile ayrıştırılırsa sonuncusu kazanır; testler birbirinin durumunu görür. `include` ile içe alınan dosyalar da aynı globali değiştirir.
- **Öneri:** `NAMESPACES`'ı `Parser` örneğinin alanı yapın ve `File` düğümüne taşıyın; emitter dosyadan okusun.
- **Önem:** Orta

**F63 · Orta · `tools/avm1/swf.py:94-100`**
- **Sorun:** `Bits.read` sınır kontrolü yapmıyor; kısa/bozuk bir tag gövdesinde `self.data[self.pos >> 3]` `IndexError` verir.
- **Neden önemli:** Modülün sözleşmesi "bozuk SWF çökmez, hata kaydedilir"; burada çökme olur ve survey tüm dosyayı kaybeder.
- **Öneri:** `Bits`'e `end` parametresi ve `read()` içinde `DecodeError` atan sınır kontrolü ekleyin (bytecode.Reader gibi).
- **Önem:** Orta

**F64 · Düşük · Sihirli sayılar (toplu)**
- `emit.py:452, 467` (32 öğe eşiği, satırda 16), `emit.py:619` (`1 << 22`), `model.py:261, 268` (50/200 zincir sınırı), `model.py:309` (derinlik 20), `port.py:1308` (24 fark eşiği) ve `port.py:1259` (`SCENARIO_MAX_DIFF`), `compare_pictures.py:108` (601 kare/60), `compare_pictures.py:125` (0.002), `azahar_profile.py:98` (port 24689), `parse.py:211` (64 include derinliği).
- **Sorun:** Sabitlerin bir kısmının adı/yorumu var, bir kısmı satır içinde.
- **Neden önemli:** Anlamları yorumlardan çıkarılmak zorunda; ayar olması gerekenler gömülü.
- **Öneri:** Modül başında adlandırılmış sabitler (ör. `MAX_CHAIN = 50`) ve tek bir yerden ayarlanabilirlik.

**F65 · Düşük · İsimlendirme tutarsızlıkları**
- `oct_` (object C type) her yerde kısaltma; `emit_classes.py:102` `siteDecls`, `emit_expressions.py:607` `newRect` camelCase - geri kalan kod snake_case.
- `avm1/assemble.py:75-80` `jump`/`if_`/`store_register` aynı şeyi farklı biçimlerde adlandırıyor (`if_` anahtar kelime kaçışı yüzünden).
- `Member` alanları `type`/`cname`/`scname`/`fn_name`/`simple` arasında farklı düzeylerde isim gösteriyor.
- **Öneri:** `oct_` → `object_ct`; camelCase yerelleri snake_case'e çevirin; AVM1 op sarmalayıcılarını tek bir `op(name)` API'sinde toplayın.

**F66 · Düşük · Küçük dayanıklılık notları**
- `port_override.py:403-408, 428`: `port_piece` her öğe için port dosyasını yeniden okuyor (O(öğe × dosya)); dosyaları bir kez okuyup sözlükte tutun.
- `port_layers.py:79-81`: iki layer aynı `file` adıyla farklı klasörden gelirse aynı wrapper yolunu ezer; `out` anahtarı da stem ile çakışır. Layer kimliğine dizin/indeks ekleyin.
- `game_schema.py:92-94`: `3ds.keys` satırında yalnız `row[0]` str, `row[1]` int kontrol ediliyor; `state`/`label` tipleri doğrulanmıyor.
- `emit_types.py:243`: `HAS_KLASS` içinde `"void"` var; tip listesi karışık (sınıf adları ve C tipleri). Anlamlı iki kümeye ayırın.
- `braces.py:68-87`: `_end` özyinelemesi derinlik sınırı taşımıyor; çok derin iç içe C'de `RecursionError`. `parse.py` gibi bir sınır/`RecursionError` yakalama ekleyin.
- `api_registry/build.py:161`: `--check` öncesi `OUT` varlığı kontrol edilmeli (F39).

---

## Top 10 düzeltme

1. **Tek AST yürüyücüsü (F03).** `walk_nodes()` yazıp `has_try`, `uses_own`, `catch_vars`, `nested_functions`, `type_*_locals`, `calls_super` ve names/texts kopyalarını ona bağlayın. 17 elle yazılmış döngü 1'e iner ve "yeni düğüm türünü bir yerde unutma" hata sınıfı kapanır.
2. **Emitter durumunu tek yerde topla (F02) ve sınıfı böl (F01).** `EmitContext` dataclass'ı + `CTX` demeti yerine otomatik kaydet/geri yükle; mixin'leri kompozisyona çevirerek `emit.py`'yi yönetilebilir parçalara indirin.
3. **`gen_report.txt` için tek ayrıştırıcı (F17).** `api_report` ve `api_registry` aynı modülü kullansın; rapor biçimi değişince iki tüketici birlikte güncellensin.
4. **`port.py` global durumunu `Game`/`Settings` nesnesine taşı (F04).** `set_game`/`set_translated` global atamaları ve `a.run_started` hilesi kalksın; içe aktarma yan etkisiz olsun.
5. **`as2c.main()`'ı böl (F09).** 235 satırlık akışı `parse_args → load_world → filter → fix_names → emit → report` adımlarına ayırın; `error_stem` lambdası (F19) tek yardımcı olsun.
6. **`conv()`'u strateji tablosuna ayır (F10).** Tip dönüşümünün her dalı izole test edilebilir küçük fonksiyon olsun; mevcut `T_` vakaları regresyon ağı olarak kullanılsın.
7. **`x_Assign` ve `builtin_method_call`'ı böl (F11, F13).** Hedef türüne göre atama yolları ve `(C tipi, metot)` tablosu; en riskli iki dev dalı küçültün.
8. **`package_base` ve oyun-senaryosu arama kopyalarını birleştir (F20, F21).** Tek yol çözümleme ve tek senaryo seçimi; `[Embed]` yolları ile testler aynı kuralı görsün.
9. **AVM1 opcode tablosunu tek kaynağa indir (F18).** `NAMES`'tan `OPS` türetilsin; assembler ve disassembler asla ayrışmasın.
10. **CLI ve hata raporlamayı standartlaştır (F31, F32).** Tüm araçlar argparse + `main(argv=None)` + ortak `ToolsError`/`tool: message` (stderr, çıkış 1) kullansın; `subprocess check=True` yerlerini de kapsayın (F33).

---

*Kod değiştirilmedi. Bu rapor dışında hiçbir dosya yazılmadı.*
