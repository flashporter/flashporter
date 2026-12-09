# ELEMENTS — FlashPorter teknik port auditi

## FFDec tekrar denetimi — 2026-12-06

**Bu bölüm güncel ve bağlayıcı sonuçtur.** FFDec 26.3.0 ile şu CLI akışı kullanıldı: `-config autoDeobfuscate=1 -exportembed -export script,binaryData,image,sound,font,symbolClass,text`. Geçersiz ActionScript adları yalnız tanı kopyalarında yeniden adlandırıldı; kaynak SWF’ler değiştirilmedi. Normalleştirilen ad sayıları: Microputt 422, Naya’s Quest 32, ELEMENTS _e15.swf 78, Run 3 4.239. Diğer dört oyunda ham SWF’den auto-deob export yeterli oldu.

FFDec export sayısı, AS2C’nin bağladığı sınıf sayısı, C build’i, asset paketi ve host davranışı ayrı ölçümlerdir. Gömülü medya exportta mevcut olsa bile SWF sembolü C’de boş MovieClip olabilir. Önceki ilk-geçiş metni ve çelişen ölçümler kaldırıldı; bu dosyada yalnız güncel doğrulanmış bulgular bulunur.


## ELEMENTS — düzeltilmiş FFDec ve runtime sonucu

FFDec 26.3.0 auto-deob + exportembed ile üç SWF yeniden dışa aktarıldı. _e15.swf içindeki 78 invalid identifier yalnız geçici kopyada randomWord ile düzeltildi. İlk rapordaki MainTimeline.as parse hatası ve “ana sınıf çevrilemiyor” sonucu yanlıştı: auto-deob MainTimeline geçerli AS3 verdi; AS2C ve PC C derlemesi geçti.

| Kaynak | AS2C | Check |
| --- | --- | --- |
| _elements.swf | 3 AS3 dosyası; 28 sınıf, 0 parse/TODO, 5 dinamik ad | Kabuk check; siyah sahne. |
| _ele.swf | 12 AS3 dosyası; 28 sınıf, 0 parse/TODO, 5 dinamik ad | Kabuk check; ana oyun sonucu değildir. |
| _e15.swf | 646 AS3 dosyası; 46 sınıf, 0 parse/TODO, 13 dinamik ad; 760×480 | 70/70 C; 19 görüntü, 1 ses, 4 diğer; iki 600 kare host koşusu ve GC-stress CHECK OK. Kare 0/599 siyah, ses 0. |

### Loader zinciri: kaynakta var; yerel hostta çalışmıyor

Kod iki SWF yüklemesi ve URL host gate’lerini gösteriyor. Bu üç SWF’li, iki Loader aşamalı zincirdir:

1. _elements.swf: elements_fla.mov_1.frame1() loaderInfo.url’yi http://neutralxe.net/ ve http://neutralx0.net/ ile denetler; eşleşme yoksa visible=false. FlashPorter LoaderInfo.url file:///game.swf olduğundan gate geçilmez. mov_1 kurucusu addFrameScript(0,frame1,1,frame2) kaydeder; FlashPorter yalnız index0’ı çalıştırdığından frame2 ve f/_ele.swf?<timestamp> yüklemesi başlamaz.
2. _ele.swf: ele_fla.load_bar_14.frame1() http://toolx0.net/e/_e15.swf yükler; complete callback root.c = this.ld.content yapar. op_2.frame2() ve oyun root/loaderURL parent zincirinde web adreslerini bekler.
3. FlashPorter Loader.load HTTP isteğini reddeder; yerel SWF’yi de tam SWF timeline olarak import etmeyip boş MovieClip döndürür. Bu Loader sorunu FFDec parse hatası değildir.

### MainTimeline, frame scripts ve Embed’ler

- _e15 MainTimeline kurucusu addFrameScript(0,frame1,1,frame2,2,frame3,3,frame4) kaydeder. [MovieClip.addFrameScript](../../tools/as2c/lib/flash/display/MovieClip.as#L83-L91) yalnız index0’ı çalıştırır; frame2 host gate, frame3 root.e/root.f ve parent zinciri, frame4 ee_mov child oluşturur.
- 634 Embed’in 631’i _assets/assets.swf sembolü, 3’ü binary dosyadır. Ham assets.swf ve FFDec PNG/ses exportları mevcut; kayıp medya değildir. [AS2C SWF Embed emitter’ı](../../tools/as2c/emit.py#L4063-L4092) sembol nesnesini boş MovieClip yapar. 960 raster export, symbol ID/depth/child/timeline eşleşmesi kurmaz.
- Siyah frame0/599 bu runtime farkıyla tutarlıdır; oynanabilir başlangıç doğrulanmadı. CHECK OK yalnız C derlemesi ve host harness çalışmasını gösteriyor.
