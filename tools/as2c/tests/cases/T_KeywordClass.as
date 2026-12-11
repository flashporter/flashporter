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
        }
    }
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

class §if§ {
    public function twice(n:int):int { return n * 2; }
}

class §for§ extends §if§ {
}

class §while§ {
    public static var §do§:int = 7;
    public function §else§(n:int):int { return n + §do§; }
}
