# TextField ve metin çizimi denetimi (8 Aralık 2026)

**İncelenen:** `tools/as2c/lib/flash/text/*.as` (TextField, TextFormat, TextLineMetrics, Font...),
`flash/text.c`, `flash/text.h`, `tools/as2c/lib_native/flash/text/TextRender.as`, `NativeText.as`,
`SoftKeyboard.as`, `platform/flash/main_3ds.c` (klavye), testler: `T_Text`, `T_TextField`, `T_ScanText`,
`T_TextGrown`, `T_TextSameAgain`, `T_PortTexts` (+ `.expected`).
**Referans:** Ruffle master: `core/src/avm2/globals/flash/text/text_field.rs`,
`core/src/display_object/edit_text.rs`, `core/src/avm2/globals/String.as`.
**Sınır:** statik inceleme; kod çalıştırılmadı, hiçbir dosya değiştirilmedi. Port TextField'i Flash
yüzeyinin daraltılmış bir alt kümesidir; bazı farklar başlık yorumunda "ADAPTATION" olarak yazılmış.

## Özet

| # | Önem | Bulgu | Port yeri |
| --- | --- | --- | --- |
| Y1 | Yüksek | ASCII dışı karakterler kaybolur | `flash/text.c:169-172, 300-303` |
| Y2 | Yüksek | Metin/ölçü değişince scrollV/scrollH sıfırlanmaz | `TextField.as:45, 130-150, 453-478` |
| Y3 | Yüksek | htmlText biçimlendirmeyi uygulamaz | `TextField.as:189-223` |
| Y4 | Yüksek | 3DS klavyesi dönen tam metni mevcut metne ekler | `TextField.as:652-661` |
| O1 | Orta | letterSpacing ölçümde var, çizimde yok | `TextField.as:331-340, 609-614` / `text.c:277-279` |
| O2 | Orta | leftMargin/indent/tabStops/bullet/justify yok | `TextField.as:342-382, 753-761` |
| O3 | Orta | set/getTextFormat aralığı ve 2006 kontrolü yok | `TextField.as:95-112` |
| O4 | Orta | textColor sonraki `text` atamasında sıfırlanır | `TextField.as:144-147, 235-239` |
| O5 | Orta | bold/italic/underline/kerning çizilmez | `text.c:277-279, 327-346` |
| O6 | Orta | embedFonts etkisiz; boyutlar sabit listeye yuvarlanır | `text.h:26` / `text.c:72-92, 135-144` |
| O7 | Orta | Seçim vurgusu ve caret çizilmez | `TextField.as:769-792` |
| O8 | Orta | selectedText/getCharBoundaries/... API'leri yok | `TextField.as` (tanımsız) |
| O9 | Orta | Ok tuşları seçimi kapatmaz; Shift/Ctrl yok | `TextField.as:494-543, 686-693` |
| O10 | Orta | scrollH setter'ı kırpmaz | `TextField.as:45` |
| O11 | Orta | getLineMetrics marj/multi-format içermez | `TextField.as:412-421` |
| O12 | Orta | htmlText getter düz metin döndürür | `TextField.as:183-186` |
| O13 | Orta | Sayısal/adlı HTML varlıkları çözülmez | `TextField.as:204-214` |
| O14 | Orta | Şifre maskesi düzen sonrası uygulanır | `TextField.as:786-788` |
| D1 | Düşük | autoSize ayrıntıları (2.5 px caret, width/height) | `TextField.as:282-297, 314-328` |
| D2 | Düşük | replaceText ters/negatif aralıkta metni çoğaltır | `TextField.as:175-181` |
| D3 | Düşük | restrict varsayılanı undefined (Flash: null) | `TextField.as:38` |
| D4 | Düşük | mouseWheelEnabled etkisiz (tekerlek yok) | `TextField.as:41` |

## 1. Metin ve satır düzeni

### Y1 - ASCII dışı karakterler çizilmiyor (Yüksek)
- **Flash/Ruffle:** Metin Unicode'dur; TextField fontta olan her glifi çizer (Ruffle `WString` +
  font rasterizasyonu). Türkçe harfler, aksanlı ve CJK karakterler normal metindir.
- **Port:** Font dosyası yalnızca 95 ASCII glif taşır (`flash/text.c:21` `Glyph glyphs[96]`, `:48`
  `c < 95`). ASCII dışı kodların genişliği 0'dır (`:169-172`, `:251-255`) ve hiç çizilmez
  (`:300-303` `continue`); AS3 tarafı `widthOf` da advance kullandığı için genişliği 0 sayar
  (`TextField.as:331-340`).
- **Örnek:**
```as3
var t:TextField = new TextField();
t.text = "Şişli ĞÜ";
trace(t.textWidth, t.length); // Flash: >0, 8; port: 0, 8
```
- **Test:** Yok. `T_Utf16` yalnızca String davranışını sınar, metin çizimini değil.

### Y2 - scrollV/scrollH metin değişince sıfırlanmıyor (Yüksek)
- **Flash/Ruffle:** Her relayout kaydırmayı sıfırlar: `hscroll = 0`, `scroll = 1`
  (`edit_text.rs:924-926`). `text`, `width`, `wordWrap` atamaları relayout tetikler.
- **Port:** `_scrollV` yalnızca kendi setter'ında değişir (`TextField.as:453-461`), `scrollH` düz
  alandır (`:45`); `text` setter'i (`:130-150`), `width` (`:282-287`) ve `wordWrap` (`:260-265`)
  kaydırmayı sıfırlamaz. Çizim `_scrollV - 1`'den başladığı için (`:779-785`) alan tamamen boş
  kalabilir. `maxScrollV`/`bottomScrollV` ayrıca tek satır yüksekliğine dayanan bir yaklaşımdır
  (`:463-473`); Ruffle gerçek satır konumlarından hesaplar (`edit_text.rs:1020-1047`).
- **Örnek:**
```as3
var t:TextField = new TextField();
t.height = 10;
t.text = "a\rb\rc\rd";
t.scrollV = 4;
t.text = "x";
trace(t.scrollV, t.maxScrollV); // Flash: 1 1; port: 4 1 (ve "x" çizilmez)
```
- **Test:** `T_TextField` yalnızca caret'in scrollV'yi izlemesini sınar; metin değişiminde sıfırlama
  sınanmaz.

### O1 - letterSpacing ölçümde var, çizimde yok (Orta)
- **Flash/Ruffle:** letterSpacing hem metin ölçüsüne hem glif konumlandırmasına girer.
- **Port:** Genişlik `widthOf` (`TextField.as:331-340`) ve caret konumu `indexAt` (`:609-614`)
  harf başına boşluğu ekler; çizim `TextRender.drawText` boşluk parametresi almaz
  (`flash/text.c:277-279`) ve yalnızca `advance` kadar ilerler (`:324`, `:346`). Böylece
  `textWidth`, sarma ve caret çizilen metinle uyuşmaz.
- **Örnek:**
```as3
var tf:TextField = new TextField();
tf.defaultTextFormat = new TextFormat("system", 8);
tf.text = "iiii";
var f:TextFormat = new TextFormat();
f.letterSpacing = 10;
tf.setTextFormat(f);
trace(tf.textWidth); // port: 4*(advance+10); ekranda çizilen: 4*advance
```
- **Test:** Yok.

### O2 - leftMargin/indent/tabStops/bullet/justify yok (Orta)
- **Flash/Ruffle:** `leftMargin`, `rightMargin`, `indent`, `blockIndent`, `bullet`, `tabStops`
  düzeni etkiler; `\t` sonraki tab durağına gider; `align="justify"` satırı yayar (Ruffle HTML
  layout).
- **Port:** TextFormat alanları tutar (`TextFormat.as:15-23`) ama `layout` (`TextField.as:342-382`)
  ve `lineX` (`:753-761`) yalnızca `align` kullanır; `\t` (kod 9) için advance 0'dır
  (`flash/text.c:251-255`); "justify" sola hizalanır.
- **Örnek:**
```as3
var tf:TextField = new TextField();
tf.defaultTextFormat = new TextFormat("system", 8, 0, null, null, null, null, null, null, 20); // leftMargin
tf.text = "x";
trace(tf.getLineMetrics(0).x); // Flash: ~22; port: 2
```
- **Test:** Yok.

## 2. TextFormat ve biçim aralıkları

### O3 - set/getTextFormat aralığı ve 2006 kontrolü yok (Orta)
- **Flash/Ruffle:** `setTextFormat(f, b, e)` yalnızca `[b, e)` aralığına uygular;
  `getTextFormat(b, e)` yalnızca o aralığın formatını döndürür (ayarlanmamış alanlar null).
  Geçersiz indeksler 2006 RangeError verir (`text_field.rs:764-813`, `:955-1005`).
- **Port:** Tek format vardır (`TextField.as:95-112`); aralık yok sayılır ve tüm metin değişir.
  `getTextFormat` aralığı ve hata kontrolünü yok sayar.
- **Örnek:**
```as3
tf.text = "abcd";
tf.setTextFormat(new TextFormat(null, null, 0xFF0000), 0, 1);
trace(tf.getTextFormat(2, 3).color); // Flash: null; port: 16711680
try { tf.getTextFormat(9); } catch (e:RangeError) { trace(e.errorID); } // Flash: 2006; port: hata yok
```
- **Test:** `T_TextSameAgain` yalnızca tüm metne uygulanan formatı sınar; aralık sınanmaz.

### O4 - textColor sonraki text atamasında sıfırlanır (Orta)
- **Flash/Ruffle:** `textColor` setter'ı rengi aynı zamanda "yeni metin formatı"na yazar
  (`text_field.rs:591-618`); sonraki `text` ataması rengi korur.
- **Port:** Yalnızca `_format.color` değişir (`TextField.as:235-239`); `text` setter'i formatı
  `_default`'a döndürür (`:144-147`) ve renk siyah olur.
- **Örnek:**
```as3
var tf:TextField = new TextField();
tf.textColor = 0xFF0000;
tf.text = "x"; // Flash: kırmızı; port: siyah
```
- **Test:** Yok (`T_Text` rengi defaultTextFormat ile veriyor).

### O5 - bold/italic/underline/kerning çizilmez (Orta)
- **Flash/Ruffle:** Kalın/italik ayrı yüz veya sentetik stil, altı çizili ayrı çizgi olarak çizilir;
  kerning uygulanır.
- **Port:** `TextField.as:12-13` bunu "ADAPTATION" diye belirtir; `TextRender_drawText` stil
  parametresi almaz (`flash/text.c:277-279`), underline çizimi hiç yoktur (`:327-346`).
- **Örnek:**
```as3
tf.setTextFormat(new TextFormat(null, null, null, true, true, true)); // bold, italic, underline
// port: görünüm değişmez
```
- **Test:** Yok.

## 3. htmlText

### Y3 - htmlText biçimlendirmeyi uygulamıyor (Yüksek)
- **Flash/Ruffle:** htmlText bir HTML ayrıştırıcısından geçer; etiketler metin aralıklarına dönüşür:
  `<b>`, `<i>`, `<u>`, `<font color/size/face>`, `<a href>` (TextEvent.LINK), `<img>`, `<p>`,
  `<br>`, `<li>`, `<tab>`. `condenseWhite` boşlukları sıkıştırır, `styleSheet` CSS uygular
  (Ruffle `set_html_text` -> `parse_html`, `edit_text.rs:685-700`).
- **Port:** `set htmlText` (`TextField.as:189-223`) her etiketi siler; yalnızca `<br>` ve `</p>`
  satır sonu üretir. Biçim yoktur; `condenseWhite` (`:40`) ve `styleSheet` (`:44`) hiç okunmaz.
- **Örnek:**
```as3
var tf:TextField = new TextField();
tf.htmlText = '<font color="#FF0000" size="24">x</font>';
trace(tf.textColor, tf.getTextFormat().size); // Flash: 16711680 24; port: 0 12
```
- **Test:** `T_Text` yalnızca `<p>`, `<b>` etiketlerinin silinmesini ve `&amp;` çözümünü sınar.

### O12 - htmlText getter düz metin döndürüyor (Orta)
- **Flash/Ruffle:** HTML gösterimini döndürür: ayarlanan HTML (önbellekte) ya da aralıklardan
  üretilmiş HTML (`text_field.rs:408-425`).
- **Port:** `TextField.as:183-186` doğrudan `_text` döndürür.
- **Örnek:**
```as3
tf.htmlText = "<b>a</b>";
trace(tf.htmlText); // Flash: "<b>a</b>" benzeri HTML; port: "a"
```
- **Test:** Yok (`T_Text` yalnızca `h.text` okuyor).

### O13 - Sayısal/adlı HTML varlıkları çözülmüyor (Orta)
- **Flash/Ruffle:** Tüm adlandırılmış ve sayısal varlıklar çözülür (`&#65;`, `&#x41;`,
  `&eacute;`...).
- **Port:** Yalnızca `lt`, `gt`, `amp`, `quot`, `apos`, `nbsp` (`TextField.as:204-214`); diğerleri
  ham kalır. `&nbsp;` ayrıca U+00A0 değil normal boşluk olur.
- **Örnek:**
```as3
tf.htmlText = "&#65;&eacute;";
trace(tf.text); // Flash: "Aé"; port: "&#65;&eacute;"
```
- **Test:** `T_Text` yalnızca `&amp;` sınar.

## 4. Kaydırma, seçim ve caret

### O10 - scrollH setter'ı kırpmıyor (Orta)
- **Flash/Ruffle:** `scrollH` setter'ı mutlak değeri alır ve `maxScrollH`'a kırpar
  (`text_field.rs:1397-1435`).
- **Port:** Düz `public var scrollH` (`TextField.as:45`); kırpma yoktur. Negatif değer çizimi sağa
  kaydırır (`:789`), taşan değer metni tamamen dışarı çıkarır.
- **Örnek:**
```as3
tf.scrollH = -5;
trace(tf.scrollH);    // Flash: 5; port: -5
tf.scrollH = 10000;
trace(tf.scrollH);    // Flash: maxScrollH; port: 10000
```
- **Test:** `T_TextField` yalnızca `setSelection` sonrası scrollH'nin 0'a çekilmesini sınar.

### O7 - Seçim vurgusu ve caret çizilmiyor (Orta)
- **Flash/Ruffle:** Seçim vurgusu (`edit_text.rs:1265-1290`) ve odaklı input alanında yanıp sönen
  caret (`:3388-3390`) çizilir; `alwaysShowSelection` odak yokken de seçimi gösterir.
- **Port:** `renderContent` yalnızca glifleri çizer (`TextField.as:769-792`); seçim/caret çizimi
  yoktur, `alwaysShowSelection` (`:42`) kullanılmaz.
- **Örnek:**
```as3
tf.setSelection(0, 2); // Flash: ekranda vurgu + caret; port: hiçbir şey
```
- **Test:** `T_TextField` yalnızca indeksleri sınar; seçim/caret piksel testi yok.

### O8 - Seçim/konum API'leri eksik (Orta)
- **Flash/Ruffle:** `selectedText`, `replaceSelectedText`, `getCharBoundaries`,
  `getCharIndexAtPoint`, `getLineIndexAtPoint`, `getFirstCharInParagraph`, `getParagraphLength`,
  `getTextRuns`, `getImageReference`, `isFontCompatible` vardır (`text_field.rs:1525-1758`).
- **Port:** Hiçbiri tanımlı değil (`TextField.as`; yalnızca `:480-490` indeks getter'ları var).
- **Örnek:**
```as3
trace(tf.selectedText); // Flash: seçilen metin; port: undefined (derleme hatası)
```
- **Test:** Yok.

### O9 - Ok tuşları seçimi kapatmıyor; Shift/Ctrl yok (Orta)
- **Flash/Ruffle:** Seçim varken sol/sağ ok seçimi kapatır (sol `selection.start()`, sağ
  `selection.end()`) (`edit_text.rs:1749-1768`); Shift+ok seçimi genişletir; Ctrl+A/C/X/V vardır
  (`:1790-1815`).
- **Port:** `moveCaret` (`TextField.as:686-693`) seçim kenarından bir karakter daha ileri gider;
  `keyDown` (`:494-543`) `shiftKey`/Ctrl kombinasyonlarını tanımaz; TAB metne `\t` ekler.
- **Örnek:**
```as3
tf.text = "abcdef";
tf.setSelection(2, 4);
// sol ok tuşu
trace(tf.caretIndex); // Flash: 2; port: 1
```
- **Test:** `T_TextField` seçim + ok kombinasyonunu sınamaz.

### D2 - replaceText ters/negatif aralıkta metni çoğaltır (Düşük)
- **Flash/Ruffle:** Aralık değiştirilir; seçim değişmez (`edit_text.rs:850-857`). Negatif/aşan
  indeks davranışı Flash'ta belgesizdir (Ruffle'da FIXME).
- **Port:** `TextField.as:175-181` `substring` kullanır: `begin > end` ise aradaki metin iki kez
  yazılır, negatif `beginIndex` metni kaydırır; seçim her durumda metnin sonuna taşınır.
- **Örnek:**
```as3
tf.text = "abcd";
tf.replaceText(3, 1, "X");
trace(tf.text); // port: "abcXbcd"
```
- **Test:** Yok.

## 5. Girdi

### Y4 - 3DS klavyesi dönen tam metni mevcut metne ekliyor (Yüksek)
- **Flash:** Klavye mevcut metni düzenler; başlangıç metni alanın içeriğidir ve dönüş onun yerine
  geçer.
- **Port:** `requestKeyboard` (`TextField.as:652-661`) klavyenin döndürdüğü dizgenin tamamını
  `insert` ile caret'in başına ekler. 3DS klavyesi başlangıç metni olarak mevcut metni alır
  (`platform/flash/main_3ds.c:635`) ve düzenlenmiş tam metni döndürür (`:637-640`).
- **Örnek:**
```as3
tf.type = TextFieldType.INPUT;
tf.text = "abc";
// 3DS klavyesi "abcd" döndürürse:
trace(tf.text); // port: "abcabcd"
```
- **Test:** `T_TextField` klavyeyi boş alanla sınar (`SoftKeyboard.answer` "wxyz"),
  çoğaltmayı görmez.

### D3 - restrict varsayılanı undefined (Düşük)
- **Flash/Ruffle:** Ayarlanmamış `restrict` null döner (`text_field.rs:1489-1508`).
- **Port:** `public var restrict:String` (`TextField.as:38`) tanımsız (undefined) döner.
- **Örnek:**
```as3
trace(tf.restrict === null); // Flash: true; port: false
```
- **Test:** `T_TextField` yalnızca atanmış restrict'i sınar.

### D4 - mouseWheelEnabled etkisiz (Düşük)
- **Flash/Ruffle:** Fare tekerleği, `mouseWheelEnabled` true iken alanı kaydırır.
- **Port:** Alan (`TextField.as:41`) vardır ama MOUSE_WHEEL dinleyicisi yoktur; kaydırma yalnızca
  `scrollV`/caret ile olur.
- **Örnek:**
```as3
tf.text = "a\rb\rc";
tf.dispatchEvent(new MouseEvent(MouseEvent.MOUSE_WHEEL, true, false, 0, 0, null, false, false, false, false, 3));
trace(tf.scrollV); // Flash: >1; port: 1
```
- **Test:** Yok.

## 6. Font, çizim ve ölçüler

### O6 - embedFonts etkisiz; boyutlar yuvarlanıyor (Orta)
- **Flash/Ruffle:** `embedFonts` gömülü/aygıt fontunu seçer; gömülü font yoksa metin görünmez.
  Aygıt fontu sistemden gelir; `Font.registerFont`/`enumerateFonts`/`hasGlyphs` gerçek fontlarla
  çalışır.
- **Port:** `embedFonts` (`TextField.as:30`, `text.h:26`) hiç okunmaz. Font adı dosya adı gibi
  aranır; yoksa en yakın sabit boyut, sonunda "system" fontu kullanılır (`flash/text.c:72-92`,
  `:135-144`). `Font.hasGlyphs` her zaman true'dur (`Font.as:29`).
- **Örnek:**
```as3
var tf:TextField = new TextField();
tf.embedFonts = true; // gömülü font yok
tf.text = "x";        // Flash: görünmez; port: system fontuyla çizer
tf.defaultTextFormat = new TextFormat("system", 13); // port: en yakın boyuta yuvarlanır
```
- **Test:** `T_ScanText` yalnızca null font'u sınar; embedFonts sınanmaz.

### O11 - getLineMetrics marj/multi-format içermiyor (Orta)
- **Flash/Ruffle:** Satırın gerçek x'i (marj/indent/gutter dahil), genişliği, yüksekliği ve
  ascent/descent/leading'i döner (`edit_text.rs:2282-2297`); htmlText'te satır başına farklı font
  olabilir.
- **Port:** x = `lineX` (`TextField.as:412-421`, `:753-761`), genişlik satır genişliği,
  yükseklik ascent+descent+leading. Marj/indent yok, tek format.
- **Örnek:** O2'deki leftMargin örneği.
- **Test:** `T_Text` yalnızca `textHeight == 2 * metrics.height` ilişkisini sınar.

### O14 - Şifre maskesi düzen sonrası uygulanır (Orta)
- **Flash/Ruffle:** Metin maskelenir ve düzen maskelenmiş metinle yapılır (Ruffle düzen öncesi
  `hide_text`, `edit_text.rs:900`); şifre alanında HTML biçimi uygulanmaz.
- **Port:** Düzen gerçek metinle yapılır; maske çizim sırasında satır satır `*`'a çevrilir
  (`TextField.as:786-788`). Satır sonları ve hizalama gerçek genişliklere göre, çizilen maskeler
  `*` genişliğine göre olur; `htmlText` şifre alanında da ayrıştırılır.
- **Örnek:**
```as3
tf.displayAsPassword = true;
tf.wordWrap = true;
tf.text = "uzun bir şifre metni";
// port: gerçek harflerin genişliğiyle sarılır, sonra * ile çizilir -> Flash'tan farklı satır sonları
```
- **Test:** `T_TextField` yalnızca aynı uzunluktaki iki şifrenin aynı göründüğünü sınar; sarma
  sınanmaz.

### D1 - autoSize ayrıntıları (Düşük)
- **Flash/Ruffle:** autosize sınırları gutter ile hesaplanır; INPUT alanına caret payı (2.5 px)
  eklenir; `width`/`height` atamaları sonunda autosize tarafından geri alınır
  (`edit_text.rs:892-954`, `:2650-2680`).
- **Port:** `autoSizeNow` (`TextField.as:314-328`) 2.5 px eklemez; `width` setter (`:282-287`)
  autoSize açıkken önce `x`'i kaydırır; `height` setter (`:294-297`) autoSize'ı yeniden uygulamaz.
- **Örnek:**
```as3
tf.autoSize = "right";
tf.x = 0;
tf.width = 300;
trace(tf.x); // Flash: 0; port: 300 - textWidth - 4
```
- **Test:** `T_Text` yalnızca LEFT ve `width/height == text + 4` ilişkisini sınar.

## Notlar
- `flash/text.c:177-247` (`NativeTextField_*`) ayrı bir düzen uygulamasıdır (16 satır sınırı
  `text.h:22`, letterSpacing/leading yok). Repoda yalnızca `text.h`/`text.c` içinde geçer; AS3
  `TextField` onu kullanmaz (yalnızca `TextRender_*`). İleride kullanılırsa TextField.as ile
  ayrışır.
- `T_Text`, `T_TextField`, `T_ScanText`, `T_TextGrown`, `T_TextSameAgain`, `T_PortTexts`
  incelendi: yukarıdaki Y3/Y4/O1-O14/D1-D4 bulgularının hiçbiri test edilmiyor; testler daha çok
  varsayılanlar, temel sarma, basit etiket silme, girdi tuşları, ölçekli çizim ve metin çevirisi
  üzerinedir.
