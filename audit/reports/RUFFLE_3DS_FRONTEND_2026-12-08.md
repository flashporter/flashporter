# Ruffle 3DS ön ucu - ne alınabilir (8 Aralık 2026)

**İncelenen:** [spidychoipro/ruffle-3ds](https://github.com/spidychoipro/ruffle-3ds) - Ruffle'ın (Rust Flash
Player emülatörü) native 3DS ön ucu için deneysel fork.
**Okunanlar:** kök README, `frontend-3ds/README.md`, dosya yapısı, `pointer_input.rs` ve `gpu_commands.rs` (tamamı).
**Sınır:** diğer kaynaklar (`app.rs`, `renderer.rs`, `gpu.c`, `audio.rs`...) okunmadı; kod çalıştırılmadı; gerçek donanım yok.

## 1. Proje ve ölçüm

Ruffle SWF'yi yorumlar (AVM1 + AVM2); bu fork 3DS ön ucunu ekler: Unicode dosya tarayıcısı (`sdmc:/3ds/ruffle/`),
Citro3D ile vektör çizim, bitmap/maske/desteklenmeyen karışımda CPU'ya düşme. Ses, video, Stage3D, ağ ve kalıcı
Flash kayıtları yok. Kendi README'lerinin Azahar ölçümü (gerçek donanım değil): CPU yolu 2-3.6 fps, vektör GPU
yolu ~12 fps. FlashPorter'ın çevrilmiş oyunları gerçek New 3DS'te 59 fps ölçüldü (haftalık rapor).

## 2. Kaynaktan somut bulgular

### 2.1 `pointer_input.rs` - imleç durum makinesi
- İki mod: `Movement` (oyun girdisi) ve `Cursor` (sanal fare); dokunmatik `Cursor`'a geçirir, SELECT döndürür.
- 320x240 dokunmatik koordinatı üst ekran 400x240'a ölçeklenir (`x*399/319`, `y` 239'a kırpılır).
- Dokunmatik yokken çubuk imleci sürükler: ölü bölge 0.18, hız `(len-0.18)/0.82*260` px/s, dt en çok 50 ms.
- Kare başına en çok 3 olay: `Move`, `Down`, `Up`, `Leave`.
- Tıklama sentezi: `Down`'dan önce `Move` (hit-test güncel konumu görsün), bırakınca `Up`.
- `seed(click, touch)`: oyun başlarken zaten basılı tuş/dokunmatik yutulur.
- **Bizim için:** "çubukla sanal fare" ve "başlangıçta basılı girdiyi yut" pen/PortHooks akışımızda var mı kontrol edilmeli; yoksa doğrudan alınabilir.

### 2.2 `gpu_commands.rs` - sıralı batch planı
- Tek sıralı liste: durum değişikliği de aynı listede **sıfır vertex'lik batch** olarak durur; çizim sırası birebir korunur.
- İkili stencil maskeleri iç içe desteklenir: yaz (1), kapat (2, derinlik +1), sil (3), geri yükle (4, derinlik -1); `balanced()` dengesizi reddeder.
- Her batch kendi affine matrisini taşır; dönüşüm değişince batch bölünür.
- Sınırlar: `MAX_VERTICES` 786 432, en çok 1024 batch; aşılırsa `finish()` false → CPU çizim yoluna düşülür.
- Birim testleri var (maske yaz/çiz/sil sırası, iç içe maske, taşan kare).
- **Bizim için:** `platform/3ds/gpu.c` listemiz benzer. Alınabilir: (a) iç içe maske için stencil derinliği, (b) sınır aşımında `Gpu_playSoftware` CPU yoluna temiz düşüş.

## 3. README'lerden
- **İki yollu çizim:** vektör GPU'da, karmaşık durumlar CPU'da; `flash/gpu.h`'de belgelenen yaklaşık blend'ler (HARDLIGHT ≈ OVERLAY, DIFFERENCE) için doğru sonuca düşme seçeneği.
- **Alt ekran tarayıcı deseni:** Unicode adlar, 7 satır, L/R sayfalama, dokunmatik seçim, SELECT+START çıkış - `PortHooks_buttons` yanında genel bir liste bileşeni olabilir.
- **Tanılama bayrakları:** `software` (GPU'yu kapat), `capture` (native PPM), `diag`, `run.log`; bizde "GPU'yu kapat, CPU sonucuyla karşılaştır" genel bayrağı yok.
- **Dürüst ölçüm dili:** "emülatör ölçümü donanım doğrulaması değildir" - AGENTS.md kural 7 ile aynı.

## 4. Alınmayacaklar
- **Yorumlayıcı yaklaşım (Rust + AVM2):** 3DS'te darboğaz hız; AOT çevirimiz 59 fps ile önde.
- **Ruffle kod tabanı:** 18 000+ commit; bakım yükü hedefimizle uyuşmaz.
- **Lisans:** Ruffle Apache-2.0/MIT, vendored `ctru-sys` zlib; bizim lisansla uyum ayrıca kontrol edilmeli.

## 5. Öncelikli öneriler
| Öncelik | Öneri |
| --- | --- |
| P3 | Alt ekran için genel liste/sayfalama bileşeni ve çubukla imleç girdisi |
| P3 | GPU'yu kapatıp CPU oynatıcısıyla karşılaştıran tanılama bayrağı |
| P4 | İç içe maske için stencil derinliği takibi (`platform/3ds/gpu.c`) |
| P4 | PICA vertex shader yolunun not edilmesi (Stage3D planına referans) |

## 6. Sonuç
Rakip değil, tamamlayıcı bir deney: geniş kapsamı hız ve olgunlukla takas ediyor. Oyun motoru açısından
alınacak hazır kod yok; fikir düzeyinde iki küçük iyileştirme ve iki GPU deseni not edildi.
