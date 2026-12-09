# K.O.L.M. — FlashPorter teknik port auditi

## FFDec tekrar denetimi — 2026-12-06

**Bu bölüm güncel ve bağlayıcı sonuçtur.** FFDec 26.3.0 ile şu CLI akışı kullanıldı: `-config autoDeobfuscate=1 -exportembed -export script,binaryData,image,sound,font,symbolClass,text`. Geçersiz ActionScript adları yalnız tanı kopyalarında yeniden adlandırıldı; kaynak SWF’ler değiştirilmedi. Normalleştirilen ad sayıları: Microputt 422, Naya’s Quest 32, ELEMENTS _e15.swf 78, Run 3 4.239. Diğer dört oyunda ham SWF’den auto-deob export yeterli oldu.

FFDec export sayısı, AS2C’nin bağladığı sınıf sayısı, C build’i, asset paketi ve host davranışı ayrı ölçümlerdir. Gömülü medya exportta mevcut olsa bile SWF sembolü C’de boş MovieClip olabilir. Önceki ilk-geçiş metni ve çelişen ölçümler kaldırıldı; bu dosyada yalnız güncel doğrulanmış bulgular bulunur.


## K.O.L.M. — düzeltilmiş sonuç

| Aşama | Yeniden ölçüm |
| --- | --- |
| FFDec / gen | 153 AS3 dosyası; 153 sınıf, 0 parse, 0 crash, 14 TODO, 1 missing engine function ColorTransform_ctor, 380 dinamik ad. |
| Asset | 83 SWF-symbol Embed ve 26 doğrudan MP3 Embed. Paket: 19 görüntü + 27 ses (26 oyun MP3’ü + Flixel varsayılanı). |
| C derleme | 177/177 C dosyası; gen.h:4433’te COLORTRANSFORM_FIELDS tanımsız, ardından Color/ColorTransform layout hataları. Host üretilmedi. |

Önceki “oyun asseti/sesi yok” ifadesi yanlıştı. Doğru exportta assets.swf ve doğrudan MP3 Embed’leri var; 26 MP3 paketleniyor. SWF symbols ile ham medya dosyasının bulunması ayrı şeydir.

- MainTimeline kare olayları ve child MovieClip’ler SWF display-list’ine bağlı; [MovieClip.addFrameScript](../../tools/as2c/lib/flash/display/MovieClip.as#L83-L91) sıfırdan büyük frame indekslerini çalıştırmıyor. [SWF Embed sınıfları](../../tools/as2c/emit.py#L4063-L4092) sembol içeriğini boş MovieClip yapıyor.
- Derleme blokajı ColorTransform_ctor eksikliğiyle birlikte COLORTRANSFORM_FIELDS yapısının üretilmemesi; gen.h:4433 ve Color.c’de ilk hata zinciri.
- 14 TODO Adobe fl.* UI bileşenlerinde: IME/IMEConversionMode, formatToString ve SimpleButton yolları.
- MainTimeline.playSound()/playMusic() getDefinitionByName(str) ile sınıf arar. Rapordaki 7 runtime sınıf araması statik linkte korunmalı; ses assetlerinin paketlenmesi bu dinamik linki tek başına çözmez.
