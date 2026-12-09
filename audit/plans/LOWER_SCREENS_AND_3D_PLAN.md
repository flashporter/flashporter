# Alt ekranı ya da 3D'si olmayan oyunlar: plan (3 Aralık 2026)

**Durum:** Blocks Cometh'in iki ekranı ve 3D'si yapıldı, ötekiler konuşuluyor. "Karar" yazan satırlar kullanıcının kararı,
ötekiler öneri.

## Blocks Cometh: oyun alanı iki ekranda

* **Karar:** oyun alanı iki ekranı birden kaplar. Üst ekran sahnenin üst yarısı, alt ekran alt yarısı. Ayrı bir bilgi ekranı yok.
* Kamera orijinal kalır, karakter iki ekran arasında serbestçe dolaşır.
* Sahne 320x480 (GBPreloader.as `[SWF(width="320", height="480")]`): iki ekrana küçültülmeden sığar, üst ekranın yanlarında
  40'ar nokta boş kalır. Şimdi yarı boyutta tek ekranda.
* **Yapıldı (3 Aralık):** motorda genel seçenek, port.json `"translated": {"screens": "tall"}`. Alt ekrana dokunmak sahnenin alt yarısına
  denk gelir. Azahar'da 1500 kare: resim PC'dekiyle aynı görünüyor, süreler eskisiyle aynı [ölçüldü].
* Gerçek 3DS'te denenmedi. Dokunmayla oynanan yerleri (menü düğmeleri) ayrıca denenmedi.
* **3D yapıldı (3 Aralık):** `blockscometh-3ds/port/common/FlxSprite.c`, yalnız üst ekranda. Arkadan öne: gökyüzü 0,65, şehir 0,45, kirişler
  0,2, oynanan düzlem ve yandaki direkler 0, skor ve GAME OVER yazıları -0,4. Oynanan düzlem tam ekran seviyesinde, yoksa karakter ekran
  değiştirirken derinlik sıçrardı. Başlık ekranı tek resim, düz kaldı.
* Azahar'da 3D açık (8 nokta kayma) 3000 kare: oyunun durumu kayıtla aynı (51 denetimde 0 fark), ortalama 58,0 fps, 50 pencerenin 9'u
  55 fps altında; 3D'den önce de öyleydi [ölçüldü]. Derinliğin göze nasıl geldiği ancak gerçek 3DS'te görülür.
* Denenecek: karakter çoğu zaman iki ekranın birleştiği yere yakın duruyor (`camera_block`, `FlxG.follow`; koddan okundu). Rahatsız
  ederse konuşulacak.

## Öteki oyunlar

**Karar (kullanıcı, 3 Aralık):** üst ekranda hiçbir düğme ve menü kalmaz, hepsi alt ekranda ona göre yapılır; böylece çizimler yukarıda
rahat görünür. Anodyne'da canlar üstte kalır ama siyah şeritte değil, oyun alanının üstünde. Yeni parçalar: `docs/PORTING_GUIDE.md` 7.2.

Durum (3 Aralık gecesi): hepsi yazıldı, PC'de ve Azahar'da betikle oynandı, resimlere bakıldı; üst ekranda düğme kalmadı. 23 oyun
`check build deploy` hatasız [ölçüldü]. **Gerçek 3DS'te denenmedi.** Betikler: `<oyun>-3ds/tests/plays/lower_screen` (her `check` oynar).

Azahar'daki hızlar [ölçüldü]: demolar, Fearless, Canabalt, Anodyne, Snailiad 60 fps; Robot Wants Kitty 53-60; LevelUp 3D kapalıyken 57-60,
3D sonuna kadar açıkken 46-52 (iki göz de çizilince ekran kartı komutları 5 ms yerine 8 ms tutuyor).

| Oyun | Alt ekran | 3D |
| --- | --- | --- |
| Canabalt | koşunun bilgileri, düğmeler | katman katman |
| Snailiad | büyük harita, dokunarak seçilen silahlar, özellikler, süre, bütün menüler, kontroller; B menüde geri | gökyüzü ve tepeler uzakta, ön plan ve yazılar önde |
| Anodyne | oda haritası, eşyalar, anahtarlar, kartlar, duraklatma menüsü, başlık | zemin geride, göstergeler önde |
| Robot Wants Kitty | gezdikçe açılan harita, on özellik, süre, ölüm, RESTART (iki dokunuş), başlık | arka duvar geride |
| LevelUp | gün, süre, seviyeler, menü ve sayfaları | var |
| Fearless | menüler ve koşu bilgileri | vardı |
| Pathfinding, Save, Tilemap, Collisions, Particles Demo | büyük düğmeler, haritaya dokunma | vardı |
| Replay Demo | değişmedi | vardı |

Kalan: gerçek 3DS denemesi; LevelUp'ın 3D hızı; yükleme beklemeleri (Snailiad yeni oyun 5,7 s, LevelUp 3,1 s, Anodyne 1,9 s, Robot Wants
Kitty 0,7 s); Canabalt'ta çalınamayan 7 ses (108'den). Snailiad'da kontrolleri sıfırlamak 34 kez kaydediyordu ve 11,5 s bekletiyordu:
kayıtlar artık arka planda yazılıyor, 1,5 s kaldı [ölçüldü].

## Oyunun kendi tarzı ve haritalar (3 Aralık gecesi)

**Karar (kullanıcı):** alt ekran oyunun kendi görünüşünü korur; Anodyne dışındaki haritalar yakınlaşıp uzaklaşabilir.

* **Ortak:** `PortHooks_map` ve `PortHooks_pictureIn` (platform/common/mapview.c, test `@map_view`): + ve - düğmeleri, kalemle çekme; oyuncu
  yürüyünce harita ona döner. `PortHooks_button` ve `PortHooks_start` Flixel'in kendi gri düğmesi gibi çizilir (button.png'nin renkleri).
* **Snailiad:** oyunun kendi kartı (Art.Subscreen), yıldızlı gece ve salyangozlu menü, öykünün sarmalları. Harita 1, 2, 3 kat; açılışta 2.
* **Robot Wants Kitty:** oyunun duvarı, taşları, mor düğmeleri ve güç simgeleri. Harita bir kareye 2, 4, 8 nokta; açılışta 8.
* **LevelUp:** yükleme resminin gökyüzü, tabelası ve mor etiketleri; R J H F C harfleri oyundaki gibi dolar.
* **Mode:** bölümün kendi taşlarından harita, 0,3 / 0,5 / 1 kat; en yakında düşmanlar ve üreticiler kendi resimleriyle.
* **Split Screen:** harita 1, 2, 3 kat. **FlxInvaders:** uzaylıların kendi resimleri. **Tilemap Demo:** tahtada oyunun kendi taşları.
* Pathfinding ve Tilemap Demo'da yakınlaştırma yok: orada dokunmak taş koyar, bütün bölüm zaten sığıyor.

### Haritaların hızı ve Snailiad'ın çökmesi (3 Aralık gecesi)

* **Snailiad:** boş kayıttan yeni oyun, öykü başlarken çöküyordu: alt ekran `IntroSpiral` resmini oyundan önce Flixel'in önbelleğine koyuyordu,
  oyunun `addBitmap(x, true)` çağrısı o zaman boş değer veriyor. Aynalı istenen resimler kendi adlarıyla yükleniyor ("port ..."). `tests/plays/lower_screen`
  bunu yakaladı.
* **Motor, kırpılmış çizim** (`flash/gpu.c` draw_record, test `@gfx_clip`): `clipRect` ile çizilen her resim her karede işlemciyle ara resme çizilip GPU'ya
  yükleniyordu. Yalnız büyüten ve kaydıran çizim artık kaynağın bir parçası olarak kaydedilir; bütün oyunlara yarar.
* Azahar, 3D sonuna kadar açık, oyun içinde [ölçüldü]: Robot Wants Kitty 44-49 -> 55-60 fps, Split Screen 45-53 -> 53-60, Mode 60 (kare başına 2,6 ms daha az),
  Snailiad 60 (3 ms daha az), LevelUp 45-50 (değişmedi: 3D'nin kendi yükü ve alt ekranı 1,9 ms).
* runtime.log'daki "lower screen" süresi yanlış bölünüyordu (10-20 kat küçük yazıyordu); bundan önceki günlüklerdeki sayıları kullanma.
* Hız işi motorda yapılır, oyunların `port/` klasöründe hız kodu yoktur (kullanıcının kararı).

### 3D çiziminin hızı (4 Aralık)

Dördü de motorda, bütün oyunlar için:

* **Peş peşe kopyalar tek komut** (`flash/gpu.c` Gpu_copyJoins, `platform/3ds/gpu.c` segs_again, test `@gfx_pieces`): bir karo haritasının yüzlerce kopyası tek
  komutun parçalarıdır. LevelUp 1032 komut yerine yaklaşık 500 komut ve 560 parça kaydediyor.
* **Döndürülmüş küçük resimler** (en çok 64x64) ortak dokularda kalıyor ve köşeleri matristen doğrudan yazılıyor (quad_again). Her biri kendi dokusundaydı:
  LevelUp'ta göz başına yaklaşık 130 doku değişimi. Ortak dokuda komşu resim görünmesin diye kenardan 1/16 piksel içeriden okunur (TURNED_INSET).
* **Değişmeyen alt ekran yeniden çizilmiyor** (lower_same / lower_keep): komutlar, dokular ve pikseller aynıysa son resim kalır, yine de en geç 60 karede bir çizilir.
  runtime.log'da `lower kept N`.
* **Saydam olmayan dolgu** yüzeyin karışım kipini değiştirmez, çizim yığını bölünmez.

Azahar, 3D sonuna kadar açık, oyun içinde [ölçüldü]: LevelUp 45-50 -> 60 fps (GPU oynatma yaklaşık 8 -> 4,8 ms, bunun 1,4'ü bekleme), Robot Wants Kitty 55-60 -> 59-60,
Split Screen'in ilk saniyeleri 53 -> 60, Mode ve Snailiad 60 (önce de 60). Beş oyunun üst, sağ göz ve alt ekran resimleri birer karede
noktası noktasına aynı. Gerçek 3DS'te denenmedi; orada döndürülmüş parçaların kenarına ve alt ekranın güncel kalmasına bakılmalı.
