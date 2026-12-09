# Date denetimi (8 Aralık 2026)

**İncelenen:** `tools/as2c/lib/Date.as` (308 satır), `tools/as2c/tests/cases/T_Date.as` ve
`T_Date.expected`, Ruffle `core/src/avm2/globals/Date.as` + `date.rs`, oyun kaynaklarında `Date`
kullanımı (`original/` klasörleri).
**Not:** İstenen `tools/as2c/lib/Date.cs` bu depoda yok; portun Date uygulaması `Date.as` ve
as2c onu C'ye çeviriyor (`generated/game/gen/Date.c`).
**Sınır:** Flash Player veya 3DS donanımı çalıştırılmadı. Flash davranışı ECMA-262, Ruffle
uygulaması ve 27 Kasım Ruffle karşılaştırmasından okundu. Saat dilimi yoktur (yerel = UTC):
belgelenmiş uyarlama. Geçerli tarihte `getTimezoneOffset()` = 0 bilinçlidir.

## Özet

| # | Bulgu | Önem | T_Date'te |
| --- | --- | --- | --- |
| D-01 | `new Date(null)` şimdiki zamanı verir (Flash: epoch 0) | Orta | yok |
| D-02 | Çok argümanlı kurucuda `NaN` ay, tek argümanlı tarih gibi okunur | Orta | yok |
| D-03 | Setter'a açıkça verilen `NaN`, verilmemiş gibi mevcut değeri korur | Orta | yok |
| D-04 | Geçersiz tarihte `getTimezoneOffset()` 0 (Flash: NaN) | Düşük | yok |
| D-05 | `*UTC` özelliklerinin setter'ları yok | Orta | yok |
| D-06 | `Date.parse` eski biçimde `GMT`/`UTC` ofsetini yok sayar | Orta | yok |
| D-07 | `Date.toJSON` yok | Orta | yok |
| D-08 | Geçersiz tarihte `toLocaleTimeString()` = `NaN:NaN:NaN` | Düşük | yok |
| D-09 | ISO ayrıştırma aralık denetlemez; kolonsuz dilim yanlış okunur | Orta | yok |
| D-10 | Eski ayrıştırıcı alan tekrarını reddetmez, 2 haneli yılı eşlemez | Düşük | yok |
| D-11 | `makeTime` bileşenleri 32-bit `int()` ile sarar | Düşük | yok |
| D-12 | `makeDay` `ToInteger` yerine `Math.floor` kullanır | Düşük | yok |
| D-13 | 0-99 yıl eşlemesi yalnız tam sayıda çalışır | Düşük | kısmi |

## Bulgular

### D-01 - `new Date(null)` şimdiki zaman olur (Orta)

**Flash:** Tek argüman `null` ise sayıya çevrilir (`0`) ve tarih 1 Ocak 1970 olur. Ruffle
`date.rs: init` yalnız `Value::Undefined` için "şimdi" der; `Value::Null` `coerce_to_number` ile 0 olur.
**Port:** `Date.as:17-18` `yearOrTimevalue == null && isNaN(month)` kontrolüyle "şimdi"ye gider.
AS3 varsayılan parametresi `null` olduğu için `new Date()` ile `new Date(null)` ayırt edilemez.
**Test:** yok.

```as3
trace(new Date(null).getTime()); // Flash/Ruffle: 0, port: şimdiki zaman
```

### D-02 - Çok argümanlı kurucuda `NaN` ay (Orta)

**Flash:** İki veya daha fazla argüman varsa yıl/ay/gün yoluna gidilir; ay `NaN` ise tarih
geçersizdir. Ruffle `date.rs: init` `args.len() > 1` kontrolünden sonra `DateAdjustment::check_value`
ile sonlu olmayan değeri reddeder.
**Port:** `Date.as:19-23` argüman sayısına değil `isNaN(month)` değerine bakıyor; `new Date(2026, NaN, 15)`
tek argümanlı `new Date(2026)` gibi 2026 ms olur.
**Test:** yok (T_Date yalnız geçerli ayı ve 12 ay taşmasını sınar).

```as3
trace(new Date(2026, NaN, 15).getTime()); // Flash/Ruffle: NaN, port: 2026
```

### D-03 - Setter'da açık `NaN` "verilmemiş" sayılır (Orta)

**Flash:** Yalnız verilmeyen argüman mevcut değeri korur; açıkça `NaN`/`undefined` verilirse sonuç
`NaN` olur. Ruffle `DateAdjustment::check_value`: `Some(Some(v))` sonlu değilse `None` → geçersiz.
**Port:** `Date.as:197-241` bütün setter'lar `isNaN(month/minute/second/millisecond)` görünce
mevcut değeri kullanır. `setFullYear(2021, NaN)` ayı korur.
**Test:** yok.

```as3
var d:Date = new Date(2020, 0, 15);
trace(d.setFullYear(2021, NaN)); // Flash/Ruffle: NaN, port: 2021-01-15
```

### D-04 - Geçersiz tarihte saat dilimi ofseti (Düşük)

**Flash:** Geçersiz tarihte `getTimezoneOffset()` `NaN` döner. Ruffle `date.rs:
get_timezone_offset`, `date_time()` yoksa `NaN` verir.
**Port:** `Date.as:171` ve `:261` her durumda 0 döndürür.
**Test:** T_Date yalnız geçerli `now` için 0'ı sınar.

```as3
trace(new Date(NaN).getTimezoneOffset()); // Flash/Ruffle: NaN, port: 0
```

### D-05 - `*UTC` özelliklerinin setter'ları yok (Orta)

**Flash:** `fullYearUTC`, `monthUTC`, `dateUTC`, `hoursUTC`, `minutesUTC`, `secondsUTC`,
`millisecondsUTC` yazılabilir; `dayUTC` ve `timezoneOffset` salt okunurdur. Ruffle `Date.as` bu yedi
özellik için setter tanımlar.
**Port:** `Date.as:262-269` yalnız getter tanımlar; atama salt-okunur özelliğe düşer.
**Test:** yok.

```as3
var d:Date = new Date(0);
d.fullYearUTC = 2000; // Flash: yılı 2000 yapar, port: salt okunur
```

### D-06 - `Date.parse` `GMT`/`UTC` ofsetini yok sayar (Orta)

**Flash:** `Date.parse` içindeki `GMT±HHMM` / `UTC±HHMM` ofseti sonuca uygulanır. Ruffle
`date.rs: parse_full_date` `GMT`/`UTC` belirtecini ayrıştırır ve `new_timezone` ile hesaplar.
**Port:** `Date.as:138-165` bu belirteci hiç okumaz (sayı olmadığı için yok sayılır); yerel = UTC
olduğundan ofset kaybolur.
**Test:** yok; RF-18/RF-40'ta açık.

```as3
trace(Date.parse("Jan 1 1970 00:00:00 GMT-0500")); // Flash/Ruffle: 18000000, port: 0
```

### D-07 - `Date.toJSON` yok (Orta)

**Flash:** `JSON.stringify(new Date(...))` `toJSON` üzerinden `toString()` sonucunu tırnaklı yazar.
Ruffle `Date.as` `prototype.toJSON` tanımlar.
**Port:** `Date.as` sınıfında `toJSON` yok; JSON serileştirmesi Date'i boş bir nesne olarak yazar.
**Test:** yok; RF-40'ta açık.

```as3
trace(JSON.stringify(new Date(0))); // Flash: "\"Thu Jan 1 ... GMT+0000 1970\"", port: "{}"
```

### D-08 - Geçersiz tarihte `toLocaleTimeString` (Düşük)

**Flash:** `"Invalid Date"`. Ruffle `date.rs: to_locale_time_string`, `date_time()` yoksa
`"Invalid Date"` verir.
**Port:** `Date.as:306` `isNaN` kontrolü yapmaz; `two(NaN)` yüzünden `"NaN:NaN:NaN"` yazar.
**Test:** T_Date geçersiz tarihte yalnız `toString`/`toDateString`/`toTimeString` sınar.

```as3
trace(new Date(NaN).toLocaleTimeString()); // Flash/Ruffle: Invalid Date, port: NaN:NaN:NaN
```

### D-09 - ISO ayrıştırma aralığı denetlemez (Orta)

**Flash:** ISO 8601 alanları aralıklıdır (ay 1-12, gün ayın günü); taşan değer `NaN` olur
(ECMA-262 15.9.1.15). Ruffle ISO biçimini hiç okumaz (`parse_date` yalnız `/` ayırır), bu yüzden
burada referans ECMA'dır.
**Port:** `Date.as:115-137` alanları doğrulamadan `makeDay`'e verir; taşan değer sessizce normalize
edilir. Ayrıca `+0100` gibi kolonsuz dilim `split(":")` yüzünden 100 saat sayılır (`:126-127`).
**Test:** T_Date yalnız geçerli ISO'yu (`Z`, `+01:00`, tarih) sınar.

```as3
trace(Date.parse("2026-02-30")); // Flash/ECMA: NaN, port: 2 Mart 2026
trace(Date.parse("2026-13-01")); // Flash/ECMA: NaN, port: 1 Ocak 2027
```

### D-10 - Eski biçim ayrıştırıcısı sezgisel (Düşük)

**Flash:** Aynı alan iki kez gelirse ayrıştırma başarısız olur; `MM/DD/YYYY` biçiminde yıl 4 hanelidir.
Ruffle `parse_full_date` yıl/gün/saat tekrarında `None` döner; `parse_date` 4 haneli yıl ister.
**Port:** `Date.as:158-161` her sayıyı sırayla gün veya yıla yazar, son gördüğünü kazanır; yüzyıl
eşlemesi yapmaz.
**Test:** T_Date yalnız `YYYY/MM/DD`, `Mon DD YYYY` ve anlamsız metni sınar.

```as3
trace(Date.parse("Jan 1 2026 2027")); // Ruffle: NaN, port: 1 Ocak 2027
trace(Date.parse("11/19/26"));        // Ruffle: NaN, port: 19 Kasım 26 (yıl 26)
```

### D-11 - `makeTime` 32-bit `int()` taşması (Düşük)

**Flash:** Saat/dakika/saniye/ms bileşenleri çift duyarlıklı sayı olarak toplanır; büyük değerler
günlere taşar. Ruffle `DateAdjustment::calculate` `i64` kullanır.
**Port:** `Date.as:78` her bileşene 32-bit `int()` uygular; 2³¹'i aşan ms (veya saat) işaretli 32
bite sarılır.
**Test:** yok.

```as3
trace(new Date(1970, 0, 1, 0, 0, 0, 2147483648).getTime()); // Flash/Ruffle: 2147483648, port: -2147483648
```

### D-12 - `makeDay` kesirleri aşağı yuvarlar (Düşük)

**Flash:** `MakeDay` bileşenleri `ToInteger` ile sıfıra doğru keser; `-0.5` → 0. Ruffle `as i64`
cast'i aynı sonucu verir.
**Port:** `Date.as:85-86,91` `Math.floor` kullanır; negatif kesir bir önceki aya/güne kayar.
**Test:** yok.

```as3
var d:Date = new Date(2026, -0.5, 1);
trace(d.getFullYear(), d.getMonth()); // Flash/Ruffle: 2026 0, port: 2025 11
```

### D-13 - 0-99 yıl eşlemesi yalnız tam sayıda (Düşük)

**Flash:** `ToInteger(year)` 0-99 aralığındaysa 1900 eklenir; `99.5` → 1999. Ruffle `map_year`
`year < 100` kontrolüyle 99.5'i 1999.5 yapar, sonuç 1999 olur.
**Port:** `Date.as:26-27` ve `:106-107` yalnız `y == Math.floor(y)` ise eşler; `new Date(99.5, 0)`
yılı 99 olur.
**Test:** T_Date yalnız `new Date(99, 0)` → 1999 sınar.

```as3
trace(new Date(99.5, 0).getFullYear()); // Flash/Ruffle: 1999, port: 99
```

## Doğru olanlar

- Gün/ay/yıl aritmetiği ve artık yıl doğru: 2024-02-29, 2023-02-29'un Mart'a taşması, 12. ayın
  sonraki yıla geçmesi, hafta günü. T_Date bunları sınar.
- `timeClip` ±8.64e15 sınırını ve sıfıra doğru yuvarlamayı tam uygular (`Date.as:96-101`).
  Ruffle chrono aralığıyla daha erken keser; port burada ECMA'ya daha yakın.
- Geçersiz tarihte `setMonth`/`setDate`/`setHours`... `NaN` döndürür; `setFullYear` 1970 tabanını
  kullanır (`Date.as:197-202`). ECMA böyle; eski RF-18 notunun "hepsi 1970'e dönmeli" ifadesi doğru değil.
- Getter'lar geçersiz tarihte `NaN` döndürür (D-04 hariç); `valueOf`, `<` karşılaştırması ve `time`
  özelliği çalışır. T_Date/T_ObjectNumber bunları sınar.
- `SharedObject` Date'i `D<ms>` olarak yazıp `new Date(ms)` ile okur
  (`tools/as2c/lib/flash/net/SharedObject.as:153,198`).

## Oyunlarda kullanım

`original/` kaynaklarında Date kullanımı temel:

- `blockscometh/original/src/SWFStats/HighScores.as:94` - `new Date()`
- `fearless/original/src/com/newgrounds/API.as:374` - `new Date(int(_loc2_.time) * 1000)`
- `fearless/original/src/com/greensock/loading/core/LoaderItem.as:15` - `new Date().getTime()`
- `kingdom/original/mochi/as3/MochiServices.as:304` - `(new Date()).time`
- `levelup/original/com/titch/LevelUp/backend/LevAchievements.as:295-296` - `new Date()` + `toDateString()`
- `snailiad/original/mx/utils/ObjectUtil.as:150-151` - iki Date'in `getTime()` karşılaştırması

Bunlar D-01, D-06, D-07, D-09 gibi uçları değil; "şimdi", tek sayı kurucu, `getTime`, `time` ve
geçerli tarihte `toDateString` yollarını kullanır. Buna karşılık kütüphane/API kodu (Newgrounds,
Mochi, mx.utils) `Date.parse`, setter ve `*UTC` özelliklerine de dokunabilir.

## Öneriler

1. **Önce D-01/D-02/D-03:** Kurucuda ve setter'larda değer (`isNaN`) yerine `arguments.length` ile
   "verildi mi" ayrımını yap; tek argümanda `null` ile eksik argümanı ayır.
2. **Sonra D-06/D-09/D-10:** `parse`'ı tek bir doğrulayıcı çekirdeğe indir: alan aralıkları, dilim
   (`GMT`/`UTC` dahil) ve alan tekrarı reddi.
3. **API yüzeyi D-05/D-07/D-08:** `*UTC` setter'ları, `toJSON`, geçersiz tarih koruması.
4. Her düzeltme için T_Date'e birer vaka ekle; özellikle `new Date(null)`, `new Date(2026, NaN)`,
   `setFullYear(2021, NaN)`, `Date.parse("... GMT-0500")`, `Date.parse("2026-02-30")`,
   `JSON.stringify(new Date(0))` ve `new Date(99.5, 0)`.
