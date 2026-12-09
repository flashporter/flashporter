# Jangaroo'nun dil testleri ve JooFlash (3 Aralık 2026)

Jangaroo (CoreMedia, Apache 2.0), ActionScript 3'ü JavaScript / TypeScript'e çeviren bir derleyici. Kendisi 3DS için
kullanılamaz; dil testleri as2c'ye alındı.

## Dil testleri

Kaynak: `CoreMedia/jangaroo-libs`, `jangaroo-compiler-itests`. Yerleri: `tools/as2c/tests/cases/package1`, `package2`,
`package3`; onları çağıran 21 test `T_Joo*.as`. Neyin alındığı ve değiştirildiği `cases/JANGAROO.txt` içinde.

Beklenen sonuçlar **Flash'ın** bilinen davranışına göre yazıldı, Flash Player'da çalıştırılıp karşılaştırılmadı. Jangaroo'nun
JavaScript'e özgü sonucu farklıysa testin satırında yazıyor.

### Bulunan ve düzeltilen hatalar

| Ne | Önce | Flash |
| --- | --- | --- |
| `var s:String = o.yok` (parametre, dönüş değeri, alan da) | `"undefined"` metni | `null` |
| `x is int`, `x is uint`, `catch (e:int)` | her sayı için doğru | yalnız o türe sığan sayı |
| `o.f()`, `o["f"]()`: nesnede duran fonksiyonun `this`'i | boş | nesne |
| `x is t`, `t` bir arayüz ya da `Class` | yanlış | doğru |
| `interface A extends B, C` | `C` ve üstteki arayüzün `is` sonucu kayıp | ikisi de |
| `T(x)`, `x` bir `T` değilken | denetimsiz | TypeError 1034 |
| `arguments`, dinamik çağrıda parametrelerden fazlası | kayıp | hepsi |
| Türü belirsiz dizide `sort`, `sortOn`; her dizide `forEach`, `map`, `filter`, `some`, `every`, `insertAt`, `removeAt` | yok | var |
| `String({toString: function...})` | `[object Object]` | fonksiyonun sonucu |
| `nesne.constructor` | yok | sınıfı |
| Aynı adlı nesne alanı ve statik metot | bağlanmıyordu | ikisi ayrı |
| `var f = function g(n) { g(n - 1) }` | `g` bilinmiyordu | fonksiyonun kendisi |
| `include "dosya.as"` | okunmuyordu | dosyanın metni |
| Döngü olmayan satırda etiket: `ad: { break ad; }` | okunmuyordu | bloğun sonuna gider |
| `for (nesne.alan in o)`, `for (a[n] in o)` | derlenmiyor ya da yazma engelsiz | sıradan atama |
| Paketten sonra `{ class X {} }` (Starling 1.x AGALMiniAssembler) ve sınıfsız dosyada kod (DragonBones) | okunmuyordu | çalışır |

Kendi yazdığımız ek testler: `T_LangMore`, `T_FileLevel`.

### Alınmayanlar

* Yalnız JavaScript'te anlamlı testler (`joo.*`, açıklama bilgisi okuma, `assert`).
* `jangaroo-tools` deposundaki 174 dosya üretilen JavaScript'i denetliyor; yalnız okunabildikleri denendi: 174'ün 174'ü
  okunuyor. Sonuçları denetlenmedi.

## JooFlash (`jooflash-4.1` dalı)

Flash sınıflarının tarayıcı için yazılmış hali: 447 dosya, son kayıt 18 Nisan 2022. Bakılan: hangi sınıfların gövdesi dolu.

* Dolu olanlar `TextField`, `DisplayObject`, `Stage`, `Graphics`, `Rectangle`, `Matrix`, `Timer` gibi sınıflar. Hepsi bizde var.
* `filters`, `net`, `media`, `globalization`, `text.engine` neredeyse tamamen boş iskelet.
* Bizde olmayıp onlarda 3'ten fazla dolu metodu olan birkaç küçük sınıf var: `StyleSheet`, `describeType`, `SimpleButton`,
  `XMLDocument`.

Sonuç: alınacak bir şey yok. Davranış için Ruffle daha iyi kaynak.
