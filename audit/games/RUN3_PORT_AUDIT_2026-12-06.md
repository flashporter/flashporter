# Run 3 port fizibilite auditi — 6 Aralık 2026

## FFDec tekrar denetimi — 2026-12-06

**Bu bölüm güncel ve bağlayıcı sonuçtur.** FFDec 26.3.0 ile şu CLI akışı kullanıldı: `-config autoDeobfuscate=1 -exportembed -export script,binaryData,image,sound,font,symbolClass,text`. Geçersiz ActionScript adları yalnız tanı kopyalarında yeniden adlandırıldı; kaynak SWF’ler değiştirilmedi. Normalleştirilen ad sayıları: Microputt 422, Naya’s Quest 32, ELEMENTS _e15.swf 78, Run 3 4.239. Diğer dört oyunda ham SWF’den auto-deob export yeterli oldu.

FFDec export sayısı, AS2C’nin bağladığı sınıf sayısı, C build’i, asset paketi ve host davranışı ayrı ölçümlerdir. Gömülü medya exportta mevcut olsa bile SWF sembolü C’de boş MovieClip olabilir. Önceki ilk-geçiş metni ve çelişen ölçümler kaldırıldı; bu dosyada yalnız güncel doğrulanmış bulgular bulunur.


## Run 3 — düzeltilmiş FFDec / AS2C sonucu

İlk rapordaki KeyError '______', 225 parse hatası ve 6.700 TODO, doğru FFDec ayarıyla tekrarlanmadı; Main/Save/Preloader/TunnelSection/Context3DUtils pseudo-code parse hatası iddiaları geri çekildi.

FFDec 26.3.0’da 4.239 invalid identifier tanı SWF kopyasında typeNumber ile düzeltildi; autoDeobfuscate=1 ve exportembed ile script/binary/image/sound/font/symbolClass/text export edildi. Orijinal Flashpoint SWF’si değişmedi.

| Aşama | Yeniden ölçüm |
| --- | --- |
| FFDec | 1.280 AS3 sınıf kaynağı; 328 Embed yolunun hepsi exportta mevcut. |
| AS2C / gen | 1.280 sınıf; 0 parse/crash; AS2C raporunda 482 untranslated place, port.py gen çıktısında 628 AS2C_TODO. İki sayaç uyuşmuyor ve günlükler farkı açıklamıyor. 1 eksik motor işlevi Dictionary_ctor, 911 dinamik ad. |
| Asset | 282 görüntü, 8 ses, 59 diğer dosya paketlendi. |
| C build | 1.303 C girdisi derlemeye sunuldu; build başarısız. gen.h:16491 DICTIONARY_FIELDS tanımsız; gen.h:17397 Rectangle tekrar tanımı ve Rectangle_new imza çakışması. Host oluşmadı. |

### Kodla doğrulanan gerçek blokajlar

- Bu auto-deob kaynak ağacında Main, Save, Preloader, TunnelSection ve Context3DUtils parse edildi.
- Generated C hatası flash.utils.Dictionary / Dictionary_ctor / DICTIONARY_FIELDS bağlantısında ve Lime Rectangle ile FlashPorter Rectangle C layout/constructor ad çakışmasında.
- Run 3 gerçek Stage3D/NME 3D API’leri kullanıyor: Context3DUtils.init(), vertex/index buffer, shader program ve drawTriangles(). FlashPorter runtime/platform’da Stage3D, Context3D, Program3D ve AGALMiniAssembler renderer karşılığı yok. C build düzelse de 3D renderer ayrı zorunlu iştir.
- Asset yolları artık check paketinde de doğrulandı; bu runtime render kanıtı değildir. Host/cihaz oynanışı test edilmedi.
