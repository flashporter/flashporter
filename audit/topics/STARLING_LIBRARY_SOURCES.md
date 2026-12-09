# Starling projeleri: kütüphane kaynakları ve Nape (3 Aralık 2026)

**Durum: bekliyor.** Nape işi Platform Game'in sırasına bırakıldı (kullanıcının kararı). Buradaki hiçbir kütüphane henüz
as2c'den geçirilmedi.

Yollar `C:/Users/furka/Documents/GitHub` klasörüne göredir.

## Kaynaklar nerede

| Proje | Oyunun kendi kodu | Yalnız .swc olarak gelen kütüphaneler |
| --- | --- | --- |
| hungryhero, dynamic-lighting, particle-system, starling-recipes, starling-samples | `<proje>-3ds/original/` | yok |
| zfstarlingtd | `zfstarlingtd-3ds/original/` (Starling 1.3 de içinde) | yok |
| lava-river | `lava-river-3ds/original/v0..v4` | `feathers.swc`: içinde Feathers, Starling, Signals ve GTween var |
| platformgame | `platformgame-3ds/original/` | Nape, DragonBones, Feathers, Signals. Ash'in kaynağı var |
| whack | `whack-3ds/original/` | `screens.swc`, oyunun kendi dosyası: 2 küçük kod dosyası, gerisi çizim |
| flappy-starling | `_flappy_starling/src` (projenin `original/` klasöründe kod yok) | yok |
| starling-template | büyük ihtimalle `_starling_framework/samples/scaffold_mobile` (doğrulanmadı) | yok |

Starling'in kendisi zfstarlingtd dışında hiçbir projenin `original/` klasöründe yok. Her oyunun yazıldığı sürüm ayrıca
belirlenmeli. Elde 2.8 (`_starling_framework`), 1.3 (`_platformgame/starling`) ve 1.2 (`_starling_libs`) var; diğer sürümler
Gamua/Starling-Framework deposunun etiketlerinde (v0.9 - v2.8).

## İndirilenler: `_starling_libs/`

Sürüm, .swc'nin içindeki derleme tarihinden seçildi, sonra sınıf adları karşılaştırıldı. Sınıfların içindeki kod
karşılaştırılmadı.

| Klasör | Kaynak | Oyun | .swc ile karşılaştırma |
| --- | --- | --- | --- |
| `feathers_20121005` | feathersui/feathersui-starling `c571ef49` | lava-river | Feathers sınıflarının hepsi var |
| `starling_20121005` | Gamua/Starling-Framework `db4e28df` (1.2) | lava-river | yalnız tarihe göre seçildi |
| `gtween_2015` | gskinner/GTween `559738c` | lava-river | .swc'dekinden yeni, farklı olabilir |
| `feathers_1.0.0` | `v1.0.0` etiketi | platformgame | 110 sınıfın 110'u var |
| `dragonbones_2.3` | DragonBones/DragonBonesAS `c3fab97` | platformgame | DragonBones sınıflarının hepsi var |
| `signals_0.9` | robertpenner/as3-signals `94abaf3` | platformgame, lava-river | 48 sınıfın 48'i var |
| `nape_2.0.9` | deltaluca/nape `6efa028` | platformgame | Haxe, aşağıya bakın |

## Nape, Haxe ile yazılmış

İlk kayıttan (21 Temmuz 2011) beri Haxe. Geçmişindeki `.as` dosyaları örnek programlar ve bir hız testi. Kaynak `.cx`
dosyaları: yazarın `caxe` aracı bunlardan `.hx` üretir, Haxe de .swc'yi. as2c ikisini de okumaz.

1. **Haxe 3'ün `-as3` hedefi (denenmedi, önce bu denenmeli).** Haxe kodundan ActionScript yazar; geri çıkarılmış koddan daha
   temiz olması beklenir [tahmin]. Haxe 3 derleyicisi gerekir (kurulu değil, **kurmadan önce kullanıcıya sorulacak**). `.hx`
   dosyaları `caxe` ile ya da içinde varsa Nape 2.0.9'un haxelib paketinden alınır (bakılmadı).
2. **FFDec ile .swc'den geri çıkarmak (denendi).** FFDec kurulu. `nape-dev.swc`: 54 saniyede 298 dosya, 182.355 satır [ölçüldü].
   101 dosyada geçerli ActionScript olmayan `§§` satırları var (1.857 `§§push`, 1.782 `§§pop`), ama as2c bu ikisini zaten
   tanıyor: 298 dosyanın 298'i de okunuyor [ölçüldü]. C'ye çevirme ve çalıştırma denenmedi. Kod `avm2.intrinsics.memory`
   (hızlı bellek komutları) ve birkaç `§§findproperty`, `§§slot`, `§§newactivation` da kullanıyor; bunlar denenmedi.
   Bu yüzden ikinci yol sanıldığından kolay olabilir: sıra gelince ikisi de denenip karşılaştırılmalı.

Hangi yol seçilirse seçilsin çıkan kod as2c'den geçmeli. 3DS'teki hızı bilinmiyor.

İkinci yolu tekrarlamak için .swc'nin (zip dosyasıdır) içinden `library.swf` alınır, sonra:

```
java -jar ffdec.jar -export script CIKTI library.swf
```

## Fizik motorları: izlenecek yol (kullanıcının kararı, 3 Aralık 2026)

Box2D kullanan bir oyun gelirse:

1. **Önce Flash sürümü çevrilir.** Box2DFlash (Box2D 2.0/2.1'in ActionScript'e çevrilmiş hali, kaynağı açık) oyunun diğer kodu
   gibi as2c'den geçer. Oyun Flash'taki gibi davranır, ayrı bir bağlantı katmanı gerekmez.
2. **Sonra ölçülür.** 3DS'te yavaşsa profil alınır ve çevrilen C, aynı dönemin özgün Box2D koduyla (2.x, C++) karşılaştırılır.
   Ağır yerler (çarpışma arama, temas çözücü) oradaki yönteme bakılarak hızlandırılır.
3. **Her hızlandırmadan sonra sonuç aynı kalmalı.** Aynı girdiyle cisimlerin konumu önce ve sonra karşılaştırılır. Hızlandırma
   motorda ya da çeviricide genel olarak yapılır, tek bir oyun için kural yazılmaz.

Özgün Box2D'yi değiştirmeden bağlamak son seçenek. Nedenleri:

* `b2World`, `b2Body` gibi her sınıf için ActionScript ile C arasında bir katman gerekir. 3.x'in (C) arayüzü tamamen farklıdır.
* Fizik birebir aynı olmaz: çözüm yöntemi sürümden sürüme değişir, Flash 64 bit, C sürümü 32 bit sayılarla hesaplar.
* 3.x hızının büyük kısmını SIMD'den alır; 3DS'in işlemcisinde o komutlar yok.

Aynı sıra Nape için de geçerli: önce ActionScript hali çevrilir, sonra ölçülüp hızlandırılır. Box2D, Nape'in yerine konamaz.

3 Aralık'ta bakılan projelerin hiçbirinde Box2D kullanımı bulunmadı. Bu bölümdeki hiçbir şey denenmedi.
