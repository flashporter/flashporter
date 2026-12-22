// 2026-12-11: a class named like a C keyword did not compile ("struct if {"). An obfuscated SWF names its classes
// `if` and `for`, which FFDec writes between section signs (Microputt's _-2p.if). Also its classes `link`,
// `pipe`...: the names of POSIX functions, which the 3DS program's headers declare (<unistd.h>). (Not `read` or `write`:
// the test cases are one program, and other cases call their own functions of those names.)
package {
    public class T_KeywordClass {
        public static function run():void {
            var a:§if§ = new §for§();
            var o:Object = a;
            trace(a.twice(21), a is §if§, a is §for§, o is §while§);
            trace(§while§.§do§, new §while§().§else§(3));
            trace(new link().id + new pipe().id + new sleep().id + new truncate().id);
            // 2026-12-19: names of engine/platform C symbols: common.Dict made a second Dict_new (as3rt.h's
            // dictionary), MapView a second MapView (platform/common/mapview.h, Infectonator's class)
            trace(new Dict().id, new Dict().ping(), new MapView().w);
            trace(new __try().id, new __int64().id, new _try().id);
        }
    }
}

class __try {
    public var id:int = 7;
}

class _try {
    public var id:int = 9;
}

class __int64 {
    public var id:int = 8;
}

class link {
    public var id:int = 1;
}

class pipe {
    public var id:int = 2;
}

class sleep {
    public var id:int = 3;
}

class truncate {
    public var id:int = 4;
}

class Dict {
    public var id:int = 5;
    public function ping():String { return "dict"; }
}

class MapView {
    public var w:int = 6;
}

class §if§ {
    public function twice(n:int):int { return n * 2; }
}

class §for§ extends §if§ {
}

class §while§ {
    public static var §do§:int = 7;
    public function §else§(n:int):int { return n + §do§; }
}
