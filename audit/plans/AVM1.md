# AS2 / AVM1

**Durum (22 Aralık 2026): motor çalışıyor. Lume baştan sona oynandı (PC); SM63, Bubble Spinner, Bloons ve
Monster Evolution oynanıyor.** Uzun ölçüm günlüğü:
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

SM63, Azahar, ilk oda (2400–2820. kareler), 3D açık: 9,15 fps → 31,4–32,3 fps; hedef 32. Oyun karesi 99,4 ms → 16–21 ms.
64 MB ile 29,6–32 fps. Gerçek 3DS denenmedi.

Bayraklar: `FLASH_AVM1_PROF=1` (gövde başına maliyet), `FLASH_AVM1_INTERP=1` (yalnız yorumlayıcı; resimler AOT ile aynı olmalı).

## Kalan

1. SM63'te kare işini 8 ms'ye yaklaştırmak ve tek seferlik uzun kareler ([OPEN_WORK](../OPEN_WORK.md) bölüm 2).
2. Lume: "çıkılsın mı" sorusu, açılan kutuların derinliği, sahne ilk açılırken 1–2 s duraksama; `games.txt` için deposu.
3. Papa's Pizzeria: 207 API adı, ayrıca `mx` bileşen çatısı (`UIObject`, `TextInput`).
4. Kullanılan her API ya çalışmalı ya da açıkça "desteklenmiyor" demeli; bilinmeyen değere çağrılar günlükte sayılıyor.

## Doğrulama

Önce düşen bir test: `tools/tests/test_avm1_native.py` ya da `tools/as2c/tests/c/checks_avm1_places.c`. Sonra iki yolun
resimleri aynı mı. Ölçüm hep aynı karelerde ve `realtime 1` ile. Davranış belirsizse kaynak Ruffle'ın AVM1 kodu; iki yolumuz
aynı hatayı paylaşabilir.
