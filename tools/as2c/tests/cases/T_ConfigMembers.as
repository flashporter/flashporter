// 2026-12-26: CONFIG:: outside a function: before a member, around several, around a class, and before one statement without
// braces. mxmlc compiles what stands under a true constant and leaves the rest out; the parse stopped at each of them.
// The tests define none, so each is false (T_Config); true ones: tools/tests/test_as2c_regressions.py
package {
    CONFIG::debug {
        import flash.utils.getTimer;
    }
    public class T_ConfigMembers {
        CONFIG::debug public static const NAME:String = "debug";
        public static const NAME:String = "always";
        CONFIG::debug {
            private static var level:int = 3;
            public static function extra():void { trace("extra"); }
        }
        CONFIG::release
        private static function extra():void { trace("release"); }
        private static function extra():void { trace("the one that is left"); }
        CONFIG::debug { trace("a debug statement of the class ran"); }

        public static function run():void {
            CONFIG::debug trace("the debug line ran");
            trace(NAME);
            extra();
        }
    }
}
CONFIG::debug class OnlyInDebug { }
class OnlyInDebug { }
