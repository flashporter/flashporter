# Stage3D ve Starling oyunları

**Durum: kullanıcı erteledi (3 Aralık 2026).** Motorda çalışan bir Stage3D yok. Yollar `Documents/GitHub` klasörüne göre.

## Ne kazandırır

11 Starling projesi, Samorost 1 ve Run 3 gibi oyunların yolu açılır. Bugünkü Flixel oyunlarının hiçbiri kullanmıyor.

## Ölçülen: Hungry Hero deneme çevirisi (derlenmedi)

| Starling | Okunamayan dosya | Çevrilemeyen yer |
| --- | --- | --- |
| 1.3 | 0 | 59: 52 tanınmayan ad (görülenler `flash.display3D` sabitleri), 6 `as Vector.<T>`, 1 `as Program3D` |
| 1.4 | 0 | 68 |

Parçacık eklentisinin (`PDParticleSystem`) eski sürümü eksik; indirme izni var. Tekrarı:
`as2c.py --src <oyun> --flixel <starling/src> --out <klasör> --engine <motor> --roots HungryHero1`.

## Yol

Starling değişmeden çevrilir, altındaki Stage3D motora genel olarak yazılır.

1. Sınıflar: `flash.display3D.*`, `Stage.stage3Ds`, `Matrix3D`, `Vector3D`; as2c'de `as Vector.<T>`. Starling 1.3'ün kullandığı
   `Context3D`: `configureBackBuffer`, `create{Texture,VertexBuffer,IndexBuffer,Program}`, `setProgram`,
   `setProgramConstantsFrom{Matrix,Vector}`, `setVertexBufferAt`, `setTextureAt`, `setBlendFactors`, `setDepthTest`, `setCulling`,
   `setScissorRectangle`, `setRenderTo{Texture,BackBuffer}`, `clear`, `drawTriangles`, `present`, `dispose`.
2. PC: AGAL'ı satır satır çalıştıran yavaş ama doğru çizici; 3DS buna göre denetlenir.
3. 3DS: bilinen AGAL kalıpları (doku, renk, saydamlık, renk matrisi) PICA doku birleştiricilerine; karşılığı olmayan günlüğe yazılır.
4. Oyunlar: Hungry Hero, Lava River, Dynamic Lighting; Platform Game Nape yüzünden en son.

**Samorost 1 için ara yol:** Stage3D'siz, yalnız sahne sınıflarını as2c'den geçirip `samorost1-3ds`'in kendi çizimine bağlamak.

**Riskler:** Dynamic Lighting'in ışığı PICA'da aynen yapılamayabilir; dokular 1024–2048 nokta, 3DS sınırı 1024.

## Kaynaklar nerede

| Proje | Kod | Yalnız .swc olan kütüphaneler |
| --- | --- | --- |
| hungryhero, dynamic-lighting, particle-system, starling-recipes, starling-samples, zfstarlingtd | `<proje>-3ds/original/` (Starling yalnız zfstarlingtd'de var, 1.3) | yok |
| lava-river | `lava-river-3ds/original/v0..v4` | `feathers.swc` (Feathers, Starling, Signals, GTween) |
| platformgame | `platformgame-3ds/original/` | Nape, DragonBones, Feathers, Signals |
| whack | `whack-3ds/original/` | `screens.swc`: oyunun kendi çizimleri |
| flappy-starling | `_flappy_starling/src` | yok |
| starling-template | büyük ihtimalle `_starling_framework/samples/scaffold_mobile` [doğrulanmadı] | yok |

Starling sürümleri: 2.8 `_starling_framework`, 1.3 `_platformgame/starling`, 1.2 `_starling_libs`.

`_starling_libs/` içine indirilenler, .swc'deki tarihe ve sınıf adlarına göre seçildi (kod karşılaştırılmadı):
`feathers_20121005`, `starling_20121005` (1.2), `gtween_2015` (.swc'dekinden yeni) → lava-river; `feathers_1.0.0` (110/110 sınıf),
`dragonbones_2.3`, `signals_0.9` (48/48), `nape_2.0.9` (Haxe) → platformgame.

## Fizik kütüphaneleri (kullanıcının kararı)

Önce ActionScript sürümü çevrilir, sonra ölçülür, yavaşsa çevrilen C özgün koda bakılarak genel olarak hızlandırılır; her
adımda cisimlerin konumu aynı kalmalı. Özgün C++ Box2D'yi bağlamak son seçenek: fizik birebir aynı olmaz.

**Nape** Haxe ile yazılmış, as2c okumaz. İki yol, ikisi de denenip karşılaştırılacak:

1. Haxe 3'ün `-as3` hedefi (denenmedi; kurmadan önce kullanıcıya sorulacak).
2. FFDec ile .swc'den çıkarmak: `library.swf` → 298 dosya, 182.355 satır, hepsi okunuyor [ölçüldü]; C'ye çevirme denenmedi.
