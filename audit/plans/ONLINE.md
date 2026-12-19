# Online: HTTP ve skor tablosu

**Durum: başlanmadı.** `URLLoader` yalnız yerel dosya okur; `Socket`, `XMLSocket`, `NetConnection` yok.

**Kim kullanıyor (kaynaklarda arandı):** Blocks Cometh skor tabloları (swfstats.com, gamesbutler.com, halfbot.com). Anodyne'in
Steam ve Kingdom'ın Mochi bağlantıları işe yaramaz. Uzak `SharedObject` ve soket kullanan oyun yok.

## Sıra

1. **HTTP.** `platform/3ds/http.c` (`httpc`) ve `platform/host/http.c` aynı arayüzle, `sound_backend` gibi; AS3 bildirimi
   `lib_native/NativeHttp.as`; `URLLoader.as` ağ adresini yerelden ayırır, `COMPLETE` / `IOErrorEvent` gönderir. İstek ana
   iş parçacığını durdurmaz; zaman aşımı ve iptal şart.
2. **Skor sunucusu.** Eski siteler kapalı sayılmalı [doğrulanmadı]: kendi sunucumuz gerekir
   ([PHP arka ucu](TELEMETRY_PHP.md) ile aynı yapı).
3. `FileReference` (SD kart), sonra `Socket`: yalnız bir oyun isterse.
4. İki cihazla oyun: girdi ve durum eşleme oyunun koduna dokunmadan çok zor; kapsam dışı.

**Kabul:** GET ve POST PC'de ve Azahar'da yerel sunucuya karşı çalışır; 404, zaman aşımı ve bağlantı yokluğu doğru olayı verir;
istek sürerken kare düşmez; Blocks Cometh skor yazıp okur.

**Risk:** 3DS'te `https` sınırlı; isteyen adres açık bir hata vermeli.
