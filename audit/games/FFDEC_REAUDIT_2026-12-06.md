# FFDec tekrar denetimi — 2026-12-06

FFDec 26.3.0 ile sekiz oyunun tamamı auto-deobfuscation ve embed export açıkken yeniden dışa aktarıldı. Gerekli identifier düzeltmeleri yalnız tanı kopyalarında uygulandı. Eski ilk-geçiş kayıtları raporlardan kaldırıldı; yalnız güncel doğrulanmış bulgular bırakıldı.

| Oyun | Doğru export / AS2C | Asset / host sonucu | Geri çekilen iddia |
| --- | --- | --- | --- |
| GROW Cube | 139 AS3; 41 sınıf; 0 parse/TODO | 65 C derlendi; 19 görüntü, 2 ses; 600 kare düz mavi, ses 0 | Decompile hatası ve ses/assetlerin hiç export edilmediği iddiası. |
| Microputt | 422 ad normalize; 69 AS3; 1 parse: Wobufica.as:564 | 35 MP3 paketlendi; check parser hatasında durdu | Altı FFDec pseudo-code parse hatası ve eksik ses yolu. |
| K.O.L.M. | 153 sınıf; 0 parse; 14 TODO; ColorTransform_ctor eksik | 26 oyun MP3’ü paketli; C derlemesi COLORTRANSFORM_FIELDS’ta durdu | Oyun sesi/assetinin olmadığı iddiası. |
| Fracuum | 135 sınıf; 0 parse/TODO; 159 C derlendi | 18 MP3 pakette; host 0xC0000409 | Kaynak MP3’lerin paket dışı olduğu iddiası. |
| Alone: Zombiewoods | 188 sınıf; 0 parse/TODO; 212 C derlendi | 64 MP3 pakette; host 0xC0000409 | Seslerin kayıp olduğu iddiası; 224 SWF sembolü hâlâ empty MovieClip. |
| Naya’s Quest | 32 ad normalize; 140 sınıf; 1 TODO | 54 görüntü, 28 ses; 164 C; host 0xC0000005 | Sekiz sınıfın çözülememesi ve #1009 null.play sonucu. |
| ELEMENTS | 78 ad normalize; MainTimeline 46 sınıfla geçti | 70/70 C; 600 kare; ilk/son kare siyah | MainTimeline’in decompiler pseudo-code yüzünden çevrilemediği iddiası. Loader gate/zinciri ise kaynakta doğrulandı. |
| Run 3 | 4.239 ad normalize; 1.280 sınıf, 0 parse; iki uyuşmayan TODO sayacı: 482/628 | 282 görüntü, 8 ses, 59 diğer; Dictionary/Rectangle C derlemesi başarısız | 225 parse / 6.700 TODO iddiası. |

Dosyanın FFDec exportunda bulunması, asset pakete girmesi ve FlashPorter runtime’da sembol olarak çizilmesi farklı ölçümlerdir. “Eksik” sonucunu yalnız kaynak yolu, paket içeriği veya generated C/runtime davranışı doğrudan gösteriyorsa kullandım.
