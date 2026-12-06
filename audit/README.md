# FlashPorter audit kayıtları

Bu klasör, FlashPorter flixel-3ds'ten ayrılırken (2026-11-27) oradaki audit klasöründen alınan raporlardan
**hâlâ açık iş içerenleri** tutar. Yapılmış bulgular ve tamamen kapanmış raporlar 27 Kasım'da silindi.
Özgün raporlar, ham kayıtlar (test günlükleri, kanıt arşivleri, CSV envanterleri) ve elle portlara ait
raporlar `../flixel-3ds/audit` içinde durur; buradaki bağlantılar oraya gider.

Raporlar yazıldıkları tarihteki ortak klasörü anlatır: içlerinde geçen satır numaraları ve `flixel/`,
`platform/3ds/main.c` gibi yollar o tarihe aittir.

## 6 Aralık FFDec tekrar denetimi

Sekiz oyun FFDec 26.3.0 auto-deobfuscation ve gömülü dosya exportu ile yeniden ölçüldü. Yanlış parse/asset sonuçları raporlardan çıkarıldı; yalnız doğrulanmış güncel bulgular bırakıldı. Karşılaştırma: [FFDec tekrar denetimi](FFDEC_REAUDIT_2026-12-06.md).

| Belge | İçerik |
| --- | --- |
| [Haftalık rapor, 1–5 Aralık 2026](HAFTA_2026-12-01_05.md) | İlk yayın haftası: hız, alt ekranlar, 3D kabartma, tek sürüm, oyun depoları, CIA ve QR, publish; gerçek 3DS sonuçları ve kalan işler |
| [GROW Cube port fizibilite auditi, 5 Aralık 2026](GROW_CUBE_PORT_AUDIT_2026-12-05.md) | FFDec auto-deob: 41 sınıf, 0 parse/TODO; 65 C derlendi, 600 kare düz mavi; timeline frame scriptleri ve 137 SWF sembolü runtime’a taşınmıyor. |
| [Microputt port fizibilite auditi, 6 Aralık 2026](MICROPUTT_PORT_AUDIT_2026-12-06.md) | 422 geçersiz ad normalize edildi; 1 kalan AS2C hatası Wobufica.as:564. 35 oyun MP3’ü paketleniyor; 16 SWF sembolü ve Mochi online servisleri ayrı engeller. |
| [K.O.L.M. port fizibilite auditi, 6 Aralık 2026](KOLM_PORT_AUDIT_2026-12-06.md) | 153 sınıf, 0 parse, 14 UI TODO; ColorTransform C layout/constructor derlemesi bozuyor. 26 oyun MP3’ü pakette; 83 SWF sembolü boş MovieClip. |
| [ELEMENTS port fizibilite auditi, 6 Aralık 2026](ELEMENTS_PORT_AUDIT_2026-12-06.md) | MainTimeline doğru decompile ile derlendi (70/70); frame 0/599 siyah. İki aşamalı Loader ve URL gate kaynakta doğrulandı; SWF sembol/timeline runtime açığı. |
| [Fracuum port fizibilite auditi, 6 Aralık 2026](FRACUUM_PORT_AUDIT_2026-12-06.md) | 135 sınıf, 0 parse/TODO; 159 C derlendi, host 0xC0000409 ile kapanıyor. 18 doğrudan MP3 pakette; ilk frame siyah, host 0xC0000409; frame script ve sembol runtime açığı. |
| [Alone: Zombiewoods port audit, 2026-12-06](ALONE_ZOMBIEWOODS_PORT_AUDIT_2026-12-06.md) | 188 sınıf, 0 parse/TODO; 212 C derlendi, host 0xC0000409. 64 oyun MP3’ü pakette; host 0xC0000409, yalnız koyu yeşil fon; 224 SWF sembolünün display-list’i taşınmıyor. |
| [Naya's Quest port fizibilite auditi, 6 Aralık 2026](NAYAS_QUEST_PORT_AUDIT_2026-12-06.md) | 32 invalid ad normalize edildi; 140 sınıf, 1 init() TODO; assetler ve C build geçiyor, host 0xC0000005. colorTransform desteği yok. |
| [Run 3 port fizibilite auditi, 6 Aralık 2026](RUN3_PORT_AUDIT_2026-12-06.md) | 4.239 ad normalize edildi; 1.280 sınıf, 0 parse. C derlemesi Dictionary/Rectangle hatalarıyla duruyor; Stage3D renderer’ı da yok. |
| [Kod taraması, 27 Kasım 2026](CODE_SCAN_2026-11-27.md) | Bu taramada bulunan P1/P2/P3 kod hataları, çalıştırılmış kanıtlar ve düzeltme durumu. 28.11: KS listesinde açık yok; 807/807 test |
| [Ruffle karşılaştırması, 27 Kasım 2026](RUFFLE_COMPARISON_2026-11-27.md) | Ruffle kaynağıyla iki turlu karşılaştırma: çevirici/derleme hataları, display list/fare, metin, Loader/ağ, XML/E4X, RegExp/Date ve API boşlukları. 28 Kasım: 807/807 test, RF-30 kapandı; RF-31/32/40 kısmi, kalan RF backlog'u açık |
| [Açık işler](3DS_AS2C_BIRLESIK_AUDIT.md) | Kalan performans, doğruluk, çevirici ve cihazda doğrulama işlerinin tek listesi |
| [Performans bulguları](PERFORMANCE_FINDINGS.md) | Açık PF kayıtları ve runtime.log alanlarının okunuşu |
| [Çevrilen oyun kodu](TRANSLATED_GAME_FINDINGS.md) · [Oyun kapsamı](TRANSLATED_GAME_INDEX.md) | Oyunların kendi kodundaki maliyetler; denenen sahneler |
| (Büyük performans projeleri notu kaldırıldı) | |
| [as2c eksikleri](converters/AS2C_GAP_REPORT.md) · [Çevirici karşılaştırması](converters/CONVERTER_GAPS.md) | Desteklenmeyen dil özellikleri ve Flash API'leri |
| [as2c inceleme raporu, 16 Kasım 2026](AS2C_REVIEW_2026-11-16.md) | Çeviricinin o günkü durumu: test sonuçları, bulgular, öncelikler (eski bir anlık görüntü; 5.12'de `tools/as2c/REVIEW.md`'den taşındı) |
| [AS3 çeviricileri, 16 Kasım 2026](converters/AS3_CONVERTERS_2026-11-16.md) · [as2c, ax3 ve as3-js yan yana, 19 Kasım 2026](converters/AS2C_THREE_WAY_2026-11-19.md) | Tarihli karşılaştırmalar (5.12'de `docs/`'tan taşındı) |
| [Eksik Flash API envanteri](converters/missing_flash_api.csv) | 219 eksik Flash API sinifi (20 High, 125 Medium, 74 Low) |
| [Online (ağ) özellikleri](FLASH_ONLINE_FEATURES_AUDIT.md) | Flash online özellikleri, 3DS'te yapılabilirlik, HTTP/Socket/multiplayer planı |
| [AS2 API eksikleri](AS2_API_GAPS_AUDIT.md) | AS2/AVM1 destegi yok; AS2 API siniflari ve farklar |
| [AS2 vs AS3 detayli karsilastirma](AS2_VS_AS3_DETAILED_COMPARISON.md) | AS2 ve AS3 API'lerinin FlashPorter perspektifinden detayli karsilastirmasi (286 sinif, fark kategorileri) |
| [Starling kütüphane kaynakları ve Nape](STARLING_LIBRARY_SOURCES.md) | 11 Starling projesinin kaynakları nerede, indirilen kütüphaneler, Haxe ile yazılmış Nape için iki yol, fizik motorlarında (Box2D, Nape) izlenecek yol. 3.12: bekliyor |
| [Jangaroo'nun dil testleri ve JooFlash](JANGAROO_LANGUAGE_TESTS.md) | Alınan dil testleri, gösterdikleri çevirmen hataları (düzeltildi), JooFlash'ta neden alınacak bir şey olmadığı |
| [Stage3D ve Starling oyunları](STAGE3D_PLAN.md) | Ertelenen proje: neden, Hungry Hero'nun deneme çevirisinden ölçümler, aşamalar ve riskler |
| [Alt ekran ve 3D planı](LOWER_SCREENS_AND_3D_PLAN.md) | Alt ekranı ya da 3D'si olmayan 12 oyun; Blocks Cometh iki ekranda. 3.12: konuşuluyor |

## Araştırmalar

- (Eski AS2/AVM1 fizibilite araştırması ve üçüncü parti araç incelemeleri kaldırıldı; FlashPorter yalnızca AS3 hedefler.)
