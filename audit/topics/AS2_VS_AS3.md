# AS2 vs AS3 — Detaylı API Karşılaştırması

> **Birleşik belge (8 Aralık 2026).** İki 2 Aralık 2026 raporu burada birleşti:
> `AS2_VS_AS3_DETAILED_COMPARISON.md` (bölüm 1-6) ve `AS2_API_GAPS_AUDIT.md` (bölüm 7-9; temel
> farklar tablosu 1. bölümde zaten olduğu için tekrar edilmedi).

**Tarih:** 2026-12-02. **Kapsam:** AS2 (AVM1) ve AS3 (AVM2) API'lerinin FlashPorter perspektifinden karşılaştırması.

## 1. Temel farklar (AVM1 vs AVM2)

| Ozellik | AS2 (AVM1) | AS3 (AVM2) | FlashPorter durumu |
|---|---|---|---|
| Sanal makine | AVM1 (interpreter) | AVM2 (JIT) | Sadece AVM2 destekleniyor |
| Tip sistemi | Prototype-based, loose typing | Class-based, strict typing | Sadece class-based |
| XML | XML (DOM-like, E4X yok) | E4X (XML, XMLList) | E4X destekleniyor |
| Event model | onPress, onRelease, onEnterFrame (MovieClip'a bagli) | addEventListener (EventDispatcher) | EventDispatcher destekleniyor |
| Display list | MovieClip-centric | DisplayObjectContainer | DisplayObject destekleniyor |
| String | Unicode (UTF-16) | UTF-8 (UTF-16 pozisyonlar) | UTF-8 + UTF-16 pozisyonlar |
| Array | Prototype-based | Class-based | Class-based destekleniyor |
| Function | Function (closure) | Function (closure) | Closure destekleniyor |
| SharedObject | LocalConnection, SharedObject | SharedObject | Yerel destekleniyor |

## 2. AS2 sınıfları ve AS3 karşılıkları

### 2.1 Neredeyse aynı (minimal fark)

#### Camera
| Özellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Kamera al | `Camera.get()` | `Camera.getCamera()` | İsim değişikliği |
| Kamera adları | `Camera.names` (Array) | `Camera.names` (Array) | Aynı |
| Genişlik | `width` | `width` | Aynı |
| Yükseklik | `height` | `height` | Aynı |
| FPS | `fps` | `fps` | Aynı |
| Bandwidth | `bandwidth` | `bandwidth` | Aynı |
| Kalite | `quality` | `quality` | Aynı |
| Motion level | `motionLevel` | `motionLevel` | Aynı |
| Motion timeout | `motionTimeout` | `motionTimeout` | Aynı |
| Activity level | `activityLevel` | `activityLevel` | Aynı |
| Loopback | `setLoopback(enable)` | `setLoopback(enable)` | Aynı |
| Echo suppression | `setUseEchoSuppression(enable)` | `setUseEchoSuppression(enable)` | Aynı |

**En büyük fark:** AS2 ve AS3 Camera API'leri neredeyse aynı. İsim değişikliği (`get` → `getCamera`) dışında önemli fark yok.

#### Microphone
| Özellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Mikrofon al | `Microphone.get()` | `Microphone.getMicrophone()` | İsim değişikliği |
| Mikrofon adları | `names` (Array) | `names` (Array) | Aynı |
| Gain | `gain` | `gain` | Aynı |
| Rate | `rate` | `rate` | Aynı |
| Silence level | `silenceLevel` | `silenceLevel` | Aynı |
| Silence timeout | `silenceTimeout` | `silenceTimeout` | Aynı |
| Loopback | `setLoopback(enable)` | `setLoopback(enable)` | Aynı |
| Echo suppression | `setUseEchoSuppression(enable)` | `setUseEchoSuppression(enable)` | Aynı |
| Activity level | `activityLevel` | `activityLevel` | Aynı |

**En büyük fark:** AS2 ve AS3 Microphone API'leri neredeyse aynı. İsim değişikliği (`get` → `getMicrophone`) dışında önemli fark yok.

#### PrintJob
| Özellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Başlatma | `start()` | `start()` | Aynı |
| Sayfa ekleme | `addPage(target, printArea, options, frameNum)` | `addPage(sprite, printArea, options, frameNum)` | Benzer |
| Gönderme | `send()` | `send()` | Aynı |
| Yönlendirme | `orientation` | `orientation` | Aynı |
| Sayfa genişliği | `pageWidth` | `pageWidth` | Aynı |
| Sayfa yüksekliği | `pageHeight` | `pageHeight` | Aynı |
| Kağıt genişliği | `paperWidth` | `paperWidth` | Aynı |
| Kağıt yüksekliği | `paperHeight` | `paperHeight` | Aynı |

**En büyük fark:** AS2 ve AS3 PrintJob API'leri neredeyse aynı. `addPage`'de hedef MovieClip vs Sprite farkı var.

#### Mouse
| Özellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Gizle | `Mouse.hide()` | `Mouse.hide()` | Aynı |
| Göster | `Mouse.show()` | `Mouse.show()` | Aynı |
| Listener | `Mouse.addListener(obj)` | `stage.addEventListener(MouseEvent.MOUSE_MOVE, fn)` | EventDispatcher vs listener |
| Cursor | — | `Mouse.cursor` | AS3'te var, AS2'de yok |

**En büyük fark:** AS2'de listener-based (`Mouse.addListener`), AS3'te event-based. AS2 Mouse sınıfı daha basit.

#### Stage
| Özellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Hizalama | `align` | `align` | Aynı |
| Yükseklik | `height` | `height` | Aynı |
| Ölçek modu | `scaleMode` | `scaleMode` | Aynı |
| Menü göster | `showMenu` | `showMenu` | Aynı |
| Genişlik | `width` | `width` | Aynı |

**En büyük fark:** AS2 ve AS3 Stage API'leri neredeyse aynı.

#### TextFormat
| Ozellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Font | font | font | Ayni |
| Boyut | size | size | Ayni |
| Renk | color | color | Ayni |
| Kalm | bold | bold | Ayni |
| Italik | italic | italic | Ayni |
| Alti cizili | underline | underline | Ayni |
| URL | url | url | Ayni |
| Hedef | target | target | Ayni |
| Hizalama | align | align | Ayni |
| Sol kenar boslugu | leftMargin | leftMargin | Ayni |
| Sag kenar boslugu | rightMargin | rightMargin | Ayni |
| Girinti | indent | indent | Ayni |
| Satir araligi | leading | leading | Ayni |
| Harf araligi | letterSpacing | letterSpacing | Ayni |
| Tab duraklari | tabStops | tabStops | Ayni |
| Blok girintisi | blockIndent | blockIndent | Ayni |
| Kerning | kerning | kerning | Ayni |

**En buyuk fark:** AS2 ve AS3 TextFormat API leri neredeyse ayni.

#### StyleSheet
| Ozellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Parse | parseCSS(cssText) | parseCSS(cssText) | Ayni |
| Stil | getStyle(styleName) | getStyle(styleName) | Ayni |
| Stil ayarla | setStyle(styleName, styleObject) | setStyle(styleName, styleObject) | Ayni |
| Temizle | clear() | clear() | Ayni |
| Transform | transform(styleObject) | transform(styleObject) | Ayni |

**En buyuk fark:** AS2 ve AS3 StyleSheet API leri neredeyse ayni.

#### ExternalInterface
| Ozellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Cagri | call(functionName, ...args) | call(functionName, ...args) | Ayni |
| Callback | addCallback(functionName, closure) | addCallback(functionName, closure) | Ayni |
| Kullanilabilir | available | available | Ayni |
| Object ID | objectId | objectId | Ayni |

**En buyuk fark:** AS2 ve AS3 ExternalInterface API leri neredeyse ayni.


### 2.2 Orta fark (API değişikliği, aynı kavram)

#### MovieClip
| Özellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Pozisyon | `_x`, `_y` | `x`, `y` | İsim değişikliği |
| Ölçek | `_xscale`, `_yscale` (%) | `scaleX`, `scaleY` (1.0 = %100) | Birim değişikliği (% → oran) |
| Rotasyon | `_rotation` (derece) | `rotation` (derece) | Aynı birim |
| Alfa | `_alpha` (0-100) | `alpha` (0.0-1.0) | Birim değişikliği (% → oran) |
| Görünürlük | `_visible` | `visible` | İsim değişikliği |
| Boyut | `_width`, `_height` | `width`, `height` | İsim değişikliği |
| İsim | `_name` | `name` | İsim değişikliği |
| URL | `_url` | `loaderInfo.url` | Tamamen farklı erişim |
| Hedef | `_target` | `name` + `parent` | Tamamen farklı |
| Kalite | `_quality`, `_highquality` | `stage.quality` | Stage'e taşındı |
| Sound buffer | `_soundbuftime` | — | AS3'te yok |
| Drop target | `_droptarget` | — | AS3'te yok |
| Focus rect | `_focusrect` | `focusRect` | İsim değişikliği |
| Frame | `_currentframe`, `_totalframes`, `_framesloaded` | `currentFrame`, `totalFrames`, `framesLoaded` | İsim değişikliği |
| Mouse pozisyonu | `_xmouse`, `_ymouse` | `mouseX`, `mouseY` | İsim değişikliği |
| Container | `_parent`, `_root` | `parent`, `root` | İsim değişikliği (underscore kaldırıldı) |
| Dinamik özellik | Prototype-based (herhangi bir property eklenebilir) | Class-based (sadece dynamic class'larda) | Temel fark |

**En büyük fark:** AS2'de MovieClip prototype-based — herhangi bir property eklenebilir, metodlar runtime'da değiştirilebilir. AS3'te class-based — sadece `dynamic` sınıflar yeni property alabilir.

#### Sound
| Özellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Çalma | `start(offset, loops)` | `play(startTime, loops, sndTransform)` | Parametre değişikliği |
| Durdurma | `stop()` | `SoundChannel.stop()` | Ayrı nesne |
| Ses seviyesi | `setVolume(0-100)` | `SoundTransform.volume` (0.0-1.0) | Ayrı nesne + birim |
| Pan | `setPan(-100..100)` | `SoundTransform.pan` (-1.0..1.0) | Ayrı nesne + birim |
| Ses pozisyonu | `position` | `SoundChannel.position` | Ayrı nesne |
| Süre | `duration` | `Sound.length` | İsim değişikliği |
| ID3 | `id3` | `Sound.id3` | Benzer |
| Ses yükleme | `loadSound(url, isStreaming)` | `Sound.load(urlRequest)` | Tamamen farklı API |
| Ses bağlama | `attachSound(id)` | — | AS3'te yok (embedded sound) |
| Ses karıştırma | `Sound.setTransform()` | `SoundMixer.soundTransform` | Global vs instance |

**En büyük fark:** AS2'de Sound tek nesne (ses + kanal birleşik). AS3'te Sound (ses verisi) ve SoundChannel (çalma kontrolü) ayrı. AS2'de `setVolume`/`setPan` Sound üzerinde, AS3'te SoundTransform ile.

#### Color (AS2) vs ColorTransform (AS3)
| Özellik | AS2 | AS3 | Fark |
|---|---|---|---|
| RGB okuma | `getRGB()` → 0xRRGGBB | `ColorTransform.color` | Farklı API |
| RGB yazma | `setRGB(0xRRGGBB)` | `ColorTransform.color = 0xRRGGBB` | Property vs method |
| Transform | `getTransform()` / `setTransform({ra, rb, ga, gb, ba, bb, aa, ab})` | `ColorTransform(redMultiplier, greenMultiplier, blueMultiplier, alphaMultiplier, redOffset, greenOffset, blueOffset, alphaOffset)` | Farklı parametre isimleri (ra/rb vs redMultiplier/redOffset) |
| Hedef | MovieClip'e uygulanır (`new Color(mc)`) | DisplayObject.transform.colorTransform | Farklı erişim |

**En büyük fark:** AS2'de Color nesnesi MovieClip'e bağlanır (`new Color(mc)`). AS3'te ColorTransform DisplayObject.transform üzerinden erişilir. Parametre isimleri farklı (ra/rb vs redMultiplier/redOffset) ama aynı kavram.

#### System
| Özellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Capabilities | `System.capabilities` | `flash.system.Capabilities` | Ayrı sınıf |
| Security | `System.security` | `flash.system.Security` | Ayrı sınıf |
| Settings | `System.settings` | — | AS3'te yok |
| Show settings | `System.showSettings(panel)` | `Security.showSettings(panel)` | Sınıf değişikliği |
| Use codepage | `System.useCodepage` | — | AS3'te yok |

**En büyük fark:** AS2'de System tek sınıf (capabilities, security, settings). AS3'te Capabilities ve Security ayrı sınıflar. AS2'deki `settings` ve `useCodepage` AS3'te yok.

#### Key vs Keyboard
| Özellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Tuş kodu | `Key.getCode()` | `KeyboardEvent.keyCode` | Event-based vs polling |
| ASCII | `Key.getAscii()` | `KeyboardEvent.charCode` | Event-based |
| Tuş basılı mı | `Key.isDown(code)` | `Keyboard.isKeyDown(code)` | Benzer |
| Tuş toggle | `Key.isToggled(code)` | — | AS3'te yok |
| Listener | `Key.addListener(obj)` | `stage.addEventListener(KeyboardEvent.KEY_DOWN, fn)` | EventDispatcher vs listener |
| Tuş kodları | 37 (sol), 39 (sağ), 38 (yukarı), 40 (aşağı), 13 (Enter), 32 (Space) | `Keyboard.LEFT`, `Keyboard.RIGHT`, etc. | Sabitler vs sayılar |

**En büyük fark:** AS2'de polling-based (`Key.isDown` her frame kontrol edilir). AS3'te event-based (`addEventListener`). AS2'de `Key.addListener` ile listener eklenir, AS3'te `stage.addEventListener`. Tuş kodları AS2'de sayı, AS3'te sabitler.

#### Mouse
| Özellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Gizle | `Mouse.hide()` | `Mouse.hide()` | Aynı |
| Göster | `Mouse.show()` | `Mouse.show()` | Aynı |
| Listener | `Mouse.addListener(obj)` | `stage.addEventListener(MouseEvent.MOUSE_MOVE, fn)` | EventDispatcher vs listener |
| Cursor | — | `Mouse.cursor` | AS3'te var, AS2'de yok |

**En büyük fark:** AS2'de listener-based (`Mouse.addListener`), AS3'te event-based. AS2 Mouse sınıfı daha basit.

#### SharedObject
| Özellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Yerel | `getLocal(name, localPath)` | `getLocal(name, localPath)` | Benzer |
| Uzak | `getRemote(name, remotePath, persistence)` | `getRemote(name, remotePath, persistence, secure)` | Benzer |
| Kaydetme | `flush(minDiskSpace)` | `flush(minDiskSpace)` | Benzer |
| Temizleme | `clear()` | `clear()` | Aynı |
| Boyut | `getSize()` | `size` property | Property vs method |
| Veri | `data` (Object) | `data` (Object) | Aynı |
| Durum | `onStatus(info)` callback | `flush()` return value + NetStatusEvent | Event modeli farkli |
| Sync | `onSync(list)` callback | — | AS3'te yok (remote SO için) |
| Bağlantı | `connect(myConnection)` | — | AS3'te yok |

**En büyük fark:** AS2'de `onStatus` ve `onSync` callback'leri ile durum bildirimi. AS3'te `flush()` return value ve event-based. AS2'de `connect()` ile NetConnection bağlama (uzak SO için). AS3'te daha basit.

#### Sound
| Özellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Çalma | `start(offset, loops)` | `play(startTime, loops, sndTransform)` | Parametre değişikliği |
| Durdurma | `stop()` | `SoundChannel.stop()` | Ayrı nesne |
| Ses seviyesi | `setVolume(0-100)` | `SoundTransform.volume` (0.0-1.0) | Ayrı nesne + birim |
| Pan | `setPan(-100..100)` | `SoundTransform.pan` (-1.0..1.0) | Ayrı nesne + birim |
| Ses pozisyonu | `position` | `SoundChannel.position` | Ayrı nesne |
| Süre | `duration` | `Sound.length` | İsim değişikliği |
| ID3 | `id3` | `Sound.id3` | Benzer |
| Ses yükleme | `loadSound(url, isStreaming)` | `Sound.load(urlRequest)` | Tamamen farklı API |
| Ses bağlama | `attachSound(id)` | — | AS3'te yok (embedded sound) |
| Ses karıştırma | `Sound.setTransform()` | `SoundMixer.soundTransform` | Global vs instance |

**En büyük fark:** AS2'de Sound tek nesne (ses + kanal birleşik). AS3'te Sound (ses verisi) ve SoundChannel (çalma kontrolü) ayrı. AS2'de `setVolume`/`setPan` Sound üzerinde, AS3'te SoundTransform ile.

#### XML
| Özellik | AS2 | AS3 (E4X) | Fark |
|---|---|---|---|
| Yükleme | `load(url)`, `sendAndLoad(url, target)` | `URLLoader.load()` + `XML()` | Tamamen farklı |
| Parse | `parseXML(text)` | `XML(text)` constructor | Farklı API |
| DOM erişimi | `firstChild`, `lastChild`, `childNodes`, `parentNode`, `previousSibling`, `nextSibling` | `child()`, `children()`, `descendants()`, `parent()` | Tamamen farklı model |
| Özellik erişimi | `node.attributes.name` veya `node.attributes["name"]` | `node.@name` | Tamamen farklı syntax |
| Text node | `nodeValue`, `nodeType == 3` | `.text()` | Tamamen farklı |
| Oluşturma | `createElement()`, `createTextNode()`, `appendChild()`, `insertBefore()`, `removeNode()` | `new XML("<a/>")`, `appendChild()` | Farklı |
| Durum | `status` (0 = OK, -1 = parsing, >0 = error) | try/catch, parse error | Tamamen farklı |
| ignoreWhite | `ignoreWhite = true` | — | AS3'te yok (E4X otomatik) |
| XML bildirimi | `xmlDecl`, `docTypeDecl` | — | AS3'te yok |

**En büyük fark:** AS2'de DOM-like model (node traversal, attributes). AS3'te E4X (XML literal, `@attr`, `child()`, `descendants()`). Tamamen farklı programlama modeli. AS2 XML kodunu AS3'e çevirmek neredeyse yeniden yazmak demek.

#### SharedObject
| Özellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Yerel | `getLocal(name, localPath)` | `getLocal(name, localPath)` | Benzer |
| Uzak | `getRemote(name, remotePath, persistence)` | `getRemote(name, remotePath, persistence, secure)` | Benzer |
| Kaydetme | `flush(minDiskSpace)` | `flush(minDiskSpace)` | Benzer |
| Temizleme | `clear()` | `clear()` | Aynı |
| Boyut | `getSize()` | `size` property | Property vs method |
| Veri | `data` (Object) | `data` (Object) | Aynı |
| Durum | `onStatus(info)` callback | `flush()` return value + NetStatusEvent | Event modeli farkli |
| Sync | `onSync(list)` callback | — | AS3'te yok (remote SO için) |
| Bağlantı | `connect(myConnection)` | — | AS3'te yok |

**En büyük fark:** AS2'de `onStatus` ve `onSync` callback'leri ile durum bildirimi. AS3'te `flush()` return value ve event-based. AS2'de `connect()` ile NetConnection bağlama (uzak SO için). AS3'te daha basit.

#### LoadVars
| Özellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Yükleme | `load(url)` | `URLLoader.load(urlRequest)` | Tamamen farklı API |
| Gönderme | `send(url, target, method)` | `URLLoader.load(urlRequest)` + `URLRequest.method` | Farklı |
| Gönder+Al | `sendAndLoad(url, target, method)` | `URLLoader.load()` + `URLVariables` | Farklı |
| Veri | Object (dinamik property'ler) | `URLVariables` (name-value pairs) | Farklı veri yapısı |
| Callback | `onData(src)`, `onLoad(success)` | `Event.COMPLETE`, `IOErrorEvent.IO_ERROR` | Event modeli farkli |
| Header | `addRequestHeader(header, value)` | `URLRequest.requestHeaders` | Farklı |
| toString | `toString()` (URL-encoded) | `URLVariables.toString()` | Benzer |

**En büyük fark:** AS2'de LoadVars tek nesne (load + send + data). AS3'te URLLoader (load) + URLRequest (url/method/headers) + URLVariables (data) ayrı. AS2'de callback-based (onLoad), AS3'te event-based.

#### NetConnection
| Özellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Bağlantı | `connect(url)` | `connect(command, ...args)` | Farklı parametreler |
| RPC | `call(remoteMethod, responder, ...args)` | `call(command, responder, ...args)` | Benzer |
| Kapatma | `close()` | `close()` | Aynı |
| Durum | `onStatus(info)` callback | `NetStatusEvent.NET_STATUS` | Event modeli farkli |
| Sonuç | `onResult` callback (Responder'da) | `Responder.onResult` | Benzer |
| URI | `uri` property | `uri` property | Aynı |
| Protokol | RTMP, HTTP | RTMP, HTTP, RTMFP | AS3'te daha fazla |

**En büyük fark:** AS2'de callback-based (`onStatus`, `onResult`), AS3'te event-based (`NetStatusEvent`). AS2'de `Responder` sınıfı yok (callback'ler NetConnection üzerinde), AS3'te ayrı `Responder` sınıfı var.

#### NetStream
| Özellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Çalma | `play(name, start, len)` | `play(...arguments)` | Benzer |
| Duraklatma | `pause()` | `pause()` | Aynı |
| Arama | `seek(offset)` | `seek(offset)` | Aynı |
| Kapatma | `close()` | `close()` | Aynı |
| Buffer | `setBufferTime(seconds)` | `bufferTime` property | Property vs method |
| Ses bağlama | `attachAudio(source)` | `attachAudio(microphone)` | Benzer |
| Video bağlama | `attachVideo(source)` | `attachNetStream()` (Video üzerinde) | Farklı erişim |
| Durum | `onStatus(info)` callback | `NetStatusEvent.NET_STATUS` | Event modeli farkli |
| Meta veri | `onMetaData(info)` callback | `NetStatusEvent` + `onMetaData` | Benzer |
| Buffer süresi | `bufferTime` | `bufferTime` | Aynı |
| Buffer uzunluğu | `bufferLength` | `bufferLength` | Aynı |
| Yüklenen byte | `bytesLoaded` | `bytesLoaded` | Aynı |
| Toplam byte | `bytesTotal` | `bytesTotal` | Aynı |
| Zaman | `time` | `time` | Aynı |
| FPS | `currentFps` | `currentFPS` | İsim değişikliği |

**En büyük fark:** AS2'de callback-based (`onStatus`, `onMetaData`), AS3'te event-based. Video bağlama AS2'de NetStream üzerinde (`attachVideo`), AS3'te Video nesnesi üzerinde (`attachNetStream`).

#### Camera
| Özellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Kamera al | `Camera.get()` | `Camera.getCamera()` | İsim değişikliği |
| Kamera adları | `Camera.names` (Array) | `Camera.names` (Array) | Aynı |
| Genişlik | `width` | `width` | Aynı |
| Yükseklik | `height` | `height` | Aynı |
| FPS | `fps` | `fps` | Aynı |
| Bandwidth | `bandwidth` | `bandwidth` | Aynı |
| Kalite | `quality` | `quality` | Aynı |
| Motion level | `motionLevel` | `motionLevel` | Aynı |
| Motion timeout | `motionTimeout` | `motionTimeout` | Aynı |
| Activity level | `activityLevel` | `activityLevel` | Aynı |
| Loopback | `setLoopback(enable)` | `setLoopback(enable)` | Aynı |
| Echo suppression | `setUseEchoSuppression(enable)` | `setUseEchoSuppression(enable)` | Aynı |

**En büyük fark:** AS2 ve AS3 Camera API'leri neredeyse aynı. İsim değişikliği (`get` → `getCamera`) dışında önemli fark yok.

#### Microphone
| Özellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Mikrofon al | `Microphone.get()` | `Microphone.getMicrophone()` | İsim değişikliği |
| Mikrofon adları | `names` (Array) | `names` (Array) | Aynı |
| Gain | `gain` | `gain` | Aynı |
| Rate | `rate` | `rate` | Aynı |
| Silence level | `silenceLevel` | `silenceLevel` | Aynı |
| Silence timeout | `silenceTimeout` | `silenceTimeout` | Aynı |
| Loopback | `setLoopback(enable)` | `setLoopback(enable)` | Aynı |
| Echo suppression | `setUseEchoSuppression(enable)` | `setUseEchoSuppression(enable)` | Aynı |
| Activity level | `activityLevel` | `activityLevel` | Aynı |

**En büyük fark:** AS2 ve AS3 Microphone API'leri neredeyse aynı. İsim değişikliği (`get` → `getMicrophone`) dışında önemli fark yok.

#### PrintJob
| Özellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Başlatma | `start()` | `start()` | Aynı |
| Sayfa ekleme | `addPage(target, printArea, options, frameNum)` | `addPage(sprite, printArea, options, frameNum)` | Benzer |
| Gönderme | `send()` | `send()` | Aynı |
| Yönlendirme | `orientation` | `orientation` | Aynı |
| Sayfa genişliği | `pageWidth` | `pageWidth` | Aynı |
| Sayfa yüksekliği | `pageHeight` | `pageHeight` | Aynı |
| Kağıt genişliği | `paperWidth` | `paperWidth` | Aynı |
| Kağıt yüksekliği | `paperHeight` | `paperHeight` | Aynı |

**En büyük fark:** AS2 ve AS3 PrintJob API'leri neredeyse aynı. `addPage`'de hedef MovieClip vs Sprite farkı var.

#### System
| Özellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Capabilities | `System.capabilities` | `flash.system.Capabilities` | Ayrı sınıf |
| Security | `System.security` | `flash.system.Security` | Ayrı sınıf |
| Settings | `System.settings` | — | AS3'te yok |
| Show settings | `System.showSettings(panel)` | `Security.showSettings(panel)` | Sınıf değişikliği |
| Use codepage | `System.useCodepage` | — | AS3'te yok |

**En büyük fark:** AS2'de System tek sınıf (capabilities, security, settings). AS3'te Capabilities ve Security ayrı sınıflar. AS2'deki `settings` ve `useCodepage` AS3'te yok.

#### Key vs Keyboard
| Özellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Tuş kodu | `Key.getCode()` | `KeyboardEvent.keyCode` | Event-based vs polling |
| ASCII | `Key.getAscii()` | `KeyboardEvent.charCode` | Event-based |
| Tuş basılı mı | `Key.isDown(code)` | `Keyboard.isKeyDown(code)` | Benzer |
| Tuş toggle | `Key.isToggled(code)` | — | AS3'te yok |
| Listener | `Key.addListener(obj)` | `stage.addEventListener(KeyboardEvent.KEY_DOWN, fn)` | EventDispatcher vs listener |
| Tuş kodları | 37 (sol), 39 (sağ), 38 (yukarı), 40 (aşağı), 13 (Enter), 32 (Space) | `Keyboard.LEFT`, `Keyboard.RIGHT`, etc. | Sabitler vs sayılar |

**En büyük fark:** AS2'de polling-based (`Key.isDown` her frame kontrol edilir). AS3'te event-based (`addEventListener`). AS2'de `Key.addListener` ile listener eklenir, AS3'te `stage.addEventListener`. Tuş kodları AS2'de sayı, AS3'te sabitler.

#### Mouse
| Özellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Gizle | `Mouse.hide()` | `Mouse.hide()` | Aynı |
| Göster | `Mouse.show()` | `Mouse.show()` | Aynı |
| Listener | `Mouse.addListener(obj)` | `stage.addEventListener(MouseEvent.MOUSE_MOVE, fn)` | EventDispatcher vs listener |
| Cursor | — | `Mouse.cursor` | AS3'te var, AS2'de yok |

**En büyük fark:** AS2'de listener-based (`Mouse.addListener`), AS3'te event-based. AS2 Mouse sınıfı daha basit.

#### Selection (AS2) — AS3'te yok
AS2'de `Selection` sınıfı TextField seçimi için kullanılır:
- `getBeginIndex()`, `getEndIndex()`, `getCaretIndex()`
- `getFocus()`, `setFocus()`, `setSelection()`
- `addListener()`, `removeListener()`

AS3'te bu işlevsellik `TextField` üzerinde (`selectionBeginIndex`, `selectionEndIndex`, `caretIndex`, `setSelection()`) ve `Stage.focus` ile sağlanır. AS2'de ayrı bir `Selection` sınıfı var.

#### Color (AS2) vs ColorTransform (AS3)
| Özellik | AS2 | AS3 | Fark |
|---|---|---|---|
| RGB okuma | `getRGB()` → 0xRRGGBB | `ColorTransform.color` | Farklı API |
| RGB yazma | `setRGB(0xRRGGBB)` | `ColorTransform.color = 0xRRGGBB` | Property vs method |
| Transform | `getTransform()` / `setTransform({ra, rb, ga, gb, ba, bb, aa, ab})` | `ColorTransform(redMultiplier, greenMultiplier, blueMultiplier, alphaMultiplier, redOffset, greenOffset, blueOffset, alphaOffset)` | Farklı parametre isimleri (ra/rb vs redMultiplier/redOffset) |
| Hedef | MovieClip'e uygulanır (`new Color(mc)`) | DisplayObject.transform.colorTransform | Farklı erişim |

**En büyük fark:** AS2'de Color nesnesi MovieClip'e bağlanır (`new Color(mc)`). AS3'te ColorTransform DisplayObject.transform üzerinden erişilir. Parametre isimleri farklı (ra/rb vs redMultiplier/redOffset) ama aynı kavram.

### 2.3 Tamamen farkli (API degisikligi buyuk)

#### Button (AS2) vs SimpleButton (AS3)
| Ozellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Basma | onPress (MovieClip handler) | MouseEvent.MOUSE_DOWN / click event | Event model degisikligi |
| Birakma | onRelease, onReleaseOutside | MouseEvent.MOUSE_UP, MOUSE_OUT | Event model degisikligi |
| Uzerine gelme | onRollOver, onRollOut | MouseEvent.MOUSE_OVER, MOUSE_OUT | Event model degisikligi |
| Surukleme | onDragOver, onDragOut | MouseEvent.MOUSE_MOVE + hit test | Farkli yaklasim |
| Odak | onKillFocus, onSetFocus | FocusEvent.FOCUS_OUT, FOCUS_IN | Event model degisikligi |
| Etkin | enabled | enabled | Ayni |
| El imleci | useHandCursor | useHandCursor | Ayni |
| Hit alani | hitArea | hitTestState | Benzer |
| Durumlar | Yok (MovieClip timeline) | upState, overState, downState, hitTestState | DisplayObject tabanli |

**En buyuk fark:** AS2 de Button bir MovieClip tir, event handler lar MovieClip uzerinde tanimlanir. AS3 te SimpleButton ayri bir DisplayObject tir, durumlar DisplayObject (Sprite/Shape) olarak tanimlanir, event ler EventDispatcher uzerinden.

#### Video (AS2) vs Video (AS3)
| Ozellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Video baglama | attachVideo(source) | attachNetStream(netStream) | Farkli erisim |
| Temizleme | clear() | clear() | Ayni |
| Kapatma | close() | close() | Ayni |
| Deblocking | deblocking | deblocking | Ayni |
| Smoothing | smoothing | smoothing | Ayni |
| Boyut | height, width | height, width | Ayni |

**En buyuk fark:** AS2 de Video NetStream a baglanir (attachVideo), AS3 te Video nesnesi NetStream a baglanir (attachNetStream). AS2 de Video MovieClip tabanli, AS3 te ayri DisplayObject.

#### LocalConnection
| Ozellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Baglanti | connect(name) | connect(name) | Ayni |
| Gonderme | send(connectionName, methodName, ...args) | send(connectionName, methodName, ...args) | Ayni |
| Kapatma | close() | close() | Ayni |
| Domain | domain | domain | Ayni |
| Durum | onStatus(info) callback | StatusEvent.STATUS | Event modeli farkli |
| Izin | allowDomain(domain) | allowDomain(...domains) | Benzer |
| Guvenli izin | allowInsecureDomain(domain) | allowInsecureDomain(...domains) | Benzer |

**En buyuk fark:** AS2 de callback-based (onStatus), AS3 te event-based (StatusEvent). AS2 de allowDomain tek domain, AS3 te coklu domain.

#### TextField (AS2) vs TextField (AS3)
| Ozellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Metin | text | text | Ayni |
| HTML | html | htmlText | Isim degisikligi |
| HTML metin | htmlText | htmlText | Ayni |
| Boyut | width, height | width, height | Ayni |
| Pozisyon | _x, _y | x, y | Isim degisikligi |
| Font | font | TextFormat.font | Farkli erisim |
| Boyut | size | TextFormat.size | Farkli erisim |
| Renk | color | TextFormat.color | Farkli erisim |
| Hizalama | align | TextFormat.align | Farkli erisim |
| Kalm | bold | TextFormat.bold | Farkli erisim |
| Italik | italic | TextFormat.italic | Farkli erisim |
| Alti cizili | underline | TextFormat.underline | Farkli erisim |
| Secim | selectable | selectable | Ayni |
| Cok satirli | multiline | multiline | Ayni |
| Word wrap | wordWrap | wordWrap | Ayni |
| Kenarlik | border | border | Ayni |
| Arka plan | background | background | Ayni |
| Tip | type | type | Ayni |
| Max chars | maxChars | maxChars | Ayni |
| Restrict | restrict | restrict | Ayni |
| Scroll | scroll, maxscroll | scrollV, maxScrollV | Isim degisikligi |
| Secim baslangic | -- | selectionBeginIndex | AS3 te var |
| Secim bitis | -- | selectionEndIndex | AS3 te var |
| Caret | -- | caretIndex | AS3 te var |
| Secim yap | setSelection(begin, end) | setSelection(begin, end) | Ayni |
| Odak | getFocus(), setFocus() | stage.focus | Farkli erisim |

**En buyuk fark:** AS2 de TextField ozellikleri dogrudan TextField uzerinde (font, size, color, bold vb.). AS3 te bu ozellikler TextFormat nesnesi uzerinden erisilir. AS2 de Selection ayri sinif, AS3 te TextField uzerinde.

#### TextField (AS2) vs TextField (AS3) -- Ek ozellikler
| Ozellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Metin genisligi | textWidth | textWidth | Ayni |
| Metin yuksekligi | textHeight | textHeight | Ayni |
| Satir sayisi | numLines | numLines | Ayni |
| Satir metni | getLineText(line) | getLineText(line) | Ayni |
| Karakter indeksi | getCharIndexAtPoint(x, y) | getCharIndexAtPoint(x, y) | Ayni |
| Satir indeksi | getLineIndexAtPoint(x, y) | getLineIndexAtPoint(x, y) | Ayni |
| Sinirlar | getCharBoundaries(charIndex) | getCharBoundaries(charIndex) | Ayni |
| Metin snapshot | TextSnapshot | -- | AS3 te yok |

**En buyuk fark:** AS2 de TextSnapshot sinifi var (PDF benzeri metin kopyalama). AS3 te yok.

#### Date, Array, String, Object, Function, Math, Number, Boolean
| Sinif | AS2 | AS3 | Fark |
|---|---|---|---|
| Date | new Date() + prototype methods | new Date() + class methods | Benzer (minor farklar) |
| Array | Prototype-based, dinamik | Class-based, typed | Temel fark (prototype vs class) |
| String | Prototype-based methods | Class-based methods | Benzer (minor farklar) |
| Object | Prototype-based | Class-based | Temel fark |
| Function | Closure, prototype | Closure, class | Benzer |
| Math | Statik methods | Statik methods | Ayni |
| Number | Prototype-based | Class-based | Benzer |
| Boolean | Prototype-based | Class-based | Benzer |

**En buyuk fark:** AS2 de bu siniflar prototype-based (metodlar runtime da degistirilebilir). AS3 te class-based (metodlar sabit). API ler buyuk olcude ayni.

#### Error (AS2) vs Error (AS3)
| Ozellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Mesaj | message | message | Ayni |
| Isim | name | name | Ayni |
| Stack trace | -- | getStackTrace() | AS3 te var |
| Tur | Error | Error, ArgumentError, RangeError, ReferenceError, SecurityError, SyntaxError, TypeError, URIError, VerifyError, EOFError, IOError, MemoryError, ScriptTimeoutError, StackOverflowError, IllegalOperationError, InvalidSWFError | AS3 te daha fazla Error turu |

**En buyuk fark:** AS2 de tek Error sinifi. AS3 te 16+ Error turu.

#### XMLNode (AS2 DOM)
AS2 de XML sinifi DOM-like model kullanir. XMLNode AS2 de ayri bir sinif olarak var (node tipi: element veya text node).

| Ozellik | AS2 (XMLNode) | AS3 | Fark |
|---|---|---|---|
| Node tipi | nodeType (1=element, 3=text) | E4X (farkli model) | Tamamen farkli |
| Node adi | nodeName | -- | E4X te yok |
| Node degeri | nodeValue | .text() | Farkli API |
| Attributes | attributes (Object) | @attr | Farkli syntax |
| Cocuklar | childNodes (Array) | children() | Farkli API |
| Ebeveyn | parentNode | parent() | Farkli API |
| Onceki kardes | previousSibling | -- | E4X te yok |
| Sonraki kardes | nextSibling | -- | E4X te yok |
| Ilk cocuk | firstChild | -- | E4X te yok |
| Son cocuk | lastChild | -- | E4X te yok |
| Klonlama | cloneNode(deep) | -- | E4X te farkli |
| Olusturma | createElement(name), createTextNode(text) | new XML(a/) | Farkli API |
| Ekleme | appendChild(node), insertBefore(node, before) | appendChild(node) | Farkli API |
| Silme | removeNode() | delete operator | Farkli |

**En buyuk fark:** AS2 de DOM-like model (node traversal, attributes, createElement, createTextNode). AS3 te E4X (XML literal, @attr, child(), descendants()). Tamamen farkli programlama modeli.

#### MovieClipLoader (AS2)
AS2 de MovieClipLoader sinifi SWF yukleme icin kullanilir.

| Ozellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Yukleme | loadClip(url, target) | Loader.load(urlRequest) | Tamamen farkli API |
| Ilerleme | onLoadProgress(target, bytesLoaded, bytesTotal) | ProgressEvent.PROGRESS | Event modeli farkli |
| Tamamlanma | onLoadInit(target) | Event.COMPLETE | Event modeli farkli |
| Hata | onLoadError(target, errorCode, httpStatus) | IOErrorEvent.IO_ERROR | Event modeli farkli |
| Baslangic | onLoadStart(target) | Event.OPEN | Event modeli farkli |

**En buyuk fark:** AS2 de callback-based, AS3 te event-based. AS2 de MovieClipLoader ayri sinif, AS3 te Loader + LoaderInfo.

#### XMLSocket (AS2)
AS2 de XMLSocket sinifi XML verisi gonderme/alma icin kullanilir.

| Ozellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Baglanti | connect(host, port) | XMLSocket.connect(host, port) | Ayni |
| Gonderme | send(object) | send(object) | Ayni |
| Kapatma | close() | close() | Ayni |
| Durum | onConnect(success) callback | Event.CONNECT | Event modeli farkli |
| Veri | onData(src) callback | DataEvent.DATA | Event modeli farkli |
| XML veri | onXML(object) callback | DataEvent.DATA | Event modeli farkli |

**En buyuk fark:** AS2 de callback-based (onConnect, onData, onXML), AS3 te event-based (Event.CONNECT, DataEvent.DATA).

#### ContextMenu (AS2) vs ContextMenu (AS3)
| Ozellik | AS2 | AS3 | Fark |
|---|---|---|---|
| Menu ogeleri | customItems (Array) | customItems (Array) | Ayni |
| Built-in | hideBuiltInItems() | hideBuiltInItems() | Ayni |
| Callback | onSelect | ContextMenuEvent.MENU_SELECT | Event modeli farkli |
| Kopyala | builtInItems.copy | builtInItems.copy | Ayni |
| Kes | builtInItems.cut | builtInItems.cut | Ayni |
| Yapistir | builtInItems.paste | builtInItems.paste | Ayni |
| Sil | builtInItems.delete | builtInItems.delete | Ayni |
| Sec tumu | builtInItems.selectAll | builtInItems.selectAll | Ayni |
| Kalite | builtInItems.quality | builtInItems.quality | Ayni |
| Oynat | builtInItems.play | builtInItems.play | Ayni |
| Dongu | builtInItems.loop | builtInItems.loop | Ayni |
| Geri | builtInItems.rewind | builtInItems.rewind | Ayni |
| Ileri | builtInItems.forward_back | builtInItems.forward_back | Ayni |
| Yazdir | builtInItems.print | builtInItems.print | Ayni |

**En buyuk fark:** AS2 de callback-based (onSelect), AS3 te event-based (ContextMenuEvent.MENU_SELECT).

### 2.4 AS3'te yok (AS2'ye özgü)

## 3. En büyük farklar (özet)

| Fark kategorisi | Açıklama | Etki |
|---|---|---|
| **Event modeli** | AS2: listener-based (`addListener`, `onPress`, `onEnterFrame`). AS3: event-based (`addEventListener`, `EventDispatcher`). | Temel programlama modeli değişikliği. AS2 kodunu AS3'e çevirmek = event handling'i yeniden yazmak. |
| **Display list** | AS2: MovieClip-centric (her şey MovieClip). AS3: DisplayObjectContainer (Sprite, Shape, Bitmap, TextField ayrı). | Display list yapısı değişikliği. |
| **XML** | AS2: DOM-like (node traversal, attributes). AS3: E4X (XML literal, `@attr`, `child()`, `descendants()`). | Tamamen farklı programlama modeli. AS2 XML kodunu AS3'e çevirmek neredeyse yeniden yazmak. |
| **Tip sistemi** | AS2: prototype-based, loose typing. AS3: class-based, strict typing. | Temel dil yapısı değişikliği. |
| **Prototype vs class** | AS2'de herhangi bir property/metod runtime'da eklenebilir/değiştirilebilir. AS3'te sadece `dynamic` sınıflarda. | AS2 kodunun AS3'te çalışması için class yapısına uyarlama gerekir. |
| **Callback vs Event** | AS2: callback-based (`onStatus`, `onLoad`, `onData`). AS3: event-based (`Event.COMPLETE`, `IOErrorEvent.IO_ERROR`). | Event handling yeniden yazma. |
| **Ses** | AS2: Sound tek nesne (ses + kanal birleşik). AS3: Sound + SoundChannel ayrı. | Ses yönetimi yeniden yazma. |
| **Görüntü** | AS2: MovieClip-centric (her şey MovieClip). AS3: DisplayObject hierarchy (Sprite, Shape, Bitmap, TextField ayrı). | Display list yapısı değişikliği. |

## 4. AS2 → AS3 dönüşüm zorluğu

| Kategori | Zorluk | Açıklama |
|---|---|---|
| Syntax | Kolay | Çoğu syntax aynı (`var`, `if`, `for`, `while`, `function`) |
| Tip sistemi | Orta | Prototype-based → class-based uyarlama |
| Event modeli | Zor | Callback-based → event-based yeniden yazma |
| Display list | Zor | MovieClip-centric → DisplayObject hierarchy |
| XML | Çok zor | DOM-like → E4X (neredeyse yeniden yazma) |
| Network | Orta | LoadVars → URLLoader + URLVariables |
| Sound | Orta | Sound (tek nesne) → Sound + SoundChannel |
| Video | Orta | attachVideo → Video + NetStream |
| SharedObject | Kolay | Benzer API, callback'ler event'lere dönüşür |

## 5. Sonuç

AS2 ve AS3 arasındaki en büyük farklar:
1. **Event modeli** (callback vs event) — temel programlama modeli değişikliği
2. **Display list** (MovieClip-centric vs DisplayObject hierarchy) — temel yapı değişikliği
3. **XML** (DOM-like vs E4X) — tamamen farklı programlama modeli
4. **Tip sistemi** (prototype-based vs class-based) — temel dil yapısı değişikliği

AS2 kodunu AS3'e çevirmek, çoğu durumda **yeniden yazmak** demek. Özellikle XML ve event handling kısımları. Basit AS2 kodu (değişkenler, döngüler, koşullar) kolay çevrilir, ama display list, event handling, XML ve network kodu yeniden yazılmalı.

**FlashPorter AS3 hedefliyor. AS2 desteği için en mantıklı yol: as2c'ye AS2/AVM1 desteği eklemek (Yol B).** Bu, tamamen yeni bir altyapı (translator + runtime + API) gerektirir. Büyük bir iş ama en doğru yol. AS2→AS3 çevirici (Yol A) semantic farklar nedeniyle çok zor. Decompiler (Yol C) AS2'yi AS3'e çeviremez. AS2 oyunları varsa önce AS3'e çevrilmeli veya AS2 desteği eklenmeli.

## 6. FlashPorter stratejisi: Tek runtime, cift API yuzeyi

AS2 ve AS3 farklarini asagidaki gibi asiyoruz — ayri AS2 runtime yazmak yerine mevcut C runtime imiza thin adapter lar ekliyoruz. Kod uzamaz cunku her ozellik tek kez implement edilir, iki API yuzeyi sadece ayni veriye erisir.

### 6.1 Property alias lari (kod uzatmaz)

    // MovieClip struct inda her iki isim ayni alani gosterir
    #define mc_x   mc->x
    #define mc__x  mc->x  // AS2 ismi -> ayni alan

_x ve x ayni float x alanina isaret eder. Sifir ek kod.

### 6.2 Event modeli — tek ic sistem, iki yuzey

    // AS2: mc.onPress = handler  ->  runtime da click listener olarak kaydedilir
    // AS3: mc.addEventListener(CLICK, handler)  ->  ayni ic listener listesine eklenir
    // Cevirici: AS2 kaynakta onPress gorunce -> flash_add_click_listener(mc, handler)
    //           AS3 kaynakta addEventListener gorunce -> ayni fonksiyon

Ic sistem tek (listener listesi). Dis API iki (onPress setter + addEventListener). Ikisi de ayni listeyi doldurur.

### 6.3 Prototype-based -> tum struct lar dinamik

    // Her nesne dinamik property hash table a sahip
    typedef struct { float x, y; /* ... */ HashTable *extra; } MovieClip;
    // AS2: mc.foo = 5  ->  hash table a ekle
    // AS3: sadece dynamic class larda -> cevirici zaten bilir, ayni kod

Tek bir hash table alani. AS3 strict typing cevirici asamasinda enforce edilir, runtime da fark yok.

### 6.4 XML — tek agac, iki API

    // Ayni XML agaci uzerinde iki erisim katmani
    xml_node->firstChild;   // AS2 API
    xml_node->child(0);     // AS3 API  -> ikisi de ayni children[0] i dondurur
    xml_node->attributes[name]; // AS2  (name = attribute adi)
    xml_node->attr(name);       // AS3  -> ikisi de ayni attribute u okur

Agac bir. API iki. Her API fonksiyonu ayni veriyi okur/yazar.

### 6.5 Sound — tek struct, iki API

    typedef struct { SoundData *data; float volume, pan; /* ... */ } Sound;
    // AS2: sound.setVolume(50)  ->  sound->volume = 0.5
    // AS3: channel.soundTransform.volume = 0.5  ->  ayni alan

### 6.6 Toplam maliyet tablosu

| Fark | Cozum | Ek kod |
|------|-------|--------|
| _x vs x | Alias/macro | 0 satir |
| onPress vs addEventListener | Tek listener listesi, iki entry point | ~20 satir |
| Prototype vs class | Her struct ta hash table | 1 alan |
| XML DOM vs E4X | Tek agac, iki erisim fonksiyonu | ~50 satir |
| Sound API farki | Ayni alanlar, iki setter | 0 satir |
| Toplam | | ~70 satir + 1 alan |

Ayri AS2 runtime yazmak yerine mevcut runtime a thin adapter lar eklemek. Cevirici de kaynak diline gore dogru API yi cagirir — runtime farkinda bile degil.

---

## 7. AS2'ye özgü Flash API sınıfları

### AS2'ye ozgu siniflar (AS3'te yok veya farkli)

| AS2 sinifi | Aciklama | FlashPorter durumu |
|---|---|---|
| MovieClip (AS2) | `_root`, `_parent`, `_x`, `_y`, `_rotation`, `_xscale`, `_yscale`, `_alpha`, `_visible`, `_width`, `_height`, `_currentframe`, `_totalframes`, `_framesloaded`, `_droptarget`, `_focusrect`, `_highquality`, `_name`, `_quality`, `_soundbuftime`, `_target`, `_url`, `_xmouse`, `_ymouse` | AS3 DisplayObject/MovieClip'te benzer ozellikler var ama AS2'nin prototype-based erisimi farkli |
| Button (AS2) | `onPress`, `onRelease`, `onReleaseOutside`, `onRollOver`, `onRollOut`, `onDragOver`, `onDragOut`, `onKillFocus`, `onSetFocus`, `enabled`, `useHandCursor`, `hitArea` | Yok (AS3'te SimpleButton var ama AS2 Button farkli) |
| Key | `addListener`, `removeListener`, `getCode`, `getAscii`, `isDown`, `isToggled` | AS3 Keyboard var ama AS2 Key sinifi farkli API |
| Mouse | `addListener`, `removeListener`, `hide`, `show` | AS3 Mouse var ama farkli |
| Stage | `align`, `height`, `scaleMode`, `showMenu`, `width` | Stage (AS3) |
| Selection | `getBeginIndex`, `getEndIndex`, `getCaretIndex`, `getFocus`, `setFocus`, `setSelection`, `addListener`, `removeListener` | Yok (AS3'te yok, TextField'de secim var) |
| Color (AS2) | `getRGB`, `getTransform`, `setRGB`, `setTransform` | AS3 ColorTransform var ama AS2 Color sinifi farkli |
| Sound (AS2) | `attachSound`, `loadSound`, `start`, `stop`, `setVolume`, `setPan`, `getVolume`, `getPan`, `duration`, `position`, `id3` | AS3 Sound/SoundChannel var ama AS2 Sound sinifi farkli |
| Video (AS2) | `attachVideo`, `clear`, `close`, `deblocking`, `smoothing`, `height`, `width` | Yok |
| XML (AS2) | `load`, `send`, `sendAndLoad`, `parseXML`, `createElement`, `createTextNode`, `appendChild`, `insertBefore`, `removeNode`, `cloneNode`, `firstChild`, `lastChild`, `childNodes`, `parentNode`, `previousSibling`, `nextSibling`, `attributes`, `nodeName`, `nodeValue`, `nodeType`, `xmlDecl`, `docTypeDecl`, `status`, `ignoreWhite` | AS3 E4X farkli model; AS2 XML DOM-like |
| LoadVars | `load`, `send`, `sendAndLoad`, `onData`, `onLoad`, `toString`, `addRequestHeader` | Yok (AS3'te URLLoader + URLVariables var) |
| LocalConnection | `connect`, `send`, `close`, `domain`, `onStatus`, `allowDomain`, `allowInsecureDomain` | Yok |
| SharedObject (AS2) | `getLocal`, `getRemote`, `flush`, `clear`, `getSize`, `data`, `onStatus`, `onSync` | AS3 SharedObject var (sadece yerel) |
| NetConnection (AS2) | `connect`, `call`, `close`, `onStatus`, `onResult`, `uri` | Yok |
| NetStream (AS2) | `play`, `pause`, `seek`, `close`, `setBufferTime`, `attachAudio`, `attachVideo`, `onStatus`, `onMetaData`, `bufferTime`, `bufferLength`, `bytesLoaded`, `bytesTotal`, `time`, `currentFps` | Yok |
| Camera (AS2) | `get`, `names`, `width`, `height`, `fps`, `bandwidth`, `quality`, `motionLevel`, `motionTimeout`, `activityLevel` | Yok (3DS'te anlamsiz) |
| Microphone (AS2) | `get`, `names`, `gain`, `rate`, `silenceLevel`, `silenceTimeout`, `setLoopback`, `setUseEchoSuppression`, `activityLevel` | Yok (3DS'te anlamsiz) |
| PrintJob (AS2) | `start`, `addPage`, `send`, `orientation`, `pageWidth`, `pageHeight`, `paperWidth`, `paperHeight` | Yok (3DS'te anlamsiz) |
| System (AS2) | `capabilities`, `security`, `settings`, `showSettings`, `useCodepage` | AS3 System/Capabilities var (kismen) |

## 8. AS2 desteği için çözüm yolları

AS2 -> AS3 otomatik cevirici yok (Adobe, ax3, as3-js hicbiri desteklemiyor). Uc yol:

**Yol A: AS2 -> AS3 cevirici yaz, sonra as2c ile portla**
- AS2 syntax'ini AS3 syntax'ina cevir (onEnterFrame -> addEventListener, _root -> this, prototype-based -> class-based)
- AS2 API'lerini AS3 karsiliklarina esle (Button -> SimpleButton, Sound -> Sound/SoundChannel, XML -> E4X)
- Sonra mevcut as2c ile portla
- Avantaj: mevcut altyapi kullanilir
- Dezavantaj: semantic farklar (prototype-based vs class-based, event model, XML model) ceviriyi zorlastirir

**Yol B: as2c'ye AS2/AVM1 destegi ekle** (onerilen)
- Yeni translator (AVM1 bytecode -> C) veya AS2 parser
- AVM1 runtime (as2/ runtime, as3/ yerine)
- AS2 API kutuphanesi (tools/as2c/lib_as2/)
- AS2 Flash API (MovieClip, Button, TextField, Sound, Video, XML, LoadVars, NetConnection, NetStream, LocalConnection, SharedObject, Key, Mouse, Stage, Selection, Color, Camera, Microphone, PrintJob, System)
- AS2 test suite

Bu, tamamen yeni bir altyapi (translator + runtime + API) gerektirir. Buyuk bir is ama en dogru yol.

**Yol C: AS2 oyunlarini decompiler ile AS3'e cevir, sonra portla** (MUMKUN DEGIL)
- FFDec (JPEXS) AS2'yi AS2 kaynak koduna decompile eder, AS3'e CEVIREMEZ.
- AVM1 bytecode'u AVM2 bytecode'u'na ceviremez.
- Bu yol gercekte mumkun degil.

**Onerilen: Yol B (as2c'ye AS2/AVM1 destegi)**
Yol C (FFDec) mumkun degil. Yol A (AS2->AS3 cevirici) semantic farklar nedeniyle cok zor. En mantikli yol, as2c'ye dogrudan AS2/AVM1 destegi eklemek.

**Oncelik:** P3/P4 (AS3 odakli proje, AS2 nadir).

## 9. AS2 özeti

| Kategori | AS3 (FlashPorter) | AS2 (eksik) |
|---|---|---|
| Dil destegi | Tam (AVM2) | Yok (AVM1) |
| Display list | DisplayObject/Sprite/MovieClip | MovieClip-centric (farkli) |
| Event model | EventDispatcher | onPress/onRelease/onEnterFrame |
| XML | E4X | DOM-like XML |
| Network | HTTP (URLLoader) | LoadVars, NetConnection, NetStream |
| Video | Yok | Yok |
| SharedObject | Yerel | Uzak + callback'ler |
| Sound | Sound/SoundChannel | Farkli API |
| Text | TextField (kismen) | Farkli API |
| Input | Keyboard/Mouse | Key/Mouse (farkli API) |
| Stage | Stage | Stage |

**Sonuc:** FlashPorter AS2 desteklemiyor. AS2 destegi, as2c'ye AS2/AVM1 destegi ekleyerek (Yol B) saglanabilir. Bu, tamamen yeni bir altyapi (translator + runtime + API) gerektirir. Buyuk bir is ama en dogru yol. Mevcut 23 oyun AS3 tabanli. AS2 oyunlari varsa once AS3'e cevrilmeli veya AS2 destegi eklenmeli.
