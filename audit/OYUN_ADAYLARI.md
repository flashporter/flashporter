# Port adayları

Sayılar 6–8 Aralık 2026'dan [ölçüldü]; o günden sonra motora zaman çizelgesi ve SWF sembolleri (port.json `"timeline"`) ile
AS2 oynatıcısı geldi. **Bir adaya başlarken önce yeniden ölçülür.** Port edilenler (Naya's Quest, Microputt, GROW Cube,
Big Pixel Racing) burada yok; dersleri rehberde.

| Oyun | Dil | Son ölçüm | Önündeki engel |
| --- | --- | --- | --- |
| **K.O.L.M.** | AS3, Flixel + zaman çizelgesi | 153 sınıf, 0 ayrıştırma hatası, 14 TODO (hepsi Adobe `fl.*` bileşenleri); C derlenmedi | `ColorTransform` alanları üretilmiyordu; sınıflar ada göre aranıyor (`playSound(str)`), bağlantıda korunmalı |
| **Fracuum** | AS3, Flixel + semboller | 135 sınıf, 0 TODO, C derlendi; program açılışta çöktü (0xC0000409) | Çökmenin nedeni bilinmiyor; çarpışma şekle göre (`hitTestPoint`) |
| **Alone: Zombiewoods** | AS3, 224 sembol | 188 sınıf, 0 TODO, C derlendi; aynı çökme | Aynı çökme |
| **ELEMENTS** | AS3, üç SWF | 46 sınıf, 0 TODO; çalıştı ama siyah | Oyun iki kez başka SWF yüklüyor (`Loader`) ve adresini denetliyor; asıl oyun `_e15.swf` |
| **Run 3** | AS3 (Haxe/Lime) | 1280 sınıf, 0 ayrıştırma hatası, 482 TODO; C derlenmedi | Gerçek 3D çizim (Stage3D) ister; ayrıca `Dictionary` ve `Rectangle` ad çakışması |
| **Flash Cat** | AS3 kabuk, içinde AS2 oyun | iç SWF: 174 betik, 140 kare, 18 bölüm gömülü | AS2 hattıyla denenmedi; `BitmapData.draw` ile karo önbelleği |
| **Lume** | AS2 | 282 betik, yalnız 41 farklı komut, 40 API adı | [AVM1 planı](plans/AVM1.md); videoları var. Ayrı bir el portu (`lume-3ds`) çalışıyor |
| **Papa's Pizzeria** | AS2 | 207 API adı, `mx` bileşenleri | [AVM1 planı](plans/AVM1.md) |
| **Samorost 1** | AS3, Starling | iki satır düzeltmeyle 0 ayrıştırma hatası, 225 TODO (178'i hızlı bellek komutu) | [Stage3D planı](plans/STAGE3D.md), AIR dosya API'leri. Ayrı bir el portu çalışıyor |

Kısa sonuç [tahmin]: en yakın adaylar Fracuum ve Alone (aynı çökme, ikisinde de 0 TODO), sonra K.O.L.M.

**SWF'yi açarken:** FFDec `-config autoDeobfuscate=1 -exportembed -export script,binaryData,image,sound,font,symbolClass,text`.
Geçersiz adlar (Run 3'te 4239, ELEMENTS'te 78) yalnız bir kopyada yeniden adlandırılır. Bu ayarlar olmadan çıkan
"225 ayrıştırma hatası", "sesler yok" gibi sonuçlar yanlıştı.
