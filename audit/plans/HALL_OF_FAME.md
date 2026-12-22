# Flashpoint Hall of Fame oyunları

Liste bu bilgisayardaki Flashpoint'ten okundu (`Data/Playlists/FlashpointSuperHallOfFame.json`): **516 oyun**, 492'si Flash
[ölçüldü]. 75'inin dosyası inik; ötekiler indirme ister (kullanıcının onayıyla).

## Nasıl yazılır

Bir oyunun bölümü, oyun çevrilip **oynandıktan ve kodu okunduktan sonra** yazılır; önceden, tahminle yazılmaz. Bölümde şunlar olur:

- **Oyun**: ne yapılıyor, gerçek tuşları ve sayıları (koddan).
- **Oynanış**: 3DS tuşları ve değişen şeyler; özgün oyundaki sıkıntı ve çözümü.
- **Alt ekran**: hangi bilgi, oyunun hangi değişkeninden; hangi düğme ne yapıyor.
- **3D**: hangi klip hangi derinlikte.
- **Durum**: PC, Azahar ve 64 MB sonucu; kalan iş.

Biten iş bölümden silinir. Her yerde geçerli kurallar:

- Üst ekran oyundur; düğme, menü ve gösterge alt ekrana iner. Fare oku çizilmez.
- Dokunulan şey görülen yerde olur: fare oyunlarında sahne alt ekranda da görünür.
- 3D'de hiçbir şey dayandığı yerden kopmaz; yazı ve göstergeler ekran düzlemindedir (0). Derinlik bulmacanın cevabını veriyorsa sorulur.
- İçeriği yetişkinlere yönelik ya da gerçek bir olayı konu alan oyunlar tek tek sorulmadan alınmaz.

## Oyunlar

### Icarus Needs (800x480, 24)

**Oyun**: tek dev bir çizgi roman sayfası. Her basış sayfayı bir kare (160 piksel) kaydırır, Icarus hep ortadaki karededir. Yedi ihtiyacı
sırayla açılır (uyanmak, kediyi beslemek, Kit'i aramak, ip, beş elma...); cepte 9 eşya taşınır; 14 yer vardır ve her yerin kendi rengi
var. Sahnenin üçte biri siyah kenar sütunlarıdır: solda ihtiyaçlar, sağda cep, ses, ok düğmeleri ve yer adı.

- **Oynanış**: yön tuşları ve Circle Pad. Basılı tutunca kare kare yürümeye devam eder (özgün oyunda her kare için ayrı basmak
  gerekiyor, sayfa çok uzun). Konuşma çıkınca A ya da herhangi bir yön kapatır.
- **Üst ekran**: yalnız sayfa, (160,96) 480x288: ekranı tam doldurur; bugünkü boyutun 1,67 katı.
- **Alt ekran**: solda ihtiyaç listesi, biten üstü çizili (`icNeed1..7`, `icCross2..7`); sağda cepteki eşyalar ve elma sayısı
  (`inPocket.*White.visible`, `appleCount`); altta yer adı (`locationName`). Rengi oyunun o anki rengidir (`levelTransform.color`).
  Gidilen karelerin haritası: her kare o yerin renginde küçük bir kutu; sayfa büyük ve yön duygusu kolay kayboluyor.
- **3D**: kareler kâğıda açılmış pencerelerdir: kâğıt ve yazılar 0'da, karelerin içi geride, Icarus ikisinin arasında.
- **Durum**: portu, simgesi ve afişi yapıldı. `tests/make_play.py` geçitleri SWF'den okuyup oyunu bitiren oynayışı yazar; Azahar'da baştan
  sona ve yeniden başlatılarak oynandı: ortalama 7,4 ms (64 MB), 7,1 ms (normal). Kalan: 64 MB'de yüklenirken `LINEAR MEMORY FULL` x8,
  yükleme ve geçişte 60-570 ms'lik tek kareler, özgün oyunun oyun içi yeniden başlatma düğmesi alt ekranda yok.

### Every Day the Same Dream (1024x768, 25)

**Oyun**: aynı iş günü tekrar tekrar yaşanır; 14 sahne yan yanadır. Günü beş yoldan bozunca (evsizle git, ineği sev, yaprağı tut,
kravatsız git ve kovul, çatıdan atla) asansördeki kadının dediği adımlar biter ve son gün boş bir dünyada geçer.

- **Oynanış**: Circle Pad / sağ-sol yürür, A konuşur ve etkileşir (oyunda boşluk tuşu). Arabada sağ gaz, sol fren.
- **Üst ekran**: sahne ekranın ortasında ince bir şerittir (y 219-551); (0,78) 1024x614 gösterilince %25 büyür ve eni tam doldurur.
- **Alt ekran**: konuşmalar ve nesne adları büyük harfle (`subs`; özgün yazı 3DS'te 5 piksel kalıyor), siyah zeminde. Başka bir şey
  yok: kalan adım sayısı gösterilmez, onu asansördeki kadın söyler; oyunun boşluğu bozulmaz.
- **3D**: duvar geride, eşya biraz önünde, adam 0'da; yolda arabalar üç sıra, çatıda şehir en uzakta. Yaprak öne düşer.
- **Durum**: portu yazıldı. Azahar'da 64 MB'de tam hız, kare ortalama 1,5 ms (dikdörtgen maskeler kırpma oldu, önce 289 ms idi).
  Bir iş günü, araba, ofis ve çatıdan atlama görüldü. Kalan: evsiz, inek, yaprak, kovulma ve son gün (kullanıcı oynayacak); simge
  ve afiş yok. Asansör kapısı kapanırken çıkan #1009 özgün oyunundur (`elevator_30`, sahnesi gitmiş düğmeyi arar).

### Battle Panic (800x620, 30)

**Oyun**: köyü savunma. Fareyi ağacın ve madenin üstünde tutunca odun ve altın toplanır, düşmanın üstünde tutunca vurulur; parayla
asker, kule ve büyü alınır. Bölümler haritadan seçilir, dört zorluk vardır (ilki açık).

- **Oynanış**: her şey üstüne gelmekle olur; kalem bunun kendisidir. Düğmeye ilk dokunuş üstüne gelmek sayılıyor, ikincisi basıyor:
  tek dokunuşta basmalı.
- **Üst ekran**: üstteki 20 piksellik "Not connected to Ninja Kiwi" şeridi gösterilmez (0,20) 800x600.
- **Alt ekran**: sahnenin aynısı, kalemle toplanıp vurulur; altın, odun ve hedefler büyük yazıyla.
- **Durum**: PC'de menü, zorluk, harita ve 1. bölümde odun, altın ve hedef tiki çalışıyor. **Bellek**: menüde 254 MB, 224'ü piksel
  [ölçüldü, PC]: oyun her birimin her karesini her açıda önceden çiziyor. Bellek düşmeden konsola derlenmez (OPEN_WORK 2).
