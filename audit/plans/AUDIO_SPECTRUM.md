# SoundMixer.computeSpectrum - gerçek spektrum tasarımı

**Tarih:** 8 Aralık 2026 · **Durum:** Karar belgesi (henüz uygulanmadı) · **Kapsam:** `flash/sound_backend.c`,
`flash/media.h`, `platform/3ds/media.c`, `platform/host/media.c`, `tools/as2c/lib/flash/media/SoundMixer.as`,
`tools/as2c/lib_native/flash/media/SoundBackend.as`, testler.

**Kısa karar:** **A tasarımı** (istek anında yazılım çözme + gölge karıştırma), **512 noktalı radix-2 FFT**,
çıktı **512 float = 256 sol + 256 sağ (2048 bayt)**. İlk dilim PC koşucusunda `.pcm` ile uçtan uca doğrulanır;
3DS'te `.dsp` (DSP-ADPCM) çözücüsü ikinci dilimde paylaşılan bir C modülüyle gelir.

| Karar | Seçim | Gerekçe |
| --- | --- | --- |
| Çıktı boyutu | 2048 bayt (256 + 256 float) | Flash'ın belgelenmiş ve iki bağımsız uygulamada görülen sözleşmesi (§1) |
| PCM kaynağı | İstek anında yazılım çözme (A) | 3DS DSP'si karışım çıkışını CPU'ya vermiyor; sürekli karıştırıcı gereksiz CPU (§2) |
| FFT | 512 nokta, radix-2, yerinde, `float` | Basit, küçük, 3DS VFP'sine uygun; N tek sabit (§3.5) |
| Ölçek | Tek taraflı genlik: `|X[k]|/N`, k>0 için ×2 | 0..1 aralığı, DC ve sinüs aynı ölçekte, test edilebilir |
| İlk doğrulama | PC koşucusu, döngüde 64 örneklik sinüs `.pcm` | Fazdan bağımsız, numpy ile bağımsız hesaplanabilir (§4) |

---

## 0. Bugünkü durum

- `tools/as2c/lib/flash/media/SoundMixer.as:34-46` `computeSpectrum` her zaman **1024 float sıfır** yazıyor
  (4096 bayt). Gerekçe yorumu: "The backend gives no PCM to the CPU (the 3DS's DSP decodes it)".
- Ses backend'i (`flash/sound_backend.c` → `flash/media.h` → `platform/3ds/media.c`) NDSP donanımına
  wave buffer kuyrukluyor. DSP PCM'i kendisi çözüp hoparlöre karıştırıyor; uygulama çekirdeği karışımı
  görmüyor (`platform/3ds/media.c:1-20`).
- PC koşucusunda ses backend'i (`platform/host/media.c`) **sessiz**: yalnız süre/konum tutuyor, örnekleri
  hiç saklamıyor.
- `T_Spectrum` bugünkü 4096 baytlık davranışı sabitliyor (`tools/as2c/tests/cases/T_Spectrum.expected`:
  `4096 true / 0 / 4096`).
- Kayıtlar: `audit/OPEN_WORK.md` ("Doğruluk") ve `audit/plans/BIG_PROJECTS_PLAN.md` §5.2 aynı eksiği yazıyor;
  §5.2-B (ses yokken sıfır) uygulanmış sayılıyor, gerçek spektrum ertelenmiş.

**Neden DSP çıkışı okunamıyor?** libctru NDSP'sinde `ndspSetCapture()` bir `ndspWaveBuf`'a yakalama
yapar; `ndspUpdateCapture()` DSP'nin **giriş (mikrofon) yakalama** tamponunu (`ndspVars[6]`) kopyalar,
hoparlör karışımını değil (`libctru/source/ndsp/ndsp.c`, `ndspSync`/`ndspUpdateCapture`). Aux çıkış
geri çağrısı (`ndspAuxSetCallback`) ise libctru'da çağrılmıyor ("TODO: call aux user callback if
enabled"). Yani gerçek karışımı CPU'ya getirmenin NDSP API'sinde bir yolu yok; yazılım çözme/karıştırma
zorunlu.

---

## 1. Flash'ın computeSpectrum sözleşmesi

### 1.1 Çıktı: 512 float, 256 sol + 256 sağ

Adobe AS3 referansı (`SoundMixer.computeSpectrum`, §Parameters):

> "The size of the ByteArray object created is fixed to 512 floating-point values, where the first
> 256 values represent the left channel, and the second 256 values represent the right channel."

Yani **kanal başına 512 değil, toplam 512 değer**: 256 sol, sonra 256 sağ, her biri IEEE-754
32-bit float, **2048 bayt**. "512/kanal = 1024 float = 4096 bayt" yaygın bir yanlış anlama; portun
bugünkü kodu da bu yanlışa göre yazılmış görünüyor (muhtemelen Ruffle'ın 1024 çerçevelik stereo
geçmişinden türetilmiş).

Bağımsız iki uygulama aynı sözleşmeyi veriyor:

- **Ruffle** (`core/src/avm2/globals/flash/media/sound_mixer.rs`, `compute_spectrum`): çıktı
  `bytearray.set_length(256 * 2 * 4)` = 2048; önce 256 sol, sonra 256 sağ değer yazılır.
- **Lightspark** (`src/scripting/flash/media/flashmedia.cpp`, `SoundMixer::computeSpectrum`):
  `for (int i = 0; i < 4*512; i++) output->writeByte(0);` = 2048 bayt, yani 512 float.

Diğer sözleşme ayrıntıları:

- **Konum:** çağrıdan sonra `ByteArray.position` 0'dır (Adobe örneği hemen `bytes.readFloat()`
  okuyor; Ruffle `set_position(0)` yapıyor).
- **Bayt sırası (endianness):** değerler `ByteArray`'ın o anki `endian`'ıyla yazılır; varsayılan
  **big-endian**'dır (`as3/bytes.c:30-31`; `As3Bytes_writeFloat` → `write_uint` bayt sırasını
  `b->endian`'a göre çevirir, `as3/bytes.c:422-428, 513-519`). `ba.endian = "littleEndian"` yapılmışsa
  float'lar little-endian yazılır.
- **Değer aralığı:** dalga (FFT kapalı) −1.0..1.0; FFT modunda genlikler negatif olmayan değerler
  (bizim ölçeğimizde 0..1; Ruffle'ın log ölçeği 1'i aşabilir). Normalize edilmiş float'lar.
- **FFT modu:** spektrum; düşük frekanslar solda, yüksek frekanslar sağda (döküman).
- **stretchFactor:** 0 → 44.1 kHz, 1 → 22.05 kHz, 2 → 11.025 kHz örnekleme (döküman); yani büyük
  değer daha düşük çözünürlük/tekrar demek.
- **Ses yokken:** "If all sounds are stopped, the outputArray object is filled with zeros."
  (Uzunluk yine 2048 olur; Ruffle da uzunluğu her durumda 2048 yapıyor.)
- **Güvenlik kısıtı:** "If any sounds are not available due to security restrictions
  (areSoundsInaccessible == true), the outputArray object is left unchanged." Portta
  `areSoundsInaccessible()` her zaman `false` (`SoundMixer.as:29-32`), yani bu durum yok.
- **`outputArray` null ise:** Flash `TypeError` verir (Ruffle `args.get_object(..., "sound")`
  ile hata veriyor). Port bugün sessizce dönüyor; bu bir ADAPTATION'dır, korunacaksa yorum
  yazılmalı, düzeltilecekse ayrı bir küçük iş.

### 1.2 Ruffle'ın boru hattı (tersine mühendislik)

Ruffle'ın ses backend'i karışımı kendisi yapar ve son çıktıyı halka tamponda tutar:

- `core/src/backend/audio/mixer.rs`: `CircBuf` 2048 stereo çerçeve tutar; `push()` her karıştırılan
  çerçeveyi yazar, `get()` yazılmayan yarıyı (son tam 1024 çerçeve) verir. `mix_audio` her çıktı
  çerçevesinde tüm sesleri tek tek çözüp dönüşümle (volume/pan) toplar, sonra `output_memory.push()`.
- `core/src/backend/audio.rs`: `AudioBackend::get_sample_history() -> [[f32; 2]; 1024]`.
- `sound_mixer.rs::compute_spectrum`:
  - `hist = audio.get_sample_history()` (1024 stereo çerçeve).
  - **FFT modu:** 2048 noktalı gerçek FFT; girişin **yalnız ilk 512 çerçevesi** doldurulur, kalanı sıfır.
    Sonuç binlerinin **gerçek kısmına** `postproc(x) = max(0, ln(|x|)) / 4` uygulanır, ilk 512 bin
    alınır. (Yorum: "Flash Player appears to do a 2048-long FFT with only the first 512 samples filled
    in... This function was reverse-engineered with blood and tears.")
  - **stretchFactor == 0:** `hist[i] = hist[2*i]` (i<256), yani ilk 512 değer 256'ya seyreltilir.
  - **stretchFactor > 0:** `repeats = max(stretch-1, 1)`; her değer `repeats` kez yazılır (1 ve 2 aynı).
  - Yazım: ilk 256 sol değer (tekrarlarla), sonra 256 sağ değer; toplam 2048 bayt; sonunda konum 0.

Bu, Flash'ın *belgelenmiş* boyutuyla uyuşuyor ama FFT ayrıntıları (2048 nokta, ilk 512 örnek, log
ölçeği) yalnız Ruffle'ın gözlemine dayanıyor. Bizim ilk dilimde bunları birebir kopyalamak yerine
N=512 ile sade bir boru hattı kuruyoruz (§3.5); N ve ölçek tek bir sabitten değiştirilebilir.

### 1.3 Portun bugünkü sapması

| Konu | Flash (kanıt) | Port bugün | Öneri |
| --- | --- | --- | --- |
| Uzunluk | 2048 bayt (Adobe, Ruffle, Lightspark) | 4096 bayt (`SoundMixer.as:42-45`, `T_Spectrum`) | 2048'e geç; `T_Spectrum` gerekçesiyle güncellenir |
| İçerik | Gerçek karışımın FFT'si/dalgası | Hep sıfır | A tasarımı (§2.1) |
| `position` | 0 | 0 | korunur |
| `endian` | ByteArray'ınki (varsayılan big) | big (writeFloat) | korunur |
| null argüman | TypeError | sessiz dönüş | karar: ADAPTATION yorumu veya düzeltme |

Bir oyun gerçekten 4096 baytlık eski davranışa bağlıysa (ilk 256'dan sonrasını okuyorsa), 2048'e
geçmeden önce oyunların üretilmiş C'sinde `computeSpectrum` kullanımı taranmalı; bağlıysa ilk 256
değer doğru yazılıp kalanı sıfırlanarak 4096 uzunluk korunabilir (ADAPTATION yorumuyla).

---

## 2. Tasarım seçenekleri

### 2.0 Neden "DSP çıktısını yakala" yok

Yukarıda §0: `ndspSetCapture` giriş (mikrofon) yakalar; aux geri çağrısı çağrılmıyor; NDSP'nin
karışım çıkışını CPU'ya veren bir API'si yok. Bu yüzden her tasarım bir miktar yazılım çözme
içerir. (Tek istisna: sesi tamamen yazılımla çalıp DSP'yi bırakmak - B'nin en büyük hali - ki bu
mevcut mimariyi tersine çevirir.)

### 2.1 A - İstek anında yazılım çözme + gölge karıştırma (önerilen)

`SoundMixer.computeSpectrum` çağrıldığında:

1. Platformdan **son 1024 stereo çerçeve** istenir (`FlashMediaBackend_sampleHistory`).
2. Platform her çalan ses için, o anki DSP konumundan geriye doğru 1024 çerçevelik pencereyi
   yeniden kurar: kaynak örnekleri çözer (DSP-ADPCM veya PCM), sesin volume/pan kazancını uygular,
   toplar.
3. `flash/sound_backend.c` FFT/dalga dönüşümünü yapar ve ByteArray'i yazar.

**Gerekir:** kaynak erişimi (bellekteki veri ya da ayrı bir `FILE*`), DSP-ADPCM çözücü (§3.4),
konum eşlemesi (`consumed + ndspChnGetSamplePos`), 44100'e yeniden örnekleme (doğrusal
interpolasyon), kazanç formülünün `apply_mix` ile aynı olması.

**Bellek [tahmin]:** pencere 1024×2×4 = 8 KB; FFT 2×512×4 = 4 KB; span tamponu ~4 KB; twiddle 2 KB →
**~15-20 KB BSS** (linear heap değil, normal RAM).

**CPU [tahmin, ölçülmeli]:** çağrı başına 24 ses en kötü ~1-2 ms (ADPCM çözme + karıştırma + FFT),
tipik 2-4 ses ~0,2-0,5 ms. Yalnız çağrıldığında; 60 fps'te her karede çağrılsa bile tipik < %5 CPU.

**Yapabildikleri:** 3DS ve PC'de gerçek, sıfır olmayan spektrum; dalga modu; stretch; küçük bellek;
test edilebilir (PC'de deterministik).
**Yapamadıkları:** DSP çıkışıyla örnek-örnek aynı değil (donanım yeniden örnekleme/klipleme,
ADPCM yuvarlaması); streamed seslerde dosya okuma gerekir; `leftPeak/rightPeak` güncellemez;
duraklatılmış seste pencere yeniden kurulduğu için "çalıyor" görünebilir (portta duraklatma yok).

### 2.2 B - Sürekli yazılım karıştırıcı + geçmiş halkası

Oyun çalışırken her kare (veya ayrı ses iş parçacığında) çalan tüm sesler ileri doğru çözülür,
karıştırılır ve bir halkaya yazılır; `computeSpectrum` halkadan son 1024 çerçeveyi okur.

**Gerekir:** ses iş parçacığı/kilit disiplini, halka tampon, her ses için sürekli çözücü durumu,
DSP ile senkron ve kayma (drift) yönetimi, döngü ve stream sınırlarının doğru yürütülmesi.

**Bellek [tahmin]:** 8192 çerçeve halka (gecikmeleri yutmak için) = 64 KB + ses başına durum ~1 KB.
**CPU [tahmin]:** sürekli 44 100 örnek/s × 24 ses × ~10 işlem ≈ 10M işlem/s; ARM11 268 MHz'de
%10-25 (ADPCM çözme dahilse daha fazla), DSP zaten aynı işi bedava yaparken.

**Yapabildikleri:** gerçek geçmiş (duraklatma/boşluklar dahil), `leftPeak/rightPeak`, dalga modu
daha doğru; ileride tam yazılım ses yolu için temel.
**Yapamadıkları:** 3DS'te DSP'nin karışımını birebir vermez (yine bir yeniden örnekleme/klipleme
modeli), sürekli maliyet, iş parçacığı riski. Visualizer dışında bir kazanç yok.

### 2.3 C - Yalnız PC koşucusu

Aynı FFT/ByteArray kodu PC'de (`platform/host/media.c` .pcm örneklerini saklar ve karıştırır),
3DS'te `FlashMediaBackend_sampleHistory` hep 0 döner (bugünkü sıfır davranışı).

**Yapabildikleri:** FFT ve çıktı sözleşmesini düşük riskle doğrulamak; PC'de oynayan oyunlarda gerçek
spektrum.
**Yapamadıkları:** konsolda özellik yok - portun amacı 3DS olduğu için tek başına yeterli değil;
A'nın ilk adımı olarak değerlidir.

### 2.4 Karşılaştırma

| | A (istek anında) | B (sürekli karıştırıcı) | C (yalnız PC) |
| --- | --- | --- | --- |
| 3DS'te gerçek spektrum | evet | evet | hayır |
| Sürekli CPU | yok | %10-25+ [tahmin] | yok |
| RAM | ~15-20 KB | 64 KB+ | ~15-20 KB (PC) |
| DSP çıkışına benzerlik | iyi (yeniden örnekleme modeli) | iyi | iyi (PC'de) |
| Karmaşıklık | orta | yüksek | düşük |
| `leftPeak/rightPeak` | hayır | evet | hayır |
| Test edilebilirlik | yüksek (PC'de deterministik) | orta | yüksek |

**Karar: A.** B yalnız bir oyun gerçek geçmiş isteyince (ör. duraklatılmış sesin dalgası) veya tam
yazılım ses yolu gündeme gelince. C, A'nın PC doğrulama adımı olarak kullanılır.

---

## 3. Önerilen ilk dilim: A

### 3.1 Dosya ve fonksiyonlar

| Dosya | Değişiklik |
| --- | --- |
| `flash/media.h` | `FLASH_SPECTRUM_FRAMES` 1024, `FLASH_SPECTRUM_RATE` 44100; `uint32_t FlashMediaBackend_sampleHistory(float *out, uint32_t frames);` bildirimi |
| `flash/sound_backend.h` | `void SoundBackend_computeSpectrum(As3Bytes *ba, bool fftMode, int32_t stretch);` |
| `flash/sound_backend.c` | native gövde: pencere → FFT/dalga → stretch → ByteArray (2048 bayt, konum 0) |
| `flash/fft.h`, `flash/fft.c` (**yeni**) | `void Fft_radix2(float *re, float *im, int n);` (n 2'nin kuvveti) + normalizasyon yardımcısı |
| `flash/dspadpcm.h`, `flash/dspadpcm.c` (**yeni, 2. dilim**) | `void DspAdpcm_frame(const uint8_t frame[8], const int16_t coefs[16], int *h0, int *h1, int16_t out[14]);` |
| `platform/3ds/media.c` | `FlashMediaBackend_sampleHistory`: ses başına konum + kazanç + ADPCM/PCM pencere çözme + karıştırma |
| `platform/host/media.c` | aynı arayüz: `.pcm` ve `fromPcm` örneklerini sakla, `getTimer` konumundan karıştır; `setTransform` volume/pan saklar |
| `tools/as2c/lib_native/flash/media/SoundBackend.as` | `public static function computeSpectrum(ba:ByteArray, fft:Boolean, stretch:int):void {}` |
| `tools/as2c/lib/flash/media/SoundMixer.as` | gövde: `SoundBackend.computeSpectrum(ba, FFTMode, stretchFactor);` |
| `tools/as2c/tests/cases/T_Spectrum.as/.expected` | 2048 sözleşmesi + oynayan ton testi (aşağıda) |
| `tools/as2c/tests/cases/sounds/tone.pcm` | 64 örneklik sinüs periyodu (üretici betikle; 128 bayt) |
| `tools/as2c/tests/spectrum_expected.py` | `tone.pcm`'i üretir ve numpy ile beklenen bin değerlerini yazar |
| `tools/as2c/tests/run_tests.py` | `embed_files()`: `cases/sounds` → `build/files/sounds` |
| `tools/api_registry/flash_api.json` | `computeSpectrum` durumu `partial` + test referansı (`tools/api_registry/build.py` yeniden çalışır) |

`flash/*.c` dosyaları derlemeye otomatik girer (`tools/port.py:133`, `sorted((ENG / "flash").glob("*.c"))`),
yeni dosya için yapı değişikliği gerekmez.

### 3.2 Arayüz

`flash/media.h`:

```c
/* Son `frames` stereo çerçevenin karışımı, 44100 Hz, sol/sağ iç içe, -1..1 (Flash computeSpectrum).
   Yazılan çerçeve sayısı: hiç ses çalmıyorsa 0 (out sıfırlanır). Yavaş (çözer): yalnız spektrum istenince. */
uint32_t FlashMediaBackend_sampleHistory(float *out, uint32_t frames);
```

`flash/sound_backend.h`:

```c
/* SoundMixer.computeSpectrum: ba <- Flash'ın 512 float'ı (256 sol + 256 sağ).
   fftMode: frekans spektrumu (0..1), değilse dalga (-1..1); stretch: Flash'ın stretchFactor'ı. */
void SoundBackend_computeSpectrum(As3Bytes *ba, bool fftMode, int32_t stretch);
```

`SoundMixer.as` gövdesi (mevcut sıfır döngüsü kalkar):

```actionscript
public static function computeSpectrum(outputArray:Object, FFTMode:Boolean = false, stretchFactor:int = 0):void
{
	var ba:ByteArray = outputArray as ByteArray;
	if (ba == null)
		return; // ADAPTATION: Flash TypeError verir; port bugüne dek sessizce döndü
	SoundBackend.computeSpectrum(ba, FFTMode, stretchFactor);
}
```

### 3.3 Veri yapıları

`flash/sound_backend.c` (modül düzeyi, GC kökü gerekmez - işaretçi tutmuyorlar):

```c
enum {
	SPECTRUM_FRAMES = 1024, /* Flash'ın son 1024 stereo çerçevesi (dalga modu için) */
	SPECTRUM_BINS = FFT_N / 2 /* 256: kanal başına yazılan değer (FFT_N: flash/fft.h) */
};
static float spectrumMix[SPECTRUM_FRAMES][2]; /* backend'in doldurduğu pencere */
static float fftRe[FFT_N], fftIm[FFT_N];      /* çalışma tamponları */
```

`flash/fft.h`: `enum { FFT_N = 512 };` (2'nin kuvveti; N/2 = 256 bin).
`flash/fft.c` (kendi içinde `static`): `float fftCos[FFT_N / 2], fftSin[FFT_N / 2];`
ve `bool fftReady;` - twiddle tablosu ilk çağrıda kurulur (2 KB).

`platform/3ds/media.c` (mevcut `Voice`'a eklenecek alan `startSample`; başka kalıcı durum yok):

```c
#define SPAN_MAX (2 * 1024 + 4) /* 1024 çerçeve × en çok 2,0 kaynak örnek/çıktı örneği + 4 */
static int16_t span[SPAN_MAX]; /* bir kanalın çözülmüş kaynak penceresi (kanal kanal yeniden kullanılır) */
```

`platform/host/media.c`: mevcut paralel dizilere `int16_t *pcmOf[]`, `uint32_t samplesOf[], rateOf[]`
ve `Voice`'a `Number volume, pan;` eklenir.

### 3.4 3DS kaynağı: DSP-ADPCM ve PCM penceresi

`.dsp` biçimi `tools/dspadpcm/dspenc.c:11-25`'te yazılı: 32 bayt başlık, kanal başına 16 `s16` katsayı,
`ctxStep` çerçevede bir kaydedilmiş çözücü durumu `{u16 index, s16 history0, s16 history1, u16 0}` ve
kanal başına ADPCM çerçeveleri (8 bayt = 14 örnek, 4 bit nibble).

Çözme formülü zaten Python'da var (`tools/dspadpcm/test_dspenc.py:48-68`, DSP'nin kendi formülü):

```python
v = clamp16((((n * scale) << 11) + 1024 + c1 * h1 + c2 * h2) >> 11)
```

burada `h1` son örnek, `h2` ondan önceki, `c1/c2 = coefs[(header>>4)*2 + 0/1]`, `scale = 1 << (header & 15)`,
`n` işaretli nibble. C karşılığı (§3.1 `DspAdpcm_frame`) aynı tamsayı aritmetiği olmalı; testte Python
referansıyla **birebir** karşılaştırılır.

Rastgele erişim: istenen ilk çerçeveden önceki en yakın kaydedilmiş durum `ctx[c] + (frame / ctxStep) * 4`
ile bulunur; oradan itibaren en çok `ctxStep` çerçeve + pencere kadar çözülüp baştaki örnekler atılır.
En kötü geri sarma `ctxStep*14 = 896` örnektir.

Pencerede `k` çıktı örneği için kaynak konumu:

```
sourceAt(j) = pos - (frames - 1 - j) * (rate / 44100.0)
pos        = vo->consumed + ndspChnGetSamplePos(vo->chn[0])
```

Döngü çalan seste `sourceAt` `samples`'a göre mod alınır; çalmayan/başlamamış aralık sessizdir
(`vo->startSample` ile). Kaynak bir kez span'a çözülür, sonra doğrusal interpolasyonla karıştırılır.

Kazanç `apply_mix` ile aynı olmalı (`platform/3ds/media.c:507-530`):

```c
volume *= FlashMediaBackend_masterVolume;
if (s->music && !FlashMediaBackend_musicEnabled) volume = 0;
left  = volume * (pan > 0 ? 1 - pan : 1);
right = volume * (pan < 0 ? 1 + pan : 1);
/* mono: örnek hem sol hem sağa; stereo: kanal 0 sol, kanal 1 sağ */
```

### 3.5 FFT: 512 nokta radix-2

Yerinde, yinelemeli, `float`, bit-ters çevirme + kelebek. Twiddle tablosu ilk çağrıda bir kez kurulur
(portun `static bool` alışkanlığı gibi). Taslak:

```c
static void fft_prepare(int n)
{
	if (fftReady) {
		return;
	}
	for (int i = 0; i < n / 2; i++) {
		double a = -2.0 * 3.14159265358979323846 * i / n;
		fftCos[i] = (float)cos(a);
		fftSin[i] = (float)sin(a);
	}
	fftReady = true;
}

void Fft_radix2(float *re, float *im, int n)
{
	fft_prepare(n);
	for (int i = 1, j = 0; i < n; i++) { /* bit ters çevirme */
		int bit = n >> 1;
		for (; j & bit; bit >>= 1) {
			j ^= bit;
		}
		j ^= bit;
		if (i < j) {
			float t = re[i]; re[i] = re[j]; re[j] = t;
			t = im[i]; im[i] = im[j]; im[j] = t;
		}
	}
	for (int len = 2; len <= n; len <<= 1) {
		int half = len >> 1, step = n / len;
		for (int i = 0; i < n; i += len) {
			for (int k = 0; k < half; k++) {
				float cr = fftCos[k * step], ci = fftSin[k * step];
				int a = i + k, b = a + half;
				float vr = re[b] * cr - im[b] * ci;
				float vi = re[b] * ci + im[b] * cr;
				re[b] = re[a] - vr; im[b] = im[a] - vi;
				re[a] += vr; im[a] += vi;
			}
		}
	}
}
```

Gerçek giriş için `im = 0`, sonra karmaşık FFT (512'de maliyet önemsiz; gerçek-FFT hilesi erken
optimizasyon). Bin genliği tek taraflı:

```c
float mag = sqrtf(re[k] * re[k] + im[k] * im[k]) / FFT_N;
if (k > 0) {
	mag *= 2; /* DC 1/N, sinüs 2/N: her ikisi de genlik verir */
}
```

Pencere: FFT girişi olarak geçmişin **son 512 çerçevesi** kullanılır (Ruffle ilk 512'yi kullanıyor;
bizimki o anki konuma daha yakın). Pencere fonksiyonu (Hann) ilk dilimde yok - Ruffle da uygulamıyor;
periyodik test tonunda sızıntı zaten sıfır.

### 3.6 Çıktı eşlemesi ve stretch

`SoundBackend_computeSpectrum`:

1. `FlashMediaBackend_sampleHistory(&spectrumMix[0][0], SPECTRUM_FRAMES)`.
2. `fftMode` ise her kanal için 512 noktalı FFT → 256 genlik; değilse dalga (-1..1): pencerenin
   **en yeni 256 çerçevesi** (Ruffle geçmişin ilk 256'sını yazıyor; bizimki o anki konuma daha yakın).
3. `stretch` uygulanır. Ruffle'ın kuralları temel alınır: `stretch == 0` → her ikinci değer
   (yalnız yeterli bin varsa; N=512'de 256 bin olduğu için **seyreltme yapılamaz**, değerler olduğu
   gibi kalır - N≥1024'e geçilince Ruffle kuralı uygulanır); `stretch > 0` → `repeats = max(stretch-1, 1)`,
   her değer `repeats` kez, 256 değeri aşmadan.
4. `As3Bytes_set_length(ba, 2048); ba->position = 0;` sonra 256 sol + 256 sağ `As3Bytes_writeFloat`
   (ByteArray'ın endian'ı korunur); sonda `ba->position = 0`.

Ses yoksa (adım 1 → 0) tüm 512 değer sıfırdır; uzunluk yine 2048, konum 0.

### 3.7 İş sırası (her adım kendi kabulüyle)

1. **Sözleşme + FFT:** `flash/fft.c`, `sound_backend.c` native iskeleti (pencere yokken sıfır),
   `SoundMixer.as`/`SoundBackend.as`; `T_Spectrum` 2048'e güncellenir. Kabul: testler yeşil
   (`python tools/as2c/tests/run_tests.py T_Spectrum`), ses yokken 2048 sıfır.
2. **Host karıştırıcı:** `platform/host/media.c` `.pcm`/`fromPcm` örnek saklama, konum, kazanç,
   doğrusal interpolasyon; `T_SpectrumPlay` + `spectrum_expected.py`. Kabul: bin 4 = 0.5 (3 hane),
   tek yüksek bin, dalga periyodu 128, sönen ses → sıfır.
3. **3DS PCM:** `platform/3ds/media.c` aynı pencere (`.pcm` ve yapılmış sesler; bellekteki veri).
   Kabul: `--3ds` ile aynı test Azahar'da aynı satırları verir.
4. **3DS DSP-ADPCM:** `flash/dspadpcm.c` + `DspAdpcm_frame` birim testi (Python referansıyla birebir),
   sonra `.dsp` penceresi (bellekteki veri; `s->ctx` ile). Kabul: ton `.dsp`'si bin 4'te ~0.5.
5. **Streamed .dsp:** pencere için ayrı `FILE*` (reader thread'in `vo->file`'ına dokunmadan), en çok
   birkaç ses; SD okuması ölçülür. Kabul: uzun müzikte spektrum sıfır değil, kare süresi ölçülen
   artışla raporlanır.

### 3.8 Kabul ölçütleri

- `computeSpectrum(ba, ...)` her durumda 2048 bayt bırakır, konum 0; ses yokken hepsi sıfır.
- Oynayan periyodik `.pcm` seste FFT tepesi beklenen binde (±%1), diğer binler < 0,01.
- `T_SpectrumPlay` PC'de ve `--3ds`'te aynı çıktıyı verir (Azahar).
- DSP-ADPCM çözücü, `test_dspenc.py` referansıyla birebir aynı örnekleri verir.
- Her yeni ADAPTATION yorumu taşır (AGENTS.md kural 4).

---

## 4. Test stratejisi

### 4.1 Test sinyali: 64 örneklik periyot

`tone.pcm`: 22050 Hz mono PCM16 LE, 64 örnek: `round(16384 * sin(2π i / 64))`, `i = 0..63`.
`Sound.play(0, 0x7fffffff)` ile döngüde çalınır. Periyot 64 kaynak örneği; 44100'te 128 çıktı örneği.
Pencere 512 çıktı örneği = tam 4 periyot → **hangi fazda olursa olsun** spektrum aynıdır; test
zamanlamaya bağlı değildir. (Döngü sınırında da sinüs periyodik olduğu için dikişsizdir.)

### 4.2 Bağımsız beklenen değerler (numpy)

`tools/as2c/tests/spectrum_expected.py` (özet):

```python
import numpy as np
N, rate, src, period = 512, 44100, 22050, 64
step = src / rate
for frac in np.linspace(0, 1, 101):  # bilinmeyen faz: hepsi aynı sonucu vermeli
    idx = np.arange(N) * step + frac
    i0 = np.floor(idx).astype(int); fr = idx - i0
    x = 0.5 * ((1 - fr) * np.sin(2 * np.pi * i0 / period) + fr * np.sin(2 * np.pi * (i0 + 1) / period))
    m = np.abs(np.fft.rfft(x, N)) * 2 / N
    assert abs(m[4] - 0.5) < 0.001 and m[:4].max() < 1e-3 and m[5:20].max() < 1e-3
print("bin 4 = 0.4995..0.4997; diğerleri < 0.001")
```

Ölçülen aralık: bin 4 için 0,49955-0,49970 (faza göre); 3 haneye yuvarlanınca her zaman **0,5**.
Beklenen `.expected` satırları bu yüzden kararlıdır.

### 4.3 `T_SpectrumPlay.as` (PC koşucusu)

```actionscript
var s:Sound = new Sound();
s.load(new URLRequest("sounds/tone.pcm"));      // run_tests.py embed_files: cases/sounds -> build/files/sounds
var ch:SoundChannel = s.play(0, 0x7fffffff);
var ba:ByteArray = new ByteArray();
SoundMixer.computeSpectrum(ba, true, 0);
trace("fft", ba.length, ba.position);            // 2048 0
ba.position = 0;
var peak:Number = 0, peakBin:int = -1, loud:int = 0;
for (var i:int = 0; i < 256; i++) {
	var m:Number = ba.readFloat();
	if (m > peak) { peak = m; peakBin = i; }
	if (m > 0.01) loud++;
}
trace("peak", peakBin, Math.round(peak * 1000) / 1000, loud);  // 4 0.5 1
ba.position = 0;
SoundMixer.computeSpectrum(ba, false, 1);        // dalga, stretch 1: seyreltme yok
var w:Array = [], bad:int = 0, max:Number = 0;
for (i = 0; i < 256; i++) { w.push(ba.readFloat()); max = Math.max(max, w[i]); }
for (i = 0; i < 128; i++) if (Math.abs(w[i] - w[i + 128]) > 0.001) bad++;
trace("wave", Math.round(max * 1000) / 1000, bad);              // 0.5 0
ch.stop();
SoundMixer.computeSpectrum(ba, true, 0);
trace("stopped", ba.length, ba.position, ba[0]); // 2048 0 okunan ilk bayt 0
```

Beklenen dosya (3 haneli yuvarlama sayesinde C FFT'sinin küçük farklarına dayanıklı):

```
fft 2048 0
peak 4 0.5 1
wave 0.5 0
stopped 2048 0 0
```

Ek küçük testler:

- **DC/endian:** tüm örnekleri sabit bir `.pcm`; `ba.endian = "littleEndian"` ile çağırıp ilk 4 baytı
  `readUnsignedInt` ile oku: big-endian çağrıyla farklı olmalı. (computeSpectrum'un ByteArray'ın
  endian'ını onurlandırdığını sabitler.)
- **Boş dizi:** `small.writeUTF("keep")` sonrası çağrı uzunluğu 2048 yapar (mevcut test korunur).
- **Ses yokken toplam:** mevcut `T_Spectrum`'un `sum` kontrolü 2048 float üzerinde 0.

### 4.4 3DS (`--3ds`) ve `.dsp`

Aynı `T_SpectrumPlay` Azahar'da koşar (test dosyaları `.3dsx` romfs'ine gömülüyor,
`run_tests.py:2468-2483`). Ek olarak `tone.dsp` (aynı sinüs, `dspenc`) ile ikinci bir test: DSP-ADPCM
kayıplı olduğu için tolerans daha geniş (bin 4 ±%5, diğer binler < 0,05). DSP-ADPCM çözücünün
doğruluğu asıl olarak birim testiyle sabitlenir: `DspAdpcm_frame` çıktısı `test_dspenc.py:decode()`
ile birebir karşılaştırılır (tamsayı aritmetiği, tolerans yok).

### 4.5 Test edilmeyenler (açıkça)

- Gerçek 3DS donanımı: yalnız Azahar emülatörü; kulakla duyulan çıkış ile spektrumun aynı olup
  olmadığı doğrulanamaz.
- Flash Player'ın gerçek FFT ölçeği: elimizde Flash yok; Ruffle'ın tersine mühendisliği referans.
- Her oyunun kendi spectrogram görselleştirmesi: oyunlar aranmalı (bugün hangi oyunun
  `computeSpectrum` çağırdığı bilinmiyor).

---

## 5. Riskler ve açık sorular

**Riskler**

1. **Flash'a birebir uyum belirsiz.** FFT penceresi, N (Ruffle 2048 diyor), log ölçeği ve stretch
   yalnız Ruffle'ın gözlemine dayanıyor. Bizim N=512 sade hattı frekans eşlemesinde ondan farklı
   olacak. Azaltma: N, ölçek ve postproc'u tek sabit/tek fonksiyonda topla; gerekirse N=2048'e geç.
2. **Ölçek farkı oyun eşiklerini bozabilir.** Bir oyun `spectrum[i] > 0.5` gibi bir eşikle oynuyorsa,
   normalize genlik ile Ruffle'ın log ölçeği farklı sonuç verir. Görselleştirme dışında kullanım
   varsa Flash postproc'u birebir alınmalı.
3. **DSP çıkışı ile spektrum aynı değil.** Donanım yeniden örneklemesi, yumuşak klipleme ve ADPCM
   yuvarlaması bizim modelimizde yok. Görselleştirme için kabul edilebilir; ritim/oynanış için
   kullanılabiliyorsa kabul edilemez.
4. **Konum/döngü eşlemesi.** `ndspChnGetSamplePos` wave buffer içi konum; döngü, `startTimeMs`
   ofseti ve buffer sınırında pencere bölünebilir. Pencere başı `startSample`'dan önceyse sessiz
   sayılmalı; döngüde mod alınmalı. Hatalı mod alma uydurma periyodik içerik üretir.
5. **Streamed sesler.** Oyun thread'inde SD okumak kare takılması yapabilir; `vo->file` reader
   thread ile paylaşılamaz. Ayrı `FILE*` + sınırlı ses sayısı; ya da reader thread'de çözülmüş
   pencere önbelleği (daha sonraki dilim).
6. **CPU en kötü durumda.** 24 ses × her kare çağrı ~%9-17 ARM11 [tahmin]. Azaltma: yalnız kazancı
   sıfır olmayan sesler, çözülmüş pencere önbelleği, ses sayısı sınırı; ölçmeden kabul etme.
7. **Bellek türü.** Yeni tamponlar BSS'te (normal RAM); 16 MB linear heap ile yarışmaz. Yine de
   `runtime.log`/census ile ölçülmeli.
8. **Çıktı sözleşmesi değişikliği.** 4096 → 2048, bir oyunu bozabilir. Geçişten önce oyunların
   üretilmiş C'sinde `computeSpectrum` kullanımı taranmalı; bağlıysa ADAPTATION ile 4096 korunur.

**Açık sorular**

- Hangi oyunlar `computeSpectrum` çağırıyor ve çıktının neresini okuyor (ilk 256? 512? tamamı)?
  Elimizde oyun depoları yokken bilinmiyor; `all_games.py check` öncesi taranmalı.
- Flash 1024 float mı yazıyor? (Üç bağımsız kaynak 512 diyor; gerçek cihazda doğrulanamadı.) Eğer
  bir oyun testi 4096'yı gerçek Flash'tan aldıysa bu belge yeniden bakılmalı.
- DSP-ADPCM çözücü ile donanım DSP'sinin yuvarlaması birebir mi? `test_dspenc.py` formülü DSP'nin
  kendi formülü; yine de Azahar'da duyulan ile karşılaştırılamaz.
- Sesin "duyulan" karışımı, Music ayarı kapalıyken spektrumda da sıfır olmalı mı? Öneri: evet
  (`apply_mix` ile aynı); ama bir visualizer müzik kapatılınca canlanmalıysa ayrı kazanç gerekir.
- `SoundMixer.soundTransform.volume` iki kez mi uygulanıyor? `Sound.begin` volume'u zaten
  çarpıyor (`Sound.as:142`), `SoundBackend_setMasterVolume` AS3 tarafından hiç çağrılmıyor
  (yalnız bildirim var). Spektrum `apply_mix` formülünü aynen kullanmalı; bu konu ayrı bir denetim.

---

## 6. Kaynaklar

**Ruffle (okunan dosyalar):**

- `core/src/backend/audio.rs` — `AudioBackend`, `get_sample_history() -> [[f32; 2]; 1024]`,
  `SoundTransform`, `AudioManager` (https://raw.githubusercontent.com/ruffle-rs/ruffle/master/core/src/backend/audio.rs)
- `core/src/backend/audio/mixer.rs` — `CircBuf` (2048 çerçeve, 1024'lük yarı), `mix_audio`,
  `get_sample_history`, `SoundInstance`, `DecoderStream`, resampler
  (https://raw.githubusercontent.com/ruffle-rs/ruffle/master/core/src/backend/audio/mixer.rs)
- `core/src/backend/audio/decoders.rs` — `Decoder`, `make_decoder`, `make_stream_decoder`,
  `SeekableDecoder` (https://raw.githubusercontent.com/ruffle-rs/ruffle/master/core/src/backend/audio/decoders.rs)
- `core/src/backend/audio/decoders/pcm.rs` ve `decoders/adpcm.rs` — PCM ve Flash ADPCM çözücüleri
  (https://raw.githubusercontent.com/ruffle-rs/ruffle/master/core/src/backend/audio/decoders/pcm.rs,
  https://raw.githubusercontent.com/ruffle-rs/ruffle/master/core/src/backend/audio/decoders/adpcm.rs)
- `core/src/avm2/globals/flash/media/sound_mixer.rs` — `compute_spectrum` (2048 noktalı FFT, ilk 512
  çerçeve, `postproc`, stretch kuralları)
  (https://raw.githubusercontent.com/ruffle-rs/ruffle/master/core/src/avm2/globals/flash/media/sound_mixer.rs)
- `core/src/avm2/globals/flash/media/SoundMixer.as` — native bildirim
  (https://raw.githubusercontent.com/ruffle-rs/ruffle/master/core/src/avm2/globals/flash/media/SoundMixer.as)

**Diğer:**

- Adobe AS3 referansı, `flash.media.SoundMixer.computeSpectrum` (512 float; 256 sol + 256 sağ;
  ses yokken sıfır; stretch anlamı) — help.adobe.com, 2018 sürümü.
- Lightspark `src/scripting/flash/media/flashmedia.cpp`, `SoundMixer::computeSpectrum` (2048 bayt sıfır).
- libctru `libctru/source/ndsp/ndsp.c` ve `ndsp.h` (`ndspSetCapture`, `ndspUpdateCapture`,
  `ndspAuxSetCallback`).
- Shumway `src/flash/media/SoundMixer.ts` — 1024 float yazan bir stub; sözleşme için kanıt değil,
  yalnız yaygın karışıklığın bir örneği.

**Yerel:**

- `flash/sound_backend.c`, `flash/media.h`, `platform/3ds/media.c`, `platform/host/media.c`
- `tools/as2c/lib/flash/media/SoundMixer.as`, `Sound.as`, `SoundChannel.as`
- `tools/dspadpcm/dspenc.c` (`.dsp` biçimi), `tools/dspadpcm/test_dspenc.py` (DSP çözme formülü)
- `as3/bytes.c` (`writeFloat`, endian varsayılanı)
- `tools/as2c/tests/cases/T_Spectrum.as`, `T_MadeSound.as`, `tools/as2c/tests/run_tests.py`
- `audit/OPEN_WORK.md` ("Doğruluk"), `audit/plans/BIG_PROJECTS_PLAN.md` §5.2, `docs/MIMARI_HEDEFLER.md`
