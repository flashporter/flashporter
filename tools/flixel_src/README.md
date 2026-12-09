# Flixel sources for translated mode

`tools/port.py --mode translated` translates a game together with the Flixel it was written for.
A game that carries its own Flixel (in its sources, or decompiled from its SWF) uses that one.
A game written against the standard library (the Adam Atomic demos: FlxInvaders, Mode, HelloWorld...)
has no Flixel of its own: it uses the official source kept here.

* `2.55/` Flixel v2.55 (github.com/AdamAtomic/flixel, commit 8989e50, 2011-08-22), MIT licence
  (`2.55/license.txt`). Untouched: every difference from the Flash Player is fixed in tools/as2c,
  the AS3 library (tools/as2c/lib) or the runtime, never in these files.

port.json can name another one: `"translated": {"libraries": ["<folder of FlxG.as>"]}` (the old
`"flixel"` key is still read).
