# Denenenler — yeni bir bellek ya da hız fikrinden önce buraya bak

Bir deneme bitince **sonucu ne olursa olsun** buraya bir satır yazılır: ne denendi, ne ölçüldü, kaldı mı geri mi alındı.

"Rehber" = [PORTING_GUIDE](../docs/PORTING_GUIDE.md) bölüm 8, "plan" = [AS2C_GENERAL_PLAN](../docs/AS2C_GENERAL_PLAN.md).

## Bellek

### Yapıldı, kullanılıyor (yeniden önerme)

| Ne | Nerede | Kayıt |
| --- | --- | --- |
| Hiç kullanılmayan bitmap'in pikseli yapılmaz; tek renkliyse renk olarak kalır | `BitmapData_lazyPixels`, `BITMAP_PIXELS` (flash.h) | plan, 22 Kasım |
| ≤256 renkli bitmap boştayken paketlenir (palet + piksel başına 1 bayt) | `BitmapData_packIdle` | rehber hata 65 |
| Gömülü ≤256 renkli resim baştan paketli okunur, sonra dosyadan yeniden okunabilir | `embed_packed`, `Embed_bitmapData` | plan, 23 Kasım |
| Paketli kaynaktan yalnız istenen parça açılır; GPU dokusu paletten yüklenir | `BitmapData_copyPixels`, gpu.c | test `@pack_part` (19 Aralık) |
| Kare kopyası büyük resme bakan bir görünümdür; ilk küçük parça kopyalanır | `copy_as_view` | test `@pack_view`, `@view_temp` |
| Dizi öğesi 16 yerine 8 bayt; küçük Rectangle öğenin içinde; küçük tam sayı dizileri int16 | `AnyBox`, `ANYBOX_T_RECT_IN` | plan, 22–23 Kasım |
| Blok başlığı 24 yerine 8 bayt | as3gc.c | plan, 22 Kasım |
| İki uçlu heap: havuz yukarıdan, malloc aşağıdan | `as3_gc_heap_region` | rehber hata 22 |
| 512 KB'tan büyük ByteArray 256 KB'lık sayfalarda | `reserve_pages` (as3/bytes.c) | rehber hata 53 |
| Kare içinde tek parça yer azalınca toplama | `burst_without_room` | rehber hata 51 |
| Linear bellek dolunca boştaki doku ve sesler bırakılır, delikler birleştirilir | `linear_give`, `linear_compact` | rehber hata 24 |
| 64 MB'ta linear heap 12 MB, resim önbelleği 2 MB | `PORT_SMALL_LINEAR_HEAP_KB` (main_3ds.c) | rehber hata 81 |

### Denendi, geri alındı ya da işe yaramadı

| Ne | Sonuç |
| --- | --- |
| Boştaki gömülü resmin piksellerini atıp dosyadan yeniden okumak (11 Aralık) | PC'de yalnız 0,1–1,7 MB kazanç (sayfalara bakan görünümler engelliyor). Azahar'da 64 MB ile Snailiad'ın 0906 kaydı 2354. karede durdu: 2960 KB tek parça yer yoktu. Parçalanmaya bir cevap olmadan yeniden önerme. |
| Normal bölgede linear heap'i 16 MB'ın altına indirmek | 10 MB ile Snailiad menüsünde 2,5 MB kaldı; 16'ya dönüldü, sonra Fear Less! yüzünden 24 MB oldu (rehber hata 40). |
| Parçalanmayı nursery ile çözmek | Çözmez: hiçbir blok taşınmaz, yalnız genç bloklar erken boşalır (rehber hata 22). |

### Başlanmadı (denenmiş sayma)

| Ne | Beklenen | Kayıt |
| --- | --- | --- |
| Küçük blokların başlığını kaldırmak | 3–5 MB [tahmin]; toplayıcının çekirdeği değişir | plan "Open" 1 |
| 256'dan çok renkli resim için piksel başına 2 bayt | bu resimlerde yarı yarıya [tahmin]; Big Pixel Racing `CityBase1` 26,7 MB → ~13,4 MB, yine de tek parça | plan "Open" 2, rehber hata 82 |
| Tek renkli / gri resim için A8 / LA8 doku | yalnız GPU belleği: 1411 resmin 325'i tek renk, 115'i gri; RGB565 / RGBA4 yalnız 6 resimde kayıpsız | plan "Open" 16, 20 |
| Büyük, yalnız okunan resim piksellerini ByteArray gibi sayfalarda tutmak | tek parça yer ihtiyacı kalkar, toplam aynı kalır; piksellere doğrudan bakan her yol değişir | 19 Aralık'ta konuşuldu |

Neyin büyük olduğu oyun oyun ölçülür: AGENTS.md 6.2 adım 9, sonuçlar rehber hata 82.

## Hız ve GPU

| Ne | Sonuç | Kayıt |
| --- | --- | --- |
| `SwfClip` için 4'lük ya da 16'lık koşum; resmi yapmadan önce 10+ kare beklemek | Daha kötü: 4'lük çok GPU komutu, 16'lık tek tuğla için hepsini yeniden yapıyor, beklerken taramak pişirmekten pahalı. 8'lik koşum + 4 kare kaldı. | rehber hata 76 |
| SM63'te sabit yüksek ayrıntı / çok büyük sayfa bütçesi | ~4 FPS'ten 2,9'a düştü; kırpılmış sayfalar + 12 MiB bütçe seçildi | Codex `SM63.md`, koşum 19–20 |
| Kingdom suyunda her şeridin ilk satırını örneklemek | Reddedildi (hata arttı); orta satır seçildi | Codex `FlashPorter.md` |
| Kingdom'da bir GPU yüzeyini tekrar tekrar CPU çizimine düşüren VRAM denemesi | Reddedildi; VRAM bankası sınırını aşmayan ayırma kullanılıyor | Codex `FlashPorter.md` |
| `-O3 -flto=4 -fno-math-errno` | Yalnız Kingdom'da yerel deneme; başka oyunda doğrulanmadığı için varsayılan değil | Codex `FlashPorter.md` |
| `C3D_FrameBegin`'i oyunun güncellemesinden önceye almak | Yapılamadı: güncellemede GC render hedeflerini bırakıyor, citro3d kare içinde buna izin vermiyor | plan, "Moving C3D_FrameBegin" |
| Farklı renk tonlarını tek GPU koşumunda birleştirmek (Kingdom, 10 Aralık) | Kazanç yok, geri alındı | — |
| citro3d'nin hedef değişiminde önbellek boşaltma bayrakları | Dokunulmadı: kaynağı olmadan doğrulanamadı. Konsolda sorun çıkarsa `PORT_CFLAGS=-DPORT_SPLIT_TARGETS` | rehber hata 29 |
| Yandan görünen oyunlara tek resimden derinlik haritası | 12 oyunda denendi; katmanların ötesinde bir şey vermiyor | rehber 7.3 |

Codex kayıtları: `C:\Users\furka\Documents\Codex\2026-12-12\c-users-furka-documents-github\outputs\`.

Darboğaz olmadığı ölçülenler (24 Kasım, eski kopyada): PF-04 (`end_frame` bekleme), PF-17 (`SYNCDRAW` ~1 ms), PF-18 (doku
yükleme tek başına), PF-20 (ses ve `Gpu3ds_prepare`).

## Çevirici

| Ne | Sonuç | Kayıt |
| --- | --- | --- |
| `push_rect`'i yapısal yapmak | Üretilen C birebir çıkmadı (Level Up! 1 → 0); geri alındı | [MIMARI_HEDEFLER](../docs/MIMARI_HEDEFLER.md), "Adım C" |
| `bool_sites`'ı yapısal `conv` ile değiştirmek | 5 yerden 1'ini yakaladı; metin geçişi geri kondu | aynı |
| `conv`'un kaynak bilgisini koruması | T_NullAsLocal bozuldu; geri alındı | aynı |
| `x_Binary`'de metin / türsüz işlenen için geçici değişken | Metin zincirlerini, T_Date, T_DictKeys ve T_Globals'ı bozdu; yalnız sayılar için açık | plan, "the temporary in x_Binary" |
| `xml_first()` yardımcısı | Aranan desen üretilen C'de hiç yok; sayı değişmedi | aynı |
| `QUALITY_C`'nin iki önerisi (`media.c` ve `as3rt.h`) | Derlemeyi bozuyor; uygulama | `voices` ileri bildirimi ve `as3_null_error` bildirimi gerekli |

## Hata değil, değiştirme

Ruffle ve ES3'e göre bilerek böyle:

- `Dictionary`'de `d[1]` ile `d["1"]` aynı kayıttır; Array üzerinde `for..in` anahtarı sayıdır.
- Global `match` boş eşleşmeleri de sayar; `"ab".split(/a*/)` ve `"".split(/.*/)` ES3 gibi davranır. Ruffle burada farklıdır.
- `RegExp`'in `\d \w \s`, açgözlü ve tembel tekrar, `$1 $& $$`, `i` katlaması (tam Unicode) `T_RegExp` ile sınandı.
- Konsolda saat dilimi yoktur: yerel saat UTC'dir (`Date.as`).
- 120 FPS isteyen oyun ekran turu başına bir kare çalışır; Flixel'in geçen süresi oyun hızını korur.
