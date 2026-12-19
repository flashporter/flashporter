# AS2 / AVM1

**Durum (13 Aralık 2026): motor çalışıyor, hiçbir AS2 oyunu henüz port sayılmıyor.** Uzun ölçüm günlüğü:
`git show 9fc4ba8:audit/plans/AVM1_AOT_2026-12-13.md`. Kullanım: [tools/avm1/README.md](../../tools/avm1/README.md).

## Karar

AS2 kaynağı değil, SWF'deki bytecode çalıştırılır. Her işlev, kare betiği ve olay işleyicisi önceden C'ye çevrilir (AOT);
yorumlayıcı (`as3/avm1.c`) karşılaştırma ve çevrilemeyen gövdeler için kalır. Tek çalışma zamanı, iki API yüzeyi: AS2'nin
`MovieClip`, `TextField` gibi sınıfları AS3 tarafının üzerine oturur. Tek bir oyunun adı ya da sembolü koda girmez.

Yalnız kısa komut dizilerini C'ye çevirmek yetmedi: komutların %97'si kapsandığı hâlde dağıtım ve ad arama maliyeti kaldı.

## Ölçülen

| Film | Çevrilen gövde | Yorumlayıcıya kalan |
| --- | --- | --- |
| SM63 | 7186 | 2 |
| Papa's Pizzeria | 1044 | 86 |
| Lume | 265 | 5 |

SM63, Azahar, ilk oda (2400–2820. kareler): 9,15 fps → son turda 60 karelik pencerelerde 28,5–30,5 fps; hedef 32. Oyun karesi
99,4 ms → 25,5 ms. Giriş bölümü 32 fps. Gerçek 3DS denenmedi.

Bayraklar: `FLASH_AVM1_PROF=1` (gövde başına maliyet), `FLASH_AVM1_INTERP=1` (yalnız yorumlayıcı; resimler AOT ile aynı olmalı).

## Kalan

1. SM63'te sabit 32 fps (bir pencere hâlâ 25,6).
2. **İlk oyun uçtan uca.** Aday Lume: 282 betik, 40 API adı. Sıklığa göre gerekenler: `_parent` (312), `gotoAndStop/Play` (185),
   `onRelease/onPress/onEnterFrame` (120), `SharedObject.data` (50), `_x/_y/_visible`, `hitTest`, `attachMovie`, çizim
   (`lineStyle`, `curveTo`), `Sound`, `Mouse`, `FSCommand`. Videolar ayrı iş.
3. Papa's Pizzeria: 207 API adı, ayrıca `mx` bileşen çatısı (`UIObject`, `TextInput`).
4. Kullanılan her API ya çalışmalı ya da açıkça "desteklenmiyor" demeli; bilinmeyen değere çağrılar günlükte sayılıyor.

## Doğrulama

Önce düşen bir test: `tools/tests/test_avm1_native.py` ya da `tools/as2c/tests/c/checks_avm1_places.c`. Sonra iki yolun
resimleri aynı mı. Ölçüm hep aynı karelerde ve `realtime 1` ile. Davranış belirsizse kaynak Ruffle'ın AVM1 kodu; iki yolumuz
aynı hatayı paylaşabilir.
