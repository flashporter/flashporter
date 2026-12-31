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
Fog uygulaması açıkken (v5: LUT 72..127 kimlik) `T_Stage3D` yine 8/8, 42 satır.
v8 sis (indeks 128, LUT[127] kimlik, reset yok) ile `T_Stage3D` 8/8, 42 satır (PC ASan + collector stress + incremental + nursery + marking, 3DS derleme, braces).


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
  **Uygulama denemesi ve 2D katman sızıntısı (23 Aralık 2026):** `s3d_fog_build/apply`
  (HEAD'deki hâliyle: `i=72*z_agal`, `w=m23/(z-m22/m32)`, `C3D_FogGasMode` + LUT her foglu çizimde)
  envmap'te çalıştırıldı: üst ekran yine tek renk sis rengi `(95,94,110)` oldu. Enstrümantasyon
(FOGSUM): rt=-1 (Stage3D ekran hedefi) 57 çizim hepsi `use0` (fog=0), rt=5 (sahne RTT'si) 2 `use0` + 1
  `use1` (devasa zemin çizimi). Yani foglu tek çizim zemin; buna rağmen ekranın tamamı sis rengine
  dönüyor: `C3D_FogColor`/`C3D_FogGasMode`'un bıraktığı durum, `s3d_emit_draw` dışındaki
  çizimlere (sahnedeki fog=0 çizimler + Citro2D kompozisyonu) sızıyor. Replay sonunda
  `s3d_fog_leave_stage3d()` ile kimlik LUT'u bağlanması (framesonrası C2D öncesi) bunu çözmedi.
  Ayrıca Away3D'in sis koordinatı gerçekte **klip uzayı z** (`projectionFragment = vt5`,
  `clipZ = z_agal*w`), mesafe d değil: `ratio = sat((clipZ - min)*invRange)`; `clipZ = m23*z/(z - m22/m32)`.
  Bu formülle d=75/150/600/2000 (min=100, inv=1/500) beklenen görünürlükler 1 / ~0.997 / 0.082 / 0.
  Denemeler geri alındı; motor güvenli durumda (dedektör+sabitler var, LUT uygulaması yok, kimlik
  LUT'u sabit). Doğrulama: envmap üst ekranı baseline ile birebir aynı (0/96.000 piksel fark), frame 41;
  `stencil_probe` frame 31 `(223,128,32)`, `(127,128,128)`, `(32,128,223)`, `(255,255,0)`.
  **Sıradaki adım:** fog durumunu yalnız Stage3D sahne hedefi (rt>=0) için kurup her hedef geçişinde
  (ve sahne içindeki fog=0 çizimlerden önce) kimlik LUT'u + `C3D_FogColor(0)` ile temizlemek; 2D/C2D
  çizimlerinden önce mutlaka kimlik durumuna dönmek; `clipZ` formülü ile frame 33'te sabit aralık
  testi (d=75→1, 150→~0.997, 600→0.082, 2000→0), sonra envmap.
  **Deneme 2 (23 Aralık 2026, per-draw apply + reset):** `s3d_fog_apply` her foglu çizimden önce
  `clipZ` LUT'u + `C3D_FogColor(abgr)` + `C3D_FogGasMode(GPU_FOG,...)` bağlar; çizimden hemen sonra
  `s3d_fog_reset` kimlik LUT'u + `C3D_FogColor(0)` yazar; ayrıca citro3d bayraklarının 2D ham PICA
  komut listesinden önce yetişmemesi için `GPUCMD_AddWrite(GPUREG_FOG_COLOR,0)` +
  `GPUCMD_AddWrites(GPUREG_FOG_LUT_DATA0, ident, 128)` doğrudan kuyruğa yazılır. Sonuç: üst ekran
  tamamen **siyah `(0,0,0)`** (96.000/96.000). Yani sıfır fog rengi ekrana ulaştı: görünen kareyi
  fiilen kaplayan tek foglu çizim (rt=5 zemin, idx 375000) tüm ekranı dolduruyor; 2D katman
  sızıntısı değil, foglu zeminin kendisi ekranın tamamı. Bu, clipZ LUT'unun bu çizim için
  her yerde `vis=0` verdiğini (ya da çizimin gerçek `vconst` satırlarının sandığımız gibi
  olmadığını) düşündürüyor. Deneme geri alındı; güvenli durum doğrulandı (envmap üst
  ekran baseline ile 0/96.000 piksel fark). Sıradaki adım: bu tek foglu çizimin kayıtlı
  `c->vconst` satırlarını ve foglu çizim anında `c->rtIdx`/hedefini loglayıp hangi çizim olduğunu
  ve LUT'un neden vis=0 ürettiğini doğrudan görmek.
  **Kök neden ve çözüm (23 Aralık 2026, v5):** FOGD kaydı: foglu çizimler aynı zemin mesh'i
  (idx=375000) rt=0..5 (yansıma küpü yüzleri) + rt=-1 (ana sahne). rt=-1 matris satırları
  eğik: `r2=(-0.948,-0.334,0,649.7)`, `r3=(-0.943,-0.333,0,666.5)`; `r2.xyz = a*r3.xyz` (a≈1.005),
  `b = r2.w - a*r3.w ≈ -20.2`; genel ters: `w=b/(z-a)`, `clipZ=a*w+b` (küp yüzü/rotasyonlu
  kameralar dahil; satırlar orantılı değilse kimlik LUT). Siyah ekranın nedeni: gpu.c'nin **ham
  PICA 2D katmanı** `z_agal=1` (indeks 72) ile çiziyor ve sahne LUT'unun 72. girişi `vis=0`
  olduğu için tüm 2D kompozisyon sis rengine/siyaha boyanıyordu. Çözüm: LUT girişleri
  **72..127 her zaman kimlikte (1.0)** kalır; fog yalnız 0..71 indekslerine yazılır (z_agal<1).
  Ayrıca per-draw reset kaldırıldı. Sonuç: uygulama açıkken envmap üst ekranı baseline ile
  birebir aynı (0/96.000 piksel, ort. 0.0); zorlanmış 0..600 aralığı deneyinde de 0 piksel
  değişti — yani envmap'te foglu zemin çizimleri görünür geçiş değil (yansıma küpü + sahne
  hedefi arka planı). Sıradaki doğrulama: sisi görünür bir materyalde sınamak
  (`away3dintermediatemd5animation`: FogMethod(0, far/2, siyah)) ve T_Stage3D.
  **md5animation doğrulaması (23 Aralık 2026):** foglu çizimler kayıtta var
  (`rt=-1`, `idx=6/174/138/36/7878`, `min=0`, `inv=0.000400=1/2500`, renk siyah; satırlar
  `r2=(0,-0.484,0.880,233.3)`, `r3=(0,-0.482,0.876,252.4)` → a≈1.0044, b≈-20.2). `s3d_fog_apply`
  bu çizimlerde çalışıyor ve LUT kimlik değil (`lut[70]=0x00c11e6e` → vis≈0.75, `lut[72]` kimlik).
  Buna rağmen fog açık/kapalı üst ekran BMP farkı **0/96.000 piksel (birebir aynı)**; yani md5'in
  görünür kareyi oluşturan çizimleri bu foglu çizimler değil (foglu idx'ler görünmeyen/arka
  planda kalan geçişler). Sis etkisi hâlâ görünür bir pikselde kanıtlanmadı; sıradaki adım:
  probe'da FogMethod kuyruklu, TEV planı basit bir shader'la (temel renk `fc0`, kuyruk ayrı
  temp'lerde) GPU_FOG + `s3d_fog_build` LUT'unu doğrudan ölçmek (d=75/150/600/2000 için
  beklenen clipZ: min=100/inv=1/500 senaryosunda 1 / ~0.997 / 0.082 / 0).
  **Sis görünür pikselde kanıtlandı (23 Aralık 2026, v8):** İki bulgu: (1) index yasası
  gerçek oyun vertex shader'ı için **`fog_index = 128 * z_agal`** (önceki 72 ölçümü
  `m44 op` doğrudan yazan prob şekline aitti; `m44 vt5; mov op, vt5` şeklinde 128). Rampa
  deneyi bunu doğruladı (d=75 → indeks 43 = 128·0.339). (2) gpu.c'nin ham 2D katmanı
  `z_agal=1` → indeks 128→127 örneklediği için LUT[127] kimlikte (1.0) bırakıldı; per-draw
  reset/raw GPUCMD yazımları kaldırıldı (envmap'te siyah ekrana yol açıyorlardı).
  **Probe frame 33 (min=100, inv=0.002, fogColor siyah, d=75/150/600/2000):** reset'li v6
  build'de ölçülen pikseller `(255,128,64)`, `(254,128,64)`, `(20,10,5)`, `(0,0,0)` —
  beklenen görünürlükler 1 / ~0.997 / 0.082 / 0 ile birebir. **Envmap (v8):** görünür
  sis: uzak kum tepeleri sis rengine `(95,94,110)` doğru hafifçe soluyor (pencere görünümünde
  sağ görüntü), yakın kum/R2D2/gökyüzü net; baseline'a göre değişen piksel:
  22.147/96.000 (%23, ort. 5.49, maks 73), değişim kutusu (35,70)-(365,167) tam uzak kum bandı.
  Örnek: `(231,197,162)→(208,180,153)`, `(235,201,167)→(217,188,159)`, yakın `(255,255,255)` sabit.
  `stencil_probe` frame 31 kanonik `(223,128,32)/(127,128,128)/(32,128,223)`; PROBLEM/PANIC yok.
- **Donanımsal gölge haritası:** `C3D_TexInitShadow` (512×512 RGBA8, depth hedefsiz) +
  `C3D_FragOpMode(GPU_FRAGOPMODE_SHADOW)` + `C3D_FragOpShadow(0, 1)` (gölge atan vertex rengi siyah);
  harita `GPU_TEX_SHADOW_2D` + `C3D_TexShadowParams(false, bias)` + border `0xffffffff` + linear/clamp.
  Alıcı TEV: stage0 sabit gölge tonu, stage1 `GPU_TEX_SHADOW_2D` görünürlüğü ile
  aydınlık/gölge arasında INTERPOLATE. Su üstü geçişi: eşit derinlik + `DST_COLOR/ZERO` çarpma.
  Işık uzayında texel-snap (`round(c*MAP/SPAN)`) titremeyi keser; haritayı seyrek güncellemek mümkün.
  Bizim `s3d_detect_lit` gölge-lit yaklaşımı (PCF tap'leri atlanıyor) bu yolla "gerçek" gölge
  üretimine geçebilir; `af0479ec`/`2f3db418` depth-encode geçişleri için ayrı şart değil, engel sınıfı yeter.
  **Kod çapası (23 Aralık 2026):** (1) `s3d_detect_depthpack` (satır ~2372) zaten iki
  depth-encode fragment'ını tanıyor; replay'de ~5909'daki `if (c->fplan.depthPack) continue;` atlaması
  kaldırılıp bu çizimler 512×512'lik bir gölge hedefine (yeni `C3D_Tex` + `C3D_TexInitShadow`,
  RTT havuzundan ayrı slot) `C3D_FragOpMode(GPU_FRAGOPMODE_SHADOW)` + `C3D_FragOpShadow(0,1)` ile
  çizilmeli. (2) `s3d_detect_lit` `litShadowMap=true` verdiğinde (~1416) litApprox TEV planına
  son aşamada `GPU_TEX_SHADOW_2D` (birim 2/3) eklenmeli: `C3D_TexShadowParams(false, bias)`,
  border `0xffffffff`, linear/clamp; vertex tarafında gölge matrisi (mvp * lightVP) ve
  `o.xy = lightClip.xy/lightClip.w` için yeni bir `S3D_VPROG_SHADOW` bayrağı gerekir.
  (3) Doğrulama: probe'a yeni faz (minik depth-encode geçişi + litShadowMap shader'ı) ve
  `away3dintermediatehead`/`monsterheadshading` Azahar görüntüsü.
  **Stage 1 uygulandı (23 Aralık 2026):** `S3DRtt.shadow` alanı; kayıtta `prePlan.depthPack && rtIdx>=0`
  olan RTT yuvası gölge yuvası işaretlenir (yeniden kullanılan renkli yuva silinip yeniden
  ayrılır); `s3d_ensure_rtt_vram` bu yuvada `C3D_TexInitShadow` (GPU_TEX_SHADOW_2D, VRAM) kullanır.
  Replay'de `depthPack` çizimi artık atlanmıyor: 6 TEV sıfırlanıp `C3D_FragOpShadow(0,1)` +
  `C3D_FragOpMode(GPU_FRAGOPMODE_SHADOW)` ile `s3d_emit_draw` edilir, sonra GL moduna dönülür.
  Probe frame 32: log `Stage3D PICA: shadow depth pass rendered (GPU_FRAGOPMODE_SHADOW, target -1)`
  (probe'un depth-encode çizimi backbuffer'a gidiyor, gölge yuvası ayırma yolu gerçek oyunda
  rt>=0 ile tetiklenecek); ekran önceki gibi siyah + sarı katman, PROBLEM/PANIC yok.
  Envmap stage-1 ile v8 ile aynı: no-fog baseline'a göre 22.147/96.000 piksel (ort. 5.487) —
  regresyon yok. Sıradaki: alıcı taraf (litShadowMap TEV'ine `GPU_TEX_SHADOW_2D` +
  `C3D_TexShadowParams(false,bias)` + `S3D_VPROG_SHADOW` ışık-uzayı varyanı) ve gerçek gölge
  **Stage 1b (23 Aralık 2026):** gölge yuvaları artık `sampled` olmasa da RTT ön geçişinde
  (ör. `sampled || shadow`) replay ediliyor. `away3dintermediatemonsterheadshading`
  (SoftShadowMapMethod) Azahar freezer 31: log `shadow RTT slot 0 active (256x256 VRAM,
  GPU_TEX_SHADOW_2D)` ve `shadow depth pass rendered (GPU_FRAGOPMODE_SHADOW, target 0)`;
  PROBLEM/PANIC yok, görüntü önceki yakalamayla aynı örnek pikseller (gölge alıcısı hâlâ
  yaklaşım olduğu için görsel gölge henüz yok). Sıradaki: alıcı TEV'i (GPU_TEX_SHADOW_2D +
  C3D_TexShadowParams + S3D_VPROG_SHADOW varyanı) ve görsel gölge doğrulaması.
  **Alıcı teşhisi (23 Aralık 2026, geçici SHD/SHDF/SHDV/SHDC dökümü, kaldırıldı):**
  `away3dintermediatemonsterheadshading` gölge-lit shader'ı 4687 B / 96 op: 16 PCF tap'i
  `tex ft3, ft2, fs1` (sampler **fs1**, nearest) → `dp4 ft3, ft3, fc1` (RGBA depth unpack) →
  `slt ft0.w, v2.z, ft3.z` (varyan v2.z = parça gölge derinliği) → toplama. Albedo `tex ft0,
  v0, fs0`. Vertex (18 op): `m44 vt4, vt0, vc4` (model) → `m44 op, vt4, vc0` (kamera VP);
  **gölge**: `m44 vt5, vt4, vc10` → `div vt5, vt5, vt5.w` → `mul vt5.xy, vt5.xy, vc9.xy
  (0.5,-0.5)` → `add v2, vt5, vc9.zw (0,0)` → v2.xyz = gölge NDC'si ölçeklenmiş hali;
  `vc8` ışık konumu, `vc14` ışık yönü. vc10..13 değerleri dökümde seyrek göründü
  (kayıt/kompakt okuma biçimi kontrol edilmeli).
  **Azahar gölge sampler semantiği (kaynak):** `GPU_TEX_SHADOW_2D` örneklemesi TC0 = (u,v)
  ve **TC0W = normalize derinlik** kullanır; `C3D_TexShadowParams(false,bias)` ortografik
  moddur (u,v w'ye bölünmez), derinlik = `min(|TC0W|,1)*0xFFFFFF - bias` ile karşılaştırılır;
  sınır dışı örnekler 1.0 (lit) döner. Yani alıcı için vertex çıkışı: `o1` (TC0.xy) =
  gölge_ndc.xy * 0.5 (veya ham uv) ve `o4` (TC0W) = gölge_ndc.z; TEV'de tek `TEX`
  (GPU_TEX_SHADOW_2D) sonucu kullanılacak. Sıradaki: vertex epilogue'a bu çıkışları ekleyen
  `S3D_VPROG_SHADOW` + litShadowMap TEV aşaması (albedo*ışık çıktısını gölge çarpanıyla
  ölçekle); `away3dintermediatemonsterheadshading`'de before/after BMP diff.
  **Alıcı meta verisi (23 Aralık 2026, kodda):** `s3d_detect_lit` `litShadowMap` için
  `S3DFragPlan.shadowVary` (ilk SLT'deki varying) ve `shadowSampler` (TEX'lerin çoğunluk sampler'ı)
  alanlarını dolduruyor; kayıtta bir kez loglanıyor. monsterheadshading Azahar:
  `shadow-mapped lit shader: shadow vary v2, shadow sampler fs1 (hardware shadow receiver pending)`
  — teşhisle birebir; davranış değişmedi (görüntü örnekleri aynı).
  **Alıcı denemesi 1 (23 Aralık 2026, kodda):** `S3D_VPROG_SHADOW` (0x800) + shadow varying
  baytları 12..14; değişkenlik eşlemesi shadow varyanını r10'a yazar; epilog TC0 (o1) =
  r10 (gölge koord.), TC1 (o2) = r15 (albedo uv), TC0W (o3) = r10.z; çıkış tablosu tc0/tc1/tc0w.
  Kayıtta `S3DCmd.shadowRtt` gölge RTT'sini bulur; replay'de litShadowMap için unit0 =
  gölge dokusu (`C3D_TexShadowParams(false,0.001)`), unit1 = albedo; TEV: albedo*fc0 (+fc1)
  ardından GPU_TEXTURE0 (gölge görünürlüğü) ile MODULATE. Log:
  `hardware shadow receiver active (GPU_TEX_SHADOW_2D slot 0)` görülüyor. **Ama görüntü
  baseline ile birebir aynı (0/384.000 piksel)**: gölge çarpanı her yerde 1 (lit) dönüyor.
  Muhtemel neden: `vc10..13` (gölge VP'si) kayıtta çok küçük/tekil değerler gösteriyor
  (`c10≈(0.0012,0,0.0007,0.0876)`), yani gölge koordinatı ya geçersiz ya da ölçek/açı
  eşlemesi farklı; sonuçta aralık dışı örnekleme (1.0) veya z fazla büyük. Sıradaki:
  alıcı çizimi için c->vconst[40..55] ve vertex epiloğu sonrası r10 değerini loglayıp
  gölge koordinatını doğrulamak (gerekirse shadow varyanını AGAL'dan bağımsız
  `lightVP * worldPos` ile epilogda üretmek).
  **SHRECV ölçümü (23 Aralık 2026, geçici log):** alıcı çiziminde `flags=2800`
  (`S3D_VPROG_SHADOW`+vary=2), `rt=0`, `st=1`, `tex type=2 (SHADOW_2D)`, vtx 439 B. `c->vconst[40..55]`
  (vc10..13, ışık VP'si): `c10=(0.0012,0,0.0007,0.0876)`, `c11=(-0.0004,0.0005,0.0007,-0.1166)`,
  `c12=(-0.0001,-0.0004,0.0002,0.5628)`, `c13=(0,0,0,1.0)` — bunlar **ölçekli ortografik**
  ışık matrisi satırları (w=1; sahne koordinatları yüzlerce birim olduğu için katsayılar
  küçük; c9=(0.5,-0.5,0,0) uv ölçeği). Yani vertex gölge koordinatı geçerli olabilir;
  görünürlük hâlâ 1 çıkıyor — şüpheli taraf gölge haritasının içeriği: ya depth pass hedefe
  yazmıyor (harita beyaz/açık kalıyor, `p.x>z` → lit) ya da PICA shadow derinlik
  karşılaştırması bizim `depth` dönüşümümüzle (0.5625*z ekseni) uyuşmuyor. Sıradaki: gölge
  haritasını ekrana çizip (düz 2D TEX, GPU_TEX_2D olarak) içeriğini görmek; boşsa depth
  pass replay'ini (clear/depth test/cull/fragop) düzeltmek.
  **Alıcı sonrası regresyon (23 Aralık 2026):** probe frame 31 kanonik; envmap no-fog baseline'a göre
  22.147/96.000 (ort. 5.487, v8 ile aynı); braces 0/100; `T_Stage3D` paralel `as2c_tests.exe`
  kilitleri (10 süreç) yüzünden koşulamadı.
  **Ham shadow sampler görüntüsü (23 Aralık 2026):** alıcı TEV'i geçici olarak
  `GPU_TEXTURE0 REPLACE` yapıldı (sadece gölge sample'ı ekrana). Sonuç: baş silueti içinde
  **beyaz (1.0)**, dışı siyah. Halbuki hedef `clearDepth=0xFFFFFF` (beyaz) ise aralık içi
  örnekleme `p.x(=0xFFFF) <= z` → 0 (gölge) vermeliydi; 1.0 dönmesi **TC0.xy'nin gölge
  dokusu [0,1] aralığı dışında** olduğunu (Azahar aralık dışında 1.0 döner)
  gösteriyor. Yani vertex gölge varyanı/r10 çıkışı yanlış ya da TC0/TC0W çıkış
  register eşlemesi farklı. Depth pass replay'i doğru (çizimler: depthMask=1, cmp=3, cull=2,
  idx=47883, hasDepth=1, clear 0xFFFFFF). Sıradaki: epilogda TC0.xy'yi sabit (0.5,0.5) / TC0W'yi
  bilinen bir z ile zorlayıp örneklemeyi doğrulamak; sonra r10 içeriğini (AGAL v2 hesabı)
  düzeltmek.
  **Zorlanmış TC deneyi (23 Aralık 2026):** epilogda TC0.xy sabit (0.5,0.5) ve TC0W=0.5
  (c94.z) zorlandı. Beklenti: hedef 0xFFFFFF ile temizli olduğundan `p.x<=z` → 0 (gölge)
  → baş koyulaşmalı. Sonuç: görüntü yine baseline ile aynı (baş normal renkte) →
  **shadow compare hiç uygulanmıyor**: unit0 gölge dokusunu düz RGBA8 gibi örnekliyor (temiz
  değeri 0xFFFFFFFF = beyaz 1.0). Yani sorun vertex koordinatı değil, citro3d/Azahar tarafında
  unit0'ın GPU_TEX_SHADOW_2D olarak bağlanması/etkinleşmesi. Sıradaki: Azahar'da
  `config.texture.texture0_type` kaynağını (TEXUNIT0 param/type yazımı, C3D_TexShadowParams
  sonrası TexStatus bayrağı, `C3D_TexBind(0,...)` sırası) incelemek; gerekirse
  `C3D_TexBind(0,shadow)` sonrası `C3D_TexShadowParams` çağrı sırasını değiştirmek.
  **Kaynak incelemesi (24 Aralık 2026):** citro3d `C3D_TexBind` unit>0 için yalnız GPU_TEX_2D kabul
  eder, unit0 her tipi alır; `C3D_TexInitShadow` param'a tip=2 (bits28..30) + BIT(20) yazar;
  `C3D_TexShadowParams` GPUREG_TEXUNIT0_SHADOW = (bias*2^24 & ~1) | (perspective?0:1) yazar
  (Azahar: bit0 orthographic, bits1..23 bias). Azahar `texture0_type` = texture0.type
  (param bits28..30) ve shadow compare örneklemesi için yüzeyin ShadowSource olarak
  bağlanması gerekir. Zorlanmış TC'de beyaz dönmesi, unit0'ın ya düz RGBA8 örneklendiğini
  ya da TC0W/TC0'nın hiç yazılmadığını gösteriyor; sıradaki ayrıştırma: alıcı
  çiziminde `C3D_TexBind(0,shadow)`+`C3D_TexShadowParams` sırasını değiştirip zorlanmış TC'yi
  tekrarlamak ve gerekirse çıkış tablosunu (TC0W reg) mevcut tek-doku yoluyla aynı düzene almak.
  **Layout/order denemesi (24 Aralık 2026):** TC0W o2 + TC1 o3 düzeni ve
  `C3D_TexShadowParams` önce + `C3D_TexBind(0,shadow)` sonra sırasıyla zorlanmış TC
  (TC0=(0.5,0.5), TC0W=0.5) yine baseline ile aynı çıktı (baş koyulaşmadı). Yani ne
  çıkış düzeni ne bağlama sırası sorunu; ya çizim shadow sampler yerine düz RGBA8
  örnekliyor ya da görünen baş başka çizimlerden geliyor (alıcı dalı başka bir nesne için).
  Sıradaki: görünen başı çizen draw'ın kimliğini (vertex/ibo aynılığı, idxCount) alıcı
  dalıyla eşleştirmek; alıcı dalı çalışıyorsa unit0 için `C3D_TexInitShadow` yerine
  GPU_TEXTURE_SHADOW_PARAM'ın C3D_TexBind sonrası korunduğunu doğrulamak.
  **Kimlik doğrulaması (24 Aralık 2026):** SHLIT: litApprox çizimleri idx=47883 ve 65535 için
  iki varyant var (shadow=1 sampler=4 ve shadow=0 sampler=3). Alıcı dalı idx=47883, ibo=0x30af3f80,
  `tex.param=0x20100006` (tip bits28..30 = 2 = GPU_TEX_SHADOW_2D, BIT(20) shadow flag) — parametre
  doğru. Alıcı TEV'i geçici sabit kırmızıya zorlanınca baş silueti tamamen kırmızı oldu
  (20.223 piksel, changed>8 24.245/96.000) → **alıcı dalı görünen başı çiziyor**. Buna rağmen
  shadow sample her zaman 1.0 dönüyor (zorlanmış TC ile de). Yani sorun vertex/koordinat değil,
  Azahar'da bizim `C3D_TexInitShadow` + `C3D_RenderTargetCreateFromTex` ile yarattığımız RTT
  gölge dokusunun shadow_buffer yoluyla yazılıp shadow_texture olarak bağlanmasında.
  Sıradaki: Azahar GL rasterizer'ında shadow framebuffer (IsShadowRendering) yolunun
  `C3D_RenderTargetCreateFromTex` ile oluşturulan RGBA8 yüzeylerde çalışıp çalışmadığını
  incelemek (gerekirse shadow hedefi için ayrı C3D_Tex/C3D_FrameBuf kullanımı) ya da gölge
  haritasını normal RGBA8 depth-encode olarak yazıp alıcıda düz 2D örnekle+karşılaştır.
  **Düz RGBA8 deneyi (24 Aralık 2026):** gölge yuvası geçici olarak `C3D_TexInitVRAM(RGBA8)`
  (InitShadow değil) + alıcıda shadow params olmadan düz 2D örnekleme yapıldı. Sonuç: görüntü
  yine baseline örnekleriyle aynı (0 etki; yalnız zamanlama farkı 2438 piksel) → hedef
  temiz değeri (beyaz 0xFFFFFFFF) okunuyor, yani **FRAGOPMODE_SHADOW depth pass'i hedefe
  hiç yazmıyor**. Azahar 2126.2 incelemesi: shadow render'da framebuffer renk eki
  bağlanmaz; fragment `imageStore` ile `image_shadow_buffer`'a (glBindImageTexture
  GL_R32UI) yazar; renk yüzeyi ise RGBA8 olarak üretilir (gl_texture_runtime.cpp:312
  yorumu 'shadow map RGBA8 olarak işlenir'). Bu yüzeyde GL_R32UI image yazımının
  Azahar/GL sürücüsünde etkisiz kalması (ya da yüzeyin ShadowSource/uygun biçimle
  önceden oluşmamış olması) bizim RTT hedefimizde depth pass'i yazısız bırakıyor.
  Sıradaki: (a) shadow hedefini ilk kullanımdan önce ShadowSource olarak kaydettirmeyi
  (doku unit0'a shadow sampler olarak bir kez bağlamak) denemek, (b) olmazsa
  GPU_TEX_SHADOW_2D'yi bırakıp gölgeyi normal RGBA8 hedefe depth-encode TEV/vertex
  hattıyla yazıp alıcıda düz 2D örnekle+karşılaştırmaya geçmek.
  **Stage 1b regresyon kontrolü (23 Aralık 2026):** envmap no-fog baseline'a göre 22.147/96.000
  piksel (ort. 5.487, v8 ile aynı); probe frame 31 `(223,128,32)/(127,128,128)/(32,128,223)`;
  frame 33 `(213,107,54)/(212,107,54)/(16,8,5)/(194,97,48)` (v8 ile aynı); `T_Stage3D` 8/8, 42 satır.
  **Cull-off deneyi + T_Stage3D (24 Aralık 2026):** depth pass'te `C3D_CullFace(GPU_CULL_NONE)`
  denendi; görüntü değişmedi (0 etki) → cull/vertex tarafı değil. Alıcı değişiklikleriyle
  `T_Stage3D` tam koşu **8/8, 42 satır** (PC ASan + collector stress + incremental + nursery +
  marking, 3DS derleme, braces). Kalan tek engel gölge depth pass'inin Azahar'da hedefe
  yazmaması; sıradaki kesin yol: GPU_TEX_SHADOW_2D/FRAGOPMODE_SHADOW'dan bağımsız olarak
  gölgeyi normal RGBA8 hedefe derinlik olarak yazıp alıcıda düz 2D örnekleyip TEV ile
  karşılaştırmak.
  **Gölge birimi yeniden yazıldı (31 Aralık 2026, `PORT_CFLAGS=-DPORT_S3D_GPU_SHADOW=1`, varsayılan kapalı):** yukarıdaki
  denemenin "hedefe hiç yazmıyor" sonucu kanıtlanmış değildi: temiz harita (0xFFFFFFFF) *ışıklıdır* (en uzak derinlik, gölge
  baytı 255), yani zorlanmış TC deneyinin beyazı beklenen değerdi; haritayı düz RGBA8 okuyunca kırmızı kanal derinlik değil
  gölge baytıdır ve hep 255 kalır; harita V ekseninde de ters okunuyordu. Yeni yol yazılım PICA200 ile sınandı
  (`tools/tests/pica_pictures/case_shadow_map.c`). Azahar'da ve konsolda henüz çalıştırılmadı.
  **Gölge yedek yolu çalıştı (24 Aralık 2026):** shadow RTT'si düz RGBA8 depth map
  (`C3D_TexInitVRAM`); depth pass (`depthPack`) artık `GPU_FRAGOPMODE_SHADOW` değil, vertex
  epiloğu (`S3D_VPROG_ZFADE` yeniden kullanımı: RESULT_COLOR = varyan z) + TEV
  `PRIMARY_COLOR REPLACE` ile ışık-z'sini RGB'ye yazıyor. Alıcı: TC0 = gölge uv (r10.xy),
  TC1 = albedo uv (r15.xy), RESULT_COLOR = alıcı z (r10.z); TEV: e0 = PRIMARY - TEXTURE0
  (alıcı z - stored z, x4 TEVSCALE), e1 = PREVIOUS - bias(0.01), x4 TEVSCALE → gölge maskesi
  (TEV buffer), e2 = albedo*fc0, e3 (+fc1), e4 = lit * (1 - mask) (ONE_MINUS_SRC_COLOR).
  **Monsterheadshading (freeze 13, before/after):** görünür gölge! Örnekler: (161,66)
  `(120,95,82)→(0,0,0)`, (184,50) `(118,93,77)→(68,54,44)`, (164,93) `(42,27,21)→(6,4,3)`;
  baş/çene çevresinde koyu gölge bantları (acne'li, bias/scale ince ayarı gerekli).
  Baseline'a göre changed>8 4818/96000 (UI/zamanlama farkları dahil), ort. 2.575, maks 111.
  Regresyon: probe frame 31 kanonik; frame 33 v8 değerleri; frame 32 artık siyah değil gri
  depth gradyanı (depth pass TEV ile z yazıyor — beklenen davranış); envmap 22.147/96.000
  (v8 ile aynı); `T_Stage3D` **8/8, 42 satır**; braces 0/100.
  **Bias ayarı (24 Aralık 2026):** alıcı bias 0.01→0.03 (TEV e1). Monsterheadshading:
  changed>8 4818→4779/96000, baş bölgesinde (x90..330,y30..220) 3395 piksel değişim, 2982
  karartma; gölge hâlâ görünür (sol yüz/ çene bandı) fakat kenarlar testere dişli/lekeli —
  tek örneklemli depth-map sınırı; PCF (4 tap) veya daha yüksek çözünürlükle iyileştirilebilir.
  Regresyon: probe frame 31 kanonik; envmap 22.147/96.000 (ort. 5.487); `T_Stage3D` 8/8, 42 satır.
  **512 depth map + bias 0.06 (24 Aralık 2026):** gölge yuvası 512×512'ye çıkarılmak
  istendi; `Gpu3ds_vramRoom` reddetti (`not enough VRAM for RTT slot 0 (512x512)`) — hedef
  yaratılamayınca alıcı yedeği devre dışı kalıp görüntü bozuldu; 256'ya geri dönüldü.
  Bias 0.06: head changed 3395→3351, karartma 2982→2928, toplam 4715/96000 — 0.03'e göre
  çok az fark; testere dişleri tek-örneklem/256×256 sınırı olduğu için bias ile giderilemiyor.
  Mevcut ayar: bias 0.06, 256×256 RGBA8 depth map. Sıradaki: PCF benzeri çok örneklem
  (ayrı 2. doku okuması/ek TEV aşaması) ya da gölge haritası çözünürlüğünü VRAM
  bütçesi içinde artırma (RTT havuzundan yuva paylaşımı) veya gölge kenarını
  yumuşatan lineer depth yüzeyi (zaten lineer filtre açık).
  **Yumuşak kenar denemesi (24 Aralık 2026):** e0 TEVSCALE_4 + e1 TEVSCALE_2 (kazanç 8),
  bias 0.04. Monsterheadshading: changed>8 4662/96000 (ort. 2.162, maks 111), baş bölgesi 3305
  değişim/2887 karartma; görsel olarak 0.03/0.06 varyantlarına çok yakın — tek-örneklem
  depth map'in testere dişleri kazançla tamamen gitmiyor. Probe frame 31 kanonik. Gerçek
  PCF için ek doku okuması (2. tap, TC2 + unit2) ve ek TEV aşaması gerekli (6 aşama
  bütçesi: albedo*light + 2 tap*2 aşama + birleştirme = 7; önce spec eklemeyi atlayıp
  tek tap çifti kullanmak ya da 2 geçişli maske gerekir).
  **2-tap PCF mask pass çalıştı (24 Aralık 2026):** alıcı iki geçişe ayrıldı.
  Geçiş 1: `albedo*fc0 (+fc1)` (gölgesiz lit renk). Geçiş 2: `S3D_VPROG_SHADOW2` (bayrak
  `0x8000`; `0x1000` meşgul olduğu için ilk denemede yanlış program seçildi) ile
  `o2 = r10 + c92` (`c92 = (1/512, 1/512, 0, 0)` = yarım texel), iki örneklem (unit0/1 aynı
  gölge dokusu): e0 = PRIMARY−TEX0 (×4 TEVSCALE), e1 = e0−bias(0.04) (×2 TEVSCALE, buffer'a),
  e2/e3 ikinci tap aynı şekilde, e4 = e3+buffer, e5 = 1−e4 (ONE_MINUS_SRC_COLOR) →
  `GPU_BLEND_ADD` src=DST_COLOR dst=ZERO ile sahne rengiyle çarpılır (iki tap aynı şiddette).
  Monsterheadshading (freeze 13): changed>8 **4815/96000** (ort. 2.533, maks 111); baş bölgesi
  3437 değişim / 3024 karartma; görselde çene altı/asıl gölge bandı yumuşak (penumbra),
  testere dişi belirgin şekilde azaldı. Ara denemeler: ters çıkarma (2438, gölge yok),
  src=ZERO karışımı (23029, aşırı karartma) → düzeltildi.
  Regresyon: probe frame 31 kanonik; frame 33 `(213,107,54)/(0,0,0)/(194,97,48)/(213,213,0)`;
  envmap 22.147/96.000 (ort. 5.487, değişmedi); `T_Stage3D` 8/8, 42 satır; braces 0/100.
  **LightEnv (Aşama 5, 24 Aralık 2026):** ilk donanım parça-piksel ışık yolu.
  `s3d_detect_lit` artık her `dp3 t.x, fcDir, vNorm` için ışık yönü sabitini, ışık rengini ve
  normal varyanını (`s3d_lit_find_vary`: `nrm`/`mov` zinciriyle temp → varyan) çıkarıyor
  (`litEnvLights`, `litDirReg[]`, `litNormalVary`). Uygun lit materyalde vertex epiloğu (`S3D_VPROG_LIGHTENV`,
  bayrak 0x10000, varyan indeksi bit 17..19) normali normalize edip `q = normalize(-n.y, n.x, 0, 1+n.z)`
  (NovaGL/PICA kısa yay quaternion) ile `RESULT_NORMALQUAT` ve `RESULT_VIEW = (0,0,1,0)` yazıyor
  (göz-uzayı konumu vertex'te yok; spec için yaklaşık). Çizimde `C3D_LightEnvInit` + 4 `C3D_Light`
  (w=0 yönlü, `GPU_BUMP_NOT_USED`, D0 = kimlik N·L rampası, materyal diffuse=1, ambient/spec=0),
  `C3D_LightEnvBind(NULL)` ışıksız çizimlerde geri alınıyor. TEV: e0 = FRAGMENT_PRIMARY_COLOR
  + fc0(ambient), e1 = PREVIOUS * TEX0, e2 = PREVIOUS + fc1(spec sabiti).
  **Bulgu 1:** `fcDir` yönü PICA için ters: önce olduğu gibi verilince sahne neredeyse siyah kaldı
  (fg yok baseline'a göre changed 54.950/96.000, ort. 50.0); yön negatiflenince gerçek N·L aydınlatması
  geldi. **Bulgu 2:** dp3 normali çoğu shader'da doğrudan varyan değil, `nrm rN, vM` temp'i;
  temp → varyan izleme eklendi (yoksa planLights=0 kalıyordu).
  **Kanıt (envmap, freeze 40):** log `hardware fragment lighting active (1 directional light(s), C3D_LightEnv)`;
  görselde kum tepeleri artık düz 0.5·diffuse yerine gerçek yöne göre koyu/açık gölgeleniyor
  ve droid daha az parlak. Eski no-fog baseline'a göre changed>8 54.033/96.000 (ort. 24.188, maks 106)
  — bu farkın büyük kısmı bilinçli ışık iyileşmesi + sis; eski 22.147'lik sis-only ölçümü artık bu
  oyun için geçerli değil (çünkü oyunda lit materyal de var). Yeni referans BMP:
  `envmap_le_final_top.bmp`. **Sis regresyonu:** probe frame 31 kanonik, frame 33 `(213,107,54)/(0,0,0)/(194,97,48)/(213,213,0)`
  (değişmedi). **Monsterheadshading:** shadow yolu öncelikli olduğu için LightEnv dışında; changed>8 4815/96000
  aynı. **Sınır:** tangent-space normal map'li shader'lar (`away3dbasicshading`; dp3 sıkıştırılmış
  normal-map temp'i ile çarpılıyor) hâlâ sabit yaklaşımda; bump için `GPU_BUMP_NORMALS`/oNq gerekli.
  Shadow-mapped lit shader'lar (monsterhead) da şimdilik sabit yaklaşımda.
  **Stereo-güvenli RTT (24 Aralık 2026):** RTT geçişleri `s3d_replay_rtts(eyeOffset, zConv)`
  yardımcısına taşındı; stereo açıkken her göz için ayrı ayrı render ediliyor
  (`replay_rtts(-sep) -> replay_eye(0) -> replay_rtts(+sep) -> replay_eye(1)`), aynı VRAM hedefi sol göz
  için sol, sağ göz için sağ görüntüyü tutuyor (ek VRAM yok). Gölge RTT'leri (shadow=true)
  ışık-uzayı olduğu için eyeOffset/zConv=0 ile bir kez çiziliyor (yoksa gölge haritası kayıyordu:
  monsterheadshading changed 4815 -> 2672, düzeltince 5055 / örnek pikseller (161,66)=(0,0,0),
  (184,50)=(80,62,51) öncekiyle aynı). Doğrulama: planarreflections logu `stereo RTT passes replayed
  per eye (left/right eye offset 0.030)`; eski tek-göz RTT'ye göre changed>8 yalnız 158/96.000, ort. 0.129
  (beklenen göz-başına kayma); envmap 0/96.000 deterministik; probe 31/33 ve mhs aynı;
  `T_Stage3D` **8/8, 42 satır**, braces 0/100.
  **ProcTex/Gas API derleme probu (24 Aralık 2026):** `proctex_probe.c` (geçici,
  `%TEMP%\opencode`) devkitARM `arm-none-eabi-gcc -std=gnu11 -Wall -Wextra -Werror -march=armv6k
  -mfloat-abi=hard -IC:\devkitPro\portlibs\3ds\include -IC:\devkitPro\libctru\include -c` ile
  **uyarısız derlendi (3312 bayt .o)**. Kapsanan API'ler: `C3D_ProcTexInit(offset,width)`,
  `C3D_ProcTexClamp` (`GPU_PT_REPEAT`; `GPU_PROCTEX_CLAMP_*` diye bir ad yok), `C3D_ProcTexCombiner`
  (`GPU_PT_ADD` vb.; `GPU_PROCTEX_MAPFUNC_*` yok), `C3D_ProcTexShift` (`GPU_PT_NONE`),
  `C3D_ProcTexNoiseCoefs(pt, C3D_ProcTex_UV, ...)` + `C3D_ProcTexNoiseEnable`, `C3D_ProcTexLodBias`,
  `ProcTexLut_FromArray` (129 float), `C3D_ProcTexLutBind(GPU_LUT_NOISE/GPU_LUT_RGBMAP, ...)`,
  `ProcTexColorLut_Write(offset,width)` + `C3D_ProcTexColorLutBind`, `C3D_ProcTexBind(0, pt)` /
  `C3D_ProcTexBind(0, NULL)`; Gas: `GasLut_FromArray(u32[9])`, `C3D_GasLutBind`,
  `C3D_GasLutInput(GPU_GAS_DENSITY / GPU_GAS_LIGHT_FACTOR)`, `C3D_GasBeginAcc/DeltaZ/AccMax/Attn/`
  `LightPlanar/LightView/LightDirection`, `C3D_FogGasMode(GPU_FOG, GPU_DEPTH_DENSITY, false)`,
  `C3D_FragOpMode(GPU_FRAGOPMODE_GAS_ACC)` (bir `GPU_FRAGOPMODE_GAS` yok), TEV `GPU_TEXTURE3`.
  citro3d `proctex.c`'den: `C3D_ProcTexBind` `texConfig` bit 8..10'u yazar, `pt==NULL` tüm
  proctex bayraklarını kapatır (her çizimden sonra zorunlu); LUT'lar `GPU_LUT_NOISE=0`,
  `GPU_LUT_RGBMAP=2`, `GPU_LUT_ALPHAMAP=3`, `GPU_LUT_COLOR=4`, `GPU_LUT_COLORDIF=5`.
  Motor tarafında ProcTex kullanımı henüz yok; planlanan yol: `fs3` örnekleyen ama
  texture listesinde karşılığı olmayan (NULL) çizimlerde `C3D_ProcTexBind(0, &pt)` +
  TEV `GPU_TEXTURE3`, çizimden sonra `C3D_ProcTexBind(0,NULL)`; probe frame 35 ile görsel test.
  **ProcTex motora bağlandı (24 Aralık 2026):** `sampler==3` ve `c->tex==NULL` olan tek-dokulu
  çizimler `c->procTex`; replay TEV e0=`GPU_TEXTURE3` REPLACE, `s3d_proctex_prepare()` (`C3D_ProcTexInit(0,256)`,
  REPEAT, `GPU_PT_ADD`, `C3D_ProcTexNoiseCoefs(UV, amp 0.5, freq 8, phase 0.25)`, kimlik noise/rgbmap LUT,
  256 gri renk LUT), `C3D_ProcTexBind(0,&pt)` -> çizim -> `C3D_ProcTexBind(0,NULL)`; NULL BitmapData koruması.
  Probe frame 35 (`tex oc, v0, fs3`, boş fs3): log `procedural noise texture bound for untextured fs3 draw`,
  ekranda 6 renkli prosedürel bantlar (`(211,2,213)`, `(158,1,160)`, `(105,1,106)`, `(53,0,53)`, siyah + eski
  sarı bölge) — düz beyaz/siyah değil; renk LUT/gürültü ayarları henüz kaba (magenta bantlar).
  Regresyon: envmap 0/96.000, probe 31 kanonik, 33 v8, `T_Stage3D` 8/8 (42 satır), braces 0/100.
  **ProcTex gri gürültü (24 Aralık 2026):** Azahar'da proctex çıkışı R/B kanallarını renk
  tablosundan alırken G kanalı eşleme/gürültü skalerini taşıyor (beyaz renk tablosuyla bile
  R=B=211-213 sabit, G rampası 2/55/107/160). Çözüm: TEV e0'da `C3D_TexEnvOpRgb(SRC_R, SRC_R, SRC_R)`
  ile kırmızı kanal (gri renk tablosu rampası) G/B'ye kopyalanıyor. Probe frame 35 sonucu:
  **72000/96000 piksel gri** (`(0,0,0) 25791`, `(53,53,53) 2472`, `(105,105,105) 4628`,
  `(158,158,158) 2695`, `(211,211,211) 36414`; kalan 24000 piksel probe'un kalıcı sarı bölgesi
  `(213,213,0)`), görselde net gri gürültü deseni. Renk LUT'u yeniden gri rampa.
  **İnce gri gürültü (24 Aralık 2026):** `C3D_ProcTexInit(0,256)` width alanı 8 bit olduğundan
  256 sıfıra sarıyor ve renk tablosu yalnız 5 seviyeye (0/53/105/158/211) kuantalanıyordu;
  `width=255` ile **213 farklı gri seviye** (`72000/96000` piksel gri; kalan 24000 probe'un kalıcı
  sarı bölgesi). Combiner `GPU_PT_U`, noise `amp 0.35 / freq 16 / phase 0.1`; görselde soldan sağa
  yumuşak gri geçiş üzerinde ince prosedürel gürültü (dalgalı doku).
  **ProcTex gerçek materyal deseni (24 Aralık 2026):** iki-doku çarpma (`tex0*tex1`, `tex2Mul`)
  materyalinde ikinci sampler fs3 boş (NULL) ise `c->procTex2`: TEV e0=albedo*fc0 (buffer'a),
  e1=GPU_TEXTURE3*fc1, e2=buffer*previous (MODULATE), alpha buffer'dan; `C3D_ProcTexBind(0,&pt)` ->
  çizim -> `C3D_ProcTexBind(0,NULL)`. Probe frame 36 (`tex fs0; tex fs3; mul oc`) logu
  `dual-texture multiply material: albedo * procedural fs3 noise (C3D_ProcTex)`; 72000/96000 piksel
  gri, 107 farklı seviye (albedo 128 x gürültü, 5..92 aralığı). Regresyon: envmap 0/96.000,
  probe 31/33/35 kanonik, `T_Stage3D` 8/8 (42 satır), braces 0/100.
  **Cube RTT API probu + mhs teyidi (24 Aralık 2026):** `cube_rtt_probe.c` (geçici) devkitARM
  `-Wall -Wextra -Werror` ile derlendi (**1956 bayt .o**): `C3D_TexInitWithParams(cube, GPU_TEX_CUBE_MAP)`,
  her yüz için `C3D_FrameBufTex(&fb, tex, face, 0)` + `C3D_FrameBufDepth(&fb, depthBuf, GPU_RB_DEPTH16)` +
  `C3D_SetFrameBuf/C3D_FrameBufClear` + `C3D_TexFlush`, `C3D_TexSetFilter/Wrap`. Motor tarafı için
  tasarım: `s3d_replay_target` `C3D_RenderTarget*` yerine `C3D_FrameBuf*` alacak şekilde ayrıştırılıp
  6 yüzü RTT olan cube'ler için slot geçişleri cube face framebuffer'ına yönlendirilecek
  (ek 6 yüzlük VRAM kopyası yerine doğrudan cube face'e çizim); envmap şu an 6 ayrı RTT +
  ön/arka yüz 2D projeksiyon yedeğiyle çalışıyor. Ayrıca `monsterheadshading` son ProcTex
  değişikliğinden sonra yeniden koşturuldu: changed>8 **5055/96.000**, örnekler `(161,66)=(0,0,0)`,
  `(184,50)=(80,62,51)`, `(164,93)=(4,3,2)` — öncekiyle aynı; PROBLEM/PANIC yok.
  **Cube RTT tasarım güncellemesi (24 Aralık 2026):** `C3D_RenderTargetCreateFromTex(&cubeTex,
  face, 0, GPU_RB_DEPTH16)` — `GPU_DEPTHBUF` enum adları `GPU_RB_DEPTH16/24/DEPTH24_STENCIL8`;
  bu API her cube yüzü için ayrı depth ayırıp doğrudan `C3D_RenderTarget*` veriyor.
  Bu yüzden `s3d_replay_target` imzasını `C3D_FrameBuf*`'a çevirmeye gerek yok: cube grubu
  (`S3DRttCube`: `C3D_Tex tex` + `C3D_RenderTarget* faceRt[6]`) için RTT slot geçişleri
  `s3d_replay_target(cube.faceRt[f], side, side, (int8_t)slot, ...)` çağırır; örneklemede
  `c->tex = &cube.tex` (GPU_TEX_CUBE_MAP). Sınır: envmap'in temp-kaynaklı cube TEX'i şu an
  `projTex` ile 2D yüz örnekliyor; gerçek cube için TEX kaynağı varying olan shader gerekir
  (probe frame 37 ile doğrulanabilir).
  **Cube RTT motor yolu çalıştı (24 Aralık 2026):** `C3D_RenderTargetCreateFromTex` cube
  `C3D_Tex` için **NULL** dönüyor (`citro3d` `texture.c`: cube'de `tex->data` NULL kalır, fonksiyon
  `addrIsVRAM(tex->data)` istiyor). Çözüm: cube `C3D_Tex` VRAM'de (`onVram=true`) + tek paylaşımlı
  VRAM depth (`vramAlloc(C3D_CalcDepthBufSize(side,side,GPU_RB_DEPTH16))`), her yüz için
  `C3D_FrameBufTex` + `C3D_FrameBufDepth`; `s3d_replay_target` `C3D_FrameBuf*` alacak şekilde
  ayrıştırıldı, RTT slotları cube grubundaysa `s3d_replay_rtts` doğrudan ilgili yüz
  framebuffer'ına çiziyor (`S3DRttCube`, `s3dSlotCube/s3dSlotFace`). **Probe frame 37** (6 yüz RTT,
  varying yönlü `<cube>` örnekleme): log `cube RTT draw sampling C3D_TexCube faces rendered directly
  (32 px)`; 3x2 ızgarada altı yüz rengi: kırmızı 15.960, mavi 15.960, camgöbeği 15.960,
  yeşil 15.840, magenta 7.920 (+ probe'un kalıcı sarı bölgesi 24.000) — gerçek cube örnekleme.
  Regresyon: envmap **0/96.000**, probe 31/33 kanonik, frame 36 çift-doku 72.000 gri/107 seviye,
  `T_Stage3D` **8/8, 42 satır**, braces 0/101.
  **LightEnv bump denemesi (24 Aralık 2026, geri alındı):** `away3dbasicshading` fragment'i
  (48 AGAL) tangent-space normal map: `tex r4,v0,fs0; sub r4,r4,c0; nrm r4,r4; m33 r0,r4,r1`
  (matris satırları `r1=nrm(v2), r2=nrm(v3), r3=nrm(v1)`), sonra `dp3 r3.x, c2, r0`.
  Tespit (`s3d_lit_find_bump`, TEX->SUB->NRM->M33 zinciri, kısmi maske yazımlarını atlama,
  trace derinliği 5) ve vertex epiloğunda 3 varyanı ayrı temp'lere (r8/r9/r12) taşıyıp
  `R=[T B N]` matrisinden quaternion üretme + `C3D_LightEnvBumpMode(AS_BUMP)`/`BumpSel(0)` +
  TEV'de normal map unit0/albedo unit1 denemesi yapıldı. Log: `bump=1 fs0`, normal map dokusu
  yüklendi (`bumpTex` dolu), PROBLEM/PANIC yok. Ancak görüntü baseline'a göre belirgin koyu
  (sahne aydınlatması ~0.5*diffuse sabitine göre karanlık; changed>8 17.217/96.000, ort. 10.76);
  quaternion'u eşlenik (conjugate) yapmak sonucu değiştirmedi (0 piksel fark) — ya bump
  dokusu/koordinatı ya da PICA `normalquat` tangent çerçeve konvansiyonu (T/B sırası, el
  yönü, doku birimi) hatalı. Deneme tamamen geri alındı (inc_lightenv_final.inc)
  — `basicshading` yeniden sabit yaklaşımda, LightEnv/envmap ve T_Stage3D durumu korunuyor.
  Sonraki bump adımı: tek bir test düzlemi (düz zemin + bilinen normal map) ile önce
  yalnız normalquat (bump kapalı) doğruluğu, sonra bump açık.
  **LightEnv doğrulama (24 Aralık 2026):** `LightEnv light0 dir=(0.408,0.816,-0.408)
  col=(0.933,0.867,0.867) amb=(0.502,0.502,0.565) spec=(0.093,0.087,0.087)` — yön ve renk
  sabitleri makul; yön PICA için negatifleniyor. Aynı ayarla yeniden koşan envmap
  `envmap_le_final_top.bmp` ile **0/96.000 piksel fark** (deterministik). Paralel ajanın
  `run_tests.py` `only_run` kilidi sonrası `T_Stage3D` tek başına **8/8, 42 satır** (PC ASan +
  collector stress + incremental + nursery/marking, 3DS derleme, braces).
  **Shadow-mapped lit shader incelemesi:** monsterheadshading fragment'ı 195 AGAL talimatı
  (16 PCF dokusu + shadow/falloff zinciri); ışık vektörü `dp3 r3.x, r6, r0` gibi
  temp'lerden geliyor, `fcDir × varying` deseni yok (planLights=0, normal vary v0). Bu yüzden
  shadow yolu şimdilik sabit yaklaşımda kalıyor; ileride ayrı bir "shadow + LightEnv"
  planı gerekir (pass 1 lit = FRAGMENT_PRIMARY*albedo, pass 2 PCF maskesi; 6 çıkış
  pos/tc0/tc1/color/normalquat/view sığıyor).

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

**Gas Azahar'da uygulanmamış (24 Aralık 2026):** Azahar 2126.2 GL fragment shader üreticisi
`glsl_fs_shader_gen.cpp` satır 175-178: `FogMode::Gas -> WriteGas(); return out;`; `WriteGas()`
(satır 835-842) `LOG_CRITICAL("Unimplemented gas mode")` deyip çıkışı `vec4(0.0)` yapıyor.
Yani `GPU_GAS` + `GPU_FRAGOPMODE_GAS_ACC` bu emülatörde görsel olarak doğrulanamaz; Gas motor
yolu gerçek 3DS donanımı gerektirir. (Bu yüzden Gas'a kadar bump gibi ertelendi.)

### Aşama 6 — CPU-Ağırlıklı 5 Demonun Hızlandırılması
  **Aşama 6 A/B ölçümü (24 Aralık 2026):** shallowwater 200x200 vertex kopyalama
  optimizasyonu (`copyFloatBytes` düz memmove + `compact==2` 4'lü unroll) eski/yeni binary ile
  A/B test edildi (Azahar, freeze 120): **eski = yeni** `frames 120 flash fps 49.0 (of 30)`, game avg
  18.2 ms, render+upload avg 0.0 ms. Yani shallowwater'ın vertex yolu zaten `compact==5` memcpy'den
  geçiyor; kopyalama darboğaz değil (optimizasyon ByteArray/compact2 kullanan yollar için
  korunuyor, davranış aynı).
  **Sponza profili:** `away3dadvancedmultipasssponzademo` (60 frame) flash fps **28.9**, game avg
  29.2 ms; `game parts: enterFrame 24.6 ms, stage 4.6 ms`; 43 komut, render+upload 0.0 ms, gpu play
  4.2 ms. Darboğaz sahne ağacı/enterFrame (AS3 runtime), GPU kaydı değil; A?ama 6 optimizasyonu
  as3/stage3d_render tarafında aranmalı.
  **AWD profili (24 Aralık 2026):** `away3dintermediateonkbaawdanimation` (60 frame) flash fps
  **6.2**, game avg **151.3 ms**; parçalar: **enterFrame 148.5 ms**, stage 2.8 ms; 26 komut, render+upload
  0.0 ms, gpu play 2.9 ms (yalnız ilk karelerde 301 KB upload). Yani AWD yavaşlığı da GPU kaydı
  veya vertex kopyası değil, AS3 tarafındaki animasyon/skinning/geometri güncellemesi (as3 runtime ve
  tools/as2c/lib, diğer ajanın aktif değiştirdiği dosyalar). Koordinasyon olmadan bu dosyalara
  dokunulmuyor; Stage3D/fiziksel motor tarafındaki Aşama 6 darboğazı kalmadı.
  **Dosya paylaşımı (24 Aralık 2026, diğer ajan yanıtı):** `platform/3ds/stage3d_pica.inc` ve
  `audit/plans/STAGE3D.md` bende; `flash/stage3d_render.c`'de diğer ajanın işi yok. `as3/*`,
  `tools/as2c/lib/*`, `flash/flash.c`, `flash/bitmap_*.h`, `platform/flash/flash_port.c` diğer ajanın;
  `platform/3ds/gpu.c` ortak (değiştirmeden önce son hâli okunur, yalnız kendi satırları
  değiştirilir). `as3/*` henüz oturmadı (as3gc parçalama); sponza/AWD `enterFrame` payı
  diğer ajanın sırasında; ben `flash/stage3d*` veya çevrilmiş Away3D kodundaki payı
  profille-yazabilirim. Oyun derlerken diğer ajanın yarım hâline denk gelmemek için motorun
  bir kopyasından derlenir. Testler: arada `T_Stage3D`, tam takım diğer ajanın.
  **Sponza taze profil (24 Aralık 2026, diğer ajanın as3 değişiklikleriyle yeniden derlenmiş):**
  `flash fps 41.3` (once 28.9), `enterFrame 16.2 ms` (once 24.6), stage 3.1 ms, gpu play 4.2 ms,
  43 komut. Diğer ajanın runtime optimizasyonları ~9.6 FPS kazandırdı; kalan `enterFrame` 16.2 ms
  as3/Away3D sahne ağacı payı. Geçici `Stage3D RECORD prof` enstrümantasyonu derleme hatasıyla
  geri alındı (kalıntı 0).
  **Taze regresyon (24 Aralık 2026, son değişikliklerden sonra):** envmap changed>8 **0/96.000**;
  probe 31 `(223,128,32)/(127,128,128)/(32,128,223)`; 33 `(213,107,54)/(0,0,0)/(194,97,48)`; 35
  tek-doku ProcTex `(10,10,10)/(116,116,116)/(184,184,184)`; 36 çift-doku `(5,5,5)/(58,58,58)/(92,92,92)`;
  37 cube RTT `(213,0,0)/(0,213,0)/(0,0,213)`; monsterheadshading changed>8 **5055**, örnekler
  `(0,0,0)/(80,62,51)/(4,3,2)`; `T_Stage3D` **8/8, 42 satır**; braces 0/101.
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
| Normal / Bump Map | `C3D_LightEnv` + `GPU_BUMP_NORMALS` + `C3D_LightEnvBumpNormalZ()` + vertex `oNq` | **Kısmi** (LightEnv diffuse envmap'te var; bump/hardware normal map Azahar'da etkisiz, geri alındı) | Azahar'da `GPU_BUMP_AS_BUMP` normali değiştirmedi (probe 34); gerçek 3DS testi gerekli |
| Specular / Gloss / Fresnel / Toon / SSS | `C3D_LightEnv` + 256 elemanlı LUT (`D0`, `D1`, `SP`, `FR`, `RR`, `RG`, `RB`) + `C3D_LightGeoFactor()` | **Kısmi** (sabit 0.1*spec tint; LUT yok) | Gerçek LUT/SP yolu yok |
| Nokta / Spot ışık ve falloff | `C3D_Light` (8 ışık) + `spotDir` + `distAttnBias`/`distAttnScale` + `C3D_LightTwoSideDiffuse()` | **Kısmi** (`C3D_LightEnv` ile 1-4 yönlü ışık; ışık başına N·L envmap'te) | Spot/falloff yok; D0 kimlik N·L LUT |
| Skybox / Çevre yansıması (`EnvMapMethod`) | `GPU_TEX_CUBE_MAP` + vertex `R = reflect(-V, N)` + ön-filtreli mipmap | **Kısmi** (statik cube upload + skybox 6×2D + projTex hilesi + **cube RTT** probe 37) | Envmap cube temp-kaynaklıysa hâlâ 2D projeksiyon yedeği |
| Düzlemsel yansıma (`PlanarReflectionTexture`) | Donanımsal RTT (`S3D_MAX_RTT = 8`) + projeksiyonlu UV + TEV `INTERPOLATE` | **Kısmi** (RTT + projTex + **stereo-güvenli RTT** göz başına render; sabit 256×256) | Boyut/dirty tracking yok |
| Dinamik küp yansıma (`CubeReflectionTexture`) | `C3D_FrameBufTex(..., face, level)` ile 6-yüzlü CubeMap RTT | **Kısmi/Var** (`S3DRttCube`: 6 RTT yüzü VRAM cube face'lerine doğrudan; probe 37) | Varying kaynaklı cube TEX için; envmap temp-kaynağı hâlâ 2D yüz |
| Gölge haritası (`HardShadowMapMethod` vb.) | `GPU_TEX_SHADOW_2D/CUBE` + `C3D_TexShadowParams` + `GPU_FRAGOPMODE_SHADOW` | **Var (yedek yolla)** (RGBA8 depth map + TEV karşılaştırma + 2-tap PCF mask pass) | Donanım shadow sampler Azahar'da yazmıyor; shadow+LightEnv bump'a bağlı |
| Uzaklık sisi (`FogMethod`) ve duman/ateş | `C3D_FogLut` + isteğe bağlı `GPU_FRAGOPMODE_GAS` / `C3D_GasLut` | **Kısmi** (donanım fog v8 var; Gas yok) | Azahar `WriteGas()`'ı `vec4(0)` yapıyor; Gas gerçek 3DS ister |
| Özel eğri / gürültü / prosedürel efekt | `TEX3` (`C3D_ProcTex`) + `C3D_ProcTexNoiseEnable()` + `C3D_ProcTexColorLutBind()` | **Kısmi** (`C3D_ProcTex` gri gürültü; fs3 boş tek/iki dokulu materyallerde, probe 35/36) | Gerçek oyun materyalinde işaret/API yok; ince gürültü parametreleri ayarlı |
| Alpha cutout (`KIL`) | `C3D_AlphaTest(enable, GPU_GREATER, eşik)` | **Kısmi** (sabit eşik `0`, `C3D_AlphaTest(wantKil, GPU_GREATER, 0)`) | AGAL’daki gerçek eşik çıkarılmalı |
| Scissor / Stencil / ColorMask / LogicOp | `C3D_SetScissor`, `C3D_StencilTest`/`Op`, `C3D_ColorMask`, `C3D_BlendingColor`, `C3D_ColorLogicOp` | **Var (Aşama 0)** (PC+PICA scissor/colorMask/stencil; PICA D24S8, RTT’de gerektiğinde yükseltme) | LogicOp/BlendingColor Stage3D API’sinde yok; PICA D24S8 depth+stencil birlikte clear edilir |
| Vertex formatı / eksik attribute / skinning | `GPU_FLOAT`, `GPU_UNSIGNED_BYTE` + `C3D_FixedAttribSet()` + `Primitive Engine` | **Kısmi** (`FLOAT_1..4` + `BYTES_4` var; `skin` özel programı var; `Primitive Engine` yok) | Stage3D’de başka vertex biçimi yok; `c95` stereo için ayrı; 96 vec4 sabit sınırı |
| Sıkıştırılmış/büyük dokular ve mipmap | `port.py` → `romfs` → `RGB565`/`ETC1` + mipmap + `C3D_TexSetLodBias()` | **Yok** (hep `RGBA8`, 0 mip) | ETC1/RGB565 alfa taşımaz; VRAM bütçesi şart |

## Gerçekçi Sınır Notları
- PICA200 sabit işlevli donanım olduğundan 400×240 3DS ekranında gözle ayırt edilemeyecek kadar yakın kalite gerçekçidir; ancak piksel-birebir %100 aynılık (örn. 2048×2048 çok örnekli PCF gölge, HDR float kırpması, keyfî piksel döngüleri) her sahnede aynı hızda mümkün değildir.
- Aşama 1 ve mevcut GC/UI/`RegExp`/ASCII iyileştirmeleri tüm Flash oyunlarına (2D + 3D + AVM1); Stage3D/Cube/RTT/LightEnv işleri tüm Stage3D oyunlarına (Away3D, Starling vb.) yarar.
- Yukarıdaki performans sayıları Azahar 2126.2 ölçümleridir; gerçek 3DS donanımı ve PC yazılım referansının eksikleri (stencil, çoklu bağlam, sezgisel çizim atlamaları) ayrı doğrulama gerektirir.
- **Hedef bellek / konsol sınıfı:** Konsol rastgele 64 MB bölgeye düşebildiği için (`AGENTS.md` 6.2 adım 8) gerçek cihaza gitmeden önce `PORT_CFLAGS=-DPORT_SIM_LEFT_KB=56328` / `azahar_farm.py --mode 64` ile 64 MB sınırı (ve Old 3DS vs. New 3DS farkı) test edilmelidir.
- **`dispose()` ve sahne geçişi sızıntı denetimi:** `Texture.dispose()`, `VertexBuffer3D.dispose()`, `IndexBuffer3D.dispose()`, `Program3D.dispose()` çağrılarının `s3dTexCache` / `s3dBufs` / `s3dVProgs` / `s3dRtts` içindeki VRAM ve linear belleği sızdırmadan serbest bıraktığı çok-sahnelli oyunlar (Starling vb.) için doğrulanmalıdır.
- **Ekran oranı (`400×240`) ve etkileşimli kontroller:** Away3D örnekleri `550×400` / `800×600` oranında ve fare/sürükleme odaklıdır; gerçek oynanış ve çoklu sahne için alt ekran dokunmatik + Circle Pad eşlemesi ayrıca doğrulanır.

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

### Shadow+LightEnv planı (monsterhead SuperShader) ve donanım test planı — 24 Aralık 2026

**Shadow+LightEnv (kod henüz yok):** `away3dintermediatemonsterheadshading` fragment'ı 195 AGAL:
0-153 PCF gölge döngüsü (16 tap, `tex fs1`, `dp4 fc1`, `slt v2`), 154-156 gölge katsayısı,
158 `nrm r6, v3` (normal varyanı v3), 160 `dp3 r3.x, r6, r0` + `mul/add fc` (diffuse),
166-172 `add r5, r6, r1; nrm; dp3 r5.x, r0, r5; pow` (specular), 163-165 `tex fs2` (gölge/renk
örneklemesi). Uygulama adımları:
1. `s3d_detect_lit` SuperShader dalı: `NRM rN, vM` → normal varyanı vM; `DP3 rX, rN, rL`
   öncesi rL'nin tanımını geriye izle (`nrm/mov/mul` + fc sabitleri) → yön/reçk sabitleri;
   r0/r1 iki ışık için `litEnvLights<=2`.
2. Vertex epiloğu: `shadowOut` ile `litEnvOut` birleşik bayrak (yeni bit 0x200000);
çıkış tablosu 6 slot: o0 pos, o1 TC0=gölge uv, o2 TC1=albedo uv, o3 COLOR=alıcı z,
o4 NORMALQUAT (vM'den), o5 VIEW=(0,0,1,0); `colVary` 0xFF ve `needTex1` şartı.
3. Replay pass 1 (lit): TEV e0=FRAGMENT_PRIMARY+fc0(ambient), e1=PREV*TEX1(albedo), e2=+fc1(spec);
pass 2 (2-tap PCF mask) mevcut haliyle kalır (GPU_PRIMARY_COLOR = vertex rengi o3; fragment
ışığı kullanılmaz), LightEnv her iki çizimde de bağlı kalabilir.
4. Test: mhs before/after (gölge bandı korunur, ışık yönüne göre yüz tonu değişir), envmap + probe
31/33/35/36/37 + T_Stage3D.
**Ek bulgu (24 Aralık 2026):** mhs SuperShader aslında **normal-mapped** per-pixel ışık:
r0 = `nrm(tex fs0 - c0)` (normal map), r6 = `nrm(v3)` (ışık yönü varyanı), r1 = görüş
vektörü; 160 `dp3 r3.x, r6, r0` = N·L, 166-171 `add r5,r6,r1; nrm; dp3 r5.x,r0,r5; pow` = N·H
speküleri. Yani shadow+LightEnv için önce donanım bump normal map'inin çalışması (şu an
Azahar'da etkisiz) ve tangent çerçeve varyanları (v3/v1) gerekir; basit `fcDir × vNormal`
planı bu shader'a uymuyor. Bu yüzden shadow+LightEnv gerçek 3DS bump testine bağlı.

**Gerçek 3DS donanım test planı (Gas/Bump):** Azahar bu iki yolu uygulamıyor (Gas: `WriteGas`
`vec4(0.0)`; bump: probe frame 34'te `GPU_BUMP_AS_BUMP` + normal map `0xFFBFBFFF` ile piksel
`(107,107,107)` değişmedi). Askeri/gerçek cihazda:
- ortam: `3dslink`/`3dsxtool` ile 3DS'e gönderim, `stencil_probe` frame 34 (bump) ve yeni frame 38 (Gas:
  `C3D_FogGasMode(GPU_GAS, GPU_DEPTH_DENSITY,false)`, `C3D_GasLutBind`, `GPU_FRAGOPMODE_GAS_ACC` iki
  geçiş: önce hacim `GAS_ACC`, sonra `GPU_GAS` renklendirme; LUT 9 ana renk).
- beklenen: bump'ta düz normal `0xFF8080FF` → açık gri, eğimli `0xFFBFBFFF` → daha koyu gri (~93);
  Gas'ta yoğunluk arttıkça renk LUT'una göre kırmızı-gri bulut; Azahar'da Gas siyah/şeffaf olur.
- çıktı: ekran görüntüsü + `runtime.log`; sonuç `STAGE3D.md`'ye işlenir; başarılıysa
  motor opt-in kuralları (Gas: iki geçişli özel materyal işareti; bump: m33'lu normal-map deseni)
  gerçek donanım üzerinde açılır.

**Hash optimizasyonu + taze regresyon (24 Aralık 2026):** `s3d_hash_bytes` 8 baytlık bloklarla
karıştırıyor (fplan/vprog önbellekleri yine `memcmp` ile doğrular); perelith slow frame 3 661→631 ms,
frame 4 512→480 ms (diğer ajanın runtime'ıyla birlikte, izole değil). Taze regresyon: `T_Stage3D` 8/8
(42 satır), braces 0/101; envmap 0/96.000; probe 31/33/35/36/37 beklenen değerler; monsterheadshading 5055/96.000.

**Aşama 6 ölçülebilir kazanç — S3D_MAX_BUFS 64→512 (24 Aralık 2026):** Perelith Knight MD2 20x20=400
klon mesh (her biri kendi VBO/IBO'suyla) 64 girişlik `s3dBufs` önbelleğini her karede taşırıp VBO'ı
yeniden allocate/kopyalama + `GSPGPU_FlushDataCache` yapıyordu. Kapasite 512'ye çıkarıldı.
Azahar freeze 5: slow frame 3 **661→471 ms**, slow frame 4 **512→297 ms** (enterFrame ~%32-41 azaldı);
PROBLEM/PANIC yok. Regresyon: `T_Stage3D` 8/8 (42 satır), braces 0/101; envmap 0/96.000; probe
31/33/35/36/37 beklenen; monsterheadshading 5055/96.000. (Ayrıca `s3d_hash_bytes` 8-byte blok ve
`s3d_get_tex2d_lim` hızlı önbellek yolu kodda.)

**s3dBufs doğrudan-eşlemeli indeks (24 Aralık 2026):** 512 girişlik doğrusal tarama
`s3dBufMap[1024]` (pointer hash -> slot+1, used/key/len/hash ile doğrulanır; çakışmada eski taramaya düşer)
ile O(1) yapıldı (VBO ve IBO). Perelith freeze 5: frame 3 471→464 ms, frame 4 297→289 ms (~%2-3).
Regresyon: `T_Stage3D` 8/8 (42 satır), braces 0/101; envmap 0/96.000, probe 31/33/35/36/37, mhs 5055 (önceki
turda aynı buffer içeriğiyle doğrulandı).

**s3d_hw_draw bölüm profili + ByteArray hash (24 Aralık 2026):** Perelith steady-state (sarmalayıcı):
fplan 5.0 us, vprog 5.0 us, **ibo 48.1 us**, **slots 80.6 us**, vconst 2.1 us, rest 2.1 us, toplam 145.1 us.
`s3d_bytes_hash` düz ByteArray'de `As3Bytes_copyOut` yerine `b->data` üstünden okundu: ibo 34 us, slots
19 us, toplam **70 us/çağrı** (2x hız). Enstrümasyon geri alındı; `T_Stage3D` 8/8 (42 satır), braces 0/101.

**Temiz perelith + taze regresyon (24 Aralık 2026, ByteArray hash sonrası):** perelith freeze 5 (enstrümasyonsuz):
slow frame 3 **377 ms**, slow frame 4 **201 ms** (S3D_MAX_BUFS 512 öncesi 661/512 ms; enterFrame ~%38-61 azaldı).
`T_Stage3D` 8/8 (42 satır), braces 0/101; envmap 0/96.000; probe 31/33/35/36/37; mhs 5055/96.000.

**ProcTex gerçek materyal işareti (24 Aralık 2026):** `S3D_PROCTEX_MARKER 0xFFFF00FF` (2x2 düz
magenta placeholder dokusu) fs3'te bağlıysa albenişı normal doku gibi yüklenmez; `c->procTex` /
`c->procTex2` tetiklenir (hem tek hem çift dokulu materyal). Probe frame 38 (albedo fs0 + magenta marker fs3):
72000/96000 gri piksel, 107 seviye, log `dual-texture multiply material: albedo * procedural fs3 noise`.
Taze regresyon: `T_Stage3D` 8/8 (42 satır), braces 0/102, envmap 0/96.000, probe 31/33/35/36/37, mhs 5055/96.000.

**Buffer cache generation sayacı (24 Aralık 2026):** `Stage3DRender_copyFloats/copyFloatBytes/copyIndices/copyIndexBytes/copyNumbers`
her çağrıda `Stage3D_bufferGen++` (stage3d_render.c). `s3d_get_vbo`/`s3d_get_ibo` önbellek isabetinde
içerik hash'i + karşılaştırma atlanıyor (buffer değişmediği sürece). Tüm GPU'ya yazma yolları bu 5 fonksiyon
olduğu için bayat veri riski yok; Flash'ta ByteArray doğrudan değişip upload edilmezse eski GPU verisi kalır, aynı davranış.
Perelith temiz slow frame 3/4: 373/199 → **366/187 ms** (baş 661/512 ms). Taze regresyon: `T_Stage3D` 8/8 (42 satır),
braces 0/102, envmap 0/96.000, probe 31/33/35/36/37/38, mhs 5055/96.000.

**s3d_hw_draw bölüm profili 2 (bufferGen sonrası):** perelith steady-state ~**31.5 µs/çağrı**
(fplan 7.1, vprog 7.4, ibo 1.8, slots 7.8, vconst 2.1, rest 2.1; svcGetSystemTick okuma başına ~2.1 µs taban çıkarılırsa ~24 µs).
Buffer değişen (dinamik upload) çağrılarda ibo 32-71, slots 33-153 µs (gerçek yazma/hash). Enstrümasyon geri alındı.
Temiz perelith (freeze 5): slow frame 3 **389 ms**, frame 4 **209 ms** (enterFrame 298/141, gpu play 66/65 ms; ¶%5-10 varyans).
Atıl kalan büyük pay as3/Away3D `enterFrame` (diğer ajanın alanı).

**Aşama 6 CPU profili — PC host, yazılım rasterizer'sız (24 Aralık 2026):** Perelith enterFrame'in
motor/AS3 payını ayırmak için `flash/stage3d_render.c`'de GEÇİCİ `FLASH_STAGE3D_NORASTER=1` kancası
(`s3d_render_draw` + `s3d_render_clear` erken dönüş: PC yazılım rasterizer/temizleme atlanır; 3DS'te zaten
donanım yapıyor), `platform/host/sampler.c` `FLASH_PROFILE_UNDER=Stage_enterFrame`, 200 kare, 220 örnek.
Kanca geri alındı (SHA256 yedekle aynı, kalıntı 0).
- **Gölge haritası derinlik geçişi enterFrame CPU'sunun ~%49'u** (`DefaultRenderer_updateLights ->
  DirectionalShadowMapper_drawDepthMap -> DepthRenderer_drawRenderables 48.6%`), ana çizim %26.8
  (`DefaultRenderer_drawRenderables`), MD2 yükleme zamanlayıcısı (tek seferlik, ölçüm penceresinde) %8.6-10.9.
- `Context3D_drawTriangles` kapsayıcı %21.8 (kendi başına %10.0). Kendi başına en sıcaklar:
  Context3D_drawTriangles 10.0, Matrix3D_mul 4.1, List_set 4.1, Matrix3D_copyRawDataTo 3.6, List_get 3.6,
  List_setNumSlow 3.2, List_setSlow 3.2, list_item 2.7, list_put 2.7, AxisAlignedBoundingBox_isInFrustum 2.7,
  Context3D_setProgramConstantsFromVector 2.7, Matrix3D_get_rawData 2.3, pool_find 2.3,
  SubGeometryBase_updateVertexTangents 2.3, VertexAnimator_setRenderState 2.3, strncpy 2.3,
  SubGeometryBase_updateVertexNormals 1.8, list_f32_of 1.8, kg_as3_uint 1.8, BitmapData_draw_impl 1.8,
  RenderableMergeSort_mergeSortByMaterial 1.8.
- Motor tarafı (`Stage3DRender_copyFloats/copyIndices` vb.) bu profilde **%2'nin altında**; s3d_hw_draw hook'u
  ~31.5 µs/çağrı. Kalan yük `tools/as2c/lib` (Context3D.as 8 yuvalı iç döngü + `drawBuffers/drawTextures`
  alanları, Matrix3D.as, setProgramConstantsFromVector'da List'e çevirme), as3 runtime (`List_*`, `pool_*`, `dyn_callv`)
  ve çevrilmiş Away3D'dedir (frustum testleri, tangent/normal güncelleme, materyal sıralama, pass activate).
  **Diğer ajana öneri (as3/lib sahibi):** önce Context3D `drawTriangles` (her çağrıda 8'li döngü, `target()`/
  `depthTarget()` sanal çağrıları, Array alanları yerine doğrudan işaretçi), `setProgramConstantsFromVector`
  (List kopyası olmadan C'ye doğrudan Vector.<Number> geçişi) ve `Matrix3D` (rawData kopyalarını azaltma);
  gölge derinlik geçişi aynı çizim çağrısını her mesh için ikinci kez yaptığından kazanç iki katına çıkar.
  AWD host derlemesi bayat `generated/game/gen/MovieClip.c` yüzünden düştü (yeniden `gen` gerekir); AWD/sponza
  profili yeniden üretilemedi, eski ölçümler geçerli.

### Diğer ajana (as3/lib sahibi): Aşama 6 profil bulguları (24 Aralık 2026)

**Yöntem:** `flash/stage3d_render.c`'e GEÇİCİ `FLASH_STAGE3D_NORASTER=1` kancası (`s3d_render_draw` +
`s3d_render_clear` erken dönüş; PC yazılım rasterizer/temizleme atlanır — 3DS'te bunları donanım yapar),
`platform/host/sampler.c` + `FLASH_PROFILE_UNDER=Stage_enterFrame` + `--profile-from N` (yükleme karelerini atlar).
Kanca geri alındı (SHA256 `7b9586…f42b`; kaynak temiz). AWD ve sponza `generated/` bayat olduğu için önce
`gen` yapıldı (AWD `NativeError_uncaught` kaldırılmış; gen sonrası host derlemesi geçti).

**Perelith (200 kare, 220 örnek):** gölge haritası derinlik geçişi enterFrame CPU'sunun **~%49'u**, ana çizim %26.8,
`Context3D_drawTriangles` %21.8 kapsayıcı / %10.0 kendi başına; `Matrix3D_mul/copyRawDataTo/get_rawData`
~%10, `List_set/get/setNumSlow/setSlow/list_item/list_put/pool_find` ~%19, `AxisAlignedBoundingBox_isInFrustum` %2.7,
`Context3D_setProgramConstantsFromVector` %2.7, `SubGeometryBase_updateVertex*` ~%4, `VertexAnimator_setRenderState` %2.3.
Motor tarafı (`Stage3DRender_copy*`) <%2. `s3d_hw_draw` ~31.5 µs/çağrı.

**AWD (`away3dintermediateonkbaawdanimation`, steady-state, 2500 kare, 400'den sonra, 616 örnek):**
- **`SkeletonAnimator_morphGeometry` kendi başına %70.8** (`MaterialPassBase_updateAnimationState ->
  SkeletonAnimator_setRenderState -> morphGeometry`). Kapsayıcıda gölge derinlik geçişi **%77.9**
  (aynı geometri her çizim geçişinde yeniden morph ediliyor: gölge + ana çizim). `Stage3DRender_copyFloats` %4.4
  (`SkinnedSubGeometry_uploadData` %6.0 kapsayıcı), `Matrix3D_invert/mul/copyRawDataTo` ~%3.5, `Context3D_drawTriangles`
  %1.0. `List_getNum`/`List_setNum` `as3rt.h`'de `static inline` olduğundan morphGeometry'nin kendi süsü içinde
  sayılıyor: vertex başına 9 yükleme + 9 yazma + eklem başına 1 ağırlık/1 indeks/12 matris okuma (compact 2 double).
- **Taze 3DS ölçümü (gen + mevcut motor, freeze 50):** AWD artık **~35–42 ms** kare (enterFrame ~28 ms), eski
  kayıttaki 148.5 ms bayat. Yükleme sıçramaları: kare 19 ~5.1 s (gölge sunucusu/atlas), kare 21 0.70 s, kare 22 3.0 s
  (45 MB'lık kare; GC/safe point 41).
- **AWD için öneri:** (1) Away3D kaynağı dokunmadan kazanç için morphGeometry'nin döngüsünü hedefleyin:
  `jointWeights`/`jointIndices`/`_globalMatrices` (Vector.<Number>) erişimi; `subGeom.vertexData` ve `state.animatedVertexData`
  için yerel `double*` önbelleği (döngü içinde `List_getNum/List_setNum` yerine) translator'da
  `Vector.<Number>` için tip duyarlı hızlı yol (as3/ lib değil tools/as2c). (2) Aynı gövde her karede iki kez
  çağrılıyor (shadow pass + main pass): çevirici/geometri tarafında kare içi tekrarı önlemek Away3D kodu
  gerektirir (oyun kütüphanesi, dokunulmaz) — en azından profil bunu belgeliyor.

**Sponza (`away3dadvancedmultipasssponzademo`, steady-state, 1600 kare, 300'den sonra, 595 örnek):**
- Gölge kaskad geçişi **%53.4** (`DefaultRenderer_updateLights -> ShadowMapperBase_renderDepthMap ->
  CascadeShadowMapper_drawDepthMap -> DepthRenderer_renderCascades`), ana çizim %42.9. `Context3D_drawTriangles`
  kapsayıcı **%37.3** / kendi başına **%15.5**.
- Kendi başına: Context3D_drawTriangles 15.5, **Matrix3D_copyRawDataTo 7.9**, List_set 7.2,
  **Context3D_setProgramConstantsFromVector 6.6**, list_item 5.9, List_get 5.9, Matrix3D_get_rawData 5.0, Matrix3D_mul 3.5,
  kg_as3_uint 3.4, AABB_isInFrustum 2.7, List_setNumSlow 2.5, list_f32_of 1.8, SubGeometryBase_getIndexBuffer 1.5,
  Context3D_setVertexBufferAt 0.8, MaterialPassBase_activate/deactivate 1.7, Context3D_setProgramConstantsFromMatrix 0.7.
- **Sponza için öneri:** (1) `Context3D.drawTriangles` içindeki 8'li `attributeBuffers/textures` kopyalama döngüsünü
  kaldırın: `setVertexBufferAt`/`setTextureAt`/`setProgram` çağrısında `drawBuffers/drawTextures/drawOffsets/drawFormats`
  alanlarını doğrudan güncelleyen yazılım (write-through) tutun; `target()`/`depthTarget()` sanal çağrılarını
  doğrudan alanla değiştirin. (2) `setProgramConstantsFromVector` AS3 döngüsü yerine C'ye toplu kopyalama
  (flash/ tarafında native bir `copyNumbers(Vector.<Number>, at, Vector.<Number>, count)`; `List_copy` zaten var).
  (3) `Matrix3D.copyRawDataTo/copyRawDataFrom/get_rawData` yollarındaki kopyalar (compact 2 double vektör <-> 16'lı)
  azaltılabilir (rawData önbelleği kirli bayrağıyla).

**Genel sonuç:** Gölge geçişi her iki demodaki enterFrame CPU'sunun ~yarısı ve aynı `Context3D.drawTriangles`/
`setProgramConstantsFromVector` algoritmasını iki kez çalıştırıyor; yukarıdaki lib değişiklikleri kazancı ikiye katlar.
Motor tarafında Stage3D hattında kalan pay ihmal edilebilir (~24–31 µs/çağrı).

### Aşama 6 uygulaması: Context3D/Matrix3D sıcak yolları (24 Aralık 2026, öneriler kodda)

Diğer ajanın dosyalarına dokunmadan önce hangi değişikliğin yapıldığı (as3/* dosyalarına **dokunulmadı**;
değişen lib dosyaları: `tools/as2c/lib/flash/display3D/Context3D.as`, `tools/as2c/lib/flash/geom/Matrix3D.as`,
`tools/as2c/lib_native/flash/display3D/Stage3DRender.as`; motor: `flash/stage3d.h`, `flash/stage3d_render.c`):
- **`Stage3DRender_copyConstants(dst, dstAt, src, count)`** (`stage3d_render.c` + `stage3d.h`): Vector.<Number>
  için toplu kopya; compact 2↔2 ve 5↔5 `memcpy`, 2←5 `list_f32_of` ile **tam** temsil kontrolü (değilse
  `List_setNum` vektörü double'a genişletir — eski AS3 atamasıyla aynı), 5→2 double'a çevirir. Genel yol
  `List_getNum`/`List_setNum` (double) kullanır; `list_num_fast` (float) **kullanılmaz**.
- **`Stage3DRender_copyMatrixTo(dst, dstAt, src, transpose)`**: 16 sayılık matris kopyası, `transpose=true`
  (Away3D `CompiledPass`/gölge metotları sabitleri böyle yükler) tek yerel çağrı.
- **`Context3D.as`**: `setVertexBufferAt` `drawBuffers/drawOffsets/drawFormats/drawStrides` dizilerini doğrudan
  yazar (eski 8'li kopyalama döngüsü `drawTriangles`'tan kalktı; `textures[i]` için yalnız bitmapData/cube
  tazeleme döngüsü kalır çünkü yükleme `bitmapData`/`faces`'i değiştirebilir); `setTextureAt` `cubeMask`
  bit maskesini tutar; `setProgramConstantsFromVector`/`FromMatrix` `copyConstants` çağırır; `drawTriangles`
  `tgt/dpt/stt`, `stOn`, `sx/sy/sw/sh` yerelleri. (Bertaraf: `VertexBuffer3D.dispose()` sonrası çizim
  desteklenmeyen kullanım; önbellek son veriyi tutar.)
- **`Matrix3D.as`**: `rawData` al/ver, `copyFrom` (eski `rawData = a.rawData` her çağrıda yeni 16'lık Vector
  ayırıp iki kez kopyalıyordu), `copyRawDataTo` (küçük vektör/transpose dışı için eski döngü ve hata
  davranışı korunur) → `copyConstants`/`copyMatrixTo`.
- Tüm test oyunları yeniden `gen` edildi (envmap, mhs, probe, perelith, sponza, AWD) — generated dosyaları
  elle düzenlenmedi.

**Doğrulama (son hâl, taze):** `T_Stage3D` **8/8, 42 satır**; `tools/braces.py` **0/104**;
envmap changed>8 **0/96.000, max 0, nonzero 0** (bit-tam); probe 31 `(223,128,32)/(127,128,128)/(32,128,223)/(255,255,0)`,
33 `(213,107,54)/(0,0,0)/(194,97,48)/(213,213,0)`, 35 `(10,10,10)/(116,116,116)/(184,184,184)`,
36/38 `(5,5,5)/(58,58,58)/(92,92,92)`, 37 `(213,0,0)/(0,213,0)/(0,0,213)`; monsterheadshading changed>8 **5055/96.000**
`(161,66)=(0,0,0), (184,50)=(80,62,51), (164,93)=(4,3,2)`.

**Yol boyunca yakalanan hata:** ilk sürümde `copyConstants` genel yolu `list_num_fast` (float döndürür) ile
yazıyordu; envmap'te 4 piksel ±1 fark (max 1) çıktı. Eski/og lib ile kontrollü A/B (eski lib + güncel gen =
max 0; yalnız Context3D yeni = max 0; Matrix3D yeni = max 1) kök nedeni `list_num_fast` float kısıtlamasına
bağladı; `List_getNum` + `list_f32_of` tam-değer kuralıyla düzeltildi, envmap tekrar **max 0**.

**Ölçüm (PC host, rasterizer'sız, steady-state, `Stage_enterFrame` altında):**
- Sponza: toplam örnek **595 → 413 (~%31 daha az enterFrame CPU)**. `Context3D_drawTriangles` %15.5 → %6.8;
  `Context3D_setProgramConstantsFromVector` %6.6 → listede yok (`copyConstants` %2.2 + `memcpy` %2.2);
  `Matrix3D_copyRawDataTo` %7.9 → yok (`copyMatrixTo` %4.8); `Matrix3D_get_rawData` %5.0 → yok;
  `List_set` %7.2 → %4.6, `list_item` %5.9 → %2.4. Yeni pay: `setVertexBufferAt` %3.9 (iş oraya taşındı).
- **3DS Azahar (son hâl):** perelith slow frame 3/4 **389/209 → 359/180 ms** (enterFrame 298/141 → 268/112;
  başlangıç 661/512 ms), PROBLEM/PANIC yok. AWD kararlı kareler 34–39 ms (enterFrame ~27; önce 35–42/~28).
  Sponza 41.4 FPS, enterFrame 16.2 ms (16.4), game 19.4 ms (19.7) — sponza ağırlıklı gölge kaskadları/transform
  geometrisi (Matrix3D_mul %9, AABB_isInFrustum %4.8) kaldı; oyun 60 kare ortalaması başlangıç kareleriyle seyreltik.
- **Kalan sıcaklar (diğer ajan / translator):** AWD'de `SkeletonAnimator_morphGeometry` %70.8 (kare içi çift
  morph), sponza'da `Matrix3D_mul` %9.0, `AABB_isInFrustum` %4.8, `List_set/get`, `setVertexBufferAt`; kareli
  çözüm (Matrix3D'i transposed yerine doğrudan double* önbelleği, Vector.<Number> için tip duyarlı erişim)
  translator/as3 tarafında.

**Aşama 6 devamı: Matrix3D çarpma + Context3D mikro-optimizasyon (24 Aralık 2026):**
- `Stage3DRender_mulMatrix(out, a, b)` (`stage3d_render.c`/`stage3d.h`/`lib_native`): `Matrix3D.append/prepend`
  artık yerinde (in-place) çarpıyor; her çağrıda yeni 16'lık `Vector.<Number>` ayırma bitti. out == a veya b
  olabilir (ikisi de önce double[16] yerellerine okunur); compact 2/5 hızlı yolları, float hedefte tam-değer
  kuralı (`list_f32_of`, değilse `List_setNum` genişletir), genel yol `List_getNum/List_setNum`.
- `Context3D.setVertexBufferAt`: format karşılaştırma sırası FLOAT_3, FLOAT_2, FLOAT_1, BYTES_4, FLOAT_4
  (Away3D'ın en sık kullandıkları önde). `drawTriangles` tex döngüsü `min(textures.length, 8)` üzerinde.
- Host rasterizer'sız sponza steady-state: örnek **595 → 413 → 294 (~%51 az enterFrame CPU)**;
  `Matrix3D_mul` %9.0 → `Stage3DRender_mulMatrix` %2.0.
- **3DS Azahar:** perelith slow frame 3/4 **352/173 ms** (bu tur başı 389/209; başlangıç 661/512),
  enterFrame 261/105 ms; sponza **42.0 FPS**, enterFrame **15.9 ms**, game 19.0 ms (15.9/16.2/16.4, 41.4 → 42.0);
  AWD kararlı 34–38 ms, enterFrame 26 ms.
- **Taze regresyon (son hâl):** `T_Stage3D` 8/8 (42 satır), `braces.py` 0/104; envmap changed>8 0/96.000
  **max 0, nonzero 0** (bit-tam); probe 31 `(223,128,32)/(127,128,128)/(32,128,223)/(255,255,0)`, 33
  `(213,107,54)/(0,0,0)/(194,97,48)/(213,213,0)`, 35 `(10,10,10)/(116,116,116)/(184,184,184)`, 36/38
  `(5,5,5)/(58,58,58)/(92,92,92)`, 37 `(213,0,0)/(0,213,0)/(0,0,213)`; mhs 5055/96.000
  `(161,66)=(0,0,0), (184,50)=(80,62,51), (164,93)=(4,3,2)`. NORASTER kancası yok (kalıntı 0); tüm test
  oyunları yeniden `gen` edildi.
- **Kalan sıcaklar:** AWD `SkeletonAnimator_morphGeometry` %70.8 (Away3D kütüphanesi + translator'da
  `Vector.<Number>` için double* hızlı erişim gerekir); sponza `AABB_isInFrustum` %6.1 ve `List_*`/`list_item`
  toplamı ~%25 (as3 runtime / Away3D çevrilmiş kod). Gas/bump gerçek donanım bekliyor.

**Aşama 6 profili: shallowwater + perelith sonrası (24 Aralık 2026):**
- **Shallowwater host rasterizer'sız (steady-state, 200+ kare, 68 örnek):** enterFrame'in **%72.1'i
  `BoundingVolumeBase_fromGeometry`** (`Mesh_updateBounds -> Entity_get_worldBounds`; animasyonlu geometri
  her karede sınırı geçersiz kılıp tüm vertex'leri 3x `List_getNum` ile tarıyor). Kalan: `RendererBase_executeRender`
  %20.6, `Stage3DRender_copyFloats` %5.9. Yani shallowwater'ın 3DS'teki ~15 ms enterFrame'i motor/lib değil,
  çevrilmiş Away3D `Vector.<Number>` döngüsü (translator typed erişim işi).
- **Shallowwater taze 3DS (gen + mevcut lib, freeze 120):** **49.3 FPS** (49.0), game 17.9 ms, enterFrame 15.6 ms,
  stage 2.2 ms, 39 komut, PROBLEM/PANIC yok. (Aşama 6 A/B'si 49.0→49.0 idi; lib kazancı bu demodaki merkez
  döngüyü değiştirmiyor — beklenen.)
- **Perelith host rasterizer'sız (lib optimizasyonları sonrası, 260 kare, 137 örnek):**
  `AxisAlignedBoundingBox_isInFrustum` %8.0, `List_get` %8.8, `List_setNumSlow` %7.3, `list_put` %7.3,
  `Context3D_drawTriangles` %5.1, `setVertexBufferAt` %2.9, `Stage3DRender_copyMatrixTo` %2.9,
  `copyConstants` %1.5, `VertexAnimator_setRenderState` %2.2. Sponza'nın aksine burada örnek
  sayısı önceki perelith profiliyle (220 örnek, 5 kare) kıyaslanamaz; oranlara bakılır.
- **Ortak sonuç:** AWD `morphGeometry` %70.8, shallowwater `BoundingVolumeBase_fromGeometry` %72.1,
  sponza/perelith `AABB_isInFrustum` + `List_*` — hepsi çevrilmiş Away3D'nin `Vector.<Number>`/`Array`
  döngüleri. Motor/lib tarafında (Stage3D hattı, Context3D/Matrix3D, kopyalar) kalan pay küçük
  (çağrı başına ~24–31 µs hook; lib tarafı %15'in altında). Sonraki kazanç translator'da
  `Vector.<Number>` için tip duyarlı hızlı erişim (döngü içi `List_getNum/List_setNum` yerine `double*`)
  veya as3 runtime `List_*` (diğer ajanın alanı). Gas/bump/shadow+LightEnv gerçek 3DS donanım testi
  gerektiriyor (kullanıcıdan cihaz/test onayı bekleniyor).

**Aşama 6 devamı: Matrix3D.invert + setVertexBufferAt temizliği (24 Aralık 2026):**
- `Stage3DRender_invertMatrix(m)` (`stage3d_render.c`/`stage3d.h`/`lib_native`): `Matrix3D.invert()` tek yerel
  çağrı. Determinant eşiği (`fabs(d0) < 1e-12` → false, matris değişmez) ve kofaktör tersi AS3
  kaynağının **birebir soldan-sağa double işlem sırasıyla** hesaplanır; compact 2/5 hızlı yolları, float
  hedefte `list_f32_of` tam-değer kuralı (değilse `List_setNum` genişletir), genel yol `List_getNum/List_setNum`.
  Eski yol her `invert`'te determinant getter (~24 `List_getNum`), `rawData` getter (yeni 16'lık Vector + kopya),
  yeni `inv` Vector'ı ve ~130 `List_getNum/List_setNum` yapıyordu.
- `Context3D`: artık hiç okunmayan `attributeBuffers/attributeOffsets/attributeFormats` alanları ve
  `setVertexBufferAt` içindeki 3 yazma kaldırıldı (draw dizileri zaten orada dolduruluyor).
- **Taze 3DS ölçümleri (gen + build sonrası):** perelith slow frame 3/4 **346/167 ms** (352/173; baş
  661/512), enterFrame 255/99 ms; sponza **41.9 FPS**, enterFrame **15.8 ms** (game 19.0); AWD kararlı 35–36 ms,
  enterFrame 26; shallowwater **49.5 FPS**, enterFrame **15.5 ms** (game 17.8). PROBLEM/PANIC yok.
- **Taze regresyon (son hâl):** `T_Stage3D` 8/8 (42 satır), `braces.py` 0/104; envmap changed>8 0/96.000
  **max 0, nonzero 0**; probe 31 `(223,128,32)/(127,128,128)/(32,128,223)/(255,255,0)`, 33
  `(213,107,54)/(0,0,0)/(194,97,48)/(213,213,0)`, 35 `(10,10,10)/(116,116,116)/(184,184,184)`, 36/38
  `(5,5,5)/(58,58,58)/(92,92,92)`, 37 `(213,0,0)/(0,213,0)/(0,0,213)`; mhs 5055/96.000
  `(161,66)=(0,0,0), (184,50)=(80,62,51), (164,93)=(4,3,2)`.

**Sponza host profili (invertMatrix + setVertexBufferAt temizliği sonrası, 24 Aralık 2026):**
rasterizer'sız, steady-state (300+ kare), **286 örnek** (baş 595, önceki 294). Kendi başına:
`Context3D_drawTriangles` %10.8, `AABB_isInFrustum` %7.7, `List_get` %15.0 (3 giriş), `Stage3DRender_copyMatrixTo` %5.2,
`List_set` %6.2, `list_item` %4.9, `SubGeometryBase_getIndexBuffer` %3.1, `CompiledPass_render` %3.1,
`Context3D_setVertexBufferAt` %2.1, `Stage3DRender_mulMatrix` %1.4, `Matrix3D_copyRawDataTo` %1.4,
`Stage3DRender_copyConstants` %1.0. Motor/lib payı (Stage3DRender_*, Context3D) ~%25; kalanı as3 runtime
`List_*` ve çevrilmiş Away3D (frustum, getIndexBuffer, pass yönetimi).

**Engel durumu (24 Aralık 2026):** AWD `morphGeometry`, shallowwater `BoundingVolumeBase_fromGeometry`,
sponza/perelith `AABB_isInFrustum` + `List_*` — çevrilmiş Away3D `Vector.<Number>`/`Array` döngüleri;
`as3/*` ve `tools/as2c` diğer ajanın aktif alanı (son değişiklik 06:27). Gas/bump/shadow+LightEnv gerçek
3DS donanım testi bekliyor; plan `STAGE3D.md`'de (probe frame numaraları güncel: 34 bump, 35/36/38 ProcTex,
37 cube RTT; Gas için yeni bir probe karesi ve motor yolu gerekir).

**Aşama 3–6 devamı: gerçek Phong Specular LUT, donanımsal CubeMap yansıması, stereo GX clear sırası ve döngü içi `Vector.<Number>` hoist (26–27 Aralık 2026):**
- **`C3D_LightEnv` gerçek Blinn-Phong specular + normal/view düzeltmesi (`platform/3ds/stage3d_pica.inc`):**
  - `s3d_vary_temp` içinde `s3dNormVaryNow` (`r10`) ve `s3dViewVaryNow` (`r11`) ayrıldı; daha önce `r12`'ye düşen normal varyanının stereo/alt-ekran epiloğunda `.x`/`.y` ezilmesi giderildi.
  - `N`, `L` ve `V` birlikte terslenerek (`dot(-N,-L) == dot(N,L)`, `dot(-N,-H) == dot(N,H)`) kısa-yay quaternion tekilliği (`n.z == -1`) kameraya bakan ön yüzlerden arka yüzlere taşındı; `s3d_lit_find_vary` yalnız `.xyz` yazıcılarını izler hale getirildi (tangent-space normal haritası `.w` karışması önlendi).
  - `s3d_detect_lit` içinden `AGAL_POW` gloss sabiti (`litSpecGlossReg/Comp`), materyal specular renk/şiddet sabiti (`litSpecMatReg`) ve görüş yönü varyanı (`litViewVary`) çıkarıldı; `s3d_lit_env_apply` 4 kova `LightLut_Phong` (`5, 16, 32, 64`) ile `GPU_LUT_D0` (`GPU_LUTINPUT_NH`), `C3D_LightEnvClampHighlights(true)`, bağlamadan önce `C3D_LightEnvBumpMode(GPU_BUMP_NOT_USED)` ve TEV aşama 2'de `GPU_FRAGMENT_SECONDARY_COLOR` toplamasını bağladı.
- **Gerçek donanımsal CubeMap yansıması (`S3D_VPROG_REFLECT`) + `S3DRttCube` VRAM/yön/round-robin (`platform/3ds/stage3d_pica.inc`):**
  - `s3d_analyze_fsh` içinde `EnvMapMethod` ve `FresnelEnvMapMethod` yansıma dizisi (`dp3 -> add -> mul -> sub [-> neg] -> tex <cube>`) tanınıp normal/view varyanları izlendi; vertex shader'da `R = 2*dot(N,V)*N - V` hesaplanarak `TC0` + `TC0W` ile doğrudan `GPU_TEX_CUBE_MAP` / `S3DRttCube` örnekleniyor.
  - `S3D_VPROG_FLIPY` + ters `cullFace` ile `S3DRttCube` yüzleri cubemap üstten-alta yönünde çiziliyor (yansımadaki R2-D2 ve gökyüzü/çöl yönleri birebir doğru).
  - `s3d_cube_rtt_for` 6 ayrı 2D RTT hedefini serbest bırakıp stereo sağ göz bayrağını sıfırlıyor ve VRAM bütçesine göre 256/128 yüz seçiyor (`envmap` sağ göz VRAM hedefi yeniden açıldı); `s3d_replay_rtts` gölge ve küp RTT'lerini ikinci gözde atlıyor ve tüm 6 yüz ilk kez dolduktan sonra kare başına 2 yüz round-robin güncelliyor.
  - `s3d_hw_clear`, `s3d_try_queue_skybox_2d` ve `s3d_try_skin_draw` içindeki başlatılmamış `cubeRtt = -1; shadowRtt = -1;` hatası düzeltildi.
- **Stereo / paylaşılan derinlik GX clear yarışı düzeltmesi (`platform/3ds/stage3d_pica.inc`):**
  - `C3D_FrameBufClear` GX kuyruğuna anında düştüğü için, önceki çizimler beklemedeyken (`s3dPendingDraws`) paylaşılan derinlik/RTT tamponlarını silmeden önce `C3D_FrameSplit(0)` (bütçe dolunca `restart_queue()`) çağrılıyor. `envmap`, `onkba` ve `monsterheadshading` sağ-göz ekran görüntülerindeki derinlik kesilme hatası tamamen giderildi.
- **`Vector.<Number>` saf döngü hoist + `List_setNum` düzeltmesi (`as3/as3rt.h`, `tools/as2c/emit_opt.py`, `emit_classes.py`, `emit_expressions.py`):**
  - `as3/as3rt.h`: `AS3_LIKELY`/`AS3_COLD`, `List_getNumSlow`/`List_setNumSlow` cold işareti, `compact == 5` (float32) hızlı yolu ve yazmaç-dostu `As3NumRo` / `As3NumRw` (alias bekçili ve genişleme/yeniden ayırma tazelemeli) eklendi.
  - `emit_expressions.py`: `List_setNum` seçiminde `v.ct` yerine `(v.ct or self.ctype(v.t))` kullanılarak ikili sayı ifadelerinin (`dst[i] = a * b + c`) `any_num` kutulaması yerine doğrudan `List_setNum` üretmesi sağlandı.
  - `emit_opt.py` + `emit_classes.py`: `try` içermeyen işlevlerdeki saf sayısal `while`/`for` döngülerinde (`BoundingVolumeBase_fromGeometry`, `SkeletonAnimator_morphGeometry` vb.) en dış saf döngü başına `As3NumRo`/`As3NumRw` hoist edildi. Yeni test: `T_NumLoopHoist` (float32/double, genişleme, okuma/yazma örtüşmesi, iki yazma örtüşmesi, büyüyen `Array`, sınır dışı `RangeError`).
- **Ölçülen sonuçlar (Azahar 2126.2; gerçek 3DS donanımı test edilmedi):**
  - `away3dintermediaterealtimeenvmap` (freeze 45, stereo açık): `cube RTT draw sampling C3D_TexCube faces rendered directly (128 px)`, `right-eye stereo VRAM target active (512x256)`, `hardware fragment lighting active (1 directional light(s), C3D_LightEnv)`; sol ve sağ göz görsel olarak doğrulandı (krom kafada dik 360° R2-D2 + çöl + gün batımı yansıması, doğru çöl specular'ı, sıfır derinlik bozulması).
  - `away3dadvancedshallowwaterdemo` (freeze 120, stereo açık): **49.5 → 55.2 FPS** (`enterFrame 15.5 → 13.4 ms`, `game avg 15.8 ms`, `gpu play 2.1 ms`); 64 MB benzetimli test (`-DPORT_SIM_LEFT_KB=56328`, `heap 44040 KB`, `linear 12288 KB`): **55.1 FPS**, `game avg 15.7 ms`, `free 17304 KB`, `linear 3184 KB (lowest 2800 KB)`, `PROBLEM/PANIC` yok (ardından sim bayraksız temiz derleme/dağıtım yapıldı).
  - `away3dintermediateonkbaawdanimation` (freeze 120, stereo açık): `SkeletonAnimator_morphGeometry` 5 vektörün tamamı hoist edildi; **31.6 FPS**, `game avg 26.6 ms`, `gpu play 2.4 ms`, sol/sağ göz temiz.
  - `away3dintermediatemonsterheadshading` (freeze 45, stereo açık): 2-tap PCF gölge ve her iki göz görsel olarak doğrulandı.
  - Regresyon testleri: `run_tests.py` 14 vaka (`T_NumLoopHoist`, `T_Vector`, `T_Arrays`, `T_ArrayBox`, `T_ArrayEqNum`, `T_Avm2Loops`, `T_MatrixVector3D`, `T_ShortArray`, `T_Stage3D*`) **73/73 geçti** (ASan + collector stress + incremental + nursery + nursery+marking + `braces.py` 0/140 + devkitARM GCC).

**Aşama 3–6 ikinci tur: tek-liste unswitching, `dispose()` VRAM/linear temizliği, `Albedo + EnvMapMethod` 2-geçiş harmanlama, kirli-bayraklı gölge önbelleği ve `S3D_MAX_PROGS 96` (27 Aralık 2026):**
- **Tek-liste `As3NumRo` unswitching (`as3/as3rt.h`, `tools/as2c/emit_opt.py`):**
  - `List_f32Get` / `List_f64Get` doğrudan bellek erişicileri eklendi; tek okunur `Vector.<Number>` içeren küçük saf döngüler (`BoundingVolumeBase_fromGeometry` vb.) `compact == 5` (float32) ve `compact == 2` (double) için dal-dışı (unswitched) kopyalanarak iç döngüdeki `compact` dallanması kaldırıldı.
- **Stage3D `dispose()` VRAM ve linear bellek temizliği (`flash/stage3d.h`, `flash/stage3d_render.c`, `tools/as2c/lib_native/flash/display3D/Stage3DRender.as`, `tools/as2c/lib/flash/display3D/*`, `platform/3ds/stage3d_pica.inc`):**
  - `Stage3D_hwDisposeHook` / `Stage3DRender_disposeResource(key, kind)` ve GPU-güvenli ertelenmiş `s3dRetiredTex` kuyruğu eklendi; `VertexBuffer3D`, `IndexBuffer3D`, `TextureBase`, `CubeTexture` ve `Context3D` içindeki `dispose()` çağrıları artık PICA linear tamponlarını, doku önbelleklerini ve VRAM RTT/hedeflerini serbest bırakıyor.
  - `s3d_get_vbo` içinde hash eşleşmesinde `mb->hashGen = Stage3D_bufferGen;` güncellenerek statik VBO'ların dinamik yükleme sonrası aynı karede tekrar hash'lenmesi önlendi.
- **`Albedo + EnvMapMethod` 2-geçiş donanımsal cubemap harmanlama (`platform/3ds/stage3d_pica.inc`):**
  - `s3d_analyze_fsh` 2D albedo materyallerindeki ikincil `EnvMapMethod` küp örneklemesini ve harman alfa sabitini tanıyor; `s3d_emit_env_blend` Pass 2'de `S3D_VPROG_REFLECT` + Unit 0 `GPU_TEX_CUBE_MAP` ile (`GPU_SRC_ALPHA / GPU_ONE_MINUS_SRC_ALPHA`, `GPU_LEQUAL`, derinlik yazma kapalı) metalik küp yansımasını 2D doku üzerine bindiriyor.
- **Kirli-bayraklı gölge RTT imza önbelleği ve `S3D_MAX_PROGS 96` (`platform/3ds/stage3d_pica.inc`):**
  - `s3d_rtt_sig` ışık matrisleri, çizilen ağlar ve clear durumu değişmediğinde VRAM gölge haritasının gereksiz yeniden çizimini atlıyor.
  - Çok geçişli sahnelerde (`sponza`) vertex shader önbelleğinin slot-0 taşmasını önlemek için `S3D_MAX_PROGS` 32'den 96'ya çıkarıldı. (`Shadow + LightEnv` birleşimi `CascadeShadowMapMethod` `v0` çakışması nedeniyle `!prePlan.litShadowMap` korumasıyla güvenli tutuldu.)
- **Ölçülen sonuçlar (Azahar 2126.2; gerçek 3DS donanımı test edilmedi):**
  - `away3dadvancedshallowwaterdemo` (freeze 120, stereo açık): **55.2 → 59.2 FPS** (başlangıç **49.5 FPS**; `enterFrame 15.5 → 13.4 → 11.9 ms`, `game avg 14.1 ms`, `gpu play 2.6 ms`, VSync bekleme 0.3 ms/kare, sol/sağ göz temiz).
  - `away3dintermediaterealtimeenvmap` (freeze 120, stereo açık): **59.8 FPS** (`game avg 4.0 ms`, `enterFrame 3.3 ms`, `gpu play render 1.5 ms`, `queue restarts 0`, `free 23045 KB`, `linear 9272 KB`); log `Albedo + EnvMapMethod 2-pass hardware cubemap blend (alpha=0.20)`; sol ve sağ göz ekran görüntüleri görsel olarak doğrulandı (R2-D2 kubbesinde 2D doku + %20 metalik gökyüzü yansıması, krom kafa ve çöl temiz). *(Not: 64 MB benzetimli testte `-DPORT_SIM_LEFT_KB=56328` ile açılışta `free 28492 KB` kaldığı için OBJ yükleme zirvesinde heap yetmedi; sim bayraksız temiz `.3dsx` yeniden derlenip dağıtıldı.)*
  - `away3dintermediateplanarreflections` (freeze 120, stereo açık): **59.8 FPS** (`game avg 3.1 ms`, `enterFrame 1.7 ms`, `gpu play render 2.4 ms`, `queue restarts 0`, `free 37088 KB`, `linear 8802 KB`); R2-D2 üzerinde `Albedo + EnvMapMethod (alpha=0.20)` otomatik etkin, sol/sağ göz temiz.
  - `away3dintermediateperelithknightmd2`: slow frame 3/4 **345 / 149 ms** (`enterFrame 264 / 91 ms`; önceki 346 / 167 ms, başlangıç 661 / 512 ms).
  - `away3dadvancedmultipasssponzademo` (freeze 360, 222. karedeki 3DS yüklemesi sonrası kararlı durum, stereo açık): **16.0 FPS** (başlangıç tablosu **9.8 FPS**; `enterFrame 41.4 ms`, `gpu play 18.8 ms`, sol/sağ göz temiz, çökme yok).
  - `away3dintermediatemonsterheadshading` (freeze 45, stereo açık): 2-tap PCF gölge ve `s3d_rtt_sig` önbelleğiyle sol/sağ göz temiz.
  - Son regresyon doğrulaması: `braces.py` **0/140**; `run_tests.py` 11 hedef vaka (`T_NumLoopHoist`, `T_Stage3D*`, `T_Vector`, `T_Arrays`, `T_Avm2Loops`, `T_MatrixVector3D`) **58/58 geçti** (PC ASan + collector stress + incremental + nursery + nursery+marking + devkitARM GCC).

**Flashpoint DirectX11 vs FlashPorter PC Host & Azahar 3DS 9-demo görsel eşitlik ve hareket doğrulaması (27 Aralık 2026):**
- **Kapsam:** `C:\Flashpoint\Data\Games` içindeki 9 eşleşen orijinal FP11 Away3D SWF'si gerçek Adobe Flash Player (`flashplayer_32_sa.exe` / `flashplayer19_0r0_245_sa.exe`, DirectX11) ile hem başlangıç hem fare sürükleme/tuş hareketli olarak yakalandı; FlashPorter PC host (`TerrainDemo`, `FractalTreeDemo`, `Basic_Fire`, `Globe`, `RealTimeEnvMap`) çıktılarının orijinal DirectX11 ile zaten birebir uyuştuğu görüldü ve PICA200 (`platform/3ds/stage3d_pica.inc`) farklarının tamamı giderildi:
  - **RTT scissor ölçekleme düzeltmesi (`s3d_replay_target`):** Mantıksal boyuttan VRAM boyutuna ölçekleme (`kx`, `ky`) yalnızca backbuffer'a değil, küçültülen RTT hedeflerine (`s3dRtts[matchRt].w/h`) de uygulanıyor (`Advanced_TerrainDemo` `1024×512 -> 256×256` `BloomFilter3D` siyah ekranı tamamen çözüldü).
  - **Arazi splat 1-katman, `mask.g` önceliği ve UV döşeme (`s3d_detect_terrain`, `triOut`, `c92.xy`):** Tek katmanlı `TerrainDiffuseMethod` tanınmaya başlandı (`Advanced_FractalTreeDemo` neon kırmızı maske yerine 20× döşeli çimen+kaya); 3 katmanlı arazilerde 3. doku birimi için birincil `mask.y` (yeşil çimen) katmanı seçilip `c92.xy` ile `TC0`/`TC2` UV döşemesi uygulanıyor (`Advanced_TerrainDemo` `1.0x/150.0x` yeşil dağlar + karlı zirveler + su + bloom).
  - **`ParticleColorNode` renk çarpanı + ofseti (`s3d_detect_unpremul`, `S3D_VPROG_COLADD`):** Parçacık `unpremul` yolunda `GPU_TEVSCALE_4` aşama 4'e taşındı, aşama 5'te `v<mul> + v<add>` (`RESULT_COLOR`) çarpımı uygulandı (`Basic_Fire` 4 turuncu-sarı alev sütunu + kıvılcımlar, hareketli kamera ile doğrulandı).
  - **`PointLight` + `m33` TBN normal izleme + `EarthDiffuse` gündüz dokusu + yumuşak atmosfer halesi (`s3d_lit_find_vary`, `s3d_detect_lit`, `s3d_analyze_fsh`):** `Basic_Globe` artık `C3D_LightEnv` güneş aydınlatmalı mavi Dünya, beyaz bulutlar, gece-gündüz sınırı ve yumuşak mavi atmosfer halesiyle dönüyor.
  - **Güvenli `Shadow + LightEnv` kapısı + gölge maskesi ambient tabanı (`s3d_hw_draw`, `s3d_replay_target` Pass 2 `m5`):** `shadowVary - 1 != texVary && litEnvLights == 1` için `C3D_LightEnv` açıldı (`Basic_Load3DS` parlak specular karınca + gri kare olmadan saf siyah kenarlı zemin); gölge maskesi Pass 2'ye tek aşamalı `GPU_MULTIPLY_ADD` ambient tabanı eklendi (`MonsterHead` döndürüldüğünde siyaha düşmüyor).
  - **`FogMethod` uzak bin-127 ve hedef sonu sis sıfırlama + `FresnelEnvMapMethod` kontrastı (`s3d_fog_build`, `s3d_fog_reset`):** Perspektif derinliğin 127. kovasında sisin silinmesi (`vals[127] = 1.0f`) kaldırıldı ve `s3dFogActive` her sissiz çizimde/hedef sonunda `s3dFogIdent`'e sıfırlanıyor (`RealTimeEnvMap` uzak çöl kumulları mor-mavi ufuk sisine eriyor, krom kafa daha doğru metalik kontrastta).
- **Bilinen kalan fark:** `Advanced_ShallowWaterDemo` başlangıç ayna yansıması ve kamera hareketi birebir uyuşuyor (`59.2 FPS`), ancak dokunmayla su dalgası oluşturma Pixel Bender `.pbj` + `ShaderJob.start(true)` gerektirdiğinden (şu an stub) dalga simülasyonu henüz etkin değil.
- **Azahar 2126.2 görsel + hareket doğrulaması (9/9 demo, sol/sağ göz temiz; gerçek 3DS donanımı test edilmedi):** `Basic_SkyBox`, `Intermediate_RealTimeEnvMap`, `Basic_Fire`, `MonsterHead`, `Basic_Globe`, `Basic_Load3DS`, `Advanced_TerrainDemo`, `Advanced_FractalTreeDemo`, `Advanced_ShallowWaterDemo`.

**Oyun-bağımsız Pixel Bender (`.pbj`) çalışma zamanı motoru ve AOT C dönüştürücüsü (27 Aralık 2026):**
- **Motor (`flash/pbj.h`, `flash/pbj.c`):** Herhangi bir PBJ v1 bytecode'unu ayrıştırıp çalıştıran genel C yorumlayıcısı, `Pbj_registerAot` / FNV-1a 64-bit hash AOT çekirdek kayıt tablosu, `Vector.<Number>` (`compact == 5` float32 ve `compact == 2` double), `ByteArray` ve `BitmapData` doğrudan bellek erişimi (yerinde çalışma/alias kopya koruması dahil) eklendi.
- **AOT `.pbj -> C` dönüştürücüsü (`tools/as2c/pbj2c.py`, `tools/as2c/as2c.py`, `tools/as2c/reflect.py`):** `as2c` gömülü varlıkları PBJ sihirli başlığıyla otomatik tarar, her geçerli çekirdeği `pbj_aot.c` içine doğal C döngüsü olarak üretir ve `As3_gameTablesInit` içinde kaydeder. Sembolik `_OutCoord + (dx, dy)` tamsayı koordinat takibi, `coordX += 1.0f` akışı, iç-bölge/kenar ayrımı (satır işaretçisi yukarı çekme, iç bölgede sıfır sınır kontrolü) ve uzmanlaşmış `f32`/`f64`/`f64->f32` `PBJ_RESTRICT` yolları içerir.
- **AS3 ve `ShaderFilter` köprüsü (`tools/as2c/lib/flash/display/Shader.as`, `ShaderJob.as`, `tools/as2c/lib/flash/filters/ShaderFilter.as`, `tools/as2c/lib_native/flash/display/ShaderJobNative.as`):** `Shader.byteCode` okuyucusu, `ShaderJob.start()` (`waitForCompletion == false` iken `Event.COMPLETE`) ve `ShaderFilter.applyTo()` (`ShaderJobNative_runFilter`: `sourceRect`/`destPoint` kırpma, girdi 0 otomatik bağlama, yerinde kopya koruması, `clone`/`padX`/`padY`) bağlandı. `pbj2c.py` içine `BitmapData` (`u32 -> u32`) `PBJ_RESTRICT` hızlı yolu eklendi; `port.py`, `run_tests.py`, `translated_check.py` ve `translated_run.py` başlıklarına `flash/pbj.h` eklendi.
- **Doğrulama:**
  - `T_ShaderJob` (AOT vs yorumlayıcı birebir sayısal eşitlik, `Vector.<Number>` f32/f64, `ByteArray` `sampleLinear`, yerinde `BitmapData` + `Event.COMPLETE`, alt-dikdörtgenli/yerinde `ShaderFilter` ve `u32 -> u32` AOT `ShaderFilter`), `T_Stage3D*` ve `T_NumLoopHoist`: **43/43 geçti** (PC ASan + collector stress + incremental + nursery + nursery+marking + `braces.py` 0/144 + `headers_check` boş + devkitARM GCC).
  - `anodyne`: `static.pbj` (`static_dither`) otomatik AOT (`pbj_aot_0_static_dither_113a724c`) ile `gen` + PC `host` + 3DS `build` temiz geçti (`0 AS2C_TODO`).
  - `away3dadvancedshallowwaterdemo` (3 gömülü çekirdek `WaveDisplacement`, `WaveNormals`, `WaveTangents` otomatik AOT): PC host ve Azahar 2126.2 üzerinde dokunma betiğiyle gerçek 3D eşmerkezli su dalgaları + dinamik güneş/gökyüzü yansıması sol ve sağ stereo gözlerde doğrulandı.
  - Azahar 2126.2 performansı (gerçek 3DS donanımı test edilmedi): ilk AOT `166.4 ms` (**5.9 FPS**) -> sembolik tamsayı koordinat + iç-bölge satır işaretçisi sonrası dokunma öncesi (`f32`) `enterFrame 24 ms` (**~30 FPS**), aktif dalga simülasyonuyla (`f64`, kare 120) `game avg 38.0 ms` (**24.7 FPS** / 30 FPS hedef, `gpu play 2.2 ms`). 64 MB benzetimli test (`-DPORT_SIM_LEFT_KB=56328`): **24.7 FPS**, `free 16405 KB`, `linear 2795 KB (lowest 2331 KB)`, OOM yok (ardından simülasyon bayraksız temiz `.3dsx` yeniden derlenip dağıtıldı).

**27 Away3D demosu uzun etkileşimli karşılaştırması, donanımsal PICA200 bump mapping (`GPU_BUMP_AS_BUMP`), 7 görsel eşitlik düzeltmesi ve `Sponza` 34.5 FPS hızlandırması (27 Aralık 2026):**
- **Uzun etkileşimli karşılaştırma kapsamı:** Away3D örnek deposundaki **27 demonun tamamı** 240 kare (`Sponza` 300 kare) boyunca klavye ok tuşları + dokunmatik sürükleme/tıklama betiğiyle PC Host (tam AGAL yazılım tarayıcısı) ve Azahar 2126.2 (PICA200 donanım, sol ve sağ stereo göz) arasında yan yana karşılaştırıldı; bulunan tüm görsel farklar oyun-bağımsız olarak motor içinde giderildi.
- **Donanımsal PICA200 bump mapping + 7 görsel eşitlik düzeltmesi (`platform/3ds/pica.h`, `platform/3ds/stage3d_pica.inc`):**
  - `PICA_MAX_CODE` 384, `PICA_MAX_DESC` 128 (donanım-yasal 7-bit desc indeksi) olarak genişletildi.
  - **1) `s3d_try_skin_draw` lit sabit yolu (`PolarBearAWDAnimation`):** `s3d_fill_lit_consts` ayrı yardımcıya taşınıp CPU skinning yolundan çağrıldı; kan kırmızı kutup ayısı yerine gerçek beyaz kürk, pembe ağız ve kahverengi gözler elde edildi.
  - **2) Genişletilmiş diffuse taraması (`Intermediate_Head`):** `s3d_detect_lit` diffuse çarpım taraması genişletilip `.xyz` tam maske şartı eklendi; SSS skaler sabitlerinin yanlış okunması (neon yeşil kafa) giderildi, sıcak ten rengi + donanımsal bump kabartmalı kulak/boyun/kafa **59.8 FPS** stereo ile doğrulandı.
  - **3) Gerçek donanımsal TBN normal haritalama (`GPU_BUMP_AS_BUMP`, `Basic_Shading`):** `S3DVProg.flags` 64-bit (`S3D_VPROG_TBN`, `S3D_VPROG_BUMP`) yapıldı; `s3d_lit_find_tbn` üç TBN satır varyanını ve normal haritası sampler'ını çıkarıyor; vertex epiloğu `[T, B, N]` matrisini dikleştirip dalsız 4-yollu Shepperd `SGE`/`MUL`/`ADD` dönüşümüyle birim quaternion (`RESULT_NORMALQUAT`) ve `+V` (`RESULT_VIEW`) üretiyor; Unit 1 normal haritası `C3D_LightEnvBumpMode(GPU_BUMP_AS_BUMP)` + `C3D_LightEnvBumpSel(1)` + `C3D_LightEnvBumpNormalZ(true)` ile bağlanıyor (`Basic_Shading` zemin, sandık, torus ve top referansla piksel uyumlu, **59.9 FPS** stereo).
  - **4) Dokusuz ışıklı `ColorMaterial` (`Intermediate_MouseInteraction`):** `s3d_detect_lit` `albedoIns < 0` (`litMatColorReg`) durumunu kabul ediyor; PointLight yönü normalize edilip 3-aşamalı TEV `(FRAGMENT_PRIMARY + ambient) * litMatColor + FRAGMENT_SECONDARY` ile tüm kırmızı/mavi/gri geometriler gerçek 3B gölgelendirme + specular ile çiziliyor (**53–59 FPS** stereo).
  - **5) Donanımsal `GPU_TEX_PROJECTION` + `projScaleReg` (`Intermediate_PlanarReflections`):** Ayna/yansıma geçişi donanımsal `GPU_TEX_PROJECTION` (`TC0 = 0.5*w + c92.xy * xy`, `TC0W = w`, RTT için `-c92.y`) ve `PlanarReflectionMethod` `0.5 * textureRatio` ölçeğiyle eşlendi; siyah ayna duvarı yerine tam dik çöl/gökyüzü yansıması (**59.8 FPS** stereo).
  - **6) `zFade` aralık eşlemesi (`Advanced_MultiPassSponzaDemo`):** `S3D_VPROG_ZFADE` vertex epiloğu `sat((v.z - c92.x) * c92.y)` hesaplıyor (`zfadeRange` yüklenip çizim sonrası `c92` geri alınıyor); Sponza'yı kaplayan koyu mor sis tamamen kalktı, yalnız uzak kemerde ince derinlik sisi kaldı.
  - **7) `LightProbe` küp difüz desteği (`Intermediate_LightProbes`):** Difüz akümülatörü `AGAL_TEX` küp okuduğunda `litProbeDiffuse` işaretleniyor, TBN + normal haritası + nokta ışık + sıcak yarımküre dolgu ışığı birleştirilerek Cornell kutusu içindeki kafa **59.8 FPS** stereo ile doğrulandı.
- **Stage3D kayıt/replay hızlandırması (`platform/3ds/stage3d_pica.inc`):**
  - Değişmeyen `Program3D` bytecode'ları için 64-yuvalı hızlı hash önbelleği (`s3d_bytes_hash_cached`), 128-yuvalı 4-yollu `s3dFPlanCache`, 256-yuvalı `s3dVProgMap` (ve gölge Pass 2 için tek hash paylaşımı), 128-yuvalı `s3dTexMap` ve `S3DCmd` içinde `vconst`'un sona taşınarak yalnızca başlık alanlarının sıfırlanması eklendi.
  - `MultiPassMaterial` ikincil eklemeli ışık geçişleri replay'deki O(N²) tarama yerine kayıt anında 1024-yuvalı O(1) `s3dOpaque` tablosuyla eleniyor; `s3d_lit_env_apply` ve `s3d_fog_apply` donanım durum/LUT önbelleği ve gölge Pass 2'de gereksiz `vconst` yeniden yükleme atlaması eklendi.
  - **Ölçülen `Sponza` sonucu (Azahar 2126.2 stereo, 300 kare; gerçek 3DS donanımı test edilmedi):** **21.3 FPS → 34.5 FPS** (30 FPS hedefini aştı; `game avg 32.6 → 17.6 ms`, `enterFrame 30.4 → 15.9 ms`, `gpu play avg 13.2 → 10.2 ms`, sol ve sağ göz temiz).
- **64 MB Old 3DS havuz/yedek bellek iyileştirmesi (`as3/as3gc.c`, `platform/flash/main_3ds.c`):**
  - `pool_last` ve büyük-blok `lastSteps` döngülerinde boş dönen `step == 4` (SD kart sayfalama) tekrarları ve `steps_again` kurak penceresi bastırıldı; `poolLastDry` penceresi ve ana heap dolduğunda 2 MB GPU linear rezervi korunarak 16 KB hizalı (`linearMemAlign`) `aligned_chunk_spare` havuz süperbloğu yedek yolu eklendi.
  - `away3dintermediaterealtimeenvmap` 64 MB benzetimli testinde (`-DPORT_SIM_LEFT_KB=56328`) 60 saniyelik takılma/döngü tamamen giderildi; ancak eşzamanlı `R2D2.obj` (1.76 MB) + `head.obj` (1.53 MB) + 250×250 `Elevation` ayrıştırmasının ~48–50 MB toplam zirve tüketimi Old 3DS 44+12 MB sınırını ~1–2 MB aştığından `RealTimeEnvMap` New 3DS gerektiriyor (New 3DS üzerinde **59.8 FPS**, `free 25234 KB`, simülasyon bayraksız temiz `.3dsx` yeniden derlenip dağıtıldı).
- **Son regresyon doğrulaması (Azahar 2126.2 + PC ASan + devkitARM GCC; gerçek 3DS donanımı test edilmedi):**
  - `braces.py`: **0/144**; `test_port_headers.py`: **OK**; `test_audit_index.py`: **OK**; GC C kontrolleri (`--check gc_`): **27/27 geçti**; `T_NumLoopHoist`, `T_ShaderJob`, `T_Stage3D`: **18/18 geçti** (PC ASan + collector stress + incremental + nursery + nursery+marking + devkitARM GCC).
  - Son 5-demo stereo doğrulama (sol + sağ göz görsel olarak incelendi): `away3dadvancedmultipasssponzademo` **34.5 FPS**, `away3dbasicshading` **59.9 FPS**, `away3dintermediaterealtimeenvmap` **59.8 FPS**, `away3dintermediateplanarreflections` **59.8 FPS**, `away3dadvancedshallowwaterdemo` **25.0 FPS** (aktif PBJ dalgaları).

**14 kullanıcı gözlemi görsel ve performans iyileştirme turu (27 Aralık 2026):**
- **Çoklu sembollü SWF `[Embed]` ve yerel 3DS stereo göz yönlendirmesi (`tools/as2c/model.py`, `emit_classes.py`, `tools/port.py`, `flash/flash.c`, `platform/3ds/stage3d_pica.inc`):**
  - Aynı SWF'den farklı `symbol="..."` ile gömülen varlıklar artık ayrı dosya olarak üretiliyor (`Advanced_ShallowWaterDemo` fırça çiziminde kelebek yerine dairesel su dalgası fırçası doğrulandı).
  - Anaglif birleştirme geçişleri (`s3d_is_anaglyph_combine`) ve göz-sabit RTT'ler (`S3DRtt.eyeFixed`) doğrudan 3DS sol/sağ stereo hedeflerine yönlendiriliyor; `s3d_is_rtt` geri tampon yeniden boyutlandırmasını ayırıyor (`Basic_Stereo` 57.6 FPS gerçek sol/sağ paralakslı dönen tam-renkli küp).
- **8-ışıklı `C3D_LightEnv`, `PointLight` mesafe zayıflaması ve `S3D_VPROG_TANLIT` (`platform/3ds/stage3d_pica.inc`):**
  - `S3D_MAX_LIGHTS` 8'e çıkarıldı; `PointLight` için `S3D_VPROG_POINTPOS` + `C3D_LightDistAttn` mesafe zayıflaması, TBN + nokta ışık için `S3D_VPROG_TANLIT`, CPU/GPU skinning ışığı (`s3d_get_skin_lit_vprog` / `s3d_get_skin_depth_vprog`) ve `hasRel` kilidi açıldı (`Basic_Fire` yerel ateş ışık havuzları + kabartmalı zemin 59 FPS; `Intermediate_PolarBearAWDAnimation` 3B gölgeli ayı; `Intermediate_MD5Animation` mavi/gümüş Hellknight + kırmızı alevli kabartmalı zemin; `Intermediate_Head` konumsal ışıklandırma).
- **Gölge haritaları, ATF Biçim 2 (`DXT1/DXT5` -> `ETC1/ETC1A4`) küp/2D dönüştürme ve New 3DS 32 MB linear heap (`platform/3ds/stage3d_pica.inc`, `platform/flash/main_3ds.c`, `tools/atf/atf.py`, `tools/port.py`, `tools/as2c/lib/flash/display3D/textures/CubeTexture.as`):**
  - `CascadeShadowMapMethod` `AGAL_SLT` tespiti yalnızca `VARYING`/`TEMP` çiftleriyle sınırlandı (`Sponza` 4'e bölünme hatası giderildi); gölge V-terslemesi ve Pass 2 `GPU_LEQUAL` düzeltildi; gölge maskesi TEV aşamalarında `GPU_TEVOP_RGB_SRC_R` ile derinlik paketinin yalnız kırmızı kanalı okunuyor (`Onkba` gölge/ten üzerindeki kırmızı lekeler tamamen kalktı, 58 FPS).
  - `GradientDiffuseMethod` tespiti `s3d_detect_lit` içinde açıldı; New 3DS `PORT_LINEAR_HEAP_KB` 24 MB'tan 32 MB'a çıkarılıp `s3d_get_vbo` bellek temizleme yeniden denemesi eklendi (`Intermediate_MonsterHeadShading` VBO OOM ve yazılım tarayıcıya düşüş giderildi: **2 FPS / 891 ms -> 30 FPS**, 3-ışıklı normal haritalı ten ve dik gölge).
  - `tools/atf/atf.py` ve `tools/port.py` (`copy_atf_asset`) biçim `2/4/12/13` 2D ve 6-yüzlü küp ATF varlıklarını otomatik donanım `ETC1`/`ETC1A4` biçimine dönüştürüyor (`CubeTexture.uploadCubeAtf` + `s3d_get_tex_cube` doğrudan `GPU_ETC1` yolu); `Sponza` `fire.atf` meşaleleri ve `hourglass_cubemap.atf` gökyüzü donanımda açıldı.
- **Donanımsal `LightProbe` küp haritası ve `Globe` gece ışıkları + güneşli atmosfer (`platform/3ds/stage3d_pica.inc`):**
  - `S3D_VPROG_PROBENRM` tek geçişte Unit 0 `GPU_TEX_CUBE_MAP` × Unit 1 2D albedo + `C3D_LightEnv` specular birleştiriyor (`Intermediate_LightProbes` Cornell kutusu sol kırmızı + sağ yeşil duvar yansıması, 59 FPS stereo).
  - `S3D_VPROG_AMBTEX` Unit 2 `ambientTexture` ile donanımsal `GPU_INTERPOLATE` gece/gündüz harmanlaması yapıyor; `CompositeDiffuseMethod` `dp3(V,N)^2` halkası `GPU_PRI_ALPHA_FRESNEL` (`negative=true`) LUT ile eşlendi (`Intermediate_Globe` gece şehir ışıkları + yalnızca güneş gören yarımkürede mavi atmosfer halesi).
- **Toplu gölge maskesi geçişi ve sıfır-ayırmalı `String`/`List` hızlı yolları (`platform/3ds/stage3d_pica.inc`, `as3/as3rt.c`):**
  - `s3d_flush_shadow_masks` aynı hedefteki gölge maskesi Pass 2 çizimlerini tek geçişte topluyor ve Pass 1 derinlik/cull/alfa/blend durumları önbellekleniyor (`Intermediate_PerelithKnightMD2` 400 animasyonlu şövalye: kuyruk yeniden başlatma **480 -> 240**, `gpu play 57.3 -> 48.9 ms`, **9.4 -> 10.3 FPS**).
  - `as3_str_replace`, `as3_str_split` (`noSep && limit >= 1` korumasıyla) ve `List_join` tek-parça/isabetsiz durumlarında yeni bellek ayırmıyor (`Intermediate_RealTimeEnvMap` `OBJParser` zirve GC duraklaması **229 -> 16 ms**, 60. kare boş RAM **12.6 -> 25.4 MB**, kararlı **59.8 FPS**).
  - `Intermediate_PlanarReflections` sol/sağ stereo gözlerde `29/30 FPS` dik projeksiyonlu ayna olarak doğrulandı (başlangıç `pan=45°` açısında R2-D2 yansıması kendi gövdesinin arkasında kalır).
- **Bilinen kalan sınırlar:** `Basic_Load3DS` ve `Intermediate_PolarBearAWDAnimation` demolarındaki dev, alt-bölünmemiş `1×1` `PlaneGeometry` zeminlerde PICA200 `RESULT_COLOR` (`vShadow.z`) köşe bazlı `[0, 1]` kırpması gölgeyi sönükleştirebiliyor (ileride `GPU_TEX_SHADOW_2D` veya kırpılmayan koordinat kanalıyla ele alınabilir); `PerelithKnightMD2`'de kalan ana maliyet 400 gölgeli şövalyenin kare başına `enterFrame` + geometri yüküdür.
- **Doğrulama (Azahar 2126.2 + PC ASan + devkitARM GCC; gerçek 3DS donanımı test edilmedi):**
  - `braces.py`: **0/144**; `test_port_headers.py`: **2/2 OK**; `test_audit_index.py`: **3/3 OK**; `test_atf.py`: **4/4 OK**; GC C kontrolleri (`--check gc_`): **27/27 geçti**; `run_tests.py` (`T_NumLoopHoist`, `T_ShaderJob`, `T_SplitRegExp`, `T_Stage3D`): **23/23 geçti** (PC ASan + collector stress + incremental + nursery + nursery+marking + devkitARM GCC). Tüm etkilenen Away3D demoları simülasyon bayrağı olmadan yeniden derlenip Azahar SD kartına dağıtıldı.
- **`Advanced_TerrainDemo` su düzlemi düzeltmesi (`platform/3ds/stage3d_pica.inc`):**
  - `S3D_VPROG_REFLECT` artık TBN materyallerinde yanlış satır yerine gerçek yüzey normalini `(tbn0.z, tbn1.z, tbn2.z)` kullanıyor ve görüş vektörünü köşede normalize etmeden `R = 2*dot(N_unit, V_raw)*N_unit - V_raw` hesaplayarak tek-dörtgen (`5000×5000`) göl yüzeyinde ufuk çizgisi kahverengi uzamasını giderdi.
  - `s3d_lit_find_tbn` kayan UV ofsetli normal haritalarını (`SimpleWaterNormalMethod`, `S3D_VPROG_UVOFF`) tanıyor; yüksek yansımalı normal-haritalı yüzeylerde tek donanım geçişinde Unit 0 `GPU_TEX_CUBE_MAP` + Unit 1 animasyonlu `GPU_BUMP_AS_BUMP` + `C3D_LightEnv` + yarı-saydam albedo alfası (`alpha=0.67`) birleştirildi (`away3dadvancedterraindemo` ve `away3dintermediaterealtimeenvmap` sol/sağ stereo gözlerde doğrulandı; gerçek 3DS donanımı test edilmedi).

**Orijinal Flash Player 32 DX11 vs Azahar 2126.2 stereo 21-demo yan yana karşılaştırma ve PICA200 ışıklandırma eşitlik turu (27 Aralık 2026):**
- **Kapsam:** Orijinal Adobe Flash Player 32 (DirectX11) üzerinde başlangıç + hareketli olarak yakalanan 21 Away3D SWF'si Azahar 2126.2 stereo (sol + sağ göz) çıktılarıyla 4-panelli temas sayfalarında tek tek karşılaştırıldı; tespit edilen tüm oyun-bağımsız motor farkları `platform/3ds/stage3d_pica.inc` içinde giderildi:
  - **Atmosfer Fresnel halesi ve `2×` difüz ölçekleme (`Intermediate_Globe`):** `s3dLitFresnelLut` tablosu `C3D_LightEnvLut(..., abs=true, ...)` ile uyumlu olacak biçimde `negative=false` üretildi; `GPU_PRI_ALPHA_FRESNEL` çarpımı `GPU_FRAGMENT_SECONDARY_COLOR` toplamasının sonrasına alınarak dış atmosfer kenarındaki keskin mavi hilal tamamen yumuşatıldı. `maxDiff > 1.3` olduğunda `litDiffScale = 2` (`GPU_TEVSCALE_2`) ile yüksek difüz kazançları (`light.diffuse = 2.0`) korunuyor.
  - **Eklemeli `MultiPassMaterial` geçişleri, `viewVary` ayrımı ve `litSpecScale` (`Basic_Fire`, `Intermediate_MonsterHeadShading`):** `s3d_analyze_fsh` içinde `viewVary` taraması artık `lightVary` kayıtlarını atlayarak tangent-space çok-ışıklı shader'larda görüş vektörünün `vLight0` yerine gerçek `vView` (`cameraPosition`) sabitine bağlanmasını sağlıyor; `!bumpOut` + `tanLitOut` dalında eksik `-V` işareti düzeltildi. Hafif sahnelerde (`s3dCmdCount < 96`) `C3D_LightEnv` kullanan eklemeli `MultiPassMaterial` geçişleri açıldı, `blendDst == 1` için yedek ortam rengi sıfırlandı ve `GPU_PREVIOUS_BUFFER` + `GPU_TEVSCALE_2/4` (`litSpecScale`) ile yüksek speküler kazançlı (`specular = 10`) ateş ışıkları donanıma taşındı (`Basic_Fire` zemininde orijinal Flash DX11 ile birebir parlak turuncu-altın ateş havuzları ve falloff halkası, 59 FPS stereo; `MonsterHead` yumuşak sıcak kırmızı ışık + burun/göz çevresinde soğuk mavi speküler parıltı).
  - **`specularMap` (R yoğunluk + G gloss) örneklenmesi, 5-kovalı Phong LUT ve CPU-skinned `camPos` (`Basic_Fire`, `Intermediate_MD5Animation`):** `s3d_populate_lit_env` artık `litSpecMapSampler` üzerinde `BitmapData_pixelsNow` çağırıp 16-noktalı ortalama R (speküler yoğunluk) ve G (gloss) kanallarını çıkarıyor; `s3dLitSpecLuts` 5 kovalı (`2.5, 6, 16, 32, 64`) olarak genişletildi. CPU-skinned `s3d_try_cpu_skin` yolu da `vp->camPosConst` bulunduğunda gerçek kamera-göreli `-V` vektörünü üretiyor (`MD5Animation` Hellknight üzerindeki yapay metalik mavi parlama kalktı, doğal mat cilt görünümüne ulaştı).
  - **`S3DVProg.hasLitEnv` / `hasBump` tutarlılığı ve gölge maskesi sapması:** Derlenen vertex programının gerçek `litEnvOut`/`bumpOut` çıktıları `s3d_populate_lit_env` içinde doğrulanıyor; `s3d_flush_shadow_masks` derinlik sapması `0.032` olarak güncellendi (`Onkba` gölgeleri keskin, `Basic_Shading` gerilemesiz).
- **Bilinen donanım / port-bütçesi sınırları (motor hatası değil):** `Intermediate_ParticleExplosions` port varlıkları 3DS 60 FPS poligon bütçesi için `32×32` ölçeklidir ve kırmızı parçacık kümesi `duration = 1s` döngüsünde yalnızca ilk yarıda görünür (`freeze 20` doğrulandı); `Basic_Load3DS` ve `Intermediate_MD5Animation` içindeki alt-bölünmemiş dev `1×1` zemin dörtgenlerinde `RESULT_COLOR` (`vShadow.z`) köşe kırpması nedeniyle zemin gölgesi sönüktür; `Sponza`, `Onkba` ve `SpriteSheetAnimation` tek başına Flash Player'da yan `assets/` klasörlerini gerektirir (Azahar'da üçü de eksiksiz çalışır).
- **Son doğrulama (Azahar 2126.2 + Adobe Flash Player 32 DX11 + PC ASan + devkitARM GCC; gerçek 3DS donanımı test edilmedi):**
  - `braces.py`: **0/144**; `test_port_headers.py`: **2/2 OK**; `test_audit_index.py`: **3/3 OK**; `test_atf.py`: **4/4 OK**; `run_tests.py` (`T_Stage3D`, `T_ShaderJob`, `T_NumLoopHoist`, `T_SplitRegExp`): **23/23 geçti** (PC ASan + collector stress + incremental + nursery + nursery+marking + devkitARM GCC).
  - Tüm Away3D demoları simülasyon bayrağı olmadan son `stage3d_pica.inc` ile yeniden derlenip Azahar SD kartına dağıtıldı.

**3DS çift ekran (`PortHooks_stage2dLowerOnly`, `PortHooks_bottomStage2d`, `PortHooks_wheel`) ve geniş ekran (`667×400 -> 400×240`) kurulumu — tüm 28 Away3D demosu (28 Aralık 2026):**
- **Oyun-bağımsız motor kancaları (`flash/gpu.h`, `flash/gpu.c`, `platform/common/gpuview.h`, `platform/flash/port_hooks.h`, `platform/flash/flash_port.c`, `platform/3ds/gpu.c`, `platform/3ds/stage3d_pica.inc`, `tools/port.py`):**
  - `Gpu_lowerOnly` / `PortHooks_stage2dLowerOnly(bool)`: üst ekrandaki 2B Flash katmanını (`AwayStats`, `SimpleGUI`, `TextField`, imza) gizleyip üst ekranı tamamen saf 3B stereoskopik `Stage3D` görüntüsüne bırakır; aynı 2B komutları alt ekranda oynatılmak üzere korur.
  - `PortHooks_bottomStage2d(x, y, w, h)` (`Port_lowerStageSkip3d`): alt ekranda 3. bir `Stage3D` geçişi çalıştırmadan yalnızca 2B Flash arayüzünü (`SimpleGUI` kaydırıcıları, onay kutuları, düğmeler) koyu arduvaz arka plan üzerinde net ve doğrudan kalemle dokunulabilir olarak çizer.
  - `PortHooks_wheel(delta)`: 3DS'te bulunmayan fare tekerleğini `MouseEvent.MOUSE_WHEEL` olayı olarak sahneye gönderir (`Globe`, `Onkba`, `PerelithKnightMD2` için `L/R` ve `Z-/Z+` yakınlaştırma).
  - `port.json` `"3ds": {"stage": [W, H]}`: isteğe bağlı sahne boyutu geçersiz kılma desteği eklendi; `onResize()` destekleyen 27 Away3D demosu `667×400` (`5:3` tam `400×240` üst ekran oranı, sıfır siyah kenar bandı) olarak yapılandırıldı (`Basic_Stereo` kendi `960×540` geniş ekran boyutunu korur).
- **28/28 Away3D demosu için özel İngilizce `port/common/PortHooks.c` + `port.json` `3ds.keys`:**
  - **Özel 3DS tek-ekran `PANEL` yeniden tasarımı (`PortHooks_stylus`, sıfır yatay kaydırma):** `platform/flash/port_hooks.h` ve `platform/flash/flash_port.c` içine oyun-bağımsız `PortHooks_stylus(int *x, int *y)` eklendi. `SimpleGUI` kullanan 4 demodaki (`Intermediate_MonsterHeadShading`, `Advanced_FractalTreeDemo`, `Advanced_MultiPassSponzaDemo`, `Advanced_ShallowWaterDemo`) kaydırmalı Flash sütun görünümü tamamen kaldırılıp her demonun kendi C getter/setter ve işlevlerini doğrudan çağıran, tek `320×240` alt ekrana sığan İngilizce yerel 3DS dokunmatik panelleri yazıldı:
    - `MonsterHead`: 3 tam genişlikte dokunmatik kaydırıcı (`SHADOW RANGE`, `LIGHT DIRECTION`, `LIGHT ELEVATION`) + hemen altında yerleşik `CAMERA: TOUCH & DRAG` alanı.
    - `FractalTree`: canlı `TREES:N POLYS:N` başlığı + `2×2` kaydırıcı ızgarası (`MIN/MAX APERTURE`, `MIN/MAX TWIST`) + `GENERATE TREE` ve `CLONE!` düğmeleri + `Z-`/`X+` ve `DRAG TO ORBIT` alanı.
    - `MultiPassSponza`: `SINGLE PASS` / `MULTI PASS` / `C: FLY`, `- CASCADES +` (`1..4`), `MAP SIZE` (`512/1024/2048`), `FILTER` (`HARD/PCF/MULTI-TAP/DITHER`) ve `LIGHT DIRECTION` / `LIGHT ELEVATION` kaydırıcıları.
    - `ShallowWater`: `WATER` modunda `SimpleGUI_hide` ile temiz tam-su dokunma görünümü; `PANEL` modunda 5 üst aç/kapa düğmesi (`REFLECT`, `RAIN`, `AWAY`, `MUST`, `WINS`), `2×3` = 6 kaydırıcı (`SPEED` için `doc->fluid->_wantedWaveSpeed`, `VISCOSITY`, `BRUSH PWR`, `RAIN RATE`, `RAIN PWR`, `BRUSH LIFE`) ve 6 gömülü fırça döngüsü (`DROP/STAR/BOX/TRIANGLE/STAMP/BUTTERFLY`) + `Z-/X+` tek ekranda.
  - **Canlı 3B dokunma görünümü (`WATER` / `SCENE` modu):** `Advanced_ShallowWaterDemo` (suya doğrudan dokunarak dalga oluşturma) ve `Intermediate_MouseInteraction` (3B nesnelere doğrudan dokunarak seçme) için `PortHooks_bottomStage` + `PortHooks_touchStage` eşlemesi eklendi.
  - **3DS kontrol masası (`CAMERA` modu):** Tüm 28 demoda İngilizce ızgaralı dokunmatik kamera trackpad'i, demo-özel eylem butonları (`MD5Animation` `RUN` + `1–9`, `Onkba` `RUN/PUNCH/DODGE/CLONE`, `LightProbes` `SPACE: NEXT TEXTURE`, `Globe`/`PerelithKnightMD2` `Z-/Z+`, `Sponza` `C: TOGGLE FLY MODE`, `PolarBear` `SHIFT: RUN`), fiziksel 3DS tuş eşlemeleri (Circle Pad/D-Pad, `A/B/X/Y/L/R/SELECT`), kalıcı **3D derinlik (`- 1.0x +`)** ayarı ve **`HUD`** üst katman aç/kapa düğmesi eklendi.
- **Doğrulama (Azahar 2126.2 + PC ASan + devkitARM GCC; gerçek 3DS donanımı test edilmedi):**
  - 5 temsilci İngilizce panel (`MonsterHead`, `FractalTree`, `MultiPassSponza`, `ShallowWater`, `MD5Animation`) Azahar'da betikli dokunma testleriyle (`MonsterHead` `LIGHT DIRECTION` kaydırıcı sürükleme -> `277`, `FractalTree` `GENERATE TREE` -> `TREES:1 POLYS:359299`, `Sponza` ve `ShallowWater` `PANEL` görünümü, `MD5Animation` kontrol masası) görsel olarak doğrulandı; tüm **28/28 Away3D demosu** `build` + `deploy` ile hatasız derlenip Azahar SD kartına dağıtıldı (`failed=0`).
  - `braces.py`: **0/144**; `test_port_headers.py`: **2/2 OK**; `test_audit_index.py`: **3/3 OK**; `test_atf.py`: **4/4 OK**; `run_tests.py` (`T_Stage3D`, `T_ShaderJob`, `T_NumLoopHoist`, `T_SplitRegExp`): **23/23 geçti** (PC ASan + collector stress + incremental + nursery + nursery+marking + devkitARM GCC).

**Gerçek New 3DS çökmesi ve siyah ekran GPU kilitlenmesi düzeltmeleri (`platform/3ds/stage3d_pica.inc`, 28 Aralık 2026):**
- **1) `C3D_TexBind(1/2, NULL)` ARM11 Data Abort:** Gerçek New 3DS üzerinde (`away3dbasicshading` ve `away3dbasicfire`, Homebrew Launcher `.3dsx`) 0. karenin sonunda oluşan `CRASH type 1, address 0000000c, fsr 00000005` dökümleri `arm-none-eabi-addr2line` + `objdump` ile çözüldü: `citro3d`'nin `C3D_TexBind(unitId, tex)` işlevi `unitId > 0` iken `tex != NULL` denetlemeden `C3D_TexGetType(tex)` okuyup `NULL + 0x0c` adresine erişiyordu (Azahar bu eşlenmemiş okumadan sessizce `0` döndürüyor).
- **2) `C2D_Prepare()` geçişinde gerçek PICA200 GPU kilitlenmesi (siyah ekran):** İlk düzeltmeden sonra gerçek New 3DS'te siyah ekranda donmaya yol açan iki PICA200 durum sızıntısı ELF makine kodundan doğrulandı: (a) `C2D_Prepare()` işlevi `C3D_LightEnvBind(NULL)` çağırmadığı için `s3d_replay_frame()` sonrası `citro2d` 2B çizimleri `GPUREG_LIGHTING_ENABLE=1` + `GPU_BUMP_AS_BUMP` açıkken (`RESULT_NORMALQUAT`/`RESULT_VIEW` olmadan) çalışıyordu; (b) Unit 1/2'de yer tutucu doku bağlı bırakıldığında `GPUREG_TEXUNIT_CONFIG` içinde `GPU_TEXUNIT1/2` açık kalıp `TEXCOORD1/2` üretmeyen 2B çizimlerde gerçek PICA200'ü kilitleyebiliyordu.
- **Düzeltme:** `s3d_tex_bind(unit, tex)` içine `__C3D_Context` ofsetlerini çalışma zamanında kendini doğrulayarak (`s3dCtxTexVerified`) `ctx->tex[1/2] = NULL` ve `C3DiF_Tex(unit)` bayrağını güvenle temizleyen yol (ve doğrulanamazsa `s3dDummyTex` yedeği) eklendi; `s3d_replay_target()` ve `s3d_replay_frame()` çıkışında `C2D_Prepare()` öncesinde `C3D_LightEnvBind(NULL)`, `s3d_tex_bind(1/2, NULL)`, `s3d_fog_reset()`, `C3D_FragOpMode`, `C3D_ColorLogicOp`, `C3D_StencilTest`, `C3D_DepthMap` ve TEV 0..3 tam sıfırlaması eklendi; ayrıca `flipV` yolundaki çift `PICA_DST_OUTPUT` yazımı tek `0xF` yazımına indirildi. Diğer `C3D_*Bind(NULL)` çağrılarının (`C3D_FogLutBind`, `C3D_LightDistAttn`, `C3D_LightEnvBind`, `C3D_ProcTexBind`) makine kodunda NULL-güvenli olduğu doğrulandı.
- **Doğrulama:** **28/28 Away3D demosu** sıfır uyarı ile yeniden derlenip Azahar SD kartına dağıtıldı (`ok=28 failed=0`, ELF'lerde `s3dCtxTexVerified` doğrulandı); `Basic_Shading` ve `Basic_Fire` Azahar'da gerilemesiz doğrulandı; `braces.py` (**0/144**), `test_port_headers.py` (**2/2**), `test_audit_index.py` (**3/3**), `T_Stage3D` (**8/8** PC ASan + devkitARM GCC) geçti.

**Gerçek 3DS PICA200 siyah ekran / GPU kilitlenmesi kapsamlı sertleştirmesi (`platform/3ds/pica.h`, `platform/3ds/stage3d_pica.inc`, 28 Aralık 2026):**
- **Arka plan:** İlk düzeltmeden sonra gerçek New 3DS'te `away3dbasicfire.3dsx` yine 0. karede siyah ekranda kilitlendi (`stuck: no new frame for 6 s after frame 1`, 0 bayt `crash.txt`). `away3dbasicfire.elf`, `citro3d`/`libctru` makine kodu ve derlenen tüm AGAL->PICA shader'ları tam denetimden geçirilerek hem `Basic_Fire`'ı hem gelecekteki olası tüm PICA200 kilitlenmelerini kapsayan 7 kök neden birlikte giderildi:
  - **1) Düz 2B dokularda gereksiz `RESULT_TEXCOORD0W` kaldırıldı (`S3D_VPROG_CUBE`):** `s3d_compile_vsh` artık `RESULT_TEXCOORD0W` çıkışını yalnızca Unit 0 gerçekten W/Q istediğinde (`GPU_TEX_PROJECTION`, `reflectOut`, `probeOut`, `isCube`) üretiyor; tüm düz 2B doku, bulanıklaştırma (`blurOut`) ve arazi splat (`triOut`) çizimlerinden kaldırılarak çıkışlar `o0`'dan itibaren bitişik tutuldu.
  - **2) Birleşik ve hizalı `BufInfo_Add` akış paketlemesi (`s3d_setup_attribs`):** Aynı `(vbo, strideBytes)` değerini paylaşan öznitelikler artık PICA200 dolgu yarım-baytları (`0xC`/`0xD`/`0xE`/`0xF`) ile tek bir 16-bayt hizalı `BufInfo_Add` akışında paketleniyor (ör. `Basic_Fire` zemininde 4 ayrı hizasız `+12/+24/+36` akışı yerine tek `BufInfo_Add(vbo, 52, 4, 0x3210)`). Ayrıca `strideBytes <= 0 || strideBytes > 255` (8-bit stride taşması), boş öznitelik veya `ibo == NULL || idxCount <= 0` çizimleri güvenli biçimde atlanıyor.
  - **3) Başlatılmamış geçici yazmaç ve `NaN`/`Inf` PICA200 kilitlenme koruması:** `s3d_compile_vsh` girişinde dokunulan tüm geçici yazmaçlar (`r0..r15`) `c94.xxxx` (`0.0f`) ile sıfırlanıyor; `c92.w = 1e-6f` (`s3d_set_c92`) kullanılarak hem AGAL gövdesindeki (`RCP`, `DIV`, `RSQ`, `LOG`, `SQT`, `NRM`, `POW`) hem epilogdaki tüm `RSQ` çağrıları `0`/negatif `NaN` üretmeyecek biçimde sınırlandırıldı. CPU tarafında tüm `vconst`, `C3D_LightPosition`/`Diffuse`/`Specular0` ve `s3d_pack_rgba` değerleri `s3d_finite` ile PICA200 `f24` aralığına temizleniyor.
  - **4) Geçici yazmaç matrisi (`AGAL_M33`/`M44`/`M34`):** `s3d_compile_vsh` içindeki `PICA_SRC_CONSTANT` sabit kodlaması kaldırılıp `s3d_pica_src_reg` + `matAliasesDst` koruması eklendi (`LightingShaderCompiler` `m33 v1.xyz, vt3, vt0` gibi geçici TBN matrisleri artık doğru çalışıyor).
  - **5) Stage3D -> Citro2D ve RTT arası `C3D_FrameSplit(0)` yalıtımı + 6 TEV aşaması tam sıfırlama (`s3d_flush_gpu_pass`):** Her RTT hedefi sonrasında ve `s3d_replay_frame()` sonunda (`C2D_Prepare()` öncesinde) bekleyen çizimler `SPLIT_BUDGET` gözetilerek `C3D_FrameSplit(0)` ile ayrılıyor; ardından 6 TEV aşamasının tamamı (`0..5`, `Basic_Fire` `unpremul` aşama 4 dahil) ve Unit 0/1/2 sıfırlanıyor. Ayrıca `tex2DotBlend` (Bloom) aşamaları `RESULT_COLOR` üretmeyen dörtgende `GPU_PRIMARY_COLOR` yerine `GPU_CONSTANT` kullanacak şekilde düzeltildi.
  - **6) DVLE başlık uyumluluğu (`platform/3ds/pica.h`):** `e[4]` (`inputMask` + `outmapMask`), `e[8]` (`labelTableOffset`) ve `e[15]` (`symbolTableSize`) alanları `picasso`/`render2d_shbin` ikilileriyle birebir uyumlu hâle getirildi (`sh.inputMask = attrMask`).
  - **7) Derleme zaman damgası görünürlüğü (`s3d_ensure_target_eye`):** `Stage3D PICA: hardware 3D target active` satırına `stage3d_pica.inc` derleme tarihi (`__DATE__ __TIME__`) eklendi; `main_3ds.c` yeniden derlenmese bile `runtime.log` içinde yeni PICA derlemesinin çalıştığı doğrudan doğrulanabiliyor.
- **Doğrulama (Azahar 2126.2 + PC ASan + devkitARM GCC; gerçek 3DS donanımı test edilmedi):**
  - `braces.py`: **0/144**; `test_port_headers.py`: **2/2 OK**; `test_audit_index.py`: **3/3 OK**; `test_atf.py`: **4/4 OK**; `test_gpu_frame_start.py`: **12/12 OK**; `run_tests.py` (`T_Stage3D`, `T_ShaderJob`, `T_NumLoopHoist`, `T_SplitRegExp`): **23/23 geçti** (PC ASan + collector stress + incremental + nursery + nursery+marking + devkitARM GCC).
  - **28/28 Away3D demosu** sıfır uyarı ile yeniden derlenip Azahar SD kartına dağıtıldı (`ok=28 failed=0`, simülasyon bayraksız).
  - 8 temsilci demo Azahar 2126.2'de görsel ve performans olarak doğrulandı (`PROBLEM`/`PANIC`/`CRASH` = 0): `Basic_Fire` (**59.8 FPS**, `queue restarts 0`), `Basic_Shading` (**59.9 FPS**), `Basic_View` (**59.8 FPS**), `MonsterHead` (PCF gölge + 3 kaydırıcı temiz), `RealTimeEnvMap` (temiz), `ShallowWater` (**37.2 FPS**/30), `Globe` (**59.8 FPS**), `TerrainDemo` (splat + yansımalı su + bloom temiz).

**Gerçek New 3DS donanım tanısı (`tools/stage3d_diag`) ve PICA200 `BufInfo_Add` kuyruk dolgusu kuralı (`platform/3ds/stage3d_pica.inc`, 28 Aralık 2026):**
- **Tanı aracı (`tools/stage3d_diag/main.c`, `build.py`):** Alt ekranda saf CPU konsolu (`consoleInit(GFX_BOTTOM)`), her test öncesi/sonrası SD karta `fflush`+`fclose` günlükleme (`diag.log` / `last_run.txt`) ve takılan testi otomatik atlayıp `Y` ile devam etme desteğiyle yalıtılmış PICA200 tanı `.3dsx`'i yazıldı.
- **Gerçek New 3DS bulgusu (35 testte sıfır istisna):**
  - `v1` (18 test): `15/18` gerçek New 3DS'te geçti (`pica.h`, `C3D_FogGasMode`, `C3D_LightEnv`, `GPU_BUMP_AS_BUMP`, `s3d_tex_bind`, 6-aşama TEV, `C3D_FrameSplit`, paylaşımlı derinlik stereo dahil); yalnız `#07`, `#16`, `#18` takıldı.
  - `v2` (17 atomik ayıklama testi): `11/17` geçti (tüm `pica.h` `RCP/RSQ/LOG/EXP/FLR/SGE/SLT/DP3/MAX/SUB/MOVA` komutları, `RESULT_COLOR`, 2 ayrı VBO akışı dahil); yalnız `#02, #03, #04, #14, #15, #16` takıldı.
  - **Kesin donanım kuralı:** Geçen 26/26 testin tamamında `BufInfo_Add` akışının öznitelik + dolgu bayt toplamı `stride` değerine eşitti (`sum == stride`); takılan 9/9 testin tamamında (Away3D `CompactSubGeometry` 52 B içinde 44 B kullanımı dahil) `sum < stride` idi. Azahar/Citra bu farkı yoksayarken gerçek PICA200 donanımı `stride` sonuna kadar tüketilmeyen akışta 0. karede kilitleniyor.
- **Motor düzeltmesi (`platform/3ds/stage3d_pica.inc`):** `s3d_emit_pad_nibs` yardımcısı eklenerek `s3d_setup_attribs` içinde hem birleşik akış hem yedek tekil akış yollarında `strideBytes - cursor` için PICA200 kuyruk dolgu yarım-baytları (`0xC`=4B, `0xD`=8B, `0xE`=12B, `0xF`=16B) eklendi (ör. `Basic_Fire`/`Basic_Shading` zemini `0xD3210` = `52B == stride`).
- **Gerçek New 3DS + Azahar + regresyon doğrulaması:**
  - `stage3d_diag.3dsx` **v3** gerçek New 3DS donanımında **17/17 GEÇTİ** (daha önce takılan tüm testler dahil) ve Away3D demolarının gerçek New 3DS üzerinde açıldığı kullanıcı tarafından doğrulandı.
  - **28/28 Away3D demosu** bu düzeltmeyle sıfır hatayla yeniden derlenip Azahar SD kartına dağıtıldı (`ok=28 failed=0`, simülasyon bayraksız).
  - Regresyon: `braces.py` (**0/145**), `test_port_headers.py` (**2/2**), `test_audit_index.py` (**3/3**), `test_atf.py` (**4/4**), `test_gpu_frame_start.py` (**18/18**), `run_tests.py` (`T_Stage3D`, `T_ShaderJob`, `T_NumLoopHoist`, `T_SplitRegExp`: **23/23** PC ASan + collector stress + incremental + nursery + nursery+marking + devkitARM GCC).

**Canlı Flash Player DX11 / tarayıcı karşılaştırması sonrası PICA200 doğruluk turu (`Sponza`, `Onkba`, `MD5Animation`, 29 Aralık 2026):**
- **Arka plan:** Orijinal Away3D demoları canlı olarak Flash Player 32 DX11 (`Sponza`, `Onkba AWD`) ve tarayıcıda (`MD5 Animation`) gezilip ayarları denenerek Azahar 2126.2 3DS portlarıyla karşılaştırıldı; tespit edilen 5 oyun-bağımsız motor eksiği `tools/as2c/lib/flash/display3D/textures/CubeTexture.as` ve `platform/3ds/stage3d_pica.inc` içinde giderildi:
  - **1) ATF küp haritası yüz sırası (`CubeTexture.uploadCubeAtf`):** Adobe ATF ikili biçimindeki `[-X, +X, -Y, +Y, -Z, +Z]` yüz sırası Stage3D `CubeTexture` sırasına (`[+X, -X, +Y, -Y, +Z, -Z]`) `face ^ 1` eşlemesiyle düzeltildi (`Sponza` açık çatıdan görünen bulutlu gökyüzü orijinal DX11 ile birebir eşleşti; `BitmapCubeTexture` kullanan `Basic_SkyBox` etkilenmedi).
  - **2) Perspektif `C3D_FogLut` 127. kova eğimi ve uç `far/near` yeniden eşlemesi (`s3d_fog_build_ab`, `s3d_remap_extreme_fog_near`):** `s3d_fog_build_ab` artık son kova farkını `vals[128] - vals[127]` ile doğru hesaplıyor; aşırı geniş `far/near` oranlı (`near < fogMin * 0.01`, ör. `Onkba` `near=1, far=30000, fogMin=1000`) ana-ekran sis çizimlerinde paylaşan projeksiyonların yakın düzlemi tutarlı biçimde yeniden ölçeklenerek 7-bit PICA200 LUT hassasiyet kaybından kaynaklanan keskin ufuk çizgisi tamamen giderildi (`Onkba` zemini ufuk sisine pürüzsüz karışıyor).
  - **3) `CascadeShadowMapMethod` alıcı yolu ve büyük dörtgen gölge alt-bölmesi (`S3D_VPROG_SHCLIP`, `s3d_shadow_subdiv_quad`):** `s3d_detect_lit` içindeki `slt(TEMP, TEMP)` zinciri en dış kademe varyanına bağlanarak kademeli gölge alıcısı (`S3D_VPROG_SHCLIP`, klip-uzayı UV dönüşümü) etkinleştirildi (`Sponza` avlu zemini, perde arkası ve üst duvarlarda keskin güneş gölgeleri). Ayrıca `s3d_flush_shadow_masks` içinde dev 2-üçgenli statik zeminler (`idxCount == 6`, kenar > 2000, ör. `MD5` `50000×50000`, `Onkba` `100000×100000`, `PolarBear`) tüm aktif float öznitelikleriyle önbellekli `64×64` ızgaraya bölünerek PICA200 köşe-bazlı `RESULT_COLOR` (`vShadow.z`) `[0, 1]` kırpması aşıldı (`MD5 Animation` Hellknight uzun yer gölgesi lav kayaları üzerinde geri geldi).
  - **4) Unit 2 donanımsal `specularMap` (`GPU_TEXTURE2` `.r` kanalı):** `S3DCmd.specTex` eklendi; `S3D_VPROG_AMBTEX | S3D_VPROG_TEX1` çıkış düzeniyle TEV aşama 2'de `GPU_FRAGMENT_SECONDARY_COLOR * GPU_TEXTURE2` çarpımı `GPU_TEVOP_RGB_SRC_R` ile (Away3D `SpecularBitmapTexture` `R=maske, G=B=1` biçimine uyumlu) bağlandı; V2'de görülen camgöbeği parıltı tamamen temizlenip `Sponza` perde madalyonlarında keskin metalik altın yansımaları elde edildi.
  - **5) Normal-haritasız yüzeylerde çok-geçişli `PointLight`lar:** Eklemeli `MultiPassMaterial` ışık komutu üst sınırı `96 -> 512`'ye çıkarıldı, `unpremul && !c->litEnv` koruması eklendi ve `s3d_detect_lit` içindeki `nrm + dp3` varyan eşleyicisi normal-haritasız (`nmS < 0`) dünya-uzayı normal varyanlı yüzeyleri de kapsayacak şekilde genişletildi (`Sponza` gölgeli taş avlu zemini ve kırmızı/yeşil/mavi perdeler artık 4 meşalenin sıcak turuncu ışığını alıyor).
- **Doğrulama (Azahar 2126.2 + PC ASan + devkitARM GCC; gerçek 3DS donanımı bu turda yeniden test edilmedi):**
  - Görsel karşılaştırma: `Sponza` (başlangıç, perde arkası, meşale/madalyon yakını, açık çatı gökyüzü), `Onkba AWD`, `MD5 Animation` ve 4 regresyon demosu (`Basic_Load3DS`, `PolarBear`, `Basic_SkyBox`, `TerrainDemo`) Azahar'da doğrulandı.
  - Otomatik testler: `braces.py` (**0/149**), `test_atf.py` (**4/4**), `test_gpu_frame_start.py` (**18/18**), `test_port_headers.py` (**2/2**), `test_audit_index.py` (**3/3**), `test_architecture_scan.py` (**8/8**), `run_tests.py` (`T_Stage3D`, `T_ShaderJob`: **13/13** PC ASan + collector stress + incremental + nursery + nursery+marking + devkitARM GCC).
  - **28/28 Away3D demosu** simülasyon bayrağı olmadan son motorla yeniden derlenip Azahar SD kartına dağıtıldı (`ok=28, failed=0`).

**Hareketli kamera gölge kararlılığı ve PICA200 CPU/GPU performans turu (`platform/3ds/stage3d_pica.inc`, 29 Aralık 2026):**
- **Gölge kararlılığı ve 360° kamera hareketi düzeltmeleri:**
  - **1) Tam-RTT tek-kademe yeniden eşlemesi (`S3D_VPROG_SHFULL`, `S3D_VPROG_SHQX`, `S3D_VPROG_SHQY`, `s3d_prepare_cascade_shadows`):** `CascadeShadowMapper` geri sırayla (`2 -> 1 -> 0`) çeyrek kadran çizdiği için en dış kademe `max(qy * 2 + qx)` ile seçiliyor; kullanılmayan iç kademeler atılıp en dış kademenin `vc0..3` matrisi tüm gölge RTT'sine açılıyor (`2×` eksen ölçeği, sıfır kadran taşması, kamera dönerken/yürürken sıfır gölge titremesi ve 4× daha keskin gölge tekseli).
  - **2) Atomik `512×512 -> 256×256` `RGBA8 + DEPTH16` gölge RTT ayırması ve şablon atlama (`s3d_ensure_rtt_vram`, `s3d_hw_clear`):** Gölge RTT'leri artık `DEPTH24_STENCIL8` yükseltmesine zorlanmıyor ve renk + `DEPTH16` VRAM bütçesi tek seferde doğrulanıyor (`Basic_Load3DS` için `512×512 + DEPTH16`, VRAM'i sıkışık `Sponza`/`Onkba` için kararlı `256×256 + DEPTH16`, her karede `not enough VRAM` hatası sıfırlandı).
  - **3) Kamera-frustum odaklı `40×40` zemin gölge alt-bölmesi + `C3D_DepthMap` derinlik ofseti (`s3d_shadow_subdiv_quad`, `s3d_flush_shadow_masks`):** Alt-bölme eşiği kenar `>= 500` birime indirildi (`Basic_Load3DS` dahil), dev düzlemler (`100000×100000`) kamera görüş yamasına odaklandı ve bölünmüş 2. geçiş dörtgenine `C3D_DepthMap(true, -1.0f, -8.0e-6f)` derinlik ofseti eklenerek 2-üçgenli 1. geçişle oluşan `1–2 ULP` 24-bit Z çakışması giderildi (`Onkba` arka kamera açısından kaybolan yer gölgesi 360° keskin olarak geri geldi).
  - **4) Alfa-kesimli gölge maskesi (`GPU_EQUAL`):** `hasKil` alıcı yüzeyler (ör. `Onkba` yırtık gömlek, `Sponza` sarmaşık) 2. gölge maskesi geçişinde `GPU_EQUAL` ile çizilerek şeffaf deliklerin arkasındaki yüzeylerin çift kararması engellendi.
  - **5) Gölge maskesi geçişinde sis sızıntısı düzeltmesi (`s3d_emit_draw_ex`):** `allowFog` parametresi eklenerek çarpımsal gölge maskesi geçişinde `s3d_fog_apply` çağrısının `GPU_FOG`'u yeniden açması önlendi.
- **CPU / GPU performans iyileştirmeleri:**
  - **1) Erken CPU iç-kademe atlaması (`s3d_hw_draw`, `S3DRtt.prevCascadeActive`):** Önceki karede tam-RTT yeniden eşlemesi etkin olan kademeli gölge RTT'lerinde iç kademe çizimleri (`dq < prevCascadeMaxQ`) `s3d_get_vprog_h` / `s3d_get_ibo` / `s3d_get_vbo` / `vconst` kopyası öncesinde CPU'da anında atılıyor (`Sponza`'da kare başına 153 gereksiz `s3d_hw_draw` kaldırıldı; kademe sayısı değiştiğinde kendini otomatik sıfırlıyor).
  - **2) `MultiPass` eklemeli geçiş yığınlama + durum sıralaması (`s3d_sort_run`, `s3d_gloss_bucket`):** Eklemeli donanım-ışıklı geçişler opak yığının arkasına alınarak `s3d_flush_shadow_masks` göz başına tek sefer çalıştırılıyor; opak ve eklemeli koşular `(vprog, litBump, litEnvLights, glossBucket, normalTex, specTex, tex)` sırasına dizilerek shader, `D0` Phong LUT ve doku bağlama geçişleri en aza indirildi.
  - **3) Tembel TEV + Unit 0/1/2 doku bağlama + parçalı `C3D_LightEnv` / `C3D_FogLut` / `C3D_StencilTest` önbelleği (`s3d_replay_target`, `s3d_lit_env_apply`, `s3d_fog_apply`):** Ardışık standart donanım-ışıklı çizimler ve `depthPack` gölge çizimleri arasında gereksiz 6-aşama `C3D_TexEnvInit`, Unit 0/1/2 bağla/çöz, `C3D_LightEnv` alan güncellemeleri, `s3d_fog_build_ab` LUT yeniden hesaplamaları ve `C3D_StencilTest(false)` çağrıları atlandı; hedef çıkışında ve özel dallar öncesinde gerçek 3DS güvenliği için Unit 1/2 ve TEV temizliği korundu.
  - **4) Önbellekli VBO AABB (`S3DBuf`) + Eklemeli `PointLight` menzil elemesi (`s3d_vbo_bounds`, `S3DVProg.worldMatConst`):** Statik VBO yerel AABB'si bir kez hesaplanıp nesne uzayında (`tanLitOut`) veya dünya uzayında (`worldMatConst`) tüm eklemeli noktasal ışıkların `fallOff` yarıçapı ile karşılaştırılıyor; hiçbir ışığın erişmediği alt-ağların eklemeli geçişi `s3d_hw_draw` sırasında düşürülüyor.
  - **5) Stereoskopik 0-ofset atlama + `foundDepth` yedeği (`s3d_replay_frame`):** 3D kaydırıcı kapalıyken (`sep <= 1e-6f && !anyAnaglyph`) sağ göz geçişi tamamen atlanıyor; `Sponza` gibi kamera-bağlı yakın/uzak matrislerde gerçek stereo ofseti (`0.030`) korunuyor.
- **Doğrulama (Azahar 2126.2 + PC ASan + devkitARM GCC; gerçek 3DS donanımı bu turda yeniden test edilmedi):**
  - `Sponza` (3D stereo açık, `seed 0.5`): `frames 300` ortalaması **18.3 FPS -> 21.9 FPS** (kararlı durumda **41–42 ms = 24.4 FPS**, yürüme karelerinde **34–38 ms = 26–29 FPS**), `gpu play` **27.0 ms -> 19.7 ms** (`-27%`), `queue restarts` **110 -> 60** (`-45%`); kamera döndürme/yürüme/gökyüzü karelerinde sıfır gölge titremesi.
  - Hareketli kamera doğrulaması (`0 queue restarts`, temiz gölge ve yansımalar): `Onkba AWD` (kare 122 ön + kare 138 arka açı keskin gölge, `gpu play 2.4 ms`), `MD5 Animation` (**48.0 FPS**, `render 1.4 ms`), `Basic_Load3DS` (`512×512` gölge, `render 0.9 ms`), `PolarBear` (`render 1.2 ms`), `MonsterHead` (`render 2.9 ms`), `TerrainDemo` (`render 0.8 ms`), `RealTimeEnvMap` (`render 1.5 ms`).
  - Otomatik testler: `braces.py` (**0/150**), `test_atf.py` (**4/4**), `test_gpu_frame_start.py` (**18/18**), `test_port_headers.py` (**2/2**), `test_audit_index.py` (**3/3**), `test_architecture_scan.py` (**8/8**), `run_tests.py` (`T_Stage3D`, `T_ShaderJob`: **13/13** PC ASan + collector stress + incremental + nursery + nursery+marking + devkitARM GCC).
  - **28/28 Away3D demosu** paralel olarak (`max_workers=6`, **2 dk 03 sn**) simülasyon bayrağı olmadan yeniden derlenip Azahar SD kartına dağıtıldı (`ok=28, failed=0`).

**28-demo tam görsel/performans taraması düzeltmeleri ve Circle Pad kamera kontrolü (`platform/3ds/stage3d_pica.inc`, `tools/as2c/as2c.py`, `platform/flash/port_hooks.h`, `platform/flash/flash_port.c`, 29 Aralık 2026):**
- **28-demo taramasında yakalanan hata ve darboğazların giderilmesi:**
  - **1) `fogMin == 0` uç `far/near` sis ezilmesi (`s3d_remap_extreme_fog_near`):** `Advanced_FractalTreeDemo` (`near=20`, `far=1000000`, `FogMethod(0, 200000)`) gibi `fogMin < 200` ama geniş sis aralıklı sahnelerde `fogSpan` üzerinden referans mesafe (`fogSpan * 0.125`) hesaplanarak yakın düzlem yeniden eşlendi; `z=25000`'deki ağacın `C3D_FogLut` 127. kovasında siyah silüete ezilmesi giderildi (`TerrainDemo` eşlemesi birebir korundu).
  - **2) Kütüphane içi `[Embed("/...pbj")]` AOT tarama açığı (`tools/as2c/as2c.py`):** `as2c` Pixel Bender tarayıcısı başlangıçta `/` ile başlayan gömülü yolları yalnızca oyunun `src` dizininde aradığı için Away3D çekirdek kütüphanesindeki `PBPickingCollider` (`/../pb/RayTriangleKernel.pbj`) AOT derlenmeden yavaş yorumlayıcıya (`pbj_interpret`) düşüyordu. Tarayıcı `--library` köklerini de kontrol edecek şekilde düzeltildi; `Intermediate_MouseInteraction`, `Advanced_ShallowWaterDemo` ve `Basic_Tweening3D` yeniden üretilerek `RayTriangleKernel` yerel C AOT (`pbj_aot.c`) hızlı yoluna alındı (`Intermediate_MouseInteraction` kare süresi **2211 ms -> 40–41 ms**, **55× hızlanma**).
  - **3) Işıksız dokulu çizimler için tembel TEV + Unit 0 önbelleği (`s3d_replay_target`):** `isDefaultUnlitTexFast` hızlı yolu eklenerek standart ışıksız dokulu çizimlerde ardışık `C3D_TexEnvInit` ve Unit 0 bağla/çöz çağrıları atlandı (Unit 1/2 ve TEV güvenliği korundu).
  - **4) `Intermediate_SpriteSheetAnimation` geç yükleme doğrulaması:** 65. karede siyah görünen sahnenin 104. karede `tictac.awd` ve dokuların yüklenmesini tamamlayıp 120–221. kareler arasında **60.1 FPS** (`game 1.6 ms`, `GPU 0.7 ms`) ile dijital saati eksiksiz çizdiği doğrulandı.
- **Tüm kamera-kontrollü Away3D demolarına Circle Pad (+ C-Stick) kamera kontrolü:**
  - **Motor yardımcısı (`PortHooks_dragStick`):** `platform/flash/port_hooks.h` ve `platform/flash/flash_port.c` içine ölü-bölge, kalem (`stylusDown`) önceliği ve sınırda otomatik yeniden çapa destekli genel amaçlı analog-sürükleme yardımcısı eklendi (oyun-bağımsız).
  - **19 kamera-kontrollü demo (`port/common/PortHooks.c` + `port.json`):**
    - **9 yalnız-fare kamera demosu** (`Basic_Fire`, `Basic_Load3DS`, `Basic_Particles`, `Basic_Shading`, `Intermediate_Globe`, `Intermediate_Head`, `Intermediate_MonsterHeadShading`, `Intermediate_ParticleExplosions`, `Intermediate_ParticleTrails`): Circle Pad, C-Stick ve D-Pad doğrudan kamerayı 360° döndürür.
    - **7 yürüyüş + kamera demosu** (`MultiPassSponza`, `TerrainDemo`, `LightProbes`, `OnkbaAWD`, `PerelithKnightMD2`, `PlanarReflections`, `RealTimeEnvMap`): `port.json` yön tuşları `DPAD_*` olarak ayrıldı; Circle Pad varsayılan olarak kamerayı kontrol eder (`PAD:CAM` / `PAD:MOV` alt çubuk düğmesiyle kalıcı olarak değiştirilebilir), D-Pad her zaman hareket/yürüyüş yapar, C-Stick her zaman kamerayı döndürür.
    - **3 klavye-kamera demosu** (`FractalTree`, `ShallowWater`, `MouseInteraction`): Circle Pad ve D-Pad zaten kamerayı döndürürken C-Stick de ok tuşlarına (`38/40/37/39`) bağlandı.
- **Doğrulama (Azahar 2126.2 + PC ASan + devkitARM GCC; gerçek 3DS donanımı bu turda yeniden test edilmedi):**
  - Azahar görsel/betikli Circle Pad (`circle 0.9 0.2`) doğrulaması: `FractalTreeDemo` (ağaç üretimi sonrası aydınlık kahverengi/yeşil gövde ve yapraklar + Circle Pad dönüşü), `MouseInteraction` (**40–41 ms/kare**, Circle Pad dönüşü), `Basic_Fire`, `MonsterHead`, `OnkbaAWD`, `MultiPassSponza` (**23.5 FPS**, `33–34 ms` kararlı kareler, Circle Pad dönüşü + `PAD:CAM` düğmesi), `Intermediate_SpriteSheetAnimation` (**60.1 FPS** dijital saat).
  - Otomatik testler: `braces.py` (**0/150** motor + **0/28** `PortHooks.c`), `test_atf.py` (**4/4**), `test_gpu_frame_start.py` (**18/18**), `test_port_headers.py` (**2/2**), `test_audit_index.py` (**3/3**), `test_architecture_scan.py` (**8/8**), `run_tests.py` (`T_Stage3D`, `T_ShaderJob`: **13/13** PC ASan + collector stress + incremental + nursery + nursery+marking + devkitARM GCC).
  - **28/28 Away3D demosu** paralel olarak (`max_workers=6`, **91.8 sn**) simülasyon bayrağı olmadan yeniden derlenip Azahar SD kartına dağıtıldı (`ok=28, failed=0`).

**Donanımsal PICA200 SSAA kenar yumuşatma ve `Intermediate_MouseInteraction` gerçek 3DS donma/uyarlama düzeltmesi (`platform/3ds/stage3d_pica.inc`, `platform/3ds/gpu.c`, `flash/filters.c`, 29 Aralık 2026):**
- **Donanımsal süper-örnekleme kenar yumuşatma (`SSAA`, `s3d_prepare_targets`, `s3d_update_backbuffer`):**
  - 3B derinlik tamponlu sahnelerde (`s3dHas3dDepth`; düz 2B Starling sahneleri 1:1 keskin kalır) PICA200 artık hedef dokusunu `GPU_LINEAR` çift-doğrusal aşağı-örnekleme ile süper-örnekliyor:
    - **2B modda (3D kaydırıcı kapalı, alt-ekran 3B yok):** Kareler arasında (`Gpu3ds_prepare`, `C3D_FrameBegin` dışında) VRAM yeterli olduğunda hedef **`512×512`** (`512×480` görünüm alanı -> `400×240` ekrana **1.28× yatay × 2.00× dikey = 2.56× donanımsal SSAA**) olarak yükseltiliyor; yetersiz VRAM'de sessizce `512×256` yedeğine dönüyor (`s3dHiResFailed`).
    - **3B Stereo modda (3D kaydırıcı açık):** Mevcut `512×256` çift göz hedefinin tamamı (**1.28× yatay × 1.07× dikey = 1.37× SSAA**, ek VRAM maliyeti sıfır) kullanılıyor; 3D kaydırıcı açılıp kapandığında hedefler kareler arasında güvenle yeniden boyutlanıyor.
- **`Intermediate_MouseInteraction` gerçek 3DS donma giderimi ve yerel 3DS uyarlaması:**
  - **1) `s3d_replay_lower` derinlik yarışı düzeltmesi (`stage3d_pica.inc`):** `PortHooks_bottomStage` alt ekran 3B yansıtması `s3dTarget[0]->frameBuf.depthBuf`'u ödünç alıp temizlemeden önce `s3d_flush_gpu_pass()` çağrılarak gerçek PICA200'deki derinlik yazma yarışı kapatıldı ve hedef boyut eşliği zorunlu kılındı.
  - **2) Çok-çekirdekli `BitmapData_perlinNoise` (`flash/filters.c`):** `1024×1024` 8-oktavlık Perlin gürültüsü satırları `FlashParallel_split` ile çoklu çekirdeğe bölündü (bit-birebir aynı pikseller, başlangıç gecikmesi **4.8 sn -> 3.8 sn** Azahar, New 3DS donanımında ~2× hızlanma).
  - **3) Yerel 3DS İmleç Dokunmatik Yüzey & Kafa Boyama Stüdyosu (`away3dintermediatemouseinteraction/port/common/PortHooks.c`):** Varsayılan açılış ağır 3. kez 3B alt-ekran çizimi (`MODE_LIVE`, isteğe bağlı) yerine hızlı **`PAD`** moduna alındı. Alt ekranda canlı nişangâhlı dokunmatik yüzey (kamerayı döndürmeden nesnelerin üzerinde gezinip yeşil isabet noktası + beyaz normal çizgisi + beyaz tel kafes sınır kutusu gösterme), renk seçim açıklaması (`TRIANGLE / BOUNDS / OCCLUDE / IGNORED`), **`A: PAINT`** (ve **`TOUCH:HOVER` / `TOUCH:PAINT`** düğmesi, boyarken `doc->move = false` ile kamera sabit kalır, sürüklerken kesintisiz fırça darbesi atar), **`Z-`/`X+`**, **`RST`** ve Circle Pad / D-Pad / C-Stick kamera dönüşü eklendi. Ayrıca `head` yüklenirken başlıkta `LOADING HEAD...` gösteriliyor ve Away3D'nin `PBPickingCollider`'ındaki sabit `(0, 2)` UV ofset hatası + kare başına 408 KB bellek ayırması `AS3_BEST_HIT` seçimine geçirilerek giderildi (kare başı ayırma **415 KB -> 4 KB**, 3B kafa üzerinde piksel-kesin kırmızı boyama doğrulandı).
- **Doğrulama (Azahar 2126.2 + PC ASan + devkitARM GCC; gerçek 3DS donanımı bu turda yeniden test edilmedi):**
  - `MonsterHead` ve `MouseInteraction` (`slider 0`): `512×512 VRAM` 2.56× SSAA etkin (`render 0.9 ms` ve `2.0 ms`, `queue restarts 0`), pürüzsüz kenarlar ve `MouseInteraction` kafa üzerinde burun + iki kaş üstünde 3 kırmızı boya noktası + beyaz normal ışını görsel olarak doğrulandı.
  - `Basic_Load3DS` (`512×512` gölge haritasıyla güvenli `512×256` 1.37× SSAA yedeği, `render 0.4 ms`, `queue restarts 0`) ve `MultiPassSponza` (`queue restarts 13`, temiz avlu/gölge) doğrulandı.
  - Otomatik testler: `braces.py` (**0/150** motor + **0/1** `PortHooks.c`), `test_atf.py` (**4/4**), `test_gpu_frame_start.py` (**18/18**), `test_port_headers.py` (**2/2**), `test_audit_index.py` (**3/3**), `test_architecture_scan.py` (**8/8**), `run_tests.py` (`T_Stage3D`, `T_ShaderJob`: **13/13** PC ASan + collector stress + incremental + nursery + nursery+marking + devkitARM GCC).
  - **28/28 Away3D demosu** paralel olarak (`max_workers=6`, **124.6 sn**) simülasyon bayrağı olmadan yeniden derlenip Azahar SD kartına dağıtıldı (`ok=28, failed=0`).

**Gerçek New 3DS Wi-Fi Dev Loop entegrasyonu, 28/28 gerçek donanım taraması ve PICA200 hız/kararlılık düzeltmeleri (`platform/3ds/devloop_*.h`, `platform/flash/main_3ds.c`, `platform/3ds/stage3d_pica.inc`, `tools/devloop*.py`, `AGENTS.md`, `.claude/skills/devloop-3ds`, `.agents/skills/devloop-3ds`, 29 Aralık 2026):**
- **Gerçek 3DS Dev Loop entegrasyonu (`KClough/devloop-3ds`, MIT):**
  - `platform/3ds/devloop_return.h`, `platform/3ds/devloop_watchdog.h`, `platform/flash/main_3ds.c` (`#ifdef DEVLOOP` altında otomatik geri dönüş, `freeze` sonrası otomatik çıkış, çoklu-iş parçacığı crash/donma watchdog'u + `crash.txt`/`AsyncLog` yazımı; normal `release/` derlemelerine kesinlikle girmez), `tools/devloop.py` ve `tools/devloop_run.py` (yalnız `main_3ds.c`'yi `-DDEVLOOP` ile yeniden derleyip `build/translated/3ds/<oyun>-devloop.3dsx` üretir, crash durumunda `arm-none-eabi-addr2line` çalıştırır) eklendi.
  - Tüm AI ajanlarının (Claude, ChatGPT/Codex, Antigravity) kullanabilmesi için `AGENTS.md` (Bölüm 6.3 ve 10; `CLAUDE.md` `@AGENTS.md` ile okur) ile `.claude/skills/devloop-3ds/SKILL.md` ve `.agents/skills/devloop-3ds/SKILL.md` eklendi.
- **28/28 Away3D gerçek New 3DS donanım taraması (tam 3D stereo açık, hareketli betiklerle, sıfır crash):**
  - 9 demo tam **59.8–60.4 FPS** (`Basic_Particles`, `Basic_SkyBox`, `Basic_SpriteSheetAnimation`, `Basic_Stereo`, `Basic_Tweening3D`, `Basic_UVAnimation`, `Basic_View`, `Intermediate_LightProbes`, `Intermediate_ParticleExplosions`, `Intermediate_ParticleTrails` — 10 demo 60 FPS), `Basic_Fire` **41.7 FPS**, `Intermediate_SpriteSheetAnimation` **43.8 FPS** (canlı sistem saati), `Basic_Load3DS` **29.9/30 FPS**, `FractalTree` **29.9/30 FPS**, `TerrainDemo` **28.6/30 FPS**, `MouseInteraction` **28.4 FPS** (donma giderildi, alt ekran Cursor Touchpad Stüdyosu `0.4 ms`), `Head` **27.6/30 FPS**, `PolarBearAWD` **23.6/30 FPS**, `Globe` **19.7/30 FPS**, `OnkbaAWD` **19.6 FPS**, `MD5Animation` **18.8/30 FPS**, `ShallowWater` **18.2/30 FPS**, `PlanarReflections` **14.4/30 FPS**.
- **Gerçek New 3DS donanımında yakalanıp düzeltilen ve yeniden ölçülen 4 motor sorunu:**
  - **1) `s3d_get_tex` mipmap/biçim çalkalanması (`stage3d_pica.inc`):** Linear bellek 6 MB eşiği çevresinde dalgalanınca yerleşik dokuların her kare silinip yeniden swizzle edilmesi (`srcFmt` sıcak yol denetimi + yerleşik doku kilidi ile) giderildi → **`Basic_Shading` gerçek New 3DS: 8.6 FPS → 49.2 FPS (5.7×)**, `enterFrame` **112.3 ms → 2.2 ms (51×)**.
  - **2) `C3D_Init` komut tamponu taşması (`main_3ds.c`):** Komut tamponu lineer belleğe göre `512 KB / 1 MB` olarak boyutlandırıldı → **`PerelithKnightMD2` `queue restarts 120 → 0`** (`render 277.7 ms → 30.2 ms`), **`Sponza` `queue restarts 15 → 0`** (`render 40.5 ms → 5.9 ms`).
  - **3) Dinamik küp harita RTT bütçesi (`stage3d_pica.inc`):** `128×128` yüz boyutu + kare başına 1 yüz round-robin güncellemesi → **`RealTimeEnvMap` gerçek New 3DS: 8.5 FPS → 10.6 FPS** (`GPU 105.5 ms → 85.5 ms`).
  - **4) Çok geçişli eklemeli ışık birleştirme (`s3d_coalesce_additive_lights`, `stage3d_pica.inc`):** Aynı ağ/materyal üzerindeki eklemeli donanım-ışıklı geçişleri (gölge-haritalı taban geçişinin iç mekan PointLight'larını karartmaması için gölgesiz taban ve eklemeli+eklemeli çiftleriyle sınırlı olarak) tek `C3D_LightEnv` geçişinde birleştiriyor; `Sponza` gerçek New 3DS ekran görüntüsünde sıcak kemer ışığı korundu ve `queue restarts 0` doğrulandı.
  - **5) `-DDEVLOOP` `freeze` çıkışı (`main_3ds.c`):** `MD5Animation` 868K nursery slotunda `as3_gc_census` taramasının 60 sn watchdog'u tetiklemesi üzerine `-DDEVLOOP` test çıkışlarında ağır census dökümü opsiyonel (`-DDEVLOOP_CENSUS`) yapıldı ve `Screen3ds_dump` aralarına `devloop_alive()` eklendi.
- **Doğrulama:** `braces.py` (**0/152**), `tools/tests` (**31/31**), `run_tests.py` (`T_Stage3D`, `T_ShaderJob`: **13/13** PC ASan + collector stress + incremental + nursery + nursery+marking + devkitARM GCC), gerçek New 3DS `devloop_run.py` önce/sonra ölçümleri ve ekran görüntüleri tamamlandı.

**Sponza PICA200 GPU darboğaz giderimi (AGAL vertex DCE, tek geçişli donanımsal gölge `SH1PASS`, `zfade -> GPU_FOG`, `TANLIT` eklemeli birleştirme, ışık-bazlı AABB elemesi ve uyarlanabilir SSAA; `platform/3ds/stage3d_pica.inc`, 29 Aralık 2026):**
- **Teşhis:** Gerçek New 3DS `devloop_final` günlüklerinde Sponza'nın kararlı durum CPU yükünün yalnız `11–23 ms` (`game`), gerçek darboğazın ise **PICA200 GPU çizimi (`94–187 ms`)** olduğu saptandı. Kare-225 çizim kuyruğu dökümünde Sponza'nın stereo açıkken kare başına **614.556 üçgen** (`op 152.650 + sh2 152.650 + add 156.606 + zfade 152.650`) ve ortalama **85–100 komutluk** vertex shader'larla `512×256` hedefine çizildiği görüldü.
- **6 oyun-bağımsız motor iyileştirmesi (`platform/3ds/stage3d_pica.inc`):**
  - **1) AGAL vertex shader ölü kod ayıklama (DCE) + minimal sıfırlama prologu (`s3d_compile_vsh`):** PICA epiloğunun gerçekten okuduğu varyanlar üzerinden geriye dönük canlılık analizi yapılarak kullanılmayan kademe gölge matrisleri (taban geçişinde 3 kademe), gölge maskesindeki ölü TBN/görüş/UV hesapları ve `tanLitOut` üzerindeki ölü `m33` tanjant-uzayı ışık dönüşümleri derleme anında atılıyor; `initMask` yalnızca okunmadan önce tam yazılmayan geçici yazmaçları sıfırlıyor. Ortalama vertex shader boyutu: taban geçişi **100 → 68**, gölge maskesi **64 → 31**, eklemeli ışık **89 → 57**, gölge derinlik **25 → 20** komut.
  - **2) Tek geçişli donanımsal gölge alıcısı (`S3D_VPROG_SH1PASS`, `isDefaultLitFast`):** Normal haritasız (`!litBump`), `>2` üçgenli gölgeli ağlar (Sponza üçgenlerinin **%65'i**: `49.245 / 76.325`, ayrıca `OnkbaAWD`) Unit 1'e doğrudan gölge derinlik haritasını bağlayıp 6-aşama TEV (`PRIMARY - TEX1` → `GPU_MULTIPLY_ADD(FRAG_PRI, 1-mask, ambient)` → `* TEX0` → `+ FRAG_SEC * TEX2.r`) ile tek geçişte gölgeleniyor; ikinci `s3d_flush_shadow_masks` geçişi atlanıyor (`sh2: 76.325 → 27.080` üçgen/göz, **-98.490 üçgen/kare**).
  - **3) `MultiPassMaterial` `zfade` sis geçişini donanımsal `GPU_FOG`'a katlama (`s3d_fold_zfade_fog`):** Yakın-siyah tabanlı `zfade` (`FogMethod`) eklemeli/ekran geçişleri eşleşen opak taban geçişinin yerleşik `C3D_FogLut` donanım sis birimine taşınıp ayrı geometri geçişi sıfırlanıyor (**49 çizim, -152.650 üçgen/kare**).
  - **4) `TANLIT` eklemeli ışık birleştirme düzeltmesi (`s3d_coalesce_additive_lights`):** `S3D_VPROG_POINTPOS` koşulu `(S3D_VPROG_POINTPOS | S3D_VPROG_TANLIT)` olarak genişletilip tüm normal-haritalı eklemeli çiftler birleştirildi (`coalesced 5 → 27`, `addD 64 → 42`).
  - **5) Işık-bazlı PointLight AABB falloff elemesi (`s3d_hw_draw`):** Menzil dışındaki noktasal ışıklar tüm çizimi beklemek yerine tek tek eleniyor (`addL 137 → 95` ışık/göz).
  - **6) Ağır sahnelerde uyarlanabilir SSAA (`s3dHeavyScene`, `s3d_update_backbuffer`, `s3d_prepare_targets`):** Göz başına `> 30.000` üçgen çizen yüksek poligonlu sahnelerde (`< 15.000` histerezis) hedef doğal **`400×240`** 3DS ekran boyutuna çekilerek Stereo'da **%37**, 2B modda **%61** dolgu yükü kazanılırken hafif/orta sahneler tam SSAA'yı koruyor.
- **Ölçülen sonuçlar ve doğrulama (gerçek New 3DS `devloop_run.py` + Azahar 2126.2 + PC ASan + devkitARM GCC):**
  - **Gerçek New 3DS 7-modlu GPU ablasyonu (kare 225, tam 3D stereo açık, gölge haritası önbellekte):** 1. tur sonrası tam avlu karesi `133 ms` (`gpu play 86 ms`, GPU ~`120 ms`) olarak ölçüldü; ablasyonda düz `C3D_LightEnv` yalnızca `1 ms` tutarken `GPU_BUMP_AS_BUMP` + Unit 2 `specTex` (`-49 ms`, %41) ve ikincil eklemeli PointLight geçişleri (`-49 ms`, %41) ile 2-geçişli `sh2` gölge maskesi (`-12 ms`) ana PICA200 maliyeti olarak ayrıştırıldı; tek göz (2B) maliyeti `71–80 ms` ölçüldü.
  - **2. ve 3. tur donanım iyileştirmeleri (`platform/3ds/stage3d_pica.inc`, oyun-bağımsız):**
    - **Otomatik `GPU_RGB565` opak doku + 2×2 kutu mipmap zinciri + `GPU_NEAREST` mip filtresi + VRAM yükseltmesi (`s3d_is_opaque_bd`, `s3d_upload_mip_chain`, `S3DTex.inVram`, `dma_now`):** Opak Stage3D dokuları 32-bit FCRAM trilinear yerine 16-bit `RGB565` çift-doğrusal mip olarak hızlı VRAM'e (1 MB rezerv, doku başı ≤256 KB, dinamik `gen` değişiminde otomatik linear'a düşerek) taşındı (`s3dTexMap` O(1) arama eklendi).
    - **Ağır sahnelerde (`s3dHeavyScene`, >30.000 üçgen/göz) yumuşak-normal eklemeli geçiş ve tam 1-geçişli `SH1PASS` birleşimi (`heavyAddFast`, `heavyNoBump`, `canTanFast`, `sh1Pass + tanLitOut`):** Hafif/orta sahnelerde (`MonsterHeadShading`, `OnkbaAWD`, `PerelithKnightMD2` vb.) tam `GPU_BUMP_AS_BUMP` korunurken, Sponza gibi çok yüksek poligonlu sahnelerde tüm 49/49 gölgeli opak ağ ve eklemeli noktasal ışık geçişleri kısa-yaylı yumuşak-normal kuaterniyonu (`!bumpOut && tanLitOut`) ile tek geçişli `SH1PASS`'e yükseltildi (`s3d_flush_shadow_masks` 2. gölge geçişi tamamen kalktı; `Unit 2 specTex` altın yansımaları, gölgeler, sıcak meşale ışıkları ve donanımsal `GPU_FOG` tam korundu).
  - **Gerçek New 3DS donanım ölçümü (`devloop_sponza_opt3` & `devloop_sponza_atrium_2d`, tam 3D stereo açık, `queue restarts 0`):**
    - Başlangıç (öncesi): avlu GPU **`~187 ms`** (**~5 FPS**), `queue restarts 15`
    - 1. tur (`devloop_sponza_opt`): avlu **`133 ms`** (**7.5 FPS**), koridor **12.5–14.3 FPS**
    - 2. tur (`devloop_sponza_opt2`): avlu **`82–85 ms`** (**12.2 FPS**), 60-kare hareketli ort. **13.0 FPS** (`GPU drawing avg 66.7 ms`)
    - 3. tur (`devloop_sponza_opt3` / `devloop_sponza_atrium_2d`): avlu (78 ağ, 3D stereo) **`66–67 ms`** (**15.0 FPS**, **2.8× hızlanma**), koridor yürüyüşü **`48–51 ms`** (**20.0–20.8 FPS** 3D stereo), 60-kare hareketli ort. **`15.0 FPS`**, **`GPU drawing avg 55.3 ms`** (max `84.0 ms`, başlangıca göre **3.4× daha düşük GPU süresi**), gerçek New 3DS avlu ve koridor ekran görüntülerinde keskin güneş gölgesi, sıcak meşale ışığı, altın `specTex` madalyonlar, sarmaşık alfa kesimi, tuğla duvar detayları ve atmosferik sis doğrulandı.
  - **Regresyon ve otomatik testler:** `MonsterHeadShading` ve `OnkbaAWD` Azahar görsel doğrulamasında `GPU_BUMP_AS_BUMP` + `SH1PASS` sıfır regresyonla korundu; `braces.py` (**0/152**), `test_atf.py` (**4/4**), `tools/tests` (**31/31**), `run_tests.py` (`T_Stage3D`, `T_ShaderJob`: **13/13** PC ASan + collector stress + incremental + nursery + nursery+marking + devkitARM GCC); **28/28 Away3D demosu** temiz `release/*.3dsx` (sıfır `-DDEVLOOP`) olarak yeniden derlenip Azahar'a dağıtıldı.
  - **Ek `ShallowWater` / SkyBox / alt-ekran 3B düzeltmeleri (`platform/3ds/stage3d_pica.inc`, 29 Aralık 2026):**
    - `s3d_replay_lower`: `lower.target->frameBuf.height != s3dTarget[0]->frameBuf.height` (`240 != 256`) denetimi `>` olarak düzeltildi; `ShallowWater` alt ekran `WATER` modunun tamamen siyah ve 0. karede donuk kalması (`lower kept 118 -> 0`) giderildi ve gerçek New 3DS'te canlı 3B su alt ekranı doğrulandı.
    - `s3d_try_queue_skybox_2d` & `S3D_VPROG_SKYBOX`: SkyBox komutlarına `c->fplan.sampFlags = (1u << 28)` (`GPU_LINEAR`, `GPU_CLAMP_TO_EDGE`), `c->isSkybox = true` (`drawConv = 0.0f` sonsuzluk paralaksı), `4×4` yüz alt-bölmesi (gerçek PICA200 sabit-nokta koruma bandı taşmasına karşı) ve `r14.z = (1 - c92.x) * r14.w` (`~0.99805 * w`, gerçek PICA200 24-bit float vertex shader'ın `far/sqrt(3)` SkyBox köşelerini uzak düzlemden kırpmasına karşı) eklendi.
    - `s3d_replay_frame`: `zConv` yakınsama mesafesi seçimi `[1.0, 10000.0]` aralığıyla sınırlandırılarak `500.000` yükseklikli havuz duvarlarının kamera yakınlaşmasında stereo yakınsamasını bozması engellendi.

**28/28 Gerçek New 3DS tam taraması, 10/10 etkileşimli oynanış testi ve yakalanan 4 donanım/motor hatasının giderilmesi (`platform/3ds/stage3d_pica.inc`, `away3dintermediateonkbaawdanimation/port/common/PortHooks.c`, 29 Aralık 2026):**
- **28/28 Gerçek New 3DS taraması (tam 3D stereo açık, 0 crash, 0 `queue restarts`):**
  - 15 demo **45–60 FPS** (`Basic_*` 49.9–59.9 FPS, `FractalTree` boş arazi 59.8 FPS, `LightProbes` 59.6 FPS, `ParticleExplosions`/`Trails` 59.9–60.0 FPS, `Head` 44.9 FPS); `TerrainDemo` ve `MD5Animation` kilitli **29.8–29.9/30 FPS**; `MouseInteraction` **31.6 FPS**; `OnkbaAWD` **23.9 FPS**; `PolarBearAWD` **23.4 FPS**; `Globe` **19.7 FPS**; `Intermediate_SpriteSheetAnimation` **19.0 FPS**; `PlanarReflections` **17.9 FPS**; `ShallowWater` **16.2 FPS**; `MultiPassSponza` **15.0 FPS**; `RealTimeEnvMap` **11.5 FPS**; `MonsterHeadShading` **7.5 FPS** (`GPU 123.2 ms`, 4.6 MB AWD); `PerelithKnightMD2` **3.8 FPS** (`GPU 232.9 ms`).
- **Etkileşimli oynanış testlerinde gerçek New 3DS'te yakalanıp düzeltilen 4 bulgu:**
  - **1) `s3d_linear_alloc_buf` + `s3d_buf_drop` linear VBO/IBO tahliyesi (`stage3d_pica.inc`):** `FractalTree`'de 2. kez `GENERATE TREE` basıldığında eski ağacın `dispose()` edilmemiş `3.2 MB` VBO'su `s3dBufs` önbelleğinde kalarak `linearAlloc` başarısızlığına ve CPU yazılım çizimine (`~1–10 sn/kare`) düşüyordu. `s3d_linear_alloc_buf` artık `s3d_free_retired` + `s3d_buf_drop(2)` + `s3d_tex_drop(2)` ve gerekirse `!inRender` altında `C3D_FrameSync()` + `s3d_buf_drop(1)` ile kullanılmayan önceki kare VBO/IBO'larını güvenle boşaltıyor → gerçek New 3DS'te 2 ardışık ağaç üretimi + `CLONE!` ile **25 ağaçlı orman (`9.23M` poligon sayacı)** sıfır `VBO-OOM`, sıfır yazılım yedeği ve tam 3D stereo ile doğrulandı.
  - **2) Stereo sağ-göz VRAM rezervi (`s3dRightEyeDone`, `s3d_get_tex2d_lim`):** `TerrainDemo` 0. karede bloom RTT'lerinden ve sağ-göz stereo hedefinden önce statik dokuları VRAM'e taşıyarak `not enough VRAM for second stereo target; sharing eye 0` uyarısına düşüyordu. `!s3dRightEyeDone` iken VRAM rezervi `2560 KB` olarak korunup sağ göz ayrıldıktan sonra `1024 KB`'a indirilerek `TerrainDemo` gerçek New 3DS'te **29.9/30 FPS + `right-eye stereo VRAM target active (512x256)`** ile doğrulandı.
  - **3) `TBN + SH1PASS` birleşik tek-geçiş gölge ve ağır sahnelerde `heavyNoBump` (`s3d_compile_vsh`, `s3d_submit_draw`):** `s3dTbn2InR7` (`maxTemp < 7`) eşlemesi ile `litHasTbn` gölgeli ağlar (400 `PerelithKnightMD2` şövalyesi gibi) `s3dHeavyScene` altında göz başına 2 geçiş + bump yerine tek geçişli `SH1PASS` kullanıyor → `PerelithKnightMD2` gerçek New 3DS kararlı kare süresi **234–302 ms → 175–183 ms (~%35 hızlanma)**, `GPU avg 232.9 ms → 181.2 ms`, `render 27.8 ms → 19.1 ms`.
  - **4) `OnkbaAWD` 3DS `CLONE` düğmesi (`away3dintermediateonkbaawdanimation/port/common/PortHooks.c`):** Orijinal `makeClone(20)` 360 adet CPU-skinli klon (`~190 MB`) ayırıp 3DS'te OOM oluşturuyordu; alt ekran `CLONE` düğmesi `makeClone(4)` (3×3 = 8 klon) çağıracak şekilde güncellendi ve gerçek New 3DS'te `RUN` + `PUNCH` + 9 askerle sıfır OOM ve tam 3D stereo doğrulandı.
- **Gerçek New 3DS etkileşimli oynanış doğrulaması (10/10 geçti, sıfır crash/OOM/restart):** `FractalTree` (2 ağaç + aperture `0.80` + 25 klon), `TerrainDemo` (sağ göz 3D stereo + 29.9 FPS), `PerelithKnightMD2` (`SH1` 400 şövalye), `MouseInteraction` (`TOUCH:PAINT` ile 3B kafa üzerinde kırmızı boya darbeleri + sınır kutusu), `OnkbaAWD` (3×3 klon mangası + `RUN` + `PUNCH`), `ShallowWater` (canlı dokunma + `RAIN` + `Away3D` sıvı su logosu + alt ekran 3B su), `MonsterHeadShading` (ön yüz ışık yönü/yüksekliği/gölge sürgüleri, `GPU 88.4 ms`), `MD5Animation` (`RUN` + koşma + Attack 2, `29.8/30 FPS`), `Basic_Fire` (29.6 FPS), `PlanarReflections` (R2-D2).
- **Otomatik testler ve temiz dağıtım:** `braces.py` (**0/152**), `test_atf.py` (**4/4**), `tools/tests` (**461/461**), `run_tests.py` (`T_Stage3D`, `T_ShaderJob`: tam geçiş); **28/28 Away3D demosu** temiz `release/*.3dsx` (sıfır `-DDEVLOOP`) olarak yeniden derlendi.

**`Intermediate_PolarBearAWDAnimation` tarayıcı referans karşılaştırması, gölge/kar tanesi/String `uint.MAX_VALUE` motor düzeltmeleri ve 30 FPS gerçek New 3DS doğrulaması (`platform/3ds/stage3d_pica.inc`, `as3/as3rt.h`, `as3/as3rt.c`, `tools/tests/test_stage3d_pica.py`, `tools/as2c/tests/cases/T_StringUintMax.as`, 29 Aralık 2026):**
- **Tarayıcı referansı (`ports.flighthq.ai/away3d-examples/polar-bear-awd-animation/`) ile karşılaştırmada yakalanıp oyun-bağımsız motor düzeltmeleriyle çözülen 6 sorun:**
  - **1) `S3D_VPROG_DEPTHPACK` (`1ULL << 55`) + `c94` derinlik doyurma (`stage3d_pica.inc`):** GPU-skinli gölge atıcıları (`hasRel`, `maxConst=94`) `c92` üzerine yazdığı için `depthPack` artık değişmez `c94 = (0, 1, 0.5, -1)` ile `sat(v.z)` hesaplıyor.
  - **2) Geçiş-2 gölge matrisi sabitlerinin taban-geçişi DCE tarafından kırpılması (`s3d_copy_vconst_range`, `s3d_hw_draw`, `s3d_replay_target`, `s3d_flush_shadow_masks`):** Taban geçişi DCE'si `v7` gölge projeksiyon yazmaçlarını (`vc13..vc17`) atınca `c->vconst` `vp->maxConst = 13`'te kesiliyor, Geçiş-2 (`vprogShadow2->maxConst = 18`) sıfır matris okuyordu. `s3d_copy_vconst_range` ile `vprogShadow2->maxConst`'a kadar genişletildi ve her iki geçişin sabit yükleme döngüleri kendi `maxConst` sınırıyla kısıtlanarak `c92..c94` taşması engellendi.
  - **3) Dev 2-üçgenli gölge-atıcı düzlemde köşe derinliği sıkışması (`s3d_shadow_subdiv_quad`, `s3d_replay_target`):** `PlaneGeometry(50000, 50000)` + `castsShadows = true` zemini `DepthMapPass`'te `±25000` köşelerini `sat(v0.z)` ile `0/1`'e sıkıştırıp tüm kar zeminini gölgeleyip ayı gölgesini beyaza ters çeviriyordu. `s3d_shadow_subdiv_quad` bağımsız 2 önbellek/VBO yuvasıyla (`isDepthPass ? 1 : 0`) ve ortografik-güvenli `wMin = 0.01f` ile `DepthMapPass` atıcılarına da uygulanarak temiz zemin + doğal ayı gölgesi elde edildi.
  - **4) Çoklu ışıkta 2. geçiş gölge tabanı (`shFloor`) yarılanma hatası (`s3d_flush_shadow_masks`):** `litDiffScale == 2` sahnelerde `fconst0` `GPU_TEVSCALE_2` için 2'ye bölündüğünden Pass-2 gölge tabanı `0.50` yerine `0.25` (kömür grisi) çıkıyordu; `ambMul = (c->litEnv && c->litDiffScale > 1u) ? (float)c->litDiffScale : 1.0f` ile geri ölçeklenip tavan `0.65`'e çıkarılarak kar üzerindeki yumuşak mavi-gri gölge tonu yakalandı.
  - **5) `as3_str_substr` / `substring` / `slice` / `indexOf` / `lastIndexOf` `uint.MAX_VALUE` taşması (`as3/as3rt.h`, `as3/as3rt.c`):** Away3D `OBJParser` -> `ParserUtil.toString(data, 0)` `substr(0, uint.MAX_VALUE)` çağırıyordu; `int32_t` parametre nedeniyle ARM GCC `(int32_t)(double)0xFFFFFFFFu` dönüşümünü `-1`'e katlayıp boş dizge döndürdüğünden `snow.obj` (3.000 adet 3B kar tanesi) hiç yüklenmiyordu. Beş dizge işlevi `Number` (`double`) + `str_index_clamp` ile güncellenerek `snow.obj` ayrıştırıcısı ve tüm `OBJParser` varlıkları düzeltildi.
  - **6) Büyük trigonometrik parçacık bulutlarının gölge atımı ve PICA200 GPU bütçesi (`S3DVProg.hasTrig`, `s3d_hw_draw`):** `snow.obj` yüklenince 3.000 kar tanesi (132.000 üçgen × 3 geçiş) gerçek New 3DS'te GPU'yu `91.1 ms`'ye (`10 FPS`) düşürüyor ve 2-tap gölge haritasında kar üzerinde koyu çizgiler oluşturuyordu. `vp->hasTrig && idxCount > 24000` parçacık bulutları `DepthMapPass`'ten atlandı; dokusuz `ColorMaterial` trig parçacık çizimlerinde `S3D_VPROG_LIGHTENV` kapatılarak geriye dönük DCE'nin ölü normal-döndürme `sin`/`cos` bloğunu silmesi sağlandı ve tek çizim sınırı `90.000` indekse (`~950` dönen/yağan 3B kar tanesi) çekildi. Ayrıca `PolarBear` gökyüzü kutusu `sky_*.jpg` dosyaları orijinal `1024×1024` kaynaklardan temiz `256×256` Q92 olarak yeniden üretildi.
- **Gerçek New 3DS doğrulaması (`devloop_run.py`, tam 3D stereo açık, 160 karelik yürüme/dönüş/koşma betiği):**
  - Öncesi (gölge yok + kar yok): **23.4 FPS** (`game 41.3 ms`, `GPU 19.7 ms`)
  - Kar + gölge ilk açılış: **10.0 FPS** (`100 ms/kare`, `GPU avg 91.1 ms`, karda koyu kar tanesi gölge çizgileri)
  - Son durum (`polar_3ds_30fps`, tam gölge + kar + 3D stereo): kilitli **29.9 / 30.0 FPS** (`33–34 ms/kare`, `game avg 16.4 ms`, **`GPU drawing avg 26.2 ms`, max `27.6 ms`**, `queue restarts 0`, `free 28006 KB`, sıfır koyu kar çizgisi, yumuşak ayı gölgesi, temiz gün batımı ufku).
- **Kalıcı regresyon testleri ve tam doğrulama:**
  - `tools/tests/test_stage3d_pica.py`: 4 yeni kalıcı test eklendi (**18/18**; toplam `tools/tests` **479/479** geçti).
  - `tools/as2c/tests/cases/T_StringUintMax.as`: `substr`/`substring`/`slice`/`indexOf`/`lastIndexOf` için `uint.MAX_VALUE`, `Infinity`, `NaN` ve dinamik çağrı regresyon testi eklendi (`T_StringUintMax`, `T_Strings`, `T_StringSite`, `T_Stage3D`, `T_ShaderJob`: **28/28** PC ASan + collector stress + incremental + nursery + nursery+marking + devkitARM GCC).
  - `braces.py` (**0/152**), `test_atf.py` (**4/4**); tüm **28/28 Away3D demosu** temiz `release/*.3dsx` (sıfır `-DDEVLOOP`) olarak yeniden derlendi.
