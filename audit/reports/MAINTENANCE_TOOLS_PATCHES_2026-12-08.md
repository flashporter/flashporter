# tools/ Bakım Yamaları (2026-12-08)

**Kaynak:** `audit/reports/QUALITY_TOOLS_2026-12-08.md`.
**Kapsam:** Aşağıdaki 8 madde güncel çalışma ağacında tek tek doğrulandı; hiçbiri bu arada düzeltilmemişti (hepsi hâlâ mevcut). Her yama şu iki kontrolle doğrulandı:

> **2026-12-13 Durum:** P1–P8 yamalarının tamamı mevcut çalışma ağacında uygulanmış olarak doğrulandı (tekrar uygulanmamalı). Not: `emit.py:862` içindeki yerel `import copy`, üst-düzey `import copy` kaldırıldığı için geçerli; `port_override.py` `k == -1` ölü dalı ise hâlâ açık (`QUALITY_TOOLS_2026-12-08.md` güncel durum tablosuna işlendi).

- `git apply --check -` (yama çalışma ağacına uygulanabilir)
- yamanmış metnin bellek içinde `compile()` ile sözdizimi kontrolü

Hiçbir kaynak dosya değiştirilmedi.

**Satır sonları:** Depodaki as2c dosyalarının çoğu CRLF (`core.autocrlf=true`). Yamalar bu ayarla `git apply` ile sorunsuz uygulanıyor; `reflect.py` LF.

**Yamaya alınmayanlar:** F34 (`all_games.py --mode`), F39 (`api_registry --check`) ve F36 (`api_report` envanteri) davranış değiştirdiği için; F18 (`OPS`/`NAMES` birleştirme) ve F28 (ortak C tarayıcı) daha büyük yapısal iş olduğu için bu pakete alınmadı.

---

## P1 · `tools/as2c/as2c.py` · error_stem üç kopyadan tek yardımcıya (F19)

**Durum:** Doğrulandı. Aynı ifade satır 239 ve 259'daki `lambda`larda, ayrıca 309-310'daki set comprehension'da olmak üzere üç kez yazılı. `package_base` içinde ayrıca gereksiz bir `import re as _re` var (modül başında zaten `import re`).

**Neden güvenli:** İfade birebir aynı; tek fark, adlandırılmış bir modül düzeyi fonksiyona taşınması. `re` ve `pathlib` modül düzeyinde zaten içe aktarılmış.

```diff
--- a/tools/as2c/as2c.py
+++ b/tools/as2c/as2c.py
@@ -133,14 +133,19 @@
     return out
 
 
+def error_stem(e):
+    """a file's stem from a World error ("path: message"): a Windows drive letter is not a separator"""
+    p = e.split(":")[0] if not re.match(r"^[A-Za-z]:", e) else e[:2] + e[2:].split(":")[0]
+    return pathlib.Path(p).stem
+
+
 def package_base(folder):
     """the folder that the package names of `folder`'s classes start from (org/flixel/FlxG.as with
     `package org.flixel` -> the folder above org): a Flixel outside the game's sources then names its
     files (and its [Embed]s) org/flixel/... as one inside them would"""
-    import re as _re
     folder = pathlib.Path(folder)
     for f in sorted(folder.glob("*.as")):
-        m = _re.search(r"^\s*package\s+([\w.]+)", f.read_text(encoding="utf-8", errors="replace"), _re.M)
+        m = re.search(r"^\s*package\s+([\w.]+)", f.read_text(encoding="utf-8", errors="replace"), re.M)
         if m:
             base = folder
             for _ in m.group(1).split("."):
@@ -236,7 +241,6 @@
         # the game, its Flixel and the library: what the compiler links from the document class; the
         # Flash Player part (platform/flash) makes Stage, KeyboardEvent... by name
         # a file that did not parse still counts as a name (a linked class naming it keeps its error)
-        error_stem = lambda e: pathlib.Path(e.split(":")[0] if not re.match(r"^[A-Za-z]:", e) else e[:2] + e[2:].split(":")[0]).stem  # noqa: E731
         not_linked, linked = keep_linked(w, list(w.files), a.roots, always=("Stage", "KeyboardEvent", "MouseEvent", "Bitmap", "DisplayObject", "RegExp"),
                                          unparsed={error_stem(e) for e in w.errors})
         # a file that did not parse: an error only when its class is linked (file name = class name)
@@ -256,7 +260,6 @@
         roots = [n for n in a.only if n in known]
         if not roots:
             sys.exit("as2c: --only: no such class: %s" % ", ".join(a.only))
-        error_stem = lambda e: pathlib.Path(e.split(":")[0] if not re.match(r"^[A-Za-z]:", e) else e[:2] + e[2:].split(":")[0]).stem  # noqa: E731
         keep_linked(w, list(w.files), roots, always=("Stage", "KeyboardEvent", "MouseEvent", "Bitmap", "DisplayObject", "RegExp"),
                     unparsed={error_stem(e) for e in w.errors})
     # an engine class (tools/as2c/lib_native: declarations of C) is not built on the library's AS3
@@ -306,8 +309,7 @@
 
     em = Emitter(w, src)
     em.undefined = []
-    em.unparsed = {pathlib.Path(e.split(":")[0] if not re.match(r"^[A-Za-z]:", e) else e[:2] + e[2:].split(":")[0]).stem
-                   for e in w.errors}
+    em.unparsed = {error_stem(e) for e in w.errors}
     em.trace = set(a.trace)
     out = pathlib.Path(a.out)
     out.mkdir(parents=True, exist_ok=True)
```

**Doğrulama:** `python tools/as2c/tests/run_tests.py --no-asan` (her test as2c'yi çalıştırır; hata yolu mantığı bu dosyadan geçer).

---

## P2 · `tools/as2c/reflect.py` · `if True:` bloğunu düz koda açma (F53)

**Durum:** Doğrulandı, satır 85'te hâlâ `if True:` var.

**Neden güvenli:** Koşul her zaman doğru; blok her hâlükârda çalışıyor. Yalnızca girinti azalıyor, çalışan küme aynı.

```diff
--- a/tools/as2c/reflect.py
+++ b/tools/as2c/reflect.py
@@ -82,10 +82,9 @@
     # valueOf: to a Number with its own valueOf() (as3_obj_num: `date1 < date2`, T_ObjectNumber)
     names = set(em.dyn_names) | {"toString", "valueOf"}
     # what platform/flash/flash_port.c reaches by name on the AS3 side
-    if True:
-        names |= {"addChild", "enterFrame", "renderTree", "dispatchEvent", "pointerX", "pointerY", "adoptingStage", "focus",
-                  "color", "frameRate", "stageX", "stageY", "buttonDown",
-                  "numChildren", "getChildAt", "x", "y", "scaleX", "visible", "bitmapData", "loadEmbedded", "poll"}
+    names |= {"addChild", "enterFrame", "renderTree", "dispatchEvent", "pointerX", "pointerY", "adoptingStage", "focus",
+              "color", "frameRate", "stageX", "stageY", "buttonDown",
+              "numChildren", "getChildAt", "x", "y", "scaleX", "visible", "bitmapData", "loadEmbedded", "poll"}
     out = ["/* Generated by as2c: members that the game reaches by name (untyped values, closures). Do not edit. */",
            '#include "../game.h"', "#include <stddef.h>", ""]
     table = []
```

**Doğrulama:** `python tools/as2c/tests/run_tests.py --no-asan` (reflect.c her test derlemesinde üretilir).

---

## P3 · `tools/as2c/emit_expressions.py` · no-op koşul ve `owner = owner` (F54, F55)

**Durum:** Doğrulandı: 494-495'te gövdesi yalnızca `pass` olan koşul, 708'de kendine atama duruyor.

**Neden güvenli:** İlk parça hiçbir şey yapmıyor; ikincisi bir değişkeni kendine atıyor (`owner` bir satır sonra `m.owner.name` ile zaten yeniden yazılıyor, arada kullanılmıyor).

```diff
--- a/tools/as2c/emit_expressions.py
+++ b/tools/as2c/emit_expressions.py
@@ -491,8 +491,6 @@
             m = self.w.find(t, name) or self.w.find(t, name + "=")
             if m is not None:
                 return self.member_of(obj, m, n)
-            if not self.w.classes[t].builtin or t in ("Object",):
-                pass
         # untyped
         self.dyn_names.add(name)
         scope, o, nm = self.scope_c(), self.conv(obj, "*", "Any"), cstr(name)
@@ -705,7 +703,6 @@
                 fct = self.w.cfield(owner, name)  # a setter in AS3, a plain field in C
                 field = "%s->%s" % (self.paren(obj_c), name)
                 return E(self.wb_assign(field, fct, self.conv(v, m.type, fct), True), m.type, fct, kind="assign")
-            owner = owner
             vv = E(arg, m.type, pct)
             if not m.static and self.is_virtual(m.owner.name, m.name) and (getattr(target, "object", None) is None or target.object.kind != "Super"):
                 root = self.w.root_owner(m.owner.name, m.name)
```

**Doğrulama:** `python tools/as2c/tests/run_tests.py --no-asan` (özellikle atama/setter ve dinamik üye testleri: `T_FieldWrite`, `T_Spectrum`).

---

## P4 · `tools/as2c/emit.py` · ölü importlar ve yerel `import copy` (F52, F55)

**Durum:** Doğrulandı: `CtlTry`, `C_KEYWORDS`, `GENERATED_NAME` yalnızca satır 19'daki import satırında geçiyor; `copy` modül başında (6) zaten içe aktarılmışken 798'de bir kez daha içe aktarılıyor.

**Neden güvenli:** Kullanılmayan adlar kaldırılıyor; mixin'ler ihtiyaç duyduklarını kendi modüllerinde içe aktarıyor. Yerel `import copy` kaldırıldığında aynı modül düzeyi `copy` kullanılır.

```diff
--- a/tools/as2c/emit.py
+++ b/tools/as2c/emit.py
@@ -16,7 +16,7 @@
 from emit_expressions import EmitExpressions
 from emit_calls import EmitCalls
 from emit_config import EmitConfig
-from emit_base import E, CtlTry, NUMERIC, NUM_CT, PRIM_CT, VALUE_STRUCTS, C_KEYWORDS, GENERATED_NAME, cid, cstr, fcid, scid
+from emit_base import E, NUMERIC, NUM_CT, PRIM_CT, VALUE_STRUCTS, cid, cstr, fcid, scid
 
 # int64_t: the exact value of an int/uint + - (and * by a small constant). AS3 computes these as Number
 # (int.MAX + 1 is 2147483648) and cuts only when the result is stored into an int / uint; in the C
@@ -795,7 +795,6 @@
     @staticmethod
     def with_fields(n, **fields):
         """a copy of node n with these fields replaced"""
-        import copy
         m = copy.copy(n)
         for k, v in fields.items():
             setattr(m, k, v)
```

**Doğrulama:** `python tools/as2c/tests/run_tests.py --no-asan`.

---

## P5 · `tools/as2c/emit_calls.py` · kullanılmayan `import re` ve ölü partition satırı (F50, F55)

**Durum:** Doğrulandı: dosyada `re.` kullanımı yok; satır 205'teki `owner, _, mname = fn.partition("_")` üç adı da bağlıyor ama `mname` hiç kullanılmıyor, `owner` 210'da hemen eziliyor.

**Neden güvenli:** `re` hiç referans edilmiyor; partition sonucunun hiçbir parçası arada kullanılmıyor (`fn` 209'daki hata mesajında hâlâ kullanılıyor).

```diff
--- a/tools/as2c/emit_calls.py
+++ b/tools/as2c/emit_calls.py
@@ -1,6 +1,5 @@
 """The calls of the Emitter: a call node to its C - argument order and conversions, method
 resolution, callbacks, default arguments. A responsibility group of emit.py, mixed into Emitter."""
-import re
 
 from emit_base import E, NUMERIC, NUM_CT, VALUE_STRUCTS, cstr
 from parse import Node
@@ -202,7 +201,6 @@
         # expression, e.g. `new MenuBtn(..., any_fn(self, (void *)State_open)).hasState`): the
         # method reference is always the LAST part
         obj_c, fn = f.c.rsplit(", (void *)", 1)
-        owner, _, mname = fn.partition("_")
         # owner names may contain underscores: find the member again
         m = self.resolve_method(callee)
         if m is None:
```

**Doğrulama:** `python tools/as2c/tests/run_tests.py --no-asan` (metot çağrıları her testte geçer).

---

## P6 · `tools/as2c/emit_classes.py` · çift import, ölü dal, kullanılmayan değişken (F49, F55)

**Durum:** Doğrulandı: `import copy` iki kez (3-4); 249-250'de `elif ct == "Any": pass`; 369'da `nm` kullanılmıyor.

**Neden güvenli:** İkinci `copy` aynı modülü bağlıyor; `pass` dalı hiçbir şey yapmıyor; `static_locals.items()` yerine `values()` aynı sırayla aynı değerleri geziyor.

```diff
--- a/tools/as2c/emit_classes.py
+++ b/tools/as2c/emit_classes.py
@@ -1,6 +1,5 @@
 """The classes of the Emitter: one generated class's C and H - fields, statics, its virtual table
 (GVT) and interface checks. A responsibility group of emit.py, mixed into Emitter."""
-import copy
 import copy
 import re
 from collections import OrderedDict
@@ -246,8 +245,6 @@
                     e = self.expr(m.node.init)
                     # (its source line: emit_class runs these in order with the class body's statements)
                     static_init.append((m.node.line, self.with_pre("\t", "\t%s_%s = %s;" % (name, scid(m), self.conv(e, m.type)))))
-                elif ct == "Any":
-                    pass
         static_hoisted = self.hoisted
         static_locals = self.fn_locals
         if statics:
@@ -366,7 +363,7 @@
             c += ["\tif (%s_inited)" % name, "\t\treturn;", "\t%s_inited = true;" % name]
             if parent and self.needs_static_init(w.classes[parent]):
                 c.append("\t%s_static_init();" % parent)
-        for nm, variants in static_locals.items():
+        for variants in static_locals.values():
             for typ, cn in variants:
                 c.append("\t%s %s;" % (self.ctype(typ), cn))
         c += ["\t" + x for x in static_hoisted]
```

**Doğrulama:** `python tools/as2c/tests/run_tests.py --no-asan` (statik alan/statik blok testleri: `T_Spectrum`, `T_BitmapFill`).

---

## P7 · `tools/port.py` · gereksiz yerel `import re` kopyaları (F55)

**Durum:** Doğrulandı: modül başında (32) `import re` varken 491, 504, 520 ve 1267'de `import re`, 790'da `import re as _re` var; `_re` yalnızca 793'te kullanılıyor.

**Neden güvenli:** Yerel importlar aynı modülü bağlıyor; kaldırılınca ad modül düzeyindeki `re`'ye çözülür. Fonksiyonlarda `re` adında parametre/yerel değişken yok.

```diff
--- a/tools/port.py
+++ b/tools/port.py
@@ -488,7 +488,6 @@
 
 def package_base(folder):
     """as tools/as2c/as2c.py package_base: the folder the package names start from (org/flixel -> above org)"""
-    import re
     for f in sorted(folder.glob("*.as")):
         m = re.search(r"^\s*package\s+([\w.]+)", f.read_text(encoding="utf-8", errors="replace"), re.M)
         if m:
@@ -501,7 +500,6 @@
 
 def swf_roots(src):
     """the classes the Flash compiler starts linking from: the [SWF] class and its [Frame] factoryClass"""
-    import re
     roots = []
     for f in sorted(src.rglob("*.as")):
         text = f.read_text(encoding="utf-8", errors="replace")
@@ -517,7 +515,6 @@
 
 def swf_document(src):
     """(document class, width, height, colour, frame rate) from [SWF(...)] and its [Frame(factoryClass)]"""
-    import re
     for f in sorted(src.rglob("*.as")):
         text = f.read_text(encoding="utf-8", errors="replace")
         m = re.search(r"\[SWF\s*\(([^)]*)\)\]", text)
@@ -787,10 +784,9 @@
                 counts["text"] += 1
     # files above the sources: as2c names them "_up/..." (one "_up" per ".."; emit.py embed_path). The
     # generated code lists every one it embeds.
-    import re as _re
     ups = set()
     for c in sorted((TR / "game" / "gen").glob("*.c")):
-        ups.update(_re.findall(r'"((?:_up/)+[^"]+)"', c.read_text(encoding="utf-8", errors="replace")))
+        ups.update(re.findall(r'"((?:_up/)+[^"]+)"', c.read_text(encoding="utf-8", errors="replace")))
     for name in sorted(ups):
         parts = name.split("/")
         k = 0
@@ -1264,7 +1260,6 @@
     """translated mode: each tests/scenarios/<name>.txt that has an approved native picture
     tests/golden/<name>_top.png runs to its `# freeze N` frame; the top picture must match the
     native port's (the same game drawn by the hand-checked port). Writes out/scenario_<name>_top.png."""
-    import re
     from PIL import Image, ImageChops
     sdir, gdir = ROOT / "tests/scenarios", ROOT / "tests/golden"
     if not sdir.is_dir() or not gdir.is_dir():
```

**Doğrulama:** `python -m py_compile tools/port.py`; `package_base`/`swf_roots`/`swf_document` yollarını çalıştıran bir oyun üzerinde `python tools/port.py --game <oyun> gen`.

---

## P8 · `tools/as2c/model.py` · params yorumu koda uymuyor (F40)

**Durum:** Doğrulandı: 27. satır 3'lü `(name, type, default_node_or_text)` diyor; 223. satır `(p.name, p.type, p.default, p.rest)` olmak üzere 4'lü saklıyor.

**Neden güvenli:** Yalnızca yorum; kod değişmiyor. Tüketiciler (`emit_calls`, `reflect`, `port_override`) 4'lü indekslemeyi zaten kullanıyor.

```diff
--- a/tools/as2c/model.py
+++ b/tools/as2c/model.py
@@ -24,7 +24,7 @@
         self.node = node        # Var or Function node (None for built-ins)
         self.const = const
         self.embed = embed      # path of an [Embed], relative to the source root
-        self.params = None      # methods: [(name, type, default_node_or_text)]
+        self.params = None      # methods: [(name, type, default, rest)]
 
     @property
     def access(self):
```

**Doğrulama:** `python tools/as2c/tests/run_tests.py --no-asan` (yorum değişikliği; kod davranışı aynı).

---

## Öncelik sırası

1. **P1** · `tools/as2c/as2c.py` · error_stem tek yardımcıya (F19)
2. **P2** · `tools/as2c/reflect.py` · `if True:` kaldır (F53)
3. **P3** · `tools/as2c/emit_expressions.py` · no-op koşul + `owner = owner` (F54, F55)
4. **P4** · `tools/as2c/emit.py` · ölü importlar + yerel `import copy` (F52, F55)
5. **P5** · `tools/as2c/emit_calls.py` · ölü `import re` + ölü partition (F50, F55)
6. **P6** · `tools/as2c/emit_classes.py` · çift import + ölü dal + kullanılmayan değişken (F49, F55)
7. **P7** · `tools/port.py` · yerel `import re` kopyaları (F55)
8. **P8** · `tools/as2c/model.py` · params yorumu (F40)
