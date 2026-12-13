# Performans bulguları — açık olanlar

> İlk tarama 24 Kasım 2026 (Azahar runtime.log'ları ve kaynak). Düzeltilen bulgular (PF-03, PF-06, PF-07,
> PF-08, PF-13, PF-15, PF-16, PF-22, PF-24, PF-25), elenenler (PF-04, PF-17, PF-18, PF-20) ve native
> port bulgusu (PF-23) 27 Kasım'da silindi; kayıtları [eski kopyada](../../flixel-3ds/audit/PERFORMANCE_FINDINGS.md).
> Satır numaraları ilk taramanın tarihine aittir. [Açık işler listesi](OPEN_WORK.md).
> 8 Aralık 2026: PF-19 (kayıt yazımı) kapandı ve buradan çıkarıldı; ayrıntısı git geçmişinde ve OPEN_WORK.md'de.

## 13 Aralık 2026 güncel durum özeti

- **Eski `flixel/*.c` referansları kalktı:** `flixel/` dizini artık depoda yok; Flixel sınıfları `as2c` çıktısı olarak derleniyor.
- **Güncel doğrulanan açık maddeler:**
  - `PF-12`: **KAPANDI / İYİLEŞTİRİLDİ** (`platform/flash/main_3ds.c:1029` `Gpu_wantCollect` kontrolüne `emptyRun` kontrolü eklendi: önceki zorlamalı GC `< 64 KB` boşaltıp `< 256 KB` tahsis edilmişse yedekleme aralığı uzatılıp gereksiz artımlı GC tetiklemesi atlanıyor).
  - `PF-14`: **KAPANDI / İYİLEŞTİRİLDİ** (`platform/flash/main_3ds.c:1240` `as3_gc_memory_text` ve doku/ses tanı dökümü normal oyunda 3600 kareye (~60 s) seyreltildi; `autotest || Gpu3ds_profiling` koşumlarında 600 kare korundu).
  - `PF-05` / `PF-21`: **AÇIK** (iş yükü ve profil tabanlı genel motor/çevirici fırsatları).
  - `PF-09`: **BÜYÜK ÖLÇÜDE KAPANDI** (`SPLIT_BUDGET` hedef gruplama mevcut; yalnızca profilde görünürse ek target gruplama).
  - GC & bellek (**FAZ 3 DOĞRULANDI 2026-12-13**): `AS3_GC_OBJ` + `As3GcRef` kesin referans taraması (`as3/as3.h`, `as3/as3gc.c:scan_obj`, `tools/as2c/emit_classes.py`) ve kısa ömürlü dizgi/`Point`/`Rectangle` bloklarının nursery tahsisi (`as3_alloc_atomic_young`) uygulandı. Doğrulama: `1258/1258` motor testi, `SM63` PC `677.15 -> 534.92 ms` (`59722 -> 50008 KB live`), SM63 Azahar `old atomic` `7.0 -> 4.6 KB/frame` (`-34%`), `kingdom` Azahar `60.1 FPS` (`game avg 8.9 ms`, `old atomic 0.2 KB/frame`), `snailiad` `check` + `build` temiz.
  - AVM1: B2 bütün-gövde AOT + Faz 2 (alt ağaç atlama, `.mask` önbelleği, dinamik `Graphics` poligon `hitTestPoint`, ses/ADPCM `.dsp`, skew/blend/`clipDepth`) tamamlandı.

### Denendi / işe yaramadı / geri alındı / elendi (tekrarlama)

- **`SwfClip` koşum boyu ve bekleme süresi (`docs/PORTING_GUIDE.md:967-969`):** 4'lük koşumlar (daha çok GPU komutu), 16'lık koşumlar (tek tuğla için tüm koşumun yeniden pişirilmesi) ve daha uzun/katlanan bekleme (10+ kare; tarama maliyeti pişirmeden fazla) **denendi ve daha kötü çıktı** — 8'lik koşum + 4 kare bekleme korunmalı.
- **SM63 sabit yüksek-ayrıntı / aşırı büyük sayfa bütçesi (`Codex/outputs/SM63.md:34-35`, koşum 19–20):** Sabit sayfa sayısı ve aşırı büyük çözülmüş alan bütçesi FPS'i `2.89–2.90`'a düşürdü, kırpılmış okuma ve zemin kaybına yol açtı — kırpılmış sayfalar + 12 MiB bütçe + bağımsız maskeler seçildi.
- **Kingdom su yansıması ilk-satır örneklemesi (`Codex/outputs/FlashPorter.md:57`):** Denendi ve **reddedildi** (RGB MAE `0.2581`'e yükseldi); yerine orta satır örneklemesi seçildi.
- **Kingdom GPU VRAM tahsis deneyi (`Codex/outputs/FlashPorter.md:61`):** Bir GPU surface'ini tekrar tekrar CPU çizimine düşüren VRAM tahsis deneyi **reddedildi**; yerine VRAM bank sınırını aşmayan tahsis kullanıldı.
- **Kingdom `-O3 -flto=4 -fno-math-errno` (`Codex/outputs/FlashPorter.md:115`):** Yalnızca yerel Kingdom denemesi olarak kaldı; diğer oyunlarda doğrulanmadan varsayılan bayraklara alınmadı.
- **Nursery ile heap parçalanmasını çözme (`docs/PORTING_GUIDE.md:760-761`):** Nursery blok taşımadığı için parçalanmayı **çözmüyor**; parçalanma iki uçlu heap (`as3_gc_heap_region`) ve sayfalı büyük `ByteArray` (`reserve_pages`) ile çözüldü.
- **Linear heap'i 16 MB altına düşürme (`docs/AS2C_GENERAL_PLAN.md:870`):** Snailiad menüsünde yetersiz kaldı, geri alındı (sonrasında 24 MB: `docs/PORTING_GUIDE.md:841`).
- **`C3D_FrameBegin`'i güncelleme öncesine alma (`docs/AS2C_GENERAL_PLAN.md:1229-1230`):** Yapılamadı — güncelleme sırasında GC finalizer'ları GPU render target'larını serbest bırakıyor, `citro3d` buna kare içinde izin vermiyor.
- **Yan görünüm tek-görüntü derinlik haritaları (`docs/PORTING_GUIDE.md:590`):** 12 oyunda (2026-12-04) denendi, yan görünümde işe yaramadı.
- **`citro3d` hedef değişimi veri önbelleği bayrakları (`audit/OPEN_WORK.md`, `docs/PORTING_GUIDE.md:800-801`):** `citro3d` kaynağı olmadan doğrulanamadığı için dokunulmadı; konsolda hedef değişimi sorunu çıkarsa `PORT_CFLAGS=-DPORT_SPLIT_TARGETS`.
- **Daha önce elenen eski bulgular (`PERFORMANCE_FINDINGS.md:3-5`):** `PF-04` (`end_frame` wait=0), `PF-17` (native `SYNCDRAW` ~1 ms), `PF-18` (texture upload tek başına darboğaz değil), `PF-20` (ses/NDSP & `Gpu3ds_prepare` darboğaz değil).

## 1. Log alanlarını doğru okumak

`platform/flash/main_3ds.c` istatistikleri 60 **oyun** frame'inde bir yazar (`STAT_FRAMES`, satır 35; blok 567–607). Pencere 1 saniye değildir; 27 fps'te ~2.2 s'dir.

| Alan | Anlamı | Kod |
|---|---|---|
| `flash fps` | Penceredeki Flash frame / duvar süresi | 569–571 |
| `screen fps` | Penceredeki **döngü** / duvar süresi (oyun çalışmasa da sunum yapılır) | 456, 569–571 |
| `game avg / max` | `Flash_input` + `Flash_frame` (`t1-t0`); GPU yolunda safe point/pack/record `t0` öncesi olduğu için **hariç**; CPU yolunda safe point `t1` öncesi olduğu için dahil | 488-534, 562-565 |
| `render+upload` | Yalnız CPU render yolu; GPU yolunda 0 | 553–563 |
| `gpu play` | `prepare + FrameBegin beklemesi + Gpu3ds_render + present + end_frame` | 610–632 |
| `wait` | `C3D_FrameBegin` beklemesi + `end_frame` vblank beklemesi | 613–632, 316–325 |
| `render` | `Gpu3ds_render`: komut kaydı, upload, target switch, restart | 618–620 |
| `present` | `Gpu3ds_present` + `C3D_FrameEnd` (vblank hariç) | 623–631 |
| `queue restarts` | 60 frame'de `restart_queue` sayısı | 577, `gpu.c:685–691` |
| `target switches` | Frame başına render target değişimi | 578, `gpu.c:693–700` |
| `commands` | Son oyun frame'inin komut sayısı; pencere ortalaması değil | 572, `Gpu_list.count` |
| `gc runs / last` | Toplam koleksiyon ve son koleksiyonun en uzun pause'u | 573 |

### 1.1 `gpu play` neden "GPU" değil?

`playSum` her **döngüde** toplanır (610–632), ama 571–576'da `STAT_FRAMES`'e bölünür. Ekran 60, oyun 30 ise iki döngü aynı Flash frame'ine düşer; değer ~2 katına çıkar. `playPart[1] += vsync` (632) vblank beklemesini de "wait" içine katar. Fearless örneği:

```
frames 60  flash fps 30.0 (of 30)  screen fps 60.9  game avg 1.6 ... gpu play avg 31.7
   gpu play ms/screen frame: prepare 0.0 wait 29.4 render 1.4 present 0.8 ...
frames 720 flash fps 30.2 (of 30)  screen fps 58.8  game avg 4.0 ... gpu play avg 27.8
   gpu play ms/screen frame: prepare 0.0 wait 22.7 render 4.3 present 0.8 ...
```

60.9/30.0 ≈ 2.03 döngü/Flash frame; 31.7 / 2.03 ≈ **15.6 ms/döngü**, yani 60 Hz vblank. Bu bir GPU maliyeti değil, 30 fps oyunun 60 Hz'de aynı sahneyi sunmasıdır.

---

## 2. Bulgular

### PF-01 — Autotest modu `stage.frameRate`'i uygulamıyor; logdaki `flash fps` oyun hızı değil

**Durum:** CONFIRMED — ölçüm tuzağı · **Önem:** Yüksek (yorum)

**8 Aralık 2026:** hâlâ geçerli: autotest'te her ekran döngüsü bir Flash karesi çalıştırır (`Script_realtime` yoksa) ve istatistik penceresi 60 karedir; normal oyunda 600. Bu yüzden autotest FPS'i hedef FPS ile kıyaslanmaz (PORTING_GUIDE §5).

**Kod:**
- `platform/flash/main_3ds.c:369` — `autotest = Script_load("autotest.txt") >= 0`.
- `platform/flash/main_3ds.c:461-463` — `if (autotest && !Script_realtime) run = !frozen;` → her ekran döngüsünde bir Flash frame.
- `platform/flash/main_3ds.c:471-485` — `clockMs += period` (scripted modda); `As3_fixedClockMs = clockMs`.
- `platform/common/script.c:90-91` — `realtime 1` ile gerçek zaman modu.

**Log kanıtı:**

```
snailiad-tr:  frames 300  flash fps 59.8 (of 120)  screen fps 59.8  game avg 1.1 ms ...
blockscometh-tr: frames 60 flash fps 59.3 (of 30)   screen fps 59.3  game avg 0.9 ms ...
canabalt-tr:  frames 60  flash fps 60.3 (of 90)   screen fps 60.3  game avg 1.9 ms ...
mode-tr:      frames 300  flash fps 60.1 (of 50)  screen fps 60.1  game avg 4.9 ms ...
fearless-tr (autotest=0): frames 60 flash fps 30.0 (of 30) screen fps 60.9 ...
```

Aynı oyunun `stage.frameRate`'i oyun sırasında değişebilir (Snailiad 24 → 120). Autotest bunu yok sayar.

**Etki:** Autotest loglarındaki FPS, hedef FPS ile kıyaslanamaz. 24 fps hedefli bir oyun 60 döngüde ~1.9× oyun zamanı, 90 fps hedefli bir oyun ~0.66× oyun zamanı yaşayabilir. "of 24 ama 59.8" bir performans hatası değildir; test koşumunun hızlandırılmış/sıkıştırılmış zamanıdır.

**Test/Öneri:**
- Aynı sahneyi `autotest.txt` içinde `realtime 1` ile ve autotest olmadan çalıştır; `flash fps` ve `game avg` farkını kaydet.
- Raporlarda autotest satırlarını ayrı işaretle; hedef FPS analizinde kullanma.

---

### PF-02 — `screen fps` ile `flash fps` farkı tasarımdır; 60/30 normaldir

**Durum:** CONFIRMED — tasarım · **Önem:** Orta (yorum)

**Kod:**
- `main_3ds.c:458-469` — `period = 1000/stage.frameRate`; `due += elapsed`; `run = due >= period-1`.
- `main_3ds.c:553-558` — yalnız `run` ise yeni GPU listesi kaydedilir.
- `main_3ds.c:610-632` — her döngüde `Gpu3ds_present`, gerekirse önceki sahne tekrar sunulur.

**Log kanıtı:** Fearless: `flash 30.0 / screen 60.9`, `flash 30.2 / screen 58.8`; game 1.6–4.0 ms. Kingdom: `flash = screen` çünkü iş yükü period'u aşıyor.

**Etki:** `screen fps` 60, oyun 30 iken hata değildir. Tersine, ağır oyunda `screen fps` de düşer; çünkü sunum döngüsü oyun frame'ine bağlıdır.

**Test/Öneri:** FPS hedefi için `flash fps` (veya normal modda oyun frame süresi) kullan; `screen fps`'i "sunum akıcılığı" olarak oku.

---

### PF-05 — Birkaç oyunda CPU + GPU işi frame bütçesini aşıyor

**Durum:** CONFIRMED — iş yükü · **Önem:** Yüksek

**Kod:**
- Oyun CPU: `main_3ds.c:514-534` (`t0` → `t1`).
- GPU: `main_3ds.c:610-632` (`p0` → `p4`).
- Bütçe: `period = 1000/Flash_frameRate()` (458).

**Log kanıtı (steady pencereler):**

| Oyun | Hedef | game avg | gpu play (wait≈0) | Toplam | Gerçek | Örnek |
|---|---:|---:|---:|---:|---:|---|
| Pathfinding | 50 | 13.1 | 7.0 | 20.1 | 49.5 | frames 180 |
| CollisionsDemo | 60 | 10.6 | 6.1 | 16.7 | 56.7 | frames 300 |
| Kingdom | 60 | 23.4 | 10.4 | 33.8 | 27.1 | frames 720 |

`gpu play` bu oyunlarda wait≈0 olduğu için gerçek render+present sayılabilir. Pathfinding hedefe çok yakın (20.1 vs 20.0); CollisionsDemo sınırda; Kingdom belirgin şekilde bütçe üstü. ParticlesDemo (5.8+11.0=16.8, 59.8) ve FlxCollisions (6.3+10.2=16.5, 59.5) da bütçe sınırında ama hedefi tutuyor.

**Mode ayrı:** frames 180'de 16.6+18.3=34.9 ms → 28.4 fps; ama frames 300'de game 4.9, gpu 11.7, komut 51, **60.1 fps**. Düşük pencereler erken/geçiş yükü (copy 13.4/11.5 ms); son pencere muhtemelen menü/boş sahne. PC trace (`out/scan/pc/mode_play/trace.csv`): frame 34 hâlâ **MenuState, active 658, visible 653**; PlayState frame 200'de active 18→84. Yani erken düşüş menü geçişi; oyun içi kalıcılık normal modda doğrulanmalı. Bu yüzden "kalıcı 30 fps cap" listesine alınmadı.

**PC trace doğrulaması:** `out/scan/pc/mode_play/trace.csv` — MenuState'te 658 active / 653 visible → game 16–21 ms; PlayState'te 84 active → 4.9 ms. `kingdomgen_play` — 127–129 active / 27–31 visible → game ~23 ms. Yani CPU maliyeti aktif/visible obje ve çizim sayısıyla ölçekleniyor; bu bir pacing hatası değil, içerik yoğunluğu.

**Etki:** FPS, işin doğal sonucu; pacing "düzeltmesi" FPS'i artırmaz. 60 hedefli Kingdom 33.8 ms ile ~29 fps.

**Test/Öneri:**
- Kingdom için hedefi 30 fps'e çek (period 33.3 ms) → mevcut iş yüküyle stabil ~30 fps ve doğru oyun hızı.
- Mode için önce normal modda oyun içi pencereleri ölç; düşüş kalıcıysa surface/komut azalt.
- Pathfinding/Collisions için küçük optimizasyon veya 50/60 hedefini bütçeye göre ayarla.
- `p50/p95/p99` frame süresi ölç; ortalama tek başına yeterli değil.

---

### PF-09 — GPU render target switch/queue restart yükü (Kingdom)

**Durum:** CONFIRMED — ikincil · **Önem:** Yüksek

**8 Aralık 2026:** büyük kısmı düzeltildi (3 Aralık): her hedef değişimi komut listesini bitirmiyor; `begin()` yalnız hedefi değiştirir, `restart_queue` komut/vertex tamponu dolmak üzereyken çalışır (`gpu.c` SPLIT_BUDGET). Hedef değişimi sayısı `target switches` olarak hâlâ loglanıyor.

**Kod:**
- `platform/3ds/gpu.c:666-700` — `SPLIT_BUDGET 24`, `SPLIT_LEFT 20`; `restart_queue`: `C3D_FrameEnd(GX_CMDLIST_FLUSH)` + `C3D_FrameBegin(0)`; `begin`: `C2D_Flush`, `C3D_FrameSplit`, `C2D_SceneBegin`.
- `platform/3ds/gpu.c:1344-1375` — `Gpu3ds_render`; 1372-1373 `splits > SPLIT_LEFT` ise restart.

**Log kanıtı — Kingdom:**

| Pencere | target/frame | restart/60 | render | fps |
|---|---:|---:|---:|---:|
| 120 | 21.4 | 42 | 9.2 | 19.7 (load) |
| 180 | 27.1 | 60 | 9.5 | 31.8 |
| 420 | 36.3 | 60 | 11.3 | 26.5 |
| 480 | 46.8 | 84 | 12.9 | 22.0 |
| 720 | 28.6 | 59 | 10.6 | 28.1 |
| 1020 | 19.8 | 3 | 7.4 | 29.9 |
| 1080 | 21.4 | 0 | 8.2 | 25.5 |
| 1140 | 21.2 | 0 | 7.4 | 27.4 |

Restart 0 olan pencerelerde render 7.4–8.2 ms; 42–84 restart olanlarda 9.2–12.9 ms. Fark ~2–5 ms; target switch'lerin kendisi (C2D_Flush + FrameSplit + SceneBegin) ve restart sync'i.

**Etki:** Kingdom'ın 60 fps hedefi zaten CPU yüküyle imkânsız; target switch yükü 27 fps'i 22 fps'e düşürüyor.

**Test/Öneri:**
- Aynı target'a giden komutları grupla (surface başına topla), sonra tek seferde oynat; `Gpu_list` sıralamasını target'a göre optimize et.
- Surface sayısını azalt (PF-06); gereksiz ara surface'leri kaldır.
- `SPLIT_BUDGET`'i büyütmek GX kuyruğu taşması riski; önce gruplama.
- `target switches` ve `restart` sayılarını frame bazında logla.

---

### PF-10 — Yükleme/state oluşturma spike'ları tek seferlik; steady-state değil

**Durum:** CONFIRMED — yükleme · **Önem:** Orta

**Kod:**
- `flixel/FlxG.c:402-421` — `FlxGame_switchState`: `destroy` + `create` aynı frame içinde.
- `platform/3ds/main.c:422-449` — native `Port_frame` her döngüde.
- `main_3ds.c:514-534` — `create` `t0..t1` içinde.

**Log kanıtı (max değerleri):**
- `fearless` native: frames 300 `fps 32.2 max 3825 ms state EscapeState`; sonra 58.8.
- `anodyne` native: frames 300 `fps 40.7 max 2155`; sonra 59.8; frames 900 state IntroScene `max 58`; frames 1500 `max 352` (yine IntroScene; muhtemelen asset/geçiş).
- `robotwantskitty` native: frames 900 `fps 49.4 max 730 state PlayState`; sonra 55.7–56.8.
- `kingdomgen-tr`: frames 120 `max 860`; sonra 22–31.
- `mode-tr`: startup 1529 ms (log 665, sound 182, first-frame 387); frames 60 `max 267`; frames 240 `max 465`; frames 300 `60.1 fps / game 4.9 / commands 51` — erken pencereler ağır, son pencere muhtemelen menü/geçiş.
- `splitscreen-tr`: frames 240 `max 387`.
- `levelup` native: `first-frame 2244`; `blockscometh` `547`; `snailiad` `498`; `flxteroids` `439`.
- `canabalt-tr` frames 240 (ilk pencere değil): `max 283`, game 11.7 ms, commands **5 → 544**, `copy 5.0`; sonra 58.9. Bu bir state/level geçişi.
- `fearless-tr` frames 300 (ilk pencere değil): `max 658`, game 18.6 ms, upload 186 KB, `copy 7.6`; sonra 29.2–30.2. Bu da oyun içi bir yükleme/geçiş.
- `blockscometh-tr` frames 180/240 (ilk pencere değil): yeni `320x480` GPU bitmap'i, `max 265/159`, game 7.9/11.8, upload 36/63 KB, fps **44.2/43.4**; frames 300'de 58.5. İki pencerelik düşüş, yükleme/promotion kaynaklı; kalıcı değil.

**Etki:** İlk pencere veya bir state/level geçişi FPS'i düşük gösterir; steady-state değildir. Kullanıcı "oyun açılırken takılıyor" derse bu normaldir; "oyun sırasında periyodik takılıyor" derse PF-07/PF-06'ya bak. Canabalt/Fearless örnekleri, yüklemenin yalnız ilk karede değil, oyun ortasında da olabileceğini gösterir.

**Test/Öneri:** Yükleme ekranı/asenkron asset; `create` işini frame'lere böl; ilk pencereyi raporlamada ayır (`warm-up`).

---

### PF-11 — Düşük FPS, FlxGame accumulator'ı yüzünden oyunu yavaşlatıyor (slow motion)

**Durum:** CONFIRMED — davranış · **Önem:** Yüksek (algı)

**Kod:**
- `flixel/FlxG.c:359-369` — `_step = AS3_UINT(1000/GameFramerate)`, `_maxAccumulation = AS3_UINT(2000/FlashFramerate - 1)`.
- `flixel/FlxG.c:388-400` — `accumulator += elapsed; clamp; while >= step: step`.
- `vendor/engine/adapters/flash/numeric.h:7-13` — `AS3_UINT` truncates.
- `main_3ds.c:451-488` — normal modda `clockMs += elapsed` (gerçek), `As3_fixedClockMs = clockMs`.

**Matematik:** Kingdom GameFramerate=60 → `_step=16`, FlashFramerate=60 → `_maxAccumulation=32`. 27 fps'te elapsed ≈ 37 ms → clamp 32 → **2 step/frame** = 32 ms oyun zamanı / 37 ms gerçek ≈ **%86 hız**. 20 fps'te 2 step / 50 ms = **%64**. 100 ms üstü stall'da `elapsed` 100'e clamp edilir (454-455), sonra accumulator 32'ye clamp; kalan süre kaybolur.

**Log kanıtı:** Kingdom 22.0–31.8 fps aralığında (game 19.7–35.0 ms); 60 fps hedefi için 33.8 ms iş → ~29.6 fps, gerçek 27.1. Bu aralıkta `_step=16`, `_maxAccumulation=32` olduğundan frame başına 2 step çalışır; oyun zamanı duvar zamanının ~%86'sıdır. 20 fps'te bu oran ~%64'e düşer.

**Etki:** FPS düşünce oyun sadece "takılmıyor", yavaşlıyor; timer/animation/hareket hızı değişir. Bu, "FPS sabit değil" hissinin önemli bir parçası.

**Test/Öneri:**
- 60 fps karşılanamıyorsa oyunu 30 fps'e sabitle (Kingdom); 30 fps'te step 33 ms, accumulator 65 ms → gerçek zaman daha iyi korunur. Mode için önce normal modda kalıcılığı doğrula.
- Alternatif: `_maxAccumulation`'ı hedefe göre ayarla; ancak spiral-of-death riski.
- `getTimer`/oyun zamanı ile duvar zamanını karşılaştıran bir metrik logla.

---

### PF-12 — VRAM baskısı `Gpu_wantCollect` ile ek GC tetikliyor; faydasız tekrarlar olabilir

**Durum:** CONFIRMED — zincir · **Önem:** Orta-Yüksek

**8 Aralık 2026:** hâlâ açık: `Gpu_wantCollect` ve en fazla 2 s'de bir GC isteği duruyor (`flash/gpu.c`, `platform/3ds/gpu.c`, `main_3ds.c`).

**Kod:**
- `main_3ds.c:493-506` — `Gpu_wantCollect` ise en fazla 2 s'de bir `as3_gc_request`; tekrarında bekleme 60 s'ye kadar ikiye katlanır.
- `platform/3ds/gpu.c:642` — VRAM/linear fail → `Gpu_wantCollect = true`.
- `platform/3ds/gpu.c:1192` — surface fail → `Gpu_wantCollect = true`.
- `as3/as3gc.c:1878-1884` — `as3_gc_request` incremental başlatır.
- `flash/gpu.c:538-551` — surface kaybı → `Gpu_wantCollect`.

**Log kanıtı:** Split Screen GC #1 frame 77 (`pause 49 ms`, 3.5 MB freed), #2 frame 201 (`21 ms`, 39.6 MB freed); Kingdom koleksiyonları VRAM notlarının yakınında. VRAM notları (PF-06) tam da bu zinciri tetikler.

**Etki:** Surface yapılamadığında tam GC çalışır; canlı bitmap'ler yer tutuyorsa az yer açar, sonra tekrar dener. Bu, PF-07'deki pause'lara ek yük bindirir.

**Test/Öneri:** GC'den önce ölü bitmap/texture'ları hedefli boşalt (finalizer/sweep); `Gpu_wantCollect` tetiğini yalnızca gerçekten boşaltılabilir surface varsa çalıştır; kaç MB kazandığını logla.

---

### PF-14 — 600 frame'de bir tanı raporu tüm heap'i tarıyor

**Durum:** LIKELY — tanı maliyeti · **Önem:** Düşük-Orta

**8 Aralık 2026:** hâlâ açık: her 600 karede `as3_gc_memory_text` ve doku/ses raporları çalışıyor (`main_3ds.c`).

**Kod:**
- `main_3ds.c:586-601` — her 600 frame'de `as3_gc_memory_text`, `Gpu3ds_textureReport`, `Media3ds_report`.
- `as3/as3gc.c:2383-2422` — `as3_gc_memory_text`: `blockCount`, `deadCount`, tablolar üzerinde döngü.
- `main_3ds.c:603` — `fflush(rlog)`.

**Log kanıtı:** Kingdom'da `blockCount` 311k–986k (koleksiyon satırları); 600 frame'de bir tam tarama. Raporun yapıldığı pencereden sonraki `flash fps` düşebilir. Ayrıca `Port_note` → `note` her GPU notunda `fflush(rlog)` yapar (`platform/common/port.c:818-831`; `main_3ds.c:127-130`); VRAM hata/retry serisi (PF-06) 8–64 nota kadar çıkabilir, her biri bir SD flush'ıdır.

**Etki:** Oyun sırasında ~10–20 s'de bir tanı kaynaklı kısa takılma; `flash fps` penceresini bozar. VRAM notları da tek seferlik bir I/O patlaması ekler.

**Test/Öneri:** Ayrıntılı raporu `verbose` flag arkasına al; örnekleyerek (her N saniyede) çalıştır; mümkünse boşta/thread'de yap.

---

### PF-21 — Flixel hot path'leri: tilemap başına `copyPixels`, kamera dolgusu, quadtree

**Durum:** CANDIDATE — profiler gerekli · **Önem:** Orta

**8 Aralık 2026:** aday olarak açık. O günden beri gelen genel optimizasyonlar (isim araması, sayı bölme, kare içi tekrarlar) bazı maliyetleri düşürdü ama bu maddelerin her biri ayrı ölçülmedi.

**Kod:**
- `flixel/FlxTilemap.c:254-302` — `FlxTilemap_drawTilemap`: her tile için `BitmapData_copyPixels` (281-283). 600 tile/frame → 600 çağrı.
- `flixel/FlxG.c:309-322` → `flixel/FlxCamera.c:272-276` — `FlxG_lockCameras` her kamera için `FlxCamera_fill` (`BitmapData_fillRect` + `copyPixels`) çağırır.
- `flixel/FlxG.c:245-258` — `FlxG_overlap` her çağrıda quadtree kurar/yıkar (node'lar pool'lu, `FlxU.c:441-468`).
- `flixel/FlxSprite.c:256-310` — her sprite × kamera; `onScreen` sqrt (603), `gpu_frame` komutu.
- `flixel/FlxText.c:149-195` — `calcFrame` her dirty olduğunda `BitmapData_drawTextField`; her frame değişen skor/yazı varsa CPU text raster maliyeti.

**Log kanıtı:** Doğrudan atıf yok; ancak Kingdom'ın `game avg` 23 ms, `drawing copy` 6 ms + `shape` 3–5 ms. Tilemap/kamera/quaddtree maliyeti bu ikisinin içinde olabilir.

**Etki:** Özellikle CPU'ya düşen surface'lerde tilemap ve kamera dolgusu büyür; GPU yolunda komut sayısını artırır.

**Test/Öneri:** PC sampler (`platform/host/sampler.c`) veya 3DS profiler ile `FlxGame_update`/`draw` altında fonksiyon dağılımı çıkar; tilemap buffer'ı değişmediğinde yeniden çizimi atla (GPU'da `gpu_same_tiles` var, CPU'da yok); kamera fill'i tek komuta indir.
