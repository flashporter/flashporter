# Başka konsollar

**Durum: yalnız inceleme (9 Aralık 2026), kod yok.** Ayrıntılı rapor (1366 satır) git'te:
`git show 9fc4ba8:audit/plans/MULTI_PLATFORM_PORT_AUDIT_2026-12-09.md`.

| Hedef | Hüküm | Neden |
| --- | --- | --- |
| **Wii** | Olur, ilk hedef | 88 MB bellek, 729 MHz, çift duyarlıklı FPU, hazır araçlar, Dolphin. Borç: büyük-endian veri |
| **PSP** | Ölçüm şartıyla, ikinci | 32–64 MB, 333 MHz. `Number = double` yazılımda hesaplanır: önce bu ölçülmeli |
| **DS / DSi** | Yalnız araştırma | 4 / 16 MB, FPU yok; ancak en küçük oyunlar |
| **GBA** | Olmaz | 288 KB bellek |

**Hazır olan:** `as3/` ve `flash/` hiçbir platform başlığı kullanmaz, 32 bitte çalışır; CPU ile çizim yolu var, yani ilk
açılış GPU olmadan yapılabilir; metin test betikleri her emülatörde koşar.

**Her hedef için gereken ortak iş:**

1. Resim, font, derinlik ve ses dosyaları küçük-endian yazılıp doğrudan `uint32_t` okunuyor: okuyucular uyarlanmalı.
2. Ekran ölçüleri derleme sabiti (`flash_port.h`): platformdan gelmeli.
3. `main_3ds.c`'deki saat, girdi, kayıt, log ve bellek kurulumu ortak bir arayüze ayrılmalı.
4. Yeni GPU oynatıcısı ve ses arka ucu (`.dsp` yalnız 3DS içindir).
5. `port.json` ve `port.py` yalnız `"3ds"` bölümünü bilir; test ve CI'ye hedef eklenmeli.
6. Alt ekran, dokunma ve 3D her hedefte yeniden düşünülmeli.
