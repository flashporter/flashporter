# C Çalışma Zamanı Bakım Yamaları (2026-12-08)

**Kaynak rapor:** `audit/reports/QUALITY_C_2026-12-08.md`
**Depo:** `C:\Users\furka\Documents\GitHub\flashporter`
**Kapsam:** `as3/`, `flash/`, `platform/` altındaki C kaynakları.
**Durum:** Yalnız bu dosya yazıldı; hiçbir kaynak dosya değiştirilmedi.

> **2026-12-13 Durum:** P1–P8 yamalarının tamamı mevcut çalışma ağacında uygulanmış olarak doğrulandı (tekrar uygulanmamalı). 16–19. satırlardaki derlemeyi bozan iki öneri notu (`platform/3ds/media.c:88` ve `as3/as3rt.h:450`) `QUALITY_C_2026-12-08.md` güncel durum tablosuna da işlendi.

## Doğrulama yöntemi

- Her madde güncel kodda yeniden okundu ve `grep` ile çapraz kontrol edildi; satır numaraları bu raporun yazıldığı andaki hâle aittir.
- Her yama, deponun içinde `git apply --check` ile doğrulandı (yama metni stdin'den verildi, hiçbir dosya oluşturulmadı).
- Çalışma ağacında başka oturumların değişiklikleri var; yamalar bu anlık içeriğe karşı doğrulandı. Uygulamadan hemen önce `git apply --check` tekrar çalıştırılmalı.
- `getTimer` için yalnız bu depo değil, kardeş oyun depolarının `port/` altındaki C dosyaları da tarandı: çağıran yok.
- Aşağıdakilerin hepsi **davranış değiştirmez**: ölü kod/tekrar silme, aynı gövdeli yardımcıyı birleştirme ve yorum düzeltmeleri.

### Kaynak rapordaki iki öneri düzeltmesi

- `platform/3ds/media.c:88` - Raporun "`:88`'deki ileri bildirimi sil" önerisi **derlemeyi bozar**: `voices` dizisi `:116`'da (`read_slot` hazırlığı) kullanılıyor, tanım ise `:175`'te. Doğru temizlik, `:175`'teki ikinci tanımı silmektir (aşağıdaki P3).
- `as3/as3rt.h:450` - Raporun "yalnız `:964`'teki kalsın" önerisi de **derlemeyi bozar**: `:454`'teki `List_get` gövdesi `as3_null_error()` çağırıyor ve bildirim `:964`'te çok sonra geliyor. Bu madde güvenli bir küçük yama olmadığı için listeye alınmadı.

---

## P1 - Ölü `getTimer` kaldırılsın (QUALITY_C T4, flash.h:48 / flash.c:2762)

**Dosyalar:** `flash/flash.h`, `flash/flash.c`
**Neden güvenli:** `as2c`, `getTimer()`'ı `as3_getTimer()`'a eşliyor (`tools/as2c/emit_calls.py:320`); C tarafında tek çağıran yok (depo ve oyunların `port/` dosyaları tarandı). `flash.c`'de `clock()`/`CLOCKS_PER_SEC` yalnız bu fonksiyonda kullanılıyor, bu yüzden yerel `<time.h>` include'u da kaldırılabilir.

```diff
diff --git a/flash/flash.h b/flash/flash.h
--- a/flash/flash.h
+++ b/flash/flash.h
@@ -44,9 +44,6 @@
 const char *Matrix_toString(const Matrix *m);
 const char *ColorTransform_toString(const ColorTransform *c);
 
-/* flash.utils.getTimer(): milliseconds since the program started */
-uint32_t getTimer(void);
-
 static inline Point Point_new(Number x, Number y) { return (Point){x, y}; }
 static inline Rectangle Rectangle_new(Number x, Number y, Number w, Number h) { return (Rectangle){x, y, w, h}; }
 /* the constructors a class extending Point / Rectangle calls (super(x, y, ...)): self is that object
diff --git a/flash/flash.c b/flash/flash.c
--- a/flash/flash.c
+++ b/flash/flash.c
@@ -2758,15 +2758,6 @@
 	return e->text;
 }
 
-#include <time.h>
-uint32_t getTimer(void)
-{
-	extern int32_t As3_fixedClockMs;
-	if (As3_fixedClockMs >= 0) {
-		return (uint32_t)As3_fixedClockMs;
-	}
-	return (uint32_t)((double)clock() * 1000.0 / CLOCKS_PER_SEC);
-}
 
 /* BitmapData.hitTest(firstPoint, firstAlphaThreshold, secondObject:Point): is the
    pixel of the bitmap under secondObject at least as opaque as the threshold */
 bool BitmapData_hitTest(const BitmapData *self, Point firstPoint, uint32_t firstAlphaThreshold, Point secondPoint)
```

**Doğrulama:** `python tools/as2c/tests/run_tests.py` (hepsi geçmeli) ve ardından `rg "\bgetTimer\b" flash as3 platform` yalnız `as3_getTimer`/yorumlarını göstermeli; 3DS derlemesi `python tools/port.py --game ../<oyun> build`.

---

## P2 - `blend(100)` yerine `GPUBLEND_REPLACE` (QUALITY_C: platform/3ds/gpu.c:1099)

**Dosya:** `platform/3ds/gpu.c`
**Neden güvenli:** `blend()` içinde `100` ile `GPUBLEND_REPLACE` aynı dahili bloğa giriyor; dosyadaki 10 çağrının hepsi `blend(100)` sabiti. Değişimden sonra `mode == 100` koşulu da gereksiz kalıyor. Tek fark, önbellek anahtarının (`currentBlend`) aynı donanım durumu için tutarlı olması: aynı karede daha az gereksiz `C2D_Flush`, çizim çıktısı aynı.

```diff
diff --git a/platform/3ds/gpu.c b/platform/3ds/gpu.c
--- a/platform/3ds/gpu.c
+++ b/platform/3ds/gpu.c
@@ -1096,7 +1096,7 @@
 		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ZERO, GPU_SRC_ALPHA, GPU_ZERO, GPU_SRC_ALPHA);
 	} else if (mode == GPUBLEND_ERASE) { /* ... times (1 - the source's) */
 		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ZERO, GPU_ONE_MINUS_SRC_ALPHA, GPU_ZERO, GPU_ONE_MINUS_SRC_ALPHA);
-	} else if (mode == 100 || mode == GPUBLEND_REPLACE) { /* replace (fillRect into a surface, copyPixels without mergeAlpha) */
+	} else if (mode == GPUBLEND_REPLACE) { /* replace (fillRect into a surface, copyPixels without mergeAlpha) */
 		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
 	} else {
 		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA, GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA);
@@ -2001,7 +2001,7 @@
 	q.sw = (float)s->tw, q.sh = (float)s->rows, q.a = q.d = 1;
 	begin(copyT.target);
 	clip_off();
-	blend(100);
+	blend(GPUBLEND_REPLACE);
 	quad_target(s, 0, 0, &q, 0, &plain);
 	return true;
 }
@@ -2038,7 +2038,7 @@
 	memset(&c, 0, sizeof c);
 	c.sw = (float)bd->width, c.sh = (float)bd->height, c.a = c.d = 1;
 	c.tint[0] = c.tint[1] = c.tint[2] = c.tint[3] = 1;
-	blend(100);
+	blend(GPUBLEND_REPLACE);
 	quad_tex(t, &c, 0, &plain);
 	(void)s;
 }
@@ -2056,7 +2056,7 @@
 			clip_off();
 			surfaceClip = false;
 		}
-		blend(100);
+		blend(GPUBLEND_REPLACE);
 		C2D_DrawRectSolid(0, 0, 0.5f, (float)s->tw, (float)s->rows, C2D_Color32(0, 0, 0, 0));
 		s->fresh = false;
 		seed(s, c->target);
@@ -2072,7 +2072,7 @@
 	if (c->op == GPUCMD_FILL) {
 		room(1);
 		if (currentBlend != GPUBLEND_NORMAL || (c->color >> 24) != 0xFF) { /* (an opaque colour replaces what is below it there too) */
-			blend(100);
+			blend(GPUBLEND_REPLACE);
 		}
 		C2D_DrawRectSolid(c->fx + dx, c->fy, 0.5f, c->fw, c->fh, premul(c->color, &plain));
 	} else if (c->op == GPUCMD_IMAGE) {
@@ -2120,7 +2120,7 @@
 	c.tint[0] = c.tint[1] = c.tint[2] = c.tint[3] = 1;
 	/* scene -> small. The sample point of a small pixel is the centre of its square. */
 	begin(small.target);
-	blend(100);
+	blend(GPUBLEND_REPLACE);
 	c.sx = v->x, c.sy = v->y, c.sw = v->w, c.sh = v->h;
 	c.a = c.d = 1.0f / k;
 	c.tx = -v->x / k, c.ty = -v->y / k;
@@ -2128,7 +2128,7 @@
 	/* small -> scene */
 	begin(scene[eye].target);
 	scissor(&scene[eye], v->x, v->y, v->w, v->h);
-	blend(100);
+	blend(GPUBLEND_REPLACE);
 	c.sx = 0, c.sy = 0, c.sw = ceilf(v->w / k), c.sh = ceilf(v->h / k);
 	c.a = c.d = k;
 	c.tx = v->x, c.ty = v->y;
@@ -2206,10 +2206,10 @@
 	q.sx = x, q.sy = y, q.sw = w, q.sh = h, q.a = q.d = 1;
 	/* the picture so far -> copyT (same place) */
 	begin(copyT.target);
-	blend(100);
+	blend(GPUBLEND_REPLACE);
 	quad_target(dst, 0, 0, &q, 0, &plain);
 	/* copyT -> the picture, one channel at a time */
 	begin(dst->target);
 	scissor(dst, x, y, w, h);
-	blend(100);
+	blend(GPUBLEND_REPLACE);
 	static const GPU_WRITEMASK masks[3] = {GPU_WRITE_RED, GPU_WRITE_GREEN, GPU_WRITE_BLUE};
@@ -2710,7 +2710,7 @@
 {
 	static const Place plain = {0, 0, 1, {1, 1, 1, 1}};
 	begin(lower.target);
-	blend(100);
+	blend(GPUBLEND_REPLACE);
 	C2D_DrawRectSolid(0, 0, 0.5f, (float)lower.tw, (float)lower.rows, C2D_Color32(40, 0, 40, 255));
 	int cell = 0;
 	for (int i = 0; i < MAX_SURFACES && cell < 6; i++) {
@@ -2881,7 +2881,7 @@
 		/* clear it first: video memory is NOT empty on a real console. Where the panel does not
 		   paint, the Homebrew Launcher's last picture showed through (Azahar starts with zeros,
 		   so only the real 3DS showed it) */
-		blend(100);
+		blend(GPUBLEND_REPLACE);
 		C2D_DrawRectSolid(0, 0, 0.5f, (float)lower.tw, (float)lower.rows, C2D_Color32(0, 0, 0, 255));
 		blend(GPUBLEND_NORMAL);
 		lower.fresh = false;
```

**Doğrulama:** 3DS derlemesi `python tools/port.py --game ../<oyun> build`; PC koşucusu bu dosyayı derlemediği için `python tools/as2c/tests/run_tests.py` yalnız ortak başlıkları kontrol eder. Görsel regresyon için aynı oyunun `play` kaydı `python tools/plays.py` ile yeniden oynatılabilir.

---

## P3 - `voices` dizisinin çift tanımı (QUALITY_C: platform/3ds/media.c:88 / :175)

**Dosya:** `platform/3ds/media.c`
**Neden güvenli:** İki satır da aynı `static Voice voices[MAX_VOICES];` tentative tanımı; C'de yasal ama okuyanı yanıltıyor. `:116` kullanımı `:88`'den önce geldiği için `:88` **kalmalı**; `:175`'teki ikinci tanım ve artık yanlış olan "(defined below)" yorumu kaldırılıyor. Tek tanım kalınca dizi yine sıfırla başlatılır.

```diff
diff --git a/platform/3ds/media.c b/platform/3ds/media.c
--- a/platform/3ds/media.c
+++ b/platform/3ds/media.c
@@ -85,7 +85,7 @@
    screen) reads it (READ_BUSY -> READ_DONE), and the next poll queues it to the DSP. The first two
    buffers of a sound are read at once, as before (it starts playing at once). */
 enum { READ_NONE, READ_ASKED, READ_BUSY, READ_DONE };
-static Voice voices[MAX_VOICES]; /* (defined below) */
+static Voice voices[MAX_VOICES];
 static Thread reader;
 static LightEvent readerWake;
 static LightLock readerLock;
@@ -172,7 +172,6 @@
 int Media_lastFail;
 static LoadedSound sounds[MAX_SOUNDS];
 static int soundCount;
-static Voice voices[MAX_VOICES];
 static bool channelUsed[CHANNELS];
 
 static uint32_t rd32(const uint8_t *p)
```

**Doğrulama:** `python tools/port.py --game ../<oyun> build` (3DS derlemesi); `-Wall` ile "tentative definition" uyarısı da kalmamalı.

---

## P4 - `rect_empty` yerine tek `Rectangle_isEmpty` (QUALITY_C: flash/geom.c:46)

**Dosya:** `flash/geom.c`
**Neden güvenli:** `rect_empty`, `Rectangle_isEmpty`'in birebir aynısı ve yalnız bu dosyada kullanılıyor. Gövde tek fonksiyona taşınıp dört çağrı ona yönlendiriliyor; karşılaştırma tamamen aynı (`width <= 0 || height <= 0`).

```diff
diff --git a/flash/geom.c b/flash/geom.c
--- a/flash/geom.c
+++ b/flash/geom.c
@@ -43,9 +43,7 @@
 
 /* ---- Rectangle ------------------------------------------------------------------------------ */
 
-static bool rect_empty(const Rectangle *r) { return r->width <= 0 || r->height <= 0; }
-
-bool Rectangle_isEmpty(const Rectangle *r) { return rect_empty(r); }
+bool Rectangle_isEmpty(const Rectangle *r) { return r->width <= 0 || r->height <= 0; }
 void Rectangle_setEmpty(Rectangle *r) { r->x = r->y = r->width = r->height = 0; }
 Rectangle *Rectangle_clone(const Rectangle *r) { return Rectangle_alloc(r->x, r->y, r->width, r->height); }
 void Rectangle_copyFrom(Rectangle *r, const Rectangle *s) { *r = *s; }
@@ -73,7 +71,7 @@
 
 bool Rectangle_containsRect(const Rectangle *r, const Rectangle *s)
 {
-	if (rect_empty(s)) {
+	if (Rectangle_isEmpty(s)) {
 		return false;
 	}
 	return s->x >= r->x && s->y >= r->y && s->x + s->width <= r->x + r->width && s->y + s->height <= r->y + r->height;
@@ -81,7 +79,7 @@
 
 bool Rectangle_intersects(const Rectangle *r, const Rectangle *s)
 {
-	if (rect_empty(r) || rect_empty(s)) {
+	if (Rectangle_isEmpty(r) || Rectangle_isEmpty(s)) {
 		return false;
 	}
 	return s->x < r->x + r->width && r->x < s->x + s->width && s->y < r->y + r->height && r->y < s->y + s->height;
@@ -99,10 +97,10 @@
 
 Rectangle *Rectangle_union(const Rectangle *r, const Rectangle *s)
 {
-	if (rect_empty(r)) {
+	if (Rectangle_isEmpty(r)) {
 		return Rectangle_clone(s);
 	}
-	if (rect_empty(s)) {
+	if (Rectangle_isEmpty(s)) {
 		return Rectangle_clone(r);
 	}
 	Number x0 = fmin(r->x, s->x), y0 = fmin(r->y, s->y);
```

**Doğrulama:** `python tools/as2c/tests/run_tests.py` (Rectangle/geom testleri) veya doğrudan host derlemesinde `flash/geom.c` derlenmeli; `rg "rect_empty" flash` sonrası hiç eşleşme kalmamalı.

---

## P5 - `lastPartMs` yorumları iki durumu da anlatsın (QUALITY_C: as3.h:218 / as3gc.c:153)

**Dosyalar:** `as3/as3.h`, `as3/as3gc.c`
**Neden güvenli:** Yalnız yorum. Kodda tam toplamada `[0..2] = sort, mark, sweep` (`as3gc.c:2935-2937`), artımlı toplamada ise `[0..2] = başlangıç, en uzun adım, bitiş` (`as3gc.c:2923-2928`) yazılıyor; mevcut yorum yalnız ilk durumu anlatıyor ve logdaki sayıları yanlış yorumlatıyor.

```diff
diff --git a/as3/as3.h b/as3/as3.h
--- a/as3/as3.h
+++ b/as3/as3.h
@@ -215,7 +215,7 @@
 extern bool as3_gc_enabled;
 extern size_t as3_gc_threshold, as3_gc_sinceLast;
 extern uint32_t as3_gc_runs, as3_gc_lastFreedKB, as3_gc_lastLiveKB, as3_gc_lastMs;
-extern uint32_t as3_gc_lastPartMs[3], as3_gc_lastBlocks; /* sort, mark, sweep ms; blocks */
+extern uint32_t as3_gc_lastPartMs[3], as3_gc_lastBlocks; /* full: sort, mark, sweep ms; incremental: begin, longest step, end ms; blocks */
 extern uint32_t (*as3_gc_now_ms)(void);
 /* platform: the free memory of the heap in KB (may stay NULL). The collector also runs when it gets low:
    the rule "after as many new bytes as were live" let Fearless (42 MB live) fill the 3DS heap to 1 MB
diff --git a/as3/as3gc.c b/as3/as3gc.c
--- a/as3/as3gc.c
+++ b/as3/as3gc.c
@@ -150,7 +150,7 @@
 bool as3_gc_enabled;
 uint32_t as3_gc_runs;
 uint32_t as3_gc_lastFreedKB, as3_gc_lastLiveKB, as3_gc_lastMs;
-/* the last collection's parts in ms: sort the blocks, mark, sweep; and how many blocks there were */
+/* the last collection's parts in ms (as3.h: full: sort/mark/sweep; incremental: begin/longest step/end); blocks */
 uint32_t as3_gc_lastPartMs[3], as3_gc_lastBlocks;
 
 /* the runtime classes a layer registered (as3_gc_register_kind): the Flash layer registers its own, so the
```

**Doğrulama:** Yorum değişikliği; `python tools/as2c/tests/run_tests.py` yeterli (derleme etkisi yok).

---

## P6 - Yanlış yere yapışmış `List_ofInts` yorumu (QUALITY_C: as3rt.h:793)

**Dosya:** `as3/as3rt.h`
**Neden güvenli:** Yalnız yorum. "an engine array (FlxGroup.members)" açıklaması `List_ofInts`'e değil, hemen üstündeki `List_ofPointers`'a ait; ilgili yorumun doğru satıra taşınması dışında hiçbir şey değişmiyor.

```diff
diff --git a/as3/as3rt.h b/as3/as3rt.h
--- a/as3/as3rt.h
+++ b/as3/as3rt.h
@@ -790,7 +790,7 @@
 /* a C array of object pointers with its count beside it (FlxTilemap._tileObjects +
-   _tileObjectCount) as an Array: a copy, for reading */
+   _tileObjectCount), or an engine array (FlxGroup.members), as an Array: a copy, for reading */
 As3List *List_ofPointers(void *const *items, uint32_t count);
-As3List *List_ofInts(const int32_t *items, uint32_t count, bool isUnsigned); /* FlxAnim.frames + frames_length */ /* an engine array (FlxGroup.members) as an Array: a copy */
+As3List *List_ofInts(const int32_t *items, uint32_t count, bool isUnsigned); /* FlxAnim.frames + frames_length */
 const char *As3Bytes_readUTFBytes(As3Bytes *b, uint32_t count);
 const char *As3Bytes_toString(As3Bytes *b);
 
```

**Doğrulama:** Yorum değişikliği; `python tools/as2c/tests/run_tests.py` yeterli.

---

## P7 - `Math_random_where` yorumu doğru dosyayı göstersin (QUALITY_C: as3.h:80)

**Dosya:** `as3/as3.h`
**Neden güvenli:** Yalnız yorum. Fonksiyonun tanımı `as3/as3rt.c:5298`'de; `flash.c` adı yanlış ve okuyanı yanıltıyor.

```diff
diff --git a/as3/as3.h b/as3/as3.h
--- a/as3/as3.h
+++ b/as3/as3.h
@@ -77,7 +77,7 @@
 /* AS3 Math.random(): seeded xorshift, defined in as3/as3rt.c (ADAPTATION: Flash's generator is not
    documented); a game may define its own with AS3_GAME_MATH_RANDOM. */
 Number Math_random(void);
-uint32_t Math_random_where(void); /* flash.c: the generator's state, to compare two runs (flash_port.h Flash_stateHash) */
+uint32_t Math_random_where(void); /* as3rt.c: the generator's state, to compare two runs (flash_port.h Flash_stateHash) */
 /* floor without the C library's call (the ARM11 has no instruction for it: 6 % of Level Up!'s time, Azahar,
    2026-12-03). The same value, the same -0 and NaN. Called as as3_floor everywhere (as2c emits it too):
    no macro hides the library's floor. */
```

**Doğrulama:** Yorum değişikliği; `python tools/as2c/tests/run_tests.py` yeterli.

---

## P8 - `playlog.h` saat yorumu 5 haneyi anlatsın (QUALITY_C: playlog.h:3)

**Dosya:** `platform/common/playlog.h`
**Neden güvenli:** Yalnız yorum. `STEP_MAX` 99999 (5 hane) ve `steps` tamponu bir adım için "boşluk + en çok 5 hane" hesaplıyor (`playlog.c:12`); "3 characters" ifadesi sabitlerle çelişiyor.

```diff
diff --git a/platform/common/playlog.h b/platform/common/playlog.h
--- a/platform/common/playlog.h
+++ b/platform/common/playlog.h
@@ -1,6 +1,6 @@
 /* A RECORDED PLAY, written (platform/common/script.h has the format and reads it back). The caller gives every
  * game frame's input and clock before the frame runs; the lines are put together here without printf: a frame costs
- * a few comparisons, and its clock 3 characters ("steps": the ms since the frame before, 60 frames to a line). */
+ * a few comparisons, and its clock at most 5 characters ("steps": the ms since the frame before, 60 frames to a line). */
 #ifndef FLASHPORTER_PLAYLOG_H
 #define FLASHPORTER_PLAYLOG_H
 #include <stdbool.h>
```

**Doğrulama:** Yorum değişikliği; `python tools/as2c/tests/run_tests.py` yeterli.

---

## Öncelik sırası

1. **P1** - Ölü `getTimer` kaldırılsın (`flash/flash.h`, `flash/flash.c`): yanlış saat API'si tamamen gider, en yüksek değer.
2. **P2** - `blend(100)` yerine `GPUBLEND_REPLACE` (`platform/3ds/gpu.c`): sihirli sayı ve 10 kopya gider.
3. **P3** - `voices` dizisinin çift tanımı (`platform/3ds/media.c`): yanıltıcı tentative tanım gider.
4. **P4** - `rect_empty` yerine tek `Rectangle_isEmpty` (`flash/geom.c`): kopya yardımcı birleşir.
5. **P5** - `lastPartMs` yorumları (`as3/as3.h`, `as3/as3gc.c`): teşhis logu doğru okunur.
6. **P6** - `List_ofInts` yorumu (`as3/as3rt.h`): yanlış yere yapışmış açıklama düzelir.
7. **P7** - `Math_random_where` yorumu (`as3/as3.h`): yanlış dosya adı düzelir.
8. **P8** - `playlog.h` saat yorumu (`platform/common/playlog.h`): sabitlerle çelişki gider.
