// 2026-12-11: an object literal whose key is made at run time did not parse. FFDec writes the bytecode's newobject
// with such a key as {(expression):value} (Microputt's score board: {(§_-5P§.§_-0X§(832,-167)):this.boardID}). The
// keys and values are evaluated in the order they stand in, pair after pair, as newobject takes them from the stack.
package {
    public class T_ComputedKey {
        private static function key(s:String):String {
            trace("key", s);
            return s;
        }
        private static function value(n:int):int {
            trace("value", n);
            return n;
        }
        public static function run():void {
            var i:int = 7;
            var o:Object = {(key("a")):value(1), "b":2, (i + 1):value(3)};
            trace(o.a, o.b, o["8"]);
            var one:Object = {(key("c")):"d"};
            trace(one.c);
        }
    }
}
