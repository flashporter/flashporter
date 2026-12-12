# AS2 / AVM1 desteği - Yol B planı

> **13 December 2026.** [B2 decision and implementation plan](AVM1_AOT_2026-12-13.md) supersedes the initial B1 priority below. The SM63 measurements support moving to whole-function compilation through AS2C.

**Tarih:** 8 Aralık 2026. **Kaynak analiz:** [AS2 vs AS3](../topics/AS2_VS_AS3.md) (§5-9),
[büyük projeler planı](../plans/BIG_PROJECTS_PLAN.md) §2, [AVM1 taraması](#1-tarama-verisi).

Yol B: as2c'ye AS2/AVM1 desteği eklemek - AVM1 bytecode'unu çözen bir çevirici/runtime ve AS2 API
kütüphanesi. AS3 hattı bundan etkilenmez: iki hat yan yana yaşar.

---

## 0. Amaç ve kapsam

**Amaç:** bir AS2 oyunu mevcut 3DS oynatıcısıyla PC'de ve Azahar'da açılıştan oynanışa geçsin;
AS3 test paketi değişmeden geçmeye devam etsin.

**Kapsam içi:** AVM1 bytecode, MovieClip merkezli zaman çizelgesi, AS2 nesne modeli
(prototype tabanlı), temel AS2 API'leri (MovieClip, TextField, Sound, Key, Mouse, Stage,
Selection, Color, XML DOM, LoadVars, SharedObject, LocalConnection, getURL).

**Kapsam dışı (ilk aşamada):** NetConnection/NetStream/video, Camera/Microphone, PrintJob,
remote SharedObject, gerçek zamanlı çok oyunculu.

---

## 1. Tarama verisi

`tools/avm1/swf.py` (SWF, sprite zaman çizelgeleri, düğmeler, clip action'ları) ve
`tools/avm1/bytecode.py` (AVM1 action çözücü) ile tüm depodaki SWF'ler tarandı (8 Aralık 2026).
AS2 kodu içerenler:

| SWF | action bloğu | AVM1 action | farklı opcode | çözüm hatası |
| --- | ---: | ---: | ---: | ---: |
| `PapasPizzeria-n3DS/papaspizzeria_v2.swf` | 823 | 57 844 | 55 | 0 (4 kısaltılmış action) |
| `lume-3ds/tools/detail/Lume.swf` (ve recovered kopyası) | 282 | 7 675 | 41 | 0 |

Diğer tüm SWF'ler AS3 (`DoABC`), ör. Canabalt, BlocksCometh, Snailiad.

İki oyunda toplam **61 farklı opcode**, **65 519 action**. En sık kullanılanlar:

`Push` (23 901), `GetMember` (9 554), `Pop` (5 063), `GetVariable` (3 948), `SetMember` (3 635),
`CallMethod` (2 828), `Not` (2 665), `StoreRegister` (2 142), `If` (2 110), `Equals2` (1 305),
`End` (1 101), `DefineFunction2` (754), `Add2` (695), `Jump` (687), `InitArray` (536),
`SetVariable` (416), `Stop` (413), `DefineFunction` (336), `NewObject` (279),
`CallFunction` (279), `Subtract` (268), `Return` (239), `PushDuplicate` (233), `Trace` (198),
`Play` (195).

Push edilen metinlerden API kullanımı (ilk örnekler): `gotoAndStop` (328), `clip` (296),
`mouth` (157), `Object` (99), `_global` (90), `prototype` (90), `ASSetPropFlags` (90),
`attachMovie` (26), `_root` (22), `_parent` (81), `gotoAndPlay` (34), `onRelease` (28),
`onPress` (16), `onRollOver` (6), `_visible` (8), `_x` (6), `_y` (7), `this` (6).

Yani gerçek oyunlar AVM1'in neredeyse tamamını değil, en yaygın çekirdeğini kullanıyor;
`DefineFunction2`, `Try`, `With`, `WaitForFrame2` gibi zor olanlar da listede.

---

## 2. Mimari karar: yorumlayıcı (B1) mi, çeviri (B2) mi?

AVM1 bir yığın makinesidir; iki yol var:

**B1 - AVM1 yorumlayıcısı (runtime'da bir VM):**
- Bytecode bir kez çözülür, `as2/avm1.c` içinde çalıştırılır.
- Artıları: her SWF için tek kod yolu; `gotoAndPlay`, dinamik klip oluşturma, `loadMovie` ile
  gelen gömülü SWF'ler, `eval` gibi dinamik şeyler doğal çalışır; Ruffle ile karşılaştırmak kolay.
- Eksileri: projenin "çeviri, yorumlama değil" ilkesine aykırı; 3DS'te opcode dağıtım maliyeti.

**B2 - AVM1'den C'ye çeviri (as2c'nin AS3 hattı gibi):**
- Her action bloğu, her frame script'i, her `defineFunction2` gövdesi bir C fonksiyonuna dönüşür.
- Artıları: projenin ilkesiyle uyumlu, 3DS'te hızlı (AVM1 yığını yerel değişkenler).
- Eksileri: `eval`, çalışma anında yüklenen SWF, dinamik frame script'leri için yine bir
  yorumlayıcı gerekir; çevirici her opcode'un kontrol akışını C'ye doğru eşlemek zorunda.

**Öneri: önce B1, sonra gerekirse B2.** AS2 ikincil bir hat; B1 tek VM ile tüm oyunları ve dinamik
durumları kapsar, doğruluğu önce ölçülür. 3DS'te hız yetmezse (measure!) sıcak script'ler B2 ile
çevrilir. Bu, projenin hız ilkesiyle çelişmez: hız iddİa değil ölçümle karar verilir
(`runtime.log`). Kullanıcı B2'yi baştan isterse emitter aynı VM'in üstüne yazılır.

**Karar (8 Aralık 2026): B1 ile başlanıyor.** Yorumlayıcı çekirdek `as3/avm1.c` içinde, AS3 değer
modelinin (`Any`, `As3List`, `As3Dict`) üstünde. B2, yalnız ölçüm gösterirse gündeme gelir. Bu yüzden
çevirici hattının işi bytecode'u C verisine gömmek (bir `tools/avm1/avm1c.py` paketleyici) ve
zaman çizelgesi/sembol tablolarını üretmek; çalışma anı VM'i yorumlar.

**Düzeltme (12 Aralık 2026): ince adaptör.** Mimari kayıt şu şekilde düzeltilir: AS2 hattı ayrı bir
runtime dünyası olarak değil, mevcut runtime üzerinde **ince bir adaptör** olarak ele alınır
([AS2_VS_AS3](../topics/AS2_VS_AS3.md) §6: tek runtime, çift API yüzeyi - property alias'ları, tek
listener listesi, tek XML ağacı, tek Sound struct'ı). Seçilme nedeni **bakımın daha kolay olmasıdır**:
her özellik tek kez uygulanır, iki API yüzeyi aynı veriye erişir ve iki ayrı runtime'ı senkron tutma
yükü doğmaz. Bugünkü `as3/avm1.c` bu yönün ilk adımıdır: kendi değer modelini, GC'sini ve display
list'ini yazmaz; AS3'ün `Any`/`As3List`/`As3Dict`, GC ve display list'ini kullanır. B1 yorumlayıcı
kararı bununla çelişmez: yorumlayıcı, ince adaptörün AS2 tarafındaki yürütücüsüdür; B2 yalnız ölçüm
gerekirse devreye girer.

---

## 3. Bileşenler

```
SWF (AVM1)  ──►  tools/avm1/swf.py         etiketler, sprite zaman çizelgeleri, sembol tablosu,
                 tools/avm1/bytecode.py   action kayıtları (push tipleri, defineFunction2, try...)
                       │
                       ▼  AS2 kaynak modeli (frame script, clip event, sembol)
                 as2c AVM1 hattı            (as2c.py --avm1  ya da yeni tools/avm1/avm1c.py)
                       │
                       ▼  C: action blokları veri olarak (bytecode) + zaman çizelgesi/sembol tabloları
   as3/avm1.c (runtime) AVM1 VM: yığın, kapsam zinciri, register'lar, prototype'lar, fonksiyonlar
   flash/             mevcut display list, BitmapData/GPU, text, sound (aynı katman)
   lib_as2/           AS2 API yüzeyi: MovieClip, Key, Mouse, Color, Sound, XML DOM...
   platform/          3DS/PC oynatıcı: değişmez
```

**Yeniden kullanılacaklar:** `Any` değer modeli, `As3List`/`As3Dict`, toplayıcı (GC),
display list (`DisplayObject`/`MovieClip`), metin (`TextRender`), ses backend'i, GPU oynatıcı.
AS2 nesnesi = dinamik property sözlüğü + `__proto__` zinciri; AS3 runtime'da prototype desteği
zaten var (`class_extra`, `proto_find`).

**Yeni yazılacaklar:** SWF/AVM1 çözücü, AVM1 VM, AS2 MovieClip uzantıları ve timeline denetimi,
clip/button olayları, AS2 API köprüleri, `lib_as2/` sınıfları, AVM1 test assembler'ı.

---

## 4. Aşamalar

### F0 - Envanter ve spike (tamamlandı: 8 Aralık 2026)
- SWF tarayıcı yazıldı (`tools/avm1/swf_survey.py`), iki AS2 oyunu bulundu (PapasPizzeria, Lume).
- **Çıktı:** bu belgenin §1 tablosu.
- **Kabul:** en az bir AS2 SWF tam çözüldü; opcode listesi var. (Tamam.)

### F1 - SWF yükleyici ve AVM1 çözücü (tamamlandı: 8 Aralık 2026)
- `tools/avm1/swf.py`: başlık (FWS/CWS), etiket akışı, `DefineSprite` zaman çizelgeleri,
  `PlaceObject2/3` clip action'ları, `DefineButton`/`DefineButton2`, `ExportAssets`, `DoABC` ayrımı.
- `tools/avm1/bytecode.py`: action kayıtları (uzunluk tablosu), `Push` tipleri
  (string/float/null/undefined/register/boolean/double/int/constant8/16), `ConstantPool`,
  `DefineFunction`/`DefineFunction2` gövdeleri ve parametre kayıtları, `Try`, `With`, `Jump`, `If`,
  `GotoFrame`/`GotoFrame2`, `WaitForFrame`/`WaitForFrame2`, `StoreRegister`, `GetURL`/`GetURL2`,
  `SetTarget`, `GotoLabel`; gövdeler özyinelemeli çözülür.
- **Doğrulama:** `papaspizzeria_v2.swf` ve `Lume.swf`: **0 çözüm hatası**; SWF'in kendi bozuk/kesik
  kayıtları "truncated" olarak sayılır (4 + 0) ve Flash'ın eski hoşgörülü okuması gibi son payload
  alınan baytlarla sınırlanır.
- Sırada (F2'nin başında işe yarar): insan okunur disassembler ve VM olmadan bir trace koşucusu.
- **Kabul:** 0 çözüm hatası. (Tamam.)

### F2 - AVM1 VM çekirdeği
- **Başlandı (8 Aralık 2026):** `as3/avm1.c` ilk dilim - yığın, dört register, kapsam sözlüğü;
  `Push` (tüm tipler), `Pop`, `Add`/`Add2`, `Subtract`, `Multiply`, `Divide`, `Modulo`, `Not`,
  `Equals2`, `StrictEquals`, `ToNumber`, `ToString`, `Increment`, `Decrement`, `GetVariable`,
  `SetVariable`, `DefineLocal`, `GetMember`/`SetMember` (prototype zinciri), `InitObject`/`InitArray`,
  `StackSwap`, `DefineFunction`/`DefineFunction2` (fonksiyonların `prototype` nesnesiyle),
  `CallFunction`/`CallMethod`, `Return`, `NewObject`, `With`, `Try` (catch/finally, `setjmp`),
  `Throw`, `GetURL2` (the platform's FSCommand hook),
  `StoreRegister`, `Jump`/`If` (offset action kaydının sonundan, Ruffle'ın `reader.seek` kuralı),
  `Trace`, `End`. Test: `@avm1` C senaryosu (aritmetik, closure'dan `x` okuma, DefineFunction2
  parametresi r1'de, iki argümanın sırası, prototype üzerinden okuma ve kendi üzerine yazma,
  doğru/yanlış dallanma, `with`, `try/catch/finally`, `new` + prototype). Zaman çizelgesi verisi
  `tools/avm1/avm1c.py` ile gerçek SWF'ten üretiliyor (Lume: 267 timeline, 282 blok, üretilen C
  derleniyor) ve `Avm1Movie_new`/`Avm1Movie_advance` ile oynatılıyor. Sırada: place object/klip ağacı,
  sembol tablosunun bağlanması ve display list entegrasyonu.
- **Ruffle'dan doğrulanan kurallar (8 Aralık 2026):**
  - `Jump`/`If` ofseti action kaydının BİTTİĞİ yerden; geriye taşan hedef Flash'ta bloğun sonuna kırpılır.
  - `CallFunction`/`CallMethod` argümanları: ilk çekilen `args[0]` (bytecode son argümanı önce iter).
  - `DefineFunction2`: her çağrıda taze register seti; ön yükleme sırası r1=`this`, sonra `arguments`, `super`, `_root`, `_parent`, `_global`; parametre register'ı 0 = yerel değişken; atanmayan parametreler `undefined` olarak tanımlanır.
  - `With`: değer `null`/`undefined` ise gövde atlanır; kapsam bir With scope'udur ve closure'lara miras kalmaz.
  - `Try`: catch yalnız "thrown value" için; catch aynı register hücrelerini paylaşır; finally her durumda çalışır ve `return`'ü ezebilir.
  - `this` tuhaflığı: `PRELOAD_THIS` veya `SUPPRESS_THIS` varsa fonksiyonun `this`'i çağıranın `this`'idir.
- Değerler: `Any` + AS2 ekleri (movieclip, function, undefined).
- Yığın, kapsam zinciri (clip scope), register'lar (DefineFunction2'de 4'e kadar),
  lokal/global değişkenler, `_global`.
- Fonksiyonlar ve closure'lar (`defineFunction2`), `this`, `arguments`, `call`, `callMethod`,
  `callFunction`, `newObject`, `extends`, `implementsOp`.
- Kontrol: `if/jump/if2`, `withStart/End`, `try` (catch/finally), `return`, `end`.
- Prototype tabanlı nesneler: `__proto__`, `constructor`, `Object.prototype`.
- **Test:** elle yazılmış AVM1 test SWF'leri için küçük bir Python assembler'ı
  (`tools/avm1/assemble.py`) ve `as2/avm1` birim testleri - beklenen çıktılar AS2 semantiğine
  ve Ruffle'ın AVM1 kaynağına göre.
- **Kabul:** aritmetik, string, karşılaştırma, fonksiyon, closure, prototype, try/catch testleri geçer.

### F3 - MovieClip, zaman çizelgesi ve olaylar
- **Başlandı (9 Aralık 2026):** AVM1 klibi `@display` bir AS3 `MovieClip`'i taşıyor; `_x/_y/_xscale/_yscale/_alpha/_visible/_rotation/_width/_height` oraya yönleniyor; place/remove `addChildAt`/`removeChild` ile, yerleşim matrisi uygulanıyor; `createEmptyMovieClip`/`removeMovieClip`/`attachMovie` (sembol tablosuyla); `DoInitAction`, `onLoad`, `onEnterFrame`, `onPress`/`onRelease`/`onRollOver`/`onRollOut` (display olay köprüsü), `_global`, `Object.prototype` (`toString`/`valueOf`/`hasOwnProperty`), `Key`/`Mouse`/`Sound`, AS2 XML DOM (attribute yazımı dahil), `getDepth`/`_target`/`_level0`, `createTextField` + TextField metotları ve seçim getter'ları ve `DefineButton2` buton kayıtları (`@button`) çalışıyor; kare script'leri ve zaman çizelgesi `tools/avm1/avm1c.py`'nin ürettiği veriyle (`Avm1Movie_new`). Test: `@avm1`. Sırada: kalan AS2 API kütüphanesi, buton durumları/hit alanı, tam film döngüsü.
- MovieClip AS2 yüzeyi: `_x _y _rotation _xscale _yscale _alpha _visible _width _height
  _currentframe _totalframes _parent _root _target _name _xmouse _ymouse`, `gotoAndPlay/Stop`,
  `play/stop`, `nextFrame/prevFrame`, `attachMovie`, `duplicateMovieClip`, `removeMovieClip`,
  `createEmptyMovieClip`, `swapDepths`, `getDepth`, `hitTest`, `startDrag/stopDrag`, `loadMovie`.
- Zaman çizelgesi: her sprite için kare listesi, `PlaceObject2` (ekle/derinlik/değiştir/kaldır),
  frame script'leri, `DoInitAction` (clip olayları: `onLoad`, `onEnterFrame`, `onPress`,
  `onRelease`, `onRollOver`...), `gotoAndPlay` sonrası hangi script'in çalışacağı.
- Düğmeler (AS2 `Button`), fare/klavye olayları AS2 yüzeyiyle.
- **Display list bağlantısı (tasarım, 9 Aralık 2026):** AVM1 klibi bir kapsam sözlüğüdür; görünür
  tarafı ayrı bir AS3 `MovieClip` nesnesidir (lib sınıfı, adla bulunur - çekirdek framework sınıfı
  anmaz):
  - `Avm1Clip_new`: klibe `@display` olarak `MovieClip` (`as3_class_named` + `as3_newv`); ebeveynin
    `@display`'i varsa `addChild` ile bağlanır. `MovieClip` bağlı değilse yalnız kapsam olur.
  - `PlaceObject2` derinliği `addChildAt`, `RemoveObject2` `removeChild` ile.
  - AS2 görüntü özellikleri (`GetProperty` 0x22 / `SetProperty` 0x23: yol + özellik numarası):
    0 `_x`→`x`, 1 `_y`→`y`, 2 `_xscale`→`scaleX`, 3 `_yscale`→`scaleY`, 4 `_currentframe`,
    5 `_totalframes`, 6 `_alpha`→`alpha`, 7 `_visible`→`visible`, 8/9 `_width`/`_height`,
    10 `_rotation`→`rotation`, 11 `_target`, 13 `_name`, 20/21 `_xmouse`/`_ymouse`.
  - Yol çözümü (`_root.a.b`, `/a/b`, `../x`) kapsam zincirinden.
  - **Test:** film verisi bir sprite yerleştirsin; C testi `_root.kid`'in `@display`'inin ebeveynin
    display'inde çocuk olduğunu ve `_x = 10` sonrası `x`'in 10 olduğunu doğrulasın.
  - **Sınır:** şekiller çizilmiyor (SWF shape tessellation yok); bu adım yalnız nesne grafiğini ve
    özellikleri bağlar. Görsel çizim ayrı bir proje (shapes → GPU).
- **Butonlar (tasarım, 9 Aralık 2026):** SWF `DefineButton`/`DefineButton2` kayıtları zaten okunuyor
  (swf.py buton action bloklarını topluyor). Bir buton AVM1'de bir kliptir:
  - `@button` işaretli klip; durumlar (up/over/down/hit) için karakter kimlikleri ve
    `ButtonCondAction` kayıtları (olay bayrakları: keyPress, release, rollOver, rollOut, press...).
  - Olay köprüsü mevcut `onPress`/`onRelease` yolunun aynısı: display nesnesine `mouseDown`/
    `mouseUp`/`mouseOver`/`mouseOut` dinleyicileri; handler adları `onPress`, `onRelease`,
    `onRollOver`, `onRollOut`, `onReleaseOutside`, `onDragOver`, `onDragOut`.
  - `_root`/`_parent`/kapsam: buton da bir klip gibi davranır; aksiyonlar butonun kapsamında koşar.
  - Hit alanı: şekil sınırları olmadan butonun tıklanabilirliği display nesnesinin boyutuna bağlı;
    bu yüzden önce yalnız olay dağıtımı test edilebilir (C'den doğrudan `dispatchEvent`).
  - **Test:** film verisinde bir buton (DefineButton2) ve iki olay kaydı; C testi `mouseDown`/
    `mouseUp` gönderip `onPress`/`onRelease`'in çalıştığını doğrular.
- **Test:** basit bir zaman çizelgesi SWF'i: kare kare `trace`, `gotoAndPlay`, dinamik klip.
- **Kabul:** zaman çizelgesi ve clip olayları testleri geçer.

### F4 - AS2 API alt kümesi
- `MovieClip` (F3), `TextField` (mevcut AS3 TextField + AS2 yüzeyi: `text`, `htmlText`,
  `createTextField`, `onChanged`, `maxChars`, `restrict`...), `Key`, `Mouse`, `Stage`,
  `Selection`, `Color`, `Sound`, `XML` (DOM yüzeyi mevcut `As3Xml` ağacı üzerinde),
  `LoadVars` (URLLoader + URLVariables), `SharedObject` (yerel), `LocalConnection` (gerekirse),
  `getURL` (3DS'te dış bağlantı = açık hata), `Math/Object/Array/String/Number/Boolean`.
- **Test:** her API için bir AS2 testi; kullanılan API listesi oyunlarından çıkarılır: [AVM1_API_USAGE.md](../topics/AVM1_API_USAGE.md) (Lume 40 API adı / 841 push, PapasPizzeria 207 / 4 686; Lume için ilk sıra: gotoAndStop/Play, `_parent`, `_x/_y/_visible`, onRelease/onPress/onEnterFrame, Sound, Mouse, SharedObject, Array, TextField, FSCommand).
- **Kabul:** iki oyunun kullandığı API'lerin tamamı ya uygulanmış ya da açık "desteklenmiyor" hatası.

### F5 - İlk oyun uçtan uca
- Aday: **Lume** (266 sprite, 7 675 action) - PapasPizzeria'dan küçük (823 blok, 57 844 action).
- PC oynatıcısında açılış → oynanış; resimler ve runtime.log; sonra Azahar.
- **Kabul:** oyun açılış ekranından oynanışa geçiyor; çökme yok; hız ölçülür.

### F6 - İkinci oyun ve genişletme
- PapasPizzeria (879 sprite, 57 797 action, 101 DoInitAction).
- Kalan opcode/API'ler, performans gerekirse B2'ye geçiş kararı.

### F7 - Test seti ve bakım
- AVM1 dil/API test seti büyütülür; AS3 hattıyla birlikte CI.

---

## 5. Test stratejisi

- **Birim:** `tools/avm1/assemble.py` ile elle yazılan küçük AVM1 SWF'leri; beklenen `trace`
  çıktıları AS2 semantiğine göre (Ruffle'ın AVM1 kaynağı referans).
- **Uyum:** Ruffle kaynağındaki AVM1 davranışları okunur, testlere çevrilir. (Ruffle derlenemezse
  bile kaynak referanstır.)
- **Oyun:** Lume ve PapasPizzeria senaryoları; PC resimleri; sonra Azahar.
- **Regresyon:** `python tools/as2c/tests/run_tests.py` ve `python tools/all_games.py check`
  her değişiklikten sonra değişmeden geçmeli.

---

## 6. Riskler ve açık sorular

- **AS2 API'si geniş:** iki oyunun kullandığı alt küme önce çıkarılmalı (F1'den sonra mümkün).
- **Gömülü SWF / loadMovie:** oyun kendi SWF'lerini yüklüyorsa çeviri mi yorum mu
  gerektiği netleşmeli.
- **Zaman çizelgesi semantiği:** kare script'leri, clip olayları, `gotoAndPlay` sonrası davranış
  ince ayrıntı; Ruffle kaynağı ve oyunlarla doğrulanmalı.
- **Performans:** AVM1 yorumlayıcısı 3DS'te yeterli olmayabilir; ölçüm sonrası B2 kararı.
- **Bakım:** İnce adaptör yaklaşımı bu yükü azaltmak için seçildi (tek runtime, çift API yüzeyi;
  gerekçe: bakım kolaylığı). Kalan yük AVM1 semantiği ile geniş AS2 API yüzeyidir; iki test dünyası
  ayrı kalır.
- **Doğruluk kaynağı:** Flash Player yok; Ruffle en iyi referans, ama birebir değil.
- **Kullanıcı kararı:** B1 mi B2 mi başlanacağı ve AS2'ye ne kadar öncelik verileceği.

---

## 7. İlk yapılacaklar (bu plandan sonra)

1. `tools/avm1/swf.py` + `bytecode.py`: disassembler (F1).
2. Oyunların kullandığı API adlarını Push string'lerinden çıkar (F1 çıktısı).
3. B1/B2 kararını kullanıcıya sun; B1 ile F2'ye başla.
4. `assemble.py` ile ilk AVM1 birim testi.

---

## 8. Öncelik

Analizin dediği gibi P3/P4: AS3 hattı ana iş; AS2 yalnız gerçek bir AS2 oyunu istendiğinde.
Bu plan, o karar verildiğinde işin nasıl yürüyeceğini tanımlar.
