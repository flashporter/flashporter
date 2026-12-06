# Naya's Quest port fizibilite auditi — 6 Aralık 2026

## FFDec tekrar denetimi — 2026-12-06

**Bu bölüm güncel ve bağlayıcı sonuçtur.** FFDec 26.3.0 ile şu CLI akışı kullanıldı: `-config autoDeobfuscate=1 -exportembed -export script,binaryData,image,sound,font,symbolClass,text`. Geçersiz ActionScript adları yalnız tanı kopyalarında yeniden adlandırıldı; kaynak SWF’ler değiştirilmedi. Normalleştirilen ad sayıları: Microputt 422, Naya’s Quest 32, ELEMENTS _e15.swf 78, Run 3 4.239. Diğer dört oyunda ham SWF’den auto-deob export yeterli oldu.

FFDec export sayısı, AS2C’nin bağladığı sınıf sayısı, C build’i, asset paketi ve host davranışı ayrı ölçümlerdir. Gömülü medya exportta mevcut olsa bile SWF sembolü C’de boş MovieClip olabilir. Önceki ilk-geçiş metni ve çelişen ölçümler kaldırıldı; bu dosyada yalnız güncel doğrulanmış bulgular bulunur.


## Naya’s Quest — düzeltilmiş sonuç

| Aşama | Yeniden ölçüm |
| --- | --- |
| Ad normalizasyonu | Ham auto-deob çıktısındaki invalid Embed/class adlarından 32’si randomWord ile yalnız tanı SWF kopyasında değiştirildi. |
| AS2C / gen | 140 sınıf; 0 parse/crash, 1 TODO (Main.as:208 init()), 0 missing function, 121 dinamik ad. |
| Asset / C | 63 direct Embed exportta mevcut; paket 54 görüntü + 28 ses + 1 diğer içeriyor; 164/164 C derlendi. |
| Host | 3221225477 (0xC0000005 access violation); üretilen frame_00000_top siyah. Oynanış yok. |

Önceki “8 embed sınıfı çözülemiyor; 6 müzik sınıfı null ve Error #1009” sonucu normalize edilmemiş adlardan kaynaklanıyordu; doğru ad düzeltme ve auto-deob ile tekrarlanmadı. FFDec’in 35 PNG, 27 MP3, 1 TTF dosyası exportta mevcut.

- Main.gameinit() 6 müzik Embed sınıfını music.musicchan listesine ekliyor; 32 ad normalizasyonundan sonra bu sınıflar çözümleniyor.
- graphicsclass ve Preloader içinde dokuz BitmapData.colorTransform(rect,ct) çağrısı var. FlashPorter host’un önceki günlüğü “no such method: BitmapData.colorTransform” veriyor; tint ve font glyph çizimi bu API’yi gerektiriyor.
- Main.as:208 içindeki init() çağrısı tek AS2C TODO olarak Main.c’ye düşüyor.
- Ad normalizasyonuyla C derlemesi geçmesine rağmen host native access violation ile kapanıyor. Crash’in colorTransform kaynaklı olduğu kanıtlanmadı; trace/debug ile ayrıştırılmalı.
