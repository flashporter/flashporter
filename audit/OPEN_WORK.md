# Açık işler

Yalnız açık olanlar; biten satır silinir. Yeni bir fikirden önce: [DENENENLER.md](DENENENLER.md).
**[çalıştırıldı]** 19 Aralık 2026'da küçük bir sınamayla görüldü, **[kodda]** kod okunarak görüldü, **[eski]** 8–13 Aralık
kaydı, yeniden bakılmadı.

Kural: oyunların kendi kodu (çevrilen Flixel dahil) değiştirilmez; düzeltme motorda ya da çeviricide, her oyun için yapılır.

## 1. Çöktürenler ve konsolda açılmayanlar

| İş | Bilinen |
| --- | --- |
| **RegExp uzun metinde yığını taşırıyor** | `/^a*$/` 32.768 harflik metinde PC'de çöküyor [çalıştırıldı]. Eşleyici her harfte kendini çağırıyor (`matchRepeat`); 3DS'te yığın 1 MB. Çözüm: özyinelemesiz eşleyici. |
| **Big Pixel Racing 64 MB'ta açılmıyor** | 0. karede OUT OF MEMORY (64 MB benzetimi, Azahar). `CityBase1` tek parça 26,7 MB. |
| **Fear Less!, FlxTeroids: LINEAR MEMORY FULL** (64 MB) | Koşum başına 8 kez (1 ve 4 MB'lık doku); oyun sürüyor, o doku çizilmiyor. FlxTeroids'in üç döndürülmüş sayfası 3,6'şar MB. |
| **`reflect.c` derlenmeyen C üretebiliyor** | Ada göre çağrılan bir işlevin varsayılan değeri geçici değişken isterse (`f(x:int = S + int(g()))`) `_t1` bildirilmiyor [çalıştırıldı]. Bugünkü oyunlarda yok. |

## 2. Bellek ve hız

| İş | Bilinen |
| --- | --- |
| 256'dan çok renkli gömülü resimler 4 bayt/piksel | Big Pixel Racing 26,7 MB, Snailiad 3 MB, Naya 2,4 MB. Piksel başına 2 bayt yarıya indirir. |
| Küçük blokların 8 baytlık başlığı | 3–5 MB [tahmin]; toplayıcının çekirdeği değişir. |
| Kingdom gerçek konsolda 30 fps | Karesi ~16,5 ms'ydi; motor kazançlarından sonra ölçülmedi. Önce gerçek 3DS kaydı gerekir. |
| Snailiad dünya kurulumu (kare 2833) | Azahar'da 10,0 s [eski]. Kalan: mini haritada ada göre arama (türsüz dizi), 954.512 sayılık CSV. Yön: çevirici dizinin eleman türünü çıkarsın. |
| Snailiad kare 4369 | 607 ms, oyunun kendi kodunda [eski]. |
| Toplayıcının işaretlemesi sürerken düşen kareler | Snailiad ortalama 57, o sırada 46–51 fps [eski]. Nedeni ayrılmadı: bariyer mi, adım mı. |
| Fear Less! tek kare 130 ms | Azahar'da 600–659. kareler, PC'de 1,33 ms [eski]. Kaynağı bulunmadı. |
| Yükleme kareleri | Anodyne 2,5 s, LevelUp bölüm başı 3,5 s, Snailiad kayıt 3,6 s [eski]. |
| citro3d'nin hedef değişiminde önbellek boşaltması | Snailiad profilinde ~%7 [eski]; kaynağı olmadan değiştirilmez. |

Oyunların kendi maliyeti (değiştirilmez, genel hızlanma düşürür): Snailiad karede 20 çarpışma ağacı kurar; Kingdom karede
18 çarpışma çağrısı ve tam ekran renk filtresi yapar; Anodyne her karede `sortables`'ı sıralar ve tam ekran efekt uygular; MODE
menüde 650 parçacık ayırır.

## 3. Flash'tan farklı davrananlar

Hepsi [çalıştırıldı], ayrıca işaretli olanlar dışında. Bugünkü oyunlarda görünen bir soruna bağlanmadı.

| Yer | Fark |
| --- | --- |
| `RegExp` | Geçersiz desen kabul ediliyor ve eşleşti diyor: `(?<name`, `a(`, `[a`. Adlı grup sonuçta alan olmuyor (`m.yil`). `[a-\d]` tireyi tanımıyor. `(?#yorum)` desteklenmiyor. `split(/(\d)/, 2)` sınırı aşıyor. |
| `Date` | `new Date(null)` şimdiyi veriyor (0 olmalı). `new Date(2000, NaN)` geçerli çıkıyor. Geçersiz tarihte `getTimezoneOffset()` 0. `2000-13-45T99:00` kabul ediliyor. |
| `XML` | `XML.ignoreWhitespace` gibi ayarlar yok. `x.b[0] = "9"` ağacı değiştirmiyor. Çok öğeli liste XML'e sessizce çevriliyor. `contains`, `insertChildAfter`, `replace`, `descendants` yok ya da işe yaramıyor. |
| `TextField` | `textColor` sonraki `text` atamasında siliniyor. `setTextFormat` aralık dışında hata vermiyor. `scrollH` sınırlanmıyor. `htmlText` okununca düz metin. `&#65;` gibi karakterler çözülmüyor. `replaceText(3, 1)` metni çoğaltıyor. `selectedText`, `getCharBoundaries` yok. Kalın, eğik ve altı çizili yazı düz çiziliyor [kodda]. |
| `JSON.parse` | Metin içinde ham satır sonunu kabul ediyor. |
| `DisplayObject.width` | Negatif değer kabul ediliyor (Flash yok sayar). |
| `stage.focus` | Atama odak olaylarını göndermiyor [kodda: düz bir alan]. |
| `TextBlock.createTextLine` | Kalan metnin tamamı tek satıra [kodda]. |
| `EventDispatcher` | Dinleyici tablosu `Object`: `toString` adlı bir olay çakışabilir [eski]. |
| `SoundMixer.computeSpectrum` | Hep sıfır; [tasarım](plans/AUDIO_SPECTRUM.md) hazır. |

**Eksik API.** Güncel liste `tools/api_registry/flash_api.json` (188 var, 40 kısmi, 26 yok); oyun başına
`tools/api_report.py`. Ayrıca `BitmapData`: `getPixels`, `setPixels`, `getVector`, `setVector`, `copyChannel`,
`getColorBoundsRect`, `floodFill`, `scroll`, `compare`, `histogram`, `pixelDissolve` [kodda: flash.h'de yok]. Çevirici: aynı
adlı iki özel namespace [eski]. Bugünkü oyunlar bunları çağırmıyor; yeni oyun isteyince yazılır.

## 4. Araçlar

| Yer | Sorun |
| --- | --- |
| `port_layers._params` | Dizi, işlev işaretçisi ve adsız `int` parametrede yanlış ad çıkarıyor, sarmalayıcı derlenmez [çalıştırıldı]. |
| `port.py` veri dosyaları | Dosya yalnız adı üretilen C'de geçiyorsa kopyalanıyor (`f.name in code`): `gen` yapılmadan `assets` sessizce eksik kalır, kısa adlar yanlış eşleşir [kodda]. |
| `port.py module_songs` | Müzik çalar sınıfı `src` dışındaki bir kütüphanedeyse yanlış yolu arar [kodda]. |
| `port.py` açılışı | Bozuk `port.json` okunur bir hata yerine Python dökümü verir [kodda]. |
| `lang.py apply` | Yalnız sınıfları gezer: paket düzeyindeki metin çevrilemez [kodda]. |
| Yapı | `emit.py`, `port.py`, `gpu.c`, `as3rt.c` çok uzun; `BitmapData` yapısı çok iş görüyor; `DisplayObject`'te aynı matris hesabı dört kez [eski]. Bölünürken oyunların `port/` dosyaları bozulmamalı. |

## 5. Yazıldı, gerçek 3DS'te ya da kendi hata durumunda denenmedi

- HOME menüsü ve uyku sırasında ses; ses akışı tamponu hataları.
- İki oyun karesi arasına düşen tuş basışları; tuş eşlemesi değişirken bırakılan tuş.
- Doku ayrılamayınca ne olduğu; 3D'de sağ gözün güncel kareyi görmesi.
- Nursery'nin (genç nesne alanı) New ve Old 3DS'teki hızı; Old 3DS için daha küçüğü.
- 19 Aralık'taki 64 MB düzeltmeleri (resimden yalnız gereken parçayı açma).

8 Aralık incelemelerindeki "Düşük" bulgulara yeniden bakılmadı; gerekirse
`git show 9fc4ba8:audit/reports/CODE_REVIEW_AS3_2026-12-08.md` ve aynı klasördeki öteki raporlar.
