# Kod İncelemesi C: `tools/as2c` (emit*.py, reflect.py)

**Kapsam:** `tools/as2c/emit.py`, `emit_base.py`, `emit_types.py`, `emit_stmt.py`, `emit_opt.py`,
`emit_classes.py`, `emit_calls.py`, `emit_expressions.py`, `emit_config.py`, `reflect.py`

**Yöntem:** Her dosya satır satır okundu; ek olarak yalnızca-okunur deneyler yapıldı: küçük AS3 sınıfları
bellekte ayrıştırılıp C'ye çevrildi (hiçbir dosya yazılmadı, yalnızca bu rapor oluşturuldu). Aşağıda
"doğrulandı" işaretli bulgular bu deneylerde üretilen C (veya çökme) ile gerçekten görüldü.

**Önem:** Yüksek = geçerli AS3 sessizce yanlış/tehlikeli C'ye dönüşüyor · Orta = derleme hatası veya
çevirici çökmesi · Düşük = dar uç durum, latent yol ya da yanıltıcı yorum.

**Not (eşzamanlı düzenleme):** İnceleme sırasında ağaç başka oturumlarca değiştiriliyordu
(`emit_stmt.py`'deki `else if` koşulunun `pre` kaybı bu sırada düzeltildi; rapora alınmadı).
Satır numaraları **2026-12-09 00:03** anına aittir ve kayabilir; fonksiyon adları sabittir.
Kısa SHA-256'lar kapsam listesindedir.

---

## Yüksek

### [Yüksek] emit_types.py:228-229 – Değer struct'ından alınan adres geçici bir bileşik literale ait
`conv()` içinde kaynak `VALUE_STRUCTS` (ör. `Point`) ve hedef bir işaretçiyse, `c` lvalue değilken
`(T[]){c}` bileşik literal'inin adresi veriliyor. Bileşik literal C99'da blok ömrüne sahiptir; blok
bitince işaretçi sarkar.

Doğrulandı (`return r.topLeft;` ve alan ataması):
```c
Point *T_Pt_f(Rectangle *r)
{
	return (Point[]){Rectangle_get_topLeft(r)};
}
...
AS3_STORE_WB(Point *, self->p, (Point[]){Rectangle_get_topLeft(r)});
```
**Neden önemli:** `return r.topLeft;`, `obj.p = r.topLeft;`, `list.push(r.topLeft)` gibi bağlamlarda
ölü yığıt adresi saklanır; döngüde her değerlendirme aynı nesneyi yeniden kullandığı için tüm öğeler son
değeri gösterir. Aynı dosyada Any kutusu (satır 131) bunu zaten `as3_copy` ile yapıyor.
**Düzeltme:**
```python
addr = "&%s" % c if self.is_lvalue(c) else "as3_copy((%s[]){%s}, sizeof(%s))" % (sct, c, sct)
```

### [Yüksek] emit_stmt.py:446-447 – `throw` ve `switch case` ifadelerinde `pre` atılıyor
`s_Throw` satırı doğrudan döndürüyor; `self.expr(n.value)` ek satır üretirse (`self.pre`, ör. E4X
filtresi) bunlar hiç yazılmaz, sonraki `stmt()` de `pre`'yi sıfırlar. Aynısı `s_Switch`'te `self.expr(c)`
için de geçerli (satır 368 basit biçim, 386 genel biçim).

Doğrulandı:
```c
_s1 = (_t2 == (int32_t)AS3_NN(As3List *, _t6)->length) ? 0 : -1;   /* _t6 hiç atanmadı */
...
as3_throw(any_obj(_t10));                                          /* _t10 hiç atanmadı */
```
**Neden önemli:** Başlatılmamış işaretçi okuma. **Düzeltme:** `s_Throw` gövdesini
`self.with_pre(ind, ...)` ile kur; switch'te `ce`'nin `pre` satırlarını `_s = ...` satırından önce yaz.

### [Yüksek] emit_expressions.py:87-89 – `x_Comma` son E'nin `kind`/`val`'ini düşürüyor
`x_Comma` yalnızca `es[-1].t/ct` taşıyor; son öğe bir setter atamasıysa değeri kayboluyor.

Doğrulandı (`(0, o.v = 5)`, `v` bir setter):
```c
return ((void)(((0, T_Cm_set_v(o, 5)))), 0);   /* AS3'te değer 5 */
```
**Neden önemli:** Sessiz yanlış değer; son öğe setter olduğunda `conv()` `e.val` beklediği için
çökme de olabilir. **Düzeltme:**
`E("(%s)" % ", ".join(e.c for e in es), es[-1].t, es[-1].ct, es[-1].kind, es[-1].val)`

---

## Orta

### [Orta] emit_expressions.py:83-85 – `x_Paren` E'nin `val`'ini düşürüyor: sınıf çeviriden düşüyor
`E("(%s)" % e.c, e.t, e.ct, e.kind)` çağrısı `e.val`'i taşımıyor. Parantezli setter ataması değer olarak
kullanılınca `conv()` `e.kind == "setter"` görüp `self.conv(e.val, ...)` yapıyor, `e.val` None →
`AttributeError`; as2c sınıfı atlar.

Doğrulandı: `var y:int = (o.v = 5);` → `AttributeError: 'NoneType' object has no attribute 'ct'`.
**Düzeltme:** `E("(%s)" % e.c, e.t, e.ct, e.kind, e.val)`

### [Orta] emit_expressions.py:143-146 – `x_Cond`: dal `pre`'leri koşulsuz ve yanlış sırada çalışıyor
`a` ve `b`, `cond`'dan önce çevriliyor; `pre` satırları ifadenin bulunduğu yere değil, deyimden önce
yazılıyor.

Doğrulandı (`c ? x.(@id == 1).length() : 0`):
```c
_t1 = LIST(any_obj(x)); ... for (...) { ... }
return (c ? (int32_t)AS3_NN(As3List *, _t4)->length : 0);
```
**Neden önemli:** `c` false iken de alınmayan dalın filtresi (ve koşulundaki yan etkili çağrılar) çalışır;
ayrıca `cond`'un kendi `pre`'si `a`/`b`'den sonra üretildiği için sıra AS3'ün tersidir.
**Düzeltme:** En az `cond` önce çevrilsin. Dalların `pre`'si gerçekten koşullu olacaksa deyim düzeyinde
if/else (veya sadece geçici atamalar için `with_seq`) gerekir.

### [Orta] emit_expressions.py:72-75 – Statik metotta `this` → tanımsız `self`
`x_This` statik bağlamı ayırmıyor; statik C fonksiyonunda `self` parametresi yoktur.

Doğrulandı:
```c
void T_Th2_run(void)
{
	As3_traceOn ? as3_trace(as3_obj_str(self)) : (void)0;
}
```
**Neden önemli:** C derlenmez. AS3'te statik metotta `this` sınıf nesnesidir. **Düzeltme:** `fn_static`
iken `E("&%s_class" % self.cls.name, "Class", "const void *", kind="class")` (sınıf nesnesi yoksa
`as3_builtin_class`).

### [Orta] emit_expressions.py:809-812 – Yerleşik `Array` ebeveynine `super(args)` argümanları düşürülüyor
`parent == "Array"` (builtin) için `(void)0` dönülüyor: ne argümanlar değerlendiriliyor ne de dizi
uzunluğu kuruluyor.

Doğrulandı: `class MyArr extends Array { function MyArr(n:int) { super(n); } }` → `/* super() */ (void)0;`;
`new MyArr(5).length` 0 olur (AS3: 5). `super(f())` yan etkisi de kaybolur.
**Düzeltme:** Argümanları değerlendirip As3List başlangıcını yap (ör. `List_newLength` sonucunu
`(As3List *)self`'e kopyala) ya da gerçekten anlamsız `super()` dışında `(void)0` kullanma.

### [Orta] emit_calls.py:288-307 – Argümansız dönüşüm çağrıları çeviriciyi çökertiyor
`int`, `uint`, `Number`, `String`, `Boolean`, `parseInt`, `parseFloat`, `isNaN`, `isFinite`, `XML`
dalları `args[0]`'ı koşulsuz okuyor. `String()`, `int()`, `Boolean()` geçerli AS3'dir → `IndexError`.
Aynı desen `As3List.indexOf()/lastIndexOf()` (satır 467-471) ve `As3Array.push()/indexOf()`
(satır 404-406) için de var (doğrulandı: `a.indexOf()` → `IndexError`).
**Düzeltme:** Boş argüman için AS3 varsayılanını döndür (`String()` → `""`, `Boolean()` → `false`,
`int()`/`uint()` → 0, `Number()` → AS3'nin değeri), `n.args` indekslemeden önce uzunluğu denetle.

### [Orta] emit_calls.py:312-313 – `parseFloat` Number() gibi çevriliyor
`as3_str_num` (Number semantiği) kullanılıyor: `"3.5px"` → NaN (AS3: 3.5), `"0x10"` → 16 (AS3: 0),
`" 12abc"` → NaN (AS3: 12). Doğrulandı üretilen C: `return as3_str_num("3.5px");`.
**Neden önemli:** Sessiz yanlış sayı. **Düzeltme:** Öneki ayrıştıran bir `as3_parseFloat` (ör. `strtod`
sonrası kuyruğu yok say, null güvenliğiyle).

### [Orta] emit_stmt.py:352-368 – Basit `switch` geçersiz C üretebiliyor; büyük literal çökertiyor
`case_num` metni `float()` ile okuyor; `1.0`, `1e3`, `2.` gibi tam sayıya denk ondalık/üs literalleri
`x == int(x)` denetimini geçip `case 1.0:` olarak yazılıyor. C'de case etiketi tam sayı sabiti olmalıdır →
derleme hatası (doğrulandı). Ayrıca `1e999` → `float()` inf, `int(inf)` `OverflowError` → araç çöker.
**Düzeltme:** `case %d:` ile sayısal değeri yaz; `x != x` veya sonsuz değeri ayrıca ele al.

### [Orta] emit_stmt.py:271-274 – `for (var ... = ...)` başlatıcısının `pre`'si for başlığına karışıyor
`s_VarDecl` `pre` satırlarını atama satırlarının önüne koyuyor; `s_For` hepsini `", "` ile birleştiriyor.

Doğrulandı:
```c
for (_t1 = LIST(any_obj(x)), _t4 = List_new(), for (_t2 = 0; _t1 != NULL && _t2 < _t1->length; _t2++) {,
     _t3 = (As3Xml *)any_to_obj(List_get(_t1, (int32_t)_t2)), ..., i = (int32_t)AS3_NN(As3List *, _t4)->length; i < 3; i++) {
```
**Neden önemli:** Geçersiz C. **Düzeltme:** `pre` satırlarını döngüden önce yaz
(`out += [ind + p for p in self.pre]`) ya da başlatıcıyı gövdeye taşı.

### [Orta] emit_config.py:12-20 – CONFIG değeri NaN/Infinity ise ham C tanımlayıcısı yazılıyor
`float(v)` "NaN", "Infinity", "-Infinity", "inf" için başarılı; `E(v, "Number")` C'ye `NaN`/`Infinity`
yazıyor. Bunlar C'de tanımlı değil (`NAN`, `INFINITY` var) → derleme hatası. Doğrulandı:
`return Infinity;`. Ayrıca `s_ConfigBlock` "NaN"ı false sayarken `x_Config` Number NaN üretiyor (tutarsız).
**Düzeltme:** `{"NaN": "NAN", "Infinity": "INFINITY", "-Infinity": "(-INFINITY)"}` eşlemesi; `float(v)`
yerine doğrudan C sabiti üret.

### [Orta] reflect.py:39-43 – `thunk` Emitter durumunu sıfırlamıyor; geçici bildirimsiz kalıyor
Yalnızca `cls/memo/pre/scopes/fn_static` atanıyor; `tmp`, `hoisted`, `fn_locals`, `captured_map`,
`seq_stack` önceki fonksiyondan kalıyor ve `em.pre` ile `em.hoisted` thunk çıktısına hiç eklenmiyor.

Doğrulandı (`f(x:int = S + int(g()))`):
```c
static Any thunk_T_Th3_f(void *self, int argc, const Any *argv)
{
	(void)self, (void)argc, (void)argv;
	return any_num(T_Th3_f(..., ((_t1 = T_Th3_S, ((int64_t)_t1 + ...))))));
}
```
`_t1` bildirilmemiş. **Neden önemli:** Varsayılan argüman ifadesi geçici/`pre` üretirse derlenmeyen ya da
yanlış C. **Düzeltme:** `emit_nested` gibi CTX'i kaydet/geri yükle; thunk gövdesine `em.hoisted`
bildirimlerini ve `em.pre` satırlarını ekle.

---

## Düşük

### [Düşük] emit_calls.py:439 ve 512 – `XMLList.toString()` genel `LIST_M` dalında `List_toString`'e gidiyor
`LIST_M` "toString" içeriyor; XMLList'e özel dal (satır 512) hiç görülmüyor. Doğrulandı:
`return List_toString(AS3_NN(As3List *, l));`. Çok öğeli XMLList'te AS3 XML metnini döndürür
(`XmlList_toString`), burada öğeler virgülle birleştirilir. **Düzeltme:** XMLList denetimini `LIST_M`'den
önce yap.

### [Düşük] emit_calls.py:180 – `callback` içinde `split` maxsplit'siz
Nesne metni kendisi `", (void *)"` içerebilir (aynı dosyadaki `method_call` yorumu bunu tam olarak
anlatıyor); `e.c.split(...)` üç parça döndürünce `ValueError` → araç çöker.
**Düzeltme:** `rsplit(", (void *)", 1)`. (Şu anki başlıklarda callback parametresi yok: latent.)

### [Düşük] emit_calls.py:186-189 – Sınıf C fnptr yerine konurken kurucu aralığı denetlenmiyor
`(void *)X_new` her kurucu için veriliyor; C tarafı `X *(*)(void)` gibi çağırırsa parametreli kurucu
eksik argümanlarla çağrılır (UB). `emit_class`'taki `construct` bunu `ctor.params` ile koruyor.
**Düzeltme:** Parametreli kurucuda thunk/closure üret ya da TODO'ya düşür. (Latent.)

### [Düşük] emit_calls.py:83 ve 104 – C dizi argümanlarında çoklu değerlendirme / dal güvenliği
`LIST_INTS(l)` makrosu `l`'yi üç kez değerlendirir (`List_ints(l), ((l) ? (l)->length : 0)`); yan etkili
ifade üç kez çalışır ve sayım başka bir nesneden gelebilir. Altındaki C_ARRAYS dalı (101-105) etkili
argümanı geçiciye alıyor, bu dal almıyor. Ayrıca satır 104'te geçici `self.pre`'ye ekleniyor (seq çerçevesi
yerine): çağrı bir dalın içindeyse dizi ifadesi koşulsuz ve diğer argümanlardan önce değerlendirilir.
Şu anki başlıklarda `(int32_t *, uint32_t)` imzalı fonksiyon yok: latent. **Düzeltme:** Aynı geçici
desenini kullan; `LIST_INTS`'i fonksiyona çevir.

### [Düşük] emit_types.py:163 – Any→bool dönüşümü double/float NaN'da yanlış
Yalnızca `sct == "Number"` için `as3_truthy`; `double`/`float` (NUM_CT) için `(c != 0)` NaN'da true verir,
AS3'te `Boolean(NaN)` false. **Düzeltme:** Tüm ondalık tiplerde `as3_truthy` (veya `!(c == 0 || isnan(c))`).

### [Düşük] emit_types.py:96 ve 245-250 – Gereksiz koşul ve bayat yorum
`sct[:-2] in VALUE_STRUCTS and sct[:-2] in ("Point", "Rectangle", "Matrix", "ColorTransform")`: ikinci
denetim her zaman doğru (VALUE_STRUCTS zaten tam bu küme). `box_fn` yorumu "as2c.py takes them out of
VALUE_STRUCTS" diyor ama hiçbir kod VALUE_STRUCTS'i değiştirmiyor; `FlxPoint`/`FlxRect` dalları ölü.

### [Düşük] emit_classes.py:22-24 – Mutlak `[Embed]` yolunda `embed_path` hesaplanıp atılıyor
`source.startswith("/")` ise önce `embed_path(ci, source.lstrip("/"))` çağrılıp sonuç
`real_case(source.lstrip("/"))` ile eziliyor. İlk çağrı boşuna disk taraması yapıyor ve
`self.case_fixes`'e kullanılmayan düzeltmeler ekleyebiliyor (yan rapor kirli).
**Düzeltme:**
```python
path = self.real_case(source.lstrip("/")) if source.startswith("/") else self.embed_path(ci, source)
```

### [Düşük] emit.py:1746 ve 1768 – Nested fonksiyonda iki bitiş `return`'ü
`body += self.end_return()` sonra `if rct != "void": fn_lines.append("\treturn %s;")`: ikincisi
erişilemez. Doğrulandı: `return _penv->x; return 0; return 0;`. Zararsız ölü kod; ikincisini kaldır.

### [Düşük] emit.py:1492 – Üretilen C adlarında `$`
Sınıf gövdesi ifadeleri `$static` üye adıyla çevrilince `T_St_$static_static_env` gibi adlar oluşuyor
(doğrulandı). `$` standart C'de yok (GCC/MSVC uzantı olarak kabul ediyor); ayrıca `add_member`,
`$static` anahtarını "static twin" sanıp ada bir `_static` daha ekliyor. **Düzeltme:** `$static` yerine
`cid` ile güvenli bir ad (ör. `ClassBody`).

### [Düşük] emit.py:615 – `small_const` kullanılmıyor; yorum kodla çelişiyor
`small_const` hiç çağrılmıyor. `emit.py:21-25` ve `emit_expressions.py:413-414` yorumları
`int * int` çarpımında "küçük sabit varsa int64_t" diyor, ama kod her zaman `(Number)` çarpımı üretiyor.
Ya uygulanmalı ya yorum düzeltilmeli.

### [Düşük] emit.py:620 – Ölü parametre ve ölü kod
`num(e, other=None)`: `other` kullanılmıyor (çağrılar `self.num(a, b)`). `has_writes` (satır 510)
hiçbir yerde çağrılmıyor. `x_Binary`'deki `if e.kind is not None` dalı (emit_expressions.py:284-286)
ulaşılamaz (`x_Binary_inner` hiç `kind` döndürmüyor). `no_flatten` ekleniyor (emit_expressions.py:276)
ama hiç temizlenmiyor: fonksiyonlar/sınıflar arası birikir, id yeniden kullanımında yanlış düğüm
"flatten edilmez" sayılır.

### [Düşük] emit.py:1594 – `owned_cache` `id(body)` ile anahtarlanıyor ve hiç temizlenmiyor
Body nesnesi öldükten sonra id yeniden kullanılabilir; başka bir fonksiyonun aynı adlı değişkeni için
eski "owned" kararı döner ve `AS3_CAT_OWN` gereksiz yere açılabilir. **Düzeltme:** Anahtarı
`(body_node, name)` yap (nesne önbellekte tutulur) ya da her fonksiyonda temizle.

### [Düşük] reflect.py:104 – Embed yansıma kaydı `scid(m)`'yi yok sayıyor
`emit_class` statik embed dizisini `Class_scid(m)` adıyla tanımlarken burada `Class_m.name` yazılıyor;
`scname`/`static_twin` alan bir embed alanında yanlış sembol (link hatası).
**Düzeltme:** İki yerde `% (ci.name, scid(m))` kullan.

---

## Kapsam (incelenen dosyalar)

| Dosya | SHA-256 (kısa, 2026-12-09 00:03) |
| --- | --- |
| `tools/as2c/emit.py` | `162426D412E9399B` |
| `tools/as2c/emit_base.py` | `6E93DDFC2BB7009D` |
| `tools/as2c/emit_types.py` | `9BA82CCF69D022A5` |
| `tools/as2c/emit_stmt.py` | `44450EA526A25763` |
| `tools/as2c/emit_opt.py` | `18E32F06862BDB2D` |
| `tools/as2c/emit_classes.py` | `8FE1DDC4A614A06A` |
| `tools/as2c/emit_calls.py` | `C1C1618CAFC02894` |
| `tools/as2c/emit_expressions.py` | `ECEB2C987F69101A` |
| `tools/as2c/emit_config.py` | `C0B986C935DA7D1C` |
| `tools/as2c/reflect.py` | `93DA9FBBDA9AADA0` |

`emit_base.py` ve `emit_opt.py`'de kayda değer kusur bulunmadı (ortak `E`/`CtlTry`, `cid`/`cstr`,
site önbellekleri ve XML kısayolları doğru görünüyor).
