# AVM1 (AS2) API Kullanımı

**Tarih:** 2026-12-08. **Kapsam:** iki gerçek AS2 oyunu, Flash-to-3DS portu için:

- `C:\Users\furka\Documents\GitHub\PapasPizzeria-n3DS\papaspizzeria_v2.swf`
- `C:\Users\furka\Documents\GitHub\lume-3ds\tools\detail\Lume.swf`

Her iki SWF de saf AS2: AVM1 action block var, DoABC yok. Kod `tools/avm1/swf.py` ile okundu, `tools/avm1/bytecode.py` ile çözüldü; hiçbir şey çalıştırılmadı. Sayılar "push sayısı"dır: bir ad ne kadar çok push ediliyorsa o kadar çok yerde kullanılıyor demektir.

## Komutlar ve çıktı sayıları

İlk komut (flashporter klasöründen):

```
python tools/avm1/swf_survey.py --api "C:\Users\furka\Documents\GitHub\PapasPizzeria-n3DS\papaspizzeria_v2.swf" "C:\Users\furka\Documents\GitHub\lume-3ds\tools\detail\Lume.swf"
```

Çıktı (%30'luk string listesi kısaltıldı):

```
papaspizzeria_v2.swf    AS2  blocks 828  AVM1 ops 57844  decode errors 0  truncated 4
Lume.swf                AS2  blocks 282  AVM1 ops  7675  decode errors 0  truncated 0
```

`--api` her String literal'i ve her ConstantPool girdisini yazar; havuz girdisi her havuz tanımı için bir kez sayıldığından ham toplam **Papas 6475 / 2309 benzersiz**, **Lume 1158 / 493 benzersiz**.

Sabit havuzu başvurularını gerçek Push değerlerine çözmek için `python -` ile şu betik çalıştırıldı (özet):

```python
import sys; sys.path.insert(0, 'tools/avm1')
from swf import read
from collections import Counter

def walk(actions, pool, out):          # her Push değerini say, sabit havuzu başvurularını çöz
    for i, a in enumerate(actions):
        if a.code == 0x88:            # ConstantPool
            pool = list(a.parsed['strings'])
        elif a.code == 0x96:          # Push
            for kind, v in a.parsed['values']:
                if kind == 'str': out[v] += 1
                elif kind == 'constant' and v < len(pool): out[pool[v]] += 1
        for k in ('actions', 'try', 'catch', 'finally'):
            if isinstance(a.parsed.get(k), list): walk(a.parsed[k], list(pool), out)

for f in sys.argv[1:]:
    out = Counter()
    for actions in read(f).decode()[0].values(): walk(actions, [], out)
    print(f, len(out), sum(out.values()))
```

Çıktı:

```
papaspizzeria_v2.swf  2309 benzersiz / 19918 string push
Lume.swf               493 benzersiz /  3331 string push
```

Sınıflandırma kuralı: bir ad Adobe'nin AS2 API'sinde geçiyorsa veya `_` ile başlıyorsa API sayıldı; aksi hâlde oyun/iç ad sayıldı. Bu kurala göre: **Papas 207 API adı / 4686 push** (2309 adın 207'si API), **Lume 40 API adı / 841 push** (493 adın 40'ı API). `__get__`/`__set__` gibi mx iç erişimcileri API sayılmadı (aşağıda not var). Tablodaki toplamlar bu betiğin çıktısıyla aynıdır; ad bazındaki sayılar aynı Counter'ın dökümüdür.

## API tablosu

Her iki oyunun kullandığı API adları ve push sayıları. Kategori başına ad sayısı ve toplam push parantez içinde.

| Kategori | PapasPizzeria (207 ad / 4686 push) | Lume (40 ad / 841 push) |
|---|---|---|
| MovieClip/Button üyeleri (35 / 1013) | gotoAndStop 520, attachMovie 92, removeMovieClip 59, gotoAndPlay 48, tabIndex 40, getDepth 31, play 25, enabled 21, lineTo 21, createEmptyMovieClip 20, stop 20, beginFill 15, endFill 15, tabEnabled 15, swapDepths 13, useHandCursor 10, curveTo 8, getBytesTotal 6, moveTo 5, hitTest 4, clear 3, getBytesLoaded 3, beginGradientFill 2, createTextField 2, getNextHighestDepth 2, nextFrame 2, startDrag 2, stopDrag 2, focusEnabled 1, getBounds 1, getSWFVersion 1, lineStyle 1, loadMovie 1, localToGlobal 1, setMask 1 | gotoAndStop 108, gotoAndPlay 77, hitTest 8, clear 4, nextFrame 4, attachMovie 3, createEmptyMovieClip 2, curveTo 2, lineStyle 2, moveTo 2, prevFrame 2, useHandCursor 2, stop 1 |
| MovieClip `_` özellikleri (18 / 448) | _parent 91, _x 81, _y 58, _visible 42, _width 39, _root 31, _height 24, _xscale 23, _alpha 13, _yscale 8, _rotation 7, _currentframe 6, _xmouse 6, _ymouse 6, _name 5, _url 4, _level0 3, _focusrect 1 | _parent 312, _visible 41, _x 17, _y 17, _currentframe 6, _rotation 5, _height 1, _width 1 |
| Olay işleyicileri (20 / 256) | onPress 70, onRelease 43, onEnterFrame 37, onRollOver 16, onRollOut 15, onReleaseOutside 12, onKillFocus 8, onUnload 8, onLoad 7, onSetFocus 7, onSoundComplete 7, onKeyDown 5, onMouseDown 4, onMouseUp 4, onKeyUp 3, onMouseMove 3, onDragOut 2, onDragOver 2, onResize 2, onChanged 1 | onRelease 83, onPress 26, onEnterFrame 11, onRollOver 6, onRollOut 4, onReleaseOutside 2 |
| Global fonksiyonlar (10 / 220) | ASSetPropFlags 119, clearInterval 43, setInterval 35, isNaN 14, getVersion 2, parseFloat 2, unescape 2, parseInt 1, random 1, updateAfterEvent 1 | — |
| Global nesneler (1 / 527) | _global 527 | — |
| Çekirdek sınıflar (5 / 360) | Object 243, Math 102, Array 10, Date 3, Error 2 | — |
| Çekirdek sınıf üyeleri (30 / 592) | prototype 238, length 99, addProperty 60, floor 33, abs 24, push 23, registerClass 15, charAt 13, min 13, max 12, sqrt 12, split 10, splice 7, shift 6, slice 4, atan2 3, round 3, getTime 2, pop 2, toString 2, watch 2, ceil 1, getDate 1, getMonth 1, hasOwnProperty 1, indexOf 1, join 1, sort 1, sortOn 1, substr 1 | length 6, push 1 |
| Flash AS2 sınıfları (13 / 121) | MovieClip 22, Selection 18, Key 17, TextFormat 14, TextField 11, Stage 10, System 9, SharedObject 8, Sound 8, Color 1, LocalConnection 1, Mouse 1, XML 1 | Sound 12, Mouse 4, SharedObject 2 |
| Flash AS2 üyeleri (59 / 488) | text 89, setVolume 51, color 32, data 20, setFocus 17, start 16, bold 14, size 13, embedFonts 12, childNodes 9, load 9, security 9, align 8, attachSound 8, borderColor 8, getFocus 8, getLocal 8, restrict 8, background 7, html 7, italic 7, maxChars 7, underline 7, addListener 6, backgroundColor 6, hscroll 6, password 6, firstChild 5, hide 5, isDown 5, font 4, getVolume 4, indent 4, leftMargin 4, nodeName 4, nodeValue 4, rightMargin 4, scroll 4, send 4, setTextFormat 4, show 4, flush 3, getAscii 3, getCode 3, htmlText 3, removeListener 3, selectable 2, setNewTextFormat 2, setSelection 2, autoSize 1, getBeginIndex 1, getEndIndex 1, getTextFormat 1, ignoreWhite 1, maxhscroll 1, multiline 1, setRGB 1, status 1, wordWrap 1 | data 50, setVolume 4, attachSound 3, start 3, getLocal 2, hide 2, show 2, text 1 |
| mx bileşen çatısı (16 / 661) | mx 527, dispatchEvent 27, UIComponent 23, UIObject 19, EventDispatcher 17, addEventListener 16, removeEventListener 13, TextInput 11, Accordion 1, Alert 1, ComboBox 1, DateChooser 1, NumericStepper 1, ProgressBar 1, TextArea 1, Window 1 | — |

Notlar:

- `text`, `data`, `start`, `stop`, `color`, `size`, `type`, `hide`, `show`, `width`, `height`, `enabled`, `length`, `push`, `floor` gibi ortak kelimeler AS2 API üyesi oldukları için API sayıldı; aynı ad oyun değişkeni de olabilir, bağlam tek başına ayırmıyor.
- `menu` (Lume 4), `locked` (Lume 1) ve `close` (Lume 1) Adobe API'sinde geçse de bağlamları (GetMember/GetVariable/Trace) oyun değişkeni olduklarını gösterdi; API'ye sayılmadı.
- Papas'ta resmî `_` adları 19 tanedir (18 MovieClip özelliği + `_global`). Bunların dışında 134 `_`/`__` adı daha var (666 push): çoğu mx bileşen iç erişimcisi (`__get__height`, `__set__visible`, ...) ve iç alanlar (`_tf`, `_fEventDispatcher`, `_searchKey`, `_mochiad`, ...). Lume'da resmî olmayan `_` adı yok.

## Lume için önce uygulanacaklar

Lume küçük oyun (282 blok, 7675 op, 40 API adı); portun ilk hedefi. Kullanım sıklığına göre ilk uygulanacak yüzey:

1. **MovieClip timeline:** gotoAndStop 108, gotoAndPlay 77; ayrıca stop 1, nextFrame 4, prevFrame 2.
2. **MovieClip klonlama/çizim/hit-test:** hitTest 8, clear 4, attachMovie 3, createEmptyMovieClip 2, curveTo 2, lineStyle 2, moveTo 2.
3. **`_` özellikleri:** _parent 312, _visible 41, _x 17, _y 17, _currentframe 6, _rotation 5, _width 1, _height 1.
4. **Atanabilir olay işleyicileri:** onRelease 83, onPress 26, onEnterFrame 11, onRollOver 6, onRollOut 4, onReleaseOutside 2.
5. **Sound:** setVolume 4, attachSound 3, start 3, stop 1.
6. **Mouse:** hide 2, show 2.
7. **SharedObject:** getLocal 2, data 50.
8. **Array:** length 6, push 1.
9. **TextField.text** 1 (TextField sınıfı adı geçmiyor, yalnızca özellik).
10. **Player komutları:** `FSCommand:allowscale` ve `FSCommand:fullscreen` (1'er; GetURL2 ile gönderiliyor).

Lume'da Math, trace, Key, Stage, XML, TextFormat, Color ve TextField/MovieClip sınıf adları hiç geçmiyor; yüzey gerçekten küçük.

## Oyun adları (API olmayanlar)

- **Papas:** 2102 benzersiz ad / 15232 push. En çok geçenler: clip 1247, roygame 658, models 530, customers 254, gameObj 249, game 243, customer 199, managers 185, screen 177, mouth 159. Bunlar oyunun kendi sınıf/nesne/asset adları; tek tek listelenmedi.
- **Lume:** 453 benzersiz ad / 2490 push. En çok geçenler: i 118, no 97, yes 97, you 82, currentPosition 78, moving 78, bg 58, sharedObject 53, savedDialogue 48, a 42, static 41, inventory 38, dialoguePopup 34, this 34. `static` ve `this` dil anahtar kelimeleri; gerisi oyun değişkeni/instance adı.

## AS2_VS_AS3.md §7 kontrolü

§7'deki AS2 sınıf listesiyle karşılaştırıldığında bu iki oyun şunları kullanıyor: **MovieClip, Key, Mouse, Sound, Color, XML, TextField, TextFormat, Stage, Selection, SharedObject, LocalConnection, System.** Hiç görülmeyenler: Button, Camera, Microphone, PrintJob, Video, LoadVars, NetConnection, NetStream, XMLSocket, XMLNode, ContextMenu, TextSnapshot, MovieClipLoader, AsBroadcaster. Papas'ın kullandığı **mx bileşen çatısı** (mx, EventDispatcher, UIComponent/UIObject, TextInput ve tek tük kontroller) §7 listesinde yok; ayrı bir API yüzeyi olarak ele alınmalı.
