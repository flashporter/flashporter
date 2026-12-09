# AS3 çekirdek incelemesi, 8 Aralık 2026

Kapsam: `as3/` altındaki bütün `*.c` / `*.h` dosyaları, `avm1.c` / `avm1.h` hariç (başka incelemeci), ve istendiği
gibi `flash/filters.c`, `flash/filters.h`, `flash/geom.c` (bunlar `as3/` altında değil, `flash/` altında).
Satır numaraları dosyaların bugünkü hâline göredir. Kod değiştirilmedi.

Sonuç: **0 yüksek, 4 orta, 14 düşük**. GC, mark/sweep, write bariyeri ve inflate/AMF kodu genelde çok
dikkatliydi; bulguların çoğu kenar durumlar ve teşhis kodu. Her bulgu için emin olmadığım yerde bunu yazdım.

## Orta

### M1 - `as3rt.c:5167-5175` - yerleşik bir `Class` değeri `new` ile [Embed] yolu gibi okunuyor

`as3_newv` yalnızca `As3_classTable` ve `As3_reflectTable`'a bakıyor; `any_classref` ise `is_real_class`
üzerinden `Array`, `Object`, `String`, `int` gibi yerleşik sınıfları da gerçek sınıf sayıyor
(`as3_builtin_class`, `builtinMade`). `as3_getDefinitionByName` de bu yerleşikleri isteyerek döndürüyor.

Sonuç: `var c:Class = getDefinitionByName("Array"); new c();` yolunda `as3_newv` `&As3List_class`
işaretçisini gerçek sınıf bulamıyor ve `Embed_object((const char *)klass)` çağırıyor - yani bir
`As3Class` yapısının baytlarını dosya yolu gibi okuyor. Doğru sonuç yeni bir Array olmalıyken yanlış
türde bir nesne (ya da gömülü dosya hatası) dönüyor.

Neden önemli: Dinamik tür oluşturan kod (`new type()`, deserializer'lar) sessizce yanlış nesne alır;
yapı işaretçisi dize gibi okunduğu için çöp yol adları da üretilebilir.

Düzeltme (en azından yanlış yolu kapatır):
```c
/* any_classref bunu sınıf saydıysa asla dosya yolu gibi okunmamalı */
if (!real) {
    if (is_builtin_class(k)) { /* yerleşik: $new'i yok, kendi AS3 sınıfından yapılmalı */
        as3_warn("new on a built-in class value", k->name);
        return ANY_NULL;
    }
    return Embed_object((const char *)klass);
}
```
(`is_real_class` `as3rt.c:5124`'te, `as3_newv`'den önce tanımlı: bu blok onu doğrudan kullanabilir.)

### M2 - `as3xml.c:371-386` ve `as3xml.c:494-500` - `any_to_xml` listedeki XML olmayan nesneyi XML diye döndürüyor

`Xml_first` yalnızca `tag != ANY_T_OBJ` kontrolü yapıyor:
```c
if (list == NULL || list->length == 0 || LIST_AT(list, 0).tag != ANY_T_OBJ) return NULL;
return LIST_AT(list, 0).u.p;
```
`any_to_xml` de bir `As3List` için doğrudan `Xml_first` sonucunu döndürüyor. Listenin ilk öğesi düz bir
`Object` (As3Dict), `Point`, `BitmapData`... ise bu işaretçi `As3Xml *` olarak dönüyor. Sonra
`x->name`, `x->childList` gibi alanlar okununca yanlış türden bellek okunuyor (çökme ya da bozuk veri).

Neden önemli: `emit_types.py:157` her `As3Xml *` dönüşümünde `any_to_xml` çağırıyor; kayıt dosyasından
okunan bir dizi (`[new Object()]`) XML'e dönüştürülünce tip karışması oluyor. Yorumun kendisi de
"else null" diyor, kod değil.

Düzeltme:
```c
As3Xml *Xml_first(const As3List *list)
{
    if (list == NULL || list->length == 0) return NULL;
    Any v = LIST_AT(list, 0);
    if (v.tag != ANY_T_OBJ || v.u.p == NULL || ((const As3Object *)v.u.p)->klass != &As3Xml_class) return NULL;
    return v.u.p;
}
```

### M3 - `as3rt.c:1743-1745` (ayrıca `1958-1961`, `2159-2162`) - NULL Array'de `length`/`splice`/`unshift` çöküyor

`List_setLength` ilk satırda `l->length` okuyor; `l == NULL` kontrolü yok. `List_unshift` ve
`List_spliceTo` de öyle (`vector_fixed_error` NULL'a dayanıklı, ama hemen ardından `l->compact`,
`l->length` geliyor).

Neden önemli: Flash'ta `null.length = 0`, `null.unshift(x)`, `null.splice(...)` yakalanabilir bir
TypeError #1009'dur. `emit_expressions.py:691` `a.length = n` için `AS3_NN` yazmıyor, yani
`var a:Array = null; a.length = 0;` doğrudan `List_setLength(NULL, ...)` üretip segfault veriyor.

Düzeltme (örnek, hepsinde aynı başlangıç):
```c
uint32_t List_setLength(As3List *l, uint32_t n, Any fill)
{
    if (l == NULL) { as3_null_error(); return 0; } /* #1009, Flash gibi */
    ...
```

### M4 - `as3rt.c:4372-4376` - tiplenmemiş Array üzerinde `a.length = n` gerçek uzunluğu değiştirmiyor

`dyn_set_in` bir `As3List` için özel bir `length` yolu içermiyor; en sonunda `dyn_props(...)` üzerinden
dinamik özellik olarak yazıyor. `dyn_get_in` ise `length`'i her zaman gerçek liste uzunluğundan okuyor
(`as3rt.c:4195-4198`). Yani `a.length` okununca gerçek değer, yazılınca gölge bir özellik: atama sessizce
kayboluyor.

Neden önemli: `var a:* = getArray(); a.length = 0;` (temizleme) hiçbir şey yapmaz - Flash'ta dizi boşalır.
Okuma/yazma asimetrisi bu hatayı göstermez, o yüzden teşhisi zordur.

Düzeltme (`find_field` aramasından önce):
```c
if (!isClass && as3_is_list_class(k) && strcmp(name, "length") == 0) {
    List_setLength((As3List *)object.u.p, AS3_UINT(any_to_num(value)), ANY_UNDEF);
    return value;
}
```

## Düşük

### L1 - `as3rt.c:1238` - `replace(desen, fonksiyon)` fonksiyonuna verilen konum bayt ofseti

`any_num((Number)(hit - s))` bayt farkı veriyor; Flash (ECMA-262 `replace`) eşleşmenin **UTF-16 kod
birimi** konumunu verir. `"éa".replace("a", fn)` için Flash `index = 1` verirken burada `2` gidiyor.
Neden önemli: fonksiyonla değiştirme yapan metin işleme kodunda sessizce yanlış konum.
Düzeltme:
```c
Any args[3] = { any_str(pat), any_num((Number)char_of(s, (int32_t)(hit - s))), any_str(s) };
```

### L2 - `as3rt.c:4875-4879` ve `4916-4921` - sayı gibi görünen anahtarlar ("1.5", "01", bool) dizin sayılıyor

`dyn_index_in` bir liste için `a["1.5"]` isteğinde `AS3_INT(1.5) = 1` öğesini döndürüyor;
`dyn_index_set_in` `a["1.5"] = v` yazısını 1. öğeye yazıyor. Ayrıca `dyn_index_set_in` her `key` için
`any_to_num` deniyor: `a[true] = v` 1. öğeye gidiyor. Flash'ta bunlar dinamik özellik adlarıdır
(Array dinamiktir; yalnız kurallı uint dizeleri dizindir).

Neden önemli: Kayıt/XML anahtarından gelen "01" / "1.5" gibi bir dize yanlış öğeyi okur ya da **mevcut
öğeyi ezer**.
Düzeltme (`dyn_has_in`'deki kontrolün aynısı):
```c
if (as3_is_list_class(k) && key.tag == ANY_T_STR) {
    Number n = as3_str_num(key.u.s);
    if (!isnan(n) && n >= 0 && n == as3_floor(n) && n < 4294967295.0 &&
        as3_streq(any_to_str(any_num(n)), key.u.s)) { /* yalnız kurallı yazım bir dizindir */
        return List_get(object.u.p, AS3_INT(n));
    }
}
```
(`dyn_index_set_in`'de `ANY_T_NUM` dışındaki anahtarlar için `any_to_num` denenmemeli.)

### L3 - `as3rt.c:2872` ve `3339` - aralık kontrolü olmadan `(int32_t)Number` (tanımsız davranış)

`any_as_prim('i')` ve `as3_is_value` içinde `v.u.n == (Number)(int32_t)v.u.n` var. `NaN`, `±Infinity`
ya da int aralığı dışındaki bir Number için çift→int dönüşümü C'de tanımsızdır (x86/ARM'da pratikte
saturasyon/çevirme olur ama derleyici bunu varsayamaz). `any_is_int` (`as3rt.h:175`) aynı işi aralık
kontrolüyle doğru yapıyor.
Düzeltme:
```c
case 'i':
    return any_is_int(v) && !(v.u.n == 0 && signbit(v.u.n)) ? v : ANY_NULL;
```
ve `as3_is_value` içinde:
```c
if (!strcmp(n, "int")) { return any_is_int(value); }
```

### L4 - `as3rt.c:532-539` - `toFixed` basamak sayısını kırpıyor, RangeError atmıyor

Flash `Number.toFixed(d)` için `d` 0..20 dışındaysa RangeError atar; burada `0` / `20`'ye kırpılıyor.
Neden önemli: hatalı argüman sessizce bambaşka bir çıktı verir (ör. `toFixed(-1)` tamsayı biçimi).
Düzeltme (hata kimliğinden tam emin değilim, mesaj Flash'ınkiyle eşleştirilmeli):
```c
if (digits < 0 || digits > 20) {
    as3_throw(as3_make_error("RangeError", "Error #1002: Number.toFixed() precision argument must be between 0 and 20.", 1002));
}
```

### L5 - `as3rt.c:2081-2097` - `lastIndexOf(v, NaN / ±Infinity)` yanlış başlangıç

`from != from` ise `from = n - 1` yapılıyor; AS3 parametresi `int` olduğu için `NaN` → `0` olmalı
(yalnız 0. öğe aranır). `-Infinity` de `(int64_t)from` dönüşümünde tanımsız davranışa giriyor
(`(Number)(int64_t)from`).
Düzeltme:
```c
if (!(from > -1e18 && from < 1e18)) { /* NaN, ±Infinity: int'e çevrimi gibi */
    from = from != from ? 0 : from < 0 ? 0 : n - 1;
}
```

### L6 - `as3.h:440-446` - `As3Array_set(a, 0xFFFFFFFF, v)` sarmadan dolayı sınır dışına yazıyor

`index + 1` `uint32_t` içinde 0'a sarıyor, `As3Array_set_length(a, 0)` kısalttıktan sonra
`a->items[0xFFFFFFFF]` yazılıyor. (0xFFFFFFFE bile `as3_size_mul` ile güvenle duruyor; yalnız tam
`UINT32_MAX` sessizce geçiyor.)
Düzeltme:
```c
if (index == UINT32_MAX) { as3_gc_no_room(index); } /* 32-bit uzunluk tutamaz */
if (index >= a->length) { As3Array_set_length(a, index + 1); }
```

### L7 - `as3gc.c:4595-4597` - census satırları `as3_alloc_site_name`'in tek statik tamponunu paylaşıyor

`name = as3_alloc_site_name(h->site);` statik bir `buf` döndürüyor; her satır aynı tampona işaret ediyor ve
en son çağrının adı bütün satırlarda yazılıyor (teşhis çıktısı yanıltıcı).
Düzeltme: `CensusRow`'a `char nameBuf[160]` ekleyip `snprintf(rows[...].nameBuf, ..., "%s", as3_alloc_site_name(h->site));`
ile kopyalamak.

### L8 - `as3rt.c:1800-1808` - `new Array(n)` `LIST_LENGTH_MAX` sınırını atlıyor

`List_setLength` 2^27 üzerini RangeError #1005 ile kesiyor (ve yorumu bunu "new Array(-1) gibi" diye
anlatıyor), ama `List_newLength` doğrudan `List_sized` çağırıyor. `new Array(0x10000000)` 3DS'te 2 GB'lık
bir blok istemeye, yani `as3_gc_no_room` ile OUT OF MEMORY'ye gidiyor; `a.length = 0x10000000` ise
yakalanabilir RangeError veriyor. Aynı sınır burada da uygulanmalı ya da bilinçli fark yorumda yazılmalı.
Düzeltme:
```c
if (n > LIST_LENGTH_MAX) { /* a.length = n ile aynı sınır */
    char m[96];
    snprintf(m, sizeof m, "Error #1005: Array index is not a positive integer (%s).", any_to_str(any_num(n)));
    as3_throw(as3_make_error("RangeError", as3_strdup(m), 1005));
}
return List_sized((int32_t)n);
```

### L9 - `filters.c:106` - büyük Perlin koordinatlarında `(int)t` tanımsız davranış

`t = v + PerlinN` ondalık kısımdan sonra `(int)t` ve `t - (int)t` kullanılıyor; yüksek oktavlarda
(`x * (1/baseX) * 2^o`) `t` int aralığını kolayca aşar. ARM'da doyurucu dönüşüm bütün sütunları aynı
kafese düşürür, x86'da başka sonuç verir - platforma göre değişen gürültü.
Düzeltme: `double fl = floor(t); a.b0 = ((int)fmod(fl, BSize + BSize)) & BM; a.r0 = t - fl;` gibi
aralığa indirgeyerek hesaplamak.

### L10 - `bytes.c:155-162` (yazımlar `98-106`, `354-370`, `406-411`) - `String(bytes)` aynı belleği veriyor, yerinde yazım bunu bozuyor

`As3Bytes_text` `b->data`'yı doğrudan döndürüp `textGiven = true` yapıyor. Büyüme yolunda
(`reserve_flat`) bu durum kopyalayarak korunuyor, ama uzunluk içinde kalan yazımlar (`As3Bytes_set`,
`put`/`copy_in`, `As3Bytes_clear`'in `b->data[0] = 0`'ı) ayrım yapmadan aynı belleğe yazıyor: elimizdeki
"değişmez" String'in içeriği değişiyor (ve Dict anahtarı olarak kullanıldıysa karma bozuluyor).
Düzeltme:
```c
static void detach_text(As3Bytes *b)
{
    if (!b->textGiven) return;
    char *data = as3_alloc_atomic(b->capacity ? b->capacity : b->length + 1);
    memcpy(data, b->data, b->length);
    b->data = data;
    b->textGiven = false;
}
```
ve `As3Bytes_set` / `copy_in` / `put` ile `As3Bytes_clear`'in yazma yolunda ilk çağrı.

### L11 - ölü / yanıltıcı kod

- `as3gc.c:3652-3664`: `young[]` listesi yalnız büyük blokları tutar (`nursery_note`: küçükler
  `youngSmall`'a gider), dolayısıyla bu döngüde `h->flags & GC_SMALL` hiçbir zaman doğru olamaz;
  `pool_free` dalı erişilemez. Zararsız ama okuyanı yanıltıyor.
- `as3rt.c:4262-4264`: içi boş `if (strncmp(name, "get_", 4) != 0) { /* yorum */ }`; koşulun bir etkisi yok.

### L12 - `as3rt.c:3343` - `x is Object` ilkel değerler için true

`value.tag != ANY_T_UNDEF && value.tag != ANY_T_NULL` kontrolü `5`, `"a"`, `true` için de doğru;
Flash'ta bu türler Object'in örneği değildir (`5 is Object` → false).
Düzeltme:
```c
if (!strcmp(n, "Object")) { return value.tag >= ANY_T_OBJ; }
```

### L13 - `as3xml.c:765` - XMLList öğesi null ise `xml_escape(NULL)`

`Xml_value` liste dalında `any_to_str(e)` NULL olabilir (`ANY_T_NULL` öğesi) ve `xml_escape`
`strlen`/`*p` ile NULL'ı okuyor. Aynı fonksiyonun tek değer dalı (771-774) null'ı "null" yapıyor;
liste dalı bunu atlıyor.
Düzeltme:
```c
const char *t = any_to_str(e);
sb_add(&out, xml_escape(t ? t : "null", false));
```

### L14 - `as3rt.c:2135-2145`, `2147-2183`, `4593-4612` - Vector işlemleri düz Array döndürüyor

`slice`, `splice`, `map`, `filter` sonucu `vector` işareti olmadan `List_new()` ile kuruluyor; Flash'ta
`Vector.<T>` üzerinde bunlar yine `Vector.<T>` döndürür (`fixed = false`). `as3_is_vector(v.slice())`
burada false oluyor.
Düzeltme (`List_slice`; `list_each` ve `List_spliceTo` için de aynısı):
```c
As3List *out = List_new();
...
if (l != NULL && l->vector) Vector_make(out, false); /* Vector'da sonuç yine Vector'dür */
return out;
```

## İncelenen dosyalar (kapsam listesi)

| Dosya | Durum |
| --- | --- |
| `as3/as3.h` | 1 bulgu (L6) |
| `as3/as3rt.h` | **bulgu yok** |
| `as3/as3rt.c` | 11 bulgu (M1, M3, M4, L1-L5, L8, L12, L14) |
| `as3/as3rt_internal.h` | **bulgu yok** |
| `as3/as3gc.c` | 2 bulgu (L7, L11) |
| `as3/as3xml.c` | 2 bulgu (M2, L13) |
| `as3/bytes.c` | 1 bulgu (L10) |
| `as3/allocstats.c` | **bulgu yok** |
| `flash/filters.c` | 1 bulgu (L9) |
| `flash/filters.h` | **bulgu yok** |
| `flash/geom.c` | **bulgu yok** |

Not: `as3/avm1.c` ve `as3/avm1.h` kapsam dışı bırakıldı (başka incelemeci).
