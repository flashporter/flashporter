# Stage3D, Away3D ve Starling

**Durum: etkin (21 Aralık 2026; kod denetimiyle güncellendi).** Motorda Stage3D çalışıyor (`flash/stage3d_render.c` yazılım çizici + `platform/3ds/stage3d_pica.inc` PICA200 donanım yolu). 28/28 Away3D FP11 örneği Azahar 2126.2 (`-Stereo`) üzerinde `UNMAPPED=0`, `PANIC=0`, `target switches = 5.0/frame` ile çalışıyor; **23/28** demo **59.8–59.9 FPS** VSync kilidinde. Starling projeleri henüz taşınmadı.

> **Önemli kural:** Her motor değişikliği yalnızca `flashporter` içinde ve oyun-bağımsız yapılır. Oyun klasörlerinde `generated/` / `original/` doğrudan düzenlenmez. Gerçek 3DS donanımı henüz test edilmedi.

---

## Kod Denetimi Özeti (21 Aralık 2026; 23 Aralık 2026 durumuyla güncellendi)

**23 Aralık 2026 durumu (kod + Azahar):** Aşama 0 ve 1 tamam (scissor/colorMask/UV-wrap/stencil/BYTES_4, doku formatları,
ETC1/ATF/compressedAlpha, mipmap, dirty-rect, esnek RTT 8..256). Aşama 2 tamam: 37 benzersiz fragment shader TEV planı
veya log'lu yaklaşımla kapsandı (genel TEV zinciri `s3d_detect_tev_chain`, unpremul, depth-fade yaklaşımı,
depth-encode atlaması). Aşama 3-6 büyük ölçüde açık; Aşama 5'in ilk taşı **donanım sis birimi** `GPU_FOG`
(kimlik LUT) olarak kuruldu (aşağıdaki PICA200 uygulama haritası). Aşağıdaki madde listesi 21 Aralık anındaki
açıkları tarihsel olarak gösterir; çoğu "Yapıldı" olarak işaretlidir.
**Doğrulama (23 Aralık 2026):** `T_Stage3D` `PORT_TEST_TIMEOUT=900` ile 8/8 geçti (satır sayısı HEAD'in
`T_Stage3D.expected` dosyasıyla aynı: 42; PC ASan + collector stress + incremental + nursery + marking, 3DS derleme,
braces). `stencil_probe` frame 31 taze Azahar koşusu (standart `azahar_shot.ps1`, izole pencere):
`(223,128,32)`, `(127,128,128)`, `(32,128,223)`, `(255,255,0)`; `PROBLEM`/`PANIC` yok.
Fog dedektörü eklendikten ve uygulama kapatıldıktan sonraki koşu da aynı sonucu verdi:
`T_Stage3D` 8/8, 42 satır (PC ASan + collector stress + incremental + nursery + marking, 3DS derleme, braces).


Aşağıdaki durum doğrudan koda bakılarak çıkarıldı; ölçüm sayıları önceki Azahar koşularından gelir ve her aşamada yeniden kaydedilmelidir.

> Not: Aşağıdaki açık listesi 21 Aralık 2026 denetim anındaki durumu yansıtır; aynı gün Aşama 0 kapsamında kapatılan maddeler aşağıda **Yapıldı** olarak işaretlenmiştir.

**Zaten kurulu olan altyapı:**
- PICA200 yolu (`platform/3ds/stage3d_pica.inc`): AGAL vertex → PICA DVLB derleyici + `S3D_MAX_PROGS=32` önbelleği (`S3D_MAX_CONST=95`; trig için `c93`, flipV/seq/sne için `c94`, stereo/flipV için `c95` rezerve), fragment desen çözümleyici → TEV planı (`S3DFragPlan`) ve **32 girişli hash+byte önbelleği** (`s3dFPlanCache`), kare başına komut kuyruğu (`S3D_MAX_CMDS=256`), RTT havuzu (`S3D_MAX_RTT=8`, sabit `256×256 RGBA8 + DEPTH16`), doku önbelleği (`S3D_MAX_TEX=64`, hep `RGBA8`, 0 mipmap, tek `wrap` bayrağı), vertex/index tampon önbelleği (`S3D_MAX_BUFS=64`).
- Özel hızlı yollar: 6 yüzlü skybox’ı altı `GPU_TEX_2D` çizimine bölme (Azahar `GPU_TEX_CUBE_MAP` +Z hatası için), `projTex` ile düzlemsel yansıma yaklaşımı, `skin` vertex programı, iki dokulu `tex2Screen`/additive birleştirme (`n <= 12`), sabit çarpan/flat renk, `S3D_MAX_RTT` ile Bloom tarzı RTT zinciri.
- PC yazılım referansı (`flash/stage3d_render.c`): AGAL yorumlayıcı + rasterizer; scissor ve `colorMask` burada uygulanıyor, stencil yok.

**Kodla doğrulanan açıklar / riskli noktalar:**
- PICA’da **scissor** (`s3d_hw_draw` parametreleri `(void)`, replay `GPU_SCISSOR_DISABLE`) ve **colorMask** (komutta saklanıyor ama replay’de uygulanmıyor; `C3D_DepthTest` yalnız `depthMask`’a bakıyor) yok.
- **Stencil** API’si `Context3D.as`’ta hiç yok (`setStencilActions` / `setStencilReferenceValue`); `clear` stencil biti ne PC ne PICA clear’da işleniyor; PICA `depthTarget`’ı yok sayıyor.
- **U/V ayrı wrap yok:** PICA ve PC hızlı örnekleme yolları tek `bool wrap` alıyor.
- **Doku formatları/mipmap/upload:** `Texture.as` / `CubeTexture.as` `miplevel != 0`’ı reddediyor; `uploadFromByteArray` ve `uploadCompressedTextureFromByteArray` boş; `format` saklanıyor ama PICA hep `GPU_RGBA8` açıyor. `BGR_PACKED`/`BGRA_PACKED` sabitleri `Context3DTextureFormat.as`’ta yok.
- **`BYTES_4` (denetim anı):** `Context3D.as` bunu `FLOAT_4`e çeviriyordu; Aşama 0’da biçim 5 olarak düzeltildi (aşağıya bakın).
- **Donanım `drawToBitmapData()`:** yalnız CPU `backBuffer` bitmap’ini kopyalıyor; PICA VRAM hedefinden geri okuma yok.
- **Çoklu Stage3D yok:** `Stage.as` tek `Stage3D` örneği oluşturuyor; PICA composite `Stage3D.x/y/visible` değerlerini kullanmıyor, hedef ilk boyutta sabit kalıyor (`512×256` VRAM hedefi, `s3dVpW/H` ilk çağrıda kırpılıyor).
- **Mevcut sezgisel riskler:** `unsampledStreak >= 4` olan RTT’lerde clear/draw kaydı tamamen atlanıyor; `S3D_MAX_CMDS=256` dolunca `s3d_hw_draw` `true` dönüp çizimi sessizce düşürüyor; dokusuz screen-blend sis geçişi ve ikinci additive geçiş için özel atlama kuralları var. Yeni önbellek/geçiş eklemeden önce bunlar doğrulanmalı.
- **Fragment kapsamı:** `s3d_analyze_fsh()` genel bir ifade derleyicisi değil; tek doku seçimi + birkaç iki-doku/cube/projTex/sabit-çarpma deseni tanıyor. Genel TEV ifade ağacı, `C3D_TexEnvScale`, `LRP`/`DP3`/`SUB`/`SAT`, bump/light/fog/shadow/ProcTex/Gas yolları yok.

---

## Temel İlke: AGAL'i PICA200 İşlevleriyle Karşılamak

AGAL bir register/instruction shader modelidir; PICA200 ise vertex ALU'su + sabit işlevli TEV/combiner, doku birimleri, alpha test, fog/light LUT, gölge ve proc-texture donanımıdır. İkisi bire bir aynı değildir. Bu yüzden temel kural:

1. **Önce donanım eşlemesi:** Her AGAL işlemi/niyeti önce PICA200'ün ilgili donanım işlevine bağlanır (vertex: `MOV/ADD/MUL/DP3/DP4/RCP/RSQ/MOVA...` → PICA vertex ALU; fragment: `TEX` → doku birimi, `MUL/ADD/SUB/LRP/DP3/SAT` → TEV/combiner + `C3D_TexEnvScale`/`GPU_DOT3_RGB`/`GPU_MULTIPLY_ADD`, `KIL` → `C3D_AlphaTest`, ışık → `C3D_LightEnv`, sis → `C3D_FogLut`, gölge → `C3D_TexInitShadow`/`GPU_FRAGOPMODE_SHADOW`, özel eğri → `C3D_ProcTex`).
2. **Kodla mevcut durum:** Vertex yolu bu ilkeye büyük ölçüde uyuyor (`s3d_compile_vsh`: AGAL opcode → PICA komutu, `MOVA`/göreli adresleme, `c93/c94/c95` yardımcıları). Fragment yolu ise henüz kısmi: `s3d_analyze_fsh` birkaç deseni TEV'e bağlıyor, kalan yerde sabit renk/atlama sezgileri var. Aşama 2/5'in amacı bu sezgileri mümkün olduğunca gerçek PICA200 işlevleriyle değiştirmektir.
3. **Yazılım/atlama son çare:** Bir AGAL davranışının PICA200'de doğrudan karşılığı yoksa (örn. keyfî piksel döngüsü, HDR float, `renderToTexture` dışı okuma) önce en yakın donanım bileşimi, sonra belgelenmiş yaklaşım, en son CPU/atlama fallback'i kullanılır; her fallback hangi shader/desende devreye girdiğini loglayacak şekilde sınırlandırılır.
4. **Yeni hack yerine eşleme tablosu:** `s3d_replay_target` içindeki “dokusuz additive ise beyazı bastır / sis geçişini atla” gibi kurallar kalıcı çözüm değildir; ilgili AGAL deseni TEV/LightEnv/FogLut/Shadow/ProcTex karşılığına bağlandıkça kaldırılır.

---

## Ölçülen Başlangıç Durumu ve Bütçe Sınırları (Azahar 2126.2 `-Stereo`)

- **5/28 demo 60 FPS altında** (GPU hızlı: `0.5–4.8 ms`, `perelithknightmd2` hariç `15.3 ms`; darboğaz `enterFrame` CPU):
  `away3dadvancedshallowwaterdemo` (50.3), `away3dintermediateonkbaawdanimation` (33), `away3dintermediatepolarbearawdanimation` (27.1), `away3dadvancedmultipasssponzademo` (9.8), `away3dintermediateperelithknightmd2` (4.9).
- **Kritik kaynak uyarıları (`runtime.log`):**
  - `away3dintermediatemonsterheadshading`: `linear 956 KB, lowest 108 KB` (yeni doku/RTT/LUT eklemeden önce rahatlatılmalı).
  - `away3dintermediaterealtimeenvmap`: `lowest 3,976 KB`.
  - `away3dintermediateperelithknightmd2`: `queue restarts 55–60` (multi-pass ek yükü `gpuCmdBuf` ile takip edilmeli).
- **Sert güvenlik kuralları:**
  - Boş doku birimlerine asla `C3D_TexBind(unit, NULL)` çağrılmayacak (libctru/citro3d NULL dereference `UnmappedAccess @ 0x0000000C` üretir).
  - Her aşamada `linear` RAM > 2 MB, `UNMAPPED=0`, `PANIC=0` ve `queue restarts` kontrol altında tutulacak.
  - VRAM, `S3D_MAX_CMDS` veya `gpuCmdBuf` sınırı aşılırsa çökmek yerine kontrollü fallback uygulanacak; mevcut kuyruk taşmasında çizim sessizce düşürüldüğü için bu davranış aşama 0’da netleştirilecek.

## PICA200 Referans Kaynakları

- `devkitPro/citro3d`: `citro3d/lighting.h`, `citro3d/texture.h`, `citro3d/proctex.h`
- `devkitPro/3ds-examples`: `graphics/gpu/fragment_light/` (`C3D_LightEnv` resmi örneği)
- `masterfeizz/picaGL`: sabit işlevli TEV/combiner eşleme kalıpları
- `devkitPro/picasso` ve `neobrain/nihstro`: vertex shader SHBIN formatı
- `azahar-emu/azahar` (`video_core/`): 3DS ve Azahar’daki birebir PICA200 emülasyon davranışı
- `3dbrew`: `GPU/Fragment Lighting`, `GPU/Internal Registers`
- Bir 3DS/PICA200 topluluk teknik referansı (`TECHNICAL_REFERENCE.md`): gölge haritası, yansıma, nokta ışığı, sis ve ProcTex'i aynı sahnede kullanan bir demo üzerinden donanım bulguları. **GPL-3.0**: kodu alınmaz (FlashPorter MIT), yalnız yöntem ve donanım bulguları kullanılır.

### PICA200 topluluk notlarından alınan dersler (22 Aralık 2026)

Bulgular demonun yazarına ait; bizde gerçek konsolda denenmedi.

- **Gerçek konsolda takılma/bozulma nedenleri (Azahar göstermez):**
  - Vertex programının bildirilen her çıkışının dört bileşeni de her yolda tam bir kez yazılmalı. Bizimkiler tarandı; tek eksik (yansıtmalı doku + ikinci doku) kapatıldı.
  - `C3D_TexBind(birim > 0, NULL)` çökertiyor: bizde yok.
  - Kare içinde `GPU_FOG` ↔ `GPU_NO_FOG` geçişi ve `GPUREG_TEXENV_UPDATE_BUFFER` yazımı sonraki çizimi kaybettirebiliyor. Sis eklenirse: sis modu hep açık kalır, "sis yok" = her yerde 1 olan tablo, renk doğrudan `GPUREG_FOG_COLOR`. **Biz `C3D_TexEnvBufUpdate` kullanıyoruz** (`gpu.c`, `stage3d_pica.inc`): konsolda tek karelik kaybolma görülürse ilk şüpheli.
  - `C3D_LightEnvBind` tek başına ortamı kirli saymıyor: iki ışık ortamı varsa bağlamadan önce `C3D_LightEnvBumpMode`; ışıksız çizimden önce `C3D_LightEnvBind(NULL)`.
- **Işık (Aşama 5'in kararı):** topluluk referansı da sahnenin çoğunu köşe rengi + TEV ile, yalnız iki yüzeyi donanım ışığıyla (`normalquat`) çiziyor; yazar donanım ışığını konsoldaki 20–25 fps'nin şüphelisi sayıyor. Bizde de önce köşe başına ışık; `LightEnv` yalnız normal haritası gözle fark ettiren yüzeylere.
- **Gölge:** `HardShadowMapMethod` için 512×512 `GPU_TEX_SHADOW_2D` + `GPU_FRAGOPMODE_SHADOW`; görünürlük tek TEV adımında köşe rengiyle gölge rengi arasında karıştırma. Harita ışık uzayında bir dokunun tam katına oturtulur (titreme olmaz). Az değişen gölge seyrek yenilenebilir (demo bulutlarda 0,25 s).
- **Yansıma / RTT:** 128×256 hedef, bir önceki karenin görüntüsü; `GPU_TEX_PROJECTION` ile bölme donanımda. Aynadaki geometri `GPUREG_FRAGOP_CLIP` düzlemiyle kesilir.

### PICA200 uygulama haritası (23 Aralık 2026)

Kaynak: bir 3DS/PICA200 topluluk teknik referansı (`TECHNICAL_REFERENCE.md`; GPL-3.0, kod alınmaz, yöntem/API kullanılır).
Kurulu devkitPro başlıklarıyla kontrol: `C3D_FogGasMode`, `C3D_FogLutBind`, `FogLut_FromArray`,
`C3D_ProcTexInit/Bind/LutBind/ColorLutBind`, `C3D_LightEnvInit/Bind/BumpMode`, `C3D_TexInitShadow`,
`C3D_TexShadowParams`, `C3D_FragOpMode/Shadow`, `GPU_FRAGOPMODE_SHADOW`, `GPU_TEX_SHADOW_2D`,
`GPU_TEX_PROJECTION`, `GPU_BUMP_AS_BUMP`, `GPU_PT_V`, `C3D_TexFlush`, `C3D_TexInitWithParams`,
`C3D_FrameSplit`, `GX_CMDLIST_FLUSH` mevcut; LUT kurucusu `LightLutDA_Create` adıyla var
(`C3D_LightLutDA_Create` değil), clip register'ı `libctru/registers.h` içinde
`GPUREG_FRAGOP_CLIP` / `GPUREG_FRAGOP_CLIP_DATA0..3`.

**Aşama 5 için doğrudan alınacaklar:**
- **Sis (fog erratum'u):** Kare içinde `GPU_NO_FOG` ↔ `GPU_FOG` geçişi ve aktif render sırasında
  `TEXENV_UPDATE_BUFFER` yazımı gerçek donanımda sonraki çizimlerin kaybolmasına yol açıyor (Azahar
  göstermez). Çözüm: `C3D_FogGasMode(GPU_FOG, GPU_PLAIN_DENSITY, false)` bir kez; "sis yok" =
  128 girişli kimlik LUT (visibility 1, fark 0) ve sisli LUT arasında `C3D_FogLutBind` ile geçiş;
  sis rengi `GPUCMD_AddWrite(GPUREG_FOG_COLOR, rgb)` ile doğrudan (citro3d'yi dirty bırakmadan);
  `C3D_FogColor(...)` yalnız init'te. Bizim dokusuz screen-blend sis atlama hack'imizin yerini bu alır
  (`s3d_replay_target` içindeki kural kaldırılır) ve fog açık kalırken `C3D_TexEnvBufUpdate`
  çağrılarımızın kare içi sıklığı gözden geçirilmeli.
  **Uygulandı (23 Aralık 2026, altyapı):** ilk Stage3D programında `s3d_fog_init()` bir kez
  `C3D_FogGasMode(GPU_FOG, GPU_PLAIN_DENSITY, false)` + `C3D_FogColor(0)` + kimlik LUT'u (`FogLut_FromArray`, her girişte
  görünürlük 1, eğim 0 → `data[0]=0x00FFE000`, en yüksek görünürlük 2047/2048) `C3D_FogLutBind` ile bağlar.
  Azahar `stencil_probe` frame 31 (taze koşu, standart `azahar_shot.ps1`): `(223,128,32)`, `(127,128,128)`,
  `(32,128,223)`, `(255,255,0)`; eski kanonik değerlerden tek fark 2047/2048 kısıtından gelen 1 LSB
  (mavi 224→223). Deney (geçici LUT görünürlük 0 + `C3D_FogColor(0x44332211)`): tüm üst ekran
  `(17,34,51)` → `GPU_FOG_COLOR` ABGR8888, LUT değeri görünürlük (1 = sis yok, 0 = tam sis rengi),
  `mix(fogColor, color, factor)` (Azahar yazılım rasterizer'ı ve GL gölgelendiricisiyle tutarlı).
  Sıradaki adım: asıl sis geçişini algılayıp (renk + min/max mesafe sabitleri) derinlik
  indeksli 128 girişli LUT'u bağlamak ve `s3d_replay_target`'taki atlama kuralını kaldırmak.
  **Ölçülen sis derinlik eşlemesi (23 Aralık 2026, geçici rampa LUT):** LUT girişi
  `difference` (1.1.11, bit 0..12) + `value` (0.0.11, bit 13..23), ikisi de /2047; çıkış
  `mix(fogColor, combiner, factor)`. Frame 31 quad'ı için: z_agal 0 → indeks 0, 0.25 → 18, 0.5 → 36,
  0.75 → 54; yani mevcut kurulumda (`C3D_DepthMap(true,-1,0)`, PICA viewport derinlik varsayılanları,
  `o0.z = -z_agal` epiloğu) **fog_index = 72 * z_agal** (0..72). 128'lik LUT'un 72..127 aralığı boş kalır.
  Perspektif matriste (`m22`, `m23` = mvp z satırı) n = -m23/m22, f = n*m22/(m22-1),
  d = f*n/(f - z*(f-n)) → LUT[i] görünürlüğü `1 - sat((d - minD)/(maxD - minD))` (FogMethod ile aynı).
  **FogMethod gerçeği:** Away3D sisi ayrı bir ekran-blend geçişi değil, materyalin fragment shader'ına
  eklenen `sub fm, fcFog, col; mul fm, fm, sat((v.z - min)*invRange); add col, col, fm` kuyruğudur
  (`away3dintermediaterealtimeenvmap`: 3 materyalde `addMethod(fogMethod)`, ilk 40 karede 4 benzersiz
  fragment shader; hiçbiri atlama kuralındaki dokusuz + 1/3 blend şekline girmiyor). Bu yüzden
  `s3d_replay_target`'taki atlama kuralı FogMethod için değil, başka bir shader için; şimdilik
  kaldırılmadı. Sıradaki adım: (a) shader kuyruğunu algılayıp (fogColor ve min/max sabit
  register'ı)+yeniden yazımını (yukarıdaki formül) doğrulayıp, TEV/lit planından sonra donanım LUT'unu bağlamak;
  (b) `projectionFragment.z`'nin klip z mi / w mi taşıdığını Away3D projeksiyon matrisiyle doğrulamak.
  Geçici `FOGDBG` enstrümanı ve rampa LUT'u temizlendi; `stencil_probe` quad'ı z=0'a döndü.

  **Sis dedektörü ve sabit yakalama (23 Aralık 2026, uygulandı; uygulama kapalı):**
  `s3d_analyze_fsh` içine `s3d_detect_fog` eklendi: `sat ftT.w` + öncesindeki `sub(ftT.w, v.z, fcD.x)` /
  `mul(ftT.w, ftT.w, fcD.y)` ve sonrasındaki `sub(ftU, fcC, ftCol)` / `mul(ftU, ftU, ftT.w)` /
  `add(ftCol, ftCol, ftU)` dizisini bulup `S3DFragPlan.hasFog/fogColorReg/fogDataReg` alanlarını
  doldurur; `s3d_hw_draw` bunları `S3DCmd.fog/fogColor/fogMin/fogInvRange`'a yazar.
  Azahar `away3dintermediaterealtimeenvmap` (ölçüldü): `4e4e4cc7` (967 B, 40 op, lit+kil) ve
  `377715f7` (727 B, 30 op, lit) shader'larında `hasFog=1`, `c=6`, `d=7`; kayıtta
  `col=(0.373,0.369,0.431)=0x5f5e6e`, `min=500`, `inv=0.000667=1/1500` — FogMethod(500,2000,0x5f5e6e)
  sabitleriyle birebir. `97b23d30`/`99f96922` shader'larında `hasFog=0`.
  **Ek bulgular:** (1) envmap'te foglu çizimler backbuffer'a değil RTT slot 5'e gider (ekrana
  kompozitlenir; backbuffer'da yalnız 6 indeksli 2D quad var); (2) küp yüzü matrislerinde `m32=0`
  (w x/y'den gelir), fog indeksi derinlikten çıkarılamaz; (3) `s3d_fog_init`'te bir kez çağrılan
  `C3D_FogGasMode(GPU_FOG,...)` envmap'te etkili olmadı (fog kapalı kaldı); foglu çizimde yeniden
çağrılınca sis gerçekten uygulandı. `ratio=1` zorlanan deneyde tüm üst ekran tam sis rengi
  `(95,94,110)` oldu (pencere görüntüsünde 637.250 piksel değişti) — renk (ABGR8888), LUT yazımı
  ve mod yolunun çalıştığının kanıtı.
  **Neden uygulama kapalı:** gerçek perspektif için önerilen `i = 72*z_agal`, `d = |(m23/(z - m22/m32) - m33)/m32|`
  eşlemesi envmap'te gerçek (500,2000) sabitleriyle de tüm ekranı sis rengine boyadı; yani 72*z_agal
  doğrusu yalnızca probun w=1, z∈[0,0.75] çizimi için ölçüldü, gerçek perspektif derinlik aralığına
  genişletilemedi. Regresyon olmasın diye LUT'u üreten/bağlayan kod (`s3d_fog_build/apply`) kaldırıldı;
  kimlik LUT'u ve dedektör/alanlar duruyor (dormant). Envmap görüntüsü sis öncesi baseline ile aynı
  (pencere örnekleri `(222,187,152)`, `(255,253,250)`, `(203,197,135)`).
  **Sıradaki adım:** envmap'te şeritli LUT deneyi (fog rengi siyah, `LUT[i]=1` yalnız i'nin 8'lik
  bloklarında) ile gerçek perspektif çizimde piksel başına donanım fog indeksini ölçmek
  (hangi z_agal hangi indekse gidiyor, 127'de doyuyor mu); çıkan eğriyi `s3d_fog_build`'e geri koyup
  `s3d_fog_apply`'u yeniden eklemek (foglu çizimden önce `C3D_FogGasMode(GPU_FOG,…)` şart, çünkü
  tek seferlik init yetmedi).
  **Şeritli rampa deneyi (23 Aralık 2026, envmap):** `s3dFogInit` LUT'ı `factor = i/128` rampasıyla
  değiştirildi, her hedefin başında `C3D_FogGasMode(GPU_FOG,…)` çağrıldı; RTT hedefleri (matchRt>=0)
  rampı, ekran hedefi kimlik LUT'unu aldı. Sonuç: üst ekranın tamamı (96.000 piksel) `(0,0,0)`.
  Deney geri alındı; envmap üst ekranı baseline ile birebir aynı (0/96.000 piksel fark).
  **Gerçek perspektif ölçümü (23 Aralık 2026, `stencil_probe` yeni frame 33):** vertex shader
  `mov vt0, va0 ; m44 op, vt0, vc0 ; mov v0, va1`, vc0–vc3 gerçek perspektif matrisi
  (`m22=-1.0169, m23=-50.8475, m32=-1, m33=0`; n=50, f=3000), w≠1; düzleminde d=75/150/600/2000'de
  sabit renkli (255,128,64) dört quad, rampa LUT (fogColor siyah, `factor=i/128`). Ölçülen:
  d=75 (z_agal 0.3389) → indeks 24 (72z=24.4); d=150 (0.6779) → 49 (48.8); d=600 (0.9322) → 67 (67.1);
  d=2000 (0.9915) → 71 (71.4). Yani **`fog_index = 72*z_agal` gerçek `m44` perspektif + w≠1 için de
  doğru**; 127'de doyma yok, z_agal∈[0,1] → indeks 0..72. Bu, envmap'in rampa deneyindeki
  tam-siyah sonucun fog indeksi yasasından değil, envmap'in görünen hedefindeki çizimlerin
  kendi sabitlerinden/akışından kaynaklandığını gösterir (RTT slot 5'e giden foglu çizimlerin
  `c->vconst` satırları kamera matrisi gibi görünüyordu; ayrıştırılmalı).
  **Sıradaki adım:** `s3d_fog_build`'i `i=72*z_agal` (artık doğrulandı) + `d=(w-m33)/m32`,
  `w=m23/(z-m22/m32)` ile geri koyup frame 33'te sabit aralıklı (min=100, inv=1/500) LUT'la
  beklenen görünürlükleri doğrulamak (d=75→1, 150→0.9, 600→0, 2000→0), sonra envmap'te
  RTT slot 5 foglu çizimlerinin gerçek `vconst` satırlarını ölçüp `s3d_fog_apply`'u geri eklemek.
- **Donanımsal gölge haritası:** `C3D_TexInitShadow` (512×512 RGBA8, depth hedefsiz) +
  `C3D_FragOpMode(GPU_FRAGOPMODE_SHADOW)` + `C3D_FragOpShadow(0, 1)` (gölge atan vertex rengi siyah);
  harita `GPU_TEX_SHADOW_2D` + `C3D_TexShadowParams(false, bias)` + border `0xffffffff` + linear/clamp.
  Alıcı TEV: stage0 sabit gölge tonu, stage1 `GPU_TEX_SHADOW_2D` görünürlüğü ile
  aydınlık/gölge arasında INTERPOLATE. Su üstü geçişi: eşit derinlik + `DST_COLOR/ZERO` çarpma.
  Işık uzayında texel-snap (`round(c*MAP/SPAN)`) titremeyi keser; haritayı seyrek güncellemek mümkün.
  Bizim `s3d_detect_lit` gölge-lit yaklaşımı (PCF tap'leri atlanıyor) bu yolla "gerçek" gölge
  üretimine geçebilir; `af0479ec`/`2f3db418` depth-encode geçişleri için ayrı şart değil, engel sınıfı yeter.
- **`C3D_LightEnv` disiplini:** `C3D_LightEnvInit` + çift specular (`specular0=0.88, specular1=0.18` gibi) +
  `LightLut_Phong` ve nokta ışık için `LightLutDA_Create`; **her bağlamadan önce
  `C3D_LightEnvBumpMode(env, GPU_BUMP_AS_BUMP | GPU_BUMP_NOT_USED)`** (sadece `Bind` ortak donanım
  kayıtlarını dirty yapmıyor); ışıksız çizimden önce `C3D_LightEnvBind(NULL)`. Vertex shader
  `RESULT_NORMALQUAT` + `RESULT_VIEW` yazmalı; TEV'de `FRAGMENT_PRIMARY_COLOR` ışık rengi
  `MULTIPLY_ADD` ile eklenir. Her çizimden önce 6 TEV aşamasının tamamı sıfırlanır (stage 5 dahil).
- **ProcTex (birim 3):** `C3D_ProcTexInit(&pt, offset, width)` + noise/RGB-map LUT + 256'lık renk tablosu
  (`C3D_ProcTexLutBind`, `C3D_ProcTexColorLutBind`), doku birimi 3'te dünya koordinatıyla (texcoord1)
  çalışır; çizimden sonra **`C3D_ProcTexBind(0, NULL)`** şart. Koordinatlar pozitif tutulur, 16-tile
  tekrar dikişinden kaçınmak için ofset (16) eklenir. Su/sand detay gürültüsü TEV'de doku çarpımı
  olarak bedava gelir.

**Aşama 3/4 için alınacaklar:**
- **Yansıma RTT'si:** Aynı hedefi okuyup yazmak yasak olduğu için bir önceki karenin RTT'si örneklenir
  (kamera matrisi de önceki kareye ait tutulur); yöntem bizim `projTex` için vertex'te yaptığımız
  w-bölmeyi gereksiz kılar: render target'ın `frameBuf.colorBuf`'u sahte bir dokunun sampler
  parametreleriyle `C3D_Tex` olarak sarmalanır (kopyasız), `GPU_TEX_PROJECTION` + linear + clamp +
  `C3D_TexFlush` ile örneklenir. Ayna görünümü `view * mirrorY` (Y satırı -1), `LookAt` değil;
  alt yarıyı kesmek için `GPUREG_FRAGOP_CLIP_DATA0..3` + `GPUREG_FRAGOP_CLIP` (clip uzayına
  ters-transpoz düzlem) kullanılır. Bizde gerçek cubemap/planar RTT ve stereo göz anahtarlaması
  için temel olur.
- **Doku üretimi/döşeme:** 8×8 tile formülü (`bits[8]={0,1,4,5,16,17,20,21}`,
  `(y/8*W/8+x/8)*64+bits[x&7]+2*bits[y&7]`) ve `spread3`; mip yalnız tüm tile'lar dolunca
  `C3D_TexGenerateMipmap` + `C3D_TexFlush` (bizim `s3d_upload_dirty_rect` mip yolunu doğrular).
- **Görsel teknikler:** nokta ışık gölgesi için CPU'da düzleme izdüşümü + L8 ground-light maskesi
  (`GPU_EQUAL`, `ONE/ONE` toplamalı), vertex'e bake edilmiş AO, yansıma maskesi için RTT alfa=0
  clear + model alfa=1; bunlar Away3D `MultiPassMaterial`/gölge geçişlerinin PICA karşılığı için
  fikir verir.

**Performans / hijyen notları (Aşama 6 adayları):**
- Topluluk referansı `C3D_FrameEnd(GX_CMDLIST_FLUSH)` + yalnız değişen aralık `GSPGPU_FlushDataCache` kullanıyor
  (çünkü `C3D_FrameEnd(0)` tüm linear heap'i flush eder). Bizde bilinçli olarak `C3D_FrameEnd(0)` /
  `C3D_FrameSplit(0)` var (`main_3ds.c`, `gpu.c` yorumlarındaki ölçümler); ölçülmeden değiştirilmemeli,
  ama `GX_CMDLIST_FLUSH` + açık flush'lara geçiş bir Aşama 6 deneyi olarak not edildi.
- `osSetSpeedupEnable(true)` bizde zaten var (`main_3ds.c`). `C3D_TexBind(unit>0, NULL)` yasağına uyuyoruz.
  Vertex shader'da bildirilen her çıkışın her bileşeni her yolda bir kez yazılmalı kuralı bizde
  kontrol edildi (tek eksik yansıtmalı doku + ikinci doku yolunda kapatıldı). Uygulandı (23 Aralık 2026): `s3d_compile_vsh` position epilogue'u artık tüm vektörü önce temp r13'te kurup `o0`'a tek seferde mask 0xF ile yazıyor (eskiden `o0` iki kez yazılıyordu: xyw + -z; 3dbrew ve topluluk notlarındaki 6.1 uyarısı). Azahar `stencil_probe` frame 31 değerleri değişmedi: x=50 `(223,128,32)`, x=200 `(127,128,128)`, x=350 `(31,128,224)`.
  `C3D_TexEnvBufUpdate` kare içi sık çağrılıyor (her dokulu çizim + kare sonu); gerçek donanım
  erratum'u riski nedeniyle yalnız gerektiğinde çağrılacak şekilde sadeleştirme adayı.
- Eski libctru büyük layout heap çökmesi için güçlü `__system_allocateHeaps` override'ı deseni
  (24 MiB heap / 32 MiB linear cap); bizim port şu anki devkitPro ile bu çökümeyi yaşamıyor, gerekmiyor.

> Kullanılacak her citro3d API’si (`C3D_FrameBufTex`, `C3D_FogLut`, `C3D_ProcTex`, `C3D_GasLut`, `C3D_TexInitShadow`, `C3D_LightEnv*` vb.) yatırımdan önce kurulu devkitPro sürümüyle küçük bir derleme testinden geçirilmeli.

## Her Aşamada Doğrulama

1. `python tools/braces.py` → `0 without braces`
2. PC `tools/as2c/tests/run_tests.py` + PC yazılım rasterizer (`flash/stage3d_render.c`) referans karşılaştırması
3. `tools/all_games.py` derleme + Azahar 2126.2 `-Stereo` (`UNMAPPED=0`, `PANIC=0`, FPS, `linear`/`lowest`, `queue restarts`, `target switches`) ve PNG görsel incelemesi; sayılar tarih/komutla kaydedilir
4. Değişen özellik için hedefli test: shader/format/scissor/stencil/RTT senaryosunda PC ↔ PICA piksel diff’i + ilgili demo(lar)da önce/sonra kare yakalama; `check_bridge.py` / smoke testleri
5. Genel motor katmanlarına dokunan aşamalarda (özellikle doku ön-işleme) en az 1 klasik 2D Flixel ve 1 AVM1 (`sm63`) smoke testi

---

## PICA200 Görsel Doğruluk ve 60 FPS Yol Haritası (Kod Durumuna Göre Yeniden Sıralandı)

### Aşama 0 — Görsel Taban Çizgisi, Yakalama ve Düşük Riskli Doğruluk Düzeltmeleri
- Azahar 2126.2 yakalama betiğini düzelt (`tools/azahar/azahar_shot.ps1`): 4 döşemeye sıkışma ve odak kaybında simge yakalama sorununu çöz. **Doğrulandı (21 Aralık 2026): `azahar_shot.ps1` izole APPDATA/SD kopyasıyla (`layout_option=0`, `render_3d=0`) çalıştırıldı; `PrintWindow(2)` 1936×1048 PNG’yi doğru yakaladı (üst/alt ekran deseni, kırmızı/mavi/yeşil renkler). Notepad öne alınıp odak kaybı oluşturulduğunda da yakalama beyaz/simge değil oyun görüntüsünü verdi; config ve autotest yedekleri geri yüklendi.**
- PC ↔ 3DS görsel karşılaştırma (pixel/SSIM diff) aracı ekle; golden reference çıktıları `stage3d_render.c`’den al. Referans yazılım çizici de eksik olduğundan (stencil yok, çoklu bağlam yok, bazı sezgiler var) şüpheli örneklerde gerçek Flash Player / Ruffle veya Away3D kaynak beklentisiyle çapraz kontrol yap. **Mevcut durum (21 Aralık 2026): `tools/pictures/compare_pictures.py` (`gpu`, `azahar`, `report` + `picture_metrics`) zaten piksel farkı/oranı/outlier raporluyor; bu oturumda Azahar ekran görüntüleri bu araçla incelendi. Global luminance SSIM (`ssim`) de `picture_metrics`/rapor çıktısına eklendi; `python -m unittest tools/tests/test_compare_pictures.py` 14 test geçti.**
- PNG’si henüz incelenmemiş 5 demoyu kontrol et: `away3dbasicparticles`, `away3dbasicspritesheetanimation`, `away3dbasictweening3d`, `away3dbasicuvanimation`, `away3dbasicview`. **İncelendi (21 Aralık 2026): beşi de Azahar izole koşusunda PNG’lendi; aşağıdaki inceleme notuna bakın.**
- Bilinen 3 görsel soru işaretinin kök nedenini ayır:
  - `away3dbasicshading`: üstteki kürede siyah-beyaz benekli görünüm
  - `away3dintermediateparticletrails`: ekranı kesen beyaz ızgara/çizgiler
  - `away3dadvancedmultipasssponzademo`: ateş kâseleri arkasındaki beyaz sütun yüzü
  - **İnceleme sonucu (21 Aralık 2026):** 5 demo Azahar izole koşusunda PNG’lendi (`seed 0.5`, `freeze 300`): `away3dbasicparticles` yıldız parçacıkları, `away3dbasicspritesheetanimation` 4/2 sayı sprite’ları, `away3dbasictweening3d` zemin+küp, `away3dbasicuvanimation` 4 UV paneli, `away3dbasicview` zemin doğru görünüyor; runtime hatası yok. Bilinen 3 sorun: `away3dbasicshading` küresinde `s3d_analyze_fsh` çok dokulu aydınlatma shader’ında ilk doğrudan varyıng-UV dokusunu seçiyor (specular/normal haritası diffuse yerine tek doku olarak kullanılıyor) → Aşama 2 çok doku/TEV ifade kapsamı. `away3dintermediateparticletrails` beyaz ızgara/çizgileri parçacık trail quad’larının alfa/doku birleşiminin tek-doku fallback’ine düşmesi → Aşama 2/5. `away3dadvancedmultipasssponzademo` beyaz sütun yüzü `MultiPassMaterial` ikinci ışık geçişi/doku seçimi fallback’i → Aşama 2/5; ayrıca bu demo izole koşuda `frame 222` sonrası stall uyarısı verdi (Aşama 6 CPU/sahne performansı).
- **Doğruluk düzeltmeleri (mevcut kodda net açıklar):**
  - PICA `scissor`: `s3d_hw_draw` parametrelerini komuta taşı, `s3d_replay_target` içinde `C3D_SetScissor` uygula; PC yoluyla aynı sonucu doğrula. **Yapıldı (21 Aralık 2026): scissor normal + skybox + skin kuyruk komutlarına eklendi; replay’de viewport’a kırpılıp `GPU_SCISSOR_NORMAL` ile uygulanıyor, boş scissor çizimi atlıyor, replay sonunda `GPU_SCISSOR_DISABLE` geri konuyor.**
  - PICA `colorMask`: replays’de `C3D_DepthTest`/renk yazma maskesine bağla; depth-only pre-pass ve kanal maskelerini test et. **Yapıldı (21 Aralık 2026): `GPU_WRITEMASK = (colorMask & 0x0F) | (depthMask ? GPU_WRITE_DEPTH : 0)`; away3dbasicshading depth pre-pass Azahar smoke’u geçti.**
  - U/V wrap’i ayır: PICA `C3D_TexSetWrap(U, V)`, PC `agal_sample_near_fast/lin_fast` ve `agal_sample` tek `repeatMode`’u U/V olarak işlesin. **PICA tarafı yapıldı (21 Aralık 2026): `wrapMode` 0–3 saklanıyor, `s3d_wrap_u/v` ile `C3D_TexSetWrap` ayrı U/V alıyor. PC `agal_sample` zaten U/V ayrı; hızlı yol tek `wrap` kullanıyor (yalnız 0/1 modları, doğruluk etkilenmiyor; 2/3 için hızlı yol açık).**
  - Stencil API’si ekle (`Context3D.setStencilActions`, `setStencilReferenceValue`, clear stencil biti) ve hem PC yazılım referansında hem PICA clear/draw/replay’de uygula; PICA’da `depthTarget` ve stencil’ı `s3d_hw_clear`/`s3d_hw_draw` içinde gerçekten kullan. **Yapıldı (21 Aralık 2026): `Context3DStencilAction`, `setStencilActions`, `setStencilReferenceValue`, clear stencil değeri/maskesi, `enableDepthAndStencil` takibi eklendi; PC rasterizer’ında yüz başına compare/op/ref/readMask/writeMask, KIL’da derinlik/stencil yazmama, depth/stencil fail action’ları uygulanıyor. PICA’da D24S8 clear değeri `(stencil<<24)|depth24`, `C3D_StencilTest`/`C3D_StencilOp`, front/back farklıysa iki geçişli çizim, RTT’lerde yalnız stencil kullanılınca DEPTH16→DEPTH24_STENCIL8 yükseltmesi var. PICA donanım sınırı: D24S8’de depth ve stencil birlikte temizlenir (renk-only clear stencil’ı korur). `T_Stage3D` stencil vakaları 8/8 geçti; Azahar `stencil_probe` ile clear 7/EQUAL 7-8, SET 5/EQUAL 5-6 ve depth-fail SET 9 senaryoları ekranda doğrulandı.**
  - `BYTES_4` ve eksik vertex biçimleri, donanım `drawToBitmapData` okuma yolu, `Stage3D` çoklu slot / `x,y,visible` / `configureBackBuffer` davranışları. **Yapıldı (21 Aralık 2026): `BYTES_4` (`Context3D.setVertexBufferAt` biçim 5; PC 4 normalize byte, PICA `GPU_UNSIGNED_BYTE,4`; test 8/8). Stage3D vertex biçimleri yalnız `FLOAT_1..4` ve `BYTES_4` olduğundan `GPU_BYTE`/`GPU_SHORT`/`C3D_FixedAttribSet` için Stage3D API tetikleyicisi yok (değerlendirildi, gerekmiyor). `present()` artık `x,y,visible,slot` taşıyor; PICA kompoziti stage→scene dönüşümünü ve backbuffer dikdörtgenini kullanıyor, `configureBackBuffer` boyutu viewport’u en-boy koruyarak güncelliyor (ör. 640×480 → 320×240 VRAM render, geri 640×480’e ölçekli). Donanım `drawToBitmapData` PICA’da kendi mini GPU karesinde kuyruğu replay edip `C3D_SyncTextureCopy` ile 512×256 VRAM’i okuyor, 8×8 tile’ları çözüp hedef BitmapData’ya yazıyor; Azahar’da desen ekran görüntüsüyle x/y/renk doğrulandı. Çoklu slot (21 Aralık 2026): `Stage.stage3Ds` artık Flash gibi 4 slot; slot 0 donanım hızlandırmalı, slot 1–3 aynı Stage3D API’siyle yazılım rasterizer’ına düşüp CPU backbuffer olarak sıralı kompozit ediliyor (PICA birincil bağlamı etkilemez). `T_Stage3D` 4 slot + ikinci bağlam çizimi testini geçti; Azahar `stencil_probe`’da slot 0 PICA deseni + slot 1 (200×120 sarı, x=0,y=120) yazılım katmanı ekranda doğrulandı.**
  - Riskli sezgileri gözden geçir: `unsampledStreak >= 4` RTT çizim atlama (stale RTT riski), `S3D_MAX_CMDS` dolunca sessiz çizim düşürme (açık fallback veya daha sade plan), dokusuz sis / ikinci additive geçiş atlamaları. **Yapıldı (21 Aralık 2026): `unsampledStreak >= 4` atlaması kaldırıldı; komut kuyruğu 256’lık statik blok + gerektikçe linear heap’ten 256’lık bloklarla 2048 komuta kadar büyüyor, sınır aşılırsa bir kez açık `Port_note` uyarısı veriliyor. Dokusuz screen-blend sis atlaması, ikinci additive geçiş elemesi ve dokusuz additive `fconst=0` yaklaşımı gözden geçirildi: gerçek çözümleri `C3D_FogLut` (Aşama 5) ve genel TEV/LightEnv (Aşama 2/5) olduğundan geçici yaklaşım olarak bilinçli korunuyor; `away3dbasicshading` Azahar smoke’u bu değişikliklerle temiz geçti.**
  - `C3D_BlendingColor` / `C3D_ColorLogicOp` / `C3D_EarlyDepthTest` yalnızca ölçülen kazanç ve blending/alpha-test uyumu doğrulanırsa kullan (körlemesine açma). **Değerlendirildi (21 Aralık 2026): Stage3D `Context3DBlendFactor` sabit renk faktörü sunmuyor (`C3D_BlendingColor` tetikleyicisi yok), logic-op API’si yok (`GPU_LOGICOP_COPY` doğru), `C3D_EarlyDepthTest` sabit referanslı erken derinlik testi olup Flash’ın depth compare semantiğiyle birebir eşleşmiyor; üçü de kapalı bırakıldı.**

### Aşama 1 — Doku Formatı, Mipmap ve Build-Time Ön-İşleme (Önce Ölçüm, Sonra Sıkıştırma)
`monsterheadshading` `lowest 108 KB` sınırında olduğu için yeni RTT/LUT/mipmap eklemeden önce bütçe çıkarılır.
**İlerleme (21 Aralık 2026):** Doku formatları: `Context3DTextureFormat.BGR_PACKED`/`BGRA_PACKED` sabitleri; `Texture`/`CubeTexture.uploadFromByteArray` için C çözücüsü (BGRA, BGR_PACKED 5:6:5, BGRA_PACKED 4:4:4:4, RGBA_HALF_FLOAT); raw ATF (format 0/1) ve block-compressed ATF ETC1 (format 3/12, ETC1 bloğu) çözümü; `TextureBase.format` metadata ile PICA’da gerçek `GPU_RGB565`/`GPU_RGBA4` kullanımı. Azahar `stencil_probe` doğrulaması: `BGRA_PACKED` RGB(200,100,50,255) → (204,102,51) ve alfa 15 → siyah (GPU_RGBA4); `BGR_PACKED` alfa 0 kırmızı kaynak → kırmızı (GPU_RGB565); runtime log’da `PROBLEM/PANIC/CRASH` yok. Mipmap: `uploadFromBitmapData(level>0)` opt-in, `C3D_TexInitMipmap` + `C3D_TexGenerateMipmap`, sampler mip filtresi (`mipnone/mipnearest/miplinear` bit 24..27), linear heap <6 MB’da bütçe nedeniyle atlama ve tek seferlik `Port_note`; 16×16 dama `miplinear` ile Azahar’da düz gri (127,127,127) doğrulandı. Dinamik doku: `Texture.uploadFromBitmapData`/`CubeTexture.uploadFromBitmapData` aynı boyut/transparency’de mevcut BitmapData’yı yeniden kullanıyor; `Stage3DRender.textureUpdate` yalnız değişen pikselleri karşılaştırıp kopyalıyor, dirty rect + `gen` yükseltiyor; PICA `s3d_upload_dirty_rect` yalnız kirlenen 8×8 tile’ları güncelliyor (mip zinciri varsa yeniden üretiliyor). Azahar probe: 16×16 mavi doku → üst-sol 8×8 kırmızıya değişince ekran sol-üst kırmızı, sağ-alt mavi kaldı; log `Stage3D PICA: partial dirty-rect texture upload`. Build-time swizzle: `port.json` `3ds.swizzle_textures` açıkken `port.py assets` her resim için `<ad>.swz` (S3T1, 8×8 tiled morton + aynı dikey çevirme, POW2 ≤512) üretiyor; palet paketlemeyi bu resimler için kapatıyor; PICA `s3d_load_swz` dosyayı doğrudan `C3D_Tex` tahsisine okuyor (CPU swizzle yok). `stencil_probe`’da `swz.png` dört renk bölgesi ve `Stage3D PICA: build-time pre-swizzled texture loaded from romfs` log satırı doğrulandı. ATF fallback: `Texture`/`CubeTexture.uploadCompressedTextureFromByteArray` JPEG-XR+LZMA (2/4), compressedAlpha (5/13) ve compressed cube ATF için bir kez `as3_report` uyarısı veriyor (`Stage3D: ATF compressedAlpha format 5 has no ETC1 alpha plane decoder; texture left unrendered` probe stderr’de doğrulandı). Test/smoke: `T_Stage3D` 8/8 geçti (56 satır; BGRA/half-float/raw ATF/ETC1/dinamik güncelleme/çoklu slot/stencil); `away3dbasicshading` Azahar smoke temiz; Flixel 2D `flxinvaders` güncel motorla gen+build+Azahar (ekran doğru, hata yok); AVM1 `sm63` gen+build+Azahar (yükleme ekranı doğru, hata yok). Build-time mipmap: `.swz` dosyası artık S3T1 başlığındaki `mipLevels` alanı ve level0’dan box-filter ile üretilen 8×8’e kadar tüm mip zinciriyle yazılıyor; PICA `s3d_load_swz(..., wantMip)` mip isteyen RGBA8 dokularda zinciri tek okumada `C3D_Tex`’e alıyor (`build-time pre-swizzled texture + mip chain loaded from romfs`). `stencil_probe` 16×16 dama `miplinear` ile `.swz` mip zincirinden gri (127,127,127) örneklendi. >512 fallback: 1024×1024 gömülü resim için `.swz` üretilmedi (`big.png.swz` yok), PICA CPU swizzle/512 kırpma yoluna düştü ve ekranda doğru yeşil çıktı. Hâlâ açık kalanlar: compressedAlpha/JPEG-XR için gerçek çözücü (şimdilik loglu fallback), ETC2/diğer sıkıştırma, build-time ETC1 üretimi, kirli rect’in mip zinciriyle kısmi güncellenmesi (mip her değişimde yeniden üretiliyor).
- **Build-time → runtime veri yolu:** `tools/port.py`’de şu an `max_texture` dışında `etc1`/`tex3ds`/`swizzle`/`mipmap` hattı yok. `[Embed]` JPG/PNG’lerden önceden sıkıştırılmış/swizzle edilmiş verinin `port.py` → `romfs` → `BitmapData` → `s3d_get_tex2d_lim()` yolunu (CPU’ya kopya açmadan) tasarla.
- **Çalışma zamanı dokuları:** Şu an tüm 2D/cube dokular `GPU_RGBA8`, 0 mipmap, tek `wrap`. Opak dokular için `RGB565` / `ETC1` opt-in dene; **ETC1 ve RGB565 alfa taşımaz** (alfa gereken yerlerde ETC1+alpha veya RGBA8 istisnası). Mipmap + trilinear filtreleme uzak dokularda titremeyi keser ama VRAM’i ~%33 büyütür; bu yüzden global değil doku başına bütçe/opt-in, `C3D_TexSetLodBias()`, `tex->border` ve 512 sabit kırpması yerine VRAM bütçeli boyut seçimi.
- **Dinamik `BitmapData`:** `s3d_get_tex2d_lim` her `gen` değişiminde tüm yüzü yeniden swizzle ediyor; kirli-alan/kısmi yenileme veya hızlı yükleme yolu (`away3dintermediatemouseinteraction` gibi).
- **Format/upload tamamlama:** `BGRA`, `BGR_PACKED`/`BGRA_PACKED`, `COMPRESSED`/`COMPRESSED_ALPHA`, `RGBA_HALF_FLOAT` sabit ve davranışları; `uploadFromByteArray` ve `uploadCompressedTextureFromByteArray` (en azından ATF tanıma/uygun fallback); `TextureBase.format`’in PICA’da gerçekten kullanılması; `miplevel != 0` desteği.
- Statik CubeMap’ler için önceden filtrelenmiş mipmap katmanları (opsiyonel, bütçe sonrası).
- Smoke testi: Away3D + 1 Flixel 2D + `sm63` (AVM1).

### Aşama 2 — Fragment Kapsamı, TEV Planı ve Tek Seferlik Splat Bake
**Envanter (21 Aralık 2026):** `tools/stage3d_frag_inventory.py` eklendi; PC host `FLASHPORTER_STAGE3D_INVENTORY=<dosya>` ile `stage3d_render.c` benzersiz fragment bytecode’larını `F`/`D`/`E` satırları olarak yazıyor (3DS’te derlenmiyor; `D` satırları operandlarla disasm verir). Host koşuları: `away3dbasicshading` (4 benzersiz), `away3dadvancedterraindemo` (7), `away3dintermediatehead` (2), `away3dbasicparticles` (1), `away3dadvancedmultipasssponzademo` (23) → **toplam 37 benzersiz fragment shader**. TEX sayısı dağılımı: 0=3, 1=8, 2=8, 3=7, 4=2, 5=1, 6=4, 7=2, 15+=2; toplam 126 `tex`; opcode dağılımı `mul 360, add 264, mov 172, sub 146, nrm 138, dp3 112, sat 111, pow 43, max 41, slt 36, dp4 25, div 24, frc 9, kil 8, m33 6, sqt/neg 1`. İlk yeni desen: `S3DFragPlan.tex2Mul` — aynı varyıng UV’den iki doku örnekleyip `mul` ile çarpan shader’lar (ör. `tex ft0,v0,fs0; tex ft1,v0,fs1; mul ft0,ft0,ft1; mov oc,ft0`) PICA TEV’de iki aşamalı doku çarpımına eşleniyor. Azahar `stencil_probe`: iki 8×8 doku `(255,128,64)*(128,255,64)` → piksel `(128,128,16)`, log `Stage3D PICA: dual-texture multiply TEV plan`; `T_Stage3D` 8/8 (57 satır, `texture mul2: ok`). İkinci desen: **alpha cutout eşiği** — Away3D’nin `sub ft.w, alpha, fcK.x ; kil ft ; add ft.w, alpha, fcK.x` kalıbında `S3DFragPlan` artık `hasKilConst/kilConstReg/kilConstComp` saklayıp kayıt anında eşik değerini (`kilThreshold`) okuyor, PICA `C3D_AlphaTest(GPU_GREATER, ref)` ile uyguluyor; ayrıca PICA AGAL çözücüsü KIL operandını (opcode + 4 sıfır + source) doğru okuyacak şekilde düzeltildi. Azahar `stencil_probe`: alfa 128/255 doku, `fc0.x=0.6` sol yarı siyah (elendi), `fc0.x=0.4` sağ yarı `(255,128,64)` (geçti), log `Stage3D PICA: alpha cutout threshold from shader constant`; `T_Stage3D` `texture alpha cutout: ok` (58 satır, 8/8). Üçüncü desen: **ışıklı materyal yaklaşımı** — Away3D SuperShader kalıbı (`tex` albedo, `dp3 fcN, normal` + `mul`, `mov acc, fcAmbient` ile toplama, `mul albedo, acc`, `pow` sonrası `mul fcSpec, ...`) 41–83 komutlu ışık shader’ları arasında 8/37 programda birebir çıkıyor (ör. `0984a517` 48 komut, `cbb11893` 41 komut, `4e3fcc45` 65 komut); kalanlar çok ışıklı/çok katmanlı varyantlar. `s3d_detect_lit` ambient/diffuse/specular sabit kayıtlarını çıkarıyor; PICA sabit fonksiyon TEV’de `albedo*(ambient+0.5*diffuse) + 0.1*specular` yaklaşımıyla uygulanıyor (eksik: per-pixel N·L ve specular üstel terimi; `Stage3D PICA: lit shader approximation (albedo * light + spec tint)` log’u bir kez yazılıyor). Azahar `stencil_probe` frame 16: albedo `(255,128,64)`, ambient `0.25`, diffuse `0.5`, specular `0.5` → beklenen `(140,77,45)`, okunan **`(141,77,45)`** (yuvarlama farkı 1), log mevcut; `T_Stage3D` `lit shader: ok` (59 satır, 8/8). Dördüncü desen: **çok-taplı ayrık (separable) blur** — `4042a610` (X ekseni) ve `dc103809` (Y ekseni) 46 komutlu, 15 kez aynı sampler’ı `v0 - fc0.x + k*fc0.y` koordinatlarıyla örnekleyip `add` ile toplayan ve `mul oc, sum, fc0.z` ile ölçekleyen shader’lar. `s3d_detect_blur` bu kalıbı 37 programda yalnız bu ikisinde eşliyor. PICA’da donanım 3 doku birimi kullanılıyor: vertex shader `TEXCOORD0=u`, `TEXCOORD1=u-d`, `TEXCOORD2=u+d` (`d = round(taps*0.354)*step`, `c95.w`) üretiyor; TEV üç tapı `m = scale*taps/3` ile çarpıp `GPU_MULTIPLY_ADD` ile topluyor (ortalama parlaklık korunur, ±5 texel 3-tap yaklaşımı; gerçek 15-tap kutu blur değil; log `Stage3D PICA: multi-tap blur plan (3 TEV taps, taps 15, step 0.0781, weight 0.333)`). Önemli düzeltme: çıktı kayıtları `o0..oN` bitişik olmalı; seyrek `o1/o3/o4/o5` yerleşimi `output_mask` sıkıştırması yüzünden ayrık yolda `TC1/TC2` semantiklerini kaydırıyordu, `TC0W` de `o5` yerine sıradaki kayda alındı (blur `o1=TC0, o2=TC1, o3=TC2, o4=TC0W`; normal yol `TC0W=o2`/`o3`). Azahar `stencil_probe` frame 17: 64×64 doğrusal rampa dokusunda merkez piksel beklenen `(126,126,128)`, okunan **`(126,126,129)`** (mavi 8-bit yuvarlama 1); kenarda `(243,9)` teorik clamp’li 3-tap değeriyle uyumlu; log mevcut, `PROBLEM/PANIC` yok. `T_Stage3D` `multi-tap blur: ok` (60 satır, 8/8). Işık deseni genişletildi: `s3d_detect_lit` artık (a) albedo çarpımını yalnız albedo `tex`’inden sonra arıyor (temp kayıt yeniden kullanımı yanlış eşleşmiyor), (b) nokta ışıklı head materyali gibi `mul temp, temp, fcDiffuse ; ... ; sat temp ; add acc, temp, acc` kalıbında diffuse sabitini geri izleyerek buluyor, (c) `pow` sonrası tam-RGB (`dstMask & 7 == 7`) sabit çarpımını 9 komutluk pencereyle tarayıp üstel sabitini atlıyor. `d4ea0d97` (head, 63 komut) profili artık `ambient=fc9, diffuse=fc7, specular=fc8` ile yakalanıyor. Azahar `stencil_probe` frame 20 (nokta-ışık şekilli shader): albedo `(255,128,64)`, ambient `0.25`, diffuse `(0.8,0.4,0.4)`, specular `(0.5,1,0.5)` → beklenen `(179,83,42)`, okunan **`(179,84,42)`** (1 birim); log mevcut. `away3dintermediatehead` 3DS smoke: artık `lit shader approximation` log’u geliyor (önce yoktu), ekran içeriği 24.727/96.000 dolu, merkez `(160,113,101)`; `PROBLEM/PANIC` yok. Önceki probe kareleri 13–16 tekrar doğrulandı: mul2 `(128,128,16)`, cutout sağ `(255,128,64)`, lit `(141,77,45)`, blur `(126,126,129)`. Çok ışıklı desen: `f3abf839` (83 komut, `kil`’li) ve `8bef710d` (80 komut) üç nokta ışıklı materyaller; `s3d_lit_trace_diff` diffuse toplama zincirini (`mul t, t, fcDiffuse ; add sum, ..., t`) geriye doğru izleyip tüm ışık sabitlerini topluyor: `ambient=fc8`, `diffuse=fc2/fc4/fc6`, `specular=fc3/fc5/fc7` (üç `pow` kolu). `1ba167a0` (59 komut, terrain) tek ışıklı (`ambient=fc8`, `diffuse=fc6`, `specular=fc7`) ve alpha cutout ile birlikte yakalanıyor. Azahar `stencil_probe` frame 21 (3 ışık şekilli shader): albedo `(255,128,64)`, ambient `(0.1,0.1,0.1)`, diffuse `(0.2,0,0)+(0,0.4,0)+(0,0,0.6)`, specular `(0.5,0,0)+(0,0.5,0)+(0,0,0.5)` → beklenen `(64,51,38)`, okunan **`(64,52,39)`** (1 birim); log `Stage3D PICA: multi-light lit plan (3 diffuse, 3 specular)` ve `lit shader approximation`; `PROBLEM/PANIC` yok. Terrain çok katmanlı desen: `a2580dd2` (54 komut, 6 doku) `layer0/mask/layer1/layer2` splat + yönlü ışık; `s3d_detect_terrain` `sub delta, layer, acc ; mul delta, delta, mask.x ; add acc, acc, delta` (ve `mask.y` ikinci katman) zincirini tanıyıp PICA’da 3 doku birimiyle `layer0*(1-mask.r) + layer1*mask.r` iki katmanı TEV aşamalarında birleştiriyor (katman 2/3 düşürülüyor; ışık/spec sabitleri lit planından `ambient=fc5, diffuse=fc3, specular=fc4`), alpha 1’e sabitleniyor. Probe frame 22: layer0 `(200,40,40)`, mask R=64, layer1 `(40,200,40)`, ambient `0.2`, diffuse `0.4`, specular `0.5` → beklenen `(77,45,29)`, okunan **`(77,45,29)`**; log `Stage3D PICA: terrain splat approximation (2 layers + mask + lit)`; `PROBLEM/PANIC` yok. Gerçek `away3dadvancedterraindemo` 3DS smoke (frame 121): aynı log ve `lit shader approximation` mevcut, `PROBLEM/PANIC` yok. Beşinci desen: `c0f892a8` (6 komut, `Filter3DBloomCompositeTask`) — `tex t0 ; tex t1 ; dp3 d.x, t1, fc0 ; sub d.x, fc0.w, d.x ; mul t0, t0, d.x ; add oc, t0, t1` yani `tex0*(fc.w - dot(tex1.rgb, fc.rgb)) + tex1`. PICA TEV’in `GPU_DOT3_RGB`’si OpenGL tarzı `4*(A-0.5)·(B-0.5)` olduğundan düz AGAL dot iki aşamalı hileyle birebir kuruluyor: `Dm = clamp(0.5*sum(B) - dot)` (combiner buffer’a yazılır), `Dp = clamp(dot - 0.5*sum(B))`, `K = fc.w - 0.5*sum(B)` CPU’da hesaplanır; 6 TEV aşaması: Dm, Dp, K-Dp, +Dm, *tex0, +tex1; log `Stage3D PICA: dual-texture DOT3 bloom TEV plan`. Azahar probe frame 23: tex0 `(255,128,64)`, tex1 `(64,128,255)`, fc0 `(0.8,0.5,0.25,1)` → beklenen `(140,166,255)`, okunan **`(140,166,255)`** (tam); `PROBLEM/PANIC` yok. Bu sırada probe’da gerçek bir doku önbelleği hatası bulundu ve düzeltildi: `s3dTexCache` anahtarı yalnız `BitmapData*` + `gen` idi; GC eski bir bitmap’in adresini yeni bitmap’e verince ve yeni bitmap’in `gen`’i 0 olunca eski pikseller yeniden yüklenmeden kullanılıyordu (frame 23’te tex1 eski cutout dokusunu örnekliyordu). `S3DTex.serial` eklendi; adres aynı ama serial farklıysa doku yeniden oluşturuluyor, cube `genSum`’a da serial katıldı. Gölge haritalı lit varyantı: `3185db52`, `bd0a5932`, `434cd6eb`, `a461a312` (7 doku, manuel PCF: `dp4` derinlik çözme + `slt`; `ambient=fc8`, `diffuse=fc6`, `specular=fc7`) ve `4e3fcc45`, `199ade85` (`ambient=fc9`, `diffuse=fc7`, `specular=fc8`) artık `s3d_lit_trace_diff` kendini çarpan diffuse zincirini (`mul r, r, factor`) izleyerek lit planına giriyor; PCF gölge örnekleri ve normal map atlanıyor (yaklaşım; log `Stage3D PICA: shadow-mapped lit approximation (PCF shadow taps skipped)`). Probe frame 24 (3 sahte gölge tap’i + kendini çarpan diffuse + ambient/spec): albedo `(255,128,64)`, ambient `(0.2,0.1,0.05)`, diffuse `(0.6,0.8,0.4)`, specular `(0.5,0.5,0.5)` → beklenen `(140,77,29)`, okunan **`(141,77,29)`** (1 birim); shadow lit log’u mevcut; `PROBLEM/PANIC` yok. Altıncı desen: `3e9d25e5` (8 komut, `Filter3DBrightPassTask`) — `L = sqrt(dot(rgb, rgb)) ; out = rgb * sat((L - fc.x) * fc.y)`. PICA TEV’de sqrt yok; yaklaşım: `GPU_DOT3_RGB(tex, 0.5 + luma/4)` `GPU_TEVSCALE_2` ile `2*max(luma - 0.5, 0)` (luma 0.299/0.587/0.114), sonra `GPU_MODULATE` ile tex0 RGB çarpımı; sabit eşik 0.5, 2x; log `Stage3D PICA: bright-pass approximation (luma threshold 0.5, 2x)`. Probe frame 25: 16×8 doku sol yarı beyaz / sağ yarı 200 gri → sol `(255,255,255)`, sağ **`(115,115,115)`** (teorik 115), log mevcut; `PROBLEM/PANIC` yok. `away3dadvancedterraindemo` 3DS smoke (frame 121) artık BloomFilter3D hattının tamamını logluyor: `terrain splat approximation`, `multi-tap blur plan (… step 0.0651 …)`, `bright-pass approximation`, `dual-texture DOT3 bloom TEV plan`; `PROBLEM/PANIC` yok. `T_Stage3D` (`PORT_TEST_TIMEOUT=900`): **8/8**, 60 satır. Aşama 1 isteğe bağlı: `compressedAlpha` ATF (format 5) artık decode ediliyor — ATF blok tablosundaki ETC1 bloğu renk ETC1 düzlemi + aynı boyutta ETC1 alfa düzlemidir; `s3d_etc1_decode_plane` / `Stage3DRender_textureFromETC1Alpha` renk RGB’sini ve alfa düzleminin gri ortalamasını birleştiriyor, `Texture.uploadCompressedTextureFromByteArray` format 5’i bu yolla yüklüyor (format 2/4/13 hâlâ açık uyarı). Azahar probe frame 26 (4×4 format 5 ATF, iki ETC1 bloğu da `ff 00 00 00 00 00 00 00`): merkez piksel **`(255,2,2)`** (beklenen ~`(255,2,2)`), `compressedAlpha` uyarısı yok; `PROBLEM/PANIC` yok. `T_Stage3D` `texture atf compressedAlpha: ok` testi eklendi (renk + `ft0.wwww` ile ölçülen alfa ~86); `T_Stage3D` (`PORT_TEST_TIMEOUT=900`): **8/8**, 61 satır, 3DS derlemesi dahil (TEV zinciri + unpremul değişiklikleriyle). Aşama 4 esnek RTT boyutu: `Context3D.setRenderToTexture` donanım yer tutucuları artık gerçek doku boyutunda (`BitmapData` lazy pixels — CPU piksel ayırmaz), `s3d_rtt_side()` istenen boyutu 8..256 arası pow2’ye yuvarlıyor (eski 1×1 yer tutuculu üretilmiş oyunlar için 256×256 geriye uyumlu), `S3DRtt.texW/texH` boyutu VRAM bütçesine (6 B/px RGBA8+DEPTH16, stencil yükseltmesi +2 B/px) ve replay viewport’una uygulanıyor; slot yeniden kullanımında boyut değişirse eski VRAM dokusu/RT serbest bırakılıp yeniden ayrılıyor. Azahar probe frame 27: 64×64 RTT’ye düz renk `(0.5,0.25,0.75)` çizilip geri örneklendi → piksel **`(128,64,191)`** (tam); log `hardware RTT slot 0 active (64x64 VRAM + DEPTH16)`; `PROBLEM/PANIC` yok. Genel TEV ifade derleyicisi (ilk aşama — düz-çizgisel zincir): `s3d_detect_tev_chain` + `S3DFragPlan.tevChain/tevFunc/tevLeaf/tevLeafReg` + `S3DCmd.tevColor`; tek akümülatörlü `mov/tex/add/sub/mul/sat` zincirlerini (1–2 doku, 2–6 TEV aşaması) PICA TEV’e eşliyor: ilk aşama REPLACE (doku veya fc sabiti), sonrakiler PREVIOUS ile doku/fc arasında ADD/SUBTRACT/MODULATE; `sub` operand sırası korunuyor, `sat` TEV clamp’iyle karşılanıyor, her aşamanın fc sabiti kayıt anında yakalanıyor. Özel planlar (terrain/blur/DOT3/bright-pass/unpremul) önce denenir. Azahar `stencil_probe` frame 28: `(tex0+tex1)*fc0+fc1` → beklenen `(75.5,111,151.5)`, okunan **`(76,111,152)`**; frame 29: `fc0-tex0` **`(170,28,13)`** ve sabit-başlangıçlı `fc1-tex0` **`(170,130,90)`**; log `Stage3D PICA: general TEV chain plan (4 stages)`; `PROBLEM/PANIC` yok. Particle unpremultiply deseni: `ba639f87` ve `09bbff20` (9 komut: `mov ft0, fc1; tex ft0, v0, fs0; add ft0.w, ft0, fc0.z; div ft0.xyz, ft0, ft0.w; sub ft0.w, ft0, fc0.z; sat ft0.xyz, ft0; mov ft1.x, ft0.w; mov ft0.w, ft1.x; mov oc, ft0`) yani `rgb_out = sat(tex.rgb / (tex.a + k))`, `a_out = tex.a`. PICA200 TEV’de karşılıklı (reciprocal) olmadığından `s3d_detect_unpremul` planı `d = 1 - a` için `(1+d+d²+d³+d⁴)/4` serisini dört `GPU_MULTIPLY_ADD` aşamasıyla (`GPU_TEVOP_RGB_ONE_MINUS_SRC_ALPHA`) hesaplar, `tex.rgb` ile çarpar, `GPU_TEVSCALE_4` ile 4× ölçekler; alfa `tex.a` kalır, `k = fc0.z` tabanı yok sayılır (log). Azahar probe frame 30: sol doku `(64,32,16,a=128)`: tam AGAL `(128,64,32)`, okunan **`(124,64,32)`** (seri kısaltması R’yi 4 birim kısıyor; G/B 8-bit ara yuvarlamayla tam); sağ doku `a=255`: **`(64,32,16)`** tam; log `Stage3D PICA: particle unpremultiply approximation (degree-4 geometric series /4, alpha floor 0.000 ignored)`. Derinlik-soluk renk deseni: `abd0cf61` (13 komut, dokusuz) — `base = sat(fc2.rgb / (fc2.a + fc0.z))` (CPU’da hesaplanıyor), `t = sat((v0.z - fc4.x) * fc4.y)`, `out = lerp(base, fc3, t)` (alfa dahil). PICA TEV bir varying’i doğrudan okuyamadığı için `t` vertex gölgelendiricinin epilogunda hesaplanıp `RESULT_COLOR` çıktısıyla (`S3D_VPROG_ZFADE`, rezerve vertex uniform `c92=(fc4.x,fc4.y,0,0)`, `c94` clamp) interpolate ediliyor; vertex programı `maxConst > 92` veya göreli adresleme kullanıyorsa epilog temiz biçimde kapanıp yalnız `base` rengiyle çiziliyor (log). TEV iki aşama: `base` REPLACE, `GPU_INTERPOLATE(CONSTANT fc3, PREVIOUS base, PRIMARY_COLOR t)`; eski dokusuz screen-blend sis atlama kuralından muaf. Azahar `stencil_probe` frame 31: `fc2=(0.5,0.25,0,0.5)` → base `(255,128,0)`, `fc3=(0,0.5,1,1)` → `(0,128,255)`, `fc4=(0,1)`, `v0.z` ekran boyunca 0→1: x=10 **`(248,128,7)`**, x=200 **`(127,128,128)`**, x=390 **`(6,128,249)`** (teorik lerp ile tam); log `Stage3D PICA: depth-fade colour plan (vertex fade -> PRIMARY_COLOR INTERPOLATE)`; `PROBLEM/PANIC` yok. Envanterde kalan özel desenler: `af0479ec` ve `2f3db418` (RGBA’ya paketlenmiş derinlik encode geçişleri; gölge haritalı lit planı bu örnekleri zaten atlıyor). Düzeltme/not (21 Aralık 2026, depth-fade ve depth-encode denemeleri): İzole PICA probe’larında vertex epilogue’daki tek `MOV`/`C3D_FVUnifSet` (c92/c93/c94) yolu çalışıyor ancak çok adımlı vertex ALU aritmetiği (r15 türevi + ADD/MUL/MAX/MIN zincirleri) beklenen sonucu vermedi; bu yüzden `abd0cf61` depth-fade epiloğu yalnız `MOV r13, v.z → RESULT_COLOR` üretecek şekilde sadeleştirildi ve log `fade = varying z -> PRIMARY_COLOR INTERPOLATE; fc4 range ignored` oldu (fc4=(0,1) probe frame 31 değerleri korunuyor: x=50 `(223,128,32)`, x=200 `(127,128,128)`, x=350 `(31,128,224)`; fc4=(0.25,2) gibi aralıklar uygulanmıyor — belgelenmiş yaklaşım). `af0479ec`/`2f3db418` derinlik encode geçişleri için vertex pack epiloğu eklenmedi; bu iki plan artık çizim yerine atlanıyor (gölge-lit yaklaşımı gölge örneklerini zaten okumuyor): log `shadow depth-encode pass skipped (shadow lookups approximated)`, probe frame 32 ekranı siyah, `PROBLEM/PANIC` yok. Böylece 37 benzersiz shader’ın tamamı ya TEV planıyla ya da log’lu yaklaşımla kapsanıyor. Temizlik sonrası `T_Stage3D` (`PORT_TEST_TIMEOUT=900`): **8/8**, 61 satır, 3DS derlemesi dahil.
- Önce **veri odaklı envanter:** demo shader bytecode’larını türlerine göre say; `S3DFragPlan`’a yeni özel desenler ekleyerek (tek/çift doku, LRP, DP3, sabit çarpma, projTex, cube vb.) hızlı kapsama kazan. `s3d_analyze_fsh` şu an desen eşleştiriyor ve `S3DFragPlan` önbelleği zaten var; bunu genel ifade ağacı derleyicisiyle karıştırma.
- Envanter tükendikten sonra **genel TEV derleyicisi:** 6 TEV aşaması + `TEX0–TEX2` + Combiner Buffer (`bufInput`) + `C3D_TexEnvScale` (`GPU_TEVSCALE_2/4`) + `GPU_DOT3_RGB`/`GPU_MULTIPLY_ADD` ile `TEX/MUL/ADD/SUB/LRP/DP3/SAT` ifade ağacı. `n <= 12`/tek-doku sınırı yerine plan seçimi ve aşama tahsisi.
- Mevcut hızlı yolları koru: skybox 2D, `skin`, `projTex`, iki-doku ekran/additive birleşimi, tek-doku sabit çarpan; yeni derleyici bunların yerine koşulsuz geçmemeli, desen kapsamadığında devreye girmeli.
- Komut kuyruğu/RTT bütçesine uyum: 3’ten fazla doku veya 6 TEV aşaması yetmeyen shader’lar için otomatik 2 geçişli plan (taban + additive/multiply), iki stereo gözde aynı sıra; `S3D_MAX_CMDS` taşmasında açık fallback.
- Tek seferlik splat bake: `TerrainDiffuseMethod` gibi çok katmanlı arazi materyallerini (özellikle `Math.random()` kullanan) materyal oluşurken 1 kez dokuya birleştir; hash/geçersizleşme anahtarı (materyal + ışık + kamera bağımlılığı) tanımlı olsun.
- Hedef: `away3dadvancedfractaltreedemo` (kırmızı-siyah zemin biter), `away3dadvancedterraindemo`, `away3dintermediatelightprobes`, `away3dadvancedmultipasssponzademo`, `away3dintermediateplanarreflections`.

### Aşama 3 — Stereo-Güvenli Akıllı Önbellekler
- **Dirty-tracked gölge/RTT önbelleği:** Işık/nesne değişmediği sürece geçişi yeniden çizme; yalnız değişimde `dirty = true`. Eklenen her atlama kuralı stale/ilk-kare doğruluğu için test edilmeli.
- **Stereo tutarlılığı:** Kameraya bağlı hedefler (`planarreflections` gibi) göz indeksine göre anahtarlanmalı; mevcut PICA yolu RTT örnekleyen çizimlerde `drawEye=0` kullanıyor, iki göz aynı yansımayı paylaşıyor. Ayrıca `s3d_replay_target()` içindeki `c->vconst[15] >= 1.0f` stereo derinlik tahmini kırılgan; daha güvenilir projeksiyon tespiti yapılacak.
- **Sıralı (`round-robin`) CubeMap güncellemesi:** Dinamik küp haritalarda her kare 6 yüz yerine kare başına 1 yüz güncelle (6× hafif); mevcut `S3D_MAX_RTT=8` sabit `256×256` havuzuyla nasıl paylaşılacağı netleştirilmeli.
- `S3DFragPlan` hash önbelleği zaten mevcut (`s3dFPlanCache[32]`); `S3D_MAX_PROGS=32` / `S3D_MAX_TEX=64` / `S3D_MAX_BUFS=64` havuz taşmalarını ölç ve gerekirse büyüt/yaşlandır.

### Aşama 4 — RTT, Cubemap ve Stencil Altyapısı
- RTT yuvaları şu an sabit `256×256`, yalnız `GPU_TEXFACE_2D`, `GPU_RB_DEPTH16`, stencil’siz; `depthTarget` yok sayılıyor. Gerçek ihtiyaca göre esnek boyut (VRAM bütçeli), `GPU_RB_DEPTH24_STENCIL8`, paylaşılan derinlik tamponu ve `s3d_hw_clear` içinde ayrı depth/stencil clear.
- `setRenderToTexture()` `surfaceSelector` (0–5) cube yüzleri için `C3D_FrameBufTex(..., face, level)` ile gerçek 6-yüzlü CubeMap RTT; mip seviyesine doğrudan çizim; mevcut sahte 1×1 `BitmapData` placeholder + pointer-keyed RTT yaklaşımını netleştir.
- Vertex shader’da dünya uzayı yansıma vektörü `R = reflect(-V, N)` ile donanımsal `GPU_TEX_CUBE_MAP` kullanımı: kodda küp doku yükleme ve statik skybox yolu var, fakat **Azahar `GPU_TEX_CUBE_MAP` +Z hatası** nedeniyle skybox altı 2D çizime bölünüyor; gerçek çözüm dinamik/statik cubemap doğruluğu için ayrı test ve gerekirse emülatör sürümüne göre fallback.
- Vertex bütçesi ve doğruluk: 96 vec4 sabit sınırı (AGAL’da 128), `S3D_MAX_CONST=95`, `c93/c94/c95` rezervasyonu, `vc95` çakışması, `AGAL_POW` sıfır/negatif taban koruması, `s3d_compile_vsh()` 160 komut sınırı, göreli adresleme (`rel dst`, `dual rel`, `vc[vc...]`) ve mevcut `skin`/skybox özel yollarının yeni durumları atlamaması.
- PICA200’ün `Primitive Engine` (4 vertex işlemcisi) kullanımı deneysel araştırma maddesi; ana yol haritasına bağımlı değil.

### Aşama 5 — `C3D_LightEnv` + Quaternion Normal/Bump + `ProcTex`/LUT + Fog/Gas/Shadow
- **Önce mimari karar:** `C3D_LightEnv` TEV’i kendi sabit işlevli hattına çeker; mevcut hızlı TEV desenleriyle aynı shader’da karışamaz. Hangi materyallerin LightEnv yoluna gideceği, mevcut yolların korunması ve başarısızlıkta fallback kuralı yazılı olmalı.
- `devkitPro/3ds-examples` `fragment_light` ve `citro3d/lighting.h` temel alınarak per-pixel ışıklandırma; PC’de üretilmiş 256 elemanlı `.rodata` LUT tabloları (`c3d/lightlut.h`): Blinn-Phong specular (`SP`), Fresnel (`FR`), ayrı renkli yansıma/kırılma eğrileri (`RR/RG/RB`), diffuse wrap/toon/SSS (`D0/D1`).
- Vertex shader `oNq` + `oView` quaternion normal/bump: Away3D shader desen tanımasına bağlı; 96 sabit bütçesi, stereo göz-bağımlı `oView` ve `s3dVProgs` anahtarı kontrol edilir.
- `C3D_LightEnvBumpNormalZ()`, `C3D_LightTwoSideDiffuse()`, `C3D_LightGeoFactor()`, `C3D_LightEnvClampHighlights()`, `C3D_Light` spot/mesafe sönümlemesi (`spotDir`, `distAttnBias`, `distAttnScale`) yalnızca shader beklediği ölçüde ve yaklaşık olarak bağlanır.
- Özel eğri/gürültü/anisotropik fonksiyonlar için `TEX3` (`C3D_ProcTex`) ve `LUT` bağlama; donanımsal sis (`C3D_FogLut`) ve deneysel hacimsel gaz (`GPU_FRAGOPMODE_GAS` + `C3D_GasLut`). `C3D_FogLut` gelince `s3d_replay_target()` içindeki dokusuz screen-blend sis atlama kuralı kaldırılır; additive geçiş eleme sezgisi de gözden geçirilir.
- **Donanımsal gölge haritası:** `C3D_TexInitShadow()` / `C3D_TexInitShadowCube()`, `C3D_TexShadowParams(perspective, bias)`, `GPU_TEX_SHADOW_2D/CUBE` + `GPU_FRAGOPMODE_SHADOW`; `C3D_LightEnv` `GPU_SHADOW_PRIMARY/SECONDARY/INVERT_SHADOW/SHADOW_ALPHA` bayrakları. Azahar ve gerçek 3DS uyumluluğu ayrı test edilir.
- Hedef: `away3dintermediatehead`, `away3dintermediatemonsterheadshading`, `away3dintermediatemd5animation`, `away3dintermediatelightprobes`, `away3dadvancedmultipasssponzademo`, `away3dbasicshading`.

### Aşama 6 — CPU-Ağırlıklı 5 Demonun Hızlandırılması
- `away3dadvancedshallowwaterdemo` (50.3 → 60 FPS — `200×200` dinamik vertex upload/kopyalama yolu)
- `away3dintermediateonkbaawdanimation` (33 FPS) ve `away3dintermediatepolarbearawdanimation` (27.1 FPS) — `SkeletonAnimator` CPU skinning
- `away3dadvancedmultipasssponzademo` (9.8 FPS — sahne ağacı / `enterFrame`)
- `away3dintermediateperelithknightmd2` (4.9 FPS — 100+ MD2 şövalye + `queue restarts`)

### Aşama 7 (İsteğe Bağlı) — Hash Anahtarlı Akıllı PC `host` → `romfs` Bake
- PC `host` çalıştırmasında statik olduğu otomatik algılanan ağır materyaller `(mesh_hash, shader_hash, light_hash)` anahtarıyla yan dosyaya bake edilir.
- 3DS’te hash tutarsa hazır tek doku (`TEX0`) yüklenir; tutmazsa sessizce canlı PICA200 hattına geri düşer.

## AGAL / Away3D → PICA200 Eşleştirme Tablosu (Kod Durumu)

| Stage3D / Away3D Özelliği | PICA200 Donanım Karşılığı | Kod Durumu | Not / Sınır |
| --- | --- | --- | --- |
| Diffuse + Tint + Multiply/Add/Lerp/Sub | `TEX0–TEX2` + 6 TEV + Combiner Buffer + `C3D_TexEnvScale` (`2×`/`4×`) + `GPU_MULTIPLY_ADD` | **Kısmi** (tek doku + sınırlı iki-doku deseni hazır; genel TEV yok) | 3’ten fazla doku → otomatik multi-pass (Aşama 2/4) |
| Terrain splat (`TerrainDiffuseMethod`) | 3-doku TEV `INTERPOLATE` veya materyal oluşumunda 1 kez tek dokuya bake | **Yok** | `Math.random()` arazilerde init-time bake |
| Normal / Bump Map | `C3D_LightEnv` + `GPU_BUMP_NORMALS` + `C3D_LightEnvBumpNormalZ()` + vertex `oNq` | **Yok** | Basit yüzeylerde `GPU_DOT3_RGB` alternatifi |
| Specular / Gloss / Fresnel / Toon / SSS | `C3D_LightEnv` + 256 elemanlı LUT (`D0`, `D1`, `SP`, `FR`, `RR`, `RG`, `RB`) + `C3D_LightGeoFactor()` | **Yok** | LightEnv ile mevcut TEV yollarının seçim politikası gerekli |
| Nokta / Spot ışık ve falloff | `C3D_Light` (8 ışık) + `spotDir` + `distAttnBias`/`distAttnScale` + `C3D_LightTwoSideDiffuse()` | **Yok** | 8 ışık sınırı; yaklaşık sonuç |
| Skybox / Çevre yansıması (`EnvMapMethod`) | `GPU_TEX_CUBE_MAP` + vertex `R = reflect(-V, N)` + ön-filtreli mipmap | **Kısmi** (statik cube upload + skybox 6×2D + projTex hilesi var) | Azahar cube-map +Z hatası; gerçek envmap / RTT ayrı iş |
| Düzlemsel yansıma (`PlanarReflectionTexture`) | Donanımsal RTT (`S3D_MAX_RTT = 8`) + projeksiyonlu UV + TEV `INTERPOLATE` | **Kısmi** (RTT + projTex var; stereo göz bağımsız değil) | Sabit `256×256`; dirty-tracked + göz bazlı önbellek gerekli |
| Dinamik küp yansıma (`CubeReflectionTexture`) | `C3D_FrameBufTex(..., face, level)` ile 6-yüzlü CubeMap RTT | **Yok** (yalnız 1×1 placeholder + pointer RTT havuzu denemesi) | Kare başına 1 yüz güncelleme |
| Gölge haritası (`HardShadowMapMethod` vb.) | `GPU_TEX_SHADOW_2D/CUBE` + `C3D_TexShadowParams` + `GPU_FRAGOPMODE_SHADOW` | **Yok** | `GPU_SHADOW_PRIMARY/SECONDARY` + `tex->border` |
| Uzaklık sisi (`FogMethod`) ve duman/ateş | `C3D_FogLut` + isteğe bağlı `GPU_FRAGOPMODE_GAS` / `C3D_GasLut` | **Yok** (geçici atlama hack’i var) | `C3D_FogLut` gelince hack kaldırılacak |
| Özel eğri / gürültü / prosedürel efekt | `TEX3` (`C3D_ProcTex`) + `C3D_ProcTexNoiseEnable()` + `C3D_ProcTexColorLutBind()` | **Yok** | API derleme testi gerekli |
| Alpha cutout (`KIL`) | `C3D_AlphaTest(enable, GPU_GREATER, eşik)` | **Kısmi** (sabit eşik `0`, `C3D_AlphaTest(wantKil, GPU_GREATER, 0)`) | AGAL’daki gerçek eşik çıkarılmalı |
| Scissor / Stencil / ColorMask / LogicOp | `C3D_SetScissor`, `C3D_StencilTest`/`Op`, `C3D_ColorMask`, `C3D_BlendingColor`, `C3D_ColorLogicOp` | **Var (Aşama 0)** (PC+PICA scissor/colorMask/stencil; PICA D24S8, RTT’de gerektiğinde yükseltme) | LogicOp/BlendingColor Stage3D API’sinde yok; PICA D24S8 depth+stencil birlikte clear edilir |
| Vertex formatı / eksik attribute / skinning | `GPU_FLOAT`, `GPU_UNSIGNED_BYTE` + `C3D_FixedAttribSet()` + `Primitive Engine` | **Kısmi** (`FLOAT_1..4` + `BYTES_4` var; `skin` özel programı var; `Primitive Engine` yok) | Stage3D’de başka vertex biçimi yok; `c95` stereo için ayrı; 96 vec4 sabit sınırı |
| Sıkıştırılmış/büyük dokular ve mipmap | `port.py` → `romfs` → `RGB565`/`ETC1` + mipmap + `C3D_TexSetLodBias()` | **Yok** (hep `RGBA8`, 0 mip) | ETC1/RGB565 alfa taşımaz; VRAM bütçesi şart |

## Gerçekçi Sınır Notları
- PICA200 sabit işlevli donanım olduğundan 400×240 3DS ekranında gözle ayırt edilemeyecek kadar yakın kalite gerçekçidir; ancak piksel-birebir %100 aynılık (örn. 2048×2048 çok örnekli PCF gölge, HDR float kırpması, keyfî piksel döngüleri) her sahnede aynı hızda mümkün değildir.
- Aşama 1 ve mevcut GC/UI/`RegExp`/ASCII iyileştirmeleri tüm Flash oyunlarına (2D + 3D + AVM1); Stage3D/Cube/RTT/LightEnv işleri tüm Stage3D oyunlarına (Away3D, Starling vb.) yarar.
- Yukarıdaki performans sayıları Azahar 2126.2 ölçümleridir; gerçek 3DS donanımı ve PC yazılım referansının eksikleri (stencil, çoklu bağlam, sezgisel çizim atlamaları) ayrı doğrulama gerektirir.

---

## Starling Projeleri (Açık İşler)

11 Starling projesi, Samorost 1 ve Run 3 gibi oyunların yolu Stage3D ile açılıyor. Önceki Hungry Hero deneme çevirisi (derlenmedi):

| Starling | Okunamayan dosya | Çevrilemeyen yer |
| --- | --- | --- |
| 1.3 | 0 | 59: 52 tanınmayan ad (görülenler `flash.display3D` sabitleri), 6 `as Vector.<T>`, 1 `as Program3D` |
| 1.4 | 0 | 68 |

- Starling’in ihtiyaç duyduğu çoklu `Stage3D` bağlamı, `Stage.stage3Ds` genişletmesi, `Stage3D.x/y/visible`, `Context3D` stencil/format/upload API’leri şu an eksik; Starling taşımadan önce Aşama 0/1 API boşlukları kapatılmalı.
- Parçacık eklentisinin (`PDParticleSystem`) eski sürümü eksik; indirme izni var.
- Sıradaki oyunlar: Hungry Hero, Lava River, Dynamic Lighting; Platform Game Nape yüzünden en son.
- **Samorost 1 için ara yol:** Stage3D’siz, yalnız sahne sınıflarını as2c’den geçirip `samorost1-3ds`’in kendi çizimine bağlamak.
- **Riskler:** Dynamic Lighting’in ışığı PICA’da aynen yapılamayabilir; dokular 1024–2048 nokta, 3DS sınırı 1024.

### Kaynaklar nerede (`Documents/GitHub` altında)

| Proje | Kod | Yalnız .swc olan kütüphaneler |
| --- | --- | --- |
| hungryhero, dynamic-lighting, particle-system, starling-recipes, starling-samples, zfstarlingtd | `<proje>-3ds/original/` (Starling yalnız zfstarlingtd'de var, 1.3) | yok |
| lava-river | `lava-river-3ds/original/v0..v4` | `feathers.swc` (Feathers, Starling, Signals, GTween) |
| platformgame | `platformgame-3ds/original/` | Nape, DragonBones, Feathers, Signals |
| whack | `whack-3ds/original/` | `screens.swc`: oyunun kendi çizimleri |
| flappy-starling | `_flappy_starling/src` | yok |
| starling-template | büyük ihtimalle `_starling_framework/samples/scaffold_mobile` [doğrulanmadı] | yok |

Starling sürümleri: 2.8 `_starling_framework`, 1.3 `_platformgame/starling`, 1.2 `_starling_libs`.

`_starling_libs/` içine indirilenler, .swc’deki tarihe ve sınıf adlarına göre seçildi (kod karşılaştırılmadı):
`feathers_20121005`, `starling_20121005` (1.2), `gtween_2015` (.swc’dekinden yeni) → lava-river; `feathers_1.0.0` (110/110 sınıf),
`dragonbones_2.3`, `signals_0.9` (48/48), `nape_2.0.9` (Haxe) → platformgame.

### Fizik kütüphaneleri (kullanıcının kararı)

Önce ActionScript sürümü çevrilir, sonra ölçülür, yavaşsa çevrilen C özgün koda bakılarak genel olarak hızlandırılır; her adımda cisimlerin konumu aynı kalmalı. Özgün C++ Box2D’yi bağlamak son seçenek: fizik birebir aynı olmaz.

**Nape** Haxe ile yazılmış, as2c okumaz. İki yol, ikisi de denenip karşılaştırılacak:
1. Haxe 3’ün `-as3` hedefi (denenmedi; kurmadan önce kullanıcıya sorulacak).
2. FFDec ile .swc’den çıkarmak: `library.swf` → 298 dosya, 182.355 satır, hepsi okunuyor [ölçüldü]; C’ye çevirme denenmedi.
