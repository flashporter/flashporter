# GROW Cube — FlashPorter teknik port auditi

## FFDec tekrar denetimi — 2026-12-06

**Bu bölüm güncel ve bağlayıcı sonuçtur.** FFDec 26.3.0 ile şu CLI akışı kullanıldı: `-config autoDeobfuscate=1 -exportembed -export script,binaryData,image,sound,font,symbolClass,text`. Geçersiz ActionScript adları yalnız tanı kopyalarında yeniden adlandırıldı; kaynak SWF’ler değiştirilmedi. Normalleştirilen ad sayıları: Microputt 422, Naya’s Quest 32, ELEMENTS _e15.swf 78, Run 3 4.239. Diğer dört oyunda ham SWF’den auto-deob export yeterli oldu.

FFDec export sayısı, AS2C’nin bağladığı sınıf sayısı, C build’i, asset paketi ve host davranışı ayrı ölçümlerdir. Gömülü medya exportta mevcut olsa bile SWF sembolü C’de boş MovieClip olabilir. Önceki ilk-geçiş metni ve çelişen ölçümler kaldırıldı; bu dosyada yalnız güncel doğrulanmış bulgular bulunur.


## GROW Cube — düzeltilmiş sonuç

| Aşama | Yeniden ölçüm |
| --- | --- |
| FFDec | 139 AS3 dosyası; 137 Embed SWF sembolü, 1 doğrudan MP3 Embed; 2 PNG, 19 MP3, 1 WAV. _assets/assets.swf exportta mevcut. |
| AS2C / gen | 41 sınıf; 0 parse, 0 crash, 0 TODO, 0 eksik motor işlevi; 26 dinamik ad. Root MainTimeline, 550×510. |
| PC check | 65/65 C derlendi; iki 600 karelik çalıştırma, CHECK OK. Paket: 19 görüntü, 2 ses. Log: 0 ses çalındı. |
| Ekran | Kare 0/120/240/360/480/599 aynı düz mavi görüntü. |

Önceki “oyun medyası export/pakette yok” ifadesi yanlıştı: assets.swf ve 1_title.mp3 export edildi; doğrudan ses Embed’i paketlendi. Diğer ses/görsel sembolleri assets.swf içinden çağrılıyor ve sembol eşlemesi runtime’a geçmiyor.

- MainTimeline kurucusu 0, 3, 8, 11, 14, 17 frame indekslerine callback bağlar. [MovieClip.addFrameScript](../../tools/as2c/lib/flash/display/MovieClip.as#L83-L91) yalnızca 0 indeksini zamanlar; frame4/frame9/frame12/frame15/frame18 çalışmaz. frame9 dil/FPS/kayıt, frame12 başlangıç oyun durumunu kurar.
- MovieClip.frameOf() gerçek SWF frame label’ını çözmez ve AS3 çevirisi PlaceObject/ShowFrame çocuk listesini kurmaz.
- LEVEL_UP ve diğer gömülü semboller AS2C [SWF Embed dalında](../../tools/as2c/emit.py#L4063-L4092) boş MovieClip yorumuna dönüşür. Kaynak sembolü SWF’de mevcut olsa da C’de çizilmez.

Güncel blokaj decompile değil: timeline, label, display-list ve SWF-symbol runtime desteği eksik. PC derlemesi geçse de mavi görüntü ve sıfır oyun sesi gerçek runtime bulgusudur.
