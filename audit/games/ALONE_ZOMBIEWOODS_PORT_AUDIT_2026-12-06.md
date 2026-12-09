# Alone: Zombiewoods port fizibilite auditi — 6 Aralık 2026

## FFDec tekrar denetimi — 2026-12-06

**Bu bölüm güncel ve bağlayıcı sonuçtur.** FFDec 26.3.0 ile şu CLI akışı kullanıldı: `-config autoDeobfuscate=1 -exportembed -export script,binaryData,image,sound,font,symbolClass,text`. Geçersiz ActionScript adları yalnız tanı kopyalarında yeniden adlandırıldı; kaynak SWF’ler değiştirilmedi. Normalleştirilen ad sayıları: Microputt 422, Naya’s Quest 32, ELEMENTS _e15.swf 78, Run 3 4.239. Diğer dört oyunda ham SWF’den auto-deob export yeterli oldu.

FFDec export sayısı, AS2C’nin bağladığı sınıf sayısı, C build’i, asset paketi ve host davranışı ayrı ölçümlerdir. Gömülü medya exportta mevcut olsa bile SWF sembolü C’de boş MovieClip olabilir. Önceki ilk-geçiş metni ve çelişen ölçümler kaldırıldı; bu dosyada yalnız güncel doğrulanmış bulgular bulunur.


## Alone: Zombiewoods — düzeltilmiş sonuç

Auto-deob sonrası AS2C 188 sınıf üretti; 0 parse/TODO/missing function. 212/212 C derlendi; host ilk açılışta 3221226505 (0xC0000409) ile kapandı. Güncel frame_00000_stage yalnız koyu yeşil arka plan; oyun menüsü/oyuncu oluşmadı.

### Export ve paket ayrımı

- FFDec export: 289 AS3, 939 raster, 73 ses, 208 metin nesnesi.
- 288 Embed’in 224’ü assets.swf sembolü, 64’ü doğrudan MP3 Embed’i.
- assets.swf ve 64 MP3 exportta mevcut; assets paketi 19 görüntü + 65 ses içeriyor (64 oyun MP3’ü + Flixel sesi).
- Eski “sesler kayıp/paket dışı” bulgusu yanlıştı. Host çökmesi nedeniyle ses çaldığı doğrulanmadı.

### Kodda doğrulanan engel

- 224 SWF sembol Embed’i için üretilen C’de empty MovieClip yorumu var; char1/char2, çevre ve nesne sembollerinin görsel timeline/child listesi çizilmiyor. Bu medya dosyalarının bulunmaması değil, sembol-display-list bağlantısının olmamasıdır.
- [MovieClip.addFrameScript](../../tools/as2c/lib/flash/display/MovieClip.as#L83-L91) yalnızca index0 callback’ini zamanlıyor; sıfırdan büyük frame actions çalışmıyor.
- 64 doğrudan MP3 sınıfı C’de _assets/<ad>.mp3 yolunu kullanıyor ve paketlenmiş. Sounds played 0 / host crash nedeniyle gerçek çalma doğrulanmadı.
- Host 0xC0000409 kök nedeni bulunmadı. Asset/timeline bulgularından ayrı bir runtime crash araştırması gerekiyor.
