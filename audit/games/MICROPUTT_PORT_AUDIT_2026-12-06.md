# Microputt — FlashPorter teknik port auditi

## FFDec tekrar denetimi — 2026-12-06

**Bu bölüm güncel ve bağlayıcı sonuçtur.** FFDec 26.3.0 ile şu CLI akışı kullanıldı: `-config autoDeobfuscate=1 -exportembed -export script,binaryData,image,sound,font,symbolClass,text`. Geçersiz ActionScript adları yalnız tanı kopyalarında yeniden adlandırıldı; kaynak SWF’ler değiştirilmedi. Normalleştirilen ad sayıları: Microputt 422, Naya’s Quest 32, ELEMENTS _e15.swf 78, Run 3 4.239. Diğer dört oyunda ham SWF’den auto-deob export yeterli oldu.

FFDec export sayısı, AS2C’nin bağladığı sınıf sayısı, C build’i, asset paketi ve host davranışı ayrı ölçümlerdir. Gömülü medya exportta mevcut olsa bile SWF sembolü C’de boş MovieClip olabilir. Önceki ilk-geçiş metni ve çelişen ölçümler kaldırıldı; bu dosyada yalnız güncel doğrulanmış bulgular bulunur.


## Microputt — düzeltilmiş sonuç

| Aşama | Yeniden ölçüm |
| --- | --- |
| Tanımlayıcılar | Ham FFDec adı swf_roots() içindeki class (\w+) ile eşleşmedi; tanı kopyasında 422 ad randomWord ile düzeltildi. |
| FFDec / gen | Auto-deob + exportembed: 69 AS3 dosyası. AS2C 27 sınıf yazdı; 1 parse, 0 crash, 0 TODO, 0 missing function; 5 dinamik ad. Tek hata Wobufica.as:564, expected ':' / found 'Qocum'. |
| Asset | 35 doğrudan MP3 Embed’i scripts/_assets içinde; port.py assets 19 görüntü + 36 ses üretti (35 oyun MP3’ü + varsayılan Flixel sesi). |
| Build | gen parse hatasında durdu; C build/host çalışmadı. |

Önceki altı parse hatası ve addr... boş etiket açıklaması doğru auto-deob akışında tekrarlanmadı. Gerçek kalan hata Wobufica.divunihu() içindeki seçenek nesnesinin dinamik property anahtarı (Qocum.nubylyh(832,-167)); AS2C bu FFDec çıktısını Wobufica.as:564’te parse edemiyor.

- Ham sınıf adı importer uyumsuzluğudur; FFDec kaynak kodunun bozuk olduğu sonucu değildir.
- SWF’de 16 Embed assets.swf sembollerine bakar. Dosya exportta var; AS2C’nin [SWF Embed üreticisi](../../tools/as2c/emit.py#L4063-L4092) sembolleri boş MovieClip yapar.
- “MP3 embed yolları yok/kayıp” iddiası yanlıştı. putt1/hole1 ve diğer doğrudan MP3 yolları mevcut ve 35 oyun sesi asset aşamasında paketlendi. Oynatılmaları test edilmedi.
- Wobufica fare/klavye metotları içerir, ancak AS3 metninde handler bağlarının çoğu yok; hangi SWF button/timeline tag’inin hangi metoda bağlandığı ayrıca çözülmeli.
- Wucupat/Lotazuho/Hagicakam Mochi HTTP skor/kullanıcı/telemetri çağrıları yapıyor; URLLoader ağ kısıtı online işlevleri etkiler. Bu sınıflar için önceki “parse edilemiyor” sonucu doğrulanmadı.
