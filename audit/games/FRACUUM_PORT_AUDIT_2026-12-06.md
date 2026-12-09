# Fracuum — FlashPorter teknik port auditi

## FFDec tekrar denetimi — 2026-12-06

**Bu bölüm güncel ve bağlayıcı sonuçtur.** FFDec 26.3.0 ile şu CLI akışı kullanıldı: `-config autoDeobfuscate=1 -exportembed -export script,binaryData,image,sound,font,symbolClass,text`. Geçersiz ActionScript adları yalnız tanı kopyalarında yeniden adlandırıldı; kaynak SWF’ler değiştirilmedi. Normalleştirilen ad sayıları: Microputt 422, Naya’s Quest 32, ELEMENTS _e15.swf 78, Run 3 4.239. Diğer dört oyunda ham SWF’den auto-deob export yeterli oldu.

FFDec export sayısı, AS2C’nin bağladığı sınıf sayısı, C build’i, asset paketi ve host davranışı ayrı ölçümlerdir. Gömülü medya exportta mevcut olsa bile SWF sembolü C’de boş MovieClip olabilir. Önceki ilk-geçiş metni ve çelişen ölçümler kaldırıldı; bu dosyada yalnız güncel doğrulanmış bulgular bulunur.


## Fracuum — düzeltilmiş sonuç

| Aşama | Yeniden ölçüm |
| --- | --- |
| FFDec / gen | 67 AS3 dosyası; 135 sınıf, 0 parse/crash/TODO/missing function; 224 dinamik ad. Root 800×650. |
| Asset / build | 21 SWF-symbol Embed, 18 doğrudan MP3 Embed; 19 görüntü + 19 ses (18 oyun MP3’ü + varsayılan), 159/159 C derlendi. |
| Host | İlk çalıştırma exit 3221226505 (0xC0000409). Güncel frame_00000_stage siyah; ileri kare ve ses testi yapılmadı. |

Önceki “yalnız Flixel sesi var, oyun _assets dosyaları yok” ifadesi yanlıştı. assets.swf ve 18 doğrudan MP3 export edildi ve paketlendi. Host crash’i decompile veya kayıp MP3 kanıtı değildir.

- MainTimeline frame0/frame1 callback’lerini kaydediyor; frame2 oyun başlatma/oda akışını kuruyor. [MovieClip.addFrameScript](../../tools/as2c/lib/flash/display/MovieClip.as#L83-L91) yalnız index0’ı çalıştırıyor.
- Player, room_template, Bullet, Explosion, HUD, boss ve collision klipleri assets.swf sembolleridir. [AS2C Embed dalı](../../tools/as2c/emit.py#L4063-L4092) bunları boş MovieClip yapar; oda çizimi ve child collision alanları oluşmaz.
- Player şekil-tabanlı collision API’si kullanıyor; runtime’daki nesne collision’ı yalnız bounding-box ise fizik değişir. Bu ayrı API uyumluluk bulgusudur.
- Host 0xC0000409 nedeni bu denetimde bulunmadı; crash’i decompile hatası veya ses kaybı diye sınıflandırmayın.
