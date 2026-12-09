# Stage3D ve Starling oyunları: sonraya bırakılan proje (3 Aralık 2026)

**Durum: ertelendi (kullanıcının kararı).** Önce mevcut 23 oyun ve gerçek 3DS denemeleri. Motorda Stage3D'den hiçbir şey yok;
aşağıdakiler ölçüm ve plandır.

Kaynak kodların yeri ve kütüphaneler: [STARLING_LIBRARY_SOURCES.md](../topics/STARLING_LIBRARY_SOURCES.md).

## Ne kazandırır

* Starling projeleri çevrilebilir hale gelir (11 proje), başka Stage3D oyunlarının da yolu açılır.
* Mevcut 23 Flixel oyununa doğrudan etkisi yok: hiçbiri Stage3D kullanmıyor (3 Aralık'ta arandı).
* Dolaylı: çevirmen hataları herkes için düzelir; çok sayıda küçük resmi tek seferde çizme yolu sonradan Flixel oyunlarında da
  denenebilir [tahmin].

## Ölçülen: Hungry Hero'nun deneme çevirisi

Hungry Hero'nun kaynağı ve Starling, geçici bir klasörde as2c'den geçirildi (derlenmedi, çalıştırılmadı). Starling sürümü tahmin,
oyunun hangisiyle yazıldığı doğrulanmadı.

| Starling | Okunamayan dosya | Çevrilemeyen yer |
| --- | --- | --- |
| 1.3 | 0 | 59 |
| 1.4 | 0 | 68 |

1.3'teki 59 yer:

* 52'si tanınmayan ad. Görünenlerin hepsi `flash.display3D` sabitleri (`Context3DBlendFactor`, `Context3DProgramType`, ...); listenin
  tamamına bakılmadı.
* 6'sı `x as Vector.<T>` (`EventDispatcher`, `TouchEvent`): as2c'nin genel bir eksiği.
* 1'i `as Program3D`.

Ayrıca `PDParticleSystem` eksik: Starling'in parçacık eklentisinin eski sürümü indirilmeli (izin var).

Denemek için: `as2c.py --src <oyun> --flixel <starling/src> --out <klasör> --engine <motor> --roots HungryHero1`.
`--flixel` oyunun yanında çevrilecek her kütüphane için çalışıyor.

## Starling 1.3'ün kullandığı Stage3D

`Context3D`: `configureBackBuffer`, `createTexture`, `createVertexBuffer`, `createIndexBuffer`, `createProgram`, `setProgram`,
`setProgramConstantsFromMatrix`, `setProgramConstantsFromVector`, `setVertexBufferAt`, `setTextureAt`, `setBlendFactors`, `setDepthTest`,
`setCulling`, `setScissorRectangle`, `setRenderToTexture`, `setRenderToBackBuffer`, `clear`, `drawTriangles`, `present`, `dispose`.

Ekran kartı programları AGAL ile yazılmış, kullanan dosyalar: `QuadBatch`, `RenderSupport` ve filtreler (`BlurFilter`,
`ColorMatrixFilter`, `FragmentFilter`).

## Düşünülen yol

Starling'in kendisi değişmeden çevrilir, altındaki Stage3D motora genel olarak yazılır. Yalnız Stage3D kullanan oyuna eklenir.

1. **Sınıflar:** `flash.display3D.*`, `Stage.stage3Ds`, `Matrix3D`, `Vector3D`; as2c'de `as Vector.<T>`.
2. **PC:** üçgenleri çizen ve AGAL'ı satır satır çalıştıran yavaş ama doğru bir sürüm. Öbür sürüm buna göre denetlenir.
3. **3DS:** köşe programı işlemcide ya da PICA köşe programında; parça programı için bilinen AGAL kalıplarının (doku, renkle çarpma,
   saydamlık, renk matrisi) PICA'nın doku birleştiricilerine karşılığı. Karşılığı olmayan program günlüğe yazılır.
4. **Oyunlar:** Hungry Hero, Lava River, Dynamic Lighting; sonra ötekiler. Platform Game, Nape yüzünden en sona.
5. Her aşamada motorun testleri, sonunda 23 Flixel oyununun yeniden taranması.

## Riskler

* **Dynamic Lighting** (Starling 2.x): ışığı her noktada normal haritasıyla ekran kartında hesaplıyor. PICA bunu aynen yapamayabilir.
  Elle yapılan portta ışıklar önceden hesaplanıp resim olarak saklanmıştı.
* **Bellek ve hız:** dokular 1024-2048 nokta; 3DS'in sınırı 1024x1024. Büyük dokular parçalanmalı ya da küçültülmeli.
* **Feathers, DragonBones:** indirildi, yalnız okunabildikleri denendi.
* Alt ekranlar ve 3D derinlik bu projeye dahil değil (kullanıcının kararı).
