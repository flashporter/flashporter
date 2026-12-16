# FlashPorter audit kayıtları

Bu klasör, FlashPorter flixel-3ds'ten ayrılırken (2026-11-27) oradaki audit klasöründen alınan raporlardan
**hâlâ açık iş içerenleri** tutar. Yapılmış bulgular ve tamamen kapanmış raporlar 27 Kasım'da silindi.
Özgün raporlar, ham kayıtlar (test günlükleri, kanıt arşivleri, CSV envanterleri) ve elle portlara ait
raporlar `../flixel-3ds/audit` içinde durur; buradaki bağlantılar oraya gider.

Raporlar yazıldıkları tarihteki ortak klasörü anlatır: içlerinde geçen satır numaraları ve `flixel/`,
`platform/3ds/main.c` gibi yollar o tarihe aittir.

## Düzen

| Yer | Ne var |
| --- | --- |
| kök | süren iş listeleri ve açık bulgular |
| [`games/`](games) | oyun portu fizibilite denetimleri (tek oyun, tek rapor) |
| [`reports/`](reports) | tarihli büyük raporlar (haftalık, kod taraması, karşılaştırmalar) |
| [`topics/`](topics) | tek konuluk araştırmalar (AS2, online, Starling, Jangaroo) |
| [`plans/`](plans) | ertelenen veya konuşulan projelerin planları |
| [`converters/`](converters) | çevirici karşılaştırmaları, dil/API eksikleri ve envanter |

Yeni bir kayıt: `<KONU>_<YYYY-MM-DD>.md` adıyla uygun klasöre. Kökte yalnızca süren iş listeleri kalır.

8 Aralık 2026'da birleştirilenler (eski adlar başka belgelerde geçebilir):
`TRANSLATED_GAME_FINDINGS.md` + `TRANSLATED_GAME_INDEX.md` → `TRANSLATED_GAMES.md`;
`AS2_API_GAPS_AUDIT.md` + `AS2_VS_AS3_DETAILED_COMPARISON.md` → `topics/AS2_VS_AS3.md`;
`3DS_AS2C_BIRLESIK_AUDIT.md` → `OPEN_WORK.md`.

## Açık işler (kök)

| Belge | İçerik |
| --- | --- |
| [Açık işler](OPEN_WORK.md) | Kalan performans, doğruluk, çevirici ve cihazda doğrulama işlerinin tek listesi |
| [Performans bulguları](PERFORMANCE_FINDINGS.md) | Açık PF kayıtları ve runtime.log alanlarının okunuşu |
| [Çevrilen oyunlar](TRANSLATED_GAMES.md) | Oyunların kendi kodundaki maliyetler (TG bulguları), tek tek kapsam tablosu ve ölçüm boşlukları |

## Oyun portları (`games/`)

6 Aralık'ta sekiz oyun FFDec 26.3.0 auto-deobfuscation ve gömülü dosya exportu ile yeniden ölçüldü.
Yanlış parse/asset sonuçları raporlardan çıkarıldı; yalnız doğrulanmış güncel bulgular bırakıldı.
Karşılaştırma: [FFDec tekrar denetimi](games/FFDEC_REAUDIT_2026-12-06.md).

| Belge | İçerik |
| --- | --- |
| [GROW Cube port fizibilite auditi, 5 Aralık 2026](games/GROW_CUBE_PORT_AUDIT_2026-12-05.md) | FFDec auto-deob: 41 sınıf, 0 parse/TODO; 65 C derlendi, 600 kare düz mavi; timeline frame scriptleri ve 137 SWF sembolü runtime'a taşınmıyor. |
| [Microputt port fizibilite auditi, 6 Aralık 2026](games/MICROPUTT_PORT_AUDIT_2026-12-06.md) | 422 geçersiz ad normalize edildi; 1 kalan AS2C hatası Wobufica.as:564. 35 oyun MP3'ü paketleniyor; 16 SWF sembolü ve Mochi online servisleri ayrı engeller. |
| [K.O.L.M. port fizibilite auditi, 6 Aralık 2026](games/KOLM_PORT_AUDIT_2026-12-06.md) | 153 sınıf, 0 parse, 14 UI TODO; ColorTransform C layout/constructor derlemesi bozuyor. 26 oyun MP3'ü pakette; 83 SWF sembolü boş MovieClip. |
| [ELEMENTS port fizibilite auditi, 6 Aralık 2026](games/ELEMENTS_PORT_AUDIT_2026-12-06.md) | MainTimeline doğru decompile ile derlendi (70/70); frame 0/599 siyah. İki aşamalı Loader ve URL gate kaynakta doğrulandı; SWF sembol/timeline runtime açığı. |
| [Fracuum port fizibilite auditi, 6 Aralık 2026](games/FRACUUM_PORT_AUDIT_2026-12-06.md) | 135 sınıf, 0 parse/TODO; 159 C derlendi, host 0xC0000409 ile kapanıyor. 18 doğrudan MP3 pakette; ilk frame siyah, host 0xC0000409; frame script ve sembol runtime açığı. |
| [Alone: Zombiewoods port audit, 2026-12-06](games/ALONE_ZOMBIEWOODS_PORT_AUDIT_2026-12-06.md) | 188 sınıf, 0 parse/TODO; 212 C derlendi, host 0xC0000409. 64 oyun MP3'ü pakette; host 0xC0000409, yalnız koyu yeşil fon; 224 SWF sembolünün display-list'i taşınmıyor. |
| [Naya's Quest port fizibilite auditi, 6 Aralık 2026](games/NAYAS_QUEST_PORT_AUDIT_2026-12-06.md) | **11 Aralık: port tamamlandı** (`../nayasquest`; Azahar'da ortalama 57,5 fps). Gerçek 3DS doğrulanmadı. |
| [Run 3 port fizibilite auditi, 6 Aralık 2026](games/RUN3_PORT_AUDIT_2026-12-06.md) | 4.239 ad normalize edildi; 1.280 sınıf, 0 parse. C derlemesi Dictionary/Rectangle hatalarıyla duruyor; Stage3D renderer'ı da yok. |
| [Flash Cat port audit, 2026-12-06](games/FLASH_CAT_PORT_AUDIT_2026-12-06.md) | AS3 shell; embedded SWF v8/AS2. FFDec export OK; as2c --strict: 46 parse errors, 226 TODO. |

## Raporlar (`reports/`)

| Belge | İçerik |
| --- | --- |
| [Haftalık rapor, 1–5 Aralık 2026](reports/HAFTA_2026-12-01_05.md) | İlk yayın haftası: hız, alt ekranlar, 3D kabartma, tek sürüm, oyun depoları, CIA ve QR, publish; gerçek 3DS sonuçları ve kalan işler |
| [Kod taraması, 27 Kasım 2026](reports/CODE_SCAN_2026-11-27.md) | Bu taramada bulunan P1/P2/P3 kod hataları, çalıştırılmış kanıtlar ve düzeltme durumu. 28.11: KS listesinde açık yok; 807/807 test |
| [Ruffle karşılaştırması, 27 Kasım 2026](reports/RUFFLE_COMPARISON_2026-11-27.md) | Ruffle kaynağıyla iki turlu karşılaştırma: çevirici/derleme hataları, display list/fare, metin, Loader/ağ, XML/E4X, RegExp/Date ve API boşlukları. 28 Kasım: 807/807 test, RF-30 kapandı; RF-31/32/40 kısmi, kalan RF backlog'u açık |
| [as2c inceleme raporu, 16 Kasım 2026](reports/AS2C_REVIEW_2026-11-16.md) | Çeviricinin o günkü durumu: test sonuçları, bulgular, öncelikler (eski bir anlık görüntü; 5.12'de `tools/as2c/REVIEW.md`'den taşındı) |

## Konular (`topics/`)

| Belge | İçerik |
| --- | --- |
| [Online (ağ) özellikleri](topics/FLASH_ONLINE_FEATURES_AUDIT.md) | Flash online özellikleri, 3DS'te yapılabilirlik, HTTP/Socket/multiplayer planı |
| [AS2 vs AS3](topics/AS2_VS_AS3.md) | AS2/AVM1 desteği yok; 286 sınıfın karşılaştırması, AS2'ye özgü API'ler ve çözüm yolları (iki 2 Aralık raporu birleşti) |
| [Starling kütüphane kaynakları ve Nape](topics/STARLING_LIBRARY_SOURCES.md) | 11 Starling projesinin kaynakları nerede, indirilen kütüphaneler, Haxe ile yazılmış Nape için iki yol, fizik motorlarında (Box2D, Nape) izlenecek yol. 3.12: bekliyor |
| [Jangaroo'nun dil testleri ve JooFlash](topics/JANGAROO_LANGUAGE_TESTS.md) | Alınan dil testleri, gösterdikleri çevirmen hataları (düzeltildi), JooFlash'ta neden alınacak bir şey olmadığı |

## Planlar (`plans/`)

| Belge | İçerik |
| --- | --- |
| [Stage3D ve Starling oyunları](plans/STAGE3D_PLAN.md) | Ertelenen proje: neden, Hungry Hero'nun deneme çevirisinden ölçümler, aşamalar ve riskler |
| [Alt ekran ve 3D planı](plans/LOWER_SCREENS_AND_3D_PLAN.md) | Alt ekranı ya da 3D'si olmayan 12 oyun; Blocks Cometh iki ekranda. 3.12: konuşuluyor |
| [Büyük projeler planı](plans/BIG_PROJECTS_PLAN.md) | Eksik Flash API'leri, AS2/AVM1 desteği ve online özellikler: bugünkü durum, aşamalar, kabul ölçütleri, riskler ve sıra |
| [AS2 / AVM1 planı](plans/AS2_PLAN.md) | Yol B'nin ayrıntılı planı: mimari (yorumlayıcı vs çeviri), bileşenler, aşamalar, test stratejisi ve tarama verisi |
| [Çoklu platform liman denetimi, 9 Aralık 2026](plans/MULTI_PLATFORM_PORT_AUDIT_2026-12-09.md) | Wii, PSP, DS/DSi ve GBA hedeflerinin teknik fizibilitesi: platform dikişi, endianness, FPU, bellek, GPU/ses, UX, varlık biçimleri, yol haritası ve efor |
| [Telemetri planı denetimi, 15 Aralık 2026](plans/TELEMETRY_PLAN_AUDIT_2026-12-15.md) | Oyun klasöründeki `telemetry/`, `achievements.json`, `runtime.log`, `plays/` verisinin store ile toplanıp tek anahtarla PHP+SQL ucuna gönderilmesi; log/play/save blob'ları, TEL-01…21 bulguları, aşamalar |
| [Başarım planı denetimi, 15 Aralık 2026](plans/ACHIEVEMENTS_PLAN_AUDIT_2026-12-15.md) | `port/achievements.json`, motorun genel kural değerlendiricisi, **üst ekran** toast'ı, oyun klasöründe `achievements.json`, store kataloğu/UI ve topluluk yüzdeleri; ACH-01…15 |
| [Vanilla PHP + SQL arka uç denetimi, 15 Aralık 2026](plans/TELEMETRY_PHP_BACKEND_AUDIT_2026-12-15.md) | Çerçevesiz PHP + PDO (SQLite veya MySQL) + diskte blob'lar; tek anahtar, uçlar, SQL şeması, güvenlik, vanilla JS panel, kurulum, ölçek ve test planı |

## Çevirici kayıtları (`converters/`)

| Belge | İçerik |
| --- | --- |
| [as2c eksikleri](converters/AS2C_GAP_REPORT.md) · [Çevirici karşılaştırması](converters/CONVERTER_GAPS.md) | Desteklenmeyen dil özellikleri ve Flash API'leri |
| [AS3 çeviricileri, 16 Kasım 2026](converters/AS3_CONVERTERS_2026-11-16.md) · [as2c, ax3 ve as3-js yan yana, 19 Kasım 2026](converters/AS2C_THREE_WAY_2026-11-19.md) | Tarihli karşılaştırmalar (5.12'de `docs/`'tan taşındı) |
| [Eksik Flash API envanteri](converters/missing_flash_api.csv) | 76 eksik Flash API sınıfı (20 High, 44 Medium, 12 Low) |
| [Lume ve Samorost 1 dönüştürülebilirlik auditi, 8 Aralık 2026](converters/LUME_SAMOROST_CONVERTIBILITY_AUDIT_2026-12-08.md) | İki oyunun orijinal teknolojisi (AVM1/AS2, AIR+Starling 1.6), as2c deneme çevirileri, eksikler, yol seçenekleri ve hibrit adaptör denemesi |

Not: Eski AS2/AVM1 fizibilite araştırması ve üçüncü taraf araç incelemeleri kaldırıldı; FlashPorter
yalnızca AS3 hedefler.
